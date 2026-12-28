#include "TrayHost.h"
#include "Shell.h"
#include "TaskList.h"
#include "TrayActions.h"

#include <QBuffer>
#include <QHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <atomic>
#include <cwchar>
#include <mutex>
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

namespace
{
    // Формат WM_COPYDATA от shell32 (одинаков для 32- и 64-битных процессов: описатели — 32 бита). Сверено с ManagedShell.
    struct Nid32
    {
        DWORD cbSize;
        DWORD hWnd;
        UINT uID;
        UINT uFlags;
        UINT uCallbackMessage;
        DWORD hIcon;
        WCHAR szTip[128];
        DWORD dwState;
        DWORD dwStateMask;
        WCHAR szInfo[256];
        UINT uVersion; // объединение с uTimeout
        WCHAR szInfoTitle[64];
        DWORD dwInfoFlags;
        GUID guidItem;
        DWORD hBalloonIcon;
    };
    struct TrayData // dwData = 1: Shell_NotifyIcon
    {
        DWORD signature;
        DWORD message;
        Nid32 nid;
    };
    struct IconId // dwData = 3: Shell_NotifyIconGetRect
    {
        DWORD magic;
        DWORD message; // 1 — левый верхний угол, 2 — размер
        DWORD cbSize;
        DWORD padding;
        DWORD hWnd;
        UINT uID;
        GUID guidItem;
    };
    static_assert(sizeof(Nid32) == 956 && sizeof(TrayData) == 964 && sizeof(IconId) == 40, "формат shell32");

    const wchar_t* const kProp = L"StartMenu.TrayHost"; // метка нашего окна: по ней explorerTrayWnd() его пропускает

    enum Counter
    {
        CopyData,
        NimAdd,
        NimModify,
        NimDelete,
        NimSetVersion,
        NimOther,
        AppBar,
        GetRect,
        Forwarded,
        ForwardFail,
        Raised,
        Rebroadcast,
        CounterCount
    };
    std::atomic<int> g_cnt[CounterCount];

    std::mutex g_mx; // g_icons, g_rects, g_hostRect, g_serial
    QList<TrayHostIcon> g_icons;
    struct Left // программа убрала значок сама (выходит): пока её процесс жив, запасной значок не нужен
    {
        QString exe;
        quint32 pid = 0;
        qint64 born = 0;
        qint64 deadAt = 0; // когда заметили, что процесса больше нет; 0 — ещё жив
    };
    QList<Left> g_left; // под g_mx
    struct IconRect
    {
        quintptr hwnd;
        quint32 uid;
        QRect r;
    };
    QList<IconRect> g_rects;
    QRect g_hostRect;
    quint64 g_serial = 0;

    std::thread* g_thread = nullptr; // указатель: при выходе мимо stop() деструктор joinable-потока не уронит процесс
    std::atomic<HWND> g_wnd{nullptr};
    HWND g_notifyWnd = nullptr;        // только поток трея
    HWND g_fwd = nullptr;              // только поток трея: родная Shell_TrayWnd
    ULONGLONG g_selfBroadcastTick = 0; // только поток трея
    std::atomic<int> g_startState{0};  // 0 — ждём, 1 — окно создано, -1 — ошибка
    HANDLE g_readyEvent = nullptr;
    std::atomic<ULONGLONG> g_startTick{0};
    std::atomic<bool> g_notifyPending{false}, g_tasksPending{false};
    UINT g_msgTaskbarCreated = 0, g_msgCmd = 0;
    TrayHostNotifier* g_notifier = nullptr;

    enum Cmd : WPARAM
    {
        CmdQuit = 1,
        CmdHostRect = 2,
        CmdRebroadcast = 3
    };
    std::atomic<ULONGLONG> g_lastRebroadcast{0}; // когда в последний раз просили повторить клич (защита от частых рассылок)
    enum Timer : UINT_PTR
    {
        TimerRaise = 1,
        TimerPrune = 2,
        TimerRebroadcast = 3,
        TimerAdopt = 4,
        TimerSave = 5
    };

    void notifyChanged()
    {
        if (!g_notifier || g_notifyPending.exchange(true))
            return;
        QMetaObject::invokeMethod(g_notifier, [] {
            g_notifyPending = false;
            emit g_notifier->changed();
        }, Qt::QueuedConnection);
    }

    void notifyTasks()
    {
        if (!g_notifier || g_tasksPending.exchange(true))
            return;
        QMetaObject::invokeMethod(g_notifier, [] {
            g_tasksPending = false;
            emit g_notifier->tasksChanged();
        }, Qt::QueuedConnection);
    }

    bool isOurs(HWND h)
    {
        if (!h)
            return false;
        if (h == g_wnd.load() || GetPropW(h, kProp))
            return true;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        return pid == GetCurrentProcessId();
    }

    HWND findExplorerTray()
    {
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_TrayWnd", nullptr)) != nullptr;)
            if (!isOurs(h))
                return h;
        return nullptr;
    }

    // Родная лента кнопок: её же называет свойство окна Проводника (только читаем); после перезапуска Проводника ищется заново
    quintptr nativeBand()
    {
        static HWND band = nullptr; // только поток трея
        if (band && IsWindow(band))
            return reinterpret_cast<quintptr>(band);
        band = nullptr;
        const HWND tray = findExplorerTray();
        if (!tray)
            return 0;
        band = static_cast<HWND>(GetPropW(tray, L"TaskbandHWND"));
        if (!band || !IsWindow(band) || isOurs(band))
        {
            band = nullptr;
            EnumChildWindows(tray, [](HWND h, LPARAM lp) -> BOOL {
                wchar_t cls[32] = {};
                GetClassNameW(h, cls, 32);
                if (wcscmp(cls, L"MSTaskSwWClass") != 0)
                    return TRUE;
                *reinterpret_cast<HWND*>(lp) = h;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&band));
        }
        return reinterpret_cast<quintptr>(band);
    }

    void raise()
    {
        if (HWND w = g_wnd.load())
            SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // Клич TaskbarCreated: все приложения заново регистрируют значки — теперь уже у нас (Explorer получит их пересылкой).
    // HWND_BROADCAST доходит только до окон верхнего уровня; окна-сообщения (HWND_MESSAGE) обходим отдельно, чужие.
    void broadcast()
    {
        g_selfBroadcastTick = GetTickCount64();
        SendNotifyMessageW(HWND_BROADCAST, g_msgTaskbarCreated, 0, 0);
        int n = 0;
        for (HWND h = nullptr; n < 1000 && (h = FindWindowExW(HWND_MESSAGE, h, nullptr, nullptr)) != nullptr; ++n)
            if (!isOurs(h))
                SendNotifyMessageW(h, g_msgTaskbarCreated, 0, 0);
    }

    // Переслать родной панели. ok = false — её нет или она не ответила.
    LRESULT forward(HWND self, UINT msg, WPARAM wp, LPARAM lp, bool* ok = nullptr)
    {
        if (ok)
            *ok = false;
        if (!g_fwd || !IsWindow(g_fwd))
            g_fwd = findExplorerTray();
        if (!g_fwd)
            return msg == WM_COPYDATA ? 0 : DefWindowProcW(self, msg, wp, lp);
        if (msg == WM_USER + 372 || msg == WM_CLOSE) // как в ManagedShell: синхронно это сообщение подвешивает Explorer
        {
            PostMessageW(g_fwd, msg, wp, lp);
            ++g_cnt[Forwarded];
            if (ok)
                *ok = true;
            return 0;
        }
        DWORD_PTR res = 0;
        if (!SendMessageTimeoutW(g_fwd, msg, wp, lp, SMTO_NORMAL | SMTO_ABORTIFHUNG, 5000, &res))
        {
            ++g_cnt[ForwardFail];
            return 0;
        }
        ++g_cnt[Forwarded];
        if (ok)
            *ok = true;
        return static_cast<LRESULT>(res);
    }

    // Путь exe и у системных процессов (значки служб в сессии пользователя, например NVDisplay.Container.exe):
    // иначе exe пуст и значок не сопоставить с записью реестра
    QString processExe(quint32 pid)
    {
        return TrayActions::processImagePath(pid);
    }

    bool isNullGuid(const GUID& g)
    {
        static const GUID zero = {};
        return IsEqualGUID(g, zero) != FALSE;
    }

    bool sameIcon(const TrayHostIcon& ic, quintptr hwnd, quint32 uid, const QUuid& guid)
    {
        return (hwnd && ic.hwnd == hwnd && ic.uid == uid) || (!guid.isNull() && ic.guid == guid);
    }

    // Память значков. Часть программ (Spotify) на TaskbarCreated не отвечает: после перезапуска панели их значок остался бы без
    // меню. Поэтому помним, каким сообщением звать программу. Подсказки не сохраняем: в них бывает личное.
    struct Memo
    {
        TrayHostIcon ic;
        qint64 born = 0;  // время запуска процесса: описатели окон и pid система выдаёт повторно
        QString stamp;    // размер и дата exe: в новой версии программы номер сообщения мог смениться
        QString cls;      // класс окна значка; пусто — запись старой версии
    };
    QList<Memo> g_memo; // только поток трея
    constexpr qsizetype MemoMax = 64;

    QString memoPath()
    {
        const QString test = qEnvironmentVariable("STARTMENU_TRAY_MEMORY");
        return test.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/StartMenu/tray-icons.json") : test;
    }

    qint64 processBorn(quint32 pid)
    {
        qint64 t = 0;
        if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
        {
            FILETIME c, e, k, u;
            if (GetProcessTimes(p, &c, &e, &k, &u))
                t = static_cast<qint64>((static_cast<quint64>(c.dwHighDateTime) << 32) | c.dwLowDateTime);
            CloseHandle(p);
        }
        return t;
    }

    QString exeStamp(const QString& exe)
    {
        const QFileInfo fi(exe);
        return fi.exists() ? QStringLiteral("%1-%2").arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch()) : QString();
    }

    QString classOf(HWND h)
    {
        wchar_t c[256] = {};
        return QString::fromWCharArray(c, GetClassNameW(h, c, 256));
    }

    // Окна, которые заводят только ради значка в трее: Electron, Chrome, Qt и другие
    bool isTrayClass(const QString& cls)
    {
        for (const char* part : {"notifyicon", "trayicon", "notificationicon", "statustray"})
            if (cls.contains(QLatin1String(part), Qt::CaseInsensitive))
                return true;
        return false;
    }

    // Значок с GUID (Discord, Asana): Проводник узнаёт его по GUID и подтверждает любое окно программы, поэтому окно выбираем по классу.
    // Место в списке или -1: лучше остаться без окна, чем слать нажатия в чужое
    int guidWindow(const QStringList& classes, const QString& saved)
    {
        for (int i = 0; i < classes.size(); ++i)
            if (isTrayClass(classes[i]))
                return i;
        const auto base = [](const QString& c) { return c.startsWith(QLatin1String("ATL:")) ? QStringLiteral("ATL:") : c; }; // дальше адрес, он меняется
        for (int i = 0; i < classes.size() && !saved.isEmpty(); ++i)
            if (base(classes[i]) == base(saved))
                return i;
        return -1;
    }

    QList<HWND> allWindows()
    {
        QList<HWND> wins;
        for (const HWND parent : {static_cast<HWND>(nullptr), HWND_MESSAGE})
        {
            int n = 0;
            for (HWND h = nullptr; n < 2000 && (h = FindWindowExW(parent, h, nullptr, nullptr)) != nullptr; ++n)
                wins.append(h);
        }
        return wins;
    }

    HWND guidWindowOf(quint32 pid, const QString& saved, const QList<HWND>& wins)
    {
        QList<HWND> own;
        QStringList classes;
        for (const HWND h : wins)
        {
            DWORD p = 0;
            GetWindowThreadProcessId(h, &p);
            if (p == pid)
            {
                own.append(h);
                classes.append(classOf(h));
            }
        }
        return own.value(guidWindow(classes, saved), nullptr);
    }

    bool sameMemo(const TrayHostIcon& a, const TrayHostIcon& b) { return a.uid == b.uid && a.exe.compare(b.exe, Qt::CaseInsensitive) == 0; }

    QByteArray memoToJson(const QList<Memo>& list)
    {
        QJsonArray arr;
        for (const Memo& m : list)
        {
            QByteArray png;
            QBuffer buf(&png);
            if (!m.ic.icon.isNull() && buf.open(QIODevice::WriteOnly))
                m.ic.icon.save(&buf, "PNG");
            arr.append(QJsonObject{{QStringLiteral("exe"), m.ic.exe},
                                   {QStringLiteral("stamp"), m.stamp},
                                   {QStringLiteral("cls"), m.cls},
                                   {QStringLiteral("hwnd"), static_cast<double>(m.ic.hwnd)},
                                   {QStringLiteral("uid"), static_cast<double>(m.ic.uid)},
                                   {QStringLiteral("callback"), static_cast<double>(m.ic.callback)},
                                   {QStringLiteral("version"), static_cast<double>(m.ic.version)},
                                   {QStringLiteral("guid"), m.ic.guid.isNull() ? QString() : m.ic.guid.toString()},
                                   {QStringLiteral("hidden"), m.ic.hidden},
                                   {QStringLiteral("pid"), static_cast<double>(m.ic.pid)},
                                   {QStringLiteral("born"), QString::number(m.born)},
                                   {QStringLiteral("icon"), QString::fromLatin1(png.toBase64())}});
        }
        return QJsonDocument(QJsonObject{{QStringLiteral("v"), 1}, {QStringLiteral("icons"), arr}}).toJson(QJsonDocument::Compact);
    }

    QList<Memo> memoFromJson(const QByteArray& json)
    {
        QList<Memo> out;
        const QJsonArray arr = QJsonDocument::fromJson(json).object()[QLatin1String("icons")].toArray();
        const auto num = [](const QJsonValue& v) { const double d = v.toDouble(); return d >= 0 && d <= 0xffffffffu ? static_cast<quint32>(d) : 0u; };
        for (const QJsonValue& v : arr)
        {
            const QJsonObject o = v.toObject();
            Memo m;
            m.ic.exe = o[QLatin1String("exe")].toString();
            m.cls = o[QLatin1String("cls")].toString();
            m.ic.hwnd = num(o[QLatin1String("hwnd")]);
            m.ic.uid = num(o[QLatin1String("uid")]);
            m.ic.callback = num(o[QLatin1String("callback")]);
            m.ic.version = qMin(num(o[QLatin1String("version")]), 4u);
            m.ic.guid = QUuid::fromString(o[QLatin1String("guid")].toString());
            m.ic.hidden = o[QLatin1String("hidden")].toBool();
            m.ic.pid = num(o[QLatin1String("pid")]);
            m.ic.icon.loadFromData(QByteArray::fromBase64(o[QLatin1String("icon")].toString().toLatin1()), "PNG");
            m.born = o[QLatin1String("born")].toString().toLongLong();
            m.stamp = o[QLatin1String("stamp")].toString();
            // Ниже WM_USER — обычные сообщения окна (закрыть, нажать…): испорченный файл не должен их вызвать
            if (!m.ic.exe.isEmpty() && m.ic.callback >= WM_USER && m.ic.callback <= 0xffff && out.size() < MemoMax)
                out.append(m);
        }
        return out;
    }

    void memoSave()
    {
        QList<TrayHostIcon> now;
        {
            std::lock_guard lock(g_mx);
            now = g_icons;
        }
        bool changed = false;
        for (const TrayHostIcon& ic : std::as_const(now))
        {
            if (ic.exe.isEmpty() || ic.callback < WM_USER)
                continue;
            qsizetype k = 0;
            while (k < g_memo.size() && !sameMemo(g_memo[k].ic, ic))
                ++k;
            if (k < g_memo.size())
            {
                const TrayHostIcon& o = g_memo[k].ic;
                if (o.hwnd == ic.hwnd && o.pid == ic.pid && o.callback == ic.callback && o.version == ic.version && o.guid == ic.guid && o.hidden == ic.hidden && !g_memo[k].cls.isEmpty())
                    continue;
                g_memo.removeAt(k);
            }
            Memo m{ic, processBorn(ic.pid), exeStamp(ic.exe), classOf(reinterpret_cast<HWND>(ic.hwnd))};
            m.ic.tip.clear();
            g_memo.prepend(m); // свежие первыми, старые вытесняются
            changed = true;
        }
        if (!changed)
            return;
        while (g_memo.size() > MemoMax)
            g_memo.removeLast();
        const QString path = memoPath();
        QDir().mkpath(QFileInfo(path).path());
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly))
        {
            f.write(memoToJson(g_memo));
            f.commit();
        }
    }

    void memoLater()
    {
        if (const HWND w = g_wnd.load())
            SetTimer(w, TimerSave, 1500, nullptr); // повторный вызов отодвигает запись
    }

    // Проводник помнит значок и сам: если он о нём не знает, программа его уже убрала
    bool explorerKnows(const TrayHostIcon& ic)
    {
        NOTIFYICONIDENTIFIER id = {sizeof(id)};
        id.hWnd = reinterpret_cast<HWND>(ic.hwnd);
        id.uID = ic.uid;
        if (!ic.guid.isNull())
            id.guidItem = ic.guid;
        RECT rc = {};
        return SUCCEEDED(Shell_NotifyIconGetRect(&id, &rc)) && rc.right > rc.left;
    }

    void addFromMemo(TrayHostIcon ic, const char* how)
    {
        {
            std::lock_guard lock(g_mx);
            for (const TrayHostIcon& e : std::as_const(g_icons))
                if (sameIcon(e, ic.hwnd, ic.uid, ic.guid))
                    return;
            ic.iconSerial = ++g_serial;
            g_icons.append(ic);
        }
        WinShell::log(QStringLiteral("трей: %1 восстановлен из памяти (%2), сообщение 0x%3").arg(QFileInfo(ic.exe).fileName(), QString::fromUtf8(how)).arg(ic.callback, 0, 16));
        notifyChanged();
    }

    // Панель перезапустили, программа та же: то же окно того же процесса
    void memoRestore()
    {
        QFile f(memoPath());
        g_memo = f.open(QIODevice::ReadOnly) ? memoFromJson(f.readAll()) : QList<Memo>{};
        for (const Memo& m : std::as_const(g_memo))
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(reinterpret_cast<HWND>(m.ic.hwnd), &pid);
            if (pid && pid == m.ic.pid && m.born && processBorn(pid) == m.born && explorerKnows(m.ic))
            {
                TrayHostIcon ic = m.ic;
                if (!ic.guid.isNull() && !isTrayClass(classOf(reinterpret_cast<HWND>(ic.hwnd)))) // прежние версии могли запомнить не то окно
                    if (const HWND right = guidWindowOf(pid, {}, allWindows()))
                        ic.hwnd = reinterpret_cast<quintptr>(right);
                addFromMemo(ic, "тот же запуск");
            }
        }
    }

    // Программа запустилась раньше панели: сообщение известно с прошлого раза, окно находим по ответу Проводника
    void memoAdopt()
    {
        QList<TrayHostIcon> have;
        {
            std::lock_guard lock(g_mx);
            have = g_icons;
        }
        QList<TrayHostIcon> want;
        for (const Memo& m : std::as_const(g_memo)) // от 0xC000 — номера RegisterWindowMessage: после перезагрузки другие
            if (m.ic.callback < 0xC000 && !std::any_of(have.cbegin(), have.cend(), [&m](const TrayHostIcon& e) { return sameMemo(e, m.ic); })
                && !m.stamp.isEmpty() && exeStamp(m.ic.exe) == m.stamp)
                want.append(m.ic);
        if (want.isEmpty())
            return;
        const QList<HWND> wins = allWindows();
        const auto classFor = [](const TrayHostIcon& ic) {
            for (const Memo& m : std::as_const(g_memo))
                if (sameMemo(m.ic, ic))
                    return m.cls;
            return QString();
        };
        QHash<quint32, QString> exes;
        for (const HWND h : std::as_const(wins))
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (!pid)
                continue;
            auto it = exes.constFind(pid);
            if (it == exes.cend())
                it = exes.insert(pid, processExe(pid));
            for (qsizetype k = want.size(); k-- > 0;)
            {
                if (want[k].exe.compare(*it, Qt::CaseInsensitive) != 0)
                    continue;
                TrayHostIcon ic = want[k];
                ic.hwnd = reinterpret_cast<quintptr>(h);
                ic.pid = pid;
                if (!ic.guid.isNull() && guidWindowOf(pid, classFor(ic), wins) != h)
                    continue;
                if (!explorerKnows(ic))
                    continue;
                addFromMemo(ic, "запущен раньше панели");
                want.removeAt(k);
            }
        }
        memoLater();
    }

    // NIM_* для нашего списка; логика как в ManagedShell (NotificationArea.SysTrayCallback)
    bool handleNim(DWORD message, const Nid32& nid)
    {
        const quintptr hwnd = nid.hWnd;
        const bool hasGuid = (nid.uFlags & NIF_GUID) && !isNullGuid(nid.guidItem);
        const QUuid guid = hasGuid ? QUuid(nid.guidItem) : QUuid();
        const HWND hw = reinterpret_cast<HWND>(hwnd);
        switch (message)
        {
        case NIM_ADD:
        case NIM_MODIFY:
        {
            ++g_cnt[message == NIM_ADD ? NimAdd : NimModify];
            if (!hwnd && (!hasGuid || message == NIM_ADD))
                return false;
            // Значок переводим сразу: приложение ждёт ответа и пока не удалит HICON
            QImage img;
            const bool iconSet = (nid.uFlags & NIF_ICON) != 0;
            if (iconSet && nid.hIcon)
                img = QImage::fromHICON(reinterpret_cast<HICON>(static_cast<quintptr>(nid.hIcon)));
            std::unique_lock lock(g_mx);
            qsizetype i = -1;
            for (qsizetype k = 0; k < g_icons.size(); ++k)
                if (sameIcon(g_icons[k], hwnd, nid.uID, guid))
                {
                    i = k;
                    break;
                }
            if (i < 0 && !IsWindow(hw))
                return false;
            TrayHostIcon ic = i >= 0 ? g_icons[i] : TrayHostIcon{};
            if ((nid.uFlags & NIF_STATE) && (nid.dwStateMask & NIS_HIDDEN))
                ic.hidden = (nid.dwState & NIS_HIDDEN) != 0;
            if (nid.uFlags & NIF_TIP)
                ic.tip = QString::fromWCharArray(nid.szTip, static_cast<int>(wcsnlen(nid.szTip, 128))).trimmed();
            if (iconSet)
            {
                ic.icon = img;
                ic.iconSerial = ++g_serial;
            }
            if (hwnd)
            {
                ic.hwnd = hwnd;
                ic.uid = nid.uID;
            }
            if (hasGuid)
                ic.guid = guid;
            if (nid.uFlags & NIF_MESSAGE)
                ic.callback = nid.uCallbackMessage;
            if (!(nid.uFlags & NIF_INFO) && nid.uVersion > 0 && nid.uVersion <= 4) // без NIF_INFO в поле лежит версия, не таймаут
                ic.version = nid.uVersion;
            if (i >= 0)
            {
                const TrayHostIcon old = g_icons[i];
                g_icons[i] = ic;
                lock.unlock();
                if (old.callback != ic.callback || old.version != ic.version || old.hwnd != ic.hwnd || old.hidden != ic.hidden)
                    memoLater();
                notifyChanged();
                return true;
            }
            lock.unlock();
            DWORD pid = 0;
            GetWindowThreadProcessId(hw, &pid);
            ic.pid = pid;
            ic.exe = processExe(pid);
            lock.lock();
            g_icons.append(ic);
            lock.unlock();
            memoLater();
            notifyChanged();
            return message == NIM_ADD; // MODIFY незнакомого: значок взяли, но приложению — ошибка, как у Explorer
        }
        case NIM_DELETE:
        {
            ++g_cnt[NimDelete];
            std::unique_lock lock(g_mx);
            QList<TrayHostIcon> went;
            const qsizetype n = g_icons.removeIf([&](const TrayHostIcon& ic) {
                const bool same = sameIcon(ic, hwnd, nid.uID, guid);
                if (same)
                    went.append(ic);
                return same;
            });
            for (const TrayHostIcon& ic : std::as_const(went))
                if (!ic.exe.isEmpty() && ic.pid)
                {
                    g_left.removeIf([&ic](const Left& l) { return l.exe == ic.exe; });
                    g_left.append({ic.exe, ic.pid, processBorn(ic.pid), 0});
                }
            lock.unlock();
            if (n > 0)
                notifyChanged();
            return n > 0;
        }
        case NIM_SETVERSION:
        {
            ++g_cnt[NimSetVersion];
            if (nid.uVersion > 4)
                return false;
            std::unique_lock lock(g_mx);
            for (TrayHostIcon& ic : g_icons)
                if (sameIcon(ic, hwnd, nid.uID, guid))
                    ic.version = nid.uVersion;
            lock.unlock();
            memoLater();
            return true;
        }
        default:
            ++g_cnt[NimOther];
            return true; // NIM_SETFOCUS
        }
    }

    LRESULT iconRectAnswer(const IconId& id, bool* found)
    {
        *found = false;
        const bool hasGuid = !isNullGuid(id.guidItem);
        const QUuid guid = hasGuid ? QUuid(id.guidItem) : QUuid();
        std::lock_guard lock(g_mx);
        quintptr hwnd = 0;
        quint32 uid = 0;
        for (const TrayHostIcon& ic : std::as_const(g_icons))
            if (sameIcon(ic, id.hWnd, id.uID, guid))
            {
                hwnd = ic.hwnd;
                uid = ic.uid;
                *found = true;
                break;
            }
        if (!*found)
            return 0;
        QRect r = g_hostRect;
        for (const IconRect& e : std::as_const(g_rects))
            if (e.hwnd == hwnd && e.uid == uid)
                r = e.r;
        if (r.isEmpty())
        {
            *found = false;
            return 0;
        }
        // 1 — левый верхний угол, 2 — ширина и высота (shell32 прибавляет их к углу; так отвечает и Explorer)
        return id.message == 1 ? MAKELPARAM(r.left(), r.top()) : MAKELPARAM(r.width(), r.height());
    }

    LRESULT onCopyData(HWND self, WPARAM wp, LPARAM lp)
    {
        const auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lp);
        if (!cds || !cds->lpData)
            return forward(self, WM_COPYDATA, wp, lp);
        ++g_cnt[CopyData];
        if (cds->dwData == 1 && cds->cbData >= offsetof(TrayData, nid) + offsetof(Nid32, dwState))
        {
            TrayData td = {};
            memcpy(&td, cds->lpData, qMin<size_t>(cds->cbData, sizeof(td)));
            const bool ours = handleNim(td.message, td.nid);
            bool ok = false;
            const LRESULT theirs = forward(self, WM_COPYDATA, wp, lp, &ok);
            if (td.message == NIM_ADD)
                return (ours || (ok && theirs)) ? TRUE : FALSE; // после нашего клича Explorer отвечает «уже есть» — это не ошибка
            return ok ? theirs : (ours ? TRUE : FALSE);
        }
        if (cds->dwData == 3 && cds->cbData >= sizeof(IconId))
        {
            ++g_cnt[GetRect];
            IconId id = {};
            memcpy(&id, cds->lpData, sizeof(id));
            bool found = false;
            const LRESULT r = iconRectAnswer(id, &found);
            if (found)
                return r;
        }
        if (cds->dwData == 0)
            ++g_cnt[AppBar];
        return forward(self, WM_COPYDATA, wp, lp); // AppBar (0) и прочее — родной панели, с её ответом
    }

    void applyHostRect()
    {
        QRect r;
        {
            std::lock_guard lock(g_mx);
            r = g_hostRect;
        }
        if (r.isEmpty())
            return;
        for (HWND w : {g_wnd.load(), g_notifyWnd})
            if (w)
                SetWindowPos(w, nullptr, w == g_notifyWnd ? 0 : r.left(), w == g_notifyWnd ? 0 : r.top(), r.width(), r.height(),
                             SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void prune()
    {
        std::unique_lock lock(g_mx);
        const qsizetype n = g_icons.removeIf([](const TrayHostIcon& ic) { return !IsWindow(reinterpret_cast<HWND>(ic.hwnd)); });
        lock.unlock();
        if (n > 0)
            notifyChanged();
    }

    LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == g_msgCmd && g_msgCmd)
        {
            if (wp == CmdQuit)
                PostQuitMessage(0);
            else if (wp == CmdHostRect)
                applyHostRect();
            else if (wp == CmdRebroadcast)
            {
                ++g_cnt[Rebroadcast];
                broadcast();
            }
            return 0;
        }
        if (msg == g_msgTaskbarCreated && g_msgTaskbarCreated)
        {
            // Не наш клич — Explorer пересоздал панель: встаём выше неё и чуть позже зовём приложения ещё раз
            if (GetTickCount64() - g_selfBroadcastTick > 1500 && h == g_wnd.load())
            {
                g_fwd = nullptr;
                raise();
                SetTimer(h, TimerRebroadcast, 1500, nullptr);
            }
            return 0;
        }
        switch (msg)
        {
        case WM_TIMER:
            if (wp == TimerRaise)
            {
                if (FindWindowW(L"Shell_TrayWnd", nullptr) != g_wnd.load())
                {
                    ++g_cnt[Raised];
                    raise();
                }
            }
            else if (wp == TimerPrune)
            {
                prune();
                TaskList::ensure();
            }
            else if (wp == TimerRebroadcast)
            {
                KillTimer(h, TimerRebroadcast);
                ++g_cnt[Rebroadcast];
                broadcast();
            }
            else if (wp == TimerAdopt)
            {
                KillTimer(h, TimerAdopt);
                memoAdopt();
            }
            else if (wp == TimerSave)
            {
                KillTimer(h, TimerSave);
                memoSave();
            }
            return 0;
        case WM_WINDOWPOSCHANGING:
            // Окно всегда скрыто, даже если кто-то вызовет ShowWindow(FindWindow("Shell_TrayWnd"))
            reinterpret_cast<WINDOWPOS*>(lp)->flags &= ~SWP_SHOWWINDOW;
            break;
        case WM_COPYDATA:
            return onCopyData(h, wp, lp);
        case WM_CLOSE:
            return forward(h, msg, wp, lp); // классика «SendMessage(Shell_TrayWnd, WM_CLOSE)» — диалог выключения у Explorer
        default:
            break;
        }
        if (msg == WM_ACTIVATEAPP || msg == WM_COMMAND || msg >= WM_USER)
            return forward(h, msg, wp, lp);
        return DefWindowProcW(h, msg, wp, lp);
    }

    void threadMain()
    {
        const HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc = {sizeof(wc)};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.lpszClassName = L"Shell_TrayWnd";
        const ATOM trayCls = RegisterClassExW(&wc);
        wc.lpszClassName = L"TrayNotifyWnd";
        const ATOM notifyCls = RegisterClassExW(&wc);
        RECT rc = {0, 0, GetSystemMetrics(SM_CXSCREEN), 48};
        if (HWND ex = findExplorerTray())
            GetWindowRect(ex, &rc);
        HWND tray = trayCls ? CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"Shell_TrayWnd", L"", WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                              rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, inst, nullptr)
                            : nullptr;
        const DWORD err = GetLastError();
        if (!tray)
        {
            WinShell::log(QStringLiteral("TrayHost: окно Shell_TrayWnd не создано, ошибка %1").arg(err));
            if (trayCls)
                UnregisterClassW(L"Shell_TrayWnd", inst);
            if (notifyCls)
                UnregisterClassW(L"TrayNotifyWnd", inst);
            g_startState = -1;
            SetEvent(g_readyEvent);
            return;
        }
        SetPropW(tray, kProp, reinterpret_cast<HANDLE>(1));
        // Как у Explorer: значки и процессов ниже нашего уровня (low). Повышенным и системным разрешать не нужно —
        // UIPI режет только сообщения снизу вверх (GCC.exe с high попадает к нам и так)
        ChangeWindowMessageFilterEx(tray, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
        g_wnd = tray;
        if (!TaskList::attach(reinterpret_cast<quintptr>(tray), nativeBand, notifyTasks)) // до клича: программы сразу найдут получателя
            WinShell::log(QStringLiteral("TaskList: окно-получатель не создано, прогресса и бейджей не будет"));
        g_notifyWnd = notifyCls ? CreateWindowExW(0, L"TrayNotifyWnd", nullptr, WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0,
                                                  rc.right - rc.left, rc.bottom - rc.top, tray, nullptr, inst, nullptr)
                                : nullptr;
        applyHostRect();
        raise();
        SetTimer(tray, TimerRaise, 100, nullptr); // родная панель всплывает выше — сразу встаём обратно (как RetroBar)
        SetTimer(tray, TimerPrune, 2000, nullptr);
        g_fwd = findExplorerTray();
        g_startState = 1;
        SetEvent(g_readyEvent);
        memoRestore();
        broadcast();
        SetTimer(tray, TimerAdopt, 2500, nullptr); // сначала пусть отзовутся сами

        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }

        KillTimer(tray, TimerRaise);
        KillTimer(tray, TimerPrune);
        KillTimer(tray, TimerRebroadcast);
        KillTimer(tray, TimerAdopt);
        if (KillTimer(tray, TimerSave))
            memoSave(); // запись ждала своей очереди
        TaskList::detach();
        RemovePropW(tray, kProp);
        g_wnd = nullptr;
        if (g_notifyWnd)
            DestroyWindow(g_notifyWnd);
        g_notifyWnd = nullptr;
        DestroyWindow(tray);
        UnregisterClassW(L"TrayNotifyWnd", inst);
        UnregisterClassW(L"Shell_TrayWnd", inst);
        g_fwd = nullptr;
    }
}

namespace TrayHost
{
    TrayHostNotifier* notifier()
    {
        if (!g_notifier)
            g_notifier = new TrayHostNotifier; // живёт до конца процесса
        return g_notifier;
    }

    bool start()
    {
        if (g_thread)
            return g_startState == 1;
        notifier();
        g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        g_msgCmd = RegisterWindowMessageW(L"StartMenu.TrayHost.Cmd");
        if (!g_msgTaskbarCreated || !g_msgCmd)
            return false;
        g_startState = 0;
        g_readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!g_readyEvent)
            return false;
        g_thread = new std::thread(threadMain);
        WaitForSingleObject(g_readyEvent, INFINITE);
        CloseHandle(g_readyEvent);
        g_readyEvent = nullptr;
        if (g_startState != 1)
        {
            g_thread->join();
            delete g_thread;
            g_thread = nullptr;
            return false;
        }
        g_startTick = GetTickCount64();
        WinShell::log(QStringLiteral("TrayHost: свой Shell_TrayWnd запущен"));
        return true;
    }

    void stop()
    {
        if (!g_thread)
            return;
        if (HWND w = g_wnd.load())
            PostMessageW(w, g_msgCmd, CmdQuit, 0);
        g_thread->join();
        delete g_thread;
        g_thread = nullptr;
        {
            std::lock_guard lock(g_mx);
            g_icons.clear();
            g_rects.clear();
        }
        g_startState = 0;
        notifyChanged();
        notifyTasks();
    }

    bool running() { return g_wnd.load() != nullptr; }

    bool ready() { return running() && GetTickCount64() - g_startTick.load() > 1200; }

    QList<TrayHostIcon> icons()
    {
        std::lock_guard lock(g_mx);
        return g_icons;
    }

    QStringList leftExes()
    {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QStringList out;
        std::lock_guard lock(g_mx);
        for (Left& l : g_left)
        {
            bool alive = false;
            if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, l.pid))
            {
                DWORD code = 0;
                alive = GetExitCodeProcess(p, &code) && code == STILL_ACTIVE;
                CloseHandle(p);
            }
            alive = alive && processBorn(l.pid) == l.born;
            if (!alive && !l.deadAt)
                l.deadAt = now;
        }
        g_left.removeIf([now](const Left& l) { return l.deadAt && now - l.deadAt > 5000; }); // помощники программы закрываются чуть позже неё
        for (const Left& l : std::as_const(g_left))
            out.append(l.exe);
        return out;
    }

    bool click(quintptr hwnd, quint32 uid, Button b, bool dbl, const QRect& iconRect)
    {
        TrayHostIcon ic;
        bool found = false;
        {
            std::lock_guard lock(g_mx);
            for (const TrayHostIcon& e : std::as_const(g_icons))
                if (e.hwnd == hwnd && e.uid == uid)
                {
                    ic = e;
                    found = true;
                    break;
                }
            if (found && !iconRect.isEmpty())
            {
                g_rects.removeIf([&](const IconRect& e) { return e.hwnd == hwnd && e.uid == uid; });
                g_rects.append({hwnd, uid, iconRect});
                while (g_rects.size() > 32)
                    g_rects.removeFirst();
            }
        }
        const HWND hw = reinterpret_cast<HWND>(hwnd);
        if (!found || !ic.callback || !IsWindow(hw))
            return false;
        // Приложение само вызовет SetForegroundWindow перед TrackPopupMenu — разрешаем (у нас последний ввод пользователя)
        DWORD pid = 0;
        GetWindowThreadProcessId(hw, &pid);
        AllowSetForegroundWindow(pid);
        POINT pt = {};
        GetCursorPos(&pt);
        const bool v4 = ic.version >= 4;
        // v4: wParam — точка экрана, lParam — событие и uID; раньше: wParam — uID, lParam — событие
        const WPARAM wp = v4 ? MAKEWPARAM(pt.x, pt.y) : static_cast<WPARAM>(ic.uid);
        const auto send = [&](UINT m) { SendNotifyMessageW(hw, ic.callback, wp, v4 ? MAKELPARAM(m, ic.uid) : static_cast<LPARAM>(m)); };
        if (b == Button::Left)
        {
            send(dbl ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN);
            send(WM_LBUTTONUP);
            if (ic.version >= 3) // Explorer шлёт NIN_SELECT и версии 3, не только 4
                send(NIN_SELECT);
        }
        else
        {
            send(WM_RBUTTONDOWN);
            send(WM_RBUTTONUP);
            if (ic.version >= 3)
                send(WM_CONTEXTMENU);
        }
        return true;
    }

    bool rebroadcastAllowed()
    {
        const ULONGLONG last = g_lastRebroadcast.load();
        return last == 0 || GetTickCount64() - last >= 10000;
    }

    bool rebroadcast()
    {
        const HWND w = g_wnd.load();
        if (!w || !rebroadcastAllowed())
            return false;
        g_lastRebroadcast = GetTickCount64();
        PostMessageW(w, g_msgCmd, CmdRebroadcast, 0);
        return true;
    }

    void setHostRect(const QRect& physical)
    {
        {
            std::lock_guard lock(g_mx);
            if (g_hostRect == physical)
                return;
            g_hostRect = physical;
        }
        if (HWND w = g_wnd.load())
            PostMessageW(w, g_msgCmd, CmdHostRect, 0);
    }

    quintptr explorerTrayWnd() { return reinterpret_cast<quintptr>(findExplorerTray()); }

    QStringList memorySelfTest()
    {
        QStringList bad;
        Memo m;
        m.ic.exe = QStringLiteral("C:/Прог рамма/app.exe");
        m.ic.hwnd = 0x20236;
        m.ic.uid = 7;
        m.ic.callback = WM_APP + 5;
        m.ic.version = 4;
        m.ic.pid = 4242;
        m.ic.guid = QUuid::createUuid();
        m.ic.tip = QStringLiteral("SECRET");
        m.ic.icon = QImage(16, 16, QImage::Format_ARGB32);
        m.ic.icon.fill(Qt::red);
        m.born = 134111111111111111;
        m.stamp = QStringLiteral("1-2");
        Memo evil = m;
        evil.ic.callback = WM_CLOSE;
        const QByteArray json = memoToJson({m, evil});
        const QList<Memo> r = memoFromJson(json);
        if (json.contains("SECRET"))
            bad << QStringLiteral("память трея: в файл попала подсказка");
        if (r.size() != 1 || r[0].ic.hwnd != m.ic.hwnd || r[0].ic.uid != 7 || r[0].ic.callback != m.ic.callback || r[0].ic.version != 4 || r[0].ic.pid != 4242
            || r[0].ic.guid != m.ic.guid || r[0].ic.exe != m.ic.exe || r[0].born != m.born || r[0].stamp != m.stamp || r[0].ic.icon.size() != QSize(16, 16))
            bad << QStringLiteral("память трея: запись и чтение расходятся или принят опасный номер сообщения");
        const QStringList discord = {QStringLiteral("MSCTFIME UI"), QStringLiteral("Chrome_WidgetWin_1"), QStringLiteral("Electron_NotifyIconHostWindow")};
        if (guidWindow(discord, QStringLiteral("Chrome_WidgetWin_1")) != 2 || guidWindow({QStringLiteral("IME"), QStringLiteral("ATL:0002")}, QStringLiteral("ATL:0001")) != 1
            || guidWindow({QStringLiteral("IME")}, {}) != -1)
            bad << QStringLiteral("память трея: у значка с GUID выбрано не то окно");
        if (!memoFromJson("{broken").isEmpty())
            bad << QStringLiteral("память трея: битый файл");
        return bad;
    }

    QStringList stats()
    {
        static const char* const names[CounterCount] = {"copydata", "nim_add", "nim_modify", "nim_delete", "nim_setversion", "nim_other",
                                                        "appbar", "getrect", "forwarded", "forward_fail", "raised", "rebroadcast"};
        QStringList out;
        QString line;
        for (int k = 0; k < CounterCount; ++k)
            line += QStringLiteral("%1=%2 ").arg(QLatin1String(names[k])).arg(g_cnt[k].load());
        out << line.trimmed() << TaskList::stats();
        const HWND first = FindWindowW(L"Shell_TrayWnd", nullptr);
        out << QStringLiteral("FindWindow(Shell_TrayWnd)=0x%1 наше=0x%2 explorer=0x%3 -> %4")
                   .arg(reinterpret_cast<quintptr>(first), 0, 16)
                   .arg(reinterpret_cast<quintptr>(g_wnd.load()), 0, 16)
                   .arg(explorerTrayWnd(), 0, 16)
                   .arg(first && first == g_wnd.load() ? QStringLiteral("приложения пишут нам") : QStringLiteral("приложения пишут НЕ нам"));
        return out;
    }
}
