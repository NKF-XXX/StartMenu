#pragma once
#include <QString>

class QApplication;

// Служебный режим для разработки: StartMenu.exe --render-widgets <папка> [--lang ru|en|…] [--only mixer,sysmon,notes,clock,claudelimits]
// Рисует каждый виджет рядом с меню (src/widgets) в PNG-листы: размеры «мин / по умолчанию / большой / узкий высокий / широкий низкий»,
// тёмная и светлая темы, для микшера — с выдуманными приложениями (0, 3, 12, 35), для лимитов Claude — все состояния.
// Окна не показываются, настоящие настройки, заметки и звук не читаются и не меняются (пути данных — тестовые).
namespace WidgetShots
{
    int run(QApplication& app, const QString& dir);
}
