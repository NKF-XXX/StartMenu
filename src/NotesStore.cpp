#include "NotesStore.h"
#include "Config.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <functional>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace Notes
{
    namespace
    {
        QString s_test;
        const QString Id = QStringLiteral("id"), Text = QStringLiteral("text"), Done = QStringLiteral("done");

        struct Doc
        {
            QJsonObject root;        // незнакомые ключи сохраняются как есть
            QList<QJsonObject> tasks;
            bool ok = true;
        };

        // С разрешением на замену файла: иначе чтение в одном процессе срывало бы запись в другом
        bool readBytes(const QString& file, QByteArray& data)
        {
            data.clear();
            const std::wstring w = QDir::toNativeSeparators(file).toStdWString();
            for (int attempt = 0; attempt < 10; ++attempt)
            {
                const HANDLE h = CreateFileW(w.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    const DWORD err = GetLastError();
                    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
                        return true; // файла ещё нет
                    Sleep(20);
                    continue;
                }
                char buf[65536];
                DWORD got = 0;
                BOOL ok = TRUE;
                while ((ok = ReadFile(h, buf, sizeof buf, &got, nullptr)) && got > 0)
                    data.append(buf, static_cast<qsizetype>(got));
                CloseHandle(h);
                return ok != FALSE;
            }
            return false;
        }

        Doc read()
        {
            Doc d;
            const QString file = path();
            QByteArray raw;
            if (!readBytes(file, raw))
            {
                d.ok = false;
                return d;
            }
            if (raw.startsWith("\xEF\xBB\xBF")) // правили в Блокноте
                raw.remove(0, 3);
            if (raw.trimmed().isEmpty())
                return d;
            QJsonParseError err;
            const QJsonDocument json = QJsonDocument::fromJson(raw, &err);
            d.ok = err.error == QJsonParseError::NoError && json.isObject();
            if (d.ok)
            {
                d.root = json.object();
                const QJsonValue note = d.root.value(QLatin1String("note")), tasks = d.root.value(QLatin1String("tasks"));
                d.ok = (note.isUndefined() || note.isString()) && (tasks.isUndefined() || tasks.isArray());
                QHash<QString, int> seen;
                QSet<QString> ids;
                for (const QJsonValue& v : tasks.toArray())
                {
                    if (!v.isObject())
                    {
                        d.ok = false;
                        break;
                    }
                    QJsonObject t = v.toObject();
                    QString id = t.value(Id).toString();
                    if (id.isEmpty())
                    {
                        // Старый файл без id: одинаковый у всех процессов, пока его не записали
                        const QString text = t.value(Text).toString();
                        id = QLatin1Char('h') + QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex().left(10))
                             + QLatin1Char('-') + QString::number(seen[text]++);
                    }
                    while (ids.contains(id))
                        id += QLatin1Char('+');
                    ids.insert(id);
                    t.insert(Id, id);
                    d.tasks.append(t);
                }
            }
            if (!d.ok && !QFileInfo::exists(file + QStringLiteral(".broken")))
                QFile::copy(file, file + QStringLiteral(".broken"));
            return d;
        }

        Data data(const Doc& d)
        {
            Data out;
            out.ok = d.ok;
            if (!d.ok)
                return out;
            out.note = d.root.value(QLatin1String("note")).toString();
            for (const QJsonObject& t : d.tasks)
                out.tasks.append({t.value(Id).toString(), t.value(Text).toString(), t.value(Done).toBool()});
            return out;
        }

        int find(const Doc& d, const QString& id)
        {
            for (int i = 0; i < d.tasks.size(); ++i)
                if (d.tasks[i].value(Id).toString() == id)
                    return i;
            return -1;
        }

        QJsonObject newTask(const QString& text)
        {
            return QJsonObject{{Id, QUuid::createUuid().toString(QUuid::Id128).left(10)}, {Text, text}, {Done, false}};
        }

        // op: true — документ изменён и его надо записать
        bool edit(Data* out, const std::function<bool(Doc&)>& op)
        {
            const QString file = path();
            QDir().mkpath(QFileInfo(file).absolutePath());
            QLockFile lock(file + QStringLiteral(".lock"));
            lock.setStaleLockTime(5000);
            if (!lock.tryLock(2000))
                return false;
            Doc d = read();
            if (!d.ok)
            {
                if (out)
                    *out = data(d);
                return false;
            }
            if (op(d))
            {
                QJsonArray tasks;
                for (const QJsonObject& t : std::as_const(d.tasks))
                    tasks.append(t);
                d.root.insert(QLatin1String("tasks"), tasks);
                if (!d.root.contains(QLatin1String("note")))
                    d.root.insert(QLatin1String("note"), QString());
                keepBackup(file);
                const QByteArray bytes = QJsonDocument(d.root).toJson(QJsonDocument::Indented);
                bool written = false;
                for (int attempt = 0; !written && attempt < 5; ++attempt)
                {
                    if (attempt)
                        Sleep(30); // антивирус или синхронизация держат файл долю секунды
                    QSaveFile f(file);
                    written = f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
                }
                if (!written)
                    return false;
            }
            if (out)
                *out = data(d);
            return true;
        }
    }

    int Data::open() const
    {
        return static_cast<int>(std::count_if(tasks.cbegin(), tasks.cend(), [](const Task& t) { return !t.done; }));
    }

    QString Data::firstOpen() const
    {
        for (const Task& t : tasks)
            if (!t.done)
                return t.text;
        return {};
    }

    QString path()
    {
        return s_test.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/notes.json") : s_test;
    }
    void setTestPath(const QString& file) { s_test = file; }

    Data load() { return data(read()); }

    bool add(const QString& text, Data* out)
    {
        const QString t = text.trimmed();
        return !t.isEmpty() && edit(out, [&t](Doc& d) {
            d.tasks.append(newTask(t));
            return true;
        });
    }

    bool setDone(const QString& id, bool done, Data* out)
    {
        return edit(out, [&](Doc& d) {
            const int i = find(d, id);
            if (i < 0 || d.tasks[i].value(Done).toBool() == done)
                return false;
            d.tasks[i].insert(Done, done);
            return true;
        });
    }

    bool setText(const QString& id, const QString& text, Data* out)
    {
        const QString t = text.trimmed();
        return !t.isEmpty() && edit(out, [&](Doc& d) {
            const int i = find(d, id);
            if (i < 0)
                d.tasks.append(newTask(t));
            else if (d.tasks[i].value(Text).toString() == t)
                return false;
            else
                d.tasks[i].insert(Text, t);
            return true;
        });
    }

    bool remove(const QString& id, QList<Removed>& removed, Data* out)
    {
        QList<Removed> took;
        const bool ok = edit(out, [&](Doc& d) {
            const int i = find(d, id);
            if (i < 0)
                return false;
            took.append({i, d.tasks.takeAt(i)});
            return true;
        });
        if (ok)
            removed = took;
        return ok;
    }

    bool clearDone(QList<Removed>& removed, Data* out)
    {
        QList<Removed> took;
        const bool ok = edit(out, [&](Doc& d) {
            for (int i = static_cast<int>(d.tasks.size()) - 1; i >= 0; --i)
                if (d.tasks[i].value(Done).toBool())
                    took.prepend({i, d.tasks.takeAt(i)});
            return !took.isEmpty();
        });
        if (ok)
            removed = took;
        return ok;
    }

    bool restore(const QList<Removed>& removed, Data* out)
    {
        return edit(out, [&](Doc& d) {
            bool changed = false;
            for (const Removed& r : removed) // по возрастанию: каждая встаёт на своё место
                if (find(d, r.task.value(Id).toString()) < 0)
                {
                    d.tasks.insert(qMin(r.row, static_cast<int>(d.tasks.size())), r.task);
                    changed = true;
                }
            return changed;
        });
    }

    bool setNote(const QString& mine, const QString& base, Data* out)
    {
        return edit(out, [&](Doc& d) {
            const QString fresh = d.root.value(QLatin1String("note")).toString();
            if (mine == fresh || mine == base)
                return false;
            QString result = mine;
            if (fresh != base && !mine.contains(fresh))
                result = fresh.contains(mine) ? fresh : mine + QStringLiteral("\n\n") + fresh;
            if (result == fresh)
                return false;
            d.root.insert(QLatin1String("note"), result);
            return true;
        });
    }

    void Field::apply(const QString& fileNote)
    {
        if (dirty())
            return; // при записи обе версии сложатся
        if (fileNote != m_base)
        {
            const int at = m_edit->textCursor().position();
            const bool was = m_edit->blockSignals(true);
            m_edit->setPlainText(fileNote);
            m_edit->blockSignals(was);
            QTextCursor c = m_edit->textCursor();
            c.setPosition(qMin(at, static_cast<int>(m_edit->toPlainText().size())));
            m_edit->setTextCursor(c);
            m_base = fileNote;
        }
        m_shown = m_edit->toPlainText(); // поле само меняет переводы строк и неразрывные пробелы
    }

    bool Field::dirty() const { return m_edit && m_edit->toPlainText() != m_shown; }

    bool Field::save(Data* out)
    {
        if (!dirty())
            return true;
        const QString mine = m_edit->toPlainText();
        Data d;
        const bool ok = setNote(mine, m_base, &d);
        if (ok)
        {
            m_base = m_shown = mine;
            apply(d.note);
        }
        if (out)
            *out = d;
        return ok;
    }

    Watcher::Watcher(QObject* parent) : QObject(parent)
    {
        const QString file = path(), dir = QFileInfo(file).absolutePath();
        QDir().mkpath(dir);
        auto* fs = new QFileSystemWatcher(this);
        fs->addPath(dir);
        if (QFileInfo::exists(file))
            fs->addPath(file);
        auto* wait = new QTimer(this);
        wait->setSingleShot(true);
        wait->setInterval(80);
        QByteArray now;
        readBytes(file, now);
        // Рядом пишутся другие файлы виджетов — поэтому сравниваем само содержимое
        connect(wait, &QTimer::timeout, this, [this, fs, file, last = now]() mutable {
            if (QFileInfo::exists(file) && !fs->files().contains(file))
                fs->addPath(file); // QSaveFile подменяет файл — слежение за прежним пропадает
            QByteArray bytes;
            if (!readBytes(file, bytes) || bytes == last)
                return;
            last = bytes;
            emit changed();
        });
        const auto kick = [wait] { wait->start(); };
        connect(fs, &QFileSystemWatcher::directoryChanged, wait, kick);
        connect(fs, &QFileSystemWatcher::fileChanged, wait, kick);
    }

    QStringList selfTest()
    {
        QStringList bad;
        const auto check = [&bad](bool ok, const char* what) {
            if (!ok)
                bad << QStringLiteral("заметки: ") + QString::fromUtf8(what);
        };
        QTemporaryDir tmp;
        const QString was = s_test;
        setTestPath(tmp.filePath(QStringLiteral("notes.json")));
        const auto write = [](const QByteArray& b) {
            QFile f(path());
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(b);
        };
        const auto bytes = [] {
            QByteArray b;
            readBytes(path(), b);
            return b;
        };
        const auto texts = [](const Data& d) {
            QStringList out;
            for (const Task& t : d.tasks)
                out << t.text + (t.done ? QStringLiteral("+") : QString());
            return out.join(QLatin1Char(' '));
        };

        check(load().ok && load().tasks.isEmpty(), "нет файла — пусто и без ошибки");
        // Старый формат без id и незнакомые ключи
        write(R"({"note":"n","x":7,"tasks":[{"text":"a","done":true},{"text":"b","done":false,"y":1},{"text":"a","done":false}]})");
        const Data first = load(), second = load();
        check(first.ok && texts(first) == QLatin1String("a+ b a") && first.note == QLatin1String("n"), "старый файл читается");
        check(first.tasks[0].id == second.tasks[0].id && first.tasks[0].id != first.tasks[2].id, "id без записи устойчивы и различны");

        // Два «редактора» с одной старой копией: каждый меняет своё, ничего не теряется
        Data d;
        check(setDone(first.tasks[1].id, true, &d), "отметка");
        check(add(QStringLiteral("c"), &d), "добавление вторым");
        check(setText(first.tasks[2].id, QStringLiteral("a2"), &d) && texts(d) == QLatin1String("a+ b+ a2 c"), "правки двух окон сложились");
        check(bytes().contains("\"x\": 7") && bytes().contains("\"y\": 1"), "незнакомые ключи целы");

        QList<Removed> removed;
        check(clearDone(removed, &d) && texts(d) == QLatin1String("a2 c") && removed.size() == 2, "«Убрать сделанные»");
        add(QStringLiteral("e"));
        check(restore(removed, &d) && texts(d) == QLatin1String("a+ b+ a2 c e"), "«Вернуть» на свои места");
        check(restore(removed, &d) && texts(d) == QLatin1String("a+ b+ a2 c e"), "повторный «Вернуть» не двоит");
        QList<Removed> one;
        check(remove(d.tasks[3].id, one, &d) && texts(d) == QLatin1String("a+ b+ a2 e"), "крестик");
        check(setText(one.value(0).task.value(Id).toString(), QStringLiteral("c2"), &d) && texts(d) == QLatin1String("a+ b+ a2 e c2"), "правка убранной в другом окне не пропала");
        check(setDone(QStringLiteral("нет"), true, &d) && d.tasks.size() == 5, "отметка убранной — ничего");

        check(setNote(QStringLiteral("мой"), QStringLiteral("n"), &d) && d.note == QStringLiteral("мой"), "заметка");
        check(setNote(QStringLiteral("n"), QStringLiteral("n"), &d) && d.note == QStringLiteral("мой"), "не трогал — чужое остаётся");
        check(setNote(QStringLiteral("другой"), QStringLiteral("n"), &d) && d.note.contains(QStringLiteral("мой")) && d.note.contains(QStringLiteral("другой")),
              "правили в двух местах — сохранены обе версии");

        for (const QByteArray& broken : {QByteArray("{\"note\":\"важное\",\"tasks\":["), QByteArray("[1,2]"), QByteArray("{\"tasks\":5}"), QByteArray(16, '\0')})
        {
            write(broken);
            QList<Removed> none;
            check(!load().ok && !add(QStringLiteral("z")) && !setNote(QStringLiteral("z"), {}) && !clearDone(none) && !setDone(QStringLiteral("a"), true)
                      && bytes() == broken,
                  "битый файл не перезаписан");
        }
        check(QFileInfo::exists(path() + QStringLiteral(".broken")), "копия битого файла");
        write(QByteArray());
        check(load().ok && add(QStringLiteral("z"), &d) && texts(d) == QLatin1String("z"), "пустой файл — как новый");
        s_test = was;
        return bad;
    }
}
