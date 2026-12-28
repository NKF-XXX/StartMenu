#pragma once
#include <QColor>
#include <QImage>
#include <QRectF>
#include <QStringList>

class QPainter;
class QVariantAnimation;

// Отсвет плееров на меню: свет цветов обложки падает на меню от большого плеера над ним и от острова плеера на панели.
// Панель — другой процесс: место острова на экране, цвета и силу она кладёт в общую память, меню читает их, пока открыто.
namespace PlayerSpill
{
    struct Source
    {
        QRect rect;      // физические координаты экрана
        QColor a, b;
        float power = 0; // 0…1: проявление и медленное дыхание
        quintptr window = 0; // окно панели: закрылось — света нет
    };
    void publish(const Source& s, const wchar_t* name = nullptr); // пишет, только если что-то изменилось
    bool read(Source& s, const wchar_t* name = nullptr);

    // Источник света в координатах меню
    struct Lamp
    {
        QRectF rect;
        QColor a, b;
        qreal power = 0;
        bool operator==(const Lamp& o) const = default;
    };
    // Экран → меню: menu — физический прямоугольник меню, dpr — его масштаб
    QRectF toMenu(const QRect& screen, const QRect& menu, qreal dpr);
    bool colorless(const QColor& c);        // почти серый: насыщенность HSL у светлых серых обманчива
    // Сила света на экране: плавно идёт к значению из настроек (ползунок, другой процесс), 0…1. Выключено — 0
    enum Level { Glow, Spill, Ambient };
    qreal shown(Level l);
    QVariantAnimation* levelClock(); // тикает по кадрам монитора, пока сила меняется: valueChanged → перерисоваться

    qreal strength(qreal level, bool light);  // наибольшая прозрачность по ползунку 10…100
    // Картинка света кэшируется: пока место и цвета те же, меняется только прозрачность
    struct Cache
    {
        QString key;
        QImage image;
    };
    void paint(QPainter& p, const QSizeF& menu, qreal radius, const Lamp& lamp, qreal alpha, bool light, Cache& cache);

    QStringList selfTest();
}
