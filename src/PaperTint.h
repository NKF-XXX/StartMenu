#pragma once
// Оттенок обоев для стиля Fluent: один цвет на меню, виджеты и панель.
#include <QColor>
#include <QImage>
#include <QRect>

namespace PaperTint
{
    // Главный оттенок картинки; недействительный цвет — картинка серая или пустая
    QColor pick(const QImage& img);
    // Оттенок нынешних обоев. Картинка читается только когда обои сменились
    QColor seed();
    // Яркость светлых мест внизу обоев, где стоят панель и меню, 0…255; -1 — не узнали
    int glare();
    // Средний цвет обоев под куском экрана (обои «заполнением» или «растянуть»); недействительный — не узнали
    QColor under(const QRect& part, const QRect& screen);
    // Обои сменились после последнего seed()
    bool changed();
    // Цвета из оттенка: фон окон и акцент
    QColor panel(const QColor& seed, bool light);
    QColor accent(const QColor& seed, bool light);
}
