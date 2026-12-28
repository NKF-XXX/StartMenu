#include "StartWindowLayer.h"

#include <QPainter>

void LayerShift::draw(QPainter* p)
{
    QPoint at;
    const QPixmap now = sourcePixmap(Qt::LogicalCoordinates, &at, QGraphicsEffect::PadToEffectiveBoundingRect);
    p->save();
    p->setOpacity(p->opacity() * (1.0 - m_k));
    p->drawPixmap(QPointF(-m_dir * Shift * m_k, 0), m_before);
    p->restore();
    p->save();
    p->setOpacity(p->opacity() * m_k);
    p->drawPixmap(QPointF(at) + QPointF(m_dir * Shift * (1.0 - m_k), 0), now);
    p->restore();
}
