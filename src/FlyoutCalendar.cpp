#include "FlyoutCalendar.h"
#include "Cities.h"
#include "DropWindow.h"
#include "FlyoutDay.h"
#include "FlyoutWeather.h"
#include "Lang.h"
#include "Theme.h"
#include "WaitLogic.h"

#include <QCoreApplication>
#include <QFile>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTemporaryDir>
#include <QThread>
#include <QTimeZone>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
    constexpr int W = 308;
    constexpr int TimeH = 52;
    constexpr int DateY = 52;
    constexpr int SubY = 74;
    constexpr int LineY = 98;
    constexpr int HeadY = 108;
    constexpr int HeadH = 34;
    constexpr int WeekdayY = 146;
    constexpr int WeekdayH = 22;
    constexpr int GridY = 168;
    constexpr int RowH = 34;
    constexpr int WeekColW = 28;
    constexpr int FlyMs = 320, FlyFold = 110, GrowMs = 160; // капля из поля в клетку и рост чёрточки, мс
    constexpr int SumLineY = GridY + 6 * RowH + 6;  // черта над строкой про сегодня
    constexpr int BtnY = SumLineY + 9, BtnH = 32;   // «Дело» и «Таймер» в половину ширины
    constexpr int FootY = BtnY + BtnH + 6;          // строка про сегодня и «Параметры»
    constexpr int FootH = 22;
    constexpr int ZoneRowH = 22;        // строка города под датой
    constexpr int ForecastH = 76;       // полоса прогноза под датой
    constexpr int MoreH = 30;           // «Подробная погода» под прогнозом

    QColor withAlpha(QColor c, qreal a)
    {
        c.setAlphaF(std::clamp(a, 0.0, 1.0));
        return c;
    }

    QString capFirst(QString s)
    {
        if (!s.isEmpty())
            s[0] = s[0].toUpper();
        return s;
    }

    // Кнопка шапки: стрелка влево/вправо или название месяца
    class CalButton : public FlyoutItem
    {
    public:
        CalButton(Flyout* owner, FIcon icon)
            : FlyoutItem(owner)
            , m_icon(icon)
        {
        }
        void setCaption(const QString& t)
        {
            m_text = t;
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::TextAntialiasing);
            if (hot() || down())
            {
                p.setPen(Qt::NoPen);
                p.setBrush(owner()->plateColor(hot() ? 1 : 0, down() ? 1 : 0));
                p.drawRoundedRect(QRectF(rect()).adjusted(0, 1, 0, -1), owner()->itemRadius(), owner()->itemRadius());
            }
            if (m_text.isEmpty())
                drawFlyoutIcon(p, m_icon, QRectF((width() - 16) / 2.0, (height() - 16) / 2.0, 16, 16), Theme::TextColor.color());
            else
            {
                p.setFont(owner()->textFont(15, true));
                p.setPen(Theme::TextColor.color());
                p.drawText(rect().adjusted(8, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter, m_text);
            }
        }

    private:
        FIcon m_icon;
        QString m_text;
    };

    // «Подробная погода» под прогнозом: стрелка в ту сторону, куда откроется окно
    class MoreButton : public FlyoutItem
    {
    public:
        explicit MoreButton(Flyout* owner)
            : FlyoutItem(owner)
        {
            setOpen(false);
        }
        void setOpen(bool on)
        {
            m_open = on;
            setAccessibleName(text());
            update();
        }

    protected:
        QString text() const { return m_open ? TXT("Свернуть погоду") : TXT("Подробная погода"); }
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::TextAntialiasing);
            if (hotK() > 0 || down())
            {
                QColor c = owner()->plateColor(1, down() ? 1 : 0);
                c.setAlphaF(c.alphaF() * std::max(hotK(), down() ? 1.0 : 0.0));
                p.setPen(Qt::NoPen);
                p.setBrush(c);
                p.drawRoundedRect(QRectF(rect()), owner()->rowRadius(), owner()->rowRadius());
            }
            const QFont f = owner()->textFont(12);
            const QString t = QFontMetrics(f).elidedText(text(), Qt::ElideRight, width() - 32);
            const int tw = QFontMetrics(f).horizontalAdvance(t);
            const qreal x = (width() - 18 - tw) / 2.0;
            const QColor c = hot() ? Theme::TextColor.color() : Theme::SubText.color();
            drawFlyoutIcon(p, m_open ? FIcon::ChevronRight : FIcon::ChevronLeft, QRectF(x, (height() - 12) / 2.0, 12, 12), c);
            p.setFont(f);
            p.setPen(c);
            p.drawText(QRectF(x + 18, 0, tw + 2, height()), Qt::AlignLeft | Qt::AlignVCenter, t);
        }

    private:
        bool m_open = false;
    };

    // Кнопка под сеткой: значок и подпись по центру
    class FootButton : public FlyoutItem
    {
    public:
        FootButton(Flyout* owner, const QString& text, bool timer)
            : FlyoutItem(owner)
            , m_text(text)
            , m_timer(timer)
        {
            setAccessibleName(text);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::TextAntialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(owner()->plateColor(0, down() ? 1 : 0));
            p.drawRoundedRect(QRectF(rect()), owner()->itemRadius(), owner()->itemRadius());
            if (hotK() > 0)
            {
                QColor over = owner()->plateColor(1, down() ? 1 : 0);
                over.setAlphaF(over.alphaF() * hotK());
                p.setBrush(over);
                p.drawRoundedRect(QRectF(rect()), owner()->itemRadius(), owner()->itemRadius());
            }
            const QFont f = owner()->textFont(Theme::Scale::FontBody);
            const QString text = QFontMetrics(f).elidedText(m_text, Qt::ElideRight, width() - 34);
            const int tw = QFontMetrics(f).horizontalAdvance(text);
            const qreal x = (width() - 14 - 8 - tw) / 2.0, cy = height() / 2.0;
            const QColor c = Theme::TextColor.color();
            p.setPen(QPen(c, 1.3, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            if (m_timer) // секундомер
            {
                const QPointF o(x + 7, cy + 1);
                p.drawEllipse(o, 5.5, 5.5);
                p.drawLine(o, o + QPointF(0, -3));
                p.drawLine(o + QPointF(-2, -7.5), o + QPointF(2, -7.5));
            }
            else // плюс
            {
                p.drawLine(QPointF(x + 2, cy), QPointF(x + 12, cy));
                p.drawLine(QPointF(x + 7, cy - 5), QPointF(x + 7, cy + 5));
            }
            p.setFont(f);
            p.setPen(c);
            p.drawText(QRectF(x + 22, 0, tw + 2, height()), Qt::AlignLeft | Qt::AlignVCenter, text);
        }

    private:
        QString m_text;
        bool m_timer;
    };
}

CalendarFlyout::CalendarFlyout(const TaskbarLook& look, bool weekNumbers, const QDateTime* now, const WeatherWidget::Cached& weather,
                               const QList<CalendarFeed::Meeting>* meetings, const QStringList& zones, const Plans::Data* plans, int room)
    : Flyout(look, QStringLiteral("calendar"))
    , m_weather(weather)
    , m_zones(zones)
    , m_top(zones.isEmpty() ? 0 : static_cast<int>(zones.size()) * ZoneRowH + 4)
    , m_off(m_top + (weather.ok ? ForecastH : 0))
    , m_live(now == nullptr)
    , m_file(now == nullptr)
    , m_weeks(weekNumbers)
    , m_room(room)
    , m_now(now ? *now : QDateTime::currentDateTime())
{
    setMouseTracking(true);
    if (plans)
        m_data = *plans;
    else if (m_file)
        m_data = Plans::load();
    if (meetings)
    {
        m_hasMeetings = true;
        setMeetings(*meetings);
    }
    m_detail = WeatherFlyout::available(weather, m_now.date());
    if (m_detail)
        m_off += MoreH;
    const QPoint o = innerOrigin();
    auto place = [&o](QWidget* w, const QRect& r) { w->setGeometry(r.translated(o)); };

    auto* prev = new CalButton(this, FIcon::ChevronUp);
    m_prev = prev;
    auto* next = new CalButton(this, FIcon::ChevronDown);
    m_next = next;
    m_title = new CalButton(this, FIcon::Check);
    place(m_title, QRect(-7, m_off + HeadY, W - 150, HeadH)); // текст кнопки с отступом 8 — вровень с датой и подвалом
    place(m_prev, QRect(W - 68, m_off + HeadY + 1, 32, HeadH - 2));
    place(m_next, QRect(W - 34, m_off + HeadY + 1, 32, HeadH - 2));
    connect(m_prev, &FlyoutItem::clicked, this, [this] { shift(-1); });
    connect(m_next, &FlyoutItem::clicked, this, [this] { shift(1); });
    connect(m_title, &FlyoutItem::clicked, this, &CalendarFlyout::showToday);

    m_addPlan = new FootButton(this, TXT("Дело"), false);
    place(m_addPlan, QRect(0, m_off + BtnY, (W - 8) / 2, BtnH));
    connect(m_addPlan, &FlyoutItem::clicked, this, [this] {
        if (DayFlyout* day = dayWindow()) // окошко уже открыто — дело на выбранный в нём день
            return day->focusText();
        goTo(today());
        openDay(today());
    });
    m_timerButton = new FootButton(this, TXT("Таймер"), true);
    place(m_timerButton, QRect(W - (W - 8) / 2, m_off + BtnY, (W - 8) / 2, BtnH));
    connect(m_timerButton, &FlyoutItem::clicked, this, &CalendarFlyout::openTimer);
    m_settings = new FlyoutLink(this, TXT("Параметры"), Qt::AlignRight);
    const int linkW = std::min(m_settings->idealWidth(), W / 2);
    place(m_settings, QRect(W - linkW, m_off + FootY, linkW, FootH));
    m_settings->setAccessibleName(TXT("Параметры даты и времени"));
    connect(m_settings, &FlyoutLink::clicked, this, &CalendarFlyout::openDateSettings);
    m_today = new FlyoutLink(this, TXT("Сегодня"), Qt::AlignRight); // только пока листают: рядом со стрелками
    place(m_today, QRect(W - 148, m_off + HeadY, 74, HeadH));
    connect(m_today, &FlyoutLink::clicked, this, &CalendarFlyout::showToday);

    if (m_detail)
    {
        m_more = new MoreButton(this);
        place(m_more, QRect(0, m_top + LineY + ForecastH - 1, W, MoreH - 3));
        connect(m_more, &FlyoutItem::clicked, this, [this] { openWeather(); });
    }

    m_life.start();
    m_growing.setTimerType(Qt::PreciseTimer);
    m_growing.setInterval(8);
    connect(&m_growing, &QTimer::timeout, this, [this] {
        if (dashGrow(m_life.elapsed()) >= 1)
        {
            m_growing.stop();
            m_fresh = {};
        }
        update();
    });
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        const QDateTime n = QDateTime::currentDateTime();
        const QDate was = m_now.date();
        m_now = n;
        if (DayFlyout* day = dayWindow())
        {
            day->setNow(n);
            if (n.date() != was && day->day() == was) // смотрели «сегодня» — и после полуночи сегодня
                day->setDay(n.date());
        }
        if (WeatherFlyout* wx = weatherWindow())
            wx->setNow(n);
        if (n.date() != was)
            syncLinks();
        update();
    });
    setInnerSize(QSize(W, m_off + FootY + FootH));
    syncLinks();
    if (m_file)
        watch();
}

void CalendarFlyout::watch()
{
    connect(new Plans::Watcher(this), &Plans::Watcher::changed, this, &CalendarFlyout::reload);
}

void CalendarFlyout::start()
{
    if (m_live)
        m_timer.start();
}

QDate CalendarFlyout::today() const
{
    return m_now.date();
}

QDate CalendarFlyout::shownFirst() const
{
    return FlyoutCal::monthStart(today(), m_shift);
}

int CalendarFlyout::firstDow() const
{
    return static_cast<int>(Lang::locale().firstDayOfWeek());
}

void CalendarFlyout::shift(int months)
{
    m_shift += months;
    syncLinks();
}

void CalendarFlyout::syncLinks()
{
    m_today->setVisible(m_shift != 0);
    auto* t = static_cast<CalButton*>(m_title);
    const QDate f = shownFirst();
    t->setCaption(capFirst(Lang::locale().standaloneMonthName(f.month())) + QLatin1Char(' ') + QString::number(f.year())); // «Декабрь», а не «декабря»
    m_hoverCell = QPoint(-1, -1);
    update();
}

void CalendarFlyout::goTo(const QDate& day)
{
    const QDate f = shownFirst();
    if (day.year() != f.year() || day.month() != f.month())
        shift((day.year() - f.year()) * 12 + day.month() - f.month());
    update();
}

void CalendarFlyout::showToday()
{
    goTo(today());
    if (DayFlyout* day = dayWindow(); day && !day->held())
        day->setDay(today());
    update();
}

DayFlyout* CalendarFlyout::dayWindow() const
{
    return m_day && !m_day->closing() ? m_day.data() : nullptr;
}

void CalendarFlyout::openDay(const QDate& day)
{
    if (DayFlyout* w = dayWindow())
    {
        if (w->held()) // открыт выбор файла
            return;
        if (w->day() == day)
            w->closeAnimated();
        else
        {
            w->setDay(day);
            w->focusText();
        }
        update();
        return;
    }
    auto* w = new DayFlyout(look(), m_now, m_file);
    w->attach(this);
    w->setData(m_data);
    if (m_hasMeetings)
        w->setMeetings(m_meetings);
    w->setRoom(m_room);
    w->setDay(day);
    w->restoreDraft();
    connect(w, &DayFlyout::added, this, &CalendarFlyout::land);
    connect(w, &DayFlyout::stored, this, &CalendarFlyout::refresh);
    connect(w, &DayFlyout::showDay, this, &CalendarFlyout::goTo);
    connect(w, &DayFlyout::join, this, &CalendarFlyout::join);
    connect(w, &Flyout::closed, this, [this] { update(); });
    m_day = w;
    if (isVisible())
    {
        w->popupBeside(this);
        w->focusText();
    }
    update();
}

WeatherFlyout* CalendarFlyout::weatherWindow() const
{
    return m_wx && !m_wx->closing() ? m_wx.data() : nullptr;
}

void CalendarFlyout::syncMore()
{
    if (m_more)
        static_cast<MoreButton*>(m_more)->setOpen(weatherWindow());
    update();
}

void CalendarFlyout::openWeather(const QDate& day)
{
    if (!m_detail)
        return;
    if (WeatherFlyout* w = weatherWindow())
    {
        if (!day.isValid() || day == w->day())
            w->closeAnimated();
        else
            w->setDay(day);
        syncMore();
        return;
    }
    if (const DayFlyout* open = dayWindow(); open && open->held()) // открыт выбор файла
        return;
    auto* w = new WeatherFlyout(look(), m_now, m_weather, m_room);
    w->attach(this); // открытое окошко дня уступает место
    if (day.isValid())
        w->setDay(day);
    connect(w, &WeatherFlyout::dayChanged, this, qOverload<>(&QWidget::update));
    connect(w, &Flyout::closed, this, &CalendarFlyout::syncMore);
    m_wx = w;
    if (isVisible())
        w->popupBeside(this);
    syncMore();
}

CalendarFlyout::Summary CalendarFlyout::summary() const
{
    int n = 0;
    QTime next;
    const auto ahead = [this, &next](const QTime& t) {
        if (t.isValid() && t > m_now.time() && (!next.isValid() || t < next))
            next = t;
    };
    for (const CalendarFeed::Meeting& m : CalendarFeed::onDay(m_meetings, today()))
        if (std::max(m.start, m.end) > m_now)
        {
            ++n;
            ahead(m.start.time());
        }
    if (m_data.ok)
        for (const Plans::Row& r : Plans::onDay(m_data, today()))
            if (!r.done)
            {
                ++n;
                ahead(r.time);
            }
    Summary s;
    if (!m_data.ok)
        s.left = TXT("Не удалось прочитать дела");
    else
        s.left = n > 0 ? TXT("Сегодня: %1").arg(PanelWait::countText(n)) : TXT("Сегодня дел нет");
    if (next.isValid())
        s.right = TXT("ближайшее %1").arg(next.toString(QStringLiteral("HH:mm")));
    return s;
}

QRect CalendarFlyout::summaryRect() const
{
    return QRect(0, m_off + FootY, m_settings->x() - innerOrigin().x() - 10, FootH);
}

QRect CalendarFlyout::dayRect(const QDate& day) const
{
    const qint64 i = FlyoutCal::gridStart(shownFirst(), firstDow()).daysTo(day);
    return i >= 0 && i < 42 ? cellRect(static_cast<int>(i / 7), static_cast<int>(i % 7)) : QRect();
}

QRect CalendarFlyout::gridRect() const
{
    const int x0 = m_weeks ? WeekColW : 0;
    return QRect(x0, m_off + GridY, W - x0, 6 * RowH);
}

QRect CalendarFlyout::cellRect(int row, int col) const
{
    const QRect g = gridRect();
    const int cw = g.width() / 7;
    const int lead = (g.width() - cw * 7) / 2;
    return QRect(g.left() + lead + col * cw, g.top() + row * RowH, cw, RowH);
}

QPoint CalendarFlyout::cellAt(const QPoint& pt) const
{
    if (gridRect().contains(pt))
        for (int r = 0; r < 6; ++r)
            for (int c = 0; c < 7; ++c)
                if (cellRect(r, c).contains(pt))
                    return {r, c};
    return {-1, -1};
}

void CalendarFlyout::setMeetings(const QList<CalendarFeed::Meeting>& list)
{
    if (!m_hasMeetings)
        return;
    m_meetings = list;
    m_busy.clear();
    for (const CalendarFeed::Meeting& m : list)
        ++m_busy[m.start.date()];
    if (DayFlyout* day = dayWindow())
        day->setMeetings(list);
    update();
}

void CalendarFlyout::reload() { refresh(Plans::load()); }

bool CalendarFlyout::animated() const { return m_testMotion || (Theme::motion() && isVisible()); }

void CalendarFlyout::land(const Plans::Data& d, const QDate& day, const QRect& from)
{
    const auto shownMonth = [](const CalendarFlyout* c, const QDate& date) {
        const QDate first = c->shownFirst();
        return date.year() == first.year() && date.month() == first.month();
    };
    if (!animated() || !shownMonth(this, day))
        return;
    const Plans::Marks was = dashes(day, m_data.ok ? Plans::marks(m_data, day, day).value(day) : Plans::Marks());
    const Plans::Marks now = dashes(day, Plans::marks(d, day, day).value(day));
    const int dash = now.timed > was.timed ? now.timed - 1 : now.plain > was.plain ? now.timed + now.plain - 1 : -1; // три уже есть — не растёт
    m_fresh = {day, dash, m_life.elapsed() + FlyMs};
    m_growing.start();
    if (!isVisible())
        return;
    const QPointer<CalendarFlyout> self(this);
    DropWindow::fly(from, [self, day, shownMonth]() -> QPoint {
        if (!self || self->closing() || !self->isVisible() || !shownMonth(self, day))
            return {};
        return self->mapToGlobal(self->innerOrigin() + self->dayRect(day).center());
    }, Theme::controlFill(), FlyFold, FlyMs, {});
}

qreal CalendarFlyout::dashGrow(qint64 now) const
{
    const qreal x = std::clamp(qreal(now - m_fresh.at) / GrowMs, 0.0, 1.0);
    return 1 - std::pow(1 - x, 3);
}

void CalendarFlyout::refresh(const Plans::Data& d)
{
    if (d.ok)
        m_data = d;
    else
        m_data.ok = false;
    if (DayFlyout* day = dayWindow())
        day->setData(d);
    update();
}

void CalendarFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pt = e->position().toPoint() - innerOrigin();
    const QPoint cell = cellAt(pt);
    const bool sum = summaryRect().contains(pt);
    const int fc = forecastAt(pt);
    if (cell != m_hoverCell || sum != m_sumHover || fc != m_hoverFc)
    {
        m_hoverFc = fc;
        m_hoverCell = cell;
        m_sumHover = sum;
        sum || fc >= 0 ? setCursor(Qt::PointingHandCursor) : unsetCursor();
        update();
    }
}

void CalendarFlyout::mousePressEvent(QMouseEvent*)
{
}

void CalendarFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint pt = e->position().toPoint() - innerOrigin();
    if (const QPoint cell = cellAt(pt); cell.x() >= 0)
        openDay(FlyoutCal::gridStart(shownFirst(), firstDow()).addDays(cell.x() * 7 + cell.y()));
    else if (const int fc = forecastAt(pt); fc >= 0)
        openWeather(QDate::fromString(forecast()[fc].date, Qt::ISODate));
    else if (summaryRect().contains(pt))
    {
        goTo(today());
        if (DayFlyout* day = dayWindow(); day && day->day() == today()) // уже открыто — не закрываем
            day->focusText();
        else
            openDay(today());
    }
}

void CalendarFlyout::leaveEvent(QEvent* e)
{
    m_hoverCell = QPoint(-1, -1);
    m_sumHover = false;
    m_hoverFc = -1;
    unsetCursor();
    update();
    QWidget::leaveEvent(e);
}

void CalendarFlyout::wheelEvent(QWheelEvent* e)
{
    e->accept();
    if (const int dy = e->angleDelta().y())
        shift(dy > 0 ? -1 : 1);
}

void CalendarFlyout::setWeather(const WeatherWidget::Cached& w)
{
    if (!w.ok || !m_weather.ok) // окно открылось без погоды: на ходу его не растягиваем, прогноз будет в следующий раз
        return;
    m_weather = w;
    if (WeatherFlyout* wx = weatherWindow())
        wx->setWeather(w);
    update();
}

QList<WeatherWidget::Day> CalendarFlyout::forecast() const
{
    QList<WeatherWidget::Day> days;
    for (const WeatherWidget::Day& d : m_weather.w.days)
        if (QDate::fromString(d.date, Qt::ISODate) >= today())
            days << d;
    return days;
}

QRect CalendarFlyout::forecastRect(int i) const
{
    const int n = m_weather.ok && m_detail ? static_cast<int>(forecast().size()) : 0;
    return i >= 0 && i < n ? QRect(i * W / n, m_top + LineY + 4, W / n, ForecastH - 7) : QRect();
}

int CalendarFlyout::forecastAt(const QPoint& pt) const
{
    for (int i = 0; !forecastRect(i).isEmpty(); ++i)
        if (forecastRect(i).contains(pt))
            return i;
    return -1;
}

// Под датой — время в других городах: «Москва  на 4 ч меньше … 18:24»
void CalendarFlyout::paintZones(QPainter& p)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QFont name = textFont(13), diff = textFont(12), time = numFont(15, true);
    int y = LineY - 2;
    for (const QString& entry : std::as_const(m_zones))
    {
        const QDateTime there = m_now.toTimeZone(QTimeZone(Cities::zoneOf(entry).toLatin1()));
        const qint64 days = m_now.date().daysTo(there.date());
        const QString hm = there.time().toString(QStringLiteral("HH:mm"));
        const int timeW = QFontMetrics(time).horizontalAdvance(QStringLiteral("00:00"));
        const QRect row(0, y, W, ZoneRowH);
        p.setFont(time);
        p.setPen(text);
        p.drawText(row, Qt::AlignRight | Qt::AlignVCenter, hm);
        p.setFont(name);
        const QString title = p.fontMetrics().elidedText(Cities::title(entry), Qt::ElideRight, 120);
        const int nameW = p.fontMetrics().horizontalAdvance(title);
        p.drawText(row, Qt::AlignLeft | Qt::AlignVCenter, title);
        p.setFont(diff);
        p.setPen(sub);
        QString note = Cities::diffText(entry, m_now);
        if (days != 0) // там уже другой день
            note += QStringLiteral(", ") + Lang::locale().toString(there.date(), QStringLiteral("ddd"));
        const QRect mid = row.adjusted(nameW + 10, 0, -timeW - 10, 0);
        p.drawText(mid, Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(note, Qt::ElideRight, mid.width()));
        y += ZoneRowH;
    }
}

// Справа от времени — погода сейчас, под чертой — прогноз по дням
void CalendarFlyout::paintWeather(QPainter& p, int left)
{
    const WeatherWidget::Weather& w = m_weather.w;
    const QLocale loc = Lang::locale();
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const auto deg = [](double v) { return QString::number(qRound(v)).replace(QLatin1Char('-'), QChar(0x2212)) + QChar(0x00B0); };

    const QFont big = numFont(26, true);
    const QFontMetrics bm(big);
    const QString t = deg(w.temp);
    const int tw = bm.horizontalAdvance(t);
    p.setFont(big);
    p.setPen(text);
    p.drawText(QRect(W - tw, 0, tw, TimeH), Qt::AlignRight | Qt::AlignVCenter, t);
    WeatherWidget::drawWeather(p, QRectF(W - tw - 42, (TimeH - 34) / 2.0, 34, 34), w.code, w.day);
    p.setFont(textFont(12));
    p.setPen(text);
    const int room = W - left - 12;
    p.drawText(QRect(W - room, DateY, room, 22), Qt::AlignRight | Qt::AlignVCenter, p.fontMetrics().elidedText(WeatherWidget::describe(w.code), Qt::ElideRight, room));
    p.setPen(sub);
    // Сеть молчит больше часа — честно говорим, от какого времени данные
    const bool old = m_now.toSecsSinceEpoch() - m_weather.at > 3600;
    p.drawText(QRect(W / 2, SubY, W - W / 2, 18), Qt::AlignRight | Qt::AlignVCenter,
               old ? TXT("Данные от %1").arg(QDateTime::fromSecsSinceEpoch(m_weather.at).toString(QStringLiteral("dd.MM HH:mm"))) : TXT("Ощущается %1").arg(deg(w.feels)));

    const QList<WeatherWidget::Day> days = forecast();
    const int n = static_cast<int>(days.size());
    const WeatherFlyout* wx = weatherWindow();
    for (int i = 0; i < n; ++i)
    {
        const QDate d = QDate::fromString(days[i].date, Qt::ISODate);
        const QRect col(i * W / n, m_top + LineY + 9, W / n, ForecastH - 12);
        const bool isToday = d == today();
        if (const bool on = wx && wx->day() == d; m_detail && (on || i == m_hoverFc)) // день, открытый рядом, и день под мышью
        {
            p.setPen(Qt::NoPen);
            p.setBrush(plateColor(i == m_hoverFc ? 1 : 0, 0));
            p.drawRoundedRect(QRectF(forecastRect(i)).adjusted(1, 0, -1, 0), rowRadius(), rowRadius());
        }
        p.setFont(textFont(11, isToday));
        p.setPen(isToday ? text : sub);
        p.drawText(QRect(col.left(), col.top(), col.width(), 14), Qt::AlignCenter, isToday ? TXT("Сегодня") : capFirst(loc.toString(d, QStringLiteral("ddd"))));
        WeatherWidget::drawWeather(p, QRectF(col.center().x() - 12, col.top() + 16, 24, 24), days[i].code, true);
        const QFont f = numFont(12, false);
        const QFontMetrics fm(f);
        const QString mx = deg(days[i].mx), mn = QStringLiteral(" ") + deg(days[i].mn);
        const int x = col.center().x() - (fm.horizontalAdvance(mx) + fm.horizontalAdvance(mn)) / 2, y = col.top() + 42;
        p.setFont(f);
        p.setPen(text);
        p.drawText(QRect(x, y, 60, 16), Qt::AlignLeft | Qt::AlignVCenter, mx);
        p.setPen(sub);
        p.drawText(QRect(x + fm.horizontalAdvance(mx), y, 60, 16), Qt::AlignLeft | Qt::AlignVCenter, mn);
    }
    p.setPen(QPen(withAlpha(sub, 0.25), 1));
    const qreal under = m_top + LineY + ForecastH + (m_detail ? MoreH : 0) + 0.5;
    p.drawLine(QPointF(0, under), QPointF(W, under));
}

void CalendarFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.translate(innerOrigin());
    const TaskbarLook& lk = look();
    const QLocale loc = Lang::locale();
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();

    // Время и дата
    const QFont big = numFont(40, true), small = numFont(18, false);
    const QFontMetrics bm(big), sm(small);
    const QString hm = m_now.time().toString(QStringLiteral("HH:mm"));
    const QString ss = m_now.time().toString(QStringLiteral(":ss"));
    p.setFont(big);
    p.setPen(text);
    const int base = (TimeH + bm.ascent() - bm.descent()) / 2 + 2;
    p.drawText(QPoint(0, base), hm);
    p.setFont(small);
    p.setPen(sub);
    p.drawText(QPoint(bm.horizontalAdvance(hm) + 6, base), ss);
    p.setFont(textFont(15, true));
    p.setPen(text);
    p.drawText(QRect(0, DateY, W, 22), Qt::AlignLeft | Qt::AlignVCenter, capFirst(loc.toString(today(), QStringLiteral("dddd, d MMMM"))));
    const int dateRight = p.fontMetrics().horizontalAdvance(capFirst(loc.toString(today(), QStringLiteral("dddd, d MMMM"))));
    p.setFont(textFont(12));
    p.setPen(sub);
    p.drawText(QRect(0, SubY, W, 18), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("%1 · %2").arg(today().year()).arg(TXT("Неделя %1").arg(today().weekNumber())));
    p.setPen(QPen(withAlpha(sub, 0.25), 1));
    p.drawLine(QPointF(0, m_top + LineY + 0.5), QPointF(W, m_top + LineY + 0.5));
    paintZones(p);
    if (m_weather.ok)
        paintWeather(p, dateRight);

    // Дни недели
    const int fd = firstDow();
    p.setFont(lk.capsLabels ? numFont(11, false) : textFont(11, true));
    p.setPen(sub);
    for (int c = 0; c < 7; ++c)
    {
        const int dow = (fd - 1 + c) % 7 + 1;
        QString n = loc.dayName(dow, QLocale::ShortFormat);
        n = lk.capsLabels ? n.left(2).toUpper() : n.left(2);
        const QRect cr = cellRect(0, c);
        p.drawText(QRect(cr.left(), m_off + WeekdayY, cr.width(), WeekdayH), Qt::AlignCenter, n);
    }
    if (m_weeks)
        p.drawText(QRect(0, m_off + WeekdayY, WeekColW, WeekdayH), Qt::AlignCenter, QStringLiteral("№"));

    // Сетка
    const QDate first = shownFirst();
    const QDate start = FlyoutCal::gridStart(first, fd);
    const int rows = FlyoutCal::weekRows(first, fd);
    const qreal shapeR = lk.platePill ? 14 : std::min<qreal>(itemRadius(), 14);
    const QFont df = numFont(13, false), dfBold = numFont(13, true);
    const DayFlyout* open = dayWindow();
    const QDate picked = open ? open->day() : QDate();
    const QHash<QDate, Plans::Marks> marks = m_data.ok ? Plans::marks(m_data, start, start.addDays(41)) : QHash<QDate, Plans::Marks>();
    for (int r = 0; r < 6; ++r)
    {
        if (m_weeks)
        {
            p.setFont(numFont(11, false));
            p.setPen(withAlpha(sub, r < rows ? 0.9 : 0.45));
            p.drawText(QRect(0, m_off + GridY + r * RowH, WeekColW - 4, RowH), Qt::AlignCenter, QString::number(start.addDays(r * 7 + 3).weekNumber()));
        }
        for (int c = 0; c < 7; ++c)
        {
            const QDate d = start.addDays(r * 7 + c);
            const QRectF cr = QRectF(cellRect(r, c)).adjusted(2, 2, -2, -2);
            const bool inMonth = d.month() == first.month();
            const bool isToday = d == today();
            const auto [timed, plain] = dashes(d, marks.value(d));
            const bool busy = timed + plain > 0;
            const bool hover = m_hoverCell == QPoint(r, c);
            p.setPen(Qt::NoPen);
            if (isToday || hover) // дни с делами без подложек: серые плитки походили на кнопки, хватает точек
            {
                p.setBrush(isToday ? Theme::controlFill() : plateColor(1, 0));
                p.drawRoundedRect(cr, shapeR, shapeR);
            }
            const QColor num = isToday ? Theme::onControl() : (inMonth ? text : withAlpha(sub, Theme::Light ? 0.90 : 0.80)); // соседние месяцы: контраст не ниже 4.5:1
            p.setFont(isToday || busy ? dfBold : df);
            p.setPen(num);
            p.drawText(cr.adjusted(0, 0, 0, -3), Qt::AlignCenter, QString::number(d.day()));
            if (d == picked && !isToday) // день открытого окошка — нейтральная рамка
            {
                p.setPen(QPen(withAlpha(text, 0.45), 1));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(cr.adjusted(0.5, 0.5, -0.5, -0.5), shapeR, shapeR);
            }
            // Точки под числом: яркая — со временем, бледная — без
            const int n = timed + plain;
            qreal x = cr.center().x() - (n - 1) * 3.5;
            for (int i = 0; i < n; ++i, x += 7)
            {
                const qreal grow = d == m_fresh.day && i == m_fresh.dash ? dashGrow(m_life.elapsed()) : 1; // новая растёт из середины
                if (grow <= 0)
                    continue;
                p.setPen(Qt::NoPen);
                p.setBrush(withAlpha(num, num.alphaF() * (i < timed ? 1.0 : 0.45)));
                p.drawEllipse(QPointF(x, cr.bottom() - 4.5), 2.2 * grow, 2.2 * grow);
            }
        }
    }
    paintSummary(p);
}

Plans::Marks CalendarFlyout::dashes(const QDate& day, const Plans::Marks& own) const
{
    const int timed = std::min(3, own.timed + m_busy.value(day));
    return {timed, std::min(3 - timed, own.plain)};
}

// Под сеткой: сколько дел сегодня и когда ближайшее
void CalendarFlyout::paintSummary(QPainter& p)
{
    p.setPen(QPen(withAlpha(Theme::SubText.color(), 0.25), 1));
    p.drawLine(QPointF(0, m_off + SumLineY + 0.5), QPointF(W, m_off + SumLineY + 0.5));
    // Мелко слева; «ближайшее» — следом, бледнее
    const QRect r = summaryRect();
    const Summary s = summary();
    p.setFont(textFont(Theme::Scale::FontSmall));
    const QString left = p.fontMetrics().elidedText(s.left, Qt::ElideRight, r.width());
    p.setPen(m_sumHover ? Theme::TextColor.color() : Theme::SubText.color());
    p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, left);
    const int used = p.fontMetrics().horizontalAdvance(left);
    const QString right = s.right.isEmpty() ? QString() : QStringLiteral(" · ") + s.right;
    if (!right.isEmpty() && used + p.fontMetrics().horizontalAdvance(right) <= r.width()) // не влезает — не показываем
    {
        p.setPen(Theme::metaText());
        p.drawText(r.adjusted(used, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, right);
    }
}

QStringList CalendarFlyout::selfTest()
{
    QStringList bad = DayFlyout::selfTest() + WeatherFlyout::selfTest();
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("календарь: ") + QString::fromUtf8(what);
    };
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return bad << QStringLiteral("календарь: нет временной папки");
    const QString file = tmp.filePath(QStringLiteral("plans.json"));
    Plans::setTestPath(file);
    DayFlyout::setTestApps({::Item{QStringLiteral("Telegram"), QStringLiteral("demo:Telegram"), {}, {}}});

    const QDate d15(2026, 12, 15), d16(2026, 12, 16), d22(2026, 12, 22);
    const QDateTime now(d15, QTime(14, 37));
    const auto make = [&now](const char* line, const QDate& day) {
        Plans::Data d;
        return Plans::add(Plans::parse(QString::fromUtf8(line), day, now), now, &d) ? d.items.last().id : QString();
    };
    const auto click = [](Flyout* w, const QPoint& inner) {
        const QPointF at = inner + w->innerOrigin();
        QMouseEvent e(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &e);
    };
    const QList<CalendarFeed::Meeting> meet{
        {QStringLiteral("x"), QStringLiteral("Созвон"), QDateTime(d15, QTime(15, 30)), QDateTime(d15, QTime(16, 0)), QUrl(QStringLiteral("https://meet.google.com/abc-defg-hij"))}};
    make("забрать посылку", d15);
    make("17:00 отправить черновик", d15);
    for (int i = 0; i < 7; ++i)
        make("дело", d22);
    const Plans::Data loaded = Plans::load();
    {
        CalendarFlyout cal(TaskbarLook{}, false, &now, {}, &meet, {}, &loaded, 680);
        cal.m_file = true; // время выдуманное, а файл — настоящий временный
        const int height = cal.height();
        const auto dash = [&cal](const QDate& day) { return cal.dashes(day, Plans::marks(cal.m_data, day, day).value(day)); };
        check(dash(d15).timed == 2 && dash(d15).plain == 1 && dash(d22).timed == 0 && dash(d22).plain == 3 && dash(d16).timed + dash(d16).plain == 0, "отметки дней");
        check(cal.summary().left == TXT("Сегодня: %1").arg(PanelWait::countText(3)) && cal.summary().right == TXT("ближайшее %1").arg(QStringLiteral("15:30")),
              "строка про сегодня: дела и встреча, ближайшее");

        click(&cal, cal.dayRect(d22).center());
        check(cal.dayWindow() && cal.dayWindow()->day() == d22 && cal.companion() == cal.dayWindow() && cal.height() == height, "щелчок по дню открывает окошко");
        DayFlyout* day = cal.dayWindow();
        check(day && day->islandRect().height() <= 680, "окошко помещается над панелью");
        if (!day)
            return bad;
        day->type(QStringLiteral("набрано"));
        click(&cal, cal.dayRect(d16).center());
        check(cal.dayWindow() == day && day->day() == d16 && day->findChildren<QWidget*>().size() > 0, "другой день — то же окошко");
        click(&cal, cal.dayRect(d16).center());
        check(!cal.dayWindow(), "повторный щелчок по тому же дню закрывает");

        {
            int timers = 0;
            connect(&cal, &CalendarFlyout::openTimer, &cal, [&timers] { ++timers; });
            const auto press = [](QWidget* w) {
                const QPointF at = w->rect().center();
                QMouseEvent down(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &down);
                QMouseEvent up(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &up);
            };
            press(cal.m_timerButton);
            check(timers == 1 && !cal.dayWindow(), "«Таймер» — просьба открыть таймер");
            press(cal.m_addPlan);
            check(cal.dayWindow() && cal.dayWindow()->day() == d15, "«Дело» без открытого окошка — сегодня");
            cal.openDay(d16);
            press(cal.m_addPlan);
            check(cal.dayWindow() && cal.dayWindow()->day() == d16, "«Дело» при открытом окошке — на выбранный день");
            cal.openDay(d16);
        }

        click(&cal, cal.summaryRect().center());
        day = cal.dayWindow();
        check(day && day->day() == d15 && day->agenda().rows.size() == 3, "щелчок по строке — окошко сегодня");
        if (!day)
            return bad;
        click(&cal, cal.summaryRect().center());
        check(cal.dayWindow() == day, "повторный щелчок по строке не закрывает");

        // Галочка в окошке — строка календаря тут же пересчитана
        const QRect first = day->rowRect(1); // вторая строка — напоминание 17:00
        click(day, QPoint(QFontMetrics(day->numFont(12, false)).horizontalAdvance(QStringLiteral("88:88")) + 9 + 7, first.center().y()));
        check(cal.summary().left == TXT("Сегодня: %1").arg(PanelWait::countText(2)), "сделанное не считается");

        day->type(QStringLiteral("завтра 9:00 позвонить"));
        day->submit();
        check(day->day() == d16 && day->agenda().rows.size() == 1 && cal.height() == height, "«завтра» показывает тот день");

        day->type(QStringLiteral("набрано"));
        const QPointF at = cal.dayRect(d16).center() + cal.innerOrigin();
        QWheelEvent wheel(at, at, {}, QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&cal, &wheel);
        check(cal.m_shift == 1 && cal.dayWindow() == day && day->day() == d16, "колесо листает месяцы, окошко на месте");
        cal.showToday();
        check(cal.m_shift == 0 && day->day() == d15, "«Сегодня»: и окошко на сегодня");

        // Добавили дело: чёрточка ждёт каплю и вырастает; чужой месяц — без полёта
        cal.m_testMotion = true;
        day->setDay(d16);
        day->type(QStringLiteral("ещё одно"));
        day->submit();
        check(cal.m_fresh.day == d16 && cal.m_fresh.dash == 1, "новая чёрточка ждёт прилёта");
        check(cal.dashGrow(cal.m_fresh.at - 1) == 0 && cal.dashGrow(cal.m_fresh.at + GrowMs / 2) > 0.5 && cal.dashGrow(cal.m_fresh.at + GrowMs) == 1,
              "чёрточка вырастает по прилёте");
        day->setDay(QDate(2027, 1, 5));
        day->type(QStringLiteral("в январе"));
        day->submit();
        check(cal.m_fresh.day == d16, "другой месяц — без полёта");
        cal.m_testMotion = false;
        cal.m_growing.stop();
        cal.m_fresh = {};
        day->setDay(d15);

        cal.watch();
        make("со стороны", d15);
        for (int i = 0; i < 100 && day->agenda().rows.size() < 4; ++i)
        {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(20);
        }
        check(day->agenda().rows.size() == 4 && cal.summary().left == TXT("Сегодня: %1").arg(PanelWait::countText(3)), "файл изменился — обновились оба окна");

        QFile f(file);
        check(f.open(QIODevice::WriteOnly) && f.write("{") == 1, "порча файла");
        f.close();
        cal.reload();
        check(cal.summary().left == TXT("Не удалось прочитать дела") && day->agenda().rows.size() == 1 && day->agenda().rows[0].meeting && cal.height() == height,
              "нечитаемый файл: сказано, встречи на месте");
    }
    {
        // Пара: порядок Esc. Окна в куче — закрытие удаляет их само
        QFile::remove(file);
        const Plans::Data none = Plans::load();
        auto* cal = new CalendarFlyout(TaskbarLook{}, false, &now, {}, nullptr, {}, &none);
        cal->openDay(d15);
        const QPointer<DayFlyout> day = cal->dayWindow();
        check(day && cal->summary().left == TXT("Сегодня дел нет") && cal->summary().right.isEmpty(), "пустой день");
        if (day)
        {
            day->type(QStringLiteral("x"));
            day->submit();
            check(Plans::load().items.isEmpty(), "без файла ничего не пишется");
            day->openPicker();
            const auto esc = [](QWidget* w) {
                QKeyEvent e(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &e);
            };
            esc(day);
            check(cal->dayWindow() == day && !day->closing() && !cal->closing(), "Esc: сперва выбор программы");
            esc(day);
            check(!cal->dayWindow() && !cal->closing(), "Esc: потом окошко дня");
            esc(cal);
            check(cal->closing(), "Esc: потом календарь");
        }
        delete cal;
    }
    {
        // Подробная погода: день прогноза, кнопка, колесо, соседство с окошком дня и Esc — настоящими событиями мыши
        const QDateTime now(QDate(2026, 12, 15), QTime(14, 30));
        WeatherWidget::Cached wc;
        wc.ok = true;
        wc.at = now.toSecsSinceEpoch();
        for (int d = 0; d < 7; ++d)
        {
            WeatherWidget::FullDay f;
            f.d = {now.date().addDays(d).toString(Qt::ISODate), 3, 10.0 + d, double(d)};
            for (int h = 0; h < 24; ++h)
                f.hours << WeatherWidget::Hour{h, double(h), double(h), 3, 0, 0, 5, 90, 50, 1};
            wc.w.week << f;
            if (d < 5)
                wc.w.days << f.d;
        }
        const Plans::Data none;
        WeatherWidget::Cached old = wc;
        old.w.week.clear();
        CalendarFlyout before(TaskbarLook(), false, &now, old, nullptr, {}, &none);
        before.openWeather();
        check(!before.weatherWindow() && !before.m_more && before.forecastRect(0).isEmpty(), "старый кэш — без подробной погоды");
        auto* cal = new CalendarFlyout(TaskbarLook(), false, &now, wc, nullptr, {}, &none);
        check(cal->height() == before.height() + MoreH, "место под кнопку погоды");
        const auto click = [](QWidget* w, const QPoint& at) {
            for (const QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
            {
                QMouseEvent e(t, QPointF(at), QPointF(at), Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &e);
            }
        };
        const auto dayPoint = [cal](int i) { return cal->innerOrigin() + cal->forecastRect(i).center(); };
        click(cal, dayPoint(2));
        WeatherFlyout* wx = cal->weatherWindow();
        check(wx && wx->day() == now.date().addDays(2), "щелчок по дню прогноза открывает его погоду");
        click(cal, dayPoint(1));
        check(wx && cal->weatherWindow() == wx && wx->day() == now.date().addDays(1), "другой день — то же окно");
        if (wx)
        {
            QWheelEvent wheel(QPointF(5, 5), QPointF(5, 5), {}, QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(wx, &wheel);
            check(wx->day() == now.date().addDays(2), "колесо вниз — следующий день");
            check(!cal->grab().isNull(), "календарь рисуется с открытой погодой");
        }
        click(cal, dayPoint(2));
        check(!cal->weatherWindow(), "тот же день ещё раз — закрыть");
        click(cal->m_more, cal->m_more->rect().center());
        check(cal->weatherWindow() && cal->weatherWindow()->day() == now.date(), "кнопка открывает сегодня");
        cal->openDay(now.date());
        check(cal->dayWindow() && !cal->weatherWindow(), "дела дня занимают место погоды");
        cal->openWeather();
        check(cal->weatherWindow() && !cal->dayWindow(), "погода занимает место дел дня");
        const auto esc = [cal] {
            QKeyEvent e(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QCoreApplication::sendEvent(cal, &e);
        };
        esc();
        check(!cal->weatherWindow() && !cal->closing(), "Esc: сперва погода");
        esc();
        check(cal->closing(), "Esc: потом календарь с погодой");
        delete cal;
    }
    {
        // Закрыли календарь — закрылось и окошко
        const Plans::Data none;
        auto* cal = new CalendarFlyout(TaskbarLook{}, false, &now, {}, nullptr, {}, &none);
        cal->openDay(d15);
        const QPointer<DayFlyout> day = cal->dayWindow();
        cal->closeAnimated();
        check(!day || day->closing(), "окошко уходит вместе с календарём");
        delete cal;
    }
    {
        const QRect screen(0, 0, 1920, 1040), right(1592, 500, 320, 500), left(8, 500, 320, 500);
        const QSize size(352, 600);
        const QPoint a = Flyout::besidePos(right, size, screen), b = Flyout::besidePos(left, size, screen);
        check(a.x() + size.width() - Flyout::Shadow == right.left() - Flyout::Side && a.y() + size.height() - Flyout::Shadow == right.bottom() + 1,
              "окошко слева, нижние края на одной линии");
        check(b.x() + Flyout::Shadow == left.right() + 1 + Flyout::Side, "слева нет места — справа");
    }

    DayFlyout::setTestApps({});
    Plans::setTestPath({});
    return bad;
}
