#include "NativeTaskbar.h"
#include "Shell.h"
#include "TrayHost.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <QImage>

#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <ole2.h>
#include <UIAutomation.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#include <utility>

namespace
{
    QString markerPath()
    {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/StartMenu");
        QDir().mkpath(dir);
        return dir + QStringLiteral("/taskbar-native.json");
    }

    // Родная панель Explorer; наше окно-приёмник трея (TrayHost) того же класса пропускаем
    HWND nativeWnd() { return reinterpret_cast<HWND>(TrayHost::explorerTrayWnd()); }

    // Все панели Explorer: основная и по одной на каждый дополнительный монитор
    QList<HWND> allNativeWnds()
    {
        QList<HWND> out;
        if (HWND h = nativeWnd())
            out.append(h);
        HWND s = nullptr;
        while ((s = FindWindowExW(nullptr, s, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr)
            out.append(s);
        return out;
    }

    QList<quintptr> g_ourMonitors; // мониторы с нашей панелью (HMONITOR); пусто — только основной

    quintptr monitorOf(HWND h) { return reinterpret_cast<quintptr>(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST)); }

    QList<quintptr> ourMonitors()
    {
        if (!g_ourMonitors.isEmpty())
            return g_ourMonitors;
        return {reinterpret_cast<quintptr>(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY))};
    }

    // Родные панели, которые мы заменяем: основная и вторичные на мониторах с нашей панелью. Остальные не трогаем: без нашей панели на экране
    // там не осталось бы никакой.
    QList<HWND> wndsToHide()
    {
        if (!nativeWnd())
            return {};
        const QList<HWND> all = allNativeWnds();
        QList<quintptr> mons;
        for (HWND h : all)
            mons.append(monitorOf(h));
        QList<HWND> out;
        for (const int i : NativeTaskbar::panelsToHide(mons, ourMonitors()))
            out.append(all[i]);
        return out;
    }

    int readMarker()
    {
        QFile f(markerPath());
        if (!f.open(QIODevice::ReadOnly))
            return -1;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        return o.contains(QStringLiteral("state")) ? o[QStringLiteral("state")].toInt(-1) : -1;
    }
}

namespace NativeTaskbar
{
    bool markerExists() { return QFile::exists(markerPath()); }

    QList<int> panelsToHide(const QList<quintptr>& nativeMonitors, const QList<quintptr>& ourMonitors)
    {
        QList<int> out;
        for (int i = 0; i < nativeMonitors.size(); ++i)
            if (i == 0 || ourMonitors.contains(nativeMonitors[i])) // [0] — основная Shell_TrayWnd, её заменяет наша панель всегда
                out.append(i);
        return out;
    }

    void setOurMonitors(const QList<quintptr>& monitors)
    {
        const QList<quintptr> was = std::exchange(g_ourMonitors, monitors);
        if (was == monitors || !markerExists())
            return;
        // С монитора нашу панель убрали (выключили, она упала) — родная возвращается сразу
        const QList<HWND> hide = wndsToHide();
        for (HWND h : allNativeWnds())
            if (h != nativeWnd() && was.contains(monitorOf(h)) && !hide.contains(h) && !IsWindowVisible(h))
                ShowWindow(h, SW_SHOWNA);
    }

    bool hide()
    {
        APPBARDATA abd = {sizeof(abd)};
        abd.hWnd = nativeWnd();
        if (!abd.hWnd)
            return false;
        const UINT state = UINT(SHAppBarMessage(ABM_GETSTATE, &abd));
        if (!markerExists()) // метку не затираем: после падения в ней настоящее прежнее состояние
        {
            QSaveFile f(markerPath());
            if (f.open(QIODevice::WriteOnly))
            {
                f.write(QJsonDocument(QJsonObject{{"state", int(state)}}).toJson());
                f.commit();
            }
        }
        abd.lParam = LPARAM(state | ABS_AUTOHIDE);
        SHAppBarMessage(ABM_SETSTATE, &abd);
        // Автоскрытие одно «выезжает» при наведении курсора на нижний край — прячем окна панели совсем.
        // Вторичные панели других мониторов, где нашей панели нет, остаются как есть (автоскрытие у них общее с основной — это настройка Windows).
        for (HWND h : wndsToHide())
            ShowWindow(h, SW_HIDE);
        return true;
    }

    void restore()
    {
        if (!markerExists())
            return;
        const int prev = readMarker();
        APPBARDATA abd = {sizeof(abd)};
        abd.hWnd = nativeWnd();
        if (abd.hWnd && prev >= 0)
        {
            abd.lParam = LPARAM(prev);
            SHAppBarMessage(ABM_SETSTATE, &abd);
        }
        for (HWND h : allNativeWnds())
            ShowWindow(h, SW_SHOWNA); // вернуть показ, который сняли в hide()
        if (abd.hWnd || prev < 0) // панели нет (Explorer перезапускается) — метку оставляем до следующего раза
            QFile::remove(markerPath());
    }

    namespace
    {
        HWINEVENTHOOK g_showHook = nullptr, g_cloakHook = nullptr, g_moveHook = nullptr;
        DWORD g_explorerPid = 0;

        void CALLBACK onShow(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
        {
            if (idObject != OBJID_WINDOW || !hwnd)
                return;
            wchar_t cls[32] = {};
            GetClassNameW(hwnd, cls, 32);
            const bool primary = wcscmp(cls, L"Shell_TrayWnd") == 0;
            const bool secondary = wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
            if ((primary || (secondary && ourMonitors().contains(monitorOf(hwnd)))) && IsWindowVisible(hwnd))
                ShowWindow(hwnd, SW_HIDE); // Explorer показал родную панель — прячем в тот же момент
        }
    }

    void watch(bool on)
    {
        if (on && !g_showHook)
        {
            g_showHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, onShow, 0, 0,
                                         WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
            g_cloakHook = SetWinEventHook(0x8018, 0x8018, nullptr, onShow, 0, 0, // UNCLOAKED
                                          WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
            // Выезд скрытой панели (автоскрытие) — это движение окна: прячем с первого же кадра, только события Проводника
            if (HWND tray = nativeWnd())
            {
                GetWindowThreadProcessId(tray, &g_explorerPid);
                g_moveHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, onShow, g_explorerPid, 0,
                                             WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
            }
        }
        else if (!on && g_showHook)
        {
            UnhookWinEvent(g_showHook);
            g_showHook = nullptr;
            if (g_cloakHook)
                UnhookWinEvent(g_cloakHook);
            g_cloakHook = nullptr;
            if (g_moveHook)
                UnhookWinEvent(g_moveHook);
            g_moveHook = nullptr;
        }
    }

    void keepHidden()
    {
        // Explorer иногда сам показывает панель заново (смена экрана, перезапуск) — прячем снова
        for (HWND h : wndsToHide())
            if (IsWindowVisible(h))
                ShowWindow(h, SW_HIDE);
        static int tick = 0;
        if (++tick % 8) // зовут 4 раза в секунду, а остальное спрашивает Проводник — раз в 2 с
            return;
        const HWND tray = nativeWnd();
        if (!tray || IsHungAppWindow(tray))
            return;
        // Новый Проводник забывает автоскрытие и держит место под свою, невидимую панель — наше место от этого съезжает
        APPBARDATA abd = {sizeof(abd)};
        abd.hWnd = tray;
        const UINT state = UINT(SHAppBarMessage(ABM_GETSTATE, &abd));
        if (!(state & ABS_AUTOHIDE)) // и без метки: её мог снять другой наш процесс, вернув родную панель
        {
            WinShell::log(QStringLiteral("родная панель: автоскрытие пропало, включаю снова"));
            hide();
        }
        DWORD pid = 0;
        GetWindowThreadProcessId(tray, &pid);
        if (g_showHook && pid && pid != g_explorerPid) // перехват движения привязан к прежнему процессу
        {
            watch(false);
            watch(true);
        }
    }

    void reveal()
    {
        if (HWND h = nativeWnd())
        {
            ShowWindow(h, SW_SHOWNA);
            // Активация панели с автоскрытием выдвигает её (как Win+T); «^» там работает как обычно
            SetForegroundWindow(h);
        }
    }
}

// ---------- диагностика: живой родной трей ----------

namespace
{
    void say(const QString& s)
    {
        fprintf(stdout, "%s\n", s.toUtf8().constData());
        fflush(stdout);
    }

    QString clsOf(HWND h)
    {
        wchar_t c[128] = {};
        GetClassNameW(h, c, 128);
        return QString::fromWCharArray(c);
    }

    QString rectStr(const RECT& r)
    {
        return QStringLiteral("(%1,%2,%3,%4)").arg(r.left).arg(r.top).arg(r.right).arg(r.bottom);
    }

    bool sameRect(const RECT& a, const RECT& b) { return EqualRect(&a, &b) != FALSE; }

    struct WinSnap
    {
        HWND h = nullptr;
        RECT rc = {};
        bool vis = false;
        LONG_PTR ex = 0;
        int rgnKind = ERROR; // ERROR — региона нет
        RECT rgnBox = {};
    };

    struct Snap
    {
        QList<WinSnap> wins; // [0] — Shell_TrayWnd, дальше прямые дочерние
        UINT abState = 0;
        RECT work = {};
    };

    WinSnap snapOne(HWND h)
    {
        WinSnap w;
        w.h = h;
        GetWindowRect(h, &w.rc);
        w.vis = IsWindowVisible(h) != FALSE;
        w.ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        HRGN r = CreateRectRgn(0, 0, 0, 0);
        w.rgnKind = GetWindowRgn(h, r);
        if (w.rgnKind != ERROR)
            GetRgnBox(r, &w.rgnBox);
        DeleteObject(r);
        return w;
    }

    Snap takeSnap()
    {
        Snap s;
        HWND tray = nativeWnd();
        if (!tray)
            return s;
        s.wins.append(snapOne(tray));
        for (HWND c = GetWindow(tray, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
            s.wins.append(snapOne(c));
        APPBARDATA abd = {sizeof(abd)};
        abd.hWnd = tray;
        s.abState = UINT(SHAppBarMessage(ABM_GETSTATE, &abd));
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &s.work, 0);
        return s;
    }

    QString winStr(const WinSnap& w)
    {
        return QStringLiteral("%1 [%2] rect=%3 vis=%4 ex=0x%5 rgn=%6")
            .arg(quintptr(w.h), 0, 16).arg(clsOf(w.h), rectStr(w.rc)).arg(int(w.vis)).arg(qulonglong(w.ex), 0, 16)
            .arg(w.rgnKind == ERROR ? QStringLiteral("нет") : rectStr(w.rgnBox));
    }

    void printSnap(const QString& label, const Snap& s)
    {
        say(QStringLiteral("== %1: abState=%2 work=%3").arg(label).arg(s.abState).arg(rectStr(s.work)));
        for (const WinSnap& w : s.wins)
            say(QStringLiteral("   ") + winStr(w));
    }

    // Сравнение «до/после»: для Shell_TrayWnd — всё; у дочерних Explorer сам двигает кнопки, сверяем вид/стиль/регион
    int diffSnap(const Snap& a, const Snap& b)
    {
        int n = 0;
        if (a.abState != b.abState || !sameRect(a.work, b.work))
        {
            ++n;
            say(QStringLiteral("DIFF abState/work: %1 %2 -> %3 %4").arg(a.abState).arg(rectStr(a.work)).arg(b.abState).arg(rectStr(b.work)));
        }
        for (const WinSnap& x : a.wins)
        {
            const auto it = std::find_if(b.wins.cbegin(), b.wins.cend(), [&x](const WinSnap& y) { return y.h == x.h; });
            if (it == b.wins.cend())
            {
                ++n;
                say(QStringLiteral("DIFF пропало окно ") + winStr(x));
                continue;
            }
            const bool top = x.h == a.wins.first().h;
            const bool rgnSame = x.rgnKind == it->rgnKind && (x.rgnKind == ERROR || sameRect(x.rgnBox, it->rgnBox));
            if (x.vis != it->vis || x.ex != it->ex || !rgnSame || (top && !sameRect(x.rc, it->rc)))
            {
                ++n;
                say(QStringLiteral("DIFF ") + winStr(x) + QStringLiteral("  ->  ") + winStr(*it));
            }
        }
        return n;
    }

    void pump(int ms)
    {
        const ULONGLONG end = GetTickCount64() + ULONGLONG(ms);
        while (GetTickCount64() < end)
        {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            Sleep(15);
        }
    }

    QImage grabScreen(const RECT& r)
    {
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0)
            return {};
        HDC scr = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(scr);
        HBITMAP bmp = CreateCompatibleBitmap(scr, w, h);
        HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(mem, 0, 0, w, h, scr, r.left, r.top, SRCCOPY | CAPTUREBLT);
        SelectObject(mem, old);
        QImage img = QImage::fromHBITMAP(bmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, scr);
        return img;
    }

    // Сколько пикселей не «пустые»: ярче чёрного фона окна-приёмника
    int litPixels(const QImage& img)
    {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if (qGray(img.pixel(x, y)) > 24)
                    ++n;
        return n;
    }

    void saveShot(const QImage& img, const QString& dir, const QString& name)
    {
        QDir().mkpath(dir);
        const QString p = dir + QLatin1Char('/') + name;
        say(QStringLiteral("   снимок %1: %2").arg(p, img.isNull() ? QStringLiteral("пусто") : (img.save(p) ? QStringLiteral("ok") : QStringLiteral("ошибка"))));
    }

    // Элементы UI Automation панели: классы SystemTray.* — это значки трея, часы, «^» в XAML-панели Win11
    QList<QPair<QString, RECT>> uiaElements(HWND tray, int* total)
    {
        QList<QPair<QString, RECT>> out;
        *total = -1;
        IUIAutomation* uia = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))) || !uia)
            return out;
        IUIAutomationElement* root = nullptr;
        IUIAutomationCondition* all = nullptr;
        IUIAutomationElementArray* arr = nullptr;
        if (SUCCEEDED(uia->ElementFromHandle(tray, &root)) && root && SUCCEEDED(uia->CreateTrueCondition(&all))
            && SUCCEEDED(root->FindAll(TreeScope_Descendants, all, &arr)) && arr)
        {
            int n = 0;
            arr->get_Length(&n);
            *total = n;
            for (int i = 0; i < n; ++i)
            {
                IUIAutomationElement* e = nullptr;
                if (FAILED(arr->GetElement(i, &e)) || !e)
                    continue;
                BSTR c = nullptr, id = nullptr, nm = nullptr;
                RECT r = {};
                e->get_CurrentClassName(&c);
                e->get_CurrentAutomationId(&id);
                e->get_CurrentName(&nm);
                e->get_CurrentBoundingRectangle(&r);
                const QString cs = c ? QString::fromWCharArray(c) : QString();
                out.append({QStringLiteral("%1 | id=%2 | %3").arg(cs, id ? QString::fromWCharArray(id) : QString(), nm ? QString::fromWCharArray(nm).left(40) : QString()), r});
                SysFreeString(c);
                SysFreeString(id);
                SysFreeString(nm);
                e->Release();
            }
        }
        if (arr)
            arr->Release();
        if (all)
            all->Release();
        if (root)
            root->Release();
        uia->Release();
        return out;
    }

    // Область трея: объединение элементов SystemTray.*; нет их — прямоугольник старого TrayNotifyWnd
    RECT trayArea(HWND tray, bool verbose)
    {
        int total = 0;
        const auto els = uiaElements(tray, &total);
        say(QStringLiteral("   UIA: элементов в панели %1").arg(total));
        RECT u = {};
        for (const auto& e : els)
        {
            const bool sys = e.first.startsWith(QLatin1String("SystemTray"));
            if (verbose && (sys || e.first.contains(QLatin1String("Notif"))))
                say(QStringLiteral("     ") + e.first + QStringLiteral(" ") + rectStr(e.second));
            if (sys && e.second.right > e.second.left)
                UnionRect(&u, &u, &e.second);
        }
        if (IsRectEmpty(&u))
            if (HWND n = FindWindowExW(tray, nullptr, L"TrayNotifyWnd", nullptr))
            {
                GetWindowRect(n, &u);
                say(QStringLiteral("   область трея по TrayNotifyWnd: ") + rectStr(u));
                return u;
            }
        say(QStringLiteral("   область трея по UIA SystemTray.*: ") + rectStr(u));
        return u;
    }

    LRESULT CALLBACK hostProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

    // DWM-миниатюра области src (экранные координаты) в своё окно по центру экрана; возвращает снимок окна
    QImage thumbnailTest(HWND src, const RECT& area)
    {
        static bool reg = false;
        if (!reg)
        {
            WNDCLASSW wc = {};
            wc.lpfnWndProc = hostProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH));
            wc.lpszClassName = L"StartMenuProbeHost";
            RegisterClassW(&wc);
            reg = true;
        }
        RECT wr = {};
        GetWindowRect(src, &wr);
        const int w = area.right - area.left, h = area.bottom - area.top;
        if (w <= 0 || h <= 0)
            return {};
        const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2, y = GetSystemMetrics(SM_CYSCREEN) / 2;
        HWND host = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"StartMenuProbeHost", L"", WS_POPUP, x, y, w, h,
                                    nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        ShowWindow(host, SW_SHOWNA);
        HTHUMBNAIL th = nullptr;
        const HRESULT hr = DwmRegisterThumbnail(host, src, &th);
        SIZE srcSize = {};
        if (SUCCEEDED(hr))
        {
            DwmQueryThumbnailSourceSize(th, &srcSize);
            DWM_THUMBNAIL_PROPERTIES p = {};
            p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
            p.rcDestination = {0, 0, w, h};
            p.rcSource = {area.left - wr.left, area.top - wr.top, area.right - wr.left, area.bottom - wr.top}; // в координатах окна-источника
            p.fVisible = TRUE;
            p.opacity = 255;
            DwmUpdateThumbnailProperties(th, &p);
        }
        pump(700);
        const QImage img = grabScreen(RECT{x, y, x + w, y + h});
        say(QStringLiteral("   DWM-миниатюра: hr=0x%1 размер источника %2x%3, светлых пикселей %4 из %5")
                .arg(quint32(hr), 0, 16).arg(srcSize.cx).arg(srcSize.cy).arg(litPixels(img)).arg(w * h));
        if (th)
            DwmUnregisterThumbnail(th);
        DestroyWindow(host);
        return img;
    }

    QImage printWindowTest(HWND src, const RECT& area)
    {
        RECT wr = {};
        GetWindowRect(src, &wr);
        const int w = wr.right - wr.left, h = wr.bottom - wr.top;
        HDC scr = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(scr);
        HBITMAP bmp = CreateCompatibleBitmap(scr, w, h);
        HGDIOBJ old = SelectObject(mem, bmp);
        const BOOL ok = PrintWindow(src, mem, 2 /*PW_RENDERFULLCONTENT*/);
        SelectObject(mem, old);
        QImage img = QImage::fromHBITMAP(bmp).copy(area.left - wr.left, area.top - wr.top, area.right - area.left, area.bottom - area.top);
        DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, scr);
        say(QStringLiteral("   PrintWindow: ok=%1, светлых пикселей %2").arg(ok).arg(litPixels(img)));
        return img;
    }

    // ---- возврат для --native-demo: из основного пути и из сторожевого потока ----
    Snap g_before;
    HRGN g_origRgn = nullptr; // копия исходного региона (nullptr — не было)
    std::atomic<bool> g_restored{false};

    void restoreAll()
    {
        if (g_restored.exchange(true) || g_before.wins.isEmpty())
            return;
        const WinSnap& t = g_before.wins.first();
        if (!IsWindow(t.h))
            return;
        HRGN r = nullptr;
        if (g_origRgn)
        {
            r = CreateRectRgn(0, 0, 0, 0);
            CombineRgn(r, g_origRgn, nullptr, RGN_COPY);
        }
        SetWindowRgn(t.h, r, TRUE); // регион теперь принадлежит системе
        APPBARDATA abd = {sizeof(abd)};
        abd.hWnd = t.h;
        if (UINT(SHAppBarMessage(ABM_GETSTATE, &abd)) != g_before.abState)
        {
            abd.lParam = LPARAM(g_before.abState);
            SHAppBarMessage(ABM_SETSTATE, &abd);
        }
        RECT now = {};
        GetWindowRect(t.h, &now);
        if (!sameRect(now, t.rc))
            SetWindowPos(t.h, nullptr, t.rc.left, t.rc.top, t.rc.right - t.rc.left, t.rc.bottom - t.rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
        if ((IsWindowVisible(t.h) != FALSE) != t.vis)
            ShowWindow(t.h, t.vis ? SW_SHOWNA : SW_HIDE);
    }

    QString regionNow(HWND h)
    {
        HRGN r = CreateRectRgn(0, 0, 0, 0);
        const int k = GetWindowRgn(h, r);
        RECT b = {};
        if (k != ERROR)
            GetRgnBox(r, &b);
        DeleteObject(r);
        return k == ERROR ? QStringLiteral("нет") : rectStr(b);
    }

    QString hitAt(POINT p)
    {
        HWND h = WindowFromPoint(p);
        return QStringLiteral("(%1,%2) -> [%3] корень [%4]").arg(p.x).arg(p.y).arg(clsOf(h), clsOf(GetAncestor(h, GA_ROOT)));
    }
}

namespace NativeTaskbar
{
    int probe(bool live, const QString& shotsDir)
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        HWND tray = nativeWnd();
        if (!tray)
        {
            say(QStringLiteral("Shell_TrayWnd не найден"));
            return 2;
        }
        HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\StartMenu.App.Taskbar");
        const bool ownerBar = m != nullptr;
        if (m)
            CloseHandle(m);
        say(QStringLiteral("Панель StartMenu (--taskbar) запущена: %1, метка скрытия: %2").arg(int(ownerBar)).arg(int(markerExists())));
        const Snap before = takeSnap();
        printSnap(QStringLiteral("до"), before);
        MONITORINFO mi = {sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY), &mi);
        const RECT strip = {mi.rcMonitor.left, mi.rcMonitor.bottom - 120, mi.rcMonitor.right, mi.rcMonitor.bottom};

        if (!live)
        {
            // Только чтение: родную панель не трогаем вовсе
            const RECT area = trayArea(tray, true);
            saveShot(thumbnailTest(tray, area), shotsDir, QStringLiteral("native-thumb-hidden.png"));
            saveShot(printWindowTest(tray, area), shotsDir, QStringLiteral("native-print-hidden.png"));
            const Snap after = takeSnap();
            const int d = diffSnap(before, after);
            say(QStringLiteral("Итог: изменений %1").arg(d));
            CoUninitialize();
            return d == 0 ? 0 : 1;
        }

        if (ownerBar)
        {
            // Процесс панели прячет родную панель на каждое её появление — живая проба с ним невозможна
            say(QStringLiteral("ОТКАЗ: живая проба требует выйти из панели StartMenu (она прячет родную панель каждые 250 мс и по событиям)"));
            CoUninitialize();
            return 3;
        }

        g_before = before;
        {
            HRGN r = CreateRectRgn(0, 0, 0, 0);
            if (GetWindowRgn(tray, r) != ERROR)
                g_origRgn = r;
            else
                DeleteObject(r);
        }
        // Сторож: что бы ни случилось, через 14 с всё возвращается и процесс завершается
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::thread guard([done] {
            if (WaitForSingleObject(done, 14000) == WAIT_TIMEOUT)
            {
                restoreAll();
                say(QStringLiteral("СТОРОЖ: время вышло, всё возвращено"));
                ExitProcess(4);
            }
        });

        APPBARDATA abd = {sizeof(abd)};
        abd.hWnd = tray;
        if (before.abState & ABS_AUTOHIDE)
        {
            abd.lParam = LPARAM(before.abState & ~UINT(ABS_AUTOHIDE));
            SHAppBarMessage(ABM_SETSTATE, &abd);
        }
        if (!IsWindowVisible(tray))
            ShowWindow(tray, SW_SHOWNA);
        pump(900);
        saveShot(grabScreen(strip), shotsDir, QStringLiteral("native-demo-0-full.png"));
        RECT wr = {};
        GetWindowRect(tray, &wr);
        say(QStringLiteral("1) панель показана: rect=%1 vis=%2").arg(rectStr(wr)).arg(int(IsWindowVisible(tray) != FALSE)));
        const RECT area = trayArea(tray, true);
        saveShot(thumbnailTest(tray, area), shotsDir, QStringLiteral("native-demo-thumb-visible.png"));

        // 2) регион: видна только область трея
        const RECT rel = {area.left - wr.left, area.top - wr.top, area.right - wr.left, area.bottom - wr.top};
        const int setOk = SetWindowRgn(tray, CreateRectRgnIndirect(&rel), TRUE);
        pump(500);
        saveShot(grabScreen(strip), shotsDir, QStringLiteral("native-demo-1-region.png"));
        say(QStringLiteral("2) SetWindowRgn=%1, регион сейчас %2").arg(setOk).arg(regionNow(tray)));
        say(QStringLiteral("   попадание в трей:    ") + hitAt(POINT{(area.left + area.right) / 2, (area.top + area.bottom) / 2}));
        say(QStringLiteral("   попадание вне трея: ") + hitAt(POINT{(wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2}));
        const QString want = regionNow(tray);
        int lost = 0;
        for (int i = 0; i < 30; ++i)
        {
            pump(100);
            if (regionNow(tray) != want)
                ++lost;
        }
        say(QStringLiteral("   3 с без вмешательства: регион сбивался %1 раз из 30, сейчас %2").arg(lost).arg(regionNow(tray)));

        // 3) что делает Explorer при перестройке
        DWORD_PTR res = 0;
        SendMessageTimeoutW(tray, WM_SETTINGCHANGE, 0, LPARAM(L"TraySettings"), SMTO_ABORTIFHUNG, 1000, &res);
        pump(700);
        say(QStringLiteral("3) после WM_SETTINGCHANGE: регион %1").arg(regionNow(tray)));
        ShowWindow(tray, SW_HIDE);
        pump(300);
        ShowWindow(tray, SW_SHOWNA);
        pump(500);
        say(QStringLiteral("   после скрыть/показать: регион %1").arg(regionNow(tray)));

        // 4) сдвиг окна панели
        SetWindowPos(tray, nullptr, wr.left - 400, wr.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        RECT moved0 = {};
        GetWindowRect(tray, &moved0);
        pump(1200);
        RECT moved = {};
        GetWindowRect(tray, &moved);
        saveShot(grabScreen(strip), shotsDir, QStringLiteral("native-demo-2-moved.png"));
        say(QStringLiteral("4) SetWindowPos x-400: сразу %1, через 1.2 с %2, регион %3").arg(rectStr(moved0), rectStr(moved), regionNow(tray)));

        restoreAll();
        SetEvent(done);
        guard.join();
        CloseHandle(done);
        pump(900);
        saveShot(grabScreen(strip), shotsDir, QStringLiteral("native-demo-3-restored.png"));
        const Snap after = takeSnap();
        printSnap(QStringLiteral("после"), after);
        const int d = diffSnap(before, after);
        say(QStringLiteral("Итог: расхождений с исходным %1").arg(d));
        if (g_origRgn)
            DeleteObject(g_origRgn);
        CoUninitialize();
        return d == 0 ? 0 : 1;
    }
}
