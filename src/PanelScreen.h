#pragma once
#include <QList>
#include <QString>
#include <QStringList>

class QScreen;

// Панель на других мониторах. Каждая — свой процесс (--taskbar --screen <имя>): сбой одной не задевает остальные.
// Номер монитора (HMONITOR) после сна и переподключения бывает новым, поэтому нигде не хранится: каждый раз ищем по имени.
namespace PanelScreen
{
    inline constexpr const wchar_t* MainTitle = L"StartMenu Taskbar";
    inline constexpr const wchar_t* MoreTitle = L"StartMenu Taskbar 2";
    enum Mode { AsWindows = 0, Mirror, OnlyStart, OwnItems }; // Settings::taskbarScreens
    enum Tell { Reload = 0, Quit };

    void setDevice(const QString& name); // этот процесс — панель монитора «\\.\DISPLAY2»
    bool second();                       // не на основном мониторе
    QStringList extra();                 // имена всех мониторов, кроме основного
    quintptr monitor();                  // монитор этой панели сейчас; 0 — отключён или стал основным
    const QScreen* screenOf(quintptr monitor);

    void mark(quintptr hwnd, quintptr monitor); // пометить окно второй панели её монитором
    QList<quintptr> shown();                    // мониторы, где вторая панель действительно на экране
    quintptr panelOn(quintptr monitor);         // окно нашей панели на мониторе (0 — нет)
    int tell(Tell what, unsigned long pid = 0); // сообщить вторым панелям (pid — только этой)
    int forward(unsigned message, quintptr w, qintptr l); // переслать им сообщение
    unsigned message();
    bool menuHere();                            // открытое меню «Пуск» — на мониторе этой панели

    // Показывать ли окно на панели. apps: 0 — все окна везде, 1 — на основной все, на других только свои, 2 — на каждой только свои.
    // orphan — монитора окна больше нет: оно достаётся основной панели
    bool showsWindow(int apps, bool secondPanel, bool sameMonitor, bool orphan);
}
