#include "WindowGuard.h"

#include "Shell.h"

#include <QCoreApplication>
#include <QTimer>
#include <QWidget>
#include <QWinEventNotifier>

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

    bool crashed(quint32 code)
    {
        return (code & 0xF0000000u) == 0xC0000000u && code != 0xC000013Au /*Ctrl+C*/ && code != 0xC000026Bu && code != 0xC0000142u /*выход из Windows*/;
    }

    void watchHost(quint32 pid)
    {
        const HANDLE host = pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, pid) : nullptr;
        if (!host)
            return;
        auto* gone = new QWinEventNotifier(host, qApp);
        QObject::connect(gone, &QWinEventNotifier::activated, qApp, [gone, host] {
            gone->setEnabled(false);
            DWORD code = 0;
            GetExitCodeProcess(host, &code);
            if (!crashed(code))
                return;
            FILETIME made{}, died{}, a{}, b{};
            const auto num = [](const FILETIME& t) { return quint64(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
            if (GetProcessTimes(host, &made, &died, &a, &b) && num(died) - num(made) < 60ull * 10000000ull)
            {
                WinShell::log(QStringLiteral("главный процесс упал сразу после запуска (код %1) — больше не запускаю").arg(code, 0, 16));
                return;
            }
            WinShell::log(QStringLiteral("главный процесс упал (код %1) — запускаю снова").arg(code, 0, 16));
            // Ключ нужен: запуск без ключей при живой программе открывает меню, а следят двое
            QTimer::singleShot(500, qApp, [] { WinShell::startSelf(QStringLiteral("--restarted")); });
        });
        // В своём потоке: занятый главный процесс отвечает не сразу, а панель в это время замирала бы посреди движения
        std::thread([host, pid] {
            HangCount count;
            while (WaitForSingleObject(host, 3000) == WAIT_TIMEOUT)
                if (count.tick(processHung(pid), qint64(GetTickCount64())))
                {
                    WinShell::log(QStringLiteral("главный процесс не отвечает — перезапускаю"));
                    TerminateProcess(host, 0xC0000194u); // как сбой: дальше сработает слежение выше
                    return;
                }
        }).detach();
    }

    int selfTest()
    {
        if (!crashed(0xC0000005u) || !crashed(0xC0000409u) || crashed(0) || crashed(1) || crashed(0xFFFFFFFFu) || crashed(0xC000013Au) || crashed(0x40010004u))
            return 7;
        {
            CrashCount a, b;
            for (int i = 0; i < 4; ++i)
                if (a.tick(1000000 + i * 10000) || b.tick(1000000 + i * 60000))
                    return 8;
            if (!a.tick(1040000) || b.tick(1240000) || b.tick(1300000))
                return 8;
        }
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
