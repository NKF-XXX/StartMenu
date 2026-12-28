#include "PlayBox.h"
#include "AppAudio.h"

#include <windows.h>
#include <appmodel.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>
#include <QDir>
#include <QRegularExpression>
#include <algorithm>
#include <functional>

namespace
{
    bool g_testOn = false;
    QList<AppAudio::Session> g_test;

    template <class T>
    struct Com
    {
        T* p = nullptr;
        ~Com() { if (p) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() { return p; }
    };

    struct Proc
    {
        quint32 parent = 0;
        QString name;
    };

    QHash<quint32, Proc> processes()
    {
        QHash<quint32, Proc> out;
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return out;
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
            out.insert(pe.th32ProcessID, Proc{pe.th32ParentProcessID, QString::fromWCharArray(pe.szExeFile).toLower()});
        CloseHandle(snap);
        return out;
    }

    quint64 startedAt(quint32 pid) // 0 — не узнали
    {
        const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h)
            return 0;
        FILETIME c = {}, e = {}, k = {}, u = {};
        const BOOL ok = GetProcessTimes(h, &c, &e, &k, &u);
        CloseHandle(h);
        return ok ? (quint64(c.dwHighDateTime) << 32) | c.dwLowDateTime : 0;
    }

    // Проводник запускает почти всё: по нему родство не считаем
    bool isRootProcess(const QString& name)
    {
        for (const char* n : {"explorer.exe", "svchost.exe", "services.exe", "wininit.exe", "winlogon.exe", "userinit.exe", "sihost.exe"})
            if (name == QLatin1String(n))
                return true;
        return false;
    }

    QList<quint32> chainOf(quint32 pid, const QHash<quint32, Proc>& procs)
    {
        QList<quint32> out{pid};
        quint64 born = startedAt(pid);
        while (out.size() < 12)
        {
            const auto it = procs.constFind(out.last());
            if (it == procs.cend() || it->parent == 0 || out.contains(it->parent))
                break;
            const auto par = procs.constFind(it->parent);
            if (par == procs.cend() || isRootProcess(par->name))
                break;
            const quint64 pb = startedAt(it->parent);
            if (born && pb && pb > born)
                break; // родитель давно закрылся, его номер достался другому процессу
            out.append(it->parent);
            born = pb;
        }
        return out;
    }

    void describe(AppAudio::Session& s)
    {
        const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, s.pid);
        if (!h)
            return;
        wchar_t buf[1024] = {};
        DWORD n = 1024;
        if (QueryFullProcessImageNameW(h, 0, buf, &n))
            s.exe = QString::fromWCharArray(buf, int(n));
        wchar_t fam[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1] = {};
        UINT32 len = PACKAGE_FAMILY_NAME_MAX_LENGTH + 1;
        if (GetPackageFamilyName(h, &len, fam) == ERROR_SUCCESS)
            s.family = QString::fromWCharArray(fam);
        CloseHandle(h);
    }

    // Все сессии всех включённых устройств вывода: программу могли направить не на устройство по умолчанию.
    // onlyMuted — остальные пропускаем до дорогих запросов о процессах
    void forEach(bool onlyMuted, const std::function<void(const AppAudio::Session&, ISimpleAudioVolume*)>& f)
    {
        Com<IMMDeviceEnumerator> en;
        Com<IMMDeviceCollection> devs;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))
            || FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devs)))
            return;
        QHash<quint32, Proc> procs;
        UINT count = 0;
        devs->GetCount(&count);
        for (UINT d = 0; d < count; ++d)
        {
            Com<IMMDevice> dev;
            Com<IAudioSessionManager2> mgr;
            Com<IAudioSessionEnumerator> list;
            if (FAILED(devs->Item(d, &dev)) || FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr)))
                || FAILED(mgr->GetSessionEnumerator(&list)))
                continue;
            int n = 0;
            list->GetCount(&n);
            for (int i = 0; i < n; ++i)
            {
                Com<IAudioSessionControl> ctl;
                Com<IAudioSessionControl2> ctl2;
                Com<ISimpleAudioVolume> vol;
                if (FAILED(list->GetSession(i, &ctl)) || FAILED(ctl->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&ctl2)))
                    || ctl2->IsSystemSoundsSession() == S_OK || FAILED(ctl->QueryInterface(__uuidof(ISimpleAudioVolume), reinterpret_cast<void**>(&vol))))
                    continue;
                AudioSessionState st = AudioSessionStateExpired;
                DWORD pid = 0;
                ctl->GetState(&st);
                ctl2->GetProcessId(&pid);
                if (st == AudioSessionStateExpired || pid == 0)
                    continue;
                BOOL m = FALSE;
                vol->GetMute(&m);
                if (onlyMuted && !m)
                    continue;
                AppAudio::Session s;
                s.pid = pid;
                s.muted = m != FALSE;
                s.active = st == AudioSessionStateActive;
                vol->GetMasterVolume(&s.volume);
                describe(s);
                if (procs.isEmpty())
                    procs = processes();
                s.chain = chainOf(pid, procs);
                f(s, vol.p);
            }
        }
    }

    // Порядок методов важен: первые 19 нам не нужны, но место в таблице занимают
    struct IPolicyFactory : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE skip01() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip02() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip03() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip04() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip05() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip06() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip07() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip08() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip09() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip10() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip11() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip12() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip13() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip14() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip15() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip16() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip17() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip18() = 0;
        virtual HRESULT STDMETHODCALLTYPE skip19() = 0;
        virtual HRESULT STDMETHODCALLTYPE SetPersistedDefaultAudioEndpoint(UINT32 pid, EDataFlow flow, ERole role, HSTRING device) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetPersistedDefaultAudioEndpoint(UINT32 pid, EDataFlow flow, ERole role, HSTRING* device) = 0;
    };

    bool policyFactory(Com<IPolicyFactory>& out)
    {
        static constexpr GUID iids[] = {{0xab3d4648, 0xe242, 0x459f, {0xb0, 0x2f, 0x54, 0x1c, 0x70, 0x30, 0x63, 0x24}},  // Windows 10 21H2 и новее
                                        {0x2a59116d, 0x6c4f, 0x45e0, {0xa7, 0x4f, 0x70, 0x7e, 0x3f, 0xef, 0x92, 0x58}}}; // раньше
        static constexpr wchar_t name[] = L"Windows.Media.Internal.AudioPolicyConfig";
        HSTRING cls = nullptr;
        if (FAILED(WindowsCreateString(name, static_cast<UINT32>(std::size(name) - 1), &cls)))
            return false;
        for (const GUID& iid : iids)
            if (!out.p && FAILED(RoGetActivationFactory(cls, iid, reinterpret_cast<void**>(&out))))
                out.p = nullptr;
        WindowsDeleteString(cls);
        return out.p != nullptr;
    }

    QSet<quint32> pidsOf(const QList<AppAudio::App>& apps)
    {
        QSet<quint32> all;
        for (const AppAudio::App& a : apps)
            all |= a.pids;
        return all;
    }
}

namespace AppAudio
{
QString familyOf(const QString& aumid)
{
    static const QRegularExpression re(QStringLiteral("^([\\w.\\-]+_[a-z0-9]{13})!"), QRegularExpression::CaseInsensitiveOption);
    return re.match(aumid).captured(1);
}

bool owns(const App& app, const Session& s, const QSet<quint32>& allPids)
{
    for (const quint32 p : s.chain)
    {
        if (app.pids.contains(p))
            return true;
        if (allPids.contains(p))
            return false; // звук другой программы из дока, даже если её запустили из этой
    }
    if (!app.family.isEmpty() && app.family.compare(s.family, Qt::CaseInsensitive) == 0)
        return true;
    return !app.exe.isEmpty() && !s.exe.isEmpty()
           && QDir::cleanPath(QDir::fromNativeSeparators(app.exe)).compare(QDir::cleanPath(QDir::fromNativeSeparators(s.exe)), Qt::CaseInsensitive) == 0;
}

Level levelOf(const QList<Session>& own)
{
    Level l;
    l.found = !own.isEmpty();
    l.muted = l.found;
    float idle = 0, live = 0;
    for (const Session& s : own)
    {
        l.active = l.active || s.active;
        l.muted = l.muted && s.muted;
        (s.active ? live : idle) = std::max(s.active ? live : idle, s.volume);
    }
    l.pct = qBound(0, qRound((l.active ? live : idle) * 100), 100);
    return l;
}

int stepped(int pct, int steps, bool fine) { return qBound(0, pct + steps * (fine ? 1 : 5), 100); }

void Link::open(const App& app, const QSet<quint32>& allPids)
{
    close();
    if (g_testOn)
    {
        for (int i = 0; i < g_test.size(); ++i)
            if (owns(app, g_test[i], allPids))
                m_held.append(Held{g_test[i], nullptr, i});
        return;
    }
    forEach(false, [&](const Session& s, ISimpleAudioVolume* vol) {
        if (!owns(app, s, allPids))
            return;
        vol->AddRef();
        m_held.append(Held{s, vol, -1});
    });
}

void Link::close()
{
    for (const Held& h : std::as_const(m_held))
        if (h.vol)
            static_cast<ISimpleAudioVolume*>(h.vol)->Release();
    m_held.clear();
}

Level Link::level() const
{
    QList<Session> own;
    for (const Held& h : m_held)
        own.append(h.s);
    return levelOf(own);
}

void Link::setVolume(int pct)
{
    if (PlayBox::active())
        return;
    const float v = qBound(0, pct, 100) / 100.0f;
    for (Held& h : m_held)
    {
        h.s.volume = v;
        if (h.vol)
            static_cast<ISimpleAudioVolume*>(h.vol)->SetMasterVolume(v, nullptr);
        else if (h.test >= 0 && h.test < g_test.size())
            g_test[h.test].volume = v;
    }
}

void Link::setMuted(bool on)
{
    if (PlayBox::active())
        return;
    for (Held& h : m_held)
    {
        h.s.muted = on;
        if (h.vol)
            static_cast<ISimpleAudioVolume*>(h.vol)->SetMute(on, nullptr);
        else if (h.test >= 0 && h.test < g_test.size())
            g_test[h.test].muted = on;
    }
}

static const QString DevicePrefix = QStringLiteral("\\\\?\\SWD#MMDEVAPI#"), RenderSuffix = QStringLiteral("#{e6327cad-dcec-4949-ae8a-991e976a79d2}");

QString packDevice(const QString& id) { return id.isEmpty() ? QString() : DevicePrefix + id + RenderSuffix; }

QString unpackDevice(const QString& id)
{
    QString s = id;
    if (s.startsWith(DevicePrefix, Qt::CaseInsensitive))
        s.remove(0, DevicePrefix.size());
    if (s.endsWith(RenderSuffix, Qt::CaseInsensitive))
        s.chop(RenderSuffix.size());
    return s;
}

bool routingAvailable()
{
    if (g_testOn)
        return true;
    Com<IPolicyFactory> f;
    return policyFactory(f);
}

QString processOutput(quint32 pid)
{
    Com<IPolicyFactory> f;
    HSTRING h = nullptr;
    if (!policyFactory(f) || FAILED(f->GetPersistedDefaultAudioEndpoint(pid, eRender, eMultimedia, &h)))
        return {};
    UINT32 n = 0;
    const wchar_t* w = WindowsGetStringRawBuffer(h, &n);
    const QString out = unpackDevice(QString::fromWCharArray(w, static_cast<int>(n)));
    WindowsDeleteString(h);
    return out;
}

bool setProcessOutput(quint32 pid, const QString& device)
{
    Com<IPolicyFactory> f;
    if (!policyFactory(f))
        return false;
    const std::wstring w = packDevice(device).toStdWString();
    HSTRING h = nullptr; // пустая строка — «как в системе»
    if (!w.empty() && FAILED(WindowsCreateString(w.c_str(), static_cast<UINT32>(w.size()), &h)))
        return false;
    bool ok = true;
    for (const ERole role : {eMultimedia, eConsole})
        ok = SUCCEEDED(f->SetPersistedDefaultAudioEndpoint(pid, eRender, role, h)) && ok;
    WindowsDeleteString(h);
    return ok;
}

QString Link::output() const
{
    for (const Held& h : m_held)
        if (h.test >= 0 && !h.s.testOut.isEmpty())
            return h.s.testOut;
        else if (h.vol)
            if (const QString d = processOutput(h.s.pid); !d.isEmpty())
                return d;
    return {};
}

bool Link::setOutput(const QString& device)
{
    QSet<quint32> pids; // у браузеров звук в отдельном процессе, у некоторых программ их несколько
    for (const Held& h : m_held)
        if (h.vol)
            pids.insert(h.s.pid);
    bool ok = !pids.isEmpty();
    for (const quint32 pid : std::as_const(pids))
        ok = setProcessOutput(pid, device) && ok;
    return ok;
}

QSet<QString> mutedApps(const QList<App>& apps)
{
    QSet<QString> out;
    const QSet<quint32> all = pidsOf(apps);
    // Метка — только если у программы молчат все сессии, поэтому её незаглушённые сессии тоже нужны; без заглушённых второго обхода нет
    QList<Session> muted;
    if (g_testOn)
        muted = g_test;
    else
        forEach(true, [&muted](const Session& s, ISimpleAudioVolume*) { muted.append(s); });
    if (muted.isEmpty())
        return out;
    QList<Session> list = muted;
    if (!g_testOn)
    {
        list.clear();
        forEach(false, [&list](const Session& s, ISimpleAudioVolume*) { list.append(s); });
    }
    for (const App& a : apps)
    {
        QList<Session> own;
        for (const Session& s : std::as_const(list))
            if (owns(a, s, all))
                own.append(s);
        if (levelOf(own).muted)
            out.insert(a.key);
    }
    return out;
}

void setTestSessions(const QList<Session>& list)
{
    g_testOn = true;
    g_test = list;
}
QList<Session> testSessions() { return g_test; }
void clearTestSessions()
{
    g_testOn = false;
    g_test.clear();
}
}
