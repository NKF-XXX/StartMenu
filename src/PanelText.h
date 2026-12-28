#pragma once
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QString>
#include <QtMath>

#include "Theme.h"

// Две строки островка: название и подпись под ним
inline void twoLines(QPainter& p, const QRectF& r, const QFont& f1, const QFont& f2, const QString& a, const QString& b, const QColor& meta, qreal up = 0, const QColor& ink = {})
{
    const qreal cy = r.center().y() - up;
    p.setFont(f1);
    p.setPen(ink.isValid() ? ink : Theme::TextColor.color());
    p.drawText(QRectF(r.left(), cy - 17, r.width(), 17), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f1).elidedText(a, Qt::ElideMiddle, qCeil(r.width()) + 1));
    p.setFont(f2);
    p.setPen(meta);
    p.drawText(QRectF(r.left(), cy, r.width(), 16), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f2).elidedText(b, Qt::ElideRight, qCeil(r.width()) + 1));
}

// Колокольчик напоминания: островок и строка «Ждёт вас»
inline void paintBell(QPainter& p, const QPointF& c, const QColor& ink)
{
    p.save();
    p.translate(c);
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    QPainterPath path(QPointF(-7, 4));
    path.lineTo(-5, 2);
    path.lineTo(-5, -1.5);
    path.arcTo(QRectF(-5, -6.5, 10, 10), 180, -180);
    path.lineTo(5, 2);
    path.lineTo(7, 4);
    path.closeSubpath();
    p.drawPath(path);
    p.drawArc(QRectF(-2, 4.5, 4, 3.5), 180 * 16, 180 * 16);
    p.drawLine(QPointF(0, -6.5), QPointF(0, -8));
    p.restore();
}
