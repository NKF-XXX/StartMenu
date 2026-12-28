#include "WaitLogic.h"
#include "Lang.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <functional>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

// ---------- загрузки ----------

namespace
{
    constexpr const char* PartExt[] = {".crdownload", ".part", ".opdownload", ".partial"};
    constexpr DWORD ShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

    // Размер берём у открытого файла: в списке папки Windows обновляет его только после закрытия
    bool fileInfo(HANDLE h, quint64& id, qint64& size)
    {
        BY_HANDLE_FILE_INFORMATION bi = {};
        if (!GetFileInformationByHandle(h, &bi) || (bi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            return false;
        id = (quint64(bi.nFileIndexHigh) << 32) | bi.nFileIndexLow;
        size = static_cast<qint64>((quint64(bi.nFileSizeHigh) << 32) | bi.nFileSizeLow);
        return true;
    }

    QString pathOf(HANDLE h)
    {
        std::wstring buf(1024, L'\0');
        DWORD n = GetFinalPathNameByHandleW(h, buf.data(), static_cast<DWORD>(buf.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n >= buf.size())
        {
            buf.resize(n + 1);
            n = GetFinalPathNameByHandleW(h, buf.data(), static_cast<DWORD>(buf.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        }
        QString s = QString::fromWCharArray(buf.data(), static_cast<int>(qMin<size_t>(n, buf.size())));
        if (s.startsWith(QLatin1String("\\\\?\\")))
            s.remove(0, 4);
        return QDir::fromNativeSeparators(s);
    }
}

bool Downloads::isPart(const QString& path)
{
    for (const char* e : PartExt)
        if (path.endsWith(QLatin1String(e), Qt::CaseInsensitive))
            return true;
    return false;
}

QString Downloads::cleanName(const QString& fileName, const QStringList& siblings)
{
    QString s = fileName;
    for (const char* e : PartExt)
        if (s.endsWith(QLatin1String(e), Qt::CaseInsensitive))
        {
            s.chop(static_cast<int>(qstrlen(e)));
            break;
        }
    static const QRegularExpression temp(QStringLiteral("^\\D+ \\d+$")); // «Unconfirmed 123456»: Chrome ещё не дал имени
    if (fileName.endsWith(QLatin1String(".crdownload"), Qt::CaseInsensitive) && !s.contains(QLatin1Char('.')) && temp.match(s).hasMatch())
        return {};
    static const QRegularExpression fox(QStringLiteral("^(.+)\\.[A-Za-z0-9_-]{8}(\\.[^.]+)?$"));
    if (const auto m = fox.match(s); m.hasMatch())
        if (const QString plain = m.captured(1) + m.captured(2); siblings.contains(plain, Qt::CaseInsensitive))
            return plain;
    return s;
}

QString Downloads::folder()
{
    if (const QString test = qEnvironmentVariable("STARTMENU_DOWNLOADS"); !test.isEmpty()) // для проверок
        return QDir::fromNativeSeparators(test);
    QString out;
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p)) && p) // папку могли перенести на другой диск
        out = QDir::fromNativeSeparators(QString::fromWCharArray(p));
    CoTaskMemFree(p);
    return out;
}

Downloads::Scan Downloads::scan(const QString& dir, const QList<quint64>& known)
{
    Scan out;
    QStringList filters;
    for (const char* e : PartExt)
        filters << QLatin1Char('*') + QLatin1String(e);
    const QDir d(dir);
    QStringList siblings; // весь список папки нужен только Firefox
    for (const QString& name : d.entryList(filters, QDir::Files | QDir::Hidden))
    {
        if (siblings.isEmpty() && name.endsWith(QLatin1String(".part"), Qt::CaseInsensitive))
            siblings = d.entryList(QDir::Files | QDir::Hidden);
        File f;
        f.path = d.filePath(name);
        f.name = cleanName(name, siblings);
        const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(f.path).utf16()), FILE_READ_ATTRIBUTES, ShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        if (fileInfo(h, f.id, f.size))
            out.parts.append(f);
        CloseHandle(h);
    }
    QList<quint64> lost;
    for (const quint64 id : known)
        if (std::none_of(out.parts.cbegin(), out.parts.cend(), [id](const File& f) { return f.id == id; }))
            lost.append(id);
    if (lost.isEmpty())
        return out;
    const HANDLE root = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(dir).utf16()), FILE_READ_ATTRIBUTES, ShareAll, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (root == INVALID_HANDLE_VALUE)
        return out;
    for (const quint64 id : std::as_const(lost)) // тот же файл под новым именем, хоть и в другой папке этого диска
    {
        FILE_ID_DESCRIPTOR fd = {};
        fd.dwSize = sizeof(fd);
        fd.Type = FileIdType;
        fd.FileId.QuadPart = static_cast<LONGLONG>(id);
        const HANDLE h = OpenFileById(root, &fd, FILE_READ_ATTRIBUTES, ShareAll, nullptr, 0);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        File f;
        if (fileInfo(h, f.id, f.size) && f.id == id)
        {
            f.path = pathOf(h);
            // $Extend/$Deleted — удалён, но его ещё держит антивирус: это отменённая загрузка, а не готовый файл
            if (!f.path.isEmpty() && !f.path.contains(QLatin1String("/$Recycle.Bin/"), Qt::CaseInsensitive)
                && !f.path.contains(QLatin1String("/$Extend/"), Qt::CaseInsensitive))
                out.moved.insert(id, f);
        }
        CloseHandle(h);
    }
    CloseHandle(root);
    return out;
}

QList<Downloads::Finish> Downloads::Tracker::update(const Scan& s, qint64 now)
{
    QList<Finish> out;
    QHash<quint64, Item> next;
    for (const File& f : s.parts)
    {
        Item it = m_files.value(f.id);
        const bool isNew = !m_files.contains(f.id);
        if (isNew)
        {
            it.fresh = m_primed;
            it.start = now;
        }
        if (isNew ? it.fresh && f.size > 0 : f.size > it.file.size)
        {
            if (!it.fresh && it.grewAt == 0)
                it.start = now;
            it.grewAt = now;
        }
        it.file = f;
        it.marks.append({now, f.size});
        while (it.marks.size() > 2 && now - it.marks[1].first >= SpeedMs)
            it.marks.removeFirst();
        next.insert(f.id, it);
    }
    for (auto it = m_files.cbegin(); it != m_files.cend(); ++it)
    {
        if (next.contains(it.key()))
            continue;
        const auto f = s.moved.constFind(it.key());
        // Росла при нас, шла заметное время и теперь лежит под обычным именем — скачана. Остальное — отмена
        if (f != s.moved.cend() && !isPart(f->path) && f->size > 0 && f->size >= it->file.size && it->grewAt > 0 && now - it->start >= MinShowMs)
            out.append({f->path, f->size, now});
    }
    m_files = next;
    m_primed = true;
    return out;
}

Downloads::View Downloads::Tracker::view(qint64 now) const
{
    View v;
    const Item* best = nullptr;
    for (const Item& it : m_files)
    {
        if (it.grewAt == 0 || now - it.grewAt > StallMs || now - it.start < MinShowMs)
            continue;
        ++v.count;
        if (!best || it.start < best->start || (it.start == best->start && it.file.path < best->file.path))
            best = &it;
        const qint64 dt = it.marks.last().first - it.marks.first().first;
        if (dt > 0)
            v.speed += qMax<qint64>(0, it.marks.last().second - it.marks.first().second) * 1000 / dt;
        v.size += it.file.size;
    }
    if (best)
    {
        v.on = true;
        v.path = best->file.path;
        v.name = best->file.name;
    }
    return v;
}

int Downloads::Tracker::nextPollMs(qint64 now) const
{
    if (m_files.isEmpty())
        return 0;
    const bool live = std::any_of(m_files.cbegin(), m_files.cend(), [now](const Item& it) { return now - qMax(it.grewAt, it.fresh ? it.start : 0) < StallMs; });
    return live ? 1000 : 5000; // на паузе: вдруг продолжат
}

QString Downloads::sizeText(qint64 b)
{
    const QLocale lc = Lang::locale();
    const double mb = b / 1048576.0;
    if (mb < 1)
        return TXT("%1 КБ").arg(lc.toString(qMax(1.0, b / 1024.0), 'f', 0));
    if (mb < 1000)
        return TXT("%1 МБ").arg(lc.toString(mb, 'f', mb < 10 ? 1 : 0));
    return TXT("%1 ГБ").arg(lc.toString(mb / 1024.0, 'f', 1));
}

QString Downloads::speedText(qint64 b)
{
    const QLocale lc = Lang::locale();
    const double mb = b / 1048576.0;
    return mb < 1 ? TXT("%1 КБ/с").arg(lc.toString(b / 1024.0, 'f', 0)) : TXT("%1 МБ/с").arg(lc.toString(mb, 'f', mb < 10 ? 1 : 0));
}

// ---------- таймер ----------

QString TimerFile::path()
{
    if (const QString test = qEnvironmentVariable("STARTMENU_TIMER_FILE"); !test.isEmpty()) // для проверок
        return QDir::fromNativeSeparators(test);
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/timer.json");
}

TimerFile::Run TimerFile::parse(const QJsonObject& o, qint64 now)
{
    Run best, wait;
    for (const char* k : {"pomo", "timer"})
    {
        const QJsonObject j = o.value(QLatin1String(k)).toObject();
        const double end = j.value(QLatin1String("endWall")).toDouble(), total = j.value(QLatin1String("total")).toDouble();
        if (!(total > 0 && total < 1e11))
            continue;
        if (!j.value(QLatin1String("running")).toBool())
        {
            // Остаток равен длительности — таймер просто не запускали
            const double rest = j.value(QLatin1String("left")).toDouble();
            if (rest >= 1 && rest < total && (wait.rest == 0 || rest < wait.rest))
                wait = {0, static_cast<qint64>(total), static_cast<qint64>(rest), QLatin1String(k)};
            continue;
        }
        if (!(end > 0 && end < 1e15))
            continue;
        const Run r{static_cast<qint64>(end), static_cast<qint64>(total), 0, QLatin1String(k)};
        if (r.on(now) && (best.end == 0 || r.end < best.end))
            best = r;
    }
    return best.end > 0 ? best : wait;
}

bool TimerFile::change(QJsonObject& o, const QString& key, Act act, qint64 now)
{
    QJsonObject j = o.value(key).toObject();
    const bool running = j.value(QLatin1String("running")).toBool();
    const double total = j.value(QLatin1String("total")).toDouble();
    const double rest = running ? j.value(QLatin1String("endWall")).toDouble() - double(now) : j.value(QLatin1String("left")).toDouble();
    if (!(total > 0) || !(rest > 0) || (act == Act::Pause && !running) || (act == Act::Resume && running))
        return false;
    j.insert(QLatin1String("running"), act == Act::Resume);
    j.insert(QLatin1String("left"), act == Act::Reset ? total : qMin(rest, total));
    if (act == Act::Resume)
        j.insert(QLatin1String("endWall"), double(now) + qMin(rest, total));
    o.insert(key, j);
    return true;
}

QString TimerFile::listPath()
{
    return QFileInfo(path()).absolutePath() + QStringLiteral("/timers.json");
}

static QByteArray readShared(const QString& path);

// Правка списка под замком: пишут панель и ключ --timer
static bool editRoot(const std::function<bool(QJsonObject&)>& op)
{
    const QString file = TimerFile::listPath();
    QDir().mkpath(QFileInfo(file).absolutePath());
    QLockFile lock(file + QStringLiteral(".lock"));
    lock.setStaleLockTime(5000);
    if (!lock.tryLock(1000))
        return false;
    QJsonObject root = QJsonDocument::fromJson(readShared(file)).object();
    if (!op(root))
        return false;
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    return f.commit();
}

static bool editList(const std::function<bool(QJsonArray&)>& op)
{
    return editRoot([&op](QJsonObject& root) {
        QJsonArray list = root.value(QLatin1String("timers")).toArray();
        if (!op(list))
            return false;
        root.insert(QLatin1String("timers"), list);
        return true;
    });
}

int TimerFile::freeColor(const QJsonArray& list)
{
    for (int c = 0; c < Colors; ++c)
        if (std::none_of(list.begin(), list.end(), [c](const QJsonValue& v) { return v.toObject().value(QLatin1String("color")).toInt() == c; }))
            return c;
    return static_cast<int>(list.size()) % Colors;
}

bool TimerFile::setColor(const QString& key, int color)
{
    return editList([&](QJsonArray& list) {
        for (int i = 0; i < list.size(); ++i)
            if (QJsonObject o = list[i].toObject(); o.value(QLatin1String("id")).toString() == key.mid(1))
            {
                o.insert(QLatin1String("color"), qBound(0, color, Colors - 1));
                list[i] = o;
                return true;
            }
        return false;
    });
}

static bool editOne(const QString& key, const std::function<bool(QJsonObject&)>& op)
{
    return key.startsWith(QLatin1Char('#')) && editList([&](QJsonArray& list) {
        for (int i = 0; i < list.size(); ++i)
            if (QJsonObject o = list[i].toObject(); o.value(QLatin1String("id")).toString() == key.mid(1))
            {
                if (!op(o))
                    return false;
                list[i] = o;
                return true;
            }
        return false;
    });
}

bool TimerFile::setName(const QString& key, const QString& name)
{
    return editOne(key, [&](QJsonObject& o) {
        o.insert(QLatin1String("name"), name.simplified().left(40));
        return true;
    });
}

bool TimerFile::shift(const QString& key, qint64 ms)
{
    return editOne(key, [&](QJsonObject& o) {
        const bool running = o.value(QLatin1String("running")).toBool();
        const double now = double(QDateTime::currentMSecsSinceEpoch());
        const double was = running ? o.value(QLatin1String("endWall")).toDouble() - now : o.value(QLatin1String("left")).toDouble();
        const double rest = was + double(ms);
        const double total = qMax(o.value(QLatin1String("total")).toDouble() + double(ms), rest);
        if (was <= 0 || rest < 1000 || total > 24 * 3600000.0)
            return false;
        o.insert(QLatin1String("left"), rest);
        o.insert(QLatin1String("total"), total);
        if (running)
            o.insert(QLatin1String("endWall"), now + rest);
        return true;
    });
}

bool TimerFile::add(const QString& name, qint64 ms, int color)
{
    if (ms < 1000 || ms > 24 * 3600000LL)
        return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString title = name.simplified().left(40);
    return editRoot([&](QJsonObject& root) {
        QJsonArray list = root.value(QLatin1String("timers")).toArray();
        if (list.size() >= 20)
            return false;
        if (color < 0 || color >= Colors)
            color = freeColor(list);
        list.append(QJsonObject{{QLatin1String("color"), color}, {QLatin1String("id"), QUuid::createUuid().toString(QUuid::Id128).left(8)}, {QLatin1String("name"), title}, {QLatin1String("running"), true},
                                {QLatin1String("endWall"), double(now + ms)}, {QLatin1String("left"), double(ms)}, {QLatin1String("total"), double(ms)}});
        root.insert(QLatin1String("timers"), list);
        const qint64 min = ms / 60000;
        if (!title.isEmpty() || !(ms % 60000 == 0 && (min == 5 || min == 10 || min == 25 || min == 45))) // голые 5/10/25/45 и так кнопками
        {
            QJsonArray rec{QJsonObject{{QLatin1String("name"), title}, {QLatin1String("ms"), double(ms)}}};
            for (const QJsonValue& v : root.value(QLatin1String("recent")).toArray())
                if (const QJsonObject o = v.toObject(); rec.size() < MaxRecent && !(o.value(QLatin1String("name")).toString() == title && (!title.isEmpty() || o.value(QLatin1String("ms")).toDouble() == double(ms))))
                    rec.append(o);
            root.insert(QLatin1String("recent"), rec);
        }
        return true;
    });
}

QList<TimerFile::Recent> TimerFile::recent()
{
    QList<Recent> out;
    for (const QJsonValue& v : QJsonDocument::fromJson(readShared(listPath())).object().value(QLatin1String("recent")).toArray())
    {
        const QJsonObject o = v.toObject();
        const double ms = o.value(QLatin1String("ms")).toDouble();
        if (ms >= 1000 && ms <= 24 * 3600000.0 && out.size() < MaxRecent)
            out.append({o.value(QLatin1String("name")).toString().left(40), static_cast<qint64>(ms)});
    }
    return out;
}

bool TimerFile::setRecent(const QList<Recent>& list)
{
    return editRoot([&](QJsonObject& root) {
        QJsonArray rec;
        for (const Recent& r : list.first(qMin<qsizetype>(list.size(), MaxRecent)))
            rec.append(QJsonObject{{QLatin1String("name"), r.name}, {QLatin1String("ms"), double(r.ms)}});
        root.insert(QLatin1String("recent"), rec);
        return true;
    });
}

TimerFile::Parsed TimerFile::parseText(const QString& text, bool needWord)
{
    QString s = text.simplified();
    static const QRegularExpression word(QStringLiteral("^(таймер|timer|%1)(?=\\s|$)\\s*").arg(QRegularExpression::escape(TXT("Таймер"))),
                                         QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    const QRegularExpressionMatch w = word.match(s);
    if (needWord && !w.hasMatch())
        return {};
    s = s.mid(w.capturedLength());
    const auto fits = [](qint64 ms) { return ms >= 1000 && ms <= 24 * 3600000LL; };
    // «21:40», «1:02:05» и «21 мин 40 сек» — тоже отдельным словом в начале или в конце
    {
        constexpr auto opt = QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption;
        static const QString clock = QStringLiteral("(\\d{1,4}):([0-5]\\d)(?::([0-5]\\d))?");
        static const QString units = QStringLiteral("(?:(\\d{1,2})\\s?(?:часов|часа|час|ч|hours?|h)\\.?\\s?)?(?:(\\d{1,4})\\s?(?:минут[аы]?|мин|м|min|m)\\.?\\s?)?"
                                                    "(?:(\\d{1,4})\\s?(?:секунд[аы]?|сек|с|sec|s)\\.?)?");
        static const QRegularExpression forms[] = {QRegularExpression(QStringLiteral("^%1(?=\\s|$)").arg(clock), opt), QRegularExpression(QStringLiteral("(?:^|\\s)%1$").arg(clock), opt),
                                                   QRegularExpression(QStringLiteral("^%1(?=\\s|$)").arg(units), opt), QRegularExpression(QStringLiteral("(?:^|\\s)%1$").arg(units), opt)};
        for (int i = 0; i < 4; ++i)
        {
            const QRegularExpressionMatch c = forms[i].match(s);
            const bool has[3] = {!c.captured(1).isEmpty(), !c.captured(2).isEmpty(), !c.captured(3).isEmpty()};
            if (!c.hasMatch() || has[0] + has[1] + has[2] < 2) // одну единицу разберём ниже: там бывают дроби
                continue;
            const qint64 a = c.captured(1).toInt(), b = c.captured(2).toInt(), d = c.captured(3).toInt();
            const qint64 ms = (i < 2 && !has[2] ? a * 60 + b : a * 3600 + b * 60 + d) * 1000;
            if (!fits(ms))
                return {};
            return {ms, s.remove(c.capturedStart(), c.capturedLength()).simplified().left(40)};
        }
    }
    // Число отдельным словом в начале или в конце, единица слитно или через пробел; без единицы — минуты
    static const QString num = QStringLiteral("(\\d{1,4}(?:[.,]\\d{1,2})?)\\s?(минут[аы]?|мин|м|min|m|часов|часа|час|ч|hours?|h|секунд[аы]?|сек|с|sec|s)?\\.?");
    static const QRegularExpression head(QStringLiteral("^%1(?=\\s|$)").arg(num), QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression tail(QStringLiteral("(?:^|\\s)%1$").arg(num), QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    QRegularExpressionMatch m = head.match(s);
    if (!m.hasMatch())
        m = tail.match(s);
    if (!m.hasMatch())
        return {};
    const QString unit = m.captured(2).toLower();
    const double k = unit.startsWith(QStringLiteral("ч")) || unit.startsWith(QLatin1Char('h')) ? 3600000 : unit.startsWith(QStringLiteral("с")) || unit.startsWith(QLatin1Char('s')) ? 1000 : 60000;
    const qint64 ms = qRound64(m.captured(1).replace(QLatin1Char(','), QLatin1Char('.')).toDouble() * k);
    if (!fits(ms))
        return {};
    return {ms, s.remove(m.capturedStart(), m.capturedLength()).simplified().left(40)};
}

qint64 TimerFile::parseTime(const QString& text)
{
    // На цифровой клавиатуре двоеточия нет: пробел, точка и запятая перед двумя цифрами значат то же самое
    static const QRegularExpression sep(QStringLiteral("(?<=\\d)[ .,](?=\\d{2}(?!\\d))"));
    const Parsed t = parseText(text.simplified().replace(sep, QStringLiteral(":")), false);
    return t.name.isEmpty() ? t.ms : 0;
}

int TimerFile::pullMinutes(qreal px)
{
    // Первые 12 пикселей — «передумал»; до 10 минут по одной, до часа по пять, дальше по четверть часа
    px = qAbs(px) - 12;
    if (px < 0)
        return 0;
    if (px < 120)
        return qMin(10, static_cast<int>(px / 12) + 1);
    if (px < 420)
        return 10 + 5 * static_cast<int>((px - 120) / 30 + 1);
    return qMin(240, 60 + 15 * static_cast<int>((px - 420) / 30 + 1));
}

QList<TimerFile::Run> TimerFile::parseList(const QJsonArray& list, qint64 now)
{
    QList<Run> out;
    for (const QJsonValue& v : list)
    {
        const QJsonObject o = v.toObject();
        Run r = parse({{QLatin1String("timer"), o}}, now);
        if (!r.on(now) && !r.paused())
            continue;
        r.key = QLatin1Char('#') + o.value(QLatin1String("id")).toString();
        r.name = o.value(QLatin1String("name")).toString().left(40);
        r.color = qBound(0, o.value(QLatin1String("color")).toInt(), Colors - 1);
        out.append(r);
    }
    return out;
}

QList<TimerFile::Run> TimerFile::readAll()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<Run> out = parseList(QJsonDocument::fromJson(readShared(listPath())).object().value(QLatin1String("timers")).toArray(), now);
    if (const Run w = read(); w.on(now) || w.paused())
        out.prepend(w);
    return out;
}

QList<TimerFile::Run> TimerFile::takeFinished(qint64 now)
{
    QList<Run> out;
    const auto over = [now](const QJsonObject& o) { return o.value(QLatin1String("running")).toBool() && o.value(QLatin1String("endWall")).toDouble() <= double(now); };
    const QJsonArray seen = QJsonDocument::fromJson(readShared(listPath())).object().value(QLatin1String("timers")).toArray();
    if (std::none_of(seen.begin(), seen.end(), [&](const QJsonValue& v) { return over(v.toObject()); }))
        return out;
    const bool ok = editList([&](QJsonArray& list) {
        for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i)
            if (const QJsonObject o = list[i].toObject(); over(o))
            {
                Run r;
                r.end = static_cast<qint64>(o.value(QLatin1String("endWall")).toDouble());
                r.key = o.value(QLatin1String("id")).toString();
                r.name = o.value(QLatin1String("name")).toString().left(40);
                out.prepend(r);
                list.removeAt(i);
            }
        return true;
    });
    return ok ? out : QList<Run>();
}

qreal TimerFile::sweep(qint64 ms)
{
    const qreal t = qBound(0.0, static_cast<qreal>(ms) / SweepMs, 1.0);
    return 1 - (1 - t) * (1 - t) * (1 - t);
}

qreal TimerFile::pulse(qint64 ms, bool fade)
{
    if (ms <= SweepMs)
        return 1;
    const qreal wave = 0.775 + 0.225 * std::cos((ms - SweepMs) / 1400.0 * 2 * M_PI);
    return fade ? wave * qBound(0.0, static_cast<qreal>(OverMs - ms) / OverFadeMs, 1.0) : wave;
}

namespace
{
struct HopStep { qint64 at; int air, land; qreal up, squash; };
constexpr HopStep HopSteps[] = {{TimerFile::SweepMs, 300, 100, 3.5, 0.05}, {TimerFile::SweepMs + 400, 210, 110, 1.8, 0.03}, {7000, 260, 110, 2.5, 0.04}};
}

TimerFile::Hop TimerFile::hop(qint64 ms)
{
    for (const HopStep& h : HopSteps)
    {
        const qint64 t = ms - h.at;
        if (t < 0 || t >= h.air + h.land)
            continue;
        if (t < h.air)
        {
            const qreal x = static_cast<qreal>(t) / h.air;
            return {h.up * 4 * x * (1 - x), 0};
        }
        return {0, h.squash * std::sin(M_PI * static_cast<qreal>(t - h.air) / h.land)};
    }
    return {};
}

bool TimerFile::hopping(qint64 ms)
{
    return std::any_of(std::begin(HopSteps), std::end(HopSteps), [ms](const HopStep& h) { return ms >= h.at - 20 && ms < h.at + h.air + h.land + 40; });
}

QList<TimerFile::Run> TimerFile::keepOver(const QList<Run>& was, QList<Run> now)
{
    for (int i = 0; i < was.size(); ++i)
        if (was[i].over() && std::none_of(now.cbegin(), now.cend(), [&](const Run& r) { return r.key == was[i].key; }))
            now.insert(qMin<qsizetype>(i, now.size()), was[i]);
    return now;
}

int TimerFile::runCommand(const QStringList& args)
{
    bool ok = false;
    const double min = args.value(0).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
    return ok && add(QStringList(args.mid(1)).join(QLatin1Char(' ')), qRound64(min * 60000)) ? 0 : 1;
}

bool TimerFile::apply(const QString& key, Act act)
{
    if (key.startsWith(QLatin1Char('#')))
        return editList([&](QJsonArray& list) {
            for (int i = 0; i < list.size(); ++i)
                if (list[i].toObject().value(QLatin1String("id")).toString() == key.mid(1))
                {
                    if (act == Act::Reset)
                    {
                        list.removeAt(i);
                        return true;
                    }
                    QJsonObject o{{key, list[i]}};
                    if (!change(o, key, act, QDateTime::currentMSecsSinceEpoch()))
                        return false;
                    list[i] = o.value(key);
                    return true;
                }
            return false;
        });
    QJsonObject o = QJsonDocument::fromJson(readRaw()).object();
    if (!change(o, key, act, QDateTime::currentMSecsSinceEpoch()))
        return false;
    QSaveFile f(path());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    return f.commit();
}

QByteArray TimerFile::readRaw()
{
    return readShared(path());
}

static QByteArray readShared(const QString& path)
{
    // QFile не разрешает заменять открытый файл, и меню не смогло бы сохранить таймер
    const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), GENERIC_READ, ShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return {};
    QByteArray data(65536, Qt::Uninitialized);
    DWORD got = 0;
    const bool ok = ReadFile(h, data.data(), static_cast<DWORD>(data.size()), &got, nullptr) != FALSE;
    CloseHandle(h);
    data.resize(ok ? static_cast<qsizetype>(got) : 0);
    return data;
}

TimerFile::Run TimerFile::read()
{
    return parse(QJsonDocument::fromJson(readRaw()).object(), QDateTime::currentMSecsSinceEpoch());
}

QString TimerFile::left(qint64 ms)
{
    const qint64 s = qMax<qint64>(0, (ms + 999) / 1000);
    const QLatin1Char z('0');
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, z).arg(s % 60, 2, 10, z) : QStringLiteral("%1:%2").arg(s / 60, 2, 10, z).arg(s % 60, 2, 10, z);
}

int TimerFile::tickMs(qint64 total, qreal widthPx)
{
    return widthPx > 0 ? static_cast<int>(qBound(10.0, total / widthPx / 2, 1000.0)) : 1000;
}

// ---------- «Ждёт вас» ----------

void PanelWait::add(QList<Item>& list, const Item& it)
{
    list.removeIf([&it](const Item& o) { return o.key == it.key; });
    list.prepend(it);
    while (list.size() > MaxKeep)
        list.removeLast();
}

PanelWait::Drop PanelWait::drop(qint64 ms, const QRectF& from, const QPointF& to, bool lit, qreal arc, int fold, int fly)
{
    constexpr qreal Ball = 14;
    const auto smooth = [](qreal x) { return x * x * (3 - 2 * x); };
    Drop d;
    if (ms < fold)
    {
        const qreal x = qBound(0.0, static_cast<qreal>(ms) / fold, 1.0), k = smooth(x);
        d.c = from.center();
        d.w = from.width() + (Ball - from.width()) * k;
        d.h = from.height() + (Ball - from.height()) * k;
        d.alpha = lit ? 0.82 - 0.2 * k : 0.62 * qMin(1.0, x * 2);
        d.text = lit ? qMax(0.0, 1 - x * 2.5) : 0;
        return d;
    }
    const qreal x = qBound(0.0, static_cast<qreal>(ms - fold) / (fly - fold), 1.0), k = smooth(x);
    const QPointF way = to - from.center();
    const qreal speed = 4 * x * (1 - x);
    d.c = from.center() + way * k - QPointF(0, arc * std::sin(M_PI * k));
    d.tail = speed;
    const qreal in = 1 - 0.6 * qBound(0.0, (x - 0.86) / 0.14, 1.0); // у цели втягивается
    d.w = (Ball + 30 * speed) * in;
    d.h = (Ball - 4 * speed) * in;
    d.angle = qRadiansToDegrees(std::atan2(way.y() - arc * M_PI * std::cos(M_PI * k), way.x()));
    d.alpha = 0.62 * qBound(0.0, (1 - x) / 0.1, 1.0);
    return d;
}

qreal PanelWait::catchKick(qint64 ms)
{
    if (ms <= 0 || ms >= CatchMs)
        return 0;
    const qreal x = static_cast<qreal>(ms) / CatchMs;
    return std::sin(x * 3 * M_PI) * (1 - x) * (1 - x);
}

QString PanelWait::countText(int n)
{
    const int k = Lang::pluralIndex(n);
    return (k == 0 ? TXT("%1 дело") : k == 1 ? TXT("%1 дела") : TXT("%1 дел")).arg(n);
}

bool PanelWait::sit(Seat& s, qint64 now, qint64 input)
{
    if (!s.input && !s.since)
        s.since = now;
    if (s.since && input >= s.since) // первый ввод после старта или пробуждения
    {
        s.satAt = input;
        s.since = 0;
    }
    else if (s.input && input - s.input >= SeatBreakMs)
        s.satAt = input;
    s.input = qMax(s.input, input);
    return s.satAt > 0 && now - input < SeatAwayMs;
}

QString PanelWait::when(const Item& it, qint64 now)
{
    if (it.plain || it.what == What::Plan) // у напоминания «когда» (с днём) уже во второй строке
        return {};
    if (it.what == What::Claude)
        return TXT("%1 мин").arg(qMax<qint64>(1, (now - it.at) / 60000));
    return Lang::locale().toString(QDateTime::fromMSecsSinceEpoch(it.at).time(), QStringLiteral("HH:mm"));
}

QStringList PanelWait::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QString::fromUtf8(what);
    };
    using namespace Downloads;
    check(isPart(QStringLiteral("a.zip.crdownload")) && isPart(QStringLiteral("a.PART")) && !isPart(QStringLiteral("a.zip")), "загрузка: недокачанный файл по имени");
    check(cleanName(QStringLiteral("textures_4k.zip.crdownload"), {}) == QLatin1String("textures_4k.zip"), "загрузка: имя Chrome");
    check(cleanName(QStringLiteral("Unconfirmed 123456.crdownload"), {}).isEmpty(), "загрузка: у Chrome ещё нет имени");
    check(cleanName(QStringLiteral("a.Ab3_x-9Q.zip.part"), {QStringLiteral("a.zip")}) == QLatin1String("a.zip"), "загрузка: имя Firefox");
    check(cleanName(QStringLiteral("backup.20231201.zip.part"), {}) == QLatin1String("backup.20231201.zip"), "загрузка: дата в имени — не приставка");

    const auto part = [](quint64 id, const char* name, qint64 size) { return File{id, QStringLiteral("C:/D/") + QLatin1String(name), size}; };
    const auto scanOf = [](const QList<File>& p, const QList<File>& moved = {}) {
        Scan s;
        s.parts = p;
        for (const File& f : moved)
            s.moved.insert(f.id, f);
        return s;
    };
    {
        Tracker t;
        t.update(scanOf({part(9, "old.zip.crdownload", 500)}), 0);
        check(!t.view(10000).on && t.nextPollMs(60000) == 5000, "загрузка: брошенный старый файл молчит");
        t.update(scanOf({part(9, "old.zip.crdownload", 500), part(1, "Unconfirmed 1.crdownload", 1000)}), 10000);
        check(!t.view(11000).on && t.nextPollMs(11000) == 1000, "загрузка: первые 3 с острова нет");
        for (int i = 1; i <= 10; ++i)
            t.update(scanOf({part(9, "old.zip.crdownload", 500), part(1, "a.zip.crdownload", 1000 + i * 1000000LL)}), 10000 + i * 1000);
        const View v = t.view(20000);
        check(v.on && v.count == 1 && v.path.endsWith(QLatin1String("a.zip.crdownload")) && v.speed == 1000000, "загрузка: переименование не сбивает, скорость");
        check(!t.view(20000 + Tracker::StallMs + 1).on, "загрузка: на паузе остров уходит");
        const auto fin = t.update(scanOf({part(9, "old.zip.crdownload", 500)}, {part(1, "a.zip", 10001000)}), 21000);
        check(fin.size() == 1 && fin.first().path == QLatin1String("C:/D/a.zip") && fin.first().size == 10001000 && !t.view(21000).on, "загрузка: готово");
        check(t.update(scanOf({}, {part(9, "old.zip", 500)}), 22000).isEmpty(), "загрузка: старый файл переименовали — это не «готово»");
        check(t.nextPollMs(22000) == 0, "загрузка: качать нечего — опроса нет");
    }
    {
        Tracker t;
        t.update({}, 0);
        t.update(scanOf({part(1, "a.crdownload", 10)}), 1000);
        t.update(scanOf({part(1, "a.crdownload", 20)}), 6000);
        check(t.update({}, 7000).isEmpty(), "загрузка: отменённая молчит");
        t.update(scanOf({part(2, "b.crdownload", 10)}), 10000);
        check(t.update(scanOf({}, {part(2, "b", 20)}), 11000).isEmpty(), "загрузка: короче 3 с молчит");
    }
    {
        // Настоящие файлы: номер файла сохраняется при переименовании, удалённый не находится
        const QString dir = QDir::tempPath() + QStringLiteral("/StartMenuWaitTest%1").arg(GetCurrentProcessId());
        QDir().mkpath(dir);
        const auto write = [&dir](const char* name, int n) {
            QFile f(dir + QLatin1Char('/') + QLatin1String(name));
            if (f.open(QIODevice::WriteOnly))
                f.write(QByteArray(n, 'x'));
        };
        write("Unconfirmed 7.crdownload", 100);
        write("b.zip.part", 50);
        write("ready.zip", 10);
        const Scan a = scan(dir, {});
        check(a.parts.size() == 2, "диск: видны только недокачанные");
        QList<quint64> ids;
        quint64 first = 0;
        for (const File& f : a.parts)
        {
            ids << f.id;
            if (f.path.contains(QLatin1String("Unconfirmed")))
            {
                first = f.id;
                check(f.size == 100, "диск: размер");
            }
        }
        QDir().mkpath(dir + QStringLiteral("/other"));
        // Свежий файл на миг держат индекс Windows и антивирус. QFile::rename тогда копирует (номер файла новый) — нужен чистый перенос
        const std::wstring from = QDir::toNativeSeparators(dir + QStringLiteral("/Unconfirmed 7.crdownload")).toStdWString();
        const std::wstring to = QDir::toNativeSeparators(dir + QStringLiteral("/other/Итог.zip")).toStdWString();
        bool renamed = false, removed = false;
        for (int i = 0; i < 40 && !(renamed && removed); ++i)
        {
            renamed = renamed || MoveFileExW(from.c_str(), to.c_str(), 0);
            removed = removed || QFile::remove(dir + QStringLiteral("/b.zip.part"));
            if (!(renamed && removed))
                Sleep(50);
        }
        check(renamed && removed, "диск: тестовые файлы перенесены и удалены");
        Scan b = scan(dir, ids);
        for (int i = 0; i < 200 && (b.moved.isEmpty() || !b.parts.isEmpty()); ++i) // удалённый виден в папке, пока его не отпустят; антивирус на миг держит свежий файл — по номеру его тогда не открыть
        {
            Sleep(50);
            b = scan(dir, ids);
        }
        check(b.parts.isEmpty() && b.moved.size() == 1 && b.moved.value(first).path.endsWith(QStringLiteral("/other/Итог.zip")), "диск: файл найден под новым именем");
        QDir(dir).removeRecursively();
    }

    const auto cd = [](bool run, qint64 end, qint64 total) {
        return QJsonObject{{QLatin1String("running"), run}, {QLatin1String("endWall"), double(end)}, {QLatin1String("total"), double(total)}};
    };
    const qint64 now = 1000000;
    const TimerFile::Run r = TimerFile::parse({{QLatin1String("pomo"), cd(true, now + 500000, 1500000)}, {QLatin1String("timer"), cd(true, now + 150000, 600000)}}, now);
    check(r.on(now) && r.total == 600000 && qAbs(r.done(now) - 0.75) < 1e-9, "таймер: берём тот, что закончится раньше");
    check(!TimerFile::parse({{QLatin1String("timer"), cd(false, now + 5000, 600000)}}, now).on(now) && !TimerFile::parse({{QLatin1String("timer"), cd(true, now - 1, 600000)}}, now).on(now)
              && !TimerFile::parse({}, now).on(now), "таймер: на паузе, прошёл, пустой файл");
    {
        using TimerFile::Act;
        const QString key = QStringLiteral("timer");
        QJsonObject o{{key, cd(true, now + 150000, 600000)}, {QLatin1String("cycles"), 3}};
        check(TimerFile::change(o, key, Act::Pause, now), "таймер: пауза");
        const TimerFile::Run p = TimerFile::parse(o, now + 999999);
        check(p.paused() && !p.on(now) && p.key == key && p.remaining(now + 999999) == 150000 && qAbs(p.done(now) - 0.75) < 1e-9, "таймер: на паузе остаток не идёт");
        check(!TimerFile::change(o, key, Act::Pause, now), "таймер: вторая пауза ничего не меняет");
        check(TimerFile::change(o, key, Act::Resume, now + 50000) && TimerFile::parse(o, now + 50000).end == now + 200000, "таймер: продолжить с того же места");
        check(TimerFile::change(o, key, Act::Reset, now + 60000) && !TimerFile::parse(o, now).on(now) && !TimerFile::parse(o, now).paused()
                  && o.value(key).toObject().value(QLatin1String("left")).toDouble() == 600000 && o.value(QLatin1String("cycles")).toInt() == 3, "таймер: убрать");
        QJsonObject over{{key, cd(true, now - 1, 600000)}};
        check(!TimerFile::change(over, key, Act::Pause, now), "таймер: закончившийся на паузу не ставится");
        QJsonObject two{{QLatin1String("pomo"), cd(true, now + 900000, 1500000)}, {key, cd(true, now + 150000, 600000)}};
        TimerFile::change(two, key, Act::Pause, now);
        check(TimerFile::parse(two, now).key == QLatin1String("pomo"), "таймер: идущий важнее стоящего на паузе");
    }
    {
        const auto item = [&cd](const char* id, bool run, qint64 end, qint64 total) {
            QJsonObject o = cd(run, end, total);
            o.insert(QLatin1String("id"), QLatin1String(id));
            o.insert(QLatin1String("name"), QStringLiteral("Рендер"));
            return o;
        };
        const QList<TimerFile::Run> l = TimerFile::parseList({item("a", true, now + 9000, 10000), item("b", true, now + 5000, 10000), item("c", true, now - 1, 10000)}, now);
        check(l.size() == 2 && l[0].key == QLatin1String("#a") && l[1].key == QLatin1String("#b") && l[1].name == QStringLiteral("Рендер"), "таймеры: порядок, названия, закончившийся не показан");

        QList<TimerFile::Run> was = l;
        was[0].overAt = now;
        const QList<TimerFile::Run> kept = TimerFile::keepOver(was, {l[1]});
        check(kept.size() == 2 && kept[0].over() && !kept[0].on(now) && kept[1].key == l[1].key && TimerFile::keepOver(was, l).size() == 2 && !TimerFile::keepOver(was, l)[0].over(), "таймеры: закончившийся держит место, запущенный заново — нет");
        check(TimerFile::sweep(0) == 0 && TimerFile::sweep(TimerFile::SweepMs) == 1 && TimerFile::pulse(TimerFile::SweepMs) == 1 && TimerFile::pulse(TimerFile::SweepMs + 700) < 0.6
                  && TimerFile::pulse(TimerFile::OverMs) == 0, "таймеры: ход финала");
        qreal top = 0, before = 0, jump = 0;
        for (int ms = 0; ms <= TimerFile::OverMs; ++ms) // движение без рывков, в начале и в конце плашка на месте
        {
            const TimerFile::Hop h = TimerFile::hop(ms);
            top = qMax(top, h.up);
            jump = qMax(jump, qAbs(h.up - before));
            before = h.up;
        }
        check(TimerFile::hop(TimerFile::SweepMs - 1).up == 0 && TimerFile::hop(TimerFile::OverMs).up == 0 && top > 3.4 && top <= 3.5 && jump < 0.1
                  && TimerFile::hopping(TimerFile::SweepMs + 100) && !TimerFile::hopping(4000), "таймеры: прыжок");

        const QByteArray old = qgetenv("STARTMENU_TIMER_FILE");
        const QString dir = QDir::tempPath() + QStringLiteral("/sm-timers-%1").arg(QCoreApplication::applicationPid());
        QDir().mkpath(dir);
        qputenv("STARTMENU_TIMER_FILE", (dir + QStringLiteral("/timer.json")).toUtf8());
        check(TimerFile::runCommand({QStringLiteral("10"), QStringLiteral("Рендер"), QStringLiteral("сцены")}) == 0 && TimerFile::add(QStringLiteral("Чай"), 60000), "таймеры: запуск");
        const auto text = [](const char* t, bool w = true) { return TimerFile::parseText(QString::fromUtf8(t), w); };
        check(text("таймер 10 рендер").ms == 600000 && text("таймер 10 рендер").name == QStringLiteral("рендер") && text("timer 5").ms == 300000, "таймеры: текст из поиска");
        check(text("Таймер чай 1,5 ч").ms == 5400000 && text("Таймер чай 1,5 ч").name == QStringLiteral("чай") && text("таймер 25мин").ms == 1500000, "таймеры: единицы и число в конце");
        check(text("таймер").ms == 0 && text("10 рендер").ms == 0 && text("10 рендер", false).ms == 600000 && text("таймеры 5").ms == 0 && text("рендер v2", false).ms == 0, "таймеры: не таймер");
        check(text("таймер 21:40").ms == 1300000 && text("таймер 21:40 рендер").name == QStringLiteral("рендер") && text("таймер чай 1:02:05").ms == 3725000
                  && text("таймер 21 мин 40 сек рендер").ms == 1300000 && text("таймер 21 мин 40 сек рендер").name == QStringLiteral("рендер") && text("таймер чай 1 ч 30 мин").ms == 5400000
                  && text("таймер 1 ч 5").ms == 3600000 && text("таймер 21:75").ms == 0 && text("таймер 90 сек").ms == 90000, "таймеры: минуты с секундами");
        const auto time = [](const char* t) { return TimerFile::parseTime(QString::fromUtf8(t)); };
        check(time("21:40") == 1300000 && time("21 40") == 1300000 && time("21,40") == 1300000 && time("21.40") == 1300000 && time("21") == 1260000 && time("21,5") == 1290000 && time("0:40") == 40000
                  && time("1:02:05") == 3725000 && time("1 02 05") == 3725000 && time("21:75") == 0 && time("") == 0 && time("0") == 0 && time("25:00:00") == 0, "таймеры: поле «Своё»");
        check(TimerFile::recent().size() == 2 && TimerFile::recent().first().name == QStringLiteral("Чай"), "таймеры: недавние");
        {
            const QList<TimerFile::Recent> all = TimerFile::recent();
            check(TimerFile::setRecent(all.mid(1)) && TimerFile::recent() == all.mid(1) && TimerFile::setRecent({}) && TimerFile::recent().isEmpty() && TimerFile::readAll().size() == 2
                      && TimerFile::setRecent(all) && TimerFile::recent() == all, "таймеры: убрать недавние и вернуть");
        }
        check(TimerFile::pullMinutes(5) == 0 && TimerFile::pullMinutes(-13) == 1 && TimerFile::pullMinutes(131) == 10 && TimerFile::pullMinutes(133) == 15 && TimerFile::pullMinutes(431) == 60 && TimerFile::pullMinutes(5000) == 240,
              "таймеры: длина протягивания");
        check(TimerFile::runCommand({QStringLiteral("abc")}) == 1 && !TimerFile::add({}, 0), "таймеры: неверное время");
        QList<TimerFile::Run> a = TimerFile::readAll();
        check(a.size() == 2 && a[0].name == QStringLiteral("Рендер сцены") && a[1].name == QStringLiteral("Чай"), "таймеры: два с названиями");
        if (a.size() == 2)
        {
            check(a[0].color == 0 && a[1].color == 1 && TimerFile::setColor(a[1].key, 4) && TimerFile::readAll().value(1).color == 4 && TimerFile::readAll().value(0).color == 0, "таймеры: свой цвет у каждого");
            check(TimerFile::apply(a[1].key, TimerFile::Act::Pause) && TimerFile::readAll().value(1).paused() && !TimerFile::readAll().value(0).paused(), "таймеры: пауза только у одного");
            check(TimerFile::setName(a[1].key, QStringLiteral("  Кофе ")) && TimerFile::readAll().value(1).name == QStringLiteral("Кофе") && TimerFile::readAll().value(0).name == a[0].name
                      && TimerFile::readAll().value(1).paused() && !TimerFile::setName(QStringLiteral("#нет"), {}), "таймеры: новое название");
            const TimerFile::Run p0 = TimerFile::readAll().value(1), r0 = TimerFile::readAll().value(0);
            check(TimerFile::shift(p0.key, 300000) && TimerFile::readAll().value(1).rest == p0.rest + 300000 && TimerFile::readAll().value(1).paused() && !TimerFile::shift(p0.key, -3600000), "таймеры: +5 мин на паузе");
            check(TimerFile::shift(r0.key, -300000) && qAbs(TimerFile::readAll().value(0).end - (r0.end - 300000)) < 2000 && TimerFile::shift(r0.key, 300000), "таймеры: −5 мин у идущего");
            check(TimerFile::apply(a[1].key, TimerFile::Act::Reset) && TimerFile::readAll().size() == 1, "таймеры: убрать один");
            const qint64 later = QDateTime::currentMSecsSinceEpoch() + 11 * 60000;
            check(TimerFile::takeFinished(later).size() == 1 && TimerFile::takeFinished(later).isEmpty() && TimerFile::readAll().isEmpty(), "таймеры: закончившийся отдаётся один раз");
        }
        QDir(dir).removeRecursively();
        if (old.isEmpty())
            qunsetenv("STARTMENU_TIMER_FILE");
        else
            qputenv("STARTMENU_TIMER_FILE", old);
    }
    check(TimerFile::left(432000) == QLatin1String("07:12") && TimerFile::left(3725000) == QLatin1String("1:02:05"), "таймер: подпись");
    check(TimerFile::tickMs(60000, 2560) == 11 && TimerFile::tickMs(600000, 2560) == 117 && TimerFile::tickMs(7200000, 2560) == 1000, "таймер: шаг линии");

    {
        const QRectF from(2000, 6, 104, 38);
        const QPointF to(1400, 25);
        qreal jump = 0, low = 25;
        QPointF was = from.center();
        for (int t = 0; t <= FlyMs; ++t)
        {
            const Drop d = drop(t, from, to, true);
            jump = qMax(jump, qMax(qAbs(d.c.x() - was.x()), qAbs(d.c.y() - was.y())));
            low = qMin(low, d.c.y() - d.h / 2);
            was = d.c;
        }
        const Drop a = drop(0, from, to, true), z = drop(FlyMs, from, to, true);
        check(a.w == 104 && a.h == 38 && a.text == 1 && qAbs(z.c.x() - 1400) < 0.01 && qAbs(z.c.y() - 25) < 0.01 && z.alpha < 0.001 && jump < 2 && low > 3, "полёт в «Ждёт вас»: от плашки до островка, без рывков, внутри панели");
        const Drop q = drop(160, from, to, false, 9, 160, 500), e = drop(500, from, to, false, 9, 160, 500);
        check(q.w == 14 && q.c == from.center() && qAbs(e.c.x() - 1400) < 0.01 && e.alpha < 0.001, "короткий полёт: своя длительность");
        check(catchKick(0) == 0 && catchKick(CatchMs) == 0 && catchKick(CatchMs / 6) > 0.6 && catchKick(CatchMs / 2) < 0, "отклик «Ждёт вас»");
    }
    QList<Item> list;
    for (int i = 0; i < 25; ++i)
        add(list, {What::Download, QString::number(i % 22), {}, {}, {}, {}, i});
    check(list.size() == MaxKeep && list.first().key == QLatin1String("2") && list.first().at == 24
              && std::count_if(list.cbegin(), list.cend(), [](const Item& i) { return i.key == QLatin1String("2"); }) == 1, "список: повтор заменяется, лишнее уходит");
    return bad;
}
