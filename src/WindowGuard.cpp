#include "WindowGuard.h"

#include <QWidget>

#include <thread>

#include <windows.h>
#include <dwmapi.h>

namespace
{
    // Запретить сворачивание нельзя: перехват в своём потоке чужой ShowWindow не видит. Windows сообщает о нём сразу после
    void CALLBACK minimized(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG, DWORD, DWORD)
    {
        if (object == OBJID_WINDOW && h && IsIconic(h) && WindowGuard::ours(quint32(GetWindowLongPtrW(h, GWL_EXSTYLE))))
            WindowGuard::unfold(h);
    }
}

namespace WindowGuard
{
    bool ours(quint32 exStyle) { return (exStyle & WS_EX_TOOLWINDOW) != 0; }

    void unfold(HWND h)
    {
        const QWidget* w = QWidget::find(reinterpret_cast<WId>(h));
        if (!w || w->isVisible())
        {
            ShowWindow(h, SW_SHOWNOACTIVATE);
            return;
        }
        // Окно было спрятано, а сворачивание его показало: возвращаем размер невидимо и прячем снова
        const auto cloak = [h](BOOL on) { DwmSetWindowAttribute(h, 13 /*DWMWA_CLOAK*/, &on, sizeof(on)); };
        cloak(TRUE);
        ShowWindow(h, SW_SHOWNOACTIVATE);
        ShowWindow(h, SW_HIDE);
        cloak(FALSE);
    }

    void install()
    {
        static HWINEVENTHOOK hook = nullptr;
        if (!hook)
            hook = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART, nullptr, minimized, GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
    }

    bool processHung(quint32 pid)
    {
        struct Ask { DWORD pid; bool hung; } ask{pid, false};
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            auto* a = reinterpret_cast<Ask*>(lp);
            DWORD p = 0;
            GetWindowThreadProcessId(h, &p);
            wchar_t cls[8] = {};
            if (p != a->pid || !GetClassNameW(h, cls, 8) || cls[0] != L'Q' || cls[1] != L't') // приёмник трея живёт в своём потоке
                return TRUE;
            // IsHungAppWindow не годится: поток, застывший без сообщений в очереди, Windows зависшим не считает.
            // Секунда ожидания здесь бывает, только когда окно уже не отвечает
            DWORD_PTR r = 0;
            a->hung = !SendMessageTimeoutW(h, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &r) && IsWindow(h);
            return FALSE; // окна Qt все в одном потоке — хватит одного
        }, reinterpret_cast<LPARAM>(&ask));
        return ask.hung;
    }

    int selfTest()
    {
        if (!ours(WS_EX_TOOLWINDOW) || ours(0))
            return 1;
        install();
        // Сворачивает другой поток, как чужая программа
        const auto stays = [](DWORD ex) {
            const HWND h = CreateWindowExW(ex | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, -32000, -32000, 40, 30, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE);
            std::thread([h] { ShowWindowAsync(h, SW_SHOWMINNOACTIVE); }).detach();
            for (const ULONGLONG until = GetTickCount64() + 400; GetTickCount64() < until;)
            {
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
                    DispatchMessageW(&m);
                Sleep(5);
            }
            const bool ok = !IsIconic(h);
            DestroyWindow(h);
            return ok;
        };
        if (!stays(WS_EX_TOOLWINDOW))
            return 2;
        if (stays(0))
            return 3;
        HangCount c;
        for (int i = 0; i < HangCount::Limit - 1; ++i)
            if (c.tick(true, i * 3000))
                return 4;
        if (!c.tick(true, 12000) || c.tick(false, 15000) || c.tick(true, 18000))
            return 5;
        for (int i = 0; i < 3; ++i)
            c.tick(true, 21000 + i * 3000);
        if (c.tick(true, 900000)) // компьютер спал
            return 6;
        return 0;
    }
}
