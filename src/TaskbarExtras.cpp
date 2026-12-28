// Панель: островки «Время в городах» и «Заметки» (рисование — в TaskbarWindow.cpp, рядом с часами)
#include "TaskbarWindow.h"

#include "Cities.h"
#include "Config.h"
#include "Lang.h"
#include "NotesFlyout.h"
#include "PanelMenu.h"
#include "Settings.h"
#include "Shell.h"
#include "TaskbarModel.h"

#include <windows.h>

#include <QDateTime>
#include <QSet>
#include <QTimeZone>
#include <QTimer>

namespace
{
constexpr int ZonePad = 6, ZoneGap = 14, ZoneNameMax = 150, ZoneEmptyW = 44;

void openSettingsAt(const QString& row)
{
    WinShell::startSelf(QStringList{QStringLiteral("--settings"), QStringLiteral("--open"), row});
}
}

// ---------- «Время в городах» ----------

QList<TaskbarWindow::ZoneCol> TaskbarWindow::zoneCols(const State& s) const
{
    QList<ZoneCol> out;
    const QFont timeFont = numFont(14), nameFont = labelFont(Theme::Scale::FontSmall);
    const QFontMetricsF tm(timeFont), nm(nameFont);
    const int timeW = qCeil(tm.horizontalAdvance(QStringLiteral("00:00"))); // цифры одной ширины: остров не прыгает каждую минуту
    for (const QString& entry : s.zones)
    {
        const QTimeZone tz(Cities::zoneOf(entry).toLatin1());
        if (!tz.isValid())
            continue;
        const QDateTime there = s.now.toTimeZone(tz); // летнее время — здесь
        const qint64 days = s.now.date().daysTo(there.date());
        const QString day = days ? Lang::locale().toString(there.date(), QStringLiteral("ddd")) : QString();
        QString name = Cities::title(entry);
        if (nm.horizontalAdvance(name) > ZoneNameMax)
            name = QFontMetrics(nameFont).elidedText(name, Qt::ElideRight, ZoneNameMax);
        const int top = timeW + (day.isEmpty() ? 0 : ZoneDayGap + qCeil(nm.horizontalAdvance(day)));
        out.append({Lang::locale().toString(there.time(), QStringLiteral("HH:mm")), day, name, qMax(top, qCeil(nm.horizontalAdvance(name)))});
    }
    return out;
}

int TaskbarWindow::zonesWidth(const State& s, int maxCities) const
{
    const QList<ZoneCol> cols = zoneCols(s).mid(0, maxCities);
    if (TaskbarSide::on())
        return 42 + 42 * qMax(0, static_cast<int>(cols.size()) - 1);
    if (cols.isEmpty())
        return ZoneEmptyW; // значок «добавьте город»
    int w = 2 * ZonePad + ZoneGap * (static_cast<int>(cols.size()) - 1);
    for (const ZoneCol& c : cols)
        w += c.w;
    return w;
}

// Города прямо в часах: столбики справа от времени. Отдельный островок на панели — города живут в нём, в часах не повторяются
int TaskbarWindow::clockZonesW(const State& s) const
{
    if (TaskbarSide::on() || s.zones.isEmpty() || focusOn() || hasWidget(QStringLiteral("zones")))
        return 0;
    int w = ZonePad;
    for (const ZoneCol& c : zoneCols(s))
        w += ClockSep + c.w;
    return w;
}

// Часы без счётчика уведомлений. В тесноте ячейка уже, чем нужно городам, — тогда только своё время
qreal TaskbarWindow::clockBaseW(const State& s, int span, qreal cellW) const
{
    const int own = clockOwnW(span), all = own + clockZonesW(s);
    return qMin<qreal>(cellW, cellW + 1 > all ? all : own);
}

QString TaskbarWindow::zoneLine(const QString& entry, const QDateTime& now)
{
    const QDateTime there = now.toTimeZone(QTimeZone(Cities::zoneOf(entry).toLatin1()));
    return Cities::title(entry) + QStringLiteral(": ") + Lang::locale().toString(there.date(), QStringLiteral("ddd, d MMMM")) + QStringLiteral(", ") + Cities::diffText(entry, now);
}

QString TaskbarWindow::zonesTip() const
{
    QStringList lines;
    for (const QString& entry : m_state.zones)
        lines << zoneLine(entry, m_state.now);
    return lines.isEmpty() ? TXT("Добавьте город") : lines.join(QLatin1Char('\n'));
}

void TaskbarWindow::zonesClick(int item)
{
    if (!m_state.zones.isEmpty())
        openCalendar(item);
    else if (!m_preview)
        openSettingsAt(QStringLiteral("taskbar.zones"));
}

void TaskbarWindow::editZones(const std::function<void(QStringList&)>& edit)
{
    if (m_preview)
        return;
    {
        FileLock lock;
        Settings& s = Settings::get();
        s.load();
        if (s.loadFailed)
            return;
        edit(s.clockZones);
        s.save();
    }
    tellOthers();
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload")) // открытые настройки не должны вернуть прежний список
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
    reloadSettings();
}

void TaskbarWindow::removeZone(const QString& entry)
{
    editZones([&entry](QStringList& z) { z.removeAll(entry); });
}

void TaskbarWindow::moveZone(const QString& entry, int by)
{
    editZones([&entry, by](QStringList& z) {
        const qsizetype at = z.indexOf(entry), to = at + by;
        if (at >= 0 && to >= 0 && to < z.size())
            z.move(at, to);
    });
}

// Столбики городов в часах (в координатах панели); пусто — городов нет или на них не хватило места
QList<QRectF> TaskbarWindow::clockCityRects(int* item) const
{
    for (const Cell& c : m_layout.cells)
    {
        if (c.item < 0 || c.item >= m_items.size() || m_items[c.item].widgetId != QLatin1String("clock"))
            continue;
        const int own = clockOwnW(m_items[c.item].span);
        if (clockBaseW(m_state, m_items[c.item].span, c.rect.width()) <= own)
            return {};
        if (item)
            *item = c.item;
        QList<QRectF> out;
        qreal x = c.rect.left() + own;
        for (const ZoneCol& z : zoneCols(m_state))
        {
            out << QRectF(x, c.rect.top(), ClockSep + z.w, c.rect.height());
            x += ClockSep + z.w;
        }
        return out;
    }
    return {};
}

int TaskbarWindow::clockCityAt(const QPoint& pos) const
{
    const QList<QRectF> rs = clockCityRects();
    for (int i = 0; i < rs.size(); ++i)
        if (rs[i].contains(pos))
            return i;
    return -1;
}

// Город тянут вбок — меняется местами с соседом; рывок вверх — обычное перетаскивание островка. true — движение съедено
bool TaskbarWindow::cityPull(const QPoint& pos)
{
    if (m_city < 0)
        return false;
    const int dx = pos.x() - m_pressPos.x(), dy = pos.y() - m_pressPos.y();
    // Вверх или мимо городов — человек несёт островок, а не меняет города местами
    constexpr int Leave = 16;
    const QList<QRectF> all = clockCityRects();
    const bool off = !all.isEmpty() && (pos.x() < all.first().left() - Leave || pos.x() > all.last().right() + Leave);
    if (-dy > TaskbarFree::DetachUp || off)
    {
        if (m_cityMoved)
            m_state.zones = m_cityOrder;
        m_city = -1;
        m_cityMoved = false;
        return false;
    }
    if (!m_cityMoved && qAbs(dx) >= 6)
    {
        m_cityMoved = true;
        m_cityOrder = m_state.zones;
        hideTip();
        setCursor(Qt::SizeHorCursor);
        update();
    }
    if (!m_cityMoved)
        return true;
    // Граница обмена вправо — по широкому из двух столбиков, влево — по узкому. Условия не должны выполняться вместе:
    // иначе города меняются без конца. Число обменов ограничено на случай ошибки: зависнуть панель не может
    bool again = true;
    for (int left = static_cast<int>(m_state.zones.size()); again && left > 0; --left)
    {
        again = false;
        const QList<QRectF> rs = clockCityRects();
        if (m_city >= rs.size() || rs.size() != m_state.zones.size())
            break;
        if (m_city + 1 < rs.size() && pos.x() >= rs[m_city].left() + qMax(rs[m_city].width(), rs[m_city + 1].width()))
        {
            m_state.zones.move(m_city, m_city + 1);
            ++m_city;
            again = true;
        }
        else if (m_city > 0 && pos.x() < rs[m_city - 1].left() + qMin(rs[m_city].width(), rs[m_city - 1].width()))
        {
            m_state.zones.move(m_city, m_city - 1);
            --m_city;
            again = true;
        }
    }
    update();
    return true;
}

// Отпустили: true — город переставляли, это не щелчок
bool TaskbarWindow::cityDrop()
{
    const bool moved = m_city >= 0 && m_cityMoved;
    m_city = -1;
    m_cityMoved = false;
    if (!moved)
        return false;
    m_handCursor = m_gripCursor = false;
    unsetCursor();
    if (const QStringList order = m_state.zones; order != Settings::get().clockZones)
        editZones([&order](QStringList& z) {
            if (QSet<QString>(z.cbegin(), z.cend()) == QSet<QString>(order.cbegin(), order.cend())) // список успели изменить — порядок не навязываем
                z = order;
        });
    update();
    return true;
}

void TaskbarWindow::addZoneItems(PanelMenu& m, int city)
{
    if (city >= 0 && city < m_state.zones.size() && m_state.zones.size() > 1) // правый клик по самому городу
    {
        const QString entry = m_state.zones[city], name = Cities::title(entry);
        if (city > 0)
            connect(m.addAction(TXT("«%1» — левее").arg(name)), &QAction::triggered, this, [this, entry] { moveZone(entry, -1); });
        if (city + 1 < m_state.zones.size())
            connect(m.addAction(TXT("«%1» — правее").arg(name)), &QAction::triggered, this, [this, entry] { moveZone(entry, 1); });
        m.addSeparator();
    }
    connect(m.addAction(TXT("Города…")), &QAction::triggered, this, [] { openSettingsAt(QStringLiteral("taskbar.zones")); });
    for (const QString& entry : std::as_const(m_state.zones))
        connect(m.addAction(TXT("Убрать «%1»").arg(Cities::title(entry))), &QAction::triggered, this, [this, entry] { removeZone(entry); });
}

// ---------- «Заметки» ----------

void TaskbarWindow::takeNotes(State& s, const Notes::Data& d)
{
    s.notesOk = d.ok;
    s.notesOpen = d.open();
    s.notesTop.clear();
    for (const Notes::Task& t : d.tasks)
        if (!t.done && s.notesTop.size() < 5)
            s.notesTop << t.text.simplified();
}

void TaskbarWindow::pollNotes()
{
    if (m_preview)
        return;
    takeNotes(m_state, Notes::load());
    updateItem(QStringLiteral("notes"));
}

// Файл читается и отслеживается, только пока островок стоит на панели
void TaskbarWindow::syncNotes()
{
    const bool want = !m_preview && hasWidget(QStringLiteral("notes"));
    if (want && !m_notesWatch)
    {
        m_notesWatch = new Notes::Watcher(this);
        connect(m_notesWatch, &Notes::Watcher::changed, this, &TaskbarWindow::pollNotes);
        pollNotes();
    }
    else if (!want && m_notesWatch)
    {
        delete m_notesWatch;
        m_notesWatch = nullptr;
    }
}

QString TaskbarWindow::notesTip() const
{
    if (!m_state.notesOk)
        return TXT("Не удалось прочитать заметки — изменения не сохраняются");
    QStringList lines{TXT("Заметки") + QStringLiteral(" · ") + (m_state.notesOpen > 0 ? TXT("Дел: %1").arg(m_state.notesOpen) : TXT("Нет дел"))};
    for (const QString& t : m_state.notesTop)
        lines << QStringLiteral("• ") + (t.size() > 60 ? t.left(59) + QChar(0x2026) : t);
    return lines.join(QLatin1Char('\n'));
}

void TaskbarWindow::openNotes(int item, bool focusNew)
{
    if (m_preview || item < 0 || item >= m_items.size())
        return;
    const QRect isl = islandGlobalRect(item);
    if (isl.isNull())
        return;
    const QString id = m_items[item].instanceId;
    if (auto* cur = qobject_cast<NotesFlyout*>(Flyout::current()); cur && cur->triggerId() == id)
    {
        if (focusNew)
            cur->focusNew();
        else
            cur->closeAnimated();
        return;
    }
    hideTip();
    auto* fly = new NotesFlyout(flyLook());
    fly->setTrigger(id, isl);
    fly->popup(isl);
    if (focusNew)
        fly->focusNew();
}

void TaskbarWindow::addNotesItems(PanelMenu& m, int item)
{
    const QString id = m_items[item].instanceId;
    // Окошко — после того, как меню закроется
    const auto open = [this, id](bool focusNew) {
        QTimer::singleShot(0, this, [this, id, focusNew] {
            for (int i = 0; i < m_items.size(); ++i)
                if (m_items[i].instanceId == id)
                    return openNotes(i, focusNew);
        });
    };
    connect(m.addAction(TXT("Новое дело")), &QAction::triggered, this, [open] { open(true); });
    connect(m.addAction(TXT("Открыть заметки")), &QAction::triggered, this, [open] { open(false); });
}

// Снимок окошка заметок: задачи и текст выдуманные, настоящий файл не читается
QImage TaskbarWindow::notesListShot(int tab, bool undo)
{
    Notes::Data d;
    d.note = TXT("Купить кофе") + QStringLiteral("\n\n") + TXT("Отправить смету");
    const auto add = [&d](const QString& text, bool done) { d.tasks.append({QString::number(d.tasks.size()), text, done}); };
    add(TXT("Отправить смету"), false);
    add(TXT("Купить кофе"), false);
    add(QStringLiteral("Render final_v3, 4K, ProRes 4444 — client review on Friday"), false);
    add(QStringLiteral("Backup project files"), true);
    add(QStringLiteral("Call the studio"), true);
    NotesFlyout f(m_look, true);
    return f.snapshot(d, tab, undo);
}

// ---------- «Электричество» ----------

// Островок есть — показания раз в 2 с. Включён только виджет в меню — раз в 5 минут расход записывает отдельный
// короткий процесс: библиотека видеокарты занимает 20 МБ и, раз загрузившись, из памяти не уходит
void TaskbarWindow::syncEnergy()
{
    const bool isle = hasWidget(QStringLiteral("energy"));
    if (!m_preview)
        Energy::setRemote(!isle); // островок виден всегда — ему датчики нужны под рукой
    if (m_preview || (!isle && Settings::get().widgetCfg(QStringLiteral("energy")).mode == 0))
    {
        delete m_energyTimer;
        m_energyTimer = nullptr;
        return;
    }
    if (!m_energyTimer)
    {
        m_energyTimer = new QTimer(this);
        connect(m_energyTimer, &QTimer::timeout, this, &TaskbarWindow::tickEnergy);
        if (isle)
            Energy::ready(); // датчики подключаются в фоне
        m_energyTimer->start(500);
    }
    else if (isle && m_energyTimer->interval() > 2000)
        m_energyTimer->start(500);
}

void TaskbarWindow::tickEnergy()
{
    if (!hasWidget(QStringLiteral("energy")))
    {
        m_energyTimer->setInterval(300000);
        WinShell::startSelf(QStringLiteral("--energy-record"));
        return;
    }
    if (!Energy::ready())
        return;
    if (m_energyTimer->interval() != 2000)
        m_energyTimer->setInterval(2000);
    m_state.energy = Energy::read();
    if (Energy::Day& d = m_state.energyDay; !d.at || m_state.energy.now.toMSecsSinceEpoch() - d.at >= 60000 || d.date != m_state.energy.now.date())
        d = Energy::record(m_state.energy);
    updateItem(QStringLiteral("energy"));
}

// ---------- самопроверка ----------

QStringList TaskbarWindow::selfTestIsles()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("островки: ") + what;
    };
    Settings& st = Settings::get();
    const Settings saved = st;
    const QList<TaskbarItem> savedItems = m_items;
    const State savedState = m_state;
    const Placement savedLayout = m_layout;

    check(Taskbar::kind(QStringLiteral("zones")) && Taskbar::kind(QStringLiteral("notes")), QStringLiteral("виды в реестре"));
    for (int n = 0; n < Taskbar::presetCount(); ++n)
        for (const TaskbarItem& it : Taskbar::preset(n))
            check(it.widgetId != QLatin1String("zones") && it.widgetId != QLatin1String("notes"), QStringLiteral("сами по себе на панель не встают"));

    // Дата в другом городе, полчаса, летнее время
    State s = m_state;
    const QTimeZone moscow("Europe/Moscow");
    s.now = QDateTime(QDate(2026, 1, 15), QTime(23, 30), moscow);
    s.zones = {QStringLiteral("Asia/Bangkok|Phuket"), QStringLiteral("Europe/Moscow"), QStringLiteral("America/Los_Angeles"), QStringLiteral("Asia/Kolkata")};
    QList<ZoneCol> c = zoneCols(s);
    check(c.size() == 4, QStringLiteral("четыре столбика"));
    if (c.size() == 4)
    {
        check(c[0].time == QLatin1String("03:30") && c[0].name == Cities::title(s.zones[0]) && c[0].day == Lang::locale().toString(QDate(2026, 1, 16), QStringLiteral("ddd")), QStringLiteral("там уже завтра: ") + c[0].time + c[0].day);
        check(c[1].time == QLatin1String("23:30") && c[1].day.isEmpty(), QStringLiteral("тот же день — без пометки"));
        check(c[3].time == QLatin1String("02:00"), QStringLiteral("полчаса: ") + c[3].time);
    }
    s.now = QDateTime(QDate(2026, 1, 15), QTime(2, 0), moscow);
    s.zones = {QStringLiteral("America/Los_Angeles")};
    c = zoneCols(s);
    check(c.size() == 1 && c[0].time == QLatin1String("15:00") && c[0].day == Lang::locale().toString(QDate(2026, 1, 14), QStringLiteral("ddd")), QStringLiteral("там ещё вчера"));
    s.zones = {QStringLiteral("Europe/London")};
    s.now = QDateTime(QDate(2026, 1, 15), QTime(12, 0), moscow);
    const QString winter = zoneCols(s).value(0).time;
    s.now = QDateTime(QDate(2026, 7, 15), QTime(12, 0), moscow);
    check(winter == QLatin1String("09:00") && zoneCols(s).value(0).time == QLatin1String("10:00"), QStringLiteral("летнее время Лондона"));
    const QDateTime noon(QDate(2026, 12, 23), QTime(12, 0), QTimeZone("Asia/Bangkok"));
    check(zoneLine(QStringLiteral("Europe/Moscow"), noon).endsWith(TXT("на %1 меньше").arg(TXT("%1 ч").arg(4))), QStringLiteral("подсказка: ") + zoneLine(QStringLiteral("Europe/Moscow"), noon));
    check(zoneLine(QStringLiteral("Asia/Kolkata"), noon).endsWith(TXT("на %1 меньше").arg(TXT("%1 ч").arg(1) + QLatin1Char(' ') + TXT("%1 мин").arg(30))), QStringLiteral("подсказка с полчаса"));
    check(zoneLine(QStringLiteral("Asia/Bangkok"), noon).endsWith(TXT("время как у вас")), QStringLiteral("тот же пояс"));

    s.zones = {QStringLiteral("Asia/Kamchatka")};
    s.now = QDateTime(QDate(2026, 12, 23), QTime(23, 30), QTimeZone("Asia/Bangkok"));
    check(zoneCols(s).value(0).name == Cities::title(s.zones[0]), QStringLiteral("длинное название целиком, даже когда там завтра"));

    // Ширина не меняется от минуты к минуте
    s.zones = {QStringLiteral("Asia/Bangkok|Phuket"), QStringLiteral("Europe/Moscow")};
    s.now = QDateTime(QDate(2026, 7, 15), QTime(11, 11), moscow);
    const int narrow = zonesWidth(s);
    s.now = QDateTime(QDate(2026, 7, 15), QTime(10, 0), moscow);
    check(zonesWidth(s) == narrow && narrow > ZoneEmptyW, QStringLiteral("ширина прыгает по минутам"));
    s.zones.clear();
    check(zonesWidth(s) == ZoneEmptyW, QStringLiteral("без городов — значок"));

    // Раскладка: оба островка на настоящих ширинах, три режима, ничего не перекрывается и не уходит за край
    m_items = Taskbar::preset(1);
    for (TaskbarItem& it : m_items) // система и часы — у правого края, как обычно у человека
        if (it.widgetId != QLatin1String("start") && it.widgetId != QLatin1String("apps"))
            it.edge = 2;
    m_items.insert(m_items.size() - 1, {QStringLiteral("zones"), QStringLiteral("zones"), 1, 2, -1});
    m_items.insert(m_items.size() - 1, {QStringLiteral("notes"), QStringLiteral("notes"), 3, 2, -1});
    State d = demoState();
    d.zones = {QStringLiteral("Asia/Bangkok|Phuket"), QStringLiteral("Europe/Moscow"), QStringLiteral("Asia/Dubai"), QStringLiteral("America/New_York")};
    for (int mode = 0; mode < 3; ++mode)
        for (const int w : {1600, 2560, 3440})
        {
            st.taskbarMode = mode;
            const Placement pl = computeLayout(d, w, true);
            int seen = 0;
            for (int i = 0; i < pl.cells.size(); ++i)
            {
                const Cell& a = pl.cells[i];
                const QString id = m_items[a.item].widgetId;
                if (id == QLatin1String("zones") || id == QLatin1String("notes"))
                    seen += a.rect.width() > 0;
                if (id == QLatin1String("zones")) // на узком экране города уступают место по одному
                    check(w > 1600 ? a.rect.width() == zonesWidth(d) : a.rect.width() >= zonesWidth(d, 1) && a.rect.width() <= zonesWidth(d),
                          QStringLiteral("ширина городов %1 px: %2").arg(w).arg(a.rect.width()));
                for (int j = i + 1; j < pl.cells.size(); ++j)
                    check(a.rect.width() <= 0 || pl.cells[j].rect.width() <= 0 || !a.rect.intersects(pl.cells[j].rect),
                          QStringLiteral("перекрытие %1 px, режим %2").arg(w).arg(mode));
                check(a.rect.width() <= 0 || (a.rect.left() >= 0 && a.rect.right() < w), QStringLiteral("за краем %1 px, режим %2").arg(w).arg(mode));
            }
            check(seen == 2, QStringLiteral("островков не видно: %1 px, режим %2").arg(w).arg(mode));
        }

    // Города в часах: отдельного островка нет — часы шире ровно на столбики, есть — города не повторяются; в тесноте часы остаются
    {
        const auto clockW = [this](const Placement& pl) {
            for (const Cell& cell : pl.cells)
                if (m_items[cell.item].widgetId == QLatin1String("clock"))
                    return cell.rect.width();
            return 0;
        };
        st.taskbarMode = 0;
        const int own = clockW(computeLayout(d, 3440, true));
        m_items.removeIf([](const TaskbarItem& it) { return it.widgetId == QLatin1String("zones"); });
        d.zones = {QStringLiteral("Europe/Moscow")};
        const Placement pl = computeLayout(d, 3440, true);
        const int with = clockW(pl);
        check(own > 0 && clockZonesW(d) > 0 && with == own + clockZonesW(d), QStringLiteral("часы с городом: %1 вместо %2 + %3").arg(with).arg(own).arg(clockZonesW(d)));
        const int span = 2, base = clockOwnW(span);
        check(clockBaseW(d, span, base + clockZonesW(d) + 40) == base + clockZonesW(d) && clockBaseW(d, span, base) == base, QStringLiteral("часы: место под город"));
        // Перестановка мышью: узкий и широкий город меняются один раз и обратно, без дрожания
        d.zones = {QStringLiteral("Europe/Moscow"), QStringLiteral("Asia/Yekaterinburg|Chelyabinsk")};
        m_state = d;
        m_layout = computeLayout(d, 3440, true);
        const QList<QRectF> rs = clockCityRects();
        check(rs.size() == 2 && clockCityAt(rs.value(1).center().toPoint()) == 1 && clockCityAt(rs.value(0).topLeft().toPoint() - QPoint(8, 0)) == -1, QStringLiteral("город под курсором"));
        if (rs.size() == 2)
        {
            m_pressPos = rs[0].center().toPoint();
            m_city = 0;
            m_cityMoved = false;
            const int y = m_pressPos.y();
            check(cityPull(m_pressPos + QPoint(3, 0)) && !m_cityMoved && m_state.zones == d.zones, QStringLiteral("дрогнула рука — города на месте"));
            const QPoint edge(qFloor(rs[1].right()) - 2, y);
            cityPull(edge);
            const QStringList swapped{d.zones[1], d.zones[0]};
            check(m_state.zones == swapped && m_city == 1, QStringLiteral("города поменялись"));
            cityPull(edge + QPoint(1, 0));
            check(m_state.zones == swapped, QStringLiteral("обмен не дрожит"));
            cityPull(QPoint(qCeil(rs[0].left()) + 2, y));
            check(m_state.zones == d.zones && m_city == 0, QStringLiteral("города вернулись"));
            // Каждый пиксель туда и обратно, тянем и узкий, и широкий: порядок меняется ровно раз и на месте не дрожит
            for (int start = 0; start < 2; ++start)
            {
                m_state.zones = d.zones;
                m_city = start;
                m_cityMoved = false;
                m_pressPos = rs[start].center().toPoint();
                const int x0 = qCeil(rs[0].left()), x1 = qFloor(rs[1].right()) - 1;
                int swaps = 0, shaky = 0;
                const auto step = [&](int x) {
                    const QStringList before = m_state.zones;
                    cityPull(QPoint(x, y));
                    const QStringList once = m_state.zones;
                    cityPull(QPoint(x, y));
                    swaps += once != before;
                    shaky += once != m_state.zones;
                };
                cityPull(m_pressPos + QPoint(start ? -7 : 7, 0));
                for (int x = m_pressPos.x(); start ? x >= x0 : x <= x1; x += start ? -1 : 1)
                    step(x);
                check(swaps == 1 && !shaky && m_city == 1 - start, QStringLiteral("тянем город %1: обменов %2, дрожи %3").arg(start).arg(swaps).arg(shaky));
                for (int x = start ? x0 : x1; start ? x <= x1 : x >= x0; x += start ? 1 : -1)
                    step(x);
                check(swaps == 2 && !shaky && m_state.zones == d.zones, QStringLiteral("обратно город %1: обменов %2, дрожи %3").arg(start).arg(swaps).arg(shaky));
            }
            m_pressPos = rs[0].center().toPoint();
            m_city = 0;
            m_cityMoved = false;
            check(!cityPull(m_pressPos - QPoint(0, 40)) && m_city == -1, QStringLiteral("рывок вверх — перенос островка"));
            // Унесли в сторону от городов: порядок прежний, дальше едет островок
            m_city = 0;
            cityPull(QPoint(qFloor(rs[1].right()) - 2, y));
            check(m_state.zones != d.zones && !cityPull(QPoint(qCeil(rs[1].right()) + 40, y)) && m_city == -1 && m_state.zones == d.zones,
                  QStringLiteral("мимо городов — перенос островка, порядок прежний"));
            unsetCursor();
        }
        d.zones.clear();
        check(clockZonesW(d) == 0 && clockW(computeLayout(d, 3440, true)) == own, QStringLiteral("часы без городов — прежние"));
    }

    // Сводка заметок для островка
    Notes::Data n;
    n.tasks = {{QStringLiteral("1"), QStringLiteral("done"), true}, {QStringLiteral("2"), QStringLiteral("a\nb"), false}, {QStringLiteral("3"), QStringLiteral("c"), false}};
    takeNotes(s, n);
    check(s.notesOk && s.notesOpen == 2 && s.notesTop == QStringList({QStringLiteral("a b"), QStringLiteral("c")}), QStringLiteral("сводка заметок"));

    st = saved;
    m_items = savedItems;
    m_state = savedState;
    m_layout = savedLayout;
    return bad;
}
