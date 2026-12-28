#pragma once
#include "Flyout.h"
#include "WaitLogic.h"

class QLineEdit;
class TimeDial;

// Окошко таймеров над островком-часами: запуск, идущие, недавние
class TimerFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int InnerW = 316, EditH = 34, ChipH = 32, RowH = 44, RecentH = 34, MaxRows = 6, TuneH = 38, DialD = 232;
    TimerFlyout(const TaskbarLook& look, const std::function<QColor(int)>& color);
    void setData(const QList<TimerFile::Run>& runs, const QList<TimerFile::Recent>& recent);
    void tune(const QString& key, bool focus);   // раскрыть правку идущего: название, цвет, время; пусто — закрыть
    void setRoom(int room);                      // сколько есть по высоте: «Недавние» — сколько влезло
    QImage snapshot(qint64 now, int sec);        // для --render-taskbar; sec — время на циферблате

signals:
    void started(const QString& name, qint64 ms, int color); // color < 0 — первый свободный
    void launched(const QRect& ringGlobal, const QColor& color); // вместе со started с круга: откуда лететь капле
    void acted(const TimerFile::Run& run, TimerFile::Act act);
    void again(const TimerFile::Run& run);       // «+5 мин» у закончившегося
    void dismissed(const TimerFile::Run& run);
    void renamed(const QString& key, const QString& name);
    void recolored(const QString& key, int color);
    void shifted(const QString& key, qint64 ms);
    void recentChanged(const QList<TimerFile::Recent>& list);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    enum What { None, Chip, Clear, Minus, Plus, Go, Toggle, Cross, Again, Done, RecentRow, RecentCross, RecentAll, RecentBack, Row, Dot, Shift, NewDot };
    struct Btn { QRect r; What what = None; int i = 0; bool operator==(const Btn& o) const { return what == o.what && i == o.i; } };
    void rebuild();                              // кнопки и высота окна
    Btn at(const QPoint& pos) const;
    void run(const Btn& b);
    void start();                                // то, что на циферблате
    void launch(const QString& name, qint64 ms); // запустить и проводить каплей
    void step(int dir);                          // «−» и «+»: крупнее, чем колесо
    void setTime(int sec);
    int newColor() const;                        // цвет следующего таймера: выбранный или первый свободный
    void syncDial();
    qint64 now() const;
    int tuned() const;                           // строка, которую правят; -1 — никакую
    int rowTop(int i) const { const int t = tuned(); return m_rowsTop + i * RowH + (t >= 0 && i > t ? TuneH : 0); }
    void commitName();
    void keepRecent(const QList<TimerFile::Recent>& list); // новый список «Недавних»
    void takeFocus(QWidget* w);
    int rows() const { return static_cast<int>(qMin<qsizetype>(m_runs.size(), MaxRows)); }

    std::function<QColor(int)> m_color;
    QList<TimerFile::Run> m_runs;
    QList<TimerFile::Recent> m_recent, m_removed; // m_removed — каким список был до крестиков, для «Вернуть»
    QList<Btn> m_btns;
    QLineEdit* m_name = nullptr;
    QLineEdit* m_rename = nullptr;               // название в строке, которую правят
    TimeDial* m_dial = nullptr;
    int m_newColor = -1;                         // -1 — не выбирали
    QString m_tuneKey;
    int m_rowsTop = 0, m_recentTop = 0;
    int m_room = 0, m_recentShown = 0;
    Btn m_hover, m_press;
    qint64 m_prevNow = 0;
    QTimer m_tick;
};
