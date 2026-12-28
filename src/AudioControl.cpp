#include "PlayBox.h"
#include "AppAudio.h"
#include "AudioControl.h"
#include "BudsBattery.h"
#include "Lang.h"

#include <windows.h>
#include <endpointvolume.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <propidl.h>
#include <propsys.h>

#pragma comment(lib, "setupapi.lib")

namespace
{
    // Имя устройства (PKEY_Device_FriendlyName) — объявлено здесь, чтобы не тянуть отдельную библиотеку с ключами.
    const PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

    // Тип разъёма (PKEY_AudioEndpoint_FormFactor): наушники, экран, колонки…
    const PROPERTYKEY kFormFactor = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};

    // PKEY_Device_EnumeratorName — шина устройства: у Bluetooth начинается с «BTH»
    const PROPERTYKEY kBus = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 24};

    // PKEY_Device_ContainerId; как свойство узла устройства — тот же GUID и номер
    const PROPERTYKEY kContainerId = {{0x8c7ed206, 0x3f8a, 0x4827, {0xb3, 0xab, 0xae, 0x9e, 0x1f, 0xae, 0xfc, 0x6c}}, 2};
    // Заряд Bluetooth в процентах (байт): его ставит узел «… Hands-Free AG»
    const DEVPROPKEY kBattery = {{0x104ea319, 0x6ee2, 0x4701, {0xbd, 0x47, 0x8d, 0xdb, 0xf4, 0x25, 0xbb, 0xe5}}, 2};

    // Прибор сейчас на связи (DEVPKEY_Device_IsConnected)
    const DEVPROPKEY kConnected = {{0x83da6326, 0x97a6, 0x4088, {0x94, 0x53, 0xa1, 0x92, 0x3f, 0x57, 0x3b, 0x29}}, 15};

    // Недокументированный, но много лет стабильный интерфейс Windows для смены устройства по умолчанию
    // (им пользуются все переключатели звука). Объявляем только нужную часть таблицы методов.
    struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) IPolicyConfig : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
        virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
    };
    const CLSID kPolicyConfigClient = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};

    template <class T>
    struct Com
    {
        T* p = nullptr;
        ~Com() { if (p) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() { return p; }
        explicit operator bool() const { return p != nullptr; }
    };

    bool enumerator(Com<IMMDeviceEnumerator>& en)
    {
        return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)));
    }

    bool endpointVolume(Com<IAudioEndpointVolume>& vol)
    {
        Com<IMMDeviceEnumerator> en;
        Com<IMMDevice> dev;
        if (!enumerator(en) || FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)))
            return false;
        return SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol)));
    }
}

namespace Audio
{
namespace
{
    // Подставные данные для снимков виджетов (--render-widgets); в обычной работе не задаются
    bool g_testOn = false;
    QList<Device> g_testDevices;
    QList<AppSession> g_testApps;
    QList<Device> g_testMics;

    QList<Device> endpoints(EDataFlow flow);
}

void clearTestData() { g_testOn = false; }

void setTestData(const QList<Device>& devices, const QList<AppSession>& apps, const QList<Device>& mics)
{
    g_testMics = mics;
    g_testOn = true;
    g_testDevices = devices;
    g_testApps = apps;
}

bool isTestData() { return g_testOn; }

QList<Device> outputs() { return g_testOn ? g_testDevices : endpoints(eRender); }
QList<Device> inputs() { return g_testOn ? g_testMics : endpoints(eCapture); }

Kind kindOf(const Device& d)
{
    const QString n = d.name.toLower();
    for (const char* k : {"headphone", "headset", "earphone", "airpods", "buds", "наушник", "гарнитур", "kopfhörer", "auricular", "casque", "écouteur", "cuffie", "słuchawk", "fones", "kulaklık", "навушник", "ヘッドホン", "耳机"})
        if (n.contains(QString::fromUtf8(k)))
            return Kind::Headphones;
    if (d.form == Headphones || d.form == Headset || d.form == Handset)
        return Kind::Headphones;
    if (d.form == DigitalAudioDisplayDevice)
        return Kind::Screen;
    for (const char* k : {"hdmi", "displayport", "display audio", "nvidia high definition", "monitor", "монитор", "телевизор"})
        if (n.contains(QString::fromUtf8(k)))
            return Kind::Screen;
    return Kind::Speaker;
}

QString shortName(const QString& name)
{
    // Windows собирает имя так: «что это (чьё это)»; скобки внутри «чьё» тоже бывают: Realtek(R)
    const qsizetype open = name.indexOf(QStringLiteral(" ("));
    if (open <= 0 || !name.endsWith(QLatin1Char(')')))
        return name.trimmed();
    const QString what = name.left(open).trimmed();
    QString whose = name.mid(open + 2).chopped(1).trimmed();
    static const QRegularExpression number(QStringLiteral("^\\d+\\s*-\\s*")); // «2- realme Buds»: Windows нумерует повторные подключения
    whose.remove(number);
    whose.remove(QStringLiteral("(R)"), Qt::CaseInsensitive).remove(QStringLiteral("(TM)"), Qt::CaseInsensitive);
    for (const char* tail : {" Hands-Free AG Audio", " Hands-Free", " Stereo"})
        if (whose.endsWith(QLatin1String(tail), Qt::CaseInsensitive))
            whose.chop(static_cast<qsizetype>(qstrlen(tail)));
    whose = whose.simplified();
    // Имя звукового чипа человеку ничего не говорит: оставляем «что это»
    for (const char* chip : {"realtek", "high definition audio", "nvidia high", "amd audio", "intel", "usb audio", "conexant", "display audio"})
        if (whose.contains(QLatin1String(chip), Qt::CaseInsensitive))
            return what;
    static const QStringList common = QString::fromUtf8(
        "speakers|speaker|headphones|headset|headset earphone|microphone|headset microphone|digital audio|line|line in|"
        "динамики|наушники|головной телефон|микрофон|гарнитура|микрофон гарнитуры|колонки|линейный вход|"
        "lautsprecher|kopfhörer|mikrofon|altavoces|auriculares|micrófono|haut-parleurs|casque|écouteurs|microphone|altoparlanti|cuffie|microfono|"
        "głośniki|słuchawki|alto-falantes|altifalantes|fones de ouvido|auscultadores|microfone|hoparlör|kulaklık|"
        "динаміки|навушники|мікрофон|スピーカー|ヘッドホン|ヘッドセット|マイク|扬声器|耳机|麦克风").split(QLatin1Char('|'));
    return whose.isEmpty() || !common.contains(what.toLower()) ? what : whose;
}

QStringList shortNames(const QList<Device>& devs)
{
    QStringList out, full;
    for (const Device& d : devs)
        out << shortName(d.name);
    full = out;
    for (int i = 0; i < devs.size(); ++i)
        if (full.count(full[i]) > 1)
            out[i] = devs[i].name;
    return out;
}

namespace
{
    // События приходят в потоках Windows: здесь они только будят окно
    class DeviceClient final : public IMMNotificationClient
    {
    public:
        explicit DeviceClient(QTimer* wake) : m_wake(wake) {}
        ULONG STDMETHODCALLTYPE AddRef() override { return 1; } // живёт до выхода из программы
        ULONG STDMETHODCALLTYPE Release() override { return 1; }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
        {
            if (iid != __uuidof(IUnknown) && iid != __uuidof(IMMNotificationClient))
            {
                *out = nullptr;
                return E_NOINTERFACE;
            }
            *out = static_cast<IMMNotificationClient*>(this);
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return wake(); }
        HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return wake(); }
        HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return wake(); }
        HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return wake(); }
        HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; } // сыплется при каждой смене громкости

    private:
        HRESULT wake()
        {
            QMetaObject::invokeMethod(m_wake, qOverload<>(&QTimer::start), Qt::QueuedConnection);
            return S_OK;
        }
        QTimer* m_wake;
    };
}

void watchDevices(QObject* ctx, const std::function<void()>& f)
{
    static QTimer* wake = nullptr;
    if (!wake)
    {
        IMMDeviceEnumerator* en = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))))
            return;
        wake = new QTimer(qApp);
        wake->setSingleShot(true);
        wake->setInterval(150);
        auto* client = new DeviceClient(wake);
        en->RegisterEndpointNotificationCallback(client);
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, wake, [en, client] { // до CoUninitialize; отписка дожидается начатых вызовов
            en->UnregisterEndpointNotificationCallback(client);
            en->Release();
            delete client;
        });
    }
    QObject::connect(wake, &QTimer::timeout, ctx, f);
}

namespace
{
    // Живёт до выхода из программы. Windows зовёт OnNotify в своём потоке: там только запоминаем и будим окно
    class VolumeHub final : public QObject, public IAudioEndpointVolumeCallback
    {
    public:
        struct Ear { QPointer<QObject> ctx; std::function<void(float, bool)> f; };
        QList<Ear> ears; // только поток окна

        ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
        ULONG STDMETHODCALLTYPE Release() override { return 1; }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
        {
            if (iid != __uuidof(IUnknown) && iid != __uuidof(IAudioEndpointVolumeCallback))
            {
                *out = nullptr;
                return E_NOINTERFACE;
            }
            *out = static_cast<IAudioEndpointVolumeCallback*>(this);
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA d) override
        {
            if (!d)
                return E_INVALIDARG;
            m_volume = d->fMasterVolume;
            m_muted = d->bMuted != FALSE;
            if (!m_pending.exchange(true))
                QMetaObject::invokeMethod(this, [this] { deliver(); }, Qt::QueuedConnection);
            return S_OK;
        }
        void attach()
        {
            detach();
            Com<IAudioEndpointVolume> vol;
            if (!endpointVolume(vol) || FAILED(vol->RegisterControlChangeNotify(this)))
                return;
            m_vol = vol.p;
            vol.p = nullptr;
        }
        void detach()
        {
            if (!m_vol)
                return;
            m_vol->UnregisterControlChangeNotify(this);
            m_vol->Release();
            m_vol = nullptr;
        }

    private:
        void deliver()
        {
            m_pending = false; // до чтения: значение, пришедшее следом, разбудит ещё раз
            const float v = m_volume;
            const bool m = m_muted;
            ears.removeIf([](const Ear& e) { return e.ctx.isNull(); });
            const QList<Ear> now = ears;
            for (const Ear& e : now)
                if (e.ctx)
                    e.f(v, m);
        }
        IAudioEndpointVolume* m_vol = nullptr;
        std::atomic<float> m_volume{0};
        std::atomic<bool> m_muted{false}, m_pending{false};
    };
}

void watchVolume(QObject* ctx, const std::function<void(float, bool)>& f)
{
    static VolumeHub* hub = nullptr;
    if (!hub)
    {
        hub = new VolumeHub;
        hub->attach();
        watchDevices(hub, [] { hub->attach(); }); // вывод сменился — слушаем новый
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, hub, [] { hub->detach(); }); // до CoUninitialize
    }
    hub->ears.append({ctx, f});
}

namespace
{
QList<Device> endpoints(EDataFlow flow)
{
    QList<Device> out;
    Com<IMMDeviceEnumerator> en;
    if (!enumerator(en))
        return out;
    QString defId;
    {
        Com<IMMDevice> def;
        LPWSTR id = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(flow, eConsole, &def)) && SUCCEEDED(def->GetId(&id)))
        {
            defId = QString::fromWCharArray(id);
            CoTaskMemFree(id);
        }
    }
    Com<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col)))
        return out;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n; ++i)
    {
        Com<IMMDevice> dev;
        if (FAILED(col->Item(i, &dev)))
            continue;
        Device d;
        LPWSTR id = nullptr;
        if (SUCCEEDED(dev->GetId(&id)))
        {
            d.id = QString::fromWCharArray(id);
            CoTaskMemFree(id);
        }
        Com<IPropertyStore> props;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)))
        {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR)
                d.name = QString::fromWCharArray(v.pwszVal);
            PropVariantClear(&v);
            if (SUCCEEDED(props->GetValue(kFormFactor, &v)) && v.vt == VT_UI4)
                d.form = static_cast<int>(v.ulVal);
            PropVariantClear(&v);
            if (SUCCEEDED(props->GetValue(kBus, &v)) && v.vt == VT_LPWSTR)
                d.bluetooth = QString::fromWCharArray(v.pwszVal).startsWith(QLatin1String("BTH"), Qt::CaseInsensitive);
            PropVariantClear(&v);
            if (SUCCEEDED(props->GetValue(kContainerId, &v)) && v.vt == VT_CLSID && v.puuid)
            {
                wchar_t g[40] = {};
                if (StringFromGUID2(*v.puuid, g, 40))
                    d.container = QString::fromWCharArray(g);
            }
            PropVariantClear(&v);
        }
        d.isDefault = d.id == defId;
        out.append(d);
    }
    return out;
}
}

namespace
{
    QMutex g_chargeLock;
    QHash<QString, Charge> g_charges;
}

void rememberCharge(const QString& deviceId, int pct)
{
    const QMutexLocker lock(&g_chargeLock);
    if (pct < 0)
        g_charges.remove(deviceId);
    else
        g_charges.insert(deviceId, {pct, QDateTime::currentMSecsSinceEpoch()});
}

Charge lastCharge(const QString& deviceId)
{
    const QMutexLocker lock(&g_chargeLock);
    return g_charges.value(deviceId);
}

int batteryPercent(const QString& container)
{
    GUID want{};
    if (g_testOn || container.isEmpty() || FAILED(CLSIDFromString(reinterpret_cast<LPCOLESTR>(container.utf16()), &want)))
        return -1;
    const HDEVINFO set = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE)
        return -1;
    const DEVPROPKEY cont = {kContainerId.fmtid, kContainerId.pid};
    int out = -1;
    quint64 address = 0; // адрес прибора, если он на связи
    SP_DEVINFO_DATA dev{};
    dev.cbSize = sizeof(dev);
    for (DWORD i = 0; (out < 0 || !address) && SetupDiEnumDeviceInfo(set, i, &dev); ++i)
    {
        DEVPROPTYPE type = 0;
        GUID c{};
        if (!SetupDiGetDevicePropertyW(set, &dev, &cont, &type, reinterpret_cast<PBYTE>(&c), sizeof(c), nullptr, 0) || !IsEqualGUID(c, want))
            continue;
        BYTE v = 0;
        if (SetupDiGetDevicePropertyW(set, &dev, &kBattery, &type, &v, sizeof(v), nullptr, 0) && v <= 100)
            out = v;
        wchar_t id[MAX_DEVICE_ID_LEN] = {};
        DEVPROP_BOOLEAN on = DEVPROP_FALSE;
        if (!address && SetupDiGetDeviceInstanceIdW(set, &dev, id, MAX_DEVICE_ID_LEN, nullptr) && _wcsnicmp(id, L"BTHENUM\\DEV_", 12) == 0
            && SetupDiGetDevicePropertyW(set, &dev, &kConnected, &type, reinterpret_cast<PBYTE>(&on), sizeof(on), nullptr, 0) && on == DEVPROP_TRUE)
            address = QString::fromWCharArray(id + 12, 12).toULongLong(nullptr, 16);
    }
    SetupDiDestroyDeviceInfoList(set);
    // Сначала сами наушники: число Windows бывает многочасовой давности
    const int own = address ? BudsBattery::read(address) : -1;
    return own >= 0 ? own : out;
}

QList<AppRoute> routesOf(quint32 pid)
{
    QList<AppRoute> out;
    Com<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))))
        return out;
    for (const Device& d : outputs())
    {
        Com<IMMDevice> dev;
        Com<IAudioSessionManager2> mgr;
        Com<IAudioSessionEnumerator> list;
        int n = 0;
        if (FAILED(en->GetDevice(d.id.toStdWString().c_str(), &dev)) || FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr)))
            || FAILED(mgr->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&n)))
            continue;
        for (int i = 0; i < n; ++i)
        {
            Com<IAudioSessionControl> ctl;
            Com<IAudioSessionControl2> ctl2;
            DWORD id = 0;
            AudioSessionState st = AudioSessionStateExpired;
            if (SUCCEEDED(list->GetSession(i, &ctl)) && SUCCEEDED(ctl->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&ctl2)))
                && SUCCEEDED(ctl2->GetProcessId(&id)) && id == pid && SUCCEEDED(ctl->GetState(&st)) && st != AudioSessionStateExpired)
                out.append({d.name, st == AudioSessionStateActive});
        }
    }
    return out;
}

bool setDefault(const QString& id)
{
    if (PlayBox::active())
        return false;
    if (g_testOn)
    {
        for (QList<Device>* l : {&g_testDevices, &g_testMics})
            if (std::any_of(l->cbegin(), l->cend(), [&id](const Device& d) { return d.id == id; }))
                for (Device& d : *l)
                    d.isDefault = d.id == id;
        return true;
    }
    Com<IPolicyConfig> pc;
    if (FAILED(CoCreateInstance(kPolicyConfigClient, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig), reinterpret_cast<void**>(&pc))))
        return false;
    const std::wstring w = id.toStdWString();
    bool ok = true;
    for (ERole role : {eConsole, eMultimedia, eCommunications})
        ok = SUCCEEDED(pc->SetDefaultEndpoint(w.c_str(), role)) && ok;
    return ok;
}

float volume()
{
    Com<IAudioEndpointVolume> vol;
    float v = 0;
    if (endpointVolume(vol))
        vol->GetMasterVolumeLevelScalar(&v);
    return v;
}

void setVolume(float v)
{
    if (PlayBox::active())
        return;
    Com<IAudioEndpointVolume> vol;
    if (endpointVolume(vol))
        vol->SetMasterVolumeLevelScalar(qBound(0.0f, v, 1.0f), nullptr);
}

bool muted()
{
    Com<IAudioEndpointVolume> vol;
    BOOL m = FALSE;
    if (endpointVolume(vol))
        vol->GetMute(&m);
    return m;
}

static bool volumeOf(const QString& id, Com<IAudioEndpointVolume>& vol)
{
    Com<IMMDeviceEnumerator> en;
    Com<IMMDevice> dev;
    return enumerator(en) && SUCCEEDED(en->GetDevice(id.toStdWString().c_str(), &dev))
        && SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol)));
}

DeviceLevel deviceLevel(const QString& id)
{
    if (g_testOn)
    {
        for (const Device& d : std::as_const(g_testDevices))
            if (d.id == id)
                return {d.testPct, false};
        return {};
    }
    Com<IAudioEndpointVolume> vol;
    float v = 0;
    BOOL m = FALSE;
    if (!volumeOf(id, vol) || FAILED(vol->GetMasterVolumeLevelScalar(&v)))
        return {};
    vol->GetMute(&m);
    return {qRound(v * 100), m != FALSE};
}

void setDeviceVolume(const QString& id, int pct)
{
    if (PlayBox::active())
        return;
    pct = qBound(0, pct, 100);
    if (g_testOn)
    {
        for (Device& d : g_testDevices)
            if (d.id == id)
                d.testPct = pct;
        return;
    }
    Com<IAudioEndpointVolume> vol;
    if (!volumeOf(id, vol))
        return;
    vol->SetMasterVolumeLevelScalar(pct / 100.0f, nullptr);
    if (pct > 0)
        vol->SetMute(FALSE, nullptr);
}

void wake(const QString& id)
{
    if (const DeviceLevel l = deviceLevel(id); l.pct >= 0)
        setDeviceVolume(id, l.pct > 0 ? l.pct : 40); // не на полную: устройство могли заглушить давно
}

bool silent(const QString& id)
{
    const DeviceLevel l = deviceLevel(id);
    return l.pct == 0 || l.muted;
}

void setMuted(bool on)
{
    if (PlayBox::active())
        return;
    Com<IAudioEndpointVolume> vol;
    if (endpointVolume(vol))
        vol->SetMute(on, nullptr);
}
}

namespace
{
    QString exeOfPid(DWORD pid)
    {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h)
            return {};
        wchar_t buf[MAX_PATH * 2];
        DWORD n = DWORD(std::size(buf));
        QString r;
        if (QueryFullProcessImageNameW(h, 0, buf, &n))
            r = QString::fromWCharArray(buf, int(n));
        CloseHandle(h);
        return r;
    }

    const QLatin1String kSystemKey("system-sounds");

    // Служебные сессии Windows: пользователю их громкость ни к чему
    bool isServiceExe(const QString& exe)
    {
        static const QStringList names{
            QStringLiteral("audiodg.exe"), QStringLiteral("shellexperiencehost.exe"), QStringLiteral("startmenuexperiencehost.exe"),
            QStringLiteral("searchhost.exe"), QStringLiteral("searchapp.exe"), QStringLiteral("runtimebroker.exe"),
            QStringLiteral("textinputhost.exe"), QStringLiteral("lockapp.exe"), QStringLiteral("applicationframehost.exe"),
            QStringLiteral("audiosrv.exe")};
        return names.contains(QFileInfo(exe).fileName(), Qt::CaseInsensitive);
    }

    // Понятное имя: описание файла (как в системном микшере), иначе имя продукта, иначе имя exe с большой буквы
    QString exeTitle(const QString& exe)
    {
        static QHash<QString, QString> cache;
        const QString key = exe.toLower();
        if (const auto it = cache.constFind(key); it != cache.constEnd())
            return it.value();
        QString desc, product;
        const std::wstring w = QDir::toNativeSeparators(exe).toStdWString();
        DWORD dummy = 0;
        const DWORD size = GetFileVersionInfoSizeW(w.c_str(), &dummy);
        QByteArray buf(int(size), 0);
        if (size && GetFileVersionInfoW(w.c_str(), 0, size, buf.data()))
        {
            struct Translation { WORD lang, codePage; };
            QStringList subs;
            Translation* tr = nullptr;
            UINT len = 0;
            if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len) && tr && len >= sizeof(Translation))
                subs << QStringLiteral("%1%2").arg(tr[0].lang, 4, 16, QLatin1Char('0')).arg(tr[0].codePage, 4, 16, QLatin1Char('0'));
            subs << QStringLiteral("040904b0") << QStringLiteral("041904b0") << QStringLiteral("040904e4");
            auto query = [&](const wchar_t* field) {
                for (const QString& sub : std::as_const(subs))
                {
                    const std::wstring path = QStringLiteral("\\StringFileInfo\\%1\\").arg(sub).toStdWString() + field;
                    wchar_t* val = nullptr;
                    UINT n = 0;
                    if (VerQueryValueW(buf.data(), path.c_str(), reinterpret_cast<void**>(&val), &n) && val && n > 1)
                    {
                        const QString s = QString::fromWCharArray(val).trimmed();
                        if (!s.isEmpty())
                            return s;
                    }
                }
                return QString();
            };
            desc = query(L"FileDescription");
            product = query(L"ProductName");
        }
        QString name = desc;
        if (name.isEmpty() || (name.size() > 40 && !product.isEmpty()))
            name = product;
        if (name.isEmpty())
        {
            name = QFileInfo(exe).completeBaseName();
            if (!name.isEmpty())
                name[0] = name[0].toUpper();
        }
        cache.insert(key, name);
        return name;
    }

    // Обходит сессии одного устройства вывода; f получает exe (у системных звуков — kSystemKey), интерфейс громкости, состояние и процесс.
    void forEachSession(const QString& device, const std::function<void(const QString&, ISimpleAudioVolume*, AudioSessionState, quint32)>& f)
    {
        Com<IMMDeviceEnumerator> en;
        Com<IMMDevice> dev;
        Com<IAudioSessionManager2> mgr;
        Com<IAudioSessionEnumerator> list;
        if (!enumerator(en) || FAILED(en->GetDevice(device.toStdWString().c_str(), &dev))
            || FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr)))
            || FAILED(mgr->GetSessionEnumerator(&list)))
            return;
        int n = 0;
        list->GetCount(&n);
        for (int i = 0; i < n; ++i)
        {
            Com<IAudioSessionControl> ctl;
            if (FAILED(list->GetSession(i, &ctl)))
                continue;
            Com<IAudioSessionControl2> ctl2;
            if (FAILED(ctl->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&ctl2))))
                continue;
            QString exe;
            DWORD pid = 0;
            if (ctl2->IsSystemSoundsSession() == S_OK)
                exe = kSystemKey;
            else
            {
                ctl2->GetProcessId(&pid);
                exe = pid ? exeOfPid(pid) : QString();
                if (exe.isEmpty() || isServiceExe(exe))
                    continue;
            }
            Com<ISimpleAudioVolume> vol;
            if (FAILED(ctl->QueryInterface(__uuidof(ISimpleAudioVolume), reinterpret_cast<void**>(&vol))))
                continue;
            AudioSessionState st = AudioSessionStateInactive;
            ctl->GetState(&st);
            if (st == AudioSessionStateExpired)
                continue;
            f(exe, vol.p, st, pid);
        }
    }
}

namespace Audio
{
QString systemSoundsKey() { return QString(kSystemKey); }

QString appKey(const QString& exe)
{
    return exe.compare(kSystemKey, Qt::CaseInsensitive) == 0 ? systemSoundsKey() : QFileInfo(exe).fileName().toLower();
}

QList<AppSession> appSessions(bool includeIdle)
{
    if (g_testOn)
    {
        QList<AppSession> out;
        for (const auto& a : g_testApps)
            if (includeIdle || a.active || a.exe == kSystemKey)
            {
                out.append(a);
                const QStringList names = shortNames(g_testDevices);
                int at = -1;
                for (int i = 0; i < g_testDevices.size(); ++i)
                    if (g_testDevices[i].id == a.device)
                        at = i;
                out.last().device = at >= 0 ? a.device : QString();
                out.last().deviceName = names.value(at);
            }
        return out;
    }
    QList<AppSession> out;
    bool haveSystem = false;
    const QList<Device> devs = outputs();
    const QStringList names = shortNames(devs);
    const auto collect = [&](int di) { forEachSession(devs[di].id, [&](const QString& exe, ISimpleAudioVolume* vol, AudioSessionState st, quint32 pid) {
        const bool own = !devs[di].isDefault; // с других устройств берём только программы, которых увели туда нарочно
        if (own && (exe == kSystemKey || AppAudio::processOutput(pid).compare(devs[di].id, Qt::CaseInsensitive) != 0))
            return;
        const bool sys = exe == kSystemKey;
        const bool active = st == AudioSessionStateActive;
        if (!sys && !active && !includeIdle)
            return;
        float v = 1;
        BOOL m = FALSE;
        vol->GetMasterVolume(&v);
        vol->GetMute(&m);
        haveSystem = haveSystem || sys;
        for (auto& s : out)
            if (s.exe.compare(exe, Qt::CaseInsensitive) == 0)
            {
                if (!s.pids.contains(pid))
                    s.pids.append(pid);
                if (own == s.device.isEmpty()) // на прежнем устройстве от неё остаётся молчащая сессия — своё устройство главнее
                    return;
                if (active && !s.active)   // у склеенных сессий показываем значения играющей
                {
                    s.active = true;
                    s.volume = v;
                    s.muted = m;
                }
                return;
            }
        AppSession s;
        s.exe = exe;
        s.name = sys ? TXT("Системные звуки") : exeTitle(exe);
        if (s.name.isEmpty())
            return;
        s.volume = v;
        s.muted = m;
        s.active = active;
        s.pids = {pid};
        if (own)
        {
            s.device = devs[di].id;
            s.deviceName = names.value(di);
        }
        out.append(s);
    }); };
    for (const bool def : {false, true}) // сначала уведённые, потом обычные: повтор той же программы к ним и приклеится
        for (int i = 0; i < devs.size(); ++i)
            if (devs[i].isDefault == def)
                collect(i);
    if (!haveSystem)
    {
        AppSession s;   // сессии системных звуков ещё нет (Windows создаёт её при первом системном звуке)
        s.exe = systemSoundsKey();
        s.name = TXT("Системные звуки");
        s.active = false;
        out.prepend(s);
    }
    return out;
}

void setAppVolume(const QString& exe, float v)
{
    if (PlayBox::active())
        return;
    for (const Device& d : outputs()) // программа может играть на своём устройстве
        forEachSession(d.id, [&](const QString& e, ISimpleAudioVolume* vol, AudioSessionState, quint32) {
        if (e.compare(exe, Qt::CaseInsensitive) == 0)
            vol->SetMasterVolume(qBound(0.0f, v, 1.0f), nullptr);
    });
}

void setAppMuted(const QString& exe, bool on)
{
    if (PlayBox::active())
        return;
    for (const Device& d : outputs()) // программа может играть на своём устройстве
        forEachSession(d.id, [&](const QString& e, ISimpleAudioVolume* vol, AudioSessionState, quint32) {
        if (e.compare(exe, Qt::CaseInsensitive) == 0)
            vol->SetMute(on, nullptr);
    });
}

bool setAppOutput(const AppSession& app, const QString& device)
{
    if (g_testOn)
    {
        for (AppSession& a : g_testApps)
            if (a.exe == app.exe)
                a.device = device;
        return true;
    }
    bool ok = !app.pids.isEmpty();
    for (const quint32 pid : app.pids)
        ok = AppAudio::setProcessOutput(pid, device) && ok;
    if (ok && !device.isEmpty() && silent(device)) // выбрали заглушённое — значит, хотят слышать
        wake(device);
    return ok;
}
}

// ---- Микрофон (устройство записи по умолчанию) ----
namespace
{
    bool captureDevice(Com<IMMDevice>& dev)
    {
        Com<IMMDeviceEnumerator> en;
        return enumerator(en) && SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev));
    }

    bool micEndpointVolume(Com<IAudioEndpointVolume>& vol)
    {
        Com<IMMDevice> dev;
        return captureDevice(dev)
            && SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol)));
    }
}

namespace Audio
{
QString programName(const QString& exe) { return exeTitle(exe); }

QString micName()
{
    Com<IMMDevice> dev;
    if (!captureDevice(dev))
        return {};
    QString name;
    Com<IPropertyStore> props;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)))
    {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR)
            name = QString::fromWCharArray(v.pwszVal);
        PropVariantClear(&v);
    }
    return name.isEmpty() ? QStringLiteral("?") : name;
}

float micVolume()
{
    Com<IAudioEndpointVolume> vol;
    float v = 0;
    if (micEndpointVolume(vol))
        vol->GetMasterVolumeLevelScalar(&v);
    return v;
}

void setMicVolume(float v)
{
    if (PlayBox::active())
        return;
    Com<IAudioEndpointVolume> vol;
    if (micEndpointVolume(vol))
        vol->SetMasterVolumeLevelScalar(qBound(0.0f, v, 1.0f), nullptr);
}

bool micMuted()
{
    Com<IAudioEndpointVolume> vol;
    BOOL m = FALSE;
    if (micEndpointVolume(vol))
        vol->GetMute(&m);
    return m;
}

void setMicMuted(bool on)
{
    if (PlayBox::active())
        return;
    Com<IAudioEndpointVolume> vol;
    if (micEndpointVolume(vol))
        vol->SetMute(on, nullptr);
}

namespace
{
    // Живой поток записи по умолчанию: пока никто не пишет, счётчик устройства стоит на нуле (особенно у виртуальных
    // устройств вроде NVIDIA Broadcast). Открытый нами поток заставляет систему считать уровень; пик берём и у счётчика
    // устройства, и прямо из полученных данных — что больше
    struct MicMeter
    {
        Com<IAudioClient> client;
        Com<IAudioCaptureClient> capture;
        Com<IAudioMeterInformation> meter;
        QString devId;
        int bits = 0;
        int channels = 1;
        int ticks = 0;
        bool running = false;

        void stop()
        {
            if (client && running)
                client->Stop();
            running = false;
            if (capture) { capture.p->Release(); capture.p = nullptr; }
            if (client) { client.p->Release(); client.p = nullptr; }
            if (meter) { meter.p->Release(); meter.p = nullptr; }
            devId.clear();
        }

        bool start()
        {
            stop();
            Com<IMMDevice> dev;
            if (!captureDevice(dev))
                return false;
            LPWSTR id = nullptr;
            if (SUCCEEDED(dev->GetId(&id)) && id)
            {
                devId = QString::fromWCharArray(id);
                CoTaskMemFree(id);
            }
            dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&meter));
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))))
                return false;
            WAVEFORMATEX* fmt = nullptr;
            if (FAILED(client->GetMixFormat(&fmt)) || !fmt)
                return false;
            bits = fmt->wBitsPerSample;
            channels = std::max<int>(1, fmt->nChannels);
            const HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, fmt, nullptr);
            CoTaskMemFree(fmt);
            if (FAILED(hr) || FAILED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture)))
                || FAILED(client->Start()))
                return false;
            running = true;
            return true;
        }

        float drain()
        {
            float peak = 0;
            if (!capture)
                return peak;
            UINT32 n = 0;
            while (SUCCEEDED(capture->GetNextPacketSize(&n)) && n > 0)
            {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr)))
                    break;
                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data)
                {
                    const UINT32 samples = frames * UINT32(channels);   // 32 бита — float, 16 бит — целые
                    if (bits == 32)
                        for (UINT32 i = 0; i < samples; ++i)
                            peak = std::max(peak, std::abs(reinterpret_cast<const float*>(data)[i]));
                    else if (bits == 16)
                        for (UINT32 i = 0; i < samples; ++i)
                            peak = std::max(peak, std::abs(reinterpret_cast<const qint16*>(data)[i]) / 32768.0f);
                }
                capture->ReleaseBuffer(frames);
            }
            return peak;
        }
    };
    MicMeter g_micMeter;
}

void micMeterStart()
{
    if (!g_micMeter.running)
        g_micMeter.start();
}

void micMeterStop()
{
    g_micMeter.stop();
}

float micPeak()
{
    float p = 0;
    if (g_micMeter.running)
    {
        // Раз в ~секунду проверяем, что устройство по умолчанию то же (его могли сменить)
        if (++g_micMeter.ticks >= 25)
        {
            g_micMeter.ticks = 0;
            Com<IMMDevice> dev;
            LPWSTR id = nullptr;
            if (captureDevice(dev) && SUCCEEDED(dev->GetId(&id)) && id)
            {
                const bool same = QString::fromWCharArray(id) == g_micMeter.devId;
                CoTaskMemFree(id);
                if (!same)
                    g_micMeter.start();
            }
        }
        p = g_micMeter.drain();
        if (g_micMeter.meter)
        {
            float m = 0;
            g_micMeter.meter->GetPeakValue(&m);
            p = std::max(p, m);
        }
        return qBound(0.0f, p, 1.0f);
    }
    Com<IMMDevice> dev;
    Com<IAudioMeterInformation> meter;
    if (captureDevice(dev) && SUCCEEDED(dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&meter))))
        meter->GetPeakValue(&p);
    return qBound(0.0f, p, 1.0f);
}

QList<AppSession> micSessions()
{
    QList<AppSession> out;
    Com<IMMDevice> dev;
    Com<IAudioSessionManager2> mgr;
    Com<IAudioSessionEnumerator> list;
    if (!captureDevice(dev)
        || FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr)))
        || FAILED(mgr->GetSessionEnumerator(&list)))
        return out;
    int n = 0;
    list->GetCount(&n);
    for (int i = 0; i < n; ++i)
    {
        Com<IAudioSessionControl> ctl;
        if (FAILED(list->GetSession(i, &ctl)))
            continue;
        AudioSessionState st = AudioSessionStateInactive;
        ctl->GetState(&st);
        if (st != AudioSessionStateActive)
            continue;
        Com<IAudioSessionControl2> ctl2;
        if (FAILED(ctl->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&ctl2))))
            continue;
        if (ctl2->IsSystemSoundsSession() == S_OK)
            continue;
        DWORD pid = 0;
        ctl2->GetProcessId(&pid);
        if (pid == GetCurrentProcessId() && pid != 0)
            continue;   // наш собственный поток для индикатора уровня
        const QString exe = pid ? exeOfPid(pid) : QString();
        if (exe.isEmpty() || isServiceExe(exe))
            continue;
        bool dup = false;
        for (const auto& s : out)
            dup = dup || s.exe.compare(exe, Qt::CaseInsensitive) == 0;
        if (dup)
            continue;
        AppSession s;
        s.exe = exe;
        s.name = exeTitle(exe);
        out.append(s);
    }
    return out;
}

// ---------- уровень того, что звучит (подсветка плеера в ритм) ----------

namespace
{
    QString deviceName(IMMDevice* dev)
    {
        QString name;
        Com<IPropertyStore> props;
        if (dev && SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)))
        {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR)
                name = QString::fromWCharArray(v.pwszVal);
            PropVariantClear(&v);
        }
        return name;
    }

    // Обходит включённые устройства вывода: f(устройство, счётчик устройства, менеджер сессий)
    void forEachOutput(const std::function<void(IMMDevice*, IAudioMeterInformation*, IAudioSessionManager2*)>& f)
    {
        Com<IMMDeviceEnumerator> en;
        Com<IMMDeviceCollection> col;
        if (!enumerator(en) || FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)))
            return;
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n; ++i)
        {
            Com<IMMDevice> dev;
            if (FAILED(col->Item(i, &dev)))
                continue;
            Com<IAudioMeterInformation> meter;
            Com<IAudioSessionManager2> mgr;
            dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&meter));
            dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr));
            f(dev.p, meter.p, mgr.p);
        }
    }

    // Сессии устройства: f(управление сессией, её счётчик, состояние)
    void forEachSessionOf(IAudioSessionManager2* mgr, const std::function<void(IAudioSessionControl2*, IAudioMeterInformation*, AudioSessionState)>& f)
    {
        Com<IAudioSessionEnumerator> list;
        if (!mgr || FAILED(mgr->GetSessionEnumerator(&list)))
            return;
        int n = 0;
        list->GetCount(&n);
        for (int i = 0; i < n; ++i)
        {
            Com<IAudioSessionControl> ctl;
            Com<IAudioSessionControl2> ctl2;
            Com<IAudioMeterInformation> meter;
            if (FAILED(list->GetSession(i, &ctl))
                || FAILED(ctl->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&ctl2))))
                continue;
            AudioSessionState st = AudioSessionStateInactive;
            ctl->GetState(&st);
            if (st == AudioSessionStateExpired)
                continue;
            ctl->QueryInterface(__uuidof(IAudioMeterInformation), reinterpret_cast<void**>(&meter));
            f(ctl2.p, meter.p, st);
        }
    }

    float peakOf(IAudioMeterInformation* m)
    {
        float v = 0;
        return m && SUCCEEDED(m->GetPeakValue(&v)) ? v : -1.0f;
    }
}

PlaybackMeter::~PlaybackMeter()
{
    reset();
}

void PlaybackMeter::reset()
{
    for (void* m : m_meters)
        static_cast<IAudioMeterInformation*>(m)->Release();
    m_meters.clear();
    m_builtAt = 0;
}

float PlaybackMeter::peak()
{
    const qint64 now = qint64(GetTickCount64());
    // Список счётчиков стареет: сменили устройство по умолчанию, плеер открыл новую сессию — пересобираем раз в 4 с
    if (m_builtAt == 0 || now - m_builtAt >= 4000)
    {
        reset();
        m_builtAt = now;
        forEachOutput([this](IMMDevice*, IAudioMeterInformation* dm, IAudioSessionManager2* mgr) {
            if (dm)
            {
                dm->AddRef();
                m_meters.append(dm);
            }
            forEachSessionOf(mgr, [this](IAudioSessionControl2*, IAudioMeterInformation* sm, AudioSessionState st) {
                if (sm && st == AudioSessionStateActive)
                {
                    sm->AddRef();
                    m_meters.append(sm);
                }
            });
        });
    }
    if (m_meters.isEmpty())
        return -1;
    float best = 0;
    for (void* m : m_meters)
    {
        const float v = peakOf(static_cast<IAudioMeterInformation*>(m));
        if (v < 0)
            m_builtAt = 0; // счётчик умер (устройство отключили) — пересоберём на следующем шаге
        best = std::max(best, v);
    }
    return std::min(best, 1.0f);
}

void dumpLevels(FILE* out, int totalMs, int stepMs)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    PlaybackMeter all;
    Com<IMMDeviceEnumerator> en;
    if (!enumerator(en))
    {
        fprintf(out, "MMDeviceEnumerator: FAILED\n");
        return;
    }
    const auto u8 = [](const QString& s) { return s.toUtf8(); };
    for (int t = 0; t <= totalMs; t += stepMs)
    {
        fprintf(out, "--- t=%d ms\n", t);
        const ERole roles[] = {eConsole, eMultimedia};
        for (ERole role : roles)
        {
            Com<IMMDevice> dev;
            Com<IAudioMeterInformation> m;
            if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, role, &dev)))
                dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&m));
            float vol = -1;
            Com<IAudioEndpointVolume> ev;
            if (dev && SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ev))))
                ev->GetMasterVolumeLevelScalar(&vol);
            fprintf(out, "default %-11s \"%s\" peak=%.3f volume=%.2f\n", role == eConsole ? "eConsole" : "eMultimedia",
                    u8(deviceName(dev.p)).constData(), peakOf(m.p), vol);
        }
        forEachOutput([&](IMMDevice* dev, IAudioMeterInformation* dm, IAudioSessionManager2* mgr) {
            fprintf(out, "  device \"%s\" peak=%.3f\n", u8(deviceName(dev)).constData(), peakOf(dm));
            forEachSessionOf(mgr, [&](IAudioSessionControl2* c2, IAudioMeterInformation* sm, AudioSessionState st) {
                DWORD pid = 0;
                c2->GetProcessId(&pid);
                const QString exe = c2->IsSystemSoundsSession() == S_OK ? QStringLiteral("(system sounds)") : QFileInfo(exeOfPid(pid)).fileName();
                fprintf(out, "    session pid=%lu %-24s %-8s peak=%.3f\n", static_cast<unsigned long>(pid), u8(exe).constData(),
                        st == AudioSessionStateActive ? "active" : "inactive", peakOf(sm));
            });
        });
        fprintf(out, "PlaybackMeter.peak=%.3f\n", all.peak());
        fflush(out);
        Sleep(DWORD(stepMs));
    }
}
}

