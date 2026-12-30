// Панель: автоскрытие — уезжает за край экрана и возвращается, когда мышь подвели к краю
#include "TaskbarWindow.h"

#include "Flyout.h"
#include "FoldTiles.h"
#include "PanelHide.h"
#include "PanelMenu.h"
#include "Settings.h"
#include "TaskbarModel.h"
#include "TaskbarPreview.h"
#include "Theme.h"
#include "WindowGuard.h"

#include <windows.h>

#include <QApplication>
#include <QTimer>
#include <QVariantAnimation>

bool TaskbarWindow::hideBusy() const
{
    return m_dragging || m_freeDrag || m_resizing || m_pressButton != Qt::NoButton || m_shelf.dragging || m_shelf.offer || !m_appDrag.key.isEmpty() || m_numK > 0.01
           || Flyout::current() || QApplication::activePopupWidget() || QApplication::activeModalWidget() || (m_previewWin && m_previewWin->isVisible());
}

void TaskbarWindow::syncHide()
{
    if (m_preview)
        return;
    const bool on = Settings::get().taskbarAutoHide != PanelHide::Never;
    if (!m_hide.poll)
    {
        if (!on)
            return;
        m_hide.poll = new QTimer(this);
        connect(m_hide.poll, &QTimer::timeout, this, &TaskbarWindow::hideTick);
    }
    if (on)
        m_hide.poll->start(50);
    else
        m_hide.poll->stop();
    hideTick();
}

void TaskbarWindow::hideTick()
{
    PanelHide::Input in;
    in.mode = Settings::get().taskbarAutoHide;
    in.menuOpen = m_menuOpen;
    const QRect home = m_hide.home; // место панели на экране, физические px
    if (home.isEmpty())
        return;
    POINT c = {};
    if (in.mode != PanelHide::Never && GetCursorPos(&c))
    {
        const bool inX = c.x >= home.left() && c.x <= home.right();
        in.atEdge = inX && (m_onTop ? c.y >= home.top() && c.y <= home.top() + 1 : c.y >= home.bottom() - 1 && c.y <= home.bottom());
        const bool side = TaskbarSide::on(), left = TaskbarSide::where == 1, inY = c.y >= home.top() && c.y <= home.bottom();
        if (side)
        {
            in.atEdge = inY && (left ? c.x >= home.left() && c.x <= home.left() + 1 : c.x >= home.right() - 1 && c.x <= home.right());
            in.over = inY && c.x >= home.left() - (left ? 0 : 8) && c.x <= home.right() + (left ? 8 : 0);
        }
        else
            in.over = inX && c.y >= home.top() - (m_onTop ? 0 : 8) && c.y <= home.bottom() + (m_onTop ? 8 : 0);
    }
    if (in.mode != PanelHide::Never)
    {
        if (in.atEdge && !m_hide.state.shown && m_hide.state.since < 0)
            updateFullscreenState(); // игру могли только что развернуть
        in.busy = hideBusy();
        in.fullscreen = m_fullscreen;
        // Окна перебираем реже, чем смотрим на мышь
        if (in.mode == PanelHide::WhenCovered && ++m_hide.tick % 5 == 1)
            m_hide.covered = windowCovers(home);
        in.covered = m_hide.covered;
    }
    const bool was = m_hide.state.shown;
    const bool now = PanelHide::step(m_hide.state, in, m_clock.elapsed());
    if (now != was)
        slideHide(now);
}

void TaskbarWindow::slideHide(bool show)
{
    const qreal to = show ? 0 : 1;
    if (!show)
        hideTip();
    if (m_hide.anim)
        m_hide.anim->stop();
    // За этим краем стоит другой монитор: ехать через него нельзя, убираем сразу
    const QRect& hm = m_hide.home;
    const POINT below = TaskbarSide::on() ? POINT{TaskbarSide::where == 1 ? hm.left() - 8 : hm.right() + 8, hm.center().y()}
                                          : POINT{hm.center().x(), m_onTop ? hm.top() - 8 : hm.bottom() + 8};
    if (Settings::get().noMotion || !Theme::motion() || MonitorFromPoint(below, MONITOR_DEFAULTTONULL))
    {
        m_hide.off = to;
        moveHidden();
        return;
    }
    if (!m_hide.anim)
    {
        m_hide.anim = new QVariantAnimation(this);
        m_hide.anim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_hide.anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_hide.off = v.toReal();
            moveHidden();
        });
    }
    m_hide.anim->setStartValue(m_hide.off);
    m_hide.anim->setEndValue(to);
    m_hide.anim->setDuration(PanelHide::SlideMs);
    m_hide.anim->start();
}

// Верх окна панели (вместе с запасом над островами) с учётом автоскрытия, физические px
int TaskbarWindow::hiddenTop(int top, int height) const
{
    if (m_hide.off <= 0)
        return top;
    if (m_onTop) // выше всех мониторов
        return m_hide.off >= 1 ? qMin(top - height, GetSystemMetrics(SM_YVIRTUALSCREEN) - height) : top - qRound(height * m_hide.off);
    if (m_hide.off >= 1) // ниже всех мониторов
        return qMax(top + height, GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN));
    return top + qRound(height * m_hide.off);
}

QPoint TaskbarWindow::hiddenPos(const QRect& home) const
{
    if (!TaskbarSide::on())
        return {home.left(), hiddenTop(home.top(), home.height())};
    const int w = home.width();
    int x = home.left();
    if (TaskbarSide::where == 1)
        x = m_hide.off >= 1 ? qMin(x - w, GetSystemMetrics(SM_XVIRTUALSCREEN) - w) : x - qRound(w * m_hide.off);
    else
        x = m_hide.off >= 1 ? qMax(x + w, GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN)) : x + qRound(w * m_hide.off);
    return {x, home.top()};
}

void TaskbarWindow::moveHidden()
{
    const HWND h = reinterpret_cast<HWND>(internalWinId());
    if (!h || m_hide.home.isEmpty())
        return;
    const int pad = qRound(m_fxPad * devicePixelRatioF());
    const QPoint at = hiddenPos(m_hide.home.adjusted(0, -pad, 0, 0));
    // Стекло едет следом: WM_WINDOWPOSCHANGED -> TaskbarGlass::follow
    SetWindowPos(h, nullptr, at.x(), at.y(), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void TaskbarWindow::selfTestHide(QStringList& bad)
{
    using namespace PanelHide;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("автоскрытие: ") + QString::fromUtf8(what);
    };
    if (const int step = WindowGuard::selfTest())
        bad << QStringLiteral("панель сворачивается чужой программой: проверка %1").arg(step);
    PanelHide::State s;
    Input in;
    in.covered = true;
    check(step(s, in, 0) && step(s, in, 9000), "выключено — панель на месте");
    in.mode = Always;
    check(step(s, in, 10000) && step(s, in, 10000 + AwayMs - 1) && !step(s, in, 10000 + AwayMs), "мышь ушла — прячется с задержкой");
    in.atEdge = in.over = true;
    check(!step(s, in, 20000) && !step(s, in, 20000 + EdgeMs - 1), "пролёт мимо края панель не вызывает");
    in.atEdge = in.over = false;
    step(s, in, 20000 + EdgeMs);
    in.atEdge = in.over = true;
    check(!step(s, in, 21000) && step(s, in, 21000 + EdgeMs), "задержались у края — выезжает");
    in.atEdge = false;
    check(step(s, in, 30000) && step(s, in, 39000), "мышь над панелью — стоит");
    in.over = false;
    in.busy = true;
    check(step(s, in, 40000) && step(s, in, 49000), "открыто окошко — стоит");
    in.busy = false;
    step(s, in, 50000);
    check(!step(s, in, 50000 + AwayMs), "окошко закрыли — прячется");
    in.over = true;
    check(!step(s, in, 51000) && !step(s, in, 59000), "над местом панели, но не у края — не выезжает");
    in.over = false;
    in.menuOpen = true;
    check(step(s, in, 60000), "меню «Пуск» открыто — панель видна");
    in.menuOpen = false;
    in.fullscreen = in.atEdge = true;
    check(!step(s, in, 70000) && !step(s, in, 79000), "поверх игры не выезжает");
    in.fullscreen = in.atEdge = false;
    in.mode = WhenCovered;
    in.covered = false;
    check(step(s, in, 80000) && step(s, in, 89000), "окно не мешает — стоит");
    in.covered = true;
    step(s, in, 90000);
    check(!step(s, in, 90000 + AwayMs), "окно зашло на панель — прячется");

    // Панель сверху: меню и окошки раскрываются вниз
    const QRect area(0, 50, 1920, 1030);
    check(PanelMenu::placeRoot(area, QPoint(500, 0), QSize(232, 400)).y() + PanelMenu::Shadow == 54, "правый щелчок у панели сверху — меню под ней");
    // Панель сбоку: меню — сбоку от неё, верх вровень с кнопкой, а у нижнего края поднимается
    const QRect tall(0, 0, 1920, 1080), leftBar(0, 0, 66, 1080), rightBar(1854, 0, 66, 1080);
    const QSize ms(232, 400);
    const QPoint l = PanelMenu::placeSide(tall, 300, leftBar, true, ms), r = PanelMenu::placeSide(tall, 1000, rightBar, false, ms);
    check(l.x() + PanelMenu::Shadow == 70 && l.y() + PanelMenu::Shadow == 300, "правый щелчок у панели слева — меню справа от неё, вровень с кнопкой");
    check(r.x() + ms.width() - PanelMenu::Shadow == 1850 && r.y() + ms.height() - PanelMenu::Shadow == 1080, "правый щелчок у панели справа — меню слева от неё и целиком на экране");
    const QRect base(100, 62, 800, 1006);
    const QRect hung = FoldLayout::menuWithRow(base, area, 1, false, 12, true), low = FoldLayout::menuWithRow(base, area, 1, true, 12, true);
    check(hung.y() > base.y() && hung.bottom() < area.bottom() && low.y() == base.y() && low.bottom() < base.bottom(), "меню под панелью сверху: место под ряд квадратиков");
}

void TaskbarWindow::selfTestSide(QStringList& bad)
{
    Settings& s = Settings::get();
    const int sideWas = s.taskbarSide, modeWas = s.taskbarMode;
    const bool onWas = s.taskbarEnabled;
    const QList<TaskbarItem> itemsWas = m_items;
    s.taskbarEnabled = true;
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("панель сбоку: ") + what;
    };
    m_items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1}, {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                 {QStringLiteral("pl"), QStringLiteral("player"), 5, 0, -1}, {QStringLiteral("sp"), QStringLiteral("netspeed"), 2, 2, -1},
                                 {QStringLiteral("tr"), QStringLiteral("tray"), 1, 2, -1}, {QStringLiteral("nt"), QStringLiteral("net"), 1, 2, -1},
                                 {QStringLiteral("sn"), QStringLiteral("sound"), 2, 2, -1}, {QStringLiteral("ln"), QStringLiteral("lang"), 1, 2, -1},
                                 {QStringLiteral("cl"), QStringLiteral("clock"), 2, 2, -1}}, true);
    const auto itemRect = [this](const Placement& pl, const char* id) {
        for (const Cell& c : pl.cells)
            if (m_items[c.item].widgetId == QLatin1String(id))
                return pl.islands[c.island].rect;
        return QRect();
    };
    const State demo = demoState();
    for (const int side : {2, 3})
        for (const int mode : {0, 1, 2})
        {
            s.taskbarSide = side;
            s.taskbarMode = mode;
            refreshLook();
            check(TaskbarSide::where == side - 1, QStringLiteral("сторона не применилась"));
            const auto lengthBack = qScopeGuard([was = std::exchange(TaskbarSide::length, 1440)] { TaskbarSide::length = was; });
            check(TaskbarSide::real(QRect(10, 3, 40, 44)).bottom() == 1440 - 1 - 10, QStringLiteral("«Пуск» не у нижнего края экрана"));
            for (int k = 0; k < 60; ++k) // перевод туда и обратно ничего не теряет
            {
                const QPoint p(k * 23, k);
                const QRect r(k * 23, k / 2, 40 + k, 20);
                check(TaskbarSide::flat(TaskbarSide::real(p)) == p && TaskbarSide::flat(TaskbarSide::real(r)) == r, QStringLiteral("координаты не сходятся"));
                check(TaskbarSide::real(r).width() == r.height() && TaskbarSide::axis().mapRect(QRectF(r)) == QRectF(TaskbarSide::real(r)), QStringLiteral("рисунок и щелчок расходятся"));
            }
            for (const int len : {1440, 1080, 900})
            {
                const Placement pl = computeLayout(demo, len);
                const QString tag = QStringLiteral("сторона %1, режим %2, высота %3: ").arg(side).arg(mode).arg(len);
                QList<QRect> isl;
                for (const Island& is : pl.islands)
                    isl << is.rect;
                std::sort(isl.begin(), isl.end(), [](const QRect& a, const QRect& b) { return a.left() < b.left(); });
                for (int i = 0; i < isl.size(); ++i)
                {
                    check(isl[i].left() >= 0 && isl[i].right() < len, tag + QStringLiteral("остров за краем экрана"));
                    check(isl[i].top() >= 0 && isl[i].bottom() < TaskbarSide::barH, tag + QStringLiteral("остров шире панели"));
                    check(i == 0 || isl[i].left() > isl[i - 1].right(), tag + QStringLiteral("острова перекрываются"));
                }
                const QRect st = itemRect(pl, "start"), ap = itemRect(pl, "apps"), cl = itemRect(pl, "clock");
                check(!st.isNull() && !ap.isNull() && st != ap && st.right() < ap.left(), tag + QStringLiteral("«Пуск» — отдельный островок под программами"));
                check(st.left() < 24, tag + QStringLiteral("«Пуск» не у края"));
                check(cl.left() > ap.right() && len - cl.right() < 24, tag + QStringLiteral("часы не у верхнего края"));
                for (const Cell& c : pl.cells)
                    check(pl.islands[c.island].rect.contains(c.rect), tag + QStringLiteral("ячейка вне своего острова"));
            }
        }
    s.taskbarSide = sideWas;
    s.taskbarMode = modeWas;
    s.taskbarEnabled = onWas;
    m_items = itemsWas;
    refreshLook();

    // У лежачей и стоячей панели свои места островков
    Settings t;
    TaskbarItem it;
    it.dx = 10;
    it.anchor = 3;
    t.taskbarItems = {it};
    t.alignItems(true);
    check(t.taskbarItems.first().dx == 0 && t.taskbarItems.first().anchor == 0, QStringLiteral("места лежачей панели попали в стоячую"));
    t.taskbarItems.first().dx = 77;
    t.alignItems(false);
    {
        Settings o;
        for (const char* id : {"start", "apps", "sound", "player"})
        {
            TaskbarItem e;
            e.instanceId = e.widgetId = QString::fromLatin1(id);
            o.taskbarItems.append(e);
        }
        const auto was = o.taskbarItems;
        o.alignItems(true);
        o.taskbarItems.swapItemsAt(2, 3); // сбоку переставили и слепили
        o.taskbarItems[3].join = 1;
        o.taskbarItems[2].edge = 2;
        const auto side = o.taskbarItems;
        o.alignItems(false);
        bool same = o.taskbarItems.size() == was.size();
        for (int i = 0; same && i < was.size(); ++i)
            same = o.taskbarItems[i].instanceId == was[i].instanceId && o.taskbarItems[i].join == was[i].join && o.taskbarItems[i].edge == was[i].edge
                   && TaskbarItem::fromJson(o.taskbarItems[i].toJson()) == o.taskbarItems[i];
        check(same, QStringLiteral("слипание и порядок сбоку попали в лежачую панель"));
        o.alignItems(true);
        check(o.taskbarItems == side, QStringLiteral("слипание и порядок сбоку не вернулись"));
    }
    check(t.taskbarItems.first().dx == 10 && t.taskbarItems.first().anchor == 3 && t.taskbarItems.first().dx2 == 77, QStringLiteral("места лежачей панели не вернулись"));
}
