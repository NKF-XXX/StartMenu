#pragma once
#include <QHash>
#include <QPointF>
#include <QSet>
#include <functional>
#include <utility>

#include "Glide.h"
#include "Theme.h"

// Плавная подсветка набора элементов (кнопки, строки, вкладки): выбранный загорается, прежние тем временем догасают.
// Счёт по прошедшему времени, а не по тикам; в покое такт остановлен, перерисовываются только изменившиеся элементы.
class HoverFade
{
public:
    static constexpr int None = -1;
    // Нажатие кнопок: как у плиток
    static constexpr double PressInMs = 80, PressOutMs = 180;
    static qreal pressScale(qreal level) { return 1.0 - 0.06 * level; }

    // latch — начавшийся подъём доходит до конца, даже если отпустили раньше (быстрый клик)
    HoverFade(QObject* owner, std::function<void(int)> repaint, double inMs = 100, double outMs = 160, bool latch = false)
        : m_repaint(std::move(repaint)), m_in(inMs), m_out(outMs), m_latch(latch),
          m_ticker(owner, [this](double ms) { return step(ms); })
    {
    }

    void setTimes(double inMs, double outMs) { m_in = qMax(1.0, inMs); m_out = qMax(1.0, outMs); }
    qreal at(int key) const { return m_level.value(key, 0.0); }
    bool moving() const { return m_ticker.active(); }

    void set(int key)
    {
        if (key == m_hot)
            return;
        const int prev = m_hot;
        m_hot = key;
        if (!Theme::motion())
        {
            drop();
            if (key != None)
            {
                m_level.insert(key, 1.0);
                m_repaint(key);
            }
            return;
        }
        if (m_latch && m_level.contains(prev) && at(prev) < 1.0)
            m_latched.insert(prev);
        if (key != None && !m_level.contains(key))
            m_level.insert(key, 0.0);
        if (!m_level.isEmpty())
            m_ticker.kick();
    }

    // Сразу в ноль: окно скрыли или элементы сменились
    void clear()
    {
        m_hot = None;
        drop();
    }

    bool step(double ms)
    {
        bool more = false;
        QList<int> changed;
        for (auto it = m_level.begin(); it != m_level.end();)
        {
            const int key = it.key();
            const bool up = key == m_hot || m_latched.contains(key);
            const qreal v = qBound(0.0, it.value() + (up ? ms / m_in : -ms / m_out), 1.0);
            if (v != it.value())
                changed.append(key);
            it.value() = v;
            if (v >= 1.0)
                m_latched.remove(key);
            if (!up && v <= 0.0)
            {
                it = m_level.erase(it);
                continue;
            }
            more |= key != m_hot || v < 1.0;
            ++it;
        }
        for (int key : std::as_const(changed))
            m_repaint(key);
        return more;
    }

private:
    void drop()
    {
        const QList<int> was = m_level.keys();
        m_level.clear();
        m_latched.clear();
        m_ticker.stop();
        for (int key : was)
            m_repaint(key);
    }

    std::function<void(int)> m_repaint;
    double m_in, m_out;
    bool m_latch;
    int m_hot = None;
    QHash<int, qreal> m_level;
    QSet<int> m_latched;
    FrameTicker m_ticker;
};
