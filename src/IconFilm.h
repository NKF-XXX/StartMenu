#pragma once
#include <QHash>
#include <QImage>
#include <QList>
#include <QPixmap>
#include <QRegion>
#include <QTimer>

class QWidget;

// Живой значок: гифка, разобранная на кадры. Лежит рядом с обычным своим значком — «<имя>-film.png»: кадры столбиком,
// длительности — в подписи PNG. Обычный значок остаётся первым кадром: его показывают список, поиск и всё остальное.
namespace IconFilm
{
    enum Play { Always, Hover, Never };   // Settings::iconFilmMenu, iconFilmPanel

    struct Film
    {
        QList<QPixmap> frames;
        QList<int> ends;    // конец каждого кадра от начала, мс
        int at(qint64 ms) const;       // какой кадр показывать
        int left(qint64 ms) const;     // сколько ему ещё стоять
    };

    constexpr int Cell = 128;      // сторона кадра в файле
    constexpr int MaxFrames = 120, MaxMs = 10000, StepMs = 50;

    QImage pack(const QList<QImage>& frames, const QList<int>& delays);   // столбик с подписью
    QList<int> delaysOf(const QImage& strip);
    QString fileOf(const QString& still);                      // где лежит фильм этого значка
    const Film* film(const QString& still, int px);           // nullptr — значок обычный
    void forget();                                             // значок сменили

    Play effective(int wish);  // с учётом «Без анимации» и батареи
    bool away();               // экран заблокирован или погашен заставкой
}

// Проигрыватель одного окна. Кадр меняется, только пока значок рисуется: окно спрятали — такт встаёт сам
class FilmPlayer
{
public:
    explicit FilmPlayer(QWidget* w);
    // Что рисовать вместо значка still; пусто — фильма нет, рисовать как обычно. area — что перерисовать к следующему кадру
    QPixmap frame(const QString& still, int px, int wish, bool over, const QRect& area, bool hold = false);

private:
    void tick();

    QWidget* m_w;
    QTimer m_timer;
    QRegion m_areas;
    QHash<QString, qint64> m_over;     // «Под курсором»: с какой минуты играет
};
