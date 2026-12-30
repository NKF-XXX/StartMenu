#pragma once
#include <QElapsedTimer>
#include <QFont>
#include <QPainterPath>
#include <QWidget>
#include <functional>
#include <vector>

#include "Glide.h"
#include "Lyrics.h"

// Панелька с текстом песни над островком музыки. Движение — пружины, как в эскизе design/lyrics: вырастает из островка и уходит
// в него, следующая строка сама вырастает в текущую, свет идёт по словам, в такт подскакивает слово, которое поют.
// Мышь проходит насквозь: панелька ничего под собой не загораживает.
class LyricsPane : public QWidget
{
public:
    static constexpr int SyncMs = 250;  // как часто звать sync
    explicit LyricsPane(QWidget* bar);

    struct Now
    {
        bool open = false;            // можно ли показывать (музыка видна, нет игры, не открыто окошко)
        bool playing = false;
        qint64 pos = 0;               // мс от начала трека, сдвиг уже учтён
        QRect music;                  // островок музыки на экране
        QRect bar;                    // полоса панели на экране
        bool below = false;           // панель сверху экрана — панелька под ней
        bool wholeLine = false;       // светится вся строка, а не слово
        bool animate = true;
    };
    std::function<double()> level;    // громкость 0…1; меньше 0 — неизвестно

    void setTextFont(QFont f);        // шрифт панели; размер свой
    void setTrack(const QString& title, const QString& artist, bool intro); // intro — коротко показать название
    void setLines(const QList<Lyrics::Line>& lines);
    void setNote(const QString& note); // вместо исполнителя под названием
    void sync(const Now& now);
    static QStringList selfTest();
    void vanish();                    // сразу, без движения
    QImage shot(const Now& now, int ms, qreal dpr); // снимок: прожить столько мс от этого состояния

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    // x идёт к to; k — жёсткость, c — торможение: чем меньше, тем больше качается
    struct Spring
    {
        double x = 0, k = 200, c = 20, v = 0, to = 0;
        Spring(double at, double stiff, double damp) : x(at), k(stiff), c(damp), to(at) {}
        void step(double dt, bool animate);
        bool rest() const;
    };
    struct WordView
    {
        QPainterPath path;            // вокруг своей середины; пусто — точка проигрыша
        double w = 0;
        qint64 at = -1, till = -1;    // когда поют; -1 — просто текст
        bool rtl = false, placed = false;
        Spring x{0, 190, 21}, y{0, 190, 20}, s{0.72, 190, 21}, o{0, 150, 24}, hop{0, 380, 14}, lift{0, 160, 20}, bright{0, 160, 25};
        double wait = 0;              // мс до начала движения к цели
        double tx = 0, ty = 0, ts = 1, to = 0;
    };
    struct LineView
    {
        int key = 0;
        bool leaving = false;
        double life = 0;              // мс с начала ухода
        std::vector<WordView> words;
    };
    struct Measure
    {
        double w = 0, h = 0;
        QList<QPointF> at;            // середины слов: x от середины строки, y от верха
    };
    struct Kick
    {
        double wait;
        int key;
        size_t word;
        double force;
    };

    static QList<Lyrics::Word> plain(const QString& text);
    Measure measure(const QList<Lyrics::Word>& words, double scale) const;
    LineView& view(int key, const QList<Lyrics::Word>& words, bool rtl);
    void place(LineView& l, const Measure& m, double top, double scale, bool now, double wait);
    int stateNow() const;             // какой ключ показывать: номер строки, Title или Hidden
    void lay(int key);
    double position() const;
    void beat(double ms);
    bool step(double ms);
    void advance(double ms);
    void moveWindow();
    double maxWidth() const;

    static constexpr int Hidden = -100, Title = -1, Artist = -2, Note = -3;

    QFont m_font;
    Now m_now;
    QElapsedTimer m_clock;            // от последнего sync: позиция досчитывается
    double m_sim = -1;                // снимок: своё время, мс
    QString m_title, m_artist, m_note;
    double m_intro = 0;               // мс, сколько ещё показывать название
    QList<Lyrics::Line> m_lines;
    int m_shown = Hidden;
    double m_pause = 0;               // мс на паузе
    std::vector<LineView> m_views;
    std::vector<Kick> m_kicks;
    Spring m_w{230, 230, 21}, m_h{44, 260, 21}, m_up{0, 210, 19}, m_hop{0, 420, 15}, m_x{0, 230, 24};
    double m_avg = -1, m_dev = 0.05, m_prev = 0, m_since = 1000;
    QRect m_rect;
    bool m_moved = true;
    FrameTicker m_tick;
};
