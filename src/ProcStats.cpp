#include "ProcStats.h"
#include "Lang.h"
#include "SystemStats.h"

#include <QHash>
#include <QRegularExpression>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <map>
#include <string_view>
#include <chrono>
#include <condition_variable>
#include <cwchar>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace ProcStats
{
namespace
{
    // То же, что SYSTEM_PROCESS_INFORMATION; в winternl.h нужные поля скрыты как «Reserved»
    struct ProcEntry
    {
        ULONG next;
        ULONG threads;
        LARGE_INTEGER privateWorkingSet;
        ULONG hardFaults;
        ULONG threadsHigh;
        ULONGLONG cycles;
        LARGE_INTEGER createTime;
        LARGE_INTEGER userTime;
        LARGE_INTEGER kernelTime;
        USHORT nameLength;       // в байтах
        USHORT nameMaximum;
        const wchar_t* name;
        LONG basePriority;
        HANDLE pid;
    };
    using QueryFn = LONG(NTAPI*)(int, PVOID, ULONG, PULONG);

    using ProcKey = std::pair<quint32, qint64>; // pid + CreateTime: сами pid повторяются

    struct Known
    {
        QString key;   // по чему складываем процессы
        QString name;
        QString exe;
    };

    QString fileBase(const QString& file)
    {
        const QString f = file.mid(file.lastIndexOf(QLatin1Char('\\')) + 1);
        return f.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) ? f.chopped(4) : f;
    }

    QString stripMarks(QString s)
    {
        static const QRegularExpression marks(QStringLiteral("\\((?:R|TM|C)\\)|[®™©]"), QRegularExpression::CaseInsensitiveOption);
        s.remove(marks);
        return s.simplified();
    }

    QString cleanName(const QString& description, const QString& file)
    {
        static const QRegularExpression exe(QStringLiteral("\\.exe$"), QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression bits(QStringLiteral("\\s*(?:\\((?:(?:32|64)[- ]?(?:bit|бит)|x64|x86)\\)|(?:32|64)-bit)$"),
                                             QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression year(QStringLiteral("\\s+(?:CC\\s+)?20\\d\\d$"));
        static const QRegularExpression letters(QStringLiteral("\\p{L}.*\\p{L}|\\p{L}\\d"));
        QString s = stripMarks(description);
        s.remove(exe);
        s.remove(bits);
        if (s.startsWith(QLatin1String("Adobe ")))
            s = s.mid(6);
        s.remove(year);
        s = s.trimmed();
        const bool junk = !letters.match(s).hasMatch() || s.size() > 60 || s.startsWith(QLatin1String("TODO"))
                          || s.startsWith(QLatin1Char('<')) || s.startsWith(QLatin1Char('{'));
        return junk ? fileBase(file) : s;
    }

    QString description(const QString& path)
    {
        const wchar_t* file = reinterpret_cast<const wchar_t*>(path.utf16());
        DWORD unused = 0;
        const DWORD size = GetFileVersionInfoSizeW(file, &unused);
        if (!size)
            return {};
        std::vector<BYTE> data(size);
        if (!GetFileVersionInfoW(file, 0, size, data.data()))
            return {};
        std::vector<DWORD> langs;
        struct Translation { WORD lang, page; };
        Translation* t = nullptr;
        UINT len = 0;
        if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&t), &len) && t)
            for (UINT i = 0; i < len / sizeof(Translation); ++i)
                langs.push_back(MAKELONG(t[i].page, t[i].lang));
        langs.push_back(0x040904B0); // у части программ Translation пуст или врёт
        langs.push_back(0x040904E4);
        for (DWORD l : langs)
        {
            wchar_t block[64];
            swprintf_s(block, L"\\StringFileInfo\\%08lx\\FileDescription", l);
            wchar_t* text = nullptr;
            UINT chars = 0;
            if (VerQueryValueW(data.data(), block, reinterpret_cast<void**>(&text), &chars) && text && chars)
            {
                const QString s = QString::fromWCharArray(text, int(wcsnlen(text, chars))).trimmed();
                if (!s.isEmpty())
                    return s;
            }
        }
        return {};
    }

    QString processPath(quint32 pid)
    {
        const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h)
            return {};
        wchar_t buf[1024];
        DWORD n = DWORD(std::size(buf));
        const bool ok = QueryFullProcessImageNameW(h, 0, buf, &n);
        CloseHandle(h);
        return ok ? QString::fromWCharArray(buf, int(n)) : QString();
    }

    bool isSystemName(const QString& base)
    {
        static const QStringList names = {
            "system", "secure system", "registry", "memory compression", "memcompression", "vmmemcompression",
            "smss", "csrss", "wininit", "winlogon", "services", "lsass", "lsaiso", "svchost", "dwm", "fontdrvhost",
            "msmpeng", "nissrv", "mpdefendercoreservice", "securityhealthservice", "sgrmbroker", "spoolsv", "audiodg",
            "wmiprvse", "wudfhost", "dllhost", "conhost", "sihost", "ctfmon", "taskhostw", "runtimebroker",
            "searchindexer", "searchprotocolhost", "searchfilterhost", "trustedinstaller", "tiworker", "wlanext",
            "aggregatorhost", "shellhost", "shellexperiencehost", "startmenuexperiencehost", "searchhost", "textinputhost",
            "applicationframehost", "securityhealthsystray", "crossdeviceresume", "unsecapp", "dashost", "backgroundtaskhost", "smartscreen", "sppsvc", "vssvc"};
        return names.contains(base.toLower());
    }

    class Collector
    {
    public:
        explicit Collector(QString systemName) : m_systemName(std::move(systemName))
        {
            m_query = reinterpret_cast<QueryFn>(reinterpret_cast<void*>(
                GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
            m_cpus = qMax<DWORD>(1, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
            wchar_t win[MAX_PATH] = {};
            GetSystemWindowsDirectoryW(win, MAX_PATH);
            m_windows = QString::fromWCharArray(win);
        }

        ~Collector()
        {
            if (m_pdh)
                PdhCloseQuery(m_pdh);
        }
        Collector(const Collector&) = delete;
        Collector& operator=(const Collector&) = delete;

        // Подключение счётчиков Windows медленное, поэтому отдельно от первого замера процессов
        void initCounters()
        {
            if (PdhOpenQueryW(nullptr, 0, &m_pdh) != ERROR_SUCCESS)
            {
                m_pdh = nullptr;
                return;
            }
            if (PdhAddEnglishCounterW(m_pdh, L"\\GPU Engine(*)\\Utilization Percentage", 0, &m_gpu) != ERROR_SUCCESS)
                m_gpu = nullptr;
            if (PdhAddEnglishCounterW(m_pdh, L"\\Processor Information(_Total)\\% Processor Performance", 0, &m_perf) != ERROR_SUCCESS)
                m_perf = nullptr;
            DWORD mhz = 0, size = sizeof(mhz);
            if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz",
                             RRF_RT_REG_DWORD, nullptr, &mhz, &size) == ERROR_SUCCESS)
                m_mhz = mhz;
            PdhCollectQueryData(m_pdh);
        }

        Snap sample()
        {
            Snap snap;
            QHash<quint32, double> gpu;
            readCounters(snap, gpu);
            if (!readProcesses())
                return snap;

            LARGE_INTEGER now, freq;
            QueryPerformanceCounter(&now);
            QueryPerformanceFrequency(&freq);
            // доступное процессорное время между замерами, в тех же единицах по 100 нс
            const double span = m_lastTick ? double(now.QuadPart - m_lastTick) / freq.QuadPart * 1e7 * m_cpus : 0;
            snap.ready = span > 0;
            m_lastTick = now.QuadPart;

            MEMORYSTATUSEX ms = {sizeof(ms)};
            GlobalMemoryStatusEx(&ms);
            const double total = double(ms.ullTotalPhys);

            QHash<ProcKey, qint64> times;
            QHash<ProcKey, Known> known;
            QHash<QString, App> apps;
            double cpuSum = 0;

            const BYTE* p = reinterpret_cast<const BYTE*>(m_buffer.data());
            for (;;)
            {
                const ProcEntry& e = *reinterpret_cast<const ProcEntry*>(p);
                const quint32 pid = quint32(reinterpret_cast<quintptr>(e.pid));
                if (pid) // 0 — простой процессора
                {
                    const ProcKey key(pid, e.createTime.QuadPart);
                    const qint64 busy = e.kernelTime.QuadPart + e.userTime.QuadPart;
                    times.insert(key, busy);

                    auto it = m_known.constFind(key);
                    const Known k = it != m_known.constEnd()
                                        ? it.value()
                                        : identify(pid, QString::fromWCharArray(e.name ? e.name : L"", e.name ? e.nameLength / 2 : 0));
                    known.insert(key, k);

                    App& a = apps[k.key];
                    if (a.name.isEmpty())
                    {
                        a.name = k.name;
                        a.exe = k.exe;
                    }
                    const auto prev = m_times.constFind(key);
                    if (span > 0 && prev != m_times.constEnd() && busy > prev.value())
                    {
                        const double cpu = 100.0 * double(busy - prev.value()) / span;
                        a.cpu += cpu;
                        cpuSum += cpu;
                    }
                    const double bytes = double(e.privateWorkingSet.QuadPart);
                    a.ramGb += bytes / 1073741824.0;
                    if (total > 0)
                        a.ram += 100.0 * bytes / total;
                    a.gpu += gpu.value(pid);
                }
                if (!e.next)
                    break;
                p += e.next;
            }
            // Умершие процессы из памяти выпадают сами
            m_times = std::move(times);
            m_known = std::move(known);

            // Одна программа из разных папок (службы NVIDIA, две версии пакета) — одна строка
            QHash<QString, int> rows;
            snap.apps.reserve(apps.size());
            for (const App& a : std::as_const(apps))
            {
                const auto row = rows.constFind(a.name);
                if (row == rows.constEnd())
                {
                    rows.insert(a.name, int(snap.apps.size()));
                    snap.apps.push_back(a);
                    continue;
                }
                App& sum = snap.apps[row.value()];
                if (a.exe.compare(sum.exe, Qt::CaseInsensitive) < 0)
                    sum.exe = a.exe; // порядок в QHash случайный, а путь у строки должен быть один и тот же
                sum.cpu += a.cpu;
                sum.ram += a.ram;
                sum.ramGb += a.ramGb;
                sum.gpu += a.gpu;
            }
            // Windows начисляет время тиками, на коротком промежутке сумма может чуть перевалить за 100
            const double scale = cpuSum > 100 ? 100.0 / cpuSum : 1.0;
            for (App& a : snap.apps)
            {
                a.cpu = qBound(0.0, a.cpu * scale, 100.0);
                a.ram = qBound(0.0, a.ram, 100.0);
                a.gpu = qBound(0.0, a.gpu, 100.0);
            }
            return snap;
        }

    private:
        bool readProcesses()
        {
            if (!m_query)
                return false;
            if (m_buffer.empty())
                m_buffer.resize(1 << 17); // в словах по 8 байт: 1 МБ
            for (int tries = 0; tries < 5; ++tries)
            {
                ULONG need = 0;
                const LONG status = m_query(5 /* SystemProcessInformation */, m_buffer.data(), ULONG(m_buffer.size() * 8), &need);
                if (status >= 0)
                    return true;
                if (status != LONG(0xC0000004)) // STATUS_INFO_LENGTH_MISMATCH
                    return false;
                m_buffer.resize(qMax<size_t>(need / 8 + 8192, m_buffer.size() * 3 / 2));
            }
            return false;
        }

        void readCounters(Snap& snap, QHash<quint32, double>& gpu)
        {
            if (!m_pdh || PdhCollectQueryData(m_pdh) != ERROR_SUCCESS)
                return;
            PDH_FMT_COUNTERVALUE v{};
            // NOCAP100: в турбо производительность больше 100 %
            if (m_perf && m_mhz && PdhGetFormattedCounterValue(m_perf, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, nullptr, &v) == ERROR_SUCCESS
                && (v.CStatus == PDH_CSTATUS_VALID_DATA || v.CStatus == PDH_CSTATUS_NEW_DATA))
            {
                const double ghz = v.doubleValue / 100.0 * m_mhz / 1000.0;
                if (ghz >= 0.2 && ghz <= 8.0)
                    snap.ghz = ghz;
            }
            if (!m_gpu)
                return;
            DWORD size = 0, count = 0;
            if (PdhGetFormattedCounterArrayW(m_gpu, PDH_FMT_DOUBLE, &size, &count, nullptr) != PDH_MORE_DATA || !size)
                return;
            m_gpuBuffer.resize(size / 8 + 1);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(m_gpuBuffer.data());
            if (PdhGetFormattedCounterArrayW(m_gpu, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS)
                return;
            const auto good = [items](DWORD i) {
                const DWORD st = items[i].FmtValue.CStatus;
                return (st == PDH_CSTATUS_VALID_DATA || st == PDH_CSTATUS_NEW_DATA) && items[i].FmtValue.doubleValue > 0;
            };
            // Доли берём с самого занятого движка карты: их сумма — та же загрузка, что в SystemStats::gpu()
            std::map<std::wstring_view, double> engines;
            std::wstring_view busy;
            double most = 0;
            for (DWORD i = 0; i < count; ++i)
                if (good(i))
                {
                    const std::wstring_view e = SystemStats::gpuEngine(items[i].szName);
                    if (const double load = engines[e] += items[i].FmtValue.doubleValue; load > most)
                    {
                        most = load;
                        busy = e;
                    }
                }
            for (DWORD i = 0; i < count; ++i)
            {
                // имя экземпляра: «pid_1234_luid_…_engtype_3D»
                if (good(i) && busy == SystemStats::gpuEngine(items[i].szName) && wcsncmp(items[i].szName, L"pid_", 4) == 0)
                    gpu[quint32(wcstoul(items[i].szName + 4, nullptr, 10))] += items[i].FmtValue.doubleValue;
            }
        }

        Known identify(quint32 pid, const QString& image)
        {
            const QString path = pid > 4 ? processPath(pid) : QString();
            const QString file = !path.isEmpty() ? path.mid(path.lastIndexOf(QLatin1Char('\\')) + 1)
                                 : !image.isEmpty() ? image
                                                    : QStringLiteral("System");
            // Чужой файл с системным именем из другой папки за систему не выдаём
            const bool defender = path.contains(QLatin1String("\\Windows Defender\\"), Qt::CaseInsensitive);
            if (defender || (isSystemName(fileBase(file)) && (path.isEmpty() || path.startsWith(m_windows, Qt::CaseInsensitive))))
                return {QStringLiteral("*system"), m_systemName, m_windows + QStringLiteral("\\System32\\svchost.exe")};
            if (path.isEmpty())
                return {file.toLower(), fileBase(file), file};

            const QString key = path.toLower();
            auto it = m_names.constFind(key);
            if (it == m_names.constEnd())
                it = m_names.insert(key, cleanName(description(path), file));
            return {key, it.value(), path};
        }

        QString m_systemName, m_windows;
        QueryFn m_query = nullptr;
        DWORD m_cpus = 1;
        DWORD m_mhz = 0;
        qint64 m_lastTick = 0;
        std::vector<ULONGLONG> m_buffer;
        std::vector<ULONGLONG> m_gpuBuffer;
        QHash<ProcKey, qint64> m_times;
        QHash<ProcKey, Known> m_known;
        QHash<QString, QString> m_names; // путь → название
        PDH_HQUERY m_pdh = nullptr;
        PDH_HCOUNTER m_gpu = nullptr;
        PDH_HCOUNTER m_perf = nullptr;
    };
}

double value(const App& a, Metric m)
{
    switch (m)
    {
    case Metric::Cpu: return a.cpu;
    case Metric::Ram: return a.ram;
    case Metric::Gpu: return a.gpu;
    }
    return 0;
}

Top top(const Snap& s, Metric m, double total, int limit)
{
    Top t;
    for (const App& a : s.apps)
        if (value(a, m) >= 0.05)
            t.apps.push_back(a);
    std::sort(t.apps.begin(), t.apps.end(), [m](const App& a, const App& b) {
        const double x = value(a, m), y = value(b, m);
        return x != y ? x > y : a.name < b.name;
    });
    if (t.apps.size() > qMax(0, limit))
        t.apps.resize(qMax(0, limit));
    double shown = 0;
    for (const App& a : t.apps)
        shown += value(a, m);
    t.rest = qMax(0.0, total - shown);
    return t;
}

QString shortCpu(QString raw)
{
    static const QRegularExpression tail(
        QStringLiteral("\\s*(?:@.*|,.*|\\b(?:with|w/)\\s.*|\\bRadeon\\s.*|\\b(?:\\d+|Dual|Quad|Six|Eight|Twelve|Sixteen)[- ]Cores?\\b.*)$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression words(QStringLiteral("\\b(?:\\d+(?:st|nd|rd|th) Gen|AMD|Intel|Genuine|CPU|APU|Processor)\\b"),
                                          QRegularExpression::CaseInsensitiveOption);
    QString s = stripMarks(raw);
    s.remove(tail);
    s.remove(words);
    return s.simplified();
}

QString shortGpu(QString raw)
{
    static const QRegularExpression words(QStringLiteral("\\b(?:NVIDIA|AMD|ATI|Intel|Corporation)\\b"), QRegularExpression::CaseInsensitiveOption);
    QString s = stripMarks(raw);
    s.remove(words);
    return s.simplified();
}

QString cpuName()
{
    static const QString name = [] {
        wchar_t buf[256] = {};
        DWORD size = sizeof(buf);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString",
                         RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
            return QString();
        return shortCpu(QString::fromWCharArray(buf));
    }();
    return name;
}

QString gpuName()
{
    static const QString name = [] {
        IDXGIFactory1* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))))
            return QString();
        SIZE_T most = 0;
        QString best;
        IDXGIAdapter1* adapter = nullptr;
        for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i)
        {
            DXGI_ADAPTER_DESC1 desc{};
            // у встроенной графики своей памяти может не быть вовсе — берём хоть её
            if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
                && (best.isEmpty() || desc.DedicatedVideoMemory > most))
            {
                most = desc.DedicatedVideoMemory;
                best = shortGpu(QString::fromWCharArray(desc.Description));
            }
            adapter->Release();
        }
        factory->Release();
        return best;
    }();
    return name;
}

struct Sampler::Impl
{
    Snap snap;           // только поток окна
    std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    bool stop = false;
    QString systemName;

    bool wait(std::chrono::steady_clock::time_point until)
    {
        std::unique_lock<std::mutex> lock(mutex);
        return !wake.wait_until(lock, until, [this] { return stop; });
    }
    bool stopped()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return stop;
    }
};

Sampler::Sampler(QObject* parent) : QObject(parent), d(std::make_unique<Impl>())
{
    d->systemName = TXT("Система Windows"); // перевод берём в потоке окна
}

Sampler::~Sampler()
{
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        d->stop = true;
    }
    d->wake.notify_all();
    if (d->thread.joinable())
        d->thread.join();
}

void Sampler::start()
{
    if (d->thread.joinable())
        return;
    d->thread = std::thread([this] {
        using namespace std::chrono;
        Collector collector(d->systemName);
        const auto publish = [this](Snap s) {
            QMetaObject::invokeMethod(this, [this, s = std::move(s)] {
                d->snap = s;
                emit changed();
            }, Qt::QueuedConnection);
        };
        const auto first = steady_clock::now();
        publish(collector.sample());
        if (d->stopped())
            return;
        collector.initCounters();
        // счётчикам тоже нужен промежуток между замерами
        auto next = std::max(first + milliseconds(300), steady_clock::now() + milliseconds(100));
        while (d->wait(next))
        {
            const auto begin = steady_clock::now();
            publish(collector.sample());
            next = begin + seconds(1);
        }
    });
}

const Snap& Sampler::snap() const { return d->snap; }

QStringList selfTest()
{
    QStringList fail;
    const auto check = [&fail](bool ok, const QString& what) { if (!ok) fail << what; };
    const auto equal = [&fail](const QString& got, const QString& want) {
        if (got != want)
            fail << QStringLiteral("«%1» вместо «%2»").arg(got, want);
    };
    const auto u = [](const char* s) { return QString::fromUtf8(s); };

    equal(shortCpu(u("AMD Ryzen 9 9950X 16-Core Processor            ")), u("Ryzen 9 9950X"));
    equal(shortCpu(u("AMD Ryzen 7 7840HS w/ Radeon 780M Graphics")), u("Ryzen 7 7840HS"));
    equal(shortCpu(u("AMD Ryzen 5 5600G with Radeon Graphics")), u("Ryzen 5 5600G"));
    equal(shortCpu(u("AMD Ryzen Threadripper PRO 5995WX 64-Cores")), u("Ryzen Threadripper PRO 5995WX"));
    equal(shortCpu(u("AMD FX(tm)-8350 Eight-Core Processor")), u("FX-8350"));
    equal(shortCpu(u("13th Gen Intel(R) Core(TM) i7-13700K")), u("Core i7-13700K"));
    equal(shortCpu(u("Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz")), u("Core i7-8700K"));
    equal(shortCpu(u("Intel(R) Xeon(R) CPU E5-2680 v4 @ 2.40GHz")), u("Xeon E5-2680 v4"));
    equal(shortCpu(u("Intel(R) Core(TM) Ultra 9 285K")), u("Core Ultra 9 285K"));
    equal(shortGpu(u("NVIDIA GeForce RTX 4080 SUPER")), u("GeForce RTX 4080 SUPER"));
    equal(shortGpu(u("AMD Radeon RX 7900 XTX")), u("Radeon RX 7900 XTX"));
    equal(shortGpu(u("AMD Radeon(TM) Graphics")), u("Radeon Graphics"));
    equal(shortGpu(u("Intel(R) UHD Graphics 770")), u("UHD Graphics 770"));
    equal(shortGpu(u("Intel(R) Arc(TM) A770 Graphics")), u("Arc A770 Graphics"));

    equal(cleanName(u("Adobe After Effects 2026"), u("AfterFX.exe")), u("After Effects"));
    equal(cleanName(u("Adobe Photoshop CC 2019"), u("Photoshop.exe")), u("Photoshop"));
    equal(cleanName(u("Google Chrome"), u("chrome.exe")), u("Google Chrome"));
    equal(cleanName(u("Blender (64-bit)"), u("blender.exe")), u("Blender"));
    equal(cleanName(u("node.exe"), u("node.exe")), u("node"));
    equal(cleanName(QString(), u("ffmpeg.exe")), u("ffmpeg"));
    equal(cleanName(u("TODO: <File description>"), u("tool.exe")), u("tool"));
    equal(cleanName(u(" - "), u("tool.exe")), u("tool"));

    Snap s;
    const auto add = [&s](const char* name, double cpu) {
        App a;
        a.name = QString::fromLatin1(name);
        a.cpu = cpu;
        s.apps.push_back(a);
    };
    add("small", 0.04);
    add("b", 10);
    add("a", 30);
    add("d", 1);
    add("c", 5);
    Top t = top(s, Metric::Cpu, 50);
    check(t.apps.size() == 3 && t.apps[0].name == u("a") && t.apps[1].name == u("b") && t.apps[2].name == u("c"), u("top: порядок или limit"));
    check(qAbs(t.rest - 5) < 1e-9, u("top: rest"));
    check(top(s, Metric::Cpu, 20).rest == 0, u("top: rest меньше нуля"));
    check(top(s, Metric::Cpu, 50, 10).apps.size() == 4, u("top: порог 0,05 %"));
    check(top(s, Metric::Gpu, 0).apps.isEmpty(), u("top: пустая видеокарта"));

    Collector c(u("system"));
    c.sample();
    Sleep(300);
    const Snap live = c.sample();
    check(live.ready && !live.apps.isEmpty(), u("живой замер пуст"));
    wchar_t self[1024] = {};
    GetModuleFileNameW(nullptr, self, DWORD(std::size(self)));
    const QString me = QString::fromWCharArray(self);
    double sum = 0;
    bool found = false;
    for (const App& a : live.apps)
    {
        sum += a.cpu;
        check(a.cpu >= 0 && a.cpu <= 100 && a.ram >= 0 && a.ram <= 100 && a.gpu >= 0 && a.gpu <= 100 && !a.name.isEmpty(),
              u("проценты вне 0…100 или пустое имя: ") + a.exe);
        // Рядом может работать то же меню из другого файла: строка у них общая, путь — одного из них
        if ((a.exe.compare(me, Qt::CaseInsensitive) == 0 || a.exe.section(u'\\', -1).startsWith(u"StartMenu", Qt::CaseInsensitive)) && a.ramGb > 0)
            found = true;
    }
    check(sum <= 101, u("сумма процессора %1").arg(sum));
    check(found, u("память своего процесса не найдена"));
    return fail;
}
}
