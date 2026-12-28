#include "DropWindow.h"
#include "Theme.h"
#include "WaitLogic.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <algorithm>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
    constexpr int Ghost = 34; // на столько мс отстаёт каждая бледная копия

    // Капля и три бледные копии позади — как paintDrop панели (TaskbarWait.cpp). at(шаг) — форма шаг·34 мс назад
    void paintDrop(QPainter& p, const std::function<PanelWait::Drop(int)>& at, const QColor& fill, qreal dense, qreal radius, bool flying)
    {
        for (int ghost = 3; ghost >= 0; --ghost)
        {
            const PanelWait::Drop d = at(ghost);
            if (d.alpha <= 0.004 || (ghost > 0 && (d.tail <= 0 || !flying)))
                continue;
            p.save();
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.setOpacity(qMin(1.0, d.alpha * dense) * (ghost == 0 ? 1 : 0.26 / ghost));
            p.translate(d.c);
            if (ghost > 0)
                p.scale(1 - 0.16 * ghost, 1 - 0.16 * ghost);
            if (d.tail <= 0)
            {
                const qreal rad = qMin(d.h / 2, radius);
                p.drawRoundedRect(QRectF(-d.w / 2, -d.h / 2, d.w, d.h), rad, rad);
            }
            else
            {
                // Голова впереди, хвост сходит на нет
                p.rotate(d.angle);
                const qreal a = d.h / 2, head = d.w / 2 - a, end = -d.w / 2, k = a * 0.5523;
                QPainterPath path(QPointF(head, -a));
                path.cubicTo(head + k, -a, head + a, -k, head + a, 0);
                path.cubicTo(head + a, k, head + k, a, head, a);
                path.cubicTo(head - qMax(k, d.w * 0.35), a, end, k * (1 - d.tail), end, 0);
                path.cubicTo(end, -k * (1 - d.tail), head - qMax(k, d.w * 0.35), -a, head, -a);
                p.drawPath(path);
            }
            p.restore();
        }
    }
}

void DropWindow::fly(const QRect& from, std::function<QPoint()> to, const QColor& color, int fold, int ms, std::function<void()> landed)
{
    if (!Theme::motion() || from.isEmpty() || !to || ms <= fold)
    {
        if (landed)
            landed();
        return;
    }
    auto* w = new DropWindow(from, std::move(to), color, fold, ms, std::move(landed));
    w->aim();
    w->show();
    SetWindowPos(reinterpret_cast<HWND>(w->winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); // выше панели
}

namespace
{
    class PictureWindow : public QWidget
    {
    public:
        PictureWindow(std::function<QRectF()> rect, std::function<QPixmap()> pic, int ms)
            : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput
                                   | Qt::WindowDoesNotAcceptFocus)
            , m_rect(std::move(rect))
            , m_pic(std::move(pic))
        {
            setAttribute(Qt::WA_TranslucentBackground);
            setAttribute(Qt::WA_ShowWithoutActivating);
            setAttribute(Qt::WA_TransparentForMouseEvents);
            setAttribute(Qt::WA_DeleteOnClose);
            setAttribute(Qt::WA_QuitOnClose, false);
            setGeometry(m_rect().toAlignedRect().adjusted(-40, -8, 40, 48));
            const QScreen* scr = QGuiApplication::screenAt(geometry().center());
            m_timer.setTimerType(Qt::PreciseTimer);
            connect(&m_timer, &QTimer::timeout, this, [this, ms] {
                if (m_age.elapsed() >= ms)
                {
                    m_timer.stop();
                    close();
                    return;
                }
                if (const QRect r = m_rect().toAlignedRect(); !r.isEmpty() && !geometry().contains(r))
                    setGeometry(geometry().united(r.adjusted(-8, -8, 8, 8)));
                update();
            });
            m_age.start();
            m_timer.start(std::clamp(static_cast<int>(1000 / std::max<qreal>(scr ? scr->refreshRate() : 60, 30)), 4, 16));
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            const QRectF r = m_rect().translated(-geometry().topLeft());
            const QPixmap pm = m_pic();
            if (r.isEmpty() || pm.isNull())
                return;
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            QPainterPath clip;
            clip.addRoundedRect(r, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
            p.setClipPath(clip);
            p.drawPixmap(r, pm, QRectF(pm.rect()));
        }

    private:
        std::function<QRectF()> m_rect;
        std::function<QPixmap()> m_pic;
        QElapsedTimer m_age;
        QTimer m_timer;
    };
}

void DropWindow::picture(std::function<QRectF()> rect, std::function<QPixmap()> pic, int ms)
{
    if (!Theme::motion() || !rect || !pic || rect().isEmpty())
        return;
    auto* w = new PictureWindow(std::move(rect), std::move(pic), ms);
    w->show();
    SetWindowPos(reinterpret_cast<HWND>(w->winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

QRect DropWindow::area(const QRect& from, const QPoint& to)
{
    const QRect goal = to.isNull() ? from : QRect(to, QSize(1, 1));
    return from.united(goal).adjusted(-32, -32 - Arc, 32, 32); // поля под хвост и дугу
}

DropWindow::DropWindow(const QRect& from, std::function<QPoint()> to, const QColor& color, int fold, int ms, std::function<void()> landed)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput
                           | Qt::WindowDoesNotAcceptFocus)
    , m_from(from)
    , m_to(std::move(to))
    , m_landed(std::move(landed))
    , m_color(color)
    , m_fold(fold)
    , m_ms(ms)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_QuitOnClose, false);
    setGeometry(area(from, {}));
    const QScreen* scr = QGuiApplication::screenAt(from.center());
    const qreal hz = scr ? scr->refreshRate() : 60;
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    m_age.start();
    m_timer.start(std::clamp(static_cast<int>(1000 / std::max<qreal>(hz, 30)), 4, 16));
}

void DropWindow::aim()
{
    if (m_lost >= 0)
        return;
    const QPoint to = m_to();
    if (to.isNull())
    {
        if (!m_aim.isNull() || m_age.elapsed() >= m_fold)
            m_lost = m_age.elapsed();
        return;
    }
    m_aim = to;
    if (const QRect need = area(m_from, to); !geometry().contains(need))
        setGeometry(geometry().united(need));
}

void DropWindow::tick()
{
    aim();
    const qint64 t = m_age.elapsed();
    if (m_lost >= 0)
    {
        if (t - m_lost >= FadeMs)
        {
            m_timer.stop();
            close();
            return;
        }
        setWindowOpacity(1 - qreal(t - m_lost) / FadeMs);
    }
    else if (t >= m_ms)
    {
        if (const auto landed = std::exchange(m_landed, {}))
            landed();
        if (t >= m_ms + 3 * Ghost) // копии догоняют каплю
        {
            m_timer.stop();
            close();
            return;
        }
    }
    update();
}

void DropWindow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF from(m_from.translated(-geometry().topLeft()));
    const QPointF to = m_aim.isNull() ? from.center() : QPointF(m_aim - geometry().topLeft());
    const qint64 t = m_age.elapsed();
    // Квадрат (кольцо циферблата) сворачивается кругом, поле ввода — скруглённой плашкой
    const qreal radius = qAbs(m_from.width() - m_from.height()) <= 2 ? m_from.height() / 2.0 : 8;
    paintDrop(p, [&](int ghost) { return PanelWait::drop(t - ghost * Ghost, from, to, false, Arc, m_fold, m_ms); }, m_color, 1.5, radius, t >= m_fold);
}
