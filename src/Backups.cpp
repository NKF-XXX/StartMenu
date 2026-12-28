#include "Backups.h"
#include "Config.h"
#include "Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <windows.h>

namespace
{
constexpr int kKeep = 7;

void prune()
{
    QDir d(Backups::dir());
    const QFileInfoList files = d.entryInfoList({QStringLiteral("items-*.json")}, QDir::Files, QDir::Time);
    for (int i = kKeep; i < files.size(); ++i)
        QFile::remove(files[i].absoluteFilePath());
}

QString itemsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/items.json");
}

const QString kSettings = QStringLiteral("settings");

const QStringList& privateKeys()
{
    static const QStringList keys{QStringLiteral("calendarLink"), QStringLiteral("avatarPath"), QStringLiteral("limitsConsent"),
                                  QStringLiteral("limitsConsentMigrated"), QStringLiteral("limitsServices"), QStringLiteral("clipboardHistory"),
                                  QStringLiteral("countdownMain"), QStringLiteral("islandsWidgetOff"), QStringLiteral("lastSeenVersion"), QStringLiteral("hiddenUpdate"),
                                  QStringLiteral("lastAutoUpdate")};
    return keys;
}

bool writeObject(const QString& path, const QJsonObject& o)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(o).toJson());
    return f.commit();
}
}

namespace Backups
{
QString dir()
{
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/backups");
    QDir().mkpath(d);
    return d;
}

void daily(const QString& path)
{
    if (!QFile::exists(path))
        return;
    const QString copy = dir() + QStringLiteral("/items-%1.json").arg(QDate::currentDate().toString(Qt::ISODate));
    if (QFile::exists(copy))
        return; // сегодня копия уже есть
    QFile::copy(path, copy);
    prune();
}

QList<Entry> list()
{
    QList<Entry> out;
    // items-… — раз в день, только меню; full-… — «Сделать копию сейчас» и то, что было до загрузки: меню с настройками
    const QFileInfoList files = QDir(dir()).entryInfoList({QStringLiteral("items-*.json"), QStringLiteral("full-*.json")}, QDir::Files, QDir::Time);
    for (const QFileInfo& fi : files)
        out.append({fi.absoluteFilePath(), fi.lastModified()});
    return out;
}

bool isValidMenuFile(const QString& file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 32 * 1024 * 1024)
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isObject() && (doc.object().contains(QStringLiteral("layouts")) || doc.object().contains(QStringLiteral("groups")));
}

bool exportTo(const QString& file)
{
    QFile::remove(file);
    return QFile::copy(itemsPath(), file);
}

bool restore(const QString& file)
{
    if (!isValidMenuFile(file))
        return false;
    QFile src(file);
    if (!src.open(QIODevice::ReadOnly))
        return false;
    QJsonObject menu = QJsonDocument::fromJson(src.readAll()).object();
    menu.remove(kSettings); // файл «Сохранить всё»: настройки — отдельно

    const FileLock lock;
    // Текущее меню — в копии с отметкой времени, чтобы восстановление тоже можно было отменить
    const QString now = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss"));
    QFile::copy(itemsPath(), dir() + QStringLiteral("/items-%1.json").arg(now));
    prune();
    if (!writeObject(itemsPath(), menu))
        return false;
    // Открытое меню перечитает плитки
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.Items"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
    return true;
}

QJsonObject pack(QJsonObject items, const QJsonObject& settings)
{
    QJsonObject clean = settings;
    for (const QString& k : privateKeys())
        clean.remove(k);
    items.insert(kSettings, clean);
    return items;
}

QJsonObject mergeSettings(const QJsonObject& mine, const QJsonObject& theirs)
{
    QJsonObject out = theirs;
    for (const QString& k : privateKeys())
        if (mine.contains(k))
            out.insert(k, mine.value(k));
        else
            out.remove(k);
    return out;
}

bool hasSettings(const QString& file)
{
    return isValidMenuFile(file) && !readJsonFile(file).value(kSettings).toObject().isEmpty();
}

bool exportAll(const QString& file)
{
    bool badItems = false, badSettings = false;
    const QJsonObject items = readJsonOrBackup(itemsPath(), &badItems), settings = readJsonOrBackup(Settings::filePath(), &badSettings);
    return !badItems && !badSettings && !items.isEmpty() && !settings.isEmpty() && writeObject(file, pack(items, settings));
}

bool snapshot()
{
    const QString now = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss"));
    if (!exportAll(dir() + QStringLiteral("/full-%1.json").arg(now)))
        return false;
    const QFileInfoList old = QDir(dir()).entryInfoList({QStringLiteral("full-*.json")}, QDir::Files, QDir::Time);
    for (int i = kKeep; i < old.size(); ++i)
        QFile::remove(old[i].absoluteFilePath());
    return true;
}

bool restoreAll(const QString& file)
{
    if (!hasSettings(file) || !snapshot()) // не сохранилось прежнее — ничего не трогаем
        return false;
    const QJsonObject theirs = readJsonFile(file).value(kSettings).toObject();
    {
        const FileLock lock;
        bool failed = false;
        const QJsonObject mine = readJsonOrBackup(Settings::filePath(), &failed);
        if (failed || !writeObject(Settings::filePath(), mergeSettings(mine, theirs)))
            return false;
    }
    return restore(file);
}
}
