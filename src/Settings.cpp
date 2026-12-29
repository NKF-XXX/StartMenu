#include "Settings.h"
#include "Cities.h"
#include "Config.h"
#include "PaperTint.h"
#include "Skin.h"
#include "TaskbarModel.h"
#include "UserIsland.h"
#include "Theme.h"
#include "widgets/WidgetRegistry.h"

#include <utility>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>
#include <QTime>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace
{
    QColor colorFrom(const QJsonValue& v, const QColor& def)
    {
        const QColor c = QColor::fromString(v.toString());
        return c.isValid() ? c : def;
    }

    int pct(int percent) { return std::clamp(percent, 0, 100) * 255 / 100; }
}

WidgetPos WidgetPos::fromJson(const QJsonValue& v)
{
    const QJsonObject o = v.toObject();
    WidgetPos p;
    if (o.contains(QStringLiteral("dx")) && o.contains(QStringLiteral("dy")))
    {
        p.set = true;
        p.dx = std::clamp(o["dx"].toInt(), -20000, 20000);
        p.dy = std::clamp(o["dy"].toInt(), -20000, 20000);
    }
    return p;
}

QJsonValue WidgetPos::toJson() const
{
    if (!set)
        return QJsonObject();
    return QJsonObject{{"dx", dx}, {"dy", dy}};
}

WidgetCfg WidgetCfg::fromJson(const QString& id, const QJsonValue& v)
{
    const QJsonObject o = v.toObject();
    WidgetCfg c;
    c.id = id;
    c.mode = std::clamp(o["mode"].toInt(0), 0, 4);
    c.back = std::clamp(o["back"].toInt(3), 1, 3);
    c.pos =WidgetPos::fromJson(o["pos"]);
    c.size = QSize(std::clamp(o["w"].toInt(0), 0, 10000), std::clamp(o["h"].toInt(0), 0, 10000));
    c.collapsed = o["collapsed"].toBool(false);
    if (!c.mode)
        c.last = o["last"].toObject();
        c.panelSpot = o["panelSpot"].toArray();
    return c;
}

void WidgetCfg::placeAt(int side, const QPoint& offset)
{
    if (side == 1 || side == 2)
        mode = back = side;
    else
    {
        mode = back = 3;
        pos = WidgetPos{true, offset.x(), offset.y()};
    }
}

QJsonValue WidgetCfg::toJson() const
{
    QJsonObject o{{"mode", mode}, {"pos", pos.toJson()}};
    if (back != 3)
        o["back"] = back;
    if (size.width() > 0)
        o["w"] = size.width();
    if (size.height() > 0)
        o["h"] = size.height();
    if (collapsed)
        o["collapsed"] = true;
    if (!mode && !last.isEmpty())
        o["last"] = last;
    if (!panelSpot.isEmpty())
        o["panelSpot"] = panelSpot;
    return o;
}

TaskbarItem TaskbarItem::fromJson(const QJsonObject& e)
{
    return {e["id"].toString(), e["w"].toString(), e["span"].toInt(1), e["edge"].toInt(0), e["join"].toInt(-1), e["dx"].toInt(0), e["anc"].toInt(0), e["vdx"].toInt(0), e["vanc"].toInt(0),
            std::clamp(e["vjoin"].toInt(-2), -2, 1), std::clamp(e["vedge"].toInt(-1), -1, 2), std::max(-1, e["vord"].toInt(-1))};
}

QJsonObject TaskbarItem::toJson() const
{
    QJsonObject o{{"id", instanceId}, {"w", widgetId}, {"span", span}};
    if (edge != 0)
        o["edge"] = edge;
    if (join != -1)
        o["join"] = join;
    if (anchor != 0)
    {
        o["anc"] = anchor;
        o["dx"] = dx;
    }
    if (join2 != -2)
        o["vjoin"] = join2;
    if (edge2 != -1)
        o["vedge"] = edge2;
    if (ord2 != -1)
        o["vord"] = ord2;
    if (anchor2 != 0)
    {
        o["vanc"] = anchor2;
        o["vdx"] = dx2;
    }
    return o;
}

static void turnItems(QList<TaskbarItem>& items)
{
    for (TaskbarItem& it : items)
    {
        std::swap(it.anchor, it.anchor2);
        std::swap(it.dx, it.dx2);
        const int join = it.join2 == -2 ? it.join : it.join2, edge = it.edge2 == -1 ? it.edge : it.edge2;
        it.join2 = std::exchange(it.join, join);
        it.edge2 = std::exchange(it.edge, edge);
    }
    // Порядок у каждой ориентации свой; добавленные позже встают за тем, за кем стоят сейчас
    QList<std::pair<int, int>> order; // место там, место здесь
    int last = -1;
    for (int i = 0; i < items.size(); ++i)
        order.append({last = items[i].ord2 >= 0 ? items[i].ord2 : last, i});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    QList<TaskbarItem> sorted;
    for (const auto& [there, here] : std::as_const(order))
    {
        sorted.append(items[here]);
        sorted.last().ord2 = here;
    }
    items = sorted;
}

// В файле «anc/dx» — места лежачей панели, «vanc/vdx» — стоячей; в памяти anchor/dx — всегда той, что сейчас на экране
void Settings::alignItems(bool vertical) const
{
    if (itemsVertical == vertical)
        return;
    itemsVertical = vertical;
    turnItems(taskbarItems);
    turnItems(taskbarItems2);
}

// Второй панели её список нужен под обычным именем: тогда весь код состава работает с ним сам
void Settings::swapPanels() const
{
    std::swap(taskbarItems, taskbarItems2);
    std::swap(taskbarItemsSet, taskbarItems2Set);
    panelsSwapped = !panelsSwapped;
}

DeskItem DeskItem::fromJson(const QJsonValue& v)
{
    const QJsonObject o = v.toObject();
    DeskItem i;
    i.id = o["id"].toString();
    i.screen = o["screen"].toString();
    i.primary = o["primary"].toBool(true);
    i.pos = QPoint(std::clamp(o["x"].toInt(0), -100000, 100000), std::clamp(o["y"].toInt(0), -100000, 100000));
    i.placed = o.contains("x") && o.contains("y");
    i.row = o["row"].toBool(false);
    i.size = QSize(std::clamp(o["w"].toInt(0), 0, 10000), std::clamp(o["h"].toInt(0), 0, 10000));
    i.top = o["top"].toBool(false);
    i.fixed = o["fixed"].toBool(false);
    return i;
}

QJsonValue DeskItem::toJson() const
{
    QJsonObject o{{"id", id}, {"screen", screen}, {"primary", primary}};
    if (placed)
    {
        o["x"] = pos.x();
        o["y"] = pos.y();
    }
    if (row)
        o["row"] = true;
    if (size.width() > 0)
        o["w"] = size.width();
    if (size.height() > 0)
        o["h"] = size.height();
    if (top)
        o["top"] = true;
    if (fixed)
        o["fixed"] = true;
    return o;
}

bool Settings::onDesktop(const QString& id) const
{
    return std::any_of(desktopWidgets.cbegin(), desktopWidgets.cend(), [&](const DeskItem& i) { return i.id == id; });
}

const WidgetCfg& Settings::widgetCfg(const QString& id) const
{
    for (const WidgetCfg& c : widgets)
        if (c.id == id)
            return c;
    static const WidgetCfg none;
    return none;
}

const WidgetStack* Settings::widgetStack(const QString& id) const
{
    for (const WidgetStack& s : widgetStacks)
        if (s.ids.contains(id))
            return &s;
    return nullptr;
}

void Settings::leaveWidgetStack(const QString& id)
{
    for (int i = int(widgetStacks.size()) - 1; i >= 0; --i)
    {
        WidgetStack& s = widgetStacks[i];
        const int at = int(s.ids.indexOf(id));
        if (at < 0)
            continue;
        s.ids.removeAt(at);
        if (s.top == id && !s.ids.isEmpty())
            s.top = s.ids[at % s.ids.size()];
        if (s.ids.size() < 2)
            widgetStacks.removeAt(i);
    }
}

bool Settings::joinWidgetStack(const QString& id, const QString& host, const QSize& size)
{
    const WidgetCfg place = widgetCfg(host);
    if (id == host || place.mode < 1 || place.mode > 3)
        return false;
    const WidgetStack* mine = widgetStack(id);
    if (mine && mine->ids.contains(host))
        return false;
    const QStringList add = mine ? mine->ids : QStringList{id};
    for (const QString& a : add)
        leaveWidgetStack(a);
    int at = -1;
    for (int i = 0; i < widgetStacks.size(); ++i)
        if (widgetStacks[i].ids.contains(host))
            at = i;
    if (at < 0)
    {
        at = int(widgetStacks.size());
        widgetStacks.append(WidgetStack{{host}, host, place.mode});
    }
    WidgetStack& s = widgetStacks[at];
    int pos = int(s.ids.indexOf(host)) + 1;
    for (const QString& a : add)
        s.ids.insert(pos++, a);
    s.top = id;
    WidgetCfg& c = editWidget(host);
    c.size = size;
    c.collapsed = false;
    syncWidgetStack(host);
    return true;
}

void Settings::syncWidgetStack(const QString& id)
{
    const WidgetCfg c = widgetCfg(id);
    if (c.mode < 1 || c.mode > 3)
    {
        leaveWidgetStack(id);
        return;
    }
    for (WidgetStack& s : widgetStacks)
    {
        if (!s.ids.contains(id))
            continue;
        s.mode = c.mode;
        for (const QString& other : std::as_const(s.ids))
        {
            WidgetCfg& o = editWidget(other);
            o = c;
            o.id = other;
        }
        return;
    }
}

void Settings::sanitizeWidgetStacks()
{
    QStringList seen;
    for (int i = 0; i < widgetStacks.size();)
    {
        WidgetStack& s = widgetStacks[i];
        s.ids.removeIf([&](const QString& id) {
            if (id.isEmpty() || seen.contains(id) || widgetCfg(id).mode != s.mode)
                return true;
            seen << id;
            return false;
        });
        if (s.mode < 1 || s.mode > 3 || s.ids.size() < 2)
        {
            widgetStacks.removeAt(i);
            continue;
        }
        if (!s.ids.contains(s.top))
            s.top = s.ids.first();
        ++i;
    }
}

WidgetCfg& Settings::editWidget(const QString& id)
{
    for (WidgetCfg& c : widgets)
        if (c.id == id)
            return c;
    WidgetCfg c;
    c.id = id;
    widgets.append(c);
    return widgets.last();
}

Settings& Settings::get()
{
    static Settings s;
    return s;
}

QString Settings::filePath()
{
    // Для самопроверок: STARTMENU_SETTINGS_FILE — другой файл вместо настоящего settings.json
    const QString over = qEnvironmentVariable("STARTMENU_SETTINGS_FILE");
    if (!over.isEmpty())
        return over;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + "/settings.json";
}

void Settings::readLook(const QJsonObject& o)
{
    if (preset = o["preset"].toInt(o.isEmpty() ? 1 : 0); preset >= 2 && preset <= 4) // таких наборов больше нет: вид остаётся, набор — «Свои настройки»
        preset = 0;
    // файл без поля «preset» (старый) — это «Свои настройки»
    background = colorFrom(o["background"], background);
    opacity = o["opacity"].toInt(opacity);
    effect = Effect(std::clamp(o["effect"].toInt(int(effect)), 0, 3));
    blurRadius = o["blurRadius"].toInt(blurRadius);
    glassStrength = std::clamp(o["glassStrength"].toInt(glassStrength), 0, 100);
    glassFilm = std::clamp(o["glassFilm"].toInt(glassFilm), 0, 100);
    glassFilmAll = o["glassFilmAll"].toBool(glassFilmAll);
    radius = o["radius"].toInt(radius);
    accent = colorFrom(o["accent"], accent);
    systemAccent = o["systemAccent"].toBool(systemAccent);
    textColor = colorFrom(o["textColor"], textColor);
    groupColor = colorFrom(o["groupColor"], groupColor);
    groupOpacity = o["groupOpacity"].toInt(groupOpacity);
    tileOpacity = o["tileOpacity"].toInt(tileOpacity);
    border = o["border"].toBool(border);
    cell = o["cell"].toInt(cell);
    showLabels = o["showLabels"].toBool(showLabels);
    adaptive = o["adaptive"].toBool(adaptive);
    fontPx = o["fontPx"].toInt(fontPx);
    animation = Animation(std::clamp(o["animation"].toInt(int(animation)), 0, 2));
    animationMs = o["animationMs"].toInt(animationMs);
    tileFill = std::clamp(o["tileFill"].toInt(o["tileIconFill"].toBool() ? 1 : 0), 0, 2); // старый флаг → «цвет иконки»
    tileFillOpacity = std::clamp(o["tileFillOpacity"].toInt(tileFillOpacity), 0, 100);
}

QJsonObject Settings::lookJson() const
{
    return QJsonObject{
        {"preset", preset},
        {"background", background.name()},   {"opacity", opacity},
        {"effect", int(effect)},             {"blurRadius", blurRadius}, {"glassStrength", glassStrength}, {"glassFilm", glassFilm}, {"glassFilmAll", glassFilmAll},
        {"radius", radius},                  {"accent", accent.name()},
        {"systemAccent", systemAccent},      {"textColor", textColor.name()},
        {"groupColor", groupColor.name()},   {"groupOpacity", groupOpacity},
        {"tileOpacity", tileOpacity},        {"border", border},
        {"cell", cell},                      {"showLabels", showLabels},
        {"adaptive", adaptive},              {"fontPx", fontPx},
        {"animation", int(animation)},       {"animationMs", animationMs},
        {"tileFill", tileFill},              {"tileFillOpacity", tileFillOpacity},
    };
}

bool Settings::restoreStyle(int newSkin)
{
    const QJsonValue v = styles.value(QString::number(newSkin));
    skin = newSkin;
    if (!v.isObject())
        return false;
    readLook(v.toObject());
    return true;
}

void Settings::restoreMenuEffect()
{
    if (taskbarMatch == 1 || taskbarMenuEffect < 0)
        return;
    effect = static_cast<Effect>(taskbarMenuEffect);
    taskbarMenuEffect = -1;
}

void Settings::load()
{
    *this = Settings(); // всё, чего нет в файле, — по умолчанию
    QJsonObject o = readJsonOrBackup(filePath(), &loadFailed); // файл занят или испорчен — берём запасную копию
    const bool blank = o.isEmpty(); // запомнить сейчас: правки ниже добавляют в объект пустые ключи

    skin = std::clamp(o["skin"].toInt(skin), 0, 4);
    language = o["language"].toString(language);
    styles = o["styles"].toObject();
    if (!o["bentoV2"].toBool(false))
    {
        // Bento стал со скруглением 20 px: стекло Windows умеет только 8, поэтому прежнее умолчание меняем на своё размытие
        auto renew = [](QJsonObject& look) {
            if (look["effect"].toInt() == int(Effect::Acrylic) && look["radius"].toInt() == 20)
                look["effect"] = int(Effect::Blur);
        };
        if (skin == 2)
            renew(o);
        if (QJsonObject bento = styles["2"].toObject(); !bento.isEmpty())
        {
            renew(bento);
            styles["2"] = bento;
        }
    }
    if (!o["glassV2"].toBool(false))
    {
        // «Стекло» стало одной пластиной с малыми углами: прежние умолчания меняем на новые, своё не трогаем
        auto renew = [](QJsonObject& look) {
            if (look["radius"].toInt() == 22)
                look["radius"] = 8;
            if (look["blurRadius"].toInt() == 14)
                look["blurRadius"] = 10;
        };
        if (skin == 4)
            renew(o);
        if (QJsonObject glass = styles["4"].toObject(); !glass.isEmpty())
        {
            renew(glass);
            styles["4"] = glass;
        }
    }
    if (!o["fluentV2"].toBool(false))
    {
        // Fluent: углы как в Windows 11; меняем только прежнее умолчание
        auto renew = [](QJsonObject& look) {
            if (look["radius"].toInt() == 12)
                look["radius"] = 8;
        };
        if (skin == 3)
            renew(o);
        if (QJsonObject fluent = styles["3"].toObject(); !fluent.isEmpty())
        {
            renew(fluent);
            styles["3"] = fluent;
        }
    }
    readLook(blank ? QJsonObject() : o);
    avatarPath = o["avatarPath"].toString();
    width = o["width"].toInt(width);
    height = o["height"].toInt(height);
    position = Position(std::clamp(o["position"].toInt(int(position)), 0, 2));
    bottomGap = o["bottomGap"].toInt(bottomGap);
    startMenuKind = std::clamp(o["startMenuKind"].toInt(startMenuKind), 0, 1);
    winKey = o["winKey"].toBool(winKey);
    folderView = std::clamp(o["folderView"].toInt(folderView), 0, 2);
    linkView = std::clamp(o["linkView"].toInt(linkView), 0, 2);
    startButton = o["startButton"].toBool(startButton);
    recentProjects = o["recentProjects"].toBool(recentProjects);
    closeOnLaunch = o["closeOnLaunch"].toBool(closeOnLaunch);
    tileHoverZoom = o["tileHoverZoom"].toBool(tileHoverZoom);
    tileZoomSize = std::clamp(o["tileZoomSize"].toInt(tileZoomSize), 5, 30);
    tileZoomMs = std::clamp(o["tileZoomMs"].toInt(tileZoomMs), 50, 500);
    iconFilmMenu = std::clamp(o["iconFilmMenu"].toInt(iconFilmMenu), 0, 2);
    iconFilmPanel = std::clamp(o["iconFilmPanel"].toInt(iconFilmPanel), 0, 2);
    recentQueries = o["recentQueries"].toBool(recentQueries);
    recentRow = o["recentRow"].toBool(recentRow);
    newGroupHint = o["newGroupHint"].toBool(newGroupHint);
    hiddenApps.clear();
    for (const QJsonValue& v : o["hiddenApps"].toArray())
        if (const QString e = v.toString(); !e.isEmpty() && !hiddenApps.contains(e))
            hiddenApps.append(e);
    fileSearch = o["fileSearch"].toBool(fileSearch);
    searchEngine = o["searchEngine"].toString(searchEngine);
    searchSites = o["searchSites"].toVariant().toStringList();
    countdownMain = o["countdownMain"].toString(countdownMain);
    islandsWidgetOff = o["islandsWidgetOff"].toVariant().toStringList();
    standby = o["standby"].toBool(standby);
    reserveMemory = o["reserveMemory"].toBool(reserveMemory);
    // Виджеты; записи неизвестных этой версии виджетов тоже сохраняем — они вернутся в файл как были
    const QJsonObject wo = o["widgets"].toObject();
    for (auto it = wo.begin(); it != wo.end(); ++it)
        if (!it.key().isEmpty())
            widgets.append(WidgetCfg::fromJson(it.key(), it.value()));
    for (const QJsonValue& v : o["widgetStacks"].toArray())
    {
        const QJsonObject so = v.toObject();
        WidgetStack s;
        for (const QJsonValue& id : so["ids"].toArray())
            s.ids << id.toString();
        s.top = so["top"].toString();
        s.mode = so["mode"].toInt(3);
        widgetStacks.append(s);
    }
    sanitizeWidgetStacks();
    desktopWidgets.clear();
    for (const QJsonValue& v : o["desktopWidgets"].toArray())
        if (const DeskItem i = DeskItem::fromJson(v); !i.id.isEmpty() && !onDesktop(i.id))
            desktopWidgets.append(i);
    // Файл до реестра виджетов: микшер жил в widgetMixer / widgetMixerPos
    if (!wo.contains(QStringLiteral("mixer")) && (o.contains(QStringLiteral("widgetMixer")) || o.contains(QStringLiteral("widgetMixerPos"))))
    {
        WidgetCfg& mixer = editWidget(QStringLiteral("mixer"));
        mixer.mode = std::clamp(o["widgetMixer"].toInt(0), 0, 3);
        mixer.pos = WidgetPos::fromJson(o["widgetMixerPos"]);
    }
    mediaPlayer = std::clamp(o["mediaPlayer"].toInt(mediaPlayer), 0, 2);
    mediaArt = std::clamp(o["mediaArt"].toInt(mediaArt), 0, 1);
    mediaArtOpacity = std::clamp(o["mediaArtOpacity"].toInt(mediaArtOpacity), 10, 100);
    mediaWave = o["mediaWave"].toBool(mediaWave);
    mediaGlow = o["mediaGlow"].toBool(mediaGlow);
    mediaGlowLevel = std::clamp(o["mediaGlowLevel"].toInt(mediaGlowLevel), 1, 100);
    playerSpill = o["playerSpill"].toBool(playerSpill);
    playerSpillLevel = std::clamp(o["playerSpillLevel"].toInt(playerSpillLevel), 1, 100);
    snapWidgets = o["snapWidgets"].toBool(snapWidgets);
    widgetFold = std::clamp(o["widgetFold"].toInt(widgetFold), 0, 3);
    mediaColor = o["mediaColor"].toInt(mediaColor) == 1; // в файле число: раньше 0 значило «акцент стиля»
    clipboardHistory = o["clipboardHistory"].toBool(clipboardHistory);
    linkBrowser = o["linkBrowser"].toString();
    systemMonitor = o["systemMonitor"].toBool(systemMonitor);
    monitorMetrics = std::clamp(o["monitorMetrics"].toInt(monitorMetrics), 0, 31);
    statusBar = o["statusBar"].toBool(statusBar);
    statusTip = o["statusTip"].toBool(statusTip);
    statusClock = o["statusClock"].toBool(statusClock);
    statusVersion = o["statusVersion"].toBool(statusVersion);
    {
        // Боковая панель. Чужие и повторные записи отбрасываем; «Параметры», «Питание» и разделитель скрыть нельзя.
        QStringList seen;
        for (const QJsonValue& v : o["sidebarLayout"].toArray())
        {
            const QJsonObject e = v.toObject();
            const QString id = e["id"].toString();
            if (id.isEmpty() || seen.contains(id))
                continue;
            seen.append(id);
            const bool fixed = id == QLatin1String("settings") || id == QLatin1String("power") || id == QLatin1String("spacer");
            sideLayout.append({id, fixed || e["on"].toBool(true)});
        }
        for (const QJsonValue& v : o["sidebarCustom"].toArray())
        {
            if (sideCustom.size() >= 8)
                break;
            const QJsonObject c = v.toObject();
            SideCustom b{c["id"].toString(), c["name"].toString(), c["tip"].toString(), c["glyph"].toString(),
                         c["icon"].toString(), c["path"].toString(), c["args"].toString()};
            const bool dup = std::any_of(sideCustom.cbegin(), sideCustom.cend(), [&](const SideCustom& x) { return x.id == b.id; });
            if (!b.id.isEmpty() && !b.path.isEmpty() && !dup)
                sideCustom.append(b);
        }
    }
    {
        taskbarEnabled = o["taskbarEnabled"].toBool(taskbarEnabled);
        taskbarHideNative = o["taskbarHideNative"].toBool(taskbarHideNative);
        taskbarReserve = o["taskbarReserve"].toBool(taskbarReserve);
        taskbarShelfX = std::max(-1, o["taskbarShelfX"].toInt(-1));
        taskbarWaitX = std::max(-1, o["taskbarWaitX"].toInt(-1));
        taskbarWaitSideX = std::max(-1, o["taskbarWaitSideX"].toInt(-1));
        taskbarShelfSideX = std::max(-1, o["taskbarShelfSideX"].toInt(-1));
        taskbarSide = std::clamp(o["taskbarSide"].toInt(0), 0, 3);
        taskbarScreens = std::clamp(o["taskbarScreens"].toInt(0), 0, 3);
        taskbarScreenApps = std::clamp(o["taskbarScreenApps"].toInt(1), 0, 2);
        taskbarAutoHide = std::clamp(o["taskbarAutoHide"].toInt(0), 0, 2);
        taskbarInk = o["taskbarInk"].toBool(true);
        taskbarHoverFx = std::clamp(o["taskbarHoverFx"].toInt(0), 0, 2);
        taskbarStyle = std::clamp(o["taskbarStyle"].toInt(0), 0, 4);
        taskbarTheme = std::clamp(o["taskbarTheme"].toInt(-1), -1, 2);
        panelAccent = std::clamp(o["panelAccent"].toInt(0), 0, 1);
        taskbarMode = std::clamp(o["taskbarMode"].toInt(0), 0, 2);
        taskbarLook = std::clamp(o["taskbarLook"].toInt(1), 0, 4);
        taskbarMatch = std::clamp(o["taskbarMatch"].toInt(0), 0, 2);
        taskbarBlur = o["taskbarBlur"].toBool(true);
        taskbarMenuEffect = std::clamp(o["taskbarMenuEffect"].toInt(-1), -1, 3);
        restoreMenuEffect();
        taskbarOpacity = std::clamp(o["taskbarOpacity"].toInt(86), 0, 100);
        taskbarCells36V1 = o["taskbarCells36V1"].toBool(false);
        taskbarCalWeeks = o["taskbarCalWeeks"].toBool(false);
        taskbarAmbient = o["taskbarAmbient"].toBool(false);
        taskbarAmbientLevel = std::clamp(o["taskbarAmbientLevel"].toInt(40), 1, 100);
        taskbarSoundExpand = o["taskbarSoundExpand"].toBool(true);
        taskbarSoundBtns = o["taskbarSoundBtns"].toInt(63) & 63;
        if (taskbarSoundBtns == 0)
            taskbarSoundBtns = 63;
        taskbarSoundHintSeen = o["taskbarSoundHintSeen"].toBool(false);
        taskbarClockNearV1 = o["taskbarClockNearV1"].toBool(false);
        taskbarPrivacyDot = o["taskbarPrivacyDot"].toBool(true);
        taskbarClockWeather = o["taskbarClockWeather"].toBool(false);
        taskbarShotIsland = o["taskbarShotIsland"].toBool(true);
        taskbarCopyIsland = o["taskbarCopyIsland"].toBool(false);
        taskbarCapsule = o["taskbarCapsule"].toBool(true);
        taskbarGraphs = o["taskbarGraphs"].toBool(true);
        taskbarLyrics = o["taskbarLyrics"].toBool(false);
        taskbarLyricsLight = std::clamp(o["taskbarLyricsLight"].toInt(0), 0, 1);
        taskbarLyricsDelay = std::clamp(o["taskbarLyricsDelay"].toInt(0), -20, 20);
        taskbarCapsIsland = o["taskbarCapsIsland"].toBool(false);
        taskbarColorIsland = o["taskbarColorIsland"].toBool(true);
        taskbarShelf = o["taskbarShelf"].toBool(true);
        taskbarIslands = o["taskbarIslands"].toBool(false);
        UserIsland::setEnabled(taskbarIslands); // до разбора taskbarItems: от этого зависит, какие виды есть
        taskbarAuto = o["taskbarAuto"].toString(QStringLiteral("wav"));
        taskbarDownloads = o["taskbarDownloads"].toBool(true);
        taskbarWait = o["taskbarWait"].toBool(true);
        taskbarAttention = std::clamp(o["taskbarAttention"].toInt(0), 0, 2);
        taskbarEdge = o["taskbarEdge"].toBool(true);
        taskbarPalette = o["taskbarPalette"].toBool(true);
        taskbarReturn = o["taskbarReturn"].toBool(true);
        taskbarAppIslands = o["taskbarAppIslands"].toBool(true);
        taskbarAppItems.clear();
        const QJsonObject appItems = o["taskbarAppItems"].toObject();
        for (auto it = appItems.begin(); it != appItems.end(); ++it)
            if (const int mask = it.value().toInt() & 15; mask != 0)
                taskbarAppItems.insert(it.key(), mask);
        calendarLink = o["calendarLink"].toString();
        taskbarProgress = o["taskbarProgress"].toBool(true);
        taskbarBadges = o["taskbarBadges"].toBool(true);
        taskbarAppVolume = o["taskbarAppVolume"].toBool(true);
        taskbarMiddleClose = o["taskbarMiddleClose"].toBool(false);
        taskbarNumbers = o["taskbarNumbers"].toBool(true);
        taskbarNotify = o["taskbarNotify"].toBool(true);
        taskbarRender = o["taskbarRender"].toBool(true);
        taskbarRenderSleep = o["taskbarRenderSleep"].toBool(false);
        taskbarGameBar = std::clamp(o["taskbarGameBar"].toInt(0), 0, 1);
        taskbarGameItems = std::clamp(o["taskbarGameItems"].toInt(1), 0, 1);
        taskbarTimerTear = std::clamp(o["taskbarTimerTear"].toInt(300), 100, 800);
        taskbarFocusMin = o["taskbarFocusMin"].toInt(50);
        if (taskbarFocusMin != 25 && taskbarFocusMin != 90)
            taskbarFocusMin = 50;
        taskbarTrayColor = std::clamp(o["taskbarTrayColor"].toInt(1), 0, 1);
        taskbarItemsSet = o.contains("taskbarItems");
        taskbarItems.clear();
        itemsVertical = false;
        for (const QJsonValue& v : o["taskbarItems"].toArray())
            taskbarItems.append(TaskbarItem::fromJson(v.toObject()));
        // Единые виджеты: общие настройки и миграция (один раз; при непрочитанном файле — нет)
        sysmonMetrics = sysmonMask(o["sysmonMetrics"].toInt(sysmonMetrics));
        sysmonNet = o["sysmonNet"].toBool((sysmonMetrics & 15) == 15);
        limitsServices = limitsMask(o["limitsServices"].toInt(limitsServices));
        clockZones = clockZonesFrom(o["clockZones"], clockZones);
        if (o.contains(QStringLiteral("taskbarCities")))
        taskbarCities = o["taskbarCities"].toBool();
    else
    {
        // Раньше у панели был свой список: он главный, свои города виджета добавляются следом, стандартные — нет
        const QStringList panel = clockZonesFrom(o["taskbarZones"], {});
        taskbarCities = !panel.isEmpty();
        if (taskbarCities)
        {
            QStringList all = panel;
            if (clockZones != Settings().clockZones)
                for (const QString& z : std::as_const(clockZones))
                    if (all.size() < ClockZonesMax
                        && std::none_of(all.cbegin(), all.cend(), [&z](const QString& have) { return have.section(QLatin1Char('|'), 0, 0) == z.section(QLatin1Char('|'), 0, 0); }))
                        all.append(z);
            clockZones = all;
        }
    }
        widgetsUnifiedV1 = o["widgetsUnifiedV1"].toBool(false);
        if (!widgetsUnifiedV1 && !loadFailed && !o.isEmpty())
        {
            // Копию файла до объединения (settings.before-widgets.json) делает первая запись — save(); просто чтение файл не трогает
            unifiedUnsaved = unifyWidgets(*this);
            widgetsUnifiedV1 = true;
        }
        taskbarItems = Taskbar::sanitize(taskbarItems, taskbarItemsSet);
        taskbarFreeV2 = o["taskbarFreeV2"].toBool(false);
        if (!taskbarFreeV2)
        {
            Taskbar::migrateFreePositions(taskbarItems); // прежние якоря писались у всех сдвинутых островов: один раз сбрасываем
            taskbarFreeV2 = true;
        }
        taskbarTrayOpen = std::clamp(o["taskbarTrayOpen"].toInt(0), 0, 1);
        taskbarTrayNewFold = o["taskbarTrayNewFold"].toBool(false);
        taskbarTrayAdded = o["taskbarTrayAdded"].toBool(false);
        taskbarTrayAll = o["taskbarTrayAll"].toBool(true);
        taskbarTrayNative = o["taskbarTrayNative"].toBool(true);
        taskbarTrayMaxV2 = o["taskbarTrayMaxV2"].toBool(false);
        if (!taskbarTrayMaxV2)
        {
            Taskbar::migrateTrayMax(taskbarItems); // раньше умолчанием было «до 8 значков» — теперь «все»
            taskbarTrayMaxV2 = true;
        }
        if (!taskbarTrayAdded)
        {
            // Список сохранён до появления «Трея»: один раз вставляем его (дальше человек вправе убрать)
            if (taskbarItemsSet)
                taskbarItems = Taskbar::insertTray(taskbarItems);
            taskbarTrayAdded = true;
        }
        taskbarItems2Set = o.contains("taskbarItems2");
        taskbarItems2.clear();
        for (const QJsonValue& v : o["taskbarItems2"].toArray())
            taskbarItems2.append(TaskbarItem::fromJson(v.toObject()));
        taskbarItems2 = taskbarItems2Set ? Taskbar::sanitize(taskbarItems2, true) : Taskbar::defaults2();
        alignItems(taskbarSide >= 2);
        if (secondPanel && taskbarScreens == 3)
            swapPanels();
        taskbarPins.clear();
        for (const QJsonValue& v : o["taskbarPins"].toArray())
            if (!v.toString().isEmpty() && !taskbarPins.contains(v.toString(), Qt::CaseInsensitive))
                taskbarPins.append(v.toString());
        readTray(o);
    }
    readMixer(o);
    theme = std::clamp(o["theme"].toInt(theme), 0, 3);
    lightFromMin = std::clamp(o["lightFromMin"].toInt(lightFromMin), 0, 24 * 60 - 1);
    darkFromMin = std::clamp(o["darkFromMin"].toInt(darkFromMin), 0, 24 * 60 - 1);
    themeFade = o["themeFade"].toBool(themeFade);
    // Раньше всё движение выключало «Как появляется меню: без анимации»
    noMotion = o["noMotion"].toBool(!o.isEmpty() && (animation == Animation::None || animationMs <= 0));
    showHints = o["showHints"].toBool(showHints);
    powerLock = o["powerLock"].toBool(powerLock);
    powerSignOut = o["powerSignOut"].toBool(powerSignOut);
    powerSleep = o["powerSleep"].toBool(powerSleep);
    powerHibernate = o["powerHibernate"].toBool(powerHibernate);
    powerRestart = o["powerRestart"].toBool(powerRestart);
    powerShutdown = o["powerShutdown"].toBool(powerShutdown);
    // Согласие на лимиты ИИ: ключа нет (файл от старой версии) — выставляем один раз по признакам, что виджетами уже пользовались
    if (o.contains(QLatin1String("limitsConsent")))
    {
        limitsConsent = o["limitsConsent"].toBool(false);
        limitsConsentMigrated = o["limitsConsentMigrated"].toBool(false);
    }
    else if (!o.isEmpty())
    {
        bool cache = false;
        if (qEnvironmentVariableIsEmpty("STARTMENU_SETTINGS_FILE")) // самопроверки не должны зависеть от настоящего кэша
            for (const QString& id : limitsWidgetIds())
            {
                QFile f(limitsDataPath(id));
                if (!f.open(QIODevice::ReadOnly))
                    continue;
                const QJsonObject lo = QJsonDocument::fromJson(f.readAll()).object();
                cache = cache || lo.value(QLatin1String("enabled")).toBool(false) || !lo.value(QLatin1String("cache")).toObject().isEmpty();
            }
        limitsConsent = limitsConsentMigrated = limitsUsedBefore(o, cache);
    }
    checkUpdates = o["checkUpdates"].toBool(checkUpdates);
    hiddenUpdate = o["hiddenUpdate"].toString();
    lastSeenVersion = o["lastSeenVersion"].toString();
    showWhatsNew = o["showWhatsNew"].toBool(true);
    autoUpdate = o["autoUpdate"].toBool(false);
    lastAutoUpdate = o["lastAutoUpdate"].toInteger();
    apply();
}

void Settings::save() const
{
    if (loadFailed)
        return; // настройки не прочитались — не затираем их значениями по умолчанию
    // Вид текущего стиля запоминаем отдельно — при возврате к этому стилю он восстановится.
    styles[QString::number(skin)] = lookJson();
    QJsonObject o = lookJson();
    o["skin"] = skin;
    o["language"] = language;
    o["styles"] = styles;
    o["avatarPath"] = avatarPath;
    o["width"] = width;
    o["height"] = height;
    o["position"] = int(position);
    o["bottomGap"] = bottomGap;
    o["startMenuKind"] = startMenuKind;
    o["winKey"] = winKey;
    o["folderView"] = folderView;
    o["linkView"] = linkView;
    o["startButton"] = startButton;
    o["recentProjects"] = recentProjects;
    o["closeOnLaunch"] = closeOnLaunch;
    o["tileHoverZoom"] = tileHoverZoom;
    o["tileZoomSize"] = tileZoomSize;
    o["tileZoomMs"] = tileZoomMs;
    o["iconFilmMenu"] = iconFilmMenu;
    o["iconFilmPanel"] = iconFilmPanel;
    o["recentQueries"] = recentQueries;
    o["recentRow"] = recentRow;
    o["newGroupHint"] = newGroupHint;
    if (!hiddenApps.isEmpty())
        o["hiddenApps"] = QJsonArray::fromStringList(hiddenApps);
    o["fileSearch"] = fileSearch;
    o["searchEngine"] = searchEngine;
    if (!searchSites.isEmpty())
        o["searchSites"] = QJsonArray::fromStringList(searchSites);
    o["countdownMain"] = countdownMain;
    o["islandsWidgetOff"] = QJsonArray::fromStringList(islandsWidgetOff);
    o["standby"] = standby;
    o["reserveMemory"] = reserveMemory;
    QJsonObject wo;
    for (const WidgetCfg& c : widgets)
        if (!c.id.isEmpty())
            wo[c.id] = c.toJson();
    o["widgets"] = wo;
    o.remove(QStringLiteral("widgetStacks"));
    if (!widgetStacks.isEmpty())
    {
        QJsonArray stacks;
        for (const WidgetStack& s : widgetStacks)
            stacks.append(QJsonObject{{"ids", QJsonArray::fromStringList(s.ids)}, {"top", s.top}, {"mode", s.mode}});
        o["widgetStacks"] = stacks;
    }
    o.remove(QStringLiteral("desktopWidgets"));
    if (!desktopWidgets.isEmpty())
    {
        QJsonArray desk;
        for (const DeskItem& i : desktopWidgets)
            desk.append(i.toJson());
        o["desktopWidgets"] = desk;
    }
    o["mediaPlayer"] = mediaPlayer;
    o["mediaArt"] = mediaArt;
    o["mediaArtOpacity"] = mediaArtOpacity;
    o["mediaWave"] = mediaWave;
    o["mediaGlow"] = mediaGlow;
    o["mediaGlowLevel"] = mediaGlowLevel;
    o["playerSpill"] = playerSpill;
    o["playerSpillLevel"] = playerSpillLevel;
    o["snapWidgets"] = snapWidgets;
    o["widgetFold"] = widgetFold;
    o["mediaColor"] = mediaColor ? 1 : 0;
    o["clipboardHistory"] = clipboardHistory;
    o["linkBrowser"] = linkBrowser;
    o["systemMonitor"] = systemMonitor;
    o["monitorMetrics"] = monitorMetrics;
    o["statusBar"] = statusBar;
    o["statusTip"] = statusTip;
    o["statusClock"] = statusClock;
    o["statusVersion"] = statusVersion;
    {
        QJsonArray layout, custom;
        for (const SideEntry& e : sideLayout)
            layout.append(QJsonObject{{"id", e.id}, {"on", e.visible}});
        for (const SideCustom& c : sideCustom)
            custom.append(QJsonObject{{"id", c.id}, {"name", c.name}, {"tip", c.tip}, {"glyph", c.glyph},
                                      {"icon", c.icon}, {"path", c.path}, {"args", c.args}});
        if (!layout.isEmpty())
            o["sidebarLayout"] = layout;   // пусто — боковая панель по умолчанию, ключа в файле нет
        if (!custom.isEmpty())
            o["sidebarCustom"] = custom;
    }
    o["taskbarEnabled"] = taskbarEnabled;
    o["taskbarHideNative"] = taskbarHideNative;
    o["taskbarReserve"] = taskbarReserve;
    if (taskbarWaitSideX >= 0)
        o["taskbarWaitSideX"] = taskbarWaitSideX;
    if (taskbarShelfSideX >= 0)
        o["taskbarShelfSideX"] = taskbarShelfSideX;
    if (taskbarWaitX >= 0)
        o["taskbarWaitX"] = taskbarWaitX;
    if (taskbarShelfX >= 0)
        o["taskbarShelfX"] = taskbarShelfX;
    if (taskbarSide != 0)
        o["taskbarSide"] = taskbarSide;
    if (taskbarScreens != 0)
        o["taskbarScreens"] = taskbarScreens;
    if (taskbarScreenApps != 1)
        o["taskbarScreenApps"] = taskbarScreenApps;
    if (taskbarAutoHide != 0)
        o["taskbarAutoHide"] = taskbarAutoHide;
    if (!taskbarInk)
        o["taskbarInk"] = false;
    if (taskbarHoverFx != 0)
        o["taskbarHoverFx"] = taskbarHoverFx;
    if (taskbarStyle != 0)
        o["taskbarStyle"] = taskbarStyle;
    if (taskbarTheme != -1)
        o["taskbarTheme"] = taskbarTheme;
    if (panelAccent != 0)
        o["panelAccent"] = panelAccent;
    if (taskbarMode != 0)
        o["taskbarMode"] = taskbarMode;
    if (taskbarMatch != 0)
        o["taskbarMatch"] = taskbarMatch;
    if (taskbarMenuEffect >= 0)
        o["taskbarMenuEffect"] = taskbarMenuEffect;
    if (!taskbarBlur)
        o["taskbarBlur"] = false;
    if (taskbarOpacity != 86)
        o["taskbarOpacity"] = taskbarOpacity;
    if (taskbarLook != 1)
        o["taskbarLook"] = taskbarLook;
    if (taskbarCells36V1)
        o["taskbarCells36V1"] = true;
    if (taskbarCalWeeks)
        o["taskbarCalWeeks"] = true;
    if (taskbarAmbient)
        o["taskbarAmbient"] = true;
    if (taskbarAmbientLevel != 40)
        o["taskbarAmbientLevel"] = taskbarAmbientLevel;
    if (!taskbarSoundExpand)
        o["taskbarSoundExpand"] = false;
    if (taskbarSoundBtns != 63)
        o["taskbarSoundBtns"] = taskbarSoundBtns;
    if (taskbarClockNearV1)
        o["taskbarClockNearV1"] = true;
    if (taskbarSoundHintSeen)
        o["taskbarSoundHintSeen"] = true;
    if (!taskbarPrivacyDot)
        o["taskbarPrivacyDot"] = false;
    if (taskbarClockWeather)
        o["taskbarClockWeather"] = true;
    if (!taskbarShotIsland)
        o["taskbarShotIsland"] = false;
    if (!taskbarColorIsland)
        o["taskbarColorIsland"] = false;
    if (taskbarIslands)
        o["taskbarIslands"] = true;
    if (taskbarAuto != QLatin1String("wav"))
        o["taskbarAuto"] = taskbarAuto;
    if (!taskbarShelf)
        o["taskbarShelf"] = false;
    if (!taskbarDownloads)
        o["taskbarDownloads"] = false;
    if (!taskbarWait)
        o["taskbarWait"] = false;
    if (taskbarAttention != 0)
        o["taskbarAttention"] = taskbarAttention;
    if (!taskbarEdge)
        o["taskbarEdge"] = false;
    if (!taskbarPalette)
        o["taskbarPalette"] = false;
    if (!taskbarReturn)
        o["taskbarReturn"] = false;
    if (!taskbarAppIslands)
        o["taskbarAppIslands"] = false;
    if (!taskbarAppItems.isEmpty())
    {
        QJsonObject appItems;
        for (auto it = taskbarAppItems.cbegin(); it != taskbarAppItems.cend(); ++it)
            appItems.insert(it.key(), it.value());
        o["taskbarAppItems"] = appItems;
    }
    if (!calendarLink.isEmpty())
        o["calendarLink"] = calendarLink;
    if (taskbarCopyIsland)
        o["taskbarCopyIsland"] = true;
    if (!taskbarCapsule)
        o["taskbarCapsule"] = false;
    if (taskbarLyrics)
        o["taskbarLyrics"] = true;
    if (taskbarLyricsLight)
        o["taskbarLyricsLight"] = taskbarLyricsLight;
    if (taskbarLyricsDelay)
        o["taskbarLyricsDelay"] = taskbarLyricsDelay;
    if (!taskbarGraphs)
        o["taskbarGraphs"] = false;
    if (taskbarCapsIsland)
        o["taskbarCapsIsland"] = true;
    if (!taskbarProgress)
        o["taskbarProgress"] = false;
    if (!taskbarBadges)
        o["taskbarBadges"] = false;
    if (!taskbarNumbers)
        o["taskbarNumbers"] = false;
    if (taskbarMiddleClose)
        o["taskbarMiddleClose"] = true;
    if (!taskbarAppVolume)
        o["taskbarAppVolume"] = false;
    if (!taskbarNotify)
        o["taskbarNotify"] = false;
    if (!taskbarRender)
        o["taskbarRender"] = false;
    if (taskbarRenderSleep)
        o["taskbarRenderSleep"] = true;
    if (taskbarGameBar != 0)
        o["taskbarGameBar"] = taskbarGameBar;
    if (taskbarGameItems != 1)
        o["taskbarGameItems"] = taskbarGameItems;
    if (taskbarTimerTear != 300)
        o["taskbarTimerTear"] = taskbarTimerTear;
    if (taskbarFocusMin != 50)
        o["taskbarFocusMin"] = taskbarFocusMin;
    if (taskbarTrayColor != 1)
        o["taskbarTrayColor"] = taskbarTrayColor;
    if (taskbarTrayOpen != 0)
        o["taskbarTrayOpen"] = taskbarTrayOpen;
    if (taskbarTrayNewFold)
        o["taskbarTrayNewFold"] = true;
    if (taskbarTrayAdded)
        o["taskbarTrayAdded"] = true;
    if (!taskbarTrayAll)
        o["taskbarTrayAll"] = false;
    if (!taskbarTrayNative)
        o["taskbarTrayNative"] = false;
    if (taskbarTrayMaxV2)
        o["taskbarTrayMaxV2"] = true;
    o["glassV2"] = true;
    o["bentoV2"] = true;
    o["fluentV2"] = true;
    if (taskbarFreeV2)
        o["taskbarFreeV2"] = true;
    const bool swapped = panelsSwapped; // в файле у каждого списка своё место
    if (swapped)
        swapPanels();
    alignItems(false);
    const auto list = [](const QList<TaskbarItem>& items) {
        QJsonArray arr;
        for (const TaskbarItem& e : items)
            arr.append(e.toJson());
        return arr;
    };
    if (taskbarItemsSet)
        o["taskbarItems"] = list(taskbarItems);
    if (taskbarItems2Set)
        o["taskbarItems2"] = list(taskbarItems2);
    alignItems(taskbarSide >= 2);
    if (swapped)
        swapPanels();
    if (!taskbarPins.isEmpty())
        o["taskbarPins"] = QJsonArray::fromStringList(taskbarPins);
    writeMixer(o);
    o["showHints"] = showHints;
    o["powerLock"] = powerLock;
    o["powerSignOut"] = powerSignOut;
    o["powerSleep"] = powerSleep;
    o["powerHibernate"] = powerHibernate;
    o["powerRestart"] = powerRestart;
    o["powerShutdown"] = powerShutdown;
    o["theme"] = theme;
    o["lightFromMin"] = lightFromMin;
    o["darkFromMin"] = darkFromMin;
    o["themeFade"] = themeFade;
    o["noMotion"] = noMotion;
    o["sysmonMetrics"] = sysmonMask(sysmonMetrics);
    o["sysmonNet"] = sysmonNet;
    o["limitsServices"] = limitsMask(limitsServices);
    o["clockZones"] = QJsonArray::fromStringList(clockZones);
    o["taskbarCities"] = taskbarCities;
    o["taskbarZones"] = QJsonArray::fromStringList(taskbarCities ? clockZones : QStringList()); // для прежних версий
    o["widgetsUnifiedV1"] = true; // в памяти всегда уже объединённые данные (load и sanitize переводят старые виды)
    o["limitsConsent"] = limitsConsent;
    if (limitsConsentMigrated)
        o["limitsConsentMigrated"] = true;
    o["checkUpdates"] = checkUpdates;
    o["hiddenUpdate"] = hiddenUpdate;
    o["lastSeenVersion"] = lastSeenVersion;
    o["showWhatsNew"] = showWhatsNew;
    o["autoUpdate"] = autoUpdate;
    o["lastAutoUpdate"] = lastAutoUpdate;
    const FileLock lock;
    // Списки трея меняет только editTray. Копия в памяти может быть старой (файл правили руками или другой процесс):
    // раньше полный save() возвращал в файл уже сброшенные «свёрнутые» значки.
    bool diskFailed = false;
    const QJsonObject disk = readJsonOrBackup(filePath(), &diskFailed);
    const bool diskOk = !diskFailed;
    if (diskOk)
        keepTrayFromDisk(o, disk);
    else
        writeTray(o);
    if (unifiedUnsaved)
    {
        // Первая запись после объединения виджетов: копия прежнего файла рядом (один раз, если её ещё нет)
        const QString backup = QFileInfo(filePath()).absolutePath() + QStringLiteral("/settings.before-widgets.json");
        if (diskOk && !disk.contains(QLatin1String("widgetsUnifiedV1")) && !QFile::exists(backup))
            QFile::copy(filePath(), backup);
        unifiedUnsaved = false;
    }
    keepBackup(filePath());
    QSaveFile f(filePath());
    if (f.open(QIODevice::WriteOnly))
    {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

QStringList Settings::limitsWidgetIds()
{
    return {QStringLiteral("claudelimits"), QStringLiteral("codexlimits"), QStringLiteral("geminilimits")};
}

bool Settings::appHidden(const QString& path) const
{
    return std::any_of(hiddenApps.begin(), hiddenApps.end(), [&path](const QString& e) {
        return e.section(QLatin1Char('\n'), 0, 0).compare(path, Qt::CaseInsensitive) == 0;
    });
}

void Settings::setAppHidden(const QString& path, const QString& name, bool hide)
{
    hiddenApps.removeIf([&path](const QString& e) { return e.section(QLatin1Char('\n'), 0, 0).compare(path, Qt::CaseInsensitive) == 0; });
    if (hide)
        hiddenApps.append(path + QLatin1Char('\n') + name);
}

bool Settings::unifyWidgets(Settings& s)
{
    bool changed = false;
    int sm = 0, am = 0;
    const QList<TaskbarItem> merged = Taskbar::unifyItems(s.taskbarItems, &sm, &am);
    if (merged != s.taskbarItems)
    {
        s.taskbarItems = merged;
        changed = true;
    }
    const auto idx = [&s](const char* id) {
        for (int i = 0; i < s.widgets.size(); ++i)
            if (s.widgets[i].id == QLatin1String(id))
                return i;
        return -1;
    };
    // Меню: «Лимиты Claude» и «Лимиты ChatGPT» — один виджет claudelimits. Включён был только ChatGPT — его место и размер переходят
    const int cl = idx("claudelimits"), cx = idx("codexlimits");
    const bool clOn = cl >= 0 && s.widgets[cl].mode != 0, cxOn = cx >= 0 && s.widgets[cx].mode != 0;
    if (cx >= 0)
    {
        if (!clOn && cxOn)
        {
            WidgetCfg c = s.widgets[cx];
            c.id = QStringLiteral("claudelimits");
            if (cl >= 0)
                s.widgets[cl] = c;
            else
                s.widgets.append(c);
        }
        s.widgets.removeAt(idx("codexlimits"));
        changed = true;
    }
    if (const int gm = idx("geminilimits"); gm >= 0 && !WidgetRegistry::find(QStringLiteral("geminilimits")))
    {
        s.widgets.removeAt(gm);
        changed = true;
    }
    // Маски: что стояло на панели; «Монитор» только в меню показывал все четыре строки
    if (sm)
        s.sysmonMetrics = sysmonMask(sm);
    else if (s.widgetCfg(QStringLiteral("sysmon")).mode != 0)
    {
        s.sysmonMetrics = 15;
        s.sysmonNet = true;
    }
    if (const int ai = am | (clOn ? 1 : 0) | (cxOn ? 2 : 0))
        s.limitsServices = limitsMask(ai);
    return changed;
}

bool Settings::editWidgetOpts(const std::function<void(Settings&)>& edit)
{
    {
        const FileLock lock;
        Settings& s = get();
        s.load();
        if (s.loadFailed)
            return false;
        edit(s);
        s.sysmonMetrics = sysmonMask(s.sysmonMetrics);
        s.limitsServices = limitsMask(s.limitsServices);
        s.save();
    }
#ifdef _WIN32
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
#endif
    return true;
}

QStringList Settings::panelZones() const
{
    const bool item = std::any_of(taskbarItems.cbegin(), taskbarItems.cend(), [](const TaskbarItem& i) { return i.widgetId == QLatin1String("zones"); });
    return taskbarCities || item ? clockZones : QStringList();
}

QStringList Settings::clockZonesFrom(const QJsonValue& v, const QStringList& fallback)
{
    if (!v.isArray())
        return fallback;
    QStringList raw;
    for (const QJsonValue& e : v.toArray())
        raw.append(e.toString());
    return Cities::fromList(raw, fallback);
}

QString Settings::limitsDataPath(const QString& widgetId)
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/") + widgetId + QStringLiteral(".json");
}

bool Settings::limitsUsedBefore(const QJsonObject& o, bool cachePresent)
{
    if (cachePresent)
        return true;
    for (const QJsonValue& v : o["taskbarItems"].toArray())
    {
        const QString w = v.toObject()["w"].toString();
        if (w == QLatin1String("claude") || w == QLatin1String("chatgpt") || w == QLatin1String("limits") || w == QLatin1String("ailimits"))
            return true;
    }
    const QJsonObject wo = o["widgets"].toObject();   // виджеты рядом с меню и в меню: режим не «выключен»
    for (const QString& id : limitsWidgetIds())
        if (wo.value(id).toObject().value(QLatin1String("mode")).toInt(0) != 0)
            return true;
    return false;
}

QString Settings::trayKey(const QString& path)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed())).toLower();
}

QString Settings::trayFamily(const QString& key)
{
    static const QRegularExpression store(QStringLiteral("(/windowsapps/[^/_]+)_[^/]*__([^/]+)/")), app(QStringLiteral("/app-\\d[^/]*/")),
        driver(QStringLiteral("(/filerepository/[^/]+)_[0-9a-f]{8,}/"));
    QString f = key;
    f.replace(store, QStringLiteral("\\1_\\2/"));
    f.replace(app, QStringLiteral("/app/"));
    f.replace(driver, QStringLiteral("\\1/"));
    return f == key ? QString() : f;
}

QStringList Settings::trayStrangers(const QStringList& keys) const
{
    QStringList out;
    for (const QString& k : keys)
    {
        const QString f = trayFamily(k);
        if (trayState(k) == TrayState::Shown && std::none_of(taskbarTrayKnown.cbegin(), taskbarTrayKnown.cend(), [&](const QString& e) {
                const QString was = trayEntryKey(e);
                return was == k || (!f.isEmpty() && trayFamily(was) == f); // обновилась и переехала — не новая
            }))
            out << k;
    }
    return out;
}

bool Settings::trayFileGone(const QString& key)
{
#ifdef _WIN32
    if (GetFileAttributesW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(key).utf16())) != INVALID_FILE_ATTRIBUTES)
        return false;
    const DWORD e = GetLastError();
    return (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) && key.size() > 3 && key[1] == QLatin1Char(':') && QFileInfo::exists(key.left(3));
#else
    return !QFileInfo::exists(key);
#endif
}

void Settings::tidyTray(const QStringList& fresh, const std::function<bool(const QString&)>& gone)
{
    QStringList known;
    for (const QString& e : std::as_const(taskbarTrayKnown))
        known << trayEntryKey(e);
    for (const QString& k : fresh)
    {
        const QString f = trayFamily(k);
        if (f.isEmpty() || trayState(k) != TrayState::Shown)
            continue;
        for (int i = static_cast<int>(known.size()) - 1; i >= 0; --i) // последняя из прежних версий
            if (known[i] != k && trayFamily(known[i]) == f)
            {
                setTrayState(k, trayState(known[i]));
                break;
            }
    }
    QStringList all = known + taskbarTrayHidden + taskbarTrayGone, drop;
    all.removeDuplicates();
    QSet<QString> alive; // семьи, у которых есть живая версия
    QStringList dead;
    for (const QString& k : std::as_const(all))
        if (gone(k))
            dead << k;
        else if (const QString f = trayFamily(k); !f.isEmpty())
            alive.insert(f);
    for (const QString& k : std::as_const(dead))
        if (const QString f = trayFamily(k); f.isEmpty() ? fresh.isEmpty() : alive.contains(f))
            drop << k;
    for (const QString& k : std::as_const(drop))
        setTrayState(k, TrayState::Shown);
    taskbarTrayKnown.removeIf([&drop](const QString& e) { return drop.contains(trayEntryKey(e)); });
}

void Settings::readTray(const QJsonObject& o)
{
    taskbarTrayHidden.clear();
    for (const QJsonValue& v : o["taskbarTrayHidden"].toArray())
    {
        const QString k = trayKey(v.toString());
        if (!k.isEmpty() && k != QLatin1String(".") && !taskbarTrayHidden.contains(k))
            taskbarTrayHidden.append(k);
    }
    taskbarTrayGone.clear();
    for (const QJsonValue& v : o["taskbarTrayGone"].toArray())
    {
        const QString k = trayKey(v.toString());
        if (!k.isEmpty() && k != QLatin1String(".") && !taskbarTrayGone.contains(k))
            taskbarTrayGone.append(k);
    }
    taskbarTrayKnown.clear();
    QStringList keys;
    for (const QJsonValue& v : o["taskbarTrayKnown"].toArray())
    {
        const QString e = v.toString().trimmed();
        const QString k = trayEntryKey(e);
        if (!k.isEmpty() && k != QLatin1String(".") && !keys.contains(k) && taskbarTrayKnown.size() < TrayKnownMax)
        {
            keys.append(k);
            taskbarTrayKnown.append(k + QLatin1Char('|') + trayEntryName(e));
        }
    }
}

void Settings::writeTray(QJsonObject& o) const
{
    if (taskbarTrayHidden.isEmpty())
        o.remove(QLatin1String("taskbarTrayHidden"));
    else
        o[QLatin1String("taskbarTrayHidden")] = QJsonArray::fromStringList(taskbarTrayHidden);
    if (taskbarTrayGone.isEmpty())
        o.remove(QLatin1String("taskbarTrayGone"));
    else
        o[QLatin1String("taskbarTrayGone")] = QJsonArray::fromStringList(taskbarTrayGone);
    if (taskbarTrayKnown.isEmpty())
        o.remove(QLatin1String("taskbarTrayKnown"));
    else
        o[QLatin1String("taskbarTrayKnown")] = QJsonArray::fromStringList(taskbarTrayKnown);
}

void Settings::setTrayState(const QString& key, TrayState st)
{
    taskbarTrayHidden.removeAll(key);
    taskbarTrayGone.removeAll(key);
    if (st == TrayState::Folded)
        taskbarTrayHidden.append(key);
    else if (st == TrayState::Gone)
        taskbarTrayGone.append(key);
}

void Settings::keepTrayFromDisk(QJsonObject& o, const QJsonObject& disk)
{
    for (const char* name : {"taskbarTrayHidden", "taskbarTrayGone", "taskbarTrayKnown"})
    {
        const QString key = QLatin1String(name);
        if (disk.contains(key))
            o[key] = disk[key];
        else
            o.remove(key);
    }
}

namespace
{
    qint64 g_trayMtime = 0;   // время файла, при котором списки трея читались в последний раз
}

bool Settings::editTray(const std::function<void(Settings&)>& edit, bool wakeWindow)
{
    const FileLock lock;
    bool failed = false;
    QJsonObject o = readJsonOrBackup(filePath(), &failed);
    if (failed)
        return false; // файл есть, но не читается — не затираем
    Settings tmp;
    tmp.readTray(o);
    edit(tmp);
    tmp.taskbarTrayHidden.removeDuplicates();
    tmp.taskbarTrayGone.removeDuplicates();
    for (const QString& k : std::as_const(tmp.taskbarTrayGone))
        tmp.taskbarTrayHidden.removeAll(k); // Gone сильнее Hidden: в двух списках сразу ключ не держим
    while (tmp.taskbarTrayKnown.size() > TrayKnownMax)
        tmp.taskbarTrayKnown.removeFirst();
    tmp.writeTray(o);
    keepBackup(filePath());
    QSaveFile f(filePath());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    if (!f.commit())
        return false;
    g_trayMtime = QFileInfo(filePath()).lastModified().toMSecsSinceEpoch();
    Settings& s = get();
    s.taskbarTrayHidden = tmp.taskbarTrayHidden;
    s.taskbarTrayGone = tmp.taskbarTrayGone;
    s.taskbarTrayKnown = tmp.taskbarTrayKnown;
#ifdef _WIN32
    // Открытое окно настроек перечитает файл, а не затрёт правку своей копией
    if (wakeWindow)
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
#else
    Q_UNUSED(wakeWindow)
#endif
    return true;
}

void Settings::reloadTray()
{
    const qint64 m = QFileInfo(filePath()).lastModified().toMSecsSinceEpoch();
    if (m == g_trayMtime)
        return;
    g_trayMtime = m;
    bool failed = false;
    const QJsonObject o = readJsonOrBackup(filePath(), &failed);
    if (!failed)
        get().readTray(o);
}

void Settings::readMixer(const QJsonObject& o)
{
    mixerHidden.clear();
    for (const QJsonValue& v : o["mixerHidden"].toArray())
    {
        const QString k = v.toString().trimmed().toLower();
        if (!k.isEmpty() && k != QLatin1String("system-sounds") && !mixerHidden.contains(k))
            mixerHidden.append(k);
    }
    mixerShowIdle = o["mixerShowIdle"].toBool(true);
    mixerKnown.clear();
    QStringList keys;
    for (const QJsonValue& v : o["mixerKnown"].toArray())
    {
        const QString e = v.toString().trimmed();
        const QString k = mixerEntryKey(e);
        if (!k.isEmpty() && !keys.contains(k) && mixerKnown.size() < MixerKnownMax)
        {
            keys.append(k);
            mixerKnown.append(e);
        }
    }
}

void Settings::writeMixer(QJsonObject& o) const
{
    auto put = [&](const char* key, bool nonDefault, const QJsonValue& v) {
        if (nonDefault)
            o[QLatin1String(key)] = v;
        else
            o.remove(QLatin1String(key));
    };
    put("mixerHidden", !mixerHidden.isEmpty(), QJsonArray::fromStringList(mixerHidden));
    put("mixerShowIdle", !mixerShowIdle, mixerShowIdle);
    put("mixerKnown", !mixerKnown.isEmpty(), QJsonArray::fromStringList(mixerKnown));
}

namespace
{
    qint64 g_mixerMtime = 0;   // время файла, при котором поля микшера читались в последний раз
}

bool Settings::editMixer(const std::function<void(Settings&)>& edit)
{
    const FileLock lock;
    bool failed = false;
    QJsonObject o = readJsonOrBackup(filePath(), &failed);
    if (failed)
        return false; // файл есть, но не читается — не затираем
    Settings tmp;
    tmp.readMixer(o);
    edit(tmp);
    tmp.writeMixer(o);
    keepBackup(filePath());
    QSaveFile f(filePath());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    if (!f.commit())
        return false;
    g_mixerMtime = QFileInfo(filePath()).lastModified().toMSecsSinceEpoch();
    Settings& s = get();
    s.mixerHidden = tmp.mixerHidden;
    s.mixerShowIdle = tmp.mixerShowIdle;
    s.mixerKnown = tmp.mixerKnown;
#ifdef _WIN32
    // Открытое окно настроек перечитает файл, а не затрёт правку своей копией
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
#endif
    return true;
}

void Settings::reloadMixer()
{
    const qint64 m = QFileInfo(filePath()).lastModified().toMSecsSinceEpoch();
    if (m == g_mixerMtime)
        return;
    g_mixerMtime = m;
    bool failed = false;
    const QJsonObject o = readJsonOrBackup(filePath(), &failed);
    if (!failed)
        get().readMixer(o);
}

double Settings::paperGlare() const
{
    if (skin == 4 || (opacity >= 90 && taskbarOpacity >= 90))
        return 0;
    const int seen = liveWallpaper ? -1 : PaperTint::glare();
    const double back = seen < 0 ? 150 : seen; // живые обои: яркость не узнать, берём среднюю
    return std::clamp((back - 80) / 50, 0.0, 1.0);
}

QColor Settings::menuBack()
{
    if (!underMenu.isValid())
        return {};
    const QColor c = Theme::PanelBg.color();
    return Theme::sunk(underMenu, QColor(c.red(), c.green(), c.blue()), c.alphaF());
}

// Белый текст здесь читается лучше тёмного
bool Settings::wantsDeep(const QColor& back, bool was)
{
    return back.isValid() && Theme::relLuminance(back) > (was ? 0.29 : 0.35);
}

bool Settings::wantsPale(const QColor& back, bool was)
{
    return back.isValid() && Theme::relLuminance(back) < (was ? 0.24 : 0.21);
}

int Settings::lightOpacity(int percent, int thicker)
{
    return percent + (100 - percent) * percent * thicker / 10000;
}

void Settings::apply() const
{
    // Стиль задаёт свои отступы, скругления и шрифты.
    Skin::select(skin);
    Theme::ContentInsetX = 0; // по умолчанию без отступа; стиль может задать свой
    Theme::GroupBleed = 0;
    Skin::current().applyMetrics();

    Theme::WindowWidth = std::clamp(width, 600, 4000);
    Theme::WindowHeight = std::clamp(height, 300, 2000);
    Theme::Radius = std::clamp(radius, 0, 32);
    Theme::BottomGap = std::clamp(bottomGap, 0, 200);

    if (!adaptive || !Theme::CellFitted) // подогнанную держим до новой раскладки, иначе значки сжались бы
        Theme::Cell = std::clamp(cell, int(Theme::MinCell), int(Theme::MaxCell));
    Theme::IconSmall = Theme::Cell * 60 / 100;
    Theme::IconMedium = Theme::Cell * 104 / 100;
    Theme::IconLarge = Theme::Cell * 174 / 100;
    Theme::ShowLabels = showLabels;
    Theme::TileFill = skin == 4 ? 0 : tileFill;   // стиль «Стекло»: плитки без цветной заливки
    Theme::TileFillOpacity = tileFillOpacity;
    Theme::Adaptive = adaptive;
    Theme::TileFontPx = std::clamp(fontPx, 9, 20);

    // Светлая тема: тёмные цвета стиля заменяются светлыми того же оттенка (свои светлые цвета не трогаем)
    Theme::OnGlass = skin == 4;
    Theme::OnColor = skin == 2;
    Theme::OnAcrylic = skin == 3;
    const bool paleWas = std::exchange(Theme::PaleInk, false), deepWas = std::exchange(Theme::DeepInk, false);
    Theme::Light = skin != 4 && wantsLight();   // у стиля «Стекло» один вид — светлой и тёмной темы нет
    auto luma = [](const QColor& c) { return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF(); };
    QColor bg = background, txt = textColor, grp = groupColor, acc = systemAccent ? windowsAccent() : accent;
    if (Theme::Light)
    {
        if (luma(bg) < 0.5)
            bg = bg.hslSaturationF() < 0.2f ? Theme::Surface::window()   // светлое окно меню — не темнее панели и флайаутов (#EEEFF2)
                                            : QColor::fromHslF(qMax(0.0f, bg.hslHueF()), qMin(0.22f, bg.hslSaturationF() * 1.5f), 0.94f);
        if (luma(txt) > 0.5)
            txt = QColor(0x1B, 0x1D, 0x23);
        if (luma(grp) > 0.5)
            grp = QColor(0, 0, 0);
        if (luma(acc) > 0.55) // слишком светлый акцент не читается на белом
            acc = acc.darker(135);
    }

    if (paperBack() || paperAccent())
        if (const QColor seed = PaperTint::seed(); seed.isValid())
        {
            if (paperBack())
                bg = PaperTint::panel(seed, Theme::Light);
            if (paperAccent())
                acc = PaperTint::accent(seed, Theme::Light);
        }

    // Светлый фон делаем плотнее: полупрозрачный белый поверх тёмных обоев выглядит грязно-серым
    // (у жидкого стекла не уплотняем: там плотность держит сама обработка стекла)
    // Во Fluent добавляем меньше: иначе полупрозрачного фона в светлой теме просто не видно
    // Прибавка сходит на нет к нулю: 0 % — это правда прозрачно, как и в тёмной теме
    const int thicker = skin == 3 && effect != Effect::None ? 45 : 95;
    Theme::PanelBg = Theme::Rgba::from(bg, pct(Theme::Light && effect != Effect::Liquid ? lightOpacity(opacity, thicker) : opacity));
    if (taskbarEnabled && taskbarMatch == 1) // меню в тон панели: её цвет и плотность
    {
        const qreal tone = Theme::Light ? Theme::BarToneLight : Theme::BarToneDark;
        Theme::PanelBg = Theme::Rgba::from(QColor(qRound(bg.red() * tone), qRound(bg.green() * tone), qRound(bg.blue() * tone)), pct(taskbarOpacity));
    }
    // Меню правого клика и окошко звука: в светлой теме светлые, у Fluent — в оттенке обоев
    Theme::MenuBg = skin == 3 ? Theme::Rgba::from(bg, 255) : Theme::Light ? Theme::Rgba{244, 245, 248} : Theme::Rgba{32, 35, 43};
    Theme::GroupBg = Theme::Rgba::from(grp, pct(groupOpacity));
    Theme::TileBg = Theme::Rgba::from(grp, pct(tileOpacity));
    if (effect == Effect::Liquid)
    {
        // Жидкое стекло: группы и плитки — сами прозрачные стёкла (лёгкий белый налёт), сквозь них виден фон
        Theme::GroupBg = Theme::Rgba{255, 255, 255, Theme::Light ? 22 : 8};
        Theme::TileBg = Theme::Rgba{255, 255, 255, Theme::Light ? 46 : 16};
    }
    Theme::Lift = 0;
    const bool milky = !Theme::Light && skin != 4 && luma(bg) > 0.5 && luma(txt) < 0.5; // тёмная тема, но набор цветов стиля — светлый
    if ((Theme::Light || milky) && !ownWindow && wantsPale(menuBack(), paleWas))
    {
        Theme::DeepInk = milky; // вместе с PaleInk: выбрана всё-таки тёмная тема
        // Светлая тема почти без фона над тёмными обоями: тёмный текст в них тонет, поэтому он белый, как на панели
        Theme::PaleInk = true;
        Theme::Light = false;
        txt = luma(textColor) > 0.5 ? textColor : QColor(0xE7, 0xE8, 0xEB);
        acc = systemAccent ? windowsAccent() : accent;
        Theme::Lift = 1;
        txt = Theme::lifted(txt, 1);
        Theme::GroupBg = Theme::Rgba::from(luma(groupColor) > 0.5 ? groupColor : QColor(255, 255, 255), Theme::GroupBg.a);
        Theme::TileBg = Theme::Rgba::from(Theme::GroupBg.color(), Theme::TileBg.a);
        if (skin != 3)
            Theme::MenuBg = Theme::Rgba{32, 35, 43};
        else
            Theme::MenuBg = Theme::Rgba::from(Theme::Surface::window(), 255);
    }
    else if (!Theme::Light && !ownWindow && wantsDeep(menuBack(), deepWas))
    {
        Theme::DeepInk = true;
        Theme::Light = true;
        txt = luma(textColor) < 0.5 ? textColor : QColor(0x1B, 0x1D, 0x23);
        if (luma(acc) > 0.55)
            acc = acc.darker(135);
        Theme::GroupBg = Theme::Rgba::from(luma(groupColor) < 0.5 ? groupColor : QColor(0, 0, 0), Theme::GroupBg.a);
        Theme::TileBg = Theme::Rgba::from(Theme::GroupBg.color(), Theme::TileBg.a);
        Theme::MenuBg = Theme::Rgba{244, 245, 248};
    }
    else if (const double glare = Theme::Light || ownWindow ? 0 : paperGlare(); glare > 0)
    {
        // Сам фон не трогаем: какую непрозрачность выбрали, такая и есть. Меняется только текст
        Theme::Lift = glare * std::clamp((0.9 - Theme::PanelBg.a / 255.0) / 0.5, 0.0, 1.0); // до 40 % — полностью, к 90 % сходит на нет
        if (luma(txt) > 0.75)
            txt = Theme::lifted(txt, Theme::Lift);
    }
    Theme::Sink = Theme::Light && !ownWindow ? std::clamp((0.9 - Theme::PanelBg.a / 255.0) / 0.5, 0.0, 1.0) : 0;
    Theme::TextColor = Theme::Rgba::from(txt, 255);
    Theme::Accent = Theme::Rgba::from(acc, 255);
    Theme::Signal = Theme::Light ? Theme::SignalLight : Theme::SignalDark;
    Theme::PanelColor = panelAccent == 1;
    {
        BOOL sysAnim = TRUE; // «Эффекты анимации» Windows (Специальные возможности → Визуальные эффекты)
#ifdef _WIN32
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &sysAnim, 0);
#endif
        Theme::MotionOn = !noMotion && sysAnim;
    }
    Theme::PanelBorder = Theme::Light ? Theme::Rgba{0, 0, 0, border ? 30 : 0} : Theme::Rgba{255, 255, 255, border ? 22 : 0};

    // Подсветка наведения/нажатия — от цвета текста, чтобы работало и на светлом фоне.
    Theme::TileHover = Theme::Rgba::from(txt, Theme::Light ? 22 : 30);
    Theme::TilePressed = Theme::Rgba::from(txt, Theme::Light ? 36 : 48);
    Theme::ChipBg = Theme::Rgba::from(txt, Theme::Light ? 26 : 40);
    Theme::ScrollHandle = Theme::Rgba::from(txt, 50);
    Theme::SubText = skin == 3 && Theme::Light ? Theme::Rgba{0x3E, 0x42, 0x4D, 255} : Theme::Light ? Theme::Rgba{0x54, 0x58, 0x64, 255} : Theme::Rgba::from(txt.darker(skin == 4 ? 118 : skin == 2 ? 108 : skin == 3 ? 112 : 150), 255); // на стекле и на цвете бледный текст теряется
    if (Theme::Sink > 0)
        Theme::SubText = Theme::Rgba::from(Theme::sunk(Theme::SubText.color(), txt, 0.75 * Theme::Sink), 255);
    if (Theme::Lift > 0)
        Theme::SubText = Theme::Rgba::from(Theme::lifted(Theme::SubText.color(), 0.55 * Theme::Lift), 255);
}

bool Settings::windowsLight()
{
#ifdef _WIN32
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS)
        return v != 0;
#endif
    return false;
}

bool Settings::scheduleLight(int lightFrom, int darkFrom, int now)
{
    if (lightFrom == darkFrom)
        return true;
    // Промежуток может переходить через полночь (например, светлая с 20:00 до 06:00)
    return lightFrom < darkFrom ? (now >= lightFrom && now < darkFrom) : (now >= lightFrom || now < darkFrom);
}

bool Settings::wantsLight() const
{
    const int th = themeEff();
    if (th == 3)
    {
        const QTime t = QTime::currentTime();
        return scheduleLight(lightFromMin, darkFromMin, t.hour() * 60 + t.minute());
    }
    return th == 1 || (th == 2 && windowsLight());
}

QColor Settings::windowsAccent()
{
#ifdef _WIN32
    DWORD color = 0;
    BOOL opaque = FALSE;
    if (SUCCEEDED(DwmGetColorizationColor(&color, &opaque)))
        return QColor((color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
#endif
    return QColor(76, 141, 255);
}
