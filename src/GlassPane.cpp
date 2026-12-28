#include "GlassPane.h"
#include "LiquidGlass.h"
#include "Settings.h"
#include "StartWindow.h"
#include "Theme.h"

#include <QGuiApplication>
#include <QPainter>
#include <QScreen>

#include <windows.h>
#include <dwmapi.h>

void GlassPane::grab(const QRect& rect, int above)
{
    *this = {};
    QScreen* scr = QGuiApplication::screenAt(rect.center());
    if (!scr)
        return;
    const QRect sg = scr->geometry();
    const QRect r = rect.adjusted(-LiquidGlassMargin, -LiquidGlassMargin - above, LiquidGlassMargin, LiquidGlassMargin).intersected(sg);
    DwmFlush(); // прежнее окошко могло только что закрыться: дождаться кадра без него
    const QPixmap shot = scr->grabWindow(0, r.x() - sg.x(), r.y() - sg.y(), r.width(), r.height());
    if (shot.isNull())
        return;
    m_sharp = shot.toImage();
    m_frost = frostedGlass(m_sharp, qRound(Settings::get().blurRadius * shot.devicePixelRatio()));
    m_shot = r;
}

const QImage& GlassPane::face(const QRect& rect, qreal radius)
{
    if (!m_sharp.isNull() && (rect != m_for || m_face.isNull()))
    {
        const Settings& s = Settings::get();
        const qreal d = m_sharp.devicePixelRatio();
        const QRect inner(qRound((rect.x() - m_shot.x()) * d), qRound((rect.y() - m_shot.y()) * d), qRound(rect.width() * d), qRound(rect.height() * d));
        m_face = liquidGlass(m_frost, m_sharp, inner, radius, d, Theme::Light, s.glassStrength / 100.f, s.filmStrength(), s.glassFilmAll);
        m_face.setDevicePixelRatio(1);
        m_for = rect;
    }
    return m_face;
}

void GlassPane::paint(QPainter& p, const QRectF& r, qreal radius, const QImage& face)
{
    QBrush b(face);
    QTransform t;
    t.translate(r.left(), r.top());
    t.scale(r.width() / face.width(), r.height() / face.height());
    b.setTransform(t);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(b);
    p.drawRoundedRect(r, radius, radius);
}
