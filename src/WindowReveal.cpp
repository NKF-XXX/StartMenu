#include "WindowReveal.h"

#include "Shell.h"

#include <QCoreApplication>
#include <QStringList>
#include <QTimer>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace
{
    constexpr int FirstLookMs = 450;    // свёрнутому окну нужно время развернуться
    constexpr int SecondLookMs = 700;
    int g_turn = 0;
}

bool WindowReveal::onScreen(const QRect& win, const QList<QRect>& screens)
{
    const int needW = std::min(120, win.width()), needH = std::min(60, win.height());
    return std::any_of(screens.begin(), screens.end(), [&](const QRect& s) {
        const QRect seen = win.intersected(s);
        return !seen.isEmpty() && seen.width() >= needW && seen.height() >= needH;
    });
}

QRect WindowReveal::placeInside(const QRect& win, const QRect& work)
{
    const QSize size = win.size().boundedTo(work.size());
    return {QPoint(std::clamp(win.x(), work.left(), work.left() + work.width() - size.width()),
                   std::clamp(win.y(), work.top(), work.top() + work.height() - size.height())), size};
}

WindowReveal::Trouble WindowReveal::judge(const State& s)
{
    if (!s.exists)
        return Trouble::Gone;
    if (s.hung)
        return Trouble::Hung;        // зависшее не трогаем: оно всё равно не ответит
    if (s.minimized)
        return Trouble::Minimized;
    if (!s.visible || s.cloaked)
        return Trouble::Hidden;
    if (!onScreen(s.rect, s.screens))
        return Trouble::OffScreen;
    return s.front ? Trouble::None : Trouble::NotFront;
}

#ifdef _WIN32
namespace
{
    using WindowReveal::Trouble;

    QRect toRect(const RECT& r) { return {QPoint(r.left, r.top), QSize(r.right - r.left, r.bottom - r.top)}; }

    WindowReveal::State look(HWND h)
    {
        WindowReveal::State s;
        s.exists = IsWindow(h);
        if (!s.exists)
            return s;
        s.hung = IsHungAppWindow(h);
        s.minimized = IsIconic(h);
        s.visible = IsWindowVisible(h);
        DWORD cloaked = 0;
        s.cloaked = SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked;
        const HWND fg = GetForegroundWindow();
        s.front = fg && (fg == h || GetAncestor(fg, GA_ROOTOWNER) == h);
        RECT r{};
        GetWindowRect(h, &r);
        s.rect = toRect(r);
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, LPRECT m, LPARAM out) -> BOOL {
            reinterpret_cast<QList<QRect>*>(out)->append(toRect(*m));
            return TRUE;
        }, reinterpret_cast<LPARAM>(&s.screens));
        return s;
    }

    QString place(const QRect& r) { return QStringLiteral("%1,%2 %3×%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height()); }

    QString words(Trouble t, const WindowReveal::State& s)
    {
        switch (t)
        {
        case Trouble::None:      return QStringLiteral("на экране и впереди");
        case Trouble::Gone:      return QStringLiteral("окно закрылось");
        case Trouble::Hung:      return QStringLiteral("программа не отвечает");
        case Trouble::Minimized: return QStringLiteral("осталось свёрнутым");
        case Trouble::Hidden:    return s.cloaked ? QStringLiteral("скрыто Windows (другой рабочий стол или спящее приложение)")
                                                  : QStringLiteral("скрыто самой программой");
        case Trouble::OffScreen: return QStringLiteral("за краем экрана");
        case Trouble::NotFront:  return QStringLiteral("не впереди, впереди ") + WinShell::describeWindow(reinterpret_cast<quintptr>(GetForegroundWindow()));
        }
        return {};
    }

    // Окно «впереди», но его середину закрывает чужое окно поверх всех. Только для журнала
    QString coveredBy(HWND h, const QRect& r)
    {
        const HWND at = GetAncestor(WindowFromPoint({r.center().x(), r.center().y()}), GA_ROOT);
        if (!at || at == h || GetAncestor(at, GA_ROOTOWNER) == h)
            return {};
        return QStringLiteral(", но его закрывает ") + WinShell::describeWindow(reinterpret_cast<quintptr>(at));
    }

    // true — что-то сделали, стоит взглянуть ещё раз
    bool repair(HWND h, Trouble t, const WindowReveal::State& s)
    {
        if (t == Trouble::Minimized)
            return ShowWindowAsync(h, SW_RESTORE);
        if (t == Trouble::OffScreen)
        {
            MONITORINFO mi{};
            mi.cbSize = sizeof mi;
            if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
                return false;
            const QRect to = WindowReveal::placeInside(s.rect, toRect(mi.rcWork));
            // ASYNC: чужое окно не должно задержать панель
            return SetWindowPos(h, nullptr, to.x(), to.y(), to.width(), to.height(),
                                SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS | (to.size() == s.rect.size() ? SWP_NOSIZE : 0));
        }
        if (t == Trouble::NotFront)
        {
            // Впереди чужое окно — человек мог сам туда перейти: не отбираем. Помогаем, только если впереди никого или мы сами
            const HWND fg = GetForegroundWindow();
            DWORD pid = 0;
            if (fg)
                GetWindowThreadProcessId(fg, &pid);
            if (fg && pid != GetCurrentProcessId())
                return false;
            SwitchToThisWindow(h, TRUE);
            return true;
        }
        return false;
    }

    void check(HWND h, int turn, bool second)
    {
        if (turn != g_turn)
            return;
        const WindowReveal::State s = look(h);
        const Trouble t = WindowReveal::judge(s);
        const QString who = s.exists ? WinShell::describeWindow(reinterpret_cast<quintptr>(h)) : QStringLiteral("окно");
        QString line = QStringLiteral("панель, клик%1: %2 — %3").arg(second ? QStringLiteral(", повторно") : QString(), who, words(t, s));
        if (t == Trouble::None)
            line += coveredBy(h, s.rect);
        if (t != Trouble::Gone)
            line += QStringLiteral(" [%1]").arg(place(s.rect));
        const bool again = !second && t != Trouble::None && repair(h, t, s);
        if (again)
            line += QStringLiteral("; исправляю");
        WinShell::log(line);
        if (again)
            QTimer::singleShot(SecondLookMs, qApp, [h, turn] { check(h, turn, true); });
    }
}

void WindowReveal::watch(quintptr hwnd)
{
    const HWND h = reinterpret_cast<HWND>(hwnd);
    QTimer::singleShot(FirstLookMs, qApp, [h, turn = ++g_turn] { check(h, turn, false); });
}
#else
void WindowReveal::watch(quintptr) {}
#endif

void WindowReveal::cancel() { ++g_turn; }

void WindowReveal::selfTest(const std::function<void(bool, const char*)>& check)
{
    const QList<QRect> two{{0, 0, 3440, 1440}, {-1920, 0, 1920, 1080}};
    State s;
    s.screens = two;
    s.rect = {200, 100, 1200, 800};
    check(judge(s) == Trouble::None, "окно после клика: обычное не трогаем");
    s.rect = {-1800, 50, 1200, 800};
    check(judge(s) == Trouble::None, "окно после клика: второй монитор — это тоже на экране");
    s.rect = {-8, -8, 3456, 1408};
    check(judge(s) == Trouble::None, "окно после клика: развёрнутое чуть выходит за край, это норма");
    s.rect = {5000, 200, 1200, 800};
    check(judge(s) == Trouble::OffScreen, "окно после клика: за краем замечаем");
    s.rect = {3430, 200, 1200, 800};
    check(judge(s) == Trouble::OffScreen, "окно после клика: видна полоска в 10 точек — всё равно потеряно");
    s.minimized = true;
    check(judge(s) == Trouble::Minimized, "окно после клика: свёрнутое не считаем потерянным за краем");
    s.hung = true;
    check(judge(s) == Trouble::Hung, "окно после клика: зависшее не двигаем");
    s = {};
    s.screens = two;
    s.rect = {200, 100, 1200, 800};
    s.front = false;
    check(judge(s) == Trouble::NotFront, "окно после клика: не впереди");
    s.cloaked = true;
    check(judge(s) == Trouble::Hidden, "окно после клика: скрытое Windows");

    const QRect work(0, 0, 3440, 1390);
    check(placeInside({5000, 200, 1200, 800}, work) == QRect(2240, 200, 1200, 800), "возврат окна: у ближнего края, размер тот же");
    check(placeInside({-9000, -9000, 5000, 2000}, work) == work, "возврат окна: слишком большое ужимается до экрана");
}
