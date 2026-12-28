#include "PlayerWindow.h"
#include "Settings.h"
#include "Shell.h"
#include "Skin.h"
#include "StartWindow.h"
#include "Theme.h"
#include "LiquidGlass.h"
#include "LiveRim.h"

#include <QGuiApplication>
#include <QPainter>
#include <QScreen>

PlayerWindow::PlayerWindow(QWidget* owner)
    : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    hide();
}

QRect PlayerWindow::geometryAbove(const QRect& menu)
{
    // Панель сверху: меню висит под ней, а плеер — под меню
    const int y = Settings::get().panelHangs() ? menu.y() + menu.height() + Gap : menu.y() - Gap - PanelHeight;
    return QRect(menu.x(), y, menu.width(), PanelHeight);
}

bool PlayerWindow::fitsAbove(const QRect& menu)
{
    QScreen* screen = QGuiApplication::screenAt(menu.center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect at = geometryAbove(menu), av = screen->availableGeometry();
    return Settings::get().panelHangs() ? at.bottom() <= av.bottom() - 4 : at.top() >= av.top() + 4;
}

void PlayerWindow::prepareBackdrop(const QRect& geo)
{
    m_backdrop = {};
    if (!Settings::get().usesShot())
        return;
    QScreen* screen = QGuiApplication::screenAt(geo.center());
    if (!screen)
        return;
    const QRect sg = screen->geometry();
    // Жидкому стеклу нужен фон и вокруг окна: кромка показывает то, что за краем
    const bool liquid = Settings::get().effect == Settings::Effect::Liquid;
    const int m = liquid ? LiquidGlassMargin : 0;
    const QRect shotRect = geo.adjusted(-m, -m, m, m).intersected(sg);
    const QPixmap shot = screen->grabWindow(0, shotRect.x() - sg.x(), shotRect.y() - sg.y(), shotRect.width(), shotRect.height());
    const qreal dpr = shot.devicePixelRatio();
    const QImage sharp = shot.toImage();
    m_backdrop = frostedGlass(sharp, qRound(Settings::get().blurRadius * dpr));
    if (liquid)
    {
        const QRect inner(qRound((geo.x() - shotRect.x()) * dpr), qRound((geo.y() - shotRect.y()) * dpr), qRound(geo.width() * dpr),
                          qRound(geo.height() * dpr));
        m_backdrop = liquidGlass(m_backdrop, sharp, inner, Theme::Radius, dpr, Theme::Light, Settings::get().glassStrength / 100.f, Settings::get().filmStrength(), Settings::get().glassFilmAll);
    }
}

void PlayerWindow::applyEffect()
{
    LiveRim::watch(this);
    const auto effect = Settings::get().shownEffect();
    // Оттенок стекла рисуем сами (paintPanel) — Windows почти не учитывает его прозрачность
    WinShell::setAcrylic(this, effect == Settings::Effect::Acrylic, Theme::Rgba::from(Theme::PanelBg.color(), 1).color());
    if (effect == Settings::Effect::Acrylic)
        WinShell::setCornerRadius(this, Theme::Radius);
    else
        WinShell::setRoundCorners(this, false);
}

void PlayerWindow::showEvent(QShowEvent* e)
{
    applyEffect();
    QWidget::showEvent(e);
}

void PlayerWindow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool acrylic = Settings::get().shownEffect() == Settings::Effect::Acrylic;
    Skin::current().paintPanel(p, rect(), m_backdrop, int(Settings::get().shownEffect()));
    Skin::current().paintWidgetCard(p, rect(), QStringLiteral("player"), acrylic ? Skin::glassRadius() : Theme::Radius);
}
