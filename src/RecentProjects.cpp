#include "RecentProjects.h"
#include "Lang.h"
#include "Settings.h"
#include "Shell.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QMenu>
#include <QRegularExpression>
#include <QStringDecoder>
#include <algorithm>
#include <thread>

namespace
{
    using RecentProjects::App;
    using RecentProjects::Project;

    constexpr int kPerApp = 20;       // сколько проектов держим на программу (и на версию Unreal)
    constexpr int kPreviews = 16;     // миниатюр в памяти — не больше
    constexpr qint64 kFreshMs = 20000;

    QList<Project> g_cache;           // только поток интерфейса
    QElapsedTimer g_age;
    bool g_reading = false;
    bool g_fake = false;

    QByteArray readFile(const QString& path)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() > 16 * 1024 * 1024)
            return {};
        return f.readAll();
    }

    QString decodeText(const QByteArray& data)
    {
        // Unreal пишет ini в UTF-8, но при нелатинских путях — в UTF-16 с BOM
        const auto enc = QStringConverter::encodingForData(data);
        QStringDecoder dec(enc.value_or(QStringConverter::Utf8));
        return dec.decode(data);
    }

    QDateTime utc(const QString& s, const QString& format)
    {
        QDateTime t = QDateTime::fromString(s, format);
        if (!t.isValid())
            return {};
        t.setTimeZone(QTimeZone::UTC);
        return t.toLocalTime();
    }

    void scanUnreal(const QString& root, QList<Project>& out)
    {
        static const QRegularExpression rx(QStringLiteral(
            "^RecentlyOpenedProjectFiles=(?:\\(ProjectName=\"([^\"]+)\"(?:,LastOpenTime=([0-9.\\-]+))?\\)|\"?([^\"(\\r\\n]+\\.uproject)\"?)\\s*$"),
            QRegularExpression::MultilineOption);
        const QStringList versions = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& version : versions)
        {
            if (version.isEmpty() || !version.at(0).isDigit())
                continue;
            for (const char* cfg : {"WindowsEditor", "Windows"}) // Windows — это UE4
            {
                const QString ini = root + QLatin1Char('/') + version + QStringLiteral("/Saved/Config/") + QLatin1String(cfg)
                                    + QStringLiteral("/EditorSettings.ini");
                const QString text = decodeText(readFile(ini));
                auto it = rx.globalMatch(text);
                while (it.hasNext())
                {
                    const auto m = it.next();
                    Project p;
                    p.app = App::Unreal;
                    p.path = m.captured(1).isEmpty() ? m.captured(3) : m.captured(1);
                    p.opened = utc(m.captured(2), QStringLiteral("yyyy.MM.dd-HH.mm.ss"));
                    p.engine = version;
                    out.append(p);
                }
            }
        }
    }

    // Значение в настройках After Effects: куски в кавычках — текст как есть, между ними — байты шестнадцатерично
    QByteArray aeValue(const QByteArray& s)
    {
        QByteArray out, hex;
        bool quoted = false;
        for (const char c : s)
        {
            if (c == '"')
            {
                if (!quoted && !hex.isEmpty())
                {
                    out += QByteArray::fromHex(hex);
                    hex.clear();
                }
                quoted = !quoted;
            }
            else if (quoted)
                out += c;
            else if (std::isxdigit(static_cast<unsigned char>(c)))
                hex += c;
        }
        if (!hex.isEmpty())
            out += QByteArray::fromHex(hex);
        return out;
    }

    void parseAePrefs(const QByteArray& data, QList<Project>& out)
    {
        static const QRegularExpression rx(QStringLiteral("^\"MRU Project Path ID # (\\d+), (File Path|Last Opened)\" = "));
        QHash<int, Project> found;
        const QList<QByteArray> lines = data.split('\n');
        for (int i = 0; i < lines.size(); ++i)
        {
            QByteArray line = lines[i].trimmed();
            if (!line.startsWith("\"MRU Project Path ID"))
                continue;
            while (line.endsWith('\\') && i + 1 < lines.size()) // длинное значение продолжается на следующей строке
            {
                line.chop(1);
                line += lines[++i].trimmed();
            }
            const auto m = rx.match(QString::fromLatin1(line));
            if (!m.hasMatch())
                continue;
            const QByteArray raw = aeValue(line.mid(m.capturedEnd()));
            QStringDecoder utf8(QStringConverter::Utf8);
            QString value = utf8.decode(raw);
            if (utf8.hasError())
                value = QString::fromLocal8Bit(raw);
            Project& p = found[m.captured(1).toInt()];
            if (m.captured(2) == QLatin1String("File Path"))
                p.path = value;
            else
                p.opened = utc(value, QStringLiteral("yyyyMMdd'T'HHmmss"));
        }
        QList<int> ids = found.keys();
        std::sort(ids.begin(), ids.end());
        for (const int id : std::as_const(ids))
        {
            Project p = found.value(id);
            p.app = App::AfterEffects;
            if (!p.path.isEmpty())
                out.append(p);
        }
    }

    void scanAfterEffects(const QString& root, QList<Project>& out)
    {
        const QStringList versions = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& version : versions)
        {
            // Основной файл настроек (название зависит от языка); «…-indep-…», «…-effects» списка проектов не содержат
            const QDir dir(root + QLatin1Char('/') + version);
            const QStringList files = dir.entryList({QStringLiteral("Adobe After Effects *.txt")}, QDir::Files);
            for (const QString& file : files)
                if (!file.contains(QLatin1Char('-')))
                    parseAePrefs(readFile(dir.filePath(file)), out);
        }
    }

    App appOfFile(const QString& path)
    {
        if (path.endsWith(QStringLiteral(".uproject"), Qt::CaseInsensitive))
            return App::Unreal;
        if (path.endsWith(QStringLiteral(".aep"), Qt::CaseInsensitive) || path.endsWith(QStringLiteral(".aepx"), Qt::CaseInsensitive))
            return App::AfterEffects;
        return App::None;
    }

    // Запасной источник: ярлыки «Недавних» Windows — только для программы, чей собственный список прочитать не вышло
    void scanRecentFolder(const QString& dir, bool unreal, bool ae, QList<Project>& out)
    {
        if (dir.isEmpty() || (!unreal && !ae))
            return;
        const QFileInfoList links = QDir(dir).entryInfoList(
            {QStringLiteral("*.uproject.lnk"), QStringLiteral("*.aep.lnk"), QStringLiteral("*.aepx.lnk")}, QDir::Files | QDir::System, QDir::Time);
        for (const QFileInfo& link : links)
        {
            Project p;
            p.path = link.symLinkTarget();
            p.app = appOfFile(p.path);
            p.opened = link.lastModified();
            if ((p.app == App::Unreal && unreal) || (p.app == App::AfterEffects && ae))
                out.append(p);
        }
    }

    // Новые первыми; один файл — одна запись на версию Unreal
    void sortAndTrim(QList<Project>& list)
    {
        std::stable_sort(list.begin(), list.end(), [](const Project& a, const Project& b) {
            return (a.opened.isValid() ? a.opened.toMSecsSinceEpoch() : 0) > (b.opened.isValid() ? b.opened.toMSecsSinceEpoch() : 0);
        });
        QList<Project> out;
        QHash<QString, int> count;
        QSet<QString> seen;
        for (Project& p : list)
        {
            const QString group = QString::number(int(p.app)) + p.engine;
            const QString key = group + p.path.toLower();
            if (seen.contains(key) || count.value(group) >= kPerApp)
                continue;
            seen.insert(key);
            const QFileInfo fi(p.path);
            if (!fi.isFile())
                continue;
            ++count[group];
            p.name = p.app == App::Unreal ? fi.completeBaseName() : fi.fileName();
            out.append(p);
        }
        list = out;
    }

    void loadPreviews(QList<Project>& list)
    {
        QHash<QString, QImage> done;
        for (Project& p : list)
        {
            if (p.app != App::Unreal)
                continue;
            const QString shot = QFileInfo(p.path).absolutePath() + QStringLiteral("/Saved/AutoScreenshot.png");
            if (!QFileInfo(shot).isFile())
                continue;
            p.thumbnail = shot;
            if (!done.contains(shot))
            {
                if (done.size() >= kPreviews)
                    continue;
                QImageReader reader(shot);
                const QSize size = reader.size();
                if (size.isValid())
                    reader.setScaledSize(size.scaled(320, 180, Qt::KeepAspectRatioByExpanding));
                done.insert(shot, reader.read());
            }
            p.preview = done.value(shot);
        }
    }
}

namespace RecentProjects
{
Notifier* notifier()
{
    static Notifier n;
    return &n;
}

App appOf(const QString& exeOrName)
{
    const QString file = QFileInfo(QDir::fromNativeSeparators(exeOrName)).fileName().toLower();
    if (file == QLatin1String("afterfx.exe"))
        return App::AfterEffects;
    if (file.startsWith(QLatin1String("unrealeditor")) || file.startsWith(QLatin1String("ue4editor")))
        return App::Unreal;
    if (file == QLatin1String("epicgameslauncher.exe")) // Unreal обычно запускают через него
        return App::Unreal;
    if (file.endsWith(QLatin1String(".exe")))
        return App::None;
    if (exeOrName.contains(QStringLiteral("After Effects"), Qt::CaseInsensitive))
        return App::AfterEffects;
    if (exeOrName.contains(QStringLiteral("Unreal Editor"), Qt::CaseInsensitive)
        || exeOrName.contains(QStringLiteral("Unreal Engine"), Qt::CaseInsensitive)
        || exeOrName.contains(QStringLiteral("Epic Games Launcher"), Qt::CaseInsensitive))
        return App::Unreal;
    return App::None;
}

Sources systemSources()
{
    const QString local = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    const QString roaming = QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA"));
    if (local.isEmpty() || roaming.isEmpty())
        return {};
    return {local + QStringLiteral("/UnrealEngine"), roaming + QStringLiteral("/Adobe/After Effects"),
            roaming + QStringLiteral("/Microsoft/Windows/Recent")};
}

QList<Project> scan(const Sources& from)
{
    QList<Project> list;
    if (!from.unreal.isEmpty())
        scanUnreal(from.unreal, list);
    if (!from.ae.isEmpty())
        scanAfterEffects(from.ae, list);
    const bool hasUnreal = std::any_of(list.cbegin(), list.cend(), [](const Project& p) { return p.app == App::Unreal; });
    const bool hasAe = std::any_of(list.cbegin(), list.cend(), [](const Project& p) { return p.app == App::AfterEffects; });
    scanRecentFolder(from.recent, !hasUnreal, !hasAe, list);
    sortAndTrim(list);
    loadPreviews(list);
    return list;
}

QList<Project> all()
{
    QList<Project> out;
    if (!Settings::get().recentProjects)
        return out;
    QSet<QString> seen;
    for (const Project& p : std::as_const(g_cache))
        if (!seen.contains(p.path.toLower()))
        {
            seen.insert(p.path.toLower());
            out.append(p);
        }
    return out;
}

MenuEntries addToMenu(QMenu& menu, const Item& program, int max)
{
    MenuEntries out;
    // Плитку могли переименовать, поэтому смотрим и на сам файл, и на имя ярлыка, и на подпись
    QList<Project> list;
    for (const QString& key : {WinShell::fileLocation(program), QFileInfo(program.path).completeBaseName(), program.name})
        if (list.isEmpty() && appOf(key) != App::None)
            list = forProgram(key, max);
    if (list.isEmpty())
        return out;
    menu.addAction(TXT("Недавние проекты"))->setEnabled(false);
    for (const Project& p : std::as_const(list))
        out.append({menu.addAction(QString(p.name).replace(QLatin1Char('&'), QLatin1String("&&")) + QLatin1Char('\t') + when(p.opened)), p});
    menu.addSeparator();
    return out;
}

bool openChosen(const MenuEntries& entries, const QAction* chosen)
{
    for (const auto& [action, project] : entries)
        if (action == chosen)
        {
            open(project);
            return true;
        }
    return false;
}

QList<Project> forProgram(const QString& exeOrName, int max)
{
    const App app = appOf(exeOrName);
    if (app == App::None || !Settings::get().recentProjects)
        return {};
    // Версия Unreal из пути («…/UE_5.7/…») или названия; у After Effects список общий
    static const QRegularExpression ver(QStringLiteral("(?:UE_|Unreal (?:Engine|Editor) )(\\d\\.\\d+)"), QRegularExpression::CaseInsensitiveOption);
    const QString engine = app == App::Unreal ? ver.match(exeOrName).captured(1) : QString();
    QList<Project> out;
    for (const Project& p : engine.isEmpty() ? all() : g_cache)
        if (out.size() < max && p.app == app && (engine.isEmpty() || p.engine == engine))
            out.append(p);
    return out;
}

void refresh(bool force)
{
    if (!Settings::get().recentProjects || g_fake || g_reading || !QCoreApplication::instance() || (!force && g_age.isValid() && g_age.elapsed() < kFreshMs))
        return;
    g_reading = true;
    const Sources from = systemSources();
    std::thread([from] {
        const QList<Project> list = scan(from);
        if (QCoreApplication* app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [list] {
                g_reading = false;
                g_age.start();
                if (g_fake)
                    return;
                const bool same = list.size() == g_cache.size()
                                  && std::equal(list.cbegin(), list.cend(), g_cache.cbegin(), [](const Project& a, const Project& b) {
                                         return a.path == b.path && a.opened == b.opened && a.engine == b.engine;
                                     });
                g_cache = list;
                if (!same)
                    emit notifier()->changed();
            }, Qt::QueuedConnection);
    }).detach();
}

Item toItem(const Project& p)
{
    return {p.name, p.path, {}, {}};
}

void open(const Project& p)
{
    WinShell::launch(toItem(p));
}

QString when(const QDateTime& t)
{
    if (!t.isValid())
        return {};
    const QDate day = t.date(), today = QDate::currentDate();
    if (day == today)
        return TXT("сегодня");
    if (day == today.addDays(-1))
        return TXT("вчера");
    return day.toString(day.year() == today.year() ? QStringLiteral("dd.MM") : QStringLiteral("dd.MM.yy"));
}

void setFake(const QList<Project>& list)
{
    g_fake = true;
    g_cache = list;
    emit notifier()->changed();
}
}
