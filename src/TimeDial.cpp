#include "TimeDial.h"
#include "Flyout.h"
#include "Lang.h"
#include "Theme.h"
#include "DropWindow.h"
#include "TimerFlyout.h"
#include "WaitLogic.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
    constexpr qreal Omega = 20;      // жёсткость пружины: доезжает примерно за четверть секунды
    constexpr qreal RollMs = 170, FadeMs = 140;
    constexpr int TickMs = 80, CalmMs = 70; // щелчок деления; чаще CalmMs — молчим, чтобы не дрожало
    constexpr int OutMs = 80, BackAtMs = 520, BackMs = 160; // vanish: погас, пауза, вернулся
    constexpr int SegH = 44, SegPad = 3, LineH = 17, TypeMs = 1500;

    QColor withAlpha(QColor c, qreal a)
    {
        c.setAlphaF(static_cast<float>(std::clamp(a, 0.0, 1.0)));
        return c;
    }
    QColor mix(const QColor& a, const QColor& b, qreal k)
    {
        const auto f = [k](float x, float y) { return static_cast<float>(x + (y - x) * k); };
        return QColor::fromRgbF(f(a.redF(), b.redF()), f(a.greenF(), b.greenF()), f(a.blueF(), b.blueF()), f(a.alphaF(), b.alphaF()));
    }
    qreal wrapped(qreal v, qreal lap)
    {
        v = std::fmod(v, lap);
        return v < 0 ? v + lap : v;
    }
}

TimeDial::TimeDial(Flyout* owner, Kind kind)
    : QWidget(owner)
    , m_owner(owner)
    , m_kind(kind)
    , m_part(kind == Kind::Timer ? Part::Minutes : Part::Whole)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::TabFocus); // щелчок по цифрам просит клавиатуру сам
    m_tick.setTimerType(Qt::PreciseTimer);
    connect(&m_tick, &QTimer::timeout, this, &TimeDial::tick);
    m_segs.append(Seg{Part::Hours});
    m_segs.append(Seg{Part::Minutes});
    if (kind == Kind::Timer)
        m_segs.append(Seg{Part::Seconds});
    m_on = kind == Kind::Timer; // у длительности ноль — тоже время
    m_onV = m_on ? 1 : 0;
    m_life.start();
    m_font = m_owner->numFont(kind == Kind::Timer ? 30 : 36);
    retext(false);
    tick();
}

void TimeDial::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    // Самое длинное время не доходит до делений кольца при любом шрифте цифр
    const qreal room = 154.0 * width() / 232;
    const int digits = m_kind == Kind::Timer ? 6 : 4;
    for (int px = m_kind == Kind::Timer ? 30 : 36; px >= 14; --px)
    {
        m_font = m_owner->numFont(px);
        if (digits * cellWidth() + m_segs.size() * 2 * SegPad + (m_segs.size() - 1) * 10 <= room)
            break;
    }
    for (Seg& s : m_segs)
        s.width = segTarget(s);
}

// ---------- время ----------

int TimeDial::unit(Part p) const { return p == Part::Hours ? 3600 : p == Part::Minutes ? 60 : 1; }

int TimeDial::current() const { return m_on ? m_value : m_suggested > 0 ? m_suggested / 60 * 60 : 0; }

TimeDial::Ring TimeDial::ring() const
{
    if (m_kind == Kind::Day)
        return m_part == Part::Minutes ? Ring{60, 59, 1, true, false, false} : Ring{DayMin, DayMin - 5, 5, false, true, false};
    const int u = unit(m_part);
    Ring g{m_part == Part::Hours ? 24.0 : 60.0, qreal((DaySec - current() % u) / u), 1, false, m_part == Part::Hours, m_part == Part::Minutes};
    return g;
}

int TimeDial::units() const
{
    const int v = current();
    if (m_kind == Kind::Day)
        return m_part == Part::Minutes ? v % 60 : v;
    return v / unit(m_part);
}

int TimeDial::withUnits(int u) const
{
    const int v = current();
    if (m_kind == Kind::Day)
        return m_part == Part::Minutes ? v - v % 60 + u : u;
    return u * unit(m_part) + v % unit(m_part);
}

qreal TimeDial::base() const
{
    if (!m_drag)
        return m_on ? units() : 0;
    const Ring g = ring();
    return g.wrap ? m_acc : std::clamp(m_acc, 0.0, g.max);
}

bool TimeDial::animated() const { return m_testMotion || (Theme::motion() && isVisible()); }

void TimeDial::glide(qreal off, const Ring& g)
{
    if (g.wrap)
        off = std::remainder(off, g.lap);
    else if (!g.single && std::abs(off) >= g.lap) // не крутить десятки лишних оборотов
        off = std::fmod(off, g.lap);
    m_off = animated() ? off : 0;
    if (!animated())
        m_vel = 0;
    kick();
    update();
}

void TimeDial::apply(int v, bool on)
{
    const qreal before = m_on ? shown() : 0;
    const bool roll = m_on && on;
    if (on)
    {
        m_dir = v >= m_value ? 1 : -1;
        m_value = v;
    }
    m_on = on;
    m_feel = false; // поставили не рукой — без щелчка
    if (!animated())
        m_onV = on ? 1 : 0;
    retext(roll);
    glide(on ? before - base() : 0, ring());
}

void TimeDial::setValue(int v)
{
    if (m_drag || v == value() || (v < 0 && !m_on))
        return;
    if (v < 0 && m_kind == Kind::Day)
        setPart(Part::Whole);
    apply(std::clamp(v, 0, m_kind == Kind::Timer ? DaySec : DayMin - 1), v >= 0);
}

void TimeDial::setPart(Part p)
{
    if (m_kind == Kind::Day && p != Part::Minutes)
        p = Part::Whole;
    if (p == m_part || m_drag)
        return;
    const qreal turn = m_on ? wrapped(shown() / ring().lap, 1) : 0;
    m_part = p;
    m_buf.clear();
    m_vel = 0;
    m_feel = false;
    m_marks = animated() ? 0 : 1;
    const Ring g = ring();
    // Ручка переезжает с прежнего места короткой дорогой; там, где верх — упор, через него не идёт
    qreal off = m_on ? turn * g.lap - (g.single ? base() : wrapped(base(), g.lap)) : 0;
    if (!g.single)
        off = std::remainder(off, g.lap);
    glide(off, g);
}

void TimeDial::edit(int v)
{
    if (m_on && v == m_value)
        return;
    apply(v, true);
    emit edited(m_value);
}

void TimeDial::nudge(Part p, int n)
{
    const bool wheel = std::exchange(m_wheeled, false); // до возвратов: метка на один раз
    if (m_drag || !isEnabled() || n == 0)
        return;
    if (!m_on)
    {
        if (m_suggested >= 0)
            edit(m_suggested);
        return;
    }
    if (m_kind == Kind::Day)
        edit(std::clamp(m_value + n * (p == Part::Hours ? 60 : p == Part::Whole ? 5 : 1), 0, DayMin - 1));
    else
    {
        const int u = unit(p), rest = m_value % u;
        edit(std::clamp(m_value / u + n, 0, (DaySec - rest) / u) * u + rest); // у края младшие части целы
    }
    m_feel = wheel;
}

void TimeDial::setSub(const QString& text)
{
    if (m_sub == text)
        return;
    m_sub = text;
    update();
}

void TimeDial::setFill(const QColor& c)
{
    if (m_fill == c)
        return;
    m_fill = c;
    update();
}

QString TimeDial::unitName() const
{
    if (!m_on && m_suggested < 0)
        return TXT("без времени");
    switch (m_part)
    {
    case Part::Hours: return TXT("часы");
    case Part::Minutes: return TXT("минуты");
    case Part::Seconds: return TXT("секунды");
    case Part::Whole: break;
    }
    return TXT("сутки");
}

void TimeDial::retext(bool roll)
{
    roll = roll && animated();
    const auto two = [](int v) { return QStringLiteral("%1").arg(v, 2, 10, QLatin1Char('0')); };
    for (Seg& s : m_segs)
    {
        QString now = QStringLiteral("––");
        if (m_on && m_kind == Kind::Timer)
            now = s.part == Part::Hours ? QString::number(m_value / 3600) : two(s.part == Part::Minutes ? m_value / 60 % 60 : m_value % 60);
        else if (m_on)
            now = two(s.part == Part::Hours ? m_value / 60 : m_value % 60);
        if (s.text == now)
            continue;
        s.text = now;
        const int n = static_cast<int>(now.size());
        for (int k = 0; k < std::max(n, static_cast<int>(s.cells.size())); ++k)
        {
            const QChar to = k < n ? now[n - 1 - k] : QChar();
            if (k >= s.cells.size())
                s.cells.append(Cell{});
            Cell& c = s.cells[k];
            if (c.to == to)
                continue;
            // Сменился на полпути (быстро ведут ручку) — прошлый знак дожимаем, новый сразу почти на месте: цифры не отстают
            const bool rush = c.t < 1;
            c.from = c.to;
            c.to = to;
            c.t = !roll ? 1 : rush ? 0.5 : 0;
        }
        if (!roll)
            s.cells.resize(n);
    }
    if (roll) // ручку держат, а часы кадров уже встали — без этого перекат замирал на старой цифре
        kick();
    if (!animated())
        for (Seg& s : m_segs)
            s.width = segTarget(s);
    update();
}

// ---------- кадры ----------

void TimeDial::kick()
{
    if (!animated())
    {
        tick(); // всё сразу на месте
        return;
    }
    if (m_tick.isActive())
        return;
    const qreal hz = screen() ? screen()->refreshRate() : 60;
    m_tick.setInterval(std::clamp(static_cast<int>(1000 / std::max<qreal>(hz, 30)), 4, 16));
    m_clock.restart();
    m_tick.start();
}

void TimeDial::tick()
{
    const bool still = !animated();
    const qreal ms = still ? 1e6 : std::min<qreal>(m_clock.nsecsElapsed() / 1e6, 50), dt = ms / 1000;
    if (!still)
        m_clock.restart();
    bool busy = false;
    if (still)
    {
        m_off = m_vel = 0;
        m_tickAt = m_goneAt = -1000;
    }
    else if (m_off != 0 || m_vel != 0)
    {
        // Пружина без отскока, решение точное: от частоты кадров движение не зависит
        const qreal j = m_vel + Omega * m_off, k = std::exp(-Omega * dt), rest = ring().lap / 20000;
        m_off = (m_off + j * dt) * k;
        m_vel = (m_vel - Omega * j * dt) * k;
        if (std::abs(m_off) < rest && std::abs(m_vel) < rest * 20)
            m_off = m_vel = 0;
        else
            busy = true;
    }
    const auto toward = [&](qreal& v, qreal to) {
        if (v == to)
            return;
        v = v < to ? std::min(to, v + ms / FadeMs) : std::max(to, v - ms / FadeMs);
        busy = busy || v != to;
    };
    toward(m_onV, m_on ? 1 : 0);
    toward(m_grow, m_drag ? 1 : m_hot ? 0.5 : 0);
    toward(m_marks, 1);
    for (Seg& s : m_segs)
    {
        toward(s.act, m_part == s.part ? 1 : 0);
        toward(s.soft, m_part == Part::Whole ? 1 : 0);
        bool rolling = false;
        for (Cell& c : s.cells)
            if (c.t < 1)
            {
                c.t = std::min(1.0, c.t + ms / RollMs);
                rolling = rolling || c.t < 1;
            }
        while (!rolling && !s.cells.isEmpty() && s.cells.last().to.isNull())
            s.cells.removeLast();
        const qreal w = segTarget(s);
        s.width += (w - s.width) * (1 - std::exp(-dt * 18));
        if (still || std::abs(w - s.width) < 0.1)
            s.width = w;
        else
            rolling = true;
        busy = busy || rolling;
    }
    feel(m_life.elapsed());
    busy = busy || m_life.elapsed() - m_tickAt < TickMs || presence(m_life.elapsed() - m_goneAt) < 1;
    if (!busy)
        m_tick.stop();
    update();
}

void TimeDial::vanish()
{
    if (!animated())
        return;
    m_goneAt = m_life.elapsed();
    kick();
    update();
}

qreal TimeDial::presence(qint64 ms)
{
    if (ms < 0 || ms >= BackAtMs + BackMs)
        return 1;
    if (ms < OutMs)
        return 1 - qreal(ms) / OutMs;
    return ms < BackAtMs ? 0 : qreal(ms - BackAtMs) / BackMs;
}

int TimeDial::marks() const { return m_part == Part::Minutes || m_part == Part::Seconds ? 60 : 24; }

void TimeDial::feel(qint64 now)
{
    const Ring g = ring();
    const qreal x = shown() / g.step;
    const int n = static_cast<int>(x >= m_prev ? std::floor(x + 0.15) : std::ceil(x - 0.15)); // запас: на границе не трещит
    m_prev = x;
    if (n == m_seen)
        return;
    m_seen = n;
    if (!m_feel || !animated())
        return;
    const bool calm = now - m_crossAt > CalmMs;
    m_crossAt = now;
    if (!calm)
        return;
    m_tickMark = static_cast<int>(wrapped(std::round(n * g.step / g.lap * marks()), marks()));
    m_tickAt = now;
    kick();
}

void TimeDial::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (m_on && m_value > 0 && Theme::motion()) // открылся — дуга вырастает от нуля
    {
        const Ring g = ring();
        m_vel = 0;
        m_off = -(g.single ? base() : wrapped(base(), g.lap));
        kick();
    }
}

void TimeDial::hideEvent(QHideEvent* e)
{
    m_drag = m_hot = false;
    m_hoverSeg = -1;
    m_tick.stop();
    QWidget::hideEvent(e);
    tick(); // спрятан — всё на месте
}

// ---------- мышь ----------

bool TimeDial::onRing(const QPointF& pos) const
{
    const QPointF d = pos - QRectF(rect()).center();
    const qreal r = std::hypot(d.x(), d.y());
    return r > radius() - thick() * 1.8 && r < radius() + thick() * 1.5;
}

qreal TimeDial::turnAt(const QPointF& pos) const
{
    const QPointF d = pos - QRectF(rect()).center();
    return wrapped(std::atan2(d.x(), -d.y()) / (2 * M_PI), 1);
}

QPointF TimeDial::spot(qreal turn, qreal r) const
{
    const qreal a = turn * 2 * M_PI;
    return QRectF(rect()).center() + QPointF(std::sin(a), -std::cos(a)) * r;
}

int TimeDial::segAt(const QPointF& pos) const
{
    for (int i = 0; i < m_segs.size(); ++i)
        if (segRect(i).adjusted(-3, 0, 3, 0).contains(pos)) // одиночная цифра часов узкая
            return i;
    return -1;
}

void TimeDial::setHot(bool on)
{
    if (m_hot == on)
        return;
    m_hot = on;
    kick();
}

void TimeDial::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || !isEnabled())
        return;
    if (const int i = segAt(e->position()); i >= 0)
    {
        setPart(m_segs[i].part);
        m_buf.clear();
        emit focusAsked();
        update();
        return;
    }
    if (!onRing(e->position()))
        return;
    m_feel = false;
    feel(m_life.elapsed()); // запомнили, на каком делении взялись
    const Ring g = ring();
    const qreal at = turnAt(e->position()) * g.lap, from = m_on ? shown() : 0, v = m_on ? units() : 0;
    const bool knob = m_on && std::abs(std::remainder(at - v, g.lap)) < g.lap / 18;
    // За саму ручку — время не трогаем, пока не повели; в другом месте кольца — тот же час (в секундах — та же минута)
    m_acc = knob ? v : (g.wrap || g.single ? 0 : std::floor(v / g.lap) * g.lap) + at;
    m_last = at;
    m_buf.clear();
    m_drag = true;
    m_vel = 0;
    if (!knob)
    {
        glide(from - base(), g);
        m_dir = m_acc > v ? 1 : -1;
        commit();
    }
    m_feel = true;
    kick();
}

void TimeDial::commit()
{
    const Ring g = ring();
    int u = qRound(m_acc / g.step) * g.step;
    u = g.wrap ? static_cast<int>(wrapped(u, g.lap)) : std::clamp(u, 0, static_cast<int>(g.max));
    const int v = withUnits(u);
    if (m_on && v == m_value)
        return;
    const bool roll = m_on;
    m_value = v;
    m_on = true;
    retext(roll);
    emit edited(v);
}

void TimeDial::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_drag)
    {
        const int seg = isEnabled() ? segAt(e->position()) : -1;
        const bool ringHot = isEnabled() && seg < 0 && onRing(e->position());
        if (seg != m_hoverSeg)
        {
            m_hoverSeg = seg;
            update();
        }
        seg >= 0 || ringHot ? setCursor(Qt::PointingHandCursor) : unsetCursor();
        setHot(ringHot);
        return;
    }
    const QPointF c = e->position() - QRectF(rect()).center();
    if (std::hypot(c.x(), c.y()) < 8) // у самого центра угол скачет
        return;
    const Ring g = ring();
    const qreal at = turnAt(e->position()) * g.lap, d = std::remainder(at - m_last, g.lap);
    m_last = at;
    if (d == 0)
        return;
    m_acc += d; // угол копится: через верх без скачка
    if (!g.wrap)
    {
        // За краем копим не больше круга: вернулись на кольцо — ручка снова под мышью
        while (m_acc < -g.lap)
            m_acc += g.lap;
        while (m_acc > g.max + g.lap)
            m_acc -= g.lap;
    }
    m_dir = d > 0 ? 1 : -1;
    commit();
    feel(m_life.elapsed());
    update();
}

void TimeDial::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || !m_drag)
        return;
    const qreal from = shown();
    m_drag = false;
    m_vel = 0;
    glide(from - base(), ring());
    m_hot = onRing(e->position());
    kick();
    emit released();
}

int TimeDial::notches(QWheelEvent* e)
{
    m_wheel += e->angleDelta().y();
    const int n = m_wheel / 120;
    m_wheel -= n * 120;
    m_wheeled = n != 0;
    return n;
}

void TimeDial::wheelEvent(QWheelEvent* e)
{
    e->accept();
    if (const int n = notches(e))
    {
        const int i = segAt(e->position());
        nudge(i >= 0 ? m_segs[i].part : m_part, n);
    }
}

void TimeDial::leaveEvent(QEvent*)
{
    m_hoverSeg = -1;
    unsetCursor();
    if (!m_drag)
        setHot(false);
    update();
}

// ---------- клавиатура ----------

bool TimeDial::movePart(int d)
{
    int at = 0;
    for (int i = 0; i < m_segs.size(); ++i)
        if (m_segs[i].part == m_part)
            at = i;
    if (at + d < 0 || at + d >= m_segs.size())
        return false;
    setPart(m_segs[at + d].part);
    return true;
}

bool TimeDial::focusNextPrevChild(bool next)
{
    return movePart(next ? 1 : -1) || QWidget::focusNextPrevChild(next);
}

void TimeDial::focusOutEvent(QFocusEvent* e)
{
    m_buf.clear();
    QWidget::focusOutEvent(e);
}

void TimeDial::typed(int digit)
{
    if (digit < 0 && !m_on)
        return;
    if (!m_bufAge.isValid() || m_bufAge.elapsed() > TypeMs)
        m_buf.clear();
    m_bufAge.start();
    if (digit < 0)
        m_buf.chop(1);
    else
    {
        // Минуты таймера можно набрать целиком: «90» — это 1:30
        if (m_buf.size() >= (m_kind == Kind::Timer && m_part == Part::Minutes ? 4 : 2))
            m_buf.clear();
        m_buf += QString::number(digit);
    }
    const int n = m_buf.toInt(), v = current();
    if (m_kind == Kind::Day)
        edit(m_part == Part::Minutes ? v - v % 60 + std::min(59, n) : std::min(23, n) * 60 + (m_on ? v % 60 : 0));
    else if (m_part == Part::Hours)
        edit(std::min(DaySec, n * 3600 + v % 3600));
    else if (m_part == Part::Minutes)
        edit(std::min(DaySec, (n > 59 ? n * 60 : v / 3600 * 3600 + n * 60) + v % 60));
    else
        edit(std::min(DaySec, v - v % 60 + std::min(59, n)));
    if (digit >= 0 && m_part != Part::Minutes && m_part != Part::Seconds && (m_buf.size() == 2 || n > 2)) // второй цифры не будет
        movePart(1);
}

void TimeDial::keyPressEvent(QKeyEvent* e)
{
    const int k = e->key();
    const QString t = e->text();
    if (m_drag || !isEnabled() || (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
        return QWidget::keyPressEvent(e);
    if (t.size() == 1 && t[0] >= QLatin1Char('0') && t[0] <= QLatin1Char('9'))
        typed(t[0].digitValue());
    else if (k == Qt::Key_Backspace || k == Qt::Key_Delete)
        typed(-1);
    else if (k == Qt::Key_Up || k == Qt::Key_Down || k == Qt::Key_PageUp || k == Qt::Key_PageDown)
    {
        m_buf.clear();
        nudge(m_part, (k == Qt::Key_Up || k == Qt::Key_PageUp ? 1 : -1) * (k == Qt::Key_PageUp || k == Qt::Key_PageDown ? 5 : 1));
    }
    else if (k == Qt::Key_Right || (t.size() == 1 && QStringLiteral(":., ").contains(t)))
        movePart(1);
    else if (k == Qt::Key_Left)
        movePart(-1);
    else if (k == Qt::Key_Return || k == Qt::Key_Enter)
        emit entered();
    else
        QWidget::keyPressEvent(e);
}

// ---------- рисование ----------

qreal TimeDial::cellWidth() const { return QFontMetricsF(m_font).horizontalAdvance(QLatin1Char('0')); }

qreal TimeDial::segTarget(const Seg& s) const { return std::max<qreal>(2, s.text.size()) * cellWidth() * (m_kind == Kind::Timer ? qreal(s.text.size()) / std::max<qreal>(2, s.text.size()) : 1) + 2 * SegPad; }

QRectF TimeDial::segRect(int i) const
{
    constexpr qreal Colon = 10;
    qreal total = Colon * (m_segs.size() - 1), x = 0;
    for (int k = 0; k < m_segs.size(); ++k)
    {
        total += m_segs[k].width;
        if (k < i)
            x += m_segs[k].width + Colon;
    }
    const QPointF c = QRectF(rect()).center();
    return QRectF(c.x() - total / 2 + x, c.y() - SegH / 2.0, m_segs[i].width, SegH);
}

void TimeDial::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setOpacity((isEnabled() ? 1 : 0.45) * presence(m_life.elapsed() - m_goneAt));
    const QColor text = Theme::TextColor.color(), meta = Theme::metaText(), fill = m_fill.isValid() ? m_fill : Theme::controlFill();
    const QPointF c = QRectF(rect()).center();
    const Ring g = ring();
    const qreal pw = thick(), r = radius(), v = std::max(0.0, shown());
    const qreal part = g.wrap ? wrapped(shown() / g.lap, 1) : g.single ? std::min(1.0, v / g.lap) : wrapped(v, g.lap) / g.lap;
    const QRectF circle(c.x() - r, c.y() - r, 2 * r, 2 * r);

    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(withAlpha(text, Theme::Light ? 0.13 : 0.14), pw));
    p.drawEllipse(circle);

    // Деления и подписи: минуты и секунды — 60, часы и сутки — 24. Пройденная только что — ярче и крупнее
    const int count = marks(), big = count == 60 ? 15 : 6, mid = count == 60 ? 5 : 1;
    const qreal since = qreal(m_life.elapsed() - m_tickAt) / TickMs;
    const qreal pulse = since >= 0 && since < 1 ? std::sin(since * M_PI) : 0;
    for (int i = 0; i < count; ++i)
    {
        const bool lit = pulse > 0 && i == m_tickMark;
        if (i % big == 0)
        {
            const QPointF s = spot(qreal(i) / count, r - 18);
            p.setFont(m_owner->numFont(lit ? 11 : 10, false));
            p.setPen(withAlpha(lit ? text : meta, (lit ? 1.0 : meta.alphaF()) * m_marks));
            p.drawText(QRectF(s.x() - 12, s.y() - 8, 24, 16), Qt::AlignCenter, QString::number(i));
            continue;
        }
        const qreal d = lit ? 2.4 : i % mid ? 0.7 : 1.2;
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, (lit ? 1.0 : i % mid ? 0.22 : 0.4) * m_marks));
        p.drawEllipse(spot(qreal(i) / count, r - 14), d, d);
    }

    if (m_onV > 0)
    {
        const auto arc = [&](qreal turn, qreal alpha) {
            p.setPen(QPen(withAlpha(fill, fill.alphaF() * alpha * m_onV), pw, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            if (turn >= 0.9999)
                p.drawEllipse(circle);
            else if (turn > 0.0002)
            {
                QPainterPath path; // drawArc считает шестнадцатыми градуса — на медленном ходу видны ступеньки
                path.arcMoveTo(circle, 90);
                path.arcTo(circle, 90, -turn * 360);
                p.drawPath(path);
            }
        };
        if (g.under && v >= g.lap - 1e-6) // пройденный час бледнеет за первые пять минут следующего, а не рывком
            arc(1, 1 - 0.62 * std::min(1.0, part * 12));
        arc(part, 1);
        // Ручка — как бегунок ползунка: цвет текста и зазор цвета панели вокруг
        const qreal kr = (pw / 2 + 2.5 + 1.8 * m_grow + 1.5 * pulse) * (0.6 + 0.4 * m_onV);
        p.setPen(QPen(withAlpha(Flyout::fillColor(m_owner->look()), m_onV), 2));
        p.setBrush(withAlpha(text, m_onV));
        p.drawEllipse(spot(part, r), kr, kr);
    }

    const qreal half = r * 0.7, rad = m_owner->rowRadius();
    p.setFont(m_owner->textFont(Theme::Scale::FontSmall));
    p.setPen(meta);
    p.drawText(QRectF(c.x() - half, c.y() - SegH / 2.0 - LineH - 1, 2 * half, LineH), Qt::AlignCenter, unitName());
    if (!m_sub.isEmpty())
        p.drawText(QRectF(c.x() - half, c.y() + SegH / 2.0 + 1, 2 * half, LineH), Qt::AlignCenter, p.fontMetrics().elidedText(m_sub, Qt::ElideRight, qRound(2 * half)));

    p.setFont(m_font);
    const qreal cw = cellWidth(), slide = QFontMetricsF(m_font).height() * 0.42;
    for (int i = 0; i < m_segs.size(); ++i)
    {
        const Seg& s = m_segs[i];
        const QRectF box = segRect(i);
        p.setPen(Qt::NoPen);
        const qreal soft = m_on ? s.soft : 0;
        if (const qreal plate = std::max(soft, i == m_hoverSeg ? 0.7 : 0.0) * (1 - s.act); plate > 0)
        {
            const QColor back = m_owner->plateColor(i == m_hoverSeg && soft > 0 ? 1 : 0.6, 0);
            p.setBrush(withAlpha(back, back.alphaF() * plate));
            p.drawRoundedRect(box, rad, rad);
        }
        if (s.act > 0)
        {
            const QColor back = Theme::controlFill();
            p.setBrush(withAlpha(back, back.alphaF() * s.act));
            p.drawRoundedRect(box, rad, rad);
        }
        if (i > 0)
        {
            p.setPen(m_on ? text : meta);
            p.drawText(QRectF(box.left() - 10 - 5, box.top() - 2, 20, box.height()), Qt::AlignCenter, QStringLiteral(":"));
        }
        const QColor ink = mix(m_on ? text : meta, Theme::onFill(Theme::controlFill()), s.act);
        p.save();
        p.setClipRect(box);
        qreal x = box.right() - SegPad;
        for (const Cell& cell : s.cells)
        {
            x -= cw;
            const qreal e = 1 - std::pow(1 - cell.t, 3);
            const auto draw = [&](QChar ch, qreal dy, qreal a) {
                if (ch.isNull() || a <= 0)
                    return;
                p.setPen(withAlpha(ink, ink.alphaF() * a));
                p.drawText(QRectF(x - 6, box.top() + dy, cw + 12, box.height()), Qt::AlignCenter, QString(ch));
            };
            if (cell.t < 1)
                draw(cell.from, -m_dir * slide * e, 1 - e);
            draw(cell.to, cell.t < 1 ? m_dir * slide * (1 - e) : 0, cell.t < 1 ? e : 1);
        }
        p.restore();
    }
}

// ---------- проверка ----------

QStringList TimeDial::selfTest(Flyout* owner)
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("циферблат: ") + QString::fromUtf8(what);
    };
    const auto send = [](TimeDial& d, QEvent::Type t, qreal turn) {
        const QPointF at = d.spot(turn, d.radius());
        QMouseEvent e(t, at, d.mapToGlobal(at), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&d, &e);
    };
    const auto drag = [&send](TimeDial& d, qreal from, qreal to) {
        send(d, QEvent::MouseButtonPress, from);
        const int n = std::max(1, qCeil(std::abs(to - from) * 72));
        for (int i = 1; i <= n; ++i)
            send(d, QEvent::MouseMove, from + (to - from) * i / n);
    };
    const auto type = [](TimeDial& d, const QString& s) {
        for (const QChar c : s)
        {
            QKeyEvent e(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
            QCoreApplication::sendEvent(&d, &e);
        }
    };
    const auto hms = [](int h, int m, int s) { return h * 3600 + m * 60 + s; };
    {
        TimeDial d(owner, Kind::Timer);
        d.resize(232, 232);
        int got = -1;
        connect(&d, &TimeDial::edited, &d, [&got](int v) { got = v; });
        check(d.value() == 0 && d.m_segs[0].text == QLatin1String("0") && d.m_segs[2].text == QLatin1String("00"), "таймер начинается с нуля");
        d.setValue(hms(0, 21, 40));
        send(d, QEvent::MouseButtonPress, 21.3 / 60);
        send(d, QEvent::MouseButtonRelease, 21.3 / 60);
        check(got == -1 && d.value() == hms(0, 21, 40), "щелчок по ручке время не меняет");
        drag(d, 21.0 / 60, 33.3 / 60);
        check(got == hms(0, 33, 40) && std::abs(d.shown() - 33.3) < 0.05, "ручка идёт за мышью, шаг — минута, секунды целы");
        d.setValue(0);
        check(d.value() == hms(0, 33, 40), "пока ведут, время снаружи не сбивает");
        send(d, QEvent::MouseButtonRelease, 33.3 / 60);
        check(d.shown() == 33, "отпустили — встала на деление");
        drag(d, 33.0 / 60, 65.0 / 60);
        send(d, QEvent::MouseButtonRelease, 65.0 / 60);
        check(d.value() == hms(1, 5, 40), "круг минут прибавляет час");
        drag(d, 5.0 / 60, -90.0 / 60);
        check(d.value() == 40 && d.shown() == 0, "назад дальше нуля не уходит");
        for (int m = -90; m <= -50; m += 2)
            send(d, QEvent::MouseMove, m / 60.0);
        send(d, QEvent::MouseButtonRelease, -50 / 60.0);
        check(d.value() == hms(0, 10, 40), "вернулись на кольцо — ручка под мышью");
        d.setPart(Part::Seconds);
        check(d.value() == hms(0, 10, 40) && d.shown() == 640, "другая часть время не меняет");
        drag(d, 40.0 / 60, 70.0 / 60);
        send(d, QEvent::MouseButtonRelease, 70.0 / 60);
        check(d.value() == hms(0, 11, 10), "круг секунд прибавляет минуту");
        d.setPart(Part::Hours);
        drag(d, 0, 1.2);
        send(d, QEvent::MouseButtonRelease, 1.2);
        check(d.value() == hms(23, 11, 10), "часы: до 24 не доходит, минуты целы");
        d.nudge(Part::Hours, 5);
        check(d.value() == hms(23, 11, 10), "колесо у края минуты не теряет");
        d.setValue(DaySec);
        d.nudge(Part::Seconds, 1);
        check(d.value() == DaySec, "24 часа — упор");
        d.nudge(Part::Minutes, -1);
        check(d.value() == hms(23, 59, 0), "назад занимает у часов");
        d.setValue(0);
        d.setPart(Part::Minutes);
        type(d, QStringLiteral("21:40"));
        check(d.value() == hms(0, 21, 40) && d.part() == Part::Seconds, "вписали 21:40");
        d.setPart(Part::Minutes);
        type(d, QStringLiteral("90"));
        check(d.value() == hms(1, 30, 40), "90 минут — полтора часа");
        d.setPart(Part::Hours);
        type(d, QStringLiteral("0205"));
        check(d.value() == hms(2, 5, 40), "часы и минуты подряд");
        const QRectF first = d.segRect(0), last = d.segRect(2);
        d.setValue(DaySec);
        check(d.segRect(2).right() - d.segRect(0).left() <= 155 && first.width() < last.width(), "самое длинное время помещается в кольцо");
        int n = 0;
        for (int i = 0; i < 4; ++i)
        {
            QWheelEvent w(QPointF(116, 8), QPointF(116, 8), {}, QPoint(0, 60), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            n += d.notches(&w);
        }
        check(n == 2, "колесо долями деления складывается");
    }
    for (const int dir : {1, -1})
    {
        // Ручку держат давно, часы кадров уже встали — и ведут дальше: цифры обязаны катиться и показывать новое
        TimeDial d(owner, Kind::Timer);
        d.resize(232, 232);
        d.setValue(hms(0, 30, 0));
        d.m_testMotion = true;
        send(d, QEvent::MouseButtonPress, 0.5);
        d.m_tick.stop();
        d.m_grow = 1;
        bool runs = true, fresh = true;
        for (int i = 1; i <= 12; ++i)
        {
            send(d, QEvent::MouseMove, 0.5 + dir * i / 60.0);
            runs = runs && d.m_tick.isActive();
            // Что виднее: проступивший наполовину новый знак или прошлый. Отставать можно не больше чем на одно деление
            const Cell& c = d.m_segs[1].cells[0];
            const int seen = (c.t >= 0.5 ? c.to : c.from).digitValue(), now = d.value() / 60 % 10;
            fresh = fresh && (seen == now || seen == (now - dir + 10) % 10);
        }
        check(runs, dir > 0 ? "ведут вперёд — кадры идут" : "ведут назад — кадры идут");
        check(fresh, dir > 0 ? "быстро вперёд — цифры не отстают" : "быстро назад — цифры не отстают");
        send(d, QEvent::MouseButtonRelease, 0.5 + dir * 12 / 60.0);
    }
    {
        // Щелчок деления: колесо и мышь — да, быстро или поставлено не рукой — нет
        TimeDial d(owner, Kind::Timer);
        d.resize(232, 232);
        d.setValue(hms(0, 10, 0));
        d.m_testMotion = true;
        QWheelEvent w(QPointF(116, 8), QPointF(116, 8), {}, QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&d, &w);
        d.m_tick.stop();
        const auto at = [&d](qreal off, qint64 ms) {
            d.m_off = off;
            d.feel(ms);
            return d.m_tickAt;
        };
        check(at(0, 1000) == 1000 && d.m_tickMark == 11, "колесо: прошли деление — щелчок");
        check(at(1, 1030) == 1000, "деления чаще 70 мс — молчит");
        check(at(2, 1200) == 1200 && d.m_tickMark == 13, "снова не спеша — щёлкает");
        d.setValue(hms(0, 20, 0));
        d.m_tick.stop();
        check(at(0, 2000) == 1200, "поставили не рукой — без щелчка");
        d.m_off = 0;
        d.m_crossAt = d.m_tickAt = -1000;
        send(d, QEvent::MouseButtonPress, 20.0 / 60);
        send(d, QEvent::MouseMove, 21.0 / 60);
        check(d.m_tickMark == 21 && d.m_tickAt >= 0, "мышью через деление — щелчок");
        send(d, QEvent::MouseButtonRelease, 21.0 / 60);
    }
    {
        // Запуск: вместе со started окошко говорит, откуда и каким цветом лететь капле
        TimerFlyout f(TaskbarLook{}, [](int) { return QColor(Qt::red); });
        TimeDial* d = f.findChild<TimeDial*>();
        QRect ring;
        QColor color;
        qint64 ran = 0;
        connect(&f, &TimerFlyout::started, &f, [&ran](const QString&, qint64 ms, int) { ran = ms; });
        connect(&f, &TimerFlyout::launched, &f, [&](const QRect& r, const QColor& c) {
            ring = r;
            color = c;
        });
        d->setValue(60);
        emit d->entered();
        check(ran == 60000 && color == QColor(Qt::red) && ring.width() == ring.height() && ring.width() > d->width() - 12 && d->value() == 0,
              "запуск: таймер сразу, капле — кольцо и цвет");
        d->m_testMotion = true;
        d->vanish();
        d->m_tick.stop();
        check(d->m_goneAt >= 0 && presence(0) == 1 && presence(300) == 0 && presence(600) > 0 && presence(600) < 1 && presence(700) == 1,
              "круг гаснет и через полсекунды возвращается");
    }
    {
        const QRect from(100, 100, 224, 224);
        const QPoint to(900, 1050);
        const QRect area = DropWindow::area(from, to);
        bool inside = area.contains(from);
        for (int t = 260; t <= 820; t += 10)
        {
            const PanelWait::Drop drop = PanelWait::drop(t, from, to, false, DropWindow::Arc, 260, 820);
            inside = inside && area.contains(drop.c.toPoint());
        }
        check(inside, "путь капли помещается в её окно");
        const bool was = std::exchange(Theme::MotionOn, false);
        bool landed = false;
        DropWindow::fly(from, [to] { return to; }, Qt::red, 260, 820, [&landed] { landed = true; });
        Theme::MotionOn = was;
        check(landed, "без анимаций капля прилетает сразу");
    }
    {
        TimeDial d(owner, Kind::Day);
        d.resize(232, 232);
        d.setSuggested(12 * 60 + 30);
        check(d.value() == -1 && d.m_segs[0].text == QStringLiteral("––"), "времени нет");
        d.nudge(Part::Whole, 1);
        check(d.value() == 750, "колесо начинает с предложенного времени");
        d.setValue(-1);
        drag(d, 0.4, 1102.0 / 1440);
        send(d, QEvent::MouseButtonRelease, 1102.0 / 1440);
        check(d.value() == 1100, "сутки — по пять минут");
        drag(d, 1100.0 / 1440, 1.1);
        send(d, QEvent::MouseButtonRelease, 1.1);
        check(d.value() == 1435, "за полночь не уходит");
        d.setValue(1100);
        d.setPart(Part::Minutes);
        drag(d, 20.0 / 60, 67.0 / 60);
        send(d, QEvent::MouseButtonRelease, 67.0 / 60);
        check(d.value() == 18 * 60 + 7, "точные минуты: 18:07, час не меняется");
        d.setPart(Part::Hours);
        check(d.part() == Part::Whole, "часы — это круг суток");
        type(d, QStringLiteral("0915"));
        check(d.value() == 555, "вписали 0915");
        d.setValue(-1);
        check(d.part() == Part::Whole, "времени нет — снова сутки");
    }
    return bad;
}
