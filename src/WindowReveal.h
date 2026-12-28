#pragma once
#include <QRect>
#include <QList>
#include <functional>

// Клик по значку должен закончиться видимым окном. Windows отвечает «готово», даже когда окно за краем экрана или
// ничего не нарисовало, поэтому панель через мгновение сама смотрит, что вышло: чинит, что может, и пишет в menu.log.
namespace WindowReveal
{
    enum class Trouble { None, Gone, Hung, Minimized, Hidden, OffScreen, NotFront };

    struct State
    {
        bool exists = true, hung = false, minimized = false, visible = true, cloaked = false, front = true;
        QRect rect;               // место окна, физические точки
        QList<QRect> screens;     // все экраны целиком
    };

    Trouble judge(const State& s);
    bool onScreen(const QRect& win, const QList<QRect>& screens);  // видно ли достаточно, чтобы заметить и ухватить
    QRect placeInside(const QRect& win, const QRect& work);        // то же окно, целиком в рабочей области

    void watch(quintptr hwnd);   // после вывода вперёд; новый клик отменяет прежнюю проверку
    void cancel();               // окно свернули нарочно: проверять нечего

    void selfTest(const std::function<void(bool, const char*)>& check);
}
