#include "EnergyUse.h"
#include "Config.h"
#include "Lang.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <numeric>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#include <realtimeapiset.h>

namespace Energy
{
namespace
{
constexpr double RestW = 40, SupplyLoss = 0.9; // плата, память, диски, вентиляторы; потери блока питания — оценка, не замер
constexpr double MaxW = 1500;                  // больше — сбой счётчика, а не расход
constexpr int WriteSec = 50;

QString s_test;

QString path()
{
    return s_test.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/energy.json") : s_test;
}

// Подключение к датчикам — в фоне: счётчики Windows и драйвер отвечают не сразу
struct Sensors
{
    using Dev = void*;
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER power = nullptr, energy = nullptr;
    int(__cdecl* gpuPower)(Dev, unsigned*) = nullptr;
    int(__cdecl* gpuEnergy)(Dev, unsigned long long*) = nullptr;
    std::vector<Dev> cards;
    std::atomic<bool> ready{false};
    std::thread init;

    Sensors()
    {
        init = std::thread([this] {
            openCpu();
            openGpu();
            ready = true;
        });
    }
    ~Sensors()
    {
        if (init.joinable())
            init.join();
        if (query)
            PdhCloseQuery(query);
    }

    void openCpu()
    {
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
        {
            query = nullptr;
            return;
        }
        if (PdhAddEnglishCounterW(query, L"\\Energy Meter(*)\\Power", 0, &power) != ERROR_SUCCESS)
            power = nullptr;
        if (PdhAddEnglishCounterW(query, L"\\Energy Meter(*)\\Energy", 0, &energy) != ERROR_SUCCESS)
            energy = nullptr;
        PdhCollectQueryData(query);
    }

    void openGpu()
    {
        const HMODULE lib = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!lib)
            return;
        const auto fn = [lib](const char* name) { return reinterpret_cast<void*>(GetProcAddress(lib, name)); };
        const auto start = reinterpret_cast<int(__cdecl*)()>(fn("nvmlInit_v2"));
        const auto count = reinterpret_cast<int(__cdecl*)(unsigned*)>(fn("nvmlDeviceGetCount_v2"));
        const auto card = reinterpret_cast<int(__cdecl*)(unsigned, Dev*)>(fn("nvmlDeviceGetHandleByIndex_v2"));
        gpuPower = reinterpret_cast<int(__cdecl*)(Dev, unsigned*)>(fn("nvmlDeviceGetPowerUsage"));
        gpuEnergy = reinterpret_cast<int(__cdecl*)(Dev, unsigned long long*)>(fn("nvmlDeviceGetTotalEnergyConsumption"));
        unsigned n = 0;
        if (!start || !count || !card || !gpuPower || start() != 0 || count(&n) != 0)
            return;
        for (unsigned i = 0; i < n; ++i)
            if (Dev d = nullptr; card(i, &d) == 0)
                cards.push_back(d);
    }

    // Сумма по процессорам целиком («…_PKG»); отдельные ядра и «_Total» не нужны
    static double packages(PDH_HCOUNTER c)
    {
        if (!c)
            return -1;
        DWORD size = 0, count = 0;
        PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, nullptr);
        if (!size)
            return -1;
        std::vector<BYTE> buf(size);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
        if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS)
            return -1;
        double sum = -1;
        for (DWORD i = 0; i < count; ++i)
            if (items[i].FmtValue.CStatus == ERROR_SUCCESS && QString::fromWCharArray(items[i].szName).endsWith(QLatin1String("_PKG"), Qt::CaseInsensitive))
                sum = std::max(0.0, sum) + items[i].FmtValue.doubleValue;
        return sum;
    }
};

Sensors& sensors()
{
    static Sensors s;
    return s;
}

QJsonArray hours(const std::array<double, 24>& a)
{
    QJsonArray out;
    for (const double v : a)
        out.append(qRound64(v * 1000) / 1000.0);
    return out;
}

std::array<double, 24> hoursFrom(const QJsonValue& v)
{
    std::array<double, 24> out{};
    const QJsonArray a = v.toArray();
    for (int i = 0; i < 24 && i < a.size(); ++i)
        out[i] = std::clamp(a[i].toDouble(), 0.0, MaxW);
    return out;
}

Day fromJson(const QJsonObject& o)
{
    Day d;
    d.date = QDate::fromString(o["date"].toString(), Qt::ISODate);
    d.cpu = hoursFrom(o["cpu"]);
    d.gpu = hoursFrom(o["gpu"]);
    d.prev = o["prev"].toDouble(-1);
    d.since = o["since"].toInt(-1);
    d.onSec = std::max(0.0, o["on"].toDouble());
    d.hasCpu = o["hasCpu"].toBool();
    d.hasGpu = o["hasGpu"].toBool();
    d.at = static_cast<qint64>(o["at"].toDouble());
    d.awake = o["awake"].toDouble();
    d.rawCpu = o["rawCpu"].toDouble(-1);
    d.rawGpu = o["rawGpu"].toDouble(-1);
    return d.date.isValid() ? d : Day();
}

QString daysPath() { return QFileInfo(path()).path() + QStringLiteral("/energy-days.json"); }

bool writeJson(const QString& file, const QJsonObject& o)
{
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) > 0 && f.commit();
}

// Дописать прожитые дни. false — файл сейчас не прочитать или не записать: день остаётся в energy.json до следующего раза
bool keepDays(const QMap<QDate, Past>& days)
{
    if (days.isEmpty())
        return true;
    bool ok = true;
    QJsonObject o = readJsonFile(daysPath(), &ok);
    if (!ok)
        return false;
    for (auto it = days.cbegin(); it != days.cend(); ++it)
        o[it.key().toString(Qt::ISODate)] = QJsonArray{std::round(it->cpu * 10) / 10, std::round(it->gpu * 10) / 10, std::round(it->onSec)};
    return writeJson(daysPath(), o);
}

QJsonObject toJson(const Day& d)
{
    return {{"date", d.date.toString(Qt::ISODate)}, {"cpu", hours(d.cpu)}, {"gpu", hours(d.gpu)}, {"prev", d.prev}, {"since", d.since}, {"on", d.onSec},
            {"hasCpu", d.hasCpu}, {"hasGpu", d.hasGpu}, {"at", double(d.at)}, {"awake", d.awake}, {"rawCpu", d.rawCpu}, {"rawGpu", d.rawGpu}};
}

void toDate(Day& d, const QDate& date)
{
    if (d.date == date)
        return;
    d.prev = d.date.addDays(1) == date && d.any() ? d.total() : -1;
    if (d.date.isValid() && d.total() > 0)
    {
        const double cpu = std::accumulate(d.cpu.begin(), d.cpu.end(), 0.0);
        d.done.insert(d.date, {cpu, d.total() - cpu, d.onSec});
    }
    d.date = date;
    d.cpu = {};
    d.gpu = {};
    d.since = -1;
    d.onSec = 0;
}
}

double Day::total() const
{
    return std::accumulate(gpu.begin(), gpu.end(), std::accumulate(cpu.begin(), cpu.end(), 0.0));
}

double Day::whole() const
{
    return hasCpu && hasGpu && total() > 0 ? (total() + RestW * onSec / 3600) / SupplyLoss : -1;
}

double wholeWatts(double cpuW, double gpuW) { return cpuW >= 0 && gpuW >= 0 ? (cpuW + gpuW + RestW) / SupplyLoss : -1; }

void advance(Day& d, const Reading& r)
{
    const qint64 at = r.now.toMSecsSinceEpoch();
    d.hasCpu = d.hasCpu || r.rawCpu >= 0 || r.cpuW >= 0;
    d.hasGpu = d.hasGpu || r.rawGpu >= 0 || r.gpuW >= 0;
    const auto remember = [&](bool reboot) {
        d.at = at;
        d.awake = r.awake;
        // Датчик молчит (видеокарта при работе от батареи): прошлое показание остаётся, после перезагрузки счёт идёт с нуля
        d.rawCpu = r.rawCpu >= 0 ? r.rawCpu : (reboot && d.rawCpu >= 0 ? 0 : d.rawCpu);
        d.rawGpu = r.rawGpu >= 0 ? r.rawGpu : (reboot && d.rawGpu >= 0 ? 0 : d.rawGpu);
    };
    if (!d.at || d.date > r.now.date()) // первый запуск или часы перевели на день назад
    {
        const bool cpu = d.hasCpu, gpu = d.hasGpu;
        d = Day();
        d.hasCpu = cpu;
        d.hasGpu = gpu;
        d.date = r.now.date();
        d.since = r.now.time().msecsSinceStartOfDay() / 1000;
        remember(false);
        return;
    }
    const bool reboot = r.awake < d.awake - 1;
    // Расход лёг на время, когда компьютер не спал: оно всегда вплотную к «сейчас»
    const double span = std::min((at - d.at) / 1000.0, reboot ? r.awake : r.awake - d.awake);
    if (span <= 0)
    {
        toDate(d, r.now.date());
        remember(reboot);
        return;
    }
    const auto delta = [&](double raw, double last, double w) {
        double wh = 0;
        if (raw < 0)
            wh = w >= 0 && span <= 180 ? w * span / 3600 : 0; // карта без своего накопителя
        else if (last >= 0)
            wh = reboot || raw < last ? raw : raw - last;
        return wh * 3600 / span > MaxW ? 0 : wh;
    };
    const double cpu = delta(r.rawCpu, d.rawCpu, r.cpuW), gpu = delta(r.rawGpu, d.rawGpu, r.gpuW);
    QDateTime t = r.now.addMSecs(-qRound64(span * 1000));
    while (t < r.now)
    {
        QDateTime next = QDateTime(t.date(), QTime(t.time().hour(), 0), t.timeZone()).addSecs(3600);
        if (next > r.now || next <= t)
            next = r.now;
        const double sec = t.msecsTo(next) / 1000.0;
        if (t.date() >= d.date)
        {
            toDate(d, t.date());
            d.cpu[t.time().hour()] += cpu * sec / span;
            d.gpu[t.time().hour()] += gpu * sec / span;
            d.onSec += sec;
        }
        t = next;
    }
    toDate(d, r.now.date());
    remember(reboot);
}

// «сейчас ЦП, сейчас ГП, накоплено ЦП, накоплено ГП» через пробел
bool parseLine(const QByteArray& line, Reading& r)
{
    const QList<QByteArray> a = line.simplified().split(' ');
    if (a.size() != 4)
        return false;
    double v[4];
    for (int i = 0; i < 4; ++i)
    {
        bool ok = false;
        v[i] = a[i].toDouble(&ok);
        if (!ok)
            return false;
    }
    r.cpuW = v[0];
    r.gpuW = v[1];
    r.rawCpu = v[2];
    r.rawGpu = v[3];
    return true;
}

// Показания из процесса --energy-feed. Никто не спрашивал 6 с (меню закрыто) — процесс закрываем
class Feeder : public QObject
{
public:
    static Feeder& get()
    {
        static auto* f = new Feeder;
        return *f;
    }
    void ask()
    {
        m_idle.start();
        if (m_proc.state() != QProcess::NotRunning || (m_failed && ++m_skip % 30))
            return;
        have = false;
        m_proc.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--energy-feed")}, QIODevice::ReadOnly);
    }
    bool have = false;
    Reading last;

private:
    Feeder() : QObject(QCoreApplication::instance()), m_proc(this), m_idle(this)
    {
        m_proc.setStandardErrorFile(QProcess::nullDevice());
        m_proc.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->startupInfo->dwFlags |= STARTF_FORCEOFFFEEDBACK; });
        connect(&m_proc, &QProcess::readyReadStandardOutput, this, [this] {
            while (m_proc.canReadLine())
                if (parseLine(m_proc.readLine(), last))
                {
                    have = true;
                    m_failed = false;
                }
        });
        const auto gone = [this] {
            if (!m_stopping)
                m_failed = true; // упал или не запустился — следующая попытка не сразу
            m_stopping = false;
            have = false;
        };
        connect(&m_proc, &QProcess::finished, this, gone);
        connect(&m_proc, &QProcess::errorOccurred, this, [this, gone](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                gone();
        });
        m_idle.setSingleShot(true);
        m_idle.setInterval(6000);
        connect(&m_idle, &QTimer::timeout, this, [this] {
            if (m_proc.state() == QProcess::NotRunning)
                return;
            m_stopping = true;
            m_proc.kill(); // он только читает датчики: терять нечего
        });
    }
    ~Feeder() override
    {
        m_proc.disconnect(this);
        m_proc.kill();
        m_proc.waitForFinished(500);
    }
    QProcess m_proc;
    QTimer m_idle;
    bool m_failed = false, m_stopping = false;
    int m_skip = 0;
};

bool s_remote = false;
void setRemote(bool on) { s_remote = on; }

bool ready()
{
    if (!s_remote)
        return sensors().ready;
    Feeder::get().ask();
    return Feeder::get().have;
}

bool desktop()
{
    SYSTEM_POWER_STATUS ps{};
    return GetSystemPowerStatus(&ps) && (ps.BatteryFlag & 128);
}

Reading read()
{
    Reading r;
    r.now = QDateTime::currentDateTime();
    ULONGLONG awake = 0;
    QueryUnbiasedInterruptTime(&awake);
    r.awake = awake / 1e7;
    if (s_remote)
    {
        Feeder& f = Feeder::get();
        f.ask();
        if (f.have)
        {
            r.cpuW = f.last.cpuW;
            r.gpuW = f.last.gpuW;
            r.rawCpu = f.last.rawCpu;
            r.rawGpu = f.last.rawGpu;
        }
        return r;
    }
    Sensors& s = sensors();
    if (!s.ready)
        return r;
    if (s.query && PdhCollectQueryData(s.query) == ERROR_SUCCESS)
    {
        if (const double mw = Sensors::packages(s.power); mw >= 0)
            r.cpuW = mw / 1000;
        if (const double pwh = Sensors::packages(s.energy); pwh >= 0)
            r.rawCpu = pwh / 1e12;
    }
    SYSTEM_POWER_STATUS ps{};
    if (GetSystemPowerStatus(&ps) && ps.ACLineStatus == 0)
        return r; // от батареи видеокарту не трогаем: опрос не даёт ей уснуть
    for (const Sensors::Dev c : s.cards)
    {
        unsigned mw = 0;
        unsigned long long mj = 0;
        if (s.gpuPower(c, &mw) == 0)
            r.gpuW = std::max(0.0, r.gpuW) + mw / 1000.0;
        if (s.gpuEnergy && s.gpuEnergy(c, &mj) == 0)
            r.rawGpu = std::max(0.0, r.rawGpu) + mj / 3.6e6;
    }
    return r;
}

int feed()
{
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE || GetFileType(out) != FILE_TYPE_PIPE)
        return 1; // запустили руками: показывать некому
    for (int k = 0; k < 1000 && !ready(); ++k)
        Sleep(10);
    for (;;)
    {
        const Reading r = read();
        const QByteArray line = QByteArray::number(r.cpuW, 'g', 12) + ' ' + QByteArray::number(r.gpuW, 'g', 12) + ' ' + QByteArray::number(r.rawCpu, 'g', 15) + ' '
                                + QByteArray::number(r.rawGpu, 'g', 15) + '\n';
        DWORD n = 0;
        if (!WriteFile(out, line.constData(), static_cast<DWORD>(line.size()), &n, nullptr))
            return 0; // меню закрылось или упало
        Sleep(1000);
    }
}

Day record(const Reading& r)
{
    const FileLock lock;
    bool ok = true;
    const QString file = path();
    Day d = fromJson(readJsonFile(file, &ok));
    if (!ok)
        return d;
    const qint64 age = r.now.toMSecsSinceEpoch() - d.at;
    if ((r.cpuW < 0 && r.gpuW < 0 && r.rawCpu < 0 && r.rawGpu < 0) || (d.at && d.date == r.now.date() && age >= 0 && age < WriteSec * 1000))
        return d;
    advance(d, r);
    QDir().mkpath(QFileInfo(file).path());
    if (keepDays(d.done))
        writeJson(file, toJson(d));
    return d;
}

QMap<QDate, Past> history()
{
    const FileLock lock;
    QMap<QDate, Past> out;
    const QJsonObject o = readJsonFile(daysPath());
    for (auto it = o.begin(); it != o.end(); ++it)
        if (const QDate date = QDate::fromString(it.key(), Qt::ISODate); date.isValid())
        {
            const QJsonArray a = it->toArray();
            out.insert(date, {a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()});
        }
    return out;
}

QString watts(double w) { return w < 0 ? QStringLiteral("—") : TXT("%1 Вт").arg(qRound(w)); }

QString amount(double wh)
{
    if (wh < 0)
        return QStringLiteral("—");
    return wh < 99.5 ? TXT("%1 Вт·ч").arg(qRound(wh)) : TXT("%1 кВт·ч").arg(Lang::locale().toString(wh / 1000, 'f', wh < 9995 ? 2 : 1));
}

QString tip(const Reading& r, const Day& d)
{
    if (!d.any() && r.cpuW < 0 && r.gpuW < 0)
        return ready() ? TXT("На этом компьютере нет датчиков мощности") : QString();
    QStringList out;
    if (r.cpuW >= 0)
        out << TXT("Процессор: %1").arg(watts(r.cpuW));
    if (r.gpuW >= 0)
        out << TXT("Видеокарта: %1").arg(watts(r.gpuW));
    if (d.since >= 0)
        out << TXT("Сегодня с %1: %2").arg(QTime(0, 0).addSecs(d.since).toString(QStringLiteral("HH:mm")), amount(d.total()));
    else
        out << TXT("Сегодня: %1").arg(amount(d.total()));
    if (d.prev >= 0)
        out << TXT("Вчера: %1").arg(amount(d.prev));
    if (const double w = wholeWatts(r.cpuW, r.gpuW); w >= 0 && desktop())
        out << TXT("Весь компьютер, прикидка: ≈ %1").arg(watts(w));
    return out.join(QLatin1Char('\n'));
}

Day demo()
{
    Day d;
    d.date = QDate(2026, 12, 23);
    d.hasCpu = d.hasGpu = true;
    d.cpu = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 14, 42, 45, 52, 58, 60, 55, 44, 41, 46, 34, 0};
    d.gpu = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 14, 15, 60, 190, 210, 120, 14, 14, 15, 12, 0};
    d.onSec = 10.5 * 3600;
    d.prev = 940;
    return d;
}

QStringList selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("электричество: ") + QString::fromUtf8(what);
    };
    const auto near_ = [](double a, double b) { return std::abs(a - b) < 0.01; };
    {
        Reading r;
        check(parseLine("41.5 -1 262.9166 133.5\r\n", r) && near_(r.cpuW, 41.5) && r.gpuW == -1 && near_(r.rawGpu, 133.5), "строка датчиков читается");
        check(!parseLine("41.5 abc 1 2\n", r) && !parseLine("41.5 2\n", r), "испорченная строка датчиков не берётся");
    }
    const auto rd = [](int day, int h, int m, double awake, double cpu, double gpu) {
        Reading r;
        r.now = QDateTime(QDate(2026, 12, day), QTime(h, m));
        r.awake = awake;
        r.rawCpu = cpu;
        r.rawGpu = gpu;
        return r;
    };
    Day d;
    advance(d, rd(23, 10, 30, 1000, 500, 300));
    check(d.total() == 0 && d.since == 10 * 3600 + 1800, "первый запуск: прежнее не выдумываем");
    advance(d, rd(23, 11, 30, 4600, 560, 330));
    check(near_(d.cpu[10], 30) && near_(d.cpu[11], 30) && near_(d.gpu[10], 15) && near_(d.onSec, 3600), "расход делится по часам");
    check(near_(d.whole(), (90 + 40) / 0.9), "прикидка на весь компьютер");
    // Спал с 11:31 до 15:30: расход последней минуты перед сном и минуты после — не на часы сна
    advance(d, rd(23, 15, 30, 4720, 562, 331));
    check(near_(d.cpu[13], 0) && near_(d.cpu[15], 2) && near_(d.onSec, 3720), "сон не считается работой");
    advance(d, rd(23, 16, 0, 600, 5, 3)); // перезагрузка: счётчики с нуля
    check(near_(d.cpu[15], 7) && near_(d.total(), 101), "после перезагрузки берём всё новое показание");
    advance(d, rd(23, 16, 1, 660, 90000, 3));
    check(near_(d.total(), 101), "сбой счётчика не попадает в день");
    d.rawCpu = 5;
    advance(d, rd(23, 23, 30, 27600, 105, 3));
    const double day1 = d.total();
    advance(d, rd(24, 0, 30, 31200, 145, 3));
    check(d.date == QDate(2026, 12, 24) && near_(d.total(), 20) && near_(d.prev, day1 + 20) && d.since == -1, "полночь: новый день, вчера — итог");
    advance(d, rd(27, 9, 0, 60, 1, 0));
    check(d.prev < 0 && near_(d.total(), 1), "пропущенные дни — не «вчера»");
    Reading w = rd(27, 9, 1, 120, 2, -1);
    w.gpuW = 60;
    advance(d, w);
    check(near_(d.gpu[9], 1), "карта без накопителя: мощность на время");
    Day only;
    advance(only, rd(27, 9, 0, 60, 1, -1));
    advance(only, rd(27, 9, 10, 660, 11, -1));
    check(only.hasCpu && !only.hasGpu && only.whole() < 0 && near_(only.total(), 10), "одна видеокарта или один процессор: прикидки нет");

    QTemporaryDir tmp;
    s_test = tmp.filePath(QStringLiteral("w/energy.json"));
    record(rd(27, 10, 0, 1000, 10, 10));
    record(rd(27, 10, 2, 1120, 12, 11));
    const Day two = record(rd(27, 10, 2, 1121, 50, 50)); // второй процесс сразу следом
    check(near_(two.total(), 3) && QFileInfo::exists(s_test), "запись в файл: два процесса не считают дважды");
    check(history().isEmpty(), "сегодняшний день в историю не идёт");
    record(rd(28, 0, 30, 1120 + 870 * 60 - 60, 50 + 87, 50 + 29));
    const QMap<QDate, Past> past = history();
    check(past.size() == 1 && past.firstKey().day() == 27 && past.first().cpu > past.first().gpu && past.first().gpu > 0 && past.first().onSec > 0, "прожитый день остался в истории");
    record(rd(29, 9, 0, 1120 + 880 * 60, 50 + 90, 50 + 30));
    check(history().size() == 2 && history().first().cpu == past.first().cpu, "следующий день дописан, прежний не тронут");
    s_test.clear();
    check(amount(85) == TXT("%1 Вт·ч").arg(85) && amount(1158).contains(QLatin1String("16")), "единицы");
    return bad;
}
}
