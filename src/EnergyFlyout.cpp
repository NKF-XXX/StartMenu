#include "EnergyFlyout.h"

#include "Lang.h"
#include "Theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace
{
constexpr int ChartTop = 104, ChartH = 156, AxisH = 18, LegendY = 284, SplitY = 312;

QColor alpha(QColor c, double a)
{
    c.setAlphaF(float(std::clamp(a, 0.0, 1.0)));
    return c;
}

// Два серых тона: процессор плотнее, видеокарта светлее
QColor cpuTone() { return alpha(Theme::TextColor.color(), 0.86); }
QColor gpuTone() { return alpha(Theme::TextColor.color(), 0.40); }

QString dateText(const QDate& d) { return Lang::locale().toString(d, QStringLiteral("d MMMM")); }

QString hoursText(double sec)
{
    const int m = int(std::lround(sec / 60));
    if (m < 60)
        return TXT("%1 мин").arg(m);
    return m % 60 ? TXT("%1 ч %2 мин").arg(m / 60).arg(m % 60) : TXT("%1 ч").arg(m / 60);
}

// Столбик из двух частей: внизу процессор, сверху видеокарта
void bar(QPainter& p, double x, double base, double w, double cpu, double gpu)
{
    p.setPen(Qt::NoPen);
    if (cpu + gpu < 0.5)
    {
        p.setBrush(alpha(Theme::TextColor.color(), 0.12));
        p.drawRoundedRect(QRectF(x, base - 2, w, 2), 1, 1);
        return;
    }
    const double ch = cpu > 0 ? std::max(1.0, cpu) : 0;
    p.setBrush(cpuTone());
    p.drawRoundedRect(QRectF(x, base - ch, w, ch), 1.5, 1.5);
    if (gpu >= 0.5)
    {
        p.setBrush(gpuTone());
        p.drawRoundedRect(QRectF(x, base - ch - (ch > 0 ? 1 : 0) - gpu, w, gpu), 1.5, 1.5);
    }
}
}

EnergyFlyout::EnergyFlyout(const TaskbarLook& look, Page page)
    : Flyout(look, QStringLiteral("energy"))
    , m_page(page)
    , m_today(QDate::currentDate())
{
    setInnerSize(QSize(W - 2 * Pad, H - 2 * Pad));   // поля у окна свои
    setMouseTracking(true);
    connect(&m_timer, &QTimer::timeout, this, &EnergyFlyout::reload);
}

void EnergyFlyout::start()
{
    if (m_demo)
        return;
    reload();
    m_timer.start();
}

void EnergyFlyout::reload()
{
    if (closing())
        return;
    const Energy::Reading r = Energy::read();
    m_ready = Energy::ready();
    m_day = Energy::record(r);
    m_past = Energy::history();
    m_today = r.now.date();
    // Сегодня ещё не записали: в файле вчерашний день
    if (m_day.date.isValid() && m_day.date != m_today)
    {
        if (m_day.total() > 0)
        {
            const double cpu = std::accumulate(m_day.cpu.begin(), m_day.cpu.end(), 0.0);
            m_past.insert(m_day.date, {cpu, m_day.total() - cpu, m_day.onSec});
        }
        const bool hasCpu = m_day.hasCpu, hasGpu = m_day.hasGpu;
        m_day = Energy::Day();
        m_day.hasCpu = hasCpu;
        m_day.hasGpu = hasGpu;
    }
    m_timer.setInterval(m_ready ? 5000 : 200);
    update();
}

void EnergyFlyout::fillDemo(bool empty)
{
    m_demo = m_ready = true;
    m_day = Energy::demo();
    m_today = QDate(2027, 3, 18);
    m_day.date = m_today;
    m_day.prev = -1;
    m_past.clear();
    if (empty)
    {
        m_today = QDate(2026, 12, 25);
        m_day = Energy::Day();
        m_day.date = m_today;
        m_day.hasCpu = m_day.hasGpu = true;
    }
    else
        for (QDate d(2026, 12, 25); d < m_today; d = d.addDays(1))
        {
            const int n = int(d.toJulianDay());
            if (n % 13 == 0)
                continue; // в этот день компьютер не включали
            const bool weekend = d.dayOfWeek() > 5;
            const double cpu = (weekend ? 120 : 330) + (n * 37) % 190;
            const double gpu = (weekend ? 90 : 260) + (n * 91) % 420 + (n % 11 == 0 ? 900 : 0);
            m_past.insert(d, {cpu, gpu, ((weekend ? 3 : 8) + (n * 7) % 4) * 3600.0 + 600 * (n % 6)});
        }
    update();
}

void EnergyFlyout::setPage(Page p)
{
    if (p == m_page)
        return;
    m_page = p;
    m_item = -1;
    update();
}

void EnergyFlyout::openFor(QWidget* widget, int placement, bool docked)
{
    auto* fly = new EnergyFlyout(lookForSettings(Settings::get()));
    fly->start();
    // Виджет в окошке над островком панели: отчёт встаёт на место окошка
    if (auto* host = qobject_cast<Flyout*>(widget->window()))
    {
        const QRect at(host->x(), host->y() + host->islandRect().bottom() + 1 + Gap, host->width(), 1);
        fly->setTrigger(host->triggerId(), at);
        fly->popup(at);
        return;
    }
    fly->setMenuStyle();
    const QRect me(widget->mapToGlobal(QPoint(0, 0)), widget->size());
    const QScreen* scr = widget->screen();
    const QRect av = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
    if (docked)
        return fly->popup(QRect(me.left(), widget->window()->geometry().top(), me.width(), 1));
    const int need = fly->width() + Gap;
    const bool roomL = me.left() - need >= av.left(), roomR = me.right() + need <= av.right();
    const bool left = roomL && (placement == 1 || !roomR);
    fly->popupAt(QPoint(left ? me.left() - need : me.right() + Gap, me.top()));
}

// ---- расчёты ----

EnergyFlyout::Sum EnergyFlyout::sum(const QMap<QDate, Energy::Past>& days, const QDate& from, const QDate& to)
{
    Sum s;
    for (auto it = days.lowerBound(from); it != days.cend() && it.key() <= to; ++it)
    {
        const double wh = it->cpu + it->gpu;
        s.cpu += it->cpu;
        s.gpu += it->gpu;
        s.onSec += it->onSec;
        ++s.days;
        if (wh > s.topWh)
        {
            s.topWh = wh;
            s.top = it.key();
        }
    }
    return s;
}

double EnergyFlyout::usual(const QMap<QDate, Energy::Past>& past)
{
    QList<double> v;
    for (const Energy::Past& d : past)
        if (d.cpu + d.gpu > 0)
            v << d.cpu + d.gpu;
    if (v.size() < 3)
        return -1;
    std::sort(v.begin(), v.end());
    const qsizetype n = v.size();
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

QString EnergyFlyout::compare(double today, double usualDay)
{
    if (usualDay <= 0)
        return TXT("Сравнить пока не с чем: нужно три прожитых дня");
    const double k = today / usualDay;
    if (k >= 1.15)
        return TXT("Уже на %1 % больше обычного дня").arg(qRound((k - 1) * 100));
    if (k >= 0.85)
        return TXT("Уже как за обычный день");
    return TXT("Пока %1 % от обычного дня").arg(qRound(k * 100));
}

QMap<QDate, Energy::Past> EnergyFlyout::all() const
{
    QMap<QDate, Energy::Past> out = m_past;
    if (m_day.total() > 0)
    {
        const double cpu = std::accumulate(m_day.cpu.begin(), m_day.cpu.end(), 0.0);
        out.insert(m_today, {cpu, m_day.total() - cpu, m_day.onSec});
    }
    return out;
}

QDate EnergyFlyout::since() const
{
    return m_past.isEmpty() ? m_today : std::min(m_past.firstKey(), m_today);
}

// ---- места ----

QRectF EnergyFlyout::content() const
{
    return QRectF(islandRect()).adjusted(Margin, 0, -Margin, 0);
}

QRectF EnergyFlyout::tab(int i) const
{
    const QRectF c = content();
    return QRectF(c.right() - (PageCount - i) * TabW, c.top() + Margin, TabW, TabH);
}

QRectF EnergyFlyout::chart() const
{
    const QRectF c = content();
    return QRectF(c.left(), c.top() + ChartTop, c.width(), ChartH);
}

QDate EnergyFlyout::yearStart() const
{
    const int back = (m_today.dayOfWeek() - int(Lang::locale().firstDayOfWeek()) + 7) % 7;
    return m_today.addDays(-back - (Weeks - 1) * 7);
}

QRectF EnergyFlyout::cell(const QDate& d) const
{
    const QRectF r = chart();
    constexpr double Label = 30, Side = 8, Pitch = 10;
    const int n = int(yearStart().daysTo(d));
    return QRectF(r.left() + Label + (n / 7) * Pitch, r.top() + 58 + (n % 7) * Pitch, Side, Side);
}

int EnergyFlyout::tabAt(const QPointF& at) const
{
    for (int i = 0; i < PageCount; ++i)
        if (tab(i).contains(at))
            return i;
    return -1;
}

int EnergyFlyout::itemAt(const QPointF& at) const
{
    const QRectF r = chart();
    if (m_page == YearPage)
    {
        if (m_past.isEmpty())
            return -1;
        const QDate start = yearStart();
        for (int n = 0; n <= start.daysTo(m_today); ++n)
            if (cell(start.addDays(n)).adjusted(-1, -1, 1, 1).contains(at))
                return n;
        return -1;
    }
    if (!r.contains(at) || (m_page == MonthPage ? m_past.isEmpty() : m_day.total() <= 0))
        return -1;
    const int count = m_page == DayPage ? 24 : Days;
    return std::clamp(int((at.x() - r.left()) * count / r.width()), 0, count - 1);
}

void EnergyFlyout::mouseMoveEvent(QMouseEvent* e)
{
    if (dragMove(e))
    {
        m_tabDown = m_tabHover = m_item = -1;
        return;
    }
    const int t = tabAt(e->position()), item = itemAt(e->position());
    if (t != m_tabHover || item != m_item)
    {
        m_tabHover = t;
        m_item = item;
        setCursor(t >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void EnergyFlyout::leaveEvent(QEvent* e)
{
    m_tabHover = m_item = -1;
    update();
    Flyout::leaveEvent(e);
}

void EnergyFlyout::mousePressEvent(QMouseEvent* e)
{
    dragPress(e);
    m_tabDown = e->button() == Qt::LeftButton ? tabAt(e->position()) : -1;
    update();
}

void EnergyFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    const int was = std::exchange(m_tabDown, -1);
    if (dragRelease())
        return update();
    if (was >= 0 && tabAt(e->position()) == was)
        setPage(Page(was));
    update();
}

// ---- рисование ----

void EnergyFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const QRectF c = content();
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();

    // Заголовок и вкладки
    p.setFont(textFont(15, true));
    p.setPen(text);
    p.drawText(QRectF(c.left(), c.top() + Margin, c.width() - PageCount * TabW - 8, TabH), Qt::AlignLeft | Qt::AlignVCenter, TXT("Электричество"));
    p.setPen(Qt::NoPen);
    p.setBrush(plateColor(0, 0));
    p.drawRoundedRect(QRectF(tab(0).topLeft(), tab(PageCount - 1).bottomRight()), rowRadius(), rowRadius());
    const QString names[PageCount] = {TXT("День"), TXT("Месяц"), TXT("Год")};
    for (int i = 0; i < PageCount; ++i)
    {
        const QRectF t = tab(i);
        if (i == m_page || i == m_tabHover)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(i == m_page ? Theme::selectedFill() : alpha(text, m_tabDown == i ? 0.12 : 0.07));
            p.drawRoundedRect(t.adjusted(2, 2, -2, -2), std::max(0.0, rowRadius() - 2), std::max(0.0, rowRadius() - 2));
        }
        const QFont f = textFont(13, i == m_page);
        p.setFont(f);
        p.setPen(i == m_page ? text : sub);
        p.drawText(t, Qt::AlignCenter, QFontMetrics(f).elidedText(names[i], Qt::ElideRight, TabW - 8));
    }

    const QMap<QDate, Energy::Past> days = all();
    const Sum ever = sum(days, since(), m_today);
    const bool noSensors = !m_demo && m_ready && !m_day.any() && days.isEmpty();

    Sum period;
    if (m_page == DayPage)
        period = sum(days, m_today, m_today);
    else
        period = sum(days, m_page == MonthPage ? m_today.addDays(1 - Days) : yearStart(), m_today);

    // Крупное число и пояснение под ним
    const bool blank = noSensors || (m_page == DayPage ? period.total() <= 0 : m_past.isEmpty());
    if (!blank)
    {
        const QFont big = numFont(36);
        const QString total = Energy::amount(period.total());
        p.setFont(big);
        p.setPen(text);
        p.drawText(QRectF(c.left() - 1, c.top() + 48, c.width(), 46), Qt::AlignLeft | Qt::AlignVCenter, total);
        const double x = c.left() + QFontMetricsF(big).horizontalAdvance(total) + 14, w = c.right() - x;

        QString first, second;
        if (m_page == DayPage)
        {
            // Первый день считаем не с полуночи — говорим об этом
            first = m_day.since >= 0 ? TXT("сегодня, с %1").arg(QTime(0, 0).addSecs(m_day.since).toString(QStringLiteral("HH:mm"))) : TXT("сегодня");
            second = compare(period.total(), usual(m_past));
        }
        else
        {
            first = m_page == MonthPage ? TXT("за 30 дней") : TXT("за год");
            const bool young = since() > (m_page == MonthPage ? m_today.addDays(1 - Days) : yearStart());
            second = young ? TXT("Данные копятся с %1").arg(dateText(since()))
                           : TXT("В среднем %1 в день").arg(Energy::amount(period.days ? period.total() / period.days : 0));
        }
        // Под курсором — что это за столбик или клетка
        if (m_item >= 0)
        {
            if (m_page == DayPage)
            {
                first = QStringLiteral("%1:00–%2:00").arg(m_item, 2, 10, QLatin1Char('0')).arg(m_item + 1, 2, 10, QLatin1Char('0'));
                second = Energy::amount(m_day.cpu[m_item] + m_day.gpu[m_item]);
            }
            else
            {
                const QDate d = m_page == MonthPage ? m_today.addDays(m_item + 1 - Days) : yearStart().addDays(m_item);
                first = dateText(d);
                const Energy::Past v = days.value(d);
                second = days.contains(d) ? Energy::amount(v.cpu + v.gpu) + QStringLiteral(" · ") + hoursText(v.onSec) : TXT("нет данных");
            }
        }
        const QFont nf = textFont(13);
        p.setFont(nf);
        p.setPen(sub);
        p.drawText(QRectF(x, c.top() + 55, w, 18), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(nf).elidedText(first, Qt::ElideRight, int(w)));
        p.setPen(text);
        p.drawText(QRectF(x, c.top() + 73, w, 18), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(nf).elidedText(second, Qt::ElideRight, int(w)));
    }

    if (noSensors)
        paintEmpty(p, TXT("На этом компьютере нет датчиков мощности"));
    else if (blank)
        paintEmpty(p, TXT("Данные копятся с %1").arg(dateText(since())));
    else if (m_page == DayPage)
        paintChartDay(p);
    else if (m_page == MonthPage)
        paintChartMonth(p);
    else
        paintChartYear(p);

    // Легенда двух тонов
    if (!blank && m_page != YearPage)
    {
        const QFont f = textFont(12);
        const QFontMetricsF fm(f);
        p.setFont(f);
        double x = c.left();
        const auto item = [&](const QColor& tone, const QString& name) {
            p.setPen(Qt::NoPen);
            p.setBrush(tone);
            p.drawRoundedRect(QRectF(x, c.top() + LegendY + 5, 8, 8), 2, 2);
            p.setPen(sub);
            p.drawText(QRectF(x + 14, c.top() + LegendY, fm.horizontalAdvance(name) + 2, 18), Qt::AlignLeft | Qt::AlignVCenter, name);
            x += 14 + fm.horizontalAdvance(name) + 18;
        };
        if (m_day.hasCpu || period.cpu > 0)
            item(cpuTone(), TXT("Процессор"));
        if (m_day.hasGpu || period.gpu > 0)
            item(gpuTone(), TXT("Видеокарта"));
    }

    paintStats(p, period, ever);
}

void EnergyFlyout::paintEmpty(QPainter& p, const QString& text)
{
    const QRectF r = QRectF(content().left(), content().top() + 56, content().width(), SplitY - 68);
    p.setPen(Qt::NoPen);
    p.setBrush(groupFill());
    p.drawRoundedRect(r, itemRadius(), itemRadius());
    p.setFont(textFont(15, true));
    p.setPen(Theme::TextColor.color());
    p.drawText(r.adjusted(16, 0, -16, -26), Qt::AlignCenter | Qt::TextWordWrap, text);
    p.setFont(textFont(12));
    p.setPen(Theme::metaText());
    const QString hint = m_page == DayPage ? TXT("Первые столбики появятся через минуту-другую работы")
                                           : TXT("Картина по дням появится, когда пройдёт хотя бы один день");
    p.drawText(r.adjusted(16, 36, -16, 0), Qt::AlignCenter | Qt::TextWordWrap, hint);
}

void EnergyFlyout::paintChartDay(QPainter& p)
{
    const QRectF r = chart();
    const double base = r.bottom() - AxisH, step = r.width() / 24, room = base - r.top() - 4;
    double top = 60; // шкала не меньше 60 Вт·ч: тихий день не выглядит бурным
    for (int h = 0; h < 24; ++h)
        top = std::max(top, m_day.cpu[h] + m_day.gpu[h]);
    if (m_item >= 0)
        p.fillRect(QRectF(r.left() + m_item * step, r.top(), step, base - r.top()), alpha(Theme::TextColor.color(), 0.07));
    for (int h = 0; h < 24; ++h)
        bar(p, r.left() + h * step + 2, base, step - 4, m_day.cpu[h] * room / top, m_day.gpu[h] * room / top);
    p.setFont(textFont(11));
    p.setPen(Theme::metaText());
    for (int h = 0; h < 24; h += 3)
        p.drawText(QRectF(r.left() + h * step, base + 2, step * 3, AxisH), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral(" %1").arg(h, 2, 10, QLatin1Char('0')));
}

void EnergyFlyout::paintChartMonth(QPainter& p)
{
    const QRectF r = chart();
    const double base = r.bottom() - AxisH, step = r.width() / Days, room = base - r.top() - 4;
    const QMap<QDate, Energy::Past> days = all();
    const QDate from = m_today.addDays(1 - Days);
    const double top = std::max(60.0, sum(days, from, m_today).topWh);
    if (m_item >= 0)
        p.fillRect(QRectF(r.left() + m_item * step, r.top(), step, base - r.top()), alpha(Theme::TextColor.color(), 0.07));
    for (int i = 0; i < Days; ++i)
    {
        const Energy::Past v = days.value(from.addDays(i));
        bar(p, r.left() + i * step + 2, base, step - 4, v.cpu * room / top, v.gpu * room / top);
    }
    // Числа месяца: сегодня и каждый седьмой день назад
    p.setFont(textFont(11));
    p.setPen(Theme::metaText());
    for (int i = Days - 1; i >= 0; i -= 7)
    {
        const QString s = Lang::locale().toString(from.addDays(i), QStringLiteral("d MMM"));
        const double w = QFontMetricsF(p.font()).horizontalAdvance(s) + 2;
        const double x = std::clamp(r.left() + (i + 0.5) * step - w / 2, r.left(), r.right() - w);
        p.drawText(QRectF(x, base + 2, w, AxisH), Qt::AlignCenter, s);
    }
}

void EnergyFlyout::paintChartYear(QPainter& p)
{
    const QRectF r = chart();
    const QMap<QDate, Energy::Past> days = all();
    const QDate start = yearStart();
    const double top = sum(days, start, m_today).topWh;
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    static constexpr double Levels[] = {0.07, 0.24, 0.44, 0.66, 0.92};
    const QFont f = textFont(11);
    p.setFont(f);
    int shownMonth = 0;
    double labelEnd = 0;
    for (QDate d = start; d <= m_today; d = d.addDays(1))
    {
        const Energy::Past v = days.value(d);
        const double wh = v.cpu + v.gpu;
        const int level = wh > 0 && top > 0 ? std::clamp(int(std::ceil(wh / top * 4)), 1, 4) : 0;
        const QRectF c = cell(d);
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(text, Levels[level]));
        p.drawRoundedRect(c, 2, 2);
        if (m_item >= 0 && start.daysTo(d) == m_item)
        {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(text, 1));
            p.drawRoundedRect(c.adjusted(-1.5, -1.5, 1.5, 1.5), 3, 3);
        }
        // Название месяца — над первой неделей, которая в нём начинается
        if (start.daysTo(d) % 7 == 0 && d.month() != shownMonth)
        {
            shownMonth = d.month();
            const QString s = Lang::locale().standaloneMonthName(shownMonth, QLocale::ShortFormat);
            const double w = QFontMetricsF(f).horizontalAdvance(s) + 2;
            if (c.left() >= labelEnd && c.left() + w <= r.right() && d.addDays(14).month() == shownMonth)
            {
                p.setPen(sub);
                p.drawText(QRectF(c.left(), r.top() + 38, w, 16), Qt::AlignLeft | Qt::AlignVCenter, s);
                labelEnd = c.left() + w + 4;
            }
        }
    }
    // Дни недели через один
    p.setPen(sub);
    for (int i = 0; i < 7; i += 2)
    {
        const QDate d = start.addDays(i);
        const QRectF c = cell(d);
        p.drawText(QRectF(r.left(), c.center().y() - 8, 28, 16), Qt::AlignLeft | Qt::AlignVCenter,
                   Lang::locale().standaloneDayName(d.dayOfWeek(), QLocale::ShortFormat));
    }
    // Шкала: меньше → больше
    const QFontMetricsF fm(f);
    const QString less = TXT("меньше"), more = TXT("больше");
    const double y = r.top() + 58 + 7 * 10 + 14;
    double x = r.right() - fm.horizontalAdvance(more);
    p.drawText(QRectF(x, y - 4, fm.horizontalAdvance(more) + 2, 16), Qt::AlignLeft | Qt::AlignVCenter, more);
    x -= 5 * 12 + 4;
    p.drawText(QRectF(x - fm.horizontalAdvance(less) - 8, y - 4, fm.horizontalAdvance(less) + 2, 16), Qt::AlignLeft | Qt::AlignVCenter, less);
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 5; ++i)
    {
        p.setBrush(alpha(text, Levels[i]));
        p.drawRoundedRect(QRectF(x + i * 12, y, 8, 8), 2, 2);
    }
}

// Внизу три числа: самый прожорливый день, часы работы, доли процессора и видеокарты
void EnergyFlyout::paintStats(QPainter& p, const Sum& period, const Sum& ever)
{
    const QRectF c = content();
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    p.fillRect(QRectF(c.left(), c.top() + SplitY, c.width(), 1), alpha(text, 0.09));
    const Sum& top = m_page == DayPage ? ever : period;
    const double onSec = m_page == DayPage ? m_day.onSec : period.onSec;

    QString share = QStringLiteral("—"), shareNote;
    if (period.total() > 0)
    {
        const int cpu = qRound(100 * period.cpu / period.total());
        if (period.cpu > 0 && period.gpu > 0)
        {
            share = QStringLiteral("%1 % · %2 %").arg(cpu).arg(100 - cpu);
            shareNote = TXT("процессор · видеокарта");
        }
        else
        {
            share = QStringLiteral("100 %");
            shareNote = period.cpu > 0 ? TXT("только процессор") : TXT("только видеокарта");
        }
    }
    struct Col { QString caption, value, note; };
    const Col cols[] = {
        {TXT("Самый прожорливый день"), top.topWh > 0 ? Energy::amount(top.topWh) : QStringLiteral("—"), top.topWh > 0 ? dateText(top.top) : QString()},
        {m_page == DayPage ? TXT("Работал сегодня") : TXT("Часы работы"), onSec > 0 ? hoursText(onSec) : QStringLiteral("—"),
         m_page != DayPage && period.days > 1 ? TXT("в среднем %1 в день").arg(hoursText(onSec / period.days)) : QString()},
        {TXT("Доли расхода"), share, shareNote},
    };
    const double w = c.width() / 3;
    for (int i = 0; i < 3; ++i)
    {
        const double x = c.left() + i * w, room = w - 12;
        const auto line = [&](const QFont& f, const QColor& color, double y, double h, const QString& s) {
            p.setFont(f);
            p.setPen(color);
            p.drawText(QRectF(x, c.top() + y, room + 2, h), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(s, Qt::ElideRight, int(room)));
        };
        line(textFont(12), sub, SplitY + 12, 18, cols[i].caption);
        line(numFont(18), text, SplitY + 31, 26, cols[i].value);
        line(textFont(12), sub, SplitY + 58, 18, cols[i].note);
    }
}

// ---- проверки ----

QStringList EnergyFlyout::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("отчёт об электричестве: ") + QString::fromUtf8(what);
    };
    QMap<QDate, Energy::Past> days;
    days.insert(QDate(2026, 12, 25), {10, 30, 3600});
    days.insert(QDate(2026, 12, 26), {100, 100, 7200});
    check(usual(days) < 0, "обычный день: двух дней мало");
    days.insert(QDate(2026, 12, 28), {50, 10, 1800});
    check(usual(days) == 60, "обычный день — медиана");
    const Sum s = sum(days, QDate(2026, 12, 26), QDate(2026, 12, 31));
    check(s.days == 2 && s.total() == 260 && s.onSec == 9000 && s.top == QDate(2026, 12, 26) && s.topWh == 200, "сумма за период");
    check(compare(30, 60) == TXT("Пока %1 % от обычного дня").arg(50) && compare(60, 60) == TXT("Уже как за обычный день")
              && compare(90, 60) == TXT("Уже на %1 % больше обычного дня").arg(50) && compare(1, -1) != compare(1, 60),
          "сравнение словами");
    return bad;
}
