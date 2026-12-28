#include "WidgetCatalog.h"

#include "Lang.h"
#include "Settings.h"
#include "TaskbarModel.h"

#include <algorithm>

namespace WidgetCatalog
{
    const QList<Entry>& all()
    {
        static const QList<Entry> list = {
            {QStringLiteral("player"), QStringLiteral("player"), QStringLiteral("player"), [] { return TXT("Плеер"); }},
            {QStringLiteral("mic"), QStringLiteral("mic"), QStringLiteral("mic"), [] { return TXT("Микрофон"); }},
            {QStringLiteral("monitor"), QStringLiteral("sysmon"), QStringLiteral("sysmon"), [] { return TXT("Монитор"); }},
            {QStringLiteral("ailimits"), QStringLiteral("claudelimits"), QStringLiteral("ailimits"), [] { return TXT("Лимиты ИИ"); }},
            {QStringLiteral("energy"), QStringLiteral("energy"), QStringLiteral("energy"), [] { return TXT("Электричество"); }},
        };
        return list;
    }

    const Entry* find(const QString& uid)
    {
        for (const Entry& e : all())
            if (e.uid == uid)
                return &e;
        return nullptr;
    }

    const Entry* byMenuId(const QString& menuId)
    {
        for (const Entry& e : all())
            if (e.menuId == menuId)
                return &e;
        return nullptr;
    }

    const Entry* byKind(const QString& taskbarKind)
    {
        for (const Entry& e : all())
            if (e.taskbarKind == taskbarKind)
                return &e;
        return nullptr;
    }

    int placement(const Settings& s, const QString& uid)
    {
        const Entry* e = find(uid);
        if (!e)
            return 0;
        int bits = s.widgetCfg(e->menuId).mode != 0 ? Menu : 0;
        for (const TaskbarItem& it : s.taskbarItems)
            if (it.widgetId == e->taskbarKind)
                return bits | Panel;
        return bits;
    }

    bool setPlacement(Settings& s, const QString& uid, int bits)
    {
        const Entry* e = find(uid);
        if (!e)
            return false;
        // Меню
        WidgetCfg& cfg = s.editWidget(e->menuId);
        if (bits)
            cfg.last = {}; // место выбрали заново — прежнее больше не нужно
        if (!(bits & Menu))
            cfg.mode = 0;
        else if (cfg.mode == 0)
            cfg.mode = DefaultMenuMode;
        // Панель
        const bool has = std::any_of(s.taskbarItems.cbegin(), s.taskbarItems.cend(), [e](const TaskbarItem& it) { return it.widgetId == e->taskbarKind; });
        if ((bits & Panel) && !has && !cfg.panelSpot.isEmpty()) // уже стоял на панели — на прежнее место
        {
            for (const QJsonValue& v : std::as_const(cfg.panelSpot))
            {
                TaskbarItem t = TaskbarItem::fromJson(v.toObject());
                if (t.widgetId != e->taskbarKind)
                    continue;
                if (std::any_of(s.taskbarItems.cbegin(), s.taskbarItems.cend(), [&t](const TaskbarItem& o) { return o.instanceId == t.instanceId; }))
                    t.instanceId = Taskbar::newInstanceId(s.taskbarItems, t.widgetId);
                s.taskbarItems.insert(std::clamp<qsizetype>(v.toObject()["at"].toInt(), 0, s.taskbarItems.size()), t);
            }
            cfg.panelSpot = {};
            s.taskbarItems = Taskbar::sanitize(s.taskbarItems, true);
            s.taskbarItemsSet = true;
        }
        else if ((bits & Panel) && !has)
        {
            const Taskbar::Kind* k = Taskbar::kind(e->taskbarKind);
            TaskbarItem t{Taskbar::newInstanceId(s.taskbarItems, e->taskbarKind), e->taskbarKind, k ? k->defSpan : 1};
            // Место по умолчанию: плеер и монитор — у левого края, лимиты — у правого; микрофон и электричество — к системным значкам (перед часами)
            t.edge = (e->uid == QLatin1String("player") || e->uid == QLatin1String("monitor")) ? 1 : 2;
            qsizetype at = s.taskbarItems.size();
            if (e->uid == QLatin1String("mic") || e->uid == QLatin1String("energy"))
                for (qsizetype i = 0; i < s.taskbarItems.size(); ++i)
                    if (s.taskbarItems[i].widgetId == QLatin1String("clock"))
                    {
                        at = i;
                        t.edge = s.taskbarItems[i].edge;
                        break;
                    }
            s.taskbarItems.insert(at, t);
            s.taskbarItems = Taskbar::sanitize(s.taskbarItems, true);
            s.taskbarItemsSet = true;
        }
        else if (!(bits & Panel) && has)
        {
            cfg.panelSpot = {};
            for (int i = 0; i < s.taskbarItems.size(); ++i)
                if (s.taskbarItems[i].widgetId == e->taskbarKind)
                {
                    QJsonObject o = s.taskbarItems[i].toJson();
                    o["at"] = i;
                    cfg.panelSpot.append(o);
                }
            for (int i = int(s.taskbarItems.size()) - 1; i >= 0; --i)
                if (s.taskbarItems[i].widgetId == e->taskbarKind)
                    Taskbar::removeAt(s.taskbarItems, i);
            s.taskbarItemsSet = true;
        }
        return true;
    }
}
