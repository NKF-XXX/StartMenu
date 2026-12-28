#pragma once
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

// Последние файлы программы для меню её значка: из «Недавних» Windows, файл относим к программе, которая его открывает.
// Только чтение, в фоне; выключено вместе с «Недавними» в Windows или в наших настройках — файлы не читаются.
namespace RecentFiles
{
    struct File
    {
        QString name, path, exe;   // exe — имя файла программы строчными («notepad.exe»)
        QDateTime used;
    };
    void refresh();                                   // не чаще раза в 20 с
    QList<File> forProgram(const QString& exe, int max = 5);
    QList<File> pick(const QList<File>& all, const QString& exe, int max);
    QStringList selfTest();
}
