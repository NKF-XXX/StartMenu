#pragma once
#include "Flyout.h"
#include "ProcStats.h"
#include "SystemStats.h"
#include "widgets/SystemMonitorWidget.h"

#include <array>
#include <deque>

// Подробный «Монитор»: слева колонка метров, справа «Обзор» (одна минута по всем метрам) или один метр крупно —
// фраза, процент, график за минуту и кто его занял. Открывается щелчком по метру на панели или в виджете.
// Программы опрашиваются, только пока окно открыто.
class MonitorFlyout : public Flyout
{
    Q_OBJECT
public:
    enum Page { Overview, Cpu, Ram, Gpu, Disk, Net, PageCount };

    MonitorFlyout(const TaskbarLook& look, Page page);

    void seed(const QList<SystemMonitorWidget::Sample>& past, int secondsPerSample); // минута, которую уже накопили панель или виджет
    void setRenderStart(qint64 msEpoch) { m_renderAt = msEpoch; }                    // отметка «начался рендер» в обзоре; 0 — нет
    void start();                    // начать замеры
    Page page() const { return m_page; }
    void setPage(Page p);
    static Page pageOf(const QString& part);     // cpu, ram, gpu, vram, storage → страница

    void fillDemo(bool busy);        // снимки: выдуманные числа
    static QStringList selfTest(const TaskbarLook& look);

    // Фраза вверху метра: две строки через \n. who — самая тяжёлая программа, share — её доля
    static QString headline(Page p, double value, const QString& who, double share);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    static constexpr int W = 440, H = 664, Rail = 84, Margin = 18, History = 60, ButtonH = 40;
    enum Hit { HitNone = -1, HitButton = 100, HitRow = 200 };
    using Series = std::deque<double>;
    struct Drive { QString letter; double free = 0, total = 0; };

    void tick();
    void push(Page p, double v);
    void takeApps();
    void readDrives();
    int hitAt(const QPoint& pos) const;
    QRectF railCell(int page) const;
    QRectF overviewRow(int page) const;
    QRectF button() const;
    QRectF content() const;          // правая часть без полей
    QFont num(int px) const;
    bool hot(Page p) const { return m_hot[p]; }
    double now(Page p) const { return m_hist[p].empty() ? 0 : m_hist[p].back(); }
    double calm(Page p) const;       // среднее за последние 5 с: фраза и цвет не мигают
    void updateHot();
    ProcStats::Top topOf(Page p) const;
    static ProcStats::Metric metricOf(Page p);
    std::pair<QColor, QColor> tone(Page p) const;
    QString valueText(Page p) const; // «96%», «2,1 МБ/с»
    void paintRail(QPainter& p);
    void paintOverview(QPainter& p);
    void paintPage(QPainter& p);
    void paintChart(QPainter& p, const QRectF& r, Page page, bool dot, double strength);
    void paintShares(QPainter& p, double y);
    void paintDrives(QPainter& p, double y);
    void paintNet(QPainter& p, double y);
    void paintButton(QPainter& p);
    double netTop() const;

    Page m_page;
    SystemStats m_stats;
    ProcStats::Sampler* m_sampler = nullptr;
    ProcStats::Snap m_apps;
    QTimer m_timer;
    QVariantAnimation m_turn;        // смена страницы
    qreal m_turnT = 1;
    std::array<Series, PageCount> m_hist;
    Series m_up;
    std::array<bool, PageCount> m_hot{};
    QList<Drive> m_drives;
    qint64 m_renderAt = 0;
    int m_hover = HitNone, m_down = HitNone;
    bool m_demo = false;
    QString m_cpuName, m_gpuName;
};
