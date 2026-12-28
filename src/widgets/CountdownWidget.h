#pragma once
#include <QDateTime>
#include <QTimer>

#include "../PlanStore.h"
#include "WidgetBase.h"

class ClickWatch;

// Виджет «Сколько осталось»: дни до ближайших дел из календаря у часов. Крупно — ближайшее или выбранное щелчком.
// Дела с частым повтором (каждый день, будни, неделя) не считаются: до них всегда «скоро».
class CountdownWidget : public WidgetBase
{
    Q_OBJECT
public:
    struct Goal
    {
        QString id, text;
        QDate day;
        int days = 0;
    };

    explicit CountdownWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("countdown"); }
    static QString widgetTitle();
    static QList<Goal> goals(const Plans::Data& d, const QDate& today);   // по порядку дней, не дальше трёх лет
    static QString daysWord(int n);      // «день», «дня», «дней»
    static QString daysText(int n);      // «сегодня», «завтра», «3 дня»
    static QStringList selfTest();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }
    QSize defaultSize() const override { return QSize(DefaultWidth, 190); }
    QSize minSize() const override { return QSize(150, 64); }
    void settingsReloaded() override;
    void setDemo(const Plans::Data& d, const QDate& today);   // для снимков

    QString foldSummary() const override;
    FoldInfo foldInfo() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override { paintDialIcon(p, r, c, false); }
    int foldPollMs() const override { return 60000; }
    void foldTick() override { reload(); }

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void tileLiveChanged(bool on) override;
    void asleepChanged(bool asleep) override;

private:
    void reload();
    void order();                        // выбранное дело — первым
    void pick(const QString& id);

    QTimer m_timer;
    ClickWatch* m_click = nullptr;
    Plans::Data m_plans;
    QDateTime m_at;                      // время файла дел, который уже прочитан
    QDate m_today;
    QList<Goal> m_goals;
    QList<std::pair<QRect, QString>> m_rows;   // строки списка (заполняются при рисовании)
    bool m_demo = false;
};
