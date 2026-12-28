// Меню: отсвет от большого плеера над ним и от острова плеера на панели (PlayerSpill)
#include "StartWindow.h"

#include "MediaPlayer.h"
#include "PlayerSpill.h"
#include "PlayerWindow.h"
#include "Settings.h"
#include "Skin.h"
#include "Theme.h"

#include <QPainter>
#include <QTimer>
#include <QVariantAnimation>
#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
constexpr int LiveMs = 50, IdleMs = 250; // свет дышит медленно — чаще не нужно; тишина — только проверяем, не заиграло ли
constexpr int FadeTickMs = 15; // пока свет загорается или гаснет
constexpr qreal FadeMs = 600;
}

// snap — сразу конечное состояние: меню только открывают
void StartWindow::spillTick(bool snap)
{
    const Settings& s = Settings::get();
    const qreal dt = m_spillClock.isValid() ? qBound<qreal>(0, static_cast<qreal>(m_spillClock.restart()), 300) : 0;
    if (!m_spillClock.isValid())
        m_spillClock.start();
    const bool animate = !s.noMotion && s.animation != Settings::Animation::None && s.animationMs > 0;

    // Сверху — большой плеер: он всегда ровно над меню и той же ширины
    PlayerSpill::Lamp top = m_lampTop;
    QColor a, b;
    const qreal power = PlayerSpill::shown(PlayerSpill::Spill); // выключили — гаснет, а не пропадает
    const bool lit = power > 0 && m_panelMode && m_media->light(a, b);
    if (lit)
    {
        top.rect = QRectF(PlayerWindow::geometryAbove(QRect(QPoint(0, 0), size())));
        const qreal k = snap || !animate || !top.a.isValid() ? 1 : 1 - std::exp(-dt / 170.0); // смена трека — цвет перетекает
        const auto mix = [k](const QColor& from, const QColor& to) {
            const auto ch = [k](int x, int y) { return qAbs(y - x) <= 2 ? y : qRound(x + (y - x) * k); };
            return QColor(ch(from.red(), to.red()), ch(from.green(), to.green()), ch(from.blue(), to.blue()));
        };
        top.a = mix(top.a, a);
        top.b = mix(top.b, b);
    }
    const qreal step = snap || !animate ? 1 : dt / FadeMs;
    m_lampTopVis = lit ? qMin(1.0, m_lampTopVis + step) : qMax(0.0, m_lampTopVis - step);
    m_spillPhase = std::fmod(m_spillPhase + dt / 5000.0, 1.0);
    const qreal breath = animate ? 0.5 - 0.5 * std::cos(m_spillPhase * 2 * 3.14159265358979) : 0.5;
    top.power = m_lampTopVis * m_lampTopVis * (3 - 2 * m_lampTopVis) * (0.86 + 0.14 * breath);

    // Снизу — остров на панели: где он сейчас на экране, говорит сама панель
    PlayerSpill::Lamp low;
    PlayerSpill::Source src;
    RECT r{};
    if (power > 0 && PlayerSpill::read(src) && GetWindowRect(reinterpret_cast<HWND>(winId()), &r))
        low = {PlayerSpill::toMenu(src.rect, QRect(r.left, r.top, r.right - r.left, r.bottom - r.top), devicePixelRatioF()), src.a, src.b, src.power};

    // Перерисовываем меню, только когда свет заметно изменился
    const qreal full = 255 * PlayerSpill::strength(power * 100, Theme::Light);
    const auto seen = [full](const PlayerSpill::Lamp& l) {
        PlayerSpill::Lamp v = l;
        v.power = qRound(l.power * full);
        return v.power > 0 ? v : PlayerSpill::Lamp();
    };
    const bool changed = full != m_spillFull || !(seen(top) == seen(m_lampTop)) || !(seen(low) == seen(m_lampLow));
    m_spillFull = full; // силу ведут ползунком
    m_lampTop = top;
    m_lampLow = low;
    if (changed && !snap)
        update();
    if (m_spillTimer)
        m_spillTimer->setInterval(m_lampTopVis > 0 && m_lampTopVis < 1 ? FadeTickMs : top.power > 0 || low.power > 0 || lit ? LiveMs : IdleMs);
}

void StartWindow::startSpill()
{
    if (!m_spillTimer)
    {
        m_spillTimer = new QTimer(this);
        connect(m_spillTimer, &QTimer::timeout, this, [this] { spillTick(false); });
        connect(PlayerSpill::levelClock(), &QVariantAnimation::valueChanged, this, [this] {
            if (m_spillTimer->isActive()) // меню открыто: свет идёт за ползунком по кадрам
                spillTick(false);
        });
    }
    spillTick(true);
    m_spillTimer->start();
}

void StartWindow::stopSpill()
{
    if (m_spillTimer)
        m_spillTimer->stop();
    m_spillClock.invalidate();
}

void StartWindow::paintSpill(QPainter& p)
{
    const Settings& s = Settings::get();
    const qreal power = PlayerSpill::shown(PlayerSpill::Spill);
    if (power <= 0)
        return;
    const qreal radius = s.shownEffect() == Settings::Effect::Acrylic ? Skin::glassRadius() : Theme::Radius;
    const qreal alpha = PlayerSpill::strength(power * 100, Theme::Light);
    static PlayerSpill::Cache top, low;
    PlayerSpill::paint(p, size(), radius, m_lampTop, alpha, Theme::Light, top);
    PlayerSpill::paint(p, size(), radius, m_lampLow, alpha, Theme::Light, low);
}

// Для снимков: STARTMENU_DEMO_SPILL="x,ширина" — остров плеера под меню
void StartWindow::demoSpill()
{
    const QStringList v = qEnvironmentVariable("STARTMENU_DEMO_SPILL").split(QLatin1Char(','));
    QColor a, b;
    if (v.size() != 2 || !m_media->light(a, b))
        return;
    if (m_panelMode)
        m_lampTop = {QRectF(PlayerWindow::geometryAbove(QRect(QPoint(0, 0), size()))), a, b, 0.93};
    m_lampLow = {QRectF(v[0].toInt(), height() + 10, v[1].toInt(), 44), a, b, 0.93};
}
