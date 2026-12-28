#pragma once
#include <QList>
#include <windows.h>

// Матовое стекло под панелью. DwmEnableBlurBehindWindow с Windows 8 не размывает, а «акцент» заливает прямоугольник окна
// целиком (регион его не обрезает). Поэтому под каждой полосой или плашкой лежит своё пустое окно ровно её размера.
class TaskbarGlass
{
public:
    struct Piece
    {
        RECT r = {};        // в координатах окна панели, физические px
        bool round = false; // углы скругляет DWM
        bool operator==(const Piece& o) const { return EqualRect(&r, &o.r) && round == o.round; }
    };
    ~TaskbarGlass();
    void sync(HWND panel, const QList<Piece>& pieces); // пусто — убрать стекло
    void follow(HWND panel);                           // панель сдвинули или подняли: стёкла снова ровно под ней
    bool on() const { return !m_pieces.isEmpty(); }

private:
    struct Wnd
    {
        HWND h = nullptr;
        int round = -1;
    };
    void hideFrom(qsizetype n);
    QList<Wnd> m_wnds; // лишние не удаляем, а прячем
    QList<Piece> m_pieces;
};
