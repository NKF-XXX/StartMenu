#pragma once
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QTimer>
#include <functional>

#include "CalendarFeed.h"
#include "Config.h"
#include "Flyout.h"
#include "PlanStore.h"

// Окошко дня рядом с календарём: список дня (встречи по ссылке и свои дела) и форма нового дела или правки.
// Живёт в паре с CalendarFlyout: данные берёт у него, записанное отдаёт обратно.
class AppPicker;
class DayChip;
class IconCache;
class QLineEdit;
class TimeDial;

class DayFlyout : public Flyout
{
    Q_OBJECT
public:
    struct Entry                                   // строка списка дня
    {
        bool meeting = false;
        CalendarFeed::Meeting m;                   // встреча
        Plans::Row r;                              // своё дело
    };
    struct Agenda
    {
        QList<Entry> rows;                         // видимые строки
        int more = 0;                              // сколько не поместилось
    };
    static constexpr int InnerW = 316, MaxRows = 6;

    // file — дела читаются и пишутся (у снимков — нет); now замирает у снимков и самопроверок
    DayFlyout(const TaskbarLook& look, const QDateTime& now, bool file);

    void setDay(const QDate& day);                  // другой день: набранное остаётся, правка сохраняется
    QDate day() const { return m_day; }
    void setNow(const QDateTime& now);
    void setData(const Plans::Data& d);
    void setMeetings(const QList<CalendarFeed::Meeting>& list);
    void setRoom(int room);                         // сколько по высоте есть острову (0 — не ограничено)
    void restoreDraft();                            // набранное и не добавленное в прошлый раз
    void focusText();
    Agenda agenda() const;
    QRect rowRect(int i) const;                     // i-я видимая строка в координатах содержимого

    bool stepBack() override;                       // выбор программы, потом правка
    bool wantsDrop() const override;

    // Форма: снимки и самопроверки делают то же, что человек
    void type(const QString& line);
    void setTime(const QTime& t);                   // недействительное — стереть
    void setNoTime(bool on);
    void setRepeat(Plans::Repeat r);
    void setTimes(int times);
    void setEvery(int every);
    void openPicker();
    void closePicker();
    bool paste(const QString& text);                // ссылка или путь — «что открыть»; false — не похоже
    void chooseApp(const Item& app);
    void clearTarget();
    void setWhat(const QString& what);
    void startEdit(const QString& id);
    void submit();                                  // «Добавить» или «Сохранить»
    void cancelEdit();

    // Выдуманный список программ для снимков и самопроверок: настоящий тогда не читается
    static void setTestApps(const QList<Item>& all, const QList<Item>& recent = {});
    static QStringList selfTest();                  // на временном файле дел

signals:
    void stored(const Plans::Data& d);              // записали: календарю показать новое
    // Новое дело, перед stored (у календаря ещё прежние дела): каким станет файл, чей день и где поле ввода на экране
    void added(const Plans::Data& d, const QDate& day, const QRect& fieldGlobal);
    void showDay(const QDate& day);                 // «завтра …»: показать, куда попало
    void join(const CalendarFeed::Meeting& m);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool event(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    enum class Part { None, Check, Text, Cross, Join, Undo };
    struct Hit
    {
        Part part = Part::None;
        int row = -1;
        bool operator==(const Hit& o) const { return part == o.part && row == o.row; }
    };
    struct Form                                     // то, что стоит в полях и кнопках
    {
        QString text;
        QTime time;                                 // вписано кнопками; нет — берётся из строки
        bool noTime = false;                        // нажато «Без времени»
        bool repeatSet = false;
        Plans::Repeat repeat = Plans::Repeat::None;
        bool timesSet = false;                      // выбрано здесь, а не взято из прошлого раза
        int times = 3, every = 5;
        bool desk = true;                           // без времени: напомнить, когда сядут за компьютер
        bool chosen = false;                        // что открыть: программа или ссылка выбраны
        Plans::Target target;                       // what — как набрано
    };
    struct Label                                    // подпись, которую рисует окошко
    {
        QRect rect;
        QString text;
        bool wrap = false;
    };

    Plans::Parsed build() const;                    // что получится, если добавить сейчас
    Plans::Target cooked() const;                   // «что открыть» в том виде, в каком запишется
    bool targetOk() const;
    bool canSubmit() const;
    QString statusText() const;
    QString whatHint() const;
    QString ringText(const Plans::Parsed& p) const; // «12:40, 12:45 и 12:50»
    bool editing() const { return !m_editId.isEmpty(); }
    QDate formDay() const { return editing() ? m_editDay : m_day; }
    Form freshForm() const;
    void loadForm();                                // поля — из m_form
    void timeTyped();
    int shape() const;                              // от чего зависит, какие строки есть в форме
    void stepTime(bool hours, int dir);
    QTime suggestedTime() const;
    void finishEdit(bool keep);
    void refresh(const Plans::Data& d);
    void reload();
    void write(const Plans::Data& d);               // записали: показать и отдать календарю
    void chooseFile();
    bool dropFile(const QString& path);
    void loadApps();
    void fillPicker();
    QList<Item> recentApps() const;
    QPixmap appIcon(const Item& app, int size) const;

    void sync();                                    // кнопки, подписи и раскладка — по m_form
    void relayout();
    int layoutForm(int top, bool compact, bool apply); // где кончается форма; apply — расставить
    QList<Entry> entries() const;                   // весь список дня
    int scrollMax() const;
    // Отметка дела: галочка штрихом, черта, и строка уезжает вниз (сделанное — в конце списка; в файле порядок прежний)
    static QString keyOf(const Entry& e);
    qint64 ms() const { return m_testNow >= 0 ? m_testNow : m_life.elapsed(); }
    bool animated() const;
    int visibleRows(int all) const;
    qreal slot(int i, int all) const;               // место i-й строки, px от начала списка
    qreal rowY(const QList<Entry>& all, int i, qint64 now) const; // где она сейчас
    void checkShape(const Entry& e, qint64 now, qreal& tick, qreal& strike) const;
    void toggle(const Entry& e);
    void reorder(const std::function<void()>& change, qint64 at); // строки, сменившие место, едут с того, где стоят
    void advance();
    void stopMotion();
    void resetScroll();                             // сегодня начинаем с того, что ещё не закончилось
    void showEntry(const QString& id);              // прокрутить до своего дела
    Hit hitAt(const QPoint& pt) const;
    QRect undoRect() const;                         // «Вернуть» под списком
    int textLeft() const;                           // где начинается текст строки
    int textRight(const Entry& e) const;
    void paintList(QPainter& p);
    QString fieldCss() const;

    bool m_file = false;
    QDate m_day;
    QDateTime m_now;
    Plans::Data m_data;
    bool m_hasMeetings = false;
    QList<CalendarFeed::Meeting> m_meetings;
    int m_room = 0;
    Form m_form, m_stash;                           // m_stash — новое дело, пока правится старое
    QString m_editId;
    QDate m_editDay;
    Plans::Item m_orig;                             // правимое дело, каким было
    bool m_failed = false;                          // не записалось: набранное осталось
    bool m_more = false;                            // раскрыт второй ряд повторов
    bool m_picking = false;

    QList<Plans::Removed> m_removed;                // пока можно «Вернуть»
    QTimer m_undo;
    int m_listRows = 1, m_scroll = 0, m_formH = 0;
    struct Slide { qreal from = 0; qint64 at = 0; };                       // откуда едет и с какого мс
    struct Mark { qreal tick = 0, strike = 0; bool on = false; qint64 at = 0; }; // с чего догоняют отметку
    QHash<QString, qint64> m_hold;                  // только что отмеченные: до этого мс стоят на месте
    QHash<QString, Slide> m_slides;
    QHash<QString, Mark> m_checks;
    QTimer m_anim;
    QElapsedTimer m_life;
    qint64 m_testNow = -1;                          // самопроверка: своё время
    bool m_testMotion = false;                      // и движение без показа окошка
    QString m_press;                                // строка под нажатой кнопкой мыши
    int m_lineY = 0;
    Hit m_hover;
    QList<Label> m_labels;

    QLineEdit *m_text = nullptr, *m_hour = nullptr, *m_min = nullptr, *m_what = nullptr;
    DayChip *m_noTimeChip = nullptr, *m_plusHour = nullptr, *m_appButton = nullptr, *m_appChip = nullptr, *m_appClose = nullptr, *m_fileButton = nullptr, *m_add = nullptr,
            *m_cancel = nullptr;
    QList<DayChip*> m_repeatChips, m_moreChips, m_timesChips, m_everyChips, m_deskChips;
    TimeDial* m_dial = nullptr;                     // на низком экране его нет: остаются поля
    int m_shape = 0;
    QTimer m_settle;                                // колесо ещё крутят: новые строки формы подождут
    AppPicker* m_picker = nullptr;
    IconCache* m_icons = nullptr;

    static inline Form s_draft;                     // набранное и не добавленное — вернётся при следующем открытии
    static inline bool s_hasDraft = false;
};
