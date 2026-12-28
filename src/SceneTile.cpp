#include "SceneTile.h"
#include "Lang.h"
#include "Scenes.h"
#include "Skin.h"
#include "Theme.h"

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace SceneTile
{
namespace
{
    constexpr qreal Seam = 2;          // просвет между окнами, px
    constexpr qreal ScreenGap = 6;     // между экранами
    constexpr int MaxWindows = 12;     // на одном экране; больше на плитке не разобрать

    Tone toTone(const QColor& c)
    {
        const auto lin = [](qreal v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        const qreal r = lin(c.redF()), g = lin(c.greenF()), b = lin(c.blueF());
        const qreal l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
        const qreal m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
        const qreal s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
        const qreal A = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, B = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
        Tone t;
        t.l = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
        t.c = std::hypot(A, B);
        t.h = std::fmod(qRadiansToDegrees(std::atan2(B, A)) + 360, 360);
        t.neutral = t.c < 0.04;
        return t;
    }

    qreal hueGap(qreal a, qreal b) { return std::abs(std::fmod(a - b + 540, 360) - 180); }

    // Светлая ли карточка под схемой: по цвету текста, а не по теме — у Bento карточки светлые и в тёмной
    bool onLight() { return toTone(Theme::TextColor.color()).l < 0.5; }

    struct Map
    {
        QPixmap pic;
        QList<int> hidden;             // записи сцены, которых на схеме не видно
    };

    struct Win
    {
        int entry = -1;
        QRectF part;                   // доли рабочей области
    };
    struct Screen
    {
        QString name;
        QSize work;
        int left = INT_MAX;
        QList<Win> wins;               // верхние — первыми, как в сцене
    };

    QList<Screen> screensOf(const QList<Scenes::Entry>& entries, QList<int>& hidden)
    {
        const QList<Scenes::Monitor> real = Scenes::monitors();
        QList<Screen> out;
        for (int i = 0; i < entries.size(); ++i)
        {
            const Scenes::Entry& e = entries[i];
            if (e.state == Scenes::State::Minimized || e.work.isEmpty())
            {
                hidden << i;
                continue;
            }
            auto at = std::find_if(out.begin(), out.end(), [&e](const Screen& s) { return s.name == e.monitor; });
            if (at == out.end())
            {
                Screen s;
                s.name = e.monitor;
                s.work = e.work;
                for (const Scenes::Monitor& m : real)
                    if (m.name == e.monitor)
                        s.left = m.full.left();
                out.append(s);
                at = out.end() - 1;
            }
            const QRectF all(0, 0, 1, 1);
            QRectF part = all;
            if (e.state == Scenes::State::Normal)
                part = QRectF(qreal(e.rect.x()) / e.work.width(), qreal(e.rect.y()) / e.work.height(), qreal(e.rect.width()) / e.work.width(),
                              qreal(e.rect.height()) / e.work.height()) & all;
            if (part.width() < 0.01 || part.height() < 0.01 || at->wins.size() >= MaxWindows)
                hidden << i;
            else
                at->wins.append({i, part});
        }
        std::stable_sort(out.begin(), out.end(), [](const Screen& a, const Screen& b) { return a.left < b.left; });
        return out;
    }

    Item itemOf(const Scenes::Entry& e) { return Scenes::members(Scenes::makeItem({}, {e})).value(0); }

    Tone cachedTone(const Item& item, const QPixmap& pm)
    {
        static QHash<QString, Tone> cache;
        const auto it = cache.constFind(item.path);
        if (it != cache.constEnd())
            return *it;
        const Tone t = toneOf(pm.toImage());
        cache.insert(item.path, t);
        return t;
    }

    QPainterPath rounded(const QRectF& r)
    {
        const qreal rad = std::min(8.0, std::min(r.width(), r.height()) * 0.28);
        QPainterPath path;
        path.addRoundedRect(r, rad, rad);
        return path;
    }

    void paintScreen(QPainter& p, const Screen& s, const QRectF& area, const QList<Scenes::Entry>& entries, qreal dpr, int maxIcon, const Icon& icon,
                     bool& complete, QList<int>& hidden)
    {
        const bool light = onLight();
        const auto snap = [dpr](qreal v) { return std::round(v * dpr) / dpr; };
        QList<QRectF> rects;
        QList<Tone> tones;
        for (const Win& w : s.wins)
        {
            // Просвет — только между окнами: у края экрана окно стоит вплотную
            qreal l = area.x() + w.part.left() * area.width(), r = area.x() + w.part.right() * area.width();
            qreal t = area.y() + w.part.top() * area.height(), b = area.y() + w.part.bottom() * area.height();
            l += l > area.left() + 0.5 ? Seam / 2 : 0;
            t += t > area.top() + 0.5 ? Seam / 2 : 0;
            r -= r < area.right() - 0.5 ? Seam / 2 : 0;
            b -= b < area.bottom() - 0.5 ? Seam / 2 : 0;
            rects << QRectF(QPointF(snap(l), snap(t)), QPointF(std::max(snap(r), snap(l) + 2), std::max(snap(b), snap(t) + 2)));
            const Item item = itemOf(entries[w.entry]);
            const QPixmap pm = icon(item, 32);
            complete = complete && !pm.isNull();
            tones << (pm.isNull() ? Tone{0.5, 0, 0, true} : cachedTone(item, pm));
        }
        // Окна занимают не весь экран — показываем сам экран, иначе непонятно, где они стоят
        QRegion bare(0, 0, 100, 100);
        for (const Win& w : s.wins)
            bare -= QRectF(w.part.x() * 100, w.part.y() * 100, w.part.width() * 100, w.part.height() * 100).toAlignedRect();
        int empty = 0;
        for (const QRect& b : bare)
            empty += b.width() * b.height();
        if (empty > 300)
        {
            QColor screen = Theme::TextColor.color();
            screen.setAlphaF(0.07f);
            p.fillPath(rounded(area), screen);
        }
        const QList<Tone> fill = fills(rects, tones, light);
        for (int i = int(rects.size()) - 1; i >= 0; --i)
        {
            const QRectF& r = rects[i];
            const QList<QRectF> over = rects.mid(0, i);
            const QRectF seen = visiblePart(r, over);
            if (seen.width() < 3 || seen.height() < 3)
            {
                hidden << s.wins[i].entry;
                continue;
            }
            QPainterPath shape = rounded(r);
            for (const QRectF& o : over)
                if (o.intersects(r))
                    shape = shape.subtracted(rounded(o.adjusted(-Seam, -Seam, Seam, Seam)));
            int side = int(std::min({qreal(maxIcon), seen.width() - 2, seen.height() - 2}));
            side -= side > 10 ? side % 2 : 0;
            // Свет идёт от значка и доходит до краёв: большое окно не мутнеет, маленькое не остаётся плоским
            const QPointF c = seen.center();
            const qreal reach = std::max({std::hypot(r.width(), r.height()) * 0.62, side * 1.25, 10.0});
            const Tone& base = fill[i];
            Tone mid = base, edge = base;
            mid.l += light ? -0.045 : 0.085;
            mid.c *= 1.45;
            edge.l += light ? 0.035 : -0.045;
            edge.c *= 0.85;
            QRadialGradient g(c, reach);
            g.setColorAt(0, toColor(mid));
            g.setColorAt(0.45, toColor(base));
            g.setColorAt(1, toColor(edge));
            p.fillPath(shape, g);
            if (side >= 7)
            {
                const QPixmap pm = icon(itemOf(entries[s.wins[i].entry]), side);
                complete = complete && !pm.isNull();
                if (!pm.isNull())
                    p.drawPixmap(QRectF(snap(c.x() - side / 2.0), snap(c.y() - side / 2.0), side, side), pm, QRectF(pm.rect()));
            }
        }
    }

    const Map& mapOf(const Item& scene, const QList<Scenes::Entry>& entries, const QSize& size, qreal dpr, int maxIcon, const Icon& icon)
    {
        static QHash<QString, Map> cache;
        static Map draft;
        const QString key = QStringLiteral("%1|%2|%3|%4|").arg(size.width()).arg(size.height()).arg(dpr).arg(onLight()) + scene.args;
        if (const auto it = cache.constFind(key); it != cache.constEnd())
            return *it;
        Map m;
        m.pic = QPixmap((QSizeF(size) * dpr).toSize());
        m.pic.setDevicePixelRatio(dpr);
        m.pic.fill(Qt::transparent);
        const QList<Screen> screens = screensOf(entries, m.hidden);
        bool complete = true;
        {
            QPainter p(&m.pic);
            p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
            qreal total = 0;
            for (const Screen& s : screens)
                total += s.work.width();
            const qreal room = size.width() - ScreenGap * (screens.size() - 1);
            qreal x = 0;
            for (const Screen& s : screens)
            {
                const QRectF area(x, 0, room * s.work.width() / total, size.height());
                paintScreen(p, s, area, entries, dpr, maxIcon, icon, complete, m.hidden);
                x += area.width() + ScreenGap;
            }
        }
        if (!complete) // значки ещё грузятся: картинку не запоминаем
        {
            draft = m;
            return draft;
        }
        if (cache.size() > 48)
            cache.clear();
        return *cache.insert(key, m);
    }
}

Tone toneOf(const QImage& icon)
{
    const QImage img = icon.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
    qreal bins[36] = {}, inner[36] = {}, sumL = 0, sumC = 0;
    int solid = 0, chroma = 0;
    QList<std::pair<Tone, qreal>> px;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
        {
            const QRgb c = img.pixel(x, y);
            if (qAlpha(c) < 128)
                continue;
            const Tone t = toTone(QColor(c));
            ++solid;
            sumL += t.l;
            if (t.neutral)
                continue;
            ++chroma;
            const int b = int(t.h / 10) % 36;
            bins[b] += t.c;
            sumC += t.c;
            if (std::hypot(x - (img.width() - 1) / 2.0, y - (img.height() - 1) / 2.0) < img.width() * 0.22)
                inner[b] += t.c;
            px.append({t, t.c});
        }
    Tone out;
    if (!solid)
        return {0.5, 0, 0, true};
    out.l = sumL / solid;
    if (chroma < solid * 0.15)
        return out;
    const auto around = [](const qreal* h, int b) { return h[(b + 35) % 36] + h[b] + h[(b + 1) % 36]; };
    const auto top = [&around](const qreal* h) {
        int best = 0;
        for (int b = 1; b < 36; ++b)
            if (around(h, b) > around(h, best))
                best = b;
        return best;
    };
    int best = top(bins);
    if (around(bins, best) < sumC * 0.5) // ни один цвет не главный
        if (const int in = top(inner); around(inner, in) > 0)
            best = in;
    qreal A = 0, B = 0, C = 0, W = 0;
    for (const auto& [t, w] : std::as_const(px))
        if (hueGap(t.h, best * 10 + 5) <= 15)
        {
            A += w * std::cos(qDegreesToRadians(t.h));
            B += w * std::sin(qDegreesToRadians(t.h));
            C += w * t.c;
            W += w;
        }
    out.neutral = false;
    out.h = std::fmod(qRadiansToDegrees(std::atan2(B, A)) + 360, 360);
    out.c = W > 0 ? C / W : 0;
    return out;
}

QColor toColor(const Tone& t)
{
    const qreal a = t.c * std::cos(qDegreesToRadians(t.h)), b = t.c * std::sin(qDegreesToRadians(t.h));
    const qreal l = std::pow(t.l + 0.3963377774 * a + 0.2158037573 * b, 3), m = std::pow(t.l - 0.1055613458 * a - 0.0638541728 * b, 3),
                s = std::pow(t.l - 0.0894841775 * a - 1.2914855480 * b, 3);
    const auto g = [](qreal c) { return float(std::clamp(c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1 / 2.4) - 0.055, 0.0, 1.0)); };
    return QColor::fromRgbF(g(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s), g(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
                            g(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s));
}

QList<Tone> fills(const QList<QRectF>& rects, const QList<Tone>& tones, bool light)
{
    QList<Tone> out = tones;
    QList<int> order, done;
    for (int i = 0; i < rects.size(); ++i)
        order << i;
    std::stable_sort(order.begin(), order.end(), [&rects](int a, int b) { return rects[a].width() * rects[a].height() > rects[b].width() * rects[b].height(); });
    const QList<qreal> steps = light ? QList<qreal>{0, -0.08, 0.07} : QList<qreal>{0, 0.10, -0.07};
    for (const int i : std::as_const(order))
    {
        const Tone& t = tones[i];
        qreal base = light ? 0.85 : 0.44;
        if (!t.neutral && t.h >= 60 && t.h <= 120)
            base += light ? 0.04 : 0.07;                       // тёмный жёлтый — это уже оливковый
        if (t.neutral && t.l < 0.35)
            base = light ? 0.85 : 0.60;                        // чёрный значок — на светлом
        if (t.neutral && t.l > 0.85)
            base = light ? 0.67 : 0.40;                        // белый — на тёмном
        const auto apart = [&](qreal step) {
            return std::all_of(done.cbegin(), done.cend(), [&](int j) {
                const bool touch = rects[i].adjusted(-4, -4, 4, 4).intersects(rects[j]);
                const bool alike = t.neutral == tones[j].neutral && (t.neutral || hueGap(t.h, tones[j].h) < 35);
                return !touch || !alike || std::abs(out[j].l - (base + step)) >= 0.06;
            });
        };
        const auto step = std::find_if(steps.cbegin(), steps.cend(), apart);
        out[i].l = base + (step != steps.cend() ? *step : steps[1]);
        out[i].c = t.neutral ? 0 : std::min(t.c, light ? 0.065 : 0.082);
        done << i;
    }
    return out;
}

QRectF visiblePart(const QRectF& r, const QList<QRectF>& over)
{
    QList<QRectF> above;
    QList<qreal> xs{r.left(), r.right()}, ys{r.top(), r.bottom()};
    for (const QRectF& o : over)
        if (o.intersects(r))
        {
            above << o;
            for (const qreal x : {o.left(), o.right()})
                if (x > r.left() && x < r.right())
                    xs << x;
            for (const qreal y : {o.top(), o.bottom()})
                if (y > r.top() && y < r.bottom())
                    ys << y;
        }
    if (above.isEmpty())
        return r;
    std::sort(xs.begin(), xs.end());
    std::sort(ys.begin(), ys.end());
    QRectF best;
    qreal score = 0;
    for (int i = 0; i < xs.size(); ++i)
        for (int j = i + 1; j < xs.size(); ++j)
            for (int k = 0; k < ys.size(); ++k)
                for (int l = k + 1; l < ys.size(); ++l)
                {
                    const QRectF c(QPointF(xs[i], ys[k]), QPointF(xs[j], ys[l]));
                    const qreal s = std::min(c.width(), c.height()) * 100 + c.width() * c.height() / 100;
                    if (s <= score || std::any_of(above.cbegin(), above.cend(), [&c](const QRectF& o) { return o.intersects(c.adjusted(0.1, 0.1, -0.1, -0.1)); }))
                        continue;
                    score = s;
                    best = c;
                }
    return best;
}

bool paint(QPainter& p, const Item& scene, const QRect& r, bool label, qreal dpr, const Icon& icon)
{
    if (r.height() <= Theme::Cell)
        return false;
    const QList<Scenes::Entry> entries = Scenes::fromArgs(scene.args);
    if (std::none_of(entries.cbegin(), entries.cend(), [](const Scenes::Entry& e) { return e.state != Scenes::State::Minimized && !e.work.isEmpty(); }))
        return false; // показывать на схеме нечего
    const bool wide = r.width() > 3 * Theme::Cell, large = r.height() > 3 * Theme::Cell;
    const qreal k = Theme::Cell / 38.0;
    const int pad = std::max(4, qRound(6 * k));
    QRect map = r.adjusted(pad, pad, -pad, -pad);
    const QFont f = Skin::current().font(large ? Skin::Font::TileBig : Skin::Font::Tile);
    QFont small = Skin::current().font(Skin::Font::Tile);
    if (small.pixelSize() > 11)
        small.setPixelSize(small.pixelSize() - 1);
    const QFontMetrics fm(f), sm(small);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QString when = wide ? Scenes::lastRunText(scene) : QString();
    QRect name, time, legend;
    if (label)
    {
        int y = r.bottom() + 1 - pad;
        const int x = r.x() + pad + 2, w = r.width() - 2 * pad - 4;
        if (large && !when.isEmpty())
        {
            y -= sm.height();
            time = QRect(x, y, w, sm.height());
        }
        y -= fm.height();
        name = QRect(x, y, w, fm.height());
        if (large)
        {
            const int rows = entries.size() > 2 ? 2 : 1;
            y -= rows * (sm.height() + 1) + 5;
            legend = QRect(x, y, w, rows * (sm.height() + 1));
        }
        map.setBottom(y - (large ? 6 : 4));
    }
    else
    {
        // Без подписи высоты с запасом: держим пропорции экрана, а не тянем его в квадрат
        QHash<QString, QSize> screens;
        for (const Scenes::Entry& e : entries)
            if (e.state != Scenes::State::Minimized && !e.work.isEmpty())
                screens.insert(e.monitor, e.work);
        qreal across = 0, tall = 0;
        for (const QSize& s : std::as_const(screens))
        {
            across += s.width();
            tall = std::max(tall, qreal(s.height()));
        }
        const int h = std::min(map.height(), qRound(map.width() / std::clamp(across / tall, 1.0, 1.7)));
        map = QRect(map.x(), map.y() + (map.height() - h) / 2, map.width(), h);
    }
    if (map.height() < 12)
        return false;
    const Map& m = mapOf(scene, entries, map.size(), dpr, qRound((large ? 28 : 20) * k), icon);
    p.save();
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p.drawPixmap(map.topLeft(), m.pic);
    if (!label)
    {
        p.restore();
        return true;
    }
    // Программы без повторов: сначала видимые на схеме, потом свёрнутые и закрытые другими — бледно
    QList<std::pair<int, bool>> programs;
    for (const bool pale : {false, true})
        for (int i = 0; i < entries.size(); ++i)
            if (m.hidden.contains(i) == pale
                && std::none_of(programs.cbegin(), programs.cend(), [&](const auto& q) { return Scenes::sameProgram(entries[q.first], entries[i]); }))
                programs.append({i, pale});
    int nameW = name.width();
    if (large)
    {
        const int rowH = sm.height() + 1, colW = (legend.width() - 6) / 2, side = std::min(sm.height() - 2, 14);
        const int room = legend.height() / rowH * 2, shown = programs.size() > room ? room - 1 : int(programs.size());
        p.setFont(small);
        p.setPen(sub);
        for (int i = 0; i < shown; ++i)
        {
            const auto [e, pale] = programs[i];
            const QRect c(legend.x() + (i % 2) * (colW + 6), legend.y() + i / 2 * rowH, colW, rowH);
            p.setOpacity(pale ? 0.55 : 1);
            if (const QPixmap pm = icon(itemOf(entries[e]), side); !pm.isNull())
                p.drawPixmap(QRect(c.x(), c.y() + (rowH - side) / 2, side, side), pm);
            p.drawText(c.adjusted(side + 4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(Scenes::shortTitle(entries[e]), Qt::ElideRight, colW - side - 4));
        }
        p.setOpacity(1);
        if (shown < programs.size())
            p.drawText(QRect(legend.x() + (shown % 2) * (colW + 6), legend.y() + shown / 2 * rowH, colW, rowH), Qt::AlignLeft | Qt::AlignVCenter,
                       TXT("и ещё %1").arg(int(programs.size()) - shown));
        if (!when.isEmpty())
            p.drawText(time, Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(TXT("Запускали: %1").arg(when), Qt::ElideRight, time.width()));
    }
    else if (wide)
    {
        if (const int tw = when.isEmpty() ? 0 : sm.horizontalAdvance(when); tw > 0 && tw < name.width() * 0.6)
        {
            p.setFont(small);
            p.setPen(sub);
            p.drawText(name, Qt::AlignRight | Qt::AlignVCenter, when);
            nameW -= tw + 8;
        }
        const int side = std::min(sm.height() - 2, 14);
        int x = name.x() + fm.horizontalAdvance(scene.name) + 7;
        p.setOpacity(0.55);
        for (const auto& [e, pale] : std::as_const(programs))
            if (pale && x + side <= name.x() + nameW)
            {
                if (const QPixmap pm = icon(itemOf(entries[e]), side); !pm.isNull())
                    p.drawPixmap(QRect(x, name.y() + (name.height() - side) / 2, side, side), pm);
                x += side + 3;
            }
        p.setOpacity(1);
    }
    Skin::drawLabel(p, QRect(name.x(), name.y(), nameW, name.height()), Config::displayName(scene.name), f, text, 1, Qt::AlignLeft | Qt::AlignVCenter);
    p.restore();
    return true;
}
}
