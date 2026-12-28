#include "StartWindowGhost.h"
#include "Settings.h"

#include <QPainter>
#include <QVariantAnimation>

#include "Glide.h"

MenuGhost::MenuGhost()
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint
                           | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_QuitOnClose, false);
    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(Ms);
    m_anim->setStartValue(0.0);
    m_anim->setEndValue(1.0);
    m_anim->setEasingCurve(MenuEase::out());
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        if (!isVisible())
            return;
        const double k = v.toDouble();
        setWindowOpacity(m_start * (1.0 - k));
        move(m_from + Settings::get().panelOut() * qRound(Sink * k));
        update();   // у прозрачного окна новая прозрачность применяется при перерисовке
    });
    connect(m_anim, &QVariantAnimation::finished, this, [this] { dismiss(); });
}

void MenuGhost::leave(const QPixmap& shot, const QPoint& topLeft, qreal opacity)
{
    m_anim->stop();
    m_shot = shot;
    m_from = topLeft;
    m_start = opacity;
    setGeometry(QRect(topLeft, shot.deviceIndependentSize().toSize()));
    setWindowOpacity(opacity);
    show();
    raise();
    repaint();   // картинка должна быть на экране раньше, чем спрячется меню
    m_anim->start();
}

void MenuGhost::dismiss()
{
    m_anim->stop();
    hide();
    m_shot = {};
}

void MenuGhost::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.drawPixmap(0, 0, m_shot);
}
