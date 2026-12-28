#include "WaitFlyout.h"
#include "Glyphs.h"
#include "Lang.h"
#include "PanelText.h"
#include "Theme.h"

#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <utility>

WaitFlyout::WaitFlyout(const TaskbarLook& look, const QList<PanelWait::Item>& list, const std::function<QPixmap(const PanelWait::Item&)>& icon)
    : Flyout(look, QStringLiteral("wait")), m_icon(icon)
{
    setMouseTracking(true);
    connect(&m_minute, &QTimer::timeout, this, [this] { update(); });
    m_minute.start(20000);
    setItems(list);
}

void WaitFlyout::setItems(const QList<PanelWait::Item>& list)
{
    if (list == m_list)
        return;
    m_list = list;
    m_hover = -1;
    setInnerSize(QSize(InnerW, qMax(1, rows()) * RowH));
    if (isVisible())
        hover(mapFromGlobal(QCursor::pos()));
    update();
}

QRect WaitFlyout::rowRect(int i) const { return QRect(innerOrigin() + QPoint(-4, i * RowH), QSize(InnerW + 8, RowH)); }

QRect WaitFlyout::crossRect(int i) const
{
    const QRect r = rowRect(i);
    return QRect(r.right() - 35, r.center().y() - 15, 32, 32);
}

QRect WaitFlyout::againRect(int i) const
{
    return m_list[i].what == PanelWait::What::Timer || m_list[i].what == PanelWait::What::Plan ? QRect(crossRect(i).left() - 66, crossRect(i).top(), 64, 32) : QRect();
}

int WaitFlyout::rowAt(const QPoint& pos) const
{
    for (int i = 0; i < rows(); ++i)
        if (rowRect(i).contains(pos))
            return i;
    return -1;
}

void WaitFlyout::hover(const QPoint& pos)
{
    const int h = rowAt(pos);
    const bool x = h >= 0 && crossRect(h).contains(pos);
    const bool a = h >= 0 && againRect(h).contains(pos);
    if (h == m_hover && x == m_cross && a == m_again)
        return;
    m_again = a;
    m_hover = h;
    m_cross = x;
    setCursor(h >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void WaitFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QColor fg = Theme::TextColor.color(), sub = Theme::metaText();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QFont f1 = textFont(Theme::Scale::FontBody), f2 = textFont(Theme::Scale::FontSmall), fn = numFont(Theme::Scale::FontSmall, false);
    for (int i = 0; i < rows(); ++i)
    {
        const PanelWait::Item& it = m_list[i];
        const QRect r = rowRect(i);
        if (i == m_hover)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TileHover.color());
            p.drawRoundedRect(r, rowRadius(), rowRadius());
        }
        const QRectF ir(r.left() + 8, r.center().y() - 11.5, 24, 24);
        const QPixmap pm = m_icon ? m_icon(it) : QPixmap();
        if (!pm.isNull())
            p.drawPixmap(ir, pm, QRectF(pm.rect()));
        else if (it.what == PanelWait::What::Timer)
        {
            p.setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(ir.center(), 7.5, 7.5);
            p.drawLine(ir.center(), ir.center() - QPointF(0, 4.5));
            p.drawLine(ir.center(), ir.center() + QPointF(3, 0));
        }
        else if (it.what == PanelWait::What::Plan || it.what == PanelWait::What::Note)
            paintBell(p, ir.center(), fg);
        else
            Glyphs::draw(p, it.what == PanelWait::What::Download ? Glyphs::Kind::Downloads : it.what == PanelWait::What::Claude ? Glyphs::Kind::Chat : Glyphs::Kind::Render,
                         ir.adjusted(4, 4, -4, -4), fg, fillColor(look()));
        const QString when = PanelWait::when(it, now);
        const int ww = qMax(QFontMetrics(fn).horizontalAdvance(when), 32);
        if (i == m_hover)
        {
            if (const QRect a = againRect(i); !a.isEmpty())
            {
                // «Готово» — главное действие: как в плашке на панели. «+5 мин» — тихая
                const bool main = it.what == PanelWait::What::Plan;
                const qreal op = p.opacity();
                p.setPen(Qt::NoPen);
                if (main)
                    p.setOpacity(op * (m_again ? 0.85 : 1));
                p.setBrush(main ? Theme::controlFill() : plateColor(m_again ? 1 : 0.6, 0));
                p.drawRoundedRect(a, rowRadius(), rowRadius());
                p.setFont(f2);
                p.setPen(main ? Theme::onControl() : fg);
                p.drawText(a, Qt::AlignCenter, main ? TXT("Готово") : TXT("+5 мин"));
                p.setOpacity(op);
            }
            const QRectF c = crossRect(i);
            if (m_cross)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(plateColor(1, m_pressCross ? 1 : 0));
                p.drawRoundedRect(c, rowRadius(), rowRadius());
            }
            const QPointF m = c.center();
            p.setPen(QPen(m_cross ? fg : sub, 1.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(m + QPointF(-4, -4), m + QPointF(4, 4));
            p.drawLine(m + QPointF(-4, 4), m + QPointF(4, -4));
        }
        else
        {
            p.setFont(fn);
            p.setPen(sub);
            p.drawText(r.adjusted(0, 0, -8, 0), Qt::AlignRight | Qt::AlignVCenter, when);
        }
        const QRect tr = r.adjusted(44, 0, i == m_hover && !againRect(i).isEmpty() ? -110 : -ww - 18, 0);
        p.setFont(f1);
        p.setPen(fg);
        p.drawText(QRect(tr.left(), r.top() + 4, tr.width(), 19), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f1).elidedText(it.title, Qt::ElideRight, tr.width()));
        p.setFont(f2);
        p.setPen(sub);
        QString line = it.sub;
        // Рядом с кнопкой тесно: у напоминания важнее «когда», чем слова перед ним
        if (it.what == PanelWait::What::Plan && QFontMetrics(f2).horizontalAdvance(line) > tr.width())
            line = line.section(QStringLiteral(" · "), -1);
        p.drawText(QRect(tr.left(), r.top() + 22, tr.width(), 17), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f2).elidedText(line, Qt::ElideMiddle, tr.width()));
    }
}

QImage WaitFlyout::snapshot(int hover)
{
    m_hover = hover;
    QImage img(size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}

void WaitFlyout::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const int i = rowAt(e->position().toPoint());
    m_press = i >= 0 ? m_list[i].key : QString();
    m_pressCross = i >= 0 && crossRect(i).contains(e->position().toPoint());
    m_pressPos = e->position().toPoint();
    update();
}

void WaitFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    if (!(e->buttons() & Qt::LeftButton) || m_press.isEmpty())
    {
        hover(pos);
        return;
    }
    if (m_pressCross || (pos - m_pressPos).manhattanLength() < QApplication::startDragDistance())
        return;
    const auto it = std::find_if(m_list.cbegin(), m_list.cend(), [this](const PanelWait::Item& o) { return o.key == m_press; });
    m_press.clear();
    if (it == m_list.cend() || it->file.isEmpty() || !QFileInfo(it->file).isFile())
        return;
    const PanelWait::Item item = *it;
    emit dragOut(item);
}

void WaitFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    const int i = rowAt(pos);
    const bool cross = std::exchange(m_pressCross, false);
    const QString key = std::exchange(m_press, QString());
    update();
    if (e->button() != Qt::LeftButton || i < 0 || key.isEmpty() || m_list[i].key != key || crossRect(i).contains(pos) != cross)
        return;
    const PanelWait::Item it = m_list[i];
    if (cross)
        emit removed(it);
    else if (againRect(i).contains(pos))
        emit again(it);
    else
        emit opened(it);
}

void WaitFlyout::leaveEvent(QEvent*)
{
    m_hover = -1;
    m_cross = false;
    update();
}
