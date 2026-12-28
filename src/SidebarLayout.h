#pragma once
#include <QList>
#include <QString>

#include "Config.h"
#include "Glyphs.h"
#include "Settings.h"

// Состав боковой панели: порядок, видимость, папки быстрого доступа и свои кнопки. Хранится в Settings (sideLayout / sideCustom);
// пока человек ничего не менял, список пуст и панель выглядит как раньше. Функции чинят список сами: лишнее убирают,
// недостающее (новая папка, новая кнопка) встаёт на своё место по умолчанию — поэтому правки из разных процессов не ломают панель.
namespace SidebarLayout
{
    constexpr int MaxCustom = 8;

    inline const QString IdTiles = QStringLiteral("tiles"), IdApps = QStringLiteral("apps"), IdClipboard = QStringLiteral("clipboard"),
                         IdSound = QStringLiteral("sound"), IdTheme = QStringLiteral("theme"), IdRun = QStringLiteral("run"),
                         IdSettings = QStringLiteral("settings"), IdPower = QStringLiteral("power"), IdSpacer = QStringLiteral("spacer");

    bool isFixed(const QString& id);                  // «Параметры», «Питание» и разделитель: скрыть нельзя
    bool isFolder(const QString& id);
    bool isCustom(const QString& id);
    QString folderId(const Item& folder);
    QString customId(const SideCustom& c);
    const Item* folderOf(const QString& id);          // папка из Config по id; nullptr — такой уже нет
    const SideCustom* customOf(const QString& id);    // своя кнопка из Settings по id
    Item customItem(const SideCustom& c);             // что запускать (для WinShell::launch и значка)

    QList<SideEntry> defaults();                      // как было до настройки: сверху плитки, снизу звук, папки, тема, параметры, «Выполнить», питание
    QList<SideEntry> resolve(const QList<SideEntry>& stored); // пустой список — умолчание
    QList<SideEntry> effective();                     // то, что сейчас на панели (с учётом Settings)
    bool isDefault();                                 // в настройках сейчас умолчание: порядок как раньше, своих кнопок нет

    Glyphs::Kind folderGlyph(const QString& path);    // «Документы» и «Загрузки» — свои значки, остальные — папка
    // Значок кнопки для списка в настройках и эскиза; у своей кнопки с файловым значком — false (значок рисует вызывающий)
    bool glyphOf(const QString& id, Glyphs::Kind* out);
    QString title(const QString& id);                 // человеческое название для списка настроек и меню «⋯»
    // Пары «кнопка панели ↔ виджет»: «Буфер обмена» ↔ виджет «clipboard», «Звук» ↔ виджет «mixer».
    // Единая настройка — режим виджета: он выключен (запись есть и mode 0) — кнопка не показывается. Записи нет — как раньше, кнопка есть.
    QString widgetOf(const QString& buttonId);        // id виджета; пусто — у кнопки виджета нет
    bool widgetAllows(const QString& buttonId);       // false — парный виджет выключен, кнопку не показываем
    QString newCustomId();                            // свободный id для новой кнопки

    // Править панель из самого меню (контекстное меню кнопки): перечитать настройки, изменить, сохранить и сообщить окну настроек.
    void hide(const QString& id);
    bool canMove(const QString& id, int direction);   // есть ли куда двигать: -1 выше, +1 ниже (среди видимых, разделитель не пересекаем)
    void move(const QString& id, int direction);
}
