// Виды панели (Settings::taskbarLook): что рисовать под группами, как соседние группы срастаются и как их места
// пересчитываются между «базовой» метрикой (в ней они сохраняются) и просторной метрикой видов 1…4. Без окна и Windows.
#pragma once

#include <QList>
#include <QPainterPath>
#include <QRectF>
#include <climits>

namespace PanelKind
{
    enum Kind { Islands = 0, Solid = 1, SolidSep = 2, Plate = 3, Auto = 4, Count = 5 };
    constexpr int WidePad = 10;      // отступ содержимого от края группы в видах 1…4: между рисунками соседних групп ~48 px
    constexpr int JoinAt = 28;       // соседи ближе стольких px срастаются (черта, общая плашка)…
    constexpr int SplitAt = 52;      // …и расходятся, только когда между ними стало больше: на границе не мигает
    constexpr int LinkMs = 180;      // срастание и отделение
    constexpr int BlendMs = 340;     // переход между видами
    constexpr int ToSolidMs = 120;   // вид 4: окно развернули — ждём столько
    constexpr int ToPlateMs = 320;   // развёрнутых окон не стало — чуть дольше: окна часто меняются одно на другое
    constexpr qreal PlateRadius = 10;
    constexpr qreal HeldRadius = 8;  // группа в руке и временные группы

    // Доля каждой подложки 0…1: свои тела островов, полоса, плашки, черты между группами
    struct Weights
    {
        qreal isl = 1, solid = 0, plate = 0, sep = 0;
        bool operator==(const Weights&) const = default;
    };
    Weights weightsOf(int kind, bool maximized);
    // Шаг к цели; true — ещё не дошли
    bool approach(Weights& w, const Weights& to, qreal dtMs);

    inline bool linked(bool was, qreal gap) { return gap <= (was ? SplitAt : JoinAt); }

    // Плашка: r — где рисовать, l и rgt — насколько она срослась с соседом слева и справа (0…1: угол и рамка с этой стороны исчезают)
    struct Slab
    {
        QRectF r;
        qreal l = 0, rgt = 0;
        int first = 0, last = 0;     // какие группы на ней (по порядку)
    };
    // groups — группы слева направо, k[i] — связь i-й со следующей. Полностью сросшиеся лежат на одной плашке без шва
    QList<Slab> slabs(const QList<QRectF>& groups, const QList<qreal>& k);
    // Вид 4, t = 0…1: плашки растут до краёв полосы bar и смыкаются. При 1 вместе закрывают её всю, углы прямые
    QList<Slab> grown(const QList<Slab>& s, const QRectF& bar, qreal t);
    QPainterPath slabPath(const Slab& s, qreal radius);

    // Обратный пересчёт мест: группы стоят в просторной метрике (l, w), нужны левые края в базовой, где каждая уже на shrink.
    // Стоявшие вплотную остаются вплотную, прижатые к краю экрана — прижатыми, у остальных на месте край, ближний к доку, —
    // тогда TaskbarFree::expand ставит их ровно туда, где человек их видел. keep — прежнее базовое место (INT_MIN — нет)
    struct Spot
    {
        int l = 0, w = 0;
        bool dock = false;
        int keep = INT_MIN;
    };
    QList<int> toBase(const QList<Spot>& in, int shrink, int lo, int hi, int gap);
}
