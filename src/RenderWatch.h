#pragma once
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

// Сторож рендера: что рендерится, сколько уже идёт и чем кончилось. Только чтение: список процессов, коды выхода, журналы программ.
// Правило: лучше промолчать, чем сказать «готово» зря. Чем кончился рендер, различаем строго:
//   Done   — программа сама подтвердила успех (журнал Media Encoder и Unreal, aerender с кодом 0 и новым файлом);
//   Ended  — закончился, но успех не подтверждён (Blender: код 0 бывает и при ошибке; прогресс кнопки дошёл до конца; очередь After Effects: файл дописан);
//   Failed — прерван или с ошибкой: молчим.
// Сон после рендера — только если всё в этой серии закончилось с Done.
namespace RenderWatch
{
    enum class App { AfterEffects, MediaEncoder, Unreal, Blender };
    enum class End { Done, Ended, Failed };

    struct Job
    {
        QString key;            // «pid:123», «ame», «ue:<журнал>», «btn:123», «ae:123»
        App app = App::AfterEffects;
        qint64 start = 0;       // мс с эпохи
        int pct = -1;           // -1 — программа не сообщает
        int index = 0, count = 0; // задание i из n (очередь Unreal)
        QString exe, output;    // что показать значком и куда вышел файл
        quintptr window = 0;    // окно самого рендера (Unreal: «Movie Pipeline Render (Preview)»); 0 — нет
    };
    struct Finish { Job job; End end = End::Failed; qint64 at = 0; };
    struct Snap                 // один опрос
    {
        QList<Job> running;
        QList<Finish> finished;
        bool heavy = false;     // программа для рендера без наших признаков (After Effects, Premiere, Blender…) сильно занимает процессор
    };

    // ---- журналы ----
    struct Outcome { bool ready = false; End end = End::Failed; qint64 at = 0; };

    // AMEEncodingLog.txt: «12/17/2026 07:53:10 PM : Queue Started» … «File Successfully Encoded» … «Queue Stopped»; при отмене «Encoding Failed» идёт после Stopped
    class AmeLog
    {
    public:
        void line(const QString& s, qint64 now);
        Outcome poll(qint64 now);       // через SettleMs после остановки очереди
        bool running() const { return m_run; }
        qint64 start() const { return m_start; }
        QString output() const { return m_out; }
        static constexpr int SettleMs = 4000;
    private:
        bool m_run = false;
        int m_ok = 0, m_fail = 0;
        qint64 m_start = 0, m_stop = 0;
        QString m_out;
    };

    // Журнал проекта Unreal, категория LogMovieRenderPipeline
    class UeLog
    {
    public:
        void line(const QString& s, qint64 now);
        Outcome poll(qint64 now);
        bool running() const { return m_run; }
        qint64 start() const { return m_start; }
        int index() const { return m_index; }
        int count() const { return m_count; }
        static constexpr int LostMs = 15000; // очередь доработала, а строки «finished» нет
    private:
        void done(qint64 at, End e);
        bool m_run = false, m_last = false, m_bad = false, m_err = false, m_any = false;
        int m_index = 0, m_count = 0;
        qint64 m_start = 0, m_doneAt = 0;
        Outcome m_out;
    };
    int previewPercent(const QString& title); // «Movie Pipeline Render (Preview) [Job 1/2 Total] Current Job: 64% Completed.»; -1 — не то окно

    // Очередь в окне After Effects: сама о себе не сообщает, но держит открытым на запись ролик, который растёт.
    // H.264 пишется в «имя.<номер процесса>.<номер>.m4v» и .aac, а в конце собирается в «имя.mp4»
    struct OpenFile { QString path; qint64 size = 0, created = 0; };
    bool aeMedia(const QString& path);              // ролик или звук, а не кэш программы
    QString aeOutput(const QString& path);          // имя без служебных номеров; расширение .mp4, если это временный кусок
    class AeQueue
    {
    public:
        static constexpr int GapMs = 6000;          // между заданиями очереди и на сборку mp4
        // Свежий список открытых на запись файлов. first — первый взгляд на программу: рендер мог начаться раньше нас
        void files(const QList<OpenFile>& list, qint64 now, bool first);
        Outcome poll(qint64 now, const std::function<bool(const QString&)>& exists); // закончилось ли
        bool running() const { return m_run; }
        qint64 start() const { return m_start; }
        QString output() const { return m_out; }
    private:
        QHash<QString, qint64> m_sizes;
        bool m_run = false;
        qint64 m_start = 0, m_seen = 0, m_look = 0;
        QString m_out;
    };

    // ---- процессы ----
    struct Cmd { bool render = false; QString output, log, project; };
    Cmd aerenderCmd(const QStringList& args);
    Cmd blenderCmd(const QStringList& args);
    Cmd unrealCmd(const QStringList& args);
    End aerenderEnd(quint32 code, const Cmd& c, qint64 start); // код 0 бывает и у пустого рендера, поэтому проверяем и файл

    // ---- что показывать ----
    enum class Phase { None, Running, Done, Countdown };
    struct View
    {
        Phase phase = Phase::None;
        Job job;                // самый долгий из идущих или последний закончивший
        int more = 0;           // сколько ещё рендеров идёт
        qint64 tookMs = 0;
        bool sure = false;      // End::Done у всей серии
        bool sleep = false;     // «сон после рендера» включён
        qint64 sleepAt = 0;
    };
    class Tracker
    {
    public:
        static constexpr int CountdownMs = 60000;
        static constexpr int MinShowMs = 3000;       // короче — не показываем: мигающий остров хуже
        static constexpr int KeepMs = 8 * 3600000;
        // fullscreen — на экране игра или фильм: отсчёт человек не увидит, поэтому сна не будет. true — вид изменился
        bool update(const Snap& s, qint64 now, bool sleepDefault, bool fullscreen);
        // Пора ли усыплять: отсчёт вышел, а последний опрос свежий и чистый. После true отсчёт снят
        bool takeSleep(qint64 now);
        void setSleep(bool on);
        void cancelSleep();
        void dismiss();
        const View& view() const { return m_v; }
        void setView(const View& v) { m_v = v; }     // снимки
    private:
        View m_v;
        bool m_allDone = true;
        qint64 m_batch = 0, m_lastPoll = 0, m_doneAt = 0;
        int m_heavy = 0;
    };

    QString appName(App a);
    QString span(qint64 ms, bool clock);            // clock: «00:42:18»; иначе «1 ч 06 мин», «48 с»
    QString leftText(const View& v, qint64 now);    // «ещё 23 мин»; пусто — оценить нечем
    bool canWatch(const QString& exe);              // программа, у значка которой есть пункт «Сторожить рендер»

    // Опрос: блокирующий, звать из фонового потока и не параллельно. progress — прогресс кнопок панели (окно → %, −1 — нет числа)
    class Monitor
    {
    public:
        Monitor();
        ~Monitor();
        Snap poll(const QHash<quintptr, int>& progress);
    private:
        struct Impl;
        std::unique_ptr<Impl> d;
    };

    QStringList selfTest();
}
