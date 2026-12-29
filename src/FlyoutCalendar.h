#pragma once
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QTimer>

#include "CalendarFeed.h"
#include "Flyout.h"
#include "PlanStore.h"
#include "widgets/WeatherWidget.h"

// Календарь по клику на часы: крупное время, дата, номер недели, месяц (без COM и сети), колесо и стрелки листают.
// Внизу — кнопки «Дело» и «Таймер», под ними строка про сегодня и «Параметры». Дела и встречи дня — в окошке рядом (DayFlyout): щелчок по дню или по строке.
class DayFlyout;
class WeatherFlyout;

class CalendarFlyout : public Flyout
{
    Q_OBJECT
public:
    struct Summary                                 // строка под сеткой
    {
        QString left, right;                       // «Сегодня: 2 дела» и «ближайшее 17:00»
    };

    // now — только для снимков и самопроверок (время замирает, файл дел не читается и не пишется)
    // meetings — только когда календарь по ссылке подключён и прочитан; иначе встреч в списке нет
    // zones — записи городов: под датой «Москва  на 4 ч меньше · 18:24»
    // plans — выдуманные дела для снимков; room — сколько по высоте есть над панелью (0 — не ограничено)
    CalendarFlyout(const TaskbarLook& look, bool weekNumbers = false, const QDateTime* now = nullptr, const WeatherWidget::Cached& weather = {},
                   const QList<CalendarFeed::Meeting>* meetings = nullptr, const QStringList& zones = {}, const Plans::Data* plans = nullptr, int room = 0);

    void start();                                   // часы идут, пока окно открыто
    void setWeather(const WeatherWidget::Cached& w); // пришёл свежий прогноз, пока окно открыто
    void setMeetings(const QList<CalendarFeed::Meeting>& list);
    void openDay(const QDate& day);                 // окошко этого дня; повторно тот же день — закрыть
    DayFlyout* dayWindow() const;                   // nullptr — закрыто
    void openWeather(const QDate& day = {});        // подробная погода рядом; тот же день повторно — закрыть, без дня — открыть или закрыть
    WeatherFlyout* weatherWindow() const;           // nullptr — закрыто
    QRect forecastRect(int i) const;                // i-й день прогноза в координатах содержимого; пусто — подробностей нет
    Summary summary() const;
    QRect summaryRect() const;                      // в координатах содержимого
    QRect dayRect(const QDate& day) const;          // клетка дня показанной сетки; пусто — дня на ней нет
    static QStringList selfTest();                  // на временном файле дел

signals:
    void openDateSettings();
    void openTimer();
    void join(const CalendarFeed::Meeting& m);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    QDate today() const;
    QDate shownFirst() const;                       // первое число показываемого месяца
    int firstDow() const;
    void shift(int months);
    void syncLinks();
    QRect gridRect() const;                         // в координатах содержимого
    QRect cellRect(int row, int col) const;
    QPoint cellAt(const QPoint& pt) const;          // {row, col} или {-1, -1}
    void paintWeather(QPainter& p, int left);       // left — где кончается дата, правее неё — погода
    QList<WeatherWidget::Day> forecast() const;     // дни прогноза под датой, с сегодняшнего
    int forecastAt(const QPoint& pt) const;         // -1 — не над днём
    void syncMore();
    void paintZones(QPainter& p);
    void paintSummary(QPainter& p);
    Plans::Marks dashes(const QDate& day, const Plans::Marks& own) const; // чёрточки под числом, всего не больше трёх
    void reload();
    void refresh(const Plans::Data& d);
    // Добавили дело в окошке дня: капля из поля ввода в клетку, по прилёте вырастает чёрточка
    void land(const Plans::Data& d, const QDate& day, const QRect& from);
    bool animated() const;
    qreal dashGrow(qint64 now) const;               // 0…1: насколько выросла новая чёрточка
    void watch();                                   // следить за файлом дел
    void goTo(const QDate& day);                    // перелистнуть к месяцу этого дня
    void showToday();                               // нынешний месяц; открытое окошко — на сегодня

    WeatherWidget::Cached m_weather;
    QStringList m_zones;
    int m_top = 0;                                  // высота строк городов: всё ниже черты сдвигается на неё
    int m_off = 0;                                  // на сколько сетка сдвинута вниз: города и полоса прогноза
    bool m_live = true;
    bool m_file = false;                            // дела читаются и пишутся
    bool m_weeks = false;
    bool m_hasMeetings = false;
    QList<CalendarFeed::Meeting> m_meetings;
    QHash<QDate, int> m_busy;                       // сколько встреч в дне
    Plans::Data m_data;
    QPointer<DayFlyout> m_day;
    QPointer<WeatherFlyout> m_wx;
    bool m_detail = false;                          // есть подробная погода: под прогнозом кнопка
    int m_hoverFc = -1;                             // день прогноза под мышью
    int m_room = 0;                                 // сколько по высоте есть окошку дня
    bool m_sumHover = false;
    QDateTime m_now;
    int m_shift = 0;
    QPoint m_hoverCell{-1, -1};                     // {row, col} под курсором
    FlyoutItem* m_title = nullptr;                  // месяц и год: щелчок возвращает к сегодняшнему
    FlyoutItem* m_prev = nullptr;
    FlyoutItem* m_next = nullptr;
    FlyoutItem* m_addPlan = nullptr;                // «＋ Дело»
    FlyoutItem* m_timerButton = nullptr;            // «Таймер»
    FlyoutItem* m_more = nullptr;                   // «Подробная погода»
    FlyoutLink* m_settings = nullptr;
    FlyoutLink* m_today = nullptr;
    QTimer m_timer;
    struct Fresh { QDate day; int dash = -1; qint64 at = 0; }; // новая чёрточка: чья, какая по счёту и когда прилетит
    Fresh m_fresh;
    QTimer m_growing;
    QElapsedTimer m_life;
    bool m_testMotion = false;                      // самопроверка: движение без показа окошка
};
