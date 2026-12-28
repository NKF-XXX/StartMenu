#pragma once
#include <QList>
#include <QString>

struct Settings;

// Единые виджеты: одна сущность, которую можно поставить в меню (src/widgets, Settings::widgets), на панель
// (Settings::taskbarItems) или в оба места. Общие настройки — в Settings (sysmonMetrics, limitsServices).
namespace WidgetCatalog
{
    enum Place { Menu = 1, Panel = 2 };

    struct Entry
    {
        QString uid;           // player, mic, monitor, ailimits
        QString menuId;        // id в WidgetRegistry / Settings::widgets
        QString taskbarKind;   // Taskbar::Kind::id на панели
        QString (*title)() = nullptr;   // название на текущем языке
    };

    const QList<Entry>& all();
    const Entry* find(const QString& uid);
    const Entry* byMenuId(const QString& menuId);
    const Entry* byKind(const QString& taskbarKind);

    // Где стоит виджет: биты Menu (widgets.<menuId>.mode != 0) и Panel (на панели есть элемент taskbarKind)
    int placement(const Settings& s, const QString& uid);
    // Поставить / убрать: меню — режим по умолчанию (справа от меню), если был выключен, или 0; панель — элемент
    // на месте по умолчанию или удалить все такие. Только память: сохраняет вызывающий (s.save() под FileLock).
    // false — нет такого uid.
    bool setPlacement(Settings& s, const QString& uid, int bits);
    constexpr int DefaultMenuMode = 2;   // справа от меню
}
