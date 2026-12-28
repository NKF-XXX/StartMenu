#pragma once
#include <QColor>
#include <QElapsedTimer>
#include <QRect>
#include <QPixmap>
#include <QTimer>
#include <QWidget>
#include <functional>

// Капля поверх экрана: из прямоугольника одного окна летит в другое. Прозрачное окно без фокуса, мышь проходит насквозь,
// размером только с путь полёта; живёт один полёт и само удаляется. Только показ: данные от него не зависят
class DropWindow : public QWidget
{
public:
    static constexpr int Arc = 16, FadeMs = 120;

    // from — откуда (глобально). to — куда (глобально), спрашивается каждый кадр; пустая точка — цель пропала: капля гаснет,
    // landed не зовётся. Пока капля сворачивается, цели может ещё не быть. Анимации выключены — landed сразу, без окна
    static void fly(const QRect& from, std::function<QPoint()> to, const QColor& color, int fold, int ms, std::function<void()> landed);
    // Картинка сама знает своё место каждый кадр: rect (глобально) и pic спрашиваются до конца ms; пустой rect — не рисуем
    static void picture(std::function<QRectF()> rect, std::function<QPixmap()> pic, int ms);
    static QRect area(const QRect& from, const QPoint& to); // окно под весь путь (глобально)

protected:
    void paintEvent(QPaintEvent*) override;

private:
    DropWindow(const QRect& from, std::function<QPoint()> to, const QColor& color, int fold, int ms, std::function<void()> landed);
    void tick();
    void aim(); // спросить цель; окно растёт, если путь вышел за него

    QRect m_from;
    std::function<QPoint()> m_to;
    std::function<void()> m_landed;
    QColor m_color;
    QPoint m_aim;          // пустая — цели ещё не было
    int m_fold, m_ms;
    qint64 m_lost = -1;    // когда цель пропала
    QElapsedTimer m_age;
    QTimer m_timer;
};
