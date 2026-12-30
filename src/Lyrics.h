#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QStringList>
#include <functional>

// Текст песни по строкам со временем. Порядок поиска: своя папка с .lrc → кэш → lrclib.net (сначала текст, где отмечено каждое слово).
// В интернет уходят только название, исполнитель и длина трека, и только если функция включена.
namespace Lyrics
{
struct Word
{
    QString text;
    qint64 at = 0, till = 0;      // мс от начала трека: когда слово поют
    bool gap = true;              // перед словом пробел (у иероглифов его нет)
};

struct Line
{
    qint64 at = 0;
    QString text;                 // пусто — проигрыш
    QList<Word> words;
    bool exact = false;           // время слов отмечено в файле, а не прикинуто по их длине
};

QList<Line> parse(const QString& lrc, qint64 durMs);
QString fromLyricsfile(const QString& yaml);               // «lyricsfile» от lrclib → LRC с временем слов; пусто — слов со временем нет
int lineAt(const QList<Line>& lines, qint64 pos);          // -1 — первая строка ещё не началась
QString cleanTitle(const QString& title);                  // без «(Official Video)», «- Remastered 2011»
QString cleanArtist(const QString& artist);                // без « - Topic», «VEVO»
// Та же песня под другим написанием исполнителя («Хаски» — «Husky»). plain — текст без времени, найденный под нашим исполнителем
bool sameSong(const QString& title, const QString& artist, const QString& title2, const QString& artist2, double offSec, const QString& plain, const QString& text2);
bool wanted(const QString& title, const QString& artist, qint64 durMs); // похоже на песню — можно спрашивать
QString folder();                                          // своя папка с .lrc
QStringList selfTest();

class Loader : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    void setTrack(const QString& title, const QString& artist, qint64 durMs); // тот же трек — ничего не делает
    void clear();
    const QList<Line>& lines() const { return m_lines; }
    bool none() const { return m_lines.isEmpty() && m_song.at > 0 && m_song.found.isEmpty(); } // искали, текста нет
    int shift() const { return m_song.shift; }             // мс: на сколько текст идёт раньше
    void addShift(int ms);
    void nextVariant();                                    // «это не та песня»: следующий найденный текст, в конце — без текста

signals:
    void changed();

private:
    struct Song
    {
        QStringList found;        // LRC, по порядку; первый — лучший
        int pick = 0, shift = 0;
        qint64 at = 0;            // когда спрашивали сеть, с
        bool searched = false;    // искали и другие варианты
    };
    struct Answer
    {
        QStringList found;
        bool ok = false;          // сервер ответил (пусть и «нет такой»)
        int waitSec = 0;          // просит подождать
    };
    static Answer ask(const QString& title, const QString& artist, qint64 durMs, bool variants);
    QString cacheFile() const;
    bool load();
    void save() const;
    void fetch(bool variants);
    void use();

    QString m_title, m_artist;
    qint64 m_durMs = 0;
    Song m_song;
    QList<Line> m_lines;
    int m_serial = 0;             // ответ про прошлый трек — мимо
    int m_tries = 0;
    qint64 m_holdUntil = 0;       // сервер просил подождать, с
};
}
