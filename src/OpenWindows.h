#pragma once
#include <QList>
#include <QString>
#include <QStringList>

#include "Config.h"

// Открытые окна в поиске меню: «перейти к окну». Адрес строки — «win:<номер окна>», значок — программы.
// Названия окон только показываем: никуда не пишем и не сохраняем.
namespace OpenWindows
{
    constexpr int kMax = 5;
    struct Win
    {
        quintptr hwnd = 0;
        QString title, app, icon;
        bool minimized = false;
    };
    void refresh();                                   // запомнить, что открыто сейчас (меню начинает поиск)
    void setForTest(const QList<Win>& list);          // дальше refresh ничего не читает
    QList<Item> find(const QStringList& variants);
    bool is(const QString& path);
    QString subtitle(const QString& path);            // «Блокнот · открытое окно»
    bool activate(const QString& path);               // false — окно уже закрыли
}
