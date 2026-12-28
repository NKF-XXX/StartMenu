#pragma once
#include <QTimer>

#include "../EnergyUse.h"
#include "WidgetBase.h"


// Виджет «Электричество»: сколько процессор и видеокарта съели за день по часам и сколько берут сейчас.
// Диспетчер задач — в меню правой кнопки, как у «Монитора».
class ClickWatch;

class EnergyWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit EnergyWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("energy"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override { return QSize(300, 260); }
    QSize minSize() const override { return QSize(200, 110); }

    void setTestState(int kind);   // для снимков: 0 — день, 1 — первый день, 2 — только процессор, 3 — датчиков нет

    QString foldSummary() const override;
    FoldInfo foldInfo() const override;
    void foldMenu(QMenu& menu) override;
    QRect foldHeader() const override { return QRect(0, 5, width(), 34); }
    RowInfo rowInfo() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void tileLiveChanged(bool on) override;
    void asleepChanged(bool asleep) override;
    int foldPollMs() const override { return 2000; }
    void foldTick() override { tick(); }

private:
    void tick();
    void openReport();           // подробный отчёт: день, месяц, год

    ClickWatch* m_click = nullptr;
    QTimer m_timer;
    Energy::Reading m_now;
    Energy::Day m_day;
    QRect m_bars;           // где столбики (заполняется при рисовании)
    bool m_ready = false, m_whole = false, m_test = false;
};
