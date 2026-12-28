#include "WelcomeApply.h"

#include "Settings.h"
#include "Skin.h"
#include "TaskbarModel.h"

namespace
{
    const char* kFavoritesId = "welcome-favorites";

    bool samePath(const QString& a, const QString& b)
    {
        return QString(a).replace(QLatin1Char('\\'), QLatin1Char('/')).compare(
                   QString(b).replace(QLatin1Char('\\'), QLatin1Char('/')), Qt::CaseInsensitive) == 0;
    }

    bool widgetOn(const Settings& s, const QString& id)
    {
        // Буфер обмена — это ещё и кнопка слева (история), даже если отдельного виджета нет
        return s.widgetCfg(id).mode != 0 || (id == QLatin1String("clipboard") && s.clipboardHistory);
    }
}

namespace Wizard
{
    QStringList widgetIds()
    {
        return {QStringLiteral("clock"), QStringLiteral("player"), QStringLiteral("mixer"), QStringLiteral("sysmon"),
                QStringLiteral("weather"), QStringLiteral("notes"), QStringLiteral("timer"), QStringLiteral("clipboard")};
    }

    namespace
    {
        constexpr int SideGap = 10;   // FloatingPanel::Gap
        struct Need
        {
            const char* id;
            int width, height, least;
        };
        // Порядок — как в WidgetRegistry, размеры — defaultSize и minSize самих виджетов
        constexpr Need Needs[] = {{"mixer", 300, 240, 86}, {"sysmon", 300, 186, 67}, {"notes", 300, 320, 180}, {"clock", 300, 396, 112},
                                  {"clipboard", 300, 340, 140}, {"timer", 300, 340, 260}, {"player", 300, 320, 70}, {"weather", 300, 274, 126}};
    }

    int menuWidth(const QStringList& widgets, int width, int screenWidth)
    {
        int widest = 0;
        for (const Need& n : Needs)
            if (widgets.contains(QLatin1String(n.id)))
                widest = qMax(widest, n.width);
        const int room = screenWidth - 2 * (widest + SideGap);
        return widest > 0 && room >= 1000 ? qMin(width, room) : width;   // уже 1000 меню тесно — пусть лучше значки
    }

    QList<Spot> place(const QStringList& widgets, const QSize& menu, int screenWidth)
    {
        QList<const Need*> column;
        for (const Need& n : Needs)
            if (widgets.contains(QLatin1String(n.id)))
                column << &n;
        QList<Spot> out;
        QStringList folded;
        const int side = (screenWidth - menu.width()) / 2 - SideGap;
        for (qsizetype i = column.size() - 1; i >= 0; --i)   // по ширине не встанет — остальных не теснит
            if (column[i]->width > side)
                folded.prepend(QLatin1String(column.takeAt(i)->id));
        while (true)
        {
            out.clear();
            int top[3] = {};
            bool all = true;
            for (const Need* n : std::as_const(column))
            {
                bool put = false;
                for (const int s : {2, 1})
                    if (const int room = menu.height() - top[s]; !put && room >= n->least)
                    {
                        const int h = qMin(n->height, room);
                        out.append({QLatin1String(n->id), s, QRect(s == 2 ? menu.width() + SideGap : -SideGap - n->width, top[s], n->width, h)});
                        top[s] += h + SideGap;
                        put = true;
                    }
                all = all && put;
            }
            if (all)
                break;
            folded.prepend(QLatin1String(column.takeLast()->id));   // не хватило высоты — уступает последний
        }
        constexpr int Cell = 48, Step = 56;
        for (qsizetype i = 0; i < folded.size(); ++i)
            out.append({folded[i], 0, QRect(menu.width() - int(folded.size() - i) * Step + Step - Cell, -Step, Cell, Cell)});
        return out;
    }

    QStringList panelIds()
    {
        return {QStringLiteral("clock"), QStringLiteral("tray"), QStringLiteral("net"), QStringLiteral("sound"),
                QStringLiteral("lang"), QStringLiteral("battery"), QStringLiteral("player"), QStringLiteral("mic"),
                QStringLiteral("sysmon"), QStringLiteral("notes"), QStringLiteral("timer"), QStringLiteral("search"),
                QStringLiteral("context")};
    }

    Choice current(const Settings& s, bool autostart, bool again)
    {
        Choice c;
        const QList<TaskbarItem> items = Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet);
        for (const QString& id : panelIds())
            if (std::any_of(items.begin(), items.end(), [&id](const TaskbarItem& it) { return it.widgetId == id; }))
                c.panel << id;
        c.skin = s.skin;
        c.theme = s.theme;
        c.labels = s.showLabels;
        c.fill = s.tileFill != 0;
        c.language = s.language;
        c.autostart = autostart;
        if (!again)
        {
            applySet(c, MenuOnly);
            return c;
        }
        for (const QString& id : widgetIds())
            if (widgetOn(s, id))
                c.widgets << id;
        c.taskbar = s.taskbarEnabled;
        c.winKey = s.winKey && s.startMenuKind == 0;
        c.windowsPins = false;
        c.start11 = false;
        return c;
    }

    void applySet(Choice& c, Set set)
    {
        c.taskbar = set == MenuAndPanel;
    }

    void apply(Settings& s, const Choice& was, const Choice& now, bool again)
    {
        const bool skinChanged = !again || now.skin != was.skin;
        if (skinChanged && !s.restoreStyle(now.skin))
        {
            Skin::select(now.skin);
            Skin::current().preset(s);
            s.preset = 1;
        }
        // Стиль принёс свои значения — выбранное в мастере ставим поверх
        if (skinChanged || now.fill != was.fill)
            s.tileFill = now.fill ? (s.tileFill ? s.tileFill : 1) : 0;
        if (skinChanged || now.labels != was.labels)
            s.showLabels = now.labels;
        if (!again || now.theme != was.theme)
            s.theme = now.theme;
        if (!again || now.language != was.language)
            s.language = now.language;

        for (const QString& id : widgetIds())
        {
            const bool on = now.widgets.contains(id);
            if (again && on == was.widgets.contains(id))
                continue;
            if (id == QLatin1String("clipboard"))
                s.clipboardHistory = on;
            if (!on && s.widgetCfg(id).mode == 0)
                continue;
            WidgetCfg& w = s.editWidget(id);
            if (!on)
                w.mode = 0;
            else if (w.mode == 0)
                w.mode = 2; // справа от меню: колонку раскладывает само меню, виджеты не накладываются
            s.syncWidgetStack(id);
        }

        if (!again || now.taskbar != was.taskbar)
            s.taskbarEnabled = now.taskbar;
        if (now.panel != was.panel)   // состав не тронули — не записываем его как свой
        {
            const bool own = s.taskbarItemsSet;
            QList<TaskbarItem> items = Taskbar::sanitize(s.taskbarItems, own);
            for (const QString& id : panelIds())
            {
                const bool on = now.panel.contains(id);
                if (on == was.panel.contains(id))
                    continue;
                const auto indexOf = [&items](const QString& w) {
                    for (int i = 0; i < items.size(); ++i)
                        if (items[i].widgetId == w)
                            return i;
                    return -1;
                };
                const int at = indexOf(id);
                if (!on && at >= 0)
                    Taskbar::removeAt(items, at);
                const Taskbar::Kind* k = Taskbar::kind(id);
                if (!on || at >= 0 || !k)
                    continue;
                // Стандартная панель: новое встаёт перед треем, часы остаются с краю. Свою расстановку не раздвигаем — в конец
                const int tray = own ? -1 : indexOf(QStringLiteral("tray")), clock = own ? -1 : indexOf(QStringLiteral("clock"));
                items.insert(tray >= 0 ? tray : clock >= 0 ? clock : int(items.size()),
                             {Taskbar::newInstanceId(items, id), id, k->defSpan});
            }
            s.taskbarItems = items;
            s.taskbarItemsSet = true;
        }
        if (!again || now.winKey != was.winKey)
        {
            s.winKey = now.winKey;
            if (now.winKey)
                s.startMenuKind = 0;
        }
    }

    void giveBack(Settings& s)
    {
        s.startMenuKind = 1;
        s.taskbarEnabled = false;
    }

    bool givenBack(const Settings& s)
    {
        return s.startMenuKind == 1 && !s.taskbarEnabled;
    }

    bool isPinned(const QList<Layout>& layouts, const Item& app)
    {
        // Одна программа бывает закреплена ярлыком, exe или адресом из списка приложений — тогда узнаём по названию
        const auto same = [&app](const Item& it) {
            return samePath(it.path, app.path) || (!app.name.isEmpty() && it.name.compare(app.name, Qt::CaseInsensitive) == 0);
        };
        for (const Layout& l : layouts)
            for (const Group& g : l.groups)
                for (const Tab& tab : g.tabs)
                    for (const Tile& t : tab.tiles)
                    {
                        if (same(t.item))
                            return true;
                        for (const Item& child : t.children)
                            if (same(child))
                                return true;
                    }
        return false;
    }

    int addFavorites(QList<Layout>& layouts, int active, const QList<Item>& apps, const QString& title)
    {
        QList<Tile> add;
        for (const Item& a : apps)
            if (!isPinned(layouts, a))
                add.append(Tile{a, TileSize::Medium});
        if (add.isEmpty())
            return 0;

        // Своя прежняя группа — по id, иначе по названию
        for (Layout& l : layouts)
            for (Group& g : l.groups)
                if (g.id == QLatin1String(kFavoritesId))
                {
                    g.tabs.first().tiles += add;
                    return int(add.size());
                }
        for (Layout& l : layouts)
            for (Group& g : l.groups)
                for (Tab& tab : g.tabs)
                    if (tab.title == title || tab.title == QStringLiteral("Избранное") || tab.title == QStringLiteral("Favorites"))
                    {
                        tab.tiles += add;
                        return int(add.size());
                    }
        Group fav;
        fav.id = QLatin1String(kFavoritesId);
        fav.title() = title;
        fav.width = 8;
        fav.tiles() = add;
        layouts[active].groups.prepend(fav);
        return int(add.size());
    }
}
