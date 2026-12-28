#pragma once
#include <functional>

// Win+1…9, 0 — программы нашего дока. Клавиши видит перехват (процесс трея или помощник администратора),
// а кнопки знает панель: перехват шлёт ей сообщения через скрытое окно. Окна нет или на нём 0 кнопок — клавиши идут Windows как обычно.
namespace PanelKeys
{
    enum Kind { Down, Up, Digit, DigitNew, Repeat };   // Win нажали; отпустили или пошло другое сочетание; цифра; Shift+цифра — ещё одно окно; Win всё ещё держат (автоповтор)

    // Для перехвата: только быстрые вызовы без ожидания
    int buttons();                             // сколько кнопок объявила панель; 0 — цифры не наши
    void send(Kind kind, int index = 0);
    int digitIndex(unsigned long vk);          // '1' → 0 … '9' → 8, '0' → 9; не цифра — -1

    // Для панели
    class Receiver
    {
    public:
        explicit Receiver(std::function<void(Kind, int)> fn);
        ~Receiver();
        Receiver(const Receiver&) = delete;
        Receiver& operator=(const Receiver&) = delete;
        void setButtons(int n);
    private:
        std::function<void(Kind, int)> m_fn;
        void* m_wnd = nullptr;
        int m_n = 0;
    };

    // С каким окном группы работать: активное (его свернуть), иначе свёрнутое прошлым нажатием, иначе верхнее из открытых. -1 — такого нет
    int pickWindow(int count, int active, int folded, int top);
}
