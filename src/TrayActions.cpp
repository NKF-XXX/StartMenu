#include "TrayActions.h"
#include "TrayHost.h"
#include "TrayIcons.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>

namespace
{
    struct ProcInfo
    {
        quint32 pid = 0;
        QString name; // имя exe, нижний регистр
    };

    QList<ProcInfo> processesNamed(const QSet<QString>& names)
    {
        QList<ProcInfo> out;
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return out;
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        {
            const QString n = QString::fromWCharArray(pe.szExeFile).toLower();
            if (names.contains(n))
                out.append({pe.th32ProcessID, n});
        }
        CloseHandle(snap);
        return out;
    }

    QString imagePath(quint32 pid, DWORD* err)
    {
        *err = 0;
        HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!ph)
        {
            *err = GetLastError();
            return {};
        }
        wchar_t buf[1024] = {};
        DWORD n = 1024;
        QString out;
        if (QueryFullProcessImageNameW(ph, 0, buf, &n))
            out = QString::fromWCharArray(buf, static_cast<int>(n));
        else
            *err = GetLastError();
        CloseHandle(ph);
        return out;
    }

    struct TokenInfo
    {
        bool ok = false;
        DWORD err = 0;
        quint32 rid = 0;
        int elevated = -1;
        int elevationType = 0; // TOKEN_ELEVATION_TYPE: 1 — обычный, 2 — полный, 3 — урезанный
        QString user;
    };

    TokenInfo tokenOf(HANDLE process)
    {
        TokenInfo ti;
        HANDLE tok = nullptr;
        if (!OpenProcessToken(process, TOKEN_QUERY, &tok))
        {
            ti.err = GetLastError();
            return ti;
        }
        ti.ok = true;
        BYTE buf[512] = {};
        DWORD len = 0;
        if (GetTokenInformation(tok, TokenIntegrityLevel, buf, sizeof(buf), &len))
        {
            const auto* tml = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buf);
            const UCHAR cnt = *GetSidSubAuthorityCount(tml->Label.Sid);
            ti.rid = cnt ? *GetSidSubAuthority(tml->Label.Sid, cnt - 1u) : 0;
        }
        TOKEN_ELEVATION el = {};
        if (GetTokenInformation(tok, TokenElevation, &el, sizeof(el), &len))
            ti.elevated = el.TokenIsElevated ? 1 : 0;
        TOKEN_ELEVATION_TYPE et = {};
        if (GetTokenInformation(tok, TokenElevationType, &et, sizeof(et), &len))
            ti.elevationType = static_cast<int>(et);
        if (GetTokenInformation(tok, TokenUser, buf, sizeof(buf), &len))
        {
            const auto* tu = reinterpret_cast<const TOKEN_USER*>(buf);
            wchar_t name[256] = {}, dom[256] = {};
            DWORD nl = 256, dl = 256;
            SID_NAME_USE use = {};
            if (LookupAccountSidW(nullptr, tu->User.Sid, name, &nl, dom, &dl, &use))
                ti.user = QString::fromWCharArray(dom) + QLatin1Char('\\') + QString::fromWCharArray(name);
        }
        CloseHandle(tok);
        return ti;
    }

    quint32 ownRid()
    {
        static const quint32 rid = tokenOf(GetCurrentProcess()).rid;
        return rid;
    }

    struct WinRow
    {
        HWND h = nullptr;
        QString kind; // top — верхнего уровня, msg — окно-сообщение, thr — найдено только перебором потока
        DWORD tid = 0;
    };

    // Все окна процесса: верхнего уровня (и скрытые), окна-сообщения и окна потоков. msgTotal — сколько окон-сообщений в системе,
    // msgIndex — порядковый номер первого окна-сообщения процесса в переборе (для проверки ограничения в TrayHost::broadcast).
    QList<WinRow> windowsOf(quint32 pid, int* msgTotal = nullptr, int* msgIndex = nullptr)
    {
        QList<WinRow> rows;
        QSet<HWND> seen;
        struct Ctx
        {
            quint32 pid;
            QList<WinRow>* rows;
            QSet<HWND>* seen;
        } ctx{pid, &rows, &seen};
        EnumWindows(
            [](HWND h, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<Ctx*>(lp);
                DWORD p = 0;
                const DWORD tid = GetWindowThreadProcessId(h, &p);
                if (p == c->pid && !c->seen->contains(h))
                {
                    c->seen->insert(h);
                    c->rows->append({h, QStringLiteral("top"), tid});
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&ctx));
        int total = 0, first = -1;
        for (HWND h = nullptr; (h = FindWindowExW(HWND_MESSAGE, h, nullptr, nullptr)) != nullptr; ++total)
        {
            DWORD p = 0;
            const DWORD tid = GetWindowThreadProcessId(h, &p);
            if (p != pid)
                continue;
            if (first < 0)
                first = total;
            if (!seen.contains(h))
            {
                seen.insert(h);
                rows.append({h, QStringLiteral("msg"), tid});
            }
        }
        if (msgTotal)
            *msgTotal = total;
        if (msgIndex)
            *msgIndex = first;
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap != INVALID_HANDLE_VALUE)
        {
            THREADENTRY32 te = {};
            te.dwSize = sizeof(te);
            for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
            {
                if (te.th32OwnerProcessID != pid)
                    continue;
                EnumThreadWindows(
                    te.th32ThreadID,
                    [](HWND h, LPARAM lp) -> BOOL {
                        auto* c = reinterpret_cast<Ctx*>(lp);
                        if (!c->seen->contains(h))
                        {
                            c->seen->insert(h);
                            c->rows->append({h, QStringLiteral("thr"), GetWindowThreadProcessId(h, nullptr)});
                        }
                        return TRUE;
                    },
                    reinterpret_cast<LPARAM>(&ctx));
            }
            CloseHandle(snap);
        }
        return rows;
    }

    UINT taskbarCreatedMsg()
    {
        static const UINT m = RegisterWindowMessageW(L"TaskbarCreated");
        return m;
    }

    QList<QPair<QString, QString>> dosDevices()
    {
        QList<QPair<QString, QString>> out;
        const DWORD drives = GetLogicalDrives();
        for (int k = 0; k < 26; ++k)
        {
            if (!(drives & (1u << k)))
                continue;
            const wchar_t name[3] = {static_cast<wchar_t>(L'A' + k), L':', 0};
            wchar_t target[1024] = {};
            if (QueryDosDeviceW(name, target, 1024))
                out.append({QString::fromWCharArray(name), QString::fromWCharArray(target)});
        }
        return out;
    }

    // Цель есть на этом компьютере: файл или приложение из shell:AppsFolder
    bool targetExists(const QString& t)
    {
        if (!t.startsWith(QLatin1String("shell:"), Qt::CaseInsensitive))
            return QFileInfo::exists(t);
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // в консольных режимах COM ещё не поднят
        IUnknown* item = nullptr;
        const bool ok = SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<const wchar_t*>(t.utf16()), nullptr, IID_PPV_ARGS(&item))) && item;
        if (item)
            item->Release();
        if (SUCCEEDED(co))
            CoUninitialize();
        return ok;
    }
}

namespace TrayActions
{
    QString integrityName(quint32 rid)
    {
        if (rid >= SECURITY_MANDATORY_PROTECTED_PROCESS_RID)
            return QStringLiteral("protected");
        if (rid >= SECURITY_MANDATORY_SYSTEM_RID)
            return QStringLiteral("system");
        if (rid >= SECURITY_MANDATORY_HIGH_RID)
            return QStringLiteral("high");
        if (rid >= SECURITY_MANDATORY_MEDIUM_PLUS_RID)
            return QStringLiteral("medium+");
        if (rid >= SECURITY_MANDATORY_MEDIUM_RID)
            return QStringLiteral("medium");
        if (rid >= SECURITY_MANDATORY_LOW_RID)
            return QStringLiteral("low");
        return QStringLiteral("untrusted");
    }

    bool uipiBlocks(quint32 ourRid, quint32 targetRid)
    {
        return targetRid > ourRid;
    }

    bool isAppWindow(quint32 style, quint32 exStyle, bool hasTitle, bool owned, bool visible)
    {
        if ((exStyle & WS_EX_TOOLWINDOW) || (style & WS_CHILD))
            return false;
        if (visible)
            return true;
        // Скрытое главное окно приложения, свёрнутого в трей: без владельца, с заголовком, с рамкой или системным меню
        return !owned && hasTitle && (style & (WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX)) != 0;
    }

    bool exeHasAppWindow(const QString& exePath)
    {
        const QString name = QFileInfo(exePath).fileName().toLower();
        if (name.isEmpty())
            return false;
        QSet<quint32> pids;
        for (const ProcInfo& p : processesNamed({name}))
            pids.insert(p.pid);
        if (pids.isEmpty())
            return false;
        struct Ctx
        {
            QSet<quint32>* pids;
            bool found;
        } ctx{&pids, false};
        EnumWindows(
            [](HWND h, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<Ctx*>(lp);
                DWORD p = 0;
                GetWindowThreadProcessId(h, &p);
                if (!c->pids->contains(p))
                    return TRUE;
                const bool hasTitle = GetWindowTextLengthW(h) > 0;
                if (!isAppWindow(static_cast<quint32>(GetWindowLongPtrW(h, GWL_STYLE)), static_cast<quint32>(GetWindowLongPtrW(h, GWL_EXSTYLE)), hasTitle,
                                 GetWindow(h, GW_OWNER) != nullptr, IsWindowVisible(h) != FALSE))
                    return TRUE;
                c->found = true;
                return FALSE;
            },
            reinterpret_cast<LPARAM>(&ctx));
        return ctx.found;
    }

    bool leftClickShowsMenu(const TrayApp& a)
    {
        if (a.native || a.ours || !a.running)
            return false;
        const bool hasKnown = !knownActions(a.exe).isEmpty();
        // pid = 0: процесс есть, но открыть его нельзя (чужие права) — повторный запуск от нас окна не покажет
        const bool noWindow = a.pid == 0 || !exeHasAppWindow(a.exe);
        return chooseTrayLeftClick(false, hasKnown, noWindow) == LeftClick::Menu;
    }

    QString ntToDosPath(const QString& ntPath, const QList<QPair<QString, QString>>& devices)
    {
        for (const auto& d : devices)
            if (!d.second.isEmpty() && ntPath.size() > d.second.size() && ntPath.startsWith(d.second, Qt::CaseInsensitive)
                && ntPath.at(d.second.size()) == QLatin1Char('\\'))
                return d.first + ntPath.mid(d.second.size());
        return {};
    }

    QString processImagePath(quint32 pid)
    {
        DWORD err = 0;
        const QString direct = imagePath(pid, &err);
        if (!direct.isEmpty())
            return direct;
        struct ProcessIdInfo // SYSTEM_PROCESS_ID_INFORMATION
        {
            HANDLE pid;
            UNICODE_STRING name;
        };
        using NtQuery = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
        static const NtQuery ntQuery = reinterpret_cast<NtQuery>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
        if (!ntQuery)
            return {};
        wchar_t buf[1024] = {};
        ProcessIdInfo info = {};
        info.pid = reinterpret_cast<HANDLE>(static_cast<quintptr>(pid));
        info.name.Buffer = buf;
        info.name.MaximumLength = static_cast<USHORT>(sizeof(buf) - sizeof(wchar_t));
        if (ntQuery(88 /* SystemProcessIdInformation */, &info, sizeof(info), nullptr) != 0 || !info.name.Length)
            return {};
        static const QList<QPair<QString, QString>> devices = dosDevices();
        return ntToDosPath(QString::fromWCharArray(buf, info.name.Length / 2), devices);
    }

    QStringList diag(const QStringList& exeNames, bool probe)
    {
        QStringList out;
        QSet<QString> names;
        for (const QString& n : exeNames)
            names.insert(n.toLower());
        out << QStringLiteral("# наш процесс: pid=%1 целостность=%2 (0x%3); TaskbarCreated=0x%4")
                   .arg(GetCurrentProcessId())
                   .arg(integrityName(ownRid()))
                   .arg(ownRid(), 0, 16)
                   .arg(taskbarCreatedMsg(), 0, 16);
        const HWND first = FindWindowW(L"Shell_TrayWnd", nullptr);
        DWORD trayPid = 0;
        GetWindowThreadProcessId(first, &trayPid);
        DWORD e = 0;
        out << QStringLiteral("# FindWindow(Shell_TrayWnd)=0x%1 pid=%2 %3").arg(reinterpret_cast<quintptr>(first), 0, 16).arg(trayPid).arg(QFileInfo(imagePath(trayPid, &e)).fileName());
        QHash<QString, QList<quint32>> regUids; // имя exe -> UID значков из реестра NotifyIconSettings
        HKEY root = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0, KEY_READ, &root) == ERROR_SUCCESS)
        {
            for (DWORD k = 0;; ++k)
            {
                wchar_t sub[256] = {};
                DWORD len = 256;
                const LONG r = RegEnumKeyExW(root, k, sub, &len, nullptr, nullptr, nullptr, nullptr);
                if (r == ERROR_NO_MORE_ITEMS)
                    break;
                if (r != ERROR_SUCCESS)
                    continue;
                wchar_t path[1024] = {};
                DWORD cb = sizeof(path), uid = 0, cbu = sizeof(uid);
                if (RegGetValueW(root, sub, L"ExecutablePath", RRF_RT_REG_SZ, nullptr, path, &cb) != ERROR_SUCCESS)
                    continue;
                const QString exe = QFileInfo(QString::fromWCharArray(path)).fileName().toLower();
                const bool hasUid = RegGetValueW(root, sub, L"UID", RRF_RT_REG_DWORD, nullptr, &uid, &cbu) == ERROR_SUCCESS;
                if (names.contains(exe) && hasUid && !regUids[exe].contains(uid))
                    regUids[exe].append(uid);
                if (names.contains(exe))
                    out << QStringLiteral("# реестр: %1 UID=%2 путь=%3").arg(exe, hasUid ? QString::number(uid) : QStringLiteral("-"), QString::fromWCharArray(path));
            }
            RegCloseKey(root);
        }
        RECT trc = {};
        GetWindowRect(first, &trc);
        RECT erc = {};
        GetWindowRect(reinterpret_cast<HWND>(TrayHost::explorerTrayWnd()), &erc);
        out << QStringLiteral("# прямоугольник Shell_TrayWnd: (%1,%2 %3x%4); Explorer: (%5,%6 %7x%8)")
                   .arg(trc.left).arg(trc.top).arg(trc.right - trc.left).arg(trc.bottom - trc.top)
                   .arg(erc.left).arg(erc.top).arg(erc.right - erc.left).arg(erc.bottom - erc.top);
        const QList<ProcInfo> procs = processesNamed(names);
        QSet<QString> found;
        for (const ProcInfo& p : procs)
            found.insert(p.name);
        for (const QString& n : std::as_const(names))
            if (!found.contains(n))
                out << QStringLiteral("== %1: процесс не запущен").arg(n);
        for (const QString& n : std::as_const(names))
            for (const Action& act : knownActions(n))
                out << QStringLiteral("# известное действие для %1: «%2» -> %3").arg(n, act.title, act.target);
        for (const ProcInfo& p : procs)
        {
            DWORD sess = 0;
            const QString sessText = ProcessIdToSessionId(p.pid, &sess) ? QString::number(sess) : QStringLiteral("?(ошибка %1)").arg(GetLastError());
            DWORD perr = 0;
            const QString path = imagePath(p.pid, &perr);
            QString tok;
            HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid);
            quint32 rid = 0;
            if (!ph)
                tok = QStringLiteral("OpenProcess: ошибка %1").arg(GetLastError());
            else
            {
                const TokenInfo ti = tokenOf(ph);
                CloseHandle(ph);
                if (!ti.ok)
                    tok = QStringLiteral("OpenProcessToken: ошибка %1").arg(ti.err);
                else
                {
                    rid = ti.rid;
                    tok = QStringLiteral("целостность=%1 (0x%2) elevated=%3 elevationType=%4 user=%5")
                              .arg(integrityName(ti.rid))
                              .arg(ti.rid, 0, 16)
                              .arg(ti.elevated)
                              .arg(ti.elevationType)
                              .arg(ti.user);
                }
            }
            int msgTotal = 0, msgIndex = -1;
            const QList<WinRow> wins = windowsOf(p.pid, &msgTotal, &msgIndex);
            out << QStringLiteral("== %1 pid=%2 сессия=%3 путь=%4 | %5 | окон=%6; окон-сообщений в системе=%7, первое окно-сообщение процесса на позиции %8")
                       .arg(p.name)
                       .arg(p.pid)
                       .arg(sessText)
                       .arg(path.isEmpty() ? QStringLiteral("(OpenProcess: ошибка %1; NtQuerySystemInformation: %2)").arg(perr).arg(processImagePath(p.pid)) : path)
                       .arg(tok)
                       .arg(wins.size())
                       .arg(msgTotal)
                       .arg(msgIndex);
            for (const WinRow& w : wins)
            {
                wchar_t cls[256] = {}, title[256] = {};
                GetClassNameW(w.h, cls, 256);
                GetWindowTextW(w.h, title, 256);
                QString line = QStringLiteral("   %1 0x%2 tid=%3 class=\"%4\" title=\"%5\" visible=%6 style=0x%7 ex=0x%8")
                                   .arg(w.kind)
                                   .arg(reinterpret_cast<quintptr>(w.h), 0, 16)
                                   .arg(w.tid)
                                   .arg(QString::fromWCharArray(cls), QString::fromWCharArray(title).left(60))
                                   .arg(int(IsWindowVisible(w.h) != FALSE))
                                   .arg(static_cast<quint32>(GetWindowLongPtrW(w.h, GWL_STYLE)), 0, 16)
                                   .arg(static_cast<quint32>(GetWindowLongPtrW(w.h, GWL_EXSTYLE)), 0, 16);
                // Знает ли значок тот, кто сейчас Shell_TrayWnd (UID берём из записей реестра этого exe)
                for (const quint32 uid : regUids.value(p.name))
                {
                    NOTIFYICONIDENTIFIER nii = {sizeof(nii)};
                    nii.hWnd = w.h;
                    nii.uID = uid;
                    RECT rc = {};
                    if (SUCCEEDED(Shell_NotifyIconGetRect(&nii, &rc)))
                        line += QStringLiteral(" | GetRect(uid=%1)=(%2,%3 %4x%5)").arg(uid).arg(rc.left).arg(rc.top).arg(rc.right - rc.left).arg(rc.bottom - rc.top);
                }
                if (probe)
                {
                    DWORD_PTR res = 0;
                    SetLastError(0);
                    const LRESULT ok = SendMessageTimeoutW(w.h, taskbarCreatedMsg(), 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 300, &res);
                    const DWORD err = GetLastError();
                    line += ok ? QStringLiteral(" | TaskbarCreated: доставлено, ответ=%1").arg(static_cast<qulonglong>(res))
                               : QStringLiteral(" | TaskbarCreated: НЕ доставлено, ошибка %1%2")
                                     .arg(err)
                                     .arg(err == ERROR_ACCESS_DENIED ? QStringLiteral(" (UIPI)") : (err == ERROR_TIMEOUT ? QStringLiteral(" (таймаут)") : QString()));
                }
                out << line;
            }
            if (rid && uipiBlocks(ownRid(), rid))
                out << QStringLiteral("   ! уровень процесса выше нашего: без ChangeWindowMessageFilterEx у него наши сообщения режет UIPI");
        }
        return out;
    }

    QList<Action> knownActionsFor(const QString& exeName, const QString& programFiles, const std::function<bool(const QString&)>& exists)
    {
        QList<Action> out;
        const auto add = [&](const QString& title, const QStringList& targets) {
            for (const QString& t : targets)
                if (exists(t))
                {
                    out.append({title, t});
                    return;
                }
        };
        const QString pf = QDir::toNativeSeparators(programFiles);
        if (exeName == QLatin1String("nvcontainer.exe") || exeName == QLatin1String("nvdisplay.container.exe"))
            // Названия продуктов не переводим. «Настройки NVIDIA»: у Windows ЛКМ по значку открывает NVIDIA App. Панель управления NVIDIA (Store) — только если установлена
            add(QStringLiteral("NVIDIA App"), {QStringLiteral("shell:AppsFolder\\com.nvidia.nvapp"), pf + QStringLiteral("\\NVIDIA Corporation\\NVIDIA App\\CEF\\NVIDIA App.exe")});
        else if (exeName == QLatin1String("radeonsoftware.exe"))
            add(QStringLiteral("AMD Software"), {QStringLiteral("shell:AppsFolder\\CNEventWindowClass"), pf + QStringLiteral("\\AMD\\CNext\\CNext\\RadeonSoftware.exe")});
        else if (exeName == QLatin1String("gcc.exe"))
            add(QStringLiteral("GIGABYTE Control Center"), {pf + QStringLiteral("\\GIGABYTE\\Control Center\\LaunchGCC.exe")});
        return out;
    }

    QList<Action> knownActions(const QString& exePath)
    {
        const QString name = QFileInfo(exePath).fileName().toLower();
        if (name.isEmpty())
            return {};
        static QHash<QString, QList<Action>> cache; // наличие целей проверяем один раз за запуск
        const auto f = cache.constFind(name);
        if (f != cache.cend())
            return *f;
        wchar_t pf[MAX_PATH] = {};
        GetEnvironmentVariableW(L"ProgramW6432", pf, MAX_PATH);
        if (!pf[0])
            GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
        const QList<Action> acts = knownActionsFor(name, QString::fromWCharArray(pf), targetExists);
        cache.insert(name, acts);
        return acts;
    }

    LeftClick chooseTrayLeftClick(bool hasWindow, bool hasKnown, bool runningWithoutAppWindow)
    {
        if (hasWindow)
            return LeftClick::Window;
        if (hasKnown)
            return LeftClick::Known;
        return runningWithoutAppWindow ? LeftClick::Menu : LeftClick::Launch;
    }
}
