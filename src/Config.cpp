#include "Config.h"
#include "Backups.h"
#include "Lang.h"
#include "Theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUrl>
#include <QHash>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
    const char* sizeName(TileSize s)
    {
        switch (s)
        {
        case TileSize::Small: return "small";
        case TileSize::Wide:  return "wide";
        case TileSize::Large: return "large";
        default:              return "medium";
        }
    }

    TileSize sizeFromName(const QString& s)
    {
        if (s == QLatin1String("small")) return TileSize::Small;
        if (s == QLatin1String("wide"))  return TileSize::Wide;
        if (s == QLatin1String("large")) return TileSize::Large;
        return TileSize::Medium;
    }

    Item itemFromJson(const QJsonObject& o)
    {
        return {o["name"].toString(), o["path"].toString(), o["args"].toString(), o["icon"].toString()};
    }

    QJsonObject itemToJson(const Item& it)
    {
        QJsonObject o{{"name", it.name}, {"path", it.path}};
        if (!it.args.isEmpty())
            o["args"] = it.args;
        if (!it.icon.isEmpty())
            o["icon"] = it.icon;
        return o;
    }

    Tab tabFromJson(const QJsonObject& o)
    {
        Tab tab;
        tab.title = o["title"].toString();
        for (const auto& tv : o["tiles"].toArray())
        {
            const QJsonObject to = tv.toObject();
            Tile t;
            t.item = itemFromJson(to);
            t.size = sizeFromName(to["size"].toString());
            t.isFolder = to["folder"].toBool();
            t.label = to["label"].toInt(-1);
            t.image = to["image"].toString();
            t.widget = to["widget"].toString();
            if (t.isWidget() && to["stack"].isArray())
            {
                QStringList ids;
                for (const auto& sv : to["stack"].toArray())
                    if (const QString id = sv.toString(); !id.isEmpty() && !ids.contains(id))
                        ids << id;
                if (!ids.contains(t.widget))
                    ids.prepend(t.widget);
                t.setWidgetIds(ids);
            }
            if (const QJsonArray ca = to["cells"].toArray(); ca.size() == 2)
                t.cells = QSize(ca[0].toInt(), ca[1].toInt());
            for (const auto& cv : to["items"].toArray())
                t.children.append(itemFromJson(cv.toObject()));
            tab.tiles.append(t);
        }
        return tab;
    }

    QJsonObject tabToJson(const Tab& tab)
    {
        QJsonArray tiles;
        for (const Tile& t : tab.tiles)
        {
            QJsonObject o = itemToJson(t.item);
            o["size"] = sizeName(t.size);
            if (t.label >= 0)
                o["label"] = t.label;
            if (!t.image.isEmpty())
                o["image"] = t.image;
            if (t.isWidget())
            {
                o["widget"] = t.widget;
                o["cells"] = QJsonArray{t.cells.width(), t.cells.height()};
                if (t.isStack())
                    o["stack"] = QJsonArray::fromStringList(t.stack);
            }
            if (t.isFolder)
            {
                o["folder"] = true;
                QJsonArray children;
                for (const Item& c : t.children)
                    children.append(itemToJson(c));
                o["items"] = children;
            }
            tiles.append(o);
        }
        return QJsonObject{{"title", tab.title}, {"tiles", tiles}};
    }

    QList<Group> groupsFromJson(const QJsonArray& arr)
    {
        QList<Group> out;
        for (const auto& gv : arr)
        {
            const QJsonObject go = gv.toObject();
            Group g;
            g.id = go["id"].toString();
            g.clean = go["clean"].toBool();
            g.color = QColor::fromString(go["color"].toString()); // "#AARRGGBB"; нет ключа — цвет по умолчанию
            g.width = go["width"].toInt(Theme::GroupDefaultCells);
            g.widthBeforeWidget = go["widthBeforeWidget"].toInt(-1);
            g.column = go["column"].toInt();
            g.joinPrev = go["joinPrev"].toBool();
            g.labels = go["labels"].toInt(-1);
            g.listMode = go["list"].toBool();
            g.loose = go["loose"].toBool();
            g.alignH = std::clamp(go["alignH"].toInt(0), 0, 2);
            // Блоки свободных ярлыков из прежних версий: ширина была «как у группы» и плитки плавали внутри неё —
            // теперь они «по размеру ярлыков» и слева (новые блоки помечены looseV = 2)
            if (g.loose && go["looseV"].toInt(1) < 2)
            {
                g.width = 0;
                g.alignH = 0;
            }
            g.alignV = std::clamp(go["alignV"].toInt(1), 0, 2);
            // Вкладки; группа без "tabs" (ранний формат) — одна вкладка из title/tiles.
            const QJsonArray tabs = go.contains("tabs") ? go["tabs"].toArray() : QJsonArray{go};
            g.tabs.clear();
            for (const auto& tabv : tabs)
                g.tabs.append(tabFromJson(tabv.toObject()));
            if (g.tabs.isEmpty())
                g.tabs.append(Tab{});
            g.activeTab = go["activeTab"].toInt();
            out.append(g);
        }
        return out;
    }

    QJsonArray groupsToJson(const QList<Group>& groups)
    {
        QJsonArray arr;
        for (const Group& g : groups)
        {
            QJsonArray tabs;
            for (const Tab& tab : g.tabs)
                tabs.append(tabToJson(tab));
            QJsonObject go{{"tabs", tabs}, {"activeTab", g.activeTab}, {"clean", g.clean},
                           {"width", g.width}, {"column", g.column}};
            if (!g.id.isEmpty())
                go["id"] = g.id;
            if (g.color.isValid())
                go["color"] = g.color.name(QColor::HexArgb);
            if (g.joinPrev)
                go["joinPrev"] = true;
            if (g.widthBeforeWidget >= 0)
                go["widthBeforeWidget"] = g.widthBeforeWidget;
            if (g.labels >= 0)
                go["labels"] = g.labels;
            if (g.listMode)
                go["list"] = true;
            if (g.loose)
            {
                go["loose"] = true;
                go["alignH"] = g.alignH;
                go["looseV"] = 2;
                go["alignV"] = g.alignV;
            }
            arr.append(go);
        }
        return arr;
    }

    QList<Item> defaultSidebar()
    {
        QList<Item> out;
        for (auto loc : {QStandardPaths::DownloadLocation})
        {
            const QString path = QStandardPaths::writableLocation(loc);
            if (!path.isEmpty())
                out.append({QStandardPaths::displayName(loc), path, {}});
        }
        return out;
    }
}

#ifdef _WIN32
namespace
{
    HANDLE filesMutex()
    {
        static const HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\StartMenu.App.Files");
        return mutex;
    }
}
#endif

FileLock::FileLock()
{
#ifdef _WIN32
    if (const HANDLE mutex = filesMutex())
    {
        const DWORD r = WaitForSingleObject(mutex, 3000);
        m_owned = (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED); // ABANDONED — прошлый владелец упал, замок наш
    }
#endif
}

FileLock::~FileLock()
{
#ifdef _WIN32
    if (m_owned)
        ReleaseMutex(filesMutex());
#endif
}

QJsonObject readJsonFile(const QString& path, bool* ok, bool* broken)
{
    if (broken)
        *broken = false;
    if (ok)
        *ok = true;
    const FileLock lock; // не читать, пока другой процесс подменяет файл
    QFile f(path);
    if (!f.exists())
        return {}; // файла ещё нет — это нормально, будут значения по умолчанию
    // Антивирус или синхронизация может держать файл долю секунды — пробуем ещё немного
    bool opened = f.open(QIODevice::ReadOnly);
    for (int attempt = 0; !opened && attempt < 10; ++attempt)
    {
        Sleep(50);
        opened = f.open(QIODevice::ReadOnly);
    }
    if (!opened)
    {
        if (ok)
            *ok = false;
        return {};
    }
    const QByteArray data = f.readAll();
    f.close();
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (broken)
        *broken = err.error != QJsonParseError::NoError || !doc.isObject();
    if (err.error != QJsonParseError::NoError && !data.trimmed().isEmpty())
    {
        // Файл правили руками и ошиблись — сохраняем как есть, чтобы ничего не пропало.
        QFile::copy(path, path + QStringLiteral(".broken-")
                              + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
        return {};
    }
    return doc.object();
}

QJsonObject readJsonOrBackup(const QString& path, bool* failed, bool* lost)
{
    *failed = false;
    if (lost)
        *lost = false;
    bool ok = true, broken = false;
    const QJsonObject o = readJsonFile(path, &ok, &broken);
    if (ok && !broken)
        return o;
    bool bakOk = true, bakBroken = false;
    const QJsonObject bak = readJsonFile(path + QStringLiteral(".bak"), &bakOk, &bakBroken);
    // Файл занят — без копии сохранять нельзя. Испорчен — его содержимое уже отложено, можно начать заново
    *failed = !bakOk || (!ok && bak.isEmpty());
    if (lost)
        *lost = broken && bak.isEmpty();
    return bak;
}

void keepBackup(const QString& path)
{
    if (!QFile::exists(path))
        return;
    if (QFile::exists(path + QStringLiteral(".bak")))
    {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly) && !QJsonDocument::fromJson(f.readAll()).isObject())
            return;
    }
    QFile::remove(path + QStringLiteral(".bak"));
    QFile::copy(path, path + QStringLiteral(".bak"));
}

Config& Config::instance()
{
    static Config c;
    return c;
}

QString Config::filePath() const
{
    if (!m_fileOverride.isEmpty())
        return m_fileOverride;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + "/items.json";
}

bool Config::isWebLink(const QString& path)
{
    return path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
}

bool Config::looksLikeAddress(const QString& text)
{
    const QString s = text.trimmed();
    static const QRegularExpression space(QStringLiteral("\\s"));
    if (s.isEmpty() || s.contains(space))
        return false;
    static const QRegularExpression scheme(QStringLiteral("^[a-z][a-z0-9+.-]*://(.*)$"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression letter(QStringLiteral("[\\p{L}\\p{N}]"));
    if (const auto m = scheme.match(s); m.hasMatch())
        return m.captured(1).contains(letter);
    // Остался только сам сайт: без пути, имени пользователя и порта
    static const QRegularExpression tail(QStringLiteral("[/?#].*$")), port(QStringLiteral(":\\d{1,5}$"));
    const QString host = QString(s).remove(tail).section(QLatin1Char('@'), -1).remove(port);
    static const QRegularExpression local(QStringLiteral("^(localhost|(\\d{1,3}\\.){3}\\d{1,3}|\\[[0-9a-f:.]+\\])$"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression name(QStringLiteral("^([\\p{L}\\p{M}\\p{N}_-]+\\.)+\\p{L}[\\p{L}\\p{M}\\p{N}-]*\\.?$"));
    return local.match(host).hasMatch() || name.match(host).hasMatch();
}

Item Config::itemFromUrl(const QString& url)
{
    QString u = url.trimmed();
    if (!isWebLink(u))
        u = QStringLiteral("https://") + u;
    const QUrl q(u);
    QString host = q.host();
    if (host.startsWith(QStringLiteral("www.")))
        host = host.mid(4);
    // «youtube.com» → «Youtube», «music.yandex.ru» → «Music.yandex»
    QString name = host.section(QLatin1Char('.'), 0, -2);
    static const QRegularExpression ip(QStringLiteral("^[0-9.]+$|:"));
    if (name.isEmpty() || host.contains(ip))   // у IP-адреса нечего отрезать
        name = host;
    // Известные сайты — так, как они пишут себя сами
    static const QHash<QString, QString> brands{
        {QStringLiteral("youtube"), QStringLiteral("YouTube")}, {QStringLiteral("github"), QStringLiteral("GitHub")},
        {QStringLiteral("chatgpt"), QStringLiteral("ChatGPT")}, {QStringLiteral("tiktok"), QStringLiteral("TikTok")},
        {QStringLiteral("linkedin"), QStringLiteral("LinkedIn")}, {QStringLiteral("whatsapp"), QStringLiteral("WhatsApp")},
        {QStringLiteral("paypal"), QStringLiteral("PayPal")}, {QStringLiteral("vk"), QStringLiteral("VK")},
        {QStringLiteral("deepl"), QStringLiteral("DeepL")}, {QStringLiteral("soundcloud"), QStringLiteral("SoundCloud")},
        {QStringLiteral("netflix"), QStringLiteral("Netflix")}, {QStringLiteral("twitch"), QStringLiteral("Twitch")},
        {QStringLiteral("x"), QStringLiteral("X")}, {QStringLiteral("ok"), QStringLiteral("OK")}};
    if (const auto it = brands.constFind(name.toLower()); it != brands.constEnd())
        name = *it;
    else if (!name.isEmpty())
        name[0] = name[0].toUpper();
    if (name.isEmpty())
        name = url.trimmed();   // названия не вышло — подписываем адресом
    return {name, u, {}};
}

QString Config::displayName(const QString& name)
{
    QString s = name.trimmed();
    for (const QString& tail : {QStringLiteral(" — ярлык"), QStringLiteral(" - ярлык"), QStringLiteral(" — Shortcut"),
                                QStringLiteral(" - Shortcut"), QStringLiteral(" - Ярлык")})
        if (s.endsWith(tail, Qt::CaseInsensitive))
            s.chop(tail.size());
    for (const QString& ext : {QStringLiteral(".exe"), QStringLiteral(".lnk"), QStringLiteral(".url")})
        if (s.size() > ext.size() && s.endsWith(ext, Qt::CaseInsensitive))
            s.chop(ext.size());
    return s.isEmpty() ? name : s;
}

Item Config::itemFromPath(const QString& path)
{
    const QFileInfo fi(path);
    const QString abs = fi.absoluteFilePath();
    QString name = fi.isDir() ? fi.fileName() : fi.completeBaseName();
    if (name.isEmpty())
        name = QDir::toNativeSeparators(abs); // например, корень диска C:/
    return {name, abs, {}};
}

void Config::setActiveLayout(int i)
{
    const int next = std::clamp(i, 0, int(m_layouts.size()) - 1);
    if (next != m_active)
        m_previous = m_active;
    m_active = next;
}

void Config::load()
{
    m_layouts.clear();
    m_active = 0;
    m_previous = -1;
    m_sidebar.clear();

    // Файл не открылся или испорчен — берём запасную копию
    bool lost = false;
    const QJsonObject root = readJsonOrBackup(filePath(), &m_loadFailed, &lost);

    if (root.contains("layouts"))
    {
        for (const auto& lv : root["layouts"].toArray())
        {
            const QJsonObject lo = lv.toObject();
            m_layouts.append({lo["name"].toString(), groupsFromJson(lo["groups"].toArray())});
        }
        m_active = root["activeLayout"].toInt();
    }
    else if (root.contains("groups"))
    {
        // Формат до пространств: одна раскладка.
        m_layouts.append({TXT("Основное"), groupsFromJson(root["groups"].toArray())});
    }
    else if (root.contains("items"))
    {
        // Старый формат первой версии: плоский список → одна группа.
        Group g;
        g.title() = TXT("Закреплённые");
        for (const auto& v : root["items"].toArray())
            g.tiles().append({itemFromJson(v.toObject()), TileSize::Medium, false});
        m_layouts.append({TXT("Основное"), {}});
        if (!g.tiles().isEmpty())
            m_layouts.last().groups.append(g);
    }
    if (m_layouts.isEmpty())
        m_layouts.append({TXT("Основное"), {}});
    m_active = std::clamp(m_active, 0, int(m_layouts.size()) - 1);
    // Стандартные названия слоёв и групп («Основное», «Закреплённые»…) — на языке интерфейса,
    // даже если их сохранили на другом языке. Свои названия не меняются.
    for (Layout& l : m_layouts)
    {
        l.name = Lang::localizeDefault(l.name);
        for (Group& g : l.groups)
            for (Tab& t : g.tabs)
                t.title = Lang::localizeDefault(t.title);
    }

    m_pinKnown = root.contains("pinSeen");
    m_pinSeen.clear();
    for (const auto& v : root["pinSeen"].toArray())
        m_pinSeen.append(v.toString());
    m_startStamp = root["startStamp"].toInteger();
    m_startSeen.clear();
    for (const auto& v : root["startSeen"].toArray())
        m_startSeen.append(v.toString());

    if (root.contains("sidebar"))
        for (const auto& v : root["sidebar"].toArray())
            m_sidebar.append(itemFromJson(v.toObject()));
    else
        m_sidebar = defaultSidebar();

    // Единые виджеты: «Лимиты ChatGPT» (codexlimits) влились в «Лимиты ИИ» (claudelimits). Плитка переименовывается,
    // а если плитка claudelimits уже есть — лишняя убирается. Копию items.json до этой правки делает первая запись (save).
    m_widgetsUnified = false;
    if (findWidget(QStringLiteral("codexlimits")).valid())
    {
        m_widgetsUnified = !m_loadFailed;
        if (findWidget(QStringLiteral("claudelimits")).valid())
            while (removeWidgetTile(QStringLiteral("codexlimits")))
                ;
        else
        {
            const WidgetSpot sp = findWidget(QStringLiteral("codexlimits"));
            m_layouts[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].widget = QStringLiteral("claudelimits");
            while (removeWidgetTile(QStringLiteral("codexlimits")))
                ;
        }
    }

    normalize();

    // «Файл повреждён» должно пережить перезапуски и чужие сохранения: пометка рядом, пока плиток нет
    const QString mark = filePath() + QStringLiteral(".damaged");
    bool empty = true;
    for (const Layout& l : std::as_const(m_layouts))
        for (const Group& g : l.groups)
            for (const Tab& t : g.tabs)
                empty = empty && t.tiles.isEmpty();
    if (!empty)
        QFile::remove(mark);
    else if (lost)
        QFile(mark).open(QIODevice::WriteOnly);
    m_damaged = empty && QFile::exists(mark);
}

void Config::save() const
{
    QJsonArray layouts;
    for (const Layout& l : m_layouts)
        layouts.append(QJsonObject{{"name", l.name}, {"groups", groupsToJson(l.groups)}});
    QJsonArray sidebar;
    for (const Item& it : m_sidebar)
        sidebar.append(itemToJson(it));

    if (m_loadFailed)
        return; // загрузили пустоту из-за занятого файла — не затираем настоящие плитки
    // QSaveFile пишет во временный файл и подменяет — при сбое старый items.json не испортится.
    const FileLock lock;
    if (m_widgetsUnified)
    {
        // Первая запись после объединения виджетов (плитка «Лимиты ChatGPT» -> «Лимиты ИИ»): копия прежнего файла рядом, один раз
        const QString backup = QFileInfo(filePath()).absolutePath() + QStringLiteral("/items.before-widgets.json");
        if (!QFile::exists(backup))
            QFile::copy(filePath(), backup);
        m_widgetsUnified = false;
    }
    keepBackup(filePath());
    if (m_fileOverride.isEmpty())
        Backups::daily(filePath()); // раз в день — копия в backups (последние 7)
    QSaveFile f(filePath());
    if (f.open(QIODevice::WriteOnly))
    {
        f.write(QJsonDocument(QJsonObject{{"version", 3}, {"layouts", layouts}, {"activeLayout", m_active},
                                          {"sidebar", sidebar}, {"pinSeen", QJsonArray::fromStringList(m_pinSeen)},
                                          {"startStamp", m_startStamp}, {"startSeen", QJsonArray::fromStringList(m_startSeen)}})
                    .toJson(QJsonDocument::Indented));
        f.commit();
    }
}

namespace
{
    QString tileKey(const Tile& t)
    {
        return t.item.path + QLatin1Char('|') + t.item.args + QLatin1Char('|') + t.item.name + QLatin1Char('|') + t.widget;
    }

    QString groupKey(const Group& g)
    {
        if (!g.id.isEmpty())
            return g.id;
        const Tab& t = g.tabs.first();
        return t.title + QLatin1Char('|') + (t.tiles.isEmpty() ? QString() : tileKey(t.tiles.first()));
    }
}

QByteArray Config::stamp(QList<Group> groups)
{
    for (Group& g : groups)
    {
        g.activeTab = 0;
        for (Tab& tab : g.tabs)
            for (Tile& t : tab.tiles)
                if (t.isStack())
                    t.widget = t.stack.first();
    }
    return QJsonDocument(groupsToJson(groups)).toJson(QJsonDocument::Compact);
}

QByteArray Config::stamp() const
{
    QByteArray all;
    for (const Layout& l : m_layouts)
        all += l.name.toUtf8() + '\n' + stamp(l.groups) + '\n';
    return all;
}

QList<LabelOverride> Config::resetLabelOverrides()
{
    QList<LabelOverride> was;
    for (int l = 0; l < m_layouts.size(); ++l)
        for (int i = 0; i < m_layouts[l].groups.size(); ++i)
        {
            Group& g = m_layouts[l].groups[i];
            if (g.labels >= 0)
                was.append({l, i, -1, -1, groupKey(g), g.labels});
            g.labels = -1;
            for (int b = 0; b < g.tabs.size(); ++b)
                for (int n = 0; n < g.tabs[b].tiles.size(); ++n)
                {
                    Tile& t = g.tabs[b].tiles[n];
                    if (t.label >= 0)
                        was.append({l, i, b, n, tileKey(t), t.label});
                    t.label = -1;
                }
        }
    return was;
}

void Config::restoreLabelOverrides(const QList<LabelOverride>& list)
{
    for (const LabelOverride& o : list)
    {
        if (o.layout < 0 || o.layout >= m_layouts.size())
            continue;
        QList<Group>& groups = m_layouts[o.layout].groups;
        const bool inPlace = o.group >= 0 && o.group < groups.size();
        if (o.tile < 0)
        {
            Group* found = inPlace && groupKey(groups[o.group]) == o.key ? &groups[o.group] : nullptr;
            for (Group& g : groups)
                if (!found && groupKey(g) == o.key)
                    found = &g;
            if (found)
                found->labels = o.value;
            continue;
        }
        Tile* found = nullptr;
        if (inPlace && o.tab < groups[o.group].tabs.size())
        {
            QList<Tile>& tiles = groups[o.group].tabs[o.tab].tiles;
            if (o.tile < tiles.size() && tileKey(tiles[o.tile]) == o.key)
                found = &tiles[o.tile];
        }
        for (Group& g : groups)
            for (Tab& tab : g.tabs)
                for (Tile& t : tab.tiles)
                    if (!found && tileKey(t) == o.key)
                        found = &t;
        if (found)
            found->label = o.value;
    }
}

void Tile::setWidgetIds(const QStringList& ids)
{
    if (!ids.contains(widget))
        widget = ids.value(0);
    stack = ids.size() > 1 ? ids : QStringList{};
}

namespace
{
    // Виджеты, которые уже встретились, из плитки убираем. false — в ней ничего не осталось
    bool keepUnseen(Tile& t, QSet<QString>& seen)
    {
        QStringList left;
        for (const QString& id : t.widgetIds())
            if (!seen.contains(id))
            {
                seen.insert(id);
                left << id;
            }
        if (left.isEmpty())
            return false;
        t.setWidgetIds(left);
        return true;
    }
}

WidgetSpot Config::findWidget(const QString& id) const
{
    if (id.isEmpty())
        return {};
    for (int l = 0; l < m_layouts.size(); ++l)
        for (int g = 0; g < m_layouts[l].groups.size(); ++g)
        {
            const Group& grp = m_layouts[l].groups[g];
            for (int tb = 0; tb < grp.tabs.size(); ++tb)
                for (int t = 0; t < grp.tabs[tb].tiles.size(); ++t)
                    if (grp.tabs[tb].tiles[t].widget == id || grp.tabs[tb].tiles[t].stack.contains(id))
                        return {l, g, tb, t};
        }
    return {};
}

bool Config::removeWidgetTile(const QString& id)
{
    const WidgetSpot s = findWidget(id);
    if (!s.valid())
        return false;
    Group& g = m_layouts[s.layout].groups[s.group];
    if (Tile& t = g.tabs[s.tab].tiles[s.tile]; t.isStack())
    {
        // Из стопки уходит один: на его месте — следующий
        QStringList ids = t.stack;
        const int at = int(ids.indexOf(id));
        ids.removeAt(at);
        if (t.widget == id)
            t.widget = ids[at % ids.size()];
        t.setWidgetIds(ids);
        return true;
    }
    g.tabs[s.tab].tiles.removeAt(s.tile);
    if (g.widthBeforeWidget >= 0)
    {
        g.width = g.widthBeforeWidget;   // виджет растягивал группу — возвращаем её прежнюю ширину
        g.widthBeforeWidget = -1;
    }
    if (g.loose && g.tiles().isEmpty())
        m_layouts[s.layout].groups.removeAt(s.group); // опустевший блок свободных ярлыков исчезает
    return true;
}

void Config::insertWidgetDefault(const QString& id, QSize cells)
{
    removeWidgetTile(id);
    Tile t;
    t.widget = id;
    t.cells = QSize(std::clamp(cells.width(), 2, 16), std::clamp(cells.height(), 2, 8));
    t.size = TileSize::Large;

    QList<Group>& gs = m_layouts[m_active].groups;
    int lastCol = 0;
    for (const Group& g : gs)
        lastCol = qMax(lastCol, g.column);
    // Виджет всегда отдельным блоком — новым столбцом справа от всех
    Group g;
    g.loose = true;
    g.clean = true;
    g.width = 0;
    g.alignV = 0;
    g.column = gs.isEmpty() ? 0 : lastCol + 1;
    g.tiles().append(t);
    gs.append(g);
}

void Config::normalize()
{
    // Один id виджета — одна плитка на всё: остаётся первая, остальные удаляются
    QSet<QString> seen;
    for (Layout& l : m_layouts)
        for (Group& g : l.groups)
            for (Tab& tab : g.tabs)
                for (int i = 0; i < tab.tiles.size(); ++i)
                {
                    if (!tab.tiles[i].isWidget())
                        continue;
                    if (!keepUnseen(tab.tiles[i], seen))
                        tab.tiles.removeAt(i--);
                }
    for (Layout& l : m_layouts)
        normalizeGroups(l.groups);
    // Копия группы получила тот же id — он остаётся у первой
    QSet<QString> ids;
    for (Layout& l : m_layouts)
        for (Group& g : l.groups)
        {
            if (g.id.isEmpty())
                continue;
            if (ids.contains(g.id))
                g.id.clear();
            ids.insert(g.id);
        }
}

void Config::normalizeGroups(QList<Group>& groups)
{
    QList<int> used;
    QSet<QString> seenWidgets;
    for (Group& g : groups)
    {
        for (Tab& tab : g.tabs)
            for (int i = 0; i < tab.tiles.size(); ++i)
            {
                Tile& t = tab.tiles[i];
                if (!t.isWidget())
                    continue;
                if (!keepUnseen(t, seenWidgets))
                {
                    tab.tiles.removeAt(i--);
                    continue;
                }
                t.isFolder = false;
                t.children.clear();
                t.cells = QSize(std::clamp(t.cells.width(), 2, 16), std::clamp(t.cells.height(), 2, 8));
                g.listMode = false;
            }
        if (!(g.loose && g.width == 0)) // у блока свободных ярлыков 0 — «по размеру ярлыков»
            g.width = std::clamp(g.width, Theme::GroupMinCells, Theme::GroupMaxCells);
        g.column = qMax(0, g.column);
        if (!used.contains(g.column))
            used.append(g.column);
        if (g.tabs.isEmpty())
            g.tabs.append(Tab{});
        if (g.loose)
        {
            // Свободные ярлыки: одна «вкладка», без фона группы и без режима списка
            g.clean = true;
            g.listMode = false;
            g.joinPrev = false;
            while (g.tabs.size() > 1)
                g.tabs.removeLast();
        }
        g.activeTab = std::clamp(g.activeTab, 0, int(g.tabs.size()) - 1);

        for (Tab& tab : g.tabs)
            for (int i = int(tab.tiles.size()) - 1; i >= 0; --i)
            {
                Tile& t = tab.tiles[i];
                if (!t.isFolder)
                    continue;
                if (t.children.isEmpty())
                    tab.tiles.removeAt(i);
                else if (t.children.size() == 1)
                {
                    // Папка из одного элемента превращается обратно в обычную плитку.
                    t.item = t.children.first();
                    t.children.clear();
                    t.isFolder = false;
                }
            }
    }
    // Опустевший блок свободных ярлыков исчезает сам (как и обычная группа без плиток)
    for (int i = int(groups.size()) - 1; i >= 0; --i)
        if (groups[i].loose && groups[i].tiles().isEmpty())
            groups.removeAt(i);
    // Номера колонок без дыр: 0, 1, 2…
    std::sort(used.begin(), used.end());
    for (Group& g : groups)
        g.column = int(used.indexOf(g.column));
    // Первой группе колонки не к кому «присоединяться» справа.
    QSet<int> seenColumn;
    for (Group& g : groups)
    {
        if (!seenColumn.contains(g.column))
            g.joinPrev = false;
        seenColumn.insert(g.column);
    }
}
