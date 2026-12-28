#pragma once
#include "Theme.h"
#include <QIcon>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QListWidget>
#include <QMouseEvent>

// Список с галочками: клик по любому месту строки переключает её ровно один раз.
// По самой галочке переключает сам список, и сигнала itemPressed при этом нет — состояние до клика запоминаем по событию мыши
class RowToggle : public QObject
{
public:
    explicit RowToggle(QListWidget* list) : QObject(list), m_list(list)
    {
        list->viewport()->installEventFilter(this);
        connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
            if ((it->flags() & Qt::ItemIsUserCheckable) && it->checkState() == m_before)
                it->setCheckState(m_before == Qt::Checked ? Qt::Unchecked : Qt::Checked);
        });
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::MouseButtonPress)
            if (const QListWidgetItem* it = m_list->itemAt(static_cast<QMouseEvent*>(e)->position().toPoint()))
                m_before = it->checkState();
        return QObject::eventFilter(o, e);
    }

private:
    QListWidget* m_list;
    Qt::CheckState m_before = Qt::Unchecked;
};

inline void toggleByRow(QListWidget* list) { new RowToggle(list); }

// Строка списка с галочкой: своя галочка, значок, название и вторая строка мелко
class CheckRowDelegate : public QStyledItemDelegate
{
public:
    static constexpr int SubRole = Qt::UserRole + 1; // вторая строка мелко
    CheckRowDelegate(int rowHeight, QObject* parent) : QStyledItemDelegate(parent), m_height(rowHeight) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return QSize(100, m_height); }
    bool editorEvent(QEvent* e, QAbstractItemModel* m, const QStyleOptionViewItem& o, const QModelIndex& i) override
    {
        return e->type() == QEvent::KeyPress && QStyledItemDelegate::editorEvent(e, m, o, i); // мышь — целиком на RowToggle
    }
    static QColor alpha(QColor c, double a) { c.setAlphaF(float(a)); return c; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
        const bool enabled = i.flags() & Qt::ItemIsEnabled, on = i.data(Qt::CheckStateRole).toInt() == Qt::Checked;
        const QRect r = o.rect;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (enabled && (o.state & (QStyle::State_MouseOver | QStyle::State_HasFocus)))
        {
            p->setPen(Qt::NoPen);
            p->setBrush(alpha(text, 0.06));
            p->drawRoundedRect(r, 6, 6);
        }
        p->setOpacity(enabled ? 1 : 0.45);
        const QRectF box(r.left() + 10, r.center().y() - 8, 17, 17);
        const QColor fill = Theme::controlFill();
        p->setPen(on ? Qt::NoPen : QPen(alpha(text, 0.45), 1.2));
        p->setBrush(on ? QBrush(fill) : QBrush(Qt::NoBrush));
        p->drawRoundedRect(on ? box : box.adjusted(0.6, 0.6, -0.6, -0.6), 4, 4);
        if (on)
        {
            p->setPen(QPen(Theme::onFill(fill), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            p->drawPolyline(QPolygonF({box.topLeft() + QPointF(4.4, 8.8), box.topLeft() + QPointF(7.4, 11.8), box.topLeft() + QPointF(12.8, 5.6)}));
        }
        i.data(Qt::DecorationRole).value<QIcon>().paint(p, QRect(r.left() + 39, r.center().y() - 12, 26, 26));
        const int x = r.left() + 77, w = r.right() - 10 - x;
        QFont f = o.font;
        f.setPixelSize(13);
        const QString place = i.data(SubRole).toString();
        p->setFont(f);
        p->setPen(text);
        p->drawText(QRect(x, place.isEmpty() ? r.top() : r.top() + 5, w, place.isEmpty() ? r.height() : 19), Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetrics(f).elidedText(i.data().toString(), Qt::ElideRight, w));
        f.setPixelSize(12);
        p->setFont(f);
        p->setOpacity(1); // причину, почему строка серая, надо прочесть
        p->setPen(sub);
        p->drawText(QRect(x, r.top() + 23, w, 17), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(place, Qt::ElideRight, w));
        p->restore();
    }

private:
    int m_height;
};
