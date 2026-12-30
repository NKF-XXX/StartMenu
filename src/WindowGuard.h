#pragma once
#include <QtGlobal>
#include <windows.h>

// Чужая программа не должна убирать нашу панель и меню. «Свернуть все окна» (так делают программы удалённого управления,
// и Claude, когда управляет компьютером) у окна без кнопки на панели задач оставляет обрубок 160×28 в углу, вернуть его нечем
namespace WindowGuard
{
    bool ours(quint32 exStyle);     // служебное окно: свёрнутым не бывает. Настройки — обычное окно, их сворачивать можно
    void unfold(HWND h);            // вернуть свёрнутое: видимое — на место, спрятанное — снова спрятать
    void install();                 // один раз на процесс: окна разворачиваются сами
    bool processHung(quint32 pid);  // окна процесса не отвечают Windows
    // Меню и панель следят за главным процессом: упал или завис — запускают новый. Закрыли его сами — не трогают
    void watchHost(quint32 pid);
    bool crashed(quint32 exitCode); // именно сбой, а не выход, «Снять задачу» или завершение работы Windows
    int selfTest();                 // 0 — в порядке, иначе номер проверки

    // Падения по кругу: пять за три минуты — перезапускать дальше бесполезно
    struct CrashCount
    {
        static constexpr int Limit = 5;
        static constexpr qint64 WindowMs = 180000;
        qint64 at[Limit] = {};
        int n = 0;
        bool tick(qint64 now)
        {
            at[n++ % Limit] = now;
            return n >= Limit && now - at[n % Limit] <= WindowMs; // at[n % Limit] — самое старое из пяти
        }
    };

    // Зависание считаем по проверкам подряд: одна долгая операция — не повод перезапускать. После сна счёт с нуля
    struct HangCount
    {
        static constexpr int Limit = 5;
        static constexpr qint64 GapMs = 10000;
        int n = 0;
        qint64 last = -1;
        bool tick(bool hung, qint64 now)
        {
            const bool gap = last >= 0 && now - last > GapMs;
            last = now;
            n = !hung ? 0 : gap ? 1 : n + 1;
            return n >= Limit;
        }
    };
}
