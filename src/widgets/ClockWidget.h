#pragma once
#include <QDateTime>
#include <QRect>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include "../CalendarFeed.h"
#include "../PlanStore.h"
#include "WidgetBase.h"

class QLineEdit;
class QTimeZone;

// Виджет «Часы и календарь»: время, дата, мини-календарь месяца; где хватает места — ещё и мировое время (города — Settings::clockZones).
// Секундный таймер работает только пока виджет виден.
class ClockWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit ClockWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("clock"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }   // заголовок рисует основа
    bool titleFits() const override;
    QSize defaultSize() const override;
    QSize minSize() const override;
    void settingsReloaded() override;
    bool wheelIsOwn(const QPoint& local) const override;
    bool enterKeys() override;

    static QString cityName(const QString& entry);  // название города по записи списка (Cities)
    static QString shift(const QDateTime& here, const QTimeZone& there);   // «+3 ч», «завтра», «вчера»; пусто — то же время
    static QStringList selfTest();
    void setDemoPlans(const Plans::Data& d);   // для снимков: выдуманные дела вместо файла

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override { paintDialIcon(p, r, c, false); }
    int foldPollMs() const override { return 1000; }
    FoldInfo foldInfo() const override;
    RowInfo rowInfo() const override;
    void foldChanged(bool folded) override;
    void asleepChanged(bool asleep) override;

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    bool event(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void paintZones(QPainter& p, const QRect& area, const QStringList& zones, const QDateTime& now) const;

    // Строка дня: своё дело или встреча из календаря по ссылке (у неё пустой id)
    struct Line
    {
        QString id, text;
        QTime time;
        bool done = false;
        QUrl join;
        bool repeat = false;
    };
    QList<Line> lines(const QDate& day) const;
    void paintLines(QPainter& p, const QRect& area, const QList<Line>& all, int from);
    void paintPlans(QPainter& p, const QRect& area, const QDate& day, const QDate& today);
    void paintDay(QPainter& p, const QRect& area, const QDate& today);
    // Дела дня на месте календаря: список и поле «17:00 позвонить». write — сразу писать
    void openDay(const QDate& day, bool write);
    bool dayKey(int key);   // клавиши открытого дня, пока поле держит клавиатуру
    void closeDay();
    void placeInput();
    QDate dayAt(const QPoint& pt) const;
    void startEdit(const QString& id);
    bool submit();
    void removePlan(const QString& id);
    void undoRemove();
    void beginInput();
    void endInput(bool giveBackToMenu);
    void loadMeetings();
    void reloadPlans();

    Plans::Data m_plans;
    QDateTime m_plansAt;        // время файла дел, который уже прочитан
    bool m_planDemo = false;
    QDate m_picked;             // выбранный день; нет — сегодня
    QRect m_gridRect;           // сетка дней и её первое число (заполняются при рисовании)
    QDate m_gridFirst;
    QList<std::pair<QRect, Line>> m_planRects;
    bool m_dayView = false;     // открыт день, а не месяц
    QRect m_calRect;            // место календаря, оно же — дня
    QRect m_backRect, m_addRect, m_headRect, m_undoRect, m_moreRect;
    QString m_fresh;            // только что записанное дело: стоит первым и выделено, пока меню не закрыли
    bool m_reveal = false;      // открытому дню прокрутить список до него
    bool m_peek = false;        // низкая карточка без календаря: по дате раскрыт месяц
    QRect m_dateRect;           // время и дата, по которым он раскрывается
    QString m_pressId;          // строка последнего нажатия: двойной щелчок снимает отметку и правит дело
    bool m_pressDone = false;
    QStringList m_sceneNames;   // какие сцены есть в меню: дело с удалённой так и говорит
    QDateTime m_scenesAt;
    int m_sel = -1;             // строка, выбранная стрелками; нет — пишут новое дело
    int m_from = 0, m_fits = 0; // день не помещается: с какой строки и сколько видно
    QLineEdit* m_input = nullptr;
    bool m_typing = false;      // клавиатура у нас
    QString m_editId, m_note;   // что правим; сообщение под полем
    QList<Plans::Removed> m_removed;
    QTimer m_undo;
    QList<CalendarFeed::Meeting> m_meetings;
    QString m_meetSealed;       // чьи это встречи: зашифрованная ссылка из настроек
    qint64 m_meetNext = 0;      // когда читать снова, мс с эпохи
    int m_meetSerial = 0;
    QTimer m_timer;
    int m_monthShift = 0;       // на сколько месяцев листали от текущего
    QRect m_prevRect, m_nextRect, m_titleRect;   // области стрелок и заголовка месяца (заполняются при рисовании)
};
