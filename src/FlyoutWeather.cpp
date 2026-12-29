#include "FlyoutWeather.h"
#include "Lang.h"
#include "Theme.h"

#include <QFontMetrics>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

using FullDay = WeatherWidget::FullDay;
using Hour = WeatherWidget::Hour;

namespace
{
    constexpr int W = WeatherFlyout::InnerW;
    constexpr int HeadH = 56;
    constexpr int NoteY = HeadH + 2, NoteH = 22;
    constexpr int ChartY = NoteY + NoteH + 4, ChartH = 150; // поле графика, подписи часов — под ним
    constexpr int AxisH = 20;
    constexpr int CurveTop = 40, CurveBottom = 106;         // между ними ходит линия; ниже — дождь
    constexpr int FactsY = ChartY + ChartH + AxisH + 8, FactH = 36;
    constexpr int DaysY = FactsY + 2 * FactH + 14, RowH = 30;
    constexpr int GrowMs = 420, GrowStep = 35;
    constexpr double SidePad = 6;

    QColor withAlpha(QColor c, qreal a)
    {
        c.setAlphaF(std::clamp(a, 0.0, 1.0));
        return c;
    }

    QString deg(double v)
    {
        return QString::number(qRound(v)).replace(QLatin1Char('-'), QChar(0x2212)) + QChar(0x00B0);
    }

    QString clock(int minutes)
    {
        return QStringLiteral("%1:%2").arg(minutes / 60).arg(minutes % 60, 2, 10, QLatin1Char('0'));
    }

    QString hourText(int h)
    {
        return QStringLiteral("%1:00").arg(h % 24, 2, 10, QLatin1Char('0'));
    }

    QColor rainColor()
    {
        return Theme::Light ? QColor(44, 116, 214) : QColor(106, 169, 255);
    }

    // Холодное — синее, тёплое — жёлтое: цвет зависит от самой температуры, а не от недели
    QColor warmth(double t)
    {
        struct Stop { double t; int r, g, b; };
        static constexpr Stop stops[] = {{-25, 111, 143, 232}, {-10, 109, 180, 240}, {0, 127, 211, 220}, {10, 134, 207, 154}, {20, 214, 207, 108}, {28, 243, 187, 85}, {36, 236, 138, 94}};
        const Stop *a = &stops[0], *b = a;
        for (const Stop& s : stops)
        {
            b = &s;
            if (t <= s.t)
                break;
            a = &s;
        }
        const double k = b->t > a->t ? std::clamp((t - a->t) / (b->t - a->t), 0.0, 1.0) : 0;
        const QColor c(qRound(a->r + (b->r - a->r) * k), qRound(a->g + (b->g - a->g) * k), qRound(a->b + (b->b - a->b) * k));
        return Theme::Light ? c.darker(125) : c;
    }

    QString uvWord(int uv)
    {
        return uv < 3 ? TXT("низкий") : uv < 6 ? TXT("средний") : uv < 8 ? TXT("высокий") : TXT("очень высокий");
    }

    double xOf(double h) { return SidePad + h / 24 * (W - 2 * SidePad); }
}

QList<FullDay> WeatherFlyout::usable(const WeatherWidget::Cached& weather, const QDate& today)
{
    QList<FullDay> out;
    if (weather.ok)
        for (const FullDay& f : weather.w.week)
            if (f.hours.size() >= 2 && QDate::fromString(f.d.date, Qt::ISODate) >= today)
                out << f;
    return out;
}

bool WeatherFlyout::available(const WeatherWidget::Cached& weather, const QDate& today)
{
    return !usable(weather, today).isEmpty();
}

WeatherFlyout::WeatherFlyout(const TaskbarLook& look, const QDateTime& now, const WeatherWidget::Cached& weather, int room)
    : Flyout(look, QStringLiteral("weather"))
    , m_now(now)
{
    setMouseTracking(true);
    setAccessibleName(TXT("Подробная погода"));
    m_week = usable(weather, now.date());
    if (m_week.isEmpty()) // без данных окно не открывают; пустой день — чтобы не упасть
        m_week << FullDay{{now.date().toString(Qt::ISODate)}, -1, -1, -1, -1, {Hour{}}};
    m_rows = static_cast<int>(m_week.size());
    if (room > 0) // низкий экран: меньше дней, но график целый
        m_rows = std::clamp((room - 2 * Pad - DaysY) / RowH, std::min(MinDays, m_rows), m_rows);
    m_tick.setTimerType(Qt::PreciseTimer);
    m_tick.setInterval(8);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        const double dt = std::min<qint64>(m_clock.restart(), 50);
        const bool moving = step(dt);
        if (!moving && grow(m_rows - 1) >= 1)
        {
            if (m_fall <= 0 || !animated())
                m_tick.stop();
            else if (m_tick.interval() != 16) // движутся только капли — хватает 60 кадров
                m_tick.setInterval(16);
        }
        else if (m_tick.interval() != 8)
            m_tick.setInterval(8);
        update();
    });
    m_life.start();
    setInnerSize(QSize(W, DaysY + m_rows * RowH));
    setWeather(weather);
    m_shown = goal();
}

void WeatherFlyout::setWeather(const WeatherWidget::Cached& weather)
{
    const QList<FullDay> week = usable(weather, m_now.date());
    if (week.isEmpty())
        return;
    const QDate was = day();
    m_week = week;
    m_rows = std::min(m_rows, static_cast<int>(week.size()));
    m_at = weather.at;
    m_temp = weather.w.temp;
    m_feels = weather.w.feels;
    m_code = weather.w.code;
    m_light = weather.w.day;
    m_day = 0;
    for (int i = 0; i < m_rows; ++i)
        if (QDate::fromString(m_week[i].d.date, Qt::ISODate) == was)
            m_day = i;
    retarget();
}

void WeatherFlyout::setNow(const QDateTime& now)
{
    const bool moved = now.date() != m_now.date() || now.time().minute() != m_now.time().minute();
    m_now = now;
    if (moved)
        retarget();
}

QDate WeatherFlyout::day() const
{
    return QDate::fromString(cur().d.date, Qt::ISODate);
}

void WeatherFlyout::setDay(const QDate& date)
{
    for (int i = 0; i < m_rows; ++i)
        if (i != m_day && QDate::fromString(m_week[i].d.date, Qt::ISODate) == date)
        {
            m_day = i;
            m_hour = -1;
            retarget();
            emit dayChanged();
            return;
        }
}

void WeatherFlyout::setHour(int hour)
{
    hour = std::clamp(hour, -1, 23);
    if (hour == m_hour)
        return;
    m_hour = hour;
    retarget();
}

bool WeatherFlyout::isToday() const { return day() == m_now.date(); }

int WeatherFlyout::shownHour() const
{
    return m_hour >= 0 ? m_hour : isToday() ? m_now.time().hour() : 15;
}

const Hour& WeatherFlyout::hourData(int h) const
{
    const QList<Hour>& hours = cur().hours;
    const Hour* best = &hours.first();
    for (const Hour& x : hours)
        if (std::abs(x.hour - h) < std::abs(best->hour - h))
            best = &x;
    return *best;
}

WeatherFlyout::Line WeatherFlyout::spread(const FullDay& d, const FullDay* next, bool rain)
{
    Line out{};
    std::array<bool, 25> have{};
    const auto put = [&](int at, const Hour& h) {
        out[at] = rain ? std::max(0.0, h.mm) : h.t;
        have[at] = true;
    };
    for (const Hour& h : d.hours)
        put(std::clamp(h.hour, 0, 23), h);
    if (next && !next->hours.isEmpty() && next->hours.first().hour == 0)
        put(24, next->hours.first());
    int last = -1;
    for (int i = 0; i < 25; ++i)
    {
        if (!have[i])
            continue;
        for (int k = last + 1; k < i; ++k) // дождь в дыру не придумываем
            out[k] = rain ? 0 : last < 0 ? out[i] : out[last] + (out[i] - out[last]) * (k - last) / (i - last);
        last = i;
    }
    for (int k = last + 1; k < 25; ++k)
        out[k] = rain || last < 0 ? 0 : out[last];
    return out;
}

QList<WeatherFlyout::Fact> WeatherFlyout::facts() const
{
    const FullDay& f = cur();
    const Hour& h = hourData(shownHour());
    double wind = h.wind, hum = h.hum, uv = h.uv, mm = h.mm;
    int dir = h.dir;
    if (whole())
    {
        int n = 0;
        hum = 0;
        for (const Hour& x : f.hours)
        {
            if (x.wind > wind)
            {
                wind = x.wind;
                dir = x.dir;
            }
            if (x.hum >= 0)
            {
                hum += x.hum;
                ++n;
            }
        }
        hum = n ? hum / n : -1;
        uv = f.uv;
        mm = f.mm;
    }
    const QString none = QStringLiteral("—");
    const QLocale loc = Lang::locale();
    const int shownUv = qRound(uv);
    return {
        {TXT("Ветер"), wind < 0 ? none : (whole() ? TXT("до %1 км/ч") : TXT("%1 км/ч")).arg(qRound(wind)), wind / 60, wind < 0 ? -1 : dir},
        {TXT("Влажность"), hum < 0 ? none : QStringLiteral("%1%").arg(qRound(hum)), hum / 100},
        {TXT("УФ-индекс"), uv < 0 ? none : QStringLiteral("%1, %2").arg(shownUv).arg(uvWord(shownUv)), uv / 11},
        {whole() ? TXT("Осадки за день") : TXT("Осадки за час"), mm < 0 ? none : TXT("%1 мм").arg(mm < 0.05 ? QStringLiteral("0") : loc.toString(mm, 'f', mm < 10 ? 1 : 0)), mm / (whole() ? 30 : 7)},
    };
}

WeatherFlyout::Look WeatherFlyout::goal() const
{
    Look g;
    const FullDay* next = m_day + 1 < m_week.size() ? &m_week[m_day + 1] : nullptr;
    g.t = spread(cur(), next, false);
    g.mm = spread(cur(), next, true);
    const auto [lo, hi] = std::minmax_element(g.t.begin(), g.t.end());
    g.lo = *lo;
    g.hi = *hi;
    const double now = m_now.time().hour() + m_now.time().minute() / 60.0;
    g.past = isToday() ? now : 0;
    g.x = m_hour >= 0 ? m_hour : isToday() ? now : 15;
    g.on = whole() ? 0 : 1;
    const bool sun = cur().rise >= 0 && cur().set > cur().rise; // за полярным кругом ночь не рисуем
    g.rise = sun ? cur().rise / 60.0 : 0;
    g.set = sun ? cur().set / 60.0 : 24;
    const QList<Fact> f = facts();
    for (int i = 0; i < 4; ++i)
        g.gauge[i] = std::clamp(f[i].part, 0.0, 1.0);
    return g;
}

bool WeatherFlyout::animated() const { return Theme::motion() && isVisible(); }

void WeatherFlyout::retarget()
{
    if (!animated())
    {
        m_shown = goal();
        m_fall = 0;
        update();
        return;
    }
    if (!m_tick.isActive())
    {
        m_clock.start();
        m_tick.start();
    }
}

bool WeatherFlyout::step(double dt)
{
    const Look g = goal();
    bool moving = false;
    const auto go = [&](double& v, double to, double tau, double eps) {
        const double n = v + (to - v) * (1 - std::exp(-dt / tau));
        const bool away = std::abs(to - n) > eps;
        v = away ? n : to;
        moving |= away;
    };
    for (int i = 0; i < 25; ++i)
    {
        go(m_shown.t[i], g.t[i], 85, 0.02);
        go(m_shown.mm[i], g.mm[i], 85, 0.01);
    }
    go(m_shown.lo, g.lo, 85, 0.02);
    go(m_shown.hi, g.hi, 85, 0.02);
    go(m_shown.past, g.past, 85, 0.01);
    go(m_shown.rise, g.rise, 85, 0.01);
    go(m_shown.set, g.set, 85, 0.01);
    go(m_shown.x, g.x, 38, 0.01);
    go(m_shown.on, g.on, 60, 0.01);
    for (int i = 0; i < 4; ++i)
        go(m_shown.gauge[i], g.gauge[i], 65, 0.002);
    go(m_fall, falling() ? 1 : 0, 140, 0.01);
    return moving;
}

bool WeatherFlyout::falling() const { return !whole() && hourData(shownHour()).mm >= 0.1; }

// Капли падают от линии температуры на свой синий столбик: чем сильнее дождь, тем их больше. Снег медленнее и покачивается
void WeatherFlyout::paintFall(QPainter& p)
{
    if (m_fall <= 0)
        return;
    const Look& s = m_shown;
    const double now = (m_frozen >= 0 ? m_frozen : m_life.elapsed()) / 1000.0;
    const double cell = (W - 2 * SidePad) / 24, most = std::max(4.0, *std::max_element(s.mm.begin(), s.mm.end()));
    // Постоянное «случайное» число капли: место и скорость не скачут от кадра к кадру
    const auto rnd = [](int n) { const double v = std::sin(n * 127.1 + 11.7) * 43758.5453; return v - std::floor(v); };
    for (int h = 0; h < 24; ++h)
    {
        if (s.mm[h] < 0.1)
            continue;
        const int code = hourData(h).code;
        const bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
        const double line = CurveBottom - (std::min(s.t[h], s.t[h + 1]) - s.lo) / std::max(1.0, s.hi - s.lo) * (CurveBottom - CurveTop);
        const double top = line + 7, bottom = ChartH - std::max(3.0, s.mm[h] / most * 34) - 1;
        if (bottom - top < 10)
            continue;
        const double close = std::clamp(1 - std::abs(h - s.x) / 3, 0.0, 1.0); // у мыши капли ярче
        const int count = std::clamp(qRound(1.5 + s.mm[h] * 0.9), 2, 6);
        for (int i = 0; i < count; ++i)
        {
            const int id = h * 16 + i;
            const double speed = snow ? 14 + 8 * rnd(id + 400) : 95 + 45 * rnd(id + 400); // px в секунду
            const double way = bottom - top, part = std::fmod(now * speed / way + rnd(id), 1.0);
            const double edge = std::clamp(std::min(part, 1 - part) * 6, 0.0, 1.0);
            const QColor c = withAlpha(rainColor(), m_fall * edge * (0.4 + 0.5 * close));
            double x = xOf(h) + 2 + rnd(id + 800) * (cell - 4);
            const double y = top + part * way;
            if (snow)
            {
                x += std::sin(now * 1.6 + id) * 1.6;
                p.setPen(Qt::NoPen);
                p.setBrush(c);
                p.drawEllipse(QPointF(x, y), 1.4, 1.4);
            }
            else
            {
                p.setPen(QPen(c, 1.2, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(QPointF(x, std::max(top, y - 6)), QPointF(x, y));
            }
        }
    }
}

double WeatherFlyout::grow(int i) const
{
    if (!m_born.isValid())
        return 1;
    const double x = std::clamp((m_born.elapsed() - i * GrowStep) / double(GrowMs), 0.0, 1.0);
    return 1 - std::pow(1 - x, 3);
}

int WeatherFlyout::hourAt(const QPoint& pt) const
{
    if (!QRect(0, ChartY, W, ChartH + AxisH).contains(pt))
        return -1;
    return std::clamp(qRound((pt.x() - SidePad) / (W - 2 * SidePad) * 24), 0, 23);
}

QRect WeatherFlyout::rowRect(int i) const { return QRect(-6, DaysY + i * RowH, W + 12, RowH); }

int WeatherFlyout::rowAt(const QPoint& pt) const
{
    for (int i = 0; i < m_rows; ++i)
        if (rowRect(i).contains(pt))
            return i;
    return -1;
}

void WeatherFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pt = e->position().toPoint() - innerOrigin();
    setHour(hourAt(pt));
    if (const int row = rowAt(pt); row != m_hoverRow)
    {
        m_hoverRow = row;
        row >= 0 ? setCursor(Qt::PointingHandCursor) : unsetCursor();
        update();
    }
}

void WeatherFlyout::mousePressEvent(QMouseEvent*) {}

void WeatherFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (const int row = rowAt(e->position().toPoint() - innerOrigin()); row >= 0)
        setDay(QDate::fromString(m_week[row].d.date, Qt::ISODate));
}

void WeatherFlyout::leaveEvent(QEvent* e)
{
    m_hoverRow = -1;
    unsetCursor();
    setHour(-1);
    update();
    QWidget::leaveEvent(e);
}

// Колесо листает дни: вниз — следующий
void WeatherFlyout::wheelEvent(QWheelEvent* e)
{
    e->accept();
    m_wheel += e->angleDelta().y();
    const int turns = m_wheel / 120;
    m_wheel -= turns * 120;
    if (!turns)
        return;
    setDay(QDate::fromString(m_week[std::clamp(m_day - turns, 0, m_rows - 1)].d.date, Qt::ISODate));
    setHour(hourAt(e->position().toPoint() - innerOrigin())); // мышь осталась на графике — показываем её час и в новом дне
}

void WeatherFlyout::paintEvent(QPaintEvent* e)
{
    if (!m_born.isValid() && animated()) // полоски растут с первого кадра на экране
    {
        m_born.start();
        m_clock.start();
        m_tick.start();
    }
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.translate(innerOrigin());
    paintHead(p);
    paintChart(p);
    paintFacts(p);
    paintDays(p);
}

void WeatherFlyout::paintHead(QPainter& p)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const FullDay& f = cur();
    const Hour& h = hourData(shownHour());
    const bool now = m_hour < 0 && isToday(), all = whole();
    const int code = all ? f.d.code : now ? m_code : h.code;
    const bool light = all || (now ? m_light : f.rise < 0 || f.set <= f.rise || (h.hour * 60 >= f.rise - 30 && h.hour * 60 < f.set));
    WeatherWidget::drawWeather(p, QRectF(0, 2, 50, 50), code, light);

    const QFont big = numFont(38, true);
    const QString t = deg(all ? f.d.mx : now ? m_temp : h.t);
    const int tx = 62, tw = QFontMetrics(big).horizontalAdvance(t);
    p.setFont(big);
    p.setPen(text);
    p.drawText(QRect(tx, 0, tw + 4, HeadH), Qt::AlignLeft | Qt::AlignVCenter, t);

    const int x = tx + tw + 14, room = W - x;
    p.setFont(textFont(15, true));
    p.drawText(QRect(x, 8, room, 20), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(WeatherWidget::describe(code), Qt::ElideRight, room));
    p.setFont(textFont(12));
    p.setPen(sub);
    const QString second = all ? TXT("Ночью %1").arg(deg(f.d.mn)) : TXT("Ощущается %1").arg(deg(now ? m_feels : h.feels));
    p.drawText(QRect(x, 29, room, 18), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(second, Qt::ElideRight, room));

    // Когда осадки: самый мокрый код дня и часы от первого до последнего; прошедшее сегодня не считаем
    int from = -1, to = -1, wet = -1;
    bool some = false; // столбики на графике есть, но вероятность мала
    for (const Hour& x2 : f.hours)
    {
        some = some || (x2.mm > 0.04 && (!isToday() || x2.hour >= m_now.time().hour()));
        if (x2.mm >= 0.1 && (x2.pop < 0 || x2.pop >= 30) && (!isToday() || x2.hour >= m_now.time().hour()))
        {
            if (from < 0)
                from = x2.hour;
            to = x2.hour + 1;
            wet = x2.code >= 51 ? std::max(wet, x2.code) : wet;
        }
    }
    const QString rain = from < 0 ? (some ? TXT("Осадки маловероятны") : TXT("Без осадков")) : QStringLiteral("%1: %2–%3").arg(wet >= 0 ? WeatherWidget::describe(wet) : TXT("Осадки")).arg(hourText(from), hourText(to));
    const QLocale loc = Lang::locale();
    QString when = isToday() ? TXT("Сегодня") : loc.standaloneDayName(day().dayOfWeek());
    if (!when.isEmpty())
        when[0] = when[0].toUpper();
    QString at; // час под мышью — отдельно, жирным
    if (m_hour >= 0)
    {
        when += QStringLiteral(", ");
        at = hourText(m_hour);
    }
    else if (isToday()) // сеть молчит больше часа — честно говорим, от какого времени данные
        when = m_now.toSecsSinceEpoch() - m_at > 3600 ? TXT("Данные от %1").arg(QDateTime::fromSecsSinceEpoch(m_at).toString(QStringLiteral("dd.MM HH:mm"))) : when + QStringLiteral(", ") + TXT("сейчас");
    const QFont strong = numFont(13, true);
    const int aw = at.isEmpty() ? 0 : QFontMetrics(strong).horizontalAdvance(at) + 3;
    p.setFont(strong);
    p.setPen(text);
    p.drawText(QRect(W - aw, NoteY, aw, NoteH), Qt::AlignRight | Qt::AlignVCenter, at);
    p.setFont(textFont(12));
    p.setPen(sub);
    // +3: у строки ровно по своей ширине Qt срезает конец многоточием
    const int nw = std::min(p.fontMetrics().horizontalAdvance(when) + 3, W / 2), ww = nw + aw;
    p.drawText(QRect(W - ww, NoteY, nw, NoteH), Qt::AlignRight | Qt::AlignVCenter, p.fontMetrics().elidedText(when, Qt::ElideRight, nw));
    p.setFont(textFont(13, from >= 0));
    p.setPen(from >= 0 ? text : sub);
    p.drawText(QRect(0, NoteY, W - ww - 10, NoteH), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(rain, Qt::ElideRight, W - ww - 10));
}

void WeatherFlyout::paintChart(QPainter& p)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const Look& s = m_shown;
    p.save();
    p.translate(0, ChartY);
    const auto yOf = [&s](double t) { return CurveBottom - (t - s.lo) / std::max(1.0, s.hi - s.lo) * (CurveBottom - CurveTop); };

    // Ночь — чуть темнее, у границ — время восхода и заката
    const QColor night = Theme::Light ? QColor(10, 20, 40, 16) : QColor(0, 0, 0, 56);
    p.setPen(Qt::NoPen);
    p.setBrush(night);
    const double left = xOf(s.rise), right = xOf(s.set);
    if (s.rise > 0.05)
        p.drawRoundedRect(QRectF(0, 0, left, ChartH), rowRadius(), rowRadius());
    if (s.set < 23.95)
        p.drawRoundedRect(QRectF(right, 0, W - right, ChartH), rowRadius(), rowRadius());
    const QFont tiny = numFont(11, false);
    p.setFont(tiny);
    p.setPen(sub);
    if (cur().rise >= 0 && cur().set > cur().rise)
    {
        const QString a = clock(cur().rise), b = clock(cur().set);
        const int aw = p.fontMetrics().horizontalAdvance(a), bw = p.fontMetrics().horizontalAdvance(b);
        const double ax = left - 6 - aw >= 2 ? left - 6 - aw : left + 6, bx = right + 6 + bw <= W - 2 ? right + 6 : right - 6 - bw;
        p.drawText(QRectF(ax, 4, aw + 2, 14), Qt::AlignLeft | Qt::AlignVCenter, a);
        p.drawText(QRectF(bx, 4, bw + 2, 14), Qt::AlignLeft | Qt::AlignVCenter, b);
    }

    // Дождь столбиками от нижнего края
    const double cell = (W - 2 * SidePad) / 24, most = std::max(4.0, *std::max_element(s.mm.begin(), s.mm.end()));
    p.setPen(Qt::NoPen);
    for (int h = 0; h < 24; ++h)
        if (s.mm[h] > 0.04)
        {
            const double tall = std::max(3.0, s.mm[h] / most * 34);
            p.setBrush(withAlpha(rainColor(), h + 1 <= s.past ? 0.35 : 0.85));
            p.drawRoundedRect(QRectF(xOf(h) + 1.5, ChartH - tall, cell - 3, tall), 2, 2);
        }

    paintFall(p);

    // Температура: прошедшее бледнее
    std::array<QPointF, 25> pt;
    for (int i = 0; i < 25; ++i)
        pt[i] = QPointF(xOf(i), yOf(s.t[i]));
    QPainterPath line(pt[0]);
    for (int i = 0; i < 24; ++i)
    {
        const QPointF a = pt[std::max(0, i - 1)], b = pt[i], c = pt[i + 1], d = pt[std::min(24, i + 2)];
        line.cubicTo(b + (c - a) / 6, c - (d - b) / 6, c);
    }
    p.setBrush(Qt::NoBrush);
    const double cut = xOf(s.past);
    if (s.past > 0.02)
    {
        p.save();
        p.setClipRect(QRectF(0, 0, cut, ChartH), Qt::IntersectClip);
        p.setPen(QPen(withAlpha(sub, 0.55), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line);
        p.restore();
    }
    p.save();
    p.setClipRect(QRectF(s.past > 0.02 ? cut : 0, 0, W, ChartH), Qt::IntersectClip);
    p.setPen(QPen(Theme::controlFill(), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(line);
    p.restore();

    const auto label = [&](double x, double y, const QString& t, const QFont& f, const QColor& c) {
        p.setFont(f);
        p.setPen(c);
        const double w = p.fontMetrics().horizontalAdvance(t) + 2;
        p.drawText(QRectF(std::clamp(x - w / 2, 2.0, W - 2 - w), y, w, 16), Qt::AlignCenter, t);
    };
    // Подписи самого тёплого и самого холодного часа; рядом с точкой мыши уступают ей
    const auto [loIt, hiIt] = std::minmax_element(s.t.begin(), s.t.begin() + 24);
    for (const auto it : {loIt, hiIt})
    {
        const int i = static_cast<int>(it - s.t.begin());
        const double away = std::clamp((std::abs(xOf(i) - xOf(s.x)) - 26) / 14, 0.0, 1.0);
        const double a = 1 - s.on * (1 - away);
        if (a > 0.01)
            label(xOf(i), yOf(*it) - 21, deg(*it), tiny, withAlpha(sub, sub.alphaF() * a));
    }
    if (s.on > 0.01)
    {
        const int i = std::clamp(static_cast<int>(s.x), 0, 23);
        const double t = s.t[i] + (s.t[i + 1] - s.t[i]) * (s.x - i), x = xOf(s.x), y = yOf(t);
        p.setPen(QPen(withAlpha(sub, 0.5 * s.on), 1));
        p.drawLine(QPointF(x, y + 7), QPointF(x, ChartH));
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, s.on));
        p.drawEllipse(QPointF(x, y), 4.5, 4.5);
        const bool now = m_hour < 0 && isToday();
        label(x, y - 24, deg(now ? m_temp : hourData(shownHour()).t), numFont(13, true), withAlpha(text, s.on));
    }
    // Время под линией едет вместе с ней; цифры оси рядом с ним гаснут
    const QFont timeFont = numFont(13, true);
    const QString time = m_hour >= 0 ? hourText(m_hour) : m_now.time().toString(QStringLiteral("HH:mm"));
    const double timeW = QFontMetrics(timeFont).horizontalAdvance(time) + 4;
    const double timeX = std::clamp(xOf(s.x) - timeW / 2, 0.0, W - timeW);
    p.setFont(tiny);
    for (const int h : {0, 6, 12, 18, 24})
    {
        const QString t = QString::number(h);
        const double w = p.fontMetrics().horizontalAdvance(t) + 2, x = std::clamp(xOf(h) - w / 2, SidePad, W - SidePad - w);
        const double gap = std::max(timeX - (x + w), x - (timeX + timeW));
        p.setPen(withAlpha(sub, sub.alphaF() * (1 - s.on * (1 - std::clamp((gap - 4) / 10, 0.0, 1.0)))));
        p.drawText(QRectF(x, ChartH + 3, w, AxisH - 4), Qt::AlignCenter, t);
    }
    if (s.on > 0.01)
    {
        p.setFont(timeFont);
        p.setPen(withAlpha(text, s.on));
        p.drawText(QRectF(timeX, ChartH + 1, timeW, AxisH), Qt::AlignCenter, time);
    }
    p.restore();
}

void WeatherFlyout::paintFacts(QPainter& p)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    p.setPen(QPen(withAlpha(sub, 0.25), 1));
    p.drawLine(QPointF(0, FactsY - 0.5), QPointF(W, FactsY - 0.5));
    p.drawLine(QPointF(0, DaysY - 5.5), QPointF(W, DaysY - 5.5));
    const QList<Fact> list = facts();
    const int colW = (W - 24) / 2;
    for (int i = 0; i < 4; ++i)
    {
        const int x = i % 2 * (colW + 24), y = FactsY + 5 + i / 2 * FactH;
        const Fact& f = list[i];
        p.setFont(textFont(12, true));
        const int vw = std::min(p.fontMetrics().horizontalAdvance(f.value) + 2, colW * 2 / 3);
        p.setPen(text);
        p.drawText(QRect(x + colW - vw, y, vw, 18), Qt::AlignRight | Qt::AlignVCenter, p.fontMetrics().elidedText(f.value, Qt::ElideRight, vw));
        int rest = colW - vw - 6;
        if (f.dir >= 0) // стрелка — куда дует
        {
            p.save();
            p.translate(x + colW - vw - 11, y + 9.5);
            p.rotate(f.dir + 180);
            p.setPen(QPen(text, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(QPointF(0, 4.5), QPointF(0, -4.5));
            p.drawPolyline(QPolygonF{QPointF(-3, -1.5), QPointF(0, -4.5), QPointF(3, -1.5)});
            p.restore();
            rest -= 18;
        }
        p.setFont(textFont(12));
        p.setPen(sub);
        p.drawText(QRect(x, y, rest, 18), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(f.name, Qt::ElideRight, rest));
        // Тонкий ползунок без нажатия: заметно мельче настоящих
        const double part = m_shown.gauge[i], cy = y + 24, knob = x + 4.5 + part * (colW - 9);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, Theme::Light ? 0.14 : 0.17));
        p.drawRoundedRect(QRectF(x, cy - 1.5, colW, 3), 1.5, 1.5);
        p.setBrush(withAlpha(Theme::controlFill(), 0.75));
        p.drawRoundedRect(QRectF(x, cy - 1.5, knob - x, 3), 1.5, 1.5);
        p.setBrush(text);
        p.drawEllipse(QPointF(knob, cy), 4.5, 4.5);
    }
}

void WeatherFlyout::paintDays(QPainter& p)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    double lo = m_week[0].d.mn, hi = m_week[0].d.mx;
    for (int i = 0; i < m_rows; ++i)
    {
        lo = std::min(lo, m_week[i].d.mn);
        hi = std::max(hi, m_week[i].d.mx);
    }
    const double span = std::max(1.0, hi - lo);
    constexpr int NameW = 112, IconX = 116, PopX = 146, MinX = 184, BarX = 226, MaxW = 36;
    constexpr int BarW = W - BarX - MaxW - 4;
    const QLocale loc = Lang::locale();
    for (int i = 0; i < m_rows; ++i)
    {
        const FullDay& f = m_week[i];
        const QDate date = QDate::fromString(f.d.date, Qt::ISODate);
        const QRect r = rowRect(i);
        const bool on = i == m_day;
        if (on || i == m_hoverRow)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(plateColor(i == m_hoverRow ? 1 : 0, 0));
            p.drawRoundedRect(QRectF(r).adjusted(0, 1, 0, -1), rowRadius(), rowRadius());
        }
        QString name = date == m_now.date() ? TXT("Сегодня") : loc.standaloneDayName(date.dayOfWeek());
        if (!name.isEmpty())
            name[0] = name[0].toUpper();
        p.setFont(textFont(13, on));
        p.setPen(text);
        p.drawText(QRect(0, r.y(), NameW, RowH), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(name, Qt::ElideRight, NameW));
        WeatherWidget::drawWeather(p, QRectF(IconX, r.y() + (RowH - 22) / 2.0, 22, 22), f.d.code, true);
        const QFont num = numFont(12, false);
        p.setFont(num);
        if (f.d.pop >= 20)
        {
            p.setPen(rainColor());
            p.drawText(QRect(PopX, r.y(), 40, RowH), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("%1%").arg(f.d.pop));
        }
        p.setPen(sub);
        p.drawText(QRect(MinX, r.y(), BarX - MinX - 8, RowH), Qt::AlignRight | Qt::AlignVCenter, deg(f.d.mn));
        p.setPen(text);
        p.drawText(QRect(W - MaxW, r.y(), MaxW, RowH), Qt::AlignRight | Qt::AlignVCenter, deg(f.d.mx));

        const double cy = r.y() + RowH / 2.0, x0 = BarX + (f.d.mn - lo) / span * BarW, full = std::max(4.0, (f.d.mx - f.d.mn) / span * BarW);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, Theme::Light ? 0.14 : 0.15));
        p.drawRoundedRect(QRectF(BarX, cy - 2, BarW, 4), 2, 2);
        QLinearGradient g(x0, 0, x0 + full, 0);
        for (int k = 0; k <= 4; ++k)
            g.setColorAt(k / 4.0, warmth(f.d.mn + (f.d.mx - f.d.mn) * k / 4));
        p.setBrush(g);
        p.drawRoundedRect(QRectF(x0, cy - 2, std::max(4.0, full * grow(i)), 4), 2, 2);
        if (date == m_now.date()) // где сейчас
        {
            const double x = BarX + std::clamp((m_temp - lo) / span, 0.0, 1.0) * BarW;
            p.setPen(QPen(withAlpha(fillColor(look()), 1.0), 1.5));
            p.setBrush(text);
            p.drawEllipse(QPointF(x, cy), 4.5, 4.5);
        }
    }
}

QStringList WeatherFlyout::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("подробная погода: ") + QString::fromUtf8(what);
    };
    const QDateTime now(QDate(2026, 12, 15), QTime(14, 30));
    WeatherWidget::Cached c;
    check(!available(c, now.date()), "нет погоды — нет и окна");
    c.ok = true;
    c.at = now.toSecsSinceEpoch();
    c.w.temp = 5;
    check(!available(c, now.date()), "старый кэш без недели — нет окна");
    for (int d = -1; d < 6; ++d)
    {
        FullDay f;
        f.d.date = now.date().addDays(d).toString(Qt::ISODate);
        f.d.mn = d;
        f.d.mx = d + 10;
        f.uv = 4;
        f.mm = 12;
        for (int h = 0; h < 24; ++h)
            if (d != 1 || (h >= 6 && h != 10 && h < 20)) // завтра часы с дырами
                f.hours << Hour{h, double(d + h), double(h), 3, 0, h == 9 ? 2.0 : 0.0, double(h), 90, 50, 1};
        c.w.week << f;
    }
    check(available(c, now.date()), "есть неделя");
    WeatherFlyout w(TaskbarLook(), now, c);
    check(w.dayCount() == 6 && w.day() == now.date() && w.hour() == -1 && !w.whole(), "вчерашний день не показываем, открыто на сегодня");
    check(w.m_shown.past == 14.5 && w.m_shown.x == 14.5 && w.m_shown.t[24] == 23, "сейчас; полночи следующего дня нет — держим последний час");
    w.setHour(9);
    check(w.facts().at(0).value == TXT("%1 км/ч").arg(9) && w.facts().at(3).name == TXT("Осадки за час"), "час под мышью");
    w.setDay(now.date().addDays(1));
    check(w.hour() == -1 && w.whole() && w.facts().at(0).value == TXT("до %1 км/ч").arg(19) && w.facts().at(3).name == TXT("Осадки за день"), "другой день — целиком");
    check(w.m_shown.t[0] == 7 && w.m_shown.t[10] == 11 && std::abs(w.m_shown.t[22] - 9.2) < 0.01 && w.m_shown.mm[10] == 0, "дыры в часах");
    w.setDay(now.date().addDays(40));
    check(w.day() == now.date().addDays(1), "дня нет — остаёмся");
    check(w.hourAt({0, ChartY + 5}) == 0 && w.hourAt({W - 1, ChartY + 5}) == 23 && w.hourAt({W / 2, ChartY + 5}) == 12 && w.hourAt({5, 5}) == -1, "место мыши на графике");
    check(w.rowAt(w.rowRect(3).center()) == 3 && w.rowAt({5, 5}) == -1, "строка дня");
    w.setWeather(c);
    check(w.day() == now.date().addDays(1), "свежий прогноз оставляет выбранный день");
    w.setWeather({});
    check(w.dayCount() == 6, "сеть пропала — старое остаётся");
    WeatherFlyout low(TaskbarLook(), now, c, 430);
    check(low.dayCount() >= MinDays && low.dayCount() < 6, "низкий экран — меньше дней");
    c.w.week.resize(2); // только вчера и сегодня
    check(WeatherFlyout(TaskbarLook(), now, c).dayCount() == 1, "один день");
    check(!w.grab().isNull() && !low.grab().isNull(), "рисуется");
    w.setDay(now.date());
    w.setHour(9);
    check(w.falling(), "час с дождём — капли");
    w.freezeRain(300);
    const QImage one = w.grab().toImage();
    w.freezeRain(420);
    check(one != w.grab().toImage(), "капли движутся");
    w.setHour(12);
    check(!w.falling() && w.m_fall == 0, "сухой час — капель нет");
    w.setDay(now.date().addDays(2));
    check(!w.falling(), "день целиком — капель нет");
    w.setHour(9);
    w.freezeRain(500);
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < 20; ++i)
        w.grab();
    fprintf(stderr, "weather frame: %.1f ms\n", t.nsecsElapsed() / 20e6);
    return bad;
}
