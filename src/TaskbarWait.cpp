// Панель: «Ждёт вас» (закончившееся и ждущее ответа), остров загрузки и живая кромка (ход таймера или рендера)
#include "TaskbarWindow.h"
#include "BudsBattery.h"
#include "DropWindow.h"

#include "FlyoutCalendar.h"
#include "FlyoutDay.h"
#include "Glyphs.h"
#include "Lang.h"
#include "PanelMenu.h"
#include "PanelText.h"
#include "Settings.h"
#include <QScreen>
#include "Shell.h"
#include "TaskbarModel.h"
#include "Theme.h"
#include "TimeDial.h"
#include "TimerFlyout.h"
#include "WaitFlyout.h"
#include "widgets/PathCheck.h"

#include <QKeyEvent>
#include <QLineEdit>
#include <QApplication>
#include <QClipboard>
#include <QDrag>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QScopedValueRollback>
#include <QTimer>
#include <QUrl>
#include <QVariantAnimation>

namespace
{
constexpr char LoadId[] = "~load", WaitId[] = "~wait", EdgeId[] = "~edge", RenderId[] = "~render";
constexpr int MarkW = 8, NameMax = 130, NameShort = 76;
// px вверх: дальше таймер отцепляется от островка, ближе — выбор минут. Предел задаёт человек, но не выше экрана
int tearUp(const QWidget* w)
{
    const int h = w->screen() ? w->screen()->geometry().height() : 1080;
    return qMin(Settings::get().taskbarTimerTear, h * 3 / 4);
}
constexpr int PullDecide = 12; // px: после них решаем, протягивают таймер или переносят островок
constexpr int CellW = 44, CellH = 40, Btn = 32, BtnGap = 2, GlyphBox = 24;
constexpr qint64 KeepMs = 8 * 3600000LL, ClaudeWaitMs = 3000;

QColor track()
{
    QColor c = Theme::SubText.color();
    c.setAlpha(70);
    return c;
}

}

// Приглушённые цвета таймеров; оранжевого нет — это сигнал
QColor timerColor(int i)
{
    static constexpr QRgb dark[] = {0xFF7FB2FF, 0xFF7ED9A4, 0xFFF49AC1, 0xFFB9A2FF, 0xFFF2D06B}, light[] = {0xFF2F6FD6, 0xFF1E8A52, 0xFFC23F7C, 0xFF6B4FD0, 0xFF9A7400};
    return i <= 0 || i >= TimerFile::Colors ? Theme::controlFill() : QColor((Theme::Light ? light : dark)[i - 1]);
}

namespace
{
QStringList timerColorNames() { return {TXT("Как в меню"), TXT("Голубой"), TXT("Зелёный"), TXT("Розовый"), TXT("Фиолетовый"), TXT("Жёлтый")}; }

bool isBrowser(const QString& exe)
{
    static const QStringList browsers{QStringLiteral("chrome.exe"), QStringLiteral("msedge.exe"), QStringLiteral("firefox.exe"), QStringLiteral("opera.exe"),
                                      QStringLiteral("brave.exe"), QStringLiteral("vivaldi.exe"), QStringLiteral("browser.exe")};
    return browsers.contains(QFileInfo(exe).fileName(), Qt::CaseInsensitive);
}

// У закреплённой программы без окон exe пуст: её знает только закреплённый путь (или цель ярлыка)
QString programOf(const QString& exe, const QString& pin)
{
    if (!exe.isEmpty())
        return exe;
    return pin.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive) ? QFileInfo(pin).symLinkTarget() : pin;
}

// Ширина не прыгает от каждой цифры
int widthOf(const QFont& f, QString s)
{
    for (QChar& c : s)
        if (c.isDigit())
            c = QLatin1Char('8');
    return QFontMetrics(f).horizontalAdvance(s);
}

void showFile(const QString& path)
{
    const QFileInfo fi(path); // секвенция «кадр_[####].png» — это не файл, открываем папку
    if (fi.exists())
        WinShell::showInFolder(fi.filePath());
    else if (fi.dir().exists())
        WinShell::open(fi.path());
}

QString claudeKey(const ClaudeSessions::Session& s) { return QStringLiteral("claude:%1:%2").arg(s.id).arg(s.at); }
}

bool TaskbarWindow::loadWanted() const { return m_wait.loadState > 0 && Settings::get().taskbarDownloads && overlaysAllowed(); }
bool TaskbarWindow::waitWanted() const { return !m_wait.items.isEmpty() && Settings::get().taskbarWait && overlaysAllowed(); }
bool TaskbarWindow::edgeLabelWanted() const { return m_wait.labelOn && (Settings::get().taskbarEdge || m_wait.timersAsked) && overlaysAllowed() && !hasWidget(QStringLiteral("timer")) && !capsuleTimers(); }

bool TaskbarWindow::hovered(const char* id) const
{
    const int item = phantomItem(id);
    return item >= 0 && ((m_hover.item == item && underMouse()) || m_press.item == item);
}

// Пока группу держат в руке, раскладку не трогаем: догонит releaseWaitHold
void TaskbarWindow::waitRelayout(bool appear)
{
    if (!m_wait.hold)
        overlayRelayout(!appear);
}

void TaskbarWindow::releaseWaitHold()
{
    if (!m_wait.hold)
        return;
    if (m_dragging || m_freeDrag || m_resizing || m_pressButton != Qt::NoButton)
    {
        QTimer::singleShot(200, this, [this] { releaseWaitHold(); });
        return;
    }
    m_wait.hold = false;
    overlayRelayout(false);
}

void TaskbarWindow::syncWaitServices()
{
    const Settings& st = Settings::get();
    WaitUi& u = m_wait;
    if (!u.poll)
    {
        u.poll = new QTimer(this);
        u.poll->setSingleShot(true);
        connect(u.poll, &QTimer::timeout, this, &TaskbarWindow::scanLoads);
        u.doneTimer = new QTimer(this);
        u.doneTimer->setSingleShot(true);
        connect(u.doneTimer, &QTimer::timeout, this, [this] {
            if (m_wait.dragging || m_menuFor == QLatin1String(LoadId) || hovered(LoadId))
                m_wait.doneTimer->start(1000); // под курсором остров не исчезает
            else
                dropLoad(true);
        });
        u.edgeTick = new QTimer(this);
        u.edgeTick->setTimerType(Qt::PreciseTimer);
        connect(u.edgeTick, &QTimer::timeout, this, &TaskbarWindow::syncEdge);
        u.edgeAnim = new QVariantAnimation(this);
        u.edgeAnim->setStartValue(0.0);
        u.edgeAnim->setEndValue(1.0);
        u.edgeAnim->setDuration(240);
        connect(u.edgeAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            const qreal t = TaskbarAnim::easeOutCubic(v.toReal());
            m_wait.edgeA = TaskbarAnim::lerp(m_wait.fromA, m_wait.edgeOn ? 1 : 0, t);
            m_wait.edgeV = TaskbarAnim::lerp(m_wait.fromV, m_wait.edgeTo, t);
            updateEdge();
        });
    }

    const QString dir = st.taskbarDownloads ? Downloads::folder() : QString();
    if (dir != u.dir || (!dir.isEmpty() && !u.loadWatch))
    {
        delete u.loadWatch;
        u.loadWatch = nullptr;
        u.poll->stop();
        u.track = {};
        u.dir = dir;
        if (u.loadState > 0)
            dropLoad(false);
        if (!dir.isEmpty() && !isRemotePath(dir) && QFileInfo::exists(dir))
        {
            u.loadWatch = new QFileSystemWatcher({dir}, this);
            connect(u.loadWatch, &QFileSystemWatcher::directoryChanged, this, [this] {
                if (!m_wait.poll->isActive() || m_wait.poll->remainingTime() > 150)
                    m_wait.poll->start(150);
            });
            scanLoads();
        }
    }

    if (!m_preview && !u.timersAsked)
        u.timersAsked = !TimerFile::readAll().isEmpty();
    const bool timers = st.taskbarEdge || hasWidget(QStringLiteral("timer")) || u.timersAsked;
    if (timers && !u.timerWatch)
    {
        const QString folder = QFileInfo(TimerFile::path()).absolutePath();
        QDir().mkpath(folder);
        // Файл заменяется целиком, поэтому следим за папкой
        u.timerWatch = new QFileSystemWatcher({folder}, this);
        auto* later = new QTimer(u.timerWatch); // читаем, когда запись закончилась
        later->setSingleShot(true);
        later->setInterval(150);
        connect(later, &QTimer::timeout, this, &TaskbarWindow::readTimerFile);
        connect(u.timerWatch, &QFileSystemWatcher::directoryChanged, later, qOverload<>(&QTimer::start));
        u.timerStamp.clear();
        readTimerFile();
    }
    else if (!timers && u.timerWatch)
    {
        delete u.timerWatch;
        u.timerWatch = nullptr;
        u.timers.clear();
    }
    if (!st.taskbarWait)
        u.finished.clear();
    syncEdge();
    syncWait();
}

// ---------- загрузка ----------

int TaskbarWindow::browserPercent() const
{
    int pct = -1, n = 0;
    for (const AppGroup& g : m_state.groups)
        if (g.prog.prog != TaskList::Prog::None && isBrowser(g.exe))
        {
            ++n;
            pct = g.prog.prog == TaskList::Prog::Normal ? g.prog.pct : -1;
        }
    return n == 1 ? pct : -1; // качают два браузера — чей это процент, не узнать
}

QRectF TaskbarWindow::browserSpot() const
{
    QList<int> all, busy;
    for (int i = 0; i < m_state.groups.size(); ++i)
        if (isBrowser(programOf(m_state.groups[i].exe, m_state.groups[i].pinPath)))
        {
            all.append(i);
            if (m_state.groups[i].prog.prog != TaskList::Prog::None)
                busy.append(i);
        }
    const QList<int>& pick = busy.isEmpty() ? all : busy;
    return pick.size() == 1 ? appSpot(pick.first()) : QRectF();
}

// Началась загрузка: капля от значка браузера в островок. Чей браузер, неизвестно — без полёта
void TaskbarWindow::flyLoad()
{
    if (loadWanted())
        fly({.from = browserSpot(), .to = QLatin1String(LoadId), .fold = 160, .ms = 500, .rare = true});
}

void TaskbarWindow::scanLoads()
{
    if (m_preview || !m_wait.loadWatch)
        return;
    if (m_wait.scanning)
    {
        m_wait.again = true;
        return;
    }
    m_wait.scanning = true;
    SysControl::runAsync<Downloads::Scan>(this, [dir = m_wait.dir, known = m_wait.track.known()] { return Downloads::scan(dir, known); }, [this, dir = m_wait.dir](Downloads::Scan s) {
        m_wait.scanning = false;
        if (!m_wait.loadWatch || dir != m_wait.dir)
        {
            if (m_wait.loadWatch)
                m_wait.poll->start(0); // папку сменили, пока читали прежнюю
            return;
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        PanelHide::downloads(s, m_loadHidden);
        const QList<Downloads::Finish> done = m_wait.track.update(s, now);
        const Downloads::View v = m_wait.track.view(now);
        for (const Downloads::Finish& f : done)
            finishLoad(f);
        setLoad(v, v.count == 1 ? browserPercent() : -1);
        if (std::exchange(m_wait.again, false))
            m_wait.poll->start(150);
        else if (const int ms = m_wait.track.nextPollMs(now); ms > 0)
            m_wait.poll->start(ms);
    });
}

void TaskbarWindow::setLoad(const Downloads::View& v, int pct)
{
    WaitUi& u = m_wait;
    if (!v.on)
    {
        if (u.loadState == 1)
            dropLoad(false);
        return;
    }
    if (u.loadState == 2) // готовое место занимает недолго: новая загрузка важнее
        dropLoad(true);
    const bool fresh = u.loadState != 1;
    u.load = v;
    u.pct = pct;
    u.loadState = u.loadShown = 1;
    const int w = loadSize(false).width();
    if (fresh || w != u.loadW)
    {
        u.loadW = w;
        waitRelayout(true);
    }
    if (fresh && m_previewAnim) // самопроверка кадры считает сама
        flyLoad();
    else if (fresh) // сначала раскрывается островок, потом к нему летит капля
        QTimer::singleShot(OpenFirstMs, this, [this] { flyLoad(); });
    if (!m_fullscreen)
        updateItem(QLatin1String(LoadId));
}

void TaskbarWindow::finishLoad(const Downloads::Finish& f)
{
    WaitUi& u = m_wait;
    if (u.loadState == 2)
        dropLoad(true);
    u.done = f;
    u.loadState = u.loadShown = 2;
    if (!isVisible() || !overlaysAllowed()) // сейчас остров не увидят — сразу в список
    {
        dropLoad(true);
        return;
    }
    u.loadW = loadSize(false).width();
    u.doneTimer->start(WaitAfterMs);
    waitRelayout(true);
}

void TaskbarWindow::dropLoad(bool toWait)
{
    WaitUi& u = m_wait;
    if (u.loadState == 0)
        return;
    const bool done = u.loadState == 2;
    const QRectF from = shownRect(LoadId);
    u.loadState = 0; // содержимое живёт до конца анимации ухода
    u.loadW = 0;
    if (u.doneTimer)
        u.doneTimer->stop();
    waitRelayout(false);
    if (done && toWait)
        flyToWait(from, {PanelWait::What::Download, QStringLiteral("load:") + u.done.path, TXT("Загрузка готова"), QFileInfo(u.done.path).fileName(), u.done.path, {}, u.done.at}, false);
}

std::pair<QString, QString> TaskbarWindow::loadTexts() const
{
    const WaitUi& u = m_wait;
    if (u.loadShown == 2)
        return {QFileInfo(u.done.path).fileName(), TXT("готово · %1").arg(Downloads::sizeText(u.done.size))};
    const QString name = u.load.count > 1 ? TXT("Загрузок: %1").arg(u.load.count) : u.load.name.isEmpty() ? TXT("Загрузка файла") : u.load.name;
    return {name, Downloads::sizeText(u.load.size) + QStringLiteral(" · ") + Downloads::speedText(u.load.speed)};
}

QString TaskbarWindow::loadTip() const
{
    const QString name = loadTexts().first;
    return m_wait.loadShown == 2 ? name + QLatin1Char('\n') + TXT("Перетащите файл или нажмите, чтобы показать в папке") : name;
}

QSize TaskbarWindow::loadSize(bool compact) const
{
    int w = 4 + GlyphBox + 4;
    if (TaskbarSide::on())
        w += m_wait.loadShown == 2 ? 0 : 14; // под значком — процент
    else if (!compact)
    {
        const auto [name, sub] = loadTexts();
        const int meta = widthOf(numFont(Theme::Scale::FontCaption, false), m_wait.loadShown == 2 ? sub : TXT("%1 МБ").arg(QStringLiteral("888")) + QStringLiteral(" · ") + TXT("%1 МБ/с").arg(QStringLiteral("88,8")));
        w += 4 + qBound(meta, QFontMetrics(textFont(Theme::Scale::FontSmall, true)).horizontalAdvance(name), 180) + 8;
    }
    if (m_wait.loadShown == 2)
        w += 2 * Btn + BtnGap + 2;
    return {w, CellH};
}

QList<TaskbarWindow::RenderBtn> TaskbarWindow::loadButtons(const QRectF& cell) const
{
    if (m_wait.loadShown != 2)
        return {};
    const qreal y = cell.center().y() - Btn / 2.0, x = cell.right() - 2 - Btn;
    return {{2, TaskbarSide::within(cell, QRectF(x - BtnGap - Btn, y, Btn, Btn))}, {3, TaskbarSide::within(cell, QRectF(x, y, Btn, Btn))}};
}

void TaskbarWindow::paintLoad(QPainter& p, const QRectF& r, const QColor& meta, const QColor& ink) const
{
    const QColor fg = Theme::TextColor.color();
    const bool side = TaskbarSide::standing;
    const QRectF ir = side ? QRectF(r.center().x() - 8, r.top() + 8, 16, 16) : QRectF(r.left() + 8, r.center().y() - 8, 16, 16);
    Glyphs::draw(p, Glyphs::Kind::Downloads, ir, fg, ink);
    QList<RenderBtn> btns = loadButtons(side ? TaskbarSide::flat(r) : r);
    if (side)
    {
        for (RenderBtn& b : btns)
            b.rect = TaskbarSide::real(b.rect);
        if (m_wait.loadShown == 1)
        {
            p.setFont(numFont(Theme::Scale::FontCaption, false));
            p.setPen(meta);
            p.drawText(QRectF(r.left(), ir.bottom() + 3, r.width(), 15), Qt::AlignCenter, m_wait.pct >= 0 ? QString::number(m_wait.pct) + QLatin1Char('%') : QStringLiteral("…"));
        }
    }
    const QRectF tr = side ? QRectF() : QRectF(r.left() + 4 + GlyphBox + 8, r.top(), (btns.isEmpty() ? r.right() - 8 : btns.first().rect.left() - 6) - (r.left() + 4 + GlyphBox + 8), r.height());
    if (tr.width() > 24)
    {
        auto [name, sub] = loadTexts();
        if (m_inkPass && m_wait.loadShown == 1 && m_wait.pct > 0 && m_wait.load.speed > 0) // под курсором — сколько ждать
            sub = QStringLiteral("%1% · ").arg(m_wait.pct) + TXT("ещё %1").arg(TimerFile::left(qRound64(m_wait.load.size * (100.0 - m_wait.pct) / m_wait.pct / m_wait.load.speed * 1000)));
        const bool line = m_wait.loadShown == 1 && m_wait.pct >= 0;
        twoLines(p, tr, textFont(Theme::Scale::FontSmall, true), numFont(Theme::Scale::FontCaption, false), name, sub, meta, line ? 1.5 : 0);
        if (line)
        {
            const QRectF b(tr.left(), r.bottom() - 4, tr.width(), 2);
            p.setPen(Qt::NoPen);
            p.setBrush(track());
            p.drawRoundedRect(b, 1, 1);
            p.setBrush(Theme::controlFill());
            p.drawRoundedRect(QRectF(b.left(), b.top(), qMax(2.0, b.width() * qBound(0, m_wait.pct, 100) / 100.0), 2), 1, 1);
        }
    }
    for (const RenderBtn& b : btns)
    {
        const Hov hv = m_hov.value(QStringLiteral("l:") + QString::number(b.part));
        const qreal k = qMax(hv.h, qMax(hv.d, hv.f));
        if (k > 0.001)
        {
            const qreal op = p.opacity(), rad = qMin<qreal>(m_look.plateRadius, Btn / 2.0);
            p.setOpacity(op * qMin(1.0, k));
            p.setPen(Qt::NoPen);
            p.setBrush(hv.d > 0.5 ? Theme::TilePressed.color() : Theme::TileHover.color());
            p.drawRoundedRect(b.rect, rad, rad);
            p.setOpacity(op);
        }
        const QPointF c = b.rect.center();
        if (b.part == 3)
        {
            p.setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(c + QPointF(-4, -4), c + QPointF(4, 4));
            p.drawLine(c + QPointF(-4, 4), c + QPointF(4, -4));
        }
        else
            Glyphs::draw(p, Glyphs::Kind::Folder, QRectF(c.x() - 8, c.y() - 8, 16, 16), fg, ink);
    }
}

void TaskbarWindow::loadClick(int part)
{
    hideTip();
    if (m_wait.loadState == 1)
        WinShell::open(m_wait.dir);
    else if (m_wait.loadState == 2)
    {
        const QString path = m_wait.done.path;
        dropLoad(false);
        if (part != 3)
            showFile(path);
    }
}

bool TaskbarWindow::dragFile(const QString& path, const QPixmap& pm)
{
    if (!QFileInfo(path).isFile())
        return false;
    hideTip();
    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(path)});
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->setPixmap(pm);
    drag->setHotSpot(QPoint(16, 16));
    m_wait.dragging = true;
    const QPointer<TaskbarWindow> self(this);
    const Qt::DropAction done = drag->exec(Qt::CopyAction); // только копия: файл остаётся в «Загрузках»
    if (!self)
        return false;
    m_wait.dragging = false;
    m_press = {}; // отпускание кнопки забрало перетаскивание
    m_pressButton = Qt::NoButton;
    m_pressIslKey.clear();
    m_hover = underMouse() ? hitAt(mapFromGlobal(QCursor::pos())) : Hit{};
    syncHover();
    return done != Qt::IgnoreAction;
}

void TaskbarWindow::loadDrag()
{
    if (m_wait.loadState != 2 || m_wait.dragging)
        return;
    const QString path = m_wait.done.path;
    const QPointer<TaskbarWindow> self(this);
    if (dragFile(path, QFileIconProvider().icon(QFileInfo(path)).pixmap(32)) && self && m_wait.loadState == 2 && m_wait.done.path == path)
        dropLoad(false);
}

// ---------- «Ждёт вас» ----------

void TaskbarWindow::addWait(const PanelWait::Item& it)
{
    if (!Settings::get().taskbarWait)
        return;
    if (it.what == PanelWait::What::Plan)
    {
        planCatch(it.key);
        return;
    }
    PanelWait::add(m_wait.finished, it);
    syncWait();
}

namespace
{
QSet<QString> keysOf(const QList<TimerFile::Run>& timers)
{
    QSet<QString> out;
    for (const TimerFile::Run& r : timers)
        out.insert(r.key);
    return out;
}
}

QRectF TaskbarWindow::shownRect(const char* id) const
{
    for (const ShownCell& c : m_shown.cells)
        if (c.it.widgetId == QLatin1String(id) && c.alpha > 0.5 && c.rect.width() > 4)
            return c.rect;
    return {};
}

// Любое «готово» уходит в «Ждёт вас» каплей. Лететь неоткуда или анимаций нет — просто строка в списке
void TaskbarWindow::flyToWait(const QRectF& from, const PanelWait::Item& it, bool lit)
{
    if (from.isEmpty() || !Settings::get().taskbarWait || !canAnimate() || !overlaysAllowed())
    {
        addWait(it);
        return;
    }
    WaitUi& u = m_wait;
    const bool there = !shownRect(WaitId).isEmpty(); // островка ещё нет — открываем заранее, чтобы было кому ловить
    u.flights.append({from, it, QDateTime::currentMSecsSinceEpoch(), lit, !there});
    if (!there)
        addWait(it);
    startFly();
}

void TaskbarWindow::startFly()
{
    if (!m_flyTick)
    {
        m_flyTick = new QTimer(this);
        m_flyTick->setTimerType(Qt::PreciseTimer);
        m_flyTick->setInterval(8);
        connect(m_flyTick, &QTimer::timeout, this, &TaskbarWindow::flyStep);
    }
    if (!m_flyTick->isActive())
        m_flyTick->start();
}

void TaskbarWindow::fly(Hop h)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (h.from.isEmpty() || !canAnimate() || !overlaysAllowed() || (h.rare && now - m_flownAt.value(h.to) < 2000))
    {
        if (h.landed)
            h.landed();
        return;
    }
    h.at = now;
    m_flownAt.insert(h.to, now);
    m_hops.append(std::move(h));
    startFly();
}

QRectF TaskbarWindow::spot(const QString& widgetId) const
{
    for (const ShownCell& c : m_shown.cells)
        if (c.it.widgetId == widgetId && c.alpha > 0.5 && c.rect.width() > 4)
            return c.rect;
    for (const Cell& c : m_layout.cells)
        if (c.item >= 0 && c.item < m_items.size() && m_items[c.item].widgetId == widgetId)
            return QRectF(c.rect);
    return {};
}

std::function<void()> TaskbarWindow::stageFlights(const QList<TaskbarItem>& items)
{
    Settings& st = Settings::get();
    const Settings saved = st;
    const QList<TaskbarItem> savedItems = m_items;
    const State savedState = m_state;
    const QSize savedSize = size();
    const bool savedAnim = m_previewAnim;
    st.taskbarMode = 0;
    st.noMotion = false;
    m_wait = WaitUi();
    m_hops.clear();
    m_caught.clear();
    m_flownAt.clear();
    m_shelfIn.clear();
    m_state = demoState();
    m_items = items;
    m_islSnap.clear();
    if (!m_clock.isValid())
        m_clock.start();
    QWidget::resize(2560, height());
    m_previewAnim = false;
    relayout(); // сначала всё на местах, движение — потом
    m_previewAnim = true;
    return [this, saved, savedItems, savedState, savedSize, savedAnim] {
        Settings::get() = saved;
        m_previewAnim = false;
        m_wait = WaitUi();
        m_hops.clear();
        m_caught.clear();
        m_flownAt.clear();
        m_shelfIn.clear();
        if (m_flyTick)
            m_flyTick->stop();
        m_items = savedItems;
        m_state = savedState;
        m_islSnap.clear();
        QWidget::resize(savedSize);
        relayout();
        m_previewAnim = savedAnim;
    };
}

int TaskbarWindow::landHops()
{
    int n = 0;
    for (Hop& h : m_hops)
    {
        h.at -= h.ms;
        h.landed = [&n, was = h.landed] {
            ++n;
            if (was)
                was();
        };
    }
    if (m_flyTick)
        flyStep();
    return n;
}

QPointF TaskbarWindow::hopAim(const Hop& h) const
{
    if (const QPointF p = h.aim ? h.aim() : QPointF(); !p.isNull())
        return p;
    // Островок ещё раскрывается: летим туда, где он встанет
    for (const Cell& c : m_layout.cells)
        if (c.item >= 0 && c.item < m_items.size() && m_items[c.item].widgetId == h.to)
            return QRectF(c.rect).center();
    return {};
}

qreal TaskbarWindow::kickOf(const QString& widgetId) const
{
    if (m_preview || m_caught.isEmpty())
        return 0;
    const auto it = m_caught.constFind(widgetId);
    return it == m_caught.cend() ? 0 : PanelWait::catchKick(QDateTime::currentMSecsSinceEpoch() - it->ms);
}

QPointF TaskbarWindow::waitTarget() const
{
    const int item = phantomItem(WaitId);
    for (const Cell& c : m_layout.cells)
        if (c.item == item && item >= 0)
            return QRectF(c.rect).center();
    for (const Cell& c : m_layout.cells)
        if (m_items[c.item].widgetId == QLatin1String("apps") || m_items[c.item].widgetId == QLatin1String("start"))
            return {static_cast<qreal>(c.rect.left()) - 12, QRectF(c.rect).center().y()};
    return QRectF(rect()).center();
}

void TaskbarWindow::flyStep()
{
    WaitUi& u = m_wait;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QPointF to = waitTarget();
    qreal l = to.x() - 100, r = to.x() + 100;
    QList<WaitUi::Flight> landed;
    for (int i = static_cast<int>(u.flights.size()) - 1; i >= 0; --i)
    {
        l = qMin(l, u.flights[i].from.left());
        r = qMax(r, u.flights[i].from.right());
        if (now - u.flights[i].at >= PanelWait::FlyMs)
            landed.prepend(u.flights.takeAt(i));
    }
    for (const WaitUi::Flight& f : std::as_const(landed))
    {
        if (f.plan) // капля из часов: дальше подскакивает сам островок напоминания
            continue;
        if (!f.added)
            addWait(f.it);
        u.catchAt = now;
        u.catchColor = f.color;
    }
    if (const QPointF plan = planTarget(); m_plan.popAt > 0 && !plan.isNull())
    {
        l = qMin(l, plan.x() - 200);
        r = qMax(r, plan.x() + 200);
        if (planPop().done)
            m_plan.popAt = 0; // подскок закончен
    }
    else
        m_plan.popAt = 0;
    QList<Hop> down;
    for (int i = static_cast<int>(m_hops.size()) - 1; i >= 0; --i)
    {
        const QPointF aim = hopAim(m_hops[i]);
        l = qMin(l, m_hops[i].from.left());
        r = qMax(r, m_hops[i].from.right());
        if (!aim.isNull())
        {
            l = qMin(l, aim.x() - 60);
            r = qMax(r, aim.x() + 60);
        }
        if (now - m_hops[i].at >= m_hops[i].ms)
            down.prepend(m_hops.takeAt(i));
    }
    for (int i = static_cast<int>(m_shelfIn.size()) - 1; i >= 0; --i)
    {
        l = qMin(l, m_shelfIn[i].from.x() - 40);
        r = qMax(r, m_shelfIn[i].from.x() + 40);
        if (const QRectF spot = shelfInRect(m_shelfIn[i], now); !spot.isEmpty())
        {
            l = qMin(l, spot.left());
            r = qMax(r, spot.right());
        }
        if (now - m_shelfIn[i].at >= ShelfInMs)
            m_shelfIn.removeAt(i);
    }
    for (const Hop& h : std::as_const(down))
    {
        if (const QPointF aim = hopAim(h); !aim.isNull() && !h.to.isEmpty())
            m_caught.insert(h.to, {aim, h.color, now});
        if (h.landed)
            h.landed();
    }
    for (auto it = m_caught.begin(); it != m_caught.end();)
    {
        const QRectF isl = shownRect(it.key().toLatin1().constData());
        l = qMin(l, qMin(it->at.x() - 60, isl.isEmpty() ? it->at.x() : isl.left() - 12));
        r = qMax(r, qMax(it->at.x() + 60, isl.isEmpty() ? it->at.x() : isl.right() + 12));
        it = now - it->ms > PanelWait::CatchMs ? m_caught.erase(it) : std::next(it); // последний кадр стирает брызги
    }
    if (u.flights.isEmpty() && now - u.catchAt > PanelWait::CatchMs && m_plan.popAt <= 0 && m_hops.isEmpty() && m_caught.isEmpty() && m_shelfIn.isEmpty())
        m_flyTick->stop();
    if (!m_fullscreen)
        update(QRectF(l - 30, 0, r - l + 60, height()).toAlignedRect());
}

qreal TaskbarWindow::waitKick() const
{
    return m_preview || m_wait.catchAt <= 0 ? 0 : PanelWait::catchKick(QDateTime::currentMSecsSinceEpoch() - m_wait.catchAt);
}

namespace
{
// Капля и три бледные копии позади. at(шаг) — форма шаг·34 мс назад
void paintDrop(QPainter& p, const std::function<PanelWait::Drop(int)>& at, const QColor& fill, qreal dense, qreal radius, bool flying)
{
    for (int ghost = 3; ghost >= 0; --ghost)
    {
        const PanelWait::Drop d = at(ghost);
        if (d.alpha <= 0.004 || (ghost > 0 && (d.tail <= 0 || !flying)))
            continue;
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.setOpacity(qMin(1.0, d.alpha * dense) * (ghost == 0 ? 1 : 0.26 / ghost));
        p.translate(d.c);
        if (ghost > 0)
            p.scale(1 - 0.16 * ghost, 1 - 0.16 * ghost);
        if (d.tail <= 0)
        {
            const qreal rad = qMin(d.h / 2, radius);
            p.drawRoundedRect(QRectF(-d.w / 2, -d.h / 2, d.w, d.h), rad, rad);
        }
        else
        {
            // Голова впереди, хвост сходит на нет
            p.rotate(d.angle);
            const qreal a = d.h / 2, head = d.w / 2 - a, end = -d.w / 2, k = a * 0.5523;
            QPainterPath path(QPointF(head, -a));
            path.cubicTo(head + k, -a, head + a, -k, head + a, 0);
            path.cubicTo(head + a, k, head + k, a, head, a);
            path.cubicTo(head - qMax(k, d.w * 0.35), a, end, k * (1 - d.tail), end, 0);
            path.cubicTo(end, -k * (1 - d.tail), head - qMax(k, d.w * 0.35), -a, head, -a);
            p.drawPath(path);
        }
        p.restore();
    }
}

// Всплеск: островок поймал каплю — брызги вверх и в стороны, падают и гаснут
void paintSplash(QPainter& p, const QPointF& to, qint64 ms, const QColor& fill)
{
    if (ms < 0 || ms >= PanelWait::CatchMs)
        return;
    static constexpr struct { qreal vx, vy, r; } Drops[] = {{-34, 17, 1.8}, {-17, 25, 1.3}, {3, 29, 2.0}, {21, 23, 1.4}, {36, 15, 1.7}};
    const qreal t = static_cast<qreal>(ms) / PanelWait::CatchMs;
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.setOpacity(0.7 * (1 - t) * (1 - t));
    for (const auto& s : Drops)
        p.drawEllipse(to + QPointF(s.vx * (1 - (1 - t) * (1 - t)), -s.vy * 4 * t * (1 - t) + 6 * t), s.r, s.r);
    p.restore();
}
}

void TaskbarWindow::paintFlights(QPainter& p) const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QPointF to = waitTarget();
    for (const WaitUi::Flight& f : m_wait.flights)
    {
        const QPointF aim = f.plan ? planTarget() : to;
        if (aim.isNull())
            continue;
        const auto at = [&](int ghost) { return PanelWait::drop(now - f.at - ghost * 34, f.from, aim, f.lit, f.plan ? 16 : 9); };
        const QColor fill = timerColor(f.color);
        paintDrop(p, at, fill, f.plan ? 1.5 : 1, plateRad(f.from) + 4, now - f.at >= PanelWait::FoldMs); // напоминание — плотнее: его должно быть видно
        if (const qreal text = at(0).text; text > 0 && !TaskbarSide::on())
        {
            p.save();
            p.setOpacity(text);
            twoLines(p, f.from.adjusted(7 + f.textDx, 0, -5, 0), textFont(Theme::Scale::FontSmall, true), numFont(Theme::Scale::FontCaption, false), f.it.title, f.it.sub, Theme::onFill(fill), 0, Theme::onFill(fill));
            p.restore();
        }
    }
    for (const Hop& h : m_hops)
        if (const QPointF aim = hopAim(h); !aim.isNull())
            paintDrop(p, [&](int ghost) { return PanelWait::drop(now - h.at - ghost * 34, h.from, aim, false, h.arc, h.fold, h.ms); },
                      h.color.isValid() ? h.color : Theme::controlFill(), 1.5, plateRad(h.from) + 4, now - h.at >= h.fold);
    if (m_wait.catchAt > 0)
        paintSplash(p, to, now - m_wait.catchAt, timerColor(m_wait.catchColor));
    for (const Caught& c : m_caught)
        paintSplash(p, c.at, now - c.ms, c.color.isValid() ? c.color : Theme::controlFill());
    if (m_previewAnim) // вживую файл рисует окно над панелью
        paintShelfIn(p);
}

void TaskbarWindow::removeWait(const PanelWait::Item& it)
{
    if (it.what == PanelWait::What::Claude)
        m_wait.seen.insert(it.key);
    else if (it.what == PanelWait::What::Plan)
        planRemove(it.key);
    else
        m_wait.finished.removeIf([&it](const PanelWait::Item& o) { return o.key == it.key; });
    syncWait();
}

void TaskbarWindow::waitLanded(int n)
{
    WaitUi& u = m_wait;
    u.coming = qMax(0, u.coming - n);
    if (u.items.isEmpty())
        return; // пока летела, дело закрыли: островок уходит со старым числом
    const int w = waitSize(false).width();
    u.shownCount = qMax(1, static_cast<int>(u.items.size()) - u.coming);
    if (waitWanted() && w != waitSize(false).width())
        waitRelayout(true);
    updateItem(QLatin1String(WaitId));
}

void TaskbarWindow::syncWait()
{
    if (m_preview && !m_previewAnim) // снимок: список задан заранее
        return;
    WaitUi& u = m_wait;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<PanelWait::Item> list;
    if (Settings::get().taskbarWait)
    {
        const bool open = std::any_of(m_state.groups.cbegin(), m_state.groups.cend(), [this](const AppGroup& g) { return g.active && isClaude(g); });
        QSet<QString> seen; // заодно забываем закончившиеся сессии
        for (const ClaudeSessions::Session& s : std::as_const(m_claude))
        {
            if (s.what != ClaudeSessions::What::Waiting)
                continue;
            const QString key = claudeKey(s);
            if (open || u.seen.contains(key))
                seen.insert(key); // человек уже в окне Claude: напоминать не о чем
            else if (now - s.at >= ClaudeWaitMs)
                list.append({PanelWait::What::Claude, key, TXT("Claude ждёт ответа"), s.project, {}, {}, s.at});
        }
        u.seen = seen;
        u.finished.removeIf([now](const PanelWait::Item& o) { return now - o.at > KeepMs; });
        list += planRows(); // напоминания не устаревают: лежат, пока не закроют
        list += u.finished;
    }
    if (list == u.items)
    {
        planAnim();
        return;
    }
    const bool was = waitWanted();
    const int w = waitSize(false).width();
    const auto plans = [](const QList<PanelWait::Item>& l) {
        return std::count_if(l.cbegin(), l.cend(), [](const PanelWait::Item& i) { return i.what == PanelWait::What::Plan; });
    };
    const bool still = Settings::get().taskbarAttention == 2 && plans(list) > plans(u.items); // напоминание при «Выкл.» не толкает островок
    // Claude стал ждать: капля от его значка. Значка на панели нет — строка просто появляется
    int fresh = static_cast<int>(std::count_if(list.cbegin(), list.cend(), [&u](const PanelWait::Item& i) {
        return i.what == PanelWait::What::Claude && std::none_of(u.items.cbegin(), u.items.cend(), [&i](const PanelWait::Item& o) { return o.key == i.key; });
    }));
    const QRectF from = fresh > 0 && canAnimate() && overlaysAllowed() ? claudeSpot() : QRectF();
    if (from.isEmpty())
        fresh = 0;
    u.coming += fresh;
    const bool grew = !still && list.size() > u.items.size() && u.flights.isEmpty() && u.coming == 0 && u.catchAt < now - PanelWait::CatchMs;
    u.items = list;
    if (!list.isEmpty())
        u.shownCount = qMax(1, static_cast<int>(list.size()) - u.coming); // при уходе острова на нём остаётся прежнее число
    if (auto* f = qobject_cast<WaitFlyout*>(Flyout::current()))
    {
        if (list.isEmpty())
            f->closeAnimated();
        else
        {
            f->setItems(list);
            planSee(); // список на глазах: пришедшее в него увидено
        }
    }
    const bool is = waitWanted();
    if (was != is || (is && w != waitSize(false).width()))
        waitRelayout(is);
    if (grew && was && is && canAnimate()) // прибавилось без полёта: островок откликается сам
    {
        u.catchAt = now;
        startFly();
    }
    if (fresh > 0)
        fly({.from = from, .to = QLatin1String(WaitId), .fold = 260, .ms = PanelWait::FlyMs, .landed = [this, fresh] { waitLanded(fresh); }, .rare = true});
    if (!m_fullscreen)
        updateItem(QLatin1String(WaitId));
    planAnim();
}

void TaskbarWindow::renderToWait()
{
    const RenderWatch::View v = m_renderTrack.view();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!Settings::get().taskbarWait || v.phase != RenderWatch::Phase::Done || m_wait.renderDoneAt <= 0 || now - m_wait.renderDoneAt < WaitAfterMs
        || m_menuFor == QLatin1String(RenderId) || hovered(RenderId))
        return;
    const QString name = QFileInfo(v.job.output).fileName();
    const PanelWait::Item it{PanelWait::What::Render, QStringLiteral("render:%1:%2").arg(v.job.key).arg(v.job.start), v.sure ? TXT("Рендер готов") : TXT("Рендер закончился"),
                             name.isEmpty() ? RenderWatch::appName(v.job.app) : name, v.job.output, v.job.exe, m_wait.renderDoneAt};
    const QRectF from = shownRect(RenderId);
    m_renderTrack.dismiss();
    flyToWait(from, it, false);
}

QPixmap TaskbarWindow::waitIcon(const PanelWait::Item& it)
{
    const int px = qRound(GlyphBox * devicePixelRatioF());
    if (it.what == PanelWait::What::Claude)
    {
        for (const AppGroup& g : std::as_const(m_state.groups))
            if (isClaude(g) && !g.icon.isNull())
                return g.icon;
        return {};
    }
    if (it.exe.isEmpty())
        return {};
    if (!m_wait.icons.contains(it.exe))
        m_wait.icons.insert(it.exe, WinShell::loadIcon(it.exe, px * 2).scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    return m_wait.icons.value(it.exe);
}

QSize TaskbarWindow::waitSize(bool compact) const
{
    if (TaskbarSide::on())
        return {36, CellH};
    if (compact)
        return {GlyphBox + 4, CellH};
    const int text = qMax(QFontMetrics(textFont(Theme::Scale::FontSmall, true)).horizontalAdvance(TXT("Ждёт вас")),
                          widthOf(numFont(Theme::Scale::FontCaption, false), PanelWait::countText(m_wait.shownCount)));
    return {4 + GlyphBox - 4 + text + 8, CellH};
}

void TaskbarWindow::paintWait(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QRectF tr(r.left() + GlyphBox, r.top(), r.right() - 6 - r.left() - GlyphBox, r.height());
    const bool side = TaskbarSide::standing, text = !side && tr.width() > 24;
    // Пока в списке есть напоминание, которого не видели, точка пульсирует
    const qreal k = planPulse();
    QColor dot = Theme::Signal.color();
    dot.setAlphaF(static_cast<float>(dot.alphaF() * (1 - 0.15 * k)));
    p.setPen(Qt::NoPen);
    p.setBrush(dot);
    p.drawEllipse(QPointF(text ? r.left() + 11 : r.center().x(), side ? r.top() + 10 : r.center().y()), 3 + 2 * k, 3 + 2 * k);
    if (side) // под точкой — сколько дел
    {
        p.setFont(numFont(12));
        p.setPen(Theme::TextColor.color());
        p.drawText(QRectF(r.left(), r.top() + 16, r.width(), 17), Qt::AlignCenter, QString::number(m_wait.shownCount));
    }
    const QString first = m_inkPass && !m_wait.items.isEmpty() ? m_wait.items.first().title : QString();
    const bool fits = !first.isEmpty() && widthOf(numFont(Theme::Scale::FontCaption, false), first) <= tr.width();
    if (text) // под курсором — первое из списка, если помещается целиком
        twoLines(p, tr, textFont(Theme::Scale::FontSmall, true), numFont(Theme::Scale::FontCaption, false), TXT("Ждёт вас"),
                 fits ? first : PanelWait::countText(m_wait.shownCount), meta);
}

void TaskbarWindow::openWait()
{
    syncWait(); // «вчера» у напоминаний — на сейчас
    if (m_preview || m_wait.items.isEmpty())
        return;
    const QString id = QLatin1String(WaitId);
    if (Flyout* cur = Flyout::current(); cur && cur->triggerId() == id)
    {
        cur->closeAnimated();
        return;
    }
    QRect anchor;
    for (const Cell& c : std::as_const(m_layout.cells))
        if (m_items[c.item].widgetId == id)
            anchor = toGlobal(m_layout.islands[c.island].rect);
    if (anchor.isNull())
        return;
    hideTip();
    auto* fly = new WaitFlyout(flyLook(), m_wait.items, [self = QPointer<TaskbarWindow>(this)](const PanelWait::Item& it) { return self ? self->waitIcon(it) : QPixmap(); });
    fly->setTrigger(id, anchor);
    // Из обработчика мыши самого окна: действие — следующим проходом цикла событий
    connect(fly, &WaitFlyout::opened, this, &TaskbarWindow::openWaitItem, Qt::QueuedConnection);
    connect(fly, &WaitFlyout::removed, this, &TaskbarWindow::removeWait, Qt::QueuedConnection);
    connect(fly, &WaitFlyout::again, this, [this](const PanelWait::Item& it) {
        if (it.what == PanelWait::What::Plan) // у напоминания эта кнопка — «Готово»
        {
            if (const Plans::Due* d = planFind(it.key))
                planDone(Plans::Due(*d));
            return;
        }
        waitAgain(it);
    }, Qt::QueuedConnection);
    connect(fly, &WaitFlyout::dragOut, this, [this](const PanelWait::Item& it) {
        const QPointer<TaskbarWindow> self(this);
        if (dragFile(it.file, QFileIconProvider().icon(QFileInfo(it.file)).pixmap(32)) && self)
            removeWait(it);
    }, Qt::QueuedConnection);
    fly->popup(anchor);
    planSee(); // список открыли — точка успокаивается
}

void TaskbarWindow::openWaitItem(const PanelWait::Item& it)
{
    if (it.what == PanelWait::What::Plan)
    {
        const Plans::Due* d = planFind(it.key); // щелчок по строке «сделано» не означает: она остаётся
        planOpenWindow(d ? d->id : QString());
        return;
    }
    removeWait(it);
    if (it.what == PanelWait::What::Claude)
        openClaude();
    else if (!it.file.isEmpty())
        showFile(it.file);
    else if (!it.exe.isEmpty())
        showProgram(it.exe);
}

// ---------- меню временных островов ----------

bool TaskbarWindow::hasTempMenu(const QString& id)
{
    return id == QLatin1String("~event") || id == QLatin1String("~render") || id == QLatin1String(LoadId) || id == QLatin1String(WaitId);
}

void TaskbarWindow::dropRender()
{
    for (const RenderWatch::Job& j : std::as_const(m_renderRunning))
    {
        m_renderHidden.removeIf([&j](const RenderWatch::Job& h) { return PanelHide::sameRender(h, j); });
        m_renderHidden.append(j);
    }
    while (m_renderHidden.size() > 32)
        m_renderHidden.removeFirst();
    m_renderRunning.clear();
    // Вместе с видом уходит и «усыпить после рендера»: компьютер не должен уснуть от того, чего на панели не видно
    m_renderTrack.setView({});
    syncRenderIsland();
}

void TaskbarWindow::hideLoads()
{
    const QList<quint64> ids = m_wait.track.known();
    m_loadHidden.unite(QSet<quint64>(ids.cbegin(), ids.cend()));
    dropLoad(false);
    scanLoads(); // чтобы слежение забыло их сейчас
}

void TaskbarWindow::clearWait()
{
    for (const PanelWait::Item& it : std::as_const(m_wait.items))
        if (it.what == PanelWait::What::Claude)
            m_wait.seen.insert(it.key);
    m_wait.finished.clear();
    planForget();
    syncWait();
}

void TaskbarWindow::fillTempMenu(PanelMenu& m, const QString& id)
{
    using RenderWatch::Phase;
    const auto add = [this, &m](const QString& title, auto act) { connect(m.addAction(title), &QAction::triggered, this, act); };
    if (id == QLatin1String("~event"))
    {
        // Пока меню открыто, может прийти новое копирование: пункты работают с тем, по чему щёлкнули
        const EventInfo e = m_evt;
        const auto close = [this, e] {
            if (m_evt.kind == e.kind && m_evt.png == e.png && m_evt.color == e.color && m_evt.device == e.device)
                hideEventIsland();
        };
        if (e.kind == 1)
        {
            const auto file = [this, e](bool keep) {
                const QString name = TXT("Снимок экрана") + QDateTime::currentDateTime().toString(QStringLiteral(" yyyy-MM-dd HHmmss")) + QStringLiteral(".png");
                const QString path = ClipEvent::writeShot(e.png, name, keep ? ClipEvent::keepDir() : ClipEvent::shotDir());
                if (!path.isEmpty() && !keep)
                    expireShot(path);
                return path;
            };
            add(TXT("Открыть"), [file, close] {
                const QString path = file(false);
                close();
                if (!path.isEmpty())
                    WinShell::open(path);
            });
            add(TXT("Копировать"), [e, close] {
                QImage img;
                if (img.loadFromData(e.png, "PNG"))
                    QGuiApplication::clipboard()->setImage(img); // своё копирование остров не показывает
                close();
            });
            add(TXT("Показать в папке"), [file, close] {
                const QString path = file(true); // временный файл через 10 минут исчез бы: кладём в «Изображения»
                close();
                if (!path.isEmpty())
                    showFile(path);
            });
            m.addSeparator();
        }
        else if (e.kind == 3)
            add(TXT("Копировать RGB для Unreal"), [e, close] {
                QGuiApplication::clipboard()->setText(ClipEvent::unrealColor(e.color));
                close();
            });
        else if (e.kind == 4)
            add(TXT("Переключить звук сюда"), [this, e, close] {
                Audio::setDefault(e.device);
                pollSound();
                close();
            });
        else if (e.kind == 8 && m_media)
        {
            if (m_state.canPrev)
                add(TXT("Предыдущий трек"), [this] { if (m_media) m_media->command(Media::Command::Previous); });
            add(m_state.playing ? TXT("Пауза") : TXT("Играть"), [this] { togglePlayPause(); });
            if (m_state.canNext)
                add(TXT("Следующий трек"), [this] { if (m_media) m_media->command(Media::Command::Next); });
            if (!m_state.playerApp.isEmpty())
                add(TXT("Открыть программу"), [this] { openPlayerApp(); });
        }
        if (!capsuleIsBase(e.kind))
            add(TXT("Убрать"), close);
    }
    else if (id == QLatin1String(RenderId))
    {
        const QString out = m_render.job.output;
        if (!out.isEmpty())
            add(TXT("Показать в папке"), [out] { showFile(out); });
        add(m_render.sleep ? TXT("Убрать и не усыплять компьютер") : TXT("Убрать"), [this] { dropRender(); });
    }
    else if (id == QLatin1String(LoadId))
    {
        const bool done = m_wait.loadState == 2;
        const QString path = done ? m_wait.done.path : m_wait.load.path;
        if (!path.isEmpty())
            add(TXT("Показать в папке"), [path] { showFile(path); });
        add(TXT("Убрать"), [this, done] {
            if (done)
                dropLoad(false);
            else
                hideLoads();
        });
    }
    else if (id == QLatin1String(WaitId))
    {
        add(TXT("Открыть список"), [this] { openWait(); });
        add(TXT("Очистить всё"), [this] { clearWait(); });
    }
}

void TaskbarWindow::tempMenu(const QString& id, int globalX)
{
    hideTip();
    PanelMenu m(flyLook(), this);
    fillTempMenu(m, id);
    if (m.isEmpty())
        return;
    const QScopedValueRollback<QString> open(m_menuFor, id); // пока меню открыто, остров не уходит
    execMenu(m, globalX);
}

// Узкий остров — значок или точка: без подсказки не понять, что это и что сделает клик. Содержимое буфера не показываем
QString TaskbarWindow::tempTip(const Hit& h) const
{
    if (h.item < 0 || h.item >= m_items.size() || h.part > 0)
        return {};
    const QString& id = m_items[h.item].widgetId;
    int full = 0;
    if (id == QLatin1String("~event"))
        full = eventSize(false).width();
    else if (id == QLatin1String(RenderId))
        full = renderSize(false).width();
    else if (id == QLatin1String(LoadId))
        full = loadSize(false).width();
    else if (id == QLatin1String(WaitId))
        full = waitSize(false).width();
    else if (id == QLatin1String("~palette"))
        full = paletteSize(false).width();
    else
        return {};
    for (const Cell& c : m_layout.cells)
        if (c.item == h.item && c.rect.width() >= full - 4)
            return {};
    const QChar nl = QLatin1Char('\n');
    if (id == QLatin1String("~event"))
    {
        switch (m_evt.kind)
        {
        case 1: return TXT("Снимок экрана") + nl + TXT("Нажмите, чтобы открыть, или перетащите в программу");
        case 2: return TXT("Скопировано") + QStringLiteral(": ") + m_evt.sub + nl + TXT("Нажмите, чтобы убрать");
        case 3: return TXT("Цвет") + nl + TXT("Нажмите: RGB для Unreal");
        case 4: return m_evt.title + nl + m_evt.sub + nl + TXT("Нажмите, чтобы переключить звук сюда");
        case 5: return m_evt.title + nl + m_evt.sub + nl + TXT("Нажмите, чтобы убрать");
        case 8: return m_evt.title + nl + m_evt.sub;
        default: return {};
        }
    }
    if (id == QLatin1String(RenderId))
    {
        const auto [title, sub] = renderTexts();
        return RenderWatch::appName(m_render.job.app) + nl + title + QStringLiteral(" · ") + sub + nl + TXT("Нажмите, чтобы открыть окно программы");
    }
    if (id == QLatin1String(LoadId))
        return m_wait.loadShown == 2 ? loadTip() : loadTip() + nl + TXT("Нажмите, чтобы открыть папку загрузок");
    if (id == QLatin1String(WaitId))
        return TXT("Ждёт вас") + QStringLiteral(": ") + PanelWait::countText(m_wait.shownCount) + nl + TXT("Нажмите, чтобы открыть список");
    return TXT("Палитра") + QStringLiteral(": ") + PaletteFile::countText(static_cast<int>(m_work.colors.size())) + nl + TXT("Нажмите, чтобы открыть список");
}

// ---------- живая кромка ----------

void TaskbarWindow::readTimerFile()
{
    if ((m_preview && !m_previewAnim) || !m_wait.timerWatch)
        return;
    QString stamp;
    for (const QString& path : {TimerFile::path(), TimerFile::listPath()})
        if (const QFileInfo fi(path); fi.exists())
            stamp += QStringLiteral("%1:%2;").arg(fi.lastModified().toMSecsSinceEpoch()).arg(fi.size());
    if (stamp == m_wait.timerStamp && !stamp.isEmpty())
        return; // в этой папке пишут и другие виджеты
    m_wait.timerStamp = stamp;
    m_wait.timers = TimerFile::keepOver(m_wait.timers, TimerFile::readAll());
    finishTimers(); // закончились, пока панель не работала
    syncEdge();
    feedTimers();
}

void TaskbarWindow::updateEdge()
{
    if (!m_fullscreen)
        update(QRect(0, qRound(edgeTop(TimerFile::MaxShown)), width(), EdgeH * TimerFile::MaxShown));
}

// Ход линии: перерисовываем только кусочек у её конца, поэтому частые кадры почти ничего не стоят
void TaskbarWindow::updateEdgeTips(qint64 now)
{
    if (m_fullscreen)
        return; // не рисуем — и не запоминаем: после полного экрана обновится весь пройденный путь
    WaitUi& u = m_wait;
    QList<qreal> tips;
    for (const TimerFile::Run& r : std::as_const(u.timers))
        tips.append(r.done(now) * width());
    if (tips.size() != u.tips.size())
        updateEdge();
    else
        for (int i = 0; i < tips.size(); ++i)
        {
            const int l = qFloor(qMin(tips[i], u.tips[i])) - 2, r = qCeil(qMax(tips[i], u.tips[i])) + 2;
            update(QRect(l, qRound(edgeTop(TimerFile::MaxShown)), r - l, EdgeH * TimerFile::MaxShown));
        }
    u.tips = tips;
}

void TaskbarWindow::syncEdge()
{
    WaitUi& u = m_wait;
    if (m_preview || !u.edgeTick)
        return;
    const bool lines = Settings::get().taskbarEdge, own = hasWidget(QStringLiteral("timer")); // линии сверху и свой островок независимы
    const bool set = lines || own || u.timersAsked;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (std::any_of(u.timers.cbegin(), u.timers.cend(), [now](const TimerFile::Run& r) { return !r.on(now) && !r.paused() && !r.over(); }))
        finishTimers();
    bool gone = false;
    QList<std::pair<TimerFile::Run, QRectF>> ended;
    const QString host = timerHost();
    QRectF label = host == QLatin1String("~event") && m_evt.kind != 9 ? QRectF() : shownRect(host.toLatin1().constData());
    if (own)
        label.setLeft(qMin(label.left() + CellW, label.right()));
    if (label.width() < 8)
        label = {};
    const QList<QRectF> cells = label.isEmpty() ? QList<QRectF>() : edgeCells(label);
    const int textDx = cells.size() > 1 ? MarkW : 0;
    for (int i = static_cast<int>(u.timers.size()) - 1; i >= 0; --i)
        if (u.timers[i].over() && (now - u.timers[i].overAt >= TimerFile::OverMs || !set || !overlaysAllowed()))
        {
            ended.prepend({u.timers.takeAt(i), cells.value(i)});
            gone = true;
        }
    for (const auto& [r, cell] : std::as_const(ended))
        timerToWait(r, set && !cell.isEmpty() ? cell.adjusted(1, 1, -1, -1) : QRectF(), textDx);
    const bool over = set && std::any_of(u.timers.cbegin(), u.timers.cend(), [](const TimerFile::Run& r) { return r.over(); });
    const bool runs = over || (set && std::any_of(u.timers.cbegin(), u.timers.cend(), [now](const TimerFile::Run& r) { return r.on(now); }));
    const bool timer = set && !u.timers.isEmpty();
    const bool render = lines && m_renderOn && m_render.phase == RenderWatch::Phase::Running && m_render.job.pct >= 0 && m_render.more == 0;
    const bool on = (lines && timer) || render;
    // Таймер на паузе уступает линию рендеру
    const qreal to = timer && (runs || !render) ? u.timers.first().done(now) : render ? qBound(0, m_render.job.pct, 100) / 100.0 : u.edgeTo;
    u.linesOn = timer && (runs || !render);
    QString key; // островок меняет ширину только вместе с составом таймеров
    for (const TimerFile::Run& r : std::as_const(u.timers))
        key += r.key + QLatin1Char('|') + r.name + (r.total >= 3600000 ? QLatin1Char('h') : QLatin1Char('m'));
    if (timer != u.labelOn || key != u.labelKey)
    {
        const bool more = timer && key.size() >= u.labelKey.size();
        u.labelOn = timer;
        u.labelKey = key;
        if (!own)
            waitRelayout(more);
        else if (!u.hold)
            relayout();
        syncCapsule();
        updateEdge();
        feedTimers();
    }
    if (runs)
    {
        int ms = 1000;
        for (const TimerFile::Run& r : std::as_const(u.timers))
            if (r.on(now))
                ms = qMin(ms, TimerFile::tickMs(r.total, width() * devicePixelRatioF()));
        if (!lines || m_fullscreen || m_gameShow || !canAnimate())
            ms = qMax(ms, 250); // линии не видно или движение выключено: частые кадры ни к чему
        if (over)
        {
            const bool hop = std::any_of(u.timers.cbegin(), u.timers.cend(), [now](const TimerFile::Run& r) { return r.over() && TimerFile::hopping(now - r.overAt); });
            ms = !canAnimate() ? 250 : hop ? 8 : 16;
        }
        if (!u.edgeTick->isActive() || u.edgeTick->interval() != ms)
            u.edgeTick->start(ms);
    }
    else
        u.edgeTick->stop();
    qint64 sec = 0; // подпись меняется раз в секунду — чаще её не рисуем
    for (const TimerFile::Run& r : std::as_const(u.timers))
        sec = sec * 100003 + (r.remaining(now) + 999) / 1000 * 2 + r.paused();
    const bool ticked = sec != u.labelSec;
    if (!m_fullscreen)
        u.labelSec = sec;
    if (timer && !m_fullscreen && (ticked || over || !runs))
        updateItem(host);
    if (over)
        updateEdge();
    else if (runs && lines)
        updateEdgeTips(now); // остальные отрезки двигаются без своей анимации
    if (gone) // линия уже погасла сама: без возврата к прежнему цвету
    {
        u.edgeAnim->stop();
        u.edgeOn = on;
        u.edgeA = on ? 1 : 0;
        u.edgeV = u.edgeTo = to;
        updateEdge();
        return;
    }

    if (on == u.edgeOn && qFuzzyCompare(1 + to, 1 + u.edgeTo))
        return;
    const bool small = on && u.edgeOn && qAbs(to - u.edgeTo) < 0.005; // ход таймера: линия и так едет по пикселю
    if (on && !u.edgeOn && u.edgeA <= 0)
        u.edgeV = to;
    u.edgeOn = on;
    u.edgeTo = to;
    if (small && u.edgeAnim->state() == QAbstractAnimation::Running)
        return; // анимация идёт к edgeTo — новую цель она уже видит
    if (small || !canAnimate())
    {
        u.edgeAnim->stop();
        u.edgeA = on ? 1 : 0;
        u.edgeV = to;
        if (!small || !u.linesOn)
            updateEdge(); // ход таймера уже обновлён у конца линии
        return;
    }
    u.edgeAnim->stop();
    u.fromA = u.edgeA;
    u.fromV = u.edgeV;
    u.edgeAnim->start();
}

// Закончившиеся: звук, пульсация на панели, потом строка в «Ждёт вас». Таймер виджета звучит сам
void TaskbarWindow::finishTimers()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QList<TimerFile::Run> done = TimerFile::takeFinished(now);
    for (TimerFile::Run& r : m_wait.timers)
        if (!r.on(now) && !r.paused() && !r.over())
            r.overAt = now;
    feedTimers();
    for (const TimerFile::Run& r : done) // закончились без нас — сразу в список
        if (std::none_of(m_wait.timers.cbegin(), m_wait.timers.cend(), [&r](const TimerFile::Run& o) { return o.key.mid(1) == r.key; }))
            timerToWait(r);
    if (!done.isEmpty())
        QApplication::beep();
}

void TaskbarWindow::timerToWait(const TimerFile::Run& r, const QRectF& from, int textDx)
{
    flyToWait(from, {PanelWait::What::Timer, QStringLiteral("timer:%1:%2").arg(r.key).arg(r.end), r.name.isEmpty() ? TXT("Таймер") : r.name, TXT("Время вышло"), {}, {}, r.end}, true);
    if (!m_wait.flights.isEmpty())
    {
        m_wait.flights.last().textDx = textDx;
        m_wait.flights.last().color = r.color;
    }
}

// Закончившийся увидели: пульсация больше не нужна, в список он не идёт
void TaskbarWindow::dismissTimer(const QString& key)
{
    m_wait.timers.removeIf([&key](const TimerFile::Run& r) { return r.over() && r.key == key; });
    syncEdge();
    feedTimers();
}

bool TaskbarWindow::isTimers(int item) const
{
    return item >= 0 && item < m_items.size() && (m_items[item].widgetId == QLatin1String(EdgeId) || m_items[item].widgetId == QLatin1String("timer")
                                                              || (m_items[item].widgetId == QLatin1String("~event") && m_evt.kind == 9));
}

QRectF TaskbarWindow::timerArea(int item, const QRectF& cell) const
{
    if (m_items[item].widgetId != QLatin1String("timer"))
        return cell;
    return cell.width() > CellW + 8 && m_wait.labelOn ? TaskbarSide::within(cell, cell.adjusted(CellW, 0, 0, 0)) : QRectF();
}

int TaskbarWindow::timerItemWidth(bool compact) const
{
    return CellW + (m_wait.labelOn && !m_wait.timers.isEmpty() ? edgeLabelSize(compact).width() : 0);
}

void TaskbarWindow::paintTimerItem(QPainter& p, const QRectF& r, qreal hov, qreal down, qreal flash, const QColor& meta) const
{
    const QRectF ic(r.left(), r.top(), CellW, r.height());
    if (hov > 0 || down > 0 || flash > 0)
    {
        p.save();
        QColor c = Theme::TileHover.color();
        c.setAlphaF(static_cast<float>(c.alphaF() * qMin<qreal>(1, qMax(hov, flash) + down * 0.5)));
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.setRenderHint(QPainter::Antialiasing);
        p.drawRoundedRect(ic, plateRad(ic), plateRad(ic));
        p.restore();
    }
    const QColor fg = Theme::TextColor.color();
    if (m_wait.pullX >= 0)
    {
        p.setFont(numFont(Theme::Scale::FontBody, true));
        p.setPen(m_wait.pullMin > 0 ? fg : meta);
        p.drawText(ic, Qt::AlignCenter, QString::number(m_wait.pullMin));
    }
    else
    {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        const QPointF c = ic.center();
        p.drawEllipse(c + QPointF(0, 1), 7.5, 7.5);
        p.drawLine(c + QPointF(0, 1), c + QPointF(0, -3));
        p.drawLine(c + QPointF(-2.5, -9), c + QPointF(2.5, -9)); // кнопка сверху: это таймер, а не «который час»
        p.restore();
    }
    if (r.width() > CellW + 8 && m_wait.labelOn && !m_wait.timers.isEmpty())
        paintEdgeLabel(p, r.adjusted(CellW, 0, 0, 0), meta);
}

void TaskbarWindow::openTimers(int item, const QString& tune)
{
    if (m_preview || item < 0 || item >= m_items.size())
        return;
    const QRect isl = islandGlobalRect(item);
    if (isl.isNull())
        return;
    const QString id = m_items[item].instanceId;
    if (Flyout* cur = Flyout::current(); cur && cur->triggerId() == id && cur->tag() == QLatin1String("timer"))
    {
        cur->closeAnimated();
        return;
    }
    hideTip();
    auto* fly = new TimerFlyout(flyLook(), [](int i) { return timerColor(i); });
    fly->setTrigger(id, isl);
    connect(fly, &TimerFlyout::started, this, [this](const QString& name, qint64 ms, int color) { timerStart(name, ms, color); }, Qt::QueuedConnection);
    // Кольцо каплей летит в новый таймер. Он появится чуть позже: started стоит в очереди
    connect(fly, &TimerFlyout::launched, this, [this](const QRect& ring, const QColor& color) {
        if (!canAnimate() || !overlaysAllowed())
            return;
        const QString to = timerHost();
        const auto aim = [this, before = keysOf(m_wait.timers)] {
            for (const TimerFile::Run& r : std::as_const(m_wait.timers))
                if (!before.contains(r.key))
                    return timerSpot(r.key).center();
            return QPointF();
        };
        const QPointer<TaskbarWindow> self(this);
        DropWindow::fly(ring, [self, aim] {
            const QPointF p = self ? aim() : QPointF();
            return p.isNull() ? QPoint() : self->mapToGlobal(p.toPoint());
        }, color, PanelWait::FoldMs, PanelWait::FlyMs, [self, aim, to, color] {
            if (const QPointF p = self ? aim() : QPointF(); !p.isNull())
            {
                self->m_caught.insert(to, {p, color, QDateTime::currentMSecsSinceEpoch()});
                self->startFly();
            }
        });
    });
    connect(fly, &TimerFlyout::acted, this, [this](const TimerFile::Run& r, TimerFile::Act a) { timerAct(r.key, a); }, Qt::QueuedConnection);
    connect(fly, &TimerFlyout::again, this, &TaskbarWindow::timerAgain, Qt::QueuedConnection);
    connect(fly, &TimerFlyout::dismissed, this, [this](const TimerFile::Run& r) { dismissTimer(r.key); }, Qt::QueuedConnection);
    fly->setData(m_wait.timers, TimerFile::recent());
    if (const QScreen* scr = QGuiApplication::screenAt(isl.center()))
        fly->setRoom(Flyout::roomFor(isl, scr));
    connect(fly, &TimerFlyout::renamed, this, [this](const QString& key, const QString& name) {
        if (TimerFile::setName(key, name))
            timerReload();
    }, Qt::QueuedConnection);
    connect(fly, &TimerFlyout::recolored, this, [this](const QString& key, int color) {
        if (TimerFile::setColor(key, color))
            timerReload();
    }, Qt::QueuedConnection);
    connect(fly, &TimerFlyout::recentChanged, this, [this](const QList<TimerFile::Recent>& list) {
        TimerFile::setRecent(list);
        feedTimers();
    }, Qt::QueuedConnection);
    connect(fly, &TimerFlyout::shifted, this, [this](const QString& key, qint64 ms) {
        if (TimerFile::shift(key, ms))
            timerReload();
    }, Qt::QueuedConnection);
    fly->popup(isl);
    if (!tune.isEmpty())
        fly->tune(tune, true);
}

void TaskbarWindow::timerReload()
{
    m_wait.timerStamp.clear();
    readTimerFile();
    updateEdge();
}

void TaskbarWindow::feedTimers()
{
    if (auto* f = qobject_cast<TimerFlyout*>(Flyout::current()))
        f->setData(m_wait.timers, TimerFile::recent());
}

void TaskbarWindow::timerStart(const QString& name, qint64 ms, int color)
{
    if ((m_preview && !m_previewAnim) || !TimerFile::add(name, ms, color))
        return;
    m_wait.timersAsked = true;
    if (!m_wait.timerWatch && !m_preview)
        syncWaitServices(); // кромка выключена и элемента нет — начинаем следить
    m_wait.timerStamp.clear();
    readTimerFile();
}

void TaskbarWindow::timerAgain(const TimerFile::Run& run)
{
    const QRectF from = timerSpot(run.key);
    const QSet<QString> before = keysOf(m_wait.timers);
    dismissTimer(run.key);
    timerStart(run.name, 5 * 60000, run.color);
    flyMore(from, before);
}

void TaskbarWindow::waitAgain(const PanelWait::Item& it)
{
    const QRectF from = shownRect(WaitId); // со строкой «Ждёт вас» может уйти и сам островок
    const QSet<QString> before = keysOf(m_wait.timers);
    removeWait(it);
    timerStart(it.title == TXT("Таймер") ? QString() : it.title, 5 * 60000);
    flyMore(from, before);
}

QRectF TaskbarWindow::timerSpot(const QString& key) const
{
    for (const Cell& c : m_layout.cells)
        if (isTimers(c.item))
        {
            const QList<QRectF> parts = edgeCells(timerArea(c.item, QRectF(c.rect)));
            for (int i = 0; i < parts.size(); ++i)
                if (m_wait.timers[i].key == key)
                    return parts[i];
        }
    return {};
}

// Таймер уже идёт; капля только показывает, где он теперь стоит
void TaskbarWindow::flyMore(const QRectF& from, const QSet<QString>& before)
{
    for (const TimerFile::Run& r : std::as_const(m_wait.timers))
        if (!before.contains(r.key))
        {
            const QString key = r.key, to = timerHost();
            if (!spot(to).isEmpty())
                fly({.from = from, .to = to, .aim = [this, key] { return timerSpot(key).center(); }, .color = timerColor(r.color), .fold = 140, .ms = 400});
            return;
        }
}

// От значка-часов вверх, к линии, и вдоль неё: длина — минуты. Вбок сразу — обычный перенос островка
bool TaskbarWindow::timerPull(const QPoint& pos)
{
    if (m_wait.pullX < 0)
    {
        if (!isTimers(m_press.item) || m_press.part != 0)
            return false;
        const QPoint d = pos - m_pressPos;
        // Пока направление не ясно, движение держим у себя: иначе перенос островка (он начинается с 6 px) успевает раньше
        if (d.manhattanLength() < PullDecide)
            return true;
        if (-d.y() * 2 < qAbs(d.x()))
            return false; // явно вбок или вниз — перенос
        hideTip();
        setCursor(Qt::SizeHorCursor);
    }
    const QPoint moved = pos - m_pressPos;
    const int tear = tearUp(this);
    const bool canTear = freeMode() && !m_pressIslKey.isEmpty();
    if (const QPoint d = moved; -d.y() > tear && -d.y() > qAbs(d.x()) && canTear)
    {
        timerPullEnd(false);
        m_wait.torn = true; // дальше — обычный перенос: ячейка отделяется сама
        return false;
    }
    m_wait.pullX = qBound(0, pos.x(), width());
    m_wait.pullMin = TimerFile::pullMinutes(pos.x() - m_pressPos.x());
    // Подошли к пределу — предупреждаем, чтобы отрыв не был неожиданным
    const bool closing = canTear && -moved.y() > tear * 6 / 10 && -moved.y() > qAbs(moved.x());
    const QString minutes = m_wait.pullMin > 0 ? TXT("%1 мин").arg(m_wait.pullMin) : QString();
    showTip(closing ? (minutes.isEmpty() ? QString() : minutes + QStringLiteral(" · ")) + TXT("ещё выше — отцепится")
                 : !minutes.isEmpty() ? minutes : TXT("Вбок — время, выше — отцепить"), QRect(m_wait.pullX - 1, 0, 2, height()));
    update();
    return true;
}

void TaskbarWindow::timerPullEnd(bool apply)
{
    const int min = m_wait.pullMin;
    m_wait.pullX = -1;
    m_wait.pullMin = 0;
    hideTip();
    m_handCursor = m_gripCursor = false;
    unsetCursor();
    m_hover = hitAt(mapFromGlobal(QCursor::pos()));
    syncHover();
    update();
    if (apply && min > 0)
        timerStart({}, min * 60000LL);
}

void TaskbarWindow::paintPull(QPainter& p) const
{
    if (m_wait.pullX < 0)
        return;
    const qreal from = m_preview ? m_wait.pullX - 300 : m_pressPos.x(), to = m_wait.pullX;
    const QRectF line(qMin(from, to), m_onTop ? edgeTop(1) - 1 : m_fxPad, qAbs(to - from), EdgeH + 1);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    QColor c = timerColor(0);
    if (m_wait.pullMin <= 0)
        c.setAlphaF(c.alphaF() * 0.4f);
    p.setBrush(c);
    p.drawRect(line);
    p.drawEllipse(QPointF(to, line.center().y() + 1), 4, 4);
    p.restore();
}

void TaskbarWindow::timerAct(const QString& key, TimerFile::Act act)
{
    if (m_preview || !TimerFile::apply(key, act))
        return;
    m_wait.timerStamp.clear();
    readTimerFile(); // не ждём, пока сработает слежение за папкой
}

void TaskbarWindow::timerToggle(int part)
{
    if (const TimerFile::Run r = m_wait.timers.value(part - 1); r.over())
    {
        // Под курсором плашка делится пополам: слева «+5 мин», справа «Готово»
        const QRect cell = partRect(m_hover);
        if (!cell.isEmpty() && (mapFromGlobal(QCursor::pos()).x() < cell.center().x()) != TaskbarSide::on()) // столбиком первая половина — верхняя
            timerAgain(r);
        else
            dismissTimer(r.key);
    }
    else if (r.total > 0)
        timerAct(r.key, r.paused() ? TimerFile::Act::Resume : TimerFile::Act::Pause);
}

void TaskbarWindow::timerMenu(int part, int globalX, int item)
{
    const TimerFile::Run r = m_wait.timers.value(part - 1);
    if (r.total <= 0)
        return;
    hideTip();
    PanelMenu m(flyLook(), this);
    if (!r.over())
        connect(m.addAction(r.paused() ? TXT("Продолжить") : TXT("Пауза")), &QAction::triggered, this,
                [this, r] { timerAct(r.key, r.paused() ? TimerFile::Act::Resume : TimerFile::Act::Pause); });
    if (r.over())
        connect(m.addAction(TXT("+5 мин")), &QAction::triggered, this, [this, r] { timerAgain(r); });
    if (!r.over() && r.key.startsWith(QLatin1Char('#')) && item >= 0)
        connect(m.addAction(TXT("Изменить…")), &QAction::triggered, this, [this, r, item] {
            QTimer::singleShot(0, this, [this, r, item] { // меню ещё закрывается
                if (isTimers(item))
                    openTimers(item, r.key);
            });
        });
    connect(m.addAction(r.over() ? TXT("Готово") : TXT("Убрать таймер")), &QAction::triggered, this, [this, r] {
        if (r.over())
            dismissTimer(r.key);
        else
            timerAct(r.key, TimerFile::Act::Reset);
    });
    if (!r.over() && r.key.startsWith(QLatin1Char('#')))
    {
        PanelMenu* sub = m.addMenu(TXT("Цвет"));
        const QStringList names = timerColorNames();
        for (int i = 0; i < names.size(); ++i)
        {
            QPixmap dot(QSize(16, 16) * devicePixelRatioF());
            dot.setDevicePixelRatio(devicePixelRatioF());
            dot.fill(Qt::transparent);
            QPainter p(&dot);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(timerColor(i));
            p.drawEllipse(QRectF(2, 2, 12, 12));
            p.end();
            QAction* a = sub->addAction(QIcon(dot), names[i]);
            a->setEnabled(i != r.color);
            connect(a, &QAction::triggered, this, [this, r, i] {
                if (TimerFile::setColor(r.key, i))
                    timerReload();
            });
        }
    }
    m.addSeparator();
    connect(m.addAction(TXT("Открыть меню")), &QAction::triggered, this, [this] { emit startRequested(); });
    execMenu(m, globalX);
}

QString TaskbarWindow::timerTip(int part) const
{
    const TimerFile::Run r = m_wait.timers.value(part - 1);
    return r.over() ? QString() : r.paused() ? TXT("Продолжить") : TXT("Пауза");
}

void TaskbarWindow::paintEdge(QPainter& p, const QRectF& where, const QRect& dirty) const
{
    const int n = m_wait.linesOn ? qBound(1, static_cast<int>(m_wait.timers.size()), TimerFile::MaxShown) : 1;
    const QRectF area = m_onTop ? where.translated(0, -where.height() * (n - 1)) : where; // сверху линии растут от нижней кромки
    const QRectF all(area.left(), area.top(), area.width(), area.height() * n); // линии вплотную: между ними ничего не просвечивает
    if (m_wait.edgeA <= 0.004 || focusHiding() || m_gameShow || (!dirty.isNull() && !all.toAlignedRect().intersects(dirty)))
        return;
    const qreal op = p.opacity();
    const qint64 now = waitNow();
    p.setOpacity(op * m_wait.edgeA);
    p.fillRect(all, track());
    // Длинные сверху: под короткой линией не остаётся пустой полосы. При обгоне длины равны, и смена мест не видна
    QList<int> order;
    for (int i = 0; i < n; ++i)
        order.append(i);
    std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return m_wait.timers.value(x).done(now) > m_wait.timers.value(y).done(now); });
    for (int row = 0; row < n; ++row)
    {
        const int i = order[row];
        const QRectF r = area.translated(0, row * area.height());
        const TimerFile::Run t = m_wait.linesOn ? m_wait.timers.value(i) : TimerFile::Run();
        const qint64 ms = now - t.overAt;
        const qreal v = t.over() ? TimerFile::sweep(ms) : i == 0 ? m_wait.edgeV : t.done(now);
        p.setOpacity(op * m_wait.edgeA * (t.over() ? TimerFile::pulse(ms) : 1));
        // Конец линии — неполный пиксель: проявляется постепенно, и линия едет, а не шагает
        const qreal dpr = p.device() ? p.device()->devicePixelRatioF() : 1;
        const qreal len = r.width() * qBound(0.0, v, 1.0) * dpr, whole = std::floor(len);
        const QColor col = timerColor(t.color);
        p.fillRect(QRectF(r.left(), r.top(), whole / dpr, r.height()), col);
        QColor tip = col;
        tip.setAlphaF(static_cast<float>(col.alphaF() * (len - whole)));
        p.fillRect(QRectF(r.left() + whole / dpr, r.top(), 1 / dpr, r.height()), tip);
    }
    p.setOpacity(op);
}

int TaskbarWindow::edgeCellWidth(const TimerFile::Run& run, bool compact) const
{
    if (TaskbarSide::on())
        return 34;
    const QFont num = numFont(Theme::Scale::FontCaption, false);
    const QString time = run.total >= 3600000 ? QStringLiteral("8:88:88") : QStringLiteral("88:88");
    const int mark = m_wait.timers.size() > 1 ? MarkW : 0;
    const int name = QFontMetrics(textFont(Theme::Scale::FontSmall, true)).horizontalAdvance(run.name.isEmpty() ? TXT("Таймер") : run.name);
    if (compact) // у ближайшего — ещё имя над временем
    {
        const int i = edgeNearest();
        const bool named = i >= 0 && &m_wait.timers[i] == &run;
        return (named ? qMax(qMin(name, NameShort), widthOf(num, time)) : widthOf(num, time)) + 16 + mark;
    }
    return qMax(qMin(name, NameMax), std::max({widthOf(num, TXT("осталось %1").arg(time)), widthOf(num, TXT("на паузе %1").arg(time)), QFontMetrics(num).horizontalAdvance(TXT("Время вышло"))})) + 16 + mark;
}

int TaskbarWindow::edgeNearest() const
{
    // Идущий важнее стоящего на паузе и уже кончившегося
    int best = -1;
    std::pair<bool, qint64> key;
    for (int i = 0; i < qMin<int>(m_wait.timers.size(), TimerFile::MaxShown); ++i)
    {
        const TimerFile::Run& t = m_wait.timers[i];
        const std::pair<bool, qint64> k{t.paused() || t.over(), t.remaining(waitNow())};
        if (best < 0 || k < key)
        {
            best = i;
            key = k;
        }
    }
    return best;
}

QSize TaskbarWindow::edgeLabelSize(bool compact) const
{
    int w = 0;
    for (int i = 0; i < qMin<int>(m_wait.timers.size(), TimerFile::MaxShown); ++i)
        w += edgeCellWidth(m_wait.timers[i], compact);
    return {qMax(w, 16), CellH};
}

QList<QRectF> TaskbarWindow::edgeCells(const QRectF& r) const
{
    QList<QRectF> out;
    const bool compact = r.width() < edgeLabelSize(false).width() - 1;
    qreal x = r.left();
    for (int i = 0; i < qMin<int>(m_wait.timers.size(), TimerFile::MaxShown); ++i)
    {
        const int w = edgeCellWidth(m_wait.timers[i], compact);
        out.append(TaskbarSide::within(r, QRectF(x, r.top(), w, r.height())));
        x += w;
    }
    return out;
}

void TaskbarWindow::drawRoll(QPainter& p, const QString& key, const QString& text, qint64 value, const QRectF& r, int align) const
{
    if (m_stillDigits || !canAnimate())
    {
        if (!m_stillDigits)
            m_rolls.remove(key);
        p.drawText(r, align, text);
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    Rolling& e = m_rolls[key];
    e.text.set(text, value, now, true);
    if (e.text.rolling(now))
    {
        e.area = p.transform().mapRect(r).toAlignedRect().adjusted(-3, -3, 3, 3); // только сама подпись
        e.busy = true;
        if (!m_rollTick)
        {
            auto* self = const_cast<TaskbarWindow*>(this);
            m_rollTick = new QTimer(self);
            m_rollTick->setTimerType(Qt::PreciseTimer);
            m_rollTick->setInterval(16);
            connect(m_rollTick, &QTimer::timeout, self, &TaskbarWindow::rollStep);
        }
        if (!m_rollTick->isActive())
            m_rollTick->start();
    }
    e.text.paint(p, r, align, now);
}

void TaskbarWindow::rollStep()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool busy = false;
    for (Rolling& e : m_rolls)
        if (e.busy) // последний кадр после конца переката ставит знаки на место
        {
            e.busy = e.text.rolling(now);
            busy = busy || e.busy;
            if (!m_fullscreen)
                QWidget::update(e.area); // она уже в настоящих координатах окна
        }
    if (!busy)
        m_rollTick->stop();
}

// Панель столбиком: таймеры — друг под другом. Закончившийся залит; под курсором сверху «+5», снизу «готово»
void TaskbarWindow::paintSideTimers(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QList<QRectF> cells = edgeCells(TaskbarSide::flat(r));
    for (int i = 0; i < cells.size(); ++i)
    {
        const TimerFile::Run& run = m_wait.timers[i];
        const QRectF c = TaskbarSide::real(cells[i]);
        const bool hot = m_preview ? m_wait.prevHot == i + 1 : isTimers(m_hover.item) && m_hover.part == i + 1 && underMouse();
        const QFont f = numFont(Theme::Scale::FontCaption, false);
        QColor ink = run.paused() ? meta : Theme::TextColor.color();
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        if (run.over())
        {
            const qint64 ms = waitNow() - run.overAt;
            QColor fill = timerColor(run.color);
            ink = Theme::onFill(fill);
            fill.setAlphaF(static_cast<float>(fill.alphaF() * TimerFile::pulse(ms)));
            const QRectF plate = c.adjusted(3, 1, -3, -1);
            p.setBrush(fill);
            p.drawRoundedRect(plate, plateRad(plate), plateRad(plate));
        }
        else if (cells.size() > 1) // несколько — у каждого черта своего цвета
        {
            p.setBrush(timerColor(run.color));
            p.drawRoundedRect(QRectF(c.center().x() - 8, c.bottom() - 6, 16, 2), 1, 1);
        }
        p.setFont(f);
        p.setPen(ink);
        if (run.over() && hot)
        {
            p.drawText(QRectF(c.left(), c.top() + 1, c.width(), c.height() / 2), Qt::AlignCenter, QStringLiteral("+5"));
            p.drawText(QRectF(c.left(), c.center().y() - 1, c.width(), c.height() / 2), Qt::AlignCenter, QStringLiteral("✓"));
        }
        else
            p.drawText(c, Qt::AlignCenter, TimerFile::left(run.over() ? 0 : run.remaining(waitNow())));
        p.restore();
    }
}

void TaskbarWindow::paintEdgeLabel(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QFont num = numFont(Theme::Scale::FontCaption, false);
    const bool full = r.width() >= edgeLabelSize(false).width() - 1;
    const QList<QRectF> cells = edgeCells(r);
    for (int i = 0; i < cells.size(); ++i)
    {
        const TimerFile::Run& run = m_wait.timers[i];
        const QString time = TimerFile::left(run.remaining(waitNow()));
        QRectF c = cells[i];
        if (run.over())
        {
            // Плашка заливается слева направо; под заливкой текст меняет цвет ровно по её краю
            const qint64 ms = waitNow() - run.overAt;
            const QString title = run.name.isEmpty() ? TXT("Таймер") : run.name, sub = full ? TXT("Время вышло") : TimerFile::left(0);
            const bool hot = m_preview ? m_wait.prevHot == i + 1 : isTimers(m_hover.item) && m_hover.part == i + 1 && underMouse();
            const auto text = [&](const QColor& ink, const QColor& dim) {
                if (hot)
                {
                    const qreal half = c.width() / 2;
                    p.setFont(num);
                    p.setPen(ink);
                    p.drawText(QRectF(c.left(), c.top(), half, c.height()), Qt::AlignCenter, full ? TXT("+5 мин") : QStringLiteral("+5"));
                    p.drawText(QRectF(c.left() + half, c.top(), half, c.height()), Qt::AlignCenter, full ? TXT("Готово") : QStringLiteral("✓"));
                    p.fillRect(QRectF(c.left() + half, c.center().y() - 8, 1, 16), dim);
                    return;
                }
                const QRectF t = cells.size() > 1 ? c.adjusted(MarkW, 0, 0, 0) : c;
                if (full)
                {
                    twoLines(p, t.adjusted(8, 0, -6, 0), textFont(Theme::Scale::FontSmall, true), num, title, sub, dim, 0, ink);
                    return;
                }
                p.setFont(num);
                p.setPen(ink);
                p.drawText(t, Qt::AlignCenter, sub);
            };
            const bool flies = Settings::get().taskbarWait && canAnimate(); // улетит каплей — гаснуть не надо
            const bool fading = !flies && ms > TimerFile::OverMs - TimerFile::OverFadeMs / 2;
            const QRectF plate = c.adjusted(1, 1, -1, -1);
            const qreal edge = c.width() * TimerFile::sweep(ms);
            const TimerFile::Hop hop = m_preview || canAnimate() ? TimerFile::hop(ms) : TimerFile::Hop();
            p.save();
            // Сжимается к нижнему краю: приземлилась
            p.translate(c.center().x(), plate.bottom() - hop.up);
            p.scale(1 + hop.squash / 2, 1 - hop.squash);
            p.translate(-c.center().x(), -plate.bottom());
            p.save();
            p.setClipRect(c.adjusted(edge, 0, 0, 0), Qt::IntersectClip);
            text(Theme::TextColor.color(), meta);
            p.restore();
            p.save();
            p.setClipRect(QRectF(c.left(), c.top(), edge, c.height()), Qt::IntersectClip);
            QColor fill = timerColor(run.color);
            const QColor ink = Theme::onFill(fill);
            fill.setAlphaF(static_cast<float>(fill.alphaF() * TimerFile::pulse(ms, !flies)));
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(plate, plateRad(plate), plateRad(plate));
            text(fading ? Theme::TextColor.color() : ink, fading ? meta : ink);
            p.restore();
            p.restore();
            continue;
        }
        if (cells.size() > 1)
        {
            // Метка — тот же ход, что у линии, только снизу вверх
            const QRectF mark(c.left() + 6, c.center().y() - 13, 2, 26);
            p.fillRect(mark, track());
            p.fillRect(mark.adjusted(0, mark.height() * (1 - run.done(waitNow())), 0, 0), timerColor(run.color));
            c.setLeft(c.left() + MarkW);
        }
        const qint64 secs = (run.remaining(waitNow()) + 999) / 1000;
        const QString key = QStringLiteral("tm:") + run.key;
        if (full)
        {
            const QRectF tr = c.adjusted(8, 0, -6, 0);
            const QString sub = m_inkPass && !run.paused() ? TXT("до %1").arg(Lang::locale().toString(QDateTime::fromMSecsSinceEpoch(waitNow() + run.remaining(waitNow())).time(), QStringLiteral("HH:mm")))
                                                           : (run.paused() ? TXT("на паузе %1") : TXT("осталось %1")).arg(time);
            twoLines(p, tr, textFont(Theme::Scale::FontSmall, true), num, run.name.isEmpty() ? TXT("Таймер") : run.name, {}, meta);
            // Под курсором вторая подпись другая: свой ключ, чтобы они не крутились друг в друга
            drawRoll(p, m_inkPass ? key + QLatin1Char('~') : key, QFontMetrics(num).elidedText(sub, Qt::ElideRight, qCeil(tr.width()) + 1), secs,
                     QRectF(tr.left(), tr.center().y(), tr.width(), 16), Qt::AlignLeft | Qt::AlignVCenter);
        }
        else if (i == edgeNearest())
        {
            const QRectF tr = c.adjusted(8, 0, -8, 0);
            twoLines(p, tr, textFont(Theme::Scale::FontSmall, true), num, run.name.isEmpty() ? TXT("Таймер") : run.name, {}, meta);
            p.setFont(num);
            p.setPen(meta);
            drawRoll(p, key, time, secs, QRectF(tr.left(), tr.center().y(), tr.width(), 16), Qt::AlignLeft | Qt::AlignVCenter);
        }
        else
        {
            p.setFont(num);
            p.setPen(run.paused() ? meta : Theme::TextColor.color());
            drawRoll(p, key, time, secs, c, Qt::AlignCenter);
        }
    }
}

// ---------- снимки и проверка ----------

void TaskbarWindow::setPreviewLoad(int kind)
{
    m_wait.loadState = m_wait.loadShown = kind;
    m_wait.load = {true, QStringLiteral("C:/demo/textures_4k.zip.crdownload"), QStringLiteral("textures_4k.zip"), 1288490189, 44040192, 1};
    m_wait.pct = 63;
    m_wait.done = {QStringLiteral("C:/demo/textures_4k.zip"), 2040109466, 0};
}

void TaskbarWindow::setPreviewWait(int n)
{
    using PanelWait::What;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto at = [](int h, int m) { return QDateTime(QDate::currentDate(), QTime(h, m)).toMSecsSinceEpoch(); };
    const QList<PanelWait::Item> demo{{What::Claude, QStringLiteral("1"), TXT("Claude ждёт ответа"), QStringLiteral("StartMenu"), {}, {}, now - 2 * 60000 - 500},
                                      {What::Render, QStringLiteral("2"), TXT("Рендер готов"), QStringLiteral("intro_v07.mp4"), {}, {}, at(14, 51)},
                                      {What::Download, QStringLiteral("3"), TXT("Загрузка готова"), QStringLiteral("textures_4k.zip"), {}, {}, at(14, 40)}};
    m_wait.items.clear();
    for (int i = 0; i < n; ++i)
        m_wait.items.append(demo[i % demo.size()]);
    m_wait.shownCount = n;
}

void TaskbarWindow::setPreviewEdge(int kind)
{
    m_wait.edgeA = kind > 0 ? 1 : 0;
    m_wait.edgeV = kind == 1 ? 0.64 : 0.28;
    m_wait.labelOn = kind >= 2;
    m_wait.prevNow = 1000000;
    m_wait.linesOn = kind >= 2;
    m_wait.timers = {{1000000 + 432000, 600000, 0, {}, {}}};
    if (kind == 3)
        m_wait.timers = {{0, 600000, 432000, {}, {}, 0}};
    if (kind >= 4)
        m_wait.timers = {{1000000 + 432000, 600000, 0, {}, TXT("Рендер")}, {1000000 + 550000, 1500000, 0, {}, TXT("Перерыв")}};
    if (kind >= 4)
        m_wait.timers[1].color = 1;
    if (kind == 5)
        m_wait.timers.append({0, 600000, 290000, {}, {}});
    if (kind == 5)
        m_wait.timers[2].color = 2;
    if (kind == 9) // курсор над закончившимся
        m_wait.prevHot = 2;
    if (kind == 10) // протягивают
        m_wait.pullX = 900, m_wait.pullMin = TimerFile::pullMinutes(300);
    if (kind >= 6) // 6 — плашка заливается, 7 — пульсирует, 8 — в верхней точке прыжка
        m_wait.timers[1].overAt = m_wait.prevNow - (kind == 6 ? 150 : TimerFile::SweepMs + (kind == 7 ? 1400 : 150));
}

QImage TaskbarWindow::timerListShot(bool custom, bool tune)
{
    setPreviewEdge(5);
    m_wait.timers[1].overAt = m_wait.prevNow - 3000;
    TimerFlyout f(m_look, [](int i) { return timerColor(i); });
    f.setData(m_wait.timers, {{TXT("Рендер"), 600000}, {TXT("Перерыв"), 1300000}});
    if (tune)
    {
        for (int i = 0; i < m_wait.timers.size(); ++i)
            m_wait.timers[i].key = QStringLiteral("#%1").arg(i);
        f.setData(m_wait.timers, {});
        f.tune(m_wait.timers[0].key, false);
    }
    return f.snapshot(m_wait.prevNow, custom ? 5125 : 0);
}

QImage TaskbarWindow::waitListShot(int hover)
{
    if (m_wait.items.isEmpty())
        setPreviewWait(3);
    const QDateTime today(QDate::currentDate(), QTime(9, 0));
    m_plan.listed = {{QStringLiteral("a"), QStringLiteral("Отправить черновик"), today.addDays(-1).addSecs(8 * 3600), true},
                     {QStringLiteral("b"), QStringLiteral("Позвонить в сервис"), today, false}};
    m_wait.items = planRows() + m_wait.items;
    WaitFlyout f(m_look, m_wait.items, [this](const PanelWait::Item& it) { return waitIcon(it); });
    return f.snapshot(hover);
}

void TaskbarWindow::selfTestWait(QStringList& bad)
{
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("«Ждёт вас» и загрузка: ") + what;
    };
    {
        // Время на циферблате: кнопки прибавляют, Enter запускает; окошко только шлёт сигнал, файл не трогает
        TimerFlyout f(m_look, [](int i) { return timerColor(i); });
        f.snapshot(1, 0);
        bad << TimeDial::selfTest(&f);
        TimeDial* d = f.findChild<TimeDial*>(QString(), Qt::FindDirectChildrenOnly);
        qint64 got = 0;
        connect(&f, &TimerFlyout::started, &f, [&got](const QString&, qint64 ms, int) { got = ms; });
        const auto key = [d](int k, const QString& s) {
            QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier, s);
            QCoreApplication::sendEvent(d, &e);
        };
        const auto chip = [&f](int i) {
            const QPointF at = QPointF(f.innerOrigin()) + QPointF(i * 64 + 29, TimerFlyout::EditH + 8 + 16);
            for (const QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
            {
                QMouseEvent e(t, at, f.mapToGlobal(at), Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(&f, &e);
            }
        };
        check(d && d->value() == 0, QStringLiteral("таймер открывается с нуля"));
        if (d)
        {
            key(Qt::Key_Return, QStringLiteral("\r"));
            check(got == 0, QStringLiteral("ноль не запускаем"));
            chip(2);
            chip(3);
            check(got == 0 && d->value() == 70 * 60, QStringLiteral("«+25» и «+45» прибавляют, а не запускают"));
            chip(4);
            check(d->value() == 0, QStringLiteral("«Сброс»"));
            for (const QChar c : QStringLiteral("21:40"))
                key(0, QString(c));
            key(Qt::Key_Return, QStringLiteral("\r"));
            check(got == 1300000 && d->value() == 0 && d->part() == TimeDial::Part::Minutes, QStringLiteral("вписали 21:40, запустили — снова ноль"));
        }
        // Правка идущего: название, цвет, время
        TimerFile::Run a;
        a.key = QStringLiteral("#a"), a.name = QStringLiteral("Чай"), a.total = 600000, a.end = 500000;
        TimerFile::Run w = a;
        w.key = QStringLiteral("timer");
        QStringList log;
        connect(&f, &TimerFlyout::renamed, &f, [&log](const QString& k, const QString& n) { log << k + n; });
        const int plain = (f.setData({a, w}, {}), f.height());
        QLineEdit* n = f.findChild<QLineEdit*>(QStringLiteral("rename"));
        f.tune(a.key, false);
        check(n && n->isVisibleTo(&f) && n->text() == a.name && f.height() == plain + TimerFlyout::TuneH, QStringLiteral("правка таймера раскрылась"));
        if (n)
        {
            n->setText(QStringLiteral(" Кофе "));
            f.setData({a, w}, {});
            check(n->text() == QLatin1String(" ") + QStringLiteral("Кофе "), QStringLiteral("обновление данных не стирает то, что печатают"));
            f.tune({}, false);
            check(log == QStringList{QStringLiteral("#aКофе")} && !n->isVisibleTo(&f) && f.height() == plain, QStringLiteral("новое название"));
            f.setData({a, w}, {});
            f.tune(a.key, false);
            n->setText(QStringLiteral("x"));
            f.setData({w}, {}); // убрали, пока правили
            check(log.size() == 1 && !n->isVisibleTo(&f), QStringLiteral("таймер убрали во время правки"));
        }
        const TimerFile::Recent rec{QStringLiteral("Чай"), 300000};
        f.setData({w, w, w, w, w, w}, {rec, rec, rec});
        const int tall = f.islandRect().height();
        f.setRoom(tall - 1);
        check(f.islandRect().height() == tall - TimerFlyout::RecentH, QStringLiteral("«Недавние» — сколько влезло"));
        // Крестик у недавнего, «Убрать все», «Вернуть»
        f.setRoom(0);
        const TimerFile::Recent r2{QStringLiteral("Кофе"), 240000}, r3{QString(), 1300000};
        f.setData({}, {rec, r2, r3});
        QList<TimerFile::Recent> kept;
        qint64 ran = 0;
        connect(&f, &TimerFlyout::recentChanged, &f, [&kept](const QList<TimerFile::Recent>& l) { kept = l; });
        connect(&f, &TimerFlyout::started, &f, [&ran](const QString&, qint64 ms, int) { ran = ms; });
        const auto click = [&f](int fromRight, int fromBottom) { // от правого нижнего угла содержимого
            const QRect isl = f.islandRect();
            const QPointF at(f.innerOrigin().x() + TimerFlyout::InnerW - fromRight, isl.bottom() + 1 - (f.innerOrigin().y() - isl.top()) - fromBottom);
            for (const auto t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
            {
                QMouseEvent e(t, at, f.mapToGlobal(at), Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(&f, &e);
            }
        };
        constexpr int R = TimerFlyout::RecentH;
        const int full = f.islandRect().height();
        click(12, R + R / 2);
        check(kept == QList<TimerFile::Recent>{rec, r3} && ran == 0 && f.islandRect().height() == full - R, QStringLiteral("крестик убирает только свою строку и ничего не запускает"));
        click(20, 2 * R + 13);
        check(kept.isEmpty() && f.islandRect().height() == full - 3 * R, QStringLiteral("«Убрать все»"));
        click(20, 13);
        check(kept == QList<TimerFile::Recent>{rec, r2, r3} && f.islandRect().height() == full, QStringLiteral("«Вернуть» возвращает всё убранное"));
        click(150, R / 2);
        check(ran == r3.ms, QStringLiteral("щелчок по недавнему запускает"));
    }
    Settings& st = Settings::get();
    const int savedMode = st.taskbarMode;
    const bool saved[3] = {st.taskbarDownloads, st.taskbarWait, st.taskbarEdge};
    st.taskbarDownloads = st.taskbarWait = st.taskbarEdge = true;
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
    const auto overlaps = [this](int w) {
        for (int i = 0; i < m_layout.islands.size(); ++i)
        {
            if (m_layout.islands[i].rect.left() < 0 || m_layout.islands[i].rect.right() >= w)
                return true;
            for (int j = i + 1; j < m_layout.islands.size(); ++j)
                if (m_layout.islands[i].rect.intersects(m_layout.islands[j].rect))
                    return true;
        }
        return false;
    };
    const QString load = QLatin1String(LoadId), wait = QLatin1String(WaitId), edge = QLatin1String(EdgeId), dockKey = QStringLiteral("ap");
    for (int mode = 0; mode <= 2; ++mode)
        for (const int w : {1600, 2560, 3440})
        {
            st.taskbarMode = mode;
            QWidget::resize(w, height());
            m_islSnap.clear();
            m_wait = WaitUi();
            m_items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                         {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                         {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 1},
                                         {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true);
            relayout();
            const QString tag = QStringLiteral("режим %1, ширина %2: ").arg(mode).arg(w);
            const QHash<QString, QRect> before = snapshot();
            const QRect dock = before.value(dockKey);
            check(!before.contains(load) && !before.contains(wait) && !before.contains(edge), tag + QStringLiteral("событий нет — островов нет"));
            for (const int kind : {1, 2})
            {
                setPreviewLoad(kind);
                relayout();
                const QHash<QString, QRect> now = snapshot();
                check(now.contains(load) && !overlaps(w) && now.value(dockKey) == dock, tag + QStringLiteral("остров загрузки (%1)").arg(kind));
                for (const Cell& c : std::as_const(m_layout.cells))
                    if (m_items[c.item].widgetId == load)
                    {
                        check(loadButtons(QRectF(c.rect)).size() == (kind == 2 ? 2 : 0), tag + QStringLiteral("кнопки загрузки"));
                        for (const RenderBtn& b : loadButtons(QRectF(c.rect)))
                            check(hitAt(b.rect.center().toPoint()).part == b.part && c.rect.contains(b.rect.toAlignedRect()), tag + QStringLiteral("кнопка загрузки %1 не нажимается").arg(b.part));
                    }
            }
            setPreviewWait(3);
            relayout();
            const QHash<QString, QRect> waiting = snapshot();
            const QRect wr = waiting.value(wait);
            check(!wr.isNull() && (w < 2560 || wr.left() > dock.right()), tag + QStringLiteral("«Ждёт вас» не на стороне часов"));
            check(!overlaps(w) && std::all_of(before.keyBegin(), before.keyEnd(), [&waiting, &before](const QString& k) { return waiting.value(k) == before.value(k); }),
                  tag + QStringLiteral("временные плашки сдвинули острова"));
            setPreviewEdge(2);
            relayout();
            check(snapshot().contains(edge), tag + QStringLiteral("подпись таймера не показана"));
            for (const int kind : {4, 5}) // два и три таймера
            {
                setPreviewEdge(kind);
                relayout();
                check(snapshot().contains(edge) && !overlaps(w) && snapshot().value(dockKey) == dock, tag + QStringLiteral("несколько таймеров (%1)").arg(kind));
                for (const Cell& c : std::as_const(m_layout.cells))
                    if (m_items[c.item].widgetId == edge)
                    {
                        const QList<QRectF> parts = edgeCells(QRectF(c.rect));
                        check(parts.size() == kind - 2, tag + QStringLiteral("число подписей (%1)").arg(kind));
                check(edgeNearest() == 0 && edgeCellWidth(m_wait.timers[0], true) > edgeCellWidth(m_wait.timers[1], true),
                      tag + QStringLiteral("имя в тесноте — у ближайшего таймера (%1)").arg(kind));
                        for (int k = 0; k < parts.size(); ++k)
                            check(hitAt(parts[k].center().toPoint()).part == k + 1, tag + QStringLiteral("подпись %1 не нажимается").arg(k + 1));
                    }
            }
            {
                // Свой островок «Таймер»: таймеры внутри него, временной подписи нет
                const QList<TaskbarItem> was = m_items;
                m_items = realItems();
                m_items.append({QStringLiteral("timer"), QStringLiteral("timer"), 1, 2, 0});
                const auto cell = [this] {
                    for (const Cell& c : std::as_const(m_layout.cells))
                        if (m_items[c.item].widgetId == QLatin1String("timer"))
                            return c;
                    return Cell();
                };
                setPreviewEdge(0);
                relayout();
                const Cell idle = cell();
                check(idle.item >= 0 && idle.rect.width() == CellW && hitAt(idle.rect.center()).part == 0, tag + QStringLiteral("островок таймера: без таймеров — один значок"));
                setPreviewEdge(5);
                relayout();
                const Cell busy = cell();
                const QList<QRectF> parts = edgeCells(timerArea(busy.item, QRectF(busy.rect)));
                check(!snapshot().contains(edge) && parts.size() == 3 && busy.rect.width() > CellW + 100 && !overlaps(w), tag + QStringLiteral("островок таймера: три таймера"));
                check(hitAt(QPoint(busy.rect.left() + 20, busy.rect.center().y())).part == 0, tag + QStringLiteral("островок таймера: значок не нажимается"));
                for (int k = 0; k < parts.size(); ++k)
                    check(hitAt(parts[k].center().toPoint()).part == k + 1, tag + QStringLiteral("островок таймера: таймер %1 не нажимается").arg(k + 1));
                // Жест: вбок — не наш, вверх — наш, вернулись к началу — ноль минут
                m_pressPos = QPoint(busy.rect.left() + 20, busy.rect.center().y());
                m_press = hitAt(m_pressPos);
                check(!timerPull(m_pressPos + QPoint(40, -2)) && m_wait.pullX < 0, tag + QStringLiteral("таймер: перенос вбок принят за протягивание"));
                check(timerPull(m_pressPos + QPoint(3, -20)) && timerPull(m_pressPos + QPoint(-133, -20)) && m_wait.pullMin == 15 && timerPull(m_pressPos + QPoint(4, 0)) && m_wait.pullMin == 0,
                      tag + QStringLiteral("таймер: протягивание"));
                timerPullEnd(false);
                // То же настоящими движениями мыши, по пикселю: островок не должен уйти в руку раньше
                m_pressButton = Qt::LeftButton;
                m_pressIslKey = islandKeyAt(m_layout, busy.island);
                const auto move = [this](const QPoint& d) {
                    const QPointF at = m_pressPos + d;
                    QMouseEvent e(QEvent::MouseMove, at, mapToGlobal(at), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                    mouseMoveEvent(&e);
                };
                for (int k = 1; k <= 14; ++k)
                    move(QPoint(-k / 2, -k));
                move(QPoint(-133, -15));
                check(!m_dragging && m_wait.pullX >= 0 && m_wait.pullMin == 15, tag + QStringLiteral("таймер: вместо протягивания островок ушёл в руку"));
                // Ушли вбок и вверх — всё ещё минуты; рывок круто вверх — отцепить, минуты не ставить
                move(QPoint(-133, -60));
                check(!m_wait.torn && m_wait.pullMin == 15, tag + QStringLiteral("таймер: выбор минут сорвался в отцепление"));
                const int tear = tearUp(this);
                move(QPoint(-10, -tear + 10));
                check(!m_wait.torn && m_wait.pullX >= 0, tag + QStringLiteral("таймер: оторвался слишком рано"));
                const bool torn = !timerPull(m_pressPos + QPoint(-10, -tear - 5));
                check(torn == freeMode() && m_wait.torn == torn && (!torn || (m_wait.pullX < 0 && m_wait.pullMin == 0)), tag + QStringLiteral("таймер: рывок вверх не отцепляет"));
                m_wait.torn = false;
                if (freeMode()) // весь жест: вверх по пикселю, потом вбок — островок едет за мышью
                {
                    timerPullEnd(false);
                    m_dragDetached = false;
                    for (int k = 1; k <= tear + 5; ++k)
                        move(QPoint(0, -k));
                    const bool held = m_dragging && m_freeDrag && m_wait.pullX < 0 && !m_wait.torn;
                    const int from = cell().rect.left();
                    move(QPoint(-300, -30));
                    check(held && cell().rect.left() < from - 150, tag + QStringLiteral("таймер: оторвали, но островок не едет за мышью (%1 → %2)").arg(from).arg(cell().rect.left()));
                    settleFreeDrag();
                    m_dragging = false;
                    m_wait.hold = m_shelf.hold = m_renderHold = false; // на время переноса временные острова прячутся
                    unsetCursor();
                }
                m_pressButton = Qt::NoButton;
                m_pressIslKey.clear();
                timerPullEnd(false);
                check(m_wait.pullX < 0, tag + QStringLiteral("таймер: протягивание не закончилось"));
                m_press = {};
                m_items = was;
            }
            setPreviewEdge(2);
            relayout();
            // Всё сразу: рендер, событие, полка
            setPreviewRender(1);
            setPreviewEvent(1);
            setPreviewShelf(3);
            relayout();
            check(!overlaps(w) && snapshot().value(dockKey) == dock && snapshot().contains(wait), tag + QStringLiteral("все временные острова вместе"));
            for (const TaskbarItem& it : realItems())
                check(!it.widgetId.startsWith(QLatin1Char('~')), tag + QStringLiteral("временный остров ушёл на запись"));
            setPreviewRender(0);
            m_evtOn = false;
            m_evt = EventInfo();
            m_shelf = ShelfUi();
            // Перенос групп убирает острова и возвращает
            dropOverlays();
            relayout();
            check(!snapshot().contains(wait) && !snapshot().contains(load) && !snapshot().contains(edge), tag + QStringLiteral("при переносе групп острова не убраны"));
            releaseWaitHold();
            check(snapshot().contains(wait) && snapshot().contains(load), tag + QStringLiteral("после переноса острова не вернулись"));
            setPreviewFocus(1867, 50);
            relayout();
            check(!snapshot().contains(wait) && !snapshot().contains(load) && !snapshot().contains(edge), tag + QStringLiteral("в «Фокусе» островов быть не должно"));
            m_focusEnd = 0;
            st.taskbarWait = st.taskbarDownloads = st.taskbarEdge = false;
            relayout();
            check(snapshot() == before, tag + QStringLiteral("настройки выключены, а панель другая"));
            st.taskbarWait = st.taskbarDownloads = st.taskbarEdge = true;
            m_wait = WaitUi();
            relayout();
            check(snapshot() == before, tag + QStringLiteral("соседи не вернулись"));
        }
    m_focusMin = 50;
    m_prevFocusMs = 0;
    st.taskbarMode = savedMode;
    st.taskbarDownloads = saved[0];
    st.taskbarWait = saved[1];
    st.taskbarEdge = saved[2];
    m_items = savedItems;
    m_state = savedState;
    m_islSnap.clear();
    QWidget::resize(savedSize);
    relayout();
}

// Капли: Claude, «Ещё 5 мин», загрузка, перекат цифр
void TaskbarWindow::selfTestFlights(QStringList& bad)
{
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("капли: ") + what;
    };
    Settings& st = Settings::get();
    const auto items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                          {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                          {QStringLiteral("sn"), QStringLiteral("sound"), 2, 2, 1},
                                          {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true);
    { // Claude стал ждать
        const auto undo = qScopeGuard(stageFlights(items));
        const int savedClaude = m_prevClaude;
        const QList<ClaudeSessions::Session> savedList = m_claude;
        st.taskbarWait = true;
        setPreviewClaude(1);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        m_wait.finished = {{PanelWait::What::Download, QStringLiteral("load:x"), QStringLiteral("x"), QStringLiteral("x"), {}, {}, now}};
        m_claude.first().what = ClaudeSessions::What::Working;
        syncWait();
        check(m_wait.shownCount == 1 && m_hops.isEmpty(), QStringLiteral("Claude работает — никто не летит"));
        m_wait.catchAt = 0;
        m_claude.first().what = ClaudeSessions::What::Waiting;
        syncWait();
        check(m_wait.items.size() == 2 && m_wait.shownCount == 1, QStringLiteral("дело в списке сразу, число ждёт каплю"));
        check(m_hops.size() == 1 && m_hops.first().to == QLatin1String(WaitId) && m_hops.first().ms == 820 && m_hops.first().fold == 260 && m_wait.catchAt == 0,
              QStringLiteral("капля от значка Claude, островок не качается дважды"));
        check(landHops() == 1 && m_hops.isEmpty() && m_wait.shownCount == 2 && m_wait.coming == 0, QStringLiteral("долетела один раз — число выросло"));
        m_wait.items = m_wait.finished; // снова стал ждать, и двух секунд не прошло
        syncWait();
        check(m_hops.isEmpty() && m_wait.shownCount == 2 && m_wait.coming == 0, QStringLiteral("чаще раза в две секунды не летит"));
        m_items = {items[0], items[2], items[3]}; // значка Claude и лимитов на панели нет
        m_flownAt.clear();
        m_wait.items = m_wait.finished;
        m_previewAnim = false;
        relayout();
        m_previewAnim = true;
        syncWait();
        check(m_hops.isEmpty() && m_wait.shownCount == 2, QStringLiteral("неоткуда лететь — дело просто появляется"));
        st.noMotion = true;
        m_wait.items = m_wait.finished;
        syncWait();
        check(m_hops.isEmpty() && m_wait.shownCount == 2 && m_wait.coming == 0, QStringLiteral("без анимаций — сразу"));
        m_prevClaude = savedClaude;
        m_claude = savedList;
    }
    { // «Ещё 5 мин»; файл таймеров — временный
        QTemporaryDir dir;
        const QByteArray old = qgetenv("STARTMENU_TIMER_FILE");
        qputenv("STARTMENU_TIMER_FILE", dir.filePath(QStringLiteral("timer.json")).toUtf8());
        {
            const auto undo = qScopeGuard(stageFlights(items));
            st.taskbarEdge = st.taskbarWait = true;
            QFileSystemWatcher watch;
            const auto over = [this] {
                setPreviewEdge(2);
                m_wait.timers[0].key = QStringLiteral("#old");
                m_wait.timers[0].overAt = 1;
                m_previewAnim = false;
                relayout();
                m_previewAnim = true;
            };
            over();
            m_wait.timerWatch = &watch;
            timerAgain(m_wait.timers.first());
            check(TimerFile::readAll().size() == 1 && m_wait.timers.size() == 1 && m_wait.timers.first().total == 5 * 60000, QStringLiteral("новый таймер идёт, не дожидаясь капли"));
            check(m_hops.size() == 1 && m_hops.first().to == QLatin1String(EdgeId) && m_hops.first().ms == 400 && m_hops.first().fold == 140, QStringLiteral("капля от закончившегося таймера"));
            check(landHops() == 1 && m_hops.isEmpty(), QStringLiteral("долетела один раз"));
            const PanelWait::Item it{PanelWait::What::Timer, QStringLiteral("timer:x"), QStringLiteral("Чай"), {}, {}, {}, QDateTime::currentMSecsSinceEpoch()};
            m_wait.finished = {it};
            m_wait.items = {it};
            m_wait.shownCount = 1;
            m_previewAnim = false;
            relayout();
            m_previewAnim = true;
            waitAgain(it);
            check(m_wait.items.isEmpty() && TimerFile::readAll().size() == 2 && m_hops.size() == 1, QStringLiteral("«Ещё 5 мин» из «Ждёт вас»: строки нет, таймер есть, капля летит"));
            landHops();
            st.noMotion = true;
            over();
            timerAgain(m_wait.timers.first());
            check(TimerFile::readAll().size() == 3 && m_hops.isEmpty(), QStringLiteral("без анимаций — только таймер"));
            st.taskbarEdge = false;
            check(edgeLabelWanted(), QStringLiteral("кромка выключена и элемента нет — запущенный таймер всё равно виден"));
            st.taskbarEdge = true;
            m_wait.timerWatch = nullptr;
        }
        old.isEmpty() ? qunsetenv("STARTMENU_TIMER_FILE") : qputenv("STARTMENU_TIMER_FILE", old);
    }
    { // Началась загрузка
        const auto undo = qScopeGuard(stageFlights(items));
        st.taskbarDownloads = true;
        m_state.groups[1].exe = QStringLiteral("C:/demo/chrome.exe");
        m_previewAnim = false;
        relayout();
        m_previewAnim = true;
        const Downloads::View v{true, QStringLiteral("C:/demo/a.zip.crdownload"), QStringLiteral("a.zip"), 1000, 100, 1};
        const auto start = [this, &v] {
            m_wait.loadState = 0;
            m_flownAt.clear();
            m_hops.clear();
            setLoad(v, -1);
        };
        start();
        check(m_wait.loadState == 1 && m_wait.load.name == v.name && m_hops.size() == 1 && m_hops.first().to == QLatin1String(LoadId) && m_hops.first().ms == 500,
              QStringLiteral("загрузка на островке сразу, капля от браузера"));
        setLoad(v, 10);
        check(m_hops.size() == 1, QStringLiteral("та же загрузка летит один раз"));
        check(landHops() == 1 && m_hops.isEmpty(), QStringLiteral("загрузка долетела"));
        m_state.groups[0].exe = QStringLiteral("C:/demo/firefox.exe");
        start();
        check(m_hops.isEmpty(), QStringLiteral("два браузера — чей, неизвестно, без полёта"));
        m_state.groups[0].exe.clear();
        m_state.groups[1].exe.clear();
        start();
        check(m_hops.isEmpty() && m_wait.loadState == 1, QStringLiteral("браузера на панели нет — без полёта"));
        {
            const QString pin = std::exchange(m_state.groups[1].pinPath, QStringLiteral("C:/demo/chrome.exe"));
            start();
            check(m_hops.size() == 1, QStringLiteral("браузер закреплён, окон нет — капля летит от его значка"));
            m_state.groups[1].pinPath = pin;
        }
        m_state.groups[1].exe = QStringLiteral("C:/demo/chrome.exe");
        st.noMotion = true;
        start();
        check(m_hops.isEmpty() && m_wait.loadState == 1, QStringLiteral("загрузка без анимаций"));
    }
    { // Перекат цифр: только изменившиеся, вверх при росте, вниз при убывании
        RollText t;
        t.set(QStringLiteral("38%"), 38, 1000, true);
        check(!t.rolling(1000), QStringLiteral("первый показ цифр — сразу"));
        t.set(QStringLiteral("39%"), 39, 2000, true);
        check(t.moving(2000) == QStringLiteral("·9·") && t.dir() == 1 && t.rolling(2000 + RollText::Ms - 1) && !t.rolling(2000 + RollText::Ms), QStringLiteral("крутится только изменившаяся цифра, 170 мс"));
        t.set(QStringLiteral("40%"), 40, 2040, true);
        check(t.moving(2040) == QStringLiteral("40·") && t.leaving(1) == QLatin1Char('9'), QStringLiteral("новая смена обрывает прошлую"));
        t.set(QStringLiteral("9%"), 9, 3000, true);
        check(t.dir() == -1 && t.moving(3000) == QStringLiteral("9·"), QStringLiteral("убывание крутится вниз"));
        t.set(QStringLiteral("осталось 10:00"), 600, 4000, false);
        t.set(QStringLiteral("осталось 9:59"), 599, 5000, true);
        check(t.moving(5000) == QStringLiteral("·········9:59").replace(QLatin1Char(':'), QChar(u'·')), QStringLiteral("слова не крутятся"));
        t.set(QStringLiteral("осталось 9:58"), 598, 6000, false);
        check(!t.rolling(6000), QStringLiteral("без анимации — сразу"));
    }
    { // Громкость и таймер на самой панели
        const auto undo = qScopeGuard(stageFlights(items));
        QImage canvas(width(), height(), QImage::Format_ARGB32_Premultiplied);
        const auto draw = [this, &canvas] {
            QPainter p(&canvas);
            paintPanel(p, m_state, m_shown, false);
        };
        st.taskbarEdge = true;
        m_rolls.clear();
        setPreviewEdge(2);
        m_wait.timers[0].key = QStringLiteral("#t");
        m_previewAnim = false;
        relayout();
        m_previewAnim = true;
        m_state.volume = 38;
        draw();
        m_state.volume = 40;
        m_wait.prevNow += 1000;
        draw();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const Rolling vol = m_rolls.value(QStringLiteral("vol")), tm = m_rolls.value(QStringLiteral("tm:#t"));
        check(vol.text.moving(now) == QStringLiteral("40·") && vol.text.dir() == 1 && !vol.area.isEmpty() && vol.area.width() < 80, QStringLiteral("громкость крутит свои цифры"));
        check(tm.text.rolling(now) && tm.text.dir() == -1 && !tm.area.isEmpty() && tm.area.height() < 30, QStringLiteral("секунды таймера крутят только подпись"));
        renderElement(QStringLiteral("sound"), 2, 1); // образец в «Добавить виджет»
        check(m_rolls.value(QStringLiteral("vol")).text.moving(now) == QStringLiteral("40·"), QStringLiteral("образец виджета сбил цифры панели"));
        st.noMotion = true;
        m_state.volume = 41;
        draw();
        check(!m_rolls.contains(QStringLiteral("vol")), QStringLiteral("цифры без анимаций"));
        m_rolls.clear();
        if (m_rollTick)
            m_rollTick->stop();
    }
}

// Батарея, «Убрать» у временных островов, встречи в календаре, громкость плеера колесом, уровень Wi-Fi.
// Зовут только с временным settings.json
QStringList TaskbarWindow::selfTestExtras()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("панель: ") + QString::fromUtf8(what);
    };
    Settings& st = Settings::get();
    const Settings savedSettings = st;
    const QList<TaskbarItem> savedItems = m_items;
    const State savedState = m_state;
    const Placement savedLayout = m_layout;

    // Батарея
    {
        using BatteryState::read;
        const BatteryState::Info onBattery = read(0, 1, 80, 9543);
        check(onBattery.has && !onBattery.charging && !onBattery.plugged && onBattery.leftMin == 160, "батарея: остаток округляется до 5 минут");
        check(read(0, 1, 80, 0xFFFFFFFFu).leftMin == -1 && BatteryState::tipTail(read(0, 1, 80, 0xFFFFFFFFu)).isEmpty() && read(0, 4, 3, 40).leftMin == 5, "батарея: неизвестный и крошечный остаток");
        check(BatteryState::tipTail(onBattery).contains(BatteryState::timeText(160)) && BatteryState::timeText(160).contains(QLatin1Char('2')) && BatteryState::timeText(160).contains(QLatin1String("40")), "батарея: текст остатка");
        const BatteryState::Info chg = read(1, 8 | 1, 55, 9000), held = read(1, 1, 80, 9000), full = read(1, 1, 100, 0xFFFFFFFFu);
        check(chg.charging && chg.plugged && chg.leftMin == -1 && BatteryState::tipTail(chg) == TXT("заряжается"), "батарея: заряжается");
        check(!held.charging && held.plugged && held.leftMin == -1 && BatteryState::tipTail(held) == TXT("от сети") && BatteryState::line(held, false) == TXT("От сети"),
              "батарея: в розетке, но не заряжается");
        check(BatteryState::tipTail(full) == TXT("заряжена") && BatteryState::line(full, true) == TXT("Заряжена"), "батарея: заряжена");
        const BatteryState::Info unknown = read(255, 255, 255, 0xFFFFFFFFu);
        check(!unknown.has && !unknown.charging && !unknown.plugged && !read(1, 128, 100, 0).has, "батарея: неизвестно или нет");
    }

    // Убранный рендер не возвращается и не даёт уснуть
    {
        using RenderWatch::Phase;
        const qint64 t0 = 1800000000000;
        const RenderWatch::Job a{QStringLiteral("pid:1"), RenderWatch::App::AfterEffects, t0, -1, 0, 0, {}, QStringLiteral("D:/a.mp4")};
        const RenderWatch::Job b{QStringLiteral("pid:2"), RenderWatch::App::Blender, t0 + 20000, -1, 0, 0, {}, QStringLiteral("D:/b.mp4")};
        RenderWatch::Job next = a, again = a, unnamed = a;
        next.output = QStringLiteral("D:/c.mp4");
        again.start = t0 + 60000;
        unnamed.output.clear();
        check(PanelHide::sameRender(a, unnamed) && !PanelHide::sameRender(a, next) && !PanelHide::sameRender(a, again) && !PanelHide::sameRender(a, b), "рендер: что считается тем же");
        st.taskbarRender = true;
        st.taskbarRenderSleep = true;
        m_renderTrack = {};
        m_renderHidden.clear();
        applyRender({{a}, {}, false}, t0 + 10000, false);
        check(m_renderOn && m_renderTrack.view().phase == Phase::Running && m_renderTrack.view().sleep, "рендер: остров со сном после рендера");
        dropRender();
        check(!m_renderOn && m_renderTrack.view().phase == Phase::None && !m_renderTrack.view().sleep, "рендер: «Убрать» снимает и остров, и сон");
        applyRender({{a}, {}, false}, t0 + 12000, false);
        check(!m_renderOn, "рендер: убранный вернулся со следующим опросом");
        applyRender({{a, b}, {}, false}, t0 + 30000, false);
        check(m_renderOn && m_renderTrack.view().job.key == b.key && !m_renderTrack.view().sleep && m_renderTrack.view().more == 0, "рендер: новый показывается без убранного и без сна");
        m_renderTrack.setSleep(true);
        applyRender({{a}, {{b, RenderWatch::End::Done, t0 + 40000}}, false}, t0 + 40000, false);
        check(m_renderTrack.view().phase == Phase::Done, "рендер: пока убранный идёт, отсчёта до сна нет");
        m_renderTrack = {};
        applyRender({{}, {{a, RenderWatch::End::Done, t0 + 50000}}, false}, t0 + 50000, false);
        check(!m_renderOn && m_renderTrack.view().phase == Phase::None, "рендер: убранный не объявляет «готово»");
        applyRender({{next}, {}, false}, t0 + 52000, false);
        check(m_renderOn, "рендер: следующий файл той же очереди виден");
        m_renderTrack = {};
        m_renderHidden.clear();
        m_renderRunning.clear();
        syncRenderIsland();
    }

    // Убранная загрузка
    {
        Downloads::Scan one;
        one.parts = {{11, QStringLiteral("C:/d/a.zip.crdownload"), 100, QStringLiteral("a.zip")}};
        m_wait = WaitUi();
        m_wait.track.update({}, 0);
        m_wait.track.update(one, 1000);
        m_loadHidden.clear();
        hideLoads();
        Downloads::Scan two = one;
        two.parts[0].size = 500;
        two.parts.append({12, QStringLiteral("C:/d/b.zip.crdownload"), 100, QStringLiteral("b.zip")});
        PanelHide::downloads(two, m_loadHidden);
        check(two.parts.size() == 1 && two.parts[0].id == 12, "загрузка: убранная не возвращается, новая видна");
        m_wait.track.update(two, 5000);
        Downloads::Scan done;
        done.moved.insert(11, {11, QStringLiteral("C:/d/a.zip"), 900, QStringLiteral("a.zip")});
        check(m_wait.track.update(done, 9000).isEmpty(), "загрузка: убранная не объявляет «готово»");
        m_loadHidden.clear();
    }

    // «Очистить всё» и меню временных островов
    {
        m_wait = WaitUi();
        setPreviewWait(3);
        m_wait.finished = {m_wait.items[1], m_wait.items[2]};
        m_wait.timers = {{1000000, 600000, 0, {}, {}}};
        clearWait();
        check(m_wait.finished.isEmpty() && m_wait.seen.contains(QStringLiteral("1")) && m_wait.timers.size() == 1, "«Очистить всё»: только список");

        const auto texts = [this](const char* id) {
            PanelMenu m(flyLook(), this);
            fillTempMenu(m, QLatin1String(id));
            QStringList out;
            for (const QAction* a : m.actions())
                if (!a->isSeparator())
                    out << a->text();
            return out.join(QLatin1Char('|'));
        };
        const auto joined = [](const QStringList& l) { return l.join(QLatin1Char('|')); };
        m_evt = EventInfo();
        m_evt.kind = 1;
        check(texts("~event") == joined({TXT("Открыть"), TXT("Копировать"), TXT("Показать в папке"), TXT("Убрать")}), "меню снимка");
        m_evt.kind = 2;
        check(texts("~event") == TXT("Убрать"), "меню «Скопировано»");
        m_evt.kind = 3;
        check(texts("~event") == joined({TXT("Копировать RGB для Unreal"), TXT("Убрать")}), "меню цвета");
        m_evt.kind = 4;
        check(texts("~event") == joined({TXT("Переключить звук сюда"), TXT("Убрать")}), "меню наушников");
        m_render = {};
        m_render.phase = RenderWatch::Phase::Running;
        check(texts(RenderId) == TXT("Убрать"), "меню рендера без файла");
        m_render.job.output = QStringLiteral("D:/a.mp4");
        m_render.sleep = true;
        check(texts(RenderId) == joined({TXT("Показать в папке"), TXT("Убрать и не усыплять компьютер")}), "меню рендера со сном после него");
        m_render = {};
        setPreviewLoad(1);
        check(texts(LoadId) == joined({TXT("Показать в папке"), TXT("Убрать")}), "меню загрузки");
        check(texts(WaitId) == joined({TXT("Открыть список"), TXT("Очистить всё")}), "меню «Ждёт вас»");
        check(hasTempMenu(QStringLiteral("~event")) && !hasTempMenu(QStringLiteral("~meet")) && !hasTempMenu(QStringLiteral("sound")), "у каких островов своё меню");

        // Подсказки узких островов
        const auto tip = [this](const char* id, int width) {
            m_items = {{QLatin1String(id), QLatin1String(id), 1, 2, 0}};
            Cell c;
            c.item = 0;
            c.rect = QRect(0, 0, width, 40);
            m_layout.cells = {c};
            return tempTip({0, -1, 0});
        };
        m_evt = EventInfo();
        m_evt.kind = 3;
        m_evt.color = QColor(0xFF, 0x5A, 0x1F);
        m_evt.title = QStringLiteral("#FF5A1F");
        m_evt.sub = TXT("Нажмите: RGB для Unreal");
        check(!tip("~event", 28).isEmpty() && !tip("~event", 28).contains(QLatin1String("FF5A1F")) && tip("~event", 400).isEmpty(), "подсказка узкого цвета без самого цвета");
        for (const int kind : {1, 2, 4})
        {
            m_evt.kind = kind;
            check(!tip("~event", 28).isEmpty(), "подсказка узкого временного острова");
        }
        check(!tip(WaitId, 28).isEmpty() && !tip(LoadId, 32).isEmpty() && !tip("~palette", 32).isEmpty() && !tip(RenderId, 60).isEmpty(), "подсказки узких островов");
        m_evt = EventInfo();
        m_wait = WaitUi();
        m_items = savedItems;
        m_layout = savedLayout;
    }

    // «Заблокировать» — всегда первым в питании, переключатель кнопки питания «Пуска» его не прячет; пункт не нажимаем
    for (const bool on : {true, false})
    {
        st.powerLock = on;
        PanelMenu m(flyLook(), this);
        addPowerItems(m, false);
        int locks = 0;
        for (const QAction* a : m.actions())
            locks += a->text() == TXT("Заблокировать");
        check(locks == 1 && m.actions().first()->text() == TXT("Заблокировать"), "пункт «Заблокировать»");
    }

    // Колесо над плеером: громкость именно играющей программы
    {
        AppGroup chrome, spot;
        chrome.key = QStringLiteral("chrome");
        chrome.aumid = QStringLiteral("Chrome");
        chrome.exe = QStringLiteral("C:/x/chrome.exe");
        spot.key = QStringLiteral("spot");
        spot.exe = QStringLiteral("C:/y/Spotify.exe");
        const QList<AppGroup> g{chrome, spot};
        check(playerGroupIndex(g, QStringLiteral("Spotify.exe")) == 1 && playerGroupIndex(g, QStringLiteral("chrome")) == 0
                  && playerGroupIndex(g, QStringLiteral("SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify")) == 1 && playerGroupIndex(g, QStringLiteral("Telegram.exe")) == -1
                  && playerGroupIndex(g, {}) == -1,
              "плеер: какая программа играет");
        st.taskbarAppVolume = true;
        m_state.groups = g;
        m_state.playerApp = QStringLiteral("Spotify.exe");
        AppAudio::Session other;
        other.exe = QStringLiteral("C:/x/chrome.exe");
        other.volume = 0.5f;
        AppAudio::setTestSessions({other});
        m_volKey.clear();
        check(!wheelGroup(playerGroup(), 120, false), "плеер: звука программы нет, а колесо принято");
        AppAudio::Session own;
        own.exe = spot.exe;
        own.volume = 0.5f;
        AppAudio::setTestSessions({other, own});
        m_volKey.clear();
        check(wheelGroup(playerGroup(), 120, false) && qRound(AppAudio::testSessions()[1].volume * 100) == 55 && qRound(AppAudio::testSessions()[0].volume * 100) == 50,
              "плеер: колесо меняет только его громкость");
        m_volLink.close();
        m_volKey.clear();
        AppAudio::clearTestSessions();
        hideAppLevel();
        m_state = savedState;
    }

    // Встречи в календаре часов
    {
        const QDateTime now(QDate(2026, 12, 15), QTime(14, 37));
        QList<CalendarFeed::Meeting> list;
        const auto add = [&list](const char* id, int day, int hour, bool call) {
            const QDateTime from(QDate(2026, 12, day), QTime(hour, 0));
            list.append({QLatin1String(id), QLatin1String(id), from, from.addSecs(1800), call ? QUrl(QStringLiteral("https://meet.google.com/abc-defg-hij")) : QUrl()});
        };
        for (const char* id : {"a", "b", "c", "d", "e", "f", "g"})
            add(id, 15, 9 + static_cast<int>(list.size()), false);
        add("x", 18, 12, true);
        const Plans::Data none; // дел нет: только встречи
        CalendarFlyout plain(m_look, false, &now, {}, nullptr, {}, &none), cal(m_look, false, &now, {}, &list, {}, &none);
        check(plain.summary().left == TXT("Сегодня дел нет") && plain.height() == cal.height(), "календарь без ссылки: сегодня пусто");
        check(cal.summary().left == TXT("Сегодня: %1").arg(PanelWait::countText(1)) && cal.summary().right == TXT("ближайшее %1").arg(QStringLiteral("15:00")),
              "встречи сегодня: считаются только незаконченные");
        cal.openDay(now.date());
        DayFlyout* day = cal.dayWindow();
        check(day && day->agenda().rows.size() == 6 && day->agenda().more == 1 && day->agenda().rows.first().m.id == QLatin1String("b"),
              "окошко сегодня: шесть встреч, начиная с незаконченных, и «Ещё»");
        const int height = cal.height();
        cal.openDay(QDate(2026, 12, 18));
        check(day && day->day() == QDate(2026, 12, 18) && day->agenda().rows.size() == 1 && day->agenda().more == 0 && cal.height() == height, "встречи выбранного дня");
        QString joined;
        connect(&cal, &CalendarFlyout::join, &cal, [&joined](const CalendarFeed::Meeting& m) { joined = m.id; });
        const auto click = [day](const QPoint& inner) {
            const QPointF at = inner + day->innerOrigin();
            QMouseEvent e(QEvent::MouseButtonRelease, at, day->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(day, &e);
        };
        if (day)
        {
            click(day->rowRect(0).center());
            check(joined == QLatin1String("x"), "щелчок по встрече со ссылкой");
            cal.openDay(QDate(2026, 12, 20));
            joined.clear();
            click(day->rowRect(0).center());
            check(day->agenda().rows.isEmpty() && joined.isEmpty() && day->day() == QDate(2026, 12, 20), "день без встреч");
        }
        for (const QString& e : CalendarFlyout::selfTest())
            check(false, qPrintable(e));
    }

    // Уровень Wi-Fi
    {
        check(rssiQuality(-100) == 0 && rssiQuality(-75) == 50 && rssiQuality(-40) == 100 && rssiQuality(-120) == 0, "Wi-Fi: качество по RSSI");
        check(SysControl::signalBars(rssiQuality(-95)) == 1 && SysControl::signalBars(rssiQuality(-80)) == 2 && SysControl::signalBars(rssiQuality(-67)) == 3
                  && SysControl::signalBars(rssiQuality(-55)) == 4,
              "Wi-Fi: четыре ступени");
    }

    // Заряд наушников: порог, один раз за разряд, поздний ответ, только Bluetooth
    {
        LowPhonesWatch low;
        const QByteArray push = QByteArray::fromHex("aa0f00000402bc080001030114021403""00"), reply = QByteArray::fromHex("aa0f0000068101080000030114022a0300");
        check(BudsBattery::parse(push) == -1 && BudsBattery::parse(push + reply) == 20 && BudsBattery::parse(reply.left(10)) == -1, "наушники: ответ о заряде — меньший из двух");
        check(BudsBattery::parse(QByteArray::fromHex("aa0f0000068101080000030194022a0332")) == 42, "наушники: тот, что заряжается в кейсе, не в счёт");
        check(!low.due(QStringLiteral("a"), 16) && low.due(QStringLiteral("a"), 15) && low.due(QStringLiteral("a"), 0) && !low.due(QStringLiteral("a"), -1), "наушники: порог 15 %");
        low.told(QStringLiteral("a"));
        check(!low.due(QStringLiteral("a"), 10) && !low.due(QStringLiteral("a"), 25) && !low.due(QStringLiteral("a"), 10) && low.due(QStringLiteral("b"), 10), "наушники: раз за разряд");
        check(!low.due(QStringLiteral("a"), 26) && low.due(QStringLiteral("a"), 15), "наушники: после 26 % предупреждаем снова");

        Audio::Device buds{QStringLiteral("bt1"), QStringLiteral("Наушники (realme Buds)"), true, 3, QStringLiteral("{c-bt}")};
        buds.bluetooth = true;
        const Audio::Device wired{QStringLiteral("usb"), QStringLiteral("Динамики (Realtek)"), true, 1, QStringLiteral("{c-usb}")};
        m_phonesLow = {};
        m_evtOn = false;
        m_state.phonesPct = -1;
        syncPhones({wired});
        check(m_btOut.id.isEmpty() && !m_btTimer, "наушники: проводные не опрашиваются");
        syncPhones({buds});
        const quint32 first = m_btSerial;
        check(m_btOut.id == buds.id && m_btTimer->isActive() && m_state.phonesPct == -1, "наушники: вывод по Bluetooth");
        applyPhones(first, 64);
        check(m_state.phonesPct == 64 && m_state.phonesDev == buds.id && Audio::lastCharge(buds.id).pct == 64 && Audio::lastCharge(buds.id).at > 0 && !m_evtOn, "наушники: заряд у значка и в кэше");
        Audio::Device headset = buds;
        headset.id = QStringLiteral("bt2");
        syncPhones({headset});
        check(m_state.phonesPct == 64 && m_state.phonesDev == headset.id, "наушники: «гарнитура» того же прибора сохраняет заряд");
        syncPhones({wired});
        applyPhones(first, 50);
        check(m_state.phonesPct == -1, "наушники: ответ про прежнее устройство принят");
        syncPhones({buds});
        applyPhones(first, 50);
        check(m_state.phonesPct == -1, "наушники: ответ, начатый до переподключения, принят");
        m_fullscreen = true;
        applyPhones(m_btSerial, 10);
        check(m_state.phonesPct == 10 && !m_evtOn, "наушники: в полноэкранной игре острова нет");
        m_fullscreen = false;
        applyPhones(m_btSerial, 10);
        check(m_evtOn && m_evt.kind == 5 && m_evt.sub.contains(QLatin1String("10")), "наушники: предупреждение после игры");
        hideEventIsland(false);
        applyPhones(m_btSerial, 10);
        check(!m_evtOn, "наушники: второе предупреждение за тот же разряд");
        applyPhones(m_btSerial, -1);
        check(m_state.phonesPct == -1 && Audio::lastCharge(buds.id).pct == -1, "наушники: перестали сообщать заряд");
        syncPhones({});
        m_evt = EventInfo();
        m_state = savedState;
    }

    // Процент у значка звука: постоянная ширина и никаких перекрытий
    {
        const State base = demoState();
        for (const int W : {1600, 2560, 3440})
            for (int mode = 0; mode <= 2; ++mode)
                for (int variant = 0; variant < 8; ++variant)
                {
                    const int span = 1 + (variant & 1);
                    const bool free = variant & 2, expand = variant & 4;
                    st.taskbarMode = mode;
                    st.taskbarSoundExpand = expand;
                    m_items = {{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1}, {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                               {QStringLiteral("ln"), QStringLiteral("lang"), 1, 2, -1},  {QStringLiteral("sn"), QStringLiteral("sound"), span, 2, free ? 0 : -1},
                               {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, free ? 0 : -1}};
                    if (free) // остров звука человек поставил сам, впритык к часам у правого края
                    {
                        m_items[3].anchor = TaskbarFree::Right;
                        m_items[3].dx = -130;
                    }
                    QList<int> widths;
                    for (const int pct : {-1, 9, 64, 100})
                    {
                        State s = base;
                        s.phonesPct = pct;
                        const Placement pl = computeLayout(s, W);
                        for (const Cell& c : pl.cells)
                            if (m_items[c.item].widgetId == QLatin1String("sound"))
                                widths << c.rect.width();
                        bool clean = !pl.islands.isEmpty();
                        for (int i = 0; i < pl.islands.size(); ++i)
                        {
                            clean = clean && pl.islands[i].rect.left() >= 0 && pl.islands[i].rect.right() < W;
                            for (int j = i + 1; j < pl.islands.size(); ++j)
                                clean = clean && !pl.islands[i].rect.intersects(pl.islands[j].rect);
                        }
                        if (!clean)
                            check(false, qPrintable(QStringLiteral("наушники: перекрытие, ширина %1, режим %2, вариант %3, %4 %").arg(W).arg(mode).arg(variant).arg(pct)));
                    }
                    check(widths.size() == 4 && widths[1] == widths[0] + phoneSlotW() && widths[2] == widths[1] && widths[3] == widths[1], "наушники: ширина острова звука");
                }
        m_items = savedItems;
    }

    // Меню трея без второй галки «Все»; у раскрытия звука своя цель не уже 24 px и средний щелчок назван в подсказке
    {
        m_items = {{QStringLiteral("tr"), QStringLiteral("tray"), 0, 2, -1}, {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, -1}};
        PanelMenu m(flyLook(), this);
        addSizeMenu(m, 0);
        check(std::none_of(m.actions().cbegin(), m.actions().cend(), [](const QAction* a) { return a->isCheckable(); }), "меню трея: галка «Все» рядом с ползунком");
        check(TaskbarSound::ChevW >= 24 && TaskbarTray::ChevW + 2 * TaskbarTray::ChevHit >= 24, "зоны щелчка раскрытия трея и звука меньше 24 px");
        check(tipFor({1, -1, 0}).contains(m_state.muted ? TXT("Средний клик — включить звук") : TXT("Средний клик — выключить звук")), "подсказка звука: средний щелчок не назван");
        m_items = savedItems;
    }

    // Живой замер (только чтение): сколько идёт перебор устройств за зарядом
    for (const Audio::Device& d : Audio::outputs())
        if (d.bluetooth || d.isDefault)
        {
            QElapsedTimer t;
            t.start();
            const int pct = Audio::batteryPercent(d.container);
            fprintf(stderr, "live: batteryPercent %lld ms, %d %%, bluetooth %d, default %d\n", static_cast<long long>(t.elapsed()), pct, d.bluetooth ? 1 : 0, d.isDefault ? 1 : 0);
        }

    st = savedSettings;
    m_items = savedItems;
    m_state = savedState;
    m_layout = savedLayout;
    return bad;
}
