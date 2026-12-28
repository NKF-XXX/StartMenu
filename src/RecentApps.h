#pragma once
#include <QDateTime>
#include <QList>
#include <QStringList>

#include "Config.h"

// «Недавние» программы для окон выбора (дело в календаре, «Добавить программы»): не больше трёх
namespace RecentApps
{
    // all — список программ; preferred — пути выбранных раньше (идут первыми); дальше — то, что уже знаем о запусках
    // (день OpenDayTrace, проекты AE и Unreal). test — вместо знаний о запусках (снимки и проверки)
    QList<Item> pick(const QList<Item>& all, const QStringList& preferred, const QDateTime& now, const QList<Item>* test = nullptr);
}
