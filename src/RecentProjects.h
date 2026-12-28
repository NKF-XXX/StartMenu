#pragma once
#include <QDateTime>
#include <QImage>
#include <QList>
#include <QObject>
#include <QString>

#include "Config.h"

class QAction;
class QMenu;

// Недавние проекты Unreal Engine и After Effects. Файлы программ только читаются, чтение — в фоне, результат — в кэше.
//
//   RecentProjects::refresh();                                  // перечитать (не чаще раза в 20 с)
//   const auto list = RecentProjects::forProgram(exePath, 3);   // из кэша, не блокирует
//   connect(RecentProjects::notifier(), &RecentProjects::Notifier::changed, …);   // список обновился
//   RecentProjects::open(list[0]);
namespace RecentProjects
{
    enum class App { None, Unreal, AfterEffects };

    struct Project
    {
        App app = App::None;
        QString name;        // Unreal — имя без «.uproject», After Effects — имя файла с «.aep»
        QString path;        // полный путь; в списке только существующие файлы
        QDateTime opened;    // местное время; может быть пустым
        QString engine;      // Unreal: версия редактора, открывавшего проект («5.7»)
        QString thumbnail;   // Unreal: Saved\AutoScreenshot.png, если есть
        QImage preview;      // та же миниатюра, уже прочитанная и уменьшенная
    };

    class Notifier : public QObject
    {
        Q_OBJECT
    signals:
        void changed();
    };
    Notifier* notifier();

    // Что за программа — по пути к exe или по названию («Adobe After Effects 2026», «Unreal Editor»)
    App appOf(const QString& exeOrName);

    // Недавние проекты программы, новые первыми. У Unreal с версией в пути (UE_5.7) — только этой версии.
    QList<Project> forProgram(const QString& exeOrName, int max = 3);
    QList<Project> all();                       // все, новые первыми
    void refresh(bool force = false);
    Item toItem(const Project& p);              // ярлык на файл проекта
    void open(const Project& p);                // открыть связанной программой (Unreal — нужной версией движка)
    // Меню программы: сверху «Недавние проекты» и черта; у остальных программ ничего не добавляет
    using MenuEntries = QList<std::pair<QAction*, Project>>;
    MenuEntries addToMenu(QMenu& menu, const Item& program, int max = 5);
    bool openChosen(const MenuEntries& entries, const QAction* chosen); // true — выбрали проект, он открывается
    QString when(const QDateTime& t);           // «сегодня», «вчера», «18.12»

    // Где искать (подменяется в самопроверке)
    struct Sources
    {
        QString unreal;   // %LOCALAPPDATA%\UnrealEngine
        QString ae;       // %APPDATA%\Adobe\After Effects
        QString recent;   // %APPDATA%\Microsoft\Windows\Recent — запасной источник
    };
    Sources systemSources();
    QList<Project> scan(const Sources& from);   // синхронное чтение, без кэша
    void setFake(const QList<Project>& list);   // выдуманные проекты для снимков и проверок: чтение отключается
}
