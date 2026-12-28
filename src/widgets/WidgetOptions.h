#pragma once
#include "../Settings.h"

#include <QStringList>
#include <functional>

class QMenu;
class WidgetBase;

// Главные параметры виджета прямо в меню правой кнопки: галочки, от которых меню не закрывается.
// Одни и те же в «Пуске», на рабочем столе и на панели; хранятся в общих настройках.
namespace WidgetOptions
{
    // Записать общие настройки и попросить меню, стол и панель их перечитать
    bool change(const std::function<void(Settings&)>& edit);

    void addTop(QMenu& menu, WidgetBase* w);                          // быстрые действия виджета, его галочки и черта
    bool add(QMenu& menu, const QString& id, bool panel = false);     // только галочки; false — у виджета их нет
    QStringList selfTest();                                           // --selftest-menu, настройки только во временном файле
}
