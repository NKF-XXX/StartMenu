#pragma once
#include <QList>
#include <QString>

// Родная панель задач Windows: прячем автоскрытием (штатная настройка Windows, ничего не патчим) и возвращаем как было.
// Прежнее состояние пишется в файл-метку %LOCALAPPDATA%/StartMenu/taskbar-native.json: если программа упала,
// трей (или следующий запуск) по метке всё вернёт. restore() можно звать сколько угодно раз.
namespace NativeTaskbar
{
    bool hide();            // включить автоскрытие; true — сделано (или уже было включено)
    void restore();         // вернуть прежнее состояние, если метка есть
    bool markerExists();
    // Какие родные панели прятать. nativeMonitors[i] — монитор i-й родной панели (0 — основная Shell_TrayWnd, дальше вторичные),
    // ourMonitors — мониторы, где работает наша панель. Основная прячется всегда, вторичная — только на мониторе с нашей панелью
    // (иначе на нём не осталось бы никакой). Чистая функция для --selftest-taskbar.
    QList<int> panelsToHide(const QList<quintptr>& nativeMonitors, const QList<quintptr>& ourMonitors);
    void setOurMonitors(const QList<quintptr>& monitors); // HMONITOR мониторов с нашей панелью; пусто (по умолчанию) — только основной
    void watch(bool on);    // событийный надзор: родная панель, показанная Explorer, прячется сразу
    void keepHidden();      // раз в пару секунд: если Explorer показал родную панель снова — спрятать
    void reveal();          // на время показать родную панель (кнопка «^»)

    // Диагностика (--probe-tray / --native-demo): можно ли встроить живой родной трей. Снимки — в shotsDir.
    // live=false — только чтение и своё окно; live=true — временно показывает родную панель, всё возвращает.
    int probe(bool live, const QString& shotsDir);
}
