#include "Glyphs.h"

#include <QPainter>
#include <cmath>
#include <QPainterPath>

namespace Glyphs
{
void draw(QPainter& p, Kind kind, const QRectF& box, const QColor& color, const QColor& background)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(color, 1.5);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    if (kind >= Kind::Reset) // поздние значки: рисунок в поле 16×16, растягивается на весь box
    {
        p.translate(box.topLeft());
        p.scale(box.width() / 16, box.height() / 16);
        QPainterPath path;
        const auto line = [&path](std::initializer_list<QPointF> pts) {
            auto it = pts.begin();
            path.moveTo(*it);
            while (++it != pts.end())
                path.lineTo(*it);
        };
        if (kind == Kind::Reset) // круговая стрелка против часовой, разрыв слева сверху
        {
            const QRectF circle(8 - 5.2, 8.4 - 5.2, 10.4, 10.4);
            path.arcMoveTo(circle, 140);
            path.arcTo(circle, 140, -310);
            const QPointF a = QPointF(8, 8.4) + 5.2 * QPointF(std::cos(-140 * 3.14159265 / 180), std::sin(-140 * 3.14159265 / 180));
            line({a + QPointF(-0.35, -3.1), a + QPointF(-0.35, 0.25), a + QPointF(3.0, 0.25)});
        }
        else if (kind == Kind::Skip || kind == Kind::Play)
        {
            p.setBrush(color);
            if (kind == Kind::Skip)
                line({{4, 3.6}, {4, 12.4}, {10.2, 8}, {4, 3.6}});
            else
                line({{5.2, 3.4}, {5.2, 12.6}, {12.2, 8}, {5.2, 3.4}});
            path.closeSubpath();
            if (kind == Kind::Skip)
                line({{12.6, 3.6}, {12.6, 12.4}});
        }
        else if (kind == Kind::Pause)
        {
            pen.setWidthF(2.4);
            p.setPen(pen);
            line({{5.4, 4}, {5.4, 12}});
            line({{10.6, 4}, {10.6, 12}});
        }
        else if (kind == Kind::Check)
            line({{3, 8.5}, {6.5, 12}, {13, 4.5}});
        else if (kind == Kind::Render) // экран с треугольником
        {
            p.drawRoundedRect(QRectF(2, 3, 12, 10), 2, 2);
            p.setBrush(color);
            line({{6.7, 5.9}, {6.7, 10.1}, {10.2, 8}, {6.7, 5.9}});
            path.closeSubpath();
        }
        else if (kind == Kind::Chat) // облачко сообщения с точками
        {
            path.moveTo(4.5, 11.5);
            path.lineTo(4, 11.5);
            path.quadTo(2, 11.5, 2, 9.5);
            path.lineTo(2, 4.5);
            path.quadTo(2, 2.5, 4, 2.5);
            path.lineTo(12, 2.5);
            path.quadTo(14, 2.5, 14, 4.5);
            path.lineTo(14, 9.5);
            path.quadTo(14, 11.5, 12, 11.5);
            path.lineTo(7.5, 11.5);
            path.lineTo(4.5, 14);
            path.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            for (const qreal dx : {5.2, 8.0, 10.8})
                p.drawEllipse(QPointF(dx, 7), 1, 1);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
        }
        else // Lap — флажок
        {
            line({{4, 13.4}, {4, 2.8}});
            line({{4, 3.2}, {12.4, 3.2}, {10.2, 6.1}, {12.4, 9}, {4, 9}});
        }
        p.drawPath(path);
        p.restore();
        return;
    }

    const QRectF r = box.adjusted(2, 2, -2, -2);
    const qreal x = r.x(), y = r.y(), w = r.width(), h = r.height();

    switch (kind)
    {
    case Kind::Tiles:
    {
        const qreal s = (w - 3) / 2;
        for (int i = 0; i < 4; ++i)
            p.drawRoundedRect(QRectF(x + (i % 2) * (s + 3), y + (i / 2) * (s + 3), s, s), 1.5, 1.5);
        break;
    }
    case Kind::List:
        for (int i = 0; i < 3; ++i)
        {
            const qreal yy = y + h * (0.2 + 0.3 * i);
            p.drawRect(QRectF(x, yy - 1.5, 3, 3));
            p.drawLine(QPointF(x + 7, yy), QPointF(x + w, yy));
        }
        break;
    case Kind::Layers:
    {
        // Два «листа» ромбом друг над другом — набор раскладок.
        auto diamond = [&](qreal cy) {
            const QPointF pts[4] = {{x + w / 2, cy - h * 0.22}, {x + w, cy}, {x + w / 2, cy + h * 0.22}, {x, cy}};
            p.drawPolygon(pts, 4);
        };
        p.setBrush(background);
        diamond(y + h * 0.62);
        diamond(y + h * 0.38);
        break;
    }
    case Kind::Documents:
    {
        QPainterPath path;
        path.moveTo(x + w * 0.15, y);
        path.lineTo(x + w * 0.6, y);
        path.lineTo(x + w * 0.85, y + h * 0.25);
        path.lineTo(x + w * 0.85, y + h);
        path.lineTo(x + w * 0.15, y + h);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(x + w * 0.32, y + h * 0.5), QPointF(x + w * 0.68, y + h * 0.5));
        p.drawLine(QPointF(x + w * 0.32, y + h * 0.72), QPointF(x + w * 0.68, y + h * 0.72));
        break;
    }
    case Kind::Folder:
    {
        QPainterPath path;
        path.moveTo(x, y + h * 0.15);
        path.lineTo(x + w * 0.38, y + h * 0.15);
        path.lineTo(x + w * 0.5, y + h * 0.3);
        path.lineTo(x + w, y + h * 0.3);
        path.lineTo(x + w, y + h * 0.88);
        path.lineTo(x, y + h * 0.88);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(x, y + h * 0.45), QPointF(x + w, y + h * 0.45));
        break;
    }
    case Kind::Downloads:
    {
        const qreal cx = x + w / 2;
        p.drawLine(QPointF(cx, y), QPointF(cx, y + h * 0.7));
        const QPointF arrow[3] = {{cx - w * 0.3, y + h * 0.42}, {cx, y + h * 0.72}, {cx + w * 0.3, y + h * 0.42}};
        p.drawPolyline(arrow, 3);
        p.drawLine(QPointF(x + w * 0.1, y + h), QPointF(x + w * 0.9, y + h));
        break;
    }
    case Kind::Settings:
    {
        const qreal y1 = y + h * 0.3, y2 = y + h * 0.72;
        p.drawLine(QPointF(x, y1), QPointF(x + w, y1));
        p.drawLine(QPointF(x, y2), QPointF(x + w, y2));
        p.setBrush(background);
        p.drawEllipse(QPointF(x + w * 0.66, y1), 2.8, 2.8);
        p.drawEllipse(QPointF(x + w * 0.34, y2), 2.8, 2.8);
        break;
    }
    case Kind::Run:
    {
        p.drawRoundedRect(QRectF(x, y + h * 0.1, w, h * 0.8), 2, 2);
        p.drawLine(QPointF(x, y + h * 0.32), QPointF(x + w, y + h * 0.32));
        const QPointF chevron[3] = {{x + w * 0.32, y + h * 0.48}, {x + w * 0.5, y + h * 0.6}, {x + w * 0.32, y + h * 0.72}};
        p.drawPolyline(chevron, 3);
        break;
    }
    case Kind::Clipboard:
    {
        // Планшет с зажимом сверху и строчками
        p.drawRoundedRect(QRectF(x + w * 0.12, y + h * 0.1, w * 0.76, h * 0.9), 2, 2);
        p.setBrush(background);
        p.drawRoundedRect(QRectF(x + w * 0.32, y, w * 0.36, h * 0.22), 1.5, 1.5);
        p.drawLine(QPointF(x + w * 0.32, y + h * 0.48), QPointF(x + w * 0.68, y + h * 0.48));
        p.drawLine(QPointF(x + w * 0.32, y + h * 0.7), QPointF(x + w * 0.58, y + h * 0.7));
        break;
    }
    case Kind::Volume:
    case Kind::VolumeMute:
    {
        // Динамик; справа — две «волны» или крестик
        QPainterPath sp;
        sp.moveTo(x, y + h * 0.36);
        sp.lineTo(x + w * 0.22, y + h * 0.36);
        sp.lineTo(x + w * 0.48, y + h * 0.1);
        sp.lineTo(x + w * 0.48, y + h * 0.9);
        sp.lineTo(x + w * 0.22, y + h * 0.64);
        sp.lineTo(x, y + h * 0.64);
        sp.closeSubpath();
        p.drawPath(sp);
        if (kind == Kind::Volume)
        {
            p.drawArc(QRectF(x + w * 0.42, y + h * 0.3, w * 0.3, h * 0.4), -50 * 16, 100 * 16);
            p.drawArc(QRectF(x + w * 0.42, y + h * 0.1, w * 0.56, h * 0.8), -50 * 16, 100 * 16);
        }
        else
        {
            p.drawLine(QPointF(x + w * 0.66, y + h * 0.36), QPointF(x + w * 0.94, y + h * 0.64));
            p.drawLine(QPointF(x + w * 0.94, y + h * 0.36), QPointF(x + w * 0.66, y + h * 0.64));
        }
        break;
    }
    case Kind::Sun:
    {
        // Круг и восемь коротких лучей
        const QPointF c(x + w / 2, y + h / 2);
        p.drawEllipse(c, w * 0.2, h * 0.2);
        for (int i = 0; i < 8; ++i)
        {
            const qreal a = i * 3.14159265 / 4;
            const QPointF d(std::cos(a), std::sin(a));
            p.drawLine(c + d * (w * 0.34), c + d * (w * 0.47));
        }
        break;
    }
    case Kind::Moon:
    {
        // Полумесяц: большой круг минус сдвинутый круг
        QPainterPath full, cut;
        full.addEllipse(QPointF(x + w * 0.5, y + h * 0.5), w * 0.42, h * 0.42);
        cut.addEllipse(QPointF(x + w * 0.74, y + h * 0.3), w * 0.36, h * 0.36);
        p.drawPath(full.subtracted(cut));
        break;
    }
    case Kind::Power:
    {
        const QRectF c = r.adjusted(w * 0.06, h * 0.1, -w * 0.06, -h * 0.02);
        // Дуга с разрывом сверху: углы в Qt — 1/16 градуса, против часовой от «трёх часов».
        p.drawArc(c, 125 * 16, 290 * 16);
        p.drawLine(QPointF(x + w / 2, y), QPointF(x + w / 2, y + h * 0.45));
        break;
    }
    case Kind::Star:
    {
        // Пятиконечная звезда: внешние и внутренние вершины по очереди
        const QPointF c(x + w / 2, y + h * 0.54);
        const qreal ro = qMin(w, h) * 0.55, ri = ro * 0.42;
        QPointF pts[10];
        for (int i = 0; i < 10; ++i)
        {
            const qreal a = -3.14159265 / 2 + i * 3.14159265 / 5;
            const qreal rr = (i % 2 == 0) ? ro : ri;
            pts[i] = QPointF(c.x() + std::cos(a) * rr, c.y() + std::sin(a) * rr);
        }
        p.drawPolygon(pts, 10);
        break;
    }
    case Kind::Heart:
    {
        QPainterPath path;
        path.moveTo(x + w * 0.5, y + h * 0.92);
        path.cubicTo(x - w * 0.12, y + h * 0.5, x + w * 0.1, y - h * 0.02, x + w * 0.5, y + h * 0.3);
        path.cubicTo(x + w * 0.9, y - h * 0.02, x + w * 1.12, y + h * 0.5, x + w * 0.5, y + h * 0.92);
        p.drawPath(path);
        break;
    }
    case Kind::Home:
    {
        const QPointF roof[3] = {{x, y + h * 0.48}, {x + w * 0.5, y + h * 0.06}, {x + w, y + h * 0.48}};
        p.drawPolyline(roof, 3);
        const QPointF body[4] = {{x + w * 0.16, y + h * 0.4}, {x + w * 0.16, y + h * 0.94}, {x + w * 0.84, y + h * 0.94}, {x + w * 0.84, y + h * 0.4}};
        p.drawPolyline(body, 4);
        p.drawRect(QRectF(x + w * 0.4, y + h * 0.62, w * 0.2, h * 0.32));
        break;
    }
    case Kind::Globe:
    {
        const QRectF c(x + w * 0.04, y + h * 0.04, w * 0.92, h * 0.92);
        p.drawEllipse(c);
        p.drawEllipse(QRectF(x + w * 0.3, y + h * 0.04, w * 0.4, h * 0.92));
        p.drawLine(QPointF(x + w * 0.04, y + h * 0.5), QPointF(x + w * 0.96, y + h * 0.5));
        break;
    }
    case Kind::Window:
    {
        p.drawRoundedRect(QRectF(x, y + h * 0.1, w, h * 0.8), 2, 2);
        p.drawLine(QPointF(x, y + h * 0.34), QPointF(x + w, y + h * 0.34));
        p.drawPoint(QPointF(x + w * 0.16, y + h * 0.22));
        p.drawPoint(QPointF(x + w * 0.3, y + h * 0.22));
        break;
    }
    case Kind::Bolt:
    {
        const QPointF pts[6] = {{x + w * 0.6, y}, {x + w * 0.16, y + h * 0.56}, {x + w * 0.48, y + h * 0.56},
                                {x + w * 0.38, y + h}, {x + w * 0.84, y + h * 0.4}, {x + w * 0.52, y + h * 0.4}};
        p.drawPolygon(pts, 6);
        break;
    }
    case Kind::Music:
    {
        p.drawEllipse(QPointF(x + w * 0.26, y + h * 0.8), w * 0.17, h * 0.13);
        p.drawEllipse(QPointF(x + w * 0.76, y + h * 0.68), w * 0.17, h * 0.13);
        p.drawLine(QPointF(x + w * 0.43, y + h * 0.8), QPointF(x + w * 0.43, y + h * 0.14));
        p.drawLine(QPointF(x + w * 0.93, y + h * 0.68), QPointF(x + w * 0.93, y + h * 0.02));
        p.drawLine(QPointF(x + w * 0.43, y + h * 0.14), QPointF(x + w * 0.93, y + h * 0.02));
        break;
    }
    case Kind::Pencil:
    {
        QPainterPath path;
        path.moveTo(x + w * 0.1, y + h * 0.92);
        path.lineTo(x + w * 0.18, y + h * 0.62);
        path.lineTo(x + w * 0.68, y + h * 0.12);
        path.lineTo(x + w * 0.88, y + h * 0.32);
        path.lineTo(x + w * 0.38, y + h * 0.82);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(x + w * 0.58, y + h * 0.22), QPointF(x + w * 0.78, y + h * 0.42));
        break;
    }
    default: break; // эти значки нарисованы выше
    }
    p.restore();
}

QList<Kind> customKinds()
{
    return {Kind::Star,  Kind::Heart,     Kind::Home,      Kind::Globe,   Kind::Window,    Kind::Bolt,  Kind::Music,   Kind::Pencil,
            Kind::Folder, Kind::Documents, Kind::Downloads, Kind::Layers, Kind::Run,       Kind::Clipboard, Kind::Tiles, Kind::Settings};
}

namespace
{
    struct Named
    {
        Kind kind;
        const char* name;
    };
    const Named kNames[] = {
        {Kind::Tiles, "tiles"},       {Kind::List, "list"},       {Kind::Layers, "layers"},     {Kind::Documents, "documents"},
        {Kind::Folder, "folder"},     {Kind::Downloads, "downloads"}, {Kind::Settings, "settings"}, {Kind::Run, "run"},
        {Kind::Power, "power"},       {Kind::Clipboard, "clipboard"}, {Kind::Volume, "volume"}, {Kind::VolumeMute, "volumemute"},
        {Kind::Sun, "sun"},           {Kind::Moon, "moon"},       {Kind::Star, "star"},         {Kind::Heart, "heart"},
        {Kind::Home, "home"},         {Kind::Globe, "globe"},     {Kind::Window, "window"},     {Kind::Bolt, "bolt"},
        {Kind::Music, "music"},       {Kind::Pencil, "pencil"},
    };
}

QString name(Kind kind)
{
    for (const Named& n : kNames)
        if (n.kind == kind)
            return QString::fromLatin1(n.name);
    return {};
}

bool fromName(const QString& name, Kind* out)
{
    for (const Named& n : kNames)
        if (name == QLatin1String(n.name))
        {
            if (out)
                *out = n.kind;
            return true;
        }
    return false;
}
}
