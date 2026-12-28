#pragma once
#include <QList>
#include <QPointer>
#include <QRect>

#include "WidgetBase.h"

class ClaudeLimitsWidget;

// Виджет «Лимиты ИИ» (id claudelimits): один виджет вместо «Лимиты Claude» и «Лимиты ChatGPT». Внутри — по разделу на каждый
// сервис из Settings::limitsMask (Claude, ChatGPT), друг под другом, у каждого свой заголовок, полосы и кнопки. Опрос,
// кэш, вход и согласие ведёт ClaudeLimitsWidget — скрытый экземпляр на сервис, он рисует в область контейнера. Без согласия
// (Settings::limitsConsent) разделы ничего не читают и не отправляют.
class AiLimitsWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit AiLimitsWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("claudelimits"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override;
    QSize minSize() const override;

    void settingsReloaded() override;   // сервисы могли поменять в настройках

    // Только для снимков и самопроверки: состав разделов без Settings и сам раздел (kind 0 — Claude, 1 — ChatGPT; иначе nullptr)
    void setServices(int mask);
    ClaudeLimitsWidget* section(int kind) const;
    int sectionCount() const { return int(m_sections.size()); }

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    bool foldAlert() const override;
    FoldInfo foldInfo() const override;
    RowInfo rowInfo() const override;
    QRect foldHeader() const override { return QRect(0, 4, width(), 34); }
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override { paintGaugeIcon(p, r, c); }

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void tileLiveChanged(bool on) override;
    void asleepChanged(bool asleep) override;
    bool event(QEvent* e) override;

private:
    struct Section
    {
        int kind = 0;
        QPointer<ClaudeLimitsWidget> w;
    };
    QList<QRect> layoutRects() const;   // область каждого раздела (без внешних полей)
    int sectionAt(const QPoint& pt) const;
    void apply(int mask);
    void setSectionsActive(bool on);

    QList<Section> m_sections;
    int m_mask = 0;
    int m_pressed = -1;   // раздел, в кнопку которого нажали
};
