#pragma once
#include <QElapsedTimer>
#include <QFont>
#include <QList>
#include <QTimer>
#include <QWidget>

class Flyout;

// Циферблат: ручку ведут мышью по кругу, в центре — само время. Круг крутит ту часть, которая выбрана:
// таймер — часы (круг 24), минуты или секунды (круг 60), значение в секундах; время дня — сутки по пять минут
// или точные минуты, значение в минутах. Таймер — длительность: круг минут прибавляет час, круг секунд — минуту,
// на нуле и на 24 часах ручка упирается. Время дня — показания часов: круг минут час не меняет.
// Ручка идёт точно за мышью; колесо, клавиши, ввод цифр и притяжение к делению доезжают пружиной.
class TimeDial : public QWidget
{
    Q_OBJECT
public:
    enum class Kind { Timer, Day };
    enum class Part { Hours, Minutes, Seconds, Whole };  // Whole — сутки у времени дня
    static constexpr int DaySec = 86400, DayMin = 1440;

    TimeDial(Flyout* owner, Kind kind);

    int value() const { return m_on ? m_value : -1; }
    void setValue(int v);                          // -1 — времени нет; пока ведут ручку, не действует
    void setSuggested(int v) { m_suggested = v; update(); }  // откуда начать, когда времени ещё нет; -1 — колесо и клавиши не действуют
    Part part() const { return m_part; }
    void setPart(Part p);
    void nudge(Part p, int n);                     // на n делений части, с переносом в старшую
    int notches(QWheelEvent* e);                   // щелчки колеса; доли тачпада копятся
    void setSub(const QString& text);              // строка под цифрами
    void setFill(const QColor& c);                 // цвет дуги; недействительный — как у контролов
    bool dragging() const { return m_drag; }
    void vanish();                                 // таймер улетел: круг гаснет и возвращается

    static QStringList selfTest(Flyout* owner);

signals:
    void edited(int value);                        // изменил человек: ручкой, колесом или с клавиатуры
    void released();                               // ручку отпустили
    void focusAsked();                             // нажали на цифры: нужна клавиатура
    void entered();                                // Enter

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool focusNextPrevChild(bool next) override;
    void focusOutEvent(QFocusEvent* e) override;
    void leaveEvent(QEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    struct Ring                                    // текущий круг, в делениях выбранной части
    {
        qreal lap = 60, max = 0;
        int step = 1;
        bool wrap = false;                         // замкнут: соседнюю часть не меняет
        bool single = false;                       // один оборот: верх — упор
        bool under = false;                        // пройденный круг виден под дугой
    };
    struct Cell { QChar from, to; qreal t = 1; };  // знак, который перекатывается
    struct Seg
    {
        Part part = Part::Minutes;
        QString text;
        QList<Cell> cells;                         // справа налево: разряды не сбиваются
        qreal width = 0;                           // показанная ширина догоняет настоящую
        qreal act = 0, soft = 0;                   // плашка: выбрана; сутки
    };

    Ring ring() const;
    int unit(Part p) const;                        // секунд в делении (таймер)
    int current() const;                           // время, даже если его ещё нет
    int units() const;                             // время в делениях круга
    int withUnits(int u) const;                    // время, если поставить столько делений
    qreal base() const;
    qreal shown() const { return base() + m_off; }
    qreal thick() const { return 14.0 * width() / 232; }
    qreal radius() const { return 105.0 * width() / 232; }
    bool onRing(const QPointF& pos) const;
    qreal turnAt(const QPointF& pos) const;        // 0…1 по кругу
    QPointF spot(qreal turn, qreal r) const;
    QRectF segRect(int i) const;
    int segAt(const QPointF& pos) const;
    qreal segTarget(const Seg& s) const;
    qreal cellWidth() const;
    bool animated() const;
    void apply(int v, bool on);                    // поставить с доездом
    void glide(qreal off, const Ring& g);
    void commit();                                 // ведут: время по ближайшему делению
    int marks() const;                             // сколько рисок у нынешнего круга
    void feel(qint64 now);                         // прошли деление — щелчок ручки и риски
    static qreal presence(qint64 ms);              // видимость круга через ms после vanish
    void edit(int v);
    void typed(int digit);                         // -1 — стереть
    bool movePart(int d);
    void setHot(bool on);
    void retext(bool roll);
    QString unitName() const;
    void kick();
    void tick();

    Flyout* m_owner;
    Kind m_kind;
    Part m_part;
    QList<Seg> m_segs;
    QFont m_font;
    QString m_sub, m_buf;                          // m_buf — набранное в этой части
    QElapsedTimer m_bufAge;
    QColor m_fill;
    bool m_on = false, m_drag = false, m_hot = false;
    int m_value = 0, m_suggested = 0, m_dir = 1, m_hoverSeg = -1, m_wheel = 0;
    qreal m_acc = 0, m_last = 0;                   // куда ведут ручку: копится по кругам
    qreal m_off = 0, m_vel = 0;                    // пружина: отставание и скорость
    qreal m_onV = 0, m_grow = 0, m_marks = 1;      // появление ручки, её рост, проступание делений
    bool m_testMotion = false;                     // самопроверка: движение есть, хотя окошко не показано
    bool m_feel = false, m_wheeled = false;        // ведут мышью или колесом: только тогда щёлкает
    int m_seen = 0, m_tickMark = -1;               // пройденное деление и риска, что отзывается
    qreal m_prev = 0;
    qint64 m_crossAt = -1000, m_tickAt = -1000;    // мс по m_life
    qint64 m_goneAt = -1000;
    QElapsedTimer m_life;
    QTimer m_tick;
    QElapsedTimer m_clock;
};
