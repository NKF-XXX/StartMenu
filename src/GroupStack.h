#pragma once
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QPixmap>
#include <QString>

#include "Config.h"

// Группа меню «Пуск», закреплённая на панели одной ячейкой. Панель items.json только читает (своим лёгким разбором):
// запись в Settings::taskbarPins — "group:<id>", id хранит сама группа (Group::id).
namespace GroupStack
{
    struct SCell
    {
        Item item;            // у папки: name — её название
        bool folder = false;
        QList<Item> children;
    };
    struct STab
    {
        QString title;
        QList<SCell> cells;   // без виджетов
    };
    struct Stack
    {
        QString id;
        int number = 0;       // номер группы, как в меню: по колонкам слева направо, внутри — сверху вниз
        int active = 0;
        QList<STab> tabs;
        QString title() const { return tabs.value(active).title; }
        int total() const;    // плитки во всех вкладках, как счётчик в заголовке группы
        QList<Item> firstIcons(int n) const; // первые n значков: активная вкладка, затем остальные
    };

    bool isPin(const QString& pin);
    QString idOf(const QString& pin);
    QString pinOf(const QString& id);

    QHash<QString, Stack> parse(const QJsonObject& root);   // только группы с id
    QString filePath();
    bool read(QHash<QString, Stack>& out);                   // false — файл не открылся или битый: старые данные остаются

    Stack demo();                                            // выдуманная группа для снимков

    QPixmap itemIcon(const Item& it, int px);
    QPixmap stackIcon(const Stack& s, int px);               // сетка 2×2 из первых четырёх значков
}
