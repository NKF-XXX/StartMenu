#include "SoundPopup.h"
#include "MixerView.h"
#include "Shell.h"
#include "Theme.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QScreen>

SoundPopup::SoundPopup(QWidget* parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    m_view = new MixerView(this);
    m_view->setFocusPolicy(Qt::StrongFocus); // клавиши (громкость, Esc) обрабатывает сам микшер
    setFocusProxy(m_view);
    setFixedSize(m_view->size());
    connect(m_view, &MixerView::sizeChanged, this, [this] {
        setFixedSize(m_view->size());
        if (isVisible())
            place(); // список приложений вырос — не даём окну вылезти за экран
    });
    connect(m_view, &MixerView::closeRequested, this, &QWidget::close);
}

void SoundPopup::popupAt(const QPoint& globalTopLeft)
{
    m_pos = globalTopLeft;
    place();
    show();
    setFocus();
}

void SoundPopup::place()
{
    QPoint pos = m_pos;
    if (QScreen* s = QGuiApplication::screenAt(m_pos))
    {
        const QRect a = s->availableGeometry();
        pos.setY(qMin(pos.y(), a.bottom() - height() - 8));
        pos.setX(qMin(pos.x(), a.right() - width() - 8));
    }
    move(pos);
}

void SoundPopup::showEvent(QShowEvent* e)
{
    WinShell::setAcrylic(this, true, Theme::Rgba::from(Theme::MenuBg.color(), 170).color());
    WinShell::setRoundCorners(this, true);
    QWidget::showEvent(e);
}

void SoundPopup::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    emit closed();
}

void SoundPopup::mousePressEvent(QMouseEvent* e)
{
    // Всплывающее окно получает и клики мимо него — по ним закрываемся
    if (!rect().contains(e->position().toPoint()))
        close();
}
