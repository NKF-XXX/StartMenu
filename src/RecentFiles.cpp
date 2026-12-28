#include "RecentFiles.h"
#include "Settings.h"
#include "widgets/PathCheck.h"
#include "widgets/RecentLinks.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHash>
#include <QSettings>
#include <QTemporaryDir>
#include <thread>

#include <objbase.h>
#include <shlwapi.h>

namespace
{
    constexpr int MaxLinks = 150;
    QList<RecentFiles::File> g_cache;   // только поток интерфейса
    bool g_loading = false;

    bool allowed()
    {
        // «Показывать недавно открытые элементы» в Параметрах Windows
        const QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"), QSettings::NativeFormat);
        return Settings::get().recentProjects && reg.value(QStringLiteral("Start_TrackDocs"), 1).toInt() != 0;
    }

    QString programOf(const QString& suffix)
    {
        wchar_t buf[MAX_PATH] = {};
        DWORD size = MAX_PATH;
        const std::wstring ext = (QLatin1Char('.') + suffix).toStdWString();
        if (suffix.isEmpty() || FAILED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_EXECUTABLE, ext.c_str(), nullptr, buf, &size)))
            return {};
        return QFileInfo(QString::fromWCharArray(buf)).fileName().toLower();
    }

    QList<RecentFiles::File> scan(const QString& dir)
    {
        QList<RecentFiles::File> out;
        QHash<QString, QString> programs;
        for (const RecentLink& l : readRecentLinks(dir, MaxLinks, MaxLinks, [](const QString& t) { return !isRemotePath(t); }))
        {
            const QFileInfo fi(l.target);
            const QString ext = fi.suffix().toLower();
            if (!l.dir && !programs.contains(ext))
                programs.insert(ext, programOf(ext));
            const QString exe = l.dir ? QStringLiteral("explorer.exe") : programs.value(ext);
            if (!exe.isEmpty())
                out.append({fi.fileName().isEmpty() ? QDir::toNativeSeparators(l.target) : fi.fileName(), l.target, exe, l.used});
        }
        return out;
    }
}

namespace RecentFiles
{
void refresh()
{
    static QElapsedTimer last;
    if (!allowed())
    {
        g_cache.clear();
        return;
    }
    if (g_loading || (last.isValid() && last.elapsed() < 20000))
        return;
    last.start();
    g_loading = true;
    std::thread([dir = recentLinksDir()] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const QList<File> found = scan(dir);
        if (SUCCEEDED(co))
            CoUninitialize();
        if (QCoreApplication* app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [found] {
                g_cache = found;
                g_loading = false;
            }, Qt::QueuedConnection);
    }).detach();
}

QList<File> pick(const QList<File>& all, const QString& exe, int max)
{
    const QString name = QFileInfo(QDir::fromNativeSeparators(exe)).fileName().toLower();
    QList<File> out;
    for (const File& f : all)
        if (!name.isEmpty() && f.exe == name && out.size() < max)
            out.append(f);
    return out;
}

QList<File> forProgram(const QString& exe, int max)
{
    return allowed() ? pick(g_cache, exe, max) : QList<File>();
}

QStringList selfTest()
{
    QStringList bad;
    const QList<File> all{{QStringLiteral("a.txt"), QStringLiteral("C:/a.txt"), QStringLiteral("notepad.exe"), {}},
                          {QStringLiteral("b.png"), QStringLiteral("C:/b.png"), QStringLiteral("photos.exe"), {}},
                          {QStringLiteral("c.txt"), QStringLiteral("C:/c.txt"), QStringLiteral("notepad.exe"), {}}};
    const QList<File> got = pick(all, QStringLiteral("C:\\Windows\\NOTEPAD.EXE"), 5);
    if (got.size() != 2 || got[0].name != QLatin1String("a.txt") || pick(all, QStringLiteral("C:\\Windows\\notepad.exe"), 1).size() != 1
        || !pick(all, {}, 5).isEmpty())
        bad << QStringLiteral("недавние файлы: отбор по программе");
    // Настоящий разбор ярлыка: папка относится к Проводнику
    QTemporaryDir tmp;
    QDir(tmp.path()).mkpath(QStringLiteral("links"));
    QDir(tmp.path()).mkpath(QStringLiteral("work"));
    QFile::link(tmp.filePath(QStringLiteral("work")), tmp.filePath(QStringLiteral("links/work.lnk")));
    const QList<File> read = scan(tmp.filePath(QStringLiteral("links")));
    if (read.size() != 1 || read[0].name != QLatin1String("work") || pick(read, QStringLiteral("C:/Windows/explorer.exe"), 5).size() != 1)
        bad << QStringLiteral("недавние файлы: ярлык папки не прочитан");
    if (programOf(QStringLiteral("nosuchext123")).contains(QLatin1String("notepad")) || !programOf({}).isEmpty())
        bad << QStringLiteral("недавние файлы: неизвестное расширение ни к кому не относится");
    return bad;
}
}
