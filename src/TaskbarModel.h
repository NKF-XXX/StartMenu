#pragma once
#include <QList>
#include <QString>

#include "Settings.h"

// Модель элементов нижней панели задач (по образцу Lucent): плоский упорядоченный список
// {instanceId, widgetId, span}. Хранится в Settings::taskbarItems, чинится функцией sanitize.
namespace Taskbar
{
    struct Kind
    {
        QString id;          // widgetId
        QString title;       // название на текущем языке
        int minSpan = 1;     // допустимые ширины в ячейках (у «apps» ширина не нужна — он занимает остаток)
        int maxSpan = 1;
        int defSpan = 1;
        bool stretch = false; // забирает всё свободное место (список программ)
        QString category;     // группа в каталоге элементов
        bool multi = false;   // можно добавить несколько экземпляров
        QString desc;         // что это и что будет по щелчку (окно «Элементы панели»)
        QString words;        // синонимы для поиска через пробел
    };

    const QList<Kind>& kinds();              // порядок = порядок в меню «Добавить»
    const Kind* kind(const QString& widgetId);
    QList<TaskbarItem> defaults();
    QList<TaskbarItem> defaults2(); // панель другого монитора, режим «свои островки»           // «Пуск», программы, трей, язык, сеть, звук, батарея, часы
    // Вставляет «Трей» перед часами (или в конец), если его нет. Для списков, сохранённых до появления вида (Settings::taskbarTrayAdded).
    QList<TaskbarItem> insertTray(QList<TaskbarItem> items);
    // Какие значения ширины предлагать в меню и настройках (у «Трея» — «Все» (0) и числа до 24; compact — короткий список для каталога).
    // current — сохранённое значение: если оно нестандартное, добавляется в список.
    QList<int> spanChoices(const Kind& k, int current, bool compact = false);
    // Один раз при переходе на «все значки»: сохранённое «до 8» (прежнее умолчание) у «Трея» становится 0. Settings::taskbarTrayMaxV2.
    void migrateTrayMax(QList<TaskbarItem>& items);
    // Один раз: сбросить у всех островов сохранённые положения (якоря и смещения) — раскладка снова естественная. Settings::taskbarFreeV2.
    void migrateFreePositions(QList<TaskbarItem>& items);
    // Убирает неизвестные и повторные элементы, чинит ширину и пустые/повторные instanceId.
    // set == false (человек состав не менял) и список пуст — берём умолчание; set == true — пустой список допустим.
    QList<TaskbarItem> sanitize(QList<TaskbarItem> items, bool set);
    // Убрать элемент. Место острова записано у его первого элемента: убирая первый, передаём место следующему,
    // иначе остаток острова приклеивается к предыдущему по списку и уезжает к нему
    void removeAt(QList<TaskbarItem>& items, int index);
    QString newInstanceId(const QList<TaskbarItem>& items, const QString& widgetId);
    // Единые виджеты: старые виды cpu/ram/gpu/storage (и «monitor») сливаются в один «sysmon», claude/chatgpt (и «limits») — в «ailimits»,
    // на месте первого из них (остров, группа, положение — от него). sysMask / aiMask — какие метры / сервисы стояли (0 — ни одного).
    // Повторный вызов ничего не меняет. Вызывается из sanitize и из миграции Settings::unifyWidgets.
    QList<TaskbarItem> unifyItems(const QList<TaskbarItem>& items, int* sysMask = nullptr, int* aiMask = nullptr);
    int sysmonBit(const QString& oldId);   // cpu 1, ram 2, gpu 4, storage 8, monitor 3; иначе 0
    int limitsBit(const QString& oldId);   // claude/limits 1, chatgpt 2; иначе 0

    // Профили панели: готовые наборы элементов. 0 — «Минимум» (Пуск, программы, часы), 1 — «Обычный» (defaults()),
    // 2 — «Полный» (плеер, монитор, система, трей, лимиты ИИ, кнопки). Новые кнопки («Обзор задач», «Рабочий стол», «Питание») — только в «Полном».
    int presetCount();
    QString presetTitle(int index);               // название на текущем языке; вне диапазона — пусто
    // Вне диапазона — defaults(). limits == false — «Полный» без «Лимитов ИИ» (нет согласия на чтение данных входа).
    QList<TaskbarItem> preset(int index, bool limits = true);
    int presetSysmonMetrics(int index);           // маска «Монитора», которую ставит профиль (-1 — не меняет)
    int presetOf(const QList<TaskbarItem>& items); // какой профиль сейчас выбран (совпадает состав и порядок видов, «Полный» — с лимитами и без); -1 — свой набор
    // Записать профиль в settings.json (под замком файла) и разослать сигнал перечитать. Для окна настроек; сама панель меняет m_items и сохраняет сама.
    void applyPreset(int index);
}
