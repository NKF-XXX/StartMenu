#pragma once
#include "EnergyUse.h"
#include "Flyout.h"

#include <QList>
#include <QPointer>

// «Электричество: отчёт»: сегодня по часам, 30 дней столбиками и год клеточками, как календарь активности.
// Денег нет нигде: только Вт·ч, часы и доли.
class EnergyFlyout : public Flyout
{
    Q_OBJECT
public:
    enum Page { DayPage, MonthPage, YearPage, PageCount };

    explicit EnergyFlyout(const TaskbarLook& look, Page page = DayPage);

    void start();                    // читать настоящие данные и обновлять, пока окно открыто
    Page page() const { return m_page; }
    void setPage(Page p);

    void fillDemo(bool empty);       // снимки: выдуманная история; empty — первый день, истории ещё нет
    static QStringList selfTest();

    // Открыть у виджета: в меню — над ним, отдельный — сбоку, в окошке панели — над островком
    static void openFor(QWidget* widget, int placement, bool docked);

    struct Sum
    {
        double cpu = 0, gpu = 0, onSec = 0;
        QDate top;                   // самый прожорливый день
        double topWh = 0;
        int days = 0;
        double total() const { return cpu + gpu; }
    };
    static Sum sum(const QMap<QDate, Energy::Past>& days, const QDate& from, const QDate& to);
    static double usual(const QMap<QDate, Energy::Past>& past); // обычный день (медиана); -1 — прожитых дней меньше трёх
    static QString compare(double today, double usual);         // сравнение словами

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    static constexpr int W = 584, H = 400, Margin = Pad, TabW = 76, TabH = 28, Days = 30, Weeks = 53;

    void reload();
    QRectF content() const;
    QRectF tab(int i) const;
    QRectF chart() const;
    QDate since() const;             // с какого дня есть данные
    QDate yearStart() const;         // левый верхний угол сетки года
    QMap<QDate, Energy::Past> all() const; // прожитые дни и сегодняшний
    QRectF cell(const QDate& d) const;
    int tabAt(const QPointF& at) const;
    int itemAt(const QPointF& at) const; // час, номер столбика или клетки; -1 — мимо
    void paintChartDay(QPainter& p);
    void paintChartMonth(QPainter& p);
    void paintChartYear(QPainter& p);
    void paintEmpty(QPainter& p, const QString& text);
    void paintStats(QPainter& p, const Sum& period, const Sum& ever);

    Page m_page;
    QTimer m_timer;
    Energy::Day m_day;
    QMap<QDate, Energy::Past> m_past;
    QDate m_today;
    bool m_demo = false, m_ready = false;
    int m_tabHover = -1, m_tabDown = -1, m_item = -1;
};
