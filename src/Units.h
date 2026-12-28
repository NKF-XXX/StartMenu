#pragma once
#include <QString>
#include <QStringList>

// Перевод единиц в поиске: «10 in», «5 км в милях», «100 F», «20 гб в мб»
namespace Units
{
    struct Result
    {
        QString text;    // «25,4 см»: то, что покажем и скопируем
        QString line;    // «10 in = 25,4 см»
    };
    bool convert(const QString& query, Result& out);
    QStringList selfTest();   // список ошибок; пусто — всё верно
}
