#pragma once
#include <QString>

// Перехват Win в окнах, запущенных от имени администратора.
// Обычная программа не видит клавиши, пока активно такое окно (так устроена защита Windows),
// и по Win там открывался бы родной «Пуск». Решение — маленький помощник (StartMenu.exe --hook-helper),
// который Планировщик заданий запускает при входе в систему с повышенными правами. Он только ловит Win
// и клик по «Пуску» и передаёт нажатие основной программе; сам ничего не запускает.
namespace AdminHook
{
    // Имена общих объектов (их создаёт основная программа — помощник только открывает)
    inline const wchar_t* kTapEvent = L"Local\\StartMenu.App.HelperTap";       // помощник: «нажали Win / Пуск»
    inline const wchar_t* kActiveEvent = L"Local\\StartMenu.App.HookActive";   // программа: перехват нужен (не пауза)
    inline const wchar_t* kPingEvent = L"Local\\StartMenu.App.HelperPing";     // помощник: «я жив» раз в 2 с
    inline const wchar_t* kHelperMutex = L"Local\\StartMenu.App.HookHelper";

    bool taskInstalled();             // задание в Планировщике есть
    bool enable();                    // создать задание и запустить помощника (один запрос UAC); true — получилось
    bool disable();                   // остановить помощника и удалить задание (один запрос UAC)
    void startIfInstalled();          // при старте программы: задание есть — запустить помощника (после обновления)
    // Окна, запущенные от администратора, не слушают обычную программу: Windows молча отбрасывает «свернуть» и «закрыть».
    // По щелчку на панели это делает помощник; он принимает просьбы только от этой же программы
    enum class WindowAct : quint32 { Show = 1, Minimize = 2, Close = 3 };
    bool aboveUs(quintptr hwnd);                      // у окна прав больше, чем у нас
    bool windowAct(quintptr hwnd, WindowAct act);     // попросить помощника; false — его нет или не вышло

    int runHelper(int argc, char* argv[]); // сам помощник (--hook-helper)

    // Быстрый запуск: обычная автозагрузка Windows стартует программы с задержкой (иногда десятки секунд),
    // и всё это время Win открывает её «Пуск». Задание Планировщика «при входе» запускает программу сразу,
    // с обычными правами. Создать такое задание Windows разрешает только администратору — один запрос UAC.
    bool launchTaskInstalled();
    bool enableFastLaunch();
    bool disableFastLaunch();
}
