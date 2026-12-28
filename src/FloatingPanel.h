#pragma once
#include <QPoint>
#include <functional>
#include <QRect>
#include <QSize>
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include "Settings.h"
#include "WidgetSnap.h"

class FloatingPanelGrip;

// Основа для виджетов-панелей рядом с меню (src/widgets): безфокусное окно-спутник меню без рамки.
// В режиме «свободно» его можно тянуть мышью, а положение хранится как смещение (WidgetPos)
// от левого верхнего угла меню — панель едет вместе с меню и встаёт на то же место при каждом открытии.
// Размер можно менять, потянув за правый нижний угол (если включено setResizable).
// Содержимое панели должно не принимать нажатия на пустых местах (e->ignore()) — тогда их получает эта основа.
class FloatingPanel : public QWidget
{
    Q_OBJECT
public:
    explicit FloatingPanel(QWidget* owner);

    static constexpr int Gap = 10;       // зазор между меню и панелью, когда она стоит сбоку
    static constexpr int GripSize = 14;  // квадрат в правом нижнем углу, за который меняют размер
    static constexpr int HeaderZone = 40;   // верхняя полоса: двойной клик сворачивает

    void setFreeDrag(bool on);       // можно ли тянуть мышью
    void setAnchored(bool on) { m_anchored = on; }   // стоит у края меню колонкой: тянуть можно, место даёт меню
    bool isAnchored() const { return m_anchored; }
    bool isDragging() const { return m_dragging; }
    bool isSettling() const { return m_settling; }   // только что отпустили: меню ещё не записало новое место
    void endSettle() { m_settling = false; }
    QRect dropGeometry() const { return m_dropGeo; } // где окно было в момент отпускания
    void cancelDrag();                               // Esc: окно назад, место не меняется
    // Лежит на рабочем столе (DeskLayer): меню рядом нет, координаты — от угла всех экранов, прилипает к краям экрана и соседям
    void setDesk(bool on) { m_desk = on; }
    bool isDesk() const { return m_desk; }
    void setDeskNeighbours(const QList<QRect>& rects) { m_deskRefs = rects; }
    std::function<QSize(const QSize&)> deskSize;   // тянут за край на столе: каким стать на самом деле (строка или карточка)
    QPoint grabOffset() const { return m_grab; }   // где схватили, от левого верха панели
    void setResizable(bool on);      // можно ли менять размер за правый нижний угол
    bool isResizing() const { return m_resizing; }
    bool isBusy() const { return m_dragging || m_resizing; }
    // Пределы размера при растягивании (их задаёт меню); сверх них панель не вылезет за край экрана
    void setSizeLimits(const QSize& min, const QSize& max);

    void setFreePos(const WidgetPos& p);   // во время перетаскивания игнорируется — своё положение важнее
    const WidgetPos& freePos() const { return m_pos; }

    // Где панель окажется в свободном режиме: меню + смещение (не выбрано — справа от меню), целиком в пределах экрана меню
    QRect freeGeometry(const QRect& menu, const QSize& size) const;
    // Сдвигает box внутрь доступной области экрана, на котором меню; не помещается — прижимает к левому/верхнему краю
    static QRect clampToScreen(const QRect& box, const QRect& menu);
    // Смещение «по умолчанию»: справа от меню, верх по верху меню
    static QPoint defaultOffset(const QRect& menu) { return QPoint(menu.width() + Gap, 0); }

    // Второй щелчок двойного клика: сразу после сворачивания или раскрытия в той же точке он не должен сделать ещё что-то
    static void markToggle(const QPoint& global);
    static bool isToggleEcho(const QPoint& global);

signals:
    void busyChanged(bool busy);          // тянут или растягивают — меню не должно закрываться и прятаться (StartWindow::setBusy)
    void dragMoved(QPoint global);         // тянут: где курсор (меню покажет, куда виджет встанет внутри)
    void dragFinished(int dx, int dy);    // отпустили кнопку — новое смещение, его пора сохранить (структуру через сигнал терялось значение)
    void resizeFinished(QSize size);      // отпустили угол — новый размер, его пора сохранить
    void dragCancelled();                 // перетаскивание отменено (Esc, меню закрылось)
    void headerDoubleClicked(QPoint global);   // двойной клик по пустому месту заголовка
    void headerClicked(QPoint global);         // нажали на заголовок и отпустили, не потянув

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void childEvent(QChildEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

    // Начали/закончили тянуть или растягивать — наследник может, например, убрать устаревший фон
    virtual void interactionChanged(bool active) { Q_UNUSED(active); }
    virtual void freeDragChanged(bool on) { Q_UNUSED(on); }   // например, сменить курсор у содержимого
    virtual void hoverChanged(bool over) { Q_UNUSED(over); }  // мышь над окном панели (или ушла)
    virtual bool headerAt(const QPoint& local) const { Q_UNUSED(local); return false; }   // заголовок-кнопка под точкой
    virtual void headerState(bool hot, bool pressed) { Q_UNUSED(hot); Q_UNUSED(pressed); }
    QWidget* grip() const;                                     // уголок растягивания

private:
    friend class FloatingPanelGrip;
    friend class WidgetFoldOverlay;
    QRect ownerRect() const;
    QRect snapFrame(const QPoint& at) const;   // к чему прилипать: меню или поля экрана под точкой
    static constexpr int DeskMargin = 24;
    bool m_desk = false;
    QList<QRect> m_deskRefs;
    void endDrag(bool commit);
    void startDrag();
    void beginResize(const QPoint& global, int edges = 4 | 8);
    int edgesAt(const QPoint& local) const;   // кромка окна под курсором: 1 лево, 2 верх, 4 право, 8 низ
    void setEdgeCursor(int edges);
    void setHeader(bool hot, bool pressed);
    void resizeTo(const QPoint& global);
    void endResize(bool commit);
    void placeGrip();
    void finishInteraction();   // завершить перетаскивание/растягивание, если идут
    void checkLostRelease();
    // Прилипание: работает в режиме «Свободно», если включено в настройках и не зажат Alt
    bool snapActive() const;
    QList<QRect> snapRefs() const;   // окна других видимых виджетов этого меню
    void showGuides(const QList<WidgetSnap::Guide>& guides);
    void clearGuides();

    bool m_freeDrag = false;
    bool m_anchored = false;
    bool m_armed = false;      // кнопка нажата, но мышь ещё не ушла на порог перетаскивания
    bool m_dragging = false;
    bool m_headHot = false, m_headPressed = false;   // мышь над заголовком-кнопкой; кнопку нажали на нём
    bool m_settling = false;
    QPoint m_press;
    QRect m_startGeo;
    QRect m_dropGeo;
    QPoint m_grab;       // где в окне схватили (глобальная точка нажатия минус левый верх окна)
    WidgetPos m_pos;

    QElapsedTimer m_lastMouse;   // когда Qt в последний раз сообщил о движении при перетаскивании
    int m_upTicks = 0;           // сколько тактов подряд система говорит «кнопка отпущена»
    QTimer m_guard;      // пока тянем: проверка, что кнопка мыши ещё зажата
    FloatingPanelGrip* m_grip = nullptr;
    bool m_resizable = false;
    bool m_resizing = false;
    QSize m_minSize{80, 60};
    QSize m_maxSize{4000, 4000};
    QSize m_resizeMax;   // предел на время текущего растягивания (с учётом края экрана)
    QSize m_resizeStart;
    QPoint m_resizePress;
    QRect m_resizeGeo;       // окно в момент нажатия
    int m_resizeEdges = 0;   // какие края тянут
    int m_hoverEdges = 0;    // курсор над кромкой — стоит курсор-стрелка размера
};
