#include "PanelShelf.h"
#include "Shell.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
// Вызывать под замком
bool load(const QString& file, QJsonObject& obj, QStringList& out)
{
    obj = {};
    out.clear();
    if (!QFileInfo::exists(file))
        return true; // полки ещё не было
    QFile f(file);
    QJsonParseError err{};
    const QJsonDocument doc = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll(), &err) : QJsonDocument();
    if (!f.isOpen() || err.error != QJsonParseError::NoError || !doc.isObject())
    {
        // Файл держит антивирус/OneDrive или он битый: поверх не пишем, а копию оставляем в .bak
        f.close();
        const QString bak = file + QStringLiteral(".bak");
        if (!QFileInfo::exists(bak))
            QFile::copy(file, bak);
        WinShell::log(QStringLiteral("полка файлов: не удалось прочитать shelf.json — изменения не сохраняются"));
        return false;
    }
    obj = doc.object();
    QSet<QString> seen;
    for (const QJsonValue& v : obj.value(QStringLiteral("items")).toArray())
    {
        const QString p = v.toString();
        if (p.isEmpty() || seen.contains(p.toLower()) || out.size() >= ShelfStore::MaxItems)
            continue;
        seen.insert(p.toLower());
        out.append(p);
    }
    return true;
}
}

namespace ShelfStore
{
QString filePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/shelf.json");
}

bool read(const QString& file, QStringList& out)
{
    if (!QFileInfo::exists(file))
    {
        out.clear();
        return true;
    }
    QLockFile lock(file + QStringLiteral(".lock"));
    if (!lock.tryLock(500))
        return false;
    QJsonObject obj;
    QStringList list;
    if (!load(file, obj, list))
        return false;
    out = list;
    return true;
}

bool edit(const QString& file, const std::function<void(QStringList&)>& change, QStringList* result)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QLockFile lock(file + QStringLiteral(".lock"));
    if (!lock.tryLock(1000))
        return false;
    QJsonObject obj;
    QStringList list;
    if (!load(file, obj, list))
        return false;
    const QStringList was = list;
    change(list);
    if (list != was)
    {
        obj.insert(QStringLiteral("items"), QJsonArray::fromStringList(list));
        const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
        bool ok = false;
        for (int attempt = 0; attempt < 5 && !ok; ++attempt) // замену на миг может не дать антивирус
        {
            QSaveFile f(file);
            ok = f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
            if (!ok)
                QThread::msleep(20);
        }
        if (!ok)
            return false;
    }
    if (result)
        *result = list;
    return true;
}

bool add(const QString& file, const QStringList& paths, QStringList* result)
{
    return edit(file, [&paths](QStringList& list) {
        QSet<QString> have;
        for (const QString& p : std::as_const(list))
            have.insert(p.toLower());
        for (const QString& raw : paths)
        {
            if (raw.isEmpty() || list.size() >= MaxItems)
                continue;
            const QString p = QDir::cleanPath(QFileInfo(raw).absoluteFilePath());
            if (have.contains(p.toLower()))
                continue;
            have.insert(p.toLower());
            list.append(p);
        }
    }, result);
}

bool remove(const QString& file, const QString& path, QStringList* result)
{
    return edit(file, [&path](QStringList& list) { list.removeIf([&path](const QString& p) { return p.compare(path, Qt::CaseInsensitive) == 0; }); }, result);
}

bool clear(const QString& file, QStringList* result)
{
    return edit(file, [](QStringList& list) { list.clear(); }, result);
}

QString stamp(const QString& file)
{
    const QFileInfo fi(file);
    return fi.exists() ? QString::number(fi.lastModified().toMSecsSinceEpoch()) + QLatin1Char(':') + QString::number(fi.size()) : QString();
}
}

namespace PanelDrag
{
// Последний ввод получил не наш процесс (кнопку держит источник перетаскивания), поэтому SetForegroundWindow могут отклонить.
// Тогда — SwitchToThisWindow (как Alt+Tab). Очереди ввода не соединяем: это сбило бы чужое перетаскивание
void activate(quintptr hwnd)
{
    const HWND h = reinterpret_cast<HWND>(hwnd);
    if (!IsWindow(h))
        return;
    if (IsIconic(h))
        ShowWindowAsync(h, SW_RESTORE);
    const HWND popup = GetLastActivePopup(h);
    const HWND target = popup && IsWindowVisible(popup) ? popup : h;
    if (GetForegroundWindow() == target)
        return;
    if (!SetForegroundWindow(target))
        SwitchToThisWindow(target, TRUE);
}
}
