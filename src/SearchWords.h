#pragma once
#include <QList>
#include <QString>
#include <QStringList>

// Разбор запроса «обычными словами» — общий для поиска в меню и в настройках: окончания («уведомление» = «уведомления»),
// синонимы («отключить» = «выключить» = «убрать»), пустые слова («как», «где») отбрасываются.
// Списки слов переводятся вместе с интерфейсом: у каждого языка свои.
namespace SearchWords
{
    QString normalize(QString s);       // нижний регистр, ё → е, знаки препинания — пробелы
    QString stem(const QString& word);  // слово без окончания
    QStringList words(const QString& s);

    struct Word
    {
        QString raw;                    // как набрано
        QStringList stems;              // основа и синонимы
    };
    struct Query
    {
        QList<Word> need;               // должны найтись все
        QList<Word> optional;           // действия («выключить», «добавить»): только поднимают строку выше
    };
    // actionsOptional = false — действия обязательны, как все слова («выключить микрофон» — не «Включить микрофон»)
    Query parse(const QString& text, bool actionsOptional = true);

    bool atWordStart(const QString& hay, const QString& s);   // s — начало какого-нибудь слова hay
    bool startsWord(const QString& hay, const Word& w);       // само слово, его основа или синоним
    bool allStartWords(const QString& hay, const Query& q);   // все нужные слова; пустой запрос — false
}
