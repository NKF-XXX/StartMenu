#pragma once
#include <QList>
#include <QString>

class QWidget;
class WidgetBase;
class PreviewWidget;

// Описание виджета для меню и окна настроек. Окно настроек сами виджеты не создаёт — ему хватает описания.
struct WidgetInfo
{
    QString id;                                  // ключ в settings.json; после выпуска не менять
    QString (*title)() = nullptr;                // название (через TXT — на текущем языке)
    QString (*description)() = nullptr;          // одна строка пояснения для окна настроек
    QString (*keywords)() = nullptr;             // слова для поиска в настройках через пробел
    WidgetBase* (*create)(QWidget* owner) = nullptr;
    PreviewWidget* (*preview)(int mode) = nullptr;   // картинка для карточек «выкл/слева/справа/свободно»; nullptr — без картинок
};

// Список всех виджетов. Порядок важен: в нём боковые виджеты встают колонкой сверху вниз и идут группы в настройках.
namespace WidgetRegistry
{
    const QList<WidgetInfo>& all();
    const WidgetInfo* find(const QString& id);
}
