#include "MenuPane.h"
#include "LiquidGlass.h"
#include "StartWindow.h"
#include "Settings.h"
#include "Shell.h"
#include "Skin.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QWidget>
#include <utility>

void MenuPane::grab(const QRect& at)
{
    m_shot = m_back = {};
    if (!Settings::get().grabsBackdrop() || Settings::get().shownEffect() == Settings::Effect::Acrylic)
        return;
    QScreen* scr = QGuiApplication::screenAt(at.center());
    const QPixmap shot = scr ? scr->grabWindow(0) : QPixmap();
    m_shot = shot.toImage();
    m_shot.setDevicePixelRatio(shot.devicePixelRatio());
}

void MenuPane::blur(QWidget* w)
{
    const bool acrylic = Settings::get().shownEffect() == Settings::Effect::Acrylic;
    WinShell::setAcrylic(w, acrylic, Theme::Rgba::from(Theme::PanelBg.color(), 1).color());
    acrylic ? WinShell::setCornerRadius(w, Theme::Radius) : WinShell::setRoundCorners(w, false);
}

// Подложка «Размытия» и «Жидкого стекла»: снимок экрана сделан один раз, при переносе берём из него новое место.
// При живых обоях снимка нет — стекло рисует Windows, как у меню
const QImage& MenuPane::back(const QRect& at)
{
    if (m_shot.isNull() || (m_for == at && !m_back.isNull()))
        return m_back;
    m_for = at;
    m_back = {};
    const QScreen* scr = QGuiApplication::screenAt(at.center());
    if (!scr)
        return m_back;
    const Settings& st = Settings::get();
    const qreal dpr = m_shot.devicePixelRatio();
    const QPoint off = at.topLeft() - scr->geometry().topLeft();
    const QRect src(qRound(off.x() * dpr), qRound(off.y() * dpr), qRound(at.width() * dpr), qRound(at.height() * dpr));
    const int m = qRound(LiquidGlassMargin * dpr);
    const QRect around = src.adjusted(-m, -m, m, m).intersected(m_shot.rect());
    if (!around.contains(src))
        return m_back;
    QImage sharp = m_shot.copy(around);
    sharp.setDevicePixelRatio(1);
    const QImage frost = frostedGlass(sharp, qRound(st.blurRadius * dpr));
    const QRect in = src.translated(-around.topLeft());
    m_back = st.effect == Settings::Effect::Liquid
                 ? liquidGlass(frost, sharp, in, Theme::Radius, dpr, Theme::Light, st.glassStrength / 100.f, st.filmStrength(), st.glassFilmAll)
                 : frost.copy(in);
    m_back.setDevicePixelRatio(dpr);
    return m_back;
}

// Ровно фон меню, без затемнения: «Непрозрачность» 0 % — настоящий ноль (решение владельца). Читаемость даёт BrightText
void MenuPane::paint(QPainter& p, const QRect& rect, const QRect& at)
{
    Skin::current().paintPanel(p, rect, back(at), int(Settings::get().shownEffect()));
}

MenuPane::BrightText::BrightText(bool on)
    : m_sub(Theme::SubText), m_was(Theme::OnVeil), m_on(on && !Theme::Light)
{
    if (!m_on)
        return;
    Theme::OnVeil = true;
    const QColor c = Theme::metaText();
    Theme::SubText = Theme::Rgba{c.red(), c.green(), c.blue(), m_sub.a};
}

MenuPane::BrightText::~BrightText()
{
    if (!m_on)
        return;
    Theme::SubText = m_sub;
    Theme::OnVeil = m_was;
}
