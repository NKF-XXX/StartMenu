#pragma once
#include <QPixmap>
#include <QList>
#include <QRect>
#include <QWidget>

// «Умные направляющие» при перетаскивании и растягивании виджетов (режим «Свободно»).
// snapMove / snapResize — чистые функции без обращения к окнам, их удобно проверять отдельно.
// Прямоугольники берутся «по рёбрам»: правый край = x + width (а не QRect::right()).
namespace WidgetSnap
{
constexpr int Threshold = 8;   // на каком расстоянии (px) край «прилипает»
constexpr int Gap = 10;        // стандартный зазор (как у колонки виджетов)

// Одна направляющая в глобальных координатах экрана
struct Guide
{
    enum Kind { Line, Span };
    Kind kind = Line;
    bool vertical = true;   // Line: вертикальная линия x = pos, от y = from до to (иначе горизонтальная y = pos, от x = from до to)
                            // Span: размерная отметка с засечками; vertical = true — отрезок по вертикали на x = pos
    int pos = 0, from = 0, to = 0;
};

struct Result
{
    QRect box;               // куда встал прямоугольник
    QList<Guide> guides;     // что нарисовать (пусто — ничего не прилипло)
};

// Тянут весь прямоугольник: прилипают левый/правый/верхний/нижний края и центры к краям меню и других виджетов,
// зазор до соседа к Gap, равные отступы между двумя соседями.
Result snapMove(const QRect& box, const QRect& menu, const QList<QRect>& others, int threshold = Threshold, int gap = Gap);

// Тянут правый нижний угол (левый верх стоит): прилипают правый/нижний край и размер (ширина/высота как у других).
Result snapResize(const QRect& box, const QRect& menu, const QList<QRect>& others, int threshold = Threshold, int gap = Gap);

// Перетаскиваемый виджет box рядом с местом в колонке у края (left/right; пустое — там места нет): 1 — слева, 2 — справа.
// 0 — не у края: свободное место или (курсор над меню) внутрь меню.
constexpr int SlotX = 48, SlotY = 96;
int edgeSide(const QRect& box, const QPoint& cursor, const QRect& menu, const QRect& left, const QRect& right);
}

// Пунктирная отметка «виджет встанет сюда, к краю меню»; нажатия пропускает
class SlotHint : public QWidget
{
    Q_OBJECT
public:
    explicit SlotHint(QWidget* owner);
    void showAt(const QRect& global, const QString& label);
    // Рамка вокруг того, что несут, и подпись под ней (внизу нет места — над ней): само содержимое видно
    void showAround(const QRect& box, const QString& label);
    // То же, но самого предмета под рамкой нет (островок остался на панели) — рисуем его снимок на подложке
    void showPicture(const QPixmap& pm, const QRect& box, const QString& label);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QFont labelFont() const;
    QString m_label;
    QPixmap m_pic;
    QRect m_box, m_pill;   // showAround: в координатах окна; у showAt пустые
};

// Прозрачное безфокусное окно поверх экрана меню: рисует направляющие и пропускает все нажатия.
// Показывается, пока есть что рисовать; clear() его прячет.
class SnapOverlay : public QWidget
{
    Q_OBJECT
public:
    // Одно окно на владельца (меню); создаётся при первой надобности
    static SnapOverlay* of(QWidget* owner);

    void setGuides(const QList<WidgetSnap::Guide>& guides, const QRect& screenGeometry);
    void clear();

protected:
    void paintEvent(QPaintEvent*) override;

private:
    explicit SnapOverlay(QWidget* owner);

    QList<WidgetSnap::Guide> m_guides;
};
