#include "RecentQueries.h"

#include "Lang.h"
#include "Settings.h"
#include "Skin.h"
#include "Theme.h"

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QHelpEvent>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QToolTip>

namespace
{
    QString s_test;
    constexpr int Pad = 6, HeadH = 30, RowH = 34, MaxLength = 100;

    QString filePath()
    {
        return s_test.isEmpty() ? QFileInfo(Settings::filePath()).path() + QStringLiteral("/recent-searches.json") : s_test;
    }

    void save(const QStringList& list)
    {
        QSaveFile f(filePath());
        if (!f.open(QIODevice::WriteOnly))
            return;
        f.write(QJsonDocument(QJsonArray::fromStringList(list)).toJson());
        f.commit();
    }

    void drop(QStringList& list, const QString& query)
    {
        list.removeIf([&query](const QString& s) { return s.compare(query, Qt::CaseInsensitive) == 0; });
    }

    QFont textFont(int px)
    {
        QFont f = Skin::current().font(Skin::Font::ListRow);
        f.setPixelSize(px);
        return f;
    }
}

QStringList RecentQueries::load()
{
    QStringList out;
    QFile f(filePath());
    if (!f.open(QIODevice::ReadOnly))
        return out;
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array())
    {
        const QString s = v.toString().simplified().left(MaxLength);
        if (!s.isEmpty() && !out.contains(s, Qt::CaseInsensitive) && out.size() < Max)
            out.append(s);
    }
    return out;
}

void RecentQueries::add(const QString& query)
{
    const QString s = query.simplified();
    if (s.isEmpty() || s.size() > MaxLength)
        return;
    QStringList list = load();
    drop(list, s);
    list.prepend(s);
    save(list.mid(0, Max));
}

void RecentQueries::remove(const QString& query)
{
    QStringList list = load();
    drop(list, query);
    save(list);
}

void RecentQueries::clear()
{
    save({});
}

void RecentQueries::setTestPath(const QString& file)
{
    s_test = file;
}

bool RecentQueries::testing()
{
    return !s_test.isEmpty();
}

QueryList::QueryList(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);   // печатают по-прежнему в поле поиска
    setAccessibleName(TXT("Недавние запросы"));
    hide();
}

void QueryList::reload()
{
    m_items = RecentQueries::load();
    m_selected = m_hover = m_pressed = -1;
    m_fade.clear();
    setAccessibleDescription(m_items.join(QStringLiteral(", ")));
    update();
}

int QueryList::fullHeight() const
{
    return m_items.isEmpty() ? 0 : 2 * Pad + HeadH + count() * RowH;
}

void QueryList::setPlate(bool on)
{
    m_plate = on;
}

QRect QueryList::rowRect(int i) const
{
    return QRect(Pad, Pad + HeadH + i * RowH, width() - 2 * Pad, RowH);
}

QRect QueryList::crossRect(int i) const
{
    const QRect r = rowRect(i);
    return QRect(r.right() + 1 - RowH, r.y(), RowH, RowH);
}

QRect QueryList::clearRect() const
{
    const int w = QFontMetrics(textFont(Theme::Scale::FontSmall)).horizontalAdvance(TXT("Очистить")) + 20;
    return QRect(width() - Pad - w, Pad, w, Theme::Scale::HitMin);
}

int QueryList::partAt(const QPoint& pos) const
{
    if (m_items.isEmpty())
        return -1;
    if (clearRect().contains(pos))
        return ClearPart;
    for (int i = 0; i < count(); ++i)
        if (rowRect(i).contains(pos))
            return crossRect(i).contains(pos) ? CrossPart + i : i;
    return -1;
}

void QueryList::hoverAt(const QPoint& pos)
{
    const int part = partAt(pos);
    if (part == m_hover)
        return;
    m_hover = part;
    m_fade.set(part < 0 ? HoverFade::None : part);
    setCursor(part < 0 ? Qt::ArrowCursor : Qt::PointingHandCursor);
}

void QueryList::removeRow(int i)
{
    if (i < 0 || i >= count())
        return;
    const int keep = m_selected;
    RecentQueries::remove(m_items[i]);
    reload();
    if (keep >= 0)
        m_selected = qMin(keep, count() - 1);
    emit changed();
}

bool QueryList::key(int key)
{
    if (m_items.isEmpty())
        return false;
    switch (key)
    {
    case Qt::Key_Down:
        m_selected = (m_selected + 1) % count();
        break;
    case Qt::Key_Up:
        m_selected = m_selected <= 0 ? count() - 1 : m_selected - 1;
        break;
    case Qt::Key_Left:
    case Qt::Key_Right:
        break;   // плитки под списком не выбираем
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (m_selected >= 0)
            emit picked(QString(m_items[m_selected]));
        break;
    case Qt::Key_Delete:
        removeRow(m_selected);
        break;
    default:
        return false;
    }
    update();
    return true;
}

bool QueryList::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        auto* h = static_cast<QHelpEvent*>(e);
        const int part = partAt(h->pos());
        if (part >= CrossPart && part < ClearPart)
            QToolTip::showText(h->globalPos(), TXT("Убрать из списка"), this, crossRect(part - CrossPart));
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

// Нажали мимо списка — он закрывается, само нажатие идёт куда шло
bool QueryList::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::MouseButtonPress)
        if (auto* w = qobject_cast<QWidget*>(o); w && w != this && w->window() == window())
            emit pressedOutside(static_cast<QMouseEvent*>(e)->globalPosition().toPoint());
    return QWidget::eventFilter(o, e);
}

void QueryList::showEvent(QShowEvent* e)
{
    qApp->installEventFilter(this);
    QWidget::showEvent(e);
}

void QueryList::hideEvent(QHideEvent* e)
{
    qApp->removeEventFilter(this);
    m_selected = m_hover = m_pressed = -1;
    m_fade.clear();
    QWidget::hideEvent(e);
}

void QueryList::mouseMoveEvent(QMouseEvent* e)
{
    hoverAt(e->position().toPoint());
}

void QueryList::leaveEvent(QEvent*)
{
    m_hover = -1;
    m_fade.set(HoverFade::None);
}

void QueryList::mousePressEvent(QMouseEvent* e)
{
    m_pressed = e->button() == Qt::LeftButton ? partAt(e->position().toPoint()) : -1;
    update();
    e->accept();
}

void QueryList::mouseReleaseEvent(QMouseEvent* e)
{
    const int part = partAt(e->position().toPoint());
    const int was = m_pressed;
    m_pressed = -1;
    update();
    e->accept();
    if (e->button() != Qt::LeftButton || part < 0 || part != was)
        return;
    if (part == ClearPart)
    {
        RecentQueries::clear();
        reload();
        emit changed();
    }
    else if (part >= CrossPart)
    {
        removeRow(part - CrossPart);
        if (isVisible())
            hoverAt(e->position().toPoint());   // под курсором уже следующая строка
    }
    else
        emit picked(QString(m_items[part]));
}

void QueryList::paintEvent(QPaintEvent*)
{
    if (m_items.isEmpty())
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = Theme::TextColor.color();
    const QColor quiet = Theme::metaText();
    if (m_plate)
    {
        const qreal rad = qMin<qreal>(Theme::Radius, 10);
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (m_menuBack)
        {
            // Стираем плитки под списком и кладём фон меню: прозрачность, размытие и цвет у них общие
            // Фон — через картинку: рисуя, он ставит свою обрезку, и скругление списка терялось
            const qreal dpr = devicePixelRatioF();
            QImage back((QSizeF(size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
            back.setDevicePixelRatio(dpr);
            back.fill(Qt::transparent);
            {
                QPainter bp(&back);
                bp.setRenderHint(QPainter::Antialiasing);
                bp.translate(-mapTo(window(), QPoint(0, 0)));
                m_menuBack(bp);
            }
            QPainterPath shape;
            shape.addRoundedRect(box, rad, rad);
            p.save();
            p.setClipPath(shape);
            p.setCompositionMode(QPainter::CompositionMode_Clear);
            p.fillRect(rect(), Qt::black);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            p.drawImage(0, 0, back);
            p.restore();
        }
        QColor edge = text, tint = text;
        edge.setAlphaF(0.16f);
        tint.setAlphaF(0.05f);
        p.setPen(QPen(edge, 1));
        p.setBrush(tint);
        p.drawRoundedRect(box, rad, rad);
    }
    const auto plate = [&](const QRect& r, qreal level) {
        QColor c = text;
        c.setAlphaF(float(0.09 * level));
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(r), Theme::Scale::RadiusRow, Theme::Scale::RadiusRow);
    };

    p.setFont(textFont(Theme::Scale::FontSmall));
    p.setPen(quiet);
    const QRect clear = clearRect();
    p.drawText(QRect(Pad + 10, Pad, clear.left() - Pad - 18, clear.height()), Qt::AlignLeft | Qt::AlignVCenter,
               p.fontMetrics().elidedText(TXT("Недавние запросы"), Qt::ElideRight, clear.left() - Pad - 18));
    if (const qreal hot = m_fade.at(ClearPart); hot > 0)
        plate(clear, hot);
    p.setPen(Skin::mix(quiet, text, m_fade.at(ClearPart)));
    p.drawText(clear, Qt::AlignCenter, TXT("Очистить"));

    const QFont font = textFont(Theme::Scale::FontBody);
    for (int i = 0; i < count(); ++i)
    {
        const QRect r = rowRect(i);
        const qreal cross = m_fade.at(CrossPart + i);
        const qreal level = qMax(qMax(m_fade.at(i), cross), i == m_selected ? 1.0 : 0.0) * (m_pressed == i ? 1.6 : 1.0);
        if (level > 0)
            plate(r, level);
        // Часы: это уже искали
        const QPointF c(r.x() + 18, r.center().y() + 0.5);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(quiet, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawEllipse(c, 6.5, 6.5);
        p.drawPolyline(QPolygonF{c + QPointF(0, -3.6), c, c + QPointF(2.6, 1.6)});
        const QRect line(r.x() + 36, r.y(), crossRect(i).left() - r.x() - 40, r.height());
        p.setFont(font);
        p.setPen(text);
        p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(font).elidedText(m_items[i], Qt::ElideRight, line.width()));
        const QPointF x = QRectF(crossRect(i)).center();
        p.setPen(QPen(Skin::mix(quiet, text, cross), 1.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(x + QPointF(-4, -4), x + QPointF(4, 4));
        p.drawLine(x + QPointF(-4, 4), x + QPointF(4, -4));
    }
}
