#include "MonitorLight.h"
#include "SysControl.h"

#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <physicalmonitorenumerationapi.h>
#include <lowlevelmonitorconfigurationapi.h>

namespace
{
    constexpr BYTE VcpLuminance = 0x10;
    constexpr int DdcPauseMs = 50;   // по стандарту DDC/CI монитору нужна пауза между командами
    constexpr int ReadTries = 3;

    QMutex s_bus;                    // обмен строго по одному
    QHash<QString, DWORD> s_max;     // наибольшее значение монитора, под s_bus

    struct Target
    {
        QString key, name;
        bool internal = false;
    };

    // Имя источника Windows (\\.\DISPLAY1) → мониторы на нём; при повторе экранов их несколько
    QHash<QString, QList<Target>> targets()
    {
        QHash<QString, QList<Target>> out;
        UINT32 np = 0, nm = 0;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths;
        std::vector<DISPLAYCONFIG_MODE_INFO> modes;
        LONG rc = ERROR_INSUFFICIENT_BUFFER;
        for (int i = 0; i < 3 && rc == ERROR_INSUFFICIENT_BUFFER; ++i) // экраны могли смениться между двумя вызовами
        {
            if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS)
                return out;
            paths.resize(np);
            modes.resize(nm);
            rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr);
        }
        if (rc != ERROR_SUCCESS)
            return out;
        for (UINT32 i = 0; i < np; ++i)
        {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME src = {};
            src.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(src), paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id};
            DISPLAYCONFIG_TARGET_DEVICE_NAME dst = {};
            dst.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(dst), paths[i].targetInfo.adapterId, paths[i].targetInfo.id};
            if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS || DisplayConfigGetDeviceInfo(&dst.header) != ERROR_SUCCESS)
                continue;
            const auto t = dst.outputTechnology;
            out[QString::fromWCharArray(src.viewGdiDeviceName)].append(
                {QString::fromWCharArray(dst.monitorDevicePath), QString::fromWCharArray(dst.monitorFriendlyDeviceName).trimmed(),
                 t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL || t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED
                     || t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED || t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS});
        }
        return out;
    }

    // Обойти внешние мониторы: f(ручка, монитор)
    template <class F>
    void eachExternal(F f)
    {
        std::vector<HMONITOR> mons;
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
            reinterpret_cast<std::vector<HMONITOR>*>(p)->push_back(m);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&mons));
        const auto all = targets();
        for (const HMONITOR m : mons)
        {
            MONITORINFOEXW mi = {};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(m, &mi))
                continue;
            const QList<Target> ts = all.value(QString::fromWCharArray(mi.szDevice));
            if (!std::any_of(ts.cbegin(), ts.cend(), [](const Target& t) { return !t.internal; }))
                continue;
            DWORD n = 0;
            if (!GetNumberOfPhysicalMonitorsFromHMONITOR(m, &n) || n == 0)
                continue;
            std::vector<PHYSICAL_MONITOR> phys(n);
            if (!GetPhysicalMonitorsFromHMONITOR(m, n, phys.data()))
                continue;
            for (DWORD i = 0; i < n; ++i)
                if (static_cast<qsizetype>(i) < ts.size() && !ts[i].internal)
                    f(phys[i].hPhysicalMonitor, ts[i]);
            DestroyPhysicalMonitors(n, phys.data());
        }
    }

    bool readRaw(HANDLE h, DWORD* cur, DWORD* max)
    {
        for (int i = 0; i < ReadTries; ++i)
        {
            if (i > 0)
                Sleep(DdcPauseMs);
            MC_VCP_CODE_TYPE type = MC_SET_PARAMETER;
            if (GetVCPFeatureAndVCPFeatureReply(h, VcpLuminance, &type, cur, max) && *max > 0)
                return true;
        }
        return false;
    }

    QList<MonitorLight::Screen> readAll()
    {
        QMutexLocker lock(&s_bus);
        QList<MonitorLight::Screen> out;
        if (const int b = SysControl::builtinBrightness(); b >= 0)
            out.append({QLatin1String(MonitorLight::Builtin), QString(), b});
        eachExternal([&out](HANDLE h, const Target& t) {
            DWORD cur = 0, max = 0;
            const bool ok = readRaw(h, &cur, &max);
            if (ok)
                s_max[t.key] = max;
            out.append({t.key, t.name, ok ? MonitorLight::toPct(cur, max) : -1});
        });
        return out;
    }

    bool writeAll(const QMap<QString, int>& want)
    {
        QMutexLocker lock(&s_bus);
        bool ok = true;
        qsizetype done = 0;
        if (const auto b = want.constFind(QLatin1String(MonitorLight::Builtin)); b != want.cend())
        {
            ok = SysControl::setBrightness(*b);
            ++done;
        }
        if (done == want.size())
            return ok;
        eachExternal([&](HANDLE h, const Target& t) {
            const auto it = want.constFind(t.key);
            if (it == want.cend())
                return;
            ++done;
            const DWORD max = s_max.value(t.key, 100);
            ok = SetVCPFeature(h, VcpLuminance, MonitorLight::toRaw(*it, max)) && ok;
        });
        Sleep(DdcPauseMs);
        return ok && done == want.size();
    }
}

MonitorLight* MonitorLight::get()
{
    static auto* one = new MonitorLight; // живёт до конца процесса: фоновый поток может ответить уже при выходе
    return one;
}

int MonitorLight::average(const QList<Screen>& s)
{
    if (s.isEmpty())
        return -1;
    int sum = 0;
    for (const Screen& x : s)
        sum += x.pct;
    return qRound(sum / static_cast<double>(s.size()));
}

QList<MonitorLight::Screen> MonitorLight::merge(const QList<Screen>& old, const QList<Screen>& fresh)
{
    QList<Screen> out;
    for (Screen s : fresh)
    {
        if (s.pct < 0)
            for (const Screen& o : old)
                if (o.key == s.key)
                    s.pct = o.pct;
        if (s.pct >= 0)
            out.append(s);
    }
    return out;
}

void MonitorLight::refresh(int maxAgeMs)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (maxAgeMs > 0 && m_readAt >= 0 && now - m_readAt < maxAgeMs)
        return;
    if (m_reading || m_writing || !m_pending.isEmpty())
    {
        m_again = m_again || maxAgeMs == 0;
        return;
    }
    m_reading = true;
    m_readAt = now;
    const quint64 edits = m_edits;
    SysControl::runAsync<QList<Screen>>(this, [] { return readAll(); }, [this, edits](QList<Screen> fresh) {
        m_reading = false;
        if (edits == m_edits) // пока читали, человек двинул ползунок — его значение важнее
        {
            const QList<Screen> next = merge(m_screens, fresh);
            if (next != m_screens)
            {
                m_screens = next;
                emit changed();
            }
        }
        pump();
    });
}

void MonitorLight::set(const QString& key, int pct)
{
    pct = std::clamp(pct, 0, 100);
    bool any = false;
    for (Screen& s : m_screens)
        if ((key.isEmpty() || s.key == key) && s.pct != pct)
        {
            s.pct = pct;
            m_pending[s.key] = pct;
            any = true;
        }
    if (!any)
        return;
    ++m_edits;
    pump();
    emit changed();
}

void MonitorLight::shift(int add)
{
    const QList<Screen> now = m_screens;
    for (const Screen& s : now)
        set(s.key, s.pct + add);
}

void MonitorLight::noteBuiltin(int pct)
{
    if (pct < 0 || m_writing || !m_pending.isEmpty())
        return;
    for (Screen& s : m_screens)
        if (s.key == QLatin1String(Builtin) && s.pct != pct)
        {
            s.pct = pct;
            emit changed();
            return;
        }
}

void MonitorLight::pump()
{
    if (m_writing || m_reading)
        return;
    if (m_pending.isEmpty())
    {
        if (m_again || m_failed) // монитор не принял команду — показать, что на нём на самом деле
        {
            m_again = m_failed = false;
            refresh();
        }
        return;
    }
    const QMap<QString, int> want = std::exchange(m_pending, {});
    m_writing = true;
    SysControl::runAsync<bool>(this, [want] { return writeAll(want); }, [this](bool ok) {
        m_writing = false;
        m_failed = m_failed || !ok;
        pump();
    });
}
