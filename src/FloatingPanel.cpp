#include "FloatingPanel.h"
#include "Shell.h"
#include "Theme.h"

#include <QApplication>
#include <QChildEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Уголок для изменения размера: лежит поверх содержимого панели, поэтому нажатия в нём не достаются содержимому
class FloatingPanelGrip : public QWidget
{
public:
    explicit FloatingPanelGrip(FloatingPanel* panel) : QWidget(panel), m_panel(panel)
    {
        setFixedSize(FloatingPanel::GripSize, FloatingPanel::GripSize);
        setCursor(Qt::SizeFDiagCursor);
        hide();
    }

protected:
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton)
            m_panel->beginResize(e->globalPosition().toPoint());
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (m_panel->isResizing() && !(e->buttons() & Qt::LeftButton))
        {
            m_panel->endResize(true);   // отпускание потеряли — завершаем, а не тянем дальше
            return;
        }
        m_panel->resizeTo(e->globalPosition().toPoint());
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton && m_panel->isResizing())
            m_panel->endResize(true);
    }
    void enterEvent(QEnterEvent*) override { setHover(true); }
    void leaveEvent(QEvent*) override { setHover(false); }

    // Две короткие диагонали — только под курсором, чтобы не мешать виду
    void paintEvent(QPaintEvent*) override
    {
        if (!m_hover && !m_panel->isResizing())
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor c = Theme::SubText.color();
        c.setAlphaF(0.8f);
        p.setPen(QPen(c, 1.4, Qt::SolidLine, Qt::RoundCap));
        const qreal r = width() - 3.5, b = height() - 3.5;
        p.drawLine(QPointF(r - 8, b), QPointF(r, b - 8));
        p.drawLine(QPointF(r - 4, b), QPointF(r, b - 4));
    }

private:
    void setHover(bool on)
    {
        m_hover = on;
        update();
    }

    FloatingPanel* m_panel;
    bool m_hover = false;
};

FloatingPanel::FloatingPanel(QWidget* owner)
    : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    m_grip = new FloatingPanelGrip(this);
    qApp->installEventFilter(this);   // кромка окна для растягивания (см. eventFilter)

    // Страховка от потерянного отпускания мыши (Alt+Tab, UAC, Win+L, чужой захват)
    m_guard.setInterval(150);
    connect(&m_guard, &QTimer::timeout, this, &FloatingPanel::checkLostRelease);
    // Приложение «неактивно» на миг бывает и при показе соседних окон (оверлей направляющих) — это не уход пользователя:
    // завершаем, только если оно и через 300 мс не вернулось
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState st) {
        if (st == Qt::ApplicationActive || (!m_dragging && !m_resizing))
            return;
        QTimer::singleShot(300, this, [this] {
            if (QGuiApplication::applicationState() != Qt::ApplicationActive && (m_dragging || m_resizing))
            {
                WinShell::log(QStringLiteral("виджет: перетаскивание прервано — приложение неактивно"));
                finishInteraction();
            }
        });
    });
}

QWidget* FloatingPanel::grip() const
{
    return m_grip;
}

void FloatingPanel::finishInteraction()
{
    if (m_dragging)
        endDrag(true);
    if (m_resizing)
        endResize(true);
}

void FloatingPanel::checkLostRelease()
{
    if (!m_dragging && !m_resizing)
    {
        m_guard.stop();
        return;
    }
    // Состояние кнопок спрашиваем у системы, а не у Qt: Qt при потерянном отпускании думает, что кнопка зажата.
    // Но для пера/сенсора и удалённого стола GetAsyncKeyState кнопку не видит — поэтому «отпущено» считаем только
    // если система молчит три такта подряд И от Qt давно (>400 мс) не было ни одного события мыши.
    const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
    if (down || (m_lastMouse.isValid() && m_lastMouse.elapsed() < 400))
    {
        m_upTicks = 0;
        return;
    }
    if (++m_upTicks >= 3)
    {
        WinShell::log(QStringLiteral("виджет: отпускание мыши потеряно — перетаскивание завершено"));
        finishInteraction();
    }
}

void FloatingPanel::setFreeDrag(bool on)
{
    if (m_freeDrag == on)
        return;
    m_freeDrag = on;
    if (!on)
    {
        m_armed = false;
        if (m_dragging)
            endDrag(false);
    }
    freeDragChanged(on);
}

static QPoint g_toggleAt;
static QElapsedTimer g_toggleTime;

void FloatingPanel::markToggle(const QPoint& global)
{
    g_toggleAt = global;
    g_toggleTime.start();
}

bool FloatingPanel::isToggleEcho(const QPoint& global)
{
    return g_toggleTime.isValid() && g_toggleTime.elapsed() < qint64(GetDoubleClickTime()) && (global - g_toggleAt).manhattanLength() <= 14;
}

void FloatingPanel::setHeader(bool hot, bool pressed)
{
    if (hot == m_headHot && pressed == m_headPressed)
        return;
    m_headHot = hot;
    m_headPressed = pressed;
    headerState(hot, pressed);
}

void FloatingPanel::startDrag()
{
    setEdgeCursor(0);
    setHeader(false, false);
    m_dragging = true;
    m_startGeo = geometry();
    m_upTicks = 0;
    m_lastMouse.start();
    m_guard.start();
    QGuiApplication::setOverrideCursor(Qt::ClosedHandCursor);
    emit busyChanged(true);
    interactionChanged(true);
}

void FloatingPanel::cancelDrag()
{
    m_armed = false;
    if (!m_dragging)
        return;
    const QRect back = m_startGeo;
    endDrag(false);
    move(back.topLeft());
    emit dragCancelled();
}

void FloatingPanel::setResizable(bool on)
{
    if (m_resizable == on)
        return;
    m_resizable = on;
    if (!on && m_resizing)
        endResize(false);
    m_grip->setVisible(on);
    placeGrip();
}

void FloatingPanel::setSizeLimits(const QSize& min, const QSize& max)
{
    m_minSize = min.expandedTo(QSize(GripSize * 2, GripSize * 2));
    m_maxSize = max.expandedTo(m_minSize);
}

void FloatingPanel::setFreePos(const WidgetPos& p)
{
    if (!m_dragging)
        m_pos = p;
}

QRect FloatingPanel::ownerRect() const
{
    const QWidget* owner = parentWidget();
    return owner ? owner->geometry() : QRect();
}

QRect FloatingPanel::snapFrame(const QPoint& at) const
{
    if (!m_desk)
        return ownerRect();
    const QScreen* screen = QGuiApplication::screenAt(at);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    return screen->availableGeometry().adjusted(DeskMargin, DeskMargin, -DeskMargin, -DeskMargin);
}

QRect FloatingPanel::clampToScreen(const QRect& box, const QRect& menu)
{
    QScreen* screen = QGuiApplication::screenAt(menu.center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect avail = screen->availableGeometry();
    QRect r = box;
    r.moveLeft(std::max(avail.left(), std::min(r.left(), avail.right() + 1 - r.width())));
    r.moveTop(std::max(avail.top(), std::min(r.top(), avail.bottom() + 1 - r.height())));
    return r;
}

QRect FloatingPanel::freeGeometry(const QRect& menu, const QSize& size) const
{
    const QPoint off = m_pos.set ? QPoint(m_pos.dx, m_pos.dy) : defaultOffset(menu);
    return clampToScreen(QRect(menu.topLeft() + off, size), menu);
}

// Нажатие только «взводит» перетаскивание: пока мышь не ушла на порог, это клик (у края меню он не должен ничего двигать)
void FloatingPanel::mousePressEvent(QMouseEvent* e)
{
    if (!m_freeDrag || m_resizing || e->button() != Qt::LeftButton)
    {
        e->ignore();
        return;
    }
    const bool header = headerAt(e->position().toPoint());
    if (!header && e->type() == QEvent::MouseButtonDblClick && e->position().y() < HeaderZone)
    {
        m_armed = false;
        emit headerDoubleClicked(e->globalPosition().toPoint());
        return;
    }
    if (header)
        setHeader(true, true);
    m_armed = true;
    m_press = e->globalPosition().toPoint();
    m_grab = m_press - geometry().topLeft();
}

void FloatingPanel::mouseMoveEvent(QMouseEvent* e)
{
    if (m_armed && !m_dragging)
    {
        if (!(e->buttons() & Qt::LeftButton))
            m_armed = false;
        else if ((e->globalPosition().toPoint() - m_press).manhattanLength() >= std::max(QApplication::startDragDistance(), m_headPressed ? 10 : 0))
            startDrag();
        if (!m_dragging)
            return;
    }
    if (!m_dragging)
    {
        e->ignore();
        return;
    }
    if (!(e->buttons() & Qt::LeftButton))
    {
        endDrag(true);   // кнопка уже не зажата, а отпускание мы не получили
        return;
    }
    m_lastMouse.start();
    const QRect menu = ownerRect();
    const QRect frame = snapFrame(e->globalPosition().toPoint());   // на столе — экран под курсором: виджет переезжает на другой монитор
    const QRect want(e->globalPosition().toPoint() - m_grab, size());
    // Несут на другой монитор: виджет едет за курсором и там (отпустят — ляжет на тот стол). С Shift остаётся при меню
    const QRect home = m_desk || (e->modifiers() & Qt::ShiftModifier) ? frame : QRect(e->globalPosition().toPoint(), QSize(1, 1));
    QRect box;
    if (snapActive())
    {
        // Прилипание мгновенное; clampToScreen после него — последнее слово, виджет не выйдет за экран
        const WidgetSnap::Result snap = WidgetSnap::snapMove(want, frame, snapRefs());
        box = clampToScreen(snap.box, home);
        showGuides(box == snap.box ? snap.guides : QList<WidgetSnap::Guide>());
    }
    else
    {
        clearGuides();
        box = clampToScreen(want, home);
    }
    move(box.topLeft());
    m_pos = {true, box.x() - menu.x(), box.y() - menu.y()};
    emit dragMoved(e->globalPosition().toPoint());
}

void FloatingPanel::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_armed && !m_dragging)
    {
        m_armed = false;
        const bool click = m_headPressed && headerAt(e->position().toPoint());
        setHeader(m_headHot, false);
        if (click)
            emit headerClicked(e->globalPosition().toPoint());
        return;
    }
    if (!m_dragging)
    {
        e->ignore();
        return;
    }
    endDrag(true);
}

void FloatingPanel::showEvent(QShowEvent* e)
{
    placeGrip();
    QWidget::showEvent(e);
}

void FloatingPanel::hideEvent(QHideEvent* e)
{
    // Меню закрылось посреди перетаскивания или растягивания — в настройках остаётся то, что было
    m_armed = false;
    setEdgeCursor(0);   // курсор «рука» над заголовком не должен остаться после скрытия окна
    setHeader(false, false);
    if (m_dragging)
    {
        endDrag(false);
        emit dragCancelled();
    }
    if (m_resizing)
        endResize(false);
    QWidget::hideEvent(e);
}

void FloatingPanel::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    placeGrip();
}

// Содержимое наследник создаёт после этой основы — уголок поднимаем поверх каждого нового дочернего виджета
void FloatingPanel::childEvent(QChildEvent* e)
{
    QWidget::childEvent(e);
    if (e->added() && m_grip && e->child() != m_grip)
        m_grip->raise();
}

void FloatingPanel::placeGrip()
{
    if (!m_grip)
        return;
    m_grip->move(width() - GripSize, height() - GripSize);
    m_grip->raise();
}

void FloatingPanel::endDrag(bool commit)
{
    m_armed = false;
    if (!m_dragging)
        return;
    m_dragging = false;
    m_dropGeo = geometry();
    m_settling = commit;   // пока меню не записало новое место, не возвращать окно на старое
    // busyChanged(false) ниже заставляет меню пересчитать виджеты, и оно возвращает старое сохранённое смещение в m_pos — запоминаем до этого
    const WidgetPos finalPos = m_pos;
    if (!m_resizing)
        m_guard.stop();
    clearGuides();
    QGuiApplication::restoreOverrideCursor();
    emit busyChanged(false);
    interactionChanged(false);
    m_pos = finalPos;
    if (commit)
        emit dragFinished(finalPos.dx, finalPos.dy);
    m_settling = false;
}

void FloatingPanel::beginResize(const QPoint& global, int edges)
{
    if (!m_resizable || m_dragging || m_resizing || !edges)
        return;
    setEdgeCursor(0);
    m_resizing = true;
    m_resizeEdges = edges;
    m_upTicks = 0;
    m_lastMouse.start();
    m_guard.start();
    m_resizePress = global;
    m_resizeStart = size();
    m_resizeGeo = geometry();
    // Противоположный край стоит на месте, поэтому тянутый не должен уйти за край экрана
    QScreen* screen = QGuiApplication::screenAt(geometry().center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect avail = screen->availableGeometry();
    const int roomW = (edges & 1) ? geometry().right() + 1 - avail.left() : avail.right() + 1 - x();
    const int roomH = (edges & 2) ? geometry().bottom() + 1 - avail.top() : avail.bottom() + 1 - y();
    m_resizeMax = m_maxSize.boundedTo(QSize(roomW, roomH)).expandedTo(m_minSize);
    const bool hor = edges & 5, ver = edges & 10;
    QGuiApplication::setOverrideCursor(hor && ver ? ((edges == (1 | 2) || edges == (4 | 8)) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor)
                                                  : hor ? Qt::SizeHorCursor : Qt::SizeVerCursor);
    emit busyChanged(true);
    interactionChanged(true);
    m_grip->update();
}

void FloatingPanel::resizeTo(const QPoint& global)
{
    if (!m_resizing)
        return;
    // Считаем от размера в момент нажатия: так размер не «уплывает», даже если окно при этом сдвинули
    m_lastMouse.start();
    const QPoint d = global - m_resizePress;
    if (m_resizeEdges != (4 | 8))
    {
        // Любой край: противоположный стоит на месте (прилипание — только у правого нижнего угла)
        QRect r = m_resizeGeo;
        const int w = std::clamp(r.width() + ((m_resizeEdges & 4) ? d.x() : (m_resizeEdges & 1) ? -d.x() : 0), m_minSize.width(), m_resizeMax.width());
        const int h = std::clamp(r.height() + ((m_resizeEdges & 8) ? d.y() : (m_resizeEdges & 2) ? -d.y() : 0), m_minSize.height(), m_resizeMax.height());
        const QSize fit = deskSize ? deskSize(QSize(w, h)) : QSize(w, h);
        if (m_resizeEdges & 1)
            r.setLeft(r.right() + 1 - fit.width());
        else
            r.setWidth(fit.width());
        if (m_resizeEdges & 2)
            r.setTop(r.bottom() + 1 - fit.height());
        else
            r.setHeight(fit.height());
        clearGuides();
        if (r != geometry())
            setGeometry(r);
        return;
    }
    QSize s = QSize(m_resizeStart.width() + d.x(), m_resizeStart.height() + d.y()).boundedTo(m_resizeMax).expandedTo(m_minSize);
    if (snapActive() && !m_anchored)
    {
        const WidgetSnap::Result snap = WidgetSnap::snapResize(QRect(geometry().topLeft(), s), snapFrame(geometry().center()), snapRefs());
        const QSize snapped = snap.box.size().boundedTo(m_resizeMax).expandedTo(m_minSize);
        showGuides(snapped == snap.box.size() ? snap.guides : QList<WidgetSnap::Guide>());
        s = snapped;
    }
    else
        clearGuides();
    if (deskSize)
        if (const QSize fit = deskSize(s); fit != s)
        {
            clearGuides();
            s = fit;
        }
    if (s != size())
        resize(s);
}

void FloatingPanel::endResize(bool commit)
{
    if (!m_resizing)
        return;
    m_resizing = false;
    if (!m_dragging)
        m_guard.stop();
    clearGuides();
    QGuiApplication::restoreOverrideCursor();
    emit busyChanged(false);
    interactionChanged(false);
    m_grip->update();
    if (mouseGrabber() == this)
        releaseMouse();
    const bool moved = geometry().topLeft() != m_resizeGeo.topLeft();
    m_resizeEdges = 0;
    if (commit && size() != m_resizeStart)
        emit resizeFinished(size());
    // Тянули левый/верхний край свободной панели — сдвинулся и левый верхний угол
    if (commit && moved && m_freeDrag && !m_anchored)
    {
        const QRect menu = ownerRect();
        m_pos = {true, x() - menu.x(), y() - menu.y()};
        emit dragFinished(m_pos.dx, m_pos.dy);
    }
}

int FloatingPanel::edgesAt(const QPoint& local) const
{
    constexpr int Band = 6, Corner = 16;
    if (!rect().contains(local))
        return 0;
    int e = (local.x() < Band ? 1 : 0) | (local.y() < Band ? 2 : 0) | (local.x() >= width() - Band ? 4 : 0)
            | (local.y() >= height() - Band ? 8 : 0);
    if (!e)
        return 0;
    // У угла — сразу два края
    if ((e & 5) && !(e & 10))
        e |= local.y() < Corner ? 2 : local.y() >= height() - Corner ? 8 : 0;
    else if ((e & 10) && !(e & 5))
        e |= local.x() < Corner ? 1 : local.x() >= width() - Corner ? 4 : 0;
    return e;
}

static constexpr int HeaderHand = 16;   // не край, а заголовок-кнопка

void FloatingPanel::setEdgeCursor(int edges)
{
    if (edges == m_hoverEdges)
        return;
    const bool hor = edges & 5, ver = edges & 10;
    const Qt::CursorShape shape = edges == HeaderHand ? Qt::PointingHandCursor
                                  : hor && ver ? ((edges == (1 | 2) || edges == (4 | 8)) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor)
                                             : hor ? Qt::SizeHorCursor : Qt::SizeVerCursor;
    if (!m_hoverEdges && edges)
        QGuiApplication::setOverrideCursor(shape);
    else if (m_hoverEdges && !edges)
        QGuiApplication::restoreOverrideCursor();
    else
        QGuiApplication::changeOverrideCursor(shape);
    m_hoverEdges = edges;
}

// Кромка окна: содержимое (поля, списки) лежит до самого края, поэтому мышь у края ловим на уровне приложения
bool FloatingPanel::eventFilter(QObject* o, QEvent* e)
{
    const QEvent::Type type = e->type();
    if (type == QEvent::Leave && o == this)
    {
        if (!m_resizing)
            setEdgeCursor(0);
        setHeader(false, false);
        hoverChanged(false);
        return false;
    }
    if (type == QEvent::Enter && o == this)
    {
        hoverChanged(true);
        return false;
    }
    if (type == QEvent::KeyPress && m_dragging && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape)
    {
        cancelDrag();
        return true;   // меню этот Esc не получит и не закроется
    }
    if (type != QEvent::MouseMove && type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease)
        return false;
    auto* w = qobject_cast<QWidget*>(o);
    if (!w || w->window() != this || !isVisible())
        return false;
    auto* me = static_cast<QMouseEvent*>(e);
    const QPoint global = me->globalPosition().toPoint();
    if (m_resizing && m_resizeEdges)
    {
        if (type == QEvent::MouseMove)
        {
            if (!(me->buttons() & Qt::LeftButton))
                endResize(true);
            else
                resizeTo(global);
            return true;
        }
        if (type == QEvent::MouseButtonRelease && me->button() == Qt::LeftButton)
        {
            endResize(true);
            return true;
        }
        return false;
    }
    if (m_dragging || m_resizing)
        return false;
    const QPoint local = mapFromGlobal(global);
    const int edges = m_resizable ? edgesAt(local) : 0;
    if (type == QEvent::MouseMove && !me->buttons())
    {
        const bool head = !edges && headerAt(local);
        setHeader(head, false);
        setEdgeCursor(head ? HeaderHand : edges);
    }
    else if (type == QEvent::MouseButtonPress && me->button() == Qt::LeftButton && edges)
    {
        beginResize(global, edges);
        grabMouse();   // дальше все движения — нам, даже если курсор ушёл за окно
        return true;
    }
    return false;
}

bool FloatingPanel::snapActive() const
{
    return m_freeDrag && Settings::get().snapWidgets && !(QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier);
}

QList<QRect> FloatingPanel::snapRefs() const
{
    if (m_desk)
        return m_deskRefs;
    QList<QRect> out;
    if (const QWidget* owner = parentWidget())
        for (const FloatingPanel* p : owner->findChildren<FloatingPanel*>(QString(), Qt::FindDirectChildrenOnly))
            if (p != this && p->isVisible() && !p->size().isEmpty())
                out.append(p->geometry());
    return out;
}

void FloatingPanel::showGuides(const QList<WidgetSnap::Guide>& guides)
{
    QWidget* owner = parentWidget();
    if (!owner)
        return;
    if (guides.isEmpty())
    {
        clearGuides();
        return;
    }
    QScreen* screen = QGuiApplication::screenAt(owner->geometry().center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    SnapOverlay::of(owner)->setGuides(guides, screen->geometry());
}

void FloatingPanel::clearGuides()
{
    if (const QWidget* owner = parentWidget())
        if (auto* o = owner->findChild<SnapOverlay*>(QString(), Qt::FindDirectChildrenOnly))
            o->clear();
}
