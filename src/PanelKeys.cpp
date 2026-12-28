#include "PanelKeys.h"
#include <windows.h>
#include <algorithm>
#include <utility>

namespace
{
    const wchar_t* kClass = L"StartMenuPanelKeys";
    const wchar_t* kCount = L"StartMenu.Buttons";
    constexpr UINT kMessage = WM_APP + 41;

    HWND panel() { return FindWindowExW(HWND_MESSAGE, nullptr, kClass, nullptr); }
}

int PanelKeys::buttons()
{
    const HWND w = panel();
    return w ? static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(w, kCount))) : 0;
}

void PanelKeys::send(Kind kind, int index)
{
    const HWND w = panel();
    if (!w)
        return;
    if (kind == Digit || kind == DigitNew)
    {
        // Нажатие получили мы, а окно поднимать панели — передаём ей это право
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        AllowSetForegroundWindow(pid);
    }
    PostMessageW(w, kMessage, static_cast<WPARAM>(kind), index);
}

int PanelKeys::digitIndex(unsigned long vk)
{
    return vk >= '1' && vk <= '9' ? static_cast<int>(vk - '1') : vk == '0' ? 9 : -1;
}

int PanelKeys::pickWindow(int count, int active, int folded, int top)
{
    if (count <= 0)
        return -1;
    for (int i : {active, folded, top})
        if (i >= 0 && i < count)
            return i;
    return 0;
}

PanelKeys::Receiver::Receiver(std::function<void(Kind, int)> fn) : m_fn(std::move(fn))
{
    WNDCLASSW wc = {};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    wc.lpfnWndProc = [](HWND h, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
        if (msg == kMessage)
        {
            if (auto* self = reinterpret_cast<Receiver*>(GetWindowLongPtrW(h, GWLP_USERDATA)); self && self->m_fn && w <= Repeat)
                self->m_fn(static_cast<Kind>(w), static_cast<int>(l));
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    };
    RegisterClassW(&wc);
    const HWND h = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (h)
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    m_wnd = h;
}

PanelKeys::Receiver::~Receiver()
{
    if (m_wnd)
    {
        RemovePropW(static_cast<HWND>(m_wnd), kCount);
        DestroyWindow(static_cast<HWND>(m_wnd));
    }
}

void PanelKeys::Receiver::setButtons(int n)
{
    n = std::clamp(n, 0, 10);
    if (!m_wnd || n == m_n)
        return;
    m_n = n;
    if (n)
        SetPropW(static_cast<HWND>(m_wnd), kCount, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(n)));
    else
        RemovePropW(static_cast<HWND>(m_wnd), kCount);
}
