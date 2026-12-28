// Панель: острова под программу и «Следующая встреча»
#include "TaskbarWindow.h"

#include "AudioControl.h"
#include "CalendarFeed.h"
#include "Config.h"
#include "FlyoutCalendar.h"
#include "Glyphs.h"
#include "GroupStack.h"
#include "Lang.h"
#include "PanelMenu.h"
#include "PanelText.h"
#include "RecentProjects.h"
#include "Settings.h"
#include "Shell.h"
#include "SysControl.h"
#include "TaskbarModel.h"
#include "Theme.h"

#include <windows.h>
#include <objbase.h>

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QPainter>
#include <QPainterPath>
#include <QScopedValueRollback>
#include <QTimer>
#include <algorithm>

namespace
{
constexpr char MeetId[] = "~meet";
constexpr char PlanId[] = "~plan";
constexpr int CellH = 40, IconBox = 24, Btn = 32, Gap = 8, TextMax = 190, JoinH = 28;
constexpr int CtxPollMs = 2000, MeetPollMs = 15 * 60000, MeetRetryMs = 3 * 60000;

struct CtxKind
{
    int bit;
    const char* id;
};
// Порядок — слева направо
constexpr CtxKind Kinds[] = {{TaskbarWindow::CtxVram, "~appvram"}, {TaskbarWindow::CtxProject, "~appproject"}, {TaskbarWindow::CtxMic, "~appmic"}, {TaskbarWindow::CtxOutput, "~appoutput"}};

// В переводах «войти» в созвон и «войти» в учётную запись — разные слова, поэтому у ключа есть пометка
QString joinText() { return TXT("Войти|созвон").section(QLatin1Char('|'), 0, 0); }

int bitOf(const QString& id)
{
    for (const CtxKind& k : Kinds)
        if (id == QLatin1String(k.id))
            return k.bit;
    return 0;
}

QString kindTitle(int bit)
{
    switch (bit)
    {
    case TaskbarWindow::CtxVram: return TXT("Видеопамять");
    case TaskbarWindow::CtxProject: return TXT("Последний проект");
    case TaskbarWindow::CtxMic: return TXT("Микрофон");
    default: return TXT("Вывод звука");
    }
}

void plate(QPainter& p, const QRectF& r)
{
    QColor c = Theme::TextColor.color();
    c.setAlpha(22);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRoundedRect(r, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
}

void paintCamera(QPainter& p, const QPointF& c, const QColor& ink)
{
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(c.x() - 9, c.y() - 5.5, 12, 11), 2.5, 2.5);
    p.drawPolygon(QPolygonF{c + QPointF(3, -1.5), c + QPointF(8.5, -4.5), c + QPointF(8.5, 4.5), c + QPointF(3, 1.5)});
}

void paintCalendar(QPainter& p, const QPointF& c, const QColor& ink)
{
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(c.x() - 7.5, c.y() - 6.5, 15, 14), 2.5, 2.5);
    p.drawLine(c + QPointF(-7.5, -2.5), c + QPointF(7.5, -2.5));
    p.drawLine(c + QPointF(-3.5, -8.5), c + QPointF(-3.5, -5.5));
    p.drawLine(c + QPointF(3.5, -8.5), c + QPointF(3.5, -5.5));
}
}

// ---------- острова под программу ----------

QString TaskbarWindow::ctxKeyOf(const QString& exe, const QString& aumid)
{
    const QString name = exe.section(QLatin1Char('\\'), -1).toLower();
    // У программ из Store окно держит общий процесс — различаем их по имени пакета
    if (name.isEmpty() || name == QLatin1String("applicationframehost.exe"))
        return aumid.isEmpty() ? QString() : QStringLiteral("id:") + aumid.toLower();
    return name;
}

// Меню значка в трее открывает невидимое служебное окно программы. Впереди при этом та же программа, что и была:
// окно, которого нет на панели, острова не меняет; рабочий стол — убирает
quintptr TaskbarWindow::ctxFront(quintptr front, bool listed, bool desktop, quintptr prev)
{
    return listed || desktop ? front : prev;
}

QStringList TaskbarWindow::ctxWanted() const
{
    QStringList out;
    if (!Settings::get().taskbarAppIslands || !overlaysAllowed())
        return out;
    const CtxUi& u = m_ctx;
    for (const CtxKind& k : Kinds)
        if ((u.mask & k.bit) && (k.bit != CtxProject || !u.project.isEmpty()) && (k.bit != CtxMic || !u.mic.isEmpty()) && (k.bit != CtxOutput || !u.output.isEmpty()))
            out.append(QLatin1String(k.id));
    return out;
}

bool TaskbarWindow::ctxVramWanted() const { return !m_preview && Settings::get().taskbarAppIslands && (m_ctx.mask & CtxVram); }

// Впереди другая программа — её острова вместо прежних. Рабочий стол и окна без программы — без островов
void TaskbarWindow::syncContextApp()
{
    if (m_preview)
        return;
    CtxUi& u = m_ctx;
    const HWND front = m_lastForeground ? GetAncestor(reinterpret_cast<HWND>(m_lastForeground), GA_ROOTOWNER) : nullptr;
    wchar_t cls[32] = {};
    if (front)
        GetClassNameW(front, cls, 32);
    const bool desktop = wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0;
    const quintptr w = ctxFront(reinterpret_cast<quintptr>(front), front && m_known.contains(reinterpret_cast<quintptr>(front)), desktop, u.window);
    const HWND root = reinterpret_cast<HWND>(w);
    const bool live = root && m_known.contains(w) && !IsIconic(root); // прежнее окно могли закрыть или свернуть
    const WinInfo inf = live ? m_winInfo.value(w) : WinInfo();
    const QString key = live ? ctxKeyOf(inf.exe, inf.aumid) : QString();
    const int mask = key.isEmpty() || !Settings::get().taskbarAppIslands ? 0 : Settings::get().taskbarAppItems.value(key);
    u.window = w;
    if (key == u.key && mask == u.mask)
        return;
    const QStringList was = ctxWanted();
    const bool vram = ctxVramWanted();
    u.key = key;
    u.exe = inf.exe;
    u.mask = mask;
    if (!u.timer)
    {
        u.timer = new QTimer(this);
        u.timer->setInterval(CtxPollMs);
        connect(u.timer, &QTimer::timeout, this, &TaskbarWindow::pollContextApp);
    }
    if (mask & (CtxProject | CtxMic | CtxOutput))
        u.timer->start();
    else
        u.timer->stop();
    if (mask & CtxProject)
        RecentProjects::refresh();
    readContextApp();
    if (vram != ctxVramWanted())
        syncStats();
    if (const QStringList is = ctxWanted(); was != is)
        waitRelayout(is.size() >= was.size());
}

// Значения островов; звук спрашиваем в фоне — драйвер может отвечать долго
void TaskbarWindow::readContextApp()
{
    CtxUi& u = m_ctx;
    u.project.clear();
    u.projectPath.clear();
    if (u.mask & CtxProject)
    {
        wchar_t buf[512] = {};
        const int n = GetWindowTextW(reinterpret_cast<HWND>(u.window), buf, 512);
        const QString caption = QString::fromWCharArray(buf, qMax(0, n));
        // Открытый сейчас проект предлагать незачем — показываем предыдущий
        for (const RecentProjects::Project& p : RecentProjects::forProgram(u.exe, 5))
            if (!caption.contains(p.name, Qt::CaseInsensitive))
            {
                u.project = p.name;
                u.projectPath = p.path;
                break;
            }
    }
    if (!(u.mask & (CtxMic | CtxOutput)) || u.busy)
        return;
    struct Sound
    {
        QString mic, output;
        bool mute = false, screen = false;
    };
    u.busy = true;
    SysControl::runAsync<Sound>(this, [mask = u.mask] {
        Sound s;
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (mask & CtxMic)
        {
            s.mic = Audio::micName();
            s.mute = !s.mic.isEmpty() && Audio::micMuted();
        }
        if (mask & CtxOutput)
        {
            const QList<Audio::Device> devs = Audio::outputs();
            const QStringList names = Audio::shortNames(devs);
            for (int i = 0; i < devs.size(); ++i)
                if (devs[i].isDefault)
                    s.output = names.value(i);
        }
        if (SUCCEEDED(co))
            CoUninitialize();
        return s;
    }, [this](Sound s) {
        CtxUi& c = m_ctx;
        c.busy = false;
        const QStringList before = ctxWanted();
        const int width = ctxWidth();
        if (c.mask & CtxMic)
        {
            c.mic = s.mic;
            c.mute = s.mute;
        }
        if (c.mask & CtxOutput)
            c.output = s.output;
        const QStringList now = ctxWanted();
        if (before != now || (!now.isEmpty() && width != ctxWidth()))
            waitRelayout(now.size() >= before.size());
        for (const QString& id : now)
            updateItem(id);
    });
}

void TaskbarWindow::pollContextApp()
{
    if (m_fullscreen || !isVisible())
        return;
    const QStringList was = ctxWanted();
    const int width = ctxWidth();
    readContextApp();
    if (const QStringList is = ctxWanted(); was != is || width != ctxWidth())
        waitRelayout(is.size() >= was.size());
}

int TaskbarWindow::ctxWidth() const
{
    int w = 0;
    for (const QString& id : ctxWanted())
        w += ctxSize(id, false).width();
    return w;
}

std::pair<QString, QString> TaskbarWindow::ctxTexts(int bit) const
{
    const CtxUi& u = m_ctx;
    switch (bit)
    {
    case CtxVram:
        return {TXT("Видеопамять"), m_state.vramUsed < 0 ? QStringLiteral("—") : TXT("%1 из %2 ГБ").arg(Lang::locale().toString(m_state.vramUsed, 'f', 1), Lang::locale().toString(m_state.vramTotal, 'f', 0))};
    case CtxProject: return {TXT("Последний проект"), u.project};
    case CtxMic: return {TXT("Микрофон"), u.mute ? TXT("выключен") : TXT("включён")};
    default: return {TXT("Вывод"), u.output};
    }
}

QSize TaskbarWindow::ctxSize(const QString& id, bool compact) const
{
    const int bit = bitOf(id);
    const QFontMetrics top(textFont(Theme::Scale::FontSmall, true)), low(numFont(Theme::Scale::FontCaption, false));
    const bool button = bit == CtxMic || bit == CtxOutput;
    if (compact || TaskbarSide::on())
        return {button ? Btn + 4 : bit == CtxProject ? IconBox + 8 : 8 + low.horizontalAdvance(QStringLiteral("88,8")), CellH};
    const auto [a, b] = ctxTexts(bit);
    // Числа и слова меняются на ходу — место под самые широкие, чтобы соседи не ездили
    int sub = low.horizontalAdvance(b);
    if (bit == CtxVram)
        sub = low.horizontalAdvance(TXT("%1 из %2 ГБ").arg(QStringLiteral("88,8"), QStringLiteral("88")));
    else if (bit == CtxMic)
        sub = qMax(low.horizontalAdvance(TXT("выключен")), low.horizontalAdvance(TXT("включён")));
    const int text = qMin(TextMax, qMax(top.horizontalAdvance(a), sub) + 2);
    return {8 + text + (button ? Gap + Btn + 2 : 8), CellH};
}

void TaskbarWindow::paintCtx(QPainter& p, const QString& id, const QRectF& r, const QColor& meta, const QColor& bg) const
{
    const int bit = bitOf(id);
    const bool button = bit == CtxMic || bit == CtxOutput, full = !TaskbarSide::standing && r.width() >= ctxSize(id, false).width() - 4;
    const auto [a, b] = ctxTexts(bit);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF box(full ? r.right() - 2 - Btn : r.center().x() - Btn / 2.0, r.center().y() - Btn / 2.0, Btn, Btn);
    if (full)
        twoLines(p, QRectF(r.left() + 8, r.top(), (button ? box.left() - Gap : r.right() - 8) - r.left() - 8, r.height()), textFont(Theme::Scale::FontSmall, true),
                 numFont(Theme::Scale::FontCaption, false), a, b, meta);
    if (button)
    {
        plate(p, box);
        if (bit == CtxMic)
            micGlyph(p, box.center(), Theme::TextColor.color(), bg, m_ctx.mute);
        else
            Glyphs::draw(p, Glyphs::Kind::Volume, QRectF(box.center().x() - 9, box.center().y() - 9, 18, 18), Theme::TextColor.color(), bg);
    }
    else if (!full && bit == CtxProject)
        Glyphs::draw(p, Glyphs::Kind::Folder, QRectF(r.center().x() - 10, r.center().y() - 10, 20, 20), Theme::TextColor.color(), bg);
    else if (!full)
    {
        p.setFont(numFont(Theme::Scale::FontSmall));
        p.setPen(Theme::TextColor.color());
        p.drawText(r, Qt::AlignCenter, m_state.vramUsed < 0 ? QStringLiteral("—") : Lang::locale().toString(m_state.vramUsed, 'f', 1));
    }
    p.restore();
}

QString TaskbarWindow::ctxTip(const QString& id) const
{
    switch (bitOf(id))
    {
    case CtxVram: return TXT("Занято видеопамяти · нажмите, чтобы открыть монитор");
    case CtxProject: return TXT("Открыть проект") + QLatin1Char('\n') + QDir::toNativeSeparators(m_ctx.projectPath);
    case CtxMic: return m_ctx.mic + QLatin1Char('\n') + (m_ctx.mute ? TXT("Нажмите, чтобы включить микрофон") : TXT("Нажмите, чтобы выключить микрофон"));
    case CtxOutput: return TXT("Нажмите, чтобы выбрать, куда выводить звук");
    default: return {};
    }
}

void TaskbarWindow::ctxClick(const QString& id, int globalX)
{
    if (m_preview)
        return;
    switch (bitOf(id))
    {
    case CtxVram:
        for (int i = 0; i < m_items.size(); ++i)
            if (m_items[i].widgetId == id)
                openMonitor(i, QStringLiteral("vram")); // та же нагрузка, что в островке «Монитор»; Диспетчер задач — правым кликом
        break;
    case CtxProject:
        for (const RecentProjects::Project& p : RecentProjects::forProgram(m_ctx.exe, 5))
            if (p.path == m_ctx.projectPath)
            {
                RecentProjects::open(p);
                break;
            }
        break;
    case CtxMic:
        Audio::setMicMuted(!Audio::micMuted());
        m_ctx.mute = Audio::micMuted();
        updateItem(id);
        break;
    case CtxOutput:
    {
        hideTip();
        const QList<Audio::Device> devs = Audio::outputs();
        const QStringList names = Audio::shortNames(devs);
        PanelMenu m(flyLook(), this);
        for (int i = 0; i < devs.size(); ++i)
        {
            QAction* act = m.addAction(QString(names.value(i)).replace(QLatin1Char('&'), QLatin1String("&&")));
            act->setCheckable(true);
            act->setChecked(devs[i].isDefault);
            connect(act, &QAction::triggered, this, [this, dev = devs[i].id] {
                Audio::setDefault(dev);
                pollSound();
                readContextApp();
            });
        }
        if (!m.isEmpty())
            execMenu(m, globalX);
        break;
    }
    default: break;
    }
}

void TaskbarWindow::setCtxBit(const QString& key, int bit, bool on)
{
    if (key.isEmpty())
        return;
    {
        FileLock lock;
        Settings& st = Settings::get();
        st.load();
        const int mask = on ? st.taskbarAppItems.value(key) | bit : st.taskbarAppItems.value(key) & ~bit;
        if (mask)
            st.taskbarAppItems.insert(key, mask);
        else
            st.taskbarAppItems.remove(key);
        if (on)
            st.taskbarAppIslands = true; // выбрали остров — значит, функция нужна
        st.save();
    }
    tellOthers();
    reloadSettings();
}

// Подменю программы: галочки островов, которые стоят, пока она впереди
void TaskbarWindow::fillCtxMenu(PanelMenu& m, const QString& key, const QString& exe)
{
    if (key.isEmpty())
        return;
    QMenu* sub = m.addMenu(TXT("Острова для этой программы"));
    const int mask = Settings::get().taskbarAppIslands ? Settings::get().taskbarAppItems.value(key) : 0;
    for (const CtxKind& k : Kinds)
    {
        if (k.bit == CtxProject && RecentProjects::appOf(exe) == RecentProjects::App::None)
            continue; // недавние проекты знаем только у Unreal и After Effects
        QAction* act = sub->addAction(kindTitle(k.bit));
        act->setCheckable(true);
        act->setChecked(mask & k.bit);
        connect(act, &QAction::triggered, this, [this, key, bit = k.bit](bool on) { setCtxBit(key, bit, on); });
    }
}

void TaskbarWindow::ctxMenu(const QString& id, int globalX)
{
    hideTip();
    PanelMenu m(flyLook(), this);
    if (id == QLatin1String(PlanId))
    {
        // Пока меню открыто, островок не улетает: пункты работают с тем, по чему щёлкнули
        const Plans::Due d = m_plan.cur;
        connect(m.addAction(TXT("Готово")), &QAction::triggered, this, [this, d] { planDone(d); });
        connect(m.addAction(TXT("Через 10 мин")), &QAction::triggered, this, [this, d] { planSnooze(d, QDateTime::currentDateTime()); });
        const QScopedValueRollback<QString> open(m_menuFor, id);
        execMenu(m, globalX);
        return;
    }
    if (id == QLatin1String(MeetId))
        connect(m.addAction(TXT("Убрать")), &QAction::triggered, this, &TaskbarWindow::dropMeeting);
    else
        connect(m.addAction(TXT("Убрать для этой программы")), &QAction::triggered, this, [this, key = m_ctx.key, bit = bitOf(id)] { setCtxBit(key, bit, false); });
    execMenu(m, globalX);
}

// ---------- следующая встреча ----------

bool TaskbarWindow::meetWanted() const { return m_meet.on && overlaysAllowed(); }

void TaskbarWindow::syncMeetService()
{
    MeetUi& u = m_meet;
    const QString sealed = Settings::get().calendarLink;
    if (sealed == u.sealed)
        return;
    u.sealed = sealed;
    ++u.serial; // ответ на прежнюю ссылку больше не нужен
    u.list.clear();
    u.loaded = false;
    if (!u.tick)
    {
        u.tick = new QTimer(this);
        u.tick->setInterval(10000);
        connect(u.tick, &QTimer::timeout, this, &TaskbarWindow::tickMeeting);
        u.load = new QTimer(this);
        u.load->setSingleShot(true);
        connect(u.load, &QTimer::timeout, this, &TaskbarWindow::loadMeetings);
    }
    if (sealed.isEmpty())
    {
        u.tick->stop();
        u.load->stop();
    }
    else
    {
        u.tick->start();
        u.load->start(1500);
    }
    tickMeeting();
}

void TaskbarWindow::loadMeetings()
{
    MeetUi& u = m_meet;
    const QString link = CalendarFeed::open(u.sealed);
    if (link.isEmpty())
        return;
    const QDateTime now = QDateTime::currentDateTime();
    const auto read = [link, now] {
        const auto [from, to] = CalendarFeed::range(now);
        CalendarFeed::Result r = CalendarFeed::fetch(link, from, to);
        CalendarFeed::trim(r.meetings, now);
        return r;
    };
    SysControl::runAsync<CalendarFeed::Result>(this, read, [this, serial = u.serial](CalendarFeed::Result r) {
        MeetUi& c = m_meet;
        if (serial != c.serial)
            return;
        const bool ok = r.error == CalendarFeed::Error::None;
        if (ok)
        {
            c.list = r.meetings; // нет связи — живём с прежним списком
            c.loaded = true;
            if (auto* cal = qobject_cast<CalendarFlyout*>(Flyout::current()))
                cal->setMeetings(c.list);
        }
        else if (!c.failed)
            WinShell::log(QStringLiteral("календарь: не прочитан, причина %1").arg(static_cast<int>(r.error))); // ссылку в журнал не пишем
        c.failed = !ok;
        c.load->start(ok ? MeetPollMs : MeetRetryMs);
        tickMeeting();
    });
}

void TaskbarWindow::tickMeeting()
{
    MeetUi& u = m_meet;
    const QDateTime now = QDateTime::currentDateTime();
    const CalendarFeed::Meeting* m = CalendarFeed::next(u.list, now, u.dismissed);
    const bool was = meetWanted();
    const int width = meetSize(false).width();
    if (m)
    {
        u.cur = *m;
        u.when = CalendarFeed::whenText(*m, now);
    }
    u.on = m != nullptr;
    const bool is = meetWanted();
    if (was != is || (is && width != meetSize(false).width()))
        waitRelayout(is);
    if (is)
        updateItem(QLatin1String(MeetId));
}

void TaskbarWindow::dropMeeting()
{
    m_meet.dismissed.append(m_meet.cur.id);
    if (m_meet.dismissed.size() > 50)
        m_meet.dismissed.removeFirst();
    tickMeeting();
}

void TaskbarWindow::meetClick()
{
    if (m_preview || m_meet.cur.join.isEmpty())
        return; // ссылки нет — островок только напоминает
    QDesktopServices::openUrl(m_meet.cur.join);
    dropMeeting();
}

QString TaskbarWindow::meetTip() const
{
    const CalendarFeed::Meeting& m = m_meet.cur;
    QString s = m.title + QLatin1Char('\n') + m.start.toString(QStringLiteral("HH:mm"));
    if (m.end > m.start)
        s += QStringLiteral(" – ") + m.end.toString(QStringLiteral("HH:mm"));
    return m.join.isEmpty() ? s : s + QStringLiteral(" · ") + m.join.host(); // куда ведёт кнопка, видно до нажатия
}

QSize TaskbarWindow::meetSize(bool compact) const
{
    if (compact || TaskbarSide::on())
        return {IconBox + 8, CellH};
    const QFontMetrics top(textFont(Theme::Scale::FontSmall, true)), low(numFont(Theme::Scale::FontCaption, false));
    const int text = qMin(TextMax, qMax(top.horizontalAdvance(m_meet.cur.title), low.horizontalAdvance(m_meet.when)) + 2);
    const int join = m_meet.cur.join.isEmpty() ? 6 : Gap + top.horizontalAdvance(joinText()) + 24 + 2;
    return {4 + IconBox + Gap + text + join, CellH};
}

void TaskbarWindow::paintMeet(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QColor ink = Theme::TextColor.color();
    const bool call = !m_meet.cur.join.isEmpty(), full = !TaskbarSide::standing && r.width() >= meetSize(false).width() - 4;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF ic(full ? r.left() + 4 + IconBox / 2.0 : r.center().x(), r.center().y());
    call ? paintCamera(p, ic, ink) : paintCalendar(p, ic, ink);
    if (full)
    {
        const QFont f = textFont(Theme::Scale::FontSmall, true);
        const qreal bw = call ? QFontMetrics(f).horizontalAdvance(joinText()) + 24 : 0;
        const QRectF b(r.right() - 2 - bw, r.center().y() - JoinH / 2.0, bw, JoinH);
        const qreal x = r.left() + 4 + IconBox + Gap;
        twoLines(p, QRectF(x, r.top(), (call ? b.left() - Gap : r.right() - 6) - x, r.height()), f, numFont(Theme::Scale::FontCaption, false), m_meet.cur.title, m_meet.when, meta);
        if (call)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            p.drawRoundedRect(b, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
            p.setFont(f);
            p.setPen(Theme::Light ? QColor(Qt::white) : QColor(24, 25, 28));
            p.drawText(b, Qt::AlignCenter, joinText());
        }
    }
    p.restore();
}

// ---------- раскладка, снимки и проверка ----------

QStringList TaskbarWindow::contextIslands() const
{
    QStringList out = ctxWanted();
    if (meetWanted())
        out.append(QLatin1String(MeetId));
    if (planWanted())
        out.append(QLatin1String(PlanId));
    return out;
}

TaskbarWindow::Placement TaskbarWindow::contextLayout(Placement pl, int W) const
{
    for (const QString& id : contextIslands())
    {
        if (id == QLatin1String(PlanId))
            continue; // напоминание ставит planLayout — у часов, вместе с другими временными плашками
        const bool meet = id == QLatin1String(MeetId);
        pl = dockLayout(pl, W, phantomItem(id.toLatin1().constData()), (meet ? meetSize(false) : ctxSize(id, false)).width(), (meet ? meetSize(true) : ctxSize(id, true)).width());
    }
    return pl;
}

// Напоминание — у часов; тесно — уже: без «1 из 3», значком вместо «Через 10 мин», потом время под текстом.
// Свободного места нет нигде — слева от дока, соседи раздвигаются, в крайнем случае один колокольчик
TaskbarWindow::Placement TaskbarWindow::planLayout(Placement pl, int W) const
{
    const int item = phantomItem(PlanId);
    if (placeNearClock(pl, W, item, {planSize(0).width(), planSize(0, false).width(), planSize(1).width(), planSize(1, false, true).width()}))
        return pl;
    Placement wide = dockLayout(pl, W, item, planSize(0).width(), planSize(0).width());
    if (wide.islands.size() <= pl.islands.size())
        wide = dockLayout(pl, W, item, planSize(0, false).width(), planSize(0, false).width());
    return wide.islands.size() > pl.islands.size() ? wide : dockLayout(pl, W, item, planSize(1).width(), planSize(2).width());
}

void TaskbarWindow::setPreviewCtx(int mask)
{
    CtxUi& u = m_ctx;
    u.mask = mask;
    m_state.vramUsed = 8.1;
    m_state.vramTotal = 16;
    u.project = QStringLiteral("intro_v07.aep");
    u.mic = QStringLiteral("USB Microphone");
    u.output = QStringLiteral("Наушники");
}

void TaskbarWindow::setPreviewMeet(int kind)
{
    MeetUi& u = m_meet;
    u.on = kind > 0;
    u.cur.id = QStringLiteral("demo");
    u.cur.title = QStringLiteral("Созвон по ролику");
    u.cur.start = QDateTime(QDate(2026, 12, 23), QTime(15, 30));
    u.cur.end = u.cur.start.addSecs(1800);
    u.cur.join = kind == 1 ? QUrl(QStringLiteral("https://meet.google.com/abc-defg-hij")) : QUrl();
    u.when = CalendarFeed::whenText(u.cur, u.cur.start.addSecs(-8 * 60));
}

void TaskbarWindow::selfTestContext(QStringList& bad)
{
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("острова программы и встреча: ") + what;
    };
    check(ctxKeyOf(QStringLiteral("C:\\A\\AfterFX.exe"), {}) == QLatin1String("afterfx.exe") && ctxKeyOf(QStringLiteral("C:\\W\\ApplicationFrameHost.exe"), QStringLiteral("Pkg!App")) == QLatin1String("id:pkg!app")
              && ctxKeyOf({}, {}).isEmpty(), QStringLiteral("ключ программы"));
    check(ctxFront(2, false, false, 1) == 1 && ctxFront(0, false, false, 1) == 1, QStringLiteral("меню значка в трее убрало острова"));
    check(ctxFront(2, true, false, 1) == 2 && ctxFront(2, false, true, 1) == 2, QStringLiteral("другая программа или рабочий стол острова не сменили"));
    Settings& st = Settings::get();
    const int savedMode = st.taskbarMode;
    const bool savedOn = st.taskbarAppIslands;
    const QList<TaskbarItem> savedItems = m_items;
    const State savedState = m_state;
    const QSize savedSize = size();
    m_state = demoState();
    const auto snapshot = [this] {
        QHash<QString, QRect> out;
        for (const Cell& c : std::as_const(m_layout.cells))
            out.insert(m_items[c.item].instanceId, m_layout.islands[c.island].rect);
        return out;
    };
    for (int mode = 0; mode <= 2; ++mode)
        for (const int w : {1600, 2560, 3440})
        {
            st.taskbarMode = mode;
            st.taskbarAppIslands = true;
            QWidget::resize(w, height());
            m_islSnap.clear();
            m_ctx = CtxUi();
            m_meet = MeetUi();
            m_items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                         {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                         {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 1},
                                         {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true);
            relayout();
            const QString tag = QStringLiteral("режим %1, ширина %2: ").arg(mode).arg(w);
            const QHash<QString, QRect> before = snapshot();
            setPreviewCtx(CtxMic | CtxOutput);
            setPreviewMeet(1);
            relayout();
            const QHash<QString, QRect> now = snapshot();
            check(now.contains(QStringLiteral("~appmic")) && now.contains(QStringLiteral("~appoutput")) && now.contains(QLatin1String(MeetId)) && !now.contains(QStringLiteral("~appvram")), tag + QStringLiteral("состав островков"));
            check(now.value(QStringLiteral("ap")) == before.value(QStringLiteral("ap")), tag + QStringLiteral("док сдвинулся"));
            for (int i = 0; i < m_layout.islands.size(); ++i)
            {
                check(m_layout.islands[i].rect.left() >= 0 && m_layout.islands[i].rect.right() < w, tag + QStringLiteral("островок за краем"));
                for (int j = i + 1; j < m_layout.islands.size(); ++j)
                    check(!m_layout.islands[i].rect.intersects(m_layout.islands[j].rect), tag + QStringLiteral("островки перекрылись"));
            }
            for (const TaskbarItem& it : realItems())
                check(!it.widgetId.startsWith(QLatin1Char('~')), tag + QStringLiteral("временный островок ушёл на запись"));
            m_ctx.mic.clear();
            relayout();
            check(!snapshot().contains(QStringLiteral("~appmic")), tag + QStringLiteral("микрофона нет, а островок стоит"));
            dropOverlays();
            relayout();
            check(snapshot() == before, tag + QStringLiteral("при переносе групп не убраны"));
            releaseWaitHold();
            check(snapshot().contains(QLatin1String(MeetId)), tag + QStringLiteral("после переноса не вернулись"));
            m_ctx = CtxUi();
            m_meet = MeetUi();
            relayout();
            check(snapshot() == before, tag + QStringLiteral("ушли из программы, а панель другая"));
        }
    st.taskbarMode = savedMode;
    st.taskbarAppIslands = savedOn;
    m_items = savedItems;
    m_state = savedState;
    m_islSnap.clear();
    QWidget::resize(savedSize);
    relayout();
}
