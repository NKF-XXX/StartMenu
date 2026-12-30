#include "KeyHook.h"
#include "PanelKeys.h"
#include <QMetaObject>
#include <QCoreApplication>
#include <QTimer>
#include "Shell.h"
#include "TrayHost.h"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <ole2.h> // WIN32_LEAN_AND_MEAN выкидывает COM-заголовки, а UI Automation они нужны
#include <UIAutomation.h>
#include <atomic>
#include <thread>

namespace
{
    // Перехватчики живут в своём потоке с высоким приоритетом, а не в основном потоке трея.
    // Пока основной поток занят (буфер обмена, меню трея, запуск процессов), Windows ждёт ответа хука —
    // и весь ввод в системе (мышь в игре, клавиши) подтормаживал бы, а при долгой паузе Windows снимает хук.
    // Все переменные ниже трогает только поток перехвата (кроме помеченных atomic).
    HHOOK g_kbHook = nullptr;
    HHOOK g_mouseHook = nullptr;
    bool g_winDown = false;
    DWORD g_winDownTick = 0;      // когда нажали Win (зависшее «нажата» — сбрасываем)
    DWORD g_swallowTick = 0;      // когда проглотили нажатие мыши на кнопке «Пуск»
    bool g_combo = false;
    bool g_rawWinDown = false;    // сырой ввод видел нажатие Win, которое перехват пропустил
    bool g_rawCombo = false;
    bool g_winInjected = false;   // Win была нужна для сочетания — мы сами передали её нажатие системе
    DWORD g_winVk = VK_LWIN;
    unsigned g_digits = 0;        // цифры, нажатие которых забрали мы: их повтор и отпускание тоже наши
    bool g_swallowUp = false;

    std::atomic<bool> g_wanted{false};   // хуки должны стоять
    std::atomic<bool> g_installed{false};
    std::atomic<DWORD> g_lastHookTick{0}; // когда хук последний раз что-то получил — для сторожка

    std::thread g_hookThread;
    std::atomic<DWORD> g_hookThreadId{0};
    enum : UINT
    {
        MsgCheckAlive = WM_APP + 1,
        MsgReinstallOnTop,
        MsgResync,
        MsgResetState,
        MsgTapGuard,
        MsgStartFailed,
    };
    void post(UINT message);

    constexpr int kEmergencyId = 0x5352;          // номер аварийного хоткея Ctrl+Alt+Shift+R
    std::atomic<bool> g_emergencyWanted{false};
    bool g_winPassed = false;                     // Win нажата при открытом родном «Пуске» — отдаём её системе как есть
    bool g_rawSkip = false;                       // то же для сырого ввода: это нажатие не «прошло мимо» перехвата
    std::atomic<intptr_t> g_nativeStartWnd{0};    // окно родного «Пуска»/поиска, которое сейчас получило фокус
    std::atomic<unsigned> g_fgGen{0};             // номер последней смены активного окна (для отложенной переустановки)
    UINT_PTR g_guardTimer = 0;                    // таймер отката: основная программа не подтвердила нажатие Win
    DWORD g_guardStart = 0;
    std::atomic<bool> g_tapAcked{false};          // основная программа подтвердила обработку последнего нажатия
    bool g_extWinDown = false;                    // Win держит чужая программа (вставленные нажатия: PowerToys, AutoHotkey)
    DWORD g_extWinTick = 0;

    // ---------- кнопка «Пуск» на панели задач ----------
    // Где она, узнаём через UI Automation в отдельном потоке (это медленно, в хуке так нельзя).
    // Хук мыши только сравнивает координаты клика с запомненным прямоугольником.
    std::atomic<bool> g_startEnabled{true};
    std::atomic<bool> g_winEnabled{true};
    std::atomic<long> g_startL{0}, g_startT{0}, g_startR{0}, g_startB{0};
    std::atomic<long> g_barL{0}, g_barT{0}, g_barR{0}, g_barB{0};
    std::atomic<DWORD> g_lastLocate{0};
    HANDLE g_locateEvent = nullptr;
    HANDLE g_stopEvent = nullptr;
    std::thread g_locator;

    std::atomic<DWORD> g_lastTapTick{0};
    HWINEVENTHOOK g_fgHook = nullptr;

    void emitTapped()
    {
        g_lastTapTick = GetTickCount();
        g_tapAcked = false; // новое нажатие ждёт своего подтверждения
        // В хуке нельзя долго работать — только ставим сигнал в очередь основного потока.
        QMetaObject::invokeMethod(&KeyHook::instance(), [] { emit KeyHook::instance().winTapped(); }, Qt::QueuedConnection);
        post(MsgTapGuard); // откат на родной «Пуск», если меню так и не появится
    }

    void requestLocate()
    {
        const DWORD now = GetTickCount();
        if (now - g_lastLocate.load() > 700 && g_locateEvent)
        {
            g_lastLocate = now;
            SetEvent(g_locateEvent);
        }
    }

    void locateStartButton(IUIAutomation* uia)
    {
        HWND bar = reinterpret_cast<HWND>(TrayHost::explorerTrayWnd()); // не наш приёмник трея того же класса
        RECT br = {};
        if (!bar || !GetWindowRect(bar, &br))
            return;
        g_barL = br.left; g_barT = br.top; g_barR = br.right; g_barB = br.bottom;

        IUIAutomationElement* root = nullptr;
        if (FAILED(uia->ElementFromHandle(bar, &root)) || !root)
            return;
        VARIANT id;
        VariantInit(&id);
        id.vt = VT_BSTR;
        id.bstrVal = SysAllocString(L"StartButton");
        IUIAutomationCondition* cond = nullptr;
        IUIAutomationElement* button = nullptr;
        if (SUCCEEDED(uia->CreatePropertyCondition(UIA_AutomationIdPropertyId, id, &cond)) && cond
            && SUCCEEDED(root->FindFirst(TreeScope_Descendants, cond, &button)) && button)
        {
            RECT r = {};
            if (SUCCEEDED(button->get_CurrentBoundingRectangle(&r)) && r.right > r.left)
            {
                g_startL = r.left; g_startT = r.top; g_startR = r.right; g_startB = r.bottom;
            }
            button->Release();
        }
        if (cond)
            cond->Release();
        VariantClear(&id);
        root->Release();
    }

    void locatorThread()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IUIAutomation* uia = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))))
        {
            HANDLE events[2] = {g_stopEvent, g_locateEvent};
            locateStartButton(uia);
            // Сразу после включения компьютера панель задач и кнопка «Пуск» появляются не сразу —
            // пока кнопка не найдена, ищем её заново каждые 2 с, а не только когда курсор над панелью.
            for (;;)
            {
                const DWORD wait = g_startR.load() > g_startL.load() ? INFINITE : 2000;
                const DWORD r = WaitForMultipleObjects(2, events, FALSE, wait);
                if (r != WAIT_OBJECT_0 + 1 && r != WAIT_TIMEOUT)
                    break;
                locateStartButton(uia);
            }
            uia->Release();
        }
        CoUninitialize();
    }

    bool inStartButton(POINT pt)
    {
        return g_startR.load() > g_startL.load() && pt.x >= g_startL && pt.x < g_startR && pt.y >= g_startT
               && pt.y < g_startB;
    }

    bool inTaskbar(POINT pt)
    {
        return pt.x >= g_barL && pt.x < g_barR && pt.y >= g_barT && pt.y < g_barB;
    }

    // Перед тем как «съесть» клик, проверяем по живым данным: панель задач видна (не уехала при автоскрытии)
    // и точка действительно на ней. Иначе запомненный прямоугольник мог устареть.
    bool taskbarReallyUnder(POINT pt)
    {
        HWND bar = reinterpret_cast<HWND>(TrayHost::explorerTrayWnd());
        RECT r = {};
        if (!bar || !IsWindowVisible(bar) || !GetWindowRect(bar, &r) || !PtInRect(&r, pt))
            return false;
        // Над игрой в окне на весь экран панель задач «видима», но лежит ПОД игрой: клик достаётся игре.
        // Проверяем без сообщений другим окнам (WindowFromPoint шлёт WM_NCHITTEST и под нагрузкой может
        // задержать перехват — тогда Windows отдаёт клик родному «Пуску»): если активное окно закрывает весь
        // монитор, панель «наша», только когда она выше него по z-порядку.
        if (HWND fg = GetForegroundWindow(); fg && fg != bar)
        {
            RECT fr = {};
            MONITORINFO fm = {sizeof(fm)};
            if (GetWindowRect(fg, &fr) && GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &fm)
                && fr.left <= fm.rcMonitor.left && fr.top <= fm.rcMonitor.top && fr.right >= fm.rcMonitor.right
                && fr.bottom >= fm.rcMonitor.bottom)
            {
                wchar_t cls[32] = {};
                GetClassNameW(fg, cls, 32);
                const bool desktop = wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0;
                if (!desktop)
                {
                    bool barAbove = false;
                    for (HWND h = GetWindow(fg, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV))
                        if (h == bar)
                        {
                            barAbove = true;
                            break;
                        }
                    if (!barAbove)
                        return false;
                }
            }
        }
        MONITORINFO mi = {sizeof(mi)};
        if (!GetMonitorInfoW(MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST), &mi))
            return false;
        RECT vis = {};
        IntersectRect(&vis, &r, &mi.rcMonitor);
        const long area = (r.right - r.left) * (r.bottom - r.top);
        const long visArea = (vis.right - vis.left) * (vis.bottom - vis.top);
        return area > 0 && visArea * 2 >= area; // при автоскрытии на экране остаётся пара пикселей
    }

    // Активное окно запущено от администратора? Тогда наш хук (обычные права) не видит его ввод — это не «смерть» хука.
    bool foregroundElevated()
    {
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (!fg || !GetWindowThreadProcessId(fg, &pid) || !pid)
            return false;
        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!proc)
            return true;
        bool elevated = true; // не смогли открыть токен — почти наверняка процесс выше нас по правам
        HANDLE token = nullptr;
        if (OpenProcessToken(proc, TOKEN_QUERY, &token))
        {
            TOKEN_ELEVATION e = {};
            DWORD size = 0;
            if (GetTokenInformation(token, TokenElevation, &e, sizeof(e), &size))
                elevated = e.TokenIsElevated != 0;
            CloseHandle(token);
        }
        CloseHandle(proc);
        return elevated;
    }

    bool winPhysicallyDown()
    {
        return (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000);
    }

    // Родной «Пуск»/поиск Windows сейчас на переднем плане? Сверяем с живым активным окном — «залипнуть» признак не может.
    bool nativeStartInFront()
    {
        const intptr_t w = g_nativeStartWnd.load();
        return w && GetForegroundWindow() == reinterpret_cast<HWND>(w);
    }

    void logAsync(const QString& text)
    {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [text] { WinShell::log(text); }, Qt::QueuedConnection);
    }

    // ---------- откат: основная программа не подтвердила нажатие ----------
    // Основная программа (трей) после каждого нажатия явно подтверждает: «обработала» — открыла меню, закрыла его,
    // запускает или намеренно проигнорировала (KeyHook::acknowledgeTap). Нет подтверждения за 1,5 с — программа
    // зависла или не работает, и клавиша не должна «глохнуть»: открываем родной «Пуск». Окна не перебираем —
    // поток хука должен возвращаться за миллисекунды.
    void stopGuard()
    {
        if (g_guardTimer)
        {
            KillTimer(nullptr, g_guardTimer);
            g_guardTimer = 0;
        }
    }

    void openNativeStart(const QString& reason)
    {
        g_lastTapTick = 0; // иначе страховка от двойного «Пуска» тут же закрыла бы его клавишей Esc
        INPUT in[4] = {};
        for (INPUT& i : in)
            i.type = INPUT_KEYBOARD;
        in[0].ki.wVk = VK_CONTROL;
        in[1].ki.wVk = VK_ESCAPE;
        in[2].ki.wVk = VK_ESCAPE;
        in[2].ki.dwFlags = KEYEVENTF_KEYUP;
        in[3].ki.wVk = VK_CONTROL;
        in[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, in, sizeof(INPUT));
        logAsync(reason);
    }

    void CALLBACK guardTick(HWND, UINT, UINT_PTR, DWORD)
    {
        if (!g_wanted || !(g_winEnabled || g_startEnabled) || g_tapAcked.load())
        {
            stopGuard(); // подтверждение пришло (или перехват выключили) — всё в порядке
            return;
        }
        if (GetTickCount() - g_guardStart < 1500)
            return;
        stopGuard();
        openNativeStart(QStringLiteral("нет подтверждения от основной программы за 1,5 с после нажатия — открыт родной «Пуск» (Ctrl+Esc)"));
    }

    void tapGuardImpl()
    {
        return; // откат на родной «Пуск» отключён: он давал ложные открытия стандартного меню
        // Второе нажатие, пока ждём, — человек сам разбирается: не вмешиваемся
        if (g_guardTimer)
        {
            stopGuard();
            return;
        }
        if (g_tapAcked.load())
            return; // подтверждение пришло раньше, чем мы дошли до этого сообщения
        g_guardStart = GetTickCount();
        g_guardTimer = SetTimer(nullptr, 0, 100, guardTick);
    }

    void startFailedImpl()
    {
        return; // см. tapGuardImpl
        // Меню упало сразу после запуска по нажатию: подтверждение уже было, но меню нет. Нажатие должно быть свежим
        if (!g_wanted || !(g_winEnabled || g_startEnabled) || GetTickCount() - g_lastTapTick.load() > 6000)
            return;
        openNativeStart(QStringLiteral("меню упало при запуске — открыт родной «Пуск» (Ctrl+Esc)"));
    }

    // ---------- хуки ----------

    // Отпустить Win для системы так, чтобы её «Пуск» не открылся: Win↑ после «пустой» клавиши 0xE8 —
    // для Windows это сочетание, а не одиночное нажатие.
    void sendMaskedWinUp(DWORD vk)
    {
        INPUT in[3] = {};
        for (auto& i : in)
            i.type = INPUT_KEYBOARD;
        in[0].ki.wVk = 0xE8;
        in[1].ki.wVk = 0xE8;
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        in[2].ki.wVk = static_cast<WORD>(vk);
        in[2].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
        SendInput(3, in, sizeof(INPUT));
    }

    LRESULT CALLBACK keyboardProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION)
        {
            g_lastHookTick = GetTickCount();
            const auto* k = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
            // Запоминаем, что Win держит чужая программа (вставленные нажатия): resync не должен её «отпускать».
            // Пока мы сами держим Win (g_winDown), вставленное нажатие — наше, его не считаем.
            if ((k->vkCode == VK_LWIN || k->vkCode == VK_RWIN) && (k->flags & LLKHF_INJECTED))
            {
                if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP)
                    g_extWinDown = false;
                else if (!g_winDown)
                {
                    g_extWinDown = true;
                    g_extWinTick = GetTickCount();
                }
            }
            else if ((k->vkCode == VK_LWIN || k->vkCode == VK_RWIN) && (wParam == WM_KEYUP || wParam == WM_SYSKEYUP))
                g_extWinDown = false;
            // Свои же вставленные события пропускаем, иначе зациклимся.
            if (g_winEnabled && !(k->flags & LLKHF_INJECTED))
            {
                const bool isWin = (k->vkCode == VK_LWIN || k->vkCode == VK_RWIN);
                const bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
                const bool up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);

                // Родной «Пуск»/поиск Windows уже открыт — Win отдаём системе как есть (она его закроет),
                // и всё нажатие, вместе с отпусканием, идёт мимо нас.
                if (isWin && g_winPassed)
                {
                    if (up)
                        g_winPassed = false;
                    return CallNextHookEx(g_kbHook, code, wParam, lParam);
                }
                if (isWin && down && !g_winDown && nativeStartInFront())
                {
                    g_winPassed = true;
                    return CallNextHookEx(g_kbHook, code, wParam, lParam);
                }

                // Одиночное нажатие Win Windows не видит вовсе — так её «Пуск» не может открыться ни при каких
                // скоростях. Нажатие Win глотаем; если, пока она зажата, нажали другую клавишу (Win+E, Win+Shift+S…),
                // сами передаём системе «Win нажата» и эту клавишу — сочетание работает как обычно.
                if (isWin && (down || up))
                    logAsync(QStringLiteral("диагностика: Win %1 перехвачена хуком%2").arg(down ? QStringLiteral("вниз") : QStringLiteral("вверх"),
                                 up && g_winDown && g_combo ? QStringLiteral(" (было сочетание, меню не открываю)") : QString()));
                if (isWin && down)
                {
                    if (!g_winDown || GetTickCount() - g_winDownTick > 10000)
                    {
                        g_winDown = true;
                        g_combo = false;
                        g_winInjected = false;
                        g_winVk = k->vkCode;
                        g_winDownTick = GetTickCount();
                        PanelKeys::send(PanelKeys::Down);
                    }
                    else if (!g_combo)
                        PanelKeys::send(PanelKeys::Repeat);
                    return 1; // и первое нажатие, и автоповтор — системе не отдаём
                }
                if (isWin && up)
                {
                    PanelKeys::send(PanelKeys::Up);
                    const bool ours = g_winDown; // это мы проглотили её нажатие
                    const bool tap = g_winDown && !g_combo;
                    const bool injected = g_winInjected;
                    g_winDown = g_winInjected = false;
                    g_rawWinDown = false; // отпускание увидели мы — сырой ввод его уже не получит
                    // ГЛАВНОЕ ПРАВИЛО: если система считает Win нажатой, отпускание отдаём ей обязательно —
                    // иначе Win «залипает», и Ctrl+C / Ctrl+V превращаются в Win+Ctrl+… (выбор динамиков и т.п.).
                    // Так бывает, когда Windows не дождалась перехвата на нажатии Win и пропустила его сама,
                    // когда перехват переставлялся между нажатием и отпусканием, или когда Win передали мы (сочетание).
                    const bool systemHasIt = injected || !ours || (GetAsyncKeyState(static_cast<int>(k->vkCode)) & 0x8000);
                    if (tap)
                        emitTapped();
                    if (injected)
                        return CallNextHookEx(g_kbHook, code, wParam, lParam); // сочетание — обычное отпускание
                    if (systemHasIt)
                    {
                        sendMaskedWinUp(k->vkCode); // отпускаем для системы, но без открытия её «Пуска»
                        return 1;
                    }
                    return 1;
                }
                // Win+цифра — программа нашего дока. Win при этом системе не отдаём: спрятанная панель сочетания не увидит
                if (const int digit = PanelKeys::digitIndex(k->vkCode); digit >= 0)
                {
                    const unsigned bit = 1u << digit;
                    if (up && (g_digits & bit))
                    {
                        g_digits &= ~bit;
                        return 1;
                    }
                    if (down && (g_digits & bit) && g_winDown)
                        return 1; // автоповтор
                    if (down)
                        g_digits &= ~bit;
                    const auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
                    if (down && g_winDown && !g_winInjected && !held(VK_CONTROL) && !held(VK_MENU) && PanelKeys::buttons() > 0)
                    {
                        g_combo = true;
                        g_digits |= bit;
                        g_winDownTick = GetTickCount(); // Win точно держат: срок «залипания» считаем заново
                        logAsync(QStringLiteral("диагностика: Win+цифра, кнопка %1").arg(digit + 1));
                        PanelKeys::send(held(VK_SHIFT) ? PanelKeys::DigitNew : PanelKeys::Digit, digit);
                        return 1;
                    }
                }
                if (g_winDown && down)
                {
                    if (!g_combo)
                        PanelKeys::send(PanelKeys::Up); // другое сочетание — номера убрать
                    g_combo = true;
                    if (!g_winInjected)
                    {
                        if (k->vkCode == 'L')
                        {
                            // Win+L из вставленных клавиш Windows не выполняет — блокируем сами
                            LockWorkStation();
                            return 1;
                        }
                        // Порядок важен: сначала Win, потом сама клавиша — поэтому настоящую глотаем и вставляем обе
                        INPUT in[2] = {};
                        in[0].type = in[1].type = INPUT_KEYBOARD;
                        in[0].ki.wVk = static_cast<WORD>(g_winVk);
                        in[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
                        in[1].ki.wVk = static_cast<WORD>(k->vkCode);
                        in[1].ki.wScan = static_cast<WORD>(k->scanCode);
                        in[1].ki.dwFlags = (k->flags & LLKHF_EXTENDED) ? KEYEVENTF_EXTENDEDKEY : 0;
                        SendInput(2, in, sizeof(INPUT));
                        g_winInjected = true;
                        return 1;
                    }
                }
            }
        }
        return CallNextHookEx(g_kbHook, code, wParam, lParam);
    }

    LRESULT CALLBACK mouseProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION)
        {
            g_lastHookTick = GetTickCount();
            const auto* m = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
            // Win + клик/колёсико (сочетания в играх и утилитах) — это не одиночное нажатие Win
            if (g_winDown && wParam != WM_MOUSEMOVE && !(m->flags & LLMHF_INJECTED))
                g_combo = true;
            if (g_startEnabled && !(m->flags & LLMHF_INJECTED))
            {
                switch (wParam)
                {
                case WM_MOUSEMOVE:
                    // Курсор над панелью задач — уточним, где сейчас кнопка «Пуск»
                    // (при выравнивании по центру она сдвигается, когда открываются программы).
                    if (inTaskbar(m->pt) || g_barR.load() == 0)
                        requestLocate();
                    break;
                case WM_LBUTTONDOWN:
                    if (inStartButton(m->pt) && taskbarReallyUnder(m->pt))
                    {
                        g_swallowUp = true;
                        g_swallowTick = GetTickCount();
                        return 1; // родной «Пуск» не увидит клика
                    }
                    break;
                case WM_LBUTTONUP:
                    if (g_swallowUp)
                    {
                        g_swallowUp = false;
                        emitTapped();
                        return 1;
                    }
                    break;
                default:
                    break;
                }
            }
        }
        return CallNextHookEx(g_mouseHook, code, wParam, lParam);
    }

    // ---------- обслуживание (только в потоке перехвата) ----------

    void resyncImpl()
    {
        // Отпускание Win или кнопки мыши могло не дойти до нас (фокус ушёл в окно администратора,
        // чужой перехватчик проглотил). Тогда сверяем с настоящим состоянием клавиатуры и мыши —
        // иначе Win «залипла» бы навсегда и каждое следующее нажатие считалось бы сочетанием.
        // Пока Win проглочена, система её «нажатой» не считает — проверить по клавиатуре нельзя, поэтому
        // зависшее «нажата» (отпускание ушло в окно администратора) сбрасываем по времени.
        if (g_winDown && ((g_winInjected && !winPhysicallyDown() && GetTickCount() - g_winDownTick > 1000)
                          || (!g_winInjected && GetTickCount() - g_winDownTick > 10000)))
            g_winDown = g_combo = g_winInjected = false;
        if (g_winPassed && !winPhysicallyDown())
            g_winPassed = false; // отпускание ушло мимо нас
        if (g_swallowUp && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000) && GetTickCount() - g_swallowTick > 1000)
            g_swallowUp = false;
        // Страховка от залипания: система считает Win нажатой, а мы знаем, что её никто не держит
        // (ни наш перехват, ни сырой ввод не видели нажатия) — отпускаем её сами.
        // Win, которую держит другая программа (PowerToys/AutoHotkey, экранная клавиатура), не трогаем — но не дольше 30 с
        const bool externalHeld = g_extWinDown && GetTickCount() - g_extWinTick < 30000;
        if (g_wanted && g_winEnabled && !g_winDown && !g_winPassed && !g_rawWinDown && !externalHeld && !foregroundElevated())
        {
            for (WORD vk : {WORD(VK_LWIN), WORD(VK_RWIN)})
                if (GetAsyncKeyState(vk) & 0x8000)
                {
                    sendMaskedWinUp(vk);
                    QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
                        WinShell::log(QStringLiteral("Win залипла в системе — отпустил"));
                    }, Qt::QueuedConnection);
                }
        }
    }

    void installHooks()
    {
        if (!g_kbHook)
            g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0);
        if (!g_mouseHook)
            g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
        g_installed = g_kbHook != nullptr;
        g_lastHookTick = GetTickCount();
    }

    void removeHooks()
    {
        if (g_kbHook) { UnhookWindowsHookEx(g_kbHook); g_kbHook = nullptr; }
        if (g_mouseHook) { UnhookWindowsHookEx(g_mouseHook); g_mouseHook = nullptr; }
        g_installed = false;
        g_winDown = g_combo = g_swallowUp = g_winInjected = g_winPassed = false;
        g_digits = 0;
    }

    void reinstallOnTopImpl()
    {
        resyncImpl();
        // Windows отдаёт клавиши сначала последнему поставленному перехватчику.
        // Если другой «Пуск» (Start11) поставил свой позже — переставляем наш, чтобы Win доставалась нам первыми.
        if (!g_wanted || g_winDown || winPhysicallyDown() || (GetAsyncKeyState(VK_LBUTTON) & 0x8000))
            return; // посреди нажатия Win или клика не трогаем
        if (HHOOK fresh = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0))
        {
            if (g_kbHook)
                UnhookWindowsHookEx(g_kbHook);
            g_kbHook = fresh;
        }
        // Клик по кнопке «Пуск» — то же самое для мыши
        if (HHOOK mouse = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0))
        {
            if (g_mouseHook)
                UnhookWindowsHookEx(g_mouseHook);
            g_mouseHook = mouse;
        }
        g_installed = g_kbHook != nullptr;
    }

    void checkAliveImpl()
    {
        if (!g_wanted)
            return;
        resyncImpl();
        // Система видела ввод заметно позже, чем до нас дошло последнее событие, — значит, хук сняли.
        // Исключение: ввод шёл в окно администратора — его наш хук и не должен видеть.
        LASTINPUTINFO li = {sizeof(li), 0};
        if (!GetLastInputInfo(&li))
            return;
        const bool dead = !g_kbHook || !g_mouseHook
                          || (static_cast<int>(li.dwTime - g_lastHookTick.load()) > 2000 && !foregroundElevated());
        if (!dead)
            return;
        // В журнал: если меню «не открылось», будет видно, что система снимала перехват
        QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
            WinShell::log(QStringLiteral("перехват Win/мыши снят системой — ставлю заново"));
        }, Qt::QueuedConnection);
        // Win сейчас зажата — состояние «нажата» сохраняем, иначе её отпускание откроет родной «Пуск»
        const bool keepWin = g_winDown && GetTickCount() - g_winDownTick < 10000;
        if (g_kbHook)
            UnhookWindowsHookEx(g_kbHook);
        if (g_mouseHook)
            UnhookWindowsHookEx(g_mouseHook);
        g_kbHook = g_mouseHook = nullptr;
        installHooks();
        g_winDown = keepWin;
        if (!keepWin)
            g_combo = g_winInjected = false;
        g_swallowUp = false;
    }

    // ---------- страховка: сырой ввод ----------
    // Windows может молча снять перехват (система или игра надолго заняли процессор) — тогда Win уходит мимо нас,
    // и до следующей проверки меню по Win не открывается. Сырой ввод (Raw Input) приходит всегда, но только для
    // нажатий, которые перехват НЕ проглотил. Значит, если мы видим здесь одиночное нажатие Win, а перехват
    // включён, — он его пропустил: открываем меню сами и сразу ставим перехват заново.

    void forceReinstall()
    {
        if (g_kbHook) { UnhookWindowsHookEx(g_kbHook); g_kbHook = nullptr; }
        if (g_mouseHook) { UnhookWindowsHookEx(g_mouseHook); g_mouseHook = nullptr; }
        g_winDown = g_combo = g_winInjected = g_swallowUp = false;
        installHooks();
    }

    LRESULT CALLBACK rawWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (msg == WM_INPUT)
        {
            RAWINPUT ri = {};
            UINT size = sizeof(ri);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != UINT(-1)
                && ri.header.dwType == RIM_TYPEKEYBOARD && ri.header.hDevice) // hDevice = 0 — вставленные (наши же) нажатия
            {
                const RAWKEYBOARD& kb = ri.data.keyboard;
                const bool isWin = kb.VKey == VK_LWIN || kb.VKey == VK_RWIN;
                const bool up = (kb.Flags & RI_KEY_BREAK) != 0;
                if (isWin && !up)
                {
                    if (!g_rawWinDown)
                    {
                        g_rawCombo = false;
                        g_rawSkip = g_winPassed; // это нажатие мы сами отдали родному «Пуску» — не «прошло мимо»
                    }
                    g_rawWinDown = true;
                }
                else if (isWin && up)
                {
                    const bool tap = g_rawWinDown && !g_rawCombo && !g_rawSkip;
                    g_rawSkip = false;
                    g_rawWinDown = false;
                    // Перехват это нажатие уже обработал (отдал отпускание системе, чтобы Win не залипла) — второй раз не открываем
                    if (tap && g_wanted && g_winEnabled && GetTickCount() - g_lastTapTick.load() > 400)
                    {
                        emitTapped(); // заодно страховка закроет родной «Пуск», если он успел открыться
                        forceReinstall();
                        QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
                            WinShell::log(QStringLiteral("Win прошла мимо перехвата — открываю меню сам и ставлю перехват заново"));
                        }, Qt::QueuedConnection);
                    }
                }
                else if (g_rawWinDown && !up)
                {
                    g_rawCombo = true;
                }
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    void startRawInput()
    {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = rawWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"StartMenuRawInput";
        RegisterClassW(&wc);
        HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        if (!hwnd)
            return;
        RAWINPUTDEVICE dev = {};
        dev.usUsagePage = 0x01; // Generic Desktop
        dev.usUsage = 0x06;     // Keyboard
        dev.dwFlags = RIDEV_INPUTSINK; // и когда наше окно не активно
        dev.hwndTarget = hwnd;
        RegisterRawInputDevices(&dev, 1, sizeof(dev));
    }

    void hookThreadMain(HANDLE ready)
    {
        // Перехват ввода не должен ждать, пока система занята чем-то ещё.
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        MSG msg;
        PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // создаём очередь сообщений потока
        installHooks();
        startRawInput();
        // Аварийный выход: Ctrl+Alt+Shift+R. Живёт в потоке перехвата, чтобы сработать, даже если основной поток завис.
        const bool emergency = g_emergencyWanted
                               && RegisterHotKey(nullptr, kEmergencyId, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'R');
        if (g_emergencyWanted && !emergency)
            logAsync(QStringLiteral("аварийный хоткей Ctrl+Alt+Shift+R не зарегистрирован (код %1) — сочетание занято другой программой")
                         .arg(GetLastError()));
        SetEvent(ready);
        while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        {
            switch (msg.message)
            {
            case MsgCheckAlive:     checkAliveImpl(); break;
            case MsgReinstallOnTop: reinstallOnTopImpl(); break;
            case MsgResync:         resyncImpl(); break;
            case MsgResetState:     g_winDown = g_combo = g_winInjected = g_winPassed = false; break;
            case MsgTapGuard:       tapGuardImpl(); break;
            case MsgStartFailed:    startFailedImpl(); break;
            case WM_HOTKEY:
                if (msg.wParam == kEmergencyId)
                {
                    // Сразу снимаем перехват (родной «Пуск» заработает мгновенно) и просим программу закрыться
                    g_wanted = false;
                    g_winEnabled = false;
                    g_startEnabled = false;
                    stopGuard();
                    removeHooks();
                    logAsync(QStringLiteral("аварийный выход Ctrl+Alt+Shift+R — перехват снят, закрываюсь"));
                    QMetaObject::invokeMethod(&KeyHook::instance(), [] { emit KeyHook::instance().emergencyExit(); },
                                              Qt::QueuedConnection);
                }
                break;
            default:
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                break;
            }
        }
        stopGuard();
        if (emergency)
            UnregisterHotKey(nullptr, kEmergencyId);
        removeHooks();
    }

    void post(UINT message)
    {
        if (const DWORD id = g_hookThreadId.load())
            PostThreadMessageW(id, message, 0, 0);
    }
}

namespace
{
    // Сменилось активное окно: другая программа могла поставить свой перехват поверх нашего — через 0,4 с
    // (после серии быстрых смен — один раз) переставляем свой первым. Само переставление безопасно: посреди нажатия
    // Win или клика оно ничего не делает.
    void scheduleReinstall()
    {
        QCoreApplication* app = QCoreApplication::instance();
        if (!app)
            return;
        const unsigned gen = ++g_fgGen;
        QTimer::singleShot(400, app, [gen] {
            if (gen == g_fgGen.load() && g_wanted)
                KeyHook::instance().reinstallOnTop();
        });
    }

    // Страховка: если Windows под нагрузкой всё-таки отдала Win или клик своему «Пуску» (не дождалась нашего
    // перехвата), то в первые 2 с после нашего нажатия её «Пуск»/поиск, ставший активным, сразу закрываем (Esc).
    // Заодно запоминаем, что родной «Пуск» сейчас открыт: Win в этот момент перехватывать не нужно.
    void CALLBACK foregroundChanged(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
    {
        if (idObject != OBJID_WINDOW || !hwnd || !g_wanted)
            return;
        g_nativeStartWnd = 0;
        scheduleReinstall();
        wchar_t cls[64] = {};
        GetClassNameW(hwnd, cls, 64);
        if (wcscmp(cls, L"Windows.UI.Core.CoreWindow") != 0)
            return;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        wchar_t path[MAX_PATH] = {};
        DWORD len = MAX_PATH;
        bool shellStart = false;
        if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
        {
            if (QueryFullProcessImageNameW(p, 0, path, &len))
            {
                const wchar_t* name = wcsrchr(path, L'\\');
                name = name ? name + 1 : path;
                shellStart = _wcsicmp(name, L"StartMenuExperienceHost.exe") == 0 || _wcsicmp(name, L"SearchHost.exe") == 0;
            }
            CloseHandle(p);
        }
        if (!shellStart || GetForegroundWindow() != hwnd)
            return;
        g_nativeStartWnd = reinterpret_cast<intptr_t>(hwnd);
        logAsync(QStringLiteral("диагностика: родной «Пуск»/поиск получил фокус, с последнего нажатия Win %1 мс, Win зажата нами: %2")
                     .arg(GetTickCount() - g_lastTapTick.load()).arg(g_winDown ? 1 : 0));
        if (GetTickCount() - g_lastTapTick.load() > 2000)
            return;
        INPUT in[2] = {};
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wVk = in[1].ki.wVk = VK_ESCAPE;
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
        WinShell::log(QStringLiteral("родной «Пуск» Windows открылся вместе с нашим — закрыт"));
    }
}

bool KeyHook::install()
{
    g_wanted = true;
    if (!g_fgHook)
        g_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, foregroundChanged, 0, 0,
                                   WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (!g_hookThread.joinable())
    {
        HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_hookThread = std::thread([ready] {
            g_hookThreadId = GetCurrentThreadId();
            hookThreadMain(ready);
        });
        WaitForSingleObject(ready, 5000);
        CloseHandle(ready);
    }
    if (!g_locator.joinable())
    {
        g_locateEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_locator = std::thread(locatorThread);
    }
    return g_installed;
}

void KeyHook::uninstall()
{
    g_wanted = false;
    if (g_fgHook)
    {
        UnhookWinEvent(g_fgHook);
        g_fgHook = nullptr;
    }
    if (g_hookThread.joinable())
    {
        post(WM_QUIT);
        g_hookThread.join();
        g_hookThreadId = 0;
    }
    if (g_locator.joinable())
    {
        SetEvent(g_stopEvent);
        g_locator.join();
        CloseHandle(g_locateEvent);
        CloseHandle(g_stopEvent);
        g_locateEvent = g_stopEvent = nullptr;
    }
}

bool KeyHook::installed() const
{
    return g_installed;
}

void KeyHook::setStartButtonEnabled(bool on)
{
    g_startEnabled = on;
}

void KeyHook::setWinKeyEnabled(bool on)
{
    // Нас зовут каждые 2 с. Сброс без перемены забывал, что Win ещё зажата, и вторая цифра подряд не срабатывала
    if (g_winEnabled.exchange(on) != on)
        post(MsgResetState);
}

void KeyHook::enableEmergencyHotkey()
{
    g_emergencyWanted = true;
}

void KeyHook::requestRelocate()
{
    g_lastLocate = 0;
    if (g_locateEvent)
        SetEvent(g_locateEvent);
}

void KeyHook::resyncState()
{
    post(MsgResync);
}

void KeyHook::reinstallOnTop()
{
    post(MsgReinstallOnTop);
}

QString KeyHook::otherStartMenu()
{
    // Программы, которые тоже меняют «Пуск» или панель. Только смотрим, что они запущены, — ничего в них не трогаем.
    static const struct { const wchar_t* exe; const char* name; } known[] = {
        {L"Start11_64.exe", "Start11"}, {L"Start11.exe", "Start11"}, {L"Start10_64.exe", "Start10"},
        {L"StartAllBack.exe", "StartAllBack"}, {L"StartAllBackCfg.exe", "StartAllBack"}, {L"seelen-ui.exe", "Seelen UI"}};
    QString found;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return found;
    PROCESSENTRY32W pe = {sizeof(pe)};
    for (BOOL ok = Process32FirstW(snap, &pe); ok && found.isEmpty(); ok = Process32NextW(snap, &pe))
    {
        for (const auto& k : known)
            if (_wcsicmp(pe.szExeFile, k.exe) == 0)
                found = QString::fromLatin1(k.name);
        // У Open-Shell файл называется так же, как наш: отличаем по папке
        if (found.isEmpty() && pe.th32ProcessID != GetCurrentProcessId() && _wcsicmp(pe.szExeFile, L"StartMenu.exe") == 0)
            if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID))
            {
                wchar_t path[1024] = {};
                DWORD n = 1024;
                if (QueryFullProcessImageNameW(h, 0, path, &n) && wcsstr(path, L"\\Open-Shell\\"))
                    found = QStringLiteral("Open-Shell");
                CloseHandle(h);
            }
    }
    CloseHandle(snap);
    return found;
}

void KeyHook::checkAlive()
{
    post(MsgCheckAlive);
}

void KeyHook::acknowledgeTap()
{
    g_tapAcked = true;
}

void KeyHook::menuStartFailed()
{
    post(MsgStartFailed);
}
#else
bool KeyHook::install() { return false; }
void KeyHook::reinstallOnTop() {}
void KeyHook::resyncState() {}
QString KeyHook::otherStartMenu() { return {}; }
void KeyHook::uninstall() {}
bool KeyHook::installed() const { return false; }
void KeyHook::setStartButtonEnabled(bool) {}
void KeyHook::setWinKeyEnabled(bool) {}
void KeyHook::requestRelocate() {}
void KeyHook::enableEmergencyHotkey() {}
void KeyHook::checkAlive() {}
void KeyHook::acknowledgeTap() {}
void KeyHook::menuStartFailed() {}
#endif

KeyHook& KeyHook::instance()
{
    static KeyHook h;
    return h;
}

void KeyHook::openNativeStartMenu()
{
    openNativeStart(QStringLiteral("выбрано родное меню «Пуск» — открыт Ctrl+Esc"));
}
