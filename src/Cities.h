#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

// Города для «мирового времени»: общий словарь (виджет «Часы» и элемент панели «Время в городах»).
// Запись списка — «пояс» или «пояс|название»: в базе поясов Пхукета нет (он в Asia/Bangkok), а подпись нужна своя.
namespace Cities
{
    constexpr int Max = 6, NameMax = 32;

    struct City
    {
        const char* ru;
        const char* en;
        const char* zone;
    };
    const QList<City>& all();

    QString zoneOf(const QString& entry);
    QString customOf(const QString& entry);
    // Подпись: своё название (город из словаря — на языке меню), иначе первый город пояса, иначе конец идентификатора
    QString title(const QString& entry);
    QString make(const QString& zone, const QString& name); // name пустое или равно подписи по умолчанию — только пояс
    // Из файла: чужое и повторы отбрасываются; список из одного мусора — не выбор (берём fallback)
    QStringList fromList(const QStringList& raw, const QStringList& fallback);

    struct Hit
    {
        QString entry; // что добавить в список
        QString label; // строка подсказчика: «Пхукет (Phuket) · UTC+7»
    };
    // Поиск по-русски и латиницей: сначала города словаря, затем остальные пояса. Пустой запрос — всё
    QList<Hit> search(const QString& query);

    // Что спросить у Open-Meteo. Он ищет только внутри одного языка, а язык меню и язык набранного могут не совпадать
    struct GeoQuery
    {
        QString name, lang;
    };
    struct GeoPlan
    {
        QList<GeoQuery> queries;
        bool all = false; // иероглифы общие у китайского и японского — собираем все ответы; иначе хватит первого непустого
    };
    GeoPlan geoPlan(const QString& query, const QString& menuLang);
    // Ответ поиска городов Open-Meteo: «Нячанг (Кханьхоа, Вьетнам) · UTC+7». Чужие пояса и повторы пропускаются
    QList<Hit> fromGeo(const QByteArray& json);

    QString utcText(const QString& zone, const QDateTime& at = QDateTime::currentDateTimeUtc());
    // Разница с местным временем now: «на 4 ч меньше», «время как у вас»
    QString diffText(const QString& entry, const QDateTime& now);
    QStringList selfTest();
}
