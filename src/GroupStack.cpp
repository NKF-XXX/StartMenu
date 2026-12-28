#include "GroupStack.h"
#include "Demo.h"
#include "IconCache.h"
#include "OwnIcons.h"
#include "Lang.h"
#include "Scenes.h"
#include "Shell.h"
#include "Theme.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QStandardPaths>
#include <algorithm>

namespace GroupStack
{
    namespace
    {
        const QString kPrefix = QStringLiteral("group:");

        Item itemOf(const QJsonObject& o)
        {
            return {o["name"].toString(), o["path"].toString(), o["args"].toString(), o["icon"].toString()};
        }
    }

    bool isPin(const QString& pin) { return pin.startsWith(kPrefix, Qt::CaseInsensitive); }
    QString idOf(const QString& pin) { return pin.mid(kPrefix.size()); }
    QString pinOf(const QString& id) { return kPrefix + id; }

    int Stack::total() const
    {
        int n = 0;
        for (const STab& t : tabs)
            n += static_cast<int>(t.cells.size());
        return n;
    }

    QList<Item> Stack::firstIcons(int n) const
    {
        QList<Item> out;
        for (int k = -1; k < tabs.size(); ++k)
        {
            if (k == active)
                continue;
            for (const SCell& c : tabs.value(k < 0 ? active : k).cells)
            {
                if (out.size() >= n)
                    return out;
                out.append(c.folder ? c.children.value(0) : c.item);
            }
        }
        return out;
    }

    QHash<QString, Stack> parse(const QJsonObject& root)
    {
        QHash<QString, Stack> out;
        QList<QJsonArray> layouts;
        for (const auto& lv : root["layouts"].toArray())
            layouts.append(lv.toObject()["groups"].toArray());
        if (layouts.isEmpty())
            layouts.append(root["groups"].toArray());
        for (const QJsonArray& groups : std::as_const(layouts))
        {
            QList<int> order; // свободные ярлыки номера не имеют
            for (int i = 0; i < groups.size(); ++i)
                if (!groups[i].toObject()["loose"].toBool())
                    order.append(i);
            std::stable_sort(order.begin(), order.end(),
                             [&groups](int a, int b) { return groups[a].toObject()["column"].toInt() < groups[b].toObject()["column"].toInt(); });
            for (int n = 0; n < order.size(); ++n)
            {
                const QJsonObject go = groups[order[n]].toObject();
                Stack s;
                s.id = go["id"].toString();
                if (s.id.isEmpty() || out.contains(s.id))
                    continue;
                s.number = n + 1;
                const QJsonArray tabs = go.contains("tabs") ? go["tabs"].toArray() : QJsonArray{go};
                for (const auto& tv : tabs)
                {
                    const QJsonObject to = tv.toObject();
                    STab t;
                    t.title = to["title"].toString();
                    for (const auto& cv : to["tiles"].toArray())
                    {
                        const QJsonObject o = cv.toObject();
                        if (!o["widget"].toString().isEmpty())
                            continue;
                        SCell c;
                        c.item = itemOf(o);
                        c.folder = o["folder"].toBool();
                        for (const auto& iv : o["items"].toArray())
                            c.children.append(itemOf(iv.toObject()));
                        if (c.folder ? c.children.isEmpty() : c.item.path.isEmpty())
                            continue;
                        t.cells.append(c);
                    }
                    s.tabs.append(t);
                }
                if (s.tabs.isEmpty())
                    s.tabs.append(STab{});
                s.active = std::clamp(go["activeTab"].toInt(), 0, static_cast<int>(s.tabs.size()) - 1);
                out.insert(s.id, s);
            }
        }
        return out;
    }

    QString filePath()
    {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/items.json");
    }

    bool read(QHash<QString, Stack>& out)
    {
        QFile f(filePath());
        if (!f.open(QIODevice::ReadOnly))
            return false;
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject())
            return false;
        out = parse(doc.object());
        return true;
    }

    Stack demo()
    {
        const auto cell = [](const QString& name, const char* icon) {
            return SCell{Item{name, QStringLiteral("demo:") + QLatin1String(icon), {}, QStringLiteral("demo:") + QLatin1String(icon)}, false, {}};
        };
        Stack s;
        s.id = QStringLiteral("demo");
        s.number = 2;
        s.tabs.append({TXT("Творчество"), {cell(TXT("Дизайн"), "design"), cell(TXT("Фото"), "photos"), cell(TXT("Видео"), "video"), cell(TXT("Код"), "code"), cell(TXT("Музыка"), "music")}});
        return s;
    }

    QPixmap itemIcon(const Item& it, int px)
    {
        if (Scenes::isScene(it)) // плитка сцены в поповере группы — тоже 2×2
        {
            Stack s;
            STab tab;
            for (const Item& m : Scenes::members(it))
                tab.cells.append({m, false, {}});
            s.tabs.append(tab);
            return stackIcon(s, px);
        }
        if (const QString own = OwnIcons::fileFor(it); !own.isEmpty())
            if (const QImage img(own); !img.isNull())
                return QPixmap::fromImage(img.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        const QString source = it.icon.isEmpty() ? it.path : it.icon;
        if (const QImage demo = Demo::icon(source, px); !demo.isNull())
            return QPixmap::fromImage(demo);
        if (source.isEmpty())
            return {};
        QPixmap pm;
        if (Config::isWebLink(source))
            pm.load(IconCache::faviconFile(source), "PNG"); // значок сайта уже скачало меню
        else
            pm = WinShell::loadIcon(source, px);
        if (!pm.isNull() && (pm.width() != px || pm.height() != px))
            pm = pm.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return pm;
    }

    QPixmap stackIcon(const Stack& s, int px)
    {
        QPixmap out(px, px);
        out.fill(Qt::transparent);
        const qreal cell = px * 11.0 / 24, gap = px * 2.0 / 24;
        const QList<Item> items = s.firstIcons(4);
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 4; ++i)
        {
            const QRectF r((i % 2) * (cell + gap), (i / 2) * (cell + gap), cell, cell);
            const QPixmap pm = i < items.size() ? itemIcon(items[i], qRound(cell * 2)) : QPixmap();
            if (!pm.isNull())
            {
                p.drawPixmap(r, pm, QRectF(pm.rect()));
                continue;
            }
            QColor c = Theme::SubText.color(); // пустая клетка или плитка без значка
            c.setAlpha(i < items.size() ? 150 : 55);
            p.setBrush(c);
            p.drawRoundedRect(r, cell * 0.24, cell * 0.24);
        }
        return out;
    }
}
