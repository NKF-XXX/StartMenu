#pragma once
#include "Theme.h"
#include <QImage>
#include <QRect>

class QPainter;
class QWidget;

// Фон меню «Пуск» для любого окна панели: окошки, меню правого щелчка, превью окон, список сессий.
// Поля под тень у такого окна нет: угол окна — это угол самой плашки.
class MenuPane
{
public:
    void grab(const QRect& at);                         // снять экран до показа (at — глобальные логические px); при живых обоях не нужно
    static void blur(QWidget* w);                       // стекло Windows и углы; звать при показе и смене размера
    // at — где окно стоит на экране без сдвига анимации: фон под ним не едет
    void paint(QPainter& p, const QRect& rect, const QRect& at);
    const QImage& back(const QRect& at);

    // Мелкий серый текст на прозрачном фоне ярче. На время жизни, только внутри отрисовки
    class BrightText
    {
    public:
        explicit BrightText(bool on);
        ~BrightText();
        BrightText(const BrightText&) = delete;
        BrightText& operator=(const BrightText&) = delete;

    private:
        Theme::Rgba m_sub;
        bool m_was, m_on;
    };

private:
    QImage m_shot, m_back;   // экран до показа и готовая подложка под нынешним местом
    QRect m_for;
};
