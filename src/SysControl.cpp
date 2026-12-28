#include "SysControl.h"

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Networking.Connectivity.h>

#include <QElapsedTimer>
#include <algorithm>

#include "Lang.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <wlanapi.h>

namespace
{
    namespace wdr = winrt::Windows::Devices::Radios;

    // COM в рабочем потоке пула: многопоточная квартира на время вызова
    struct ComScope
    {
        bool ok = false;
        ComScope() { ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
        ~ComScope()
        {
            if (ok)
                CoUninitialize();
        }
    };

    // Все радиомодули системы; пусто, если Windows не ответила или доступа нет
    winrt::Windows::Foundation::Collections::IVectorView<wdr::Radio> radios()
    {
        if (wdr::Radio::RequestAccessAsync().get() != wdr::RadioAccessStatus::Allowed)
            return nullptr;
        return wdr::Radio::GetRadiosAsync().get();
    }

    // Интерфейсы Wi-Fi (WlanApi)
    struct Wlan
    {
        HANDLE h = nullptr;
        PWLAN_INTERFACE_INFO_LIST list = nullptr;
        Wlan()
        {
            DWORD ver = 0;
            if (WlanOpenHandle(2, nullptr, &ver, &h) != ERROR_SUCCESS)
            {
                h = nullptr;
                return;
            }
            if (WlanEnumInterfaces(h, nullptr, &list) != ERROR_SUCCESS)
                list = nullptr;
        }
        ~Wlan()
        {
            if (list)
                WlanFreeMemory(list);
            if (h)
                WlanCloseHandle(h, nullptr);
        }
        Wlan(const Wlan&) = delete;
        Wlan& operator=(const Wlan&) = delete;
        int count() const { return list ? static_cast<int>(list->dwNumberOfItems) : 0; }
        const GUID& guid(int i) const { return list->InterfaceInfo[i].InterfaceGuid; }
    };

    template <class T>
    void release(T*& p)
    {
        if (p)
            p->Release();
        p = nullptr;
    }

    // WMI root\WMI: яркость встроенной подсветки (ноутбуки, планшеты). На обычном мониторе экземпляров нет.
    IWbemServices* connectWmi()
    {
        IWbemLocator* loc = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, reinterpret_cast<void**>(&loc))))
            return nullptr;
        IWbemServices* svc = nullptr;
        BSTR ns = SysAllocString(L"ROOT\\WMI");
        const HRESULT hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
        SysFreeString(ns);
        release(loc);
        if (FAILED(hr))
            return nullptr;
        CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        return svc;
    }

    IEnumWbemClassObject* wmiQuery(IWbemServices* svc, const wchar_t* wql)
    {
        IEnumWbemClassObject* en = nullptr;
        BSTR lang = SysAllocString(L"WQL");
        BSTR q = SysAllocString(wql);
        const HRESULT hr = svc->ExecQuery(lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
        SysFreeString(lang);
        SysFreeString(q);
        return SUCCEEDED(hr) ? en : nullptr;
    }

    int readBrightness()
    {
        IWbemServices* svc = connectWmi();
        if (!svc)
            return -1;
        int result = -1;
        if (IEnumWbemClassObject* en = wmiQuery(svc, L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active = TRUE"))
        {
            IWbemClassObject* obj = nullptr;
            ULONG got = 0;
            if (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &obj, &got)) && got == 1 && obj)
            {
                VARIANT v;
                VariantInit(&v);
                if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr)) && (v.vt == VT_UI1 || v.vt == VT_I4 || v.vt == VT_UI4))
                    result = std::clamp(static_cast<int>(v.vt == VT_UI1 ? v.bVal : v.lVal), 0, 100);
                VariantClear(&v);
                release(obj);
            }
            release(en);
        }
        release(svc);
        return result;
    }
}

namespace SysControl
{
    QList<WifiNet> orderNets(QList<WifiNet> nets, int limit)
    {
        QList<WifiNet> out;
        for (const WifiNet& n : std::as_const(nets))
        {
            if (n.ssid.isEmpty())
                continue;
            const auto it = std::find_if(out.begin(), out.end(), [&n](const WifiNet& o) { return o.ssid == n.ssid; });
            if (it == out.end())
            {
                out.append(n);
                continue;
            }
            // Одна сеть на разных диапазонах: признаки склеиваем, сигнал берём сильнее
            it->signal = std::max(it->signal, n.signal);
            it->connected = it->connected || n.connected;
            it->secure = it->secure || n.secure;
            if (it->profile.isEmpty() && !n.profile.isEmpty())
                it->profile = n.profile;
            it->known = it->known || n.known;
        }
        std::stable_sort(out.begin(), out.end(), [](const WifiNet& a, const WifiNet& b) {
            if (a.connected != b.connected)
                return a.connected;
            if (a.known != b.known)
                return a.known;
            return a.signal > b.signal;
        });
        if (limit >= 0 && out.size() > limit)
            out.erase(out.begin() + limit, out.end());
        return out;
    }

    // Имя и тип активной сети (WinRT); тихо пропускает, если Windows не отвечает
    static void fillNet(Snapshot& s)
    {
        try
        {
            using namespace winrt::Windows::Networking::Connectivity;
            ConnectionProfile p = NetworkInformation::GetInternetConnectionProfile();
            if (!p)
                for (const ConnectionProfile& c : NetworkInformation::GetConnectionProfiles())
                    if (c.GetNetworkConnectivityLevel() != NetworkConnectivityLevel::None)
                    {
                        p = c;
                        break;
                    }
            if (p)
            {
                s.netName = QString::fromStdWString(std::wstring(p.ProfileName()));
                s.netWifi = p.IsWlanConnectionProfile();
                s.netWired = !s.netWifi && !p.IsWwanConnectionProfile();
                const NetworkConnectivityLevel lvl = p.GetNetworkConnectivityLevel();
                s.internet = lvl == NetworkConnectivityLevel::InternetAccess;
            }
        }
        catch (const winrt::hresult_error&)
        {
        }
    }

    Snapshot netInfo()
    {
        ComScope com;
        Snapshot s;
        fillNet(s);
        return s;
    }

    Snapshot query(bool withNets)
    {
        ComScope com;
        Snapshot s;
        try
        {
            if (const auto rs = radios())
            {
                s.radiosKnown = true;
                for (const wdr::Radio& r : rs)
                {
                    RadioInfo* dst = r.Kind() == wdr::RadioKind::WiFi ? &s.wifi : (r.Kind() == wdr::RadioKind::Bluetooth ? &s.bt : nullptr);
                    if (!dst)
                        continue;
                    dst->present = true;
                    dst->on = dst->on || r.State() == wdr::RadioState::On;
                }
            }
        }
        catch (const winrt::hresult_error&)
        {
        }
        fillNet(s);
        // Если Radios API молчит, наличие адаптера Wi-Fi видно по WlanApi (включено ли — не узнать, считаем что да)
        Wlan wl;
        if (!s.wifi.present && wl.count() > 0)
        {
            s.wifi.present = true;
            s.wifi.on = true;
        }
        if (withNets && s.wifi.present)
        {
            for (int i = 0; i < wl.count(); ++i)
            {
                PWLAN_AVAILABLE_NETWORK_LIST nl = nullptr;
                if (WlanGetAvailableNetworkList(wl.h, &wl.guid(i), 0, nullptr, &nl) != ERROR_SUCCESS || !nl)
                    continue;
                for (DWORD k = 0; k < nl->dwNumberOfItems; ++k)
                {
                    const WLAN_AVAILABLE_NETWORK& e = nl->Network[k];
                    WifiNet n;
                    n.ssid = QString::fromUtf8(reinterpret_cast<const char*>(e.dot11Ssid.ucSSID), static_cast<int>(e.dot11Ssid.uSSIDLength));
                    n.signal = static_cast<int>(e.wlanSignalQuality);
                    n.secure = e.bSecurityEnabled != FALSE;
                    n.known = (e.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0;
                    n.connected = (e.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
                    if (n.known)
                        n.profile = QString::fromWCharArray(e.strProfileName);
                    s.nets.append(n);
                }
                WlanFreeMemory(nl);
            }
            s.nets = orderNets(s.nets, -1);
        }
        s.brightness = readBrightness();
        return s;
    }

    bool setRadio(bool bluetooth, bool on)
    {
        ComScope com;
        try
        {
            bool done = false;
            if (const auto rs = radios())
                for (const wdr::Radio& r : rs)
                {
                    if (r.Kind() != (bluetooth ? wdr::RadioKind::Bluetooth : wdr::RadioKind::WiFi))
                        continue;
                    done = r.SetStateAsync(on ? wdr::RadioState::On : wdr::RadioState::Off).get() == wdr::RadioAccessStatus::Allowed || done;
                }
            return done;
        }
        catch (const winrt::hresult_error&)
        {
            return false;
        }
    }

    bool connectWifi(const QString& profile)
    {
        if (profile.isEmpty())
            return false;
        Wlan wl;
        const std::wstring prof = profile.toStdWString();
        bool ok = false;
        for (int i = 0; i < wl.count() && !ok; ++i)
        {
            WLAN_CONNECTION_PARAMETERS cp = {};
            cp.wlanConnectionMode = wlan_connection_mode_profile;
            cp.strProfile = prof.c_str();
            cp.dot11BssType = dot11_BSS_type_any;
            ok = WlanConnect(wl.h, &wl.guid(i), &cp, nullptr) == ERROR_SUCCESS;
        }
        return ok;
    }

    void disconnectWifi()
    {
        Wlan wl;
        for (int i = 0; i < wl.count(); ++i)
            WlanDisconnect(wl.h, &wl.guid(i), nullptr);
    }

    void scanWifi()
    {
        Wlan wl;
        for (int i = 0; i < wl.count(); ++i)
            WlanScan(wl.h, &wl.guid(i), nullptr, nullptr, nullptr);
    }

    int builtinBrightness()
    {
        ComScope com;
        return readBrightness();
    }

    bool setBrightness(int pct)
    {
        ComScope com;
        IWbemServices* svc = connectWmi();
        if (!svc)
            return false;
        bool ok = false;
        IWbemClassObject* cls = nullptr;
        IWbemClassObject* sig = nullptr;
        BSTR clsName = SysAllocString(L"WmiMonitorBrightnessMethods");
        if (SUCCEEDED(svc->GetObject(clsName, 0, nullptr, &cls, nullptr)) && cls && SUCCEEDED(cls->GetMethod(L"WmiSetBrightness", 0, &sig, nullptr)) && sig)
        {
            if (IEnumWbemClassObject* en = wmiQuery(svc, L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active = TRUE"))
            {
                IWbemClassObject* obj = nullptr;
                ULONG got = 0;
                while (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &obj, &got)) && got == 1 && obj)
                {
                    VARIANT path;
                    VariantInit(&path);
                    IWbemClassObject* in = nullptr;
                    if (SUCCEEDED(obj->Get(L"__PATH", 0, &path, nullptr, nullptr)) && path.vt == VT_BSTR && SUCCEEDED(sig->SpawnInstance(0, &in)) && in)
                    {
                        VARIANT t, b;
                        VariantInit(&t);
                        VariantInit(&b);
                        t.vt = VT_I4;
                        t.lVal = 1;
                        b.vt = VT_I4;
                        b.lVal = std::clamp(pct, 0, 100);
                        in->Put(L"Timeout", 0, &t, 0);
                        in->Put(L"Brightness", 0, &b, 0);
                        ok = SUCCEEDED(svc->ExecMethod(path.bstrVal, const_cast<BSTR>(L"WmiSetBrightness"), 0, nullptr, in, nullptr, nullptr)) || ok;
                        release(in);
                    }
                    VariantClear(&path);
                    release(obj);
                }
                release(en);
            }
        }
        SysFreeString(clsName);
        release(sig);
        release(cls);
        release(svc);
        return ok;
    }

    namespace
    {
        bool s_airByUs = false;
        bool s_prevWifi = true, s_prevBt = true; // что было включено до режима полёта
    }

    bool airplaneShown(const Snapshot& s)
    {
        if (!airplaneOn(s))
            s_airByUs = false; // кто-то снова включил радиомодуль — режим снят
        return s_airByUs;
    }

    RadioTargets airplaneToggle(const Snapshot& s, bool* turnOn)
    {
        const bool on = !airplaneShown(s);
        RadioTargets t = airplaneTargets(on, s);
        if (on)
        {
            s_prevWifi = s.wifi.present && s.wifi.on;
            s_prevBt = s.bt.present && s.bt.on;
        }
        else if (s_prevWifi || s_prevBt)
        {
            t.wifi = s_prevWifi && s.wifi.present;
            t.bt = s_prevBt && s.bt.present;
        }
        s_airByUs = on;
        if (turnOn)
            *turnOn = on;
        return t;
    }

    bool batterySaver()
    {
        SYSTEM_POWER_STATUS ps = {};
        return GetSystemPowerStatus(&ps) && (ps.SystemStatusFlag & 1) != 0;
    }
}

// ---------- скорость сети ----------

namespace SysControl
{
NetRate NetMeter::sample()
{
    static const HMODULE lib = LoadLibraryW(L"iphlpapi.dll");
    using BestFn = DWORD(WINAPI*)(DWORD, DWORD*);
    using EntryFn = ULONG(WINAPI*)(PMIB_IF_ROW2);
    static const BestFn best = lib ? reinterpret_cast<BestFn>(GetProcAddress(lib, "GetBestInterface")) : nullptr;
    static const EntryFn entry = lib ? reinterpret_cast<EntryFn>(GetProcAddress(lib, "GetIfEntry2")) : nullptr;
    MIB_IF_ROW2 row{};
    DWORD index = 0;
    // Только спрашиваем у Windows, каким путём она пошла бы в интернет: сам адрес никто не трогает
    if (!best || !entry || best(0x08080808, &index) != NO_ERROR || (row.InterfaceIndex = index, entry(&row)) != NO_ERROR)
    {
        *this = {};
        return m_last;
    }
    static QElapsedTimer clock = [] { QElapsedTimer c; c.start(); return c; }();
    const qint64 now = clock.elapsed() + 1;
    const bool same = m_at && m_luid == row.InterfaceLuid.Value && row.InOctets >= m_in && row.OutOctets >= m_out;
    if (same && now - m_at < 300)
        return m_last;
    m_last.down = same ? (row.InOctets - m_in) * 1000.0 / (now - m_at) : -1;
    m_last.up = same ? (row.OutOctets - m_out) * 1000.0 / (now - m_at) : -1;
    m_last.kind = row.Type == IF_TYPE_IEEE80211 ? 1 : row.Type == IF_TYPE_ETHERNET_CSMACD ? 2 : 0;
    m_last.link = m_last.kind && row.ReceiveLinkSpeed < 1000000000000ull ? qint64(row.ReceiveLinkSpeed) : 0;
    m_luid = row.InterfaceLuid.Value;
    m_in = row.InOctets;
    m_out = row.OutOctets;
    m_at = now;
    return m_last;
}

QString megabits(double bytesPerSec)
{
    if (bytesPerSec < 0)
        return QStringLiteral("—");
    const double v = bytesPerSec * 8 / 1e6;
    return Lang::locale().toString(v, 'f', v < 9.95 ? 1 : 0);
}
}
