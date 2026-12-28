#include "ClaudeHooks.h"
#include "ClaudeHookJson.h"
#include "Lang.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <algorithm>

#include <windows.h>

using HookJson::Node;

namespace
{
    constexpr char Marker[] = "--claude-hook";

    struct Event { const char* name; const char* matcher; bool async; };
    // SessionEnd — обычный: на него Claude Code отводит 1,5 с, и фоновый хук могли бы не дождаться
    constexpr Event Events[] = {
        {"UserPromptSubmit", nullptr, true},
        {"PreToolUse", "AskUserQuestion|ExitPlanMode", true},
        {"PostToolUse", nullptr, true},
        {"PostToolUseFailure", nullptr, true},
        {"Notification", "permission_prompt|elicitation_dialog|elicitation_url_dialog", true},
        {"Stop", nullptr, true},
        {"StopFailure", nullptr, true},
        {"SessionEnd", nullptr, false},
    };

    // Наш обработчик: первым аргументом метка, а запускается StartMenuHook.exe
    bool isOurs(const Node& h)
    {
        const Node* args = h.find("args");
        if (h.type != Node::Object || !args || args->type != Node::Array || args->kids.empty() || args->kids[0].str != Marker)
            return false;
        const QString cmd = QString::fromUtf8(QByteArray(h.text("command").data(), static_cast<qsizetype>(h.text("command").size())));
        return QFileInfo(QDir::fromNativeSeparators(cmd)).fileName().compare(QLatin1String("StartMenuHook.exe"), Qt::CaseInsensitive) == 0;
    }

    int countOurs(const Node& root)
    {
        int n = 0;
        if (const Node* hooks = root.find("hooks"))
            for (const Node& ev : hooks->kids)
                for (const Node& g : ev.kids)
                    if (const Node* list = g.find("hooks"))
                        n += static_cast<int>(std::count_if(list->kids.cbegin(), list->kids.cend(), isOurs));
        return n;
    }

    bool parseRoot(const std::string& s, Node& root)
    {
        return HookJson::Parser(s).parse(root) && root.type == Node::Object;
    }

    // Файл, который мы умеем править; пусто — можно
    QString objection(const Node& root)
    {
        if (root.count("hooks") > 1)
            return TXT("раздел hooks записан дважды");
        const Node* hooks = root.find("hooks");
        if (!hooks)
            return {};
        if (hooks->type != Node::Object)
            return TXT("раздел hooks имеет незнакомый вид");
        for (const Node& ev : hooks->kids)
        {
            if (hooks->count(ev.key) > 1)
                return TXT("раздел hooks записан дважды");
            if (ev.type != Node::Array)
                return TXT("раздел hooks имеет незнакомый вид");
        }
        return {};
    }

    // Убрать k-й элемент контейнера вместе с его запятой
    void cut(std::string& s, const Node& box, size_t k)
    {
        const Node& n = box.kids[k];
        if (k > 0)
            s.erase(box.kids[k - 1].to, n.to - box.kids[k - 1].to);
        else if (box.kids.size() > 1)
            s.erase(n.start(), box.kids[1].start() - n.start());
        else
            s.erase(box.from + 1, box.to - box.from - 2);
    }

    struct Style
    {
        bool lines = true;
        std::string eol = "\n", unit = "  ";
        std::string nl(int depth) const
        {
            std::string o;
            if (!lines)
                return o;
            o = eol;
            for (int i = 0; i < depth; ++i)
                o += unit;
            return o;
        }
    };

    Style styleOf(const std::string& s, const Node& root)
    {
        Style st;
        if (s.find("\r\n") != std::string::npos)
            st.eol = "\r\n";
        if (!root.kids.empty())
        {
            const std::string gap = s.substr(root.from + 1, root.kids[0].start() - root.from - 1);
            const size_t n = gap.rfind('\n');
            st.lines = n != std::string::npos;
            if (st.lines && n + 1 < gap.size())
                st.unit = gap.substr(n + 1);
        }
        return st;
    }

    // Добавить в конец контейнера; depth — глубина его содержимого
    void append(std::string& s, const Node& box, const std::string& text, const Style& st, int depth)
    {
        if (box.kids.empty())
            s.replace(box.from + 1, box.to - box.from - 2, st.nl(depth) + text + st.nl(depth - 1));
        else
            s.insert(box.kids.back().to, "," + (st.lines ? st.nl(depth) : std::string(" ")) + text);
    }

    std::string groupText(const Event& e, const std::string& exe, const Style& st, int d)
    {
        const std::string sp = st.lines ? "" : " ";
        std::string o = "{" + st.nl(d + 1);
        if (e.matcher)
            o += "\"matcher\": " + HookJson::quote(e.matcher) + "," + sp + st.nl(d + 1);
        o += "\"hooks\": [" + st.nl(d + 2) + "{" + st.nl(d + 3) + "\"type\": \"command\"," + sp + st.nl(d + 3) + "\"command\": " + HookJson::quote(exe) + "," + sp
             + st.nl(d + 3) + "\"args\": [" + HookJson::quote(Marker) + "]";
        if (e.async)
            o += "," + sp + st.nl(d + 3) + "\"async\": true";
        return o + st.nl(d + 2) + "}" + st.nl(d + 1) + "]" + st.nl(d) + "}";
    }

    // Снять один наш обработчик; false — их больше нет
    bool cutOne(std::string& s)
    {
        Node root;
        if (!parseRoot(s, root))
            return false;
        const Node* hooks = root.find("hooks");
        if (!hooks || hooks->type != Node::Object)
            return false;
        for (size_t e = 0; e < hooks->kids.size(); ++e)
        {
            const Node& ev = hooks->kids[e];
            for (size_t g = 0; ev.type == Node::Array && g < ev.kids.size(); ++g)
            {
                const Node* list = ev.kids[g].find("hooks");
                for (size_t h = 0; list && list->type == Node::Array && h < list->kids.size(); ++h)
                {
                    if (!isOurs(list->kids[h]))
                        continue;
                    // Контейнер, в котором был только он, уходит вместе с ним
                    if (list->kids.size() > 1)
                        cut(s, *list, h);
                    else if (ev.kids.size() > 1)
                        cut(s, ev, g);
                    else if (hooks->kids.size() > 1)
                        cut(s, *hooks, e);
                    else
                        cut(s, root, static_cast<size_t>(hooks - root.kids.data()));
                    return true;
                }
            }
        }
        return false;
    }

    QString nativeExe(const QString& exe) { return QDir::toNativeSeparators(exe); }

    QByteArray fileHash(const QString& path)
    {
        QFile f(path);
        QCryptographicHash h(QCryptographicHash::Sha256);
        return f.open(QIODevice::ReadOnly) && h.addData(&f) ? h.result() : QByteArray();
    }

    bool installHelper(const QString& from, const QString& to)
    {
        const QByteArray want = fileHash(from);
        if (want.isEmpty())
            return false;
        if (fileHash(to) == want)
            return true;
        QDir().mkpath(QFileInfo(to).path());
        const QString tmp = to + QStringLiteral(".new");
        QFile::remove(tmp);
        if (!QFile::copy(from, tmp))
            return false;
        const auto w = [](const QString& p) { return reinterpret_cast<const wchar_t*>(p.utf16()); };
        for (int i = 0; i < 10; ++i) // помощник живёт миллисекунды: занят — пробуем ещё
        {
            if (MoveFileExW(w(tmp), w(to), MOVEFILE_REPLACE_EXISTING))
                return true;
            Sleep(30);
        }
        QFile::remove(tmp);
        return false;
    }

    QString bundledHelper() { return QCoreApplication::applicationDirPath() + QStringLiteral("/StartMenuHook.exe"); }

    ClaudeHooks::Result applyTo(bool on, const QString& path, const QString& bundled, const QString& helper)
    {
        ClaudeHooks::Result r;
        QFile f(path);
        QByteArray in, out;
        const bool exists = f.exists();
        if (exists)
        {
            if (!f.open(QIODevice::ReadOnly))
            {
                r.error = TXT("не удалось прочитать файл");
                return r;
            }
            in = f.readAll();
            f.close();
        }
        if (!exists && !on)
        {
            r.ok = true;
            return r;
        }
        if (!(on ? ClaudeHooks::connect(in, helper, out, r.error) : ClaudeHooks::disconnect(in, out, r.error)))
            return r;
        if (on && !installHelper(bundled, helper))
        {
            r.error = TXT("не удалось скопировать StartMenuHook.exe");
            return r;
        }
        if (out == in && exists)
        {
            r.ok = true;
            return r;
        }
        const QFileInfo fi(path);
        if (exists)
        {
            const QString base = fi.path() + QStringLiteral("/settings.json.startmenu-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss"));
            r.backup = base + QStringLiteral(".bak");
            for (int i = 2; QFile::exists(r.backup); ++i)
                r.backup = base + QStringLiteral("-%1.bak").arg(i);
            if (!QFile::copy(path, r.backup))
            {
                r.backup.clear();
                r.error = TXT("не удалось сохранить копию файла");
                return r;
            }
        }
        else
            QDir().mkpath(fi.path());
        // Ссылка на файл из другого места (dotfiles) остаётся ссылкой: подменяем то, на что она указывает
        const QString real = exists && !fi.canonicalFilePath().isEmpty() ? fi.canonicalFilePath() : path;
        QSaveFile w(real);
        QFile again(path);
        const bool same = !exists || (again.open(QIODevice::ReadOnly) && again.readAll() == in); // пока правили, файл мог сменить сам Claude Code
        again.close();
        if (!same || !w.open(QIODevice::WriteOnly) || w.write(out) != out.size() || !w.commit())
        {
            r.error = same ? TXT("не удалось записать файл") : TXT("файл только что изменился, попробуйте ещё раз");
            return r;
        }
        r.ok = true;
        return r;
    }
}

namespace ClaudeHooks
{
    bool connect(const QByteArray& in, const QString& exe, QByteArray& out, QString& why)
    {
        std::string s = in.toStdString();
        if (in.trimmed().isEmpty() || in.trimmed() == "\xEF\xBB\xBF")
            s = "{}\n";
        Node root;
        if (!parseRoot(s, root))
        {
            why = TXT("в файле ошибка: это не JSON");
            return false;
        }
        if (why = objection(root); !why.isEmpty())
            return false;
        if (stateOf(in, exe) == State::On && countOurs(root) == static_cast<int>(std::size(Events)))
        {
            out = in;
            return true;
        }
        while (cutOne(s))
            ;
        const std::string cmd = nativeExe(exe).toUtf8().toStdString();
        for (const Event& e : Events)
        {
            if (!parseRoot(s, root))
                return false;
            const Style st = styleOf(s, root);
            const Node* hooks = root.find("hooks");
            const Node* ev = hooks ? hooks->find(e.name) : nullptr;
            const std::string list = "[" + st.nl(3) + groupText(e, cmd, st, 3) + st.nl(2) + "]";
            if (ev)
                append(s, *ev, groupText(e, cmd, st, 3), st, 3);
            else if (hooks)
                append(s, *hooks, HookJson::quote(e.name) + ": " + list, st, 2);
            else
                append(s, root, "\"hooks\": {" + st.nl(2) + HookJson::quote(e.name) + ": " + list + st.nl(1) + "}", st, 1);
        }
        if (!parseRoot(s, root)) // записываем только то, что сами же можем прочитать
        {
            why = TXT("в файле ошибка: это не JSON");
            return false;
        }
        out = QByteArray::fromStdString(s);
        return true;
    }

    bool disconnect(const QByteArray& in, QByteArray& out, QString& why)
    {
        std::string s = in.toStdString();
        Node root;
        if (!in.trimmed().isEmpty() && !parseRoot(s, root))
        {
            why = TXT("в файле ошибка: это не JSON");
            return false;
        }
        if (why = objection(root); !why.isEmpty())
            return false;
        while (cutOne(s))
            ;
        out = QByteArray::fromStdString(s);
        return true;
    }

    State stateOf(const QByteArray& in, const QString& exe)
    {
        const std::string s = in.toStdString();
        Node root;
        if (in.trimmed().isEmpty())
            return State::Off;
        if (!parseRoot(s, root) || !objection(root).isEmpty())
            return State::Broken;
        const Node* hooks = root.find("hooks");
        int have = 0, right = 0;
        for (const Event& e : Events)
            if (const Node* ev = hooks ? hooks->find(e.name) : nullptr)
                for (const Node& g : ev->kids)
                    if (const Node* list = g.find("hooks"))
                        for (const Node& h : list->kids)
                            if (isOurs(h))
                            {
                                ++have;
                                const std::string_view c = h.text("command");
                                right += QString::fromUtf8(c.data(), static_cast<qsizetype>(c.size())).compare(nativeExe(exe), Qt::CaseInsensitive) == 0;
                            }
        if (!have)
            return State::Off;
        const Node* off = root.find("disableAllHooks");
        if (off && off->type == Node::Bool && s.compare(off->from, 4, "true") == 0)
            return State::Blocked;
        return right >= static_cast<int>(std::size(Events)) ? State::On : State::Outdated;
    }

    QString settingsPath()
    {
        const QString test = qEnvironmentVariable("STARTMENU_CLAUDE_SETTINGS");
        if (!test.isEmpty())
            return test;
        const QString dir = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
        return (dir.isEmpty() ? QDir::homePath() + QStringLiteral("/.claude") : dir) + QStringLiteral("/settings.json");
    }

    static QString localDir() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/StartMenu"); }

    QString helperPath()
    {
        const QString test = qEnvironmentVariable("STARTMENU_CLAUDE_SETTINGS"); // проверка: помощник — рядом с временным файлом
        return (test.isEmpty() ? localDir() : QFileInfo(test).path()) + QStringLiteral("/StartMenuHook.exe");
    }

    QString stateDir()
    {
        const QString test = qEnvironmentVariable("STARTMENU_CLAUDE_STATE");
        return test.isEmpty() ? localDir() + QStringLiteral("/claude") : test;
    }

    Result apply(bool on)
    {
        const Result r = applyTo(on, settingsPath(), bundledHelper(), helperPath());
        if (r.ok && !on)
        {
            QDir(stateDir()).removeRecursively(); // помощника не убираем: открытые сессии ещё могут его звать
        }
        return r;
    }

    State state()
    {
        QFile f(settingsPath());
        if (!f.open(QIODevice::ReadOnly))
            return f.exists() ? State::Broken : State::Off;
        const State st = stateOf(f.readAll(), helperPath());
        return st == State::On && !QFile::exists(helperPath()) ? State::Outdated : st;
    }

    void refreshHelper()
    {
        const State st = state();
        if (st != State::Off && st != State::Broken)
            installHelper(bundledHelper(), helperPath());
    }
}

namespace ClaudeSessions
{
    constexpr qint64 Hour = 3600000;

    bool parse(const QByteArray& json, Session& out)
    {
        const QJsonObject o = QJsonDocument::fromJson(json).object();
        const QString st = o[QLatin1String("state")].toString();
        out.id = o[QLatin1String("session")].toString();
        out.project = o[QLatin1String("project")].toString();
        out.at = static_cast<qint64>(o[QLatin1String("at")].toDouble());
        out.what = st.startsWith(QLatin1String("wait")) ? What::Waiting : st == QLatin1String("done") ? What::Done : What::Working;
        return !out.id.isEmpty() && out.at > 0 && (st == QLatin1String("work") || st == QLatin1String("done") || out.what == What::Waiting);
    }

    QList<Session> actual(const QList<Session>& raw, const QHash<QString, Live>& live, qint64 now, qint64 bootMs)
    {
        QList<Session> out;
        for (Session s : raw)
        {
            if (const auto l = live.constFind(s.id); l != live.cend())
            {
                if (!l->alive)
                    continue;
                // Esc хуком не приходит: сессия простаивает дольше, чем висит наша отметка, — значит, уже не работает
                if (l->status == QLatin1String("idle") && l->at > s.at + 1000 && s.what != What::Done)
                {
                    s.what = What::Done;
                    s.at = l->at;
                }
                else if (l->status == QLatin1String("busy") && l->at > s.at + 1000 && s.what != What::Working)
                {
                    s.what = What::Working;
                    s.at = l->at;
                }
            }
            const qint64 age = now - s.at;
            const qint64 max = s.what == What::Working ? 2 * Hour : s.what == What::Waiting ? 12 * Hour : 8 * Hour;
            if (s.at < bootMs || age > max || age < -Hour)
                continue;
            out.append(s);
        }
        std::sort(out.begin(), out.end(), [](const Session& a, const Session& b) {
            const auto rank = [](What w) { return w == What::Waiting ? 0 : w == What::Working ? 1 : 2; };
            return rank(a.what) != rank(b.what) ? rank(a.what) < rank(b.what) : a.at != b.at ? a.at > b.at : a.id < b.id;
        });
        return out;
    }

    static QHash<QString, Live> readLive()
    {
        QHash<QString, Live> out;
        const QDir dir(QFileInfo(ClaudeHooks::settingsPath()).path() + QStringLiteral("/sessions"));
        for (const QFileInfo& fi : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files))
        {
            QFile f(fi.filePath());
            if (fi.size() > 1 << 20 || !f.open(QIODevice::ReadOnly))
                continue;
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            const QString id = o[QLatin1String("sessionId")].toString();
            const DWORD pid = static_cast<DWORD>(o[QLatin1String("pid")].toDouble());
            if (id.isEmpty() || !pid)
                continue;
            Live l;
            l.status = o[QLatin1String("status")].toString();
            l.at = static_cast<qint64>(o[QLatin1String("statusUpdatedAt")].toDouble());
            const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
            l.alive = h ? WaitForSingleObject(h, 0) == WAIT_TIMEOUT : GetLastError() == ERROR_ACCESS_DENIED;
            if (h)
                CloseHandle(h);
            const auto was = out.constFind(id);
            if (was == out.cend() || (l.alive && (!was->alive || l.at > was->at))) // одну сессию могли продолжить в другом окне
                out.insert(id, l);
        }
        return out;
    }

    QList<Session> read()
    {
        const QDir dir(ClaudeHooks::stateDir());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QList<Session> raw;
        for (const QFileInfo& fi : dir.entryInfoList({QStringLiteral("*.json"), QStringLiteral("*.tmp")}, QDir::Files))
        {
            if (fi.lastModified().toMSecsSinceEpoch() < now - 24 * Hour) // сессию уже не покажем — и файл не нужен
            {
                QFile::remove(fi.filePath());
                continue;
            }
            QFile f(fi.filePath());
            Session s;
            if (fi.suffix() == QLatin1String("json") && fi.size() < 8192 && f.open(QIODevice::ReadOnly) && parse(f.readAll(), s))
                raw.append(s);
        }
        return raw.isEmpty() ? raw : actual(raw, readLive(), now, now - static_cast<qint64>(GetTickCount64()));
    }

    QString ago(const Session& s, qint64 now)
    {
        if (s.what == What::Done)
            return Lang::locale().toString(QDateTime::fromMSecsSinceEpoch(s.at).time(), QStringLiteral("HH:mm"));
        const qint64 min = qMax<qint64>(0, now - s.at) / 60000;
        if (min < 1)
            return TXT("сейчас");
        return min < 60 ? TXT("%1 мин").arg(min) : TXT("%1 ч").arg(min / 60);
    }

    QString label(What w)
    {
        return w == What::Waiting ? TXT("ждёт ответа") : w == What::Working ? TXT("работает") : TXT("закончил");
    }
}

QStringList ClaudeHooks::selfTest(const QString& helperExe)
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad.append(QString::fromUtf8(what));
    };
    const QString exe = QStringLiteral("C:/Users/Ю зер/AppData/Local/StartMenu/StartMenuHook.exe");
    QByteArray a, b, c;
    QString why;

    // Слияние и точный возврат
    const QByteArray plain = "{\n  \"permissions\": {\n    \"allow\": [\"Bash(ls:*)\"]\n  },\n  \"theme\": \"dark\",\n  \"autoMode\": {}\n}\n";
    const QByteArray foreign = "\xEF\xBB\xBF{\r\n\t\"zeta\": 1.50,\r\n\t\"hooks\": {\r\n\t\t\"Stop\": [ {\"hooks\": [ {\"type\":\"command\", \"command\":\"echo \\u043f \\\"q\\\"\"} ] } ],\r\n"
                               "\t\t\"PreToolUse\": [\r\n\t\t\t{ \"matcher\": \"Bash\", \"hooks\": [{\"type\": \"command\", \"command\": \"C:\\\\x\\\\my.exe\", \"args\": [\"--claude-hook\"]}] }\r\n\t\t],\r\n"
                               "\t\t\"Custom\": []\r\n\t},\r\n\t\"alpha\": \"\xd1\x8f\"\r\n}\r\n";
    const QByteArray packed = "{\"b\":1,\"hooks\":{\"Stop\":[{\"hooks\":[{\"type\":\"command\",\"command\":\"x\"}]}]},\"a\":2}";
    for (const QByteArray& src : {plain, foreign, packed, QByteArray("{}"), QByteArray("{\n}\n"), QByteArray("{\"hooks\": {}, \"a\": 1}")})
    {
        const bool on = connect(src, exe, a, why);
        check(on && stateOf(src, exe) == State::Off && stateOf(a, exe) == State::On, "подключение");
        check(QJsonDocument::fromJson(a.startsWith("\xEF\xBB\xBF") ? a.mid(3) : a).isObject(), "после подключения файл — верный JSON");
        check(connect(a, exe, b, why) && a == b, "повторное подключение ничего не меняет");
        check(a.count("StartMenuHook.exe") == static_cast<int>(std::size(Events)), "по одной нашей записи на событие");
        check(connect(a, QStringLiteral("D:/new/StartMenuHook.exe"), b, why) && b.count("StartMenuHook.exe") == static_cast<int>(std::size(Events)) && !b.contains("AppData"),
              "новый путь помощника заменяет старый");
        check(disconnect(a, c, why), "отключение");
        const auto json = [](QByteArray x) { return QJsonDocument::fromJson(x.startsWith("\xEF\xBB\xBF") ? x.mid(3) : x).object(); };
        if (src.contains("\"hooks\": {}"))
            check(!json(c).contains(QLatin1String("Stop")) && json(c)[QLatin1String("a")] == 1, "пустой раздел hooks");
        else
            check(json(c) == json(src), "после отключения всё чужое на месте");
        if (src == plain || src == foreign || src == packed)
            check(c == src, "отключение возвращает файл байт в байт");
    }
    check(connect(foreign, exe, a, why) && a.contains("{\"type\":\"command\", \"command\":\"echo \\u043f \\\"q\\\"\"}") && a.contains("\"C:\\\\x\\\\my.exe\"") && a.contains("\"Custom\": []")
              && !QByteArray(a).replace("\r\n", "").contains('\n'),
          "чужие хуки и переводы строк целы");
    // Чужой обработчик, дописанный в нашу группу, при отключении остаётся
    check(connect(plain, exe, a, why), "подключение для смешанной группы");
    const qsizetype tail = a.lastIndexOf("}\n        ]\n      }\n    ]\n  }\n}");
    a.insert(tail + 1, ",\n          {\"type\": \"command\", \"command\": \"mine\"}");
    check(tail > 0 && disconnect(a, c, why) && c.contains("\"mine\"") && !c.contains("StartMenuHook") && QJsonDocument::fromJson(c).isObject(), "чужой обработчик в нашей группе цел");
    check(connect({}, exe, a, why) && stateOf(a, exe) == State::On, "пустой файл");
    QByteArray off = plain;
    off.replace("\"theme\"", "\"disableAllHooks\": true, \"theme\"");
    check(connect(off, exe, a, why) && stateOf(a, exe) == State::Blocked, "disableAllHooks виден");

    // Отказы: out не тронут
    for (const char* src : {"{\"a\":1,}", "{\"a\":1", "[1]", "{ // c\n \"a\":1}", "{\"hooks\":[]}", "{\"hooks\":{\"Stop\":{}}}", "{\"hooks\":{},\"hooks\":{}}", "{\"a\":01}", "nope"})
    {
        QByteArray keep = "keep";
        why.clear();
        check(!connect(src, exe, keep, why) && keep == "keep" && !why.isEmpty() && stateOf(src, exe) == State::Broken, "битый файл — отказ");
        check(!disconnect(src, keep, why) && keep == "keep", "битый файл — отказ при отключении");
    }

    // Файлы: копия, подмена, отказ без следов
    QTemporaryDir tmp;
    const QDir d(tmp.path());
    const auto write = [](const QString& p, const QByteArray& data) {
        QFile f(p);
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    };
    const auto slurp = [](const QString& p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    const QString set = d.filePath(QStringLiteral("cfg/settings.json")), helper = d.filePath(QStringLiteral("папка с пробелом/StartMenuHook.exe"));
    d.mkpath(QStringLiteral("cfg"));
    const bool haveExe = QFile::exists(helperExe);
    check(haveExe, "рядом с программой нет StartMenuHook.exe");
    if (!haveExe)
        return bad;
    write(set, foreign);
    Result r = applyTo(true, set, helperExe, helper);
    check(r.ok && slurp(r.backup) == foreign && stateOf(slurp(set), helper) == State::On && fileHash(helper) == fileHash(helperExe), "запись: копия с датой и помощник на месте");
    r = applyTo(true, set, helperExe, helper);
    check(r.ok && r.backup.isEmpty() && d.entryList({QStringLiteral("cfg")}).size() == 1 && QDir(d.filePath(QStringLiteral("cfg"))).entryList(QDir::Files).size() == 2, "повтор: ни записи, ни новой копии");
    r = applyTo(false, set, helperExe, helper);
    check(r.ok && slurp(set) == foreign, "отключение в файле возвращает исходное");
    write(set, "{broken");
    r = applyTo(true, set, helperExe, helper);
    check(!r.ok && r.backup.isEmpty() && slurp(set) == "{broken", "битый файл не тронут");
    QFile::remove(set);
    check(applyTo(false, set, helperExe, helper).ok && !QFile::exists(set), "отключение без файла его не создаёт");
    check(applyTo(true, set, helperExe, helper).ok && stateOf(slurp(set), helper) == State::On, "файла не было — создан");

    // Настоящий помощник: события в stdin, состояние во временной папке
    const QString st = d.filePath(QStringLiteral("state"));
    const auto fire = [&](const QByteArray& body) {
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("STARTMENU_CLAUDE_STATE"), QDir::toNativeSeparators(st));
        p.setProcessEnvironment(env);
        p.start(helper, {QLatin1String(Marker)});
        p.write(body);
        p.closeWriteChannel();
        const bool done = p.waitForFinished(5000);
        check(done && p.exitCode() == 0 && p.exitStatus() == QProcess::NormalExit && p.readAll().isEmpty() && p.readAllStandardError().isEmpty(), "помощник: код 0 и ни строки вывода");
    };
    const auto body = [](const char* ev, const QByteArray& more = {}) {
        return QByteArray("{\"session_id\":\"s-1\",\"transcript_path\":\"C:\\\\SECRET.jsonl\",\"cwd\":\"C:\\\\Projects\\\\Мой проект\\\\.claude\\\\worktrees\\\\x\",\"hook_event_name\":\"") + ev + "\"" + more + "}";
    };
    const QString file = st + QStringLiteral("/s-1.json");
    const auto now = [&] {
        ClaudeSessions::Session s;
        const QByteArray raw = slurp(file);
        check(!raw.contains("SECRET"), "в файл состояния попал посторонний текст");
        return ClaudeSessions::parse(raw, s) ? s : ClaudeSessions::Session{};
    };
    using ClaudeSessions::What;
    fire(body("UserPromptSubmit", ",\"prompt\":\"SECRET \\\"x\\\"\""));
    check(now().what == What::Working && now().project == QStringLiteral("Мой проект"), "запрос отправлен — работает");
    fire(body("Notification", ",\"notification_type\":\"idle_prompt\",\"message\":\"SECRET\""));
    check(now().what == What::Working, "idle_prompt — не «ждёт»");
    fire(body("Notification", ",\"notification_type\":\"permission_prompt\",\"message\":\"SECRET\""));
    check(now().what == What::Waiting, "просит разрешение — ждёт");
    fire(body("PostToolUse", ",\"agent_id\":\"a1\",\"tool_response\":\"SECRET\""));
    check(now().what == What::Waiting, "событие помощника не снимает «ждёт»");
    fire(body("PostToolUse", ",\"tool_name\":\"Bash\",\"tool_response\":{\"stdout\":\"" + QByteArray(3 << 20, 'S') + "SECRET\"}"));
    check(now().what == What::Working, "разрешили — снова работает");
    fire(body("PreToolUse", ",\"tool_name\":\"AskUserQuestion\",\"tool_input\":{\"q\":\"SECRET\"}"));
    check(now().what == What::Waiting, "вопрос — ждёт");
    fire(body("Stop", ",\"last_assistant_message\":\"SECRET\",\"background_tasks\":[{\"type\":\"subagent\"}]"));
    check(now().what == What::Working, "помощники ещё работают");
    fire(body("Stop", ",\"last_assistant_message\":\"SECRET\",\"background_tasks\":[{\"type\":\"shell\"}]"));
    check(now().what == What::Done, "закончил");
    fire("не json");
    fire("");
    fire("{\"session_id\":\"..\\\\..\\\\evil\",\"hook_event_name\":\"Stop\",\"cwd\":\"C:\\\\\"}");
    check(QDir(st).entryList(QDir::Files) == QStringList{QStringLiteral("s-1.json")}, "мусор на входе ничего не создаёт");
    fire(body("SessionEnd", ",\"reason\":\"other\""));
    check(!QFile::exists(file), "сессия закрыта — файла нет");

    // Старение и поправка
    using ClaudeSessions::Live;
    using ClaudeSessions::Session;
    const qint64 t = 1800000000000, m = 60000;
    const QList<Session> raw = {{QStringLiteral("w"), {}, What::Working, t - 5 * m}, {QStringLiteral("old"), {}, What::Working, t - 121 * m},
                                {QStringLiteral("q"), {}, What::Waiting, t - 2 * m}, {QStringLiteral("d"), {}, What::Done, t - 200 * m},
                                {QStringLiteral("dead"), {}, What::Waiting, t - m},  {QStringLiteral("esc"), {}, What::Working, t - 9 * m},
                                {QStringLiteral("boot"), {}, What::Done, t - 400 * m}};
    const QHash<QString, Live> live = {{QStringLiteral("dead"), {false, {}, 0}}, {QStringLiteral("esc"), {true, QStringLiteral("idle"), t - 3 * m}}, {QStringLiteral("w"), {true, QStringLiteral("busy"), t - 6 * m}}};
    QStringList ids;
    for (const Session& s : ClaudeSessions::actual(raw, live, t, t - 300 * m))
        ids.append(s.id + QString::number(static_cast<int>(s.what)));
    check(ids == QStringList({QStringLiteral("q1"), QStringLiteral("w0"), QStringLiteral("esc2"), QStringLiteral("d2")}), "старение, закрытые и прерванные сессии");
    return bad;
}
