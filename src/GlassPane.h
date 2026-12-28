#pragma once
#include <QImage>
#include <QRect>

class QPainter;

// Пластина «Стекла» для всплывающего окна или меню: экран под ним снимается один раз, перед показом.
class GlassPane
{
public:
    // rect — где встанет окно (без тени), глобальные логические px; above — запас сверху, если окно может вырасти
    void grab(const QRect& rect, int above = 0);
    bool isNull() const { return m_sharp.isNull(); }
    const QImage& face(const QRect& rect, qreal radius); // готовая картинка; то же место — без пересчёта
    static void paint(QPainter& p, const QRectF& r, qreal radius, const QImage& face);

private:
    QImage m_sharp, m_frost, m_face;
    QRect m_shot, m_for;
};
