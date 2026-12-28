#include "PlanStore.h"
#include "Config.h"
#include "Lang.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <functional>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace Plans
{
    namespace
    {
        QString s_test;
        // Убранные дела целиком, с незнакомыми ключами: в Removed они не помещаются
        QHash<QString, QJsonObject> s_removed;

        const QString Id = QStringLiteral("id"), Text = QStringLiteral("text"), Day = QStringLiteral("day"), Time = QStringLiteral("time"),
                      Rep = QStringLiteral("repeat"), Done = QStringLiteral("done"), DoneDays = QStringLiteral("doneDays"),
                      Seen = QStringLiteral("seen"), Snooze = QStringLiteral("snooze"), SnoozeFor = QStringLiteral("snoozeFor"),
                      Times = QStringLiteral("times"), Every = QStringLiteral("every"), Rung = QStringLiteral("rung"), RungFor = QStringLiteral("rungFor"),
                      Desk = QStringLiteral("desk"), DeskDay = QStringLiteral("deskDay"), Tgt = QStringLiteral("target"),
                      TgtApp = QStringLiteral("app"), TgtName = QStringLiteral("name"), TgtWhat = QStringLiteral("what"),
                      Warned = QStringLiteral("warned"), SkipOpen = QStringLiteral("skipOpen");
        const QString LastTimes = QStringLiteral("lastTimes"), LastEvery = QStringLiteral("lastEvery"); // в корне файла
        const char* const RepeatKeys[] = {"", "daily", "workdays", "weekly", "monthly", "yearly"};

        // ---------- даты ----------

        struct Parts
        {
            qint64 jd = 0;
            int dow = 0, dom = 0, month = 0, last = 0;
        };
        Parts parts(const QDate& d)
        {
            int y = 0, m = 0, day = 0;
            d.getDate(&y, &m, &day);
            return {d.toJulianDay(), d.dayOfWeek(), day, m, d.daysInMonth()};
        }
        bool match(const Parts& first, Repeat r, const Parts& d)
        {
            if (d.jd < first.jd)
                return false;
            switch (r)
            {
            case Repeat::None: return d.jd == first.jd;
            case Repeat::Daily: return true;
            case Repeat::Workdays: return d.dow <= 5;
            case Repeat::Weekly: return (d.jd - first.jd) % 7 == 0;
            case Repeat::Monthly: return d.dom == qMin(first.dom, d.last);
            case Repeat::Yearly: return d.month == first.month && d.dom == qMin(first.dom, d.last);
            }
            return false;
        }

        qint64 moment(const QDate& d, const QTime& t)
        {
            QDateTime at(d, t);
            if (!at.isValid()) // такого времени нет: перевели часы вперёд
                at = QDateTime(d, t.addSecs(3600));
            return at.isValid() ? at.toMSecsSinceEpoch() : d.startOfDay().toMSecsSinceEpoch();
        }

        bool doneOn(const Item& it, const QDate& day)
        {
            return it.repeat == Repeat::None ? it.done : it.doneDays.contains(day);
        }

        // ---------- повторы сигнала ----------

        // Из файла может прийти что угодно: приводим к тому, что умеет окошко дня
        int cleanTimes(double v) { return v < 0 ? 1 : v < 1 ? UntilAnswer : v < 3 ? 1 : v < 5 ? 3 : 5; }
        int cleanEvery(double v) { return static_cast<int>(qBound(1.0, v, 1440.0)); }

        // Выбор «сколько раз / каждые» запоминаем только там, где он был виден: дело со временем и без того, что открыть
        void remember(QJsonObject& root, const Parsed& p)
        {
            if (!p.time.isValid() || !p.target.empty())
                return;
            root.insert(LastTimes, cleanTimes(p.times));
            root.insert(LastEvery, cleanEvery(p.every));
        }

        // Сколько сигналов у одного раза; UntilAnswer — без конца. Открываем что-то — только один
        int limitOf(const Item& it) { return it.target.empty() ? it.times : 1; }

        // ---------- разбор строки ----------

        struct Token
        {
            qsizetype start = 0;
            QString word; // строчными, ё=е, без запятой в конце
        };
        QList<Token> split(const QString& line)
        {
            QList<Token> out;
            for (qsizetype i = 0; i < line.size();)
            {
                if (line[i].isSpace())
                {
                    ++i;
                    continue;
                }
                qsizetype j = i;
                while (j < line.size() && !line[j].isSpace())
                    ++j;
                QString w = line.mid(i, j - i).toLower();
                w.replace(QChar(0x0451), QChar(0x0435));
                while (w.size() > 1 && w.endsWith(QLatin1Char(',')))
                    w.chop(1);
                out.append({i, w});
                i = j;
            }
            return out;
        }

        // 1..7 или 0
        int weekday(const QString& w, const QStringList& names) { return static_cast<int>(names.indexOf(w)) + 1; }
        const QStringList& ruAccusative()
        {
            static const QStringList l{QStringLiteral("понедельник"), QStringLiteral("вторник"), QStringLiteral("среду"), QStringLiteral("четверг"),
                                       QStringLiteral("пятницу"), QStringLiteral("субботу"), QStringLiteral("воскресенье")};
            return l;
        }
        const QStringList& ruDative()
        {
            static const QStringList l{QStringLiteral("понедельникам"), QStringLiteral("вторникам"), QStringLiteral("средам"), QStringLiteral("четвергам"),
                                       QStringLiteral("пятницам"), QStringLiteral("субботам"), QStringLiteral("воскресеньям")};
            return l;
        }
        const QStringList& enDays()
        {
            static const QStringList l{QStringLiteral("monday"), QStringLiteral("tuesday"), QStringLiteral("wednesday"), QStringLiteral("thursday"),
                                       QStringLiteral("friday"), QStringLiteral("saturday"), QStringLiteral("sunday")};
            return l;
        }

        QDate nextWeekday(const QDate& from, int dow) { return from.addDays((dow - from.dayOfWeek() + 7) % 7); }

        // Время с позиции i; сколько слов заняло (0 — это не время). needColon — только «ч:мм»
        int timeAt(const QList<Token>& t, int i, bool needColon, QTime& out)
        {
            int k = i;
            const bool prefix = k < t.size() && (t[k].word == QStringLiteral("в") || t[k].word == QLatin1String("at"));
            if (prefix)
                ++k;
            if (k >= t.size())
                return 0;
            static const QRegularExpression re(QStringLiteral("^([0-9]{1,2})(?::([0-9]{2}))?(am|pm)?$"));
            const QRegularExpressionMatch m = re.match(t[k].word);
            if (!m.hasMatch())
                return 0;
            ++k;
            int h = m.captured(1).toInt();
            const int min = m.captured(2).toInt();
            const bool colon = !m.captured(2).isEmpty();
            QString half = m.captured(3);
            if (half.isEmpty() && k < t.size())
            {
                const QString& w = t[k].word;
                if (w == QLatin1String("am") || w == QStringLiteral("утра"))
                    half = QStringLiteral("am");
                else if (w == QLatin1String("pm") || w == QStringLiteral("вечера"))
                    half = QStringLiteral("pm");
                if (!half.isEmpty())
                    ++k;
            }
            if (!colon && (needColon || (!prefix && half.isEmpty())))
                return 0;
            if (!half.isEmpty())
            {
                if (h < 1 || h > 12)
                    return 0;
                h = h % 12 + (half == QLatin1String("pm") ? 12 : 0);
            }
            if (!QTime::isValid(h, min, 0))
                return 0;
            out = QTime(h, min);
            return k - i;
        }

        // Слово дня или повтора с позиции i; сколько слов заняло
        int dayAt(const QList<Token>& t, int i, const QDate& selected, const QDate& today, QDate& day, Repeat& repeat)
        {
            const auto word = [&](int n) { return i + n < t.size() ? t[i + n].word : QString(); };
            const auto is = [](const QString& w, const char* s) { return w == QString::fromUtf8(s); };
            const QString a = word(0), b = word(1), c = word(2);
            const auto rep = [&](Repeat r, int n) {
                repeat = r;
                day = selected;
                if (r == Repeat::Workdays)
                    while (day.dayOfWeek() > 5)
                        day = day.addDays(1);
                return n;
            };
            const auto weekly = [&](int dow) {
                repeat = Repeat::Weekly;
                day = nextWeekday(selected, dow);
                return 2;
            };
            const auto on = [&](const QDate& d, int n) {
                day = d;
                return n;
            };

            if (is(a, "сегодня") || is(a, "today"))
                return on(today, 1);
            if (is(a, "завтра") || is(a, "tomorrow"))
                return on(today.addDays(1), 1);
            if (is(a, "послезавтра"))
                return on(today.addDays(2), 1);
            if (is(a, "в") || is(a, "во"))
                if (const int d = weekday(b, ruAccusative()))
                    return on(nextWeekday(today, d), 2);
            if (is(a, "on"))
                if (const int d = weekday(b, enDays()))
                    return on(nextWeekday(today, d), 2);

            if (is(a, "ежедневно") || is(a, "daily"))
                return rep(Repeat::Daily, 1);
            if (is(a, "weekdays"))
                return rep(Repeat::Workdays, 1);
            if (is(a, "еженедельно"))
                return rep(Repeat::Weekly, 1);
            if (is(a, "ежемесячно"))
                return rep(Repeat::Monthly, 1);
            if (is(a, "ежегодно"))
                return rep(Repeat::Yearly, 1);
            if (is(a, "по"))
            {
                if (is(b, "будням"))
                    return rep(Repeat::Workdays, 2);
                if (const int d = weekday(b, ruDative()))
                    return weekly(d);
            }
            if (is(a, "every"))
            {
                if (is(b, "day"))
                    return rep(Repeat::Daily, 2);
                if (is(b, "weekday"))
                    return rep(Repeat::Workdays, 2);
                if (is(b, "week"))
                    return rep(Repeat::Weekly, 2);
                if (is(b, "month"))
                    return rep(Repeat::Monthly, 2);
                if (is(b, "year"))
                    return rep(Repeat::Yearly, 2);
                if (const int d = weekday(b, enDays()))
                    return weekly(d);
            }
            if (is(a, "каждый") || is(a, "каждую") || is(a, "каждое"))
            {
                if (is(b, "день"))
                    return rep(Repeat::Daily, 2);
                if (is(b, "будний") && is(c, "день"))
                    return rep(Repeat::Workdays, 3);
                if (is(b, "неделю"))
                    return rep(Repeat::Weekly, 2);
                if (is(b, "месяц"))
                    return rep(Repeat::Monthly, 2);
                if (is(b, "год"))
                    return rep(Repeat::Yearly, 2);
                if (const int d = weekday(b, ruAccusative()))
                    return weekly(d);
            }
            return 0;
        }

        bool same(const Parsed& p, const Item& it)
        {
            return p.text == it.text && p.day == it.day && p.time == it.time && p.repeat == it.repeat;
        }
        // То, чего нет в строке: его заполняет окошко дня
        bool sameExtras(const Parsed& p, const Item& it)
        {
            return cleanTimes(p.times) == it.times && cleanEvery(p.every) == it.every && p.desk == it.desk && p.target == it.target;
        }
        void setExtras(Item& it, const Parsed& p)
        {
            it.times = cleanTimes(p.times);
            it.every = cleanEvery(p.every);
            it.desk = p.desk;
            it.target = p.target;
        }

        // ---------- файл ----------

        struct Doc
        {
            QJsonObject root;        // незнакомые ключи сохраняются как есть
            QList<QJsonObject> items;
            bool ok = true;
        };

        // С разрешением на замену файла: иначе чтение в одном процессе срывало бы запись в другом
        bool readBytes(const QString& file, QByteArray& data)
        {
            data.clear();
            const std::wstring w = QDir::toNativeSeparators(file).toStdWString();
            for (int attempt = 0; attempt < 10; ++attempt)
            {
                const HANDLE h = CreateFileW(w.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    const DWORD err = GetLastError();
                    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
                        return true; // файла ещё нет
                    Sleep(20);
                    continue;
                }
                char buf[65536];
                DWORD got = 0;
                BOOL ok = TRUE;
                while ((ok = ReadFile(h, buf, sizeof buf, &got, nullptr)) && got > 0)
                    data.append(buf, static_cast<qsizetype>(got));
                CloseHandle(h);
                return ok != FALSE;
            }
            return false;
        }

        Doc read()
        {
            Doc d;
            const QString file = path();
            QByteArray raw;
            if (!readBytes(file, raw))
            {
                d.ok = false;
                return d;
            }
            if (raw.startsWith("\xEF\xBB\xBF")) // правили в Блокноте
                raw.remove(0, 3);
            if (raw.trimmed().isEmpty())
                return d;
            QJsonParseError err;
            const QJsonDocument json = QJsonDocument::fromJson(raw, &err);
            d.ok = err.error == QJsonParseError::NoError && json.isObject();
            if (d.ok)
            {
                d.root = json.object();
                const QJsonValue items = d.root.value(QLatin1String("items"));
                d.ok = items.isUndefined() || items.isArray();
                QSet<QString> ids;
                for (const QJsonValue& v : items.toArray())
                {
                    if (!v.isObject())
                    {
                        d.ok = false;
                        break;
                    }
                    QJsonObject o = v.toObject();
                    QString id = o.value(Id).toString();
                    if (id.isEmpty()) // вписали руками: одинаковый у всех процессов
                        id = QLatin1Char('h') + QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(o).toJson(), QCryptographicHash::Sha1).toHex().left(10));
                    while (ids.contains(id))
                        id += QLatin1Char('+');
                    ids.insert(id);
                    o.insert(Id, id);
                    d.items.append(o);
                }
            }
            if (!d.ok && !QFileInfo::exists(file + QStringLiteral(".broken")))
                QFile::copy(file, file + QStringLiteral(".broken"));
            return d;
        }

        // false — без даты или с незнакомым повтором: такое не показываем, но в файле оставляем
        bool fromJson(const QJsonObject& o, Item& it)
        {
            it.id = o.value(Id).toString();
            it.text = o.value(Text).toString();
            it.day = QDate::fromString(o.value(Day).toString(), Qt::ISODate);
            it.time = QTime::fromString(o.value(Time).toString(), QStringLiteral("HH:mm"));
            const QString r = o.value(Rep).toString();
            int k = 0;
            while (k < 6 && r != QLatin1String(RepeatKeys[k]))
                ++k;
            if (k == 6 || !it.day.isValid())
                return false;
            it.repeat = static_cast<Repeat>(k);
            it.done = o.value(Done).toBool();
            const QJsonArray days = o.value(DoneDays).toArray();
            for (const QJsonValue& v : days)
                if (const QDate d = QDate::fromString(v.toString(), Qt::ISODate); d.isValid())
                    it.doneDays.append(d);
            it.seen = o.value(Seen).toInteger();
            it.snooze = o.value(Snooze).toInteger();
            it.snoozeFor = o.value(SnoozeFor).toInteger();
            it.times = cleanTimes(o.value(Times).toDouble(1));
            it.every = cleanEvery(o.value(Every).toDouble(5));
            it.rung = static_cast<int>(qBound(0.0, o.value(Rung).toDouble(), 1e9));
            it.rungFor = o.value(RungFor).toInteger();
            it.desk = o.value(Desk).toBool();
            it.deskDay = QDate::fromString(o.value(DeskDay).toString(), Qt::ISODate);
            const QJsonObject target = o.value(Tgt).toObject();
            it.target = {target.value(TgtApp).toString(), target.value(TgtName).toString(), target.value(TgtWhat).toString()};
            it.warned = o.value(Warned).toInteger();
            it.skipOpen = o.value(SkipOpen).toInteger();
            return true;
        }

        void put(QJsonObject& o, const Item& it)
        {
            o.insert(Id, it.id);
            o.insert(Text, it.text);
            o.insert(Day, it.day.toString(Qt::ISODate));
            o.insert(Time, it.time.isValid() ? it.time.toString(QStringLiteral("HH:mm")) : QString());
            o.insert(Rep, QLatin1String(RepeatKeys[static_cast<int>(it.repeat)]));
            o.insert(Done, it.done);
            QJsonArray days;
            for (const QDate& d : it.doneDays)
                days.append(d.toString(Qt::ISODate));
            o.insert(DoneDays, days);
            o.insert(Seen, it.seen);
            o.insert(Snooze, it.snooze);
            o.insert(SnoozeFor, it.snoozeFor);
            o.insert(Times, it.times);
            o.insert(Every, it.every);
            o.insert(Rung, it.rung);
            o.insert(RungFor, it.rungFor);
            o.insert(Desk, it.desk);
            o.insert(DeskDay, it.deskDay.toString(Qt::ISODate));
            o.insert(Warned, it.warned);
            o.insert(SkipOpen, it.skipOpen);
            if (it.target.empty())
                o.remove(Tgt);
            else
            {
                QJsonObject target = o.value(Tgt).toObject(); // незнакомые ключи внутри тоже остаются
                target.insert(TgtApp, it.target.app);
                target.insert(TgtName, it.target.name);
                target.insert(TgtWhat, it.target.what);
                o.insert(Tgt, target);
            }
        }

        Data data(const Doc& d)
        {
            Data out;
            out.ok = d.ok;
            if (!d.ok)
                return out;
            out.lastTimes = cleanTimes(d.root.value(LastTimes).toDouble(3));
            out.lastEvery = cleanEvery(d.root.value(LastEvery).toDouble(5));
            for (const QJsonObject& o : d.items)
                if (Item it; fromJson(o, it))
                    out.items.append(it);
            return out;
        }

        int find(const Doc& d, const QString& id)
        {
            for (int i = 0; i < d.items.size(); ++i)
                if (d.items[i].value(Id).toString() == id)
                    return i;
            return -1;
        }

        // op: true — документ изменён и его надо записать
        bool edit(Data* out, const std::function<bool(Doc&)>& op)
        {
            const QString file = path();
            QDir().mkpath(QFileInfo(file).absolutePath());
            QLockFile lock(file + QStringLiteral(".lock"));
            lock.setStaleLockTime(5000);
            if (!lock.tryLock(2000))
                return false;
            Doc d = read();
            if (!d.ok)
            {
                if (out)
                    *out = data(d);
                return false;
            }
            if (op(d))
            {
                QJsonArray items;
                for (const QJsonObject& o : std::as_const(d.items))
                    items.append(o);
                d.root.insert(QLatin1String("items"), items);
                keepBackup(file);
                const QByteArray bytes = QJsonDocument(d.root).toJson(QJsonDocument::Indented);
                bool written = false;
                for (int attempt = 0; !written && attempt < 5; ++attempt)
                {
                    if (attempt)
                        Sleep(30); // антивирус или синхронизация держат файл долю секунды
                    QSaveFile f(file);
                    written = f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
                }
                if (!written)
                    return false;
            }
            if (out)
                *out = data(d);
            return true;
        }

        // Правка одного дела по id; нет такого — файл не трогаем
        bool editItem(const QString& id, Data* out, const std::function<bool(Item&)>& op, bool* found = nullptr,
                      const std::function<void(QJsonObject&)>& root = {}) // root — правка корня вместе с изменённым делом
        {
            return edit(out, [&](Doc& d) {
                const int i = find(d, id);
                Item it;
                if (i < 0 || !fromJson(d.items[i], it))
                    return false;
                if (found)
                    *found = true;
                if (!op(it))
                    return false;
                put(d.items[i], it);
                if (root)
                    root(d.root);
                return true;
            });
        }

        // Последний наступивший к этому моменту раз; недействительная дата — не было
        QDate lastPassed(const Item& it, qint64 now, const QDate& today)
        {
            if (it.repeat == Repeat::None)
                return moment(it.day, it.time) <= now ? it.day : QDate();
            const Parts first = parts(it.day);
            QDate d = today;
            for (int i = 0; i < 400 && d >= it.day; ++i, d = d.addDays(-1))
                if (match(first, it.repeat, parts(d)) && moment(d, it.time) <= now)
                    return d;
            return {};
        }

        // Ближайший ещё не отданный раз впереди, 0 — нет
        qint64 nextRing(const Item& it, qint64 now, const QDate& today)
        {
            const Parts first = parts(it.day);
            QDate day = it.repeat == Repeat::None ? it.day : qMax(it.day, today);
            const int span = it.repeat == Repeat::None ? 1 : 800;
            for (int i = 0; i < span; ++i, day = day.addDays(1))
            {
                if (!match(first, it.repeat, parts(day)) || doneOn(it, day))
                    continue;
                const qint64 at = moment(day, it.time);
                if (at > now && at > it.seen)
                    return at;
            }
            return 0;
        }

        bool doneFor(const Item& it, qint64 at) { return doneOn(it, QDateTime::fromMSecsSinceEpoch(at).date()); }

        // Ближайший сигнал дела с target, о котором надо предупредить: signal — когда прозвонит, at — исходное время раза
        struct Ahead
        {
            qint64 signal = 0, at = 0;
        };
        Ahead ahead(const Item& it, qint64 now, const QDate& today)
        {
            Ahead a;
            if (!it.time.isValid() || it.target.empty())
                return a;
            if (it.snooze > now && it.snoozeFor != it.skipOpen && !doneFor(it, it.snoozeFor))
                a = {it.snooze, it.snoozeFor};
            if (const qint64 at = nextRing(it, now, today); at && at != it.skipOpen && (!a.signal || at < a.signal))
                a = {at, at};
            return a;
        }

        Due makeDue(const Item& it, qint64 at, bool missed)
        {
            Due d;
            d.id = it.id;
            d.text = it.text;
            d.at = QDateTime::fromMSecsSinceEpoch(at);
            d.missed = missed;
            d.plain = !it.time.isValid();
            if (!d.plain)
            {
                d.of = limitOf(it);
                d.n = (it.rungFor == at ? it.rung : 0) + 1;
                if (d.of != UntilAnswer)
                    d.n = qMin(d.n, d.of); // отложили последний — прозвонит ещё раз тем же номером
            }
            if (it.skipOpen != at)
                d.target = it.target;
            return d;
        }

        // ---------- дела без времени ----------

        QDate deskDate(const QDateTime& t) { return t.addSecs(-DeskHour * 3600).date(); }

        // Сегодня ещё не напоминали
        bool deskOpen(const Item& it, const QDate& today)
        {
            return it.desk && !it.time.isValid() && it.deskDay != today && occurs(it, today) && !doneOn(it, today);
        }
        // Записанное сегодня ждёт следующего возвращения за компьютер
        bool deskReady(const Item& it, const QDate& today, const QDateTime& satAt)
        {
            if (!deskOpen(it, today))
                return false;
            return deskDate(QDateTime::fromMSecsSinceEpoch(it.seen)) < today || (satAt.isValid() && satAt.toMSecsSinceEpoch() > it.seen);
        }
    }

    QString path()
    {
        return s_test.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/plans.json") : s_test;
    }
    void setTestPath(const QString& file) { s_test = file; }

    bool occurs(const Item& it, const QDate& day)
    {
        return it.day.isValid() && day.isValid() && match(parts(it.day), it.repeat, parts(day));
    }

    QList<Row> onDay(const Data& d, const QDate& day)
    {
        QList<Row> out;
        for (const Item& it : d.items)
            if (occurs(it, day))
                out.append({it.id, it.text, day, it.time, it.repeat, doneOn(it, day)});
        std::stable_sort(out.begin(), out.end(), [](const Row& a, const Row& b) {
            if (a.time.isValid() != b.time.isValid())
                return a.time.isValid();
            return a.time.isValid() && a.time < b.time;
        });
        return out;
    }

    QHash<QDate, Marks> marks(const Data& d, const QDate& from, const QDate& to)
    {
        QHash<QDate, Marks> out;
        if (!from.isValid() || !to.isValid() || to < from)
            return out;
        QList<std::pair<QDate, Parts>> days;
        for (QDate day = from; day <= to; day = day.addDays(1))
            days.append({day, parts(day)});
        for (const Item& it : d.items)
        {
            if (!it.day.isValid() || it.day > to || (it.repeat == Repeat::None && (it.done || it.day < from)))
                continue;
            const Parts first = parts(it.day);
            for (const auto& [day, p] : std::as_const(days))
                if (match(first, it.repeat, p) && !(it.repeat != Repeat::None && it.doneDays.contains(day)))
                {
                    Marks& m = out[day];
                    ++(it.time.isValid() ? m.timed : m.plain);
                }
        }
        return out;
    }

    Parsed parse(const QString& line, const QDate& selected, const QDateTime& now)
    {
        const QDate today = now.date(), base = selected.isValid() ? selected : today;
        const QList<Token> t = split(line);
        Parsed p;
        p.day = base;
        bool hasDay = false, literal = false;
        int i = 0;
        while (i < t.size())
        {
            if (t[i].word == QStringLiteral("—")) // дальше — текст как есть
            {
                literal = true;
                ++i;
                break;
            }
            QTime time;
            if (!p.time.isValid())
                if (const int n = timeAt(t, i, false, time))
                {
                    p.time = time;
                    i += n;
                    continue;
                }
            if (!hasDay)
                if (const int n = dayAt(t, i, base, today, p.day, p.repeat))
                {
                    hasDay = true;
                    i += n;
                    continue;
                }
            break;
        }
        if (i >= t.size())
            return p;
        qsizetype end = line.size();
        // Время в конце строки — только с двоеточием
        if (!literal && !p.time.isValid())
            for (int k = i + 1; k < t.size(); ++k)
            {
                QTime time;
                if (const int n = timeAt(t, k, true, time); n && k + n == t.size())
                {
                    p.time = time;
                    end = t[k].start;
                    break;
                }
            }
        p.text = line.mid(t[i].start, end - t[i].start).trimmed();
        if (end < line.size())
            while (p.text.endsWith(QLatin1Char(',')))
                p.text.chop(1);
        return p;
    }

    QString repeatText(Repeat r, const QDate& day)
    {
        switch (r)
        {
        case Repeat::None: return {};
        case Repeat::Daily: return TXT("каждый день");
        case Repeat::Workdays: return TXT("по будням");
        case Repeat::Monthly: return TXT("каждый месяц");
        case Repeat::Yearly: return TXT("каждый год");
        case Repeat::Weekly: break;
        }
        switch (day.dayOfWeek())
        {
        case 1: return TXT("каждый понедельник");
        case 2: return TXT("каждый вторник");
        case 3: return TXT("каждую среду");
        case 4: return TXT("каждый четверг");
        case 5: return TXT("каждую пятницу");
        case 6: return TXT("каждую субботу");
        case 7: return TXT("каждое воскресенье");
        }
        return TXT("каждую неделю");
    }

    QString hint(const Parsed& p, const QDateTime& now)
    {
        if (!p.ok() || !p.day.isValid())
            return {};
        const QString repeat = repeatText(p.repeat, p.day);
        if (!p.time.isValid() && p.desk)
            return TXT("Напомнит в этот день, когда сядете за компьютер");
        if (!p.time.isValid())
            return p.repeat == Repeat::None ? TXT("Заметка на день, без сигнала") : TXT("Заметка %1, без сигнала").arg(repeat);
        const QString time = p.time.toString(QStringLiteral("H:mm"));
        if (p.repeat != Repeat::None)
            return TXT("Напомнит %1 в %2").arg(repeat, time);
        if (moment(p.day, p.time) <= now.toMSecsSinceEpoch())
            return TXT("Это время уже прошло, сигнала не будет");
        QString day;
        if (p.day == now.date())
            day = TXT("сегодня");
        else if (p.day == now.date().addDays(1))
            day = TXT("завтра");
        else
            day = Lang::locale().toString(p.day, p.day.year() == now.date().year() ? TXT("dddd, d MMMM") : TXT("dddd, d MMMM yyyy"));
        return TXT("Напомнит: %1, %2").arg(day, time);
    }

    QString editLine(const Item& it)
    {
        // Разбор понимает русские и английские слова
        const bool ru = Lang::current() == QLatin1String("ru") || Lang::current() == QLatin1String("uk");
        QString head;
        const int dow = it.day.dayOfWeek();
        switch (it.repeat)
        {
        case Repeat::None: break;
        case Repeat::Daily: head = ru ? QStringLiteral("каждый день") : QStringLiteral("every day"); break;
        case Repeat::Workdays: head = ru ? QStringLiteral("по будням") : QStringLiteral("weekdays"); break;
        case Repeat::Monthly: head = ru ? QStringLiteral("каждый месяц") : QStringLiteral("every month"); break;
        case Repeat::Yearly: head = ru ? QStringLiteral("каждый год") : QStringLiteral("every year"); break;
        case Repeat::Weekly:
            if (dow < 1)
                break;
            if (!ru)
                head = QStringLiteral("every ") + enDays().at(dow - 1);
            else
                head = (dow == 7 ? QStringLiteral("каждое ") : dow == 3 || dow >= 5 ? QStringLiteral("каждую ") : QStringLiteral("каждый ")) + ruAccusative().at(dow - 1);
            break;
        }
        if (!head.isEmpty())
            head += QLatin1Char(' ');
        if (it.time.isValid())
            head += it.time.toString(QStringLiteral("H:mm")) + QLatin1Char(' ');
        const QString line = head + it.text;
        // Текст сам похож на служебные слова — отделяем его чертой
        if (same(parse(line, it.day, it.day.startOfDay()), it))
            return line;
        return head + QStringLiteral("— ") + it.text;
    }

    Data load() { return data(read()); }

    bool add(const Parsed& p, const QDateTime& now, Data* out)
    {
        if (!p.ok() || !p.day.isValid())
            return false;
        Item it;
        it.id = QUuid::createUuid().toString(QUuid::Id128).left(10);
        it.text = p.text;
        it.day = p.day;
        it.time = p.time;
        it.repeat = p.repeat;
        setExtras(it, p);
        it.seen = now.toMSecsSinceEpoch(); // всё, что уже прошло, не звонит
        return edit(out, [&](Doc& d) {
            QJsonObject o;
            put(o, it);
            d.items.append(o);
            remember(d.root, p);
            return true;
        });
    }

    bool change(const QString& id, const Parsed& p, const QDateTime& now, Data* out)
    {
        if (!p.ok() || !p.day.isValid())
            return false;
        bool found = false;
        const bool ok = editItem(id, out, [&](Item& it) {
            // Повтор правят в любой из его дней — первый раз остаётся прежним
            const QDate day = p.repeat != Repeat::None && p.repeat == it.repeat && occurs(it, p.day) ? it.day : p.day;
            const bool moved = day != it.day || p.time != it.time || p.repeat != it.repeat;
            if (!moved && p.text == it.text && sameExtras(p, it))
                return false;
            // Назначенный самим takeDue повтор сигнала (а не «Через 10 мин»): seen — когда прозвонило в прошлый раз
            const bool repeating = it.snooze && it.snoozeFor == it.rungFor && it.snooze == it.seen + it.every * 60000LL;
            if (moved)
            {
                const bool wasNone = it.repeat == Repeat::None;
                it.done = !wasNone && p.repeat == Repeat::None && it.doneDays.contains(day) && p.time == it.time;
                it.seen = now.toMSecsSinceEpoch();
                it.snooze = it.snoozeFor = 0;
                it.rung = 0;
                it.rungFor = it.warned = it.skipOpen = 0;
                it.deskDay = {};
            }
            it.text = p.text;
            it.day = day;
            it.time = p.time;
            it.repeat = p.repeat;
            setExtras(it, p);
            if (!moved && repeating)
            {
                // Уже прозвонило сколько теперь нужно — повторять нечего; иначе следующий по новому промежутку
                if (const int limit = limitOf(it); limit != UntilAnswer && it.rung >= limit)
                    it.snooze = it.snoozeFor = 0;
                else
                    it.snooze = it.seen + it.every * 60000LL;
            }
            return true;
        }, &found, [&p](QJsonObject& root) { remember(root, p); });
        return ok && found;
    }

    bool setDone(const QString& id, const QDate& day, bool done, Data* out)
    {
        return editItem(id, out, [&](Item& it) {
            if (!day.isValid() || doneOn(it, day) == done)
                return false;
            if (it.repeat == Repeat::None)
                it.done = done;
            else if (done)
                it.doneDays.append(day);
            else
                it.doneDays.removeAll(day);
            if (it.repeat == Repeat::None || (it.snooze && QDateTime::fromMSecsSinceEpoch(it.snoozeFor).date() == day))
                it.snooze = it.snoozeFor = 0;
            // Сняли отметку после времени сигнала — задним числом не звоним
            if (!done && it.time.isValid())
                if (const qint64 at = moment(day, it.time); at <= QDateTime::currentMSecsSinceEpoch())
                    it.seen = qMax(it.seen, at);
            return true;
        });
    }

    bool remove(const QString& id, QList<Removed>& removed, Data* out)
    {
        QList<Removed> took;
        const bool ok = edit(out, [&](Doc& d) {
            const int i = find(d, id);
            Item it;
            if (i < 0 || !fromJson(d.items[i], it))
                return false;
            s_removed.insert(id, d.items.takeAt(i));
            took.append({i, it});
            return true;
        });
        if (ok)
            removed = took;
        return ok;
    }

    bool restore(const QList<Removed>& removed, Data* out)
    {
        return edit(out, [&](Doc& d) {
            bool changed = false;
            for (const Removed& r : removed)
                if (find(d, r.item.id) < 0)
                {
                    QJsonObject o = s_removed.value(r.item.id);
                    put(o, r.item);
                    d.items.insert(qBound(0, r.row, static_cast<int>(d.items.size())), o);
                    changed = true;
                }
            return changed;
        });
    }

    QList<Due> dueNow(const Data& d, const QDateTime& now)
    {
        QList<Due> out;
        const qint64 ms = now.toMSecsSinceEpoch();
        for (const Item& it : d.items)
        {
            if (it.time.isValid())
                if (const QDate day = lastPassed(it, ms, now.date()); day.isValid() && !doneOn(it, day))
                    if (const qint64 at = moment(day, it.time); at > it.seen)
                    {
                        out.append(makeDue(it, at, ms - at > MissedMs));
                        continue;
                    }
            if (it.snooze > 0 && it.snooze <= ms && !doneFor(it, it.snoozeFor))
                out.append(makeDue(it, it.snoozeFor, ms - it.snooze > MissedMs));
        }
        return out;
    }

    QList<Due> takeDue(const QDateTime& now)
    {
        if (dueNow(load(), now).isEmpty()) // зовут часто: без дела не берём замок
            return {};
        QList<Due> due;
        const qint64 ms = now.toMSecsSinceEpoch();
        const bool ok = edit(nullptr, [&](Doc& d) {
            due = dueNow(data(d), now);
            for (const Due& x : std::as_const(due))
            {
                const int i = find(d, x.id);
                Item it;
                if (i < 0 || !fromJson(d.items[i], it))
                    continue;
                if (x.plain) // у дела без времени seen — когда записано, его не трогаем
                    it.snooze = it.snoozeFor = 0;
                else
                {
                    const qint64 at = x.at.toMSecsSinceEpoch();
                    if (it.rungFor != at) // новый раз: счёт заново, отложенный прежний вытесняется
                    {
                        it.rungFor = at;
                        it.rung = 0;
                    }
                    it.rung = qMin(it.rung + 1, 1000000000);
                    it.seen = qMax(it.seen, ms);
                    // Следующий повтор — от этого сигнала, а не от пропущенного времени: после сна не будет пачки
                    const bool more = x.of == UntilAnswer || it.rung < x.of;
                    it.snooze = more ? it.seen + it.every * 60000LL : 0;
                    it.snoozeFor = more ? at : 0;
                }
                put(d.items[i], it);
            }
            return !due.isEmpty();
        });
        return ok ? due : QList<Due>(); // не записалось — отдадим в следующий раз, а не каждую секунду
    }

    bool snooze(const Due& due, const QDateTime& until)
    {
        bool found = false;
        const bool ok = editItem(due.id, nullptr, [&](Item& it) {
            const qint64 at = due.at.toMSecsSinceEpoch();
            // Отложили вчерашнюю карточку, а у нового раза уже назначен сигнал — он и напомнит, его не затираем
            if (it.snooze && it.snoozeFor > at)
                return false;
            it.snooze = until.toMSecsSinceEpoch();
            it.snoozeFor = at;
            if (it.time.isValid())
                it.seen = qMax(it.seen, at);
            return true;
        }, &found);
        return ok && found;
    }

    bool quiet(const Due& due)
    {
        bool found = false;
        const bool ok = editItem(due.id, nullptr, [&](Item& it) {
            const qint64 at = due.at.toMSecsSinceEpoch();
            bool changed = false;
            if (it.snooze && it.snoozeFor == at)
            {
                it.snooze = it.snoozeFor = 0;
                changed = true;
            }
            if (it.time.isValid() && it.seen < at)
            {
                it.seen = at;
                changed = true;
            }
            return changed;
        }, &found);
        return ok && found;
    }

    bool deskWaiting(const Data& d, const QDateTime& now)
    {
        const QDate today = deskDate(now);
        return std::any_of(d.items.cbegin(), d.items.cend(), [&today](const Item& it) { return deskOpen(it, today); });
    }

    QList<Due> takeDesk(const QDateTime& now, const QDateTime& satAt)
    {
        const QDate today = deskDate(now);
        const auto ready = [&](const Item& it) { return deskReady(it, today, satAt); };
        const Data before = load();
        if (std::none_of(before.items.cbegin(), before.items.cend(), ready))
            return {};
        QList<Due> due;
        const bool ok = edit(nullptr, [&](Doc& d) {
            for (QJsonObject& o : d.items)
            {
                Item it;
                if (!fromJson(o, it) || !ready(it))
                    continue;
                it.deskDay = today;
                put(o, it);
                due.append(makeDue(it, today.startOfDay().toMSecsSinceEpoch(), false));
            }
            return !due.isEmpty();
        });
        return ok ? due : QList<Due>();
    }

    QList<Due> takeWarn(const QDateTime& now)
    {
        const qint64 ms = now.toMSecsSinceEpoch();
        const auto soon = [&](const Item& it) {
            const Ahead a = ahead(it, ms, now.date());
            return a.signal && a.signal - ms <= WarnMs && it.warned != a.signal ? a : Ahead();
        };
        const Data before = load();
        if (std::none_of(before.items.cbegin(), before.items.cend(), [&](const Item& it) { return soon(it).signal != 0; }))
            return {};
        QList<Due> due;
        const bool ok = edit(nullptr, [&](Doc& d) {
            for (QJsonObject& o : d.items)
            {
                Item it;
                if (!fromJson(o, it))
                    continue;
                const Ahead a = soon(it);
                if (!a.signal)
                    continue;
                it.warned = a.signal; // момент сигнала: перед отложенным временем предупредим снова
                put(o, it);
                Due x = makeDue(it, a.at, false);
                x.n = 1;
                due.append(x);
            }
            return !due.isEmpty();
        });
        return ok ? due : QList<Due>();
    }

    bool skipOpen(const Due& due)
    {
        bool found = false;
        const bool ok = editItem(due.id, nullptr, [&](Item& it) {
            const qint64 at = due.at.toMSecsSinceEpoch();
            if (it.skipOpen == at)
                return false;
            it.skipOpen = at;
            return true;
        }, &found);
        return ok && found;
    }

    bool openedEarly(const Due& due)
    {
        bool found = false;
        const bool ok = editItem(due.id, nullptr, [&](Item& it) {
            const qint64 at = due.at.toMSecsSinceEpoch();
            if (it.snoozeFor == at)
                it.snooze = it.snoozeFor = 0;
            it.seen = qMax(it.seen, at); // этот раз в срок уже не прозвонит
            return true;
        }, &found);
        return ok && found;
    }

    bool setTarget(const QString& id, const Target& t, Data* out)
    {
        bool found = false;
        const bool ok = editItem(id, out, [&](Item& it) {
            if (it.target == t)
                return false;
            it.target = t;
            return true;
        }, &found);
        return ok && found;
    }

    qint64 nextAt(const Data& d, const QDateTime& now)
    {
        const qint64 ms = now.toMSecsSinceEpoch();
        if (!dueNow(d, now).isEmpty())
            return ms;
        qint64 best = 0;
        const auto take = [&best](qint64 at) {
            if (!best || at < best)
                best = at;
        };
        for (const Item& it : d.items)
        {
            if (it.snooze > ms && !doneFor(it, it.snoozeFor))
                take(it.snooze);
            if (!it.time.isValid())
                continue;
            if (const qint64 at = nextRing(it, ms, now.date()))
                take(at);
            if (const Ahead a = ahead(it, ms, now.date()); a.signal && it.warned != a.signal)
                take(qMax(ms, a.signal - WarnMs));
        }
        return best;
    }

    Watcher::Watcher(QObject* parent) : QObject(parent)
    {
        const QString file = path(), dir = QFileInfo(file).absolutePath();
        QDir().mkpath(dir);
        auto* fs = new QFileSystemWatcher(this);
        fs->addPath(dir);
        if (QFileInfo::exists(file))
            fs->addPath(file);
        auto* wait = new QTimer(this);
        wait->setSingleShot(true);
        wait->setInterval(80);
        QByteArray now;
        readBytes(file, now);
        // Рядом пишутся другие файлы виджетов — поэтому сравниваем само содержимое
        connect(wait, &QTimer::timeout, this, [this, fs, file, last = now]() mutable {
            if (QFileInfo::exists(file) && !fs->files().contains(file))
                fs->addPath(file); // QSaveFile подменяет файл — слежение за прежним пропадает
            QByteArray bytes;
            if (!readBytes(file, bytes) || bytes == last)
                return;
            last = bytes;
            emit changed();
        });
        const auto kick = [wait] { wait->start(); };
        connect(fs, &QFileSystemWatcher::directoryChanged, wait, kick);
        connect(fs, &QFileSystemWatcher::fileChanged, wait, kick);
    }

    QStringList selfTest()
    {
        QStringList bad;
        const auto check = [&bad](bool ok, const QString& what) {
            if (!ok)
                bad << QStringLiteral("дела: ") + what;
        };
#define CHECK(cond, what) check((cond), QStringLiteral(what))
        QTemporaryDir tmp;
        const QString was = s_test;
        setTestPath(tmp.filePath(QStringLiteral("plans.json")));
        const auto write = [](const QByteArray& b) {
            QFile f(path());
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(b);
        };
        const auto bytes = [] {
            QByteArray b;
            readBytes(path(), b);
            return b;
        };
        const auto date = [](int y, int m, int d) { return QDate(y, m, d); };
        const auto dt = [](int m, int d, int h, int min = 0, int sec = 0) { return QDateTime(QDate(2026, m, d), QTime(h, min, sec)); };

        // Разбор. Сегодня среда 16.12.2026, выбран понедельник 21.12
        const QDateTime now = dt(12, 16, 10);
        const QDate sel = date(2026, 12, 21);
        struct Case
        {
            const char* line;
            const char* text;
            int day;          // число декабря 2026
            const char* time; // «» — без времени
            Repeat repeat;
        };
        const Repeat N = Repeat::None, D = Repeat::Daily, W = Repeat::Workdays, K = Repeat::Weekly, M = Repeat::Monthly, Y = Repeat::Yearly;
        const Case cases[] = {
            {"купить подарки", "купить подарки", 21, "", N},
            {"12:00 сдать отчёт", "сдать отчёт", 21, "12:00", N},
            {"9:30 позвонить", "позвонить", 21, "09:30", N},
            {"в 9:30 позвонить", "позвонить", 21, "09:30", N},
            {"В 9 позвонить", "позвонить", 21, "09:00", N},
            {"позвонить в 18:00", "позвонить", 21, "18:00", N},
            {"позвонить, 18:00", "позвонить", 21, "18:00", N},
            {"позвонить в 18", "позвонить в 18", 21, "", N},
            {"10 роликов", "10 роликов", 21, "", N},
            {"купить 2 кабеля", "купить 2 кабеля", 21, "", N},
            {"25:00 эфир", "25:00 эфир", 21, "", N},
            {"в 25 кадров", "в 25 кадров", 21, "", N},
            {"счёт 2:1", "счёт 2:1", 21, "", N},
            {"сегодня полить цветы", "полить цветы", 16, "", N},
            {"Завтра в 9 позвонить", "позвонить", 17, "09:00", N},
            {"завтра, 9:30 позвонить", "позвонить", 17, "09:30", N},
            {"послезавтра отчёт", "отчёт", 18, "", N},
            {"в пятницу 12:00 отчёт", "отчёт", 18, "12:00", N},
            {"в среду отчёт", "отчёт", 16, "", N},
            {"во вторник отчёт", "отчёт", 22, "", N},
            {"12:00 завтра отчёт", "отчёт", 17, "12:00", N},
            {"план на завтра", "план на завтра", 21, "", N},
            {"каждый день зарядка", "зарядка", 21, "", D},
            {"ЕЖЕДНЕВНО в 8 зарядка", "зарядка", 21, "08:00", D},
            {"по будням 10:00 планёрка", "планёрка", 21, "10:00", W},
            {"каждый будний день планерка", "планерка", 21, "", W},
            {"каждую пятницу 12:00 сдать отчёт", "сдать отчёт", 25, "12:00", K},
            {"каждый понедельник отчёт", "отчёт", 21, "", K},
            {"каждое воскресенье отдых", "отдых", 27, "", K},
            {"по пятницам отчёт в 17:00", "отчёт", 25, "17:00", K},
            {"каждую неделю уборка", "уборка", 21, "", K},
            {"каждый месяц аренда", "аренда", 21, "", M},
            {"ежемесячно аренда", "аренда", 21, "", M},
            {"каждый год поздравить", "поздравить", 21, "", Y},
            {"ежегодно поздравить", "поздравить", 21, "", Y},
            {"today call", "call", 16, "", N},
            {"tomorrow at 9 call", "call", 17, "09:00", N},
            {"at 9:30 call", "call", 21, "09:30", N},
            {"9am call", "call", 21, "09:00", N},
            {"9:30 pm call", "call", 21, "21:30", N},
            {"at 12am call", "call", 21, "00:00", N},
            {"call at 6:15 pm", "call", 21, "18:15", N},
            {"в 9 вечера кино", "кино", 21, "21:00", N},
            {"every day run", "run", 21, "", D},
            {"daily run", "run", 21, "", D},
            {"weekdays standup", "standup", 21, "", W},
            {"every friday report", "report", 25, "", K},
            {"on friday report", "report", 18, "", N},
            {"every week clean", "clean", 21, "", K},
            {"every month rent", "rent", 21, "", M},
            {"every year party", "party", 21, "", Y},
            {"— завтра в 9:00", "завтра в 9:00", 21, "", N},
            {"завтра", "", 17, "", N},
            {"в 9", "", 21, "09:00", N},
            {"каждую пятницу", "", 25, "", K},
            {"   ", "", 21, "", N},
        };
        for (const Case& c : cases)
        {
            const Parsed p = parse(QString::fromUtf8(c.line), sel, now);
            const QString time = p.time.isValid() ? p.time.toString(QStringLiteral("HH:mm")) : QString();
            check(p.text == QString::fromUtf8(c.text) && p.day == date(2026, 12, c.day) && time == QLatin1String(c.time) && p.repeat == c.repeat
                      && p.ok() == (*c.text != 0),
                  QStringLiteral("разбор «%1»: «%2» %3 %4 %5").arg(QString::fromUtf8(c.line), p.text, p.day.toString(Qt::ISODate), time).arg(int(p.repeat)));
        }
        CHECK(parse(QStringLiteral("по будням x"), date(2026, 12, 19), now).day == sel, "будни с субботы начинаются в понедельник");

        // Повторы
        Item it;
        it.day = date(2026, 1, 31);
        it.repeat = M;
        CHECK(occurs(it, date(2026, 2, 28)) && !occurs(it, date(2026, 2, 27)) && occurs(it, date(2026, 3, 31)) && !occurs(it, date(2026, 3, 28))
                  && occurs(it, date(2026, 4, 30)) && !occurs(it, date(2025, 12, 31)),
              "31-е в коротком месяце");
        it.day = date(2028, 2, 29);
        it.repeat = Y;
        CHECK(occurs(it, date(2029, 2, 28)) && occurs(it, date(2032, 2, 29)) && !occurs(it, date(2032, 2, 28)) && !occurs(it, date(2027, 2, 28)), "29 февраля");
        it.day = date(2026, 12, 18);
        it.repeat = K;
        CHECK(occurs(it, date(2026, 12, 25)) && !occurs(it, date(2026, 12, 24)) && !occurs(it, date(2026, 12, 11)), "каждую неделю");
        it.repeat = W;
        CHECK(occurs(it, date(2026, 12, 21)) && !occurs(it, date(2026, 12, 19)) && !occurs(it, date(2026, 12, 17)), "будни");
        it.repeat = D;
        CHECK(occurs(it, date(2026, 12, 19)) && !occurs(it, date(2026, 12, 17)), "каждый день");

        // Строка правки обратима, в том числе с «опасным» текстом, на обоих языках
        const QString lang = Lang::current();
        for (const char* code : {"ru", "en"})
        {
            Lang::load(QLatin1String(code));
            for (const char* text : {"отчёт", "завтра сдать", "9:30 эфир", "в пятницу", "позвонить в 18:00", "— черта", "every day", "вечера не будет", "10 роликов"})
                for (const Repeat r : {N, D, W, K, M, Y})
                    for (const QTime time : {QTime(), QTime(9, 30)})
                        for (int day = 21; day <= 27; ++day)
                        {
                            Item x;
                            x.text = QString::fromUtf8(text);
                            x.day = date(2026, 12, day);
                            x.repeat = r;
                            x.time = time;
                            if (r == W && x.day.dayOfWeek() > 5)
                                continue;
                            const QString line = editLine(x);
                            if (!same(parse(line, x.day, now), x))
                                check(false, QStringLiteral("обратимость «%1»").arg(line));
                        }
        }
        Lang::load(lang);

        // Подсказка
        const auto hintOf = [&](const char* line, const QDate& day) { return hint(parse(QString::fromUtf8(line), day, now), now); };
        CHECK(hintOf("x", sel) == TXT("Заметка на день, без сигнала"), "подсказка без времени");
        CHECK(hintOf("9:00 x", date(2026, 12, 16)) == TXT("Это время уже прошло, сигнала не будет"), "подсказка о прошедшем");
        CHECK(hintOf("каждый день 9:00 x", date(2026, 12, 16)) == TXT("Напомнит %1 в %2").arg(TXT("каждый день"), QStringLiteral("9:00")), "подсказка повтора");
        CHECK(hintOf("12:00 x", date(2026, 12, 16)) == TXT("Напомнит: %1, %2").arg(TXT("сегодня"), QStringLiteral("12:00")), "подсказка на сегодня");
        CHECK(hintOf("12:00 x", date(2026, 12, 18)).contains(Lang::locale().dayName(5)), "подсказка с днём недели");
        CHECK(hintOf("завтра", sel).isEmpty() && repeatText(N, sel).isEmpty(), "пустое");

        // Файл
        CHECK(load().ok && load().items.isEmpty(), "нет файла — пусто и без ошибки");
        const auto make = [&](const char* line, const QDate& day, const QDateTime& at) {
            Data d;
            const bool ok = add(parse(QString::fromUtf8(line), day, at), at, &d);
            check(ok, QStringLiteral("добавление «%1»").arg(QString::fromUtf8(line)));
            return d.items.isEmpty() ? QString() : d.items.last().id;
        };
        const auto reset = [&] { QFile::remove(path()); };
        const auto item = [](const QString& id) {
            const Data loaded = load();
            for (const Item& x : loaded.items)
                if (x.id == id)
                    return x;
            return Item();
        };
        const QDate d16 = date(2026, 12, 16);

        {
            const QString past = make("9:00 прошло", d16, now), future = make("12:00 будет", d16, now);
            const QString note = make("заметка", d16, now);
            CHECK(dueNow(load(), now).isEmpty() && takeDue(now).isEmpty(), "прошедшее при добавлении не звонит");
            CHECK(nextAt(load(), now) == dt(12, 16, 12).toMSecsSinceEpoch(), "ближайший сигнал");
            const QList<Row> rows = onDay(load(), d16);
            CHECK(rows.size() == 3 && rows[0].id == past && rows[1].id == future && rows[2].id == note, "порядок дня");
            CHECK(marks(load(), d16, sel).value(d16).timed == 2 && marks(load(), d16, sel).value(d16).plain == 1, "чёрточки");
            const QByteArray before = bytes();
            CHECK(takeDue(dt(12, 16, 11)).isEmpty() && bytes() == before, "нечего отдать — файл не пишется");
            const QList<Due> due = takeDue(dt(12, 16, 12, 0, 1));
            CHECK(due.size() == 1 && due[0].id == future && due[0].at == dt(12, 16, 12) && !due[0].missed, "сигнал вовремя");
            CHECK(takeDue(dt(12, 16, 12, 0, 2)).isEmpty(), "второй раз не отдаётся");

            CHECK(!due.isEmpty() && snooze(due[0], dt(12, 16, 12, 10)), "отложить");
            CHECK(takeDue(dt(12, 16, 12, 5)).isEmpty() && nextAt(load(), dt(12, 16, 12, 5)) == dt(12, 16, 12, 10).toMSecsSinceEpoch(), "отложенный ждёт");
            const QList<Due> again = takeDue(dt(12, 16, 12, 11));
            CHECK(again.size() == 1 && again[0].at == dt(12, 16, 12) && !again[0].missed, "отложенный звонит с исходным временем");
            CHECK(takeDue(dt(12, 16, 12, 12)).isEmpty() && item(future).snooze == 0, "отложенный один раз");
            if (!again.isEmpty())
                snooze(again[0], dt(12, 16, 12, 20));
            const QList<Due> late = dueNow(load(), dt(12, 16, 13));
            CHECK(late.size() == 1 && late[0].missed, "отложенный пропущен");
            setDone(future, d16, true);
            CHECK(item(future).done && item(future).snooze == 0 && takeDue(dt(12, 16, 13)).isEmpty() && !marks(load(), d16, d16).isEmpty()
                      && marks(load(), d16, d16).value(d16).timed == 1,
                  "сделанное не звонит и без чёрточки");

            // Правка: текст не звонит заново, новое время — звонит
            Data d;
            CHECK(change(past, parse(QStringLiteral("9:00 другое"), d16, now), dt(12, 16, 13), &d) && item(past).text == QStringLiteral("другое")
                      && takeDue(dt(12, 16, 13, 1)).isEmpty(),
                  "правка текста по прошедшему");
            CHECK(change(future, parse(QStringLiteral("15:00 будет"), d16, now), dt(12, 16, 13)) && !item(future).done, "новое время");
            CHECK(takeDue(dt(12, 16, 15, 3)).size() == 1, "новое время звонит");
            CHECK(!change(QStringLiteral("нет"), parse(QStringLiteral("x"), d16, now), now), "правка убранного");
        }

        reset();
        {
            const QString daily = make("каждый день 9:00 зарядка", d16, dt(12, 16, 8));
            const QList<Due> due = takeDue(dt(12, 20, 10));
            CHECK(due.size() == 1 && due[0].at == dt(12, 20, 9) && due[0].missed, "у повтора только последний раз");
            CHECK(takeDue(dt(12, 20, 10, 1)).isEmpty(), "пропущенные дни не догоняют");
            setDone(daily, date(2026, 12, 21), true);
            CHECK(takeDue(dt(12, 21, 9, 1)).isEmpty(), "сделанный раз не звонит");
            CHECK(nextAt(load(), dt(12, 21, 9, 1)) == dt(12, 22, 9).toMSecsSinceEpoch(), "следующий раз");
            CHECK(change(daily, parse(QStringLiteral("каждый день 9:00 бег"), date(2026, 12, 23), now), dt(12, 21, 10)), "правка повтора");
            CHECK(item(daily).text == QStringLiteral("бег") && item(daily).day == d16 && item(daily).doneDays == QList<QDate>{date(2026, 12, 21)},
                  "правка текста повтора сохраняет начало и отметки");
            CHECK(takeDue(dt(12, 22, 9, 1)).size() == 1, "повтор звонит дальше");
            const QString added = make("каждый день 9:00 поздно", date(2026, 12, 22), dt(12, 22, 10));
            CHECK(takeDue(dt(12, 22, 10, 1)).isEmpty() && !added.isEmpty(), "повтор с прошедшим временем ждёт завтра");
        }

        // Незнакомые ключи, убрать и вернуть
        reset();
        write(R"({"x":7,"items":[{"id":"a","text":"a","day":"2026-12-16","y":1},{"id":"b","text":"b","day":"2026-12-16"},{"text":"без даты"}]})");
        {
            Data d;
            QList<Removed> removed;
            CHECK(load().ok && load().items.size() == 2, "чтение");
            CHECK(remove(QStringLiteral("a"), removed, &d) && d.items.size() == 1 && removed.size() == 1, "убрать");
            CHECK(restore(removed, &d) && d.items.size() == 2 && d.items[0].id == QLatin1String("a"), "вернуть на место");
            CHECK(restore(removed, &d) && d.items.size() == 2, "повторный «Вернуть» не двоит");
            CHECK(bytes().contains("\"x\": 7") && bytes().contains("\"y\": 1") && bytes().contains("без даты"), "незнакомое цело");
        }

        // Не записалось — сигнал не теряется и не отдаётся
        reset();
        {
            make("12:00 x", d16, now);
            const HANDLE h = CreateFileW(QDir::toNativeSeparators(path()).toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            CHECK(takeDue(dt(12, 16, 12, 1)).isEmpty(), "файл занят — пусто");
            CloseHandle(h);
            CHECK(takeDue(dt(12, 16, 12, 1)).size() == 1, "потом сигнал приходит");
        }

        for (const QByteArray& broken : {QByteArray("{\"items\":["), QByteArray("[1,2]"), QByteArray("{\"items\":5}"), QByteArray("{\"items\":[1]}")})
        {
            write(broken);
            QList<Removed> none;
            CHECK(!load().ok && !add(parse(QStringLiteral("z"), d16, now), now) && !remove(QStringLiteral("a"), none) && takeDue(now).isEmpty()
                      && bytes() == broken,
                  "битый файл не перезаписан");
        }
        CHECK(QFileInfo::exists(path() + QStringLiteral(".broken")), "копия битого файла");

        // Старый файл без новых ключей: как раньше — один сигнал и тишина
        reset();
        write(R"({"items":[{"id":"o","text":"старое","day":"2026-12-16","time":"12:00","repeat":"","done":false,"doneDays":[],"seen":0,"snooze":0,"snoozeFor":0}]})");
        {
            const Item x = item(QStringLiteral("o"));
            CHECK(x.times == 1 && x.every == 5 && x.rung == 0 && !x.desk && x.target.empty() && x.warned == 0 && x.skipOpen == 0, "старый файл: значения по умолчанию");
            CHECK(takeWarn(dt(12, 16, 11, 59, 30)).isEmpty() && !deskWaiting(load(), now), "старый файл: ни предупреждений, ни дел без времени");
            const QList<Due> due = takeDue(dt(12, 16, 12));
            CHECK(due.size() == 1 && due[0].n == 1 && due[0].of == 1 && !due[0].plain && item(x.id).snooze == 0 && nextAt(load(), dt(12, 16, 12)) == 0,
                  "старый файл: один сигнал");
        }

        // Битые значения
        reset();
        write(R"({"items":[{"id":"a","text":"a","day":"2026-12-16","times":-3,"every":0,"rung":-5,"target":5},
                           {"id":"b","text":"b","day":"2026-12-16","times":99,"every":1e300,"target":{"what":7}},
                           {"id":"c","text":"c","day":"2026-12-16","times":2,"every":"x"},{"id":"d","text":"d","day":"2026-12-16","times":0}]})");
        {
            const Item a = item(QStringLiteral("a")), b = item(QStringLiteral("b")), c = item(QStringLiteral("c"));
            CHECK(a.times == 1 && a.every == 1 && a.rung == 0 && a.target.empty(), "битые: отрицательные");
            CHECK(b.times == 5 && b.every == 1440 && b.target.empty(), "битые: огромные");
            CHECK(c.times == 1 && c.every == 5 && item(QStringLiteral("d")).times == UntilAnswer, "битые: прочее");
        }

        // Последний выбор «сколько раз / каждые»
        reset();
        {
            CHECK(load().lastTimes == 3 && load().lastEvery == 5, "последний выбор: по умолчанию");
            Parsed p = parse(QStringLiteral("12:00 x"), d16, now);
            p.times = 5;
            p.every = 30;
            Data d;
            CHECK(add(p, now, &d) && d.lastTimes == 5 && d.lastEvery == 30 && load().lastTimes == 5, "последний выбор: запомнен");
            const QString id = d.items.last().id;
            Parsed other = parse(QStringLiteral("без времени"), d16, now);
            other.times = 1;
            other.every = 60;
            add(other, now);
            other = parse(QStringLiteral("13:00 открыть"), d16, now);
            other.target = {{}, {}, QStringLiteral("@durov")};
            add(other, now);
            CHECK(load().lastTimes == 5 && load().lastEvery == 30, "последний выбор: без времени и с target не меняется");
            p.times = UntilAnswer;
            p.every = 10;
            CHECK(change(id, p, now, &d) && d.lastTimes == UntilAnswer && d.lastEvery == 10, "последний выбор: правка");
            write(R"({"lastTimes":99,"lastEvery":-4,"items":[]})");
            CHECK(load().lastTimes == 5 && load().lastEvery == 1, "последний выбор: битые значения");
            write(R"({"lastTimes":"x","lastEvery":1e300,"items":[]})");
            CHECK(load().lastTimes == 3 && load().lastEvery == 1440, "последний выбор: не числа");
        }

        // Повторы сигнала
        const auto rich = [&](const char* line, int times, int every, const Target& target = {}, bool desk = false, const QDateTime& when = QDateTime()) {
            const QDateTime added = when.isValid() ? when : now;
            Parsed p = parse(QString::fromUtf8(line), d16, added);
            p.times = times;
            p.every = every;
            p.target = target;
            p.desk = desk;
            Data d;
            check(add(p, added, &d), QStringLiteral("добавление «%1»").arg(QString::fromUtf8(line)));
            return d.items.isEmpty() ? QString() : d.items.last().id;
        };
        // Ровно один сигнал с таким номером
        const auto ring = [&](const QDateTime& at, int n, int of, const char* what) {
            const QList<Due> due = takeDue(at);
            check(due.size() == 1 && due[0].n == n && due[0].of == of,
                  QStringLiteral("%1: сигналов %2, %3 из %4").arg(QString::fromUtf8(what)).arg(due.size()).arg(due.isEmpty() ? 0 : due[0].n).arg(due.isEmpty() ? 0 : due[0].of));
            return due.isEmpty() ? Due() : due[0];
        };
        const auto silent = [&](const QDateTime& at, const char* what) { check(takeDue(at).isEmpty(), QString::fromUtf8(what)); };

        reset();
        {
            const QString id = rich("12:00 три", 3, 5);
            ring(dt(12, 16, 12), 1, 3, "первый из трёх");
            CHECK(item(id).rung == 1 && item(id).rungFor == dt(12, 16, 12).toMSecsSinceEpoch() && nextAt(load(), dt(12, 16, 12, 1)) == dt(12, 16, 12, 5).toMSecsSinceEpoch(),
                  "счёт переживает перезапуск");
            silent(dt(12, 16, 12, 4, 59), "повтор раньше времени");
            CHECK(ring(dt(12, 16, 12, 5), 2, 3, "второй из трёх").at == dt(12, 16, 12), "повтор с исходным временем");
            ring(dt(12, 16, 12, 10), 3, 3, "третий из трёх");
            silent(dt(12, 16, 12, 15), "четвёртого нет");
            CHECK(nextAt(load(), dt(12, 16, 12, 15)) == 0, "после третьего будить незачем");
        }
        reset();
        {
            rich("12:00 отложить", 3, 5);
            const Due first = ring(dt(12, 16, 12), 1, 3, "отложить: первый");
            CHECK(snooze(first, dt(12, 16, 12, 11)), "отложить посреди счёта");
            silent(dt(12, 16, 12, 5), "отложенное молчит до срока");
            ring(dt(12, 16, 12, 11), 2, 3, "после отсрочки 2 из 3");
            const Due third = ring(dt(12, 16, 12, 16), 3, 3, "потом 3 из 3");
            CHECK(snooze(third, dt(12, 16, 12, 30)), "отложить последний");
            const Due more = ring(dt(12, 16, 12, 30), 3, 3, "отложенный последний звонит ещё раз");
            silent(dt(12, 16, 12, 35), "после него тишина");
            CHECK(snooze(more, dt(12, 16, 12, 45)), "отложить ещё раз");
            ring(dt(12, 16, 12, 45), 3, 3, "и снова звонит");
        }
        reset();
        {
            const QString done = rich("12:00 готово", 5, 5);
            ring(dt(12, 16, 12), 1, 5, "готово: первый");
            setDone(done, d16, true);
            silent(dt(12, 16, 12, 5), "«Готово» гасит повторы");
            CHECK(nextAt(load(), dt(12, 16, 12, 1)) == 0, "«Готово»: будить незачем");
        }
        reset();
        {
            const QString id = rich("каждый день 12:00 тише", UntilAnswer, 5);
            const Due first = ring(dt(12, 16, 12), 1, UntilAnswer, "тише: первый");
            CHECK(quiet(first) && !item(id).done && item(id).doneDays.isEmpty(), "quiet не отмечает дело");
            silent(dt(12, 16, 12, 5), "quiet гасит повторы");
            ring(dt(12, 17, 12), 1, UntilAnswer, "quiet: назавтра звонит заново");
        }
        reset();
        {
            rich("12:00 пока не ответят", UntilAnswer, 5);
            for (int i = 0; i < 11; ++i)
                ring(dt(12, 16, 12).addSecs(i * 300), i + 1, UntilAnswer, "пока не ответят");
        }
        for (const int times : {3, int(UntilAnswer)})
        {
            reset();
            rich("12:00 сон", times, 5);
            ring(dt(12, 16, 12), 1, times, "сон: первый");
            const QList<Due> due = takeDue(dt(12, 16, 15));
            CHECK(due.size() == 1 && due[0].missed && due[0].n == 2, "долгий сон — ровно один сигнал");
            silent(dt(12, 16, 15, 0, 1), "после сна не пачка");
            ring(dt(12, 16, 15, 5), 3, times, "после сна — дальше по счёту");
        }
        reset();
        {
            const QString id = rich("каждый день 12:00 по дням", 3, 5);
            const Due yesterday = ring(dt(12, 16, 12), 1, 3, "повтор по дням: первый день");
            const Due today = ring(dt(12, 17, 12, 0, 30), 1, 3, "новый раз начинает счёт заново");
            CHECK(today.at == dt(12, 17, 12), "новый раз вытесняет старый");
            CHECK(snooze(yesterday, dt(12, 17, 12, 20)) && item(id).snoozeFor == today.at.toMSecsSinceEpoch(), "вчерашнюю отложили — сегодняшний счёт цел");
            CHECK(quiet(yesterday) && item(id).snooze != 0, "вчерашнюю закрыли — сегодняшний счёт цел");
            ring(dt(12, 17, 12, 5, 30), 2, 3, "сегодняшний второй");
        }

        // Правка у уже звонящего дела
        reset();
        {
            const QString id = rich("12:00 правка", 3, 5);
            const auto edited = [&](const char* line, int times, int every, const QDateTime& at) {
                Parsed p = parse(QString::fromUtf8(line), d16, at);
                p.times = times;
                p.every = every;
                return change(id, p, at);
            };
            ring(dt(12, 16, 12), 1, 3, "правка: первый");
            const QByteArray before = bytes();
            CHECK(edited("12:00 правка", 3, 5, dt(12, 16, 12, 1)) && bytes() == before, "правка без изменений не пишет");
            CHECK(edited("12:00 новое", 3, 5, dt(12, 16, 12, 1)) && item(id).snooze == dt(12, 16, 12, 5).toMSecsSinceEpoch() && item(id).rung == 1, "правка текста: повтор на месте");
            CHECK(edited("12:00 новое", 5, 10, dt(12, 16, 12, 2)) && item(id).times == 5 && item(id).every == 10 && item(id).snooze == dt(12, 16, 12, 10).toMSecsSinceEpoch(),
                  "правка только повторов записана");
            silent(dt(12, 16, 12, 5), "новый промежуток");
            const Due second = ring(dt(12, 16, 12, 10), 2, 5, "правка: второй");
            CHECK(edited("12:00 новое", 1, 10, dt(12, 16, 12, 11)) && item(id).snooze == 0, "стало «1 раз» — повторы кончились");
            snooze(second, dt(12, 16, 12, 30));
            CHECK(edited("12:00 новое", 1, 1, dt(12, 16, 12, 12)) && item(id).snooze == dt(12, 16, 12, 30).toMSecsSinceEpoch(), "«Через 10 мин» правка не теряет");
            ring(dt(12, 16, 12, 30), 1, 1, "отложенный после правки");
            CHECK(edited("13:00 новое", 3, 5, dt(12, 16, 12, 31)) && item(id).rung == 0 && item(id).rungFor == 0, "новое время — счёт заново");
            ring(dt(12, 16, 13), 1, 3, "по новому времени");
        }

        // Дела с тем, что открыть
        const Target zoom{{}, QStringLiteral("Zoom"), QStringLiteral("https://zoom.us/j/1")};
        reset();
        {
            const QString id = rich("12:00 созвон", 5, 5, zoom);
            CHECK(item(id).target == zoom, "target записан");
            const QByteArray before = bytes();
            CHECK(takeWarn(dt(12, 16, 11, 58, 59)).isEmpty() && bytes() == before, "рано предупреждать — файл не пишется");
            CHECK(nextAt(load(), dt(12, 16, 11)) == dt(12, 16, 11, 59).toMSecsSinceEpoch(), "будильник на предупреждение");
            const QList<Due> warn = takeWarn(dt(12, 16, 11, 59));
            CHECK(warn.size() == 1 && warn[0].at == dt(12, 16, 12) && warn[0].target == zoom, "предупреждение за минуту");
            CHECK(takeWarn(dt(12, 16, 11, 59, 30)).isEmpty() && nextAt(load(), dt(12, 16, 11, 59, 30)) == dt(12, 16, 12).toMSecsSinceEpoch(), "предупреждаем один раз");
            const Due due = ring(dt(12, 16, 12), 1, 1, "с target один раз");
            CHECK(due.target == zoom && item(id).snooze == 0, "в срок приходит с target");
            CHECK(snooze(due, dt(12, 16, 12, 10)), "отложить дело с target");
            const QList<Due> again = takeWarn(dt(12, 16, 12, 9, 10));
            CHECK(again.size() == 1 && again[0].at == dt(12, 16, 12), "предупреждение и перед отложенным");
            CHECK(ring(dt(12, 16, 12, 10), 1, 1, "отложенный с target").target == zoom, "после отсрочки снова с target");
        }
        reset();
        {
            rich("12:00 не открывать", 1, 5, zoom);
            const QList<Due> warn = takeWarn(dt(12, 16, 11, 59, 10));
            CHECK(warn.size() == 1 && skipOpen(warn[0]), "«Не открывать»");
            CHECK(ring(dt(12, 16, 12), 1, 1, "не открывать: сигнал").target.empty(), "сигнал без target");
        }
        reset();
        {
            const QString id = rich("каждый день 12:00 сейчас", 1, 5, zoom);
            const QList<Due> warn = takeWarn(dt(12, 16, 11, 59, 10));
            CHECK(warn.size() == 1 && openedEarly(warn[0]), "«Сейчас»");
            silent(dt(12, 16, 12), "открыли заранее — сигнала в срок нет");
            CHECK(item(id).doneDays.isEmpty() && nextAt(load(), dt(12, 16, 12)) == dt(12, 17, 11, 59).toMSecsSinceEpoch(), "не отмечено сделанным, дальше — завтра");
            CHECK(takeWarn(dt(12, 17, 11, 59)).size() == 1, "назавтра предупредит снова");
            setDone(id, date(2026, 12, 18), true);
            CHECK(takeWarn(dt(12, 18, 11, 59)).isEmpty(), "сделанное не предупреждает");
        }
        reset();
        {
            const QString id = rich("12:00 указать", 3, 5);
            CHECK(takeWarn(dt(12, 16, 11, 59, 30)).isEmpty(), "без target не предупреждает");
            ring(dt(12, 16, 12), 1, 3, "указать: первый");
            const Item old = item(id);
            Data d;
            CHECK(setTarget(id, zoom, &d) && item(id).target == zoom && item(id).seen == old.seen && item(id).rung == 1 && item(id).time == old.time,
                  "setTarget не трогает время и счёт");
            QByteArray with = bytes();
            write(with.replace("\"app\"", "\"z\": 1, \"app\""));
            CHECK(setTarget(id, {{}, {}, QStringLiteral("@durov")}) && bytes().contains("\"z\": 1"), "незнакомое внутри target цело");
            CHECK(setTarget(id, {}) && !bytes().contains("\"target\""), "пустой target не пишется");
            CHECK(!setTarget(QStringLiteral("нет"), zoom), "target у убранного");
        }

        // Дела без времени
        reset();
        {
            const QString id = rich("написать", 1, 5, {}, true); // записано сегодня в 10:00
            const QString note = rich("просто заметка", 1, 5);
            const QByteArray before = bytes();
            CHECK(deskWaiting(load(), now) && takeDesk(dt(12, 16, 10, 1), dt(12, 16, 9)).isEmpty() && takeDesk(dt(12, 16, 10, 1), {}).isEmpty() && bytes() == before,
                  "записанное сегодня ждёт возвращения");
            const QList<Due> due = takeDesk(dt(12, 16, 11), dt(12, 16, 10, 30));
            CHECK(due.size() == 1 && due[0].id == id && due[0].plain && due[0].at == date(2026, 12, 16).startOfDay() && due[0].n == 1 && due[0].of == 1,
                  "напомнило после возвращения");
            CHECK(takeDesk(dt(12, 16, 12), dt(12, 16, 11, 30)).isEmpty() && !deskWaiting(load(), dt(12, 16, 12)) && item(note).deskDay.isNull(), "один раз за день");
            if (!due.isEmpty())
            {
                const qint64 written = item(id).seen;
                CHECK(snooze(due[0], dt(12, 16, 11, 10)) && nextAt(load(), dt(12, 16, 11, 5)) == dt(12, 16, 11, 10).toMSecsSinceEpoch(), "отложить дело без времени");
                const QList<Due> again = takeDue(dt(12, 16, 11, 10));
                CHECK(again.size() == 1 && again[0].plain && again[0].at == due[0].at && item(id).snooze == 0 && item(id).seen == written, "отложенное без времени вернулось");
                silent(dt(12, 16, 11, 20), "и только раз");
                snooze(due[0], dt(12, 16, 11, 40));
                CHECK(quiet(due[0]) && takeDue(dt(12, 16, 11, 40)).isEmpty() && !item(id).done, "quiet у дела без времени");
                snooze(due[0], dt(12, 16, 11, 50));
                setDone(id, d16, true);
                CHECK(item(id).done && takeDue(dt(12, 16, 11, 50)).isEmpty(), "«Готово» у дела без времени");
            }
        }
        reset();
        {
            const QString id = rich("каждый день полить", 1, 5, {}, true, dt(12, 15, 10));
            CHECK(takeDesk(dt(12, 16, 9), dt(12, 15, 9)).size() == 1, "записанное раньше — сразу");
            CHECK(takeDesk(dt(12, 17, 4, 59), {}).isEmpty() && !deskWaiting(load(), dt(12, 17, 4, 59)), "за полночь — ещё вчерашний день");
            CHECK(deskWaiting(load(), dt(12, 17, 5)) && takeDesk(dt(12, 17, 5), {}).size() == 1, "новый день с пяти утра");
            setDone(id, date(2026, 12, 18), true);
            CHECK(!deskWaiting(load(), dt(12, 18, 9)) && takeDesk(dt(12, 18, 9), {}).isEmpty(), "сделанный день не напоминает");
            CHECK(dueNow(load(), dt(12, 19, 9)).isEmpty() && nextAt(load(), dt(12, 19, 9)) == 0, "без времени будильник не нужен");
        }
        {
            Parsed p = parse(QStringLiteral("x"), d16, now);
            p.desk = true;
            CHECK(hint(p, now) == TXT("Напомнит в этот день, когда сядете за компьютер"), "подсказка дела без времени");
        }

        // Скорость: 500 дел, 42 дня
        {
            Data big;
            for (int i = 0; i < 500; ++i)
            {
                Item x;
                x.day = date(2026, 1, 1).addDays(i % 365);
                x.repeat = static_cast<Repeat>(i % 6);
                big.items.append(x);
            }
            QElapsedTimer t;
            t.start();
            const auto m = marks(big, date(2026, 11, 30), date(2027, 1, 10));
            const qint64 us = t.nsecsElapsed() / 1000;
            check(!m.isEmpty() && us < 20000, QStringLiteral("marks: %1 мкс").arg(us));
        }
#undef CHECK
        s_test = was;
        return bad;
    }
}
