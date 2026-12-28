#pragma once
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QSet>
#include <QString>
#include <functional>

// Ярлыки из «Недавних» Windows (%APPDATA%\Microsoft\Windows\Recent): общий источник виджета «Недавние» и ряда внизу меню.
// Только чтение. exists() у сетевой цели может висеть секундами — вызывать не в потоке интерфейса.
struct RecentLink
{
    QString target;     // файл или папка
    QString link;       // сам ярлык
    QDateTime used;     // когда открывали (время ярлыка)
    bool dir = false;
};

inline QString recentLinksDir()
{
    const QString appData = qEnvironmentVariable("APPDATA");
    return appData.isEmpty() ? QString() : appData + QStringLiteral("/Microsoft/Windows/Recent");
}

// Новые первыми, только существующие. accept — отсеять цель до обращения к диску (например, сетевую)
inline QList<RecentLink> readRecentLinks(const QString& dir, int maxLinks, int maxOut,
                                         const std::function<bool(const QString&)>& accept = {})
{
    QList<RecentLink> out;
    if (dir.isEmpty())
        return out;
    // Dirs нужен: ярлык на папку Qt считает папкой
    QFileInfoList list = QDir(dir).entryInfoList({QStringLiteral("*.lnk")}, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    if (list.size() > maxLinks)
        list = list.mid(0, maxLinks);
    QSet<QString> seen;
    for (const QFileInfo& lnk : std::as_const(list))
    {
        if (out.size() >= maxOut)
            break;
        const QString target = QFileInfo(lnk.absoluteFilePath()).symLinkTarget();
        if (target.isEmpty() || seen.contains(target.toLower()) || (accept && !accept(target)))
            continue;
        const QFileInfo ti(target);
        if (!ti.exists())
            continue;
        seen.insert(target.toLower());
        out.append({target, lnk.absoluteFilePath(), lnk.lastModified(), ti.isDir()});
    }
    return out;
}
