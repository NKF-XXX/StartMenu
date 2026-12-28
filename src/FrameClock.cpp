#include "FrameClock.h"
#include <QElapsedTimer>

#include <windows.h>
#include <dwmapi.h>

FrameClock::FrameClock()
{
    m_thread = std::thread([this] { run(); });
    install();
}

FrameClock::~FrameClock()
{
    uninstall();
    {
        const std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_one();
    m_thread.join();
}

void FrameClock::setOn(bool on)
{
    {
        const std::lock_guard lock(m_mutex);
        m_on = on;
    }
    m_wake.notify_one();
}

void FrameClock::start()
{
    QAnimationDriver::start();
    setOn(true);
}

void FrameClock::stop()
{
    setOn(false);
    QAnimationDriver::stop();
}

void FrameClock::run()
{
    for (;;)
    {
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_on || m_quit; });
            if (m_quit)
                return;
        }
        QElapsedTimer t;
        t.start();
        // Ждём вывода кадра на экран. Экран выключен или композитор занят — ждать нечего: не крутимся вхолостую
        if (FAILED(DwmFlush()) || t.nsecsElapsed() < 1'000'000)
            Sleep(8);
        if (!m_pending.exchange(true))
            QMetaObject::invokeMethod(this, [this] {
                m_pending = false;
                if (isRunning())
                    advance();
            }, Qt::QueuedConnection);
    }
}
