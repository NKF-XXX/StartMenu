#pragma once
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// «Claude ждёт ответа»: подключение хуков Claude Code и чтение состояний его сессий.
// Хук запускает StartMenuHook.exe (hook/StartMenuHook.cpp); тот пишет в %LOCALAPPDATA%\StartMenu\claude по файлу на сессию.
namespace ClaudeHooks
{
    enum class State { Off, On, Outdated, Blocked, Broken }; // Outdated — подключено не полностью; Blocked — хуки выключены в Claude Code; Broken — файл не разобрать

    // Чистая правка текста settings.json: чужие строки остаются байт в байт. false — отказ, out не тронут, why — причина
    bool connect(const QByteArray& in, const QString& exe, QByteArray& out, QString& why);
    bool disconnect(const QByteArray& in, QByteArray& out, QString& why);
    State stateOf(const QByteArray& in, const QString& exe);

    QString settingsPath();     // ~/.claude/settings.json (CLAUDE_CONFIG_DIR); для проверок — STARTMENU_CLAUDE_SETTINGS
    QString helperPath();       // постоянное место помощника: %LOCALAPPDATA%\StartMenu\StartMenuHook.exe
    QString stateDir();         // для проверок — STARTMENU_CLAUDE_STATE

    struct Result { bool ok = false; QString error, backup; };
    Result apply(bool on);      // копия файла с датой, правка, запись подменой; файла нет — создаётся (только при подключении)
    State state();
    void refreshHelper();       // подключено, а помощник пропал или от прошлой версии — положить свежий

    QStringList selfTest(const QString& helperExe); // временная папка; настоящий settings.json не трогает
}

namespace ClaudeSessions
{
    enum class What { Working, Waiting, Done };
    struct Session
    {
        QString id, project;
        What what = What::Working;
        qint64 at = 0;          // когда состояние наступило, мс с эпохи
        bool operator==(const Session& o) const { return id == o.id && project == o.project && what == o.what && at == o.at; }
    };
    struct Live                 // что о сессии знает сам Claude Code (~/.claude/sessions): только поправка, формат не документирован
    {
        bool alive = true;
        QString status;
        qint64 at = 0;
    };
    bool parse(const QByteArray& json, Session& out);
    // Старое и мёртвое долой, поправка по live, порядок: ждут, работают, закончили; внутри — свежие выше
    QList<Session> actual(const QList<Session>& raw, const QHash<QString, Live>& live, qint64 now, qint64 bootMs);
    QList<Session> read();      // блокирующее, короткое
    QString ago(const Session& s, qint64 now); // «2 мин»; закончившие — время «17:01»
    QString label(What w);
}
