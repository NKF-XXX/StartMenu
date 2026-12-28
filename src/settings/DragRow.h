#pragma once
#include <QList>
#include <QPoint>
#include <QWidget>
#include <functional>

class QPainter;
class QTimer;
class QVariantAnimation;

// Строка списка, которую переставляют мышью: взяли за любое свободное место — едет за курсором, соседи расступаются.
// Соседи — видимые DragRow того же родителя. С клавиатуры: Tab на строку, ↑ и ↓. Esc во время переноса — отмена.
class DragRow : public QWidget
{
public:
    // handleX — левый край шести точек, handleW — ширина места под них
    DragRow(const QString& title, int handleX, int handleW, QWidget* parent = nullptr);
    std::function<void(int from, int to)> onMoved; // порядок сменился; владелец перестраивает список
    // После перестройки: вернуть клавиатуру на переехавшую строку (host — родитель строк)
    static void focusRow(QWidget* host, int index);

protected:
    void paintBase(QPainter& p);   // подложка, точки и кольцо фокуса
    void paintEvent(QPaintEvent* e) override;
    bool event(QEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    static QList<DragRow*> rowsOf(const QWidget* host);
    QRect handleRect() const { return {0, 0, m_handleX + m_handleW, height()}; }
    void lift();
    void follow();                 // строку — под курсор, соседей — по местам
    void arrange(bool animate);
    void autoScroll();
    void drop(bool cancel);
    void finish();
    int slotY(int index) const;    // верх места index, если вынуть эту строку

    int m_handleX, m_handleW;
    bool m_hover = false, m_handleHover = false, m_keyFocus = false;
    bool m_pressed = false, m_lifted = false, m_settling = false;
    QPoint m_pressAt, m_cursor;    // на экране
    int m_grab = 0, m_from = 0, m_to = 0, m_top = 0, m_gap = 0;
    QList<DragRow*> m_others;      // соседи по порядку, без этой строки
    QList<int> m_start, m_goal;    // откуда и куда едут соседи; последним — сама строка, когда её отпустили
    QVariantAnimation* m_anim = nullptr;
    QTimer* m_scroll = nullptr;
};
