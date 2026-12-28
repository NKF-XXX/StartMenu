#include "TrayIcons.h"
#include "Shell.h"
#include "TrayActions.h"
#include "TrayHost.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QSet>
#include <algorithm>
#include <cstring>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <shlobj.h>
#include <tlhelp32.h>

QString TrayApp::name() const
{
    return tooltip.isEmpty() ? QFileInfo(exe).completeBaseName() : tooltip;
}

QString TrayApp::key() const
{
    return QDir::cleanPath(QDir::fromNativeSeparators(exe)).toLower();
}

namespace
{
    struct Rec
    {
        QString id;          // имя подраздела реестра
        QString exe;         // путь, known folder раскрыт
        QString tip;
        int promoted = -1;
        int uid = -1;        // UID значка; -1 — нет
        quint64 written = 0; // когда Explorer последний раз писал запись (FILETIME подраздела)
    };

    QString normPath(const QString& p)
    {
        return QDir::cleanPath(QDir::fromNativeSeparators(p)).toLower();
    }

    QString regString(HKEY k, const wchar_t* name)
    {
        DWORD type = 0, size = 0;
        if (RegQueryValueExW(k, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size < 2)
            return {};
        QByteArray buf(static_cast<int>(size) + 2, '\0');
        if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) != ERROR_SUCCESS)
            return {};
        return QString::fromWCharArray(reinterpret_cast<const wchar_t*>(buf.constData()));
    }

    int regDword(HKEY k, const wchar_t* name, int def)
    {
        DWORD type = 0, size = sizeof(DWORD), v = 0;
        if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<LPBYTE>(&v), &size) != ERROR_SUCCESS || type != REG_DWORD)
            return def;
        return static_cast<int>(v);
    }

    QByteArray regBinary(HKEY k, const wchar_t* name)
    {
        DWORD type = 0, size = 0;
        if (RegQueryValueExW(k, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || type != REG_BINARY || size == 0 || size > (4u << 20))
            return {};
        QByteArray buf(static_cast<int>(size), '\0');
        if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) != ERROR_SUCCESS)
            return {};
        buf.resize(static_cast<int>(size));
        return buf;
    }

    // PNG-снимок значка читаем только у тех записей, которые идут на панель
    QByteArray readSnapshot(const QString& id)
    {
        HKEY root = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0, KEY_READ, &root) != ERROR_SUCCESS)
            return {};
        QByteArray out;
        HKEY sub = nullptr;
        if (RegOpenKeyExW(root, reinterpret_cast<const wchar_t*>(id.utf16()), 0, KEY_READ, &sub) == ERROR_SUCCESS)
        {
            out = regBinary(sub, L"IconSnapshot");
            RegCloseKey(sub);
        }
        RegCloseKey(root);
        return out;
    }

    // «{GUID}\Папка\a.exe»: GUID — известная папка Windows (Program Files, System32, LocalAppData…)
    QString expandExe(QString p)
    {
        if (p.startsWith(QLatin1Char('{')))
        {
            const int close = static_cast<int>(p.indexOf(QLatin1Char('}')));
            if (close > 0)
            {
                static QHash<QString, QString> folders; // SHGetKnownFolderPath небыстрый: каждую папку спрашиваем один раз
                const QString guid = p.left(close + 1).toUpper();
                auto f = folders.find(guid);
                if (f == folders.end())
                {
                    QString dirPath;
                    GUID g = {};
                    const std::wstring ws = guid.toStdWString();
                    PWSTR dir = nullptr;
                    if (SUCCEEDED(CLSIDFromString(ws.c_str(), &g)) && SUCCEEDED(SHGetKnownFolderPath(g, 0, nullptr, &dir)) && dir)
                    {
                        dirPath = QString::fromWCharArray(dir);
                        CoTaskMemFree(dir);
                    }
                    f = folders.insert(guid, dirPath);
                }
                if (!f->isEmpty())
                    p = *f + p.mid(close + 1);
            }
        }
        else if (p.contains(QLatin1Char('%')))
        {
            wchar_t out[MAX_PATH * 2] = {};
            const std::wstring ws = p.toStdWString();
            if (ExpandEnvironmentStringsW(ws.c_str(), out, MAX_PATH * 2))
                p = QString::fromWCharArray(out);
        }
        return QDir::toNativeSeparators(p);
    }

    QList<Rec> readRecords()
    {
        QList<Rec> out;
        HKEY root = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0, KEY_READ, &root) != ERROR_SUCCESS)
            return out;
        for (DWORD i = 0;; ++i)
        {
            wchar_t name[256] = {};
            DWORD len = 256;
            const LONG r = RegEnumKeyExW(root, i, name, &len, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS)
                break;
            if (r != ERROR_SUCCESS)
                continue;
            HKEY sub = nullptr;
            if (RegOpenKeyExW(root, name, 0, KEY_READ, &sub) != ERROR_SUCCESS)
                continue;
            Rec rec;
            rec.id = QString::fromWCharArray(name, static_cast<int>(len));
            rec.exe = expandExe(regString(sub, L"ExecutablePath"));
            rec.tip = regString(sub, L"InitialTooltip").trimmed();
            rec.promoted = regDword(sub, L"IsPromoted", -1);
            rec.uid = regDword(sub, L"UID", -1);
            FILETIME ft = {};
            if (RegQueryInfoKeyW(sub, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &ft) == ERROR_SUCCESS)
                rec.written = (static_cast<quint64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
            RegCloseKey(sub);
            if (!rec.exe.isEmpty())
                out.append(rec);
        }
        RegCloseKey(root);
        return out;
    }

    struct Proc
    {
        quint32 pid = 0;
        quint64 started = ~0ull;   // FILETIME создания: порядок запуска
        QString aumid;
    };

    using AumidFn = LONG(WINAPI*)(HANDLE, UINT32*, PWSTR);

    struct ProcRow
    {
        QString name;              // имя exe в нижнем регистре
        quint32 pid = 0;
        quint64 started = ~0ull;
    };

    // Список процессов одним вызовом NtQuerySystemInformation(SystemProcessInformation): в разы быстрее моментального снимка Toolhelp
    // (тот собирает ещё и модули и куче). Нет ntdll-функции или вызов не удался — обычный Toolhelp.
    QList<ProcRow> listProcesses()
    {
        QList<ProcRow> rows;
        using NtQuery = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
        static const NtQuery ntQuery = reinterpret_cast<NtQuery>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
        if (ntQuery)
        {
            std::vector<BYTE> buf(1 << 19);
            LONG st = -1;
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                ULONG need = 0;
                st = ntQuery(5 /* SystemProcessInformation */, buf.data(), static_cast<ULONG>(buf.size()), &need);
                if (st != static_cast<LONG>(0xC0000004)) // STATUS_INFO_LENGTH_MISMATCH
                    break;
                buf.resize(qMax<size_t>(need, buf.size()) + (1 << 16));
            }
            if (st == 0)
            {
                for (const BYTE* ptr = buf.data();;)
                {
                    const auto* p = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(ptr);
                    if (p->ImageName.Buffer && p->ImageName.Length)
                    {
                        ProcRow row;
                        row.name = QString::fromWCharArray(p->ImageName.Buffer, p->ImageName.Length / 2).toLower();
                        row.pid = static_cast<quint32>(reinterpret_cast<quintptr>(p->UniqueProcessId));
                        LARGE_INTEGER created = {};
                        std::memcpy(&created, p->Reserved1 + 24, sizeof(created)); // CreateTime (в winternl.h спрятан в Reserved1)
                        row.started = static_cast<quint64>(created.QuadPart);
                        rows.append(row);
                    }
                    if (!p->NextEntryOffset)
                        break;
                    ptr += p->NextEntryOffset;
                }
                return rows;
            }
        }
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return rows;
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
            rows.append({QString::fromWCharArray(pe.szExeFile).toLower(), pe.th32ProcessID, ~0ull});
        CloseHandle(snap);
        return rows;
    }

    // Процессы с нужными именами: путь -> данные. Процессы, чей путь не открылся, возвращаются по имени (путь сверить нельзя).
    void scanProcesses(const QHash<QString, QSet<QString>>& pathsByName, QHash<QString, Proc>& byPath, QSet<QString>& unresolved)
    {
        static const AumidFn aumidFn = reinterpret_cast<AumidFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetApplicationUserModelId")));
        for (const ProcRow& row : listProcesses())
        {
            const auto want = pathsByName.constFind(row.name);
            if (want == pathsByName.cend())
                continue;
            // У chrome.exe десятки процессов, а путь в реестре один: когда все пути с этим именем найдены, остальные не открываем
            const bool allFound = std::all_of(want->cbegin(), want->cend(), [&byPath](const QString& p) { return byPath.contains(p); });
            if (allFound)
                continue;
            HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.pid);
            if (!ph)
            {
                // Системный процесс (OpenProcess запрещён): путь всё равно узнаём, AUMID у таких не бывает
                const QString path = normPath(TrayActions::processImagePath(row.pid));
                if (path.isEmpty())
                    unresolved.insert(row.name);
                else if (!byPath.contains(path))
                {
                    Proc p;
                    p.pid = row.pid;
                    p.started = row.started;
                    byPath.insert(path, p);
                }
                continue;
            }
            wchar_t buf[1024] = {};
            DWORD n = 1024;
            if (QueryFullProcessImageNameW(ph, 0, buf, &n))
            {
                const QString path = normPath(QString::fromWCharArray(buf, static_cast<int>(n)));
                if (!byPath.contains(path))
                {
                    Proc p;
                    p.pid = row.pid;
                    p.started = row.started;
                    if (aumidFn && path.contains(QLatin1String("/windowsapps/")))
                    {
                        UINT32 len = 256;
                        wchar_t id[256] = {};
                        if (aumidFn(ph, &len, id) == ERROR_SUCCESS)
                            p.aumid = QString::fromWCharArray(id);
                    }
                    byPath.insert(path, p);
                }
            }
            else
                unresolved.insert(row.name);
            CloseHandle(ph);
        }
    }

    // Один «логический» значок: все записи реестра с одним путём exe
    struct TrayGroup
    {
        QString exe, tip, why;     // why — непусто: скрыт по этой причине (notRunning() — только не запущен)
        int promoted = -1;
        QString snapId;            // запись реестра, чей снимок значка берём
        int uid = -1;
        quint64 written = 0;       // самая свежая запись группы
        int count = 0;
        bool running = false;
        Proc proc;
    };

    // Видимость: 1 > значения нет > 0 (если у одного exe несколько записей, берём самую «видимую»)
    int rank(int promoted) { return promoted == 1 ? 2 : (promoted < 0 ? 1 : 0); }

    QString notRunning() { return QStringLiteral("не запущен"); }

    QList<TrayGroup> collect(bool showAll)
    {
        const QList<Rec> recs = readRecords();
        QHash<QString, QSet<QString>> pathsByName;
        for (const Rec& r : recs)
        {
            const QString base = QFileInfo(r.exe).fileName().toLower();
            pathsByName[base].insert(normPath(r.exe));
        }
        QHash<QString, Proc> procs;
        QSet<QString> unresolved;
        scanProcesses(pathsByName, procs, unresolved);

        wchar_t win[MAX_PATH] = {};
        GetWindowsDirectoryW(win, MAX_PATH);
        const QString winDir = normPath(QString::fromWCharArray(win)) + QLatin1Char('/');
        const QString self = normPath(QCoreApplication::applicationFilePath());

        QList<TrayGroup> groups;
        QHash<QString, int> index;
        for (const Rec& r : recs)
        {
            const QString key = normPath(r.exe);
            const auto f = index.constFind(key);
            if (f == index.cend())
            {
                TrayGroup g;
                g.exe = r.exe;
                g.tip = r.tip;
                g.promoted = r.promoted;
                g.snapId = r.id;
                g.uid = r.uid;
                g.written = r.written;
                g.count = 1;
                index.insert(key, static_cast<int>(groups.size()));
                groups.append(g);
                continue;
            }
            TrayGroup& g = groups[*f];
            ++g.count;
            if (r.written > g.written)
            {
                g.written = r.written;
                if (r.uid >= 0)
                    g.uid = r.uid;
            }
            if (rank(r.promoted) > rank(g.promoted))
            {
                g.promoted = r.promoted;
                g.snapId = r.id;
            }
            if (g.tip.isEmpty())
                g.tip = r.tip;
        }
        for (TrayGroup& g : groups)
        {
            const QString key = normPath(g.exe);
            const QString base = QFileInfo(g.exe).fileName().toLower();
            const auto p = procs.constFind(key);
            if (p != procs.cend())
            {
                g.running = true;
                g.proc = *p;
            }
            else if (unresolved.contains(base) && pathsByName.value(base).size() == 1)
                g.running = true; // путь процесса не открылся (чужие права), но по имени он единственный
            if (base == QLatin1String("explorer.exe") || isSystemTrayExe(key, winDir))
                g.why = QStringLiteral("системный");
            else if (g.promoted == 0 && !showAll)
                g.why = QStringLiteral("скрыт в Windows (IsPromoted=0)");
            else if (g.promoted < 0 && g.tip.isEmpty() && !showAll && base != QLatin1String("startmenu.exe")) // наш значок показываем всегда
                g.why = QStringLiteral("нет IsPromoted и подсказки");
            else if (!g.running)
                g.why = notRunning();
        }
        // Значок, переехавший в другой exe (NVIDIA: nvcontainer.exe -> NVDisplay.Container.exe): старая запись остаётся в реестре
        // и совпадает с работающим процессом, у которого значка уже нет. Оставляем самую свежую запись.
        {
            QList<TrayRecordInfo> infos;
            QList<int> at;
            for (int k = 0; k < groups.size(); ++k)
                if (groups[k].why.isEmpty())
                {
                    infos.append({normPath(groups[k].exe), groups[k].tip, groups[k].uid, groups[k].written});
                    at.append(k);
                }
            const QHash<int, int> old = supersededTrayRecords(infos);
            for (auto it = old.cbegin(); it != old.cend(); ++it)
                groups[at[it.key()]].why = QStringLiteral("устаревшая запись: значок теперь у ") + QFileInfo(groups[at[it.value()]].exe).fileName();
        }
        // Наш StartMenu.exe показываем, но один: свой путь, иначе запущенный, иначе первый (остальные пути — старые сборки)
        int ours = -1;
        for (int k = 0; k < groups.size(); ++k)
        {
            if (QFileInfo(groups[k].exe).fileName().toLower() != QLatin1String("startmenu.exe") || (!groups[k].why.isEmpty() && groups[k].why != notRunning()))
                continue;
            const auto better = [&](const TrayGroup& a, const TrayGroup& b) { // a лучше b
                const bool as = normPath(a.exe) == self, bs = normPath(b.exe) == self;
                if (as != bs)
                    return as;
                return a.running && !b.running;
            };
            if (ours < 0 || better(groups[k], groups[ours]))
            {
                if (ours >= 0)
                    groups[ours].why = QStringLiteral("дубль StartMenu");
                ours = k;
            }
            else
                groups[k].why = QStringLiteral("дубль StartMenu");
        }
        return groups;
    }

    QPixmap makeIcon(const TrayGroup& g, int px)
    {
        static QHash<QString, QPixmap> cache;
        // Снимок читаем каждый раз (он мал и меняется, если приложение сменило значок), декодируем только при смене
        const QByteArray snap = readSnapshot(g.snapId);
        const QString ck = normPath(g.exe) + QLatin1Char('|') + QString::number(px) + QLatin1Char('|') + QString::number(qHash(snap));
        const auto it = cache.constFind(ck);
        if (it != cache.cend())
            return *it;
        QImage img;
        if (!snap.isEmpty())
            img.loadFromData(snap, "PNG");
        QPixmap pm;
        if (!img.isNull() && img.width() >= px - 2) // 16 px вместо 18 тянем: это резче, чем значок exe
            pm = QPixmap::fromImage(img.width() == px ? img : img.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        else
        {
            pm = WinShell::loadIcon(g.exe, px);
            if (pm.isNull() && !img.isNull())
                pm = QPixmap::fromImage(img.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
        if (cache.size() > 200)
            cache.clear();
        cache.insert(ck, pm);
        return pm;
    }
}

QList<TrayApp> readTrayApps(int iconPx, bool showAll, bool includeStopped)
{
    QList<TrayGroup> groups = collect(showAll);
    groups.removeIf([includeStopped](const TrayGroup& g) { return !g.why.isEmpty() && !(includeStopped && g.why == notRunning()); });
    groups.removeIf([](const TrayGroup& g) { return isScriptHost(normPath(g.exe)); }); // настоящий значок скрипта придёт к нам сам
    // Закреплённые первыми, дальше — в порядке запуска процессов (порядок не прыгает, пока приложение работает)
    std::stable_sort(groups.begin(), groups.end(), [](const TrayGroup& a, const TrayGroup& b) {
        if (rank(a.promoted) != rank(b.promoted))
            return rank(a.promoted) > rank(b.promoted);
        if (a.running != b.running) // не запущенные (для настроек) — в конец
            return a.running;
        return a.proc.started < b.proc.started;
    });
    QList<TrayApp> out;
    for (const TrayGroup& g : std::as_const(groups))
    {
        TrayApp a;
        a.exe = g.exe;
        a.tooltip = g.tip;
        a.promoted = g.promoted;
        a.aumid = g.proc.aumid;
        a.pid = g.proc.pid;
        a.running = g.running;
        a.ours = QFileInfo(g.exe).fileName().compare(QLatin1String("startmenu.exe"), Qt::CaseInsensitive) == 0;
        a.icon = makeIcon(g, qMax(8, iconPx));
        out.append(a);
    }
    return out;
}

QList<TrayApp> readNativeTrayApps(int iconPx, bool showAll)
{
    const int px = qMax(8, iconPx);
    QHash<QString, int> promoted; // путь exe -> самое «видимое» IsPromoted среди записей реестра
    for (const Rec& r : readRecords())
    {
        const QString k = normPath(r.exe);
        const auto f = promoted.constFind(k);
        if (f == promoted.cend() || rank(r.promoted) > rank(*f))
            promoted.insert(k, r.promoted);
    }
    wchar_t win[MAX_PATH] = {};
    GetWindowsDirectoryW(win, MAX_PATH);
    const QString winDir = normPath(QString::fromWCharArray(win)) + QLatin1Char('/');

    static QHash<QString, QPixmap> cache; // hwnd|uid|номер значка|px — QPixmap не пересоздаём при каждом опросе
    QList<TrayApp> out;
    bool haveOurs = false;
    for (const TrayHostIcon& ic : TrayHost::icons())
    {
        if (ic.hidden || !ic.hwnd)
            continue;
        const QString key = normPath(ic.exe);
        const QString base = QFileInfo(ic.exe).fileName().toLower();
        const bool ours = base == QLatin1String("startmenu.exe");
        if (ours && haveOurs)
            continue;
        const int pr = promoted.value(key, -1);
        if (!ic.exe.isEmpty() && (base == QLatin1String("explorer.exe") || isSystemTrayExe(key, winDir)))
            continue;
        if (!ours && pr == 0 && !showAll)   // убран в Windows за «^»: программа работает, значок есть — показываем и у себя
            continue;
        if (!ours && pr < 0 && ic.tip.isEmpty() && !showAll)
            continue;
        TrayApp a;
        a.exe = QDir::toNativeSeparators(ic.exe);
        a.tooltip = ic.tip;
        a.promoted = pr;
        a.pid = ic.pid;
        a.ours = ours;
        a.native = true;
        a.hwnd = ic.hwnd;
        a.uid = ic.uid;
        const QString ck = QStringLiteral("%1|%2|%3|%4").arg(ic.hwnd).arg(ic.uid).arg(ic.iconSerial).arg(px);
        auto it = cache.constFind(ck);
        if (it == cache.cend())
        {
            QPixmap pm;
            if (!ic.icon.isNull())
                pm = QPixmap::fromImage(ic.icon.width() == px ? ic.icon : ic.icon.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            else if (!ic.exe.isEmpty())
                pm = WinShell::loadIcon(ic.exe, px);
            if (cache.size() > 200)
                cache.clear();
            it = cache.insert(ck, pm);
        }
        a.icon = *it;
        haveOurs = haveOurs || ours;
        out.append(a);
    }
    std::stable_sort(out.begin(), out.end(), [](const TrayApp& a, const TrayApp& b) { return rank(a.promoted) > rank(b.promoted); });
    return out;
}

QList<TrayApp> mergeTrayApps(const QList<TrayApp>& native, const QList<TrayApp>& registry, const QSet<QString>& hostExeKeys)
{
    QSet<QString> have = hostExeKeys;
    for (const TrayApp& a : native)
        have.insert(a.key());
    QList<TrayApp> out = native;
    for (const TrayApp& a : registry)
        if (!have.contains(a.key()))
        {
            TrayApp r = a;
            r.native = false;
            r.hwnd = 0;
            r.uid = 0;
            out.append(r);
        }
    std::stable_sort(out.begin(), out.end(), [](const TrayApp& a, const TrayApp& b) { return rank(a.promoted) > rank(b.promoted); });
    return out;
}

QList<TrayApp> readMergedTrayApps(int iconPx, bool showAll)
{
    QSet<QString> hostKeys;
    for (const TrayHostIcon& ic : TrayHost::icons())
        if (!ic.exe.isEmpty())
            hostKeys.insert(normPath(ic.exe));
    for (const QString& exe : TrayHost::leftExes()) // значок убран самой программой (Steam закрывается несколько секунд) — запасной не показываем
        hostKeys.insert(normPath(exe));
    return mergeTrayApps(readNativeTrayApps(iconPx, showAll), readTrayApps(iconPx, showAll), hostKeys);
}

TrayRightClick chooseTrayRightClick(const TrayApp& a, bool shift, bool hostRunning, bool broadcastAllowed, bool known)
{
    if (a.ours || shift)
        return TrayRightClick::OurMenu;
    if (a.native)
        return TrayRightClick::Native;
    if (!hostRunning)
        return TrayRightClick::Unavailable;
    return (broadcastAllowed && !known) ? TrayRightClick::ProbeWait : TrayRightClick::ProbeNow;
}

bool isScriptHost(const QString& exeKey)
{
    static const QSet<QString> hosts = {QStringLiteral("python"), QStringLiteral("pythonw"), QStringLiteral("py"), QStringLiteral("pyw"), QStringLiteral("java"), QStringLiteral("javaw"),
                                        QStringLiteral("node"), QStringLiteral("powershell"), QStringLiteral("pwsh"), QStringLiteral("wscript"), QStringLiteral("cscript")};
    return hosts.contains(exeKey.section(QLatin1Char('/'), -1).section(QLatin1Char('.'), 0, 0).toLower());
}

bool isSystemTrayExe(const QString& exeKey, const QString& winDirKey)
{
    // Драйверы из DriverStore (NVIDIA, Realtek, Intel…) лежат в System32, но это значки сторонних программ, и Windows их показывает
    return !winDirKey.isEmpty() && exeKey.startsWith(winDirKey) && !exeKey.contains(QLatin1String("/system32/driverstore/"));
}

QHash<int, int> supersededTrayRecords(const QList<TrayRecordInfo>& recs)
{
    QHash<int, int> out;
    for (int a = 0; a < recs.size(); ++a)
        for (int b = 0; b < recs.size(); ++b)
        {
            const TrayRecordInfo& x = recs[a];
            const TrayRecordInfo& y = recs[b];
            if (a == b || x.tip.isEmpty() || x.uid < 0 || x.exeKey == y.exeKey || x.tip != y.tip || x.uid != y.uid)
                continue;
            if (x.written < y.written || (x.written == y.written && a > b)) // при равенстве остаётся первая
            {
                const auto f = out.constFind(a);
                if (f == out.cend() || recs[*f].written < y.written)
                    out.insert(a, b);
            }
        }
    return out;
}

const TrayHostIcon* findHostIconByExe(const QList<TrayHostIcon>& icons, const QString& exeKey)
{
    if (exeKey.isEmpty())
        return nullptr;
    for (const TrayHostIcon& ic : icons)
        if (!ic.hidden && ic.hwnd && ic.callback && normPath(ic.exe) == exeKey)
            return &ic;
    return nullptr;
}

int foldTrayApps(QList<TrayApp>& apps, const QStringList& hidden)
{
    if (hidden.isEmpty())
        return 0;
    const auto isHidden = [&hidden](const TrayApp& a) { return hidden.contains(a.key()); };
    const auto mid = std::stable_partition(apps.begin(), apps.end(), [&isHidden](const TrayApp& a) { return !isHidden(a); });
    return static_cast<int>(apps.end() - mid);
}

int dropGoneTrayApps(QList<TrayApp>& apps, const QStringList& gone, QList<TrayApp>* removed)
{
    if (gone.isEmpty())
        return 0;
    const auto mid = std::stable_partition(apps.begin(), apps.end(), [&gone](const TrayApp& a) { return !gone.contains(a.key()); });
    const int n = static_cast<int>(apps.end() - mid);
    if (removed)
        removed->append(QList<TrayApp>(mid, apps.end()));
    apps.erase(mid, apps.end());
    return n;
}

QStringList trayReport(bool showAll)
{
    QList<TrayGroup> groups = collect(showAll);
    std::sort(groups.begin(), groups.end(), [](const TrayGroup& a, const TrayGroup& b) {
        if (a.why.isEmpty() != b.why.isEmpty())
            return a.why.isEmpty();
        return QFileInfo(a.exe).fileName().compare(QFileInfo(b.exe).fileName(), Qt::CaseInsensitive) < 0;
    });
    QStringList out;
    for (const TrayGroup& g : std::as_const(groups))
        out << QStringLiteral("%1 | running=%2 | promoted=%3 | records=%4 | tip=\"%5\" | %6 | %7")
                   .arg(g.why.isEmpty() ? QStringLiteral("SHOW") : QStringLiteral("hide"), g.running ? QStringLiteral("yes") : QStringLiteral("no"),
                        g.promoted < 0 ? QStringLiteral("-") : QString::number(g.promoted), QString::number(g.count), g.tip,
                        g.exe, g.why.isEmpty() ? (g.proc.aumid.isEmpty() ? QString() : QStringLiteral("aumid=") + g.proc.aumid) : g.why);
    return out;
}
