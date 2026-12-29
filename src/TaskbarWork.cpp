// Панель: «Палитра» из скопированных цветов и «Вернуться к делу»
#include "TaskbarWindow.h"

#include "Lang.h"
#include "PanelMenu.h"
#include "PanelText.h"
#include "Settings.h"
#include "Shell.h"
#include "TaskbarModel.h"
#include "Theme.h"
#include "WorkFlyouts.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QPainter>
#include <QSaveFile>
#include <QTimer>

namespace
{
constexpr char PaletteId[] = "~palette", ReturnId[] = "~return";
constexpr int CellH = 40, StripW = 8, StripGap = 2, StripH = 24, Strips = 6, IconBox = 24, BackBtn = 32, DocMax = 210;

QList<QColor> colorsOf(const QList<PaletteFile::Swatch>& list)
{
    QList<QColor> out;
    for (const PaletteFile::Swatch& s : list)
        out.append(s.color);
    return out;
}
}

bool TaskbarWindow::paletteWanted() const { return m_work.palOn && !m_work.colors.isEmpty() && Settings::get().taskbarPalette && overlaysAllowed(); }
bool TaskbarWindow::returnWanted() const { return m_work.retOn && Settings::get().taskbarReturn && overlaysAllowed(); }

QRect TaskbarWindow::islandOf(const char* id) const
{
    for (const Cell& c : std::as_const(m_layout.cells))
        if (m_items[c.item].widgetId == QLatin1String(id))
            return toGlobal(m_layout.islands[c.island].rect);
    return {};
}

void TaskbarWindow::syncWorkServices()
{
    const Settings& st = Settings::get();
    WorkUi& u = m_work;
    if (!u.palTimer)
    {
        u.palTimer = new QTimer(this);
        u.palTimer->setSingleShot(true);
        connect(u.palTimer, &QTimer::timeout, this, [this] {
            if (const Flyout* f = Flyout::current(); f && f->triggerId() == QLatin1String(PaletteId))
                m_work.palTimer->start(60000); // смотрят прямо сейчас
            else
                setPaletteOn(false);
        });
        u.retTimer = new QTimer(this);
        u.retTimer->setInterval(2000);
        connect(u.retTimer, &QTimer::timeout, this, &TaskbarWindow::sampleWork);
        // Панель перезапустилась: недавняя палитра возвращается
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        u.colors = PaletteFile::read(PaletteFile::path(), now);
        qint64 last = 0;
        for (const PaletteFile::Swatch& s : std::as_const(u.colors))
            last = qMax(last, s.at);
        if (last > 0 && now - last < PaletteFile::ShowMs)
        {
            u.palOn = true;
            u.palTimer->start(static_cast<int>(qBound<qint64>(1000, PaletteFile::ShowMs - (now - last), PaletteFile::ShowMs)));
        }
    }
    if (st.taskbarReturn != u.retTimer->isActive())
    {
        u.track = {};
        st.taskbarReturn ? u.retTimer->start() : u.retTimer->stop();
        if (!st.taskbarReturn)
            u.retOn = false;
    }
}

// ---------- палитра ----------

void TaskbarWindow::setPaletteOn(bool on)
{
    const bool was = paletteWanted();
    m_work.leaving.clear();
    m_work.palOn = on;
    if (const bool is = paletteWanted(); was != is)
        waitRelayout(is);
}

void TaskbarWindow::savePalette()
{
    if (!m_preview && !PaletteFile::write(PaletteFile::path(), m_work.colors))
        WinShell::log(QStringLiteral("палитра: файл не записан"));
}

bool TaskbarWindow::addPaletteColor(const QColor& c)
{
    const bool was = paletteWanted();
    const bool known = std::any_of(m_work.colors.cbegin(), m_work.colors.cend(), [&c](const PaletteFile::Swatch& s) { return s.color.rgb() == c.rgb(); });
    m_work.leaving.clear();
    PaletteFile::add(m_work.colors, c, QDateTime::currentMSecsSinceEpoch());
    savePalette();
    m_work.palOn = true;
    if (m_work.palTimer)
        m_work.palTimer->start(static_cast<int>(PaletteFile::ShowMs));
    if (const bool is = paletteWanted(); is || was)
        waitRelayout(is); // и ширина могла измениться
    feedPalette();
    update();
    return !known;
}

// Взятый цвет летит в палитру: из островка «Цвет», а без него — из часов
void TaskbarWindow::flyColor(const QColor& c)
{
    if (!paletteWanted())
    {
        m_work.coming = QColor(); // лететь некуда: полоска не должна остаться спрятанной
        return;
    }
    QRectF from;
    if (m_evtOn && m_evt.kind == 3)
        from = eventPicRect(spot(QStringLiteral("~event")), m_evt);
    if (from.isEmpty())
        from = shownRect("clock");
    const QRgb rgb = c.rgb();
    const auto aim = [this, rgb] {
        const QRectF r = spot(QLatin1String(PaletteId));
        const QList<QColor> list = paletteStrip();
        for (int i = 0; i < list.size() && !r.isEmpty(); ++i)
            if (list[i].rgb() == rgb)
                return QPointF(r.left() + 6 + i * (StripW + StripGap) + StripW / 2.0, r.center().y());
        return QPointF();
    };
    m_work.coming = c;
    fly({.from = from, .to = QLatin1String(PaletteId), .aim = aim, .color = c, .fold = 160, .ms = 500, .landed = [this, rgb] {
             if (m_work.coming.isValid() && m_work.coming.rgb() == rgb)
                 m_work.coming = QColor();
             updateItem(QLatin1String(PaletteId));
         }});
}

void TaskbarWindow::dropPaletteColor(const QColor& c)
{
    const bool was = paletteWanted();
    const QList<PaletteFile::Swatch> before = m_work.colors;
    m_work.colors.removeIf([&c](const PaletteFile::Swatch& s) { return !c.isValid() || s.color.rgb() == c.rgb(); });
    savePalette();
    const bool is = paletteWanted();
    if (was && !is)
        m_work.leaving = before; // пока остров уходит, на нём прежние цвета
    if (was)
        waitRelayout(is);
    feedPalette();
    update();
}

void TaskbarWindow::feedPalette()
{
    if (auto* f = qobject_cast<PaletteFlyout*>(Flyout::current()))
    {
        if (paletteWanted())
            f->setColors(colorsOf(m_work.colors));
        else
            f->closeAnimated();
    }
}

QList<QColor> TaskbarWindow::paletteStrip() const
{
    QList<QColor> all = colorsOf(paletteWanted() || m_work.leaving.isEmpty() ? m_work.colors : m_work.leaving);
    return all.size() > Strips ? all.mid(all.size() - Strips) : all;
}

QSize TaskbarWindow::paletteSize(bool compact) const
{
    const int n = qMin(Strips, qMax(1, static_cast<int>(m_work.colors.size())));
    const int strip = 6 + n * (StripW + StripGap) - StripGap;
    if (compact || TaskbarSide::on())
        return {strip + 6, CellH};
    const int text = qMax(QFontMetrics(textFont(Theme::Scale::FontSmall, true)).horizontalAdvance(TXT("Палитра")),
                          QFontMetrics(numFont(Theme::Scale::FontCaption, false)).horizontalAdvance(PaletteFile::countText(static_cast<int>(m_work.colors.size()))));
    return {strip + 8 + text + 8, CellH};
}

void TaskbarWindow::paintPalette(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QList<QColor> list = paletteStrip();
    QColor edge = Theme::TextColor.color();
    edge.setAlpha(40);
    qreal x = r.left() + 6;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    for (const QColor& c : list)
    {
        const QRectF s(x, r.center().y() - StripH / 2.0, StripW, StripH);
        if (!m_work.coming.isValid() || c.rgb() != m_work.coming.rgb()) // место уже есть, полоска ещё летит
        {
            p.setPen(QPen(edge, 1));
            p.setBrush(c);
            p.drawRoundedRect(s.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
        }
        x += StripW + StripGap;
    }
    p.restore();
    const QRectF tr(x - StripGap + 8, r.top(), r.right() - 6 - (x - StripGap + 8), r.height());
    if (tr.width() > 24)
        twoLines(p, tr, textFont(Theme::Scale::FontSmall, true), numFont(Theme::Scale::FontCaption, false), TXT("Палитра"),
                 PaletteFile::countText(static_cast<int>((paletteWanted() || m_work.leaving.isEmpty() ? m_work.colors : m_work.leaving).size())), meta);
}

void TaskbarWindow::openPalette()
{
    if (m_preview)
        return;
    const QString id = QLatin1String(PaletteId);
    if (Flyout* cur = Flyout::current(); cur && cur->triggerId() == id)
    {
        cur->closeAnimated();
        return;
    }
    const QRect anchor = islandOf(PaletteId);
    if (anchor.isNull())
        return;
    hideTip();
    auto* fly = new PaletteFlyout(flyLook(), colorsOf(m_work.colors));
    fly->setTrigger(id, anchor);
    const QPointer<PaletteFlyout> f(fly);
    connect(fly, &PaletteFlyout::copied, this, [f](const QList<QColor>& colors, PaletteFile::Format format) {
        QGuiApplication::clipboard()->setText(PaletteFile::text(colors, format)); // своё копирование панель не разбирает
        if (f)
            f->setNote(TXT("Скопировано"));
    }, Qt::QueuedConnection);
    connect(fly, &PaletteFlyout::removed, this, &TaskbarWindow::dropPaletteColor, Qt::QueuedConnection);
    connect(fly, &PaletteFlyout::saveAse, this, [this, f] {
        const QString name = TXT("Палитра") + QDateTime::currentDateTime().toString(QStringLiteral(" yyyy-MM-dd HHmm"));
        QDir().mkpath(ClipEvent::keepDir());
        const QString path = FileWork::freeName(ClipEvent::keepDir(), name, QStringLiteral("ase"));
        const QByteArray bytes = PaletteFile::ase(colorsOf(m_work.colors), name);
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit())
            WinShell::showInFolder(path);
        else if (f)
            f->setNote(TXT("Не удалось сохранить файл"));
    }, Qt::QueuedConnection);
    fly->popup(anchor);
}

void TaskbarWindow::workMenu(bool palette, int globalX)
{
    hideTip();
    PanelMenu m(flyLook(), this);
    connect(m.addAction(TXT("Убрать")), &QAction::triggered, this, [this, palette] {
        if (palette)
        {
            setPaletteOn(false); // вернётся со следующим цветом
            return;
        }
        m_work.track.dismiss();
        syncReturn();
    });
    if (palette)
        connect(m.addAction(TXT("Очистить")), &QAction::triggered, this, [this] { dropPaletteColor({}); });
    execMenu(m, globalX);
}

// ---------- «Вернуться к делу» ----------

void TaskbarWindow::sampleWork()
{
    LASTINPUTINFO li = {sizeof(li), 0};
    if (m_preview || !GetLastInputInfo(&li))
        return;
    const qint64 now = static_cast<qint64>(GetTickCount64());
    const qint64 input = now - static_cast<DWORD>(static_cast<DWORD>(now) - li.dwTime);
    const HWND root = m_lastForeground ? GetAncestor(reinterpret_cast<HWND>(m_lastForeground), GA_ROOTOWNER) : nullptr;
    quintptr w = reinterpret_cast<quintptr>(root);
    // Папки Проводника — дорога к делу, а не само дело
    if (!m_known.contains(w) || IsIconic(root) || m_winInfo.value(w).exe.endsWith(QLatin1String("\\explorer.exe"), Qt::CaseInsensitive))
        w = 0;
    for (const quintptr k : m_work.track.known())
        if (!IsWindow(reinterpret_cast<HWND>(k)))
            m_work.track.forget(k);
    if (const quintptr o = m_work.track.view().window; o && !IsWindow(reinterpret_cast<HWND>(o)))
        m_work.track.forget(o);
    m_work.track.sample(now, input, w, m_fullscreen);
    syncReturn();
}

void TaskbarWindow::syncReturn()
{
    WorkUi& u = m_work;
    const WorkReturn::View v = u.track.view();
    const bool was = returnWanted();
    const int width = returnSize(false).width();
    if (v.on)
    {
        wchar_t buf[512] = {};
        const int n = GetWindowTextW(reinterpret_cast<HWND>(v.window), buf, 512);
        const QString exe = m_winInfo.value(v.window).exe;
        if (!exe.isEmpty() && !m_ctxNames.contains(exe))
            m_ctxNames.insert(exe, Audio::programName(exe));
        const QString app = m_ctxNames.value(exe);
        const QString doc = WorkReturn::docName(WinTitle::split(QString::fromWCharArray(buf, qMax(0, n)), app).doc);
        u.retDoc = doc.isEmpty() ? app : doc;
        u.retSub = WorkReturn::breakText(v.breakMs);
        u.retWindow = v.window;
        for (const AppGroup& g : std::as_const(m_state.groups))
            if (g.windows.contains(v.window))
                u.retIcon = g.icon;
    }
    u.retOn = v.on;
    const bool is = returnWanted();
    if (was != is || (is && width != returnSize(false).width()))
        waitRelayout(is);
}

QSize TaskbarWindow::returnSize(bool compact) const
{
    if (compact || TaskbarSide::on())
        return {4 + IconBox + 4, CellH};
    const int text = qMin(DocMax, qMax(QFontMetrics(textFont(Theme::Scale::FontSmall, true)).horizontalAdvance(TXT("Вы были в %1").arg(m_work.retDoc)) + 2,
                                       QFontMetrics(numFont(Theme::Scale::FontCaption, false)).horizontalAdvance(m_work.retSub) + 2));
    return {4 + IconBox + 8 + text + 8 + BackBtn + 2, CellH};
}

void TaskbarWindow::paintReturn(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QColor ink = Theme::TextColor.color();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (!m_work.retIcon.isNull())
        p.drawPixmap(QRectF(TaskbarSide::standing ? r.center().x() - IconBox / 2.0 : r.left() + 4, r.center().y() - IconBox / 2.0, IconBox, IconBox), m_work.retIcon, QRectF(m_work.retIcon.rect()));
    const qreal x = r.left() + 4 + IconBox + 8;
    if (r.width() > 4 + IconBox + 8 + BackBtn + 40)
    {
        twoLines(p, QRectF(x, r.top(), r.right() - 2 - BackBtn - 8 - x, r.height()), textFont(Theme::Scale::FontSmall, true), numFont(Theme::Scale::FontCaption, false),
                 TXT("Вы были в %1").arg(m_work.retDoc), m_work.retSub, meta);
        const QRectF b(r.right() - 2 - BackBtn, r.center().y() - BackBtn / 2.0, BackBtn, BackBtn);
        QColor plate = ink;
        plate.setAlpha(22);
        p.setPen(Qt::NoPen);
        p.setBrush(plate);
        p.drawRoundedRect(b, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
        const QPointF c = b.center();
        p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygonF{c + QPointF(-2.5, -6), c + QPointF(-6, -2.5), c + QPointF(-2.5, 1)});
        QPainterPath back(c + QPointF(-6, -2.5));
        back.lineTo(c + QPointF(2, -2.5));
        back.arcTo(QRectF(c.x() - 2, c.y() - 2.5, 8, 8), 90, -180);
        back.lineTo(c + QPointF(-2, 5.5));
        p.drawPath(back);
    }
    p.restore();
}

void TaskbarWindow::returnClick()
{
    const quintptr w = m_work.retWindow;
    m_work.track.dismiss();
    syncReturn();
    if (!m_preview && w && IsWindow(reinterpret_cast<HWND>(w)))
        raiseWindow(w);
}

// ---------- снимки и проверка ----------

void TaskbarWindow::setPreviewPalette(int n)
{
    static constexpr QRgb demo[] = {0xFF1B1F3B, 0xFF3A5BA0, 0xFF6FB1C8, 0xFFF2D8A7, 0xFFE58A4E, 0xFF8E3B46, 0xFF4B7F52, 0xFFD9D4E7};
    m_work.colors.clear();
    for (int i = 0; i < n; ++i)
        m_work.colors.append({QColor(demo[i % 8]), 1});
    m_work.palOn = n > 0;
}

void TaskbarWindow::setPreviewReturn(bool on)
{
    m_work.retOn = on;
    m_work.retDoc = QStringLiteral("intro_v07.aep");
    m_work.retSub = WorkReturn::breakText(42 * 60000);
    m_work.retIcon = GroupStack::itemIcon(Item{{}, {}, {}, QStringLiteral("demo:design")}, 48);
}

QImage TaskbarWindow::paletteShot(int hover)
{
    if (m_work.colors.isEmpty())
        setPreviewPalette(6);
    return PaletteFlyout(m_look, colorsOf(m_work.colors)).snapshot(hover);
}

void TaskbarWindow::selfTestWork(QStringList& bad)
{
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("палитра и возвращение: ") + what;
    };
    Settings& st = Settings::get();
    const int savedMode = st.taskbarMode;
    const bool saved[2] = {st.taskbarPalette, st.taskbarReturn};
    st.taskbarPalette = st.taskbarReturn = true;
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
    const QString pal = QLatin1String(PaletteId), ret = QLatin1String(ReturnId), dock = QStringLiteral("ap");
    for (int mode = 0; mode <= 2; ++mode)
        for (const int w : {1600, 2560, 3440})
        {
            st.taskbarMode = mode;
            QWidget::resize(w, height());
            m_islSnap.clear();
            m_work = WorkUi();
            m_items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                         {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                         {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 1},
                                         {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true);
            relayout();
            const QString tag = QStringLiteral("режим %1, ширина %2: ").arg(mode).arg(w);
            const QHash<QString, QRect> before = snapshot();
            setPreviewPalette(0);
            relayout();
            check(!snapshot().contains(pal), tag + QStringLiteral("цветов нет — палитры нет"));
            setPreviewPalette(6);
            setPreviewReturn(true);
            setPreviewWait(3);
            relayout();
            const QHash<QString, QRect> now = snapshot();
            check(now.contains(pal) && now.contains(ret) && now.value(dock) == before.value(dock), tag + QStringLiteral("островков нет или док сдвинулся"));
            for (int i = 0; i < m_layout.islands.size(); ++i)
            {
                check(m_layout.islands[i].rect.left() >= 0 && m_layout.islands[i].rect.right() < w, tag + QStringLiteral("островок за краем"));
                for (int j = i + 1; j < m_layout.islands.size(); ++j)
                    check(!m_layout.islands[i].rect.intersects(m_layout.islands[j].rect), tag + QStringLiteral("островки перекрылись"));
            }
            for (const TaskbarItem& it : realItems())
                check(!it.widgetId.startsWith(QLatin1Char('~')), tag + QStringLiteral("временный островок ушёл на запись"));
            dropOverlays();
            relayout();
            check(!snapshot().contains(pal) && !snapshot().contains(ret), tag + QStringLiteral("при переносе групп не убраны"));
            releaseWaitHold();
            check(snapshot().contains(pal) && snapshot().contains(ret), tag + QStringLiteral("после переноса не вернулись"));
            st.taskbarPalette = st.taskbarReturn = false;
            m_wait = WaitUi();
            relayout();
            check(snapshot() == before, tag + QStringLiteral("настройки выключены, а панель другая"));
            st.taskbarPalette = st.taskbarReturn = true;
        }
    m_work = WorkUi();
    st.taskbarMode = savedMode;
    st.taskbarPalette = saved[0];
    st.taskbarReturn = saved[1];
    m_items = savedItems;
    m_state = savedState;
    m_islSnap.clear();
    QWidget::resize(savedSize);
    relayout();

    { // Цвет летит в палитру
        const auto undo = qScopeGuard(stageFlights(Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                                                      {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                                                      {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true)));
        st.taskbarPalette = true;
        setPreviewPalette(3);
        for (PaletteFile::Swatch& s : m_work.colors)
            s.at = QDateTime::currentMSecsSinceEpoch(); // вчерашние палитра забывает
        relayout();
        const QColor c(0x12, 0x80, 0x66);
        check(addPaletteColor(c), QStringLiteral("новый цвет — новый"));
        flyColor(c);
        check(!addPaletteColor(c), QStringLiteral("повтор цвета вторую полоску не заводит"));
        check(m_work.colors.size() == 4 && m_work.colors.last().color == c, QStringLiteral("цвет сохранён, пока капля летит"));
        check(m_hops.size() == 1 && m_hops.first().color == c && m_work.coming == c, QStringLiteral("капля цвета летит из часов, полоска ещё скрыта"));
        check(landHops() == 1 && m_hops.isEmpty() && !m_work.coming.isValid(), QStringLiteral("долетела один раз — полоска на месте"));
        st.noMotion = true;
        m_flownAt.clear();
        addPaletteColor(QColor(0x40, 0x20, 0x90));
        flyColor(QColor(0x40, 0x20, 0x90));
        check(m_hops.isEmpty() && !m_work.coming.isValid() && m_work.colors.size() == 5, QStringLiteral("без анимаций — сразу"));
        // Самый первый цвет: палитра появляется с него, и каплям есть куда лететь
        st.noMotion = false;
        m_work = WorkUi();
        relayout();
        addPaletteColor(c);
        flyColor(c);
        check(paletteWanted() && m_hops.size() == 1 && !hopAim(m_hops.first()).isNull(), QStringLiteral("первый цвет тоже летит"));
        landHops();
        m_work = WorkUi();
    }
}
