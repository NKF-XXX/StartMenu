#include "ClaudeList.h"
#include "Flyout.h"
#include "Settings.h"
#include "Theme.h"

#include <QCursor>
#include <QDateTime>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>

#include <windows.h>

namespace
{
    constexpr int W = 356, HeadH = 40, RowH = 44, Pad = 8;
}

ClaudeList::ClaudeList(const TaskbarLook& look, const QList<ClaudeSessions::Session>& list)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint | Qt::WindowDoesNotAcceptFocus), m_look(look)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    m_fade.setDuration(120);
    m_fade.setStartValue(0.0);
    m_fade.setEndValue(1.0);
    connect(&m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { setWindowOpacity(v.toReal()); });
    connect(&m_fade, &QVariantAnimation::finished, this, [this] {
        if (m_closing)
            hide();
        m_closing = false;
    });
    setSessions(list);
}

void ClaudeList::setSessions(const QList<ClaudeSessions::Session>& list)
{
    m_list = list;
    resize(W + 2 * edge(), HeadH + rows() * RowH + Pad + 2 * edge());
    if (isVisible())
        place();
    update();
}

void ClaudeList::showAbove(const QRect& anchor)
{
    m_anchor = anchor;
    m_hover = -1;
    place();
    m_fade.stop();
    m_closing = false;
    const bool anim = !isVisible() && Theme::motion() && !Settings::get().noMotion;
    setWindowOpacity(anim ? 0 : 1);
    const HWND h = reinterpret_cast<HWND>(winId());
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
    if (m_look.menuStyle)
    {
        if (!isVisible())
            m_pane.grab(geometry());
        MenuPane::blur(this);
    }
    show();
    if (anim)
    {
        m_fade.setDirection(QAbstractAnimation::Forward);
        m_fade.start();
    }
}

void ClaudeList::hideNow()
{
    if (!isVisible() || m_closing)
        return;
    m_fade.stop();
    if (!Theme::motion() || Settings::get().noMotion)
    {
        hide();
        return;
    }
    m_closing = true;
    m_fade.setDirection(QAbstractAnimation::Backward);
    m_fade.start();
}

bool ClaudeList::containsCursor() const
{
    // Вместе с зазором до панели: по пути к списку он не должен погаснуть
    return isVisible() && !m_closing && frameGeometry().adjusted(-Flyout::Gap, -Flyout::Gap, Flyout::Gap, Flyout::Gap).contains(QCursor::pos());
}

void ClaudeList::place()
{
    const QScreen* scr = QGuiApplication::screenAt(m_anchor.center());
    const QRect g = scr ? scr->geometry() : QGuiApplication::primaryScreen()->geometry();
    if (Flyout::opensAside(m_anchor, scr))
    {
        move(Flyout::asidePos(m_anchor, size() - QSize(2 * edge(), 2 * edge()), scr->availableGeometry(), Flyout::Gap) - QPoint(edge(), edge()));
        return;
    }
    const int x = qBound(g.left() + 8 - edge(), m_anchor.center().x() - width() / 2, qMax(g.left(), g.right() + 1 - 8 + edge() - width()));
    move(x, Flyout::opensDown(m_anchor, height() - 2 * edge(), scr) ? m_anchor.bottom() + 1 + Flyout::Gap - edge() : m_anchor.top() - Flyout::Gap - (height() - edge()));
}

QRect ClaudeList::rowRect(int i) const
{
    return {edge() + Pad, edge() + HeadH + i * RowH, W - 2 * Pad, RowH};
}

QFont ClaudeList::font(int px, bool number, bool bold) const
{
    QFont f = QGuiApplication::font();
    const QStringList& fam = number ? m_look.numFamilies : m_look.textFamilies;
    if (!fam.isEmpty())
    {
        f.setFamilies(fam);
        f.setHintingPreference(QFont::PreferNoHinting);
        f.setWeight(QFont::Normal);
    }
    f.setPixelSize(qMax(7, px + (number ? m_look.numDelta : m_look.textDelta)));
    if (number)
        f.setFeature(QFont::Tag("tnum"), 1);
    if (bold)
        f.setWeight(static_cast<QFont::Weight>(m_look.textWeight));
    return f;
}

// Точка сигнала — ждёт, три точки — работает, кольцо — закончил
void ClaudeList::paintMark(QPainter& p, const QPointF& c, ClaudeSessions::What w)
{
    p.setPen(Qt::NoPen);
    if (w == ClaudeSessions::What::Waiting)
    {
        p.setBrush(Theme::Signal.color());
        p.drawEllipse(c, 4, 4);
    }
    else if (w == ClaudeSessions::What::Working)
    {
        p.setBrush(Theme::TextColor.color());
        for (const int i : {-1, 0, 1})
            p.drawEllipse(c + QPointF(i * 5, 0), 1.5, 1.5);
    }
    else
    {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Theme::TextColor.color(), 1.6));
        p.drawEllipse(c, 3.2, 3.2);
    }
}

void ClaudeList::paint(QPainter& p, qint64 now)
{
    p.setRenderHint(QPainter::Antialiasing);
    const MenuPane::BrightText bright(m_look.menuStyle);
    if (m_look.menuStyle)
        m_pane.paint(p, rect(), geometry());
    else
        Flyout::paintIsland(p, QRectF(edge(), edge(), W, height() - 2 * edge()), m_look);
    const QColor fg = Theme::TextColor.color(), sub = Theme::metaText();
    const QRect head(edge() + 16, edge(), W - 32, HeadH);
    p.setPen(fg);
    p.setFont(font(Theme::Scale::FontBody, false, true));
    p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Claude Code"));
    p.setPen(sub);
    p.setFont(font(Theme::Scale::FontSmall, true));
    p.drawText(head, Qt::AlignRight | Qt::AlignVCenter, QString::number(m_list.size()));
    for (int i = 0; i < rows(); ++i)
    {
        const ClaudeSessions::Session& s = m_list[i];
        const QRect r = rowRect(i);
        if (i == m_hover)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TileHover.color());
            const qreal rad = qMin<qreal>(8, m_look.plateRadius + 2);
            p.drawRoundedRect(r, rad, rad);
        }
        paintMark(p, QPointF(r.left() + 16, r.center().y() + 0.5), s.what);
        const QFont small = font(Theme::Scale::FontSmall, true);
        const QString when = ClaudeSessions::ago(s, now);
        const int ww = QFontMetrics(small).horizontalAdvance(when);
        p.setFont(small);
        p.setPen(sub);
        p.drawText(r.adjusted(0, 0, -8, 0), Qt::AlignRight | Qt::AlignVCenter, when);
        const QRect tr = r.adjusted(34, 0, -ww - 16, 0);
        const QFont name = font(Theme::Scale::FontBody, false), st = font(Theme::Scale::FontSmall, false);
        p.setFont(name);
        p.setPen(fg);
        p.drawText(QRect(tr.left(), r.top() + 4, tr.width(), 19), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(name).elidedText(s.project.isEmpty() ? QStringLiteral("Claude") : s.project, Qt::ElideMiddle, tr.width()));
        p.setFont(st);
        p.setPen(sub);
        p.drawText(QRect(tr.left(), r.top() + 22, tr.width(), 17), Qt::AlignLeft | Qt::AlignVCenter, ClaudeSessions::label(s.what));
    }
}

QImage ClaudeList::snapshot(int hover, qint64 now)
{
    m_hover = hover;
    QImage img(size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    paint(p, now);
    return img;
}

void ClaudeList::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    paint(p, QDateTime::currentMSecsSinceEpoch());
}

void ClaudeList::mouseMoveEvent(QMouseEvent* e)
{
    int h = -1;
    for (int i = 0; i < rows(); ++i)
        if (rowRect(i).contains(e->position().toPoint()))
            h = i;
    if (h != m_hover)
    {
        m_hover = h;
        update();
    }
}

void ClaudeList::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()))
        emit chosen();
}

void ClaudeList::leaveEvent(QEvent*)
{
    m_hover = -1;
    update();
    emit left();
}
