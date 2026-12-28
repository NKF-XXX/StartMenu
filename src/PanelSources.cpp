#include "PanelSources.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QStandardPaths>
#include <vector>

#include <windows.h>
#include <appmodel.h>
#include <dwmapi.h>
#include <objbase.h>
#include <psapi.h>
#include <shobjidl.h>

namespace
{
    QByteArray regBinary(HKEY root, const QString& path, const wchar_t* name)
    {
        DWORD n = 0;
        const std::wstring p = path.toStdWString();
        if (RegGetValueW(root, p.c_str(), name, RRF_RT_REG_BINARY, nullptr, nullptr, &n) != ERROR_SUCCESS || n == 0 || n > 65536)
            return {};
        QByteArray out(static_cast<int>(n), 0);
        if (RegGetValueW(root, p.c_str(), name, RRF_RT_REG_BINARY, nullptr, out.data(), &n) != ERROR_SUCCESS)
            return {};
        out.resize(static_cast<int>(n));
        return out;
    }

    void sendKeys(const std::vector<INPUT>& in) { SendInput(static_cast<UINT>(in.size()), const_cast<INPUT*>(in.data()), sizeof(INPUT)); }
    INPUT key(WORD vk, bool up, bool ext)
    {
        INPUT i = {};
        i.type = INPUT_KEYBOARD;
        i.ki.wVk = vk;
        i.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (ext ? KEYEVENTF_EXTENDEDKEY : 0);
        return i;
    }
    void chord(WORD vk, bool ext, int times)
    {
        std::vector<INPUT> in{key(VK_CONTROL, false, false), key(VK_LWIN, false, true)};
        for (int i = 0; i < times; ++i)
        {
            in.push_back(key(vk, false, ext));
            in.push_back(key(vk, true, ext));
        }
        in.push_back(key(VK_LWIN, true, true));
        in.push_back(key(VK_CONTROL, true, false));
        sendKeys(in);
    }
}

// ---------- рабочие столы ----------

QList<QByteArray> Desktops::parseIds(const QByteArray& raw)
{
    QList<QByteArray> out;
    for (int i = 0; i + 16 <= raw.size(); i += 16)
        out.append(raw.mid(i, 16));
    return out;
}

Desktops::Info Desktops::make(const QByteArray& ids, const QByteArray& current)
{
    Info f;
    const QList<QByteArray> l = parseIds(ids);
    f.count = qMax(1, static_cast<int>(l.size()));
    f.current = qMax(0, static_cast<int>(l.indexOf(current)));
    f.busy = QList<bool>(f.count, false);
    return f;
}

int Desktops::hops(int from, int to, int count)
{
    return from < 0 || to < 0 || from >= count || to >= count ? 0 : to - from;
}

int Desktops::wheelTarget(int current, int count, int steps)
{
    return qBound(0, current - steps, qMax(0, count - 1));
}

Desktops::Info Desktops::read()
{
    const QString base = QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\");
    const QByteArray ids = regBinary(HKEY_CURRENT_USER, base + QStringLiteral("VirtualDesktops"), L"VirtualDesktopIDs");
    QByteArray cur = regBinary(HKEY_CURRENT_USER, base + QStringLiteral("VirtualDesktops"), L"CurrentVirtualDesktop");
    if (cur.isEmpty()) // Windows 10 и ранние 11 держат текущий стол у сеанса
    {
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        cur = regBinary(HKEY_CURRENT_USER, base + QStringLiteral("SessionInfo\\%1\\VirtualDesktops").arg(session), L"CurrentVirtualDesktop");
    }
    Info f = make(ids, cur);
    const QList<QByteArray> list = parseIds(ids);

    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IVirtualDesktopManager* vdm = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&vdm))) && vdm)
    {
        struct Ctx { IVirtualDesktopManager* vdm; const QList<QByteArray>* list; Info* f; } ctx{vdm, &list, &f};
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            Ctx& c = *reinterpret_cast<Ctx*>(lp);
            const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
            const bool app = (ex & WS_EX_APPWINDOW) != 0;
            if (!IsWindowVisible(h) || (((ex & WS_EX_TOOLWINDOW) || GetWindow(h, GW_OWNER)) && !app) || GetWindowTextLengthW(h) <= 0)
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            wchar_t cls[32] = {};
            GetClassNameW(h, cls, 32);
            if (pid == GetCurrentProcessId() || wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0)
                return TRUE;
            GUID g = {};
            if (FAILED(c.vdm->GetWindowDesktopId(h, &g)) || g == GUID_NULL)
                return TRUE;
            const int at = c.list->isEmpty() ? 0 : static_cast<int>(c.list->indexOf(QByteArray(reinterpret_cast<const char*>(&g), 16)));
            if (at < 0 || at >= c.f->busy.size())
                return TRUE;
            DWORD cloaked = 0; // на текущем столе скрытое DWM окно — «спящее» приложение, человек его не видит
            if (at == c.f->current && SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
                return TRUE;
            c.f->busy[at] = true;
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        vdm->Release();
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    return f;
}

void Desktops::press(int hops)
{
    if (hops != 0)
        chord(hops > 0 ? VK_RIGHT : VK_LEFT, true, qMin(qAbs(hops), 32));
}

void Desktops::createNew() { chord('D', false, 1); }

// ---------- приватность ----------

QString Privacy::pathOfKey(const QString& key)
{
    QString s = key;
    return s.replace(QLatin1Char('#'), QLatin1Char('\\'));
}

bool Privacy::active(quint64 start, quint64 stop, quint64 procStart)
{
    return stop == 0 && start != 0 && procStart != 0 && start >= procStart;
}

namespace
{
    struct Rec
    {
        QString id;            // путь exe или имя семейства пакета
        bool packaged = false;
        quint64 start = 0;
    };

    quint64 regQword(HKEY k, const wchar_t* name, bool* ok)
    {
        quint64 v = 0;
        DWORD n = sizeof(v);
        *ok = RegGetValueW(k, nullptr, name, RRF_RT_REG_QWORD, nullptr, &v, &n) == ERROR_SUCCESS;
        return v;
    }

    // Записи без времени окончания
    QList<Rec> openRecords(const wchar_t* what)
    {
        QList<Rec> out;
        const std::wstring base = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + what;
        for (const bool packaged : {true, false})
        {
            HKEY root = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, (packaged ? base : base + L"\\NonPackaged").c_str(), 0, KEY_READ, &root) != ERROR_SUCCESS)
                continue;
            wchar_t name[512];
            for (DWORD i = 0;; ++i)
            {
                DWORD n = 512;
                const LSTATUS st = RegEnumKeyExW(root, i, name, &n, nullptr, nullptr, nullptr, nullptr);
                if (st == ERROR_MORE_DATA)
                    continue;
                if (st != ERROR_SUCCESS)
                    break;
                if (packaged && wcscmp(name, L"NonPackaged") == 0)
                    continue;
                HKEY sub = nullptr;
                if (RegOpenKeyExW(root, name, 0, KEY_READ, &sub) != ERROR_SUCCESS)
                    continue;
                bool okA = false, okB = false;
                const quint64 start = regQword(sub, L"LastUsedTimeStart", &okA), stop = regQword(sub, L"LastUsedTimeStop", &okB);
                RegCloseKey(sub);
                if (okA && okB && stop == 0 && start != 0)
                    out.append({packaged ? QString::fromWCharArray(name) : Privacy::pathOfKey(QString::fromWCharArray(name)), packaged, start});
            }
            RegCloseKey(root);
        }
        return out;
    }

    struct Proc
    {
        QString exe;
        quint64 start = 0;     // самый ранний процесс этого exe
    };
}

Privacy::Use Privacy::read()
{
    Use u;
    const QList<Rec> recs[2] = {openRecords(L"microphone"), openRecords(L"webcam")};
    if (recs[0].isEmpty() && recs[1].isEmpty())
        return u;
    QHash<QString, Proc> procs; // путь exe и семейство пакета в нижнем регистре
    std::vector<DWORD> pids(4096);
    DWORD got = 0;
    if (!EnumProcesses(pids.data(), static_cast<DWORD>(pids.size() * sizeof(DWORD)), &got))
        return u;
    for (DWORD i = 0; i < got / sizeof(DWORD); ++i)
    {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[i]);
        if (!h)
            continue;
        wchar_t path[1024];
        DWORD n = 1024;
        FILETIME c = {}, e = {}, k = {}, us = {};
        if (QueryFullProcessImageNameW(h, 0, path, &n) && GetProcessTimes(h, &c, &e, &k, &us))
        {
            const quint64 t = (quint64(c.dwHighDateTime) << 32) | c.dwLowDateTime;
            const QString exe = QString::fromWCharArray(path, static_cast<int>(n));
            wchar_t fam[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1] = {};
            UINT32 fn = PACKAGE_FAMILY_NAME_MAX_LENGTH + 1;
            QStringList keys{exe.toLower()};
            if (GetPackageFamilyName(h, &fn, fam) == ERROR_SUCCESS)
                keys << QString::fromWCharArray(fam).toLower();
            for (const QString& kk : std::as_const(keys))
            {
                Proc& p = procs[kk];
                if (p.start == 0 || t < p.start)
                    p = {exe, t};
            }
        }
        CloseHandle(h);
    }
    const QString ours = QFileInfo(QCoreApplication::applicationFilePath()).fileName(); // виджет микрофона сам меряет уровень
    for (int w = 0; w < 2; ++w)
        for (const Rec& r : recs[w])
        {
            const Proc p = procs.value(r.id.toLower());
            if (!active(r.start, 0, p.start) || QFileInfo(p.exe).fileName().compare(ours, Qt::CaseInsensitive) == 0)
                continue;
            QStringList& l = w == 0 ? u.mic : u.cam;
            if (!l.contains(p.exe, Qt::CaseInsensitive))
                l.append(p.exe);
        }
    return u;
}

// ---------- погода ----------

QString WeatherCache::temperature(const QJsonObject& file, qint64 nowSecs)
{
    if (!file.value(QLatin1String("enabled")).toBool())
        return {};
    const QJsonObject c = file.value(QLatin1String("cache")).toObject();
    const QJsonValue t = c.value(QLatin1String("temp"));
    const qint64 at = static_cast<qint64>(c.value(QLatin1String("savedAt")).toDouble());
    if (!t.isDouble() || qAbs(t.toDouble()) > 100 || at <= 0 || nowSecs - at > FreshSecs || at - nowSecs > FreshSecs)
        return {};
    const int v = qRound(t.toDouble());
    return (v < 0 ? QString(QChar(0x2212)) : QString()) + QString::number(qAbs(v)) + QChar(0x00B0);
}

QString WeatherCache::read()
{
    QFile f(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/weather.json"));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return temperature(QJsonDocument::fromJson(f.readAll()).object(), QDateTime::currentSecsSinceEpoch());
}
