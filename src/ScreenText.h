#pragma once
#include <QImage>
#include <QList>
#include <QRect>
#include <QString>
#include <QStringList>

// «Текст с экрана»: затемнённый снимок экрана под курсором, человек тянет прямоугольник, текст распознаёт встроенный
// Windows.Media.Ocr и кладёт в буфер. Отдельный процесс StartMenu.exe --screen-text. Снимок живёт только в памяти:
// не сохраняется и никуда не отправляется.
namespace ScreenText
{
    int run();                       // QApplication уже создан, настройки и язык загружены; вернётся, когда всё закрыто

    struct Result
    {
        bool engine = false;         // есть ли в Windows язык для распознавания
        QString text;
        QString language;            // язык распознавания («ru», «en-US»)
    };
    Result recognize(const QImage& crop); // долго: звать не из потока окна

    // Чистые части — проверяются в selfTest
    QString joinLines(const QList<QStringList>& lines);                         // слова строк → текст
    QRect toPixels(const QRectF& selection, qreal scale, const QSize& image);    // рамка окна → пиксели снимка
    qreal upscale(const QSize& crop, int limit);                                // во сколько раз увеличить перед распознаванием

    bool shot(const QString& path);  // снимок вида (выдуманный фон, рамка и плашка) — для проверки глазами
    QStringList selfTest();
}
