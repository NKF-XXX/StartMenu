#pragma once
#include <deque>

#include "WidgetBase.h"
#include "../SystemStats.h"

class QTimer;
class ClickWatch;
class MonitorFlyout;

// Виджет «Монитор» (id sysmon): ЦП, ОЗУ, ГП, диск C и сеть — крупное значение и график за последние ~60 с.
// Какие метры показывать, задаёт Settings::sysmonMetrics (общая настройка с панелью задач: 1 ЦП, 2 ОЗУ, 4 ГП, 8 диск C, 16 видеопамять);
// сеть показывается внизу, только когда выбраны все четыре (как был полный вид).
// Опрос раз в секунду, только пока виджет виден. При малом размере остаются только числа.
class SystemMonitorWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit SystemMonitorWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("sysmon"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }   // заголовок рисует основа
    QSize defaultSize() const override;
    QSize minSize() const override;
    void settingsReloaded() override;
    // Окошко над островком: график сразу с историей, которую накопила панель
    struct Sample { double cpu = 0, ram = 0, gpu = 0, vram = 0, disk = 0, down = 0, up = 0; };
    void foldMenu(QMenu& menu) override;
    void seed(const QList<Sample>& past);
    void setMetrics(int mask, bool net = false);   // метры без Settings (снимки): биты как в Settings::sysmonMetrics

    void fillTest();   // только для снимков (--render-widgets): выдуманные числа и графики вместо настоящих замеров

    // свёрнутый вид
    QString foldSummary() const override;
    bool foldAlert() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override { paintBarsIcon(p, r, c); }
    int foldPollMs() const override { return 3000; }
    void foldTick() override;
    FoldInfo foldInfo() const override;
    RowInfo rowInfo() const override;
    void foldChanged(bool folded) override;
    void asleepChanged(bool asleep) override;

protected:
    void paintContent(QPainter& p) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    static constexpr int kHistory = 60;
    using Series = std::deque<double>;

    void tick();
    int rowAt(const QPoint& pos) const;   // бит метра под курсором (32 — сеть), 0 — мимо
    void openDetails(int bit);            // подробное окно рядом с виджетом
    int rowCount() const;
    // Сигнал — только нехватка оперативной памяти: процессор и видеокарта при рендере заняты всегда, это не беда
    static constexpr int RamAlert = 90;
    int ramPercent() const;
    QList<QPair<QString, int>> foldValues(int limit = 2) const;   // название метра и проценты (-1 — нет данных)
    static void push(Series& s, double v);
    void drawRow(QPainter& p, const QRect& r, const QString& label, const QString& value, const QString& detail,
                 const Series& main, double maxValue, const Series* second = nullptr, double alertAt = 2,
                 const QStringList& shorter = {}, int cell = 0) const;   // alertAt 2 — сигнала не бывает; shorter — значение короче для узкой строки; cell: 1 — колонка в низком широком, 2 — единственная метрика

    int m_mask = 15;
    bool m_net = true;                   // строка сети
    QList<QPair<int, QRect>> m_rowRects;  // где нарисованы метры
    ClickWatch* m_click = nullptr;
    QPointer<MonitorFlyout> m_details;
    SystemStats m_stats;
    QTimer* m_timer = nullptr;
    Series m_cpu, m_ram, m_gpu, m_vram, m_disk, m_down, m_up;
};
