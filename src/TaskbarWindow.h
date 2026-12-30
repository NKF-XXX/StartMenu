#pragma once
#include "PanelHide.h"
#include "IconFilm.h"
#include "PanelShelf.h"
#include "TaskbarOrder.h"
#include "WorkLogic.h"
#include <QColor>
#include <QDialog>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QRect>
#include <QRectF>
#include <QRegion>
#include <QScopeGuard>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>
#include <memory>
#include <numeric>

#include "AppAudio.h"
#include "AudioControl.h"
#include "ClaudeHooks.h"
#include "GroupStack.h"
#include "TaskList.h"
#include "MediaSession.h"
#include "NotesStore.h"
#include "EnergyUse.h"
#include "PanelEvents.h"
#include "PanelKeys.h"
#include "PanelRoll.h"
#include "PanelSources.h"
#include "RenderWatch.h"
#include "WaitLogic.h"
#include "Settings.h"
#include "SysControl.h"
#include "SystemStats.h"
#include "widgets/SystemMonitorWidget.h"
#include "CalendarFeed.h"
#include "PlanOpen.h"
#include "PlanPlate.h"
#include "PlanStore.h"
#include "TaskbarGlass.h"
#include "TaskbarLookKinds.h"
#include "TaskbarSide.h"
#include "TrayIcons.h"
#include "Theme.h"

namespace Lyrics { class Loader; }
class PanelMenu;
class SlotHint;
class Flyout;
class QTimer;
class QVariantAnimation;
class TaskbarPreview;
class ClaudeLimitsWidget;

// Чистые функции анимаций панели: вынесены, чтобы проверять их в --selftest-taskbar
namespace TaskbarAnim
{
    inline qreal clamp01(qreal v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
    inline qreal lerp(qreal a, qreal b, qreal t) { return a + (b - a) * t; }
    inline qreal easeOutCubic(qreal t) { const qreal u = 1 - clamp01(t); return 1 - u * u * u; }
    // Выход с небольшим «перелётом» (пружинка Bento): на концах 0 и 1, посередине ненадолго выше 1
    inline qreal easeOutBack(qreal t, qreal c1 = 1.3)
    {
        const qreal u = clamp01(t) - 1;
        return 1 + (c1 + 1) * u * u * u + c1 * u * u;
    }
    // Кривая сдвигов по виду панели: 0 — OutCubic, 1 — OutBack, 2 — линейная
    inline qreal ease(int kind, qreal t) { return kind == 1 ? easeOutBack(t) : (kind == 2 ? clamp01(t) : easeOutCubic(t)); }
    inline qreal easeInOutCubic(qreal t)
    {
        t = clamp01(t);
        return t < 0.5 ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3) / 2;
    }
    inline qreal easeOutSine(qreal t) { return std::sin(clamp01(t) * 1.57079632679489661923); }
    inline qreal smoothStep(qreal t) { t = clamp01(t); return t * t * (3 - 2 * t); }
    // Появление и уход острова (плеер, трей): без перелёта в любом виде панели; появление — мягкий ease-out, уход — ease-in-out.
    // Крутизна не выше ~1,6 длины за длительность: на кадре 16 мс остров меняется не больше чем на ~12 %, на кадре 33 мс — на ~25 %
    inline qreal easeIsland(bool out, qreal t) { return out ? smoothStep(t) : easeOutSine(t); }
    // Длительность появления и ухода острова: из вида панели, но в пределах 200…260 мс
    inline int islandMs(int lookMs) { return lookMs < 200 ? 200 : (lookMs > 260 ? 260 : lookMs); }
    // Плеера нет непрерывно столько — остров начинает сворачиваться. Смена трека даёт пустую сессию на 100…600 мс; до этого срока
    // остров выглядит как раньше (без «паузы» и смены значка), а после — сразу плавный уход
    constexpr int PlayerAbsentMs = 400;
    // Продолжение прерванного движения (второй пересчёт раскладки посреди ухода): хвост той же кривой, скорость не рвётся.
    // c0 — доля пройденного по времени (0…1), e — кривая на всём отрезке, t — прогресс нового отрезка
    template <class F>
    inline qreal tailEase(F e, qreal c0, qreal t)
    {
        c0 = clamp01(c0);
        const qreal e0 = e(c0);
        return c0 >= 1 || e0 >= 1 ? 1 : clamp01((e(c0 + clamp01(t) * (1 - c0)) - e0) / (1 - e0));
    }
    inline QColor lerpColor(const QColor& a, const QColor& b, qreal t)
    {
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
        return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t), static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                                static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t), static_cast<float>(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
    }
    // Дребезг «есть плеер / нет плеера»: появление — сразу, уход — только если плеера нет непрерывно delayMs
    struct PresenceGate
    {
        bool shown = false;
        qint64 absentSince = -1;
        bool update(bool present, qint64 nowMs, int delayMs)  // true — показ изменился
        {
            if (present)
            {
                absentSince = -1;
                if (shown)
                    return false;
                shown = true;
                return true;
            }
            if (!shown)
                return false;
            if (absentSince < 0)
                absentSince = nowMs;
            if (nowMs - absentSince < delayMs)
                return false;
            shown = false;
            absentSince = -1;
            return true;
        }
        qint64 remainingMs(qint64 nowMs, int delayMs) const { return absentSince < 0 ? delayMs : qMax<qint64>(0, delayMs - (nowMs - absentSince)); }
    };
    // Позиция трека для показа: известное на момент опроса + прошедшее время (пока играет) + затухающая поправка корректировки опроса
    inline qint64 shownPos(qint64 posMs, qint64 durMs, bool playing, qint64 sinceMs, qreal corrMs)
    {
        qreal p = static_cast<qreal>(posMs);
        if (playing)
        {
            const qreal since = sinceMs < 0 ? 0 : static_cast<qreal>(sinceMs);
            p += since + corrMs * std::exp(-since / 350.0);
        }
        if (p < 0)
            p = 0;
        if (durMs > 0 && p > static_cast<qreal>(durMs))
            p = static_cast<qreal>(durMs);
        return static_cast<qint64>(p);
    }
    // Новый опрос позиции: то, что показывали, минус то, что сообщили. Небольшое расхождение гасим плавно, перемотку принимаем сразу
    inline qreal posCorrection(qreal shownMs, qreal reportedMs)
    {
        const qreal d = shownMs - reportedMs;
        return (d < 2500 && d > -2500) ? d : 0;
    }
    inline qreal progress(qint64 elapsedMs, int durMs) { return durMs <= 0 ? 1 : clamp01(static_cast<qreal>(elapsedMs) / durMs); }
    inline QRectF lerpRect(const QRectF& a, const QRectF& b, qreal t)
    {
        return QRectF(lerp(a.x(), b.x(), t), lerp(a.y(), b.y(), t), lerp(a.width(), b.width(), t), lerp(a.height(), b.height(), t));
    }
    // Прозрачность на прогрессе e: гаснущее исчезает быстрее, чтобы не наезжать на соседей
    inline qreal fade(qreal a0, qreal a1, qreal e) { return lerp(a0, a1, a1 < a0 ? clamp01(e * 1.6) : clamp01(e)); }
    // «Колокол» дока: 1 под курсором, 0 на расстоянии reach и дальше, между ними — косинус
    inline qreal bell(qreal dist, qreal reach)
    {
        if (reach <= 0 || dist >= reach)
            return 0;
        return 0.5 * (1 + std::cos(3.14159265358979323846 * (dist < 0 ? -dist : dist) / reach));
    }
    // Шаг прогресса подсветки: к 1 за upMs, к 0 за downMs
    inline qreal approach(qreal cur, qreal target, qreal dtMs, qreal upMs, qreal downMs)
    {
        const qreal step = dtMs / (target > cur ? upMs : downMs);
        return target > cur ? (cur + step > target ? target : cur + step) : (cur - step < target ? target : cur - step);
    }
    // Масштаб при нажатии: pressScale вида (общий 0.94, у Fluent 0.92) на прогрессе нажатия d = 0…1
    inline qreal pressK(qreal pressScale, qreal d) { return 1 + (pressScale - 1) * clamp01(d); }
    // «Вспышка» после клика: подложка ярче на FlashAlpha и спадает за FlashMs. f = 1 в момент клика
    constexpr qreal FlashMs = 180, FlashAlpha = 0.08;
    inline qreal flashStep(qreal f, qreal dtMs) { f -= dtMs / FlashMs; return f < 0 ? 0 : f; }
    // Цвет подложки c с наложенным цветом over (прозрачность FlashAlpha·f); прозрачная подложка станет прозрачным over
    inline QColor flashOver(const QColor& c, const QColor& over, qreal f)
    {
        const qreal ao = FlashAlpha * clamp01(f);
        if (ao <= 0)
            return c;
        const qreal ac = c.alphaF(), a = ao + ac * (1 - ao);
        if (a <= 0)
            return c;
        const auto mix = [&](qreal oc, qreal cc) { return (oc * ao + cc * ac * (1 - ao)) / a; };
        return QColor::fromRgbF(static_cast<float>(mix(over.redF(), c.redF())), static_cast<float>(mix(over.greenF(), c.greenF())),
                                static_cast<float>(mix(over.blueF(), c.blueF())), static_cast<float>(a));
    }
    // Остров в руке: «приподнят» (масштаб +2,5 % за 120 мс), при отпускании садится за 160 мс
    constexpr qreal LiftScale = 0.025, LiftUpMs = 120, LiftDownMs = 160;
    inline qreal liftScale(qreal k) { return 1 + LiftScale * clamp01(k); }
    // Индикатор запущенной программы: длина от короткой (run) к длинной (act) на прогрессе k = 0…1
    inline qreal indicatorLen(qreal run, qreal act, qreal k) { return lerp(run, act, clamp01(k)); }
    // Число окон отрезками под значком: 1, 2, 3 и больше. Первый — окно, которое было впереди последним: у активной программы
    // он длиннее (k — доля перехода). Одно окно — прежний индикатор; всё вместе не шире maxW
    constexpr int MarkMax = 3;
    constexpr qreal MarkGap = 3, MarkRun = 6, MarkRun3 = 4, MarkAct = 12; // при трёх отрезки короче: длинному нужно место
    inline QList<QRectF> windowMarks(int windows, qreal cx, qreal y, qreal h, qreal run, qreal act, qreal k, qreal maxW, bool snap)
    {
        QList<QRectF> out;
        const int n = windows < 0 ? 0 : (windows > MarkMax ? MarkMax : windows);
        if (n == 0)
            return out;
        const qreal seg = n == 1 ? run : qMin(run, n == 2 ? MarkRun : MarkRun3), rest = (n - 1) * (seg + MarkGap);
        const qreal first = indicatorLen(seg, n == 1 ? act : qMax(seg, qMin(qMin(act, MarkAct), maxW - rest)), k);
        qreal x = cx - (first + rest) / 2;
        if (snap || n > 1)
            x = std::round(x);
        for (int i = 0; i < n; ++i)
        {
            const qreal w = i == 0 ? first : seg;
            out.append(QRectF(x, y, w, h));
            x += w + MarkGap;
        }
        return out;
    }
    // Раскрытие трея: значок с номером j из n проявляется со сдвигом 15 мс (доля 0.075 от 200 мс), но не растягивая всё дольше 60 % хода.
    // open — прогресс раскрытия острова 0…1; результат 0…1 (ease-out)
    constexpr qreal TrayStepFrac = 0.075;
    inline qreal trayReveal(qreal open, int j, int n)
    {
        if (n <= 1)
            return easeOutCubic(open);
        const qreal step = TrayStepFrac < 0.6 / (n - 1) ? TrayStepFrac : 0.6 / (n - 1);
        const qreal span = 1 - step * (n - 1);
        return easeOutCubic((clamp01(open) - j * step) / span);
    }
    constexpr int TrayShiftPx = 5;       // значок трея выезжает снизу на столько px
    // Превью окон: проявление со сдвигом вверх на 6 px за 150 мс, закрытие — 80 мс и сдвиг на 3 px
    // Превью — те же время и сдвиг, что у флайаутов и меню (Theme::Scale)
    constexpr int PreviewInMs = Theme::Scale::PopInMs, PreviewOutMs = Theme::Scale::PopOutMs;
    constexpr int PreviewShiftPx = Theme::Scale::PopInShift, PreviewOutShiftPx = Theme::Scale::PopOutShift;
    inline qreal previewShift(bool in, qreal t) { return (in ? PreviewShiftPx : PreviewOutShiftPx) * (1 - easeOutCubic(t)); }
    // Пружина: x тянется к target, v — скорость; dt в секундах
    inline void spring(qreal& x, qreal& v, qreal target, qreal dt)
    {
        constexpr qreal k = 480, c = 27;
        v += ((target - x) * k - c * v) * dt;
        x += v * dt;
    }
    // Прыжок за t = 0…1: большая дуга и маленькая отдача; результат — подъём в px
    inline qreal jumpLift(qreal t, qreal height)
    {
        constexpr qreal Pi = 3.14159265358979323846;
        if (t <= 0 || t >= 1)
            return 0;
        if (t < 0.58)
            return height * std::sin(Pi * t / 0.58);
        return height * 0.33 * std::sin(Pi * (t - 0.58) / 0.42);
    }

    // «Дыхание» полосы от плеера: мягкий градиент в цветах обложки по обе стороны острова плеера (Settings::taskbarAmbient)
    constexpr qreal AmbPeriodMs = 5000;  // период дыхания
    constexpr qreal AmbFadeMs = 600;     // проявление при старте и угасание на паузе
    constexpr qreal AmbLevelMs = 450;    // сглаживание уровня звука (постоянная времени)
    constexpr qreal AmbColorMs = 170;    // смена цветов при смене трека: ~3 постоянных = ~500 мс
    constexpr qreal AmbReach = 1.0;      // градиент сходит на нет на столько ширин острова в каждую сторону (плотнее у острова)
    constexpr int AmbFrameMs = 50;       // не чаще 20 кадров в секунду (дыхание с периодом 5 с этого не замечает)
    // Дыхание 0…1: плавный косинус, без рывка на стыке периодов
    inline qreal ambBreath(qreal tMs)
    {
        constexpr qreal Pi = 3.14159265358979323846;
        return 0.5 - 0.5 * std::cos(2 * Pi * std::fmod(tMs < 0 ? 0 : tMs, AmbPeriodMs) / AmbPeriodMs);
    }
    // Сглаженный уровень звука: экспонента, шаг не зависит от частоты кадров
    inline qreal ambLevel(qreal cur, qreal raw, qreal dtMs)
    {
        const qreal k = 1 - std::exp(-(dtMs < 0 ? 0 : dtMs) / AmbLevelMs);
        return cur + (clamp01(raw) - cur) * k;
    }
    // Цвет плавно догоняет цель (смена трека)
    inline QColor ambColor(const QColor& cur, const QColor& target, qreal dtMs)
    {
        if (!cur.isValid())
            return target;
        return lerpColor(cur, target, 1 - std::exp(-(dtMs < 0 ? 0 : dtMs) / AmbColorMs));
    }
    // Наибольшая прозрачность: до 0.30 в тёмной теме и 0.20 в светлой; ползунок с кривой sat^0.6 — на 40 % свет мягкий, но видный
    // (0.17 / 0.12), внизу шкалы шаги мельче
    inline qreal ambMax(qreal sat, bool light) { return (light ? 0.20 : 0.30) * std::pow(clamp01(sat), 0.6); }
    // Прозрачность сейчас: дыхание и уровень вместе меняют её не больше чем на 22 % (от 0.78 до 1 от наибольшей); vis — проявление 0…1
    inline qreal ambAlpha(qreal sat, bool light, qreal breath, qreal level, qreal vis)
    {
        return ambMax(sat, light) * (0.78 + 0.12 * clamp01(breath) + 0.10 * clamp01(level)) * smoothStep(vis);
    }
    // Спад по горизонтали: d — расстояние от края острова в долях reach; 1 у острова, 0 на reach и дальше, без излома
    inline qreal ambFalloff(qreal d)
    {
        const qreal u = 1 - clamp01(d);
        return u * u * (3 - 2 * u);
    }
}

// Кнопки острова «Трей»: чистая геометрия, чтобы проверять в --selftest-taskbar
namespace TaskbarTray
{
    constexpr int Cell = 30;   // кнопка значка
    constexpr int Gap = 4;     // зазор между кнопками (по правому клику — меню острова)
    constexpr int Pad = 3;     // поле острова слева и справа от крайних кнопок (вместе с отступом острова — зона меню острова)
    constexpr int ChevW = 16;  // кнопка-шеврон («›» / «‹»)
    constexpr int AutoMax = 24; // span 0 («все»): столько значков остров показывает самое большее, остальные — в меню «Скрытые значки»
    struct Slot
    {
        int app = -1;          // индекс в State::tray; -1 — шеврон
        qreal x = 0, w = 0;    // от левого края ячейки
        qreal y = 0;           // поперёк, от середины: у панели столбиком значки стоят в два ряда
    };
    constexpr int Lane = 14;   // на столько от середины стоит ряд
    // Панель столбиком: значки по два в строке, непарный и шеврон — посередине. Места вдоль панели уходит вдвое меньше
    inline QList<Slot> lanes(QList<Slot> s)
    {
        qreal x = Pad;
        for (int k = 0; k < s.size();)
        {
            const bool pair = s[k].app >= 0 && k + 1 < s.size() && s[k + 1].app >= 0;
            s[k].x = x;
            s[k].y = pair ? -Lane : 0;
            if (pair)
            {
                s[k + 1].x = x;
                s[k + 1].y = Lane;
            }
            x += s[k].w + (pair ? 0 : Gap);
            k += pair ? 2 : 1;
        }
        return s;
    }
    // Сколько значков уходит за стрелку. squeeze — сколько значков острова убрано туда временно, из-за тесноты (выбор человека не меняется)
    inline int behind(int total, int folded, int span, int squeeze)
    {
        folded = folded < 0 ? 0 : (folded > total ? total : folded);
        if (squeeze <= 0)
            return folded;
        const int vis = total - folded, cap = span < 1 ? AutoMax : span;
        const int nv = (vis < cap ? vis : cap) - squeeze;
        return total - (nv > 0 ? nv : 0);
    }
    // Кнопки слева направо: видимые значки (до span; span < 1 — до AutoMax), затем шеврон — только если есть свёрнутые значки
    // или остров раскрыт (иначе нажимать нечего) — и в раскрытом виде свёрнутые (тоже до span).
    // Список State::tray: сначала видимые, потом folded свёрнутых.
    inline bool hasChevron(int total, int folded, bool expanded)
    {
        folded = folded < 0 ? 0 : (folded > total ? total : folded);
        return folded > 0 || expanded;
    }
    inline QList<Slot> plan(int total, int folded, int span, bool expanded, int squeeze = 0)
    {
        folded = folded < 0 ? 0 : (folded > total ? total : folded);
        int vis = total - folded;
        const int cap = span < 1 ? AutoMax : span;
        int nv = vis < cap ? vis : cap, hid = folded, hidCap = cap;
        if (squeeze > 0) // убранные из-за тесноты и всё, что за ними, — за стрелкой
        {
            nv = nv > squeeze ? nv - squeeze : 0;
            vis = nv;
            hid = total - nv;
            hidCap = AutoMax;
        }
        const int nf = expanded ? (hid < hidCap ? hid : hidCap) : 0;
        QList<Slot> out;
        qreal x = Pad;
        const auto add = [&out, &x](int app, qreal w) {
            out.append({app, x, w});
            x += w + Gap;
        };
        for (int i = 0; i < nv; ++i)
            add(i, Cell);
        if (hasChevron(total, hid, expanded))
            add(-1, ChevW);
        for (int j = 0; j < nf; ++j)
            add(vis + j, Cell);
        return out;
    }
    // Ширина острова: кнопки с зазорами и поля по краям (без кнопок — 0)
    inline int width(const QList<Slot>& s) { return s.isEmpty() ? 0 : static_cast<int>(s.last().x + s.last().w + 0.5) + Pad; }
    // Смена набора кнопок (значок исчез или появился): общие едут со старого места на новое, ушедшие гаснут на месте,
    // новые проявляются на своём. Ключ — значок (или «шеврон»), x — от левого края ячейки, a — прозрачность сейчас.
    struct Pt
    {
        QString key;
        qreal x = 0, a = 1;
        qreal y = 0;
    };
    struct Morph
    {
        QString key;
        qreal from = 0, to = 0, a0 = 1, a1 = 1;
        bool dead = false;     // кнопки больше нет: гаснет на месте
        qreal y = 0;
    };
    inline QList<Morph> morph(const QList<Pt>& before, const QList<Pt>& now, bool animate)
    {
        QList<Morph> out;
        for (const Pt& n : now)
        {
            Morph m;
            m.key = n.key;
            m.to = n.x;
            m.y = n.y;
            m.from = n.x;
            m.a0 = animate && !before.isEmpty() ? 0 : 1;
            for (const Pt& o : before)
                if (o.key == n.key)
                {
                    m.from = animate ? o.x : n.x;
                    m.a0 = animate ? o.a : 1;
                    break;
                }
            out.append(m);
        }
        if (animate)
            for (const Pt& o : before)
            {
                const bool kept = std::any_of(now.cbegin(), now.cend(), [&o](const Pt& n) { return n.key == o.key; });
                if (!kept && o.a > 0.01)
                    out.append({o.key, o.x, o.x, o.a, 0, true, o.y});
            }
        return out;
    }
    constexpr int ChevHit = 4; // шеврон узкий: зона нажатия шире его на столько с каждой стороны (зазоры и поле острова) — 24 px
    // Номер кнопки (с 1) под точкой в ячейке r; 0 — пустое место: поля острова, зазоры между кнопками, верх и низ — там меню острова
    inline int partAt(const QRectF& r, const QList<Slot>& s, const QPointF& pos)
    {
        for (int k = 0; k < s.size(); ++k)
        {
            if (std::abs(pos.y() - r.center().y() - s[k].y) > (s[k].y != 0 ? Lane : Cell / 2.0))
                continue;
            const qreal ext = s[k].app < 0 ? ChevHit : 0;
            if (pos.x() >= r.left() + s[k].x - ext && pos.x() < r.left() + s[k].x + s[k].w + ext)
                return k + 1;
        }
        return 0;
    }
}

// Раскрытие острова звука: компактные кнопки справа от значка громкости, шеврон у правого края ячейки «Звук».
// Чистая геометрия и жесты, чтобы проверять в --selftest-taskbar. Координаты — от ячейки «Звук» (в раскрытом виде она шире).
namespace TaskbarSound
{
    enum Btn { Wifi = 0, Bluetooth, Airplane, Dnd, Mic, Output, Count };
    constexpr int AllMask = (1 << Count) - 1;
    constexpr int BtnPx = 32;            // кнопка
    constexpr int BtnGap = 2;            // зазор между кнопками
    constexpr int GroupGap = 8;          // перед выбором устройства
    constexpr int MoreW = 18;            // стрелка списка рядом с кнопкой
    constexpr int SegMax = 3;            // столько устройств — сегментами прямо в острове, больше — списком
    constexpr int SegIcon = 32, SegPad = 10; // сегмент: зона значка слева и поле справа от имени
    constexpr int SegText = 150;         // имя устройства не длиннее (влезает «Беспроводные наушники»)
    constexpr int Lead = 2;              // от значка звука до первой кнопки
    constexpr int ChevW = 24;            // зона шеврона у правого края ячейки
    constexpr int TailW = 12;            // свёрнутая ячейка шире значка на столько: шеврон виден всегда и не лежит на значке
    constexpr int AutoCollapseMs = 5000; // столько без мыши над островом — свернуть
    constexpr int PartChevron = 1, PartBtn0 = 2, PartVoid = -1; // Hit::part у «Звука»; 0 — сам значок
    inline int mask(int m)
    {
        m &= AllMask;
        return m ? m : AllMask;          // хотя бы одна кнопка
    }
    inline QList<int> buttons(int m)     // кнопки по порядку Btn
    {
        m = mask(m);
        QList<int> out;
        for (int b = 0; b < Count; ++b)
            if (m & (1 << b))
                out.append(b);
        return out;
    }
    // Кнопка раскрытой части: обычная (dev < 0), сегмент устройства dev или «ещё» — открывает список устройств
    struct Part
    {
        int btn = -1, dev = -1;
        bool more = false;
        int x = 0, w = BtnPx;            // x — от правого края значка
        bool operator==(const Part&) const = default;
    };
    inline QList<Part> place(QList<Part> p) // расставить слева направо
    {
        int x = Lead;
        for (int k = 0; k < p.size(); ++k)
        {
            if (k > 0)
                x += p[k].btn == Output && p[k - 1].btn != Output ? GroupGap : (p[k].more && p[k - 1].btn == p[k].btn ? 0 : BtnGap);
            p[k].x = x;
            x += p[k].w;
        }
        return p;
    }
    inline QList<Part> plain(int n)      // n обычных кнопок
    {
        QList<Part> p(qMax(0, n));
        return place(p);
    }
    // baseW — ширина самого значка (без шеврона), closedW — всей свёрнутой ячейки
    inline int closedW(int baseW) { return baseW + TailW; }
    // Добавка к свёрнутой ячейке в раскрытом виде: кнопки и место под шеврон
    inline int extraW(const QList<Part>& p) { return p.isEmpty() ? 0 : p.last().x + p.last().w + ChevW - TailW; }
    inline int extraW(int n) { return extraW(plain(n)); }
    // Насколько раскрыта ячейка по её показываемой ширине (во время движения), 0…1
    inline qreal openFrac(qreal shownW, int baseW, const QList<Part>& p)
    {
        const int e = extraW(p);
        return e > 0 ? TaskbarAnim::clamp01((shownW - closedW(baseW)) / e) : 0;
    }
    inline qreal openFrac(qreal shownW, int baseW, int n) { return openFrac(shownW, baseW, plain(n)); }
    inline QRectF btnRect(const QRectF& cell, int baseW, const Part& p)
    {
        return QRectF(cell.left() + baseW + p.x, cell.center().y() - BtnPx / 2.0, p.w, BtnPx);
    }
    inline QRectF btnRect(const QRectF& cell, int baseW, int k) { return btnRect(cell, baseW, plain(k + 1).last()); }
    inline QRectF chevRect(const QRectF& cell) { return QRectF(cell.right() - ChevW, cell.top(), ChevW, cell.height()); }
    inline QRectF chevPlate(const QRectF& cell) { return QRectF(cell.right() - 18, cell.top() + 2, 16, cell.height() - 4); } // видимая плашка 16 px
    // Часть под точкой: шеврон, кнопка k (PartBtn0 + k), 0 — значок звука, PartVoid — пустое место раскрытой части
    inline int partAt(const QRectF& cell, int baseW, const QList<Part>& parts, bool open, const QPointF& pos)
    {
        if (pos.x() >= cell.right() - ChevW)
            return PartChevron;
        if (!open)
            return 0;
        for (int k = 0; k < parts.size(); ++k)
        {
            const QRectF b = btnRect(cell, baseW, parts[k]);
            if (pos.x() >= b.left() - BtnGap / 2.0 && pos.x() < b.right() + BtnGap / 2.0)
                return std::abs(pos.y() - b.center().y()) <= BtnPx / 2.0 + 2 ? PartBtn0 + k : PartVoid;
        }
        return pos.x() >= cell.left() + baseW ? PartVoid : 0;
    }
    inline int partAt(const QRectF& cell, int baseW, int n, bool open, const QPointF& pos) { return partAt(cell, baseW, plain(n), open, pos); }
    // Автосворачивание: часы запускаются, когда курсор ушёл с острова, и сбрасываются при наведении
    struct AutoCollapse
    {
        qint64 leftAt = -1;  // когда курсор ушёл; -1 — он над островом
        void hover(bool on, qint64 now)
        {
            if (on)
                leftAt = -1;
            else if (leftAt < 0)
                leftAt = now;
        }
        bool due(qint64 now) const { return leftAt >= 0 && now - leftAt >= AutoCollapseMs; }
        qint64 remaining(qint64 now) const { return leftAt < 0 ? AutoCollapseMs : qMax<qint64>(0, AutoCollapseMs - (now - leftAt)); }
    };
}

// Свободные положения островов: чистая арифметика по оси X (без окна), чтобы проверять её в --selftest-taskbar.
// Координаты — левые края в px окна панели; w — ширина острова, gap — зазор между островами, [lo, hi) — где острова могут стоять.
namespace TaskbarFree
{
    // Center — только чтение старых файлов (раньше якорь выбирался по трети экрана); новые положения его не пишут.
    // DockL / DockR — остров прикреплён к левому / правому краю дока «Пуск + программы» и едет за ним, когда док меняет ширину.
    enum Anchor { None = 0, Left = 1, Center = 2, Right = 3, DockL = 4, DockR = 5 };
    constexpr int SnapEdge = 10;    // магнит к соседям и краям экрана: ближе стольких px — прилипает
    constexpr int SnapCenter = 12;  // магнит острова к центру экрана
    constexpr int DetachUp = 14;    // рывок ячейки вверх на столько px отделяет её в свой остров
    constexpr int DockNear = 64;    // остров, оставленный ближе стольких px к краю дока, прикрепляется к доку (едет за его краем)
    constexpr int SnapHold = 6;     // магнит уже держит остров: отпускает, лишь когда мышь ушла ещё на столько px (чтобы не дрожал на границе)
    struct Isl
    {
        int w = 0;
        int want = 0;           // желаемый левый край (естественный или от якоря)
        bool pin = false;       // остров держит мышь: стоит где просят, остальные уступают
        bool fixed = false;     // якорь (док «Пуск + программы»): стоит строго на want, не двигается; остальные упираются в него
        int prio = 0;           // 0 — естественное место (уступает), 1 — положение закреплено человеком (держится, уступают естественные)
        int key = INT_MIN;      // удвоенная точка, по которой остров стоит в очереди и выбирает сторону дока; INT_MIN — середина.
                                // У закреплённого — его неподвижный край: растущий остров не должен перепрыгнуть через соседа
    };
    inline int keyOf(const Isl& i) { return i.key == INT_MIN ? i.want * 2 + i.w : i.key; }
    struct Span
    {
        int l = 0, r = 0;       // [l, r)
    };
    // Цепочка островов. Порядок — по центрам желаемых положений (при совпадении левого края важнее остров в руке, потом закреплённые). Острова
    // ставятся по приоритету: сначала остров в руке, потом закреплённые человеком, потом естественные (слева направо). Каждый берёт
    // want, но не заходит туда, где уже стоят более важные соседи или где не хватит места остальным (они упакованы вплотную).
    // Так растущий закреплённый остров не отодвигается, а толкает естественных только при реальном упоре. Левый край lo и отсутствие
    // наложений важнее правого края hi: если острова в сумме шире экрана, правые выходят за hi, но не налезают друг на друга.
    inline QList<int> solveChain(const QList<Isl>& in, int lo, int hi, int gap)
    {
        const int n = static_cast<int>(in.size());
        QList<int> out(n, 0);
        if (n == 0)
            return out;
        const auto prioOf = [&in](int i) { return in[i].pin ? 2 : in[i].prio; };
        QList<int> ord(n);
        std::iota(ord.begin(), ord.end(), 0);
        std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) {
            const int ca = keyOf(in[a]), cb = keyOf(in[b]);
            if (ca != cb)
                return ca < cb;
            return prioOf(a) > prioOf(b);
        });
        // Две «рядом стоящих» на одном левом крае (остров, оставленный у дока, и естественный сосед на том же месте): важнее — первым
        for (int k = 0; k + 1 < n; ++k)
            if (in[ord[k]].want == in[ord[k + 1]].want && prioOf(ord[k + 1]) > prioOf(ord[k]))
                std::swap(ord[k], ord[k + 1]);
        QList<int> w(n), want(n), pr(n), cum(n + 1, 0); // cum[k] — сколько места занимают острова до k-го (с зазорами)
        for (int k = 0; k < n; ++k)
        {
            w[k] = in[ord[k]].w;
            want[k] = in[ord[k]].want;
            pr[k] = prioOf(ord[k]);
            cum[k + 1] = cum[k] + w[k] + gap;
        }
        QList<int> step(n);
        std::iota(step.begin(), step.end(), 0);
        std::stable_sort(step.begin(), step.end(), [&pr](int a, int b) { return pr[a] > pr[b]; });
        QList<int> x(n, 0);
        QList<bool> done(n, false);
        for (const int k : std::as_const(step))
        {
            int L = lo + cum[k];                       // все слева упакованы вплотную к lo
            int R = hi - w[k] - (cum[n] - cum[k + 1]); // всем справа хватает места до hi
            for (int j = k - 1; j >= 0; --j)
                if (done[j])
                {
                    L = qMax(L, x[j] + cum[k] - cum[j]);
                    break;
                }
            for (int j = k + 1; j < n; ++j)
                if (done[j])
                {
                    R = qMin(R, x[j] - (cum[j] - cum[k]));
                    break;
                }
            x[k] = qMax(L, qMin(want[k], R));
            done[k] = true;
        }
        for (int k = 0; k < n; ++k)
            out[ord[k]] = x[k];
        return out;
    }
    // Раскладка с неподвижным островом-якорем (Isl::fixed): он стоит ровно на want. Остальные делятся на левых и правых по центру want
    // и ложатся каждая сторона своей цепочкой, упираясь в якорь с зазором gap; если стороне не хватает места, она уходит за свой край
    // экрана (налезать на якорь не может). Без якоря — обычная цепочка.
    inline QList<int> solve(const QList<Isl>& in, int lo, int hi, int gap)
    {
        const int n = static_cast<int>(in.size());
        int f = -1;
        for (int k = 0; k < n && f < 0; ++k)
            if (in[k].fixed)
                f = k;
        if (f < 0)
            return solveChain(in, lo, hi, gap);
        QList<int> out(n, 0);
        out[f] = in[f].want;
        const int fl = in[f].want, fr = in[f].want + in[f].w;
        QList<Isl> L, R;
        QList<int> li, ri;
        for (int k = 0; k < n; ++k)
        {
            if (k == f)
                continue;
            Isl m = in[k];
            m.fixed = false;
            if (keyOf(m) < fl * 2 + in[f].w)
            {
                if (m.key != INT_MIN)
                    m.key = -m.key;
                m.want = -(m.want + m.w); // зеркало: левая сторона решается той же цепочкой, твёрдый край — у якоря
                L.append(m);
                li.append(k);
            }
            else
            {
                R.append(m);
                ri.append(k);
            }
        }
        const QList<int> xl = solveChain(L, -(fl - gap), -lo, gap);
        for (int j = 0; j < li.size(); ++j)
            out[li[j]] = -xl[j] - L[j].w;
        const QList<int> xr = solveChain(R, fr + gap, hi, gap);
        for (int j = 0; j < ri.size(); ++j)
            out[ri[j]] = xr[j];
        return out;
    }
    // Временное раскрытие острова (трей, звук, счётчик) поверх раскладки покоя. Ближний к доку край раскрытого стоит на месте, растёт он
    // наружу; сосед с этой стороны отодвигается, только когда до него дошли, а к доку все сдвигаются, лишь если у края экрана места нет.
    // l, r — края в покое (у дока важны нынешние l и w), w — нынешняя ширина. Порядок островов не меняется. Возвращает левые края.
    struct Grow
    {
        int l = 0, r = 0, w = 0;
        bool dock = false;
    };
    inline QList<int> expand(const QList<Grow>& in, int lo, int hi, int gap)
    {
        const int n = static_cast<int>(in.size());
        QList<int> out(n, 0), side[2]; // 0 — левее дока, 1 — правее (без дока — все)
        int f = -1;
        for (int k = 0; k < n; ++k)
        {
            out[k] = in[k].l;
            if (in[k].dock)
                f = k;
        }
        for (int k = 0; k < n; ++k)
            if (k != f)
                side[f < 0 || in[k].l > in[f].l].append(k);
        std::stable_sort(side[1].begin(), side[1].end(), [&in](int a, int b) { return in[a].l < in[b].l; });
        std::stable_sort(side[0].begin(), side[0].end(), [&in](int a, int b) { return in[a].r > in[b].r; });
        int rest = 0, at = f < 0 ? lo : in[f].l + in[f].w + gap;
        for (const int k : std::as_const(side[1]))
            rest += in[k].w + gap;
        for (const int k : std::as_const(side[1]))
        {
            out[k] = qMax(at, qMin(in[k].l, hi + gap - rest));
            at = out[k] + in[k].w + gap;
            rest -= in[k].w + gap;
        }
        rest = 0;
        for (const int k : std::as_const(side[0]))
            rest += in[k].w + gap;
        at = f < 0 ? hi : in[f].l - gap;
        for (const int k : std::as_const(side[0])) // то же в зеркале: по правым краям
        {
            const int r = qMin(at, qMax(in[k].r, lo - gap + rest));
            out[k] = r - in[k].w;
            at = out[k] - gap;
            rest -= in[k].w + gap;
        }
        return out;
    }
    // Какой якорь запомнить для острова, оставленного человеком на left: ближайший из «левый край экрана», «левый край дока»,
    // «правый край дока», «правый край экрана» (расстояние — от ближайшего к ним края острова). К доку — только если остров в пределах DockNear от его края; без дока — только края экрана.
    inline int anchorFor(int left, int w, int totalW, int dockL = -1, int dockR = -1)
    {
        int best = Left, bestD = left < 0 ? -left : left;
        const auto tryA = [&](int a, int d) {
            if (d < 0)
                d = -d;
            if (d < bestD)
            {
                best = a;
                bestD = d;
            }
        };
        tryA(Right, totalW - (left + w));
        if (dockL >= 0)
        {
            const int c2 = left * 2 + w;
            const int dd = c2 < dockL + dockR ? dockL - (left + w) : left - dockR;
            if ((dd < 0 ? -dd : dd) <= DockNear)
                tryA(c2 < dockL + dockR ? DockL : DockR, dd);
        }
        return best;
    }
    // dx к якорю и обратно. Левый: left; правый: до правого края острова (<= 0); док: расстояние от острова до соответствующего края дока
    // (dockL — левый край дока, dockR — правый, исключая). Центр (старые файлы): смещение от положения «строго по центру» (W - w) / 2.
    inline int dxFor(int anchor, int left, int w, int totalW, int dockL = -1, int dockR = -1)
    {
        switch (anchor)
        {
        case Center: return left - (totalW - w) / 2;
        case Right: return left + w - totalW;
        case DockL: return dockL - (left + w);
        case DockR: return left - dockR;
        default: return left;
        }
    }
    // Левый край острова по якорю; INT_MIN — если якорь у дока, а дока нет (остров тогда стоит на естественном месте)
    inline int leftFor(int anchor, int dx, int w, int totalW, int dockL = -1, int dockR = -1)
    {
        switch (anchor)
        {
        case Center: return (totalW - w) / 2 + dx;
        case Right: return totalW + dx - w;
        case DockL: return dockL < 0 ? INT_MIN : dockL - dx - w;
        case DockR: return dockL < 0 ? INT_MIN : dockR + dx;
        default: return dx;
        }
    }
    // Магнит: левый край к краям экрана (с отступом), центру экрана и к соседям (обычный зазор); ближайшая цель в пределах допуска
    inline int snap(int left, int w, int totalW, int lo, int hi, int gap, const QList<Span>& others, int stick = INT_MIN, bool toCenter = true)
    {
        if (stick != INT_MIN && (left > stick ? left - stick : stick - left) < SnapEdge + SnapHold)
            return stick; // прилипший остров отпускаем с запасом
        int best = left, bestD = INT_MAX;
        const auto tryTo = [&](int target, int tol) {
            const int d = left > target ? left - target : target - left;
            if (d < tol && d < bestD)
            {
                best = target;
                bestD = d;
            }
        };
        tryTo(lo, SnapEdge);
        tryTo(hi - w, SnapEdge);
        if (toCenter)
            tryTo((totalW - w) / 2, SnapCenter);
        for (const Span& o : others)
        {
            tryTo(o.r + gap, SnapEdge);
            tryTo(o.l - gap - w, SnapEdge);
        }
        return best;
    }
    // Остров [left, left + w) «брошен» на соседа, если перекрывает не меньше половины меньшей ширины; can[i] — соседа можно объединить.
    // Возвращает номер соседа с наибольшим перекрытием или -1.
    inline int mergeTarget(int left, int w, const QList<Span>& others, const QList<bool>& can, int stick = -1)
    {
        if (stick >= 0 && stick < others.size() && can.value(stick))
        {
            const int ov = qMin(left + w, others[stick].r) - qMax(left, others[stick].l);
            if (ov * 10 >= (qMin(w, others[stick].r - others[stick].l) + 1) / 2 * 7) // уже выбран: держим до 70% от порога
                return stick;
        }
        int best = -1, bestOv = 0;
        for (int i = 0; i < others.size(); ++i)
        {
            if (!can.value(i))
                continue;
            const int ov = qMin(left + w, others[i].r) - qMax(left, others[i].l);
            const int need = (qMin(w, others[i].r - others[i].l) + 1) / 2;
            if (ov > 0 && ov >= need && ov > bestOv)
            {
                best = i;
                bestOv = ov;
            }
        }
        return best;
    }
    // Острова, стоявшие вплотную (ровно gap) к соседу, держатся за него, когда ширины меняются (убрали элемент, исчез значок трея):
    // правее опорной точки ref (центр дока, без дока — центр экрана) — за левого соседа, левее — за правого; по цепочке.
    // Двигаем только тех, у кого follow (положение закреплено человеком: естественные и так стоят вплотную).
    // oldW < 0 — острова в старой раскладке не было. Исчезнувший остров дыру не закрывает: вернётся (плеер) — встанет на своё место. Возвращает новый левый край для сдвигаемых, INT_MIN — не трогать.
    struct Move
    {
        int oldL = 0, oldW = -1;
        int newL = 0, newW = 0;
        bool follow = false;
        bool loose = false;    // стоял не на своём месте (оттеснили) и съехал: прижат был случайно, за ним не идут
    };
    inline QList<int> follow(const QList<Move>& in, int ref, int gap)
    {
        const int n = static_cast<int>(in.size());
        QList<int> out(n, INT_MIN), cur(n);
        QList<int> ord;
        // Между соседями встал новый остров (или кто-то ещё) — держаться не за кого: его не перекрываем
        const auto between = [&in, n](int a, int b) {
            for (int j = 0; j < n; ++j)
                if (j != a && j != b && in[j].newL > in[a].newL && in[j].newL < in[b].newL)
                    return true;
            return false;
        };
        for (int k = 0; k < n; ++k)
        {
            cur[k] = in[k].newL;
            if (in[k].oldW >= 0)
                ord.append(k);
        }
        // Правая сторона: слева направо, каждый — за уже поставленным левым соседом
        std::stable_sort(ord.begin(), ord.end(), [&in](int a, int b) { return in[a].oldL < in[b].oldL; });
        for (const int k : std::as_const(ord))
        {
            const Move& m = in[k];
            if (!m.follow || m.oldL * 2 + m.oldW <= ref * 2)
                continue;
            int a = -1;
            for (const int j : std::as_const(ord))
                if (j != k && in[j].oldL + in[j].oldW <= m.oldL && (a < 0 || in[j].oldL + in[j].oldW > in[a].oldL + in[a].oldW))
                    a = j;
            if (a < 0 || m.oldL - (in[a].oldL + in[a].oldW) != gap || in[a].loose || between(a, k))
                continue;
            const int t = cur[a] + in[a].newW + gap;
            if (t != cur[k])
                cur[k] = out[k] = t;
        }
        // Левая сторона: справа налево, каждый — за правым соседом
        std::stable_sort(ord.begin(), ord.end(), [&in](int a, int b) { return in[a].oldL + in[a].oldW > in[b].oldL + in[b].oldW; });
        for (const int k : std::as_const(ord))
        {
            const Move& m = in[k];
            if (!m.follow || m.oldL * 2 + m.oldW >= ref * 2)
                continue;
            int b = -1;
            for (const int j : std::as_const(ord))
                if (j != k && in[j].oldL >= m.oldL + m.oldW && (b < 0 || in[j].oldL < in[b].oldL))
                    b = j;
            if (b < 0 || in[b].oldL - (m.oldL + m.oldW) != gap || in[b].loose || between(k, b))
                continue;
            const int t = cur[b] - gap - m.newW;
            if (t != cur[k])
                cur[k] = out[k] = t;
        }
        return out;
    }
}

// Вид панели под стиль меню: всё, чем стили отличаются (острова, подложки, индикаторы, шрифты, анимации)
// Программа, спрятанная за «+N»: что показать в окошке (AppsFlyout)
struct TrayBoxFace // значок в окошке спрятанных
{
    TrayApp app;
    QPixmap icon;
};

struct AppFace
{
    QString key, name;
    QPixmap face;                 // значок (с бейджем — вместе с полем под него)
    bool running = false, active = false, attention = false;
};

struct TaskbarLook
{
    int style = 1;                 // 1 Классический, 2 Studio, 3 Bento, 4 Fluent, 5 Стекло
    bool glass = false;            // край и плёнка «Стекла» вместо рамки и блика (Skin::paintGlassCoat)
    // Остров
    bool menuStyle = false;        // окошко рисуется как меню «Пуск» (Flyout)
    qreal radius = 12;             // скругление острова
    qreal borderW = 1;             // толщина рамки
    qreal borderK = 1;             // множитель прозрачности рамки Theme::PanelBorder
    qreal fillK = 1;               // множитель прозрачности заливки Theme::PanelBg
    qreal dense = 0;               // 0…1: насколько уплотнять заливку при эффекте фона «Нет» (с другими эффектами сбрасывается)
    qreal shineK = 1;              // сила верхнего блика, 0 — без него
    int shineA = 16;               // его прозрачность 0…255 (для выбранной темы)
    qreal shineH = 0.6;            // высота блика, доля острова
    int edgeA = 0;                 // тонкая светлая линия по верхней кромке (акрил Fluent), 0 — нет
    int shadow = 0;                // 0 — нет, 1 — мягкая 1–2 px
    int shadowA = 0;               // её прозрачность 0…255
    // Подложки наведения
    qreal plateRadius = 8;
    bool platePill = false;        // подложка-пилюля: радиус по половине меньшей стороны
    qreal plateInset = 0;          // отступ подложки от ячейки по бокам
    qreal plateK = 1;              // множитель яркости подложки
    // Индикатор запущенной программы
    int indicator = 0;             // 0 — точка/пилюля, 1 — плоская полоска
    qreal indH = 3, indRun = 6, indAct = 16; // высота, длина у запущенной и у активной
    qreal indRound = 1.5;          // скругление концов
    // Разделитель внутри острова
    int sepKind = 0;               // 0 — линия, 1 — точка, 2 — линия с затухающими концами
    qreal sepHalf = 10;            // половина длины линии
    int sepAlpha = 60;
    // Шрифты: числа и время / подписи
    QStringList numFamilies, textFamilies; // пусто — шрифт приложения
    int numWeight = 600, textWeight = 600;
    int numDelta = 0, textDelta = 0;       // поправка размера, px
    // Полоски и обложка
    qreal barRound = 0.5;          // скругление полосок: доля высоты
    bool singleAccent = false;     // полоски всегда цветом акцента (Studio)
    qreal coverRadius = 8;
    qreal iconRadius = 5;          // скругление запасного значка (буква на цветной плашке)
    bool squareShapes = false;     // кнопка «играть» и бейдж с числом окон — скруглённый квадрат вместо круга
    bool monoLabels = false;       // подписи (ЦП, дата, время трека) тем же шрифтом, что и числа
    bool capsLabels = false;       // подписи заглавными
    bool wave = true;              // волнистый прогресс плеера разрешён
    qreal glowK = 1;               // сила подсветки острова «Плеера»
    // Анимации
    int tweenMs = 180, tweenPlayerMs = 220, tweenDragMs = 100;
    int easing = 0;                // TaskbarAnim::ease
    int hoverUpMs = 120, hoverDownMs = 160, pressUpMs = 70, pressDownMs = 160; // нажатие — быстро, отпускание — ease-out
    qreal hoverScale = 1;          // значок программы растёт на столько при наведении
    qreal pressScale = 0.94;       // любая кнопка сжимается при нажатии (TaskbarAnim::pressK)
};

// Параметры вида для стиля панели 1…5 (вне диапазона — как 1) и темы; эффект фона не учитывается
TaskbarLook lookFor(int style, bool dark);
// То же с учётом Settings: стиль (0 — «как у меню») и эффект фона (Нет / Акрил / Размытие / Жидкое стекло)
TaskbarLook lookForSettings(const Settings& s);

// Своя нижняя панель задач (процесс --taskbar): окно-AppBar на основном мониторе, Windows сама уменьшает рабочую область.
// В explorer.exe и чужие процессы ничего не внедряем: окна узнаём через EnumWindows и SetWinEventHook (вне контекста).
class TaskbarWindow : public QWidget
{
    Q_OBJECT
public:
    explicit TaskbarWindow(bool preview = false); // preview = true: без AppBar, хуков и таймеров — только для снимка
    std::function<void(int)> onTold;              // панели другого монитора передали: перечитать настройки или закрыться (PanelScreen::Tell)
    ~TaskbarWindow() override;                    // ABM_REMOVE, снять хуки

    // Панель столбиком (слева или справа) считает в «лежачих» координатах: x — вдоль, y — поперёк, низ — край экрана (TaskbarSide.h).
    // Размеры, перерисовка и перевод на экран — уже в них; настоящие — через QWidget::
    int width() const { return TaskbarSide::on() ? QWidget::height() : QWidget::width(); }
    int height() const { return TaskbarSide::on() ? QWidget::width() : QWidget::height(); }
    QRect rect() const { return QRect(0, 0, width(), height()); }
    void update() { QWidget::update(); }
    void update(const QRect& r) { QWidget::update(TaskbarSide::real(r)); }
    void update(const QRegion& g)
    {
        if (!TaskbarSide::on())
            return QWidget::update(g);
        QRegion out;
        for (const QRect& r : g)
            out += TaskbarSide::real(r);
        QWidget::update(out);
    }
    QPoint mapToGlobal(const QPoint& p) const { return QWidget::mapToGlobal(TaskbarSide::real(p)); }
    QPointF mapToGlobal(const QPointF& p) const { return QWidget::mapToGlobal(TaskbarSide::real(p)); }
    QPoint mapFromGlobal(const QPoint& p) const { return TaskbarSide::flat(QWidget::mapFromGlobal(p)); }
    QPointF mapFromGlobal(const QPointF& p) const { return TaskbarSide::flat(QWidget::mapFromGlobal(p)); }
    QRect toGlobal(const QRect& r) const { const QRect q = TaskbarSide::real(r); return QRect(QWidget::mapToGlobal(q.topLeft()), q.size()); }
    int alongGlobal(const QPoint& p) const { const QPoint g = mapToGlobal(p); return TaskbarSide::on() ? g.y() : g.x(); } // место вдоль панели на экране
    static int alongOf(const QPoint& global) { return TaskbarSide::on() ? global.y() : global.x(); }
    QRect cellGlobal(int item) const;             // ячейка элемента во всю толщину острова, на экране
    void setCursor(Qt::CursorShape c) { QWidget::setCursor(c == Qt::SizeHorCursor && TaskbarSide::on() ? Qt::SizeVerCursor : c); }

    void bindPicker(class TaskbarPicker* p); // «Элементы панели»: правки доходят до панели сразу
    // Что есть на этом ПК: «Элементы панели» объясняют, почему элемент не появится. false — точно нет; неизвестно — true
    struct Presence
    {
        bool battery = true, light = true, mic = true;
        bool player = true, tray = true; // музыка играет, значки в трее есть
        bool operator==(const Presence&) const = default;
    };
    Presence presence() const;
    void setTestPresence(const Presence& p) { m_testPresence = p; } // только для снимков и самопроверок
    QString pickerUndoId() const;       // что убрано из «Элементов панели» и ещё возвращается на место; пусто — нечего
    void reloadSettings();              // применить Settings::get() (load() уже сделан вызывающим)
    // Тема Windows, расписание, акцент или системные «Эффекты анимации» сменились: Settings::apply и перерисовка
    // без перезапуска, с кроссфейдом старого кадра в новый
    void followSystemLook();
    // Настройки перечитали из файла (сигнал от меню/окна настроек): lookShot() — до load(), fadeLook() — после reloadSettings();
    // если тема панели сменилась, старый кадр плавно растворяется в новый
    QImage lookShot() const;
    void fadeLook(const QImage& before, bool wasLight);
    const TaskbarLook& look() const { return m_look; }
    QImage renderToImage(int widthPx);  // панель с выдуманными данными, ширина widthPx, dpr 1
    // Только для снимков: контактный лист кадров анимации (t = 0, 25, 50, 75, 100 %), кадры друг под другом.
    // kind: player-hide | player-show | track-change | playpause. Пустая картинка — вид неизвестен.
    QImage renderAnimSheet(const QString& kind, int widthPx);
    QStringList selfTestPlayerAnim();   // для --selftest-taskbar: уход и появление плеера (ghost, док на месте, регион); список нарушений
    QStringList selfTestPlayerLive();   // то же «как вживую»: цепочка событий (окно закрылось, сессия пропала, опросы) на виртуальных часах
    // Остров одного элемента (ширина span ячеек + отступы острова, высота острова) с демо-данными для каталога; подложка — Theme::PanelBg.
    // Пустая картинка — вид неизвестен. Системные данные не опрашиваются.
    QImage renderElement(const QString& widgetId, int span, qreal dpr = 1.0);
    void setPreviewInk(qreal k) { m_previewInk = k; }
    void setPreviewPress(bool on) { m_prevPress = on; } // только для снимка: кнопка под курсором нажата
    void setPreviewHover(int x) { m_prevHoverX = x; } // только для снимка: курсор над доком в точке x (px), -1 — нет
    void setPreviewTrayExpanded(bool on) { m_trayExpanded = on; } // только для снимка: свёрнутые значки трея раскрыты
    void setPreviewTrayFolded(int n) { m_prevTrayFolded = qBound(0, n, 48); } // только для снимка: сколько демо-значков свёрнуто
    void setPreviewGroups(int n) { m_prevGroups = qBound(0, n, 5); }          // только для снимка: сколько программ в доке (0 — все пять)
    void setPreviewReal(int total); // только для снимка: настоящие программы и значки трея; total > 0 — добить док до стольких программ
    void setPreviewTrayCount(int n) { m_prevTrayCount = qBound(1, n, 48); }   // только для снимка: сколько всего демо-значков (по умолчанию 8)
    // Только для снимка: остров звука раскрыт; демо-состояние кнопок — Wi-Fi включён, Bluetooth выключен, микрофон включён (micMuted — выключен)
    // Только для снимка: точка приватности, температура в часах, рабочие столы (сколько, текущий с 0)
    void setPreviewPrivacy(bool on) { m_prevPriv = on; }
    void setPreviewTemp(const QString& t) { m_prevTemp = t; }
    void setPreviewTasks(bool on) { m_prevTasks = on; }   // прогресс и бейджи на демо-программах
    void setPreviewNumbers() { m_numK = 1; }
    void setPreviewVolume(const QString& spec);           // «N:ПРОЦ» — уровень под значком программы N; «N:mute» — она без звука
    void setPreviewWindows(const QList<int>& n) { m_prevWindows = n; } // сколько окон у демо-программ
    void setPreviewNotify(int n) { m_prevNotif = n; }     // счётчик уведомлений у часов
    QStringList selfTestTasks();                          // для --selftest-taskbar: прогресс и бейджи группы, счётчик у часов
    void setPreviewLimit(int pct) { m_prevLimit = pct; }
    void setPreviewClockNear(bool on) { m_prevClockNear = on; }
    QString soundHintText() const;             // текст подсказки первого раза (нужен и снимку)
    void setPreviewShelf(int files);           // остров полки: 0 — «Положить сюда», N — столько выдуманных файлов
    void setPreviewLoad(int kind);             // 1 — качается, 2 — готово
    // Только для снимка: battery — 1 от батареи, 2 заряжается, 3 от сети, 4 низкий; wifiBars 0…4, -1 — уровень неизвестен
    void setPreviewPower(int battery, int wifiBars)
    {
        m_prevPower = battery;
        m_prevWifiBars = wifiBars;
    }
    void setPreviewPhones(int pct) { m_prevPhones = pct; } // снимки: заряд наушников у значка звука
    QStringList selfTestExtras();              // TaskbarWait.cpp: батарея, меню временных островов, встречи в календаре, Wi-Fi
    void setPreviewWait(int n);                // «Ждёт вас»: n выдуманных дел
    void setPreviewPalette(int n);             // «Палитра»: n выдуманных цветов
    // Острова под программу (TaskbarContext.cpp); биты хранятся в Settings::taskbarAppItems
    enum CtxBit { CtxVram = 1, CtxProject = 2, CtxMic = 4, CtxOutput = 8 };
    void setPreviewCtx(int mask);
    void setPreviewMeet(int kind);             // 1 — со ссылкой на созвон, 2 — без неё
    void setPreviewReturn(bool on);            // «Вернуться к делу»
    void setPreviewPlan(int kind, bool lit = false); // напоминание у часов: 1 — обычное, 2 — длинный текст, 3 — «1 из 3», 4 — без времени; lit — пик мигания
    QImage planPlateShot();                    // --render-plate: плашка дела во всех видах
    QImage paletteShot(int hover);             // --palette-list
    QImage shelfShot(int files, int panel, int sel, int permille); // --shelf-list
    void setPreviewAuto(int state);            // «Автообработка»: 0 — ждёт, 1 — файл над ней, 2 — работает, 3 — готово
    void setPreviewEdge(int kind);             // живая кромка: 1 — рендер, 2 — таймер
    QImage timerListShot(bool custom, bool tune = false);         // --timer-list
    QImage waitListShot(int hover);            // список «Ждёт вас»
    QImage notesListShot(int tab, bool undo);  // --notes-list: окошко заметок с выдуманными задачами
    QStringList selfTestIsles();               // TaskbarExtras.cpp: города и заметки на панели
    QStringList selfTestRow();                 // TaskbarRow.cpp: перестановка значков и закрепление броском (пишет настройки: только со временным settings.json)
    void setPreviewEvent(int kind);            // 1 — «Снимок экрана», 2 — «Скопировано», 3 — цвет, 4 — наушники
    void setPreviewFocus(int leftSec, int minutes); // «Фокус»: осталось leftSec секунд из minutes минут
    // Только для снимка: сессии Claude (1 — ждёт, 2 — работает), сторож рендера (1 — идёт, 2 — готово, 3 — отсчёт до сна), панель поверх игры
    void setPreviewClaude(int mode);
    static QList<ClaudeSessions::Session> demoClaude(int mode, qint64 now);
    void setPreviewRender(int kind);
    void setPreviewGame(bool on) { m_gameShow = on; }
    QStringList selfTestBackground();
    void setPreviewMorph(qreal t) { m_previewMorph = t; }  // только для снимка: середина перехода плашка → полоса
    void setPreviewMaximized(bool on) { m_maxed = on; } // только для снимка: вид «По ситуации» при развёрнутом окне
    void setPreviewContextHover(int part);     // «Активное окно» под курсором; 2 — на «Закрыть»
    void setPreviewStack() { m_prevStack = true; }  // в доке — стопка группы меню
    void setPreviewAppDrag(int app, int x) { m_prevDragApp = app; m_prevDragX = x; } // только для снимка: значок app (с 0) в руке, курсор в точке x
    void setPreviewDropGap(int x) { m_prevGapX = x; } // только для снимка: над рядом держат ярлык, курсор в точке x
    void setPreviewDesks(int count, int current) { m_prevDesks = Desktops::Info{qMax(1, count), current, {}}; }
    void setPreviewSoundOpen(bool on, bool micMuted = false)
    {
        m_sndOpen = on;
        m_sndHave = true;
        m_sndSnap.wifi = {true, true};
        m_sndSnap.bt = {true, false};
        m_sndMicHave = true;
        m_sndMicMute = micMuted;
        setPreviewSoundDevs(3, 2);
    }
    void setPreviewSoundDevs(int outs, int mics); // выдуманные устройства для снимков
    // Только для снимка: остров с этим ключом «в руке» — левый край left px; mergeId — подсветить объединение с этим островом
    // slot — в этой группе раздвинуть место перед элементом slot (m_slotAt)
    void setPreviewDrag(const QString& id, int left, const QString& mergeId = QString(), const QString& slot = QString())
    {
        m_mergeKey = slot.isEmpty() ? QString() : mergeId;
        m_slotAt = slot;
        m_freeDrag = true;
        m_dragKey = id;
        m_dragWant = left;
        m_previewMerge = mergeId;
    }
    // Только для снимков (--render-menu): наполнить меню как это делает панель. kind: start | island | tray | trayicon.
    // anchorX — где в окне шириной widthPx щёлкнули бы по острову (для позиции меню). Возвращает false, если такого элемента нет.
    bool fillPreviewMenu(PanelMenu& m, const QString& kind, int widthPx, int* anchorX);
    QStringList selfTestLayout();       // для --selftest-taskbar: раскладка режимов 0…2 на разной ширине; список нарушений
    void syncMoreName();                // имя «+N» для экранного диктора
    QWidget* m_moreName = nullptr;
    static QPixmap trayFace(const TrayApp& a);
    static QList<TrayBoxFace> demoTrayFaces(int n); // снимок окошка трея
    QList<AppFace> demoFaces(int n);
    QImage undoShot(int widthPx);       // снимок плашки «Вернуть»    // снимок окошка «+N»: выдуманные программы
    QStringList selfTestFit();          // теснота: узкие экраны, много программ и значков трея (только со временным settings.json)
    QStringList selfTestUndo();         // «Вернуть» после профиля и «Убрать» (пишет настройки: только со временным settings.json)
    void selfTestFree(QStringList& bad); // его часть: свободные положения островов
    void selfTestFreeScenario(QStringList& bad); // его часть: сценарии владельца (перетаскивание, затем смена ширины трея и дока)
    void selfTestSide(QStringList& bad);         // TaskbarHide.cpp: панель столбиком
    void selfTestHide(QStringList& bad);         // TaskbarHide.cpp
    void selfTestShelf(QStringList& bad);        // TaskbarShelf.cpp: полка на панели и удержание файла над значком
    void selfTestWait(QStringList& bad);         // TaskbarWait.cpp: «Ждёт вас», остров загрузки, живая кромка
    void selfTestFlights(QStringList& bad);      // TaskbarWait.cpp: капли Claude, «Ещё 5 мин», загрузки и перекат цифр
    void selfTestContext(QStringList& bad);      // TaskbarContext.cpp
    void selfTestPlan(QStringList& bad);         // TaskbarPlan.cpp
    void selfTestWork(QStringList& bad);         // TaskbarWork.cpp: палитра и «Вернуться к делу»
    void selfTestOverlay(QStringList& bad);      // его часть: временный остров и «Фокус» — показ и возврат, сохранённые места не меняются
    void selfTestExpand(QStringList& bad);
    void selfTestWatch(QStringList& bad);        // его часть: остров рендера, панель поверх игры, Claude
    QStringList selfTestKinds();        // для --selftest-taskbar: виды панели — места групп, срастание плашек, черты
    void selfTestApps(QStringList& bad);         // часть selfTestTasks: меню значка, отрезки окон, громкость колесом
    void selfTestSound(QStringList& bad);        // его часть: раскрытие острова звука (ширина, сосед едет следом, запись как у свёрнутого)

public slots:
    void addElement(const QString& widgetId, int span); // в конец списка; unique-вид, уже стоящий на панели, не добавляется

signals:
    void startRequested();              // клик по кнопке «Пуск»

protected:
    bool event(QEvent* e) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    friend struct TaskbarHooks; // колбэк SetWinEventHook

    enum class Net { None, Wifi, Wired };

    // Кнопка программы: закреплённая и/или её открытые окна
    struct AppGroup
    {
        QString key;              // AUMID, путь exe или hwnd — по нему склеиваются окна
        QString exe, aumid;
        QString pinPath;          // непусто — программа закреплена
        QList<quintptr> windows;  // HWND открытых окон
        QStringList titles;
        QPixmap icon;
        int glyph = -1;           // только для снимка: значок из Glyphs вместо иконки
        QColor tint;
        bool active = false;      // одно из окон сейчас на переднем плане
        bool linked = false;      // закреплённая уже сопоставлена с окнами
        TaskList::Progress prog;  // прогресс окна, которому осталось больше всех
        QImage badge;             // бейдж, который программа поставила на свою кнопку
        quint64 badgeSerial = 0;
        QString badgeText;
    };

    struct State
    {
        QList<AppGroup> groups;
        QString lang = QStringLiteral("EN");
        Net net = Net::None;
        bool internet = false;
        QString netName;           // имя сети («MyWiFi», «Ethernet»); пусто — не узнали
        double netDown = -1, netUp = -1; // скорость сейчас, байт/с; -1 — не меряем
        int volume = 0;
        bool muted = false;
        bool hasBattery = false;
        int battery = 100;
        bool charging = false;
        bool plugged = false;      // от сети, даже если заряд стоит
        int batteryLeft = -1;      // минут от батареи; -1 — неизвестно
        int wifiBars = -1;         // 0…4; -1 — неизвестно, значок полный
        int phonesPct = -1;        // заряд Bluetooth-наушников у значка звука; -1 — не показываем
        bool phonesHead = true;    // это наушники (а не колонка): вместо динамика рисуем их значок
        QString phonesName, phonesDev;
        QDateTime now;
        // Мини-виджеты
        int light = -1;            // общая яркость экранов; -1 — менять нечем, элемент не рисуется
        bool hasMic = false;       // микрофона нет — элемент не рисуется
        int micVol = 0;
        bool micMute = false;
        int micLevel = 0;          // живой уровень 0…100
        QString micName;
        bool playerPresent = false;
        bool playing = false;
        bool canPrev = false, canNext = false;
        QString artist, title;
        QPixmap cover;             // обложка 36 px (с учётом dpr)
        QString playerApp;         // источник звука (SourceAppUserModelId или имя exe): по клику на обложку открываем его
        QColor glowA, glowB;       // цвета подсветки из обложки (невалидные — обложки нет)
        qreal glow = 0, amp = 0, phase = 0; // подсветка в такт звуку, амплитуда волны, фаза волны
        qint64 posMs = 0, durMs = 0; // позиция и длина трека; durMs = 0 — плеер позицию не сообщает
        qint64 posStamp = 0;       // когда позиция получена (мс с эпохи): пока играет, досчитываем прошедшее
        qreal posCorr = 0;         // мс: поправка к позиции после опроса, затухает за ~0,4 с (бегунок не прыгает)
        qreal pp = 0;              // значок кнопки: 0 — «играть», 1 — «пауза» (плавный переход)
        qreal trk = 1;             // 0…1: смена трека, 1 — показываем только текущий; пока меньше — плавно уходят prev*
        QPixmap prevCover;
        QString prevArtist, prevTitle;
        QColor prevGlowA, prevGlowB;
        qreal spanEff = -1;        // «показываемый» span плеера при растягивании (плавно доходит до настоящего); -1 — как есть
        int cpu = -1, ram = -1;    // проценты; -1 — пока нет данных
        int gpu = -1;              // -1 — нет данных
        double diskFree = -1, diskTotal = 0; // ГБ, диск C:
        double vramUsed = -1, vramTotal = 0; // ГБ, видеопамять
        int limSession = -1, limWeek = -1;   // Claude
        int gptSession = -1, gptWeek = -1;   // ChatGPT (Codex): первое и второе окно лимита
        int gptSpanA = 5 * 3600, gptSpanB = 7 * 86400; // их длина в секундах: зависит от тарифа; B = 0 — окно одно
        QString ctxDoc, ctxApp;    // «Активное окно»: документ и программа из заголовка; пусто — окна нет
        QPixmap ctxIcon;
        quintptr ctxHwnd = 0;
        bool ctxTop = false;       // окно «поверх всех»
        QList<TrayApp> tray;       // значки трея: сначала видимые (на острове первые span штук), в конце trayFolded свёрнутых; пусто — остров скрыт
        int trayFolded = 0;
        int traySqueeze = 0;       // тесно: столько значков острова временно за стрелкой (считает computeLayout, в настройки не пишется)
        QStringList zones;         // «Время в городах»: записи Cities
        bool notesOk = true;       // «Заметки»: файл прочитался, сколько дел не сделано и первые из них
        int notesOpen = 0;
        QStringList notesTop;
        Energy::Reading energy;    // «Электричество»: ватты сейчас и день по часам
        Energy::Day energyDay;
        Desktops::Info desks;      // виртуальные рабочие столы
        Privacy::Use priv;         // кто сейчас слушает микрофон / смотрит в камеру (пути exe)
        int tempCode = -1;         // WMO weather_code для значка рядом с градусами
        bool tempDay = true;
        QString temp;              // «−4°» из кэша виджета погоды; пусто — не показываем
        int notif = 0;             // уведомлений в центре Windows; 0 — счётчик не рисуется
    };

    struct WinInfo
    {
        QString key, exe, aumid;
    };

    struct Cell
    {
        int item = -1;            // индекс в m_items
        QRect rect;               // сама ячейка внутри острова: в ней рисуется содержимое
        QRect hit;                // зона нажатия: вся плашка острова (у дока — её половина)
        int island = -1;          // индекс в Placement::islands
        int span = -1;            // ширина в ячейках, если её ужали (острова не помещаются в экран); -1 — как у элемента
    };
    struct Island
    {
        QRect rect;               // плашка острова в координатах окна
        int edge = 0;             // группа: 0 — центральный блок, 1 — левый край, 2 — правый край
        bool empty = false;       // на панели нет элементов — пустая плашка-заглушка, чтобы было куда нажать
        int natLeft = 0;          // где остров стоял бы без свободных положений (левый край)
        int lead = -1;            // первый элемент острова (индекс в m_items): у него хранится свободное положение
        int hold = 0;             // место, на котором остров держится сам (якорь), даже если сейчас его оттеснили соседи
        bool pushed = false;      // без якоря и сейчас не на своём месте
    };
    struct PlanGrp                // будущий остров: элементы подряд идущие в списке и слитые
    {
        QList<int> items;         // индексы в m_items
        int edge = 0;             // группа: 0 — центральный блок, 1 — левый край, 2 — правый край
        int w = 0;
    };
    struct AppButton
    {
        int group = -1;           // индекс в State::groups
        QRect rect;
    };
    struct Placement
    {
        QList<Cell> cells;
        QList<AppButton> apps;
        QList<Island> islands;
        int appsCell = -1;
        int top = 0;              // y верха островов в окне (в режиме 2 острова чуть опущены внутри подложки)
        QRect strip;              // режим 2: сплошная подложка на всю ширину окна, пусто — нет
        QRect bar;                // виды 1…4: место сплошной полосы
        // Теснота: всё по центру с полными значками не помещается — уступки по порядку (см. computeLayout)
        bool tight = false;       // док сдвигается от центра, значки у́же и т. п.
        int traySqueeze = 0;      // сколько значков трея убрано за стрелку
        QRect more;               // кнопка «+N» после последнего видимого значка программы
        QList<int> hidden;        // спрятанные за ней программы (индексы в State::groups)
    };
    // Эффект кнопки дока: пружинный масштаб и подъём значка
    struct Fx
    {
        qreal scale = 1, vScale = 0, lift = 0, vLift = 0;
        qint64 jumpT0 = -1;       // начало прыжка (мс по m_clock), -1 — нет
    };
    struct Hov { qreal h = 0, d = 0, f = 0; };           // прогресс подсветки, нажатия и «вспышки» после клика 0…1
    struct PartFx { qreal hov[6] = {}, down[6] = {}, flash[6] = {}; };  // то же у частей «Плеера»: индекс = Hit::part

    // Показываемая (интерполированная) раскладка: рисуем её, а клики считаем по целевой m_layout
    struct ShownIsland
    {
        QString key;
        QRectF rect;
        qreal alpha = 1, scale = 1;
        bool reveal = false;      // остров растёт или сворачивается: содержимое обрезаем по его границе
        bool empty = false;
        int edge = 0;
    };
    struct ShownCell
    {
        TaskbarItem it;
        QRectF rect;
        int island = -1;          // индекс в Shown::islands
        qreal alpha = 1;
    };
    struct ShownApp
    {
        QString key;
        int group = -1;           // индекс в State::groups; -1 — уходящая кнопка, данные в ghost
        AppGroup ghost;
        QRectF rect;
        qreal alpha = 1, scale = 1;
        QList<int> hidden;        // у кнопки «+N»: спрятанные за ней программы
    };
    struct Shown
    {
        QList<ShownIsland> islands;
        QList<ShownCell> cells;   // ячейки одного острова идут подряд
        QList<ShownApp> apps;
        QRectF strip;             // подложка режима 2 (рисуется под островами)
        qreal stripA = 0;         // её прозрачность: плавно появляется и гаснет при смене режима
        QRectF bar;               // виды 1…4: место сплошной полосы (её доля — m_kw.solid)
    };
    // Связь соседних групп: черта между ними или общая плашка
    struct Link
    {
        bool on = false;
        qreal k = 0;
        qreal d = 0;        // на сколько черта отстоит от соседа, с которым она едет
        bool fromA = false; // едет с левым соседом (движется он), иначе с правым
    };
    // Место группы в момент взятия в руку: базовое и показанное (просторная метрика)
    struct DragBase
    {
        int anchor = 0, dx = 0, baseL = 0, wideL = 0, wideW = 0;
    };
    // Движение к цели: from → to, прогресс общий (m_tweenE)
    struct TwIsl
    {
        QRectF from, to;
        qreal a0 = 1, a1 = 1, s0 = 1, s1 = 1;
        bool dead = false, reveal = false, empty = false;
        int edge = 0;
    };
    struct TwCell
    {
        QRectF from, to;
        qreal a0 = 1, a1 = 1;
        bool dead = false;
        TaskbarItem item;
        QString isl;
    };
    struct TwApp
    {
        QRectF from, to;
        qreal a0 = 1, a1 = 1, s0 = 1, s1 = 1;
        bool dead = false;
        int group = -1;
        AppGroup grp;
        QList<int> hidden;        // у «+N»
    };
    struct FxItem
    {
        QString key;
        QRectF rect;
    };
    // Кнопка «Трея» в движении (значок исчез или появился): x от левого края ячейки, прогресс общий (m_tweenE)
    struct TrayTw
    {
        TaskbarTray::Morph m;
        TrayApp ghost;            // ушедший значок: рисуем его, пока гаснет
    };
    // Острова прошлой целевой раскладки: где стояли и из чего состояли (для «держаться за соседа вплотную»)
    struct IslSnap
    {
        QRect rect;
        QStringList ids;          // instanceId элементов острова
        bool pushed = false;      // Island::pushed; rect — на месте Island::hold
    };

    struct Hit
    {
        int item = -1;            // индекс в m_items
        int app = -1;             // индекс кнопки в Placement::apps
        int part = 0;             // у «Плеера»: 1 — назад, 2 — пуск/пауза, 3 — вперёд, 4 — обложка и текст (открыть программу)
        bool operator==(const Hit& o) const { return item == o.item && app == o.app && part == o.part; }
    };

    // Раскладка и рисование
    QList<int> visibleItems(const State& s) const;                                                  // элементы, которым сейчас есть что рисовать
    static QList<PlanGrp> groupPlans(const QList<TaskbarItem>& items, const QList<int>& vis, int mode); // острова: что с чем слито (без ширин)
    // rest — без временных раскрытий (трей, звук, счётчик); pad — отступ внутри групп (0 — базовый для rest, иначе текущий)
    Placement computeLayout(const State& s, int totalW, bool rest = false, int pad = 0) const;
    // Раскладка для показа: покой, поверх него раскрытия (TaskbarFree::expand). Места в m_items от раскрытий не зависят
    Placement openLayout(const State& s, int totalW, const Placement& rest) const;
    Placement shownLayout(const State& s, int totalW) const { return openLayout(s, totalW, computeLayout(s, totalW, true)); }
    static void moveIslands(Placement& pl, const QList<int>& lefts); // переставить острова вместе с ячейками и кнопками
    bool tempOpen() const { return m_trayExpanded || m_sndOpen || clockNotif(m_state) > 0; }
    void relayout();
    // ---- вид панели (Settings::taskbarLook, PanelKind). Места групп хранятся и считаются в базовой метрике (отступ 4), виды 1…4
    // показывают их же с отступом m_pad: группы шире, ближний к доку край на месте, соседи раздвигаются (TaskbarFree::expand)
    int kind() const { return Settings::get().taskbarLook; }
    bool wideKind() const { return kind() != PanelKind::Islands; }
    int islPad() const { return m_pad; }        // отступ содержимого от края острова в нынешней раскладке
    int pickPad(const State& s, int totalW, const Placement& rest, Placement& ref) const; // какой отступ влезает; ref — группы с ним
    Placement placeOver(const Placement& rest, Placement grown, int totalW) const;        // grown — на местах rest
    void enterWideDrag();                       // остров берут в руку: места в m_items — в показанной метрике…
    void leaveWideDrag();                       // …и обратно в базовую
    bool tightenCells(const State& s, int totalW); // ячейки стали уже: подтянуть группы, стоявшие вплотную
    void tightenCellsOnce();
    PanelKind::Weights kindTarget() const;
    // Своя плитка кнопки (Bento): в видах 1…4 в покое её нет, появляется под курсором
    qreal restPlate(const Hov& h) const { return m_kw.isl + (1 - m_kw.isl) * qMin(1.0, qMax(h.h, qMax(h.d, h.f))); }
    QColor glassBody(const QColor& flat) const; // стиль «Стекло»: фон без затемнения; остальные — flat
    QColor surfaceColor() const;                // полоса и плашка: плотный фон в тоне панели
    void syncKind();
    bool stepKind(qreal dtMs, QRegion& dirty);  // dtMs < 0 — сразу в конечное
    QList<int> groupOrder(const Shown& sh) const; // обычные группы слева направо (без временных)
    static QString linkKey(const ShownIsland& a, const ShownIsland& b) { return a.key + QLatin1Char('|') + b.key; }
    qreal linkOf(const ShownIsland& a, const ShownIsland& b) const;
    QList<PanelKind::Slab> slabsOf(const Shown& sh, const QList<int>& ord) const;
    void paintKind(QPainter& p, const State& s, const Shown& sh) const; // всё под группами: полоса, плашки, свет плеера, черты
    void syncMaxed(bool now = false);           // вид 4: есть ли развёрнутое окно на экране панели
    void syncMoveHook();
    // Временные элементы («~event» — остров на 6 с, «~focus» — тень скрытых островов) живут в конце m_items, пока показаны.
    // Обычная раскладка (computeLayout) их не видит, в settings.json они не попадают
    void syncPhantoms();
    int phantomItem(const char* id) const;
    QList<TaskbarItem> realItems() const;       // m_items без временных
    Placement overlayLayout(const Placement& base, int W) const; // поверх обычной раскладки: «Фокус» или временный остров
    // Временные плашки — в одном месте, у часов: только свободное место, никого не двигают. widths — от полной к самой узкой
    // nearDock — снимок и полка: ближе к середине, рядом с доком, а не у края экрана
    bool placeNearClock(Placement& pl, int W, int item, const QList<int>& widths, bool nearDock = false) const;
    bool placeAt(Placement& pl, int W, int item, const QList<int>& widths, int aim) const; // свободное место под x = aim или ближайшее к нему
    void aimShelf(int x);
    void saveShelfPlace();
    void glideShelf(int x, int ms);    // шаг подсказки за мышью; ms — сколько прошло
    int shelfPlace() const;            // куда просится «Полка»: под мышь, на место человека; -1 — у программ
    void pollFileDrag();               // файл потянули в другом окне — «Положить сюда» появляется сразу
    void shelfMove(const QPoint& pos); // вбок — двигаем остров, из панели — вытаскиваем файлы
    bool shelfMoveEnd();
    void waitMove(const QPoint& pos);  // «Ждёт вас» двигают вдоль панели
    bool waitMoveEnd();
    Placement clockLayout(const Placement& base, int W, int item, const QList<int>& widths, bool nearDock = false) const; // нет места нигде — слева от дока, раздвигая
    Placement planLayout(Placement pl, int W) const;
    Placement sideLayout(const Placement& base, int W, int item, int fullW, int compactW) const; // временный остров справа от «Системы»
    // «Полка на панели» и перетаскивание файлов над панелью — TaskbarShelf.cpp
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    bool shelfWanted() const;
    void syncShelf();                          // настройка и слежение за shelf.json
    void reloadShelf();
    void checkShelf();                         // в фоне: есть ли файлы, миниатюры картинок
    void setShelfFiles(const QStringList& files);
    void setShelfOffer(bool on);
    void shelfRelayout(bool was);
    void releaseShelfHold();
    QSize shelfSize(bool compact) const;
    QRect shelfThumbRect(const QRect& cell, int i) const;
    int shelfThumbs(const QRect& cell) const;
    int shelfAt(const QPoint& pos) const;      // миниатюра под точкой; -1 — нет
    QPixmap shelfPixmap(const QString& path) const;
    void paintShelfCell(QPainter& p, const QRectF& r, const QColor& meta) const;
    QString shelfTip() const;
    void openShelf();
    void feedShelf();                          // свежие данные открытому окошку
    void shelfStore(const std::function<bool(const QString&, QStringList*)>& op); // правка shelf.json
    void shelfMenu(const QPoint& pos, int globalX);
    void shelfDrag(const QPoint& pos);
    // «Автообработка» — TaskbarAuto.cpp: бросили файл — рядом с ним появилась копия в выбранном виде
    static void tellOthers();                  // настройки сохранены: пусть перечитают меню и трей
    int autoItemWidth() const;
    void paintAuto(QPainter& p, const QRectF& r, const QColor& meta) const;
    void setAutoOver(bool on);
    bool autoReady() const;
    void autoDrop(const QStringList& files);
    void autoChoices(class QMenu& m);          // «В WAV», «В MP3»…
    void autoMenu(int globalX);
    bool autoDrag();                           // готовый файл тащат прямо с островка
    QString autoTip() const;
    bool dragOver(const QPoint& pos);          // true — здесь можно бросить на полку
    void dragHeld();
    Placement focusLayout(const Placement& base, int W) const;
    int focusHiddenCount(const Placement& base) const;
    Placement renderLayout(const Placement& base, int W) const;  // остров сторожа рендера — вплотную слева от дока
    Placement dockLayout(const Placement& base, int W, int item, int fullW, int compactW) const; // временный остров у дока
    Placement gameLayout(const Placement& base, int W) const;    // поверх игры: от островов остаются звук, плеер и часы
    struct EventInfo;
    static void addPhantomIsland(Placement& pl, int item, int left, int w, int pad);
    void dropOverlays();                        // остров берут в руку: места считаются без временных
    QSize eventSize(bool compact, bool button = true) const { return eventSizeOf(m_evt, compact, button); }
    QSize eventSizeOf(const EventInfo& e, bool compact, bool button = true) const; // ширина ячейки временного острова; button — с «В полку»
    void paintEventCell(QPainter& p, const QRectF& r) const;
    void paintEventBody(QPainter& p, const QRectF& r, const EventInfo& e) const;
    QRectF eventPicRect(const QRectF& cell, const EventInfo& e) const; // миниатюра, образец цвета или значок
    void paintFocusShade(QPainter& p, const State& s, const QRectF& r) const;
    void paintFocusClock(QPainter& p, const State& s, const QRectF& r) const;
    void paintContext(QPainter& p, const State& s, const TaskbarItem& it, const QRectF& r, qreal hov, const PartFx* parts) const;
    static QRectF contextBtn(const QRectF& cell, int part); // 1 — «Поверх всех», 2 — «Закрыть»
    void pollContext();
    void toggleContextTop();
    // Временный остров
    struct EventInfo
    {
        int kind = 0;             // 0 — нет, 1 — снимок экрана, 2 — «Скопировано», 3 — цвет, 4 — наушники, 5 — они разряжаются, 6 — Caps Lock, 7 — громкость, 8 — музыка, 9 — таймер (8 и 9 стоят, пока идут)
        int ms = 0;               // сколько держать; 0 — обычные 6 с
        bool on = false;          // Caps Lock: включён
        QColor color;             // скопированный цвет
        QString device;           // наушники: id устройства вывода
        QString title, sub;
        QPixmap thumb;
        QByteArray png;           // снимок для перетаскивания и открытия; файл пишется только тогда
        QString file, dragFile;   // для просмотра (временный) и для перетаскивания
    };
    void syncClipListener();
    void onClipboard();
    void showEventIsland(const EventInfo& e);
    // Капсула: остров событий, который сам меняет размер под содержимое, а соседи стоят — TaskbarCapsule.cpp
    static bool capsuleIsBase(int kind) { return kind == 8 || kind == 9; }
    bool capsuleOn() const;
    bool capsuleTimers() const;                 // таймер живёт в капсуле, а не в своей подписи
    int capsuleBase() const;                    // что стоит в капсуле, пока нет событий: 0, 8 или 9
    EventInfo capsuleInfo(int kind) const;
    void syncCapsule();
    void capsuleVolume();                       // громкость сменили клавишами или колесом над капсулой
    void capsuleSwap();                         // прошлое содержимое гаснет, новое проявляется
    void capsuleTick();                         // волна музыки
    Placement capsuleLayout(const Placement& base, int W) const; // на свободное место; нет его — без острова
    bool capsulePlaced() const;
    QColor capsuleColor(const EventInfo& e) const;
    void paintCapsuleTint(QPainter& p, const QRectF& r, qreal rad) const;
    void paintCapsuleBody(QPainter& p, const QRectF& r, const EventInfo& e, const QColor& meta) const;
    void showCapsuleCard();                     // места на панели нет — карточка над ней
    void hideCapsuleCard();
    bool capsuleCardHovered() const;
    void eventClick(int part);
    // Текст песни над островком музыки — TaskbarLyrics.cpp
    bool lyricsOn() const;
    QRect musicRect() const;                    // «Плеер» или капсула с музыкой; пусто — музыки на панели не видно
    void syncLyrics();
    void addLyricsMenu(QMenu& sub);
    QPointer<class LyricsPane> m_lyrPane;
    Lyrics::Loader* m_lyrics = nullptr;
    QTimer* m_lyrTimer = nullptr;
    QString timerHost() const;                  // где сейчас стоят таймеры: свой элемент, подпись или капсула
    EventInfo m_capOld;
    qreal m_capT = 1, m_capOldW = 0;
    class QVariantAnimation* m_capAnim = nullptr;
    QTimer* m_capTick = nullptr;
    QPointer<QWidget> m_capCard;
    void checkCaps();                           // нажали Caps Lock — остров на 2 с
    int m_caps = -1;                            // -1 — ещё не смотрели
    void checkPhones();                         // подключили наушники — остров на 4 с
    HeadphoneWatch m_phones;
    // Заряд беспроводных наушников у значка звука
    void syncPhones(const QList<Audio::Device>& outputs); // вывод сменился — прежний заряд не показываем
    void pollPhones();                                    // читает в фоне
    void applyPhones(quint32 serial, int pct);            // ответ; про прежнее устройство — мимо
    void setPhones(int pct);
    int phoneSlotW() const;                               // место под «100%»: постоянное, соседи не прыгают
    int soundBaseW(const State& s, int span) const;       // значок звука вместе с зарядом наушников
    QTimer* m_btTimer = nullptr;
    Audio::Device m_btOut;                                // вывод по умолчанию, если он Bluetooth
    quint32 m_btSerial = 0;
    bool m_btBusy = false;
    LowPhonesWatch m_phonesLow;
    void hideEventIsland(bool animate = true, bool force = false); // force — убрать и музыку с таймером
    bool dragEvent(const QPoint& pos);          // потащили снимок в другую программу
    QString eventFile(bool drag);               // PNG: для просмотра — временный, для перетаскивания — в «Изображениях»
    void expireShot(const QString& file);
    ClipEvent::ShotFiles m_shots;               // временные удаляются через 10 минут и при выходе
    // Прогресс и бейджи программ (TaskList)
    static void applyTasks(QList<AppGroup>& groups, const QHash<quintptr, TaskList::Button>& all, bool progress, bool badges);
    void onTasksChanged();
    QRect progressRect(const ShownApp& a) const; // полоса под значком — для перерисовки только её
    bool updateProgress();                      // перерисовать полосы; true — есть движущийся (неопределённый) прогресс
    void syncProgressTimer();
    void paintProgress(QPainter& p, const AppGroup& g, const QRectF& cell) const;
    QRectF appLineRect(const QRectF& cell) const;            // дорожка под значком: прогресс или громкость
    void paintMuteMark(QPainter& p, const QRectF& icon, qreal k) const; // 14 px справа сверху: программа без звука
    // Громкость программы колесом по её значку (AppAudio)
    static AppAudio::App audioApp(const AppGroup& g);
    QList<AppAudio::App> audioApps() const;
    AppAudio::Level linkVolume(const AppGroup& g, bool fresh); // найти звук программы; fresh — не брать найденное раньше
    bool wheelApp(int app, int dy, bool fine);               // false — у программы нет звука
    // То же для программы не из дока (плеер); tipAt — где показать уровень, если не у её значка
    bool wheelGroup(const AppGroup& g, int dy, bool fine, const QRect& tipAt = {});
    // Программа, которая сейчас играет: группа дока или, если её там нет, группа из одного источника звука
    AppGroup playerGroup() const;
    static int playerGroupIndex(const QList<AppGroup>& groups, const QString& app);
    bool toggleAppMute(const AppGroup& g);                   // false — у программы нет звука
    void applyAppMute(const AppGroup& g, bool on);
    void showAppLevel(const AppGroup& g, int pct, bool muted, const QString& name = {}, const QRect& tipAt = {}); // name — чей уровень, если не самой программы
    void hideAppLevel();
    QString appSoundName(const AppGroup& g) const;
    static QString appLevelText(const QString& name, int pct, bool muted);
    void pollAppMute();
    void updateApp(const QString& key);
    QPixmap badgedIcon(const AppGroup& g, const QPixmap& icon) const; // значок с вырезом под бейдж и самим бейджем, поле BadgePad со всех сторон
    static QString progressText(const TaskList::Progress& pr);
    // Счётчик уведомлений у часов
    static int notifyWidth(int n, const QFont& f);
    int notifyWidth(int n) const { return notifyWidth(n, numFont(11)); }
    void paintNotify(QPainter& p, const State& s, const QRectF& cell, qreal base) const;
    int notifyCellW(int n) const;
    void setNotifyCount(int n);
    void pollNotify();
    // Сторож рендера
    struct RenderBtn { int part = 0; QRectF rect; }; // part: 1 — сон после рендера, 2 — папка, 3 — убрать, 4 — отменить сон
    std::pair<QString, QString> renderTexts() const;
    int renderTextWidth() const;
    QSize renderSize(bool compact) const;
    QList<RenderBtn> renderButtons(const QRectF& cell) const;
    void paintRender(QPainter& p, const QRectF& r) const;
    qint64 renderNow() const;
    void pollRender();
    void applyRender(RenderWatch::Snap s, qint64 now, bool fullscreen); // разобрать опрос: без убранных рендеров
    void renderTick();
    void syncRenderIsland();
    void renderClick(int part);
    void showProgram(const QString& exe);       // открытое окно программы — вперёд; закрытую не запускаем
    // Острова под программу и «Следующая встреча» — TaskbarContext.cpp
    static QString ctxKeyOf(const QString& exe, const QString& aumid);
    static quintptr ctxFront(quintptr front, bool listed, bool desktop, quintptr prev);
    static void micGlyph(QPainter& p, const QPointF& c, const QColor& color, const QColor& bg, bool muted);
    QStringList ctxWanted() const;              // какие острова программы стоят сейчас
    QStringList contextIslands() const;         // они и встреча
    Placement contextLayout(Placement pl, int W) const;
    bool ctxVramWanted() const;
    void syncStats();
    void syncContextApp();
    void readContextApp();
    void pollContextApp();
    int ctxWidth() const;
    std::pair<QString, QString> ctxTexts(int bit) const;
    QSize ctxSize(const QString& id, bool compact) const;
    void paintCtx(QPainter& p, const QString& id, const QRectF& r, const QColor& meta, const QColor& bg) const;
    QString ctxTip(const QString& id) const;
    void ctxClick(const QString& id, int globalX);
    void setCtxBit(const QString& key, int bit, bool on);
    void fillCtxMenu(PanelMenu& m, const QString& key, const QString& exe);
    void ctxMenu(const QString& id, int globalX);
    bool meetWanted() const;
    void syncMeetService();
    void loadMeetings();
    void tickMeeting();
    void dropMeeting();
    void meetClick();
    QString meetTip() const;
    QSize meetSize(bool compact) const;
    void paintMeet(QPainter& p, const QRectF& r, const QColor& meta) const;
    // Плашка дела, которое что-то открывает (PlanPlate.h); одна на дело
    struct PlanBox
    {
        enum Kind { Warn, Opened, NoFile, NoApp, Refused, Held }; // Held — был полный экран, не открывали
        Plans::Due due;
        Kind kind = Opened;
        bool soon = false;                     // Warn: осталось меньше минуты
        bool shown = false;                    // на экране: не больше трёх и не поверх игры
        QPixmap icon;
        QPointer<PlanPlate> win;               // окно — только у настоящей панели
    };
    // Напоминания из календаря — TaskbarPlan.cpp. Следит и звонит только настоящая панель
    bool planWanted() const;
    void planTimers();
    void planArm(int retry = 0);
    QList<Plans::Due> planDesk(const QDateTime& now); // дела без времени, когда человек сел за компьютер
    void planSync();
    void planWake();
    void planTick(const QDateTime& now);
    void planSignal(QList<Plans::Due> due);     // пришли сигналы: островок, список, звук
    // Дела с target — плашка вместо островка
    void planWarn(const QList<Plans::Due>& due, const QDateTime& now); // за минуту до срока
    PlanBox::Kind planLaunch(const Plans::Due& d); // открыть; чем кончилось
    bool planBusy() const;                      // игра или показ на весь экран: ничего не открывать и не показывать
    static bool planScreenBusy();               // TaskbarWindow.cpp: настоящее окно на весь экран хоть на одном мониторе
    int planBoxFind(const QString& id) const;
    void planBoxPut(PlanBox box);
    void planBoxDrop(int i);
    void planBoxSync();                         // показать, расставить, убрать
    void planBoxClick(const QString& id, bool primary, const QDateTime& now);
    void planPick(const QString& id);           // «Указать»: новый файл вместо пропавшего
    QPixmap planIcon(const Plans::Target& t) const;
    PlanPlate::View planBoxView(const PlanBox& b) const;
    PlanPlate::Fonts planFonts() const;
    void planShow();
    void planExpire(bool force);
    void planDone(const Plans::Due& d);
    void planSnooze(const Plans::Due& d, const QDateTime& now);
    void planReconcile();
    PanelWait::Item planItem(const Plans::Due& d) const;
    QList<PanelWait::Item> planRows() const;
    void planCatch(const QString& key);
    void planRemove(const QString& key);
    void planForget();
    const Plans::Due* planFind(const QString& key) const;
    void planSave();
    void planRestore();
    QSize planSize(int mode, bool count = true, bool narrow = false) const; // count — с «1 из 3»; narrow — время под текстом
    QList<RenderBtn> planButtons(const QRectF& cell) const;
    void paintPlan(QPainter& p, const QRectF& r, const QColor& meta) const;
    QString planTip() const;
    void planCalendar();
    bool remindWindow(quintptr w, const QString& title, const QDateTime& at); // «Напомнить про окно»: дело календаря с названием окна
    quintptr planWindow(const QString& id) const; // окно дела, если оно ещё открыто; иначе 0
    void planOpenWindow(const QString& id);       // окно вперёд, а если его закрыли — календарь
    void planClick(int part);
    // Как напоминание привлекает внимание (Settings::taskbarAttention)
    void planDrop();                            // капля из часов в островок
    QPointF planTarget() const;                 // где островок; {} — его нет в раскладке
    void planAnim();                            // пустить или остановить таймер мигания и пульса
    void planAnimStep();
    qint64 planGlowLimit() const;
    qreal planGlow() const;                     // свет по подложке островка, 0…1
    qreal planPulse() const;                    // пульс точки «Ждёт вас», 0…1
    bool planUnseen() const;                    // в списке есть дело, которого не видели
    void planSee();                             // список открыт: всё в нём увидено
    struct PlanPop { qreal alpha = 1, sx = 1, sy = 1; bool done = true; };
    PlanPop planPop() const;                    // островок появляется после капли
    // «Палитра» и «Вернуться к делу» — TaskbarWork.cpp
    bool paletteWanted() const;
    bool returnWanted() const;
    QRect islandOf(const char* id) const;       // островок на экране (глобальные координаты); пусто — его нет
    void raiseWindow(quintptr w);
    void syncWorkServices();
    void setPaletteOn(bool on);
    void savePalette();
    bool addPaletteColor(const QColor& c);      // true — цвет в палитре новый
    void dropPaletteColor(const QColor& c);     // пустой цвет — все
    void feedPalette();
    QList<QColor> paletteStrip() const;
    QSize paletteSize(bool compact) const;
    void paintPalette(QPainter& p, const QRectF& r, const QColor& meta) const;
    void openPalette();
    void workMenu(bool palette, int globalX);
    // Своё меню временных островов («Снимок», «Скопировано», рендер, загрузка, «Ждёт вас»); TaskbarWait.cpp
    static bool hasTempMenu(const QString& id);
    void fillTempMenu(PanelMenu& m, const QString& id);
    void tempMenu(const QString& id, int globalX);
    void dropRender();                          // «Убрать»: и идущий рендер тоже; сон после него снимается
    void hideLoads();                           // «Убрать» идущие загрузки
    void clearWait();                           // «Очистить всё»: только список
    QString tempTip(const Hit& h) const;        // подсказка временного острова в узком виде; пусто — не нужна
    QString m_menuFor;                          // остров с открытым меню: пока оно открыто, не уходит
    QList<RenderWatch::Job> m_renderRunning, m_renderHidden;
    QSet<quint64> m_loadHidden;
    void sampleWork();
    void syncReturn();
    QSize returnSize(bool compact) const;
    void paintReturn(QPainter& p, const QRectF& r, const QColor& meta) const;
    void returnClick();
    // «Ждёт вас», остров загрузки и живая кромка — TaskbarWait.cpp
    bool overlaysAllowed() const { return !m_wait.hold && !focusHiding() && !m_fullscreen && !m_gameShow && !m_gameLatch; }
    bool loadWanted() const;
    bool waitWanted() const;
    bool edgeLabelWanted() const;
    void syncWaitServices();                    // настройки и слежение за папками
    void scanLoads();
    void setLoad(const Downloads::View& v, int pct);
    void finishLoad(const Downloads::Finish& f);
    void dropLoad(bool toWait);                 // остров «готово» убрать: в «Ждёт вас» или совсем
    int browserPercent() const;                 // прогресс кнопки браузера, если он один; -1 — нет
    std::pair<QString, QString> loadTexts() const;
    QString loadTip() const;
    QSize loadSize(bool compact) const;
    QList<RenderBtn> loadButtons(const QRectF& cell) const; // part: 2 — папка, 3 — убрать
    void paintLoad(QPainter& p, const QRectF& r, const QColor& meta, const QColor& ink) const;
    void loadClick(int part);
    void loadDrag();
    bool dragFile(const QString& path, const QPixmap& pm); // true — программа файл приняла
    void waitRelayout(bool appear);             // appear — остров появляется или меняется, а не уходит
    void addWait(const PanelWait::Item& it);
    void removeWait(const PanelWait::Item& it);
    void syncWait();                            // пересобрать список: Claude и закончившееся
    void renderToWait();                        // «Рендер готов» через WaitAfterMs уходит в «Ждёт вас»
    void openWait();
    void openWaitItem(const PanelWait::Item& it);
    QPixmap waitIcon(const PanelWait::Item& it);
    QSize waitSize(bool compact) const;
    void paintWait(QPainter& p, const QRectF& r, const QColor& meta) const;
    void releaseWaitHold();
    void readTimerFile();
    void finishTimers();
    void timerToWait(const TimerFile::Run& r, const QRectF& from = {}, int textDx = 0);
    QRectF shownRect(const char* id) const;
    void flyToWait(const QRectF& from, const PanelWait::Item& it, bool lit);
    QPointF waitTarget() const;
    void flyStep();
    // Капля между любыми местами панели. Лететь нельзя (нет движения, полный экран, пустое начало) — landed сразу
    struct Hop
    {
        QRectF from;                           // в координатах панели
        QString to;                            // widgetId островка: он же ловит (качнётся и брызнет)
        std::function<QPointF()> aim;          // точка внутри островка; нет — его середина
        QColor color;                          // недействительный — как у контролов
        int fold = 160, ms = 500;              // сворачивание и весь путь
        qreal arc = 9;
        std::function<void()> landed;
        qint64 at = 0;
        bool rare = false;                     // само по себе, не человек: не чаще одной в 2 с на адресата
    };
    struct Caught { QPointF at; QColor color; qint64 ms = 0; };
    void fly(Hop h);
    void startFly();
    QPointF hopAim(const Hop& h) const;
    qreal kickOf(const QString& widgetId) const;
    qreal waitKick() const;
    void paintFlights(QPainter& p) const;
    QRectF spot(const QString& widgetId) const; // ячейка на экране, а пока раскрывается — где встанет
    // Самопроверки полётов: панель 2560 px с включённым движением; вызвать результат — всё вернуть
    std::function<void()> stageFlights(const QList<TaskbarItem>& items);
    int landHops();                             // долетают все сразу; сколько раз вызвано landed
    void flyColor(const QColor& c);             // взятый цвет — в палитру
    QRectF appSpot(int group) const;            // значок программы в доке; пусто — его там нет
    QRectF claudeSpot() const;                  // значок Claude или островок его лимитов
    void waitLanded(int n);                     // капли от Claude долетели: число на «Ждёт вас» растёт
    void flySnooze(const QRectF& from, const QDateTime& at); // отложенное напоминание — в часы
    QString m_snoozeText;                       // «в 15:10» под временем вместо даты
    int m_snoozeSerial = 0;
    QRectF browserSpot() const;                 // значок браузера, который качает; пусто — неизвестен или не на панели
    void flyLoad();                             // началась загрузка
    // Перекат цифр: рисует text в r; value — само число (по нему направление)
    struct Rolling { RollText text; QRect area; bool busy = false; }; // area — что перерисовывать, пока крутится
    mutable QHash<QString, Rolling> m_rolls;
    mutable QTimer* m_rollTick = nullptr;
    bool m_stillDigits = false;                 // рисуем образец для каталога: цифры на панели не трогаем
    void drawRoll(QPainter& p, const QString& key, const QString& text, qint64 value, const QRectF& r, int align) const;
    void rollStep();
    void waitAgain(const PanelWait::Item& it);  // «Ещё 5 мин» из списка «Ждёт вас»
    QRectF timerSpot(const QString& key) const; // где на панели этот таймер; пусто — не виден
    void flyMore(const QRectF& from, const QSet<QString>& before); // капля к таймеру, которого не было в before
    // Брошенный на полку файл: миниатюра из-под руки уменьшается и встаёт на место, без капли
    struct ShelfIn { QString path; QPointF from; qint64 at = 0; };
    static constexpr int ShelfInMs = 420, ShelfInBig = 88;
    QList<ShelfIn> m_shelfIn;
    void shelfDrop(const QStringList& files, const QPointF& at, const QString& store);
    void flyFiles(const QStringList& files, const QPointF& from);
    QRectF shelfInRect(const ShelfIn& f, qint64 now) const; // где миниатюра сейчас; пусто — лететь некуда
    void paintShelfIn(QPainter& p) const;
    bool shelfAway(const QString& path) const;  // ещё летит: в островке её пока нет
    // Кнопка «в полку» у островка снимка
    static constexpr int EventBtn = 28;
    static constexpr int OpenFirstMs = 280;     // островок сначала раскрывается, потом к нему летит капля
    int eventBtnW() const;
    QString m_shelfComing;                      // снимок ещё летит на полку
    QList<RenderBtn> eventButtons(const QRectF& cell) const { return eventButtonsOf(cell, m_evt); }
    QList<RenderBtn> eventButtonsOf(const QRectF& cell, const EventInfo& e) const; // part: 1 — «в полку»
    void shotToShelf(const QString& file, const QString& store);
    void flyShot(const QRectF& from, const QString& path);
    void dismissTimer(const QString& key);
    void timerAct(const QString& key, TimerFile::Act act);
    // Таймеры стоят либо в своём островке «Таймер» (справа от значка-часов), либо временной подписью ~edge
    bool isTimers(int item) const;
    QRectF timerArea(int item, const QRectF& cell) const; // где в ячейке сами таймеры; пусто — их нет
    int timerItemWidth(bool compact) const;
    // Островки «Время в городах» и «Заметки» (TaskbarExtras.cpp)
    struct ZoneCol
    {
        QString time, day, name; // day — день недели, если там уже завтра или ещё вчера
        int w;
    };
    QList<ZoneCol> zoneCols(const State& s) const;
    static void paintZoneTime(QPainter& p, const ZoneCol& c, const QFont& timeFont, const QFont& dayFont, qreal mid, qreal y);
    static constexpr int ZoneDayGap = 5;
    static constexpr int ClockSep = 21; // в часах: черта и воздух по 10 px перед каждым городом
    QList<QRectF> clockCityRects(int* item = nullptr) const;
    int clockCityAt(const QPoint& pos) const;
    bool cityPull(const QPoint& pos);
    bool cityDrop();
    void editZones(const std::function<void(QStringList&)>& edit);
    void moveZone(const QString& entry, int by);
    int m_city = -1; // город в часах, который держат мышью
    bool m_cityMoved = false;
    QStringList m_cityOrder; // порядок городов до перестановки: ушли с них — вернуть и нести островок
    // Ряд программ (TaskbarRow.cpp): перестановка значков мышью и закрепление брошенного ярлыка
    struct AppDrag
    {
        QString key;                  // программа в руке; пусто — не тянем
        qreal x = 0;                  // левый край значка в руке
        int grab = 0;                 // где взялись: от левого края значка до курсора
        QStringList pins, row, keys;  // как было — для Esc и потери захвата
    };
    bool appPull(const QPoint& pos);  // true — движение занято перестановкой
    bool appDrop();                   // true — значок переставляли, это не щелчок
    void appDragCancel();             // всё как было
    void appDragEnd();
    void holdShownApp();              // следующее движение значка начнётся оттуда, где он сейчас в руке
    void liftApp(Shown& sh) const;    // значок в руке: под курсором и поверх соседей
    void applyRow(QList<AppGroup>& all); // порядок после перестановки и щель под бросок
    // Порядок программ переживает перезапуск панели (выключили и включили, обновление): taskbar-row.json рядом с настройками
    static QString rowFile();
    void loadRow();
    void saveRow();                  // пишет, только когда порядок сменился
    void putGap(QList<AppGroup>& all) const;
    void setDropGap(int at);          // щель в ряду перед программой at; -1 — нет
    int dropSlot(const QPoint& pos) const; // куда встанет брошенный ярлык; -1 — мимо ряда или не ярлык
    void pinFiles(const QStringList& files, int at); // ярлыки и .exe — закрепить перед программой at
    void pinFromRow(const QString& path, const QString& key); // «Закрепить» из меню: в переставленном ряду — на месте
    bool editPins(const std::function<void(QStringList&)>& edit);
    AppDrag m_appDrag;
    QString m_appPress;               // ключ программы, на значке которой нажали левую кнопку
    QString m_clickedApp;             // режим снимка и самопроверки: по какой программе «щёлкнули» (ничего не запускаем)
    bool m_appSpent = false;          // перетаскивание отменили, а кнопку ещё держат
    int m_dropAt = -1;                // щель под брошенный ярлык; -1 — нет
    QStringList m_pinFiles;           // ярлыки и .exe, которые сейчас тащат над панелью
    int m_prevDragApp = -1, m_prevDragX = 0, m_prevGapX = -1; // только для снимков
    void paintClockZones(QPainter& p, const State& s, const QRectF& r) const;
    int clockZonesW(const State& s) const;                       // города в самих часах; 0 — нет
    static int clockOwnW(int span);
    qreal clockBaseW(const State& s, int span, qreal cellW) const;
    int zonesWidth(const State& s, int maxCities = 4) const; // в тесноте показываются первые maxCities
    static QString zoneLine(const QString& entry, const QDateTime& now); // строка подсказки: дата и разница с местным
    QString zonesTip() const;
    void zonesClick(int item);
    void removeZone(const QString& entry);
    void addZoneItems(PanelMenu& m, int city = -1);
    void paintZones(QPainter& p, const State& s, const QRectF& r) const;
    void paintNotes(QPainter& p, const State& s, const QRectF& r, int span) const;
    static void takeNotes(State& s, const Notes::Data& d);
    void pollNotes();
    void syncNotes();
    QString notesTip() const;
    void openNotes(int item, bool focusNew);
    void addNotesItems(PanelMenu& m, int item);
    Notes::Watcher* m_notesWatch = nullptr;
    void paintEnergy(QPainter& p, const State& s, const QRectF& r) const;
    void syncEnergy();
    void tickEnergy();
    QTimer* m_energyTimer = nullptr;
    void paintTimerItem(QPainter& p, const QRectF& r, qreal hov, qreal down, qreal flash, const QColor& meta) const;
    void openTimers(int item, const QString& tune = {}); // tune — сразу раскрыть правку этого таймера
    void feedTimers();                           // свежие данные открытому окошку
    void timerStart(const QString& name, qint64 ms, int color = -1);
    void timerAgain(const TimerFile::Run& run);  // ещё 5 минут закончившемуся
    bool timerPull(const QPoint& pos);           // протягивают от часов; true — жест наш
    void timerPullEnd(bool apply);
    void paintPull(QPainter& p) const;
    void timerToggle(int part);                  // part — номер подписи с единицы
    void timerMenu(int part, int globalX, int item = -1);
    void timerReload();                          // не ждём, пока сработает слежение за папкой
    QString timerTip(int part) const;
    int edgeCellWidth(const TimerFile::Run& run, bool compact) const;
    int edgeNearest() const; // какой таймер кончится раньше всех: в тесноте имя остаётся только у него
    QList<QRectF> edgeCells(const QRectF& r) const;
    void syncEdge();
    qint64 waitNow() const { return m_preview && m_wait.prevNow > 0 ? m_wait.prevNow : QDateTime::currentMSecsSinceEpoch(); }
    void updateEdge();
    void updateEdgeTips(qint64 now);
    bool hovered(const char* id) const;
    QSize edgeLabelSize(bool compact) const;
    void paintEdge(QPainter& p, const QRectF& r, const QRect& dirty) const;
    void paintEdgeLabel(QPainter& p, const QRectF& r, const QColor& meta) const;
    // Claude Code: состояния сессий
    bool isClaude(const AppGroup& g) const;
    bool claudeIs(ClaudeSessions::What w) const { return !m_claude.isEmpty() && std::any_of(m_claude.cbegin(), m_claude.cend(), [w](const ClaudeSessions::Session& s) { return s.what == w; }); }
    bool claudeBusy(const AppGroup& g) const { return g.prog.prog == TaskList::Prog::None && isClaude(g) && claudeIs(ClaudeSessions::What::Working); }
    void paintClaudeDot(QPainter& p, const QPointF& c, qreal k) const;
    void pollClaude();
    void applyClaude(const QList<ClaudeSessions::Session>& list);
    void openClaude();
    bool overClaudeLimits(const Hit& h) const;
    // Панель поверх игры
    static QList<TaskbarItem> itemsFromSettings(const Settings& s); // состав этой панели
    static bool ownItems();                      // состав и места меняются здесь (повтор основной и «только Пуск» их лишь показывают)
    QList<quintptr> m_seen;                      // все окна, до отбора по монитору
    size_t m_seenSum = 0;                        // на каких они мониторах
    quintptr m_monitor = 0;                      // монитор, на который панель поставлена (вторая панель)
    bool panelBelow() const { return GameBar::below(m_fullscreen, m_menuOpen, m_gameLatch, Settings::get().taskbarGameBar); }
    void setFullscreen(bool on);
    void forgetFolded();                        // в группу зашли сами — свёрнутое цифрой больше не помним
    void setGameShow(bool on);
    void gameRecheck();                         // меню закрыли: вернулась ли игра на весь экран
    // «Фокус»: только в памяти, до конца срока или повторного действия
    bool focusOn() const { return m_focusEnd > 0; }
    bool focusHiding() const { return focusOn() && !m_focusPeek; }
    qint64 focusLeftMs() const;
    void setFocus(int minutes);                 // 0 — выйти
    void toggleFocusMode();                  // средний щелчок по часам: включили — «Вернуть» на случай случайного
    void focusPeek();                           // показать скрытое на 5 с
    void focusTick();
    void addFocusItems(PanelMenu& m);
    void overlayRelayout(bool out);             // relayout, в котором острова появляются или уходят без перелёта, не дольше 200 мс
    // Стопки групп меню
    void loadStacks();                          // перечитать items.json, если он изменился
    void openStack(const AppGroup& g);
    QList<IslSnap> islSnap(const Placement& pl) const;
    // Острова, стоявшие вплотную к соседу в прошлой раскладке, едут за ним (TaskbarFree::follow): правит якоря в m_items; true — правил
    bool followNeighbors(const QList<IslSnap>& before, int beforeW, const Placement& now, int totalW = 0);
    void saveItemsSoon(int ms);         // записать m_items с задержкой (ползунок, сдвиг за соседом); до записи reloadSettings их не затирает
    bool retargetTray(bool animate, qreal eNow); // кнопки «Трея»: общие едут, ушедшие гаснут, новые проявляются; true — цели сменились
    // Плавные сдвиги, подсветка и эффекты дока
    bool canAnimate() const;
    QString islandKeyAt(const Placement& pl, int i) const;
    Shown staticShown(const Placement& pl, const State& s) const;
    QList<FxItem> fxItems(const Shown& sh, const State& s) const;
    void retarget();                    // m_layout изменилась: задать цели движения
    void rebuildShown(qreal e);         // m_shown на прогрессе e (0…1, уже со сглаживанием)
    void finishTween();
    void ensureAnim();
    void animTick();
    void snapAnim();                    // анимировать нельзя (окно скрыто, снимок, анимации выключены): всё сразу в конечное
    bool stepFx(qreal dtMs, QRegion& dirty, bool instant);
    void syncHover();                   // пересчитать, какие кнопки подсвечены и нажаты
    void startJump(const QString& key);
    void fxMouse(const QPoint& pos, const Hit& h);
    QRect areaOfKey(const QString& key) const;
    QRect paintRect(const QRectF& r) const;
    QRect dockRect() const;             // целевой остров дока (где «Пуск»/программы), пусто — нет
    int fxPadNow() const;               // запас окна сверху под увеличенные значки
    void paintPanel(QPainter& p, const State& s, const Shown& sh, bool live, const QRect& dirty = QRect()) const;
    void paintApps(QPainter& p, const State& s, const Shown& sh, int island) const;
    void paintBackdrop(QPainter& p, const Shown& sh, const QColor& fill, const QRect& dirty) const; // подложка режима 2
    void paintCell(QPainter& p, const State& s, const TaskbarItem& it, const QRectF& r, qreal hov, qreal down, bool dragged,
                   const PartFx* parts = nullptr, const Fx* fx = nullptr, qreal flash = 0) const;
    void paintMic(QPainter& p, const State& s, const QRectF& r, int span) const;
    void paintPlayer(QPainter& p, const State& s, const QRectF& r, int span, const PartFx* parts) const;
    void paintPlayerGlow(QPainter& p, const State& s, const QRectF& island, bool soft = false) const; // фон и свечение острова плеера; soft — без краёв острова
    static void playerColors(const State& s, QColor& a, QColor& b);                 // цвета плеера и его света: из обложки или нейтральные
    void paintMeter(QPainter& p, const State& s, const QRectF& r, int span, const QString& id) const; // cpu, ram, gpu, vram, storage
    void paintLimits(QPainter& p, const State& s, const QRectF& r, int span, bool chatgpt) const;
    // «Монитор» (sysmon) и «Лимиты ИИ» (ailimits): части по маскам Settings::sysmonMetrics / limitsServices, подсветка — по частям
    void paintMulti(QPainter& p, const State& s, const TaskbarItem& it, const QRectF& r, const PartFx* parts) const;
    void paintSep(QPainter& p, qreal leftRight, qreal cy) const;   // разделитель между элементами острова
    void paintTray(QPainter& p, const State& s, const TaskbarItem& it, const QRectF& r) const;
    State demoState() const;
    Hit hitAt(const QPoint& pos) const;
    QRect hitRect(const Hit& h) const;
    QRect partRect(const Hit& h) const;
    int menuAnchorX(const Hit& h) const;   // зона подсказки: у «Плеера» — отдельная кнопка или обложка
    void showTip(const QString& text, const QRect& part);
    void hideTip();
    void guardRelease();                       // кнопку отпустили, а окно об этом не узнало: перенос не должен зависнуть
    QString tipFor(const Hit& h) const;
    bool hasWidget(const QString& widgetId) const;
    int gripAt(const QPoint& pos, bool* tail = nullptr) const; // индекс элемента, у чьей кромки растяжения курсор; -1 — нет
    int neighborItem(int item, int dir) const;  // соседний видимый элемент той же группы слева (dir < 0) или справа; -1 — нет
    bool sameIsland(int a, int b) const;        // оба элемента сейчас в одном острове
    void setJoin(const QString& instanceId, int join, const QString& alsoId = QString()); // выставить слияние и сохранить

    // Опрос системы
    void scheduleScan();
    void scanWindows();
    void refreshForeground();
    QPixmap iconFor(const AppGroup& g);
    void pollAll();
    void pollLang();
    void pollNet();
    void pollNetRate();         // скорость — только пока её показывает широкий остров или подсказка
    SysControl::NetMeter m_netMeter;
    void pollSound();
    void pollBattery();
    void pollMic();
    void pollDesks();                   // рабочие столы: чтение фоном, пока «Рабочие столы» на панели
    void goDesk(int to);                // перейти на стол (номер с 0)
    void pollPrivacy();
    bool m_tempBusy = false;
    qint64 m_tempNext = 0;
    void refreshWeather(bool now);
    void pollTemp();
    QString privacyTip() const;         // «Микрофон использует: Discord»; пусто — никто
    void paintDesks(QPainter& p, const State& s, const QString& id, const QRectF& r) const;
    void paintPrivacyMark(QPainter& p, const State& s, const QPointF& at, bool onMic) const;
    bool placeClockNear(QList<TaskbarItem>& items, const Placement& pl, int w) const; // одинокие часы — к правой группе; false — не тот случай
    void moveClockOnce();
    void publishStart();                // центр «Пуска» — свойством окна: меню открывается на его оси
    void instantTip(const Hit& h);      // подпись без задержки над островом
    void maybeSoundHint(const Hit& h);  // подсказка первого раза
    void showSoundHint();
    void pollLimits();
    void pollTray();                    // перечитать значки трея; не чаще раза в 4 с, пока на панели есть «Трей»
    QList<quintptr> trayWindows(const TrayApp& a) const; // видимые окна приложения среди окон панели
    void openTrayApp(const TrayApp& a); // окно вперёд (или свернуть, если уже впереди), иначе запуск
    bool nativeTrayClick(const TrayApp& a, bool right); // родной значок (TrayHost): клик уходит приложению; false — не вышло
    void syncTrayHost();                // запустить или остановить TrayHost по настройке и наличию «Трея»
    QRect physRect(const QRect& r) const; // прямоугольник окна панели -> физические пиксели экрана
    void trayIconMenu(const TrayApp& a, int anchorX, PanelMenu& m, bool unavailable = false);
    bool probeNativeRightClick(const TrayApp& a, bool rebroadcast); // значок реестра: клич TaskbarCreated, ждать родной значок ≤ 500 мс, клик ему
    void logRegistryTray(const QList<TrayApp>& now);                // диагностика режима реестра в menu.log
    static QList<TaskbarTray::Slot> traySlotsFor(const State& s, const TaskbarItem& it, bool expanded, int squeeze = -1); // -1 — из s
    static int trayBehind(const State& s, const TaskbarItem& it); // сколько значков сейчас за стрелкой
    // «+N»: программы, которым не хватило места
    void openMore();
    void paintMore(QPainter& p, const State& s, const ShownApp& a) const;
    bool appAttention(const AppGroup& g) const;
    QRect appRect(const QString& key) const;       // значок программы в окне; спрятанной — «+N»
    QString appName(const AppGroup& g) const;
    QPixmap appFace(const AppGroup& g) const;
    QList<AppFace> hiddenApps(const State& s, const QList<int>& hidden) const;
    void newInstance(const AppGroup& g);
    void middleApp(const AppGroup& g);  // средний клик по значку: новое окно или закрыть — по настройке
    void previewWindows(const AppGroup& g, const QRect& local);
    bool m_previewMore = false;                    // превью открыто из «+N»
    void openTrayBox(int item);          // спрятанные значки — в окошке у стрелки (Settings::taskbarTrayOpen)
    void feedTrayBox();                 // значки сменились — окошко тоже
    bool trayRight(const TrayApp& a, int anchorX, PanelMenu& m); // правый щелчок по значку: true — своё меню открыла программа, иначе m заполнено нашим
    QPointer<class TrayFlyout> m_trayBox;
    QString m_trayBoxOf;                // остров, у которого открыто окошко
    bool trayHasBehind() const;
    void setTrayExpanded(bool on);      // раскрыть или свернуть свёрнутые значки (плавно, через relayout)
    void trayHoverTrack(const Hit& h);  // раскрытый остров сворачивается сам, когда курсор ушёл
    void setTrayFolded(const TrayApp& a, bool fold);  // «Свернуть значок» / «Показывать на панели»
    void foldAllTray(bool fold);
    void setTrayGone(const TrayApp& a, bool gone);   // «Скрыть полностью» / вернуть: значок нигде в панели не показывается
    void setTrayStateKey(const QString& key, const QString& name, Settings::TrayState st);
    void trayGoneMenu(PanelMenu& m);                      // подменю «Скрытые полностью…» (если такие есть)
    void tickMeter();
    void tickStats();
    void applyMedia(const Media::State& ms);
    void openAppById(const QString& app); // окно программы по AUMID/exe: вперёд (или свернуть, если уже впереди), иначе запуск
    void openPlayerApp() { openAppById(m_state.playerApp); }               // клик по обложке: развернуть окно источника звука или запустить его
    void syncGlowTimer();               // таймер подсветки нужен, только пока что-то играет и остров виден
    void hidePlayer();                  // плеера нет дольше задержки: остров плавно сворачивается, последнее состояние уходит в ghost
    bool stepPlayerFx(qreal dtMs, QRegion& dirty); // кроссфейд трека, значок ⏯, плавный span; true — ещё идёт
    void snapPlayerFx();                // анимировать нельзя: всё сразу в конечное
    void syncPlayerFx();                // после новых данных: запустить таймер анимаций или сразу в конечное
    QRect playerArea() const;           // остров плеера в показываемой раскладке (для перерисовки)
    qreal tweenEase(qreal t) const;     // кривая текущего движения: у появления и ухода острова своя, без перелёта
    qint64 animNow() const;             // «сейчас» для анимаций: виртуальные часы в проверках, иначе m_clock
    void onHideTimer();                 // задержка ухода плеера истекла
    void armHideTimer(qint64 nowMs);
    void stopHideTimer();
    QList<QRect> regionRects(const Shown& sh) const; // что получает блюр: острова, которые сейчас видны
    // Проверка «как вживую»: события идут по виртуальным часам, кадры по ~16 мс, на каждом кадре снимаем положения
    struct LiveFrame
    {
        qint64 t = 0;
        bool present = false;     // m_state.playerPresent
        bool playing = false;
        bool has = false;         // остров плеера есть в показываемой раскладке
        bool ghost = false;
        bool tween = false;
        qreal w = 0, alpha = 0;
        QRectF dock, apps, tray;
        int regionHits = 0;       // сколько регионов блюра перекрывают остров плеера
        int dead = 0;             // «уходящих» островов в m_twIsl
    };
    QList<LiveFrame> runLive(int scenario, int widthPx, const QList<qint64>& shotAt, QList<QImage>* shots);
    QStringList checkLive(int scenario, const QList<LiveFrame>& fr, const QString& tag, qint64* tStart = nullptr) const;
    void prepPlayerAnim(int w);         // только для снимков и проверок: панель с плеером у левого края, чистое состояние движений
    void startPlayerTween(int w, bool hide); // и поставить появление или уход плеера в начало (кадры — rebuildShown(tweenEase(t)))
    void togglePlayPause();             // кнопка ⏯: значок меняется сразу, не дожидаясь ответа плеера
    void glowTick();
    void glowStep(qreal dt);
    int lightFrameMs() const;
    // «Дыхание» полосы от плеера (Settings::taskbarAmbient)
    bool ambientPossible() const;       // при этом виде панели градиент вообще можно рисовать
    bool ambientOn() const;             // включено, и полоса и так ловит клики (резерв места или сплошная подложка) — или это снимок
    QRectF ambientIsland(const Shown& sh) const; // остров плеера в показываемой раскладке; пусто — нет
    bool ambientWanted() const;
    bool spillOn() const;               // отсвет на меню (Settings::playerSpill): «дыхание» считаем и ради него
    void publishSpill() const;          // место, цвета и сила света — меню (другой процесс)
    QRect ambientArea() const;          // где рисуется градиент сейчас (для перерисовки); пусто — нигде
    qreal ambientReach(qreal islandW) const { return wideKind() ? qMax(2 * islandW, 640.0) : TaskbarAnim::AmbReach * islandW; }
    void paintAmbient(QPainter& p, const State& s, const Shown& sh) const;
    void syncAmbient();                 // запустить таймер «дыхания» или остановить; без анимаций — сразу в конечное
    void ambientTick();
    // Раскрытие острова звука (Settings::taskbarSoundExpand)
    bool soundExpandable() const;
    int soundItem() const;              // элемент «Звук» на панели (индекс в m_items), -1 — нет
    int soundIsland() const;            // его остров в целевой раскладке, -1 — нет
    QList<int> soundButtons() const;    // кнопки по настройке (TaskbarSound::Btn)
    void setSoundOpen(bool on);         // плавно, через relayout (соседи едут теми же движениями)
    void soundHoverTrack(bool onIsland);
    void soundClick(int part, int anchorX);
    void soundDeviceMenu(PanelMenu& m, bool mic);   // список устройств с отметкой текущего
    bool loadSoundDevices();                        // true — кнопки раскрытой части стали другими (ширина)
    QList<TaskbarSound::Part> soundParts() const;   // кнопки раскрытой части по порядку
    void soundToggleRadio(bool bluetooth);
    void soundToggleAirplane();
    void refreshSoundQuick();           // радиомодули (фоном), микрофон и устройства вывода
    bool soundBtnOn(int btn) const;
    QString soundBtnTip(const TaskbarSound::Part& part) const;
    void paintSideCell(QPainter& p, const State& s, const TaskbarItem& it, const QRectF& r, qreal hov, qreal down, bool dragged,
                       const PartFx* parts, const Fx* fx, qreal flash) const; // панель столбиком: ячейка r — в настоящих координатах
    void paintSideTimers(QPainter& p, const QRectF& r, const QColor& meta) const;
    void paintLimitSign(QPainter& p, const QPointF& lc, qreal logo, bool chatgpt) const;
    static QRect sideNoteZone(const QRect& cell); // столбик: точка уведомлений в углу часов
    void paintSoundCell(QPainter& p, const State& s, const TaskbarItem& it, const QRectF& r, bool dragged) const;
    float outputLevel();                // пик звука устройства вывода 0…1; -1 — уровня нет
    void syncServices();                // включить/выключить то, что нужно только пока элемент есть на панели
    void syncMic();
    void updateItem(const QString& widgetId);
    void tickClock();
    void switchLayout();

    // Действия
    void clickItem(int item, const QPoint& pos);
    void clickApp(const AppGroup& g, int anchorX);
    void appMenu(const AppGroup& g, int anchorX);
    // Что можно сделать с программой из меню её значка; пустые поля — пункта нет
    struct AppActions
    {
        QString open;             // запустить ещё одну
        QString admin;            // запустить от администратора
        QString file;             // показать в папке
    };
    static AppActions appActions(const AppGroup& g);
    void fillAppMenu(PanelMenu& m, const AppGroup& g, const AppAudio::Level& sound);
    void itemMenu(int item, int anchorX, int part = 0); // part > 0 у «Трея» — номер кнопки под курсором (с 1)
    void addSizeMenu(PanelMenu& m, int item);               // «Ширина» / у «Трея» «Значков в трее»
    void addPickerAction(PanelMenu& m);                     // «Добавить на панель…» — первым уровнем в меню пустого места, островов и программ
    void applyPreset(int index);                            // профиль панели (Taskbar::preset)
    void fillItemMenu(PanelMenu& m, int item);              // общее меню элемента: «Размер и место», убрать, добавить
    void fillTrayIslandMenu(PanelMenu& m, int item);        // то же у «Трея» + скрытые значки, «все запущенные», настройка показа
    void trayChevronMenu(PanelMenu& m, int item);
    void emptyMenu(int anchorX);
    void fillEmptyMenu(PanelMenu& m);                       // пустое место полосы: диспетчер задач, рабочий стол, добавить, параметры
    void addCommonActions(PanelMenu& m, const QString& removeStartId = QString());
    void execMenu(PanelMenu& m, int globalX);
    // Всплывающие панели (Flyout): быстрые настройки по кнопкам «Интернет», «Звук», «Батарея» и календарь по часам
    QRect islandGlobalRect(int item) const;             // остров, в котором стоит элемент, в глобальных логических px
    void openQuick(int item, int section);              // section: 1 сеть, 2 звук, 3 батарея
    void openCalendar(int item);
    bool kindMenu(PanelMenu& m, int item);                  // пункты меню конкретного вида (язык, сеть, звук, часы…); false — ничего не добавлено
    void switchLayoutTo(quintptr hkl);
    void launchTaskManager(bool resmon = false);
    void openMonitor(int item, const QString& part);  // подробный «Монитор» сразу на нужном метре
    void openEnergy(int item);                                                       // отчёт об электричестве над островком
    void openWidget(int item, const QString& widgetId = {});                          // окошко с виджетом над островком
    QList<SystemMonitorWidget::Sample> m_statPast;      // последняя минута для графика в нём
    void addPowerItems(PanelMenu& m, bool hibernate); // Сон, Выход, [Гибернация], Перезагрузка, Завершение работы — с подтверждениями как в «Пуске»
    void powerMenu(int item);                         // кнопка «Питание»
    void openSearch(const QString& text);             // «Поиск»: клик или брошенный текст
    QString searchDrop(const QPoint& pos, const QMimeData* data) const; // что искать, если бросить здесь; пусто — не над «Поиском»
    void openTaskView();                              // кнопка «Обзор задач»
    void openChatGpt();
    void trayExtraItems(PanelMenu& m, const TrayApp& a);    // «Настройки приложения» для известных, «Папка с программой»
    // Свободное перетаскивание островов (режимы 0 и 2)
    bool freeMode() const;                          // режим раскладки допускает свободные положения (не «вместе по центру»)
    int islandAt(const QPoint& pos) const;          // плашка острова под точкой или -1
    int islandOfItem(int item) const;
    int islandByKey(const QString& key) const;
    int islandNeighbor(int isl, int dir) const;     // ближайший слева (dir < 0) или справа остров (не пустая заглушка); -1 — нет
    bool sidesFit(const Placement& pl, int w) const; // обеим сторонам от дока хватает места без ухода за край экрана (для проверок)
    int dockIsland() const;                         // остров «Пуск + программы» в текущей раскладке, -1 — нет
    bool islandMergeable(int isl) const;            // остров без «Пуска» и программ, не заглушка
    void startFreeDrag(const QPoint& pos);
    // Островок потянули вверх, за панель: на рабочем столе останется его копия строкой, сам он вернётся на место
    void deskPullStart();
    bool deskPull(const QPoint& pos);   // true — курсор над столом, островок по панели не двигаем
    bool deskPullDrop();                // отпустили над столом
    void deskPullClear();
    QString m_deskWidget, m_deskItem;   // виджет-близнец и ячейка, за которую взяли; пусто — вытаскивать нечего
    QList<TaskbarItem> m_deskItems;     // порядок и места до того, как взяли в руку
    SlotHint* m_deskHint = nullptr;
    QPixmap m_deskPic;
    QPoint m_deskGrab, m_deskAt;
    bool m_deskOver = false;
    void moveFreeDrag(const QPoint& pos, bool noSnap);
    void finishFreeDrag();
    void settleFreeDrag();              // то же без записи в файл
    QScopeGuard<std::function<void()>> restScope(); // места островов — без раскрытий, пока жив результат
    bool detachItem(int item, bool keepInPlace);    // вынуть ячейку из слитого острова в свой; false — она и так одна
    // Слить остров src в остров dst. before — перед каким его элементом встать; пусто — с той стороны, где src на экране; SlotEnd — в конец
    void mergeIslands(const QString& srcKey, const QString& dstKey, const QString& before = QString());
    void noteTorn(int item);
    void collectDragRefs(int held);                  // запомнить соседей острова в руке: края и ячейки
    QString slotFor(int ref, int x) const;           // место в соседе под курсором: перед каким элементом (или SlotEnd)
    bool slotOpen() const;                           // место внутри группы раздвинуто под остров в руке
    bool notifyOwn() const { return hasWidget(QStringLiteral("notify")); }  // счётчик уведомлений — отдельным элементом
    int clockNotif(const State& s) const { return notifyOwn() ? 0 : s.notif; } // счётчик в самих часах
    int insertNotify();                              // то же без перерисовки
    int splitNotify();                               // вынуть счётчик из часов в элемент справа от них; номер элемента или -1
    void enforceGroups(const QList<QStringList>& groups);            // явными join добиться заданного состава островов
    // Запомнить место каждому острову, где он сейчас виден: дальше от чужих перестановок никто не съедет. true — что-то записано
    bool pinIslands();
    // Только что добавленные: в свободное место поближе к обычному, никого не сдвигая
    void seatNew(const QSet<QString>& added);
    void takeItems(const QList<TaskbarItem>& items);   // состав сменили в настройках: стоявшие остаются на местах
    QSet<QString> m_softPins;    // места запомнены здесь, но в файл ещё не попали
    QTimer* m_pinTimer = nullptr;
    void commitFreePositions(bool all = false);                     // запомнить положение перетаскиваемого острова (m_dragKey); у ранее закреплённых соседей — обновить, у остальных — нет
    void resetPositions(const QString& leadId = QString());          // сбросить свободные положения: одного острова или всех
    bool anyFreePos() const;
    void dragTo(int x);
    void dropTo(int x);                 // отпустили остров: при необходимости меняем группу (edge)
    int dropEdgeAt(int x) const;        // в какую группу попадает курсор с абсциссой x
    bool moveByX(int drag, int edge, int x); // переставить элемент в списке по абсциссе среди элементов группы edge
    void resizeTo(int x);
    void openPicker();
    void setSpan(const QString& instanceId, int span);
    void removeItem(const QString& instanceId);
    void dropFromPanel(const QString& instanceId);   // без записи: остальные острова остаются на местах
    // «Вернуть» на 6 секунд после смены профиля, «Убрать», «Открепить» и включения «Без лишнего» (плашка над панелью)
    struct Undo
    {
        bool armed = false;
        QList<TaskbarItem> before, after;
        int maskBefore = 0, maskAfter = 0;   // маска «Монитора»: профиль меняет и её
        bool setBefore = true;
        QString pin;                         // открепили программу: вернуть на прежнее место pinAt
        int pinAt = -1;
        bool focus = false;                  // включили «Без лишнего»: выйти обратно
    };
    void removeWithUndo(const QString& instanceId);
    void unpinWithUndo(const QString& path);
    void offerUndo(const QString& title, const QString& sub, const Undo& undo);
    bool undoLast();                         // false — нечего возвращать или панель с тех пор изменили
    bool restoreUndo(const Undo& u);
    void dropUndo();
    static bool samePanel(const QList<TaskbarItem>& a, const QList<TaskbarItem>& b); // состав и расстановка без сдвигов dx
    Undo m_undo;
    Undo m_pickerUndo;                       // то же для окна элементов: без срока, до закрытия окна
    QString m_pickerUndoId;
    Presence m_testPresence;
    QElapsedTimer m_lightProbe;              // с какого времени ждём ответ мониторов о яркости
    QPointer<PlanPlate> m_undoPlate;
    QTimer* m_undoTimer = nullptr;
    void setPinned(const QString& path, bool pin);
    void saveItems();

    // AppBar
    void placeAppBar();
    // Автоскрытие — TaskbarHide.cpp, правила в PanelHide.h
    struct HideUi
    {
        PanelHide::State state;
        QRect home;        // место панели на экране, физические px
        qreal off = 0;     // 0 — на месте, 1 — за краем
        bool covered = false;
        int tick = 0;
        QTimer* poll = nullptr;
        class QVariantAnimation* anim = nullptr;
    } m_hide;
    void syncHide();
    void hideTick();
    void slideHide(bool show);
    void moveHidden();
    int hiddenTop(int top, int height) const;
    QPoint hiddenPos(const QRect& home) const; // угол окна панели с учётом автоскрытия, физические px
    bool hideBusy() const;
    bool windowCovers(const QRect& at) const;
    void syncAppBar();                 // зарегистрировать/снять AppBar согласно Settings::taskbarReserve
    void removeAppBar();
    void updateFullscreenState();      // без AppBar: чужое окно на весь монитор — панель вниз, иначе поверх всех
    void applyEffect();
    void applyRegion(bool force);
    void addPlayerItems(PanelMenu& m);    // правый клик по плееру: цвет из обложки, сила света
    void savePlayerItems();
    void addOpacitySlider(PanelMenu& m, const QString& text);
    void addBackgroundItems(PanelMenu& m); // «Фон панели»: как у меню, непрозрачность, размытие
    void saveBackground(int delayMs);
    void showBackground();
    void backChanged();
    void refreshInk();                       // пересчитать белый/чёрный у всех островков
    void fadeInk(const QHash<QString, bool>& was); // цвет текста сменился — плавно
    mutable int m_inkHold = -1;              // какой текст взяло меню, пока вели ползунок (1 белый, 0 тёмный); -1 — решаем сами
    bool m_inkFrozen = false;                // рисуем кадр «до»: цвета не пересчитывать
    void rememberBackground();
    void commitBackground();      // окно = объединение скруглённых островов (SetWindowRgn); зазоры прозрачны для кликов

    // Вид под стиль
    void refreshLook();                 // m_look из настроек и темы
    QFont numFont(int px, bool bold = true) const;    // числа и время
    QFont textFont(int px, bool bold = false) const;  // подписи и названия
    qreal plateRad(const QRectF& r) const;
    void drawPlate(QPainter& p, const QRectF& r, const QColor& c) const;
    QFont labelFont(int px) const;                    // подписи: ЦП, дата, время трека
    QColor borderColor() const;                       // рамка острова

    TaskbarLook m_look;
    bool m_preview = false;
    QList<TaskbarItem> m_items;
    QStringList m_pins;
    State m_state;
    Placement m_layout;
    Placement m_base;                    // та же раскладка без временного острова и «Фокуса»
    Placement m_rest;                    // раскладка покоя: ещё и без раскрытий — только по ней запоминаются места
    mutable int m_pad = 4;               // отступ внутри групп в m_layout (см. islPad)
    int m_dragPad = 0;                   // тащим в просторной метрике: её отступ, 0 — нет
    QHash<QString, DragBase> m_dragBase; // ключ группы → где она стояла, когда взяли в руку
    qreal m_previewMorph = -1;
    TaskbarGlass m_glass;
    struct { int match = 0, opacity = 86, menuOpacity = 96, menuEffect = -1; bool blur = true; Settings::Effect effect = Settings::Effect::Blur; } m_bgWant;
    Settings::Effect m_effectWas = Settings::Effect::Blur;
    QTimer* m_bgSave = nullptr;
    QTimer* m_lightSave = nullptr;
    PanelKind::Weights m_kw;             // нынешние доли подложек (плавно идут к kindTarget)
    bool m_kwSet = false;
    QHash<QString, Link> m_links;        // linkKey → связь
    bool m_maxed = false, m_maxWant = false; // вид 4: развёрнутое окно есть; ждёт задержки
    QTimer* m_maxTimer = nullptr;
    QTimer* m_moveTimer = nullptr;
    void* m_moveHook = nullptr;          // EVENT_OBJECT_LOCATIONCHANGE только потока активного окна
    quint32 m_moveTid = 0;
    int m_kindSkip = 0;
    bool m_restOnly = false;             // раскрытия временно не показываем: места островов считает detachItem или mergeIslands
    Shown m_shown;
    QHash<QString, TwIsl> m_twIsl;
    QHash<QString, TwCell> m_twCell;
    QHash<QString, TwApp> m_twApp;
    QStringList m_islOrder, m_cellOrder, m_appOrder;  // ключи живых элементов в порядке целевой раскладки
    QSet<QString> m_movingIsl;                        // острова, которые меняются в текущем движении
    bool m_tweenOn = false;
    qint64 m_tweenT0 = 0;
    int m_tweenDur = 180;
    qreal m_tweenE = 1;
    bool m_playerAnim = false;           // ближайшее движение — появление или уход острова (плеер, трей): дольше и без перелёта
    bool m_ovlMove = false;              // ... вызванное временным островом или «Фокусом»: не дольше 200 мс
    bool m_islandOut = false;            // ... и это уход (иначе появление)
    bool m_tweenIsland = false;          // текущее движение — появление или уход острова
    bool m_tweenOut = false;
    qreal m_tweenLin = 0;                // линейный прогресс текущего отрезка на последнем кадре (для продолжения при пересчёте)
    qreal m_tweenC0 = 0;                 // движение продолжает прерванное: с этой доли кривой (0 — обычное начало)
    int m_tweenFullMs = 0;               // длительность целой кривой (m_tweenDur — остаток)
    qint64 m_virtNow = -1;               // >= 0: виртуальные часы проверки «как вживую»
    qint64 m_hideDueMs = -1;             // когда сработает задержка ухода плеера (по animNow)
    bool m_mediaSim = false;             // проверка: applyMedia работает без настоящего Media::Watcher
    bool m_previewAnim = false;          // только для снимков: движение считается по заданным кадрам, а не по таймеру
    TaskbarAnim::PresenceGate m_gate;    // дебаунс ухода плеера: пауза и смена трека не считаются «ничего не играет»
    QTimer* m_hideTimer = nullptr;       // через задержку после пропажи плеера сворачивает остров
    QTimer* m_guardTimer = nullptr;      // после нажатия ⏯ сверяем состояние с плеером
    qint64 m_playGuard = 0;              // до этого момента (мс по m_clock) ответ плеера не перебивает только что нажатое ⏯
    State m_ghostState;                  // последнее состояние плеера: рисуем его, пока плашка сворачивается
    bool m_ghostValid = false;
    QTimer* m_animTimer = nullptr;       // один общий таймер анимаций, ~16 мс, только пока что-то движется
    QElapsedTimer m_clock;
    qint64 m_lastTick = 0;
    int m_regionSkip = 0;
    // Заливка островка под курсором (Settings::taskbarInk): instanceId → 0…1. Второй проход рисует то же содержимое в обратной теме
    bool inkable(const TaskbarItem& it) const;
    QString inkTarget() const;
    qreal inkOf(const TaskbarItem& it) const;
    bool stepInk(qreal dtMs, QRegion& dirty);  // dtMs < 0 — сразу к цели
    QHash<QString, qreal> m_ink;
    qreal m_previewInk = 0;                    // снимок: все такие островки залиты на столько
    mutable bool m_inkPass = false;            // рисуется залитая сторона: вместо обычной подписи — подробность
    QHash<QString, Hov> m_hov;           // ключ кнопки → прогресс подсветки
    QHash<QString, qreal> m_act;         // ключ программы → прогресс «активное окно» индикатора, только пока идёт переход
    QString m_liftKey;                   // остров, который «поднят» в руке или садится после отпускания
    qreal m_lift = 0;                    // прогресс подъёма 0…1
    QStringList m_hotKeys, m_downKeys;
    QHash<QString, Fx> m_fx;
    bool m_fxHot = false;                // курсор над доком
    qreal m_fxX = 0;
    QString m_fxLastKey;
    bool m_fxOpen = false;               // сверху над доком открыта зона для увеличенных значков
    int m_fxPad = 0;
    bool m_onTop = false;              // панель у верхнего края (Settings::panelTop на момент раскладки)
    int hoverFx() const;               // у верхнего края значкам расти некуда — только подсветка
    qreal edgeTop(int lines) const;    // верх живой кромки: она всегда у стороны, обращённой к экрану
    int m_prevHoverX = -1;
    bool m_prevPress = false;
    bool m_regionApplied = false;
    int m_regionPad = -1;
    QRect m_regionStrip;
    QRect m_regionBack;                   // подложка режима 2 в регионе блюра
    QRect m_stripRect;                    // последняя подложка (пока она гаснет, помним, где была)
    qreal m_stripA0 = 0, m_stripA1 = 0;   // её прозрачность в движении

    QHash<quintptr, WinInfo> m_winInfo;   // кэш: окно → ключ группы, exe, AUMID
    QSet<quintptr> m_known;               // окна, которые сейчас на панели
    QStringList m_order;                  // порядок незакреплённых групп (новые — в конец)
    QStringList m_row;                    // ряд после перестановки мышью; пусто — обычный порядок
    QStringList m_savedOrder, m_savedRow; // что уже лежит в taskbar-row.json
    bool m_rowLoaded = false;
    QHash<QString, QPixmap> m_icons;      // значки групп по ключу
    quintptr m_lastForeground = 0;        // последнее чужое активное окно

    Hit m_hover, m_press;
    Qt::MouseButton m_pressButton = Qt::NoButton;
    QPoint m_pressPos;
    QString m_dragId;                     // instanceId перетаскиваемого элемента
    bool m_dragging = false;
    bool m_resizing = false;              // растягивание элемента за кромку
    bool m_resizeChanged = false;
    bool m_gripCursor = false;
    bool m_handCursor = false;            // курсор-рука над кнопками и обложкой плеера
    QString m_resizeId;
    int m_resizeX0 = 0, m_resizeW0 = 0, m_resizeSign = 1;
    bool m_orderChanged = false;
    // Свободное перетаскивание острова
    bool m_freeDrag = false;              // сейчас тянем остров по оси X
    QString m_dragKey;                    // ключ острова (instanceId первого элемента)
    int m_dragStartLeft = 0, m_dragPressX = 0, m_dragWant = 0;
    int m_dragLastLeft = 0;
    bool m_dragJump = false;              // остров перепрыгнул далеко (магнит объединения) — этот шаг анимируем
    QList<TaskbarFree::Span> m_dragRefs;  // чужие острова в момент начала: для магнита и объединения (не дрожат от своих сдвигов)
    QStringList m_dragRefKeys;
    QList<bool> m_dragRefCan;
    QString m_mergeKey;                   // остров, с которым объединим при отпускании (подсвечен)
    struct DragCell
    {
        QString id;
        int l = 0, r = 0;
    };
    QList<QList<DragCell>> m_dragRefCells; // ячейки соседей в момент начала
    struct Torn                           // из какой группы вынули ячейку в этом перетаскивании и где та стояла
    {
        QSet<QString> ids;
        int anchor = 0, dx = 0;
    } m_torn;
    QString m_slotAt;                     // перед каким элементом m_mergeKey встанет остров в руке (SlotEnd — в конец, SlotNotify — перед счётчиком в часах)
    qint64 m_dragJumpAt = -10000;         // когда остров перепрыгнул: первые мгновения мышь он догоняет плавно
    int m_dragStick = INT_MIN;            // куда остров сейчас прилип магнитом (INT_MIN — никуда)
    int m_dragSide = 0;                   // с какой стороны от дока остров в руке: -1 слева, 1 справа, 0 — дока нет
    bool m_dragDetached = false;          // ячейку уже отделили жестом в этом перетаскивании
    QString m_pressIslKey;                // остров под курсором в момент нажатия
    Qt::KeyboardModifiers m_pressMods;
    QString m_previewMerge;               // только для снимка: показать подсветку объединения с этим островом

    QList<IslSnap> m_islSnap;             // острова прошлой целевой раскладки
    int m_islSnapW = -1;                  // её ширина окна
    QTimer* m_itemsSaveTimer = nullptr;
    bool m_itemsDirty = false;            // m_items изменены и ждут записи (saveItemsSoon)
    QHash<QString, QList<TrayTw>> m_trayTw; // instanceId «Трея» → кнопки в движении
    QList<TrayApp> m_trayGhost;           // значки острова «Трей», который сворачивается (список опустел)
    int m_trayGhostFold = 0;
    QList<TrayApp> m_trayGoneApps;        // запущенные значки, скрытые полностью (для меню возврата: иконка и имя)
    int m_prevTrayFolded = 3;             // только для снимка (демо-состояние)
    int m_prevTrayCount = 8;              // только для снимка: число демо-значков
    bool m_prevReal = false;              // только для снимка: программы и трей настоящие, батареи нет, если её нет у компьютера
    QList<AppGroup> m_prevRealGroups;
    QList<TrayApp> m_prevRealTray;
    int m_prevRealFold = 0;
    int m_prevGroups = 0;                 // только для снимка: число демо-программ в доке (0 — все)
    bool m_trayExpanded = false;          // свёрнутые значки раскрыты (между запусками не хранится)
    QTimer* m_trayCollapseTimer = nullptr; // сам сворачивает остров, когда курсор ушёл
    QHash<QString, qint64> m_trayRegLogged; // значки режима реестра, о которых уже написали в журнал (время, мс; -1 — позже зарегистрировались и тоже записано)
    QSet<QString> m_trayKnownSeen;        // что уже записано в Settings::taskbarTrayKnown (не трогаем файл зря)
    QTimer* m_trayTimer = nullptr;        // опрос трея, 4 с (только пока «Трей» на панели)
    QTimer* m_trayHostDebounce = nullptr; // TrayHost сообщил об изменении — перечитываем не чаще раза в 250 мс
    bool m_trayHostFailed = false;        // TrayHost не запустился — до перезапуска панели только реестр
    QRect m_trayClickRect;                // значок под последним кликом, физические пиксели экрана (для Shell_NotifyIconGetRect)
    qint64 m_trayLastLeftMs = 0;          // для двойного клика по родному значку
    quintptr m_trayLastLeftHwnd = 0;
    quint32 m_trayLastLeftUid = 0;
    QList<void*> m_hooks;                 // HWINEVENTHOOK
    QTimer* m_scanTimer = nullptr;
    QTimer* m_clockTimer = nullptr;
    QTimer* m_placeTimer = nullptr;
    void keepAppBar();                 // Проводник перезапущен или место потеряно — занять заново
    bool darkInkFor(const QString& key, const QRectF& isl, const QColor& body) const; // под островком светлое — текст тёмный
    int m_underHold = 0, m_underFresh = 0;   // такт m_edgeTick: раньше не замеряем (на экране ещё старая панель); тогда — замер с нуля
    QColor m_underFor;                       // при каком фоне и теме замеряли
    bool m_underLight = false;
    static bool inkPick(double l, bool panel, bool was, bool light = false); // яркость места, тёмный ли текст у всей панели, каким был у островка
    mutable QHash<QString, bool> m_darkInk;
    void seeUnder();                    // живые обои: яркость под панелью берём с экрана
    QList<float> m_under;               // по столбцам через UnderStep px, 0…255 на канал: r, g, b; пусто — не знаем
    static constexpr int UnderStep = 8;
    TaskbarLook flyLook() const;       // вид окошек над панелью: фон меню
    quint32 m_shellPid = 0;
    int m_edgeTick = 0, m_edgeLost = 0;
    void guardSelf(bool full);          // TaskbarGuard.cpp: чужая программа свернула, спрятала или сдвинула панель
    void guardFolded();
    void guardSay(const QString& what);
    int m_guardOff = 0;
    qint64 m_guardSaid = -1;
    bool m_appBar = false;
    bool m_fullscreen = false;
    bool m_abnFull = false;                    // Windows сообщила AppBar о полном экране (верит и прозрачным окнам)
    bool m_menuOpen = false;           // наше меню сейчас открыто — панель не опускаем под игру
    void* m_menuEvent = nullptr;       // Local\\StartMenu.App.MenuOpen
    QTimer* m_menuTimer = nullptr;
    QRect m_barRect;                      // где AppBar стоит сейчас (физические px)
    QList<QRect> m_regionRects;           // острова, под которые сейчас задан регион окна
    qreal m_regionDpr = 0;
    void* m_nlm = nullptr;                // INetworkListManager*
    bool m_comInit = false;
    bool m_netBusy = false;               // опрос имени сети уже идёт
    QString m_chatGptAumid;               // найденное установленное приложение ChatGPT/Codex (кэш; «-» — не нашли)
    QPointer<TaskbarPreview> m_previewWin;   // превью окон над кнопкой программы
    QTimer* m_previewShowTimer = nullptr;    // задержка наведения перед показом
    QTimer* m_previewHideTimer = nullptr;    // короткая задержка перед скрытием
    int m_previewApp = -1;                   // индекс кнопки (Placement::apps), для которой показано/запланировано превью
    void schedulePreview(int appIndex);
    void schedulePreviewHide();
    static constexpr int ClaudeHover = -2;       // вместо индекса кнопки: знак Claude на острове лимитов
    void showPreview(int appIndex, bool windows = false); // windows — карточки окон, даже если у значка есть список сессий
    void hidePreview();
    QPointer<QDialog> m_picker;           // каталог элементов, одно окно за раз

    std::unique_ptr<Media::Watcher> m_media;   // только пока на панели есть «Плеер»
    std::unique_ptr<SystemStats> m_stats;      // только пока есть ЦП, ОЗУ, видеокарта или диск
    QString m_playerKey;                       // «исполнитель|название» — по нему понимаем, что трек сменился
    QTimer* m_meterTimer = nullptr;            // уровень микрофона, 100 мс
    QTimer* m_statsTimer = nullptr;            // ЦП и ОЗУ, 2 с
    QPointer<ClaudeLimitsWidget> m_limitsBg[2]; // скрытые виджеты лимитов: сами обновляют кэш, даже когда меню закрыто
    QTimer* m_limitsTimer = nullptr;           // кэш лимитов, 30 с
    QTimer* m_progressTimer = nullptr;         // полоска позиции трека, 1 с (только пока что-то играет)
    int m_progressTicks = 0;
    QTimer* m_glowTimer = nullptr;             // подсветка плеера, 60 мс (только пока играет и остров виден)
    Audio::PlaybackMeter m_meter;              // уровень звука: устройства вывода и играющие сессии
    Audio::BeatGain m_gain;                    // автоусиление «в ритм»
    qint64 m_lvAt = 0;                         // когда прочитан уровень m_lv
    float m_lv = -1;
    qreal m_paintMs = 0;                       // сглаженная цена перерисовки, мс
    qreal m_level = 0, m_env = 0;              // сглаженный уровень и огибающая «в ритм»
    // «Дыхание» полосы
    QTimer* m_ambTimer = nullptr;              // до 16 кадров в секунду (lightFrameMs), только пока градиент виден или гаснет
    QTimer* m_themeTimer = nullptr;            // тема «по расписанию»: срабатывает на ближайшей границе светлой/тёмной
    QVariantAnimation* m_themeAnim = nullptr;  // кроссфейд смены темы, 200 мс
    QImage m_themeShot;                        // кадр панели до смены темы
    void armThemeTimer();
    // Полоски метрик и лимитов доезжают до нового значения за BarMs (OutCubic); цифры меняются сразу
    static constexpr int BarMs = 300;
    struct BarTween { qreal from = 0, to = -1; qint64 t0 = 0; };
    mutable QHash<QString, BarTween> m_bars;
    QTimer* m_barTimer = nullptr;
    // Графики у метров: новый замер въезжает справа за GraphMs, дальше линия стоит до следующего
    static constexpr int GraphMs = 260;
    static constexpr int GraphPoints = 30;     // секунд на графике
    bool m_graphsWere = true;
    QList<QPointF> m_netPast;                  // приём и отдача, байт/с; раз в секунду
    qint64 m_statAt = -1, m_netAt = -1;        // когда пришёл последний замер, по m_clock
    qreal graphShift(qint64 at) const;         // 1 → 0: насколько новый замер ещё не въехал
    QList<qreal> graphPast(const QString& id, const State& s) const;   // последние значения метра, 0…100; пусто — графика у него нет
    void graphKick(qint64* at);                // пришёл замер — начать въезд
    qreal barValue(const QString& key, int pct) const;  // показываемое заполнение полоски key для значения pct
    qreal m_ambVis = 0, m_ambLvl = 0;          // проявление 0…1 и сглаженный уровень звука
    qint64 m_ambLast = 0;
    QColor m_ambA, m_ambB;                     // текущие цвета (догоняют цвета обложки)
    QRectF m_ambIsl;                           // последний остров плеера: если он ушёл, градиент гаснет на месте
    QRect m_ambDrawn;                          // где градиент нарисован в последний раз
    int m_ambAlpha8 = -1;                      // нарисованная прозрачность (0…255) и цвета: не изменились — не перерисовываем
    QRgb m_ambRgbA = 0, m_ambRgbB = 0;
    mutable QImage m_ambImg;                   // сам градиент при полной прозрачности (пересчитывается при смене размера и цветов)
    mutable QString m_ambImgKey;
    // Раскрытие острова звука
    bool m_sndOpen = false;                    // между запусками не хранится
    bool m_sndCollapseAfter = false;           // нажали мимо острова: свернуть после отпускания (клик доходит куда целились)
    TaskbarSound::AutoCollapse m_sndAuto;
    QTimer* m_sndTimer = nullptr;              // автосворачивание
    QTimer* m_sndPoll = nullptr;               // опрос радиомодулей, 4 с, пока раскрыт
    SysControl::Snapshot m_sndSnap;
    bool m_sndHave = false;                    // состояние радиомодулей уже пришло
    qint64 m_sndHold = 0;                      // до этого момента (мс с эпохи) опрос не перебивает только что нажатое
    bool m_sndMicHave = false, m_sndMicMute = false;
    QList<Audio::Device> m_sndOuts, m_sndMics;  // включённые устройства
    QStringList m_sndOutShort;                 // короткие имена m_sndOuts
    mutable bool m_sndCompact = false;         // сегменты не помещаются: одна кнопка со списком (решает openLayout)
    bool m_micMeterOn = false;
    bool m_deskBusy = false, m_privBusy = false;
    qint64 m_deskHold = 0;                     // до этого момента (мс с эпохи) опрос не перебивает только что нажатый стол
    int m_deskWheel = 0;
    QTimer* m_privTimer = nullptr;             // точка приватности, 3 с
    QTimer* m_hintTimer = nullptr;             // курсор задержался над островом звука — подсказка первого раза
    bool m_prevPriv = false;
    bool m_prevTasks = false;
    int m_prevNotif = 0;
    QTimer* m_tasksTimer = nullptr;            // склейка частых сообщений прогресса
    AppAudio::Link m_volLink;                  // звук программы, над значком которой крутят колесо
    QString m_volKey;
    QString m_volDev, m_volDevName;            // своё устройство вывода у этой программы (не то, что в системе); пусто — как у всех
    qint64 m_volUsed = 0;                      // когда им пользовались последний раз (мс по m_clock)
    int m_volWheel = 0;
    // Общая громкость: колесо над островком и ролик клавиатуры
    void applyVolume(int pct, bool muted, bool show); // show — показать уровень под значком звука
    QElapsedTimer m_lightZero;                 // колесо довело монитор до нуля: ниже — затемнение, но после паузы
    int m_lightWheel = 0;                      // остаток шага колеса над «Яркостью»
    int m_sndWheel = 0, m_sndTarget = 0;       // остаток шага колеса и куда уже докрутили
    qint64 m_sndWheelAt = -10000;              // когда крутили сами: своё же эхо от Windows не слушаем
    qint64 m_sndShownAt = -10000;              // когда громкость менялась: линия уровня видна SoundLevelMs
    QTimer* m_volRelease = nullptr;            // отпустить интерфейсы Windows, когда колесо не крутят
    // Win+цифры: номера под значками, пока Win зажата
    void syncKeys();                           // сколько кнопок доступно перехвату
    void panelKey(PanelKeys::Kind kind, int index);
    void showNumbers(bool on);
    QList<int> numberedApps() const;           // группы по порядку слева направо, не больше десяти
    void openNumbered(int index, bool fresh);
    std::unique_ptr<PanelKeys::Receiver> m_keys;
    QElapsedTimer m_numHeld; // сколько держат Win
                  // 400 мс удержания Win
    QTimer* m_numGuard = nullptr;              // отпускание потерялось — номера уходят сами
    QVariantAnimation* m_numAnim = nullptr;
    qreal m_numK = 0;                          // проявление номеров 0…1
    QHash<QString, quintptr> m_numFolded;      // какое окно группы свернули цифрой: следующее нажатие вернёт его
    QString m_lvlKey;                          // под этим значком вместо окон показан уровень громкости
    int m_lvlPct = 0;
    bool m_lvlOn = false, m_lvlMuted = false;
    qreal m_lvlK = 0;                          // проявление уровня 0…1
    QTimer* m_lvlTimer = nullptr;
    QSet<QString> m_appMuted;                  // ключи программ без звука
    QTimer* m_appMuteTimer = nullptr;          // 5 с: звук могли выключить в микшере
    bool m_appMuteBusy = false;
    int m_appMuteSeq = 0;                      // своё нажатие новее ответа фонового опроса
    QList<int> m_prevWindows;
    QTimer* m_progressAnim = nullptr;          // движение неопределённого прогресса, только пока он есть
    QTimer* m_notifyTimer = nullptr;           // опрос числа уведомлений
    bool m_notifyBusy = false;
    mutable QHash<std::pair<qint64, quint64>, QPixmap> m_badged;
    QTimer* m_releaseTimer = nullptr;
    int m_releaseMiss = 0;
    QWidget* m_tip = nullptr;                  // своя подсказка над панелью
    QRect m_tipPart;                           // кнопка, к которой она относится
    QHash<qint64, QString> m_ownIcons;        // значок дока → файл своего значка (у него может быть фильм)
    mutable FilmPlayer m_films{this};
    QHash<qint64, QPixmap> m_iconsBig;         // крупная пара к значку дока (ключ — его cacheKey): для увеличения при наведении
    bool trayNative() const;                   // родные значки трея: приёмник работает и включён для трея (он нужен ещё и прогрессу)
    QString m_prevTemp;
    int m_prevLimit = -1;
    int m_prevPower = 0, m_prevWifiBars = -1, m_prevPhones = -1;
    bool m_prevClockNear = false;
    bool m_prevStack = false;
    qint64 m_prevFocusMs = 0;
    ShelfUi m_shelf;
    class FileWorkHost* m_shelfWork = nullptr;
    class FileWorkHost* m_autoWork = nullptr;
    bool m_autoOver = false;                   // файл держат над «Автообработкой»
    QString m_autoFile, m_autoMade, m_autoError; // что делаем, что вышло, что пошло не так
    // Свои островки со сценариями (TaskbarMine.cpp, UserIsland)
    int mineWidth(const QString& widgetId) const;
    void paintMine(QPainter& p, const QString& widgetId, const QRectF& r, const QColor& meta) const;
    void syncMine();
    void mineMenu(const QString& folder, const QJsonArray& items);
    void mineClick(const QString& widgetId);
    bool mineRight(int item);
    bool mineWheel(const QString& widgetId, int dy);
    void mineHover();
    void setMineOver(const QString& widgetId);
    void mineDrop(const QString& widgetId, const QStringList& files);
    QString mineTip(const QString& widgetId) const;
    void addMineMenu(PanelMenu& m, const QString& widgetId);
    bool m_mineOn = false;                     // сигналы исполнителя подключены
    int m_mineWheel = 0;
    QString m_mineTrack;
    QString m_mineHot, m_mineOver;             // под курсором; над каким держат файл
    QHash<QString, int> m_mineW;               // ширина, с которой раскладывали
    int m_autoPermille = -1;                   // −1 — не работает
    class QTimer* m_autoOff = nullptr;
    static constexpr int EdgeH = 2;            // толщина живой кромки
    static constexpr int WaitAfterMs = 10000;  // «готово» столько стоит своим островом, потом уходит в «Ждёт вас»
    struct WaitUi
    {
        bool hold = false;                     // остров берут в руку
        bool moving = false;                   // «Ждёт вас» в руке
        int grab = 0;                          // где его взяли, от середины
        // загрузка
        Downloads::Tracker track;
        Downloads::View load;                  // показываемое
        Downloads::Finish done;
        int loadState = 0, loadShown = 0;      // 0 — нет, 1 — качается, 2 — готово; loadShown живёт до конца анимации ухода
        bool scanning = false, again = false, dragging = false;
        int pct = -1, loadW = 0;
        QString dir;
        class QFileSystemWatcher* loadWatch = nullptr;
        QTimer* poll = nullptr;
        QTimer* doneTimer = nullptr;
        // «Ждёт вас»
        QList<PanelWait::Item> finished, items; // items — finished и ждущие сессии Claude
        QSet<QString> seen;                    // сессии Claude, к которым человек уже подошёл
        int shownCount = 0;
        int coming = 0;                        // дела, чья капля ещё летит: в числе на островке их пока нет
        QHash<QString, QPixmap> icons;
        qint64 renderDoneAt = 0;
        // полёт в «Ждёт вас»
        struct Flight { QRectF from; PanelWait::Item it; qint64 at = 0; bool lit = false, added = false; int textDx = 0, color = 0; bool plan = false; }; // plan — летит не в «Ждёт вас», а из часов в напоминание
        QList<Flight> flights;
        int catchColor = 0;
        qint64 catchAt = 0;                    // когда островок поймал
        // кромка
        QList<TimerFile::Run> timers;
        QString timerStamp, labelKey;
        bool linesOn = false;                  // линии сейчас про таймеры, а не про рендер
        class QFileSystemWatcher* timerWatch = nullptr;
        QTimer* edgeTick = nullptr;
        class QVariantAnimation* edgeAnim = nullptr;
        bool edgeOn = false, labelOn = false;
        bool timersAsked = false;              // таймер запущен отсюда или идёт: следим и без элемента «Таймер» и кромки
        qreal edgeA = 0, edgeV = 0, edgeTo = 0; // видимость и доля; доля живёт до конца ухода
        qreal fromA = 0, fromV = 0;
        QList<qreal> tips;                     // где концы линий на экране: каждый кадр перерисовываем только их
        qint64 labelSec = -1;                  // какая секунда сейчас в подписи
        qint64 prevNow = 0;                    // снимок: «сейчас»
        int prevHot = 0;                       // снимок: курсор над таймером с этим номером
        bool torn = false;                     // таймер только что оторвали рывком вверх
        int pullX = -1, pullMin = 0;           // протягивают: где курсор и сколько минут; pullX < 0 — нет
    };
    WaitUi m_wait;
    QList<Hop> m_hops;
    QHash<QString, Caught> m_caught;            // по widgetId: кто только что поймал каплю
    QHash<QString, qint64> m_flownAt;           // по widgetId: когда туда летели в последний раз
    QTimer* m_flyTick = nullptr;
    struct WorkUi
    {
        QList<PaletteFile::Swatch> colors, leaving; // leaving — что на островке, пока он уходит после очистки
        QColor coming;                         // цвет ещё летит: его полоска появится по прилёте
        bool palOn = false;
        QTimer* palTimer = nullptr;
        WorkReturn::Tracker track;
        bool retOn = false;
        quintptr retWindow = 0;
        QString retDoc, retSub;
        QPixmap retIcon;
        QTimer* retTimer = nullptr;            // 2 с
    };
    WorkUi m_work;
    struct CtxUi
    {
        QString key, exe;                      // программа впереди
        quintptr window = 0;
        int mask = 0;                          // CtxBit
        QString project, projectPath, mic, output;
        bool mute = false, busy = false;
        QTimer* timer = nullptr;
    };
    CtxUi m_ctx;
    struct MeetUi
    {
        QString sealed;                        // ссылка, с которой сейчас работаем (зашифрована)
        int serial = 0;
        QList<CalendarFeed::Meeting> list;
        CalendarFeed::Meeting cur;             // хранится и пока островок уходит
        QString when;
        QStringList dismissed;
        bool on = false, failed = false;
        bool loaded = false;                   // календарь хоть раз прочитан: часы показывают встречи
        QTimer* tick = nullptr;
        QTimer* load = nullptr;
    };
    MeetUi m_meet;
    struct PlanUi
    {
        QList<PlanBox> boxes;
        QTimer* boxTick = nullptr;             // кончился ли полный экран; только пока есть плашки
        std::function<PlanOpen::Result(const Plans::Target&, const QString&)> open; // самопроверка подменяет запуск,
        std::function<bool()> busy;            // проверку полного экрана
        std::function<QString(const QString&)> pick; // и выбор файла
        bool picking = false;                  // системный выбор файла уже открыт
        Plans::Watcher* watch = nullptr;
        QTimer* alarm = nullptr;               // до ближайшего сигнала
        QTimer* reply = nullptr;               // минута на ответ
        QTimer* anim = nullptr;                // мигание и пульс, ~30 кадров/с, только пока нужно
        QSet<QString> unshown, seen;           // сигнал ещё не показан островком; строки списка, которые уже видели
        qint64 glowMs = 0, pulseMs = 0, animAt = 0; // glowMs < 0 — капля ещё летит
        qint64 popAt = 0;                      // когда капля долетает и островок проявляется; 0 — без капли
        bool lit = false;                      // снимок: пик мигания и пульса
        PanelWait::Seat seat;
        QList<Plans::Due> queue, flying, listed; // островком (первое — на экране), летит, строки «Ждёт вас»
        Plans::Due cur;                        // хранится и пока островок уходит
        bool on = false, badFile = false;
        bool persist = false;                  // писать plans-wait.json: только настоящая панель и самопроверка на временном файле
        QHash<QString, std::pair<quintptr, quint32>> windows; // id дела → окно и его процесс; живёт до перезапуска панели
        int w = 0, beeps = 0;
    };
    PlanUi m_plan;
    EventInfo m_evt;                           // хранится до конца анимации ухода
    bool m_evtOn = false;
    bool m_evtDrag = false;                    // снимок тащат: остров не прячется
    QTimer* m_evtTimer = nullptr;              // 6 с
    QTimer* m_clipTimer = nullptr;             // склейка пачки WM_CLIPBOARDUPDATE
    bool m_clipOn = false;                     // AddClipboardFormatListener действует
    int m_clipSeq = 0;                         // номер последнего события: разобранный в фоне старый снимок не показываем
    qint64 m_focusEnd = 0;                     // мс с эпохи; 0 — «Фокус» выключен
    int m_focusMin = 50;
    bool m_focusPeek = false;
    QTimer* m_focusTimer = nullptr;            // 1 с, только во время «Фокуса»
    QTimer* m_peekTimer = nullptr;
    QHash<QString, GroupStack::Stack> m_stacks;
    bool m_stacksRead = false;
    QDateTime m_stacksStamp;
    QHash<QString, QString> m_ctxNames;        // exe → имя программы
    std::shared_ptr<RenderWatch::Monitor> m_renderMon;
    RenderWatch::Tracker m_renderTrack;
    RenderWatch::View m_render;                // показываемое; хранится до конца анимации ухода
    bool m_renderOn = false, m_renderHold = false, m_renderBusy = false;
    int m_renderW = 0;
    QPixmap m_renderIcon;
    QString m_renderIconExe;
    QTimer* m_renderTimer = nullptr;           // опрос, 3 с
    QTimer* m_renderClock = nullptr;           // 1 с, пока остров на панели
    std::function<void()> m_sleepNow;          // проверка подменяет: компьютер не усыпляем
    QList<ClaudeSessions::Session> m_claude;
    QPointer<class ClaudeList> m_claudeWin;
    QTimer* m_claudeTimer = nullptr;
    class QFileSystemWatcher* m_claudeWatch = nullptr;
    bool m_claudeBusy = false, m_claudeAgain = false;
    qreal m_claudeDot = 0;                     // появление точки, 0…1
    class QVariantAnimation* m_claudeAnim = nullptr;
    int m_prevClaude = 0;
    bool m_gameLatch = false, m_gameShow = false;
    qint64 m_fullLost = -1;                    // когда полный экран закончился (m_clock)
    Desktops::Info m_prevDesks{4, 1, {}};
};
