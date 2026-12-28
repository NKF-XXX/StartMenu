#include "RecentApps.h"
#include "DayStats.h"
#include "RecentProjects.h"

#include <QSet>
#include <utility>

QList<Item> RecentApps::pick(const QList<Item>& all, const QStringList& preferred, const QDateTime& now, const QList<Item>* test)
{
    QList<Item> out;
    QSet<QString> seen;
    const auto add = [&out, &seen](const Item& it) {
        if (out.size() < 3 && !seen.contains(it.path.toLower()))
        {
            seen.insert(it.path.toLower());
            out << it;
        }
    };
    const auto byName = [&add, &all](const QString& name) {
        if (name.size() < 3)
            return;
        const Item* best = nullptr;
        for (const Item& it : all)
        {
            if (it.name.compare(name, Qt::CaseInsensitive) == 0)
            {
                add(it);
                return;
            }
            if (name.size() >= 4 && it.name.contains(name, Qt::CaseInsensitive) && (!best || it.name.size() > best->name.size()))
                best = &it; // «After Effects» → самая свежая «Adobe After Effects 2026»
        }
        if (best)
            add(*best);
    };
    for (const QString& path : preferred)
        for (const Item& it : all)
            if (!path.isEmpty() && it.path.compare(path, Qt::CaseInsensitive) == 0)
                add(it);
    if (test)
    {
        for (const Item& it : *test)
            add(it);
        return out;
    }
    const DayStats::Day today = DayStats::current(now);
    for (const DayStats::App& a : today.apps)
        byName(a.name);
    const auto projects = RecentProjects::all();
    for (const RecentProjects::Project& p : projects)
        byName(p.app == RecentProjects::App::Unreal ? QStringLiteral("Unreal Editor") : QStringLiteral("After Effects"));
    return out;
}
