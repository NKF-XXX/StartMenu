#include "RenderWatch.h"
#include "Lang.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimeZone>
#include <algorithm>
#include <mutex>
#include <thread>

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winternl.h>

namespace RenderWatch
{
    // ---------- журнал Media Encoder ----------

    static qint64 ameTime(const QString& s, qint64 fallback)
    {
        static const QLocale en(QLocale::English, QLocale::UnitedStates);
        const QDateTime t = en.toDateTime(s.trimmed(), QStringLiteral("MM/dd/yyyy hh:mm:ss AP"));
        return t.isValid() ? t.toMSecsSinceEpoch() : fallback;
    }

    void AmeLog::line(const QString& s, qint64 now)
    {
        const qsizetype sep = s.indexOf(QLatin1String(" : "));
        const QString what = sep > 0 ? s.mid(sep + 3).trimmed() : QString();
        if (what == QLatin1String("Queue Started"))
        {
            m_run = true;
            m_ok = m_fail = 0;
            m_stop = 0;
            m_start = ameTime(s.left(sep), now);
            m_out.clear();
        }
        else if (what == QLatin1String("Queue Stopped"))
            m_stop = ameTime(s.left(sep), now);
        else if (what == QLatin1String("File Successfully Encoded"))
            ++m_ok;
        else if (what == QLatin1String("Encoding Failed"))
            ++m_fail;
        else if (const qsizetype o = s.indexOf(QLatin1String("- Output File: ")); o >= 0)
            m_out = s.mid(o + 15).trimmed();
    }

    Outcome AmeLog::poll(qint64 now)
    {
        Outcome o;
        if (!m_run || !m_stop || now - m_stop < SettleMs)
            return o;
        m_run = false;
        o.ready = true;
        o.at = m_stop;
        o.end = m_ok > 0 && m_fail == 0 ? End::Done : End::Failed;
        return o;
    }

    // ---------- журнал Unreal ----------

    void UeLog::done(qint64 at, End e)
    {
        m_run = false;
        m_doneAt = 0;
        m_out = {true, e, at};
    }

    void UeLog::line(const QString& s, qint64 now)
    {
        if (!s.contains(QLatin1String("LogMovieRenderPipeline: ")))
            return;
        // «[2026.12.17-12.26.40:514][906]LogMovieRenderPipeline: …», время — UTC; категория — только на своём месте, не в чужой цитате
        static const QRegularExpression re(QStringLiteral("^\\[(\\d{4}\\.\\d\\d\\.\\d\\d-\\d\\d\\.\\d\\d\\.\\d\\d):\\d+\\]\\[[ \\d]+\\]LogMovieRenderPipeline: (.*)$"));
        const QRegularExpressionMatch m = re.match(s);
        if (!m.hasMatch())
            return;
        QDateTime t = QDateTime::fromString(m.captured(1), QStringLiteral("yyyy.MM.dd-hh.mm.ss"));
        t.setTimeZone(QTimeZone::UTC);
        const qint64 at = t.isValid() ? t.toMSecsSinceEpoch() : now;
        const QString msg = m.captured(2);
        static const QRegularExpression jobs(QStringLiteral("starting (\\d+) jobs\\.")), job(QStringLiteral("starting job \\[(\\d+)/(\\d+)\\]"));
        if (msg.startsWith(QLatin1String("MoviePipelineLinearExecutorBase")))
        {
            if (const auto j = jobs.match(msg); j.hasMatch())
            {
                m_run = true;
                m_last = m_bad = m_err = m_any = false;
                m_index = 0;
                m_count = j.captured(1).toInt();
                m_start = at;
                m_doneAt = 0;
                m_out = {};
            }
            else if (const auto k = job.match(msg); k.hasMatch() && m_run)
            {
                m_index = k.captured(1).toInt();
                m_count = k.captured(2).toInt();
                m_last = false;
                m_doneAt = 0;
            }
            else if (m_run && msg.contains(QLatin1String(" finished ")) && msg.contains(QLatin1String(" jobs in ")))
                done(at, m_bad || !m_any ? End::Failed : m_err ? End::Ended : End::Done);
        }
        else if (!m_run)
            return;
        else if (msg.contains(QLatin1String("Finished rendering last shot")))
            m_last = true;
        else if (msg.startsWith(QLatin1String("Movie Pipeline completed.")) || msg.startsWith(QLatin1String("Movie Graph Render completed.")))
        {
            m_any = true;
            if (!m_last) // отменили: последний кадр не дорендерен
                m_bad = true;
            m_doneAt = at;
        }
        else if (msg.contains(QLatin1String("PIE Ended while Movie Pipeline was still active")))
            m_bad = m_bad || !m_doneAt; // после «completed» эта строка есть и у удачного рендера; при отмене она стоит раньше
        else if (msg.startsWith(QLatin1String("Error:")))
            m_err = true;
    }

    Outcome UeLog::poll(qint64 now)
    {
        if (m_run && m_doneAt && now - m_doneAt > LostMs)
            done(m_doneAt, m_bad || m_index < m_count ? End::Failed : End::Ended);
        return std::exchange(m_out, Outcome{});
    }

    int previewPercent(const QString& title)
    {
        static const QRegularExpression re(QStringLiteral("^Movie (?:Pipeline|Graph) Render \\(Preview\\).*?(\\d{1,3})% Completed"));
        const auto m = re.match(title);
        return m.hasMatch() ? qBound(0, m.captured(1).toInt(), 100) : -1;
    }

    // ---------- командные строки ----------

    static QString valueOf(const QStringList& a, const QString& name)
    {
        for (int i = 1; i + 1 < a.size(); ++i)
            if (a[i].compare(name, Qt::CaseInsensitive) == 0)
                return a[i + 1];
        return {};
    }

    Cmd aerenderCmd(const QStringList& a)
    {
        Cmd c;
        c.project = valueOf(a, QStringLiteral("-project"));
        c.output = valueOf(a, QStringLiteral("-output"));
        c.log = valueOf(a, QStringLiteral("-log"));
        c.render = !c.project.isEmpty(); // без проекта это справка, -close или ожидание
        return c;
    }

    Cmd blenderCmd(const QStringList& a)
    {
        Cmd c;
        bool back = false, frames = false;
        for (const QString& s : a.mid(1))
        {
            back = back || s == QLatin1String("-b") || s == QLatin1String("--background");
            frames = frames || s == QLatin1String("-a") || s == QLatin1String("--render-anim") || s == QLatin1String("-f") || s == QLatin1String("--render-frame");
        }
        c.render = back && frames;
        return c;
    }

    Cmd unrealCmd(const QStringList& a)
    {
        Cmd c;
        for (const QString& s : a.mid(1))
        {
            if (s.endsWith(QLatin1String(".uproject"), Qt::CaseInsensitive))
                c.project = QDir::fromNativeSeparators(s);
            c.render = c.render || s.startsWith(QLatin1String("-MoviePipelineConfig="), Qt::CaseInsensitive);
        }
        return c;
    }

    End aerenderEnd(quint32 code, const Cmd& c, qint64 start)
    {
        if (code != 0)
            return End::Failed;
        if (QFile f(c.log); !c.log.isEmpty() && f.open(QIODevice::ReadOnly) && QFileInfo(c.log).lastModified().toMSecsSinceEpoch() >= start)
        {
            f.seek(qMax<qint64>(0, f.size() - (1 << 20)));
            if (f.readAll().contains("ERROR"))
                return End::Failed;
        }
        if (c.output.isEmpty())
            return End::Ended;
        const QFileInfo out(c.output);
        const auto fresh = [start](const QFileInfo& fi) { return fi.isFile() && fi.size() > 0 && fi.lastModified().toMSecsSinceEpoch() >= start - 2000; };
        if (out.fileName().contains(QLatin1String("[#"))) // секвенция: «кадр_[####].png»
        {
            const QString head = out.fileName().section(QLatin1Char('['), 0, 0), ext = out.suffix();
            const QFileInfoList list = QDir(out.path()).entryInfoList(QDir::Files, QDir::Time);
            for (const QFileInfo& fi : list)
                if (fi.fileName().startsWith(head, Qt::CaseInsensitive) && fi.suffix().compare(ext, Qt::CaseInsensitive) == 0)
                    return fresh(fi) ? End::Done : End::Failed;
            return End::Failed;
        }
        return fresh(out) ? End::Done : End::Failed; // код 0, а файла нет: aerender так отвечает и на ошибку
    }

    // ---------- что показывать ----------

    bool Tracker::update(const Snap& s, qint64 now, bool sleepDefault, bool fullscreen)
    {
        const View was = m_v;
        m_lastPoll = now;
        m_heavy = s.heavy ? m_heavy + 1 : 0;
        const bool idle = m_v.phase == Phase::None || m_v.phase == Phase::Done || m_v.phase == Phase::Countdown;
        if (idle && (!s.running.isEmpty() || !s.finished.isEmpty())) // новая серия
        {
            // Коротыш между опросами серию не начинает: иначе «готово» прежнего рендера сменилось бы ничем
            const bool shown = std::any_of(s.running.cbegin(), s.running.cend(), [now](const Job& j) { return now - j.start >= MinShowMs; })
                               || std::any_of(s.finished.cbegin(), s.finished.cend(), [](const Finish& f) { return f.end != End::Failed && f.at - f.job.start >= MinShowMs; });
            if (shown || m_v.phase == Phase::Countdown) // любой новый рендер снимает отсчёт
            {
                const bool keep = m_v.phase == Phase::Countdown && m_v.sleep;
                m_v = View();
                m_v.sleep = keep || sleepDefault;
                m_allDone = true;
                m_batch = now;
            }
            else
                return false;
        }
        for (const Finish& f : s.finished)
        {
            m_allDone = m_allDone && f.end == End::Done;
            m_batch = qMin(m_batch, f.job.start);
        }
        for (const Job& j : s.running)
            m_batch = qMin(m_batch, j.start);
        if (!s.running.isEmpty())
        {
            const auto j = std::min_element(s.running.cbegin(), s.running.cend(), [](const Job& a, const Job& b) { return a.start < b.start; });
            m_v.phase = Phase::Running;
            m_v.job = *j;
            m_v.more = static_cast<int>(s.running.size()) - 1;
        }
        else if (!s.finished.isEmpty())
        {
            const Finish* best = nullptr;
            for (const Finish& f : s.finished)
                if (f.end != End::Failed && (!best || f.at > best->at))
                    best = &f;
            m_v.more = 0;
            if (!best) // последний прерван: молчим
                m_v = View();
            else
            {
                m_v.phase = Phase::Done;
                m_v.job = best->job;
                m_v.tookMs = best->at - m_batch;
                m_v.sure = m_allDone;
                m_doneAt = now;
                if (m_v.sleep && m_allDone && !s.heavy && !fullscreen)
                {
                    m_v.phase = Phase::Countdown;
                    m_v.sleepAt = now + CountdownMs;
                }
            }
        }
        else if (m_v.phase == Phase::Running) // исчез без исхода: не знаем, чем кончилось
            m_v = View();
        if (m_v.phase == Phase::Countdown && (fullscreen || m_heavy >= 2))
            cancelSleep();
        if (m_v.phase == Phase::Done && now - m_doneAt > KeepMs)
            m_v = View();
        return was.phase != m_v.phase || was.job.key != m_v.job.key || was.job.pct != m_v.job.pct || was.more != m_v.more || was.sleep != m_v.sleep;
    }

    bool Tracker::takeSleep(qint64 now)
    {
        if (m_v.phase != Phase::Countdown || now < m_v.sleepAt)
            return false;
        // Компьютер уже спал или панель стояла: отсчёт никто не видел
        const bool ok = now - m_v.sleepAt < 5000 && now - m_lastPoll < 8000 && m_v.sure;
        cancelSleep();
        return ok;
    }

    void Tracker::setSleep(bool on)
    {
        m_v.sleep = on;
        if (!on && m_v.phase == Phase::Countdown)
            cancelSleep();
    }

    void Tracker::cancelSleep()
    {
        m_v.sleep = false;
        m_v.sleepAt = 0;
        if (m_v.phase == Phase::Countdown)
            m_v.phase = Phase::Done;
    }

    void Tracker::dismiss()
    {
        if (m_v.phase == Phase::Done || m_v.phase == Phase::Countdown)
            m_v = View();
    }

    // ---------- подписи ----------

    QString appName(App a)
    {
        switch (a)
        {
        case App::AfterEffects: return QStringLiteral("After Effects");
        case App::MediaEncoder: return QStringLiteral("Media Encoder");
        case App::Unreal: return QStringLiteral("Unreal Engine");
        case App::Blender: return QStringLiteral("Blender");
        }
        return {};
    }

    QString span(qint64 ms, bool clock)
    {
        const qint64 s = qMax<qint64>(0, ms) / 1000;
        if (clock)
            return QStringLiteral("%1:%2:%3").arg(s / 3600, 2, 10, QLatin1Char('0')).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
        if (s < 60)
            return TXT("%1 с").arg(s);
        const qint64 m = (s + 30) / 60;
        return m < 60 ? TXT("%1 мин").arg(m) : TXT("%1 ч %2 мин").arg(m / 60).arg(m % 60, 2, 10, QLatin1Char('0'));
    }

    QString leftText(const View& v, qint64 now)
    {
        const qint64 el = now - v.job.start;
        // Процент — про одно задание; в очереди из нескольких по нему весь остаток не посчитать
        if (v.phase != Phase::Running || v.job.pct < 3 || v.job.pct >= 100 || v.job.count > 1 || el < 20000)
            return {};
        return TXT("ещё %1").arg(span(el * (100 - v.job.pct) / v.job.pct, false));
    }

    bool canWatch(const QString& exe)
    {
        const QString n = QFileInfo(exe).fileName().toLower();
        return n == QLatin1String("afterfx.exe") || n == QLatin1String("adobe media encoder.exe") || n == QLatin1String("blender.exe") || n.startsWith(QLatin1String("unrealeditor"));
    }

    // ---------- очередь After Effects ----------

    bool aeMedia(const QString& path)
    {
        static const QSet<QString> ext = {QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("mov"), QStringLiteral("avi"), QStringLiteral("mxf"), QStringLiteral("webm"), QStringLiteral("wmv"),
                                          QStringLiteral("aac"), QStringLiteral("m4a"), QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("aif"), QStringLiteral("aiff")};
        const QString p = QDir::fromNativeSeparators(path);
        return ext.contains(QFileInfo(p).suffix().toLower()) && !p.contains(QLatin1String("/AppData/"), Qt::CaseInsensitive) && !p.contains(QLatin1String("/Temp/"), Qt::CaseInsensitive)
               && !p.contains(QLatin1String("/Media Cache"), Qt::CaseInsensitive) && !p.contains(QLatin1String("/Disk Cache"), Qt::CaseInsensitive);
    }

    QString aeOutput(const QString& path)
    {
        static const QRegularExpression re(QStringLiteral("\\.\\d+\\.\\d+\\.(m4v|aac|m4a|wav|mp3)$"), QRegularExpression::CaseInsensitiveOption);
        QString p = QDir::fromNativeSeparators(path);
        const auto m = re.match(p);
        return m.hasMatch() ? p.left(m.capturedStart()) + QStringLiteral(".mp4") : p;
    }

    void AeQueue::files(const QList<OpenFile>& list, qint64 now, bool first)
    {
        QHash<QString, qint64> sizes;
        const OpenFile* main = nullptr;
        bool grew = false;
        for (const OpenFile& f : list)
        {
            if (!aeMedia(f.path))
                continue;
            sizes.insert(f.path, f.size);
            const auto was = m_sizes.constFind(f.path);
            grew = grew || (was != m_sizes.cend() && f.size > *was);
            if (!main || f.size > main->size)
                main = &f;
        }
        // Файл только появился: время начала запоминаем сразу, а рендером считаем, когда он вырос
        if (main && !m_run && m_sizes.isEmpty())
            m_start = first && main->created > 0 ? qMin(main->created, now) : qMax(m_look, qMin(main->created, now));
        m_sizes = sizes;
        m_look = now;
        if (!main || !(m_run || grew))
            return;
        m_run = true;
        m_seen = now;
        m_out = aeOutput(main->path);
    }

    Outcome AeQueue::poll(qint64 now, const std::function<bool(const QString&)>& exists)
    {
        if (!m_run || !m_sizes.isEmpty() || now - m_seen < GapMs)
            return {};
        m_run = false;
        // Остановленный рендер тоже может оставить файл, поэтому без уверенности
        return {true, exists(m_out) ? End::Ended : End::Failed, m_seen};
    }

    // Файлы, открытые процессом на запись. nullopt-подобный false — прочитать не вышло
    static bool openFiles(DWORD pid, QList<OpenFile>& out)
    {
        using Fn = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
        static const Fn query = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
        struct Entry { HANDLE h; ULONG_PTR handles, pointers; ULONG access, type, attributes, reserved; };
        struct Table { ULONG_PTR count, reserved; Entry e[1]; };
        constexpr auto HandleInfo = static_cast<PROCESSINFOCLASS>(51); // ProcessHandleInformation, Windows 8+
        const auto table = [](HANDLE p, QByteArray& buf) -> const Table* {
            for (ULONG size = 1 << 19; size <= 1u << 25; size *= 2)
            {
                buf.resize(static_cast<qsizetype>(size));
                const NTSTATUS st = query(p, HandleInfo, buf.data(), size, nullptr);
                if (st >= 0)
                    return reinterpret_cast<const Table*>(buf.constData());
                if (st != static_cast<NTSTATUS>(0xC0000004L)) // не «мало места»
                    return nullptr;
            }
            return nullptr;
        };
        if (!query)
            return false;
        QByteArray buf;
        // Номер вида «файл» в этой Windows узнаём на своём же файле
        static const ULONG fileType = [&]() -> ULONG {
            const HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            ULONG type = 0;
            if (const Table* t = nul != INVALID_HANDLE_VALUE ? table(GetCurrentProcess(), buf) : nullptr)
                for (ULONG_PTR i = 0; i < t->count; ++i)
                    if (t->e[i].h == nul)
                        type = t->e[i].type;
            if (nul != INVALID_HANDLE_VALUE)
                CloseHandle(nul);
            return type;
        }();
        const HANDLE p = fileType ? OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_DUP_HANDLE, FALSE, pid) : nullptr;
        if (!p)
            return false;
        const Table* t = table(p, buf);
        for (ULONG_PTR i = 0; t && i < t->count; ++i)
        {
            const Entry& e = t->e[i];
            HANDLE h = nullptr;
            if (e.type != fileType || !(e.access & FILE_WRITE_DATA) || !DuplicateHandle(p, e.h, GetCurrentProcess(), &h, 0, FALSE, DUPLICATE_SAME_ACCESS))
                continue;
            wchar_t path[2048];
            if (GetFileType(h) == FILE_TYPE_DISK)
                if (const DWORD n = GetFinalPathNameByHandleW(h, path, 2048, 0); n > 0 && n < 2048)
                {
                    QString name = QString::fromWCharArray(path, static_cast<int>(n));
                    name = name.startsWith(QLatin1String("\\\\?\\UNC\\")) ? QStringLiteral("\\\\") + name.mid(8) : name.startsWith(QLatin1String("\\\\?\\")) ? name.mid(4) : name;
                    LARGE_INTEGER size = {};
                    FILETIME born = {};
                    if (aeMedia(name) && GetFileSizeEx(h, &size) && GetFileTime(h, &born, nullptr, nullptr))
                        out.append({name, size.QuadPart, static_cast<qint64>(((static_cast<quint64>(born.dwHighDateTime) << 32) | born.dwLowDateTime) / 10000) - 11644473600000LL});
                }
            CloseHandle(h);
        }
        CloseHandle(p);
        return t != nullptr;
    }

    // Просмотр идёт в отдельном потоке: вопрос о чужом канале связи изредка зависает, и остальной сторож не должен его ждать
    struct FileScan
    {
        std::mutex lock;
        bool busy = false, ready = false, ok = false;
        qint64 at = 0;
        QList<OpenFile> files;
    };
    static void startScan(const std::shared_ptr<FileScan>& s, DWORD pid)
    {
        {
            const std::lock_guard g(s->lock);
            if (s->busy)
                return;
            s->busy = true;
        }
        std::thread([s, pid] {
            QList<OpenFile> files;
            const bool ok = openFiles(pid, files);
            const std::lock_guard g(s->lock);
            s->files = files;
            s->ok = ok;
            s->at = QDateTime::currentMSecsSinceEpoch();
            s->ready = true;
            s->busy = false;
        }).detach();
    }

    // ---------- опрос ----------

    static QStringList argsOf(HANDLE h)
    {
        using Fn = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
        static const Fn query = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
        if (!query)
            return {};
        ULONG need = 0;
        constexpr auto CommandLine = static_cast<PROCESSINFOCLASS>(60); // ProcessCommandLineInformation, Windows 8.1+
        query(h, CommandLine, nullptr, 0, &need);
        if (!need || need > 1 << 20)
            return {};
        QByteArray buf(static_cast<qsizetype>(need) + 64, '\0');
        if (query(h, CommandLine, buf.data(), static_cast<ULONG>(buf.size()), &need) < 0)
            return {};
        const auto* us = reinterpret_cast<const UNICODE_STRING*>(buf.constData());
        const QString line = QString::fromWCharArray(us->Buffer, us->Length / 2);
        QStringList out;
        int n = 0;
        if (LPWSTR* v = CommandLineToArgvW(reinterpret_cast<LPCWSTR>(line.utf16()), &n))
        {
            for (int i = 0; i < n; ++i)
                out.append(QString::fromWCharArray(v[i]));
            LocalFree(v);
        }
        return out;
    }

    static qint64 toMs(const FILETIME& t)
    {
        return static_cast<qint64>(((static_cast<quint64>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 10000) - 11644473600000LL;
    }

    // Хвост растущего файла: первый раз — последние Tail байт, дальше только новое
    struct LogTail
    {
        static constexpr qint64 Tail = 4 << 20;
        QString path;
        qint64 pos = -1;
        QByteArray rest;
        bool utf16 = false, first = true;
        QStringList read()
        {
            QStringList out;
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly))
                return out;
            const qint64 size = f.size();
            if (pos < 0 || size < pos) // первый раз или файл начат заново
            {
                utf16 = f.read(2) == "\xFF\xFE";
                pos = qMax<qint64>(utf16 ? 2 : 0, (size - Tail) & ~1LL);
                rest.clear();
            }
            if (size == pos)
                return out;
            f.seek(pos);
            const QByteArray got = f.read(qMin<qint64>(size - pos, 16 << 20));
            pos += got.size();
            rest += got;
            const QByteArray nl = utf16 ? QByteArray("\n\0", 2) : QByteArray("\n");
            qsizetype end = rest.lastIndexOf(nl);
            while (utf16 && end > 0 && end % 2)
                end = rest.lastIndexOf(nl, end - 1);
            if (end < 0)
                return out;
            const QByteArray whole = rest.left(end);
            rest.remove(0, end + nl.size());
            const QString text = utf16 ? QString::fromUtf16(reinterpret_cast<const char16_t*>(whole.constData()), whole.size() / 2) : QString::fromUtf8(whole);
            for (const QStringView l : QStringView(text).split(QLatin1Char('\n')))
                out.append((l.endsWith(QLatin1Char('\r')) ? l.chopped(1) : l).toString());
            return out;
        }
    };

    struct Monitor::Impl
    {
        struct Proc
        {
            HANDLE h = nullptr;
            QString exe;
            App app = App::AfterEffects;
            Cmd cmd;
            qint64 start = 0;
            bool job = false;       // сам процесс и есть рендер
            bool watchCpu = false;
            quint64 cpu = 0;
        };
        struct UeFile { LogTail tail; UeLog log; bool primed = false; DWORD pid = 0; QString exe; };
        struct AmeFile { LogTail tail; AmeLog log; bool primed = false; };
        struct Btn { qint64 start = 0; int pct = -1; QString exe; App app = App::Blender; };

        QHash<DWORD, Proc> procs;
        QSet<DWORD> skip;           // просмотрены и не интересны
        QHash<QString, UeFile> ue;
        QHash<QString, AmeFile> ame;
        QHash<quintptr, Btn> btns;
        struct Ae { std::shared_ptr<FileScan> scan = std::make_shared<FileScan>(); AeQueue queue; bool first = true; quint64 written = 0; QString exe; };
        QHash<DWORD, Ae> ae;
        qint64 cpuAt = 0;
        ~Impl()
        {
            for (const Proc& p : std::as_const(procs))
                CloseHandle(p.h);
        }
    };

    Monitor::Monitor() : d(std::make_unique<Impl>()) {}
    Monitor::~Monitor() = default;

    struct Titles { QHash<DWORD, int> pct; QHash<DWORD, quintptr> window; };
    static BOOL CALLBACK collectTitles(HWND h, LPARAM lp)
    {
        wchar_t t[256];
        const int n = IsWindowVisible(h) ? GetWindowTextW(h, t, 256) : 0; // у чужого окна заголовок берётся из ядра, без сообщений
        if (n > 0 && wcsncmp(t, L"Movie ", 6) == 0)
            if (const int p = previewPercent(QString::fromWCharArray(t, n)); p >= 0)
            {
                DWORD pid = 0;
                GetWindowThreadProcessId(h, &pid);
                reinterpret_cast<Titles*>(lp)->pct.insert(pid, p);
                reinterpret_cast<Titles*>(lp)->window.insert(pid, reinterpret_cast<quintptr>(h));
            }
        return TRUE;
    }

    Snap Monitor::poll(const QHash<quintptr, int>& progress)
    {
        Snap out;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();

        // 1. Процессы
        QHash<DWORD, QString> alive;
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return out;
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof pe;
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
            alive.insert(pe.th32ProcessID, QString::fromWCharArray(pe.szExeFile).toLower());
        CloseHandle(snap);
        for (auto it = d->skip.begin(); it != d->skip.end();)
            it = alive.contains(*it) ? std::next(it) : d->skip.erase(it);
        static const QStringList heavyNames = {QStringLiteral("afterfx.exe"), QStringLiteral("aerendercore.exe"), QStringLiteral("blender.exe"), QStringLiteral("adobe premiere pro.exe"),
                                               QStringLiteral("resolve.exe"), QStringLiteral("cinema 4d.exe"), QStringLiteral("houdinifx.exe"), QStringLiteral("nuke.exe")};
        for (auto it = alive.cbegin(); it != alive.cend(); ++it)
        {
            const QString& n = it.value();
            const bool ae = n == QLatin1String("aerender.exe"), bl = n == QLatin1String("blender.exe"), ue = n.startsWith(QLatin1String("unrealeditor"));
            const bool ame = n == QLatin1String("adobe media encoder.exe"), heavy = heavyNames.contains(n);
            if (!(ae || bl || ue || ame || heavy) || d->procs.contains(it.key()) || d->skip.contains(it.key()))
                continue;
            Impl::Proc p;
            p.h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, it.key());
            if (!p.h)
            {
                d->skip.insert(it.key());
                continue;
            }
            wchar_t path[1024];
            DWORD len = 1024;
            if (QueryFullProcessImageNameW(p.h, 0, path, &len))
                p.exe = QString::fromWCharArray(path, static_cast<int>(len));
            FILETIME c, e, k, u;
            p.start = GetProcessTimes(p.h, &c, &e, &k, &u) ? toMs(c) : now;
            const QStringList args = ame ? QStringList() : argsOf(p.h);
            if (ae)
            {
                p.cmd = aerenderCmd(args);
                p.job = p.cmd.render;
                p.exe = QFileInfo(p.exe).path() + QStringLiteral("/AfterFX.exe"); // у aerender своего значка нет
            }
            else if (bl)
            {
                p.app = App::Blender;
                p.cmd = blenderCmd(args);
                p.job = p.cmd.render;
            }
            else if (ue)
            {
                p.app = App::Unreal;
                p.cmd = unrealCmd(args);
            }
            else if (ame)
                p.app = App::MediaEncoder;
            p.watchCpu = heavy && !p.job;
            d->procs.insert(it.key(), p);
        }

        // 2. Рендер отдельным процессом: aerender и blender -b — до выхода, исход по коду
        QSet<QString> ueDirs;
        bool ameAlive = false;
        QString ameExe;
        quint64 cpu = 0;
        for (auto it = d->procs.begin(); it != d->procs.end();)
        {
            Impl::Proc& p = *it;
            Job j;
            j.key = QStringLiteral("pid:") + QString::number(it.key());
            j.app = p.app;
            j.start = p.start;
            j.exe = p.exe;
            j.output = p.cmd.output;
            if (WaitForSingleObject(p.h, 0) == WAIT_TIMEOUT)
            {
                if (p.job)
                    out.running.append(j);
                if (p.app == App::Unreal && !p.cmd.project.isEmpty())
                    ueDirs.insert(QFileInfo(p.cmd.project).path() + QStringLiteral("/Saved/Logs"));
                if (p.app == App::MediaEncoder)
                {
                    ameAlive = true;
                    ameExe = p.exe;
                }
                FILETIME c, e, k, u;
                if (p.watchCpu && GetProcessTimes(p.h, &c, &e, &k, &u))
                {
                    const auto t = [](const FILETIME& f) { return (static_cast<quint64>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
                    const quint64 total = t(k) + t(u);
                    if (p.cpu)
                        cpu += total - p.cpu;
                    p.cpu = total;
                }
                ++it;
                continue;
            }
            if (p.job)
            {
                DWORD code = 1;
                GetExitCodeProcess(p.h, &code);
                FILETIME c, e, k, u;
                const qint64 at = GetProcessTimes(p.h, &c, &e, &k, &u) ? toMs(e) : now;
                out.finished.append({j, p.app == App::Blender ? (code == 0 ? End::Ended : End::Failed) : aerenderEnd(code, p.cmd, p.start), at});
            }
            CloseHandle(p.h);
            it = d->procs.erase(it);
        }
        // Больше половины ядра в среднем между опросами
        out.heavy = d->cpuAt && now > d->cpuAt && cpu / 10000 > static_cast<quint64>(now - d->cpuAt) / 2;
        d->cpuAt = now;

        // Очередь в окне After Effects. aerender следит за собой сам
        const bool aeJob = std::any_of(d->procs.cbegin(), d->procs.cend(), [](const Impl::Proc& p) { return p.job && p.app == App::AfterEffects; });
        for (auto p = d->procs.cbegin(); p != d->procs.cend(); ++p)
            if (!aeJob && p->exe.endsWith(QLatin1String("AfterFX.exe"), Qt::CaseInsensitive))
                d->ae[p.key()].exe = p->exe;
        for (auto it = d->ae.begin(); it != d->ae.end();)
        {
            const auto p = d->procs.constFind(it.key());
            Job j;
            j.key = QStringLiteral("ae:") + QString::number(it.key());
            const auto fill = [&] {
                j.start = it->queue.start();
                j.exe = it->exe;
                j.output = it->queue.output();
            };
            if (p == d->procs.cend() || aeJob) // программу закрыли посреди рендера
            {
                fill();
                if (it->queue.running())
                    out.finished.append({j, End::Failed, now});
                it = d->ae.erase(it);
                continue;
            }
            {
                const std::lock_guard g(it->scan->lock);
                if (it->scan->ready)
                {
                    it->scan->ready = false;
                    if (it->scan->ok)
                    {
                        it->queue.files(it->scan->files, it->scan->at, it->first);
                        it->first = false;
                    }
                }
            }
            fill();
            if (const Outcome o = it->queue.poll(now, [](const QString& f) { return QFileInfo(f).size() > 0; }); o.ready)
                out.finished.append({j, o.end, o.at});
            else if (it->queue.running())
                out.running.append(j);
            // Программа ничего не пишет на диск — и смотреть незачем
            IO_COUNTERS io = {};
            const bool got = GetProcessIoCounters(p->h, &io);
            if (it->first || it->queue.running() || !got || io.WriteTransferCount - it->written > 64 * 1024)
                startScan(it->scan, it.key());
            it->written = io.WriteTransferCount;
            ++it;
        }

        // 3. Media Encoder: журнал очереди
        if (ameAlive)
        {
            const QDir root(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/Adobe/Adobe Media Encoder"));
            for (const QString& ver : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            {
                const QString path = root.filePath(ver + QStringLiteral("/AMEEncodingLog.txt"));
                if (QFile::exists(path) && !d->ame.contains(path))
                    d->ame[path].tail.path = path;
            }
        }
        for (auto it = d->ame.begin(); it != d->ame.end(); ++it)
        {
            for (const QString& l : it->tail.read())
                it->log.line(l, now);
            const Outcome o = it->log.poll(now);
            Job j;
            j.key = QStringLiteral("ame");
            j.app = App::MediaEncoder;
            j.start = it->log.start();
            j.exe = ameExe;
            j.output = it->log.output();
            if (o.ready && it->primed)
                out.finished.append({j, o.end, o.at});
            it->primed = true;
            // Незакрытая очередь из прошлого запуска — не рендер: программа с тех пор перезапускалась
            const bool fresh = std::any_of(d->procs.cbegin(), d->procs.cend(), [&j](const Impl::Proc& p) { return p.app == App::MediaEncoder && p.start <= j.start + 1000; });
            if (it->log.running() && ameAlive && fresh)
            {
                for (auto b = progress.cbegin(); b != progress.cend(); ++b)
                {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(reinterpret_cast<HWND>(b.key()), &pid);
                    if (d->procs.contains(pid) && d->procs[pid].app == App::MediaEncoder)
                        j.pct = b.value();
                }
                out.running.append(j);
            }
        }
        if (!ameAlive)
            d->ame.clear();

        // 4. Unreal: журналы открытых проектов
        for (const QString& dir : std::as_const(ueDirs))
            for (const QFileInfo& fi : QDir(dir).entryInfoList({QStringLiteral("*.log")}, QDir::Files))
                if (!fi.fileName().contains(QLatin1String("-backup-")) && !d->ue.contains(fi.filePath()) && now - fi.lastModified().toMSecsSinceEpoch() < 120000)
                    d->ue[fi.filePath()].tail.path = fi.filePath();
        Titles titles;
        if (!d->ue.isEmpty())
            EnumWindows(collectTitles, reinterpret_cast<LPARAM>(&titles));
        for (auto it = d->ue.begin(); it != d->ue.end();)
        {
            if (!ueDirs.contains(QFileInfo(it.key()).path())) // редактор закрыт или упал посреди рендера: исход неизвестен
            {
                for (const QString& l : it->tail.read()) // отдельный процесс рендера мог закрыться сразу после последней строки
                    it->log.line(l, now);
                const Outcome o = it->log.poll(now);
                if (o.ready && it->primed)
                    out.finished.append({Job{QStringLiteral("ue:") + it.key(), App::Unreal, it->log.start(), -1, 0, 0, it->exe, {}}, o.end, o.at});
                it = d->ue.erase(it);
                continue;
            }
            for (const QString& l : it->tail.read())
                it->log.line(l, now);
            Job j;
            j.key = QStringLiteral("ue:") + it.key();
            j.app = App::Unreal;
            j.start = it->log.start();
            j.index = it->log.index();
            j.count = it->log.count();
            for (auto p = d->procs.cbegin(); p != d->procs.cend(); ++p)
                if (p->app == App::Unreal && QFileInfo(p->cmd.project).path() + QStringLiteral("/Saved/Logs") == QFileInfo(it.key()).path())
                {
                    j.exe = p->exe;
                    if (titles.pct.contains(p.key()))
                    {
                        j.pct = titles.pct.value(p.key());
                        j.window = titles.window.value(p.key());
                    }
                }
            it->exe = j.exe;
            const Outcome o = it->log.poll(now);
            if (o.ready && it->primed)
                out.finished.append({j, o.end, o.at});
            it->primed = true;
            const bool fresh = std::any_of(d->procs.cbegin(), d->procs.cend(), [&j](const Impl::Proc& p) { return p.app == App::Unreal && p.start <= j.start + 1000; });
            if (it->log.running() && fresh)
                out.running.append(j);
            ++it;
        }

        // 5. Прогресс на кнопке: рендер из окна After Effects или Blender, если программа о нём сообщает
        for (auto b = progress.cbegin(); b != progress.cend(); ++b)
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(reinterpret_cast<HWND>(b.key()), &pid);
            const auto p = d->procs.constFind(pid);
            if (p == d->procs.cend() || p->job || !canWatch(p->exe) || (p->app != App::AfterEffects && p->app != App::Blender))
                continue;
            Impl::Btn& v = d->btns[b.key()];
            if (!v.start)
                v = {now, -1, p->exe, p->app};
            v.pct = b.value();
        }
        for (auto it = d->btns.begin(); it != d->btns.end();)
        {
            Job j{QStringLiteral("btn:") + QString::number(it.key()), it->app, it->start, it->pct, 0, 0, it->exe, {}, it.key()};
            if (progress.contains(it.key()))
            {
                if (now - it->start >= 10000) // короткий прогресс — это открытие файла, а не рендер
                    out.running.append(j);
                ++it;
                continue;
            }
            if (now - it->start >= 10000)
                out.finished.append({j, it->pct >= 99 && IsWindow(reinterpret_cast<HWND>(it.key())) ? End::Ended : End::Failed, now});
            it = d->btns.erase(it);
        }
        return out;
    }

    // ---------- самопроверка ----------

    QStringList selfTest()
    {
        QStringList bad;
        const auto check = [&bad](bool ok, const char* what) {
            if (!ok)
                bad.append(QString::fromUtf8(what));
        };
        const qint64 t0 = 1800000000000;

        // Media Encoder
        const auto ame = [&](const QStringList& ev, qint64 now) {
            AmeLog l;
            for (const QString& s : ev)
                l.line(s, now);
            return std::pair{l.poll(now), l};
        };
        const QString at = QStringLiteral("12/17/2026 07:53:10 PM : ");
        const qint64 ameAt = QDateTime(QDate(2026, 12, 17), QTime(19, 53, 10)).toMSecsSinceEpoch();
        auto a = ame({at + QStringLiteral("Queue Started"), QStringLiteral(" - Output File: D:\\Out\\ролик.mp4"), at + QStringLiteral("File Successfully Encoded")}, ameAt + 9000);
        check(!a.first.ready && a.second.running() && a.second.start() == ameAt && a.second.output() == QStringLiteral("D:\\Out\\ролик.mp4"), "AME: очередь ещё идёт");
        a = ame({at + QStringLiteral("Queue Started"), at + QStringLiteral("File Successfully Encoded"), at + QStringLiteral("Queue Stopped")}, ameAt + 1000);
        check(!a.first.ready && a.second.running(), "AME: сразу после остановки ждём");
        check(a.second.poll(ameAt + 5000).end == End::Done, "AME: готово");
        a = ame({at + QStringLiteral("Queue Started"), at + QStringLiteral("File Successfully Encoded"), at + QStringLiteral("Queue Stopped"), at + QStringLiteral("Encoding Failed")}, ameAt + 5000);
        check(a.first.ready && a.first.end == End::Failed, "AME: отменили — не «готово»");
        a = ame({at + QStringLiteral("Queue Started"), at + QStringLiteral("Queue Stopped")}, ameAt + 5000);
        check(a.first.ready && a.first.end == End::Failed, "AME: ни одного файла — не «готово»");
        a = ame({at + QStringLiteral("Очередь запущена"), at + QStringLiteral("Файл готов")}, ameAt + 5000);
        check(!a.first.ready && !a.second.running(), "AME: незнакомый язык — молчим");

        // Unreal: строки из настоящих журналов
        const auto ue = [&](const QStringList& msgs, qint64 after = 1000) {
            UeLog l;
            for (const QString& m : msgs)
                l.line(QStringLiteral("[2026.12.17-12.26.40:514][ 48]") + m, 0);
            const qint64 base = QDateTime(QDate(2026, 12, 17), QTime(12, 26, 40), QTimeZone::UTC).toMSecsSinceEpoch();
            const Outcome o = l.poll(base + after);
            return std::pair{o, l};
        };
        const QString c = QStringLiteral("LogMovieRenderPipeline: ");
        const QString start = c + QStringLiteral("MoviePipelineLinearExecutorBase starting 2 jobs."), job1 = c + QStringLiteral("MoviePipelineLinearExecutorBase starting job [1/2]"),
                      job2 = c + QStringLiteral("MoviePipelineLinearExecutorBase starting job [2/2]"),
                      last = c + QStringLiteral("[428906] Finished rendering last shot. Moving to Finalize to finish writing items to disk."),
                      comp = c + QStringLiteral("Movie Pipeline completed. Duration: +00:01:58.857"), graph = c + QStringLiteral("Movie Graph Render completed. Duration: +00:01:58.857"),
                      fin = c + QStringLiteral("MoviePipelineLinearExecutorBase finished 2 jobs in +00:02:02.197.");
        auto u = ue({start, job1, last, comp, job2, last});
        check(!u.first.ready && u.second.running() && u.second.index() == 2 && u.second.count() == 2, "UE: идёт второе задание");
        check(ue({start, job1, last, comp, job2, last, graph, fin}).first.end == End::Done, "UE: очередь готова");
        u = ue({start, job1, last, comp, job2, comp, fin});
        check(u.first.ready && u.first.end == End::Failed, "UE: второе задание отменили");
        const QString pie = c + QStringLiteral("PIE Ended while Movie Pipeline was still active. Stalling to do full shutdown.");
        check(ue({start, job1, last, comp, pie, job2, last, comp, pie, fin}).first.end == End::Done, "UE: просмотр закрылся после рендера — это не отмена");
        check(ue({start, job1, pie, comp, fin}).first.end == End::Failed && ue({start, job1, last, pie, comp, fin}).first.end == End::Failed, "UE: просмотр закрылся до конца рендера — отмена");
        check(ue({start, job2, last, comp}).first.ready == false, "UE: ждём конца очереди");
        u = ue({start, job2, last, comp}, 20000);
        check(u.first.ready && u.first.end == End::Ended, "UE: строки «finished» нет — без уверенности");
        u = ue({start, job2, comp}, 20000);
        check(u.first.ready && u.first.end == End::Failed, "UE: отменили, строки «finished» нет");
        check(ue({start, job1, last, comp, c + QStringLiteral("Error: disk full"), job2, last, comp, fin}).first.end == End::Ended, "UE: ошибка в журнале — без уверенности");
        check(!ue({QStringLiteral("LogPython: ") + start}).second.running(), "UE: чужая категория не считается");
        check(previewPercent(QStringLiteral("Movie Pipeline Render (Preview) [Job 1/2 Total] Current Job: 64% Completed.")) == 64 && previewPercent(QStringLiteral("Movie Maker 64% Completed")) == -1, "UE: процент из заголовка");

        // Очередь в окне After Effects
        {
            const QString part = QStringLiteral("X:\\Out\\ролик_1.26432.14564.m4v"), snd = QStringLiteral("X:\\Out\\ролик_1.26432.14564.aac"), mov = QStringLiteral("X:/Out/b.mov");
            check(aeOutput(part) == QStringLiteral("X:/Out/ролик_1.mp4") && aeOutput(mov) == mov && aeOutput(QStringLiteral("X:/v.2.mov")) == QStringLiteral("X:/v.2.mov"), "AE: имя готового файла");
            check(aeMedia(part) && !aeMedia(QStringLiteral("D:/Cache/a.aecache")) && !aeMedia(QStringLiteral("C:/Users/A/AppData/Local/x.wav")), "AE: кэш принят за ролик");
            const auto yes = [](const QString&) { return true; };
            const auto no = [](const QString&) { return false; };
            AeQueue q;
            q.files({}, t0, true);
            q.files({{mov, 500, 1000}}, t0 + 2000, false);
            check(!q.running(), "AE: файл просто открыт — не рендер");
            q.files({{mov, 500, 1000}}, t0 + 4000, false);
            check(!q.running() && !q.poll(t0 + 90000, yes).ready, "AE: файл не растёт — не рендер");
            q.files({{mov, 900, 1000}}, t0 + 6000, false);
            check(q.running() && q.start() == t0, "AE: рендер поверх старого файла — время от начала, а не от его создания");
            q.files({}, t0 + 8000, false);
            check(!q.poll(t0 + 9000, yes).ready, "AE: пауза между заданиями");
            q.files({{part, 100, t0 + 9000}, {snd, 5, t0 + 9000}}, t0 + 10000, false);
            check(q.running() && !q.poll(t0 + 60000, yes).ready && q.start() == t0 && q.output().endsWith(QStringLiteral("ролик_1.mp4")), "AE: второе задание очереди");
            q.files({}, t0 + 62000, false);
            const Outcome o = q.poll(t0 + 64000, yes);
            check(o.ready && o.end == End::Ended && o.at == t0 + 10000 && !q.running(), "AE: закончился");
            AeQueue r;
            r.files({{part, 100, t0 - 50000}}, t0, true);
            r.files({{part, 200, t0 - 50000}}, t0 + 2000, false);
            check(r.running() && r.start() == t0 - 50000, "AE: рендер начался раньше панели");
            r.files({}, t0 + 4000, false);
            check(r.poll(t0 + 9000, no).end == End::Failed, "AE: файла нет — не «готово»");
        }

        // Командные строки и исход aerender
        check(aerenderCmd({QStringLiteral("aerender"), QStringLiteral("-project"), QStringLiteral("a.aep"), QStringLiteral("-OUTPUT"), QStringLiteral("b.mov")}).output == QStringLiteral("b.mov")
                  && !aerenderCmd({QStringLiteral("aerender"), QStringLiteral("-help")}).render, "aerender: командная строка");
        check(blenderCmd({QStringLiteral("blender"), QStringLiteral("-b"), QStringLiteral("a.blend"), QStringLiteral("-a")}).render && !blenderCmd({QStringLiteral("blender"), QStringLiteral("a.blend")}).render
                  && !blenderCmd({QStringLiteral("blender"), QStringLiteral("-b"), QStringLiteral("a.blend"), QStringLiteral("-P"), QStringLiteral("x.py")}).render, "blender: командная строка");
        QTemporaryDir dir;
        const auto touch = [&dir](const QString& n, const QByteArray& data) {
            QFile f(dir.filePath(n));
            return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
        };
        touch(QStringLiteral("ok.mov"), "x");
        touch(QStringLiteral("empty.mov"), "");
        touch(QStringLiteral("f_0001.png"), "x");
        touch(QStringLiteral("bad.log"), "aerender ERROR: no comp");
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto aeEnd = [&](quint32 code, const QString& file, qint64 st, const QString& log = {}) {
            return aerenderEnd(code, {true, file.isEmpty() ? QString() : dir.filePath(file), log.isEmpty() ? QString() : dir.filePath(log), {}}, st);
        };
        check(aeEnd(0, QStringLiteral("ok.mov"), now - 60000) == End::Done && aeEnd(0, QStringLiteral("f_[####].png"), now - 60000) == End::Done, "aerender: файл на месте");
        check(aeEnd(1, QStringLiteral("ok.mov"), now - 60000) == End::Failed && aeEnd(0, QStringLiteral("нет.mov"), now - 60000) == End::Failed && aeEnd(0, QStringLiteral("empty.mov"), now - 60000) == End::Failed
                  && aeEnd(0, QStringLiteral("ok.mov"), now + 60000) == End::Failed && aeEnd(0, QStringLiteral("ok.mov"), now - 60000, QStringLiteral("bad.log")) == End::Failed, "aerender: код 0 без файла — не «готово»");
        check(aeEnd(0, {}, now - 60000) == End::Ended, "aerender без -output — без уверенности");

        // Серия, отсчёт и сон
        const auto jobOf = [&](const char* key, qint64 st) {
            Job j;
            j.key = QString::fromLatin1(key);
            j.start = st;
            return j;
        };
        const Job j1 = jobOf("1", t0), j2 = jobOf("2", t0 + 5000);
        const auto run = [&](std::initializer_list<Snap> snaps, bool sleep, bool full = false) {
            Tracker t;
            qint64 n = t0 + 10000;
            for (const Snap& s : snaps)
                t.update(s, n += 3000, sleep, full);
            return t;
        };
        const Snap both{{j1, j2}, {}, false}, one{{j2}, {{j1, End::Done, t0 + 15000}}, false}, fin2{{}, {{j2, End::Done, t0 + 18000}}, false}, none;
        check(run({both}, false).view().phase == Phase::Running && run({both}, false).view().more == 1, "серия: два рендера");
        check(run({both, one}, true).view().phase == Phase::Running, "серия: один закончил, второй идёт — сна нет");
        Tracker t = run({both, one, fin2}, true);
        check(t.view().phase == Phase::Countdown && t.view().sure && t.view().tookMs == 18000, "серия: всё готово — отсчёт");
        const qint64 sl = t.view().sleepAt;
        check(sl == t0 + 19000 + Tracker::CountdownMs && !t.takeSleep(sl - 1), "отсчёт 60 с");
        t.update(none, sl - 2000, true, false);
        check(t.view().phase == Phase::Countdown && t.takeSleep(sl + 100) && t.view().phase == Phase::Done && !t.takeSleep(sl + 200), "сон — один раз");
        t = run({both, one, fin2}, true);
        check(!t.takeSleep(sl + 100), "опрос устарел — сна нет");
        t = run({both, one, fin2}, true);
        t.cancelSleep();
        check(t.view().phase == Phase::Done && !t.takeSleep(sl + 100), "«Отменить»");
        t = run({both, one, fin2, both}, true);
        check(t.view().phase == Phase::Running && !t.takeSleep(sl + 100), "новый рендер снимает отсчёт");
        check(run({both, one, fin2}, false).view().phase == Phase::Done, "по умолчанию сна нет");
        check(run({both, one, fin2}, true, true).view().phase == Phase::Done, "на экране игра — сна нет");
        check(run({both, one, {{}, {{j2, End::Ended, t0 + 18000}}, false}}, true).view().phase == Phase::Done, "успех не подтверждён — сна нет");
        check(run({both, {{j2}, {{j1, End::Failed, t0 + 15000}}, false}, fin2}, true).view().phase == Phase::Done, "в серии был сбой — сна нет");
        check(run({both, one, {{}, {{j2, End::Failed, t0 + 18000}}, false}}, true).view().phase == Phase::None, "прерван — молчим");
        check(run({both, none}, true).view().phase == Phase::None, "исчез без исхода — молчим");
        check(run({both, one, {{}, {{j2, End::Done, t0 + 18000}}, true}}, true).view().phase == Phase::Done, "занят другой рендерер — сна нет");
        const Snap busy{{}, {}, true};
        check(run({both, one, fin2, busy}, true).view().phase == Phase::Countdown && run({both, one, fin2, busy, busy}, true).view().phase == Phase::Done, "другая программа загружена — отсчёт снят");
        t = run({both, one, fin2}, false);
        t.dismiss();
        check(t.view().phase == Phase::None, "✕ убирает остров");

        View v;
        v.phase = Phase::Running;
        v.job = j1;
        v.job.pct = 50;
        check(!leftText(v, t0 + 600000).isEmpty() && leftText(v, t0 + 5000).isEmpty(), "оценка остатка");
        v.job.count = 2;
        check(leftText(v, t0 + 600000).isEmpty(), "очередь: по одному проценту остаток не считаем");
        check(span(2538000, true) == QStringLiteral("00:42:18") && canWatch(QStringLiteral("C:/x/AfterFX.exe")) && !canWatch(QStringLiteral("C:/x/notepad.exe")), "подписи");
        Monitor().poll({}); // не падает на живой системе
        return bad;
    }
}
