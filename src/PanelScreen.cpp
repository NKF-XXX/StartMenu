#include "PanelScreen.h"
#include "Shell.h"

#include <QGuiApplication>
#include <QScreen>

#include <windows.h>

namespace
{
    QString g_device;
    constexpr const wchar_t* MonProp = L"StartMenu.PanelMonitor";

    struct Mon { quintptr h = 0; QString name; bool primary = false; };

    QList<Mon> monitors()
    {
        QList<Mon> out;
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
            MONITORINFOEXW mi = {};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(m, &mi))
                reinterpret_cast<QList<Mon>*>(lp)->append({reinterpret_cast<quintptr>(m), QString::fromWCharArray(mi.szDevice), (mi.dwFlags & MONITORINFOF_PRIMARY) != 0});
            return TRUE;
        }, reinterpret_cast<LPARAM>(&out));
        return out;
    }

    // Окна вторых панелей (со спрятанными)
    QList<HWND> moreWindows()
    {
        QList<HWND> out;
        HWND h = nullptr;
        while ((h = FindWindowExW(nullptr, h, nullptr, PanelScreen::MoreTitle)) != nullptr)
            if (GetPropW(h, MonProp)) // чужое окно с таким заголовком не берём
                out.append(h);
        return out;
    }
}

namespace PanelScreen
{
    void setDevice(const QString& name) { g_device = name; }
    bool second() { return !g_device.isEmpty(); }

    QStringList extra()
    {
        QStringList out;
        for (const Mon& m : monitors())
            if (!m.primary)
                out << m.name;
        return out;
    }

    quintptr monitor()
    {
        static const bool test = qEnvironmentVariableIsSet("STARTMENU_SCREEN_TEST"); // проверка на одном мониторе
        for (const Mon& m : monitors())
            if (second() ? m.name == g_device && (!m.primary || test) : m.primary)
                return m.h;
        return 0;
    }

    const QScreen* screenOf(quintptr monitor)
    {
        for (const QScreen* s : QGuiApplication::screens())
            if (const auto* n = s->nativeInterface<QNativeInterface::QWindowsScreen>(); n && reinterpret_cast<quintptr>(n->handle()) == monitor)
                return s;
        return nullptr;
    }

    void mark(quintptr hwnd, quintptr monitor) { SetPropW(reinterpret_cast<HWND>(hwnd), MonProp, reinterpret_cast<HANDLE>(monitor)); }

    QList<quintptr> shown()
    {
        QList<quintptr> out;
        for (const HWND h : moreWindows())
            if (IsWindowVisible(h))
                out.append(reinterpret_cast<quintptr>(GetPropW(h, MonProp)));
        return out;
    }

    quintptr panelOn(quintptr monitor)
    {
        for (const HWND h : moreWindows())
            if (IsWindowVisible(h) && reinterpret_cast<quintptr>(GetPropW(h, MonProp)) == monitor)
                return reinterpret_cast<quintptr>(h);
        const HMONITOR main = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        const HWND bar = reinterpret_cast<quintptr>(main) == monitor ? FindWindowW(nullptr, MainTitle) : nullptr;
        return bar && IsWindowVisible(bar) ? reinterpret_cast<quintptr>(bar) : 0;
    }

    unsigned message()
    {
        static const UINT m = RegisterWindowMessageW(L"StartMenu.PanelScreen");
        return m;
    }

    int tell(Tell what, unsigned long pid)
    {
        int n = 0;
        for (const HWND h : moreWindows())
        {
            DWORD owner = 0;
            GetWindowThreadProcessId(h, &owner);
            if ((pid == 0 || owner == pid) && owner != GetCurrentProcessId() && PostMessageW(h, message(), WPARAM(what), 0))
                ++n;
        }
        return n;
    }

    int forward(unsigned msg, quintptr w, qintptr l)
    {
        int n = 0;
        for (const HWND h : moreWindows())
            n += PostMessageW(h, msg, w, l) ? 1 : 0;
        return n;
    }

    bool menuHere()
    {
        if (GetSystemMetrics(SM_CMONITORS) < 2)
            return true;
        struct Ctx { HWND menu = nullptr; } ctx;
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            if (!IsWindowVisible(h) || !GetPropW(h, WinShell::LiveMenu))
                return TRUE;
            reinterpret_cast<Ctx*>(p)->menu = h;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&ctx));
        if (!ctx.menu)
            return !second(); // меню ещё не показалось
        return reinterpret_cast<quintptr>(MonitorFromWindow(ctx.menu, MONITOR_DEFAULTTONEAREST)) == monitor();
    }

    bool showsWindow(int apps, bool secondPanel, bool sameMonitor, bool orphan)
    {
        if (apps <= 0 || (apps == 1 && !secondPanel))
            return true;
        return orphan ? !secondPanel : sameMonitor;
    }
}
