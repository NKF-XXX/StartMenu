#include "WidgetSnap.h"
#include "Theme.h"

#include <QGuiApplication>
#include <QScreen>
#include <QPainter>
#include <QPen>
#include <algorithm>
#include <cstdlib>

namespace WidgetSnap
{
namespace
{
// Прямоугольник на одной оси привязки: a — вдоль оси, c — поперёк неё
struct Iv
{
    int a0, a1, c0, c1;
};

Iv toIv(const QRect& r, bool x)
{
    return x ? Iv{r.x(), r.x() + r.width(), r.y(), r.y() + r.height()}
             : Iv{r.y(), r.y() + r.height(), r.x(), r.x() + r.width()};
}

int mid(int a, int b) { return a + (b - a) / 2; }
bool crossOverlap(const Iv& a, const Iv& b) { return std::min(a.c1, b.c1) > std::max(a.c0, b.c0); }

// Порядок = приоритет при равном расстоянии
enum class Kind { Equal, Gap, Size, Edge, Touch };

struct Cand
{
    int delta = 0;
    Kind kind = Kind::Edge;
    int ref = -1, ref2 = -1;
    int pos = 0;          // Edge: где проходит линия
    bool after = false;   // Gap/Touch: рамка стоит после соседа (его правый/нижний край → наш левый/верхний)
};

bool better(const Cand& c, const Cand& best)
{
    const int a = std::abs(c.delta), b = std::abs(best.delta);
    return a < b || (a == b && c.kind < best.kind);
}

struct Picker
{
    int th;
    Cand best;
    bool have = false;
    void add(const Cand& c)
    {
        if (std::abs(c.delta) > th || (have && !better(c, best)))
            return;
        best = c;
        have = true;
    }
};

// Сдвиг целиком по одной оси
bool moveAxis(const Iv& b, const QList<Iv>& refs, int th, int gap, Cand& out)
{
    Picker pk{th};
    const int bc = mid(b.a0, b.a1);

    // Равные отступы: ближайший сосед до и ближайший после (оба пересекаются с нами поперёк)
    int li = -1, ri = -1;
    for (int i = 0; i < refs.size(); ++i)
    {
        const Iv& r = refs[i];
        if (!crossOverlap(b, r))
            continue;
        if (r.a1 <= b.a0)
        {
            if (li < 0 || r.a1 > refs[li].a1)
                li = i;
        }
        else if (r.a0 >= b.a1)
        {
            if (ri < 0 || r.a0 < refs[ri].a0)
                ri = i;
        }
    }
    if (li >= 0 && ri >= 0)
    {
        const int diff = (refs[ri].a0 - b.a1) - (b.a0 - refs[li].a1);   // правый зазор минус левый
        pk.add({diff / 2, Kind::Equal, li, ri});
    }

    for (int i = 0; i < refs.size(); ++i)
    {
        const Iv& r = refs[i];
        const int rc = mid(r.a0, r.a1);
        pk.add({r.a0 - b.a0, Kind::Edge, i, -1, r.a0});
        pk.add({r.a1 - b.a1, Kind::Edge, i, -1, r.a1});
        pk.add({rc - bc, Kind::Edge, i, -1, rc});
        if (!crossOverlap(b, r))
            continue;
        pk.add({r.a1 + gap - b.a0, Kind::Gap, i, -1, 0, true});
        pk.add({r.a0 - gap - b.a1, Kind::Gap, i, -1, 0, false});
        pk.add({r.a1 - b.a0, Kind::Touch, i, -1, 0, true});
        pk.add({r.a0 - b.a1, Kind::Touch, i, -1, 0, false});
    }
    out = pk.best;
    return pk.have;
}

// Тянут дальний край (a1), ближний (a0) стоит
bool resizeAxis(const Iv& b, const QList<Iv>& refs, int th, int gap, Cand& out)
{
    Picker pk{th};
    const int size = b.a1 - b.a0;
    for (int i = 0; i < refs.size(); ++i)
    {
        const Iv& r = refs[i];
        pk.add({r.a0 - b.a1, Kind::Edge, i, -1, r.a0});
        pk.add({r.a1 - b.a1, Kind::Edge, i, -1, r.a1});
        const int rc = mid(r.a0, r.a1);
        pk.add({rc - b.a1, Kind::Edge, i, -1, rc});
        pk.add({(r.a1 - r.a0) - size, Kind::Size, i});
        if (crossOverlap(b, r) && r.a0 - gap > b.a0)
            pk.add({r.a0 - gap - b.a1, Kind::Gap, i, -1, 0, false});
    }
    out = pk.best;
    return pk.have;
}

void addLine(QList<Guide>& out, bool x, int pos, int from, int to)
{
    out.append({Guide::Line, x, pos, from, to});
}

void addSpan(QList<Guide>& out, bool x, int cross, int a0, int a1)
{
    if (a1 - a0 >= 2)
        out.append({Guide::Span, !x, cross, a0, a1});   // привязка по X — отрезок горизонтальный
}

int crossMid(const Iv& a, const Iv& b)
{
    const int lo = std::max(a.c0, b.c0), hi = std::min(a.c1, b.c1);
    return hi > lo ? mid(lo, hi) : mid(a.c0, a.c1);
}

// Линии строим по итоговому положению рамки — тогда они лежат точно по краям
void buildGuides(const Cand& c, bool x, const Iv& fb, const QList<Iv>& refs, QList<Guide>& out)
{
    auto line = [&](int pos, const Iv& r) { addLine(out, x, pos, std::min(fb.c0, r.c0), std::max(fb.c1, r.c1)); };
    const Iv& r = refs[c.ref];
    switch (c.kind)
    {
    case Kind::Edge:
        line(c.pos, r);
        break;
    case Kind::Gap:
    case Kind::Touch:
    {
        const int refEdge = c.after ? r.a1 : r.a0;
        const int boxEdge = c.after ? fb.a0 : fb.a1;
        line(refEdge, r);
        if (boxEdge != refEdge)
        {
            line(boxEdge, r);
            addSpan(out, x, crossMid(fb, r), std::min(refEdge, boxEdge), std::max(refEdge, boxEdge));
        }
        break;
    }
    case Kind::Equal:
    {
        const Iv& r2 = refs[c.ref2];
        line(r.a1, r);
        line(fb.a0, r);
        line(fb.a1, r2);
        line(r2.a0, r2);
        addSpan(out, x, crossMid(fb, r), r.a1, fb.a0);
        addSpan(out, x, crossMid(fb, r2), fb.a1, r2.a0);
        break;
    }
    case Kind::Size:
        // Две одинаковые по длине отметки: у рамки и у образца
        addSpan(out, x, fb.c1, fb.a0, fb.a1);
        addSpan(out, x, r.c1, r.a0, r.a1);
        break;
    }
}

QList<QRect> collect(const QRect& menu, const QList<QRect>& others)
{
    QList<QRect> all{menu};
    for (const QRect& r : others)
        if (r.width() > 0 && r.height() > 0)
            all.append(r);
    return all;
}

Result run(const QRect& box, const QRect& menu, const QList<QRect>& others, int th, int gap, bool resize)
{
    const QList<QRect> rects = collect(menu, others);
    Result res{box, {}};
    Cand found[2];
    bool have[2] = {false, false};
    QList<Iv> refs[2];
    for (int k = 0; k < 2; ++k)
    {
        const bool x = k == 0;
        for (const QRect& r : rects)
            refs[k].append(toIv(r, x));
        const Iv b = toIv(res.box, x);
        have[k] = resize ? resizeAxis(b, refs[k], th, gap, found[k]) : moveAxis(b, refs[k], th, gap, found[k]);
        if (!have[k])
            continue;
        const int d = found[k].delta;
        if (resize)
            res.box.setSize(QSize(res.box.width() + (x ? d : 0), res.box.height() + (x ? 0 : d)));
        else
            res.box.translate(x ? d : 0, x ? 0 : d);
    }
    for (int k = 0; k < 2; ++k)
        if (have[k])
            buildGuides(found[k], k == 0, toIv(res.box, k == 0), refs[k], res.guides);
    return res;
}
}   // namespace

Result snapMove(const QRect& box, const QRect& menu, const QList<QRect>& others, int threshold, int gap)
{
    return run(box, menu, others, threshold, gap, false);
}

Result snapResize(const QRect& box, const QRect& menu, const QList<QRect>& others, int threshold, int gap)
{
    return run(box, menu, others, threshold, gap, true);
}
}   // namespace WidgetSnap

SnapOverlay* SnapOverlay::of(QWidget* owner)
{
    if (auto* o = owner->findChild<SnapOverlay*>(QString(), Qt::FindDirectChildrenOnly))
        return o;
    return new SnapOverlay(owner);
}

int WidgetSnap::edgeSide(const QRect& box, const QPoint& cursor, const QRect& menu, const QRect& left, const QRect& right)
{
    if (menu.contains(cursor))
        return 0;
    const QRect places[2] = {left, right};
    for (int i = 0; i < 2; ++i)
        if (!places[i].isEmpty() && std::abs(box.x() - places[i].x()) <= SlotX && std::abs(box.y() - places[i].y()) <= SlotY)
            return i + 1;
    return 0;
}

SlotHint::SlotHint(QWidget* owner)
    : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus
                         | Qt::NoDropShadowWindowHint)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    if (owner && owner->testAttribute(Qt::WA_DontShowOnScreen))
        setAttribute(Qt::WA_DontShowOnScreen);
    hide();
}

void SlotHint::showAt(const QRect& global, const QString& label)
{
    m_label = label;
    m_box = m_pill = {};
    if (geometry() != global)
        setGeometry(global);
    if (!isVisible())
        show();
    update();
}

QFont SlotHint::labelFont() const
{
    QFont f = font();
    f.setPixelSize(13);
    f.setWeight(QFont::DemiBold);
    return f;
}

void SlotHint::showPicture(const QPixmap& pm, const QRect& box, const QString& label)
{
    m_pic = pm;
    showAround(box, label);
}

void SlotHint::showAround(const QRect& box, const QString& label)
{
    constexpr int Out = 3, PillH = 28, PillGap = 8;
    const bool fresh = !isVisible() || m_box.isEmpty();
    const QScreen* screen = QGuiApplication::screenAt(box.center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect frame = box.adjusted(-Out, -Out, Out, Out);
    const QSize pill(QFontMetrics(labelFont()).horizontalAdvance(label) + 24, PillH);
    QRect tag(QPoint(frame.left(), frame.bottom() + 1 + PillGap), pill);
    if (tag.bottom() > screen->availableGeometry().bottom())
        tag.moveBottom(frame.top() - 1 - PillGap);
    const QRect all = frame | tag;
    m_label = label;
    m_box = frame.translated(-all.topLeft());
    m_pill = tag.translated(-all.topLeft());
    if (geometry() != all)
        setGeometry(all);
    if (!isVisible())
        show();
    if (fresh)
        raise();   // рамка — над виджетом, который несут
    update();
}

void SlotHint::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = Theme::TextColor.color();
    if (!m_box.isEmpty())
    {
        if (!m_pic.isNull())
        {
            QColor bg = Theme::PanelBg.color();
            bg.setAlpha(225);
            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            p.drawRoundedRect(QRectF(m_box).adjusted(1, 1, -1, -1), Theme::Radius + 2, Theme::Radius + 2);
            const QSizeF s = m_pic.deviceIndependentSize();
            p.drawPixmap(QPointF(m_box.center()) + QPointF(0.5 - s.width() / 2, 0.5 - s.height() / 2), m_pic);
        }
        p.setPen(QPen(text, 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(m_box).adjusted(1, 1, -1, -1), Theme::Radius + 2, Theme::Radius + 2);
        QColor pill = Theme::PanelBg.color();
        pill.setAlpha(240);
        p.setPen(Qt::NoPen);
        p.setBrush(pill);
        p.drawRoundedRect(QRectF(m_pill), 8, 8);
        p.setPen(text);
        p.setFont(labelFont());
        p.drawText(m_pill, Qt::AlignCenter, m_label);
        return;
    }
    const QRectF box = QRectF(rect()).adjusted(1, 1, -1, -1);
    // Плотная подложка цветом фона — отметку видно и на светлых, и на тёмных обоях
    QColor bg = Theme::PanelBg.color();
    bg.setAlpha(150);
    p.setPen(QPen(text, 1.5, Qt::DashLine));
    p.setBrush(bg);
    p.drawRoundedRect(box, Theme::Radius, Theme::Radius);
    p.setPen(text);
    p.setFont(labelFont());
    p.drawText(rect().adjusted(8, 4, -8, -4), Qt::AlignCenter | Qt::TextWordWrap, m_label);
}

SnapOverlay::SnapOverlay(QWidget* owner)
    : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus
                         | Qt::NoDropShadowWindowHint)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void SnapOverlay::setGuides(const QList<WidgetSnap::Guide>& guides, const QRect& screenGeometry)
{
    m_guides = guides;
    if (guides.isEmpty())
    {
        if (isVisible())
            hide();
        return;
    }
    if (geometry() != screenGeometry)
        setGeometry(screenGeometry);
    if (!isVisible())
    {
        show();
        raise();
    }
    update();
}

void SnapOverlay::clear()
{
    m_guides.clear();
    if (isVisible())
        hide();
}

void SnapOverlay::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.translate(-geometry().topLeft());
    QColor line = Theme::Accent.color();
    line.setAlpha(190);
    QColor span = line;
    span.setAlpha(150);
    QPen linePen(line, 1);
    linePen.setCosmetic(true);
    QPen spanPen(span, 1);
    spanPen.setCosmetic(true);
    constexpr int Over = 6;   // линия чуть выходит за края, чтобы было видно
    constexpr int Tick = 3;   // засечки на концах размерной отметки
    for (const WidgetSnap::Guide& g : std::as_const(m_guides))
    {
        if (g.kind == WidgetSnap::Guide::Line)
        {
            p.setPen(linePen);
            if (g.vertical)
                p.drawLine(g.pos, g.from - Over, g.pos, g.to + Over);
            else
                p.drawLine(g.from - Over, g.pos, g.to + Over, g.pos);
        }
        else
        {
            p.setPen(spanPen);
            if (g.vertical)
            {
                p.drawLine(g.pos, g.from, g.pos, g.to);
                p.drawLine(g.pos - Tick, g.from, g.pos + Tick, g.from);
                p.drawLine(g.pos - Tick, g.to, g.pos + Tick, g.to);
            }
            else
            {
                p.drawLine(g.from, g.pos, g.to, g.pos);
                p.drawLine(g.from, g.pos - Tick, g.from, g.pos + Tick);
                p.drawLine(g.to, g.pos - Tick, g.to, g.pos + Tick);
            }
        }
    }
}
