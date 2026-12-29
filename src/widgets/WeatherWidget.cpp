#include "WeatherWidget.h"
#include "../PlayBox.h"
#include "HttpCancel.h"
#include "../Lang.h"
#include "../Theme.h"
#include "../Glyphs.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QMenu>
#include <QPointer>
#include <QTimer>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QJsonArray>
#include <QMap>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QStringList>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QWindow>
#include <algorithm>
#include <cmath>
#include <string>

#include <windows.h>
#include <winhttp.h>

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

using Err = WeatherWidget::Err;
using Req = WeatherWidget::Req;
using Res = WeatherWidget::Res;
using Weather = WeatherWidget::Weather;
using Day = WeatherWidget::Day;
using Hour = WeatherWidget::Hour;
using FullDay = WeatherWidget::FullDay;

namespace
{
constexpr int kPad = 12;
constexpr int kGap = 8;
constexpr int kSect = 10;
constexpr int kHeader = 22;
constexpr int kCurH = 56;
constexpr int kDaysH = 80;
constexpr int kRainH = 18;       // строка «Дождь с 17:00»
constexpr int kHoursH = 48;
constexpr int kBigBody = 320;   // с такой высоты погода раскладывается крупно (paintBig)
constexpr int kFooter = 18;
constexpr int kCardWidth = WidgetBase::DefaultWidth;
constexpr int kButtonH = 28;
constexpr int kInputH = 28;
constexpr int kErrH = 16;
constexpr int kFullWidth = WidgetBase::DefaultWidth;
constexpr int kMaxHours = 24;
constexpr int kWeek = 7;            // дней в подробной погоде
constexpr qint64 kRefreshSec = 30 * 60;
constexpr qint64 kRetryOk = 60;      // не чаще раза в минуту, пока данные устарели
constexpr qint64 kRetryErr = 300;    // после ошибки — через 5 минут
constexpr qint64 kMaxBody = 512 * 1024;
constexpr int kRainAhead = 12;       // на сколько часов вперёд смотрим осадки
constexpr int kRainPop = 50;         // с такой вероятности пишем о них
constexpr int kDayPop = 30;          // с такой — процент у дня

const wchar_t* const kGeoHost = L"geocoding-api.open-meteo.com";
const wchar_t* const kApiHost = L"api.open-meteo.com";

QString dataPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/weather.json");
}

bool num(const QJsonValue& v, double& out)
{
    if (!v.isDouble())
        return false;
    const double d = v.toDouble();
    if (!std::isfinite(d))
        return false;
    out = d;
    return true;
}

bool coordsOk(double lat, double lon)
{
    return std::isfinite(lat) && std::isfinite(lon) && lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180;
}

// Процент или код из ответа; нет значения — -1
int wholeOr(const QJsonValue& v, int lo, int hi)
{
    double d = 0;
    return num(v, d) && d >= lo && d <= hi ? qRound(d) : -1;
}

QString degrees(double v)
{
    const int n = qRound(v);
    return QString::number(n).replace(QLatin1Char('-'), QChar(0x2212)) + QChar(0x00B0);
}

// ---- разбор ответов ----

bool falls(int c) // дождь, снег или гроза
{
    return (c >= 51 && c <= 67) || (c >= 71 && c <= 77) || (c >= 80 && c <= 86) || (c >= 95 && c <= 99);
}

// Модель пишет «морось» и при вероятности 4 %: такие осадки считаем облаками. pop < 0 — вероятность неизвестна, верим коду
int likelyCode(int code, int pop)
{
    return falls(code) && pop >= 0 && pop < kDayPop ? 3 : code;
}

// Значок дня. Сервер отдаёт код самой плохой погоды за сутки: час мороси ночью рисовал бы дождь на весь день.
// Поэтому смотрим часы с 7 до 22: осадки — если вероятны хотя бы два часа (гроза — один), иначе обычное небо этого дня
int dayCode(const QString& date, int worst, int pop, const QJsonArray& time, const QJsonArray& codes, const QJsonArray& pops)
{
    int wet = 0, wetCode = -1;
    QMap<int, int> sky; // код без осадков → сколько часов
    for (int i = 0; i < time.size() && i < codes.size() && i < pops.size(); ++i) {
        const QString t = time.at(i).toString();
        const int hour = t.mid(11, 2).toInt(), code = wholeOr(codes.at(i), 0, 99), hp = wholeOr(pops.at(i), 0, 100);
        if (!t.startsWith(date) || hour < 7 || hour > 22 || code < 0 || hp < 0)
            continue;
        if (!falls(code))
            ++sky[code];
        else if (hp >= kRainPop) {
            wet += code >= 95 ? 2 : 1;
            wetCode = std::max(wetCode, code);
        }
        else
            ++sky[3];
    }
    if (wet >= 2)
        return wetCode;
    if (sky.isEmpty()) // часов на этот день нет
        return wetCode >= 0 ? wetCode : falls(worst) && pop >= 0 && pop < kRainPop ? 3 : worst;
    int best = 3, most = 0;
    for (auto it = sky.cbegin(); it != sky.cend(); ++it)
        if (it.value() >= most) { // поровну — берём облачнее
            most = it.value();
            best = it.key();
        }
    return best;
}

double realOr(const QJsonValue& v, double lo, double hi)
{
    double d = 0;
    return num(v, d) && d >= lo && d <= hi ? d : -1;
}

// «2026-12-29T08:05» → минуты от полуночи; за полярным кругом восхода может не быть
int minutesOf(const QJsonValue& v, const QString& date)
{
    const QString s = v.toString();
    const QTime t = QTime::fromString(s.mid(11, 5), QStringLiteral("HH:mm"));
    return s.startsWith(date) && t.isValid() ? t.hour() * 60 + t.minute() : -1;
}

// Неделя со всеми часами — для подробной погоды
void parseWeek(const QJsonObject& daily, const QJsonObject& hourly, Weather& w)
{
    const auto col = [](const QJsonObject& o, const char* name) { return o.value(QLatin1String(name)).toArray(); };
    const QJsonArray dt = col(daily, "time"), dc = col(daily, "weather_code"), dx = col(daily, "temperature_2m_max"), dn = col(daily, "temperature_2m_min"),
                     dp = col(daily, "precipitation_probability_max"), dm = col(daily, "precipitation_sum"), du = col(daily, "uv_index_max"),
                     dr = col(daily, "sunrise"), ds = col(daily, "sunset");
    const QJsonArray ht = col(hourly, "time"), hv = col(hourly, "temperature_2m"), hf = col(hourly, "apparent_temperature"), hc = col(hourly, "weather_code"),
                     hp = col(hourly, "precipitation_probability"), hm = col(hourly, "precipitation"), hw = col(hourly, "wind_speed_10m"),
                     hd = col(hourly, "wind_direction_10m"), hh = col(hourly, "relative_humidity_2m"), hu = col(hourly, "uv_index");
    for (int i = 0; i < dt.size() && w.week.size() < kWeek; ++i) {
        FullDay f;
        f.d.date = dt.at(i).toString();
        if (!QDate::fromString(f.d.date, Qt::ISODate).isValid() || !num(dx.at(i), f.d.mx) || !num(dn.at(i), f.d.mn))
            continue;
        f.d.pop = wholeOr(dp.at(i), 0, 100);
        f.d.code = dayCode(f.d.date, wholeOr(dc.at(i), 0, 99), f.d.pop, ht, hc, hp);
        f.rise = minutesOf(dr.at(i), f.d.date);
        f.set = minutesOf(ds.at(i), f.d.date);
        f.uv = realOr(du.at(i), 0, 30);
        f.mm = realOr(dm.at(i), 0, 2000);
        for (int k = 0; k < ht.size() && f.hours.size() < 24; ++k) {
            const QString t = ht.at(k).toString();
            Hour h;
            if (!t.startsWith(f.d.date) || !num(hv.at(k), h.t))
                continue;
            h.hour = std::clamp(t.mid(11, 2).toInt(), 0, 23);
            if (!num(hf.at(k), h.feels))
                h.feels = h.t;
            h.pop = wholeOr(hp.at(k), 0, 100);
            h.code = likelyCode(wholeOr(hc.at(k), 0, 99), h.pop);
            h.mm = realOr(hm.at(k), 0, 500);
            h.wind = realOr(hw.at(k), 0, 500);
            h.dir = wholeOr(hd.at(k), 0, 360);
            h.hum = wholeOr(hh.at(k), 0, 100);
            h.uv = realOr(hu.at(k), 0, 30);
            f.hours.append(h);
        }
        w.week.append(f);
    }
}

// Час хранится строкой чисел в одном порядке: файл не раздувается от повторов имён
QJsonArray weekJson(const Weather& w)
{
    QJsonArray out;
    const auto r1 = [](double v) { return std::round(v * 10) / 10; };
    for (const FullDay& f : w.week) {
        QStringList rows;
        for (const Hour& h : f.hours)
            rows << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10").arg(h.hour).arg(r1(h.t)).arg(r1(h.feels)).arg(h.code).arg(h.pop).arg(r1(h.mm)).arg(r1(h.wind)).arg(h.dir).arg(h.hum).arg(r1(h.uv));
        out.append(QJsonObject{{QLatin1String("date"), f.d.date}, {QLatin1String("code"), f.d.code}, {QLatin1String("mx"), f.d.mx}, {QLatin1String("mn"), f.d.mn},
                               {QLatin1String("pop"), f.d.pop}, {QLatin1String("rise"), f.rise}, {QLatin1String("set"), f.set}, {QLatin1String("uv"), f.uv},
                               {QLatin1String("mm"), f.mm}, {QLatin1String("hours"), rows.join(QLatin1Char(';'))}});
    }
    return out;
}

void weekFrom(const QJsonArray& a, Weather& w)
{
    for (const QJsonValue& v : a) {
        if (w.week.size() >= kWeek)
            break;
        const QJsonObject o = v.toObject();
        FullDay f;
        f.d.date = o.value(QLatin1String("date")).toString();
        if (!QDate::fromString(f.d.date, Qt::ISODate).isValid() || !num(o.value(QLatin1String("mx")), f.d.mx) || !num(o.value(QLatin1String("mn")), f.d.mn))
            continue;
        f.d.code = wholeOr(o.value(QLatin1String("code")), 0, 99);
        f.d.pop = wholeOr(o.value(QLatin1String("pop")), 0, 100);
        f.rise = wholeOr(o.value(QLatin1String("rise")), 0, 1439);
        f.set = wholeOr(o.value(QLatin1String("set")), 0, 1439);
        f.uv = realOr(o.value(QLatin1String("uv")), 0, 30);
        f.mm = realOr(o.value(QLatin1String("mm")), 0, 2000);
        for (const QString& row : o.value(QLatin1String("hours")).toString().split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const QStringList c = row.split(QLatin1Char(' '));
            double x[10];
            bool ok = c.size() == 10 && f.hours.size() < 24;
            for (int i = 0; ok && i < 10; ++i) {
                x[i] = c.at(i).toDouble(&ok);
                ok = ok && std::isfinite(x[i]) && std::abs(x[i]) < 10000;
            }
            if (ok && x[0] >= 0 && x[0] <= 23)
                f.hours.append(Hour{int(x[0]), x[1], x[2], int(x[3]), int(x[4]), x[5], x[6], int(x[7]), int(x[8]), x[9]});
        }
        w.week.append(f);
    }
}

// Ответ прогноза: любое необязательное поле может отсутствовать — такое пропускаем
bool parseForecast(const QByteArray& body, Weather& w)
{
    w = Weather();
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    const QJsonObject cur = o.value(QLatin1String("current")).toObject();
    if (!num(cur.value(QLatin1String("temperature_2m")), w.temp))
        return false;
    if (!num(cur.value(QLatin1String("apparent_temperature")), w.feels))
        w.feels = w.temp;
    num(cur.value(QLatin1String("wind_speed_10m")), w.wind);
    double d = 0;
    if (num(cur.value(QLatin1String("relative_humidity_2m")), d))
        w.hum = std::clamp(qRound(d), 0, 100);
    if (num(cur.value(QLatin1String("weather_code")), d))
        w.code = qRound(d);
    if (num(cur.value(QLatin1String("is_day")), d))
        w.day = d != 0;

    const QJsonObject daily = o.value(QLatin1String("daily")).toObject();
    const QJsonArray dt = daily.value(QLatin1String("time")).toArray();
    const QJsonArray dc = daily.value(QLatin1String("weather_code")).toArray();
    const QJsonArray dx = daily.value(QLatin1String("temperature_2m_max")).toArray();
    const QJsonArray dn = daily.value(QLatin1String("temperature_2m_min")).toArray();
    const QJsonArray dp = daily.value(QLatin1String("precipitation_probability_max")).toArray();
    const int dayN = std::min({int(dt.size()), int(dx.size()), int(dn.size()), 5});
    for (int i = 0; i < dayN; ++i) {
        Day day;
        day.date = dt.at(i).toString();
        if (!QDate::fromString(day.date, Qt::ISODate).isValid())
            continue;
        if (!num(dx.at(i), day.mx) || !num(dn.at(i), day.mn))
            continue;
        if (num(dc.at(i), d))
            day.code = qRound(d);
        day.pop = wholeOr(dp.at(i), 0, 100);
        w.days.append(day);
    }

    const QJsonObject hourly = o.value(QLatin1String("hourly")).toObject();
    const QJsonArray ht = hourly.value(QLatin1String("time")).toArray();
    const QJsonArray hv = hourly.value(QLatin1String("temperature_2m")).toArray();
    const QJsonArray hp = hourly.value(QLatin1String("precipitation_probability")).toArray();
    const QJsonArray hc = hourly.value(QLatin1String("weather_code")).toArray();
    parseWeek(daily, hourly, w);
    for (Day& day : w.days)
        day.code = dayCode(day.date, day.code, day.pop, ht, hc, hp);
    const QString curHour = cur.value(QLatin1String("time")).toString().left(13);   // yyyy-MM-ddTHH
    const int hn = std::min(int(ht.size()), int(hv.size()));
    int start = -1;
    for (int i = 0; i < hn; ++i)
        if (ht.at(i).toString().left(13) >= curHour) {
            start = i;
            break;
        }
    if (start >= 0) {
        for (int i = start; i < hn && w.hours.size() < kMaxHours; ++i) {
            double t = 0;
            if (!num(hv.at(i), t))
                break;
            w.hours.append(t);
            if (!hp.isEmpty()) {
                w.hourPop.append(wholeOr(hp.at(i), 0, 100));
                w.hourCode.append(likelyCode(wholeOr(hc.at(i), 0, 99), w.hourPop.last()));
            }
        }
        if (!w.hourPop.isEmpty())
            w.code = likelyCode(w.code, w.hourPop.first());
        w.hourStart = ht.at(start).toString().mid(11, 2).toInt();
        if (w.hours.size() < 2) {
            w.hours.clear();
            w.hourPop.clear();
            w.hourCode.clear();
        }
    }
    return true;
}

QJsonObject cacheJson(const Weather& w, qint64 at)
{
    QJsonArray days, hours;
    for (const Day& d : w.days)
        days.append(QJsonObject{{QLatin1String("date"), d.date}, {QLatin1String("code"), d.code}, {QLatin1String("mx"), d.mx}, {QLatin1String("mn"), d.mn},
                                {QLatin1String("pop"), d.pop}});
    for (double t : w.hours)
        hours.append(t);
    QJsonArray pops, codes;
    for (int v : w.hourPop)
        pops.append(v);
    for (int v : w.hourCode)
        codes.append(v);
    return QJsonObject{{QLatin1String("hourPop"), pops}, {QLatin1String("hourCode"), codes},
                       {QLatin1String("savedAt"), double(at)}, {QLatin1String("temp"), w.temp}, {QLatin1String("feels"), w.feels},
                       {QLatin1String("wind"), w.wind}, {QLatin1String("hum"), w.hum}, {QLatin1String("code"), w.code},
                       {QLatin1String("hourStart"), w.hourStart}, {QLatin1String("day"), w.day}, {QLatin1String("days"), days}, {QLatin1String("hours"), hours},
                       {QLatin1String("week"), weekJson(w)}};
}

bool cacheFrom(const QJsonObject& cache, Weather& w)
{
    if (!num(cache.value(QLatin1String("temp")), w.temp))
        return false;
    w.feels = cache.value(QLatin1String("feels")).toDouble(w.temp);
    w.wind = cache.value(QLatin1String("wind")).toDouble(0);
    w.hum = std::clamp(cache.value(QLatin1String("hum")).toInt(-1), -1, 100);
    w.code = cache.value(QLatin1String("code")).toInt(-1);
    w.hourStart = std::clamp(cache.value(QLatin1String("hourStart")).toInt(0), 0, 23);
    for (const QJsonValue& v : cache.value(QLatin1String("days")).toArray()) {
        if (w.days.size() >= 5)
            break;
        const QJsonObject d = v.toObject();
        Day day;
        day.date = d.value(QLatin1String("date")).toString();
        if (!QDate::fromString(day.date, Qt::ISODate).isValid() || !num(d.value(QLatin1String("mx")), day.mx) || !num(d.value(QLatin1String("mn")), day.mn))
            continue;
        day.code = d.value(QLatin1String("code")).toInt(-1);
        day.pop = wholeOr(d.value(QLatin1String("pop")), 0, 100);
        w.days.append(day);
    }
    for (const QJsonValue& v : cache.value(QLatin1String("hours")).toArray()) {
        double t = 0;
        if (w.hours.size() >= kMaxHours || !num(v, t))
            break;
        w.hours.append(t);
    }
    if (w.hours.size() < 2)
        w.hours.clear();
    // Осадки — только если их ровно столько же, сколько часов (в старом кэше их нет)
    const QJsonArray pops = cache.value(QLatin1String("hourPop")).toArray(), codes = cache.value(QLatin1String("hourCode")).toArray();
    for (int i = 0; i < w.hours.size() && pops.size() >= w.hours.size() && codes.size() >= w.hours.size(); ++i) {
        w.hourPop.append(wholeOr(pops.at(i), 0, 100));
        w.hourCode.append(wholeOr(codes.at(i), 0, 99));
    }
    w.day = cache.value(QLatin1String("day")).toBool(true);
    weekFrom(cache.value(QLatin1String("week")).toArray(), w);
    return true;
}

QJsonObject readData()
{
    QFile f(dataPath());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

// ---- сеть (WinHTTP) ----

// Только HTTPS и только на два хоста Open-Meteo; редиректы запрещены
Err httpsGet(HttpCancel& ctl, const wchar_t* host, const QString& path, QByteArray& body)
{
    if (PlayBox::active() || (std::wstring(host) != kGeoHost && std::wstring(host) != kApiHost))   // песочница в сеть не ходит
        return Err::Net;

    HttpHandle session(&ctl, true, WinHttpOpen(L"StartMenu-Weather/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h)
        session.h = WinHttpOpen(L"StartMenu-Weather/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h || !session.attach())
        return Err::Net;
    WinHttpSetTimeouts(session.h, 10000, 10000, 10000, 10000);

    HttpHandle conn(&ctl, false, WinHttpConnect(session.h, host, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!conn.h)
        return Err::Net;
    const std::wstring wpath = path.toStdWString();
    HttpHandle req(&ctl, false, WinHttpOpenRequest(conn.h, L"GET", wpath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req.h)
        return Err::Net;
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));

    if (!WinHttpSendRequest(req.h, L"Accept: application/json\r\n", DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req.h, nullptr))
        return Err::Net;

    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return Err::Net;
    if (status >= 500)
        return Err::Server;
    if (status != 200)
        return Err::Net;   // в том числе 3xx: за редиректами не идём

    body.clear();
    for (;;) {
        if (ctl.cancelled() || ctl.expired(25000))
            return Err::Net;
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail))
            return Err::Net;
        if (avail == 0)
            break;
        if (body.size() + qint64(avail) > kMaxBody)
            return Err::Net;
        QByteArray chunk(int(avail), Qt::Uninitialized);
        DWORD got = 0;
        if (!WinHttpReadData(req.h, chunk.data(), avail, &got))
            return Err::Net;
        body.append(chunk.constData(), int(got));
    }
    return Err::None;
}

Res fetchWeather(HttpCancel& ctl, Req q)
{
    Res res;
    res.submit = q.submit;
    res.lat = q.lat;
    res.lon = q.lon;
    res.name = q.city;
    if (q.geo) {
        const QString path = QStringLiteral("/v1/search?name=") + QString::fromLatin1(QUrl::toPercentEncoding(q.city)) + QStringLiteral("&count=1&language=ru");
        QByteArray geo;
        res.err = httpsGet(ctl, kGeoHost, path, geo);
        if (res.err != Err::None)
            return res;
        const QJsonArray results = QJsonDocument::fromJson(geo).object().value(QLatin1String("results")).toArray();
        if (results.isEmpty()) {
            res.err = Err::NotFound;
            return res;
        }
        const QJsonObject g = results.first().toObject();
        double lat = 0, lon = 0;
        if (!num(g.value(QLatin1String("latitude")), lat) || !num(g.value(QLatin1String("longitude")), lon) || !coordsOk(lat, lon)) {
            res.err = Err::BadData;
            return res;
        }
        res.lat = lat;
        res.lon = lon;
        const QString name = g.value(QLatin1String("name")).toString().trimmed();
        if (!name.isEmpty())
            res.name = name.left(60);
    }
    if (!coordsOk(res.lat, res.lon)) {
        res.err = Err::BadData;
        return res;
    }
    const QString path = QStringLiteral("/v1/forecast?latitude=%1&longitude=%2"
                                        "&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m,relative_humidity_2m,is_day"
                                        "&hourly=temperature_2m,weather_code,precipitation_probability,precipitation,apparent_temperature,relative_humidity_2m,wind_speed_10m,wind_direction_10m,uv_index"
                                        "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,precipitation_sum,uv_index_max,sunrise,sunset"
                                        "&timezone=auto&forecast_days=7")
                             .arg(res.lat, 0, 'f', 4)
                             .arg(res.lon, 0, 'f', 4);
    res.err = httpsGet(ctl, kApiHost, path, res.body);
    return res;
}

// ---- значки состояния (WMO weather_code) ----

enum class Kind { Sun, Partly, Cloud, Fog, Rain, Snow, Storm };

Kind kindOf(int c)
{
    if (c == 0)
        return Kind::Sun;
    if (c == 1 || c == 2)
        return Kind::Partly;
    if (c == 45 || c == 48)
        return Kind::Fog;
    if ((c >= 51 && c <= 67) || (c >= 80 && c <= 82))
        return Kind::Rain;
    if ((c >= 71 && c <= 77) || c == 85 || c == 86)
        return Kind::Snow;
    if (c >= 95 && c <= 99)
        return Kind::Storm;
    return Kind::Cloud;
}

bool heavyRain(int c)
{
    return c == 65 || c == 67 || c == 81 || c == 82;
}

QString kindText(int c)
{
    switch (kindOf(c)) {
    case Kind::Sun:
        return TXT("Ясно");
    case Kind::Partly:
        return TXT("Малооблачно");
    case Kind::Fog:
        return TXT("Туман");
    case Kind::Rain:
        return heavyRain(c) ? TXT("Ливень") : ((c >= 51 && c <= 57) ? TXT("Морось") : TXT("Дождь"));
    case Kind::Snow:
        return TXT("Снег");
    case Kind::Storm:
        return TXT("Гроза");
    default:
        return TXT("Облачно");
    }
}

void drawCloud(QPainter& p, const QRectF& b, const QColor& col)
{
    const double s = b.width();
    auto pt = [&](double x, double y) { return QPointF(b.left() + x * s, b.top() + y * s); };
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    p.drawEllipse(pt(0.34, 0.56), 0.19 * s, 0.19 * s);
    p.drawEllipse(pt(0.55, 0.42), 0.25 * s, 0.25 * s);
    p.drawEllipse(pt(0.74, 0.58), 0.17 * s, 0.17 * s);
    p.drawRoundedRect(QRectF(pt(0.14, 0.56), pt(0.88, 0.76)), 0.10 * s, 0.10 * s);
}

void drawSun(QPainter& p, const QPointF& c, double r, double ray)
{
    const QColor col(255, 193, 40);
    p.setBrush(col);
    p.setPen(Qt::NoPen);
    p.drawEllipse(c, r, r);
    QPen pen(col, std::max(1.2, r * 0.28));
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    for (int i = 0; i < 8; ++i) {
        const double a = i * 0.78539816339744831;   // шаг 45 градусов
        p.drawLine(QPointF(c.x() + std::cos(a) * (r + ray * 0.35), c.y() + std::sin(a) * (r + ray * 0.35)),
                   QPointF(c.x() + std::cos(a) * (r + ray), c.y() + std::sin(a) * (r + ray)));
    }
}

void drawMoon(QPainter& p, const QPointF& c, double r)
{
    QPainterPath disk, cut;
    disk.addEllipse(c, r, r);
    cut.addEllipse(c + QPointF(r * 0.55, -r * 0.35), r * 0.85, r * 0.85);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::Light ? QColor(110, 124, 160) : QColor(214, 220, 236));
    p.drawPath(disk.subtracted(cut));
}

void drawIcon(QPainter& p, const QRectF& rc, int code, bool day = true)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const double s = std::min(rc.width(), rc.height());
    const QRectF b(rc.center().x() - s / 2, rc.center().y() - s / 2, s, s);
    auto pt = [&](double x, double y) { return QPointF(b.left() + x * s, b.top() + y * s); };
    const QColor cloud = Theme::Light ? QColor(140, 152, 170) : QColor(200, 208, 222);
    const QColor dark = Theme::Light ? QColor(105, 115, 135) : QColor(150, 160, 178);
    const QRectF up(b.left(), b.top() - 0.10 * s, s, s);   // облако выше, внизу место под осадки

    switch (kindOf(code)) {
    case Kind::Sun:
        if (day)
            drawSun(p, b.center(), 0.20 * s, 0.17 * s);
        else
            drawMoon(p, b.center(), 0.32 * s);
        break;
    case Kind::Partly:
        if (day)
            drawSun(p, pt(0.38, 0.36), 0.15 * s, 0.12 * s);
        else
            drawMoon(p, pt(0.36, 0.32), 0.24 * s);
        drawCloud(p, QRectF(b.left() + 0.10 * s, b.top() + 0.12 * s, 0.9 * s, 0.9 * s), cloud);
        break;
    case Kind::Fog: {
        drawCloud(p, QRectF(b.left(), b.top() - 0.16 * s, s, s), cloud);
        QPen pen(cloud, std::max(1.2, 0.06 * s));
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        for (int i = 0; i < 3; ++i)
            p.drawLine(pt(0.18 + (i == 1 ? 0.06 : 0), 0.66 + i * 0.12), pt(0.82 - (i == 1 ? 0.0 : 0.06), 0.66 + i * 0.12));
        break;
    }
    case Kind::Rain: {
        drawCloud(p, up, dark);
        QPen pen(QColor(80, 160, 255), std::max(1.2, 0.06 * s));
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        if (heavyRain(code)) // ливень: капель больше и они длиннее
            for (int i = 0; i < 4; ++i)
                p.drawLine(pt(0.32 + i * 0.15, 0.70), pt(0.24 + i * 0.15, 0.98));
        else
            for (int i = 0; i < 3; ++i)
                p.drawLine(pt(0.36 + i * 0.17, 0.72), pt(0.31 + i * 0.17, 0.90));
        break;
    }
    case Kind::Snow: {
        drawCloud(p, up, cloud);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(110, 170, 235));
        const double r = 0.045 * s;
        p.drawEllipse(pt(0.34, 0.78), r, r);
        p.drawEllipse(pt(0.52, 0.90), r, r);
        p.drawEllipse(pt(0.70, 0.78), r, r);
        break;
    }
    case Kind::Storm: {
        drawCloud(p, up, dark);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 200, 40));
        QPolygonF bolt;
        bolt << pt(0.56, 0.60) << pt(0.42, 0.82) << pt(0.52, 0.82) << pt(0.46, 1.0) << pt(0.66, 0.74) << pt(0.55, 0.74);
        p.drawPolygon(bolt);
        break;
    }
    default:
        drawCloud(p, b, cloud);
        break;
    }
    p.restore();
}
}   // namespace

// ---- виджет ----

WeatherWidget::WeatherWidget(QWidget* owner)
    : WidgetBase(owner)
{
    setMouseTracking(true);
    m_input = new QLineEdit(this);
    m_input->setMaxLength(60);
    m_input->setPlaceholderText(TXT("Город, например Москва"));
    m_input->hide();
    m_input->installEventFilter(this);
    connect(m_input, &QLineEdit::returnPressed, this, &WeatherWidget::submit);

    m_tick.setInterval(30 * 1000);
    connect(&m_tick, &QTimer::timeout, this, &WeatherWidget::onTick);
    applyStyle();
    loadFile();
    updateTooltip();
    resize(defaultSize());
    checkShape();
    updateMode();
}

WeatherWidget::~WeatherWidget()
{
    // Не ждём поток: отмена и немедленный выход, результат отбрасывается
    if (m_http)
        m_http->cancel();
}

QString WeatherWidget::widgetTitle()
{
    return TXT("Погода");
}

int WeatherWidget::cardTextHeight(int width) const
{
    QFont f = font();
    f.setPixelSize(12);
    const QString text = TXT("Виджет запрашивает погоду у open-meteo.com (без ключа и аккаунта); отправляется только название города. Пока вы не нажмёте «Включить», виджет никуда не обращается.");
    return QFontMetrics(f).boundingRect(QRect(0, 0, width, 10000), Qt::TextWordWrap, text).height();
}

QSize WeatherWidget::defaultSize() const
{
    if (cardMode())
        return QSize(kCardWidth, kPad * 2 + kHeader + kGap + cardTextHeight(kCardWidth - kPad * 2) + 4 + kErrH + 4 + kInputH + kGap + kButtonH);
    return QSize(kFullWidth, kPad * 2 + kHeader + kCurH + (rainNow().isEmpty() ? 0 : kRainH) + kSect + kDaysH + kSect + kHoursH + 6 + kFooter);
}

QSize WeatherWidget::minSize() const
{
    if (cardMode())
        return defaultSize();
    return QSize(200, kPad * 2 + kHeader + kCurH + 6 + kFooter);
}

QString WeatherWidget::rainLine(const Weather& w, int elapsed)
{
    const int n = int(std::min(w.hourPop.size(), w.hourCode.size()));
    if (elapsed < 0 || elapsed >= n)
        return {};
    const auto falls = [](int code) {
        const Kind k = kindOf(code);
        return code >= 0 && (k == Kind::Rain || k == Kind::Snow || k == Kind::Storm);
    };
    const auto clock = [&w](int i) { return QStringLiteral("%1:00").arg((w.hourStart + i) % 24, 2, 10, QLatin1Char('0')); };
    const int last = std::min(n - 1, elapsed + kRainAhead);
    const int nowCode = elapsed == 0 ? w.code : w.hourCode.at(elapsed);
    if (falls(nowCode)) {   // уже идёт — когда кончится
        const bool snow = kindOf(nowCode) == Kind::Snow;
        for (int i = elapsed + 1; i <= last; ++i)
            if (w.hourPop.at(i) < kRainPop && !falls(w.hourCode.at(i)))
                return (snow ? TXT("Снег до %1") : TXT("Дождь до %1")).arg(clock(i));
        return snow ? TXT("Снег ближайшие 12 часов") : TXT("Дождь ближайшие 12 часов");
    }
    for (int i = elapsed + 1; i <= last; ++i) {
        if (w.hourPop.at(i) < kRainPop)
            continue;
        const int code = w.hourCode.at(i);
        const bool snow = falls(code) ? kindOf(code) == Kind::Snow : i < w.hours.size() && w.hours.at(i) <= 0;
        int pop = 0;
        for (int k = i; k <= last && w.hourPop.at(k) >= kRainPop; ++k)
            pop = std::max(pop, w.hourPop.at(k));
        return (snow ? TXT("Снег с %1, %2%") : TXT("Дождь с %1, %2%")).arg(clock(i)).arg(pop);
    }
    return {};
}

QString WeatherWidget::rainNow() const
{
    if (!m_hasData)
        return {};
    return rainLine(m_w, int(std::max<qint64>(0, QDateTime::currentSecsSinceEpoch() / 3600 - m_okAt / 3600)));
}

QStringList WeatherWidget::selfTest()
{
    QStringList fails;
    auto check = [&](bool ok, const char* what) { if (!ok) fails << QStringLiteral("погода: ") + QString::fromUtf8(what); };
    Weather w;
    const QByteArray body = R"({"current":{"time":"2026-01-10T15:30","temperature_2m":5,"weather_code":3},
        "daily":{"time":["2026-01-10","2026-01-11"],"temperature_2m_max":[6,7],"temperature_2m_min":[1,2],"weather_code":[3,61],"precipitation_probability_max":[20,null]},
        "hourly":{"time":["2026-01-10T14:00","2026-01-10T15:00","2026-01-10T16:00","2026-01-10T17:00","2026-01-10T18:00","2026-01-10T19:00"],
                  "temperature_2m":[4,5,5,4,3,2],"weather_code":[3,3,3,61,61,3],"precipitation_probability":[90,10,40,70,85,20]}})";
    check(parseForecast(body, w) && w.hourStart == 15 && w.hours.size() == 5, "разбор часов");
    check(w.hourPop == QList<int>({10, 40, 70, 85, 20}) && w.hourCode == QList<int>({3, 3, 61, 61, 3}), "вероятность и коды по тем же часам");
    check(w.days.size() == 2 && w.days.at(0).pop == 20 && w.days.at(1).pop == -1, "вероятность по дням");
    check(rainLine(w, 0) == TXT("Дождь с %1, %2%").arg(QStringLiteral("17:00")).arg(85), "дождь впереди");
    {
        const auto day = [](int worst, int pop, const QList<QPair<int, int>>& hours) { // часы с 12:00: код и вероятность
            QJsonArray t, c, q;
            for (int i = 0; i < hours.size(); ++i) {
                t.append(QStringLiteral("2026-01-10T%1:00").arg(12 + i));
                c.append(hours[i].first);
                q.append(hours[i].second);
            }
            return dayCode(QStringLiteral("2026-01-10"), worst, pop, t, c, q);
        };
        check(day(51, 22, {{2, 0}, {3, 0}, {3, 0}, {51, 14}, {51, 22}}) == 3, "маловероятная морось — облака, а не дождь");
        check(day(80, 98, {{3, 10}, {61, 80}, {80, 98}, {3, 20}}) == 80, "вероятный дождь остаётся дождём");
        check(day(61, 60, {{0, 0}, {0, 0}, {61, 60}, {0, 0}}) == 0 && day(95, 60, {{0, 0}, {0, 0}, {95, 60}}) == 95, "один час дождя день не портит, гроза — да");
        check(day(51, 22, {}) == 3 && day(61, 80, {}) == 61 && day(61, -1, {}) == 61, "день без часов");
        check(likelyCode(51, 4) == 3 && likelyCode(51, 60) == 51 && likelyCode(61, -1) == 61 && likelyCode(2, 0) == 2, "осадки сейчас: по вероятности");
    }
    w.code = 61;
    check(rainLine(w, 0) == TXT("Дождь до %1").arg(QStringLiteral("16:00")), "уже идёт");
    check(rainLine(w, 2) == TXT("Дождь до %1").arg(QStringLiteral("19:00")), "идёт по прогнозу — до конца осадков");
    w.code = 3;
    w.hourCode = {3, 3, 71, 71, 3};
    check(rainLine(w, 0) == TXT("Снег с %1, %2%").arg(QStringLiteral("17:00")).arg(85), "снег по коду погоды");
    w.hourPop = {10, 40, 49, 30, 0};
    check(rainLine(w, 0).isEmpty(), "ниже половины — строки нет");
    check(rainLine(w, 99).isEmpty(), "прогноз давно прошёл");
    Weather back;
    w.hourPop = {10, 40, 70, 85, 20};
    check(cacheFrom(cacheJson(w, 1), back) && back.hourPop == w.hourPop && back.hourCode == w.hourCode && back.days.at(0).pop == 20, "кэш хранит осадки");
    QJsonObject old = cacheJson(w, 1);
    old.remove(QLatin1String("hourPop"));
    old.remove(QLatin1String("hourCode"));
    old.remove(QLatin1String("week"));
    old.insert(QLatin1String("days"), QJsonArray{QJsonObject{{QLatin1String("date"), QStringLiteral("2026-01-10")}, {QLatin1String("mx"), 1}, {QLatin1String("mn"), 0}}});
    Weather o;
    check(cacheFrom(old, o) && o.hours.size() == 5 && o.hourPop.isEmpty() && o.days.size() == 1 && o.days.at(0).pop == -1 && rainLine(o, 0).isEmpty(), "старый кэш читается");
    {
        const QByteArray full = R"({"current":{"time":"2026-01-10T00:10","temperature_2m":5},
            "daily":{"time":["2026-01-10","2026-01-11"],"temperature_2m_max":[6,7],"temperature_2m_min":[1,2],"weather_code":[3,3],"precipitation_sum":[1.2,null],"uv_index_max":[3.4,1],
                     "sunrise":["2026-01-10T08:05",""],"sunset":["2026-01-10T15:58",""]},
            "hourly":{"time":["2026-01-10T00:00","2026-01-10T01:00","2026-01-11T00:00"],"temperature_2m":[-5.4,null,3],"apparent_temperature":[-9,1,null],"weather_code":[61,3,3],
                      "precipitation_probability":[80,0,0],"precipitation":[0.6,0,0],"wind_speed_10m":[15.5,1,1],"wind_direction_10m":[240,1,null],"relative_humidity_2m":[73,1,1],"uv_index":[0.2,0,0]}})";
        Weather a, b;
        const auto good = [](const Weather& x) {
            if (x.week.size() != 2 || x.week.at(0).hours.size() != 1 || x.week.at(1).hours.size() != 1)
                return false;
            const FullDay& f = x.week.at(0);
            const Hour &h = f.hours.at(0), &n = x.week.at(1).hours.at(0);
            return f.rise == 485 && f.set == 958 && f.mm == 1.2 && f.uv == 3.4 && x.week.at(1).rise == -1 && x.week.at(1).mm == -1 && h.hour == 0 && h.t == -5.4 && h.feels == -9
                   && h.code == 61 && h.pop == 80 && h.mm == 0.6 && h.wind == 15.5 && h.dir == 240 && h.hum == 73 && h.uv == 0.2 && n.t == 3 && n.feels == 3 && n.dir == -1;
        };
        check(parseForecast(full, a) && good(a), "неделя по часам");
        check(cacheFrom(cacheJson(a, 1), b) && good(b), "кэш хранит неделю");
        check(o.week.isEmpty(), "в старом кэше недели нет");
    }
    return fails;
}

// Дни колонками: значок, максимум, минимум и вероятность осадков; в низком месте — максимум с минимумом одной строкой
void WeatherWidget::paintDays(QPainter& p, const QRect& area, int count) const
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    QFont fine = font();
    fine.setPixelSize(11);
    const QFontMetrics fm(fine);
    const bool low = area.height() < 66;
    const int colW = area.width() / count;
    p.setFont(fine);
    for (int i = 0; i < count; ++i) {
        const Day& d = m_w.days.at(i);
        const int x = area.left() + i * colW, y = area.top();
        QString name = i == 0 ? TXT("Сегодня") : Lang::locale().toString(QDate::fromString(d.date, Qt::ISODate), QStringLiteral("ddd"));
        if (!name.isEmpty())
            name[0] = name.at(0).toUpper();
        const auto line = [&](int top, const QString& s, const QColor& c) {
            p.setPen(c);
            p.drawText(QRect(x, y + top, colW, 13), Qt::AlignHCenter | Qt::AlignVCenter, fm.elidedText(s, Qt::ElideRight, colW));
        };
        line(0, name, sub);
        drawIcon(p, QRectF(x + (colW - 24) / 2.0, y + 14, 24, 24), d.code);
        if (low) {
            line(39, degrees(d.mx) + QLatin1Char(' ') + degrees(d.mn), text);
            continue;
        }
        line(39, degrees(d.mx), text);
        line(52, degrees(d.mn), sub);
        if (d.pop >= kDayPop && area.height() >= 79)
            line(66, QStringLiteral("%1%").arg(d.pop), sub);
    }
}

// ---- файл: флаг, город и кэш ----

void WeatherWidget::loadFile()
{
    QFile f(dataPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (!o.value(QLatin1String("enabled")).toBool(false))
        return;
    const double lat = o.value(QLatin1String("lat")).toDouble(1000);
    const double lon = o.value(QLatin1String("lon")).toDouble(1000);
    const QString city = o.value(QLatin1String("city")).toString().trimmed().left(60);
    if (city.isEmpty() || !coordsOk(lat, lon))
        return;
    m_enabled = true;
    m_city = city;
    m_lat = lat;
    m_lon = lon;

    const QJsonObject cache = o.value(QLatin1String("cache")).toObject();
    Weather w;
    if (!cacheFrom(cache, w))
        return;
    m_w = w;
    m_hasData = true;
    m_okAt = qint64(cache.value(QLatin1String("savedAt")).toDouble(0));
}

WeatherWidget::Cached WeatherWidget::cached()
{
    Cached c;
    const QJsonObject o = readData();
    if (!o.value(QLatin1String("enabled")).toBool())
        return c;
    const QJsonObject cache = o.value(QLatin1String("cache")).toObject();
    c.ok = cacheFrom(cache, c.w);
    c.at = qint64(cache.value(QLatin1String("savedAt")).toDouble());
    return c;
}

void WeatherWidget::drawWeather(QPainter& p, const QRectF& r, int code, bool day)
{
    drawIcon(p, r, code, day);
}

QString WeatherWidget::describe(int code)
{
    return kindText(code);
}

bool WeatherWidget::findCity(HttpCancel& ctl, const QString& name, const QString& lang, QByteArray& json)
{
    return httpsGet(ctl, kGeoHost, QStringLiteral("/v1/search?name=") + QString::fromLatin1(QUrl::toPercentEncoding(name)) + QStringLiteral("&count=10&language=")
                        + QString::fromLatin1(QUrl::toPercentEncoding(lang)), json) == Err::None;
}

bool WeatherWidget::cacheStale(const QJsonObject& o, qint64 now)
{
    if (!o.value(QLatin1String("enabled")).toBool() || !coordsOk(o.value(QLatin1String("lat")).toDouble(1000), o.value(QLatin1String("lon")).toDouble(1000)))
        return false;
    const qint64 at = qint64(o.value(QLatin1String("cache")).toObject().value(QLatin1String("savedAt")).toDouble());
    return now - at >= kRefreshSec || at > now + kRefreshSec;
}

bool WeatherWidget::refreshCache(bool now)
{
    const QJsonObject o = readData();
    // Просят свежее прямо сейчас — считаем, что прошло на полчаса больше; данным младше минуты верим
    if (!cacheStale(o, QDateTime::currentSecsSinceEpoch() + (now ? kRefreshSec - kRetryOk : 0)))
        return true;
    Req q;
    q.lat = o.value(QLatin1String("lat")).toDouble();
    q.lon = o.value(QLatin1String("lon")).toDouble();
    HttpCancel ctl;
    const Res r = fetchWeather(ctl, q);
    Weather w;
    if (r.err != Err::None || !parseForecast(r.body, w))
        return false;
    // Пока ждали ответ, в виджете могли сменить город или выключить погоду — тогда ответ уже не нужен
    QJsonObject fresh = readData();
    if (!fresh.value(QLatin1String("enabled")).toBool() || fresh.value(QLatin1String("lat")) != o.value(QLatin1String("lat"))
        || fresh.value(QLatin1String("lon")) != o.value(QLatin1String("lon")))
        return true;
    fresh.insert(QLatin1String("cache"), cacheJson(w, QDateTime::currentSecsSinceEpoch()));
    QSaveFile f(dataPath());
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(fresh).toJson(QJsonDocument::Indented)) > 0 && f.commit();
}

void WeatherWidget::saveFile() const
{
    QJsonObject o;
    o.insert(QLatin1String("enabled"), m_enabled);
    if (m_enabled) {
        o.insert(QLatin1String("city"), m_city);
        o.insert(QLatin1String("lat"), m_lat);
        o.insert(QLatin1String("lon"), m_lon);
    }
    if (m_enabled && m_hasData) {
        o.insert(QLatin1String("cache"), cacheJson(m_w, m_okAt));
    }
    const QString path = dataPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

// Нужный размер зависит от состояния (карточка / погода / нет данных) — говорим меню, когда он поменялся
void WeatherWidget::checkShape()
{
    const int shape = cardMode() ? 0 : (m_hasData ? (rainNow().isEmpty() ? 1 : 3) : 2);
    if (shape == m_lastShape)
        return;
    const bool first = m_lastShape < 0;
    m_lastShape = shape;
    if (!first)
        emit preferredSizeChanged();
}

// ---- ввод с клавиатуры в безфокусном окне (как в NotesWidget) ----

void WeatherWidget::applyStyle()
{
    m_input->setStyleSheet(QStringLiteral("QLineEdit{color:%1;background:%2;border:none;border-radius:6px;padding:4px 6px;selection-background-color:%3;}")
                               .arg(Theme::TextColor.css(), Theme::TileBg.css(), Theme::Accent.css()));
    QFont f = font();
    f.setPixelSize(12);
    m_input->setFont(f);
}

void WeatherWidget::beginEdit()
{
    if (!m_editing && isDocked()) {
        // Внутри меню своего окна нет: меню и так активно, достаточно фокуса
        m_editing = true;
        emit busyChanged(true);
    }
    if (!m_editing) {
        QWindow* w = windowHandle();
        if (!w)
            return;
        m_editing = true;
        emit busyChanged(true);   // меню: «занято», не закрываться, пока мы забираем активность
        w->setFlag(Qt::WindowDoesNotAcceptFocus, false);   // снимает WS_EX_NOACTIVATE без пересоздания окна
        w->requestActivate();
    }
    m_input->setFocus(Qt::MouseFocusReason);
}

void WeatherWidget::endEdit(bool giveBackToMenu)
{
    if (!m_editing)
        return;
    m_editing = false;
    m_input->clearFocus();
    if (QWindow* w = isDocked() ? nullptr : windowHandle())
        w->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    if (giveBackToMenu && parentWidget() && !isDocked())
        if (QWindow* mw = parentWidget()->window()->windowHandle())
            mw->requestActivate();
    emit busyChanged(false);
}

bool WeatherWidget::event(QEvent* e)
{
    // Активность ушла (клик в меню, в другое окно) — возвращаем безфокусный режим
    if (e->type() == QEvent::WindowDeactivate && m_editing)
        endEdit(false);
    return WidgetBase::event(e);
}

bool WeatherWidget::eventFilter(QObject* obj, QEvent* e)
{
    if (obj == m_input) {
        if (e->type() == QEvent::MouseButtonPress)
            beginEdit();
        else if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            if (m_changing)
                cancelChange();
            else
                endEdit(true);
            return true;
        }
    }
    return WidgetBase::eventFilter(obj, e);
}

// ---- режимы ----

WeatherWidget::CardRects WeatherWidget::cardLayout(const QRect& r) const
{
    CardRects c;
    const int under = 4 + kErrH + 4 + kInputH + kGap + kButtonH;   // всё, что под текстом
    const int textTop = r.top() + kHeader + kGap;
    const int textH = std::max(0, std::min(cardTextHeight(r.width()), r.bottom() + 1 - textTop - under));
    const int top = textTop + std::max(0, (r.bottom() + 1 - textTop - textH - under) / 2);
    const int errTop = top + textH + 4;
    const int inTop = errTop + kErrH + 4;
    const int btnTop = inTop + kInputH + kGap;
    const int bw = std::min(m_changing ? 110 : 140, r.width());
    const int both = bw + (m_changing ? 8 + 90 : 0);   // кнопки — посередине
    c.btn = QRect(r.left() + std::max(0, (r.width() - both) / 2), btnTop, bw, kButtonH);
    if (m_changing)
        c.cancel = QRect(c.btn.right() + 8, btnTop, std::min(90, std::max(0, r.right() - c.btn.right() - 8 + 1)), kButtonH);
    c.input = QRect(r.left(), inTop, r.width(), kInputH);
    c.err = QRect(r.left(), errTop, r.width(), kErrH);
    c.text = QRect(r.left(), top, r.width(), textH);
    return c;
}

void WeatherWidget::updateMode()
{
    const bool card = cardMode();
    if (!card && m_editing)
        endEdit(true);
    const QRect r = rect().adjusted(kPad, kPad, -kPad, -kPad);
    if (card && r.width() >= 60 && r.height() >= kHeader + kGap + kButtonH + kInputH + 20) {
        m_input->setGeometry(cardLayout(r).input);
        m_input->show();
    } else {
        m_input->hide();
    }
}

void WeatherWidget::startChange()
{
    m_changing = true;
    m_cardErr = Err::None;
    m_input->setText(m_city);
    m_input->selectAll();
    checkShape();
    updateMode();
    updateTooltip();
    update();
    beginEdit();
}

void WeatherWidget::cancelChange()
{
    endEdit(true);
    m_changing = false;
    m_submitting = false;
    m_cardErr = Err::None;
    checkShape();
    updateMode();
    updateTooltip();
    update();
}

void WeatherWidget::disableAll()
{
    endEdit(true);
    m_enabled = false;
    m_changing = false;
    m_submitting = false;
    m_cardErr = Err::None;
    m_err = Err::None;
    m_hasData = false;
    m_w = Weather();
    m_okAt = 0;
    m_city.clear();
    m_input->clear();
    saveFile();
    updateTooltip();
    checkShape();
    updateMode();
    update();
}

// «Включить» / «Применить»: единственное место, где название города уходит в сеть
void WeatherWidget::submit()
{
    const QString city = m_input->text().trimmed();
    if (city.isEmpty() || m_submitting)
        return;
    if (m_fetching) {
        m_cardErr = Err::Net;   // идёт плановое обновление — нажмите ещё раз через пару секунд
        update();
        return;
    }
    endEdit(true);
    m_submitting = true;
    m_cardErr = Err::None;
    Req q;
    q.city = city;
    q.geo = true;
    q.submit = true;
    startFetch(q);
    update();
}

// ---- запросы ----

void WeatherWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    applyStyle();   // тема могла смениться
    m_tick.start();   // обновление идёт только пока виджет виден
    onTick();
}

void WeatherWidget::hideEvent(QHideEvent* e)
{
    m_tick.stop();
    endEdit(false);
    WidgetBase::hideEvent(e);
}

// Погода обновляется и пока её показывает квадратик
void WeatherWidget::tileLiveChanged(bool on)
{
    if (on)
    {
        m_tick.start();
        onTick();
    }
    else if (!isVisible())
        m_tick.stop();
}

void WeatherWidget::resizeEvent(QResizeEvent* e)
{
    WidgetBase::resizeEvent(e);
    updateMode();
}

void WeatherWidget::onTick()
{
    checkShape();   // строка об осадках появляется и уходит со временем
    updateTooltip();
    update();
    if (!m_enabled || m_fetching || m_submitting)
        return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const bool old = !m_hasData || now - m_okAt >= kRefreshSec;
    if (old && now - m_lastAttempt >= (m_err != Err::None ? kRetryErr : kRetryOk)) {
        Req q;
        q.city = m_city;
        q.lat = m_lat;
        q.lon = m_lon;
        startFetch(q);
    }
}

void WeatherWidget::startFetch(const Req& q)
{
    if (m_fetching)
        return;
    m_fetching = true;
    m_lastAttempt = QDateTime::currentSecsSinceEpoch();
    if (m_http)
        m_http->cancel();
    m_http = std::make_shared<HttpCancel>();
    const QPointer<WeatherWidget> guard(this);
    const auto http = m_http;
    QThread* t = QThread::create([guard, q, http] {
        const Res r = fetchWeather(*http, q);
        if (http->cancelled())
            return;
        QMetaObject::invokeMethod(
            qApp, [guard, r] {
                if (guard)
                    guard->onResult(r);
            },
            Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void WeatherWidget::onResult(const Res& r)
{
    m_fetching = false;
    m_lastAttempt = QDateTime::currentSecsSinceEpoch();

    if (r.submit) {
        if (!m_submitting)
            return;   // пока ждали, нажали «Отмена»
        m_submitting = false;
        Weather w;
        Err err = r.err;
        if (err == Err::None && !parseForecast(r.body, w))
            err = Err::BadData;
        if (err != Err::None) {
            m_cardErr = err;
        } else {
            m_enabled = true;
            m_changing = false;
            m_cardErr = Err::None;
            m_err = Err::None;
            m_city = r.name;
            m_lat = r.lat;
            m_lon = r.lon;
            m_w = w;
            m_hasData = true;
            m_okAt = m_lastAttempt;
            saveFile();
        }
    } else {
        if (!m_enabled)
            return;   // пока ждали ответ, виджет выключили
        Weather w;
        if (r.err == Err::None && parseForecast(r.body, w)) {
            m_w = w;
            m_hasData = true;
            m_okAt = m_lastAttempt;
            m_err = Err::None;
            saveFile();
        } else {
            m_err = r.err == Err::None ? Err::BadData : r.err;
        }
    }
    updateTooltip();
    checkShape();
    updateMode();
    update();
}

// ---- мышь ----

WeatherWidget::Hit WeatherWidget::hitAt(const QPoint& pt) const
{
    if (m_btnRect.contains(pt))
        return Hit::Enable;
    if (m_cancelRect.contains(pt))
        return Hit::Cancel;
    if (m_changeRect.contains(pt))
        return Hit::Change;
    if (m_offRect.contains(pt))
        return Hit::Disable;
    return Hit::None;
}

void WeatherWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) {
        m_pressHit = hitAt(e->pos());
        if (m_pressHit != Hit::None) {
            e->accept();
            return;
        }
    }
    WidgetBase::mousePressEvent(e);   // пустое место — перетаскивание
}

void WeatherWidget::mouseMoveEvent(QMouseEvent* e)
{
    const Hit h = hitAt(e->pos());
    if (h != m_hover) {
        m_hover = h;
        if (h == Hit::None)
            unsetCursor();
        else
            setCursor(Qt::PointingHandCursor);
        update();
    }
    WidgetBase::mouseMoveEvent(e);
}

void WeatherWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_pressHit != Hit::None) {
        const Hit pressed = m_pressHit;
        m_pressHit = Hit::None;
        e->accept();
        if (e->button() == Qt::LeftButton && hitAt(e->pos()) == pressed) {
            switch (pressed) {
            case Hit::Enable:
                submit();
                break;
            case Hit::Cancel:
                cancelChange();
                break;
            case Hit::Change:
                startChange();
                break;
            case Hit::Disable:
                disableAll();
                break;
            default:
                break;
            }
        }
        return;
    }
    WidgetBase::mouseReleaseEvent(e);
}

void WeatherWidget::leaveEvent(QEvent* e)
{
    if (m_hover != Hit::None) {
        m_hover = Hit::None;
        unsetCursor();
        update();
    }
    WidgetBase::leaveEvent(e);
}

void WeatherWidget::hoverChanged(bool over)
{
    WidgetBase::hoverChanged(over);
    m_over = over;
    update();
}

// Меню виджета строит тот, кто его держит (меню, стол): свои два пункта добавляем в него при показе
void WeatherWidget::contextMenuEvent(QContextMenuEvent* e)
{
    if (cardMode()) {
        WidgetBase::contextMenuEvent(e);
        return;
    }
    struct Filter : QObject {
        WeatherWidget* w = nullptr;
        bool done = false;
        QPointer<QAction> change, off;
        bool eventFilter(QObject* o, QEvent* ev) override
        {
            auto* menu = !done && ev->type() == QEvent::Show ? qobject_cast<QMenu*>(o) : nullptr;
            if (menu && !menu->actions().isEmpty()) {
                done = true;
                QAction* first = menu->actions().first();
                change = new QAction(TXT("Сменить город"), menu);
                off = new QAction(TXT("Отключить"), menu);
                menu->insertActions(first, {change, off});
                menu->insertSeparator(first);
                connect(change, &QAction::triggered, w, [this] { QTimer::singleShot(0, w, &WeatherWidget::startChange); });
                connect(off, &QAction::triggered, w, [this] { QTimer::singleShot(0, w, &WeatherWidget::disableAll); });
            }
            return false;
        }
    } filter;
    filter.w = this;
    qApp->installEventFilter(&filter);
    const QPointer<WeatherWidget> self(this);
    WidgetBase::contextMenuEvent(e);   // меню открывается и закрывается внутри этого вызова
    qApp->removeEventFilter(&filter);
}

// ---- рисование ----

QString WeatherWidget::hintText() const
{
    switch (m_err) {
    case Err::Net:
    case Err::Server:
        return TXT("Нет связи с сервером");
    case Err::BadData:
    case Err::NotFound:
        return TXT("Данные недоступны");
    default:
        return {};
    }
}

void WeatherWidget::updateTooltip()
{
    if (cardMode() || !m_hasData) {
        setToolTip(QString());
        return;
    }
    QStringList lines;
    lines << QStringLiteral("%1: %2, %3").arg(m_city, degrees(m_w.temp), kindText(m_w.code));
    lines << TXT("Ощущается %1").arg(degrees(m_w.feels));
    lines << TXT("Ветер %1 км/ч").arg(qRound(m_w.wind));
    if (m_w.hum >= 0)
        lines << TXT("Влажность %1%").arg(m_w.hum);
    if (const QString rain = rainNow(); !rain.isEmpty())
        lines << rain;
    setToolTip(lines.join(QLatin1Char('\n')));
}

void WeatherWidget::paintBig(QPainter& p, const QRect& r) const
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    QColor line = text;
    line.setAlphaF(0.12f);
    const qreal k = r.width() < 260 ? 1.0 : std::clamp(r.height() / 420.0, 1.0, 1.35);   // на совсем большом виджете крупнее и текст
    QFont base = font();
    base.setPixelSize(qRound(12 * k));
    QFont row = base;
    row.setPixelSize(qRound(13 * k));
    const QFontMetrics fmBase(base), fmRow(row);
    p.setRenderHint(QPainter::Antialiasing);

    // Сейчас: значок и температура слева, подробности справа
    const int curRow = qRound(60 * k);
    const int iconS = qRound(52 * k);
    drawIcon(p, QRectF(r.left(), r.top() + (curRow - iconS) / 2.0, iconS, iconS), m_w.code);
    QFont big = base;
    big.setPixelSize(qRound(44 * k));
    big.setWeight(QFont::DemiBold);
    const QString now = degrees(m_w.temp);
    const int tx = r.left() + iconS + 10, tw = QFontMetrics(big).horizontalAdvance(now);
    p.setFont(big);
    p.setPen(text);
    p.drawText(QRect(tx, r.top(), tw + 4, curRow), Qt::AlignLeft | Qt::AlignVCenter, now);
    const QStringList lines{TXT("Ощущается %1").arg(degrees(m_w.feels)), TXT("Ветер %1 км/ч").arg(qRound(m_w.wind)),
                            m_w.hum >= 0 ? TXT("Влажность %1%").arg(m_w.hum) : kindText(m_w.code)};
    const int lh = fmBase.height() + 2, lw = r.right() - (tx + tw + 12) + 1;
    const bool narrow = lw < 100;   // справа не помещается — подробности строками под температурой
    const QString rain = rainNow();
    const int rainY = curRow + (narrow ? 3 * lh + 4 : 0);
    const int curH = rainY + (rain.isEmpty() ? 0 : lh + 4);
    p.setFont(base);
    p.setPen(sub);
    for (int i = 0; narrow && i < lines.size(); ++i)
        p.drawText(QRect(r.left(), r.top() + curRow + i * lh, r.width(), lh), Qt::AlignLeft | Qt::AlignVCenter, fmBase.elidedText(lines[i], Qt::ElideRight, r.width()));
    for (int i = 0; !narrow && i < lines.size(); ++i)
        p.drawText(QRect(r.right() + 1 - lw, r.top() + (curRow - 3 * lh) / 2 + i * lh, lw, lh), Qt::AlignRight | Qt::AlignVCenter,
                   fmBase.elidedText(lines[i], Qt::ElideRight, lw));

    if (!rain.isEmpty()) {
        p.setFont(row);
        p.setPen(text);
        p.drawText(QRect(r.left(), r.top() + rainY + 2, r.width(), lh + 2), Qt::AlignLeft | Qt::AlignVCenter, fmRow.elidedText(rain, Qt::ElideRight, r.width()));
    }

    // Дни снизу, остальное место — графику
    const int nDays = int(m_w.days.size());
    const int rest = r.height() - curH;
    // График не выше трети ширины: иначе линия крутая и задевает подписи
    const int chartMax = std::max(60, r.width() * 3 / 10) + 2 * lh + 32;
    const int dayH = std::clamp(std::max(rest * 56 / 100, rest - chartMax) / nDays, 26, 56);
    const int daysTop = r.bottom() + 1 - nDays * dayH;
    p.fillRect(QRect(r.left(), daysTop - 7, r.width(), 1), line);

    // Почасовая линия: градусы над точками, часы под графиком
    const int n = int(m_w.hours.size());
    const auto [mnIt, mxIt] = std::minmax_element(m_w.hours.begin(), m_w.hours.end());
    const double lo = *mnIt, range = std::max(1.0, *mxIt - lo);
    const int hourY = daysTop - 14 - lh;
    const QRectF chart(r.left() + 14, r.top() + curH + lh + 10, r.width() - 17, std::max(16, hourY - 8 - (r.top() + curH + lh + 10)));
    const auto pos = [&](int i) { return QPointF(chart.left() + chart.width() * i / (n - 1), chart.bottom() - (m_w.hours.at(i) - lo) / range * chart.height()); };
    QPainterPath path(pos(0));
    for (int i = 0; i + 1 < n; ++i) {
        // Плавная линия через все точки (Катмулл — Ром)
        const QPointF a = pos(std::max(0, i - 1)), b = pos(i), c = pos(i + 1), d = pos(std::min(n - 1, i + 2));
        path.cubicTo(b + (c - a) / 6, c - (d - b) / 6, c);
    }
    p.setPen(QPen(text, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    for (int i = 0; i < n; i += 6) {
        const QPointF c = pos(i);
        p.setPen(Qt::NoPen);
        p.setBrush(text);
        p.drawEllipse(c, 3, 3);
        const auto label = [&](const QString& s, qreal y, const QColor& col) {
            const qreal w = fmBase.horizontalAdvance(s) + 2;
            const qreal x = std::clamp(c.x() - w / 2, qreal(r.left()), qreal(r.right() + 1 - w));
            p.setFont(base);
            p.setPen(col);
            p.drawText(QRectF(x, y, w, lh), Qt::AlignCenter, s);
        };
        label(degrees(m_w.hours.at(i)), c.y() - 6 - lh, text);
        label(QStringLiteral("%1:00").arg((m_w.hourStart + i) % 24, 2, 10, QLatin1Char('0')), hourY, sub);
    }

    // Дни: общая шкала недели, светлый отрезок — от минимума до максимума дня
    double wLo = 1e9, wHi = -1e9;
    int nameW = 0, degW = 0;
    QStringList names;
    for (int i = 0; i < nDays; ++i) {
        const Day& d = m_w.days.at(i);
        wLo = std::min(wLo, d.mn);
        wHi = std::max(wHi, d.mx);
        QString name = i == 0 ? TXT("Сегодня") : Lang::locale().toString(QDate::fromString(d.date, Qt::ISODate), QStringLiteral("ddd"));
        if (!name.isEmpty())
            name[0] = name.at(0).toUpper();
        names << name;
        nameW = std::max(nameW, fmRow.horizontalAdvance(name));
        degW = std::max({degW, fmRow.horizontalAdvance(degrees(d.mn)), fmRow.horizontalAdvance(degrees(d.mx))});
    }
    const double span = std::max(1.0, wHi - wLo);
    const int icon = std::min(dayH - 4, qRound(26 * k));
    int iconX = r.left() + nameW + 14;
    const bool anyPop = std::any_of(m_w.days.cbegin(), m_w.days.cend(), [](const Day& d) { return d.pop >= kDayPop; });
    const int popW = anyPop ? fmBase.horizontalAdvance(QStringLiteral("100%")) + 6 : 0;
    int barR = r.right() + 1 - degW - 10;
    int barL = std::max(iconX + icon + popW + 14 + degW + 10, barR - r.width() * 2 / 5);
    if (barR - barL < 24)
        barL = barR + 2;   // узко: без шкалы, только два числа рядом
    // Узко, и процент наезжает на минимум: «Сегодня» — днём недели, отступы меньше
    int popGap = 6;
    if (anyPop && barL - 10 - degW < iconX + icon + popGap + popW - 6) {
        names[0] = Lang::locale().toString(QDate::fromString(m_w.days.at(0).date, Qt::ISODate), QStringLiteral("ddd"));
        if (!names[0].isEmpty())
            names[0][0] = names[0].at(0).toUpper();
        nameW = 0;
        for (const QString& s : std::as_const(names))
            nameW = std::max(nameW, fmRow.horizontalAdvance(s));
        iconX = r.left() + nameW + 6;
        popGap = 2;
    }
    for (int i = 0; i < nDays; ++i) {
        const Day& d = m_w.days.at(i);
        const int y = daysTop + i * dayH;
        p.setFont(row);
        p.setPen(text);
        p.drawText(QRect(r.left(), y, nameW + 2, dayH), Qt::AlignLeft | Qt::AlignVCenter, names[i]);
        drawIcon(p, QRectF(iconX, y + (dayH - icon) / 2.0, icon, icon), d.code);
        if (d.pop >= kDayPop) {
            p.setFont(base);
            p.setPen(sub);
            p.drawText(QRect(iconX + icon + popGap, y, popW, dayH), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("%1%").arg(d.pop));
            p.setFont(row);
            p.setPen(text);
        }
        p.drawText(QRect(barR, y, r.right() + 1 - barR, dayH), Qt::AlignRight | Qt::AlignVCenter, degrees(d.mx));
        p.setPen(sub);
        p.drawText(QRect(barL - 10 - degW, y, degW, dayH), Qt::AlignRight | Qt::AlignVCenter, degrees(d.mn));
        const qreal cy = y + dayH / 2.0, w = barR - barL;
        if (w < 12)
            continue;
        p.setPen(Qt::NoPen);
        p.setBrush(line);
        p.drawRoundedRect(QRectF(barL, cy - 2, w, 4), 2, 2);
        const qreal x0 = barL + (d.mn - wLo) / span * w, x1 = barL + (d.mx - wLo) / span * w;
        p.setBrush(text);
        p.drawRoundedRect(QRectF(std::min(x0, barL + w - 4), cy - 2, std::max(4.0, x1 - x0), 4), 2, 2);
    }
}

void WeatherWidget::paintContent(QPainter& p)
{
    m_btnRect = QRect();
    m_cancelRect = QRect();
    m_changeRect = QRect();
    m_offRect = QRect();
    const QRect r = rect().adjusted(kPad, kPad, -kPad, -kPad);
    if (r.width() < 40 || r.height() < 20)
        return;
    p.setClipRect(rect());

    QFont base = font();
    base.setPixelSize(12);
    QFont bold = base;
    bold.setPixelSize(13);
    bold.setWeight(QFont::DemiBold);
    QFont fine = base;
    fine.setPixelSize(11);
    const QColor text = Theme::TextColor.color();
    const QColor sub = Theme::SubText.color();
    const QColor warn = Theme::Light ? QColor(176, 104, 0) : QColor(245, 166, 35);   // на светлом фоне яркий оранжевый не читается
    const QFontMetrics fmBold(bold), fmBase(base), fmFine(fine);

    // Заголовок
    const QRect headRect(r.left(), r.top(), r.width(), kHeader);
    p.setFont(bold);
    p.setPen(text);
    const QString title = widgetTitle();
    const int titleW = fmBold.horizontalAdvance(title);
    const auto drawTitle = [&] {
        p.setFont(bold);
        p.setPen(text);
        p.drawText(headRect, Qt::AlignLeft | Qt::AlignTop, fmBold.elidedText(title, Qt::ElideRight, r.width()));
    };

    // ---- карточка согласия / смены города ----
    if (cardMode()) {
        drawTitle();
        const CardRects c = cardLayout(r);
        p.setFont(base);
        p.setPen(sub);
        p.drawText(c.text, Qt::TextWordWrap | Qt::AlignHCenter | Qt::AlignTop, TXT("Виджет запрашивает погоду у open-meteo.com (без ключа и аккаунта); отправляется только название города. Пока вы не нажмёте «Включить», виджет никуда не обращается."));

        QString msg;
        if (m_submitting)
            msg = TXT("Поиск…");
        else if (m_cardErr == Err::NotFound)
            msg = TXT("Город не найден");
        else if (m_cardErr == Err::Net || m_cardErr == Err::Server)
            msg = TXT("Нет связи с сервером");
        else if (m_cardErr != Err::None)
            msg = TXT("Данные недоступны");
        if (!msg.isEmpty()) {
            p.setFont(fine);
            p.setPen(m_submitting ? sub : warn);
            p.drawText(c.err, Qt::AlignCenter, fmFine.elidedText(msg, Qt::ElideRight, c.err.width()));
        }

        p.setRenderHint(QPainter::Antialiasing);
        m_btnRect = c.btn;
        QColor bg = Theme::controlFill();
        if (m_hover == Hit::Enable)
            bg = bg.lighter(115);
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(c.btn, 6, 6);
        p.setPen(Theme::onFill(bg));
        p.setFont(base);
        p.drawText(c.btn, Qt::AlignCenter, m_changing ? TXT("Применить") : TXT("Включить"));
        if (m_changing && c.cancel.width() > 30) {
            m_cancelRect = c.cancel;
            p.setPen(Qt::NoPen);
            p.setBrush(m_hover == Hit::Cancel ? Theme::TileHover.color() : Theme::ChipBg.color());
            p.drawRoundedRect(c.cancel, 6, 6);
            p.setPen(text);
            p.drawText(c.cancel, Qt::AlignCenter, TXT("Отмена"));
        }
        return;
    }

    // ---- погода ----
    const int footerTop = r.bottom() - kFooter + 1;
    const int bodyTop = r.top() + kHeader;
    // Внизу — только сообщение о старых данных; нет его — место достаётся прогнозу
    QString hint;
    if (m_hasData && m_err != Err::None && m_okAt > 0)
        hint = TXT("устарело (%1)").arg(QDateTime::fromSecsSinceEpoch(m_okAt).time().toString(QStringLiteral("HH:mm")));
    const int bodyBottom = hint.isEmpty() ? r.bottom() + 1 : footerTop - 6;
    if (!hint.isEmpty()) {
        p.setFont(fine);
        p.setPen(sub);
        p.drawText(QRect(r.left(), footerTop, r.width(), kFooter), Qt::AlignLeft | Qt::AlignVCenter, fmFine.elidedText(hint, Qt::ElideRight, r.width()));
    }

    // Заголовок: город после названия; под курсором справа «Сменить город» и «Отключить»
    {
        int right = r.right() + 1 - foldReserve();
        bool titled = true;
        if (m_over) {
            const QString change = TXT("Сменить город");
            const QString off = TXT("Отключить");
            const int offW = fmFine.horizontalAdvance(off);
            const int chW = fmFine.horizontalAdvance(change);
            int x = right - offW - 12 - chW;
            if (x < r.left() + titleW + 8) {   // узко: ссылки вместо названия
                titled = false;
                x = r.left();
            }
            m_changeRect = QRect(x, r.top(), chW, kHeader - 4);
            m_offRect = QRect(m_changeRect.right() + 13, r.top(), offW, kHeader - 4);
            for (int i = 0; i < 2; ++i) {
                const bool isOff = i == 1;
                const bool hov = m_hover == (isOff ? Hit::Disable : Hit::Change);
                QFont link = fine;
                link.setUnderline(hov);
                p.setFont(link);
                p.setPen(hov ? text : sub);
                p.drawText(isOff ? m_offRect : m_changeRect, Qt::AlignLeft | Qt::AlignVCenter, isOff ? off : change);
            }
            right = x - 8;
        }
        if (titled) {
            drawTitle();
            const int cityW = right - r.left() - titleW - 12;
            if (cityW > 30) {
                p.setFont(base);
                p.setPen(sub);
                p.drawText(QRect(r.left() + titleW + 12, r.top() + 1, cityW, kHeader), Qt::AlignLeft | Qt::AlignTop, fmBase.elidedText(m_city, Qt::ElideRight, cityW));
            }
        }
    }

    if (!m_hasData) {
        const QString msg = m_err != Err::None ? hintText() : TXT("Загрузка…");
        p.setFont(base);
        p.setPen(sub);
        p.drawText(QRect(r.left(), bodyTop, r.width(), std::max(0, bodyBottom - bodyTop)), Qt::TextWordWrap | Qt::AlignCenter, msg);
        return;
    }

    // Большой размер: крупнее главное, почасовой график с подписями, дни строками со шкалой от холода к теплу
    if (bodyBottom - bodyTop >= kBigBody && r.width() >= 170 && !m_w.days.isEmpty() && m_w.hours.size() >= 2) {
        paintBig(p, QRect(r.left(), bodyTop, r.width(), bodyBottom - bodyTop));
        return;
    }

    // Сейчас
    int y = bodyTop;
    const QString rain = rainNow();
    const bool rainBelow = !rain.isEmpty() && y + kCurH + kRainH <= bodyBottom;
    const int curH = kCurH + (rainBelow ? kRainH : 0);
    const bool daysBelow = !m_w.days.isEmpty() && bodyBottom - y - curH >= kSect + kDaysH;
    int usedRight = r.left();   // где кончается блок «сейчас» — правее в низком виджете встают дни
    {
        const int iconS = 48;
        drawIcon(p, QRectF(r.left(), y, iconS, iconS), m_w.code);
        QFont big = base;
        big.setPixelSize(32);
        big.setWeight(QFont::DemiBold);
        const QFontMetrics fmBig(big);
        const QString t = degrees(m_w.temp);
        const int tx = r.left() + iconS + 8;
        const int tw = fmBig.horizontalAdvance(t);
        p.setFont(big);
        p.setPen(text);
        p.drawText(QRect(tx, y - 2, tw + 4, 38), Qt::AlignLeft | Qt::AlignVCenter, t);

        const QString feels = TXT("Ощущается %1").arg(degrees(m_w.feels));
        const QString wind = TXT("Ветер %1 км/ч").arg(qRound(m_w.wind));
        const QString hum = m_w.hum >= 0 ? TXT("Влажность %1%").arg(m_w.hum) : QString();
        const int colX = tx + tw + 14;
        if (r.right() - colX >= 110) {
            p.setFont(base);
            p.setPen(sub);
            QStringList lines = QStringList() << feels << wind << (hum.isEmpty() ? kindText(m_w.code) : hum);
            // Строке об осадках нет места ниже — она важнее влажности
            const bool inColumn = !rain.isEmpty() && !rainBelow;
            if (inColumn)
                lines[2] = rain;
            for (int i = 0; i < lines.size(); ++i) {
                p.setPen(inColumn && i == 2 ? text : sub);
                p.drawText(QRect(colX, y + 1 + i * 15, r.right() - colX + 1, 15), Qt::AlignLeft | Qt::AlignVCenter, fmBase.elidedText(lines.at(i), Qt::ElideRight, r.right() - colX + 1));
                usedRight = std::max(usedRight, colX + std::min(fmBase.horizontalAdvance(lines.at(i)), r.right() - colX + 1));
            }
        } else {
            // Узко: всё одной строкой под температурой
            QString one = TXT("ощущ. %1").arg(degrees(m_w.feels)) + QStringLiteral(" · ") + TXT("%1 км/ч").arg(qRound(m_w.wind));
            if (m_w.hum >= 0)
                one += QStringLiteral(" · ") + QStringLiteral("%1%").arg(m_w.hum);
            if (!rain.isEmpty() && !rainBelow)
                one = rain;
            p.setFont(fine);
            p.setPen(sub);
            p.drawText(QRect(tx, y + 38, r.right() - tx + 1, 14), Qt::AlignLeft | Qt::AlignVCenter, fmFine.elidedText(one, Qt::ElideRight, r.right() - tx + 1));
            usedRight = r.right();
        }
    }
    if (rainBelow) {
        p.setFont(base);
        p.setPen(text);
        p.drawText(QRect(r.left(), y + kCurH, r.width(), kRainH), Qt::AlignLeft | Qt::AlignVCenter, fmBase.elidedText(rain, Qt::ElideRight, r.width()));
        usedRight = std::max(usedRight, r.left() + std::min(fmBase.horizontalAdvance(rain), r.width()));
    }

    // Прогноз на 5 дней: под блоком «сейчас», а в широком низком виджете — справа от него
    if (daysBelow) {
        y += curH + kSect;
        paintDays(p, QRect(r.left(), y, r.width(), kDaysH), std::min(int(m_w.days.size()), std::max(1, r.width() / 50)));
        y += kDaysH;
    } else {
        const QRect right(usedRight + 20, bodyTop, r.right() - usedRight - 19, bodyBottom - bodyTop);
        const int n = std::min(int(m_w.days.size()), right.width() / 46);
        if (n >= 3 && right.height() >= 52) {
            // Колонки не расползаются по всей ширине: прижаты к правому краю
            const int w = std::min(right.width(), n * 56);
            paintDays(p, QRect(right.right() - w + 1, right.top(), w, std::min(right.height(), int(kDaysH))), n);
        }
        y += curH;
    }

    // Почасовая мини-линия
    if (m_w.hours.size() >= 2 && bodyBottom - y >= kSect + kHoursH) {
        y += kSect;
        const int n = int(m_w.hours.size());
        const auto [mnIt, mxIt] = std::minmax_element(m_w.hours.begin(), m_w.hours.end());
        const double lo = *mnIt;
        const double range = std::max(1.0, *mxIt - lo);
        const double step = r.width() / double(kMaxHours);
        const int chartH = std::clamp(bodyBottom - y - 24, 24, 56);
        const QRectF chart(r.left(), y + 4, r.width(), chartH);
        auto pos = [&](int i) { return QPointF(r.left() + i * step, chart.bottom() - (m_w.hours.at(i) - lo) / range * chart.height()); };
        QPainterPath path;
        for (int i = 0; i < n; ++i)
            i == 0 ? path.moveTo(pos(i)) : path.lineTo(pos(i));
        p.setRenderHint(QPainter::Antialiasing);
        QPen pen(Theme::TextColor.color(), 1.8);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TextColor.color());
        const QFontMetrics fmHour(base);
        p.setFont(base);
        auto hourLbl = [&](int i) { return QStringLiteral("%1:00 %2").arg((m_w.hourStart + i) % 24, 2, 10, QLatin1Char('0')).arg(degrees(m_w.hours.at(i))); };
        bool fullLbl = true;   // подписи единообразны: либо все «час + градусы», либо все только градусы
        for (int i = 0; i < n; i += 6)
            fullLbl = fullLbl && fmHour.horizontalAdvance(hourLbl(i)) <= int(step * 6);
        for (int i = 0; i < n; i += 6) {
            const QPointF c = pos(i);
            p.setPen(Qt::NoPen);
            p.drawEllipse(c, 2.5, 2.5);
            p.setPen(sub);
            const QString lbl = fullLbl ? hourLbl(i) : degrees(m_w.hours.at(i));   // узко: только температура
            const int colX = r.left() + int(i * step);
            p.drawText(QRect(colX, y + chartH + 6, int(step * 6), 16), Qt::AlignLeft | Qt::AlignVCenter, fmHour.elidedText(lbl, Qt::ElideRight, int(step * 6)));
        }
    }
}

QString WeatherWidget::foldTitle() const
{
    return TXT("Погода");
}

QString WeatherWidget::foldSummary() const
{
    if (!m_enabled)
        return TXT("Выключен");
    if (!m_hasData)
        return QStringLiteral("…");
    const int t = qRound(m_w.temp);
    return (t > 0 ? QStringLiteral("+%1°") : QStringLiteral("%1°")).arg(t) + QStringLiteral(" · ") + m_city;
}

RowInfo WeatherWidget::rowInfo() const
{
    RowInfo r = WidgetBase::rowInfo();
    if (m_enabled && m_hasData)
        r.cols = {{foldInfo().value, m_city}};
    return r;
}

FoldInfo WeatherWidget::foldInfo() const
{
    FoldInfo i;
    if (m_enabled && m_hasData)
        i.value = QStringLiteral("%1°").arg(qRound(m_w.temp)).replace(QLatin1Char('-'), QChar(0x2212));
    i.tip = foldSummary();
    return i;
}

void WeatherWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, Glyphs::Kind::Sun, r, c, Theme::PanelBg.color());
}

void WeatherWidget::foldChanged(bool folded)
{
    if (folded)
        endEdit(true);
    else
        updateMode();
}

void WeatherWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_tick.stop();
    else
    {
        m_tick.start();
        onTick();
    }
}
