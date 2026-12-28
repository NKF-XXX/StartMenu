#include "PlanPlate.h"

#include "Settings.h"
#include "Theme.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <cmath>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
constexpr int FrameMs = 33, BreathMs = 2400, OnceMs = 1800;
constexpr int Radius = 12, ShadowDrop = 5, PadLeft = 16, PadRight = 12, Gap = 12, Line = 18, BtnPad = 10;
}

PlanPlate::PlanPlate(const Fonts& fonts)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint | Qt::WindowDoesNotAcceptFocus),
      m_fonts(fonts)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_AlwaysShowToolTips);
    setMouseTracking(true);
    resize(W + 2 * Margin, H + 2 * Margin);
    m_breath.setInterval(FrameMs);
    connect(&m_breath, &QTimer::timeout, this, [this] {
        if (m_hover) // под курсором замирает
            return;
        m_glowMs += FrameMs;
        breathe();
        update();
    });
    m_anim.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_t = v.toReal();
        setWindowOpacity(m_t);
        place();
    });
    connect(&m_anim, &QVariantAnimation::finished, this, [this] {
        if (m_leaving)
        {
            hide();
            deleteLater();
        }
    });
}

bool PlanPlate::motion() { return !Settings::get().noMotion && Theme::motion(); }

void PlanPlate::setView(const View& v)
{
    if (v.title == m_view.title && v.sub == m_view.sub && v.icon.cacheKey() == m_view.icon.cacheKey() && v.primary == m_view.primary
        && v.secondary == m_view.secondary)
        return;
    const bool news = v.sub != m_view.sub;
    if (!m_view.primary.isEmpty() && (v.primary != m_view.primary || v.secondary != m_view.secondary))
        m_swapped.start();
    m_view = v;
    // Не поместилось — целиком в подсказке
    const int width = buttonRect(false).left() - Gap - (plateRect().left() + PadLeft + (v.icon.isNull() ? 0 : IconPx + Gap));
    const bool cut = QFontMetrics(m_fonts.title).horizontalAdvance(v.title) > width || QFontMetrics(m_fonts.sub).horizontalAdvance(v.sub) > width;
    setToolTip(cut ? v.title + QLatin1Char('\n') + v.sub : QString());
    if (news) // другое состояние — снова привлечь внимание
        m_glowMs = 0;
    breathe();
    update();
}

QRect PlanPlate::buttonRect(bool primary) const
{
    const QFontMetrics f(m_fonts.button);
    const auto width = [&f](const QString& s) { return s.isEmpty() ? 0 : qMax(36, f.horizontalAdvance(s) + 2 * BtnPad); };
    const QRect r = plateRect();
    const int y = r.top() + (H - BtnH) / 2, right = r.right() + 1 - PadRight, pw = width(m_view.primary);
    if (primary)
        return QRect(right - pw, y, pw, BtnH);
    const int sw = width(m_view.secondary);
    return QRect(right - pw - (sw ? Gap + sw : 0), y, sw, BtnH);
}

int PlanPlate::hit(const QPoint& p) const
{
    if (!m_view.secondary.isEmpty() && buttonRect(false).contains(p))
        return 1;
    return buttonRect(true).contains(p) ? 2 : 0;
}

void PlanPlate::breathe()
{
    const bool on = isVisible() && !m_leaving && m_mode != 2 && motion() && (m_mode == 0 || m_glowMs < OnceMs);
    if (!on)
        m_breath.stop();
    else if (!m_breath.isActive())
        m_breath.start();
}

void PlanPlate::paintEvent(QPaintEvent*)
{
    const bool light = Theme::Light;
    const int period = m_mode == 1 ? OnceMs : BreathMs;
    const bool still = m_mode == 2 || !motion() || (m_mode == 1 && m_glowMs >= OnceMs);
    const qreal glow = still ? 0 : (1 - std::cos(2 * M_PI * static_cast<qreal>(m_glowMs) / period)) / 2;
    const QColor base = light ? Theme::Surface::island() : Theme::Surface::flyout();
    const QColor peak = light ? QColor(218, 222, 231) : QColor(52, 55, 65);
    const auto mix = [glow](int a, int b) { return qRound(a + (b - a) * glow); };
    const QColor fill(mix(base.red(), peak.red()), mix(base.green(), peak.green()), mix(base.blue(), peak.blue()));
    const QRectF r = plateRect();

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, light ? 3 : 8)); // тень вниз, по бокам почти не видна
    for (int i = Margin - ShadowDrop; i > 0; --i)
        p.drawRoundedRect(r.adjusted(-i, -i, i, i).translated(0, ShadowDrop), Radius + i, Radius + i);
    p.setPen(QPen(light ? QColor(204, 207, 215) : QColor(53, 55, 62), 1));
    p.setBrush(fill);
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), Radius, Radius);

    int x = plateRect().left() + PadLeft;
    if (!m_view.icon.isNull())
    {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(QRect(x, plateRect().top() + (H - IconPx) / 2, IconPx, IconPx), m_view.icon);
        x += IconPx + Gap;
    }
    const int width = buttonRect(false).left() - Gap - x, top = plateRect().top() + (H - 2 * Line) / 2;
    const auto text = [&p, x, width](const QFont& f, const QColor& ink, int y, const QString& s) {
        p.setFont(f);
        p.setPen(ink);
        p.drawText(QRect(x, y, width, Line), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(s, Qt::ElideRight, width));
    };
    const QColor ink = Theme::TextColor.color();
    text(m_fonts.title, ink, top, m_view.title);
    text(m_fonts.sub, Theme::SubText.color(), top + Line, m_view.sub);

    for (int b = 1; b <= 2; ++b)
    {
        const bool primary = b == 2, hot = m_hot == b || m_down == b;
        const QString& label = primary ? m_view.primary : m_view.secondary;
        if (label.isEmpty())
            continue;
        const QRect box = buttonRect(primary);
        QColor back = ink;
        if (primary)
            back.setAlphaF(m_down == b ? 0.74f : hot ? 0.82f : 0.92f);
        else
            back.setAlpha((light ? 22 : 38) + (m_down == b ? 34 : hot ? 20 : 0));
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.drawRoundedRect(box, Theme::Scale::RadiusRow, Theme::Scale::RadiusRow);
        QFont f = m_fonts.button;
        if (!primary)
            f.setWeight(QFont::Normal);
        p.setFont(f);
        p.setPen(primary ? Theme::onFill(ink) : ink);
        p.drawText(box, Qt::AlignCenter, label);
    }
}

// ---------- окно ----------

void PlanPlate::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (const HWND h = reinterpret_cast<HWND>(internalWinId()))
    {
        SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    breathe();
}

void PlanPlate::hideEvent(QHideEvent* e)
{
    m_breath.stop();
    QWidget::hideEvent(e);
}

void PlanPlate::place() { move(m_at - QPoint(Margin, Margin + qRound(Theme::Scale::PopInShift * (1 - m_t)))); }

void PlanPlate::fade(qreal to, int ms)
{
    m_anim.stop();
    m_anim.setDuration(ms);
    m_anim.setStartValue(m_t);
    m_anim.setEndValue(to);
    m_anim.start();
}

void PlanPlate::appear(const QPoint& at)
{
    m_at = at;
    const bool smooth = motion();
    m_t = smooth ? 0 : 1;
    setWindowOpacity(m_t);
    place();
    show();
    if (smooth)
        fade(1, Theme::Scale::PopInMs);
}

void PlanPlate::moveAt(const QPoint& at)
{
    if (at == m_at)
        return;
    m_at = at;
    place();
}

void PlanPlate::dismiss()
{
    if (m_leaving)
        return;
    m_leaving = true;
    m_breath.stop();
    if (motion() && isVisible())
        return fade(0, Theme::Scale::PopOutMs);
    hide();
    deleteLater();
}

// ---------- мышь ----------

void PlanPlate::enterEvent(QEnterEvent*) { m_hover = true; }

void PlanPlate::leaveEvent(QEvent*)
{
    m_hover = false;
    m_hot = 0;
    update();
}

void PlanPlate::mouseMoveEvent(QMouseEvent* e)
{
    if (const int h = hit(e->position().toPoint()); h != m_hot)
    {
        m_hot = h;
        update();
    }
}

void PlanPlate::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || m_leaving)
        return;
    if (m_swapped.isValid() && m_swapped.elapsed() < 500) // кнопки только что сменились: второй щелчок двойного — не ответ
        return;
    m_down = hit(e->position().toPoint());
    update();
}

void PlanPlate::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const int was = std::exchange(m_down, 0);
    update();
    if (was && was == hit(e->position().toPoint()) && !m_leaving)
        emit clicked(was == 2);
}

QImage PlanPlate::shot(qreal dpr)
{
    QImage img(size() * dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Qt::transparent);
    render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}
