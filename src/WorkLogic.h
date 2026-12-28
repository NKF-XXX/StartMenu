#pragma once
#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

#include "MediaWork.h"

// «Для работы»: палитра из скопированных цветов, действия с файлами на полке, «Вернуться к делу». Логика без окна, проверяется в --selftest-taskbar.

// Цвета, скопированные сегодня. Пишет только панель; вчерашние при чтении отбрасываются
namespace PaletteFile
{
    constexpr int Max = 18;
    constexpr qint64 ShowMs = 30 * 60000LL;             // столько островок стоит после последнего цвета
    struct Swatch
    {
        QColor color;
        qint64 at = 0;                                  // когда копировали последний раз
        bool operator==(const Swatch&) const = default;
    };
    enum class Format { Hex, Unreal };
    QString path();                                     // %LOCALAPPDATA%\StartMenu\widgets\palette.json
    QList<Swatch> read(const QString& file, qint64 now);
    bool write(const QString& file, const QList<Swatch>& list);
    bool sameDay(qint64 a, qint64 b);
    void add(QList<Swatch>& list, const QColor& c, qint64 now); // повтор места не меняет, самый старый вытесняется
    QString text(const QList<QColor>& colors, Format f);        // по одному в строке
    QByteArray ase(const QList<QColor>& colors, const QString& group); // Adobe Swatch Exchange
    QString countText(int n);                           // «6 цветов»
}

// Действия с файлами. Исходный файл только читается: результат — новый файл рядом с ним
namespace FileWork
{
    enum class Kind { Image, Audio, Video, Other };
    enum class Act { Convert, Shrink, Zip };
    constexpr qint64 FitBytes = 8 * 1000 * 1000;        // «до 8 МБ» с запасом: где-то мегабайт считают по 1000
    constexpr qint64 FitVideo = 50 * 1000 * 1000;
    constexpr qint64 ZipMax = 4000000000LL;             // больше — нужен другой вид ZIP, его не пишем
    struct Job
    {
        Act act = Act::Zip;
        QString format;                                 // Convert: jpg, png, wav, mp3, m4a, flac, mp4
        int rate = 0;                                   // звук: кбит/с у mp3 и m4a, биты у wav и flac
        double ratio = 0;                               // Shrink: доля от исходного…
        qint64 limit = 0;                               // …или предел в байтах
        bool frame = false;                             // картинка: true — уменьшить её саму, false — снизить качество, размер в точках прежний
        qint64 target(qint64 size) const { return ratio > 0 ? static_cast<qint64>(size * ratio) : limit; }
    };
    struct Result
    {
        QStringList made;                               // новые файлы
        QString error;                                  // понятный текст; пусто — всё получилось
        bool cancelled = false;
    };
    // Последний выбор для картинок, звука и видео: %LOCALAPPDATA%\StartMenu\widgets\filework.json
    struct Pref
    {
        enum Size { Half, Quarter, Limit, Own };
        QString format;
        int lossy = 320, lossless = 16;                 // кбит/с и биты
        Size size = Half;
        double ownMb = 5;
        bool frame = false;                             // как у Job
        bool operator==(const Pref&) const = default;
    };
    Kind kind(const QString& path);
    QStringList formats(Kind k);
    QList<int> rates(const QString& format);            // пусто — выбирать нечего
    bool lossless(const QString& format);
    QString formatName(const QString& format);          // «JPG»
    qint64 fitBytes(Kind k);
    bool suits(const Job& job, const QString& path, qint64 size); // есть ли с этим файлом что делать
    Job job(Act act, const Pref& p, Kind k);
    Pref readPref(const QString& file, Kind k);
    bool writePref(const QString& file, Kind k, const Pref& p);
    QString prefFile();
    bool isImage(const QString& path);
    QString freeName(const QString& dir, const QString& base, const QString& ext); // «имя.jpg», «имя (2).jpg»
    // Пусто — не вышло
    QByteArray fitQuality(const QImage& img, qint64 limit);                  // JPG того же размера в точках
    QByteArray fitFrame(const QImage& img, qint64 size, qint64 limit, const char* format); // меньше точек, качество прежнее
    // Блокирующее: звать из фонового потока. spare — куда писать, если рядом с исходным нельзя
    Result run(const Job& job, const QStringList& files, const QString& spare, MediaWork::Control* ctl = nullptr);
}

// «Вернуться к делу»: где человек работал до перерыва. Время — от запуска Windows (GetTickCount64), сон в нём учтён
namespace WorkReturn
{
    constexpr qint64 BreakMs = 10 * 60000LL;            // короче — не перерыв
    constexpr qint64 OfferMs = 10 * 60000LL;            // столько после возвращения предлагаем
    constexpr qint64 WorkMs = 60000;                    // меньше минуты в окне — это не дело
    constexpr qint64 BackMs = 20000;                    // столько в том самом окне — вернулся
    struct View
    {
        bool on = false;
        quintptr window = 0;
        qint64 breakMs = 0;
        bool operator==(const View&) const = default;
    };
    class Tracker
    {
    public:
        // lastInput — когда был последний ввод; window — окно программы впереди (0 — рабочий стол или наше); movie — оно на весь экран
        void sample(qint64 now, qint64 lastInput, quintptr window, bool movie);
        void forget(quintptr window);                   // окно закрыли
        void dismiss() { m_offer = {}; }
        QList<quintptr> known() const { return m_score.keys(); }
        View view() const { return m_offer; }
    private:
        QHash<quintptr, double> m_score;                // сколько мс работали; старое забывается вдвое за 10 минут
        View m_offer;
        qint64 m_last = -1, m_input = -1, m_until = 0, m_back = 0;
        bool m_movie = false;
    };
    QString docName(const QString& title);              // «D:\a\intro.aep *» → «intro.aep»
    QString breakText(qint64 ms);                       // «перерыв 42 мин»
}

namespace WorkLogic
{
    QStringList selfTest();
}
