#pragma once
#include <QAbstractAnimation>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <algorithm>
#include <cmath>
#include <functional>

// Покадровый такт: пока step(прошло мс) возвращает true. В меню его ведёт FrameClock — в такт монитору;
// когда ничего не движется, такт остановлен.
class FrameTicker : public QAbstractAnimation
{
public:
    FrameTicker(QObject* parent, std::function<bool(double)> step) : QAbstractAnimation(parent), m_step(std::move(step)) {}
    int duration() const override { return -1; }
    bool active() const { return state() == Running; }
    void kick()
    {
        if (active())
            return;
        m_clock.start();
        start();
    }

protected:
    void updateCurrentTime(int) override
    {
        const double ms = m_clock.nsecsElapsed() / 1e6;
        m_clock.restart();
        if (!m_step(ms))
            stop();
    }

private:
    std::function<bool(double)> m_step;
    QElapsedTimer m_clock;
};

// Мягкая прокрутка по одной оси: доезд по экспоненте, по прошедшему времени (а не по тикам)
struct Glide
{
    static constexpr double Tau = 75.0;   // мс
    double pos = 0;
    int target = 0;

    void jump(int x) { pos = target = x; }
    int at() const { return qRound(pos); }
    bool moving() const { return pos != target; }
    // Прибавить к цели (колесо): в обратную сторону — от того места, где сейчас
    void push(int delta, int max)
    {
        if ((target - pos) * delta < 0)
            target = at();
        target = std::clamp(target + delta, 0, max);
    }
    bool step(double ms)
    {
        pos += (target - pos) * (1.0 - std::exp(-ms / Tau));
        if (std::abs(target - pos) < 0.5)
            pos = target;
        return moving();
    }
};

// Кривые движения меню (как в макете design/motion-mock): отклик, переезд, уход
namespace MenuEase
{
    inline QEasingCurve bezier(double x1, double y1, double x2, double y2)
    {
        QEasingCurve c(QEasingCurve::BezierSpline);
        c.addCubicBezierSegment({x1, y1}, {x2, y2}, {1, 1});
        return c;
    }
    inline const QEasingCurve& react() { static const QEasingCurve c = bezier(0.2, 0, 0, 1); return c; }
    inline const QEasingCurve& move() { static const QEasingCurve c = bezier(0.3, 0, 0.15, 1); return c; }
    inline const QEasingCurve& out() { static const QEasingCurve c = bezier(0.3, 0, 1, 1); return c; }
}

// Переход числа за ms по кривой. go() посреди движения продолжает с того места, где сейчас
struct Tween
{
    double from = 0, to = 0;
    int ms = 0;
    QElapsedTimer clock;

    bool running() const { return ms > 0 && clock.elapsed() < ms; }
    double value(const QEasingCurve& curve) const
    {
        return running() ? from + (to - from) * curve.valueForProgress(double(clock.elapsed()) / ms) : to;
    }
    void set(double v)
    {
        from = to = v;
        ms = 0;
    }
    void go(double target, int duration, const QEasingCurve& curve)
    {
        from = value(curve);
        to = target;
        ms = duration;
        clock.start();
    }
};
