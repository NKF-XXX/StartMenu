#include "CalendarFeed.h"
#include "PlayBox.h"

#include "Lang.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <winhttp.h>

namespace
{
constexpr qint64 MaxBody = 20 * 1024 * 1024;
constexpr ULONGLONG MaxMs = 40000;

struct Prop
{
    QString value;
    QHash<QString, QString> params;
};
using Props = QMultiHash<QString, Prop>;

struct Rule
{
    QString freq;                         // пусто — не повторяется
    int interval = 1, count = 0;
    QDateTime until;
    bool untilDate = false;               // UNTIL без времени: день целиком
    QList<std::pair<int, int>> byDay;     // номер (0 — каждый), день недели 1…7
    QList<int> byMonthDay, byMonth, bySetPos;
    int weekStart = 1;
};

struct Event
{
    QString uid, title, text;
    QDateTime start, end;
    bool allDay = false, cancelled = false;
    Rule rule;
    QSet<qint64> skip;                    // EXDATE и перенесённые повторы, секунды UTC
    QSet<QDate> skipDays;
    QList<QDateTime> extra;               // RDATE
    qint64 instead = 0;                   // RECURRENCE-ID: вместо какого повтора эта запись
};

QString unescape(const QString& s)
{
    QString out;
    out.reserve(s.size());
    for (int i = 0; i < s.size(); ++i)
    {
        if (s[i] != QLatin1Char('\\') || i + 1 >= s.size())
        {
            out += s[i];
            continue;
        }
        const QChar c = s[++i];
        out += c == QLatin1Char('n') || c == QLatin1Char('N') ? QChar(QLatin1Char('\n')) : c;
    }
    return out;
}

// ИМЯ;ПАРАМЕТР="зна:чение":ЗНАЧЕНИЕ
bool splitLine(const QString& line, QString& name, Prop& p)
{
    bool quoted = false;
    int colon = -1;
    QList<int> semis;
    for (int i = 0; i < line.size() && colon < 0; ++i)
    {
        if (line[i] == QLatin1Char('"'))
            quoted = !quoted;
        else if (!quoted && line[i] == QLatin1Char(';'))
            semis.append(i);
        else if (!quoted && line[i] == QLatin1Char(':'))
            colon = i;
    }
    if (colon < 0)
        return false;
    semis.append(colon);
    name = line.left(semis.first()).toUpper();
    p.value = line.mid(colon + 1);
    for (int k = 0; k + 1 < semis.size(); ++k)
    {
        const QString part = line.mid(semis[k] + 1, semis[k + 1] - semis[k] - 1);
        p.params.insert(part.section(QLatin1Char('='), 0, 0).toUpper(), part.section(QLatin1Char('='), 1).remove(QLatin1Char('"')));
    }
    return true;
}

// Пояса календаря: имя IANA («Europe/Moscow»), имя Windows («Russian Standard Time») или своё — тогда по смещению из VTIMEZONE
class Zones
{
public:
    void setOffset(const QString& id, const QString& offset) { m_offsets.insert(id, offset); }
    QTimeZone get(const QString& id)
    {
        const auto it = m_cache.constFind(id);
        if (it != m_cache.constEnd())
            return *it;
        QTimeZone z(id.toUtf8());
        if (!z.isValid())
            if (const QByteArray iana = QTimeZone::windowsIdToDefaultIanaId(id.toUtf8()); !iana.isEmpty())
                z = QTimeZone(iana);
        if (!z.isValid() && id.count(QLatin1Char('/')) >= 2) // «/служба/Europe/Moscow»
            z = QTimeZone(id.section(QLatin1Char('/'), -2).toUtf8());
        if (!z.isValid())
        {
            static const QRegularExpression re(QStringLiteral("^([+-])(\\d{2})(\\d{2})"));
            const auto m = re.match(m_offsets.value(id));
            z = m.hasMatch() ? QTimeZone((m.captured(1) == QLatin1String("-") ? -1 : 1) * (m.captured(2).toInt() * 3600 + m.captured(3).toInt() * 60)) : QTimeZone::systemTimeZone();
        }
        m_cache.insert(id, z);
        return z;
    }

private:
    QHash<QString, QString> m_offsets;
    QHash<QString, QTimeZone> m_cache;
};

QDateTime readTime(const QString& value, const QString& tzid, Zones& zones, bool* dateOnly = nullptr)
{
    const QString v = value.trimmed();
    if (dateOnly)
        *dateOnly = v.size() == 8;
    const QDate d = QDate::fromString(v.left(8), QStringLiteral("yyyyMMdd"));
    if (v.size() == 8)
        return d.isValid() ? QDateTime(d, QTime(0, 0)) : QDateTime();
    const QTime t = QTime::fromString(v.mid(9, 6), QStringLiteral("HHmmss"));
    if (!d.isValid() || !t.isValid())
        return {};
    if (v.endsWith(QLatin1Char('Z')))
        return QDateTime(d, t, QTimeZone::utc());
    return tzid.isEmpty() ? QDateTime(d, t) : QDateTime(d, t, zones.get(tzid)); // без пояса — «местное, где бы вы ни были»
}

QDateTime readTime(const Prop& p, Zones& zones, bool* dateOnly = nullptr) { return readTime(p.value, p.params.value(QStringLiteral("TZID")), zones, dateOnly); }

qint64 readDuration(const QString& s) // PT1H30M, P1D; секунды
{
    static const QRegularExpression re(QStringLiteral("^\\+?P(?:(\\d+)W)?(?:(\\d+)D)?(?:T(?:(\\d+)H)?(?:(\\d+)M)?(?:(\\d+)S)?)?$"));
    const auto m = re.match(s.trimmed());
    return m.hasMatch() ? m.captured(1).toLongLong() * 604800 + m.captured(2).toLongLong() * 86400 + m.captured(3).toLongLong() * 3600 + m.captured(4).toLongLong() * 60 + m.captured(5).toLongLong() : 0;
}

int weekday(const QString& two)
{
    static const QStringList days{QStringLiteral("MO"), QStringLiteral("TU"), QStringLiteral("WE"), QStringLiteral("TH"), QStringLiteral("FR"), QStringLiteral("SA"), QStringLiteral("SU")};
    return static_cast<int>(days.indexOf(two.toUpper())) + 1;
}

Rule readRule(const QString& s, Zones& zones)
{
    Rule r;
    const auto ints = [](const QString& v) {
        QList<int> out;
        for (const QString& x : v.split(QLatin1Char(','), Qt::SkipEmptyParts))
            out.append(x.toInt());
        return out;
    };
    for (const QString& part : s.split(QLatin1Char(';'), Qt::SkipEmptyParts))
    {
        const QString k = part.section(QLatin1Char('='), 0, 0).toUpper(), v = part.section(QLatin1Char('='), 1);
        if (k == QLatin1String("FREQ"))
            r.freq = v.toUpper();
        else if (k == QLatin1String("INTERVAL"))
            r.interval = qMax(1, v.toInt());
        else if (k == QLatin1String("COUNT"))
            r.count = qMax(0, v.toInt());
        else if (k == QLatin1String("UNTIL"))
            r.until = readTime(v, {}, zones, &r.untilDate);
        else if (k == QLatin1String("BYMONTHDAY"))
            r.byMonthDay = ints(v);
        else if (k == QLatin1String("BYMONTH"))
            r.byMonth = ints(v);
        else if (k == QLatin1String("BYSETPOS"))
            r.bySetPos = ints(v);
        else if (k == QLatin1String("WKST"))
            r.weekStart = qMax(1, weekday(v));
        else if (k == QLatin1String("BYDAY"))
            for (const QString& x : v.split(QLatin1Char(','), Qt::SkipEmptyParts))
                if (const int d = weekday(x.right(2)); d > 0)
                    r.byDay.append({x.left(x.size() - 2).toInt(), d});
    }
    return r;
}

// Подходит ли день месяцу по правилу (без BYSETPOS)
bool monthDayFits(const Rule& r, const QDate& d, const QDate& first)
{
    if (r.byDay.isEmpty() && r.byMonthDay.isEmpty())
        return d.day() == first.day();
    if (!r.byMonthDay.isEmpty() && !r.byMonthDay.contains(d.day()) && !r.byMonthDay.contains(d.day() - d.daysInMonth() - 1))
        return false;
    if (r.byDay.isEmpty())
        return true;
    const int nth = (d.day() - 1) / 7 + 1, fromEnd = -((d.daysInMonth() - d.day()) / 7 + 1);
    return std::any_of(r.byDay.cbegin(), r.byDay.cend(), [&](const std::pair<int, int>& b) { return b.second == d.dayOfWeek() && (b.first == 0 || b.first == nth || b.first == fromEnd); });
}

// Повторяется ли встреча, начавшаяся first, в день d (без COUNT, UNTIL и исключений)
bool dayFits(const Rule& r, const QDate& first, const QDate& d)
{
    if (d < first)
        return false;
    if (d == first)
        return true;
    const auto dayListed = [&] { return std::any_of(r.byDay.cbegin(), r.byDay.cend(), [&](const std::pair<int, int>& b) { return b.second == d.dayOfWeek(); }); };
    if (!r.byMonth.isEmpty() && !r.byMonth.contains(d.month()))
        return false;
    if (r.freq == QLatin1String("DAILY"))
        return first.daysTo(d) % r.interval == 0 && (r.byDay.isEmpty() || dayListed()) && (r.byMonthDay.isEmpty() || r.byMonthDay.contains(d.day()));
    if (r.freq == QLatin1String("WEEKLY"))
    {
        const auto weekOf = [&r](const QDate& x) { return x.addDays(-((x.dayOfWeek() - r.weekStart + 7) % 7)); };
        return weekOf(first).daysTo(weekOf(d)) / 7 % r.interval == 0 && (r.byDay.isEmpty() ? d.dayOfWeek() == first.dayOfWeek() : dayListed());
    }
    const int months = (d.year() - first.year()) * 12 + d.month() - first.month();
    if (r.freq == QLatin1String("MONTHLY"))
    {
        if (months % r.interval != 0)
            return false;
    }
    else if (r.freq == QLatin1String("YEARLY"))
    {
        if ((d.year() - first.year()) % r.interval != 0 || (r.byMonth.isEmpty() && d.month() != first.month()))
            return false;
    }
    else
        return false; // чаще раза в день встречи не повторяются
    if (!monthDayFits(r, d, first))
        return false;
    if (r.bySetPos.isEmpty())
        return true;
    int at = 0, all = 0; // «последний рабочий день месяца»: BYDAY=MO…FR, BYSETPOS=-1
    for (int k = 1; k <= d.daysInMonth(); ++k)
        if (monthDayFits(r, QDate(d.year(), d.month(), k), first))
        {
            ++all;
            if (k == d.day())
                at = all;
        }
    return r.bySetPos.contains(at) || r.bySetPos.contains(at - all - 1);
}

QList<QDateTime> startsOf(const Event& e, const QDateTime& from, const QDateTime& to)
{
    QList<QDateTime> out;
    const auto add = [&](const QDateTime& s) {
        // Повторы по правилу друг друга не дублируют: сверяться со списком нужно только при добавленных вручную (RDATE)
        if (s >= from && s <= to && !e.skip.contains(s.toSecsSinceEpoch()) && !e.skipDays.contains(s.date()) && (e.extra.isEmpty() || !out.contains(s)))
            out.append(s);
    };
    for (const QDateTime& s : e.extra)
        add(s);
    if (e.rule.freq.isEmpty())
    {
        add(e.start);
        return out;
    }
    const Rule& r = e.rule;
    const QDate first = e.start.date();
    // Дни считаем в поясе самой встречи: «каждый вторник в 23:00 по Нью-Йорку» здесь — уже среда
    const QDate a = from.toTimeZone(e.start.timeZone()).date().addDays(-1), b = to.toTimeZone(e.start.timeZone()).date().addDays(1);
    int n = 0;
    for (QDate d = r.count > 0 ? first : qMax(first, a); d <= b; d = d.addDays(1))
    {
        if (!dayFits(r, first, d))
            continue;
        if (r.count > 0 && ++n > r.count)
            break;
        QDateTime s = e.start;
        s.setDate(d);
        if (r.until.isValid() && (r.untilDate ? d > r.until.date() : s > r.until))
            break;
        if (d >= a)
            add(s);
    }
    return out;
}

// Хост службы созвонов или его поддомен — не просто похожая строка в адресе
bool callHost(const QUrl& u)
{
    const QString h = u.host().toLower(), path = u.path();
    const auto is = [&h](const char* d) { return h == QLatin1String(d) || h.endsWith(QLatin1Char('.') + QLatin1String(d)); };
    if (is("zoom.us") || is("zoomgov.com"))
        return path.startsWith(QLatin1String("/j/")) || path.startsWith(QLatin1String("/my/")) || path.startsWith(QLatin1String("/w/")) || path.startsWith(QLatin1String("/s/"));
    if (is("teams.microsoft.com") || is("teams.live.com"))
        return path.contains(QLatin1String("/meetup-join/")) || path.startsWith(QLatin1String("/meet/"));
    if (is("discord.com"))
        return path.startsWith(QLatin1String("/invite/")) || path.startsWith(QLatin1String("/channels/"));
    if (is("webex.com") || is("meet.google.com") || is("telemost.yandex.ru") || is("telemost.yandex.com") || is("whereby.com") || is("meet.jit.si") || is("discord.gg") || is("chime.aws")
        || is("gotomeeting.com") || is("gotomeet.me") || is("salutejazz.ru") || is("ktalk.ru"))
        return path.size() > 1;
    return false;
}

struct Net
{
    HINTERNET h = nullptr;
    explicit Net(HINTERNET x) : h(x) {}
    ~Net() { if (h) WinHttpCloseHandle(h); }
    Net(const Net&) = delete;
    Net& operator=(const Net&) = delete;
};

CalendarFeed::Error download(const QUrl& url, QByteArray& body)
{
    using CalendarFeed::Error;
    if (PlayBox::active())   // песочница в сеть не ходит
        return Error::Net;
    const ULONGLONG t0 = GetTickCount64();
    const std::wstring host = url.host(QUrl::FullyEncoded).toStdWString();
    QString path = url.path(QUrl::FullyEncoded);
    if (path.isEmpty())
        path = QStringLiteral("/");
    if (url.hasQuery())
        path += QLatin1Char('?') + url.query(QUrl::FullyEncoded);
    Net session(WinHttpOpen(L"StartMenu-Calendar/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h)
        return Error::Net;
    WinHttpSetTimeouts(session.h, 10000, 10000, 10000, 15000);
    Net conn(WinHttpConnect(session.h, host.c_str(), static_cast<INTERNET_PORT>(url.port(443)), 0));
    if (!conn.h)
        return Error::Net;
    Net req(WinHttpOpenRequest(conn.h, L"GET", path.toStdWString().c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req.h)
        return Error::Net;
    // iCloud переадресует на свой сервер; с https на http — нельзя: ссылка секретная
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP, unzip = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    WinHttpSetOption(req.h, WINHTTP_OPTION_DECOMPRESSION, &unzip, sizeof(unzip));
    if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req.h, nullptr))
        return Error::Net;
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return Error::Net;
    if (status >= 400 && status < 500)
        return Error::Denied;
    if (status != 200)
        return Error::Net;
    for (;;)
    {
        DWORD avail = 0, got = 0;
        if (GetTickCount64() - t0 > MaxMs || !WinHttpQueryDataAvailable(req.h, &avail) || body.size() + qint64(avail) > MaxBody)
            return Error::Net;
        if (avail == 0)
            return Error::None;
        QByteArray chunk(static_cast<qsizetype>(avail), Qt::Uninitialized);
        if (!WinHttpReadData(req.h, chunk.data(), avail, &got))
            return Error::Net;
        body.append(chunk.constData(), static_cast<qsizetype>(got));
    }
}
}

namespace CalendarFeed
{
QUrl normalize(const QString& link)
{
    QString s = link.trimmed();
    if (s.startsWith(QLatin1String("webcal://"), Qt::CaseInsensitive))
        s = QStringLiteral("https://") + s.mid(9);
    const QUrl u(s, QUrl::StrictMode);
    return u.isValid() && u.scheme() == QLatin1String("https") && !u.host().isEmpty() && u.userInfo().isEmpty() ? u : QUrl();
}

QString seal(const QString& link)
{
    if (link.isEmpty())
        return {};
    QByteArray in = link.toUtf8();
    DATA_BLOB a{static_cast<DWORD>(in.size()), reinterpret_cast<BYTE*>(in.data())}, b{};
    if (!CryptProtectData(&a, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &b))
        return {};
    const QString out = QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(b.pbData), static_cast<qsizetype>(b.cbData)).toBase64());
    LocalFree(b.pbData);
    return out;
}

QString open(const QString& sealed)
{
    QByteArray in = QByteArray::fromBase64(sealed.toLatin1());
    if (in.isEmpty())
        return {};
    DATA_BLOB a{static_cast<DWORD>(in.size()), reinterpret_cast<BYTE*>(in.data())}, b{};
    if (!CryptUnprotectData(&a, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &b))
        return {};
    const QString out = QString::fromUtf8(reinterpret_cast<const char*>(b.pbData), static_cast<qsizetype>(b.cbData));
    LocalFree(b.pbData);
    return out;
}

QUrl joinLink(const QString& text)
{
    static const QRegularExpression re(QStringLiteral("https://[^\\s<>\"'\\\\]+"), QRegularExpression::CaseInsensitiveOption);
    for (auto it = re.globalMatch(text); it.hasNext();)
    {
        QString s = it.next().captured();
        while (!s.isEmpty() && QStringLiteral(".,;:!?)]}>").contains(s.back()))
            s.chop(1);
        const QUrl u(s.replace(QLatin1String("&amp;"), QLatin1String("&")), QUrl::StrictMode);
        if (u.isValid() && u.userInfo().isEmpty() && callHost(u))
            return u;
    }
    return {};
}

QList<Meeting> parse(const QByteArray& ics, const QDateTime& from, const QDateTime& to, bool* isCalendar)
{
    // Длинные строки перенесены: продолжение начинается с пробела. Склеиваем байты — перенос может разрезать букву
    QByteArray flat = ics;
    flat.replace("\r\n", "\n").replace("\n ", "").replace("\n\t", "");
    const QStringList lines = QString::fromUtf8(flat).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const bool cal = std::any_of(lines.cbegin(), lines.cbegin() + qMin<qsizetype>(5, lines.size()), [](const QString& l) { return l.contains(QLatin1String("BEGIN:VCALENDAR"), Qt::CaseInsensitive); });
    if (isCalendar)
        *isCalendar = cal;
    if (!cal)
        return {};

    Zones zones;
    QList<Props> raw;
    QStringList stack;
    QString tzid;
    for (const QString& l : lines)
    {
        QString name;
        Prop p;
        if (!splitLine(l, name, p))
            continue;
        if (name == QLatin1String("BEGIN"))
        {
            stack.append(p.value.trimmed().toUpper());
            if (stack.last() == QLatin1String("VEVENT"))
                raw.append(Props());
        }
        else if (name == QLatin1String("END"))
        {
            if (!stack.isEmpty())
                stack.removeLast();
        }
        else if (stack.isEmpty())
            continue;
        else if (stack.last() == QLatin1String("VEVENT")) // напоминания (VALARM) внутри встречи пропускаем
            raw.last().insert(name, p);
        else if (stack.last() == QLatin1String("VTIMEZONE") && name == QLatin1String("TZID"))
            tzid = p.value.trimmed();
        else if (stack.last() == QLatin1String("STANDARD") && name == QLatin1String("TZOFFSETTO"))
            zones.setOffset(tzid, p.value.trimmed());
    }

    QList<Event> events;
    for (const Props& p : std::as_const(raw))
    {
        const auto text = [&p](const char* n) { return unescape(p.value(QLatin1String(n)).value).trimmed(); };
        Event e;
        e.start = readTime(p.value(QStringLiteral("DTSTART")), zones, &e.allDay);
        if (!e.start.isValid())
            continue;
        e.end = p.contains(QStringLiteral("DTEND")) ? readTime(p.value(QStringLiteral("DTEND")), zones) : e.start.addSecs(readDuration(p.value(QStringLiteral("DURATION")).value));
        if (!e.end.isValid() || e.end < e.start)
            e.end = e.start;
        e.uid = text("UID");
        e.title = text("SUMMARY").simplified();
        e.cancelled = text("STATUS").compare(QLatin1String("CANCELLED"), Qt::CaseInsensitive) == 0;
        // Сначала поля, где ссылка на созвон лежит отдельно, потом место и описание
        e.text = QStringList{text("X-GOOGLE-CONFERENCE"), text("X-MICROSOFT-SKYPETEAMSMEETINGURL"), text("LOCATION"), text("URL"), text("DESCRIPTION")}.join(QLatin1Char('\n'));
        e.rule = readRule(p.value(QStringLiteral("RRULE")).value, zones);
        for (const Prop& x : p.values(QStringLiteral("EXDATE")))
            for (const QString& one : x.value.split(QLatin1Char(','), Qt::SkipEmptyParts))
            {
                bool day = false;
                const QDateTime t = readTime(one, x.params.value(QStringLiteral("TZID")), zones, &day);
                if (day)
                    e.skipDays.insert(t.date());
                else if (t.isValid())
                    e.skip.insert(t.toSecsSinceEpoch());
            }
        for (const Prop& x : p.values(QStringLiteral("RDATE")))
            for (const QString& one : x.value.split(QLatin1Char(','), Qt::SkipEmptyParts))
                if (const QDateTime t = readTime(one.section(QLatin1Char('/'), 0, 0), x.params.value(QStringLiteral("TZID")), zones); t.isValid())
                    e.extra.append(t);
        if (p.contains(QStringLiteral("RECURRENCE-ID")))
            if (const QDateTime t = readTime(p.value(QStringLiteral("RECURRENCE-ID")), zones); t.isValid())
                e.instead = t.toSecsSinceEpoch();
        events.append(e);
    }
    // Перенесли или отменили один повтор: на старом месте его больше нет
    QHash<QString, QSet<qint64>> moved;
    for (const Event& e : std::as_const(events))
        if (e.instead != 0)
            moved[e.uid].insert(e.instead);

    QList<Meeting> out;
    for (Event& e : events)
    {
        if (e.allDay || e.cancelled)
            continue;
        if (e.instead == 0)
            e.skip.unite(moved.value(e.uid));
        else
            e.rule = Rule();
        const qint64 len = e.start.secsTo(e.end);
        const QList<QDateTime> starts = startsOf(e, from, to);
        const QUrl join = starts.isEmpty() ? QUrl() : joinLink(e.text); // один раз на встречу, а не на каждый повтор
        for (const QDateTime& s : starts)
        {
            Meeting m;
            m.id = e.uid + QLatin1Char('@') + QString::number(s.toSecsSinceEpoch());
            m.title = e.title.isEmpty() ? TXT("Без названия") : e.title;
            m.start = s.toLocalTime();
            m.end = m.start.addSecs(len);
            m.join = join;
            out.append(m);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Meeting& a, const Meeting& b) { return a.start < b.start; });
    return out;
}

Result fetch(const QString& link, const QDateTime& from, const QDateTime& to)
{
    Result r;
    const QUrl url = normalize(link);
    if (url.isEmpty())
    {
        r.error = Error::BadLink;
        return r;
    }
    QByteArray body;
    r.error = download(url, body);
    if (r.error != Error::None)
        return r;
    bool cal = false;
    r.meetings = parse(body, from, to, &cal);
    if (!cal)
        r.error = Error::NotCalendar; // например, страница календаря вместо файла
    return r;
}

const Meeting* next(const QList<Meeting>& list, const QDateTime& now, const QStringList& dismissed)
{
    const Meeting* late = nullptr;
    for (const Meeting& m : list)
    {
        const qint64 ms = now.msecsTo(m.start);
        if (ms > LeadMs || ms <= -AfterMs || (m.end > m.start && m.end <= now) || dismissed.contains(m.id))
            continue;
        if (ms > 0)
            return &m;    // будущая важнее уже начавшейся
        late = &m;
    }
    return late;
}

std::pair<QDateTime, QDateTime> range(const QDateTime& now)
{
    const QDate d = now.date();
    // Неделя запаса: сетка месяца начинается с дней предыдущего
    return {QDateTime(QDate(d.year(), d.month(), 1).addMonths(-1).addDays(-7), QTime(0, 0)), now.addDays(370)};
}

void trim(QList<Meeting>& list, const QDateTime& now, int max)
{
    if (list.size() <= max)
        return;
    const auto from = std::find_if(list.cbegin(), list.cend(), [&now](const Meeting& m) { return m.start.date() >= now.date(); });
    const qsizetype past = from - list.cbegin(), ahead = list.size() - past;
    const qsizetype keepAhead = qMin<qsizetype>(ahead, max - qMin<qsizetype>(past, max / 4)), keepPast = qMin<qsizetype>(past, max - keepAhead);
    list = list.mid(past - keepPast, keepPast + keepAhead);
}

QList<Meeting> onDay(const QList<Meeting>& list, const QDate& day)
{
    QList<Meeting> out;
    for (const Meeting& m : list)
        if (m.start.date() == day)
            out.append(m);
    return out;
}

QString whenText(const Meeting& m, const QDateTime& now)
{
    const qint64 ms = now.msecsTo(m.start);
    const QString at = QStringLiteral(" · ") + m.start.toString(QStringLiteral("HH:mm"));
    if (ms > 0)
        return TXT("через %1 мин").arg((ms + 59999) / 60000) + at;
    const qint64 past = -ms / 60000;
    return (past < 1 ? TXT("сейчас") : TXT("идёт %1 мин").arg(past)) + at;
}

QString errorText(Error e)
{
    switch (e)
    {
    case Error::BadLink: return TXT("Это не ссылка на календарь: она начинается с https:// или webcal://");
    case Error::Net: return TXT("Нет связи с календарём. Попробую ещё раз позже.");
    case Error::Denied: return TXT("Календарь не открылся: ссылка устарела или доступ закрыт");
    case Error::NotCalendar: return TXT("По ссылке не календарь. Нужен адрес в формате iCal (обычно оканчивается на .ics)");
    default: return {};
    }
}

QStringList selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("календарь: ") + QString::fromUtf8(what);
    };
    const auto cal = [](const QByteArray& events) { return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\n" + events + "END:VCALENDAR\r\n"; };
    const auto ev = [](const QByteArray& body) { return "BEGIN:VEVENT\r\nUID:1\r\nSUMMARY:x\r\n" + body + "END:VEVENT\r\n"; };
    const auto utc = [](int y, int mo, int d, int h = 0, int mi = 0) { return QDateTime(QDate(y, mo, d), QTime(h, mi), QTimeZone::utc()); };
    const auto starts = [&](const QByteArray& body, const QDateTime& a, const QDateTime& b) {
        QStringList out;
        for (const Meeting& m : parse(cal(body), a, b))
            out << m.start.toUTC().toString(QStringLiteral("MM-dd HH:mm"));
        return out.join(QLatin1Char(' '));
    };
    const QDateTime dec1 = utc(2026, 12, 1), dec31 = utc(2026, 12, 31, 23);

    const QList<Meeting> one = parse(cal("BEGIN:VEVENT\r\nUID:a\r\nSUMMARY:Созвон\\, ролик\r\nDTSTART:20261223T123000Z\r\nDTEND:20261223T130000Z\r\n"
                                         "DESCRIPTION:Ссылка: https://evil.example/zoom.us/j/1 \\nhttps://us02web.zoom.us/\r\n j/123?pwd=ab.\r\nBEGIN:VALARM\r\nSUMMARY:не то\r\nEND:VALARM\r\nEND:VEVENT\r\n"), dec1, dec31);
    check(one.size() == 1 && one[0].title == QStringLiteral("Созвон, ролик") && one[0].start == utc(2026, 12, 23, 12, 30) && one[0].end == utc(2026, 12, 23, 13), "простая встреча");
    check(one.size() == 1 && one[0].join == QUrl(QStringLiteral("https://us02web.zoom.us/j/123?pwd=ab")), "ссылка на созвон");
    check(joinLink(QStringLiteral("http://zoom.us/j/1 https://zoom.us.evil.com/j/1 https://notzoom.us/j/1 https://a@zoom.us/j/1 https://zoom.us/pricing")).isEmpty(), "чужая ссылка принята за созвон");
    check(!joinLink(QStringLiteral("<a href=\"https://meet.google.com/abc-defg-hij\">")).isEmpty() && !joinLink(QStringLiteral("https://teams.microsoft.com/l/meetup-join/19%3a")).isEmpty(), "Meet и Teams");
    check(starts(ev("DTSTART;TZID=Europe/Moscow:20261223T153000\r\n"), dec1, dec31) == QLatin1String("12-23 12:30")
              && starts(ev("DTSTART;TZID=Russian Standard Time:20261223T153000\r\n"), dec1, dec31) == QLatin1String("12-23 12:30"), "часовой пояс по имени IANA и Windows");
    check(starts("BEGIN:VTIMEZONE\r\nTZID:Мой\r\nBEGIN:STANDARD\r\nTZOFFSETTO:+0500\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\n" + ev("DTSTART;TZID=Мой:20261223T150000\r\n"), dec1, dec31) == QLatin1String("12-23 10:00"), "свой часовой пояс");
    check(starts(ev("DTSTART;VALUE=DATE:20261223\r\n") + ev("DTSTART:20261223T100000Z\r\nSTATUS:CANCELLED\r\n"), dec1, dec31).isEmpty(), "встреча на весь день и отменённая");
    check(starts(ev("DTSTART:20261201T100000Z\r\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=TU,TH\r\nEXDATE:20261203T100000Z\r\n"), dec1, dec31) == QLatin1String("12-01 10:00 12-15 10:00 12-17 10:00 12-29 10:00 12-31 10:00"), "раз в две недели с исключением");
    check(starts(ev("DTSTART:20261129T100000Z\r\nRRULE:FREQ=DAILY;COUNT=4\r\n"), dec1, dec31) == QLatin1String("12-01 10:00 12-02 10:00"), "число повторов считается от первого");
    check(starts(ev("DTSTART:20261201T100000Z\r\nRRULE:FREQ=DAILY;UNTIL=20261203T100000Z\r\n"), dec1, dec31) == QLatin1String("12-01 10:00 12-02 10:00 12-03 10:00"), "повтор до даты");
    check(starts(ev("DTSTART:20260113T100000Z\r\nRRULE:FREQ=MONTHLY;BYDAY=2TU\r\n"), dec1, dec31) == QLatin1String("12-08 10:00")
              && starts(ev("DTSTART:20260130T100000Z\r\nRRULE:FREQ=MONTHLY;BYDAY=MO,TU,WE,TH,FR;BYSETPOS=-1\r\n"), dec1, dec31) == QLatin1String("12-31 10:00")
              && starts(ev("DTSTART:20260115T100000Z\r\nRRULE:FREQ=MONTHLY\r\n"), dec1, dec31) == QLatin1String("12-15 10:00")
              && starts(ev("DTSTART:20201224T100000Z\r\nRRULE:FREQ=YEARLY\r\n"), dec1, dec31) == QLatin1String("12-24 10:00"), "раз в месяц и раз в год");
    check(starts(ev("DTSTART:20261221T100000Z\r\nRRULE:FREQ=DAILY;COUNT=3\r\n") + ev("DTSTART:20261222T150000Z\r\nRECURRENCE-ID:20261222T100000Z\r\n"), dec1, dec31)
              == QLatin1String("12-21 10:00 12-22 15:00 12-23 10:00"), "перенесённый повтор");
    check(starts(ev("DTSTART;TZID=America/New_York:20261201T230000\r\nRRULE:FREQ=WEEKLY\r\n"), utc(2026, 12, 9), utc(2026, 12, 9, 12)) == QLatin1String("12-09 04:00"), "повтор считается в своём поясе");
    bool isCal = true;
    check(parse("<html>", dec1, dec31, &isCal).isEmpty() && !isCal, "страница вместо календаря");
    check(normalize(QStringLiteral(" webcal://a.b/c.ics ")) == QUrl(QStringLiteral("https://a.b/c.ics")) && normalize(QStringLiteral("http://a.b/c")).isEmpty() && normalize(QStringLiteral("abc")).isEmpty(), "вид ссылки");
    const QString secret = QStringLiteral("https://a.b/секрет");
    check(open(seal(secret)) == secret && !seal(secret).contains(QLatin1String("a.b")) && open(QStringLiteral("мусор")).isEmpty(), "шифрование ссылки");

    const QDateTime now(QDate(2026, 12, 23), QTime(15, 22));
    const auto mt = [&now](const char* id, int min, int len = 30) { return Meeting{QLatin1String(id), {}, now.addSecs(min * 60), now.addSecs((min + len) * 60), {}}; };
    const auto shown = [&now](const QList<Meeting>& l, const QStringList& gone = {}) { const Meeting* m = next(l, now, gone); return m ? m->id : QString(); };
    check(shown({mt("a", 8)}) == QLatin1String("a") && shown({mt("a", 11)}).isEmpty() && shown({mt("a", -9)}) == QLatin1String("a") && shown({mt("a", -10)}).isEmpty() && shown({mt("a", -6, 5)}).isEmpty(), "когда островок виден");
    check(shown({mt("a", -3), mt("b", 5)}) == QLatin1String("b") && shown({mt("a", -3), mt("b", 5)}, {QStringLiteral("b")}) == QLatin1String("a"), "две встречи рядом");

    const auto ids = [](const QList<Meeting>& l) {
        QString s;
        for (const Meeting& m : l)
            s += m.id;
        return s;
    };
    const QList<Meeting> days{mt("a", -1500), mt("b", -60), mt("c", 30), mt("d", 1500), mt("e", 3000)};
    check(ids(onDay(days, now.date())) == QLatin1String("bc") && ids(onDay(days, now.date().addDays(1))) == QLatin1String("d") && onDay(days, now.date().addDays(5)).isEmpty(), "встречи дня");
    QList<Meeting> cut = days;
    trim(cut, now, 3);
    check(ids(cut) == QLatin1String("bcd"), "лишними считаются самые дальние встречи");
    cut = days;
    trim(cut, now.addDays(30), 3);
    check(ids(cut) == QLatin1String("cde"), "без будущих остаются последние прошедшие");
    check(range(now).first.date() == QDate(2026, 10, 25) && range(now).second.date() > now.date().addDays(360), "за какое время берём встречи");
    return bad;
}
}
