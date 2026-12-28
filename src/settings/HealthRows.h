#pragma once
#include <QByteArray>
#include <QString>
#include <functional>

#include "Sections.h"

// Вкладка «Всё ли работает» раздела «О программе»: что запущено, что выключено и что исправить
namespace Health
{
    enum class State { Good, Off, Bad };
    struct Report
    {
        State state = State::Good;
        QString text;
        QString action;              // подпись кнопки; пусто — кнопки нет
        std::function<void()> run;   // что делает кнопка…
        QString link;                // …или к какой настройке ведёт
    };

    SectionIndex index();
    Report check(const QString& id); // id строки: about.health.menu…
    void build(SettingsContext& ctx, SettingsPage* page);

    bool startupBlocked(const QByteArray& approved); // запись StartupApproved: выключено в Диспетчере задач
    QString runTarget(const QString& command);       // «"C:\a b\x.exe" --k» → путь
}
