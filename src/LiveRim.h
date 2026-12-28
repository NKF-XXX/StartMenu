#pragma once
#include <QImage>
#include <QObject>
#include <QRegion>

class QPainter;
class QRect;
class QWidget;

// Изгиб края «Жидкого стекла» на живых обоях. Середину окна размывает сама Windows, а кромка преломляет то, что под ней:
// отдельный поток до 30 раз в секунду берёт картинку экрана без наших окон (Magnification API) и пересчитывает только узкую полосу.
// Работает, пока окно на экране; картинка не изменилась — ничего не считается и не перерисовывается.
namespace LiveRim
{
    void watch(QWidget* window);                          // звать при показе и смене настроек; лишний раз — не страшно
    void paint(QPainter& p, const QRect& rect);           // кромка для окна, на котором рисуют; нет картинки — ничего
    bool wanted();                                        // «Жидкое стекло» и живые обои

    // Чистая часть: полоса шириной bezel по краю. src — картинка экрана, inner — окно внутри неё; остальное прозрачно
    struct Map
    {
        struct Px
        {
            qint32 at;                                    // точка результата
            float x[3], y[3];                             // откуда брать красный, зелёный, синий
            float clear;                                  // 0 — размытый фон, 1 — чёткий
            quint8 alpha;
        };
        QList<Px> px;
        QSize size;
    };
    Map makeMap(const QSize& size, const QPoint& origin, qreal dpr, float strength);
    QImage bend(const QImage& src, const Map& map);
    QStringList selfTest();
}
