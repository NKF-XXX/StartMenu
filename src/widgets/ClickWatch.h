#pragma once
#include <QApplication>
#include <QMouseEvent>
#include <QStyleHints>
#include <QTimer>
#include <functional>
#include <utility>

#include "WidgetBase.h"

// Клик по содержимому виджета, не спутанный с перетаскиванием. Отпускание ловим на уровне приложения: у виджета внутри меню
// нажатие уходит рабочей области (там перетаскивают плитки), и своего отпускания он не получает.
// Зовут press() из mousePressEvent ДО или вместо обычной обработки; само событие не трогается.
class ClickWatch : public QObject
{
public:
    ClickWatch(WidgetBase* w, std::function<void(QPoint)> fn) : QObject(w), m_w(w), m_fn(std::move(fn))
    {
        m_delay.setSingleShot(true);
        connect(&m_delay, &QTimer::timeout, this, [this] {
            if (!m_w->isFolded())
                m_fn(m_local);
        });
    }

    void press(const QMouseEvent* e)
    {
        if (e->type() == QEvent::MouseButtonDblClick)
        {
            m_delay.stop();   // двойной клик по заголовку — это сворачивание
            return;
        }
        const QPoint at = e->globalPosition().toPoint();
        if (e->button() != Qt::LeftButton || m_w->isFolded() || FloatingPanel::isToggleEcho(at))
            return;
        m_at = at;
        m_local = e->position().toPoint();
        qApp->installEventFilter(this);
    }

    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() != QEvent::MouseButtonRelease || !o->isWidgetType() || static_cast<QMouseEvent*>(e)->button() != Qt::LeftButton)
            return false;
        qApp->removeEventFilter(this);
        const QPoint at = static_cast<QMouseEvent*>(e)->globalPosition().toPoint();
        if (!moved(m_at, at) && !m_w->isDragging() && !m_w->isFolded() && m_w->rect().contains(m_w->mapFromGlobal(at)))
        {
            if (!m_w->isDocked() && m_w->foldHeader().contains(m_local))
                return false;   // заголовок сворачивает — больше ничего
            // В заголовке свободного виджета двойной клик сворачивает — ждём, не придёт ли второй
            if (!m_w->isDocked() && m_local.y() < FloatingPanel::HeaderZone)
                m_delay.start(QGuiApplication::styleHints()->mouseDoubleClickInterval());
            else
                QTimer::singleShot(0, this, [this] { m_fn(m_local); });
        }
        return false;
    }

    static bool moved(const QPoint& from, const QPoint& to) { return (to - from).manhattanLength() >= QApplication::startDragDistance(); }

private:
    WidgetBase* m_w;
    std::function<void(QPoint)> m_fn;
    QTimer m_delay;
    QPoint m_at, m_local;
};

// Пока открыто поле ввода: нажатие где угодно мимо него — повод его закрыть (сам клик идёт дальше)
class OutsideWatch : public QObject
{
public:
    OutsideWatch(QWidget* field, std::function<void()> fn) : QObject(field), m_field(field), m_fn(std::move(fn)) { qApp->installEventFilter(this); }

    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::MouseButtonPress && o->isWidgetType() && o != m_field)
            m_fn();
        return false;
    }

private:
    QWidget* m_field;
    std::function<void()> m_fn;
};
