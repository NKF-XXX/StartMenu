#pragma once
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

// Свои дела в календаре у часов (widgets/plans.json): заметка на день или напоминание со временем, с повтором.
// Запись — как в NotesStore: замок, свежий файл, изменение одной вещи, QSaveFile. Нечитаемый файл не перезаписывается.
namespace Plans
{
    enum class Repeat { None, Daily, Workdays, Weekly, Monthly, Yearly };

    // Что открыть в назначенное время. Разбор ссылок, подписи и сам запуск — PlanOpen.h
    struct Target
    {
        QString app;               // Item::path программы из WinShell::allApps() («shell:AppsFolder\\…»); пусто — программа по умолчанию
        QString name;              // название программы для подписей
        QString what;              // файл, ссылка или «@имя»; пусто — просто запустить программу
        bool empty() const { return app.isEmpty() && what.isEmpty(); }
        bool operator==(const Target&) const = default;
    };
    constexpr int UntilAnswer = 0; // Item::times: напоминать, пока не ответят

    struct Item
    {
        QString id, text;
        QDate day;                 // день дела, у повтора — первый раз
        QTime time;                // нет времени — заметка без сигнала
        Repeat repeat = Repeat::None;
        bool done = false;         // без повтора
        QList<QDate> doneDays;     // у повтора — отмеченные дни
        qint64 seen = 0;           // мс с эпохи: по какой момент сигналы уже отданы
        qint64 snooze = 0;         // «Через 10 мин»: когда напомнить снова, 0 — нет
        qint64 snoozeFor = 0;      // какой именно раз отложен (его исходное время)
        // Ниже — ключи, которых в старом plans.json нет: значения по умолчанию = прежнее поведение
        int times = 1;             // сколько раз напомнить: 1, 3, 5 или UntilAnswer; у дела с target всегда считается за 1
        int every = 5;             // через сколько минут повторить
        int rung = 0;              // сколько сигналов уже отдано за раз rungFor
        qint64 rungFor = 0;        // исходное время этого раза; наступил следующий раз повтора — счёт заново
        bool desk = false;         // без времени: напомнить один раз, когда в этот день сели за компьютер
        QDate deskDay;             // день, за который уже напомнили
        Target target;
        qint64 warned = 0;         // момент сигнала (с учётом «Через 10 мин»), о котором предупредили за минуту
        qint64 skipOpen = 0;       // исходное время раза, который просили не открывать: будет обычное напоминание
    };
    struct Data
    {
        QList<Item> items;
        bool ok = true;            // false — файл есть, но не прочитался: ничего не пишем
        int lastTimes = 3, lastEvery = 5; // последний выбор «сколько раз / каждые»: окошко дня начинает с него
    };
    struct Row                     // дело в конкретный день
    {
        QString id, text;
        QDate day;
        QTime time;
        Repeat repeat = Repeat::None;
        bool done = false;
    };
    struct Marks { int timed = 0, plain = 0; }; // чёрточки под числом: со временем и без; сделанные не считаются
    struct Removed { int row = 0; Item item; };

    QString path();
    void setTestPath(const QString& file);      // самопроверки: только временный файл; пусто — настоящий

    // Чистая логика, без файла
    bool occurs(const Item& it, const QDate& day);              // 31-е число и 29 февраля — в последний день короткого месяца
    QList<Row> onDay(const Data& d, const QDate& day);          // сначала со временем по порядку, потом заметки
    QHash<QDate, Marks> marks(const Data& d, const QDate& from, const QDate& to);

    // Одна строка: «12:00 сдать отчёт», «каждую пятницу 12:00 сдать отчёт», «завтра 9:30 позвонить», «купить подарки»
    struct Parsed
    {
        QString text;              // пусто — записывать нечего
        QDate day;
        QTime time;
        Repeat repeat = Repeat::None;
        int times = 1, every = 5;  // parse() их не трогает: заполняет окошко дня
        bool desk = false;
        Target target;
        bool ok() const { return !text.isEmpty(); }
    };
    Parsed parse(const QString& line, const QDate& selected, const QDateTime& now);
    QString hint(const Parsed& p, const QDateTime& now);        // «Напомнит в пятницу, 18 декабря, в 12:00»; время прошло — говорит об этом
    QString editLine(const Item& it);                           // обратно в строку для правки; parse(editLine) даёт то же самое
    QString repeatText(Repeat r, const QDate& day);             // «каждую пятницу», «каждый день»; None — пусто

    // Файл
    Data load();
    bool add(const Parsed& p, const QDateTime& now, Data* out = nullptr);              // прошедшее время сигнала уже не даст
    bool change(const QString& id, const Parsed& p, const QDateTime& now, Data* out = nullptr);
    bool setDone(const QString& id, const QDate& day, bool done, Data* out = nullptr); // снимает и отложенный сигнал
    bool remove(const QString& id, QList<Removed>& removed, Data* out = nullptr);      // повтор уходит целиком
    bool restore(const QList<Removed>& removed, Data* out = nullptr);

    // Сигналы: зовёт только панель
    struct Due
    {
        QString id, text;
        QDateTime at;              // исходное время напоминания, не отложенное
        bool missed = false;       // опоздали больше чем на MissedMs: компьютер был выключен или спал
        int n = 1, of = 1;         // «2 из 3»; of == UntilAnswer — без конца
        bool plain = false;        // дело без времени: at — начало дня, время не показывать
        Target target;             // пусто и тогда, когда этот раз просили не открывать
        QString key() const { return id + QLatin1Char('@') + QString::number(at.toMSecsSinceEpoch()); }
    };
    constexpr qint64 MissedMs = 2 * 60000, SnoozeMs = 10 * 60000;
    QList<Due> dueNow(const Data& d, const QDateTime& now);     // у повтора — только последний раз; сделанные не звонят
    QList<Due> takeDue(const QDateTime& now);                   // dueNow и отметка «сигнал отдан» под одним замком; нечего отдать — файл не пишется
    bool snooze(const Due& due, const QDateTime& until);
    qint64 nextAt(const Data& d, const QDateTime& now);         // мс с эпохи ближайшего сигнала или предупреждения, 0 — нет

    // Повторы сигнала. takeDue сам назначает следующий через every минут (поля snooze/snoozeFor), отсчёт от now, а не от
    // пропущенного времени: после сна или перезапуска приходит один сигнал, а не пачка. snooze() сдвигает следующий, счёт продолжается.
    bool quiet(const Due& due);    // больше не напоминать об этом разе, дело не отмечать (крестик в «Ждёт вас», «ОК» на плашке)

    // Дела без времени. День для них начинается в DeskHour: работа за полночь — ещё вчерашний день.
    // satAt — когда человек последний раз сел за компьютер (вернулся после перерыва). Дело, записанное сегодня,
    // напомнит о себе только после следующего возвращения, записанное раньше — сразу.
    constexpr int DeskHour = 5;
    bool deskWaiting(const Data& d, const QDateTime& now);                    // сегодня ещё есть о чём напомнить
    QList<Due> takeDesk(const QDateTime& now, const QDateTime& satAt);        // plain = true; отметка под тем же замком

    // Дела с target: предупреждение за WarnMs. Позже назначенного времени не предупреждаем
    constexpr qint64 WarnMs = 60000;
    QList<Due> takeWarn(const QDateTime& now);
    bool skipOpen(const Due& due);     // «Не открывать»: в назначенное время — обычное напоминание
    bool openedEarly(const Due& due);  // «Сейчас»: открыли до срока, сигнала в срок не будет
    bool setTarget(const QString& id, const Target& t, Data* out = nullptr); // «Указать»: файл переехал; время и счёт не меняются

    class Watcher : public QObject                              // файл изменился, в том числе нами
    {
        Q_OBJECT
    public:
        explicit Watcher(QObject* parent);
    signals:
        void changed();
    };

    QStringList selfTest();
}
