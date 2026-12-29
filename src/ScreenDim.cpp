#include "ScreenDim.h"
#include "Theme.h"

#include "Shell.h"

#include <QCoreApplication>
#include <QRect>
#include <cmath>
#include <cstdio>
#include <dwmapi.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
    constexpr wchar_t ClassName[] = L"StartMenu.Dim";
    constexpr wchar_t LevelProp[] = L"StartMenu.DimLevel";
    constexpr DWORD ExcludeFromCapture = 0x11;   // WDA_EXCLUDEFROMCAPTURE (нет в старых заголовках)
    constexpr UINT SetLevelMsg = WM_APP + 41;
    constexpr int OffHotkey = 1;

    HWND hostWindow() { return FindWindowW(ClassName, nullptr); }
}

ScreenDim* ScreenDim::get()
{
    static auto* one = new ScreenDim;
    return one;
}

int ScreenDim::wheel(int dim, int light, int add, bool atZero, int* rest)
{
    *rest = 0;
    if (dim > 0)
        return std::clamp(dim - add, 0, 100);
    if (add < 0 && light == 0)
        return atZero ? std::min(-add, 100) : 0;
    *rest = add;
    return 0;
}

int ScreenDim::level() const
{
    if (m_hwnd)
        return m_level;
    const HWND other = hostWindow();
    return other ? static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(other, LevelProp))) : 0;
}

void ScreenDim::set(int pct)
{
    pct = std::clamp(pct, 0, 100);
    if (pct == level())
        return;
    if (!m_hwnd)
        if (const HWND other = hostWindow())
        {
            DWORD_PTR res = 0;
            SendMessageTimeoutW(other, SetLevelMsg, pct, 0, SMTO_ABORTIFHUNG, 200, &res);
            emit changed();
            return;
        }
    if (!m_hwnd && !open())
        return;
    m_level = pct;
    SetPropW(static_cast<HWND>(m_hwnd), LevelProp, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(pct)));
    if (pct > 0 && !m_hotkey)
        m_hotkey = RegisterHotKey(static_cast<HWND>(m_hwnd), OffHotkey, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_HOME);
    m_clock.start();
    m_fade.start();
    step();
    emit changed();
}

bool ScreenDim::open()
{
    static bool ready = false;
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!ready)
    {
        WNDCLASSW c = {};
        c.lpfnWndProc = reinterpret_cast<WNDPROC>(&ScreenDim::proc);
        c.hInstance = inst;
        c.lpszClassName = ClassName;
        c.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        RegisterClassW(&c);
        m_fade.setInterval(15);
        connect(&m_fade, &QTimer::timeout, this, &ScreenDim::step);
        m_top.setInterval(1000);
        connect(&m_top, &QTimer::timeout, this, &ScreenDim::raise);
        ready = true;
    }
    const HWND h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, ClassName, L"", WS_POPUP,
                                   0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
    if (!h)
        return false;
    m_hwnd = h;
    m_alpha = 0;
    SetLayeredWindowAttributes(h, 0, 0, LWA_ALPHA);
    if (!qEnvironmentVariableIsSet("STARTMENU_DIM_CAPTURE")) // проверка: увидеть затемнение на снимке
        SetWindowDisplayAffinity(h, ExcludeFromCapture);
    SetPropW(h, L"NonRudeHWND", reinterpret_cast<HANDLE>(TRUE)); // Windows не примет нас за программу на весь экран
    place();
    ShowWindow(h, SW_SHOWNOACTIVATE);
    // Меню и подсказки открываются выше нас — тут же возвращаемся наверх
    const auto up = [](HWINEVENTHOOK, DWORD, HWND w, LONG obj, LONG, DWORD, DWORD) {
        ScreenDim* d = get();
        if (obj == OBJID_WINDOW && w && w != d->m_hwnd && (GetWindowLongPtrW(w, GWL_STYLE) & WS_CHILD) == 0)
            d->raise();
    };
    m_hooks[0] = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, up, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_hooks[1] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, up, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_top.start();
    return true;
}

void ScreenDim::close()
{
    m_fade.stop();
    m_top.stop();
    for (void*& k : m_hooks)
        if (void* was = std::exchange(k, nullptr))
            UnhookWinEvent(static_cast<HWINEVENTHOOK>(was));
    if (const HWND h = static_cast<HWND>(std::exchange(m_hwnd, nullptr)))
    {
        if (std::exchange(m_hotkey, false))
            UnregisterHotKey(h, OffHotkey);
        RemovePropW(h, LevelProp);
        RemovePropW(h, L"NonRudeHWND");
        DestroyWindow(h);
    }
}

void ScreenDim::place()
{
    SetWindowPos(static_cast<HWND>(m_hwnd), HWND_TOPMOST, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                 GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), SWP_NOACTIVATE);
}

void ScreenDim::raise()
{
    for (HWND w = static_cast<HWND>(m_hwnd); w && (w = GetWindow(w, GW_HWNDPREV));)
        if (IsWindowVisible(w))
        {
            SetWindowPos(static_cast<HWND>(m_hwnd), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            return;
        }
}

void ScreenDim::step()
{
    const qreal to = alphaOf(m_level);
    const qreal dt = std::clamp<qreal>(m_clock.restart(), 1, 50);
    m_alpha = Theme::motion() ? to + (m_alpha - to) * std::exp(-dt / 60.0) : to;
    if (std::abs(m_alpha - to) < 0.6)
        m_alpha = to;
    SetLayeredWindowAttributes(static_cast<HWND>(m_hwnd), 0, static_cast<BYTE>(qRound(m_alpha)), LWA_ALPHA);
    if (m_alpha != to)
        return;
    m_fade.stop();
    if (m_level == 0)
        close();
}

int ScreenDim::selfTest()
{
    if (hostWindow())
    {
        std::fprintf(stderr, "dim: экран уже затемнён другим процессом, проверка пропущена\n");
        return 1;
    }
    int bad = 0;
    const auto check = [&bad](bool ok, const char* what) {
        std::fprintf(stderr, "%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    const auto spin = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms)
        {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            Sleep(5);
        }
        DwmFlush();
    };
    const QRect all(0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    const auto light = [&all] { const QColor c = WinShell::screenMean(all); return (c.red() + c.green() + c.blue()) / 3.0; };
    const double before = light();
    set(60);
    spin(450);
    const HWND h = static_cast<HWND>(m_hwnd);
    const double hidden = light();
    BYTE a = 0;
    GetLayeredWindowAttributes(h, nullptr, &a, nullptr);
    SetWindowDisplayAffinity(h, WDA_NONE);
    spin(120);
    const double seen = light();
    std::fprintf(stderr, "свет: был %.1f, на снимке %.1f, на экране %.1f; непрозрачность %d\n", before, hidden, seen, a);
    check(a == alphaOf(60), "непрозрачность дошла до заданной");
    check(before < 4 || std::abs(hidden - before) < before * 0.12, "на снимке затемнения нет");
    check(before < 4 || std::abs(seen - before * 0.46) < before * 0.12, "экран потемнел до 46 %");
    const POINT mid{all.center().x(), all.center().y()};
    check(WindowFromPoint(mid) != h, "мышь проходит насквозь");
    check(GetForegroundWindow() != h, "фокус не забирает");
    check(hasHotkey(), "Ctrl+Alt+Home занято нами");
    const HWND other = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 8, 8, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(other, SW_SHOWNOACTIVATE);
    spin(120);
    bool above = false;
    for (HWND w = other; w && !above; w = GetWindow(w, GW_HWNDPREV))
        above = w == h;
    check(above, "новое окно поверх всех оказалось под затемнением");
    DestroyWindow(other);
    SendMessageW(h, WM_HOTKEY, OffHotkey, 0);
    spin(600);
    check(!hostWindow() && level() == 0, "сочетание убрало окно совсем");
    return bad;
}

qintptr __stdcall ScreenDim::proc(void* hv, unsigned msg, quintptr w, qintptr l)
{
    const HWND h = static_cast<HWND>(hv);
    ScreenDim* d = get();
    if (h == d->m_hwnd)
        switch (msg)
        {
        case WM_HOTKEY:
            d->set(0);
            return 0;
        case SetLevelMsg:
            d->set(static_cast<int>(w));
            return 0;
        case WM_DISPLAYCHANGE:
            d->place();
            break;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        }
    return DefWindowProcW(h, msg, w, l);
}
