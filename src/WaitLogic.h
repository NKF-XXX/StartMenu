#pragma once
#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QtMath>
#include <utility>
#include <QString>
#include <QStringList>

// «Ждёт вас», остров загрузки и живая кромка: логика без панели, чтобы проверять в --selftest-taskbar.
namespace Downloads
{
    struct File { quint64 id = 0; QString path; qint64 size = 0; QString name; };  // id — номер файла на диске: переживает переименование «x.zip.crdownload» → «x.zip»
    struct Scan
    {
        QList<File> parts;          // недокачанные файлы в папке «Загрузки»
        QHash<quint64, File> moved; // прежние недокачанные, которых в списке больше нет: где они теперь; нет записи — удалены
    };
    struct Finish { QString path; qint64 size = 0, at = 0; };
    struct View
    {
        bool on = false;
        QString path;               // недокачанный файл, самый долгий из идущих
        QString name;               // без временной приставки; пусто — браузер имя ещё не выбрал
        qint64 size = 0, speed = 0; // байты и байты в секунду
        int count = 0;              // сколько загрузок идёт
    };

    bool isPart(const QString& path);                                // .crdownload, .part, .opdownload, .partial
    // «Отчёт.Ab3_x-9Q.zip.part» → «Отчёт.zip», если такой файл-заготовка рядом есть (так делает Firefox); siblings — имена в папке
    QString cleanName(const QString& fileName, const QStringList& siblings);
    QString folder();
    Scan scan(const QString& dir, const QList<quint64>& known);      // блокирующее: звать из фонового потока

    class Tracker
    {
    public:
        static constexpr int StallMs = 20000;    // столько не растёт — загрузка на паузе, острова нет
        static constexpr int MinShowMs = 3000;   // короче — не показываем и в «Ждёт вас» не кладём: человек и так смотрит в браузер
        static constexpr int SpeedMs = 5000;     // скорость — среднее за последние секунды
        QList<Finish> update(const Scan& s, qint64 now);
        View view(qint64 now) const;
        QList<quint64> known() const { return m_files.keys(); }
        int nextPollMs(qint64 now) const;        // 0 — опрашивать незачем: о новой загрузке скажет слежение за папкой
    private:
        struct Item
        {
            File file;
            qint64 start = 0, grewAt = 0;        // 0 — при нас ещё не росла
            QList<std::pair<qint64, qint64>> marks;
            bool fresh = false;                  // появилась при нас, а не лежала до запуска
        };
        QHash<quint64, Item> m_files;
        bool m_primed = false;
    };

    QString sizeText(qint64 bytes);              // «1,9 ГБ»
    QString speedText(qint64 bytesPerSec);       // «42 МБ/с»
}

// Живая кромка: идущий таймер виджета «Таймер» из его файла (меню и панель — разные процессы)
QColor timerColor(int i);                        // цвет таймера по номеру из палитры (TaskbarWait.cpp)

namespace TimerFile
{
    struct Run
    {
        qint64 end = 0, total = 0;               // мс с эпохи и длительность; end = 0 — таймер не идёт
        qint64 rest = 0;                         // на паузе: сколько осталось
        QString key;                             // «pomo», «timer» или «#номер» из списка
        QString name;
        int color = 0;                           // номер в палитре, 0 — цвет меню
        qint64 overAt = 0;                       // закончился при нас: линия и подпись ещё пульсируют
        bool over() const { return overAt > 0; }
        bool on(qint64 now) const { return !over() && total > 0 && end > now; }
        bool paused() const { return total > 0 && end == 0 && rest > 0; }
        qint64 remaining(qint64 now) const { return paused() ? rest : end - now; }
        qreal done(qint64 now) const { return total > 0 ? qBound(0.0, 1.0 - static_cast<qreal>(remaining(now)) / total, 1.0) : 0.0; }
    };
    enum class Act { Pause, Resume, Reset };
    QString path();
    QByteArray readRaw();                        // не мешает другому процессу заменить файл
    Run parse(const QJsonObject& o, qint64 now); // идут оба (помодоро и таймер) — тот, что закончится раньше; идущий важнее паузы
    bool change(QJsonObject& o, const QString& key, Act act, qint64 now); // false — менять нечего
    bool apply(const QString& key, Act act);     // то же в файле; меню увидит изменение и подхватит
    Run read();
    // Таймеры с названиями — отдельный timers.json рядом: виджет свой файл переписывает целиком
    constexpr int MaxShown = 3, Colors = 6;
    bool setColor(const QString& key, int color);
    bool setName(const QString& key, const QString& name);
    bool shift(const QString& key, qint64 ms);   // прибавить или убавить время идущему; false — столько не осталось или больше суток
    int freeColor(const QJsonArray& list);       // первый незанятый: соседние линии не сливаются
    QString listPath();
    bool add(const QString& name, qint64 ms, int color = -1); // color < 0 — первый свободный
    // «10 рендер», «25 мин чай», «рендер 1,5 ч»; needWord — только со словом «таймер» впереди (поиск меню). ms = 0 — не таймер
    struct Parsed { qint64 ms = 0; QString name; };
    Parsed parseText(const QString& text, bool needWord);
    // Поле «Своё»: «21:40», «21 40», «21,40» — минуты и секунды; «21» — минуты; «1:02:05»; «21,5» — половина минуты. 0 — не время
    qint64 parseTime(const QString& text);
    struct Recent { QString name; qint64 ms = 0; bool operator==(const Recent& o) const { return name == o.name && ms == o.ms; } };
    constexpr int MaxRecent = 3;
    QList<Recent> recent();                      // то, что запускали с названием или со своим временем
    bool setRecent(const QList<Recent>& list);   // убрали строку, убрали все или вернули
    int pullMinutes(qreal px);                   // протянули от часов на столько пикселей
    QList<Run> parseList(const QJsonArray& list, qint64 now);
    QList<Run> readAll();                        // таймер виджета и список; порядок не меняется, пока таймеры живы
    QList<Run> takeFinished(qint64 now);         // закончившиеся из списка; из файла они уходят
    // Финал: плашка и линия заливаются слева направо, пульсируют и гаснут
    constexpr int SweepMs = 700, OverMs = 15000, OverFadeMs = 600;
    qreal sweep(qint64 ms);                      // 0…1 — докуда добежал
    qreal pulse(qint64 ms, bool fade = true);    // 0…1 — яркость; fade — гаснуть в конце
    struct Hop { qreal up = 0, squash = 0; };    // высота в пикселях и сжатие по вертикали, 0,04 — на 4 %
    Hop hop(qint64 ms);                          // два прыжка после заливки и один маленький на 7-й секунде
    bool hopping(qint64 ms);
    QList<Run> keepOver(const QList<Run>& was, QList<Run> now); // закончившиеся остаются на своих местах
    int runCommand(const QStringList& args);     // --timer минуты [название]
    QString left(qint64 ms);                     // «07:12», «1:02:05»
    int tickMs(qint64 total, qreal widthPx);     // как часто двигать линию: на полпикселя экрана, но 10…1000 мс
}

namespace PanelWait
{
    enum class What { Claude, Render, Download, Timer, Plan, Note }; // Note — от своего островка
    struct Item
    {
        What what = What::Download;
        QString key, title, sub, file, exe;
        qint64 at = 0;
        bool plain = false;                      // напоминание без времени: справа в строке ничего не пишем
        bool operator==(const Item& o) const { return key == o.key && title == o.title && sub == o.sub && file == o.file && at == o.at; }
    };
    constexpr int MaxKeep = 20;
    void add(QList<Item>& list, const Item& it); // тот же ключ заменяется, старые сверх MaxKeep уходят
    QString countText(int n);                    // «3 дела»
    // Полёт в «Ждёт вас»: плашка сворачивается в каплю, летит пологой дугой, островок её ловит
    constexpr int FoldMs = 260, FlyMs = 820, CatchMs = 560;
    struct Drop
    {
        QPointF c;
        qreal w = 0, h = 0, angle = 0;           // градусы
        qreal tail = 0;                          // 0 — скруглённая плашка или круг, 1 — капля с хвостом
        qreal alpha = 0, text = 0;               // text — остаток надписи
    };
    Drop drop(qint64 ms, const QRectF& from, const QPointF& to, bool lit, qreal arc = 9, int fold = FoldMs, int fly = FlyMs); // lit — плашка уже залита (таймер); arc — высота дуги; fold — сворачивание, fly — весь путь
    qreal catchKick(qint64 ms);                  // отклик островка: шире, чуть уже, на место
    QString when(const Item& it, qint64 now);    // Claude — сколько уже ждёт, остальное — во сколько закончилось
    // Дела без времени: когда человек последний раз сел за компьютер. Всё в мс с эпохи
    struct Seat { qint64 input = 0, satAt = 0, since = 0; }; // since — старт меню или пробуждение, после которых ещё не было ввода
    constexpr qint64 SeatBreakMs = 15 * 60000, SeatAwayMs = 60000;
    bool sit(Seat& s, qint64 now, qint64 input);  // input — последний ввод; true — человек сейчас на месте и satAt известен
    QStringList selfTest();
}
