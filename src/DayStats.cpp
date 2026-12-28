#include "DayStats.h"

#include "Lang.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace
{
constexpr int DaySec = 86400;
constexpr qint64 MaxBytes = 2 * 1024 * 1024; // больше OpenDayTrace и сам не читает

constexpr auto AppExe = "OpenDayTrace.exe";

#ifdef _WIN32
QString regText(HKEY key, const wchar_t* sub, const wchar_t* value)
{
    wchar_t buf[1024];
    DWORD size = sizeof(buf);
    if (RegGetValueW(key, sub, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return QString::fromWCharArray(buf);
}

QString appFromRun(HKEY root)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &key) != ERROR_SUCCESS)
        return {};
    QString found;
    for (DWORD i = 0; found.isEmpty() && i < 200; ++i)
    {
        wchar_t name[256], data[1024];
        DWORD nameLen = 256, size = sizeof(data) - sizeof(wchar_t), type = 0;
        const LONG rc = RegEnumValueW(key, i, name, &nameLen, nullptr, &type, reinterpret_cast<BYTE*>(data), &size);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
            continue;
        data[size / sizeof(wchar_t)] = 0;
        found = DayStats::appFromCommand(QString::fromWCharArray(data));
    }
    RegCloseKey(key);
    return found;
}

QString appFromUninstall(HKEY root)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_READ, &key) != ERROR_SUCCESS)
        return {};
    QString found;
    for (DWORD i = 0; found.isEmpty(); ++i)
    {
        wchar_t name[256];
        DWORD nameLen = 256;
        if (RegEnumKeyExW(key, i, name, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        const QString title = regText(key, name, L"DisplayName").remove(QLatin1Char(' '));
        if (!title.startsWith(QLatin1String("OpenDayTrace"), Qt::CaseInsensitive))
            continue;
        const QString dir = regText(key, name, L"InstallLocation").remove(QLatin1Char('"'));
        if (!dir.isEmpty())
            found = DayStats::appFromCommand(QLatin1Char('"') + QDir(dir).filePath(QLatin1String(AppExe)) + QLatin1Char('"'));
        if (found.isEmpty())
            found = DayStats::appFromCommand(regText(key, name, L"DisplayIcon"));
    }
    RegCloseKey(key);
    return found;
}

QString appFromProcess()
{
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return {};
    QString found;
    PROCESSENTRY32W e{sizeof(e)};
    for (BOOL ok = Process32FirstW(snap, &e); ok && found.isEmpty(); ok = Process32NextW(snap, &e))
    {
        if (_wcsicmp(e.szExeFile, L"OpenDayTrace.exe") != 0)
            continue;
        if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID))
        {
            wchar_t path[1024];
            DWORD len = 1024;
            if (QueryFullProcessImageNameW(p, 0, path, &len))
                found = DayStats::appFromCommand(QLatin1Char('"') + QString::fromWCharArray(path, int(len)) + QLatin1Char('"'));
            CloseHandle(p);
        }
    }
    CloseHandle(snap);
    return found;
}
#endif

DayStats::Day load(const QString& dir, const QDate& date)
{
    QFile f(dir + QLatin1Char('/') + date.toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral(".json"));
    if (!f.open(QIODevice::ReadOnly) || f.size() > MaxBytes)
        return {};
    return DayStats::parse(f.readAll());
}

QString cleanName(QString name, const QString& path)
{
    if (name.isEmpty())
        name = path.section(QLatin1Char('/'), -1);
    if (name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        name.chop(4);
    return name;
}
}

namespace DayStats
{
QString daysDir()
{
    const QString test = qEnvironmentVariable("STARTMENU_DAYS_DIR");
    return !test.isEmpty() ? test : QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")) + QStringLiteral("/OpenDayTrace/days");
}

bool installed(const QString& dir) { return QDir(dir).exists(); }

QString appFromCommand(const QString& command)
{
    static const QRegularExpression re(QStringLiteral("^\\s*(?:\"([^\"]+?\\.exe)\"|([^\"]+?\\.exe))(?=$|[\\s,])"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = re.match(command);
    const QString path = QDir::fromNativeSeparators(m.captured(1).isEmpty() ? m.captured(2) : m.captured(1));
    // Только локальный диск: проверка файла на пропавшей сетевой папке надолго остановила бы меню
    if (path.size() < 4 || path.at(1) != QLatin1Char(':') || path.section(QLatin1Char('/'), -1).compare(QLatin1String(AppExe), Qt::CaseInsensitive) != 0)
        return {};
    return path;
}

QString appPath()
{
#ifdef _WIN32
    const auto there = [](const QString& p) { return !p.isEmpty() && QFileInfo(p).isFile() ? p : QString(); };
    for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
        if (const QString p = there(appFromRun(root)); !p.isEmpty())
            return p;
    for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
        if (const QString p = there(appFromUninstall(root)); !p.isEmpty())
            return p;
    for (const QString& base : {qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Programs"), qEnvironmentVariable("ProgramFiles")})
        if (const QString p = there(QDir::fromNativeSeparators(base) + QStringLiteral("/OpenDayTrace/") + QLatin1String(AppExe)); !p.isEmpty())
            return p;
    return there(appFromProcess());
#else
    return {};
#endif
}

Day parse(const QByteArray& json)
{
    Day d;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QDate date = QDate::fromString(o.value(QLatin1String("day")).toString(), QStringLiteral("yyyy-MM-dd"));
    if (!date.isValid() || !o.value(QLatin1String("seg")).isArray())
        return d;
    d.begin = QDateTime(date, QTime(0, 0)).addSecs(60 * std::clamp(o.value(QLatin1String("dayStart")).toInt(240), 0, 1439));
    for (const QJsonValue& v : o.value(QLatin1String("apps")).toArray())
    {
        const QJsonObject a = v.toObject();
        App app;
        app.path = a.value(QLatin1String("p")).toString();
        app.key = a.value(QLatin1String("k")).toString().toLower();
        app.name = cleanName(a.value(QLatin1String("n")).toString(), app.path.isEmpty() ? a.value(QLatin1String("k")).toString() : app.path);
        d.apps.append(app);
    }
    for (const QJsonValue& v : o.value(QLatin1String("seg")).toArray())
    {
        const QJsonArray a = v.toArray();
        Seg s{a.at(0).toInt(-1), a.at(1).toInt(-1), a.at(2).toInt(-1)};
        if (s.start < 0 || s.end <= s.start || s.end > DaySec + 3600)
            continue;
        d.last = qMax(d.last, s.end);
        if (a.at(3).toInt() == 2) // отошёл
            continue;
        if (s.app < 0 || s.app >= d.apps.size())
            s.app = -1;
        else
            d.apps[s.app].sec += s.end - s.start;
        d.total += s.end - s.start;
        d.segs.append(s);
    }
    std::sort(d.segs.begin(), d.segs.end(), [](const Seg& a, const Seg& b) { return a.start < b.start; });

    // Программы — по убыванию времени, номера в отрезках — на новые места
    QList<int> order;
    for (int i = 0; i < d.apps.size(); ++i)
        if (d.apps[i].sec > 0)
            order.append(i);
    std::stable_sort(order.begin(), order.end(), [&d](int a, int b) { return d.apps[a].sec > d.apps[b].sec; });
    QList<App> sorted;
    for (const int i : std::as_const(order))
        sorted.append(d.apps[i]);
    for (Seg& s : d.segs)
        s.app = s.app < 0 ? -1 : static_cast<int>(order.indexOf(s.app));
    d.apps = sorted;
    d.ok = true;
    return d;
}

Day current(const QDateTime& now, const QString& dir)
{
    // Ночью ещё идут вчерашние сутки: они начинаются не в полночь
    for (const int back : {0, 1})
        if (const Day d = load(dir, now.date().addDays(-back)); d.ok && d.begin <= now && now < d.begin.addDays(1))
            return d;
    return {};
}

int previousTotal(const QDateTime& now, const QString& dir)
{
    // Сегодняшнего файла может ещё не быть: начало суток тогда берём обычное, 04:00
    const Day today = current(now, dir);
    const QDate date = today.ok ? today.begin.date() : now.addSecs(-4 * 3600).date();
    const Day d = load(dir, date.addDays(-1));
    return d.ok ? d.total : -1;
}

QList<int> strip(const Day& d, int from, int to, int n)
{
    QList<int> out(qMax(0, n), -2);
    if (n <= 0 || to <= from)
        return out;
    const double step = double(to - from) / n;
    for (int i = 0; i < n; ++i)
    {
        const double a = from + i * step, b = a + step;
        QHash<int, double> sum;
        double all = 0, best = 0;
        for (const Seg& s : d.segs)
        {
            const double part = qMin(b, double(s.end)) - qMax(a, double(s.start));
            if (part <= 0)
                continue;
            all += part;
            if (const double v = (sum[s.app] += part); v > best)
            {
                best = v;
                out[i] = s.app;
            }
        }
        if (all < step / 2) // больше половины кусочка человека не было
            out[i] = -2;
    }
    return out;
}

QHash<QString, Tint> tints(const QByteArray& json)
{
    QHash<QString, Tint> out;
    const QJsonObject apps = QJsonDocument::fromJson(json).object().value(QLatin1String("apps")).toObject();
    for (auto it = apps.constBegin(); it != apps.constEnd(); ++it)
    {
        const QJsonObject o = it->toObject();
        if (o.contains(QLatin1String("h")))
            out.insert(it.key().toLower(), {o.value(QLatin1String("l")).toDouble(-1), o.value(QLatin1String("c")).toDouble(), o.value(QLatin1String("h")).toDouble(), o.value(QLatin1String("g")).toInt() != 0});
    }
    return out;
}

QHash<QString, Tint> loadTints(const QString& dir)
{
    QFile f(QFileInfo(dir).path() + QStringLiteral("/appcolors.json"));
    if (!f.open(QIODevice::ReadOnly) || f.size() > MaxBytes)
        return {};
    return tints(f.readAll());
}

QColor tintColor(const Tint& t, bool light)
{
    // Насыщенность и светлота — как у OpenDayTrace. Почти чёрный и почти белый там обводятся, у нас полоса тонкая: держим их в видимых пределах
    const double L = !t.gray ? (light ? 0.55 : 0.78) : light ? std::clamp(t.l, 0.25, 0.70) : std::clamp(t.l, 0.50, 0.95);
    const double h = t.h * 3.14159265358979323846 / 180;
    const auto rgb = [&](double C, double (&v)[3]) {
        const double a = C * std::cos(h), b = C * std::sin(h);
        const double l = std::pow(L + 0.3963377774 * a + 0.2158037573 * b, 3), m = std::pow(L - 0.1055613458 * a - 0.0638541728 * b, 3), s = std::pow(L - 0.0894841775 * a - 1.2914855480 * b, 3);
        v[0] = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
        v[1] = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
        v[2] = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
        return std::all_of(v, v + 3, [](double x) { return x > -0.0005 && x < 1.0005; });
    };
    double C = t.gray ? 0 : std::clamp(t.c, 0.10, 0.14), v[3];
    while (!rgb(C, v) && C > 0) // цвета нет на экране — убавляем насыщенность, оттенок тот же
        C = std::max(0.0, C - 0.002);
    const auto srgb = [](double x) {
        x = std::clamp(x, 0.0, 1.0);
        return static_cast<float>(x <= 0.0031308 ? x * 12.92 : 1.055 * std::pow(x, 1 / 2.4) - 0.055);
    };
    return QColor::fromRgbF(srgb(v[0]), srgb(v[1]), srgb(v[2]));
}

QString duration(int sec)
{
    const int m = qMax(0, sec) / 60;
    return m < 60 ? TXT("%1 мин").arg(m) : TXT("%1 ч %2 мин").arg(m / 60).arg(m % 60, 2, 10, QLatin1Char('0'));
}

Day demo()
{
    Day d;
    d.ok = true;
    d.begin = QDateTime(QDate(2026, 12, 23), QTime(4, 0));
    d.apps = {{QStringLiteral("After Effects"), {}, 0, QStringLiteral("afterfx.exe")}, {QStringLiteral("Claude"), {}, 0, QStringLiteral("claude.exe")}, {QStringLiteral("Unreal Editor"), {}, 0, QStringLiteral("unrealeditor.exe")},
              {QStringLiteral("Telegram"), {}, 0, QStringLiteral("telegram.exe")}, {QStringLiteral("Google Chrome"), {}, 0, QStringLiteral("chrome")}};
    const int plan[][3] = {{300, 390, 0}, {390, 425, 1}, {425, 440, 3}, {452, 470, 1}, {470, 520, 0}, {520, 550, 2}, {580, 612, 1}, {612, 640, 0}, {640, 651, 3}, {651, 661, 4}};
    for (const auto& p : plan)
    {
        d.segs.append({p[0] * 60, p[1] * 60, p[2]});
        d.apps[p[2]].sec += (p[1] - p[0]) * 60;
        d.total += (p[1] - p[0]) * 60;
    }
    d.last = 661 * 60;
    return d;
}

QStringList selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("сегодня в цифрах: ") + QString::fromUtf8(what);
    };
    const QByteArray day = R"({"v":1,"day":"2026-12-22","dayStart":240,"apps":[{"k":"a.exe","n":"A.exe"},{"k":"b","n":"B","p":"C:/b.exe"},{"k":"c","n":"C"}],
        "seg":[[0,600,0,0,50],[600,4200,1,1,0],[4200,9000,1,2,0],[9000,9060,-1,0,3],[9060,9000,1,0,0],[9100,9160,77,0,0]]})";
    const Day d = parse(day);
    check(d.ok && d.total == 600 + 3600 + 60 + 60 && d.last == 9160, "сумма: «отошёл» и испорченные отрезки не считаются");
    check(d.apps.size() == 2 && d.apps[0].name == QLatin1String("B") && d.apps[0].sec == 3600 && d.apps[1].name == QLatin1String("A"), "программы не по времени или осталось «.exe»");
    check(d.segs.size() == 4 && d.segs[0].app == 1 && d.segs[1].app == 0 && d.segs[3].app == -1, "номера программ в отрезках");
    check(d.begin == QDateTime(QDate(2026, 12, 22), QTime(4, 0)), "начало суток");
    check(strip(d, 0, 9000, 5) == QList<int>({0, 0, -2, -2, -2}), "полоса дня");
    check(d.apps[0].key == QLatin1String("b"), "ключ программы");
    const auto t = tints(R"({"apps":{"AfterFX.exe":{"c":0.147,"g":0,"h":268.9},"ue":{"c":0,"g":1,"h":0,"l":0.05},"x":{}},"v":3})");
    const QColor ae = tintColor(t.value(QStringLiteral("afterfx.exe")), false), black = tintColor(t.value(QStringLiteral("ue")), false);
    check(t.size() == 2 && ae.blue() > ae.red() + 30 && ae.blue() > ae.green() + 30, "цвет программы из OpenDayTrace");
    check(black.lightnessF() > 0.3f && std::abs(black.red() - black.blue()) < 4 && tintColor({0.99, 0, 0, true}, true).lightnessF() < 0.7f, "чёрный и белый значок не видны на полосе");
    check(tints("мусор").isEmpty(), "мусор принят за цвета");
    check(!parse("{}").ok && !parse("мусор").ok, "мусор принят за день");
    QTemporaryDir tmp;
    QFile f(tmp.filePath(QStringLiteral("2026-12-22.json")));
    if (f.open(QIODevice::WriteOnly))
        f.write(day);
    f.close();
    const auto at = [](int dd, int h) { return QDateTime(QDate(2026, 12, dd), QTime(h, 0)); };
    check(current(at(22, 12), tmp.path()).ok && current(at(23, 3), tmp.path()).ok, "ночью идут ещё вчерашние сутки");
    check(!current(at(23, 5), tmp.path()).ok && !current(at(22, 3), tmp.path()).ok, "чужие сутки приняты за текущие");
    check(previousTotal(at(23, 12), tmp.path()) == d.total && previousTotal(at(22, 12), tmp.path()) == -1, "прошлые сутки");
    const QString exe = QStringLiteral("D:/Apps/Day Trace/OpenDayTrace.exe");
    check(appFromCommand(QStringLiteral("\"D:\\Apps\\Day Trace\\OpenDayTrace.exe\" --autostart")) == exe && appFromCommand(QStringLiteral("D:\\Apps\\Day Trace\\OpenDayTrace.exe --autostart")) == exe
              && appFromCommand(exe + QStringLiteral(",0")) == exe,
          "путь программы из строки запуска и значка");
    check(appFromCommand(QStringLiteral("D:/x/Other.exe")).isEmpty() && appFromCommand(QStringLiteral("cmd.exe /c D:/x/OpenDayTrace.exe")).isEmpty()
              && appFromCommand(QStringLiteral("\\\\host\\share\\OpenDayTrace.exe")).isEmpty() && appFromCommand({}).isEmpty(),
          "чужая программа или сеть приняты за OpenDayTrace");
    return bad;
}
}
