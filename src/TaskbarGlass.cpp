#include "TaskbarGlass.h"

#include <dwmapi.h>
#include <utility>

namespace
{
    void blur(HWND h)
    {
        struct Accent { int state, flags; DWORD color; int animation; };
        struct Data { int attribute; void* data; SIZE_T size; };
        using Fn = BOOL(WINAPI*)(HWND, Data*);
        static const auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute")));
        if (!fn)
            return;
        Accent a{3 /*BLURBEHIND*/, 0, 0x01000000, 0}; // без своего оттенка: цвет рисует панель
        Data d{19 /*WCA_ACCENT_POLICY*/, &a, sizeof(a)};
        fn(h, &d);
    }

    LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_NCHITTEST)
            return HTTRANSPARENT;
        if (msg == WM_MOUSEACTIVATE)
            return MA_NOACTIVATE;
        if (msg == WM_TIMER) // сразу после запуска Windows может потерять размытие нового окна: включаем ещё раз
        {
            KillTimer(h, wp);
            blur(h);
            InvalidateRect(h, nullptr, TRUE);
            return 0;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    HWND create()
    {
        const HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc = {sizeof(wc)};
        wc.lpfnWndProc = proc;
        wc.hInstance = inst;
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)); // чёрный GDI = прозрачный для DWM
        wc.lpszClassName = L"StartMenu.Glass";
        RegisterClassExW(&wc); // повторная регистрация безвредна
        const HWND h = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_TOPMOST, L"StartMenu.Glass", L"", WS_POPUP, 0, 0, 1, 1,
                                       nullptr, nullptr, inst, nullptr);
        if (h)
        {
            const COLORREF none = 0xFFFFFFFE; // DWMWA_COLOR_NONE: без системной рамки
            DwmSetWindowAttribute(h, 34 /*DWMWA_BORDER_COLOR*/, &none, sizeof(none));
            const BOOL stay = TRUE; // показ окна по наведению на превью стекло не прячет — оно остаётся вместе с панелью
            DwmSetWindowAttribute(h, DWMWA_EXCLUDED_FROM_PEEK, &stay, sizeof(stay));
        }
        return h;
    }
}

TaskbarGlass::~TaskbarGlass()
{
    for (const Wnd& w : std::as_const(m_wnds))
        DestroyWindow(w.h);
}

void TaskbarGlass::hideFrom(qsizetype n)
{
    for (; n < m_wnds.size(); ++n)
        if (IsWindowVisible(m_wnds[n].h))
            ShowWindow(m_wnds[n].h, SW_HIDE);
}

void TaskbarGlass::sync(HWND panel, const QList<Piece>& pieces)
{
    m_pieces = panel && IsWindowVisible(panel) ? pieces : QList<Piece>{};
    while (m_wnds.size() < m_pieces.size())
    {
        const HWND h = create();
        if (!h)
        {
            m_pieces.resize(m_wnds.size());
            break;
        }
        m_wnds.append({h, -1});
    }
    hideFrom(m_pieces.size());
    follow(panel);
}

void TaskbarGlass::follow(HWND panel)
{
    if (m_pieces.isEmpty())
        return;
    if (!IsWindowVisible(panel))
        return hideFrom(0);
    RECT p = {};
    GetWindowRect(panel, &p);
    const auto top = [](HWND h) { return (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    HWND above = panel;
    for (qsizetype i = 0; i < m_pieces.size(); ++i)
    {
        Wnd& w = m_wnds[i];
        const Piece& pc = m_pieces[i];
        const int round = pc.round ? 2 /*DWMWCP_ROUND*/ : 1 /*DWMWCP_DONOTROUND*/;
        if (w.round != round)
        {
            w.round = round;
            DwmSetWindowAttribute(w.h, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
        }
        RECT want = pc.r, now = {};
        OffsetRect(&want, p.left, p.top);
        GetWindowRect(w.h, &now);
        if (IsIconic(w.h))
            ShowWindow(w.h, SW_SHOWNOACTIVATE);
        const bool shown = IsWindowVisible(w.h);
        if (!shown || !EqualRect(&want, &now) || GetWindow(above, GW_HWNDNEXT) != w.h)
        {
            if (top(panel) && !top(w.h)) // «под окном поверх всех» само признак не даёт
                SetWindowPos(w.h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetWindowPos(w.h, above, want.left, want.top, want.right - want.left, want.bottom - want.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            if (!shown)
            {
                blur(w.h);
                SetTimer(w.h, 1, 300, nullptr);
                SetTimer(w.h, 2, 1500, nullptr);
                SetTimer(w.h, 3, 5000, nullptr);
            }
        }
        above = w.h;
    }
}
