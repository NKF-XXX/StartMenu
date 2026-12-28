#pragma once
#include <QObject>

// Глобальный перехват ввода (процесс трея, свой поток — см. KeyHook.cpp):
//  • одиночное нажатие Win открывает наше меню, комбинации (Win+E, Win+D…) работают как обычно;
//  • клик по кнопке «Пуск» на панели задач тоже открывает наше меню (по желанию);
//  • сторожок: если Windows молча сняла хук (так бывает при подвисании системы), ставим заново.
class KeyHook : public QObject
{
    Q_OBJECT
public:
    static KeyHook& instance();
    bool install();
    void uninstall();
    bool installed() const;

    void setStartButtonEnabled(bool on);
    void setWinKeyEnabled(bool on);
    void checkAlive();         // звать по таймеру раз в несколько секунд
    void requestRelocate();    // экраны/панель задач поменялись — найти кнопку «Пуск» заново
    void reinstallOnTop();     // переставить перехват клавиатуры первым (поверх чужих, например Start11)
    void resyncState();        // сбросить «залипшую» Win/кнопку мыши, если отпускание до нас не дошло
    static QString otherStartMenu(); // запущен ли Start11 или похожая программа
    void enableEmergencyHotkey();        // до install(): аварийный выход Ctrl+Alt+Shift+R (только основная программа)
    // Основная программа подтверждает, что обработала последнее нажатие Win/«Пуска» (открыла, закрыла, запускает
    // меню или намеренно проигнорировала). Без подтверждения за 1,5 с хук открывает родной «Пуск» (Ctrl+Esc).
    void openNativeStartMenu(); // открыть родной «Пуск» Windows (Ctrl+Esc) — когда выбрано родное меню
    void acknowledgeTap();
    // Меню, запущенное по нажатию, упало при старте — если нажатие свежее, открыть родной «Пуск».
    void menuStartFailed();

signals:
    void winTapped();
    void emergencyExit();      // нажат аварийный хоткей: перехват уже снят, программе пора закрыться

private:
    KeyHook() = default;
};
