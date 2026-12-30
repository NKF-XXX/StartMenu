#include "Lyrics.h"
#include "PlayBox.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <thread>

#include <windows.h>
#include <winhttp.h>

namespace
{
constexpr int CharMs = 130, KeepFiles = 500, MaxVariants = 6;
constexpr qint64 NoneSec = 7 * 86400;          // «текста нет» помним неделю: его могли добавить
constexpr qsizetype MaxBody = 4 * 1024 * 1024;

struct Net
{
    HINTERNET h = nullptr;
    explicit Net(HINTERNET x) : h(x) {}
    ~Net() { if (h) WinHttpCloseHandle(h); }
    Net(const Net&) = delete;
    Net& operator=(const Net&) = delete;
};

// Код ответа; 0 — связи нет
int httpGet(const QString& path, QByteArray& body, int* waitSec)
{
    const Net session(WinHttpOpen(L"StartMenu/2 (https://github.com/NKF-XXX/StartMenu)", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h)
        return 0;
    WinHttpSetTimeouts(session.h, 8000, 8000, 8000, 15000);
    const Net conn(WinHttpConnect(session.h, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!conn.h)
        return 0;
    const Net req(WinHttpOpenRequest(conn.h, L"GET", path.toStdWString().c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req.h)
        return 0;
    DWORD unzip = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(req.h, WINHTTP_OPTION_DECOMPRESSION, &unzip, sizeof(unzip));
    if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req.h, nullptr))
        return 0;
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return 0;
    if (status == 429 && waitSec)
    {
        DWORD sec = 0;
        size = sizeof(sec);
        const bool told = WinHttpQueryHeaders(req.h, WINHTTP_QUERY_RETRY_AFTER | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &sec, &size, WINHTTP_NO_HEADER_INDEX);
        *waitSec = std::clamp(told ? int(std::min<DWORD>(sec, 3600)) : 60, 5, 3600);
    }
    if (status != 200)
        return int(status);
    for (;;)
    {
        DWORD avail = 0, got = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail) || body.size() + qsizetype(avail) > MaxBody)
            return 0;
        if (avail == 0)
            return 200;
        QByteArray part(qsizetype(avail), Qt::Uninitialized);
        if (!WinHttpReadData(req.h, part.data(), avail, &got))
            return 0;
        body.append(part.constData(), qsizetype(got));
    }
}

bool cjk(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 0x3040 && u <= 0x30FF) || (u >= 0x3400 && u <= 0x9FFF) || (u >= 0xF900 && u <= 0xFAFF) || (u >= 0xFF00 && u <= 0xFFEF) || (u >= 0x3000 && u <= 0x303F);
}

// Слова строки; у китайского и японского пробелов нет — делим по знакам, иначе строку не перенести
QList<Lyrics::Word> split(const QString& text)
{
    QList<Lyrics::Word> out;
    bool gap = false, fresh = true;
    for (const QChar c : text)
    {
        if (c.isSpace())
        {
            gap = true;
            continue;
        }
        const bool own = cjk(c) && !c.isPunct();
        if (fresh || gap || own || (!out.isEmpty() && !out.last().text.isEmpty() && cjk(out.last().text.back()) && !c.isPunct()))
            out.append({QString(c), 0, 0, gap});
        else
            out.last().text += c;
        gap = fresh = false;
    }
    return out;
}

qint64 stamp(const QRegularExpressionMatch& m)
{
    const QString frac = m.captured(3);
    return m.captured(1).toLongLong() * 60000 + m.captured(2).toLongLong() * 1000 + (frac.isEmpty() ? 0 : qRound64(QStringLiteral("0.%1").arg(frac).toDouble() * 1000));
}

QString fileKey(const QString& s)
{
    QString out;
    for (const QChar c : s.toCaseFolded())
        if (c.isLetterOrNumber())
            out += c;
    return out;
}

QString ownLrc(const QString& title, const QString& artist)
{
    const QString want = fileKey(artist + title), clean = fileKey(Lyrics::cleanArtist(artist) + Lyrics::cleanTitle(title));
    const QDir dir(Lyrics::folder());
    for (const QString& name : dir.entryList({QStringLiteral("*.lrc")}, QDir::Files))
    {
        const QString key = fileKey(name.chopped(4));
        if (key != want && key != clean)
            continue;
        QFile f(dir.filePath(name));
        if (f.size() < MaxBody && f.open(QIODevice::ReadOnly))
            return QString::fromUtf8(f.readAll());
    }
    return {};
}
}

namespace Lyrics
{
QList<Line> parse(const QString& lrc, qint64 durMs)
{
    static const QRegularExpression time(QStringLiteral("\\G\\s*\\[(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?\\]"));
    static const QRegularExpression word(QStringLiteral("<(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?>"));
    static const QRegularExpression offset(QStringLiteral("^\\s*\\[offset:\\s*([+-]?\\d+)\\s*\\]"), QRegularExpression::CaseInsensitiveOption);
    qint64 early = 0;
    QList<Line> out;
    for (const QString& raw : lrc.split(QLatin1Char('\n')))
    {
        if (const auto m = offset.match(raw); m.hasMatch())
        {
            early = std::clamp<qint64>(m.captured(1).toLongLong(), -60000, 60000);
            continue;
        }
        QList<qint64> stamps;
        qsizetype at = 0;
        for (auto m = time.match(raw, at); m.hasMatch(); m = time.match(raw, at))
        {
            stamps << stamp(m);
            at = m.capturedEnd();
        }
        if (stamps.isEmpty())
            continue;
        const QString body = raw.mid(at);
        QList<Word> words;
        QList<qint64> own;                               // время слов из файла; -1 — не указано
        qsizetype from = 0;
        qint64 cur = -1;
        bool space = false;                              // прошлый кусок кончился пробелом
        const auto take = [&](const QString& part) {
            const bool gap = space || (!part.isEmpty() && part.front().isSpace());
            QList<Word> w = split(part);
            for (qsizetype i = 0; i < w.size(); ++i)
            {
                if (i == 0)
                    w[i].gap = gap && !words.isEmpty();
                own << (i == 0 ? cur : -1);
                words << w[i];
            }
            if (!part.isEmpty())
                space = part.back().isSpace();
        };
        for (auto it = word.globalMatch(body); it.hasNext();)
        {
            const auto m = it.next();
            take(body.mid(from, m.capturedStart() - from));
            from = m.capturedEnd();
            cur = stamp(m);
        }
        const qint64 tail = cur;
        const qsizetype before = words.size();
        take(body.mid(from));
        const qint64 end = words.size() == before ? tail : -1; // последняя отметка без слова — конец строки
        QString text;
        for (const Word& w : std::as_const(words))
            text += (w.gap && !text.isEmpty() ? QStringLiteral(" ") : QString()) + w.text;
        for (const qint64 t : std::as_const(stamps))
        {
            Line l{t, text, words};
            const qsizetype known = std::count_if(own.cbegin(), own.cend(), [](qint64 x) { return x >= 0; });
            l.exact = known > 1 || (known == 1 && words.size() == 1);
            for (qsizetype i = 0; i < words.size(); ++i)
                l.words[i].at = own[i] < 0 ? -1 : own[i] - stamps.first() + t;
            if (!l.words.isEmpty())
                l.words.last().till = end < 0 ? 0 : end - stamps.first() + t;
            out << l;
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.at < b.at; });
    for (Line& l : out)
    {
        l.at = std::max<qint64>(0, l.at - early);
        for (Word& w : l.words)
        {
            if (w.at >= 0)
                w.at = std::max<qint64>(0, w.at - early);
            if (w.till > 0)
                w.till = std::max<qint64>(1, w.till - early);
        }
    }
    // Короткая пустая строка — просто пауза между строками: прежняя остаётся
    for (qsizetype i = out.size() - 2; i > 0; --i)
        if (out[i].text.isEmpty() && (out[i + 1].text.isEmpty() || out[i + 1].at - out[i].at < 3000))
            out.removeAt(i);
    // Время слов: из файла, а где его нет — по длине слов
    for (qsizetype i = 0; i < out.size(); ++i)
    {
        Line& l = out[i];
        if (l.words.isEmpty())
            continue;
        const qint64 next = i + 1 < out.size() ? out[i + 1].at : std::max(durMs, l.at + 4000);
        qsizetype all = 0;
        for (const Word& w : std::as_const(l.words))
            all += w.text.size() + 1;
        const qint64 guess = l.at + std::min<qint64>((next - l.at) * 8 / 10, qint64(all) * CharMs);
        const qint64 last = l.words.last().till > l.at ? l.words.last().till : 0;
        if (l.words.first().at < 0)
            l.words.first().at = l.at;
        for (qsizetype a = 0; a < l.words.size();)
        {
            qsizetype b = a + 1;                         // слова a…b-1 делят время до следующей отметки
            while (b < l.words.size() && l.words[b].at < 0)
                ++b;
            const qint64 from = l.words[a].at, to = std::max(from + 1, b < l.words.size() ? l.words[b].at : last ? last : std::max(guess, from + 200));
            qsizetype sum = 0, done = 0;
            for (qsizetype k = a; k < b; ++k)
                sum += l.words[k].text.size() + 1;
            for (qsizetype k = a; k < b; ++k)
            {
                l.words[k].at = from + (to - from) * done / sum;
                done += l.words[k].text.size() + 1;
                l.words[k].till = from + (to - from) * done / sum;
            }
            a = b;
        }
    }
    return out;
}

QString fromLyricsfile(const QString& yaml)
{
    // Формат узкий, целый разбор YAML не нужен: lines → text, start_ms, end_ms, words → text, start_ms
    static const QRegularExpression row(QStringLiteral("^( *)(- +)?(text|start_ms|end_ms|words):(?: (.*))?$"));
    struct Piece { QString text; qint64 at = -1, till = -1; };
    struct Row { Piece line; QList<Piece> words; };
    const auto scalar = [](QString s) {
        if (s.size() >= 2 && s.front() == QLatin1Char('\'') && s.back() == QLatin1Char('\''))
            return s.mid(1, s.size() - 2).replace(QStringLiteral("\'\'"), QStringLiteral("\'"));
        if (s.size() >= 2 && s.front() == QLatin1Char('"') && s.back() == QLatin1Char('"')) // правила те же, что у JSON
            return QJsonDocument::fromJson("[" + s.toUtf8() + "]").array().at(0).toString();
        return s;
    };
    QList<Row> rows;
    bool inside = false, tagged = false;
    qsizetype col = -1;                                  // где стоят поля строки; у слов — правее
    for (QString s : yaml.split(QLatin1Char('\n')))
    {
        if (s.endsWith(QLatin1Char('\r')))
            s.chop(1);
        if (!inside)
        {
            inside = s == QLatin1String("lines:");
            continue;
        }
        if (!s.isEmpty() && s.front().isLetter())        // следующий раздел файла
            break;
        const auto m = row.match(s);
        if (!m.hasMatch())
            continue;
        const bool fresh = m.capturedLength(2) > 0;
        const qsizetype c = m.capturedLength(1) + std::max<qsizetype>(0, m.capturedLength(2));
        if (col < 0)
            col = c;
        const bool word = c > col;
        if (fresh && !word)
            rows.append(Row());
        if (rows.isEmpty())
            continue;
        if (fresh && word)
            rows.last().words.append(Piece());
        if (word && rows.last().words.isEmpty())
            continue;
        Piece& p = word ? rows.last().words.last() : rows.last().line;
        const QString key = m.captured(3), value = m.captured(4);
        if (key == QLatin1String("text"))
            p.text = scalar(value);
        else if (key != QLatin1String("words"))
        {
            bool ok = false;
            const qint64 ms = value.trimmed().toLongLong(&ok);
            if (ok && ms >= 0)
                (key == QLatin1String("start_ms") ? p.at : p.till) = ms;
        }
    }
    const auto time = [](qint64 ms) { return QStringLiteral("%1:%2.%3").arg(ms / 60000, 2, 10, QLatin1Char('0')).arg(ms / 1000 % 60, 2, 10, QLatin1Char('0')).arg(ms % 1000, 3, 10, QLatin1Char('0')); };
    QString out;
    for (qsizetype i = 0; i < rows.size(); ++i)
    {
        const Row& r = rows[i];
        if (r.line.at < 0)
            continue;
        out += QLatin1Char('[') + time(r.line.at) + QLatin1Char(']');
        const bool timed = !r.words.isEmpty() && std::all_of(r.words.cbegin(), r.words.cend(), [](const Piece& w) { return w.at >= 0; });
        if (timed)
        {
            tagged = true;
            for (const Piece& w : r.words)
                out += QLatin1Char('<') + time(w.at) + QLatin1Char('>') + w.text;
            const qint64 end = std::max(r.words.last().till, r.line.till);
            if (end > r.words.last().at)
                out += QLatin1Char('<') + time(end) + QLatin1Char('>');
        }
        else
            out += r.line.text;
        out += QLatin1Char('\n');
        if (r.line.till > r.line.at && i + 1 < rows.size() && rows[i + 1].line.at - r.line.till >= 3000) // длинный проигрыш
            out += QLatin1Char('[') + time(r.line.till) + QStringLiteral("]\n");
    }
    return tagged ? out : QString();
}

int lineAt(const QList<Line>& lines, qint64 pos)
{
    const auto it = std::upper_bound(lines.cbegin(), lines.cend(), pos, [](qint64 p, const Line& l) { return p < l.at; });
    return int(it - lines.cbegin()) - 1;
}

QString cleanTitle(const QString& title)
{
    static const QRegularExpression brackets(
        QStringLiteral("\\s*[\\(\\[][^\\)\\]]*\\b(official|video|audio|lyrics?|visuali[sz]er|remaster(ed)?|hd|hq|4k|explicit|feat|ft|клип|премьера|текст)\\b[^\\)\\]]*[\\)\\]]"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression tail(QStringLiteral("\\s+[-–—]\\s+([0-9]{4}\\s+)?(remaster(ed)?|single version|radio edit|album version)\\b.*$"), QRegularExpression::CaseInsensitiveOption);
    QString t = title;
    t.remove(brackets);
    t.remove(tail);
    t = t.simplified();
    return t.isEmpty() ? title.simplified() : t;
}

QString cleanArtist(const QString& artist)
{
    static const QRegularExpression tail(QStringLiteral("(\\s+-\\s+Topic|VEVO)$"), QRegularExpression::CaseInsensitiveOption);
    QString a = artist;
    a.remove(tail);
    return a.simplified();
}

bool sameSong(const QString& title, const QString& artist, const QString& title2, const QString& artist2, double offSec, const QString& plain, const QString& text2)
{
    if (offSec > 1.5 || cleanTitle(title).compare(cleanTitle(title2), Qt::CaseInsensitive) != 0)
        return false;
    const auto words = [](const QString& s) {
        static const QRegularExpression stamp(QStringLiteral("\\[[^\\]]*\\]|<[^>]*>"));
        static const QRegularExpression split(QStringLiteral("[^\\p{L}\\p{N}]+"), QRegularExpression::UseUnicodePropertiesOption);
        QString t = s.toCaseFolded();
        t.remove(stamp);
        const QStringList l = t.split(split, Qt::SkipEmptyParts);
        return QSet<QString>(l.cbegin(), l.cend());
    };
    if (const QSet<QString> a = words(plain); a.size() >= 10) // слова известны — сверяем по ним
    {
        QSet<QString> both = a;
        both.intersect(words(text2));
        return both.size() * 2 >= a.size();
    }
    // Иначе верим, только если имя написано другими буквами: у двух русских или двух английских имён это разные люди
    const auto cyr = [](const QString& s) { return std::any_of(s.cbegin(), s.cend(), [](QChar c) { return c.script() == QChar::Script_Cyrillic; }); };
    return cyr(artist) != cyr(artist2);
}

// Без исполнителя, короче 40 с или длиннее 15 мин — это ролик, подкаст или фильм: его название никуда не шлём
bool wanted(const QString& title, const QString& artist, qint64 durMs)
{
    return !title.trimmed().isEmpty() && !artist.trimmed().isEmpty() && durMs >= 40000 && durMs <= 15 * 60000;
}

QString folder() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/lyrics"); }

// ---------- загрузка ----------

void Loader::setTrack(const QString& title, const QString& artist, qint64 durMs)
{
    // Длина приходит позже названия: пока её нет, ждём
    if (title == m_title && artist == m_artist && std::abs(durMs - m_durMs) < 3000)
        return;
    clear();
    m_title = title;
    m_artist = artist;
    m_durMs = durMs;
    if (const QString own = ownLrc(title, artist); !own.isEmpty())
    {
        load();                                          // сдвиг человека помним и для своего файла
        m_song.found = {own};
        m_song.pick = 0;
        m_song.searched = true;
        use();
        return;
    }
    if (load() && (!m_song.found.isEmpty() || QDateTime::currentSecsSinceEpoch() - m_song.at < NoneSec))
    {
        use();
        return;
    }
    if (wanted(title, artist, durMs))
        fetch(false);
}

void Loader::clear()
{
    ++m_serial;
    m_tries = 0;
    m_title.clear();
    m_artist.clear();
    m_durMs = 0;
    m_song = {};
    if (!m_lines.isEmpty())
    {
        m_lines.clear();
        emit changed();
    }
}

void Loader::use()
{
    m_lines = m_song.pick < m_song.found.size() ? parse(m_song.found[m_song.pick], m_durMs) : QList<Line>();
    emit changed();
}

void Loader::addShift(int ms)
{
    m_song.shift = std::clamp(m_song.shift + ms, -20000, 20000);
    save();
    emit changed();
}

void Loader::nextVariant()
{
    if (m_song.pick < m_song.found.size())
        ++m_song.pick;
    m_song.shift = 0;
    save();
    use();
    if (m_song.pick >= m_song.found.size() && !m_song.searched && wanted(m_title, m_artist, m_durMs))
        fetch(true);
}

void Loader::fetch(bool variants)
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const int serial = m_serial;
    if (PlayBox::active())                               // песочница в сеть не ходит
        return;
    if (now < m_holdUntil)
    {
        QTimer::singleShot((m_holdUntil - now + 1) * 1000, this, [this, serial, variants] {
            if (serial == m_serial)
                fetch(variants);
        });
        return;
    }
    const QPointer<Loader> self(this);
    std::thread([self, serial, variants, title = m_title, artist = m_artist, dur = m_durMs] {
        const Answer a = ask(title, artist, dur, variants);
        // Указатель проверяем только в главном потоке
        QMetaObject::invokeMethod(qApp, [self, serial, variants, a] {
            if (!self)
                return;
            if (a.waitSec > 0)
                self->m_holdUntil = QDateTime::currentSecsSinceEpoch() + a.waitSec;
            if (serial != self->m_serial)
                return;
            if (!a.ok)
            {
                if (++self->m_tries <= 3)
                    QTimer::singleShot(20000, self.data(), [self, serial, variants] {
                        if (self && serial == self->m_serial)
                            self->fetch(variants);
                    });
                return;
            }
            Song& s = self->m_song;
            for (const QString& f : a.found)
                if (!s.found.contains(f) && s.found.size() < MaxVariants)
                    s.found << f;
            s.searched = s.searched || variants || a.found.isEmpty();
            s.at = QDateTime::currentSecsSinceEpoch();
            self->save();
            self->use();
        }, Qt::QueuedConnection);
    }).detach();
}

Loader::Answer Loader::ask(const QString& title, const QString& artist, qint64 durMs, bool variants)
{
    Answer out;
    const int sec = int((durMs + 500) / 1000);
    const auto query = [](const char* path, const QList<QPair<QString, QString>>& items) {
        QString s = QLatin1String(path);
        for (qsizetype i = 0; i < items.size(); ++i)
            s += (i ? QLatin1Char('&') : QLatin1Char('?')) + items[i].first + QLatin1Char('=') + QString::fromLatin1(QUrl::toPercentEncoding(items[i].second));
        return s;
    };
    const auto worded = [](const QJsonObject& o) { return o[QStringLiteral("hasWordSync")].toBool() ? fromLyricsfile(o[QStringLiteral("lyricsfile")].toString()) : QString(); };
    QString exact;                                       // точный ответ, но без времени слов: ищем, нет ли с ним
    QByteArray body;
    if (!variants)
    {
        const int code = httpGet(query("/api/get", {{QStringLiteral("track_name"), title}, {QStringLiteral("artist_name"), artist}, {QStringLiteral("duration"), QString::number(sec)}}), body, &out.waitSec);
        if (code != 200 && code != 404)
            return out;
        if (code == 200)
        {
            const QJsonObject o = QJsonDocument::fromJson(body).object();
            if (const QString words = worded(o); !words.isEmpty())
            {
                out.ok = true;
                out.found << words;
                return out;
            }
            exact = o[QStringLiteral("syncedLyrics")].toString();
        }
        body.clear();
    }
    const int code = httpGet(query("/api/search", {{QStringLiteral("track_name"), cleanTitle(title)}, {QStringLiteral("artist_name"), cleanArtist(artist)}}), body, &out.waitSec);
    if (code != 200 && code != 404)
    {
        if (!exact.isEmpty())                            // строки уже есть, слова — не повод остаться без текста
        {
            out.ok = true;
            out.found << exact;
        }
        return out;
    }
    out.ok = true;
    // Сначала тексты со временем слов, потом точный ответ, дальше — ближе по длине; разница больше 3 с — другая запись, время строк не совпадёт
    QList<QPair<double, QString>> fit;
    if (!exact.isEmpty())
        fit.append({-1, exact});
    for (const QJsonValue& v : QJsonDocument::fromJson(body).array())
    {
        const QJsonObject o = v.toObject();
        const QString lrc = o[QStringLiteral("syncedLyrics")].toString();
        const double off = std::abs(o[QStringLiteral("duration")].toDouble() - durMs / 1000.0);
        if (const QString words = off <= 1.5 ? worded(o) : QString(); !words.isEmpty())
            fit.append({off - 10, words});
        else if (!lrc.isEmpty() && off <= 3)
            fit.append({off, lrc});
    }
    // Под нашим исполнителем времени нет: у сайта та же песня бывает записана под именем латиницей
    if (fit.isEmpty())
    {
        QString plain;
        for (const QJsonValue& v : QJsonDocument::fromJson(body).array())
            if (plain.isEmpty() && std::abs(v[QStringLiteral("duration")].toDouble() - durMs / 1000.0) <= 3)
                plain = v[QStringLiteral("plainLyrics")].toString();
        QByteArray more;
        int wait = 0;
        const int again = httpGet(query("/api/search", {{QStringLiteral("track_name"), cleanTitle(title)}}), more, &wait);
        if (again != 200 && again != 404) // не ответил — «текста нет» на неделю не запоминаем
        {
            out.ok = false;
            out.waitSec = wait;
            return out;
        }
        for (const QJsonValue& v : QJsonDocument::fromJson(more).array())
        {
            const QJsonObject o = v.toObject();
            const QString lrc = o[QStringLiteral("syncedLyrics")].toString(), words = worded(o);
            const double off = std::abs(o[QStringLiteral("duration")].toDouble() - durMs / 1000.0);
            if (!lrc.isEmpty() && sameSong(title, artist, o[QStringLiteral("trackName")].toString(), o[QStringLiteral("artistName")].toString(), off, plain, lrc))
                fit.append({words.isEmpty() ? off : off - 10, words.isEmpty() ? lrc : words});
        }
    }
    std::stable_sort(fit.begin(), fit.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& f : std::as_const(fit))
        if (!out.found.contains(f.second) && out.found.size() < MaxVariants)
            out.found << f.second;
    return out;
}

// ---------- кэш ----------

QString Loader::cacheFile() const
{
    const QByteArray key = (m_artist + QLatin1Char('\n') + m_title + QLatin1Char('\n') + QString::number(m_durMs / 5000)).toCaseFolded().toUtf8();
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/lyrics/")
           + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".json");
}

bool Loader::load()
{
    QFile f(cacheFile());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.isEmpty())
        return false;
    for (const QJsonValue& v : o[QStringLiteral("found")].toArray())
        m_song.found << v.toString();
    m_song.pick = std::max(0, o[QStringLiteral("pick")].toInt());
    m_song.shift = std::clamp(o[QStringLiteral("shift")].toInt(), -20000, 20000);
    m_song.at = qint64(o[QStringLiteral("at")].toDouble());
    m_song.searched = o[QStringLiteral("searched")].toBool();
    // Запомнено до того, как мы узнали про время слов: спросить заново. Выбранный человеком вариант не трогаем
    if (o[QStringLiteral("v")].toInt() < 2 && m_song.pick == 0)
    {
        m_song.found.clear();
        m_song.searched = false;
        m_song.at = 0;
    }
    // «Текста нет» запомнено до поиска по другому написанию имени — спросить ещё раз
    if (o[QStringLiteral("v")].toInt() < 3 && m_song.found.isEmpty())
        m_song.at = 0;
    return true;
}

void Loader::save() const
{
    if (m_title.isEmpty() || PlayBox::active())
        return;
    const QString path = cacheFile();
    QDir dir = QFileInfo(path).dir();
    if (!dir.mkpath(QStringLiteral(".")))
        return;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("found"), QJsonArray::fromStringList(m_song.found)}, {QStringLiteral("pick"), m_song.pick}, {QStringLiteral("shift"), m_song.shift},
                                      {QStringLiteral("at"), double(m_song.at)}, {QStringLiteral("searched"), m_song.searched}, {QStringLiteral("v"), 3}})
                .toJson(QJsonDocument::Compact));
    f.commit();
    const QFileInfoList all = dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Time);
    for (qsizetype i = KeepFiles; i < all.size(); ++i)
        QFile::remove(all[i].filePath());
}

QStringList selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("текст песни: ") + QString::fromUtf8(what);
    };
    {
        const QString t = QStringLiteral("Бог войны"), ru = QStringLiteral("Хаски"), en = QStringLiteral("Husky");
        const QString plain = QStringLiteral("раз два три четыре пять шесть семь восемь девять десять"), lrc = QStringLiteral("[00:01.00]Раз, два, три\n[00:02.00]четыре пять шесть");
        check(sameSong(t, ru, t, en, 0.4, {}, lrc) && sameSong(t, ru, t, en, 0.4, plain, lrc), "имя латиницей — та же песня");
        check(!sameSong(t, ru, t, QStringLiteral("Кто-то"), 0.4, {}, lrc) && !sameSong(t, ru, t, en, 5, {}, lrc)
                  && !sameSong(t, ru, QStringLiteral("Другая"), en, 0, {}, lrc) && !sameSong(t, ru, t, en, 0, plain, QStringLiteral("[00:01.00]совсем не то")),
              "чужая песня с тем же названием не берётся");
    }
    const QList<Line> a = parse(QStringLiteral("[ar:Кто-то]\n[00:10.50]Раз два три\n[00:14.00]\n[00:20.00]Четыре\n[00:21]\n[00:22.5]Пять\n"), 60000);
    check(a.size() == 4 && a[0].at == 10500 && a[1].text.isEmpty() && a[2].text == QStringLiteral("Четыре") && a[3].at == 22500, "разбор строк, короткая пауза убрана");
    if (a.size() == 4)
    {
        const QList<Word>& w = a[0].words;
        check(w.size() == 3 && w[0].at == 10500 && w[0].till == w[1].at && w[2].till <= 14000 && w[2].at > w[1].at, "слова делят время строки");
    }
    check(lineAt(a, 0) == -1 && lineAt(a, 10500) == 0 && lineAt(a, 15000) == 1 && lineAt(a, 99000) == 3, "строка по времени");
    const QList<Line> b = parse(QStringLiteral("[00:05.00][00:30.00]Припев тут\n[offset:+1000]"), 60000);
    check(b.size() == 2 && b[0].at == 4000 && b[1].at == 29000, "повтор строки и сдвиг из файла");
    const QList<Line> c = parse(QStringLiteral("[00:05.00]<00:05.00>Hello <00:06.00>big <00:07.50>world<00:08.00>"), 60000);
    check(c.size() == 1 && c[0].text == QLatin1String("Hello big world") && c[0].words.size() == 3 && c[0].words[1].at == 6000 && c[0].words[2].till == 8000, "время по словам");
    check(c.size() == 1 && c[0].exact && !a.isEmpty() && !a[0].exact, "отмеченное время слов отличаем от догадки");
    const QString yaml = QStringLiteral("version: \'1.0\'\nmetadata:\n  title: x\nlines:\n- text: It\'s за рік\n  start_ms: 5000\n  end_ms: 7000\n  words:\n  - text: \'It\'\'s \'\n    start_ms: 5000\n"
                                        "  - text: \"за \"\n    start_ms: 5600\n  - text: рік\n    start_ms: 6100\n- text: \'Так: да\'\n  start_ms: 12000\nplain: |-\n  text: лишнее\n");
    const QList<Line> y = parse(fromLyricsfile(yaml), 60000);
    check(y.size() == 3 && y[0].exact && y[0].text == QStringLiteral("It\'s за рік") && y[0].words[1].at == 5600 && y[0].words[2].till == 7000 && y[1].text.isEmpty() && y[1].at == 7000
              && !y[2].exact && y[2].text == QStringLiteral("Так: да") && y[2].at == 12000, "lyricsfile: время слов, кавычки, проигрыш");
    check(fromLyricsfile(QStringLiteral("lines:\n- text: a b\n  start_ms: 100\n")).isEmpty() && fromLyricsfile(QString()).isEmpty(), "lyricsfile без времени слов");
    const QList<Line> d = parse(QStringLiteral("[00:05.00]夜に駆ける"), 60000);
    check(d.size() == 1 && d[0].words.size() == 5 && !d[0].words[1].gap && d[0].text == QStringLiteral("夜に駆ける"), "иероглифы без пробелов");
    check(parse(QStringLiteral("просто текст\nбез времени"), 60000).isEmpty() && parse(QString(), 0).isEmpty(), "без времени — нет строк");
    check(cleanTitle(QStringLiteral("Song (Official Video)")) == QLatin1String("Song") && cleanTitle(QStringLiteral("Song - Remastered 2011")) == QLatin1String("Song")
              && cleanTitle(QStringLiteral("Song (Part II)")) == QLatin1String("Song (Part II)") && cleanArtist(QStringLiteral("Queen - Topic")) == QLatin1String("Queen"), "лишнее в названии");
    check(wanted(QStringLiteral("a"), QStringLiteral("b"), 200000) && !wanted(QStringLiteral("a"), QString(), 200000) && !wanted(QStringLiteral("a"), QStringLiteral("b"), 0)
              && !wanted(QStringLiteral("a"), QStringLiteral("b"), 3600000), "ролики и фильмы в сеть не уходят");
    return bad;
}
}
