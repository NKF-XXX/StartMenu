#include "SystemStats.h"
#include "Lang.h"

#include <QLocale>
#include <QStringList>

#include <QElapsedTimer>

#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <windows.h>
#include <dxgi.h>
#include <cwchar>
#include <pdh.h>
#include <algorithm>
#include <map>
#include <string_view>
#include <vector>

const wchar_t* SystemStats::gpuEngine(const wchar_t* instance)
{
    const wchar_t* at = instance ? wcsstr(instance, L"_luid") : nullptr;
    return at ? at : L"";
}

SystemStats::SystemStats()
{
    m_init = std::thread([this] { initGpu(); });
}

SystemStats::~SystemStats()
{
    if (m_init.joinable())
        m_init.join();
    if (m_query)
        PdhCloseQuery(static_cast<PDH_HQUERY>(m_query));
}

void SystemStats::initGpu()
{
    PDH_HQUERY q = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &q) != ERROR_SUCCESS)
        return;
    PDH_HCOUNTER c = nullptr;
    // Все движки видеокарты: рендер на CUDA и OptiX идёт мимо движка 3D
    if (PdhAddEnglishCounterW(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &c) != ERROR_SUCCESS)
    {
        PdhCloseQuery(q);
        return;
    }
    PdhCollectQueryData(q);
    m_query = q;
    m_gpuCounter = c;
    m_gpuReady = true;
}

void SystemStats::setFake(int cpu, double ramUsed, double ramTotal, int gpu, double diskFree, double netDown, double netUp)
{
    m_fake = true;
    m_netDown = netDown;
    m_netUp = netUp;
    m_cpu = cpu;
    m_ramUsed = ramUsed;
    m_ramTotal = ramTotal;
    m_gpu = gpu;
    m_diskFree = diskFree;
}

// Сеть: сумма байт по всем работающим адаптерам (без петли и служебных фильтров), скорость — по разнице между замерами.
// iphlpapi подгружаем на лету, чтобы не менять сборку; админ-права не нужны.
void SystemStats::sampleNet()
{
    using GetFn = ULONG(WINAPI*)(PMIB_IF_TABLE2*);
    using FreeFn = VOID(WINAPI*)(PVOID);
    static HMODULE lib = LoadLibraryW(L"iphlpapi.dll");
    static GetFn getTable = lib ? reinterpret_cast<GetFn>(GetProcAddress(lib, "GetIfTable2")) : nullptr;
    static FreeFn freeTable = lib ? reinterpret_cast<FreeFn>(GetProcAddress(lib, "FreeMibTable")) : nullptr;
    if (!getTable || !freeTable)
        return;
    PMIB_IF_TABLE2 t = nullptr;
    if (getTable(&t) != NO_ERROR || !t)
        return;
    unsigned long long in = 0, out = 0;
    for (ULONG i = 0; i < t->NumEntries; ++i)
    {
        const MIB_IF_ROW2& r = t->Table[i];
        if (r.OperStatus != IfOperStatusUp || r.Type == IF_TYPE_SOFTWARE_LOOPBACK || r.InterfaceAndOperStatusFlags.FilterInterface)
            continue;
        in += r.InOctets;
        out += r.OutOctets;
    }
    freeTable(t);
    static QElapsedTimer clock = [] { QElapsedTimer c; c.start(); return c; }();
    const long long now = clock.elapsed();
    if (m_netTick && now > m_netTick && in >= m_netIn && out >= m_netOut)
    {
        const double sec = (now - m_netTick) / 1000.0;
        m_netDown = (in - m_netIn) / sec;
        m_netUp = (out - m_netOut) / sec;
    }
    m_netIn = in;
    m_netOut = out;
    m_netTick = now;
}

void SystemStats::sample()
{
    if (m_fake)
        return;
    // ЦП: доля «не простоя» между замерами
    FILETIME idle, kernel, user;
    if (GetSystemTimes(&idle, &kernel, &user))
    {
        auto u64 = [](const FILETIME& f) { return (ULONGLONG(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
        const ULONGLONG i = u64(idle), t = u64(kernel) + u64(user);
        if (m_total && t > m_total)
            m_cpu = int(100.0 * (1.0 - double(i - m_idle) / double(t - m_total)) + 0.5);
        m_idle = i;
        m_total = t;
    }
    // Память
    MEMORYSTATUSEX ms = {sizeof(ms)};
    if (GlobalMemoryStatusEx(&ms))
    {
        m_ramTotal = ms.ullTotalPhys / 1073741824.0;
        m_ramUsed = (ms.ullTotalPhys - ms.ullAvailPhys) / 1073741824.0;
    }
    // Диск C
    ULARGE_INTEGER freeBytes, totalBytes;
    if (GetDiskFreeSpaceExW(L"C:\\", &freeBytes, &totalBytes, nullptr))
    {
        m_diskFree = freeBytes.QuadPart / 1073741824.0;
        m_diskTotal = totalBytes.QuadPart / 1073741824.0;
    }
    sampleNet();
    sampleVram();   // вместе с ним счётчики и собираются — ниже повторный сбор нужен для загрузки ГП
    // Видеокарта
    if (m_gpuReady && m_query && PdhCollectQueryData(static_cast<PDH_HQUERY>(m_query)) == ERROR_SUCCESS)
    {
        DWORD size = 0, count = 0;
        PdhGetFormattedCounterArrayW(static_cast<PDH_HCOUNTER>(m_gpuCounter), PDH_FMT_DOUBLE, &size, &count, nullptr);
        if (size)
        {
            std::vector<BYTE> buf(size);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
            if (PdhGetFormattedCounterArrayW(static_cast<PDH_HCOUNTER>(m_gpuCounter), PDH_FMT_DOUBLE, &size, &count, items) == ERROR_SUCCESS)
            {
                // Загрузка карты — самый занятый движок, как в диспетчере задач
                std::map<std::wstring_view, double> engines;
                double busiest = 0;
                for (DWORD k = 0; k < count; ++k)
                    if (items[k].FmtValue.CStatus == ERROR_SUCCESS && items[k].FmtValue.doubleValue > 0)
                        busiest = std::max(busiest, engines[gpuEngine(items[k].szName)] += items[k].FmtValue.doubleValue);
                m_gpu = qBound(0, int(busiest + 0.5), 100);
            }
        }
    }
}

// Занятая выделенная видеопамять всей системы — счётчик Windows (QueryVideoMemoryInfo видит только свой процесс);
// всего — по DXGI. Видеокарт может быть несколько: берём ту, у которой памяти больше.
void SystemStats::sampleVram()
{
    if (!m_gpuReady || !m_query)
        return;
    const auto query = static_cast<PDH_HQUERY>(m_query);
    if (!m_wantVram)
    {
        if (m_vramCounter)
            PdhRemoveCounter(static_cast<PDH_HCOUNTER>(m_vramCounter));
        m_vramCounter = nullptr;
        m_vramUsed = -1;
        return;
    }
    if (!m_vramCounter)
    {
        IDXGIFactory1* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))))
            return;
        SIZE_T most = 0;
        IDXGIAdapter1* adapter = nullptr;
        for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i)
        {
            DXGI_ADAPTER_DESC1 d{};
            if (SUCCEEDED(adapter->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && d.DedicatedVideoMemory > most)
            {
                most = d.DedicatedVideoMemory;
                swprintf_s(m_vramAdapter, L"luid_0x%08X_0x%08X", unsigned(d.AdapterLuid.HighPart), unsigned(d.AdapterLuid.LowPart));
            }
            adapter->Release();
        }
        factory->Release();
        PDH_HCOUNTER c = nullptr;
        if (!most || PdhAddEnglishCounterW(query, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &c) != ERROR_SUCCESS)
            return;
        m_vramTotal = most / 1073741824.0;
        m_vramCounter = c;
        PdhCollectQueryData(query);
    }
    const auto counter = static_cast<PDH_HCOUNTER>(m_vramCounter);
    DWORD size = 0, count = 0;
    PdhGetFormattedCounterArrayW(counter, PDH_FMT_LARGE, &size, &count, nullptr);
    if (!size)
        return;
    std::vector<BYTE> buf(size);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_LARGE, &size, &count, items) != ERROR_SUCCESS)
        return;
    long long used = -1;
    for (DWORD k = 0; k < count; ++k)
        if (items[k].FmtValue.CStatus == ERROR_SUCCESS && _wcsnicmp(items[k].szName, m_vramAdapter, wcslen(m_vramAdapter)) == 0)
            used = qMax(used, 0LL) + items[k].FmtValue.largeValue;
    if (used >= 0)
        m_vramUsed = used / 1073741824.0;
}

QString SystemStats::line(int metrics) const
{
    const QLocale ru = Lang::locale();
    QStringList parts;
    if ((metrics & 1) && m_cpu >= 0)
        parts << TXT("ЦП %1%").arg(qBound(0, m_cpu, 100));
    if ((metrics & 2) && m_ramTotal > 0)
        parts << TXT("ОЗУ %1 / %2 ГБ").arg(ru.toString(m_ramUsed, 'f', 1), ru.toString(m_ramTotal, 'f', 0));
    if ((metrics & 4) && m_gpu >= 0)
        parts << TXT("ГП %1%").arg(m_gpu);
    if ((metrics & 16) && m_vramUsed >= 0 && m_vramTotal > 0)
        parts << TXT("ВП %1 / %2 ГБ").arg(ru.toString(m_vramUsed, 'f', 1), ru.toString(m_vramTotal, 'f', 0));
    if ((metrics & 8) && m_diskFree >= 0)
        parts << TXT("C: %1 ГБ свободно").arg(qRound(m_diskFree));
    return parts.join(QStringLiteral("   ·   "));
}
