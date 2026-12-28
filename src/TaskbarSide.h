#pragma once
#include <QPainter>
#include <QRect>
#include <QTransform>

// Панель столбиком у левого или правого края экрана. Вся панель считает в «лежачих» координатах: x — вдоль панели, y — поперёк,
// нижняя кромка — край экрана. Начало (x = 0, там «Пуск») — у нижнего края экрана, дальше снизу вверх. Здесь — перевод в настоящие координаты окна и обратно. Процесс один, поток один
namespace TaskbarSide
{
    inline int where = 0;      // 0 — панель лежит, 1 — столбиком слева, 2 — справа
    inline int islandH = 44;   // остров поперёк панели
    inline int barH = 50;      // окно панели поперёк
    inline int length = 0;     // длина столбика: высота окна панели
    inline bool standing = false; // painter сейчас в настоящих координатах (внутри Upright)

    inline bool on() { return where != 0; }
    inline void set(int w)
    {
        where = w;
        islandH = w ? 60 : 44;
        barH = w ? 66 : 50;
    }

    // Лежачие → настоящие
    inline QTransform axis() { return where == 1 ? QTransform(0, -1, -1, 0, barH, length) : where == 2 ? QTransform(0, -1, 1, 0, 0, length) : QTransform(); }
    inline QPointF real(const QPointF& p) { return where == 1 ? QPointF(barH - p.y(), length - p.x()) : where == 2 ? QPointF(p.y(), length - p.x()) : p; }
    inline QPoint real(const QPoint& p) { return where == 1 ? QPoint(barH - 1 - p.y(), length - 1 - p.x()) : where == 2 ? QPoint(p.y(), length - 1 - p.x()) : p; }
    inline QRect real(const QRect& r)
    {
        if (!where || r.isNull())
            return r;
        return QRect(where == 1 ? barH - r.y() - r.height() : r.y(), length - r.x() - r.width(), r.height(), r.width());
    }
    inline QRectF real(const QRectF& r)
    {
        if (!where)
            return r;
        return QRectF(where == 1 ? barH - r.y() - r.height() : r.y(), length - r.x() - r.width(), r.height(), r.width());
    }
    // Настоящие → лежачие
    inline QPoint flat(const QPoint& p) { return where == 1 ? QPoint(length - 1 - p.y(), barH - 1 - p.x()) : where == 2 ? QPoint(length - 1 - p.y(), p.x()) : p; }
    inline QPointF flat(const QPointF& p) { return where == 1 ? QPointF(length - p.y(), barH - p.x()) : where == 2 ? QPointF(length - p.y(), p.x()) : p; }
    inline QRect flat(const QRect& r)
    {
        if (!where || r.isNull())
            return r;
        return QRect(length - r.y() - r.height(), where == 1 ? barH - r.x() - r.width() : r.x(), r.height(), r.width());
    }

    inline QRectF flat(const QRectF& r)
    {
        if (!where)
            return r;
        return QRectF(length - r.y() - r.height(), where == 1 ? barH - r.x() - r.width() : r.x(), r.height(), r.width());
    }

    // Внутри одной ячейки порядок — сверху вниз (значок, под ним кнопки): переворачиваем место части в лежачей ячейке
    inline QRectF within(const QRectF& cell, const QRectF& part) { return where ? QRectF(cell.left() + cell.right() - part.right(), part.top(), part.width(), part.height()) : part; }

    // Содержимое — прямо: внутри painter снова в настоящих координатах. Лежачей панели и вложенному вызову не мешает
    class Upright
    {
    public:
        explicit Upright(QPainter& p) : m_p(p), m_on(on() && !standing)
        {
            if (!m_on)
                return;
            m_p.save();
            m_p.setTransform(axis().inverted(), true);
            standing = true;
        }
        ~Upright()
        {
            if (!m_on)
                return;
            standing = false;
            m_p.restore();
        }
        QRectF rect(const QRectF& r) const { return m_on ? real(r) : r; }
        QPointF point(const QPointF& p) const { return m_on ? real(p) : p; }
        Upright(const Upright&) = delete;
        Upright& operator=(const Upright&) = delete;

    private:
        QPainter& m_p;
        bool m_on;
    };

    // На время жизни панель «лежит»: образцы элементов в каталоге
    class Flat
    {
    public:
        Flat() : m_was(where) { set(0); }
        ~Flat() { set(m_was); }
        Flat(const Flat&) = delete;
        Flat& operator=(const Flat&) = delete;

    private:
        int m_was;
    };
}
