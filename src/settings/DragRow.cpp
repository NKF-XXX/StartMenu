#include "DragRow.h"
#include "../Lang.h"
#include "SettingsUi.h"

#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QToolTip>
#include <algorithm>

DragRow::DragRow(const QString& title, int handleX, int handleW, QWidget* parent) : QWidget(parent), m_handleX(handleX), m_handleW(handleW)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::TabFocus);
    setAccessibleName(TXT("Переставить: %1").arg(title));
    setAccessibleDescription(TXT("Потяните строку мышью или нажмите стрелку вверх или вниз"));
    m_anim = new QVariantAnimation(this);
    m_anim->setStartValue(0.0);
    m_anim->setEndValue(1.0);
    m_anim->setDuration(140);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        const qreal t = v.toReal();
        for (int i = 0; i < m_goal.size() && i < m_start.size(); ++i)
            if (QWidget* w = i < m_others.size() ? m_others[i] : this)
                w->move(w->x(), qRound(m_start[i] + (m_goal[i] - m_start[i]) * t));
    });
    connect(m_anim, &QVariantAnimation::finished, this, [this] {
        if (m_settling)
            finish();
    });
    m_scroll = new QTimer(this);
    m_scroll->setInterval(16);
    connect(m_scroll, &QTimer::timeout, this, [this] { autoScroll(); });
}

QList<DragRow*> DragRow::rowsOf(const QWidget* host)
{
    QList<DragRow*> rows;
    for (QObject* o : host->children())
        if (auto* r = dynamic_cast<DragRow*>(o); r && !r->isHidden())
            rows.append(r);
    std::stable_sort(rows.begin(), rows.end(), [](const DragRow* a, const DragRow* b) { return a->y() < b->y(); });
    return rows;
}

void DragRow::focusRow(QWidget* host, int index)
{
    if (const QList<DragRow*> rows = rowsOf(host); index >= 0 && index < rows.size())
        rows[index]->setFocus(Qt::TabFocusReason);
}

int DragRow::slotY(int index) const
{
    int y = m_top;
    for (int i = 0; i < index; ++i)
        y += m_others[i]->height() + m_gap;
    return y;
}

void DragRow::lift()
{
    QWidget* host = parentWidget();
    QList<DragRow*> rows = rowsOf(host);
    if (rows.size() < 2)
        return;
    m_from = m_to = int(rows.indexOf(this));
    m_top = rows.first()->y();
    m_gap = rows[1]->y() - rows[0]->y() - rows[0]->height();
    m_grab = mapFromGlobal(m_pressAt).y();
    m_others = rows;
    m_others.removeAt(m_from);
    if (host->layout())
        host->layout()->setEnabled(false); // места раздаём сами, пока строку не отпустят
    m_lifted = true;
    setFocus(Qt::MouseFocusReason); // чтобы Esc пришёл сюда
    raise();
    setCursor(Qt::ClosedHandCursor);
    m_scroll->start();
    update();
}

void DragRow::follow()
{
    const int y = std::clamp(parentWidget()->mapFromGlobal(m_cursor).y() - m_grab, m_top, slotY(int(m_others.size())));
    move(x(), y);
    int to = 0;
    for (int i = 1; i <= m_others.size(); ++i)
        if (qAbs(slotY(i) - y) < qAbs(slotY(to) - y))
            to = i;
    if (to != m_to)
    {
        m_to = to;
        arrange(true);
    }
}

void DragRow::arrange(bool animate)
{
    m_anim->stop();
    m_start.clear();
    m_goal.clear();
    for (int i = 0; i < m_others.size(); ++i)
    {
        m_start << m_others[i]->y();
        m_goal << slotY(i) + (i >= m_to ? height() + m_gap : 0);
    }
    if (m_settling)
    {
        m_start << y();
        m_goal << slotY(m_to);
    }
    if (animate && SetUi::animationsEnabled())
        return m_anim->start();
    for (int i = 0; i < m_goal.size(); ++i)
    {
        QWidget* w = i < m_others.size() ? m_others[i] : this;
        w->move(w->x(), m_goal[i]);
    }
    if (m_settling)
        finish();
}

// У края страницы список подъезжает сам — пока там есть скрытые строки
void DragRow::autoScroll()
{
    QScrollArea* area = nullptr;
    for (QWidget* w = parentWidget(); w && !area; w = w->parentWidget())
        area = qobject_cast<QScrollArea*>(w);
    if (!area)
        return;
    constexpr int Edge = 36;
    const QWidget* view = area->viewport();
    const int y = view->mapFromGlobal(m_cursor).y();
    const int top = parentWidget()->mapTo(area->widget(), QPoint(0, m_top)).y() - area->verticalScrollBar()->value();
    const int bottom = top + slotY(int(m_others.size())) - m_top + height();
    int step = 0;
    if (y < Edge && top < 0)
        step = -std::clamp((Edge - y) / 4, 1, 12);
    else if (y > view->height() - Edge && bottom > view->height())
        step = std::clamp((y - view->height() + Edge) / 4, 1, 12);
    if (!step)
        return;
    area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() + step);
    follow();
}

void DragRow::drop(bool cancel)
{
    if (!m_lifted || m_settling)
        return;
    m_scroll->stop();
    if (cancel)
        m_to = m_from;
    m_settling = true;
    arrange(true);
}

void DragRow::finish()
{
    const int from = m_from, to = m_to;
    m_anim->stop();
    m_scroll->stop();
    m_lifted = m_settling = m_pressed = false;
    m_others.clear();
    m_start.clear();
    m_goal.clear();
    unsetCursor();
    update();
    if (QWidget* host = parentWidget(); host && host->layout())
    {
        host->layout()->setEnabled(true);
        if (from == to)
            host->layout()->invalidate(), host->layout()->activate();
    }
    clearFocus(); // иначе при перестройке фокус уйдёт соседу и страница прокрутится
    if (from != to && onMoved)
        onMoved(from, to);
}

void DragRow::paintBase(QPainter& p)
{
    const SetUi::Palette& pl = SetUi::pal();
    const QRectF r = QRectF(rect()).adjusted(2, 1, -2, -1);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_lifted)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(pl.card); // под низом плотный цвет: соседи не просвечивают
        p.drawRoundedRect(r, 7, 7);
        p.setPen(QPen(pl.controlBorder, 1));
        p.setBrush(pl.controlHover);
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
    }
    else if (m_hover)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(pl.hover);
        p.drawRoundedRect(r, 7, 7);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(m_handleHover || m_lifted ? pl.text : pl.subText);
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 3; ++j)
            p.drawEllipse(QPointF(m_handleX + 1.5 + i * 5.5, height() / 2.0 - 6 + j * 6), 1.4, 1.4);
    if (m_keyFocus && !m_lifted)
        SetUi::drawFocusRing(p, r.adjusted(2, 2, -2, -2), 6);
}

void DragRow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    paintBase(p);
}

bool DragRow::event(QEvent* e)
{
    if (e->type() == QEvent::ShortcutOverride && m_lifted && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape)
    {
        e->accept();
        return true;
    }
    if (e->type() == QEvent::ToolTip)
    {
        const auto* h = static_cast<QHelpEvent*>(e);
        if (handleRect().contains(h->pos()) && !m_lifted)
        {
            QToolTip::showText(h->globalPos(), TXT("Потяните, чтобы переставить"), this);
            return true;
        }
    }
    return QWidget::event(e);
}

void DragRow::enterEvent(QEnterEvent*)
{
    m_hover = true;
    update();
}

void DragRow::leaveEvent(QEvent*)
{
    m_hover = m_handleHover = false;
    if (!m_lifted)
        unsetCursor();
    update();
}

void DragRow::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || m_lifted)
        return;
    m_pressed = true;
    m_pressAt = m_cursor = e->globalPosition().toPoint();
}

void DragRow::mouseMoveEvent(QMouseEvent* e)
{
    m_cursor = e->globalPosition().toPoint();
    if (m_settling)
        return;
    if (m_pressed && !m_lifted && (m_cursor - m_pressAt).manhattanLength() >= QApplication::startDragDistance())
        lift();
    if (m_lifted)
        return follow();
    const bool over = handleRect().contains(e->position().toPoint());
    if (over != m_handleHover)
    {
        m_handleHover = over;
        if (over)
            setCursor(Qt::OpenHandCursor);
        else
            unsetCursor();
        update();
    }
}

void DragRow::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_pressed = false;
    drop(false);
}

void DragRow::keyPressEvent(QKeyEvent* e)
{
    if (m_lifted)
    {
        if (e->key() == Qt::Key_Escape)
            drop(true);
        return;
    }
    const int by = e->key() == Qt::Key_Up ? -1 : e->key() == Qt::Key_Down ? 1 : 0;
    if (!by)
        return QWidget::keyPressEvent(e);
    const QList<DragRow*> rows = rowsOf(parentWidget());
    const int from = int(rows.indexOf(this)), to = from + by;
    if (to < 0 || to >= rows.size() || !onMoved)
        return;
    QWidget* host = parentWidget();
    clearFocus();
    onMoved(from, to);
    focusRow(host, to);
}

void DragRow::focusInEvent(QFocusEvent* e)
{
    m_keyFocus = e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason;
    QWidget::focusInEvent(e);
    update();
}

void DragRow::focusOutEvent(QFocusEvent* e)
{
    m_keyFocus = false;
    QWidget::focusOutEvent(e);
    update();
}

// Список перестроили или страницу сменили посреди переноса — порядок остаётся прежним
void DragRow::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    if (!m_lifted)
        return;
    m_to = m_from;
    finish();
}
