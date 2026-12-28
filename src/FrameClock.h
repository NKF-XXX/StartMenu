#pragma once
#include <QAnimationDriver>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

// Такт анимаций по кадрам монитора. Свой таймер Qt тикает раз в 16 мс (62 Гц): на 99 или 144 Гц движение идёт рывками.
// Создать после QApplication в том же потоке; пока ничего не движется, поток спит.
class FrameClock : public QAnimationDriver
{
public:
    FrameClock();
    ~FrameClock() override;

protected:
    void start() override;
    void stop() override;

private:
    void run();
    void setOn(bool on);

    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_on = false, m_quit = false;
    std::atomic<bool> m_pending{false};   // прошлый такт ещё не отработан — новый не ставим
    std::thread m_thread;
};
