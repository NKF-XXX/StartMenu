#pragma once
#include <QHash>
#include <QPixmap>
#include <QTimer>

#include "../DayStats.h"
#include "WidgetBase.h"

class ClickWatch;

// Виджет «Сегодня в цифрах»: сколько времени за компьютером и в каких программах. Данные пишет OpenDayTrace, здесь они только читаются:
// при показе и раз в минуту, пока виджет виден.
// Клик открывает OpenDayTrace (когда данных нет — кнопка); не нашли, где программа стоит, — ни клика, ни кнопки.
class TodayWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit TodayWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("today"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override { return QSize(300, 260); }
    QSize minSize() const override { return QSize(200, 110); }

    void setTestState(int kind);   // для снимков: 0 — день, 1 — сегодня записи ещё нет, 2 — OpenDayTrace не стоит, 3 — запись старая

    QString foldTitle() const override;
    QString foldSummary() const override;
    FoldInfo foldInfo() const override;
    QRect foldHeader() const override { return QRect(0, 5, width(), 34); }
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void tileLiveChanged(bool on) override;
    void asleepChanged(bool asleep) override;
    int foldPollMs() const override { return 60000; }
    void foldTick() override { reload(); }

private:
    void reload();
    bool hasData() const { return m_day.ok && m_day.total > 0; }
    void setApp(const QString& path);       // курсор и подсказка: есть ли что открывать
    bool hot(const QPoint& pt) const;       // здесь клик откроет программу
    void open() const;
    QPixmap iconFor(const DayStats::App& a, int px);
    QColor toneOf(int app) const;   // спокойный цвет по месту в списке; прочее — серый
    void paintEmpty(QPainter& p, int top);
    void paintHours(QPainter& p, const QRect& r) const;   // минуты за компьютером по часам

    QTimer m_timer;
    ClickWatch* m_click = nullptr;
    QString m_app;          // путь к OpenDayTrace; пусто — не нашли
    QRect m_button;         // кнопка в пустом состоянии (заполняется при рисовании)
    bool m_hover = false;   // мышь над кнопкой
    DayStats::Day m_day;
    int m_prev = -1;
    bool m_installed = true;
    bool m_test = false;
    QDateTime m_now;
    QHash<QString, QPixmap> m_icons;
};
