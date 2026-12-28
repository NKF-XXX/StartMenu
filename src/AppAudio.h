#pragma once
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

// Громкость отдельной программы по её кнопке в доке: какие звуковые сессии Windows принадлежат программе.
// Сессия наша, если ближайший предок её процесса с окном в доке — эта программа (у браузеров и Electron звук в дочернем процессе),
// иначе — если совпал пакет Store или путь exe.
namespace AppAudio
{
    struct App
    {
        QString key;           // ключ группы дока
        QString exe;           // пусто — неизвестен (окно UWP принадлежит ApplicationFrameHost)
        QString family;        // семейство пакета Store
        QSet<quint32> pids;    // процессы окон; у UWP пусто
    };
    struct Session
    {
        quint32 pid = 0;
        QString exe, family;
        QList<quint32> chain;  // процесс и его предки, ближний первым; Проводник и службы сюда не входят
        float volume = 1;
        bool muted = false;
        bool active = true;    // звучит сейчас (иначе поток открыт, но молчит)
        QString testOut;       // только в самопроверках: выбранное устройство вывода
    };
    struct Level
    {
        bool found = false;    // у программы есть звуковая сессия
        bool active = false;
        bool muted = false;    // выключены все её сессии
        int pct = 0;
    };

    QString familyOf(const QString& aumid);     // «Семейство_издатель!App» → семейство; пусто — не приложение из пакета
    bool owns(const App& app, const Session& s, const QSet<quint32>& allPids); // allPids — процессы окон всех программ дока
    Level levelOf(const QList<Session>& own);
    int stepped(int pct, int steps, bool fine); // шаг 5 %, fine — 1 %

    // Сессии одной программы. Держит интерфейсы, поэтому колесо меняет громкость без нового обхода. Поток GUI
    class Link
    {
    public:
        Link() = default;
        ~Link() { close(); }
        Link(const Link&) = delete;
        Link& operator=(const Link&) = delete;
        void open(const App& app, const QSet<quint32>& allPids); // обход устройств, сессий и процессов: 5…20 мс
        void close();
        Level level() const;
        void setVolume(int pct);
        void setMuted(bool on);
        QString output() const;                 // устройство, выбранное именно для этой программы; пусто — как в системе
        bool setOutput(const QString& device);  // пусто — вернуть «как в системе»; Windows запоминает выбор сама
    private:
        struct Held { Session s; void* vol = nullptr; int test = -1; }; // vol — ISimpleAudioVolume*
        QList<Held> m_held;
    };

    // «Громкость приложений» Windows: своё устройство вывода у процесса. Открытого описания нет, интерфейс тот же, что у EarTrumpet;
    // если Windows его уберёт — выбора в меню просто не будет
    bool routingAvailable();
    QString processOutput(quint32 pid);
    bool setProcessOutput(quint32 pid, const QString& device);
    QString packDevice(const QString& id);      // «{0.0.0…}.{…}» ↔ вид, в котором Windows хранит выбор
    QString unpackDevice(const QString& id);

    QSet<QString> mutedApps(const QList<App>& apps); // ключи программ без звука; для фонового потока

    // Только для самопроверок: вместо звука Windows — этот список (чужая громкость не меняется)
    void setTestSessions(const QList<Session>& list);
    QList<Session> testSessions();
    void clearTestSessions();
}
