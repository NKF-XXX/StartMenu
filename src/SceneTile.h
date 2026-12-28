#pragma once
#include <QColor>
#include <QList>
#include <QPixmap>
#include <QRect>
#include <QRectF>
#include <functional>

#include "Config.h"

class QPainter;

// Плитка сцены: схема экрана, каждое окно — мягкая «подушка» в цвет своей программы (вид: design/scene-mock/soft.png, вариант 3).
namespace SceneTile
{
    struct Tone                    // цвет в OKLCH: светлота 0…1, насыщенность, тон в градусах
    {
        qreal l = 0, c = 0, h = 0;
        bool neutral = true;       // чёрный, белый или серый значок
    };
    Tone toneOf(const QImage& icon);              // цвет значка; у разноцветных решает середина (Chrome — синий, а не красный)
    QColor toColor(const Tone& t);
    // Светлота подушек: похожие соседи расходятся на шаг. rects — места окон, tones — цвета их значков
    QList<Tone> fills(const QList<QRectF>& rects, const QList<Tone>& tones, bool light);
    // Самый удобный для значка видимый кусок окна; over — окна поверх него. Пусто — окно закрыто целиком
    QRectF visiblePart(const QRectF& r, const QList<QRectF>& over);

    using Icon = std::function<QPixmap(const Item&, int)>;   // пусто — значок ещё грузится
    // Рисует содержимое поверх готовой подложки стиля. false — плитка мала, нужны обычные значки
    bool paint(QPainter& p, const Item& scene, const QRect& r, bool label, qreal dpr, const Icon& icon);
}
