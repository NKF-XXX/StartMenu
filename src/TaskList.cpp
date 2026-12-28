#include "TaskList.h"

#include <QRegularExpression>
#include <QStringList>
#include <atomic>
#include <cwchar>
#include <mutex>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlwapi.h>
#include <shobjidl.h>

namespace
{
    const wchar_t* const kProp = L"TaskbandHWND";
    const wchar_t* const kClass = L"StartMenu.TaskList";
    constexpr UINT SendMs = 2000; // программа ждёт ответа 3 с: укладываемся раньше, пока её память и значок ещё живы

    HWND g_wnd = nullptr, g_tray = nullptr; // только поток TrayHost
    std::function<quintptr()> g_native;
    std::function<void()> g_changed;

    std::mutex g_mx; // g_btn, g_serial
    QHash<quintptr, TaskList::Button> g_btn;
    quint64 g_serial = 0;
    std::atomic<int> g_taken{0}, g_sent{0}, g_failed{0};

    // Копия разделяемой памяти, которую программа выделила для нашего процесса; освобождает её она сама
    QByteArray readShared(LPARAM lp)
    {
        QByteArray out;
        const HANDLE h = reinterpret_cast<HANDLE>(lp);
        void* p = SHLockShared(h, GetCurrentProcessId());
        if (!p)
            return out;
        MEMORY_BASIC_INFORMATION mi = {};
        if (VirtualQuery(p, &mi, sizeof(mi)) && mi.State == MEM_COMMIT)
        {
            const SIZE_T n = static_cast<const char*>(mi.BaseAddress) + mi.RegionSize - static_cast<const char*>(p);
            if (n > 0 && n <= 16 * 1024 * 1024)
                out = QByteArray(static_cast<const char*>(p), static_cast<qsizetype>(n));
        }
        SHUnlockShared(p);
        return out;
    }

    template <class F>
    void edit(WPARAM wp, F f)
    {
        const quintptr k = TaskList::key(wp);
        if (!IsWindow(reinterpret_cast<HWND>(k)))
            return;
        bool differs = false;
        {
            std::lock_guard lock(g_mx);
            TaskList::Button b = g_btn.value(k);
            const TaskList::Progress was = TaskList::pick({b});
            const quint64 serial = b.badgeSerial;
            const QString text = b.badgeText;
            f(b);
            differs = !(TaskList::pick({b}) == was) || b.badgeSerial != serial || b.badgeText != text;
            if (b.empty())
                g_btn.remove(k);
            else
                g_btn.insert(k, b);
        }
        if (differs && g_changed)
            g_changed();
    }

    void take(quint32 n, WPARAM wp, LPARAM lp)
    {
        using namespace TaskList;
        switch (n)
        {
        case ProgressValue:
            edit(wp, [lp](Button& b) { setValue(b, static_cast<quint32>(lp)); });
            break;
        case ProgressState:
            edit(wp, [lp](Button& b) { setState(b, static_cast<quint32>(lp)); });
            break;
        case Overlay:
        {
            QImage img;
            if (lp)
                if (HICON own = CopyIcon(reinterpret_cast<HICON>(lp)))
                {
                    img = QImage::fromHICON(own);
                    DestroyIcon(own);
                }
            edit(wp, [&img](Button& b) {
                if (img.isNull() && b.badge.isNull())
                    return;
                b.badge = img;
                b.badgeSerial = ++g_serial;
                if (img.isNull())
                    b.badgeText.clear();
            });
            break;
        }
        case OverlayText:
        {
            const QByteArray raw = lp ? readShared(lp) : QByteArray();
            const auto* s = reinterpret_cast<const wchar_t*>(raw.constData());
            const QString text = QString::fromWCharArray(s, static_cast<int>(wcsnlen(s, qMin<size_t>(raw.size() / sizeof(wchar_t), 200)))).simplified();
            edit(wp, [&text](Button& b) { b.badgeText = b.badge.isNull() ? QString() : text; });
            break;
        }
        default:
            return;
        }
        ++g_taken;
    }

    LRESULT forward(UINT msg, WPARAM wp, LPARAM lp)
    {
        const HWND to = g_native ? reinterpret_cast<HWND>(g_native()) : nullptr;
        if (!to || to == g_wnd)
            return 0;
        const quint32 n = msg - WM_USER;
        const bool shared = TaskList::sharedParam(n) && lp;
        const bool inSend = (InSendMessageEx(nullptr) & (ISMEX_SEND | ISMEX_NOTIFY)) != 0;
        if (!shared && !inSend && n != TaskList::Overlay) // пришло через PostMessage — ответа никто не ждёт
        {
            ++(PostMessageW(to, msg, wp, lp) ? g_sent : g_failed);
            return 0;
        }
        HANDLE copy = nullptr;
        DWORD pid = 0;
        if (shared)
        {
            // Описатель выделен для нашего процесса, Проводник его не откроет: выделяем такой же для него
            const QByteArray data = readShared(lp);
            GetWindowThreadProcessId(to, &pid);
            copy = data.isEmpty() || !pid ? nullptr : SHAllocShared(data.constData(), static_cast<DWORD>(data.size()), pid);
            if (!copy)
            {
                ++g_failed;
                return 0;
            }
        }
        DWORD_PTR res = 0;
        const bool ok = SendMessageTimeoutW(to, msg, wp, copy ? reinterpret_cast<LPARAM>(copy) : lp, SMTO_NORMAL | SMTO_ABORTIFHUNG, SendMs, &res) != 0;
        ++(ok ? g_sent : g_failed);
        if (copy)
            SHFreeShared(copy, pid);
        return ok ? static_cast<LRESULT>(res) : 0;
    }

    LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg >= WM_USER && msg < WM_APP)
        {
            take(msg - WM_USER, wp, lp);
            return forward(msg, wp, lp);
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    // Без ChangeWindowMessageFilterEx: программы от администратора шлют сверху вниз, это не ограничено, а низкому уровню
    // Проводник эти сообщения тоже не разрешает (в Taskbar.dll фильтра нет) — не открываем обход через себя
    HWND create()
    {
        const HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc = {sizeof(wc)};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kClass;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return nullptr;
        return CreateWindowExW(0, kClass, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    }

    void destroy()
    {
        if (g_wnd)
            DestroyWindow(g_wnd);
        g_wnd = nullptr;
        UnregisterClassW(kClass, GetModuleHandleW(nullptr));
        g_native = nullptr;
        g_changed = nullptr;
        std::lock_guard lock(g_mx);
        g_btn.clear();
    }
}

int TaskList::percent(quint32 value)
{
    if (value >= ProgressFull)
        return 100;
    return value <= 1 ? 0 : static_cast<int>((value - 1) * 100.0 / (ProgressFull - 2) + 0.5);
}

void TaskList::setValue(Button& b, quint32 value)
{
    b.value = qMin(value, ProgressFull);
    if (b.prog == Prog::Busy || (b.prog == Prog::None && value > 0)) // «0» после сброса часто шлют, чтобы убрать прогресс
        b.prog = Prog::Normal;
}

void TaskList::setState(Button& b, quint32 flags)
{
    b.prog = flags & TBPF_ERROR         ? Prog::Error
             : flags & TBPF_PAUSED        ? Prog::Paused
             : flags & TBPF_NORMAL        ? Prog::Normal
             : flags & TBPF_INDETERMINATE ? Prog::Busy
                                          : Prog::None;
    if (b.prog == Prog::None)
        b.value = 0;
}

TaskList::Progress TaskList::pick(const QList<Button>& group)
{
    Progress out;
    for (const Button& b : group)
    {
        if (b.prog == Prog::None)
            continue;
        const Progress p{b.prog, b.prog == Prog::Busy ? 0 : percent(b.value)};
        const bool known = p.prog != Prog::Busy, had = out.prog != Prog::None && out.prog != Prog::Busy;
        if (out.prog == Prog::None || (known && (!had || p.pct < out.pct || (p.pct == out.pct && p.prog > out.prog))))
            out = p;
    }
    return out;
}

int TaskList::countOf(const QString& badgeText)
{
    static const QRegularExpression re(QStringLiteral("(\\d{1,3}(?:[\\s.,'’]\\d{3})+(?!\\d)|\\d+)(?:[.,]\\d+)?\\s?([KКMМ](?![\\w]))?"),
                                       QRegularExpression::UseUnicodePropertiesOption);
    auto it = re.globalMatch(badgeText);
    if (!it.hasNext())
        return 0;
    const QRegularExpressionMatch m = it.next();
    if (it.hasNext())
        return 0;
    if (!m.captured(2).isEmpty())
        return 1000;
    QString digits;
    for (const QChar c : m.captured(1))
        if (c.isDigit())
            digits += c;
    return digits.size() > 6 ? 1000000 : digits.toInt();
}

TaskList::Button TaskList::badgeOf(const QList<Button>& group)
{
    Button out;
    for (const Button& b : group)
        if (!b.badge.isNull() && b.badgeSerial > out.badgeSerial)
            out = b;
    return out;
}

bool TaskList::sharedParam(quint32 n)
{
    return n == ThumbAdd || n == ThumbUpdate || n == ThumbImages || n == ThumbTip || n == ThumbClip || n == OverlayText;
}

quintptr TaskList::key(quintptr hwnd) { return static_cast<quintptr>(static_cast<quint32>(hwnd)); }

bool TaskList::attach(quintptr trayWnd, std::function<quintptr()> native, std::function<void()> changed)
{
    if (g_wnd)
        return true;
    g_native = std::move(native);
    g_changed = std::move(changed);
    g_wnd = create();
    if (!g_wnd)
    {
        destroy();
        return false;
    }
    g_tray = reinterpret_cast<HWND>(trayWnd);
    ensure();
    return true;
}

void TaskList::ensure()
{
    if (!g_wnd)
        return;
    if (g_tray && GetPropW(g_tray, kProp) != g_wnd)
        SetPropW(g_tray, kProp, g_wnd);
    qsizetype gone = 0;
    {
        std::lock_guard lock(g_mx);
        gone = g_btn.removeIf([](const auto& it) { return !IsWindow(reinterpret_cast<HWND>(it.key())); });
    }
    if (gone > 0 && g_changed)
        g_changed();
}

void TaskList::detach()
{
    if (g_tray)
        RemovePropW(g_tray, kProp);
    g_tray = nullptr;
    if (g_wnd)
        destroy();
}

QHash<quintptr, TaskList::Button> TaskList::buttons()
{
    std::lock_guard lock(g_mx);
    return g_btn;
}

QString TaskList::stats()
{
    return QStringLiteral("tasklist: принято=%1 переслано=%2 без ответа=%3").arg(g_taken.load()).arg(g_sent.load()).arg(g_failed.load());
}

// ---------- самопроверка ----------

namespace
{
    struct Seen
    {
        UINT msg;
        WPARAM wp;
        LPARAM lp;
        QString text;
        bool hasIcon;
    };
    QList<Seen> g_seen;

    LRESULT CALLBACK fakeBand(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg >= WM_USER && msg < WM_APP)
        {
            Seen s{msg - WM_USER, wp, lp, {}, false};
            if (TaskList::sharedParam(s.msg) && lp)
            {
                const QByteArray raw = readShared(lp);
                s.text = QString::fromWCharArray(reinterpret_cast<const wchar_t*>(raw.constData()));
            }
            if (s.msg == TaskList::Overlay && lp)
            {
                ICONINFO ii = {};
                s.hasIcon = GetIconInfo(reinterpret_cast<HICON>(lp), &ii) != FALSE;
                DeleteObject(ii.hbmColor);
                DeleteObject(ii.hbmMask);
            }
            g_seen.append(s);
            return 77;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    void pump()
    {
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);)
            DispatchMessageW(&m);
    }
}

QStringList TaskList::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QString::fromUtf8(what);
    };
    if (g_wnd)
        return {QStringLiteral("получатель уже занят")};
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = fakeBand;
    wc.hInstance = inst;
    wc.lpszClassName = L"StartMenu.TaskList.FakeBand";
    RegisterClassExW(&wc);
    const HWND band = CreateWindowExW(0, wc.lpszClassName, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    const HWND tray = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr); // вместо Shell_TrayWnd
    const HWND app = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    int changed = 0;
    HWND native = band;
    check(attach(reinterpret_cast<quintptr>(tray), [&native] { return reinterpret_cast<quintptr>(native); }, [&changed] { ++changed; }), "окно-получатель создано");
    const HWND to = static_cast<HWND>(GetPropW(tray, kProp));
    check(to && to == g_wnd, "свойство TaskbandHWND указывает на получателя");
    const WPARAM wp = reinterpret_cast<WPARAM>(app);
    const auto at = [app] { return buttons().value(key(reinterpret_cast<quintptr>(app))); };

    PostMessageW(to, WM_USER + ProgressState, wp, TBPF_NORMAL);
    PostMessageW(to, WM_USER + ProgressValue, wp, 1 + 64ll * 0xFFFC / 100);
    pump();
    check(at().prog == Prog::Normal && percent(at().value) == 64 && changed == 2, "прогресс 64 % принят");
    check(g_seen.size() == 2 && g_seen[0].msg == ProgressState && g_seen[1].msg == ProgressValue && g_seen[1].lp == 1 + 64ll * 0xFFFC / 100, "прогресс переслан по порядку и без изменений");
    PostMessageW(to, WM_USER + ProgressValue, wp, 2 + 64ll * 0xFFFC / 100);
    pump();
    check(changed == 2, "тот же процент — без лишней перерисовки");

    // Бейдж и описание — как их шлёт explorerframe: значок живёт до ответа, строка выделена для процесса-получателя
    HBITMAP color = CreateBitmap(16, 16, 1, 32, QByteArray(16 * 16 * 4, '\xFF').constData()), mask = CreateBitmap(16, 16, 1, 1, nullptr);
    ICONINFO ii = {TRUE, 0, 0, mask, color};
    HICON icon = CreateIconIndirect(&ii);
    DWORD_PTR res = 0;
    SendMessageTimeoutW(to, WM_USER + Overlay, wp, reinterpret_cast<LPARAM>(icon), SMTO_ABORTIFHUNG, 3000, &res);
    DestroyIcon(icon);
    const wchar_t text[] = L"3 новых сообщения";
    HANDLE sh = SHAllocShared(text, sizeof(text), GetCurrentProcessId());
    SendMessageTimeoutW(to, WM_USER + OverlayText, wp, reinterpret_cast<LPARAM>(sh), SMTO_ABORTIFHUNG, 3000, &res);
    SHFreeShared(sh, GetCurrentProcessId());
    check(at().badge.width() == 16 && at().badgeText == QString::fromWCharArray(text), "бейдж и описание приняты, картинка пережила удаление HICON");
    check(g_seen.last().msg == OverlayText && g_seen.last().text == QString::fromWCharArray(text) && g_seen[g_seen.size() - 2].hasIcon && res == 77,
          "бейдж и описание пересланы живыми, ответ Проводника вернулся программе");
    SendMessageTimeoutW(to, WM_USER + Overlay, wp, 0, SMTO_ABORTIFHUNG, 3000, &res);
    check(at().badge.isNull() && at().badgeText.isEmpty() && at().prog == Prog::Normal, "бейдж снят, прогресс остался");

    // Чужие сообщения: число — как есть, разделяемая память — новой копией, неизвестное — тоже доходит
    g_seen.clear();
    PostMessageW(to, WM_USER + 67, wp, 123);
    SendMessageTimeoutW(to, WM_USER + 60, 1, reinterpret_cast<LPARAM>(app), SMTO_ABORTIFHUNG, 3000, &res);
    sh = SHAllocShared(text, sizeof(text), GetCurrentProcessId());
    SendMessageTimeoutW(to, WM_USER + ThumbTip, wp, reinterpret_cast<LPARAM>(sh), SMTO_ABORTIFHUNG, 3000, &res);
    void* still = SHLockShared(sh, GetCurrentProcessId());
    check(still != nullptr, "память программы не освобождена");
    if (still)
        SHUnlockShared(still);
    SHFreeShared(sh, GetCurrentProcessId());
    pump();
    bool tab = false, full = false, tip = false;
    for (const Seen& s : std::as_const(g_seen))
    {
        tab = tab || (s.msg == 67 && s.wp == wp && s.lp == 123);
        full = full || (s.msg == 60 && s.wp == 1 && s.lp == reinterpret_cast<LPARAM>(app));
        tip = tip || (s.msg == ThumbTip && s.text == QString::fromWCharArray(text));
    }
    check(tab && full && tip && g_seen.size() == 3, "вкладки, полный экран и подсказка миниатюры дошли до Проводника");

    native = nullptr; // Проводника нет: программа получает ноль сразу
    check(SendMessageTimeoutW(to, WM_USER + ThumbTip, wp, 0, SMTO_ABORTIFHUNG, 3000, &res) && res == 0, "без Проводника — ответ 0, без ожидания");
    RemovePropW(tray, kProp);
    DestroyWindow(app);
    ensure();
    check(buttons().isEmpty() && GetPropW(tray, kProp) == to, "окно закрыто — состояние забыто; снятое свойство возвращено");
    detach();
    check(!IsWindow(to) && !GetPropW(tray, kProp), "после выхода нет ни окна, ни свойства");
    DestroyWindow(tray);
    DestroyWindow(band);
    UnregisterClassW(wc.lpszClassName, inst);
    DeleteObject(color);
    DeleteObject(mask);
    g_seen.clear();
    return bad;
}
