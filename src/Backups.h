#pragma once
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>

// Резервные копии плиток и групп (items.json).
// Раз в день перед сохранением — копия в %APPDATA%/StartMenu/backups, хранятся последние 7.
namespace Backups
{
struct Entry
{
    QString file;
    QDateTime time;
};

QString dir();
void daily(const QString& itemsPath);       // вызывается перед каждым сохранением items.json
QList<Entry> list();                         // новые сверху
bool isValidMenuFile(const QString& file);  // это действительно файл меню StartMenu?
bool exportTo(const QString& file);          // «Сохранить меню в файл…»
bool restore(const QString& file);           // подменить текущее меню; текущее сначала уходит в копии

// «Сохранить всё»: тот же файл меню, а рядом настройки вида и панели — ключом «settings».
// Личное (календарь, аватар, согласия) и служебное этого компьютера не пишется.
QJsonObject pack(QJsonObject items, const QJsonObject& settings);
QJsonObject mergeSettings(const QJsonObject& mine, const QJsonObject& theirs); // своё личное остаётся своим
bool hasSettings(const QString& file);
bool exportAll(const QString& file);
bool snapshot();                             // полная копия в папку копий (full-….json), хранятся последние 7
bool restoreAll(const QString& file);        // меню и настройки; прежнее целиком — в копии (full-….json)
}
