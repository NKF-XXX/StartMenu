#include "Previews.h"
#include "../PaperTint.h"
#include "../Settings.h"
#include "../Theme.h"

#include <QPainter>
#include <QLinearGradient>
#include <QPainterPath>
#include <QRadialGradient>
#include <QSet>
#include <algorithm>

namespace
{
    QSet<PreviewWidget*>& registry()
    {
        static QSet<PreviewWidget*> s;
        return s;
    }
}

PreviewWidget::PreviewWidget(int variant, QWidget* parent) : QWidget(parent), m_variant(variant)
{
    registry().insert(this);
    QSizePolicy sp(QSizePolicy::Preferred, QSizePolicy::Preferred);
    sp.setHeightForWidth(true);
    setSizePolicy(sp);
    m_hoverAnim = new SetUi::Tween(this, &m_hover, 400);
}

PreviewWidget::~PreviewWidget()
{
    registry().remove(this);
}

void PreviewWidget::setHovered(bool on)
{
    if (on == m_hovered)
        return;
    m_hovered = on;
    m_hoverAnim->to(on ? 1 : 0);
    hoverChanged(on);
}

void PreviewWidget::setAspect(qreal widthToHeight)
{
    m_aspect = qMax(0.3, widthToHeight);
    updateGeometry();
}

int PreviewWidget::heightForWidth(int w) const
{
    return int(qMin(w, maximumWidth()) / m_aspect); // layout считает по полной ширине, а виджет ограничен максимумом
}

QSize PreviewWidget::sizeHint() const
{
    return {240, heightForWidth(240)};
}

void PreviewWidget::updateAll()
{
    for (PreviewWidget* w : registry())
        if (w->isVisible())
            w->update();
}

PreviewWidget::Look PreviewWidget::look()
{
    Look l;
    l.light = Theme::Light;
    l.panel = Theme::PanelBg.color();
    l.text = Theme::TextColor.color();
    l.subText = Theme::SubText.color();
    l.accent = Theme::TextColor.color();   // в эскизах всё «активное» — цветом текста, без акцента
    l.group = Theme::GroupBg.color();
    l.tile = Theme::TileBg.color();
    l.border = Theme::PanelBorder.color();
    l.radius = Theme::Radius;
    l.tileRadius = Theme::TileRadius;
    return l;
}

PreviewWidget::Look PreviewWidget::look(bool light)
{
    if (light == Theme::Light)
        return look();
    // Те же правила, что в Settings::apply, но для другой темы
    const Settings& s = Settings::get();
    auto luma = [](const QColor& c) { return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF(); };
    auto pct = [](int percent) { return std::clamp(percent, 0, 100) * 255 / 100; };
    QColor bg = s.background, txt = s.textColor, grp = s.groupColor;
    if (light)
    {
        if (luma(bg) < 0.5)
            bg = QColor::fromHslF(qMax(0.0f, bg.hslHueF()), qMin(0.22f, bg.hslSaturationF() * 1.5f), 0.955f);
        if (luma(txt) > 0.5)
            txt = QColor(0x1B, 0x1D, 0x23);
        if (luma(grp) > 0.5)
            grp = QColor(0, 0, 0);
    }
    else
    {
        // Из светлой в тёмную: если цвета светлые — берём тёмный фон и светлый текст по умолчанию
        const Settings d;
        if (luma(bg) > 0.5)
            bg = d.background;
        if (luma(txt) < 0.5)
            txt = d.textColor;
        if (luma(grp) < 0.5)
            grp = d.groupColor;
    }
    if (s.paperBack())
        if (const QColor seed = PaperTint::seed(); seed.isValid())
            bg = PaperTint::panel(seed, light);
    Look l;
    l.light = light;
    l.panel = Theme::Rgba::from(bg, pct(light ? s.opacity + (100 - s.opacity) * 6 / 10 : s.opacity)).color();
    l.text = txt;
    l.subText = light ? QColor(0x5F, 0x64, 0x70) : txt.darker(150);
    l.accent = txt;
    l.group = Theme::Rgba::from(grp, pct(s.groupOpacity)).color();
    l.tile = Theme::Rgba::from(grp, pct(s.tileOpacity)).color();
    l.border = light ? QColor(0, 0, 0, s.border ? 30 : 0) : QColor(255, 255, 255, s.border ? 22 : 0);
    l.radius = Theme::Radius;
    l.tileRadius = Theme::TileRadius;
    return l;
}

void PreviewWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF r = rect();
    QPainterPath clip;
    clip.addRoundedRect(r, 6, 6);
    p.setClipPath(clip);
    paintPreview(p, r);
    if (!isEnabled())
    {
        p.setClipping(false);
        p.fillPath(clip, SetUi::alpha(SetUi::pal().card, 150));
    }
}

// Цветные обои и значки, как на настоящем столе: иначе стили, фон и прозрачность в эскизах не отличить
void PreviewWidget::paintWallpaper(QPainter& p, const QRectF& r)
{
    QLinearGradient g(r.topLeft(), r.bottomRight());
    g.setColorAt(0, Theme::Light ? QColor(0x9F, 0xBE, 0xE8) : QColor(0x24, 0x4A, 0x86));
    g.setColorAt(0.55, Theme::Light ? QColor(0xA9, 0xD6, 0xD0) : QColor(0x2B, 0x72, 0x7C));
    g.setColorAt(1, Theme::Light ? QColor(0xC6, 0xB6, 0xE6) : QColor(0x5A, 0x44, 0x8C));
    p.fillRect(r, g);
}

QColor PreviewWidget::stubColor(int i)
{
    static const QColor colors[] = {QColor(0x3F, 0x86, 0xE8), QColor(0x2F, 0xA3, 0x6B), QColor(0xD9, 0x4F, 0x70), QColor(0x8A, 0x63, 0xD9),
                                    QColor(0x22, 0xA0, 0xB5), QColor(0xD9, 0xA4, 0x2B), QColor(0x5C, 0x6B, 0xD6), QColor(0xC2, 0x58, 0xA8)};
    return colors[qAbs(i) % 8];
}

void PreviewWidget::paintTile(QPainter& p, const QRectF& r, const Look& l, const QColor& icon, bool label, int fill)
{
    const qreal rad = qMin<qreal>(l.tileRadius, r.width() / 4);
    p.setPen(Qt::NoPen);
    if (fill == 1)
        p.setBrush(icon.darker(115));
    else if (fill == 2)
    {
        QRadialGradient g(r.center(), r.width() * 0.8);
        g.setColorAt(0, icon);
        g.setColorAt(1, icon.darker(170));
        p.setBrush(g);
    }
    else
        p.setBrush(l.tile);
    p.drawRoundedRect(r, rad, rad);
    const qreal s = qMin(r.width(), r.height()) * (label ? 0.42 : 0.5);
    const QRectF ic(r.center().x() - s / 2, r.center().y() - s / 2 - (label ? r.height() * 0.08 : 0), s, s);
    p.setBrush(fill ? QColor(255, 255, 255, 230) : icon);
    p.drawRoundedRect(ic, s / 4, s / 4);
    if (label)
    {
        QColor c = fill ? QColor(255, 255, 255, 200) : l.text;
        c.setAlpha(c.alpha() * 3 / 4);
        p.setBrush(c);
        const qreal lw = r.width() * 0.55, lh = qMax(1.5, r.height() * 0.06);
        p.drawRoundedRect(QRectF(r.center().x() - lw / 2, r.bottom() - r.height() * 0.2, lw, lh), lh / 2, lh / 2);
    }
}

void PreviewWidget::paintMenu(QPainter& p, const QRectF& r, const Look& l, bool labels, int fill)
{
    const qreal k = r.width() / 240.0; // масштаб эскиза
    const qreal rad = qMin<qreal>(l.radius * k, r.height() / 4);
    p.setPen(l.border.alpha() ? QPen(l.border, 1) : Qt::NoPen);
    p.setBrush(l.panel);
    p.drawRoundedRect(r, rad, rad);
    p.setPen(Qt::NoPen);
    // Боковая полоса и поиск
    const qreal side = 22 * k;
    QColor dim = l.text;
    dim.setAlpha(40);
    p.setBrush(dim);
    for (int i = 0; i < 3; ++i)
        p.drawRoundedRect(QRectF(r.left() + 7 * k, r.top() + (10 + 14 * i) * k, 8 * k, 8 * k), 2 * k, 2 * k);
    p.drawRoundedRect(QRectF(r.left() + side + 6 * k, r.top() + 8 * k, r.width() * 0.4, 10 * k), 5 * k, 5 * k);
    // Группа с плитками
    const QRectF grp(r.left() + side + 4 * k, r.top() + 26 * k, r.width() - side - 12 * k, r.height() - 34 * k);
    p.setBrush(l.group);
    p.drawRoundedRect(grp, 4 * k, 4 * k);
    const qreal cell = qMin((grp.width() - 12 * k) / 6, (grp.height() - 12 * k) / 2.0);
    for (int i = 0; i < 6; ++i)
    {
        const QRectF t(grp.left() + 6 * k + (i % 6) * cell, grp.top() + 6 * k, cell - 3 * k, cell - 3 * k);
        paintTile(p, t, l, stubColor(i), labels, fill);
    }
    for (int i = 0; i < 3; ++i)
    {
        const QRectF t(grp.left() + 6 * k + i * 2 * cell, grp.top() + 6 * k + cell, 2 * cell - 3 * k, cell - 3 * k);
        paintTile(p, t, l, stubColor(i + 6), labels, fill);
    }
}
