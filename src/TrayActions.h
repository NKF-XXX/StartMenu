#pragma once
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <functional>

struct TrayApp;

// Значки трея, до которых родным путём не достучаться: знания о конкретных приложениях, выбор действия левого клика
// и диагностика (--tray-diag). Без внедрения в чужие процессы: только окна, процессы и реестр на чтение.
namespace TrayActions
{
    // Действие для значка: target запускается как пункт меню «Пуск» (путь exe или shell:AppsFolder\ID).
    struct Action
    {
        QString title; // строка меню (уже переведённая)
        QString target;
    };

    // Действия для известных приложений по имени exe (нижний регистр). Первое — действие левого клика. Пункт есть, только если
    // его цель установлена: exists(цель) — файл или shell:AppsFolder\ID. programFiles — папка Program Files.
    // Чистая функция (для --selftest-taskbar).
    QList<Action> knownActionsFor(const QString& exeName, const QString& programFiles, const std::function<bool(const QString&)>& exists);
    // То же с проверкой наличия на этом компьютере.
    QList<Action> knownActions(const QString& exePath);

    // Левый клик по значку трея, когда приложению клик не передать (значок из реестра или родной не ответил).
    //   Window — окно приложения вперёд; Known — первое действие из таблицы;
    //   Menu — процесс работает, но окна приложения у него нет и действия нет: меню значка (повторный запуск фонового процесса
    //          ничего не покажет); Launch — запуск exe (у обычных приложений показывает окно уже работающего экземпляра).
    enum class LeftClick { Window, Known, Menu, Launch };
    LeftClick chooseTrayLeftClick(bool hasWindow, bool hasKnown, bool runningWithoutAppWindow);

    // Окно «приложения» (его можно показать повторным запуском): видимое не инструментальное или скрытое главное окно
    // (без владельца, с заголовком и рамкой/системным меню). Служебные окна-слушатели фоновых процессов — нет. Чистая функция.
    bool isAppWindow(quint32 style, quint32 exStyle, bool hasTitle, bool owned, bool visible);
    // Есть ли окно приложения у какого-нибудь процесса с этим exe (сверка по имени файла).
    bool exeHasAppWindow(const QString& exePath);
    // Левый клик по значку реестра покажет меню значка вместо запуска (LeftClick::Menu).
    bool leftClickShowsMenu(const TrayApp& a);

    // Уровень целостности по RID (SECURITY_MANDATORY_*_RID): «low», «medium», «high», «system»…
    QString integrityName(quint32 rid);
    // Сообщения от нас (ourRid) процессу с уровнем targetRid режет UIPI, если он выше и сам не разрешил сообщение.
    bool uipiBlocks(quint32 ourRid, quint32 targetRid);

    // Путь exe любого процесса, даже системного (OpenProcess запрещён): NtQuerySystemInformation(SystemProcessIdInformation).
    QString processImagePath(quint32 pid);
    // «\Device\HarddiskVolume3\a\b.exe» -> «C:\a\b.exe» по списку (буква диска, устройство). Чистая функция.
    QString ntToDosPath(const QString& ntPath, const QList<QPair<QString, QString>>& devices);

    // --tray-diag: окна, права и сессии процессов с этими именами exe; кто знает значок (Shell_NotifyIconGetRect по UID из реестра);
    // probe — отправить каждому окну TaskbarCreated (SendMessageTimeout, 300 мс) и записать ответ или ошибку (5 — отказ UIPI).
    QStringList diag(const QStringList& exeNames, bool probe);
}
