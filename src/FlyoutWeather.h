#pragma once
#include <QDateTime>
#include <QElapsedTimer>
#include <QTimer>
#include <array>

#include "Flyout.h"
#include "widgets/WeatherWidget.h"

// Подробная погода рядом с календарём: день по часам, ветер, влажность, УФ, осадки и неделя с полосками «от минимума до максимума».
// Одна мышь на всё: ведёшь по графику — остальное показывает этот час. Живёт в паре с CalendarFlyout, как окошко дня.
class WeatherFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int InnerW = 400, MinDays = 3;

    WeatherFlyout(const TaskbarLook& look, const QDateTime& now, const WeatherWidget::Cached& weather, int room = 0);

    static bool available(const WeatherWidget::Cached& weather, const QDate& today); // есть ли что показать подробно
    void setWeather(const WeatherWidget::Cached& weather);
    void setNow(const QDateTime& now);
    void setDay(const QDate& date);
    QDate day() const;
    void setHour(int hour);                         // час под мышью; -1 — нет
    int hour() const { return m_hour; }
    void freezeRain(int ms) { m_frozen = ms; m_fall = falling() ? 1 : 0; update(); } // снимок: осадки в этот миг
    int dayCount() const { return m_rows; }
    static QStringList selfTest();

signals:
    void dayChanged();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    using Line = std::array<double, 25>;            // значение на каждый час, последнее — полночь следующего дня
    struct Look                                     // то, что нарисовано на графике; догоняет нужное
    {
        Line t{}, mm{};
        double lo = 0, hi = 1, x = 0, on = 0, past = 0, rise = 0, set = 24;
        std::array<double, 4> gauge{};
    };
    struct Fact
    {
        QString name, value;
        double part = 0;                            // 0…1, доля ползунка
        int dir = -1;                               // откуда ветер, градусы
    };

    static QList<WeatherWidget::FullDay> usable(const WeatherWidget::Cached& weather, const QDate& today);
    static Line spread(const WeatherWidget::FullDay& d, const WeatherWidget::FullDay* next, bool rain); // дыры в часах заполняются соседями
    const WeatherWidget::FullDay& cur() const { return m_week[m_day]; }
    const WeatherWidget::Hour& hourData(int h) const; // ближайший час, на который есть данные
    bool isToday() const;
    bool whole() const { return m_hour < 0 && !isToday(); } // показываем день целиком, а не час
    int shownHour() const;
    QList<Fact> facts() const;
    Look goal() const;
    bool animated() const;
    void retarget();
    bool step(double dt);
    int hourAt(const QPoint& pt) const;             // -1 — не на графике
    int rowAt(const QPoint& pt) const;
    QRect rowRect(int i) const;
    double grow(int i) const;                       // 0…1: насколько выросла полоска дня после открытия
    void paintHead(QPainter& p);
    void paintChart(QPainter& p);
    bool falling() const;                           // показан час с осадками: на графике идут капли или снег
    void paintFall(QPainter& p);
    void paintFacts(QPainter& p);
    void paintDays(QPainter& p);

    QList<WeatherWidget::FullDay> m_week;
    QDateTime m_now;
    qint64 m_at = 0;
    double m_temp = 0, m_feels = 0;                 // сейчас: из самого свежего замера, а не из часа прогноза
    int m_code = -1;
    bool m_light = true;
    int m_day = 0, m_rows = 0, m_hour = -1, m_hoverRow = -1, m_wheel = 0;
    Look m_shown;
    QTimer m_tick;
    QElapsedTimer m_clock, m_born, m_life;
    double m_fall = 0;                              // 0…1: проявление капель
    int m_frozen = -1;
};
