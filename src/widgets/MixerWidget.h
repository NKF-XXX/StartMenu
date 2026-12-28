#pragma once
#include "WidgetBase.h"

class MixerView;

// Виджет «Микшер громкости» рядом с меню: тот же MixerView, что и во всплывающем окне «Звук».
// Высота по умолчанию — по содержимому; заданную мышью высоту микшер заполняет, лишние приложения скрывает.
class MixerWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit MixerWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("mixer"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override;
    QSize minSize() const override;
    int fittedHeight(int limit) const override;

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    bool foldAlert() const override { return m_muted; }
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    int foldPollMs() const override { return 2000; }
    void foldTick() override;
    FoldInfo foldInfo() const override;
    QString foldHint() const override;
    bool foldWheel(int steps) override;
    bool foldMiddle() override;
    void foldMenu(QMenu& menu) override;
    bool wheelIsOwn(const QPoint& local) const override;   // громкость — только над ползунком и программами
    QRect foldHeader() const override { return QRect(0, 0, width(), 34); }

protected:
    void resizeEvent(QResizeEvent* e) override;
    void freeDragChanged(bool on) override;
    void headerGlowChanged() override;
    void asleepChanged(bool asleep) override;

private:
    MixerView* m_view = nullptr;
    float m_volume = 0;
    bool m_muted = false;
    QString m_device;   // устройство вывода по умолчанию
};
