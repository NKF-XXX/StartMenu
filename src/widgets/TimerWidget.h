#pragma once
#include <QElapsedTimer>
#include <QList>
#include <QRect>
#include <QTimer>

#include "WidgetBase.h"
#include "../WaitLogic.h"

class ClickWatch;
class QLineEdit;

// Виджет «Таймер»: Pomodoro, обратный отсчёт и секундомер. Время считается по монотонной метке (QElapsedTimer),
// поэтому всё продолжает идти, пока меню скрыто. UI-таймер 250 мс работает только пока виджет виден;
// сигнал об окончании даёт отдельный одноразовый таймер. Состояние пишется в %LOCALAPPDATA%/StartMenu/widgets/timer.json
// (метки конца — абсолютное время) и восстанавливается при перезапуске меню.
// В режиме «Таймер», пока отсчёт не идёт, клик по цифрам открывает на их месте поле ввода своего времени.
class TimerWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit TimerWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("timer"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }   // заголовок рисует основа
    QSize defaultSize() const override { return QSize(DefaultWidth, 340); }
    QSize minSize() const override { return QSize(224, 260); }

    void setTestState(int mode);   // для снимков: 0 помодоро идёт, 1 таймер на паузе, 2 секундомер с кругами
    void setTestInput(const QString& text, bool bad);   // для снимков: открытое поле ввода (после setTestState(1))
    static QStringList selfTest();

    // свёрнутый вид
    QString foldTitle() const override { return title(); }
    QString foldSummary() const override;
    bool foldAlert() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override { paintDialIcon(p, r, c, true); }
    int foldPollMs() const override { return 500; }
    void foldChanged(bool folded) override;
    void asleepChanged(bool asleep) override;
    FoldInfo foldInfo() const override;
    RowInfo rowInfo() const override;
    QString foldHint() const override;
    bool foldMiddle() override;
    void foldMenu(QMenu& menu) override;

protected:
    void paintContent(QPainter& p) override;
    bool event(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    // Обратный отсчёт: пока идёт — endAt (метка конца), на паузе — left
    struct Countdown
    {
        bool running = false;
        qint64 endAt = 0;
        qint64 left = 0;
        qint64 total = 0;
        qint64 flashUntil = 0;
        QTimer* alarm = nullptr;
        qint64 remaining(qint64 now) const { return running ? qMax<qint64>(0, endAt - now) : left; }
    };
    struct Btn
    {
        QRect r;
        int act = 0;
        QString text;
        bool primary = false;
        bool on = false;
        bool tab = false;
        bool run = false;    // строка таймера панели: рисуется отдельно
        int icon = -1;       // Glyphs::Kind вместо слова (слово не влезло): text остаётся для подсказки
    };
    struct Spec
    {
        int act;
        QString text, alt;
        bool primary = false;
        bool on = false;
        int weight = 1;
        int icon = -1;       // Glyphs::Kind: если text не влез, рисуется он, а не alt
    };

    void reloadRuns();                           // таймеры панели (timers.json): те же показываем и здесь
    QList<TimerFile::Run> m_runs;
    qint64 nowMs() const { return m_clock.elapsed(); }
    qint64 phaseMs() const;
    qint64 swElapsed(qint64 now) const;
    void startStop(Countdown& c);
    void finish(Countdown& c, bool pomo);
    void adjustTimer(qint64 delta);
    void setPreset(int minutes);
    void saveState() const;
    void loadState();
    void watchState();          // панель ставит таймер на паузу и убирает его через тот же файл
    void reloadState();
    void act(int a);
    int foldMode() const;       // что показать свёрнутым: идущий отсчёт, иначе открытая вкладка
    bool foldRunning() const;
    static Spec startSpec(bool running, bool paused);
    void addRow(const QRect& area, const QList<Spec>& specs);
    void drawRing(QPainter& p, const QRect& area, double frac, const QString& mainText, const QString& subText, bool flash);
    void drawButtons(QPainter& p);
    int hitButton(const QPoint& pt) const;

    bool editable() const { return m_mode == 1 && !m_timer.running && !m_field; }
    void openField(const QString& text);          // само поле, без захвата клавиатуры
    void beginEdit();
    void endEdit(bool giveBackToMenu);
    bool startEntered(const QString& text);       // false — время не понято, поле остаётся

    QElapsedTimer m_clock;
    QTimer m_tick;
    int m_mode = 0;   // 0 Pomodoro, 1 Таймер, 2 Секундомер
    mutable QByteArray m_disk;  // что последним записали или прочитали сами
    bool m_noPersist = false;   // снимки: файл не трогаем

    Countdown m_pomo, m_timer;
    bool m_phaseWork = true;
    int m_cycles = 0;

    bool m_swRunning = false;
    qint64 m_swStart = 0, m_swAcc = 0;
    QList<qint64> m_laps;   // накопленное время на момент каждого круга
    int m_lapScroll = 0;    // сколько кругов пролистано
    int m_lapH = 22;        // высота строки круга

    QList<Btn> m_btns;      // заполняется при рисовании
    QRect m_lapRect;
    int m_hover = -1;

    ClickWatch* m_click = nullptr;
    QLineEdit* m_field = nullptr;   // поле ввода времени, пока открыто
    bool m_bad = false;             // введённое не понято
    bool m_holding = false;         // меню предупреждено: занято, не закрываться
    bool m_digitsHot = false;       // мышь над цифрами, по которым можно нажать
    QRect m_digitsRect;             // цифры кольца (заполняется при рисовании)
    QRect m_fieldRect;              // куда встаёт поле
    int m_digitsPx = 26;
};
