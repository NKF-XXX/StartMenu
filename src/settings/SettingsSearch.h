#pragma once
#include <QString>

#include "../SearchWords.h"

// Поиск по настройкам «обычными словами»: окончания («уведомление» = «уведомления»), синонимы («отключить» =
// «выключить» = «убрать»), слова-действия не обязательны, для некоторых строк — свои фразы («горячая клавиша»).
namespace SettingsSearch
{
    // Разбор слов общий с поиском в меню (SearchWords.h)
    using SearchWords::normalize;
    using SearchWords::Word;
    using SearchWords::Query;
    using SearchWords::parse;

    // Всё уже через normalize()
    struct Doc
    {
        QString title, section, keywords, text; // text — пояснение и «чья настройка»
        QString extra;                  // фразы, которыми эту строку спрашивают (extraFor)
    };
    int score(const Query& q, const Doc& d);     // -1 — не подходит
    int closeness(const Query& q, const Doc& d); // сколько слов нашлось или похоже — для «похожего», когда точного нет

    QString extraFor(const QString& rowId);      // фразы строки на языке интерфейса
    bool asksChanged(const QString& text);       // «изменено», «вернуть настройку» — показать изменённые
}
