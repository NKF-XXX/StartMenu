#pragma once
#include <deque>
#include "../AudioControl.h"
#include "WidgetBase.h"

class QTimer;

// Виджет «Микрофон»: выключатель, чувствительность, индикатор уровня и список приложений, которые пишут с микрофона.
// Всё рисуется здесь же; нажатия на пустых местах уходят основе (перетаскивание в свободном режиме).
class MicWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit MicWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("mic"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override;
    QSize minSize() const override;

    void setTestState(const QString& name, float volume, bool muted, float level, const QList<Audio::AppSession>& apps,
                      const QList<Audio::Device>& devices = {});   // для снимков

    static QStringList selfTest();   // --selftest-menu; только выдуманные устройства

    // свёрнутый вид
    QString foldSummary() const override;
    bool foldAlert() const override { return m_has && m_muted; }
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    int foldPollMs() const override { return 1500; }
    void foldTick() override;
    FoldInfo foldInfo() const override;
    QString foldHint() const override;
    bool foldWheel(int steps) override;
    bool foldMiddle() override;
    void foldMenu(QMenu& menu) override;
    QRect foldHeader() const override { return m_has ? QRect(0, 4, width(), 34) : QRect(); }
    void foldChanged(bool folded) override;

protected:
    void paintContent(QPainter& p) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QRect nameRect() const;
    QRect buttonRect() const;
    QRect meterRect() const;
    QRect sliderRect() const;
    int listTop() const;
    int historyH() const;    // большой виджет: место под полосу громкости за последние секунды (0 — нет места)
    QRect historyRect() const;
    int naturalHeight() const;
    int plainHeight() const;           // без выбора микрофона и полосы истории
    int headH() const;
    int devicesHeight(bool full) const;   // блок выбора: список или одна строка; 0 — выбирать не из чего
    bool devicesFull() const;          // список помещается
    QRect deviceRect(int i) const;     // строка списка
    QRect deviceLineRect() const;      // строка с текущим именем (когда список не помещается)
    void chooseDevice(const QString& id);
    void deviceMenu(const QPoint& global);
    void refresh();          // медленные данные: устройство, громкость, mute, приложения
    void tickFast();         // быстрые: уровень
    void setFromX(int x);

    QTimer* m_fast = nullptr;
    int m_slowCount = 0;
    bool m_has = false;
    QString m_name;
    float m_volume = 0;
    bool m_muted = false;
    float m_level = 0;
    std::deque<float> m_history;   // уровень раз в 80 мс, новое в конце
    bool m_historySkip = false;
    QList<Audio::AppSession> m_apps;
    QList<Audio::Device> m_devices;
    int m_hoverDev = -1;   // строка списка под курсором; -2 — строка с именем
    bool m_drag = false;
    bool m_test = false;   // подставные данные: опрос устройства отключён
};
