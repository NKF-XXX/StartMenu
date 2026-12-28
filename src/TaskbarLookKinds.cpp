#include "TaskbarLookKinds.h"

#include "TaskbarWindow.h"

#include <algorithm>

namespace PanelKind
{
    Weights weightsOf(int kind, bool maximized)
    {
        switch (kind)
        {
        case Solid: return {0, 1, 0, 0};
        case SolidSep: return {0, 1, 0, 1};
        case Plate: return {0, 0, 1, 1};
        case Auto: return maximized ? Weights{0, 1, 0, 0} : Weights{0, 0, 1, 1};
        default: return {};
        }
    }

    bool approach(Weights& w, const Weights& to, qreal dtMs)
    {
        for (qreal Weights::* f : {&Weights::isl, &Weights::solid, &Weights::plate, &Weights::sep})
            w.*f = TaskbarAnim::approach(w.*f, to.*f, dtMs, BlendMs, BlendMs);
        return !(w == to);
    }

    QList<Slab> slabs(const QList<QRectF>& groups, const QList<qreal>& k)
    {
        QList<Slab> out;
        for (int i = 0; i < groups.size(); ++i)
        {
            const qreal kl = i > 0 ? qBound(0.0, k.value(i - 1), 1.0) : 0;
            const qreal kr = i + 1 < groups.size() ? qBound(0.0, k.value(i), 1.0) : 0;
            QRectF r = groups[i];
            // Грани тянутся к середине зазора и встречаются, только когда связь полная
            if (kr > 0)
                r.setRight(r.right() + qMax(0.0, groups[i + 1].left() - groups[i].right()) / 2 * kr);
            if (kl > 0)
                r.setLeft(r.left() - qMax(0.0, groups[i].left() - groups[i - 1].right()) / 2 * kl);
            if (kl >= 0.999 && !out.isEmpty())
            {
                Slab& p = out.last();
                p.r = p.r.united(r);
                p.rgt = kr;
                p.last = i;
            }
            else
                out.append({r, kl, kr, i, i});
        }
        return out;
    }

    QList<Slab> grown(const QList<Slab>& s, const QRectF& bar, qreal t)
    {
        const auto mix = [t](qreal a, qreal b) { return a + (b - a) * t; };
        QList<Slab> out = s;
        for (int i = 0; i < out.size(); ++i)
        {
            const QRectF& r = s[i].r;
            const qreal l = i > 0 ? (s[i - 1].r.right() + r.left()) / 2 : bar.left();
            const qreal rt = i + 1 < s.size() ? (r.right() + s[i + 1].r.left()) / 2 : bar.right();
            out[i].r = QRectF(QPointF(mix(r.left(), l), mix(r.top(), bar.top())), QPointF(mix(r.right(), rt), mix(r.bottom(), bar.bottom())));
            out[i].l = mix(s[i].l, 1);
            out[i].rgt = mix(s[i].rgt, 1);
        }
        return out;
    }

    QPainterPath slabPath(const Slab& s, qreal radius)
    {
        const QRectF& r = s.r;
        const qreal m = qMin(radius, qMin(r.width(), r.height()) / 2);
        const qreal a = m * (1 - s.l), b = m * (1 - s.rgt);
        QPainterPath p;
        p.moveTo(r.left() + a, r.top());
        p.lineTo(r.right() - b, r.top());
        if (b > 0.01)
            p.arcTo(QRectF(r.right() - 2 * b, r.top(), 2 * b, 2 * b), 90, -90);
        p.lineTo(r.right(), r.bottom() - b);
        if (b > 0.01)
            p.arcTo(QRectF(r.right() - 2 * b, r.bottom() - 2 * b, 2 * b, 2 * b), 0, -90);
        p.lineTo(r.left() + a, r.bottom());
        if (a > 0.01)
            p.arcTo(QRectF(r.left(), r.bottom() - 2 * a, 2 * a, 2 * a), 270, -90);
        p.lineTo(r.left(), r.top() + a);
        if (a > 0.01)
            p.arcTo(QRectF(r.left(), r.top(), 2 * a, 2 * a), 180, -90);
        p.closeSubpath();
        return p;
    }

    QList<int> toBase(const QList<Spot>& in, int shrink, int lo, int hi, int gap)
    {
        const int n = static_cast<int>(in.size());
        QList<int> out(n, 0), side[2]; // 0 — левее дока, 1 — правее (без дока — все)
        int f = -1;
        for (int k = 0; k < n; ++k)
            if (in[k].dock)
                f = k;
        for (int k = 0; k < n; ++k)
            if (k != f)
                side[f < 0 || in[k].l > in[f].l].append(k);
        if (f >= 0)
            out[f] = in[f].l + shrink / 2;
        // Левая сторона — та же задача в зеркале: x → -x
        for (const int s : {1, 0})
        {
            QList<int>& ord = side[s];
            const auto L = [&](int k) { return s ? in[k].l : -(in[k].l + in[k].w); };
            std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return L(a) < L(b); });
            const int edge = s ? hi : -lo;
            int wide = f < 0 ? lo - gap : (s ? in[f].l + in[f].w : -in[f].l); // край предыдущей группы в просторной метрике…
            int base = f < 0 ? lo - gap : wide - shrink / 2;                  // …и в базовой
            QList<int> x;
            int packed = 0; // сколько групп подряд от дока стоит вплотную
            for (int j = 0; j < ord.size(); ++j)
            {
                const int k = ord[j], l = L(k);
                const bool touch = l - wide <= gap;
                x.append(touch ? base + gap : qMax(l, base + gap));
                if (touch && packed == j)
                    ++packed;
                wide = l + in[k].w;
                base = x.last() + in[k].w - shrink;
            }
            // Крайняя прижата к краю экрана — и в базе прижата, а за ней и стоящие вплотную (но не те, что вплотную от самого дока)
            if (!ord.isEmpty() && L(ord.last()) + in[ord.last()].w >= edge)
                for (int j = static_cast<int>(ord.size()) - 1, at = edge; j >= packed; --j)
                {
                    const int k = ord[j];
                    x[j] = at - (in[k].w - shrink);
                    if (j == 0 || L(k) - (L(ord[j - 1]) + in[ord[j - 1]].w) > gap)
                        break;
                    at = x[j] - gap;
                }
            for (int j = 0; j < ord.size(); ++j)
                out[ord[j]] = s ? x[j] : -(x[j] + in[ord[j]].w - shrink);
        }
        // Кого не трогали, тот остаётся на прежнем базовом месте — если при этом все группы встают туда же, где их видно
        QList<int> kept = out;
        bool any = false;
        for (int k = 0; k < n; ++k)
            if (k != f && in[k].keep != INT_MIN && in[k].keep != out[k])
            {
                kept[k] = in[k].keep;
                any = true;
            }
        if (any)
        {
            QList<TaskbarFree::Grow> g;
            for (int k = 0; k < n; ++k)
                g.append(k == f ? TaskbarFree::Grow{in[k].l, in[k].l + in[k].w, in[k].w, true}
                                : TaskbarFree::Grow{kept[k], kept[k] + in[k].w - shrink, in[k].w, false});
            const QList<int> back = TaskbarFree::expand(g, lo, hi, gap);
            bool ok = true;
            for (int k = 0; k < n && ok; ++k)
            {
                ok = back[k] == in[k].l;
                for (int j = 0; j < n && ok; ++j) // и в базе группы не наезжают друг на друга
                    if (j != k && kept[j] >= kept[k])
                        ok = kept[j] - (kept[k] + in[k].w - shrink) >= gap;
            }
            if (ok)
                return kept;
        }
        return out;
    }
}
