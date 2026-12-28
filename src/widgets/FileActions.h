#pragma once
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QMenu>
#include <QUrl>

#include "../Lang.h"
#include "../Shell.h"

// Общие пункты меню файла (виджеты «Недавние» и «Полка»)
namespace FileActions
{
struct Ids
{
    QAction* open = nullptr;
    QAction* folder = nullptr;
    QAction* copy = nullptr;
};

inline Ids add(QMenu& menu)
{
    Ids ids;
    ids.open = menu.addAction(TXT("Открыть"));
    ids.folder = menu.addAction(TXT("Показать в папке"));
    ids.copy = menu.addAction(TXT("Копировать путь"));
    return ids;
}

inline void run(const Ids& ids, const QAction* chosen, const QString& path, const QUrl& openUrl)
{
    if (!chosen)
        return;
    if (chosen == ids.open)
        QDesktopServices::openUrl(openUrl);
    else if (chosen == ids.folder)
        WinShell::showInFolder(path);
    else if (chosen == ids.copy)
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
}
}
