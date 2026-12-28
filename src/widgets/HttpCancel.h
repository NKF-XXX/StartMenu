#pragma once
#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

// Отмена сетевого запроса WinHTTP из другого потока. Деструктор виджета зовёт cancel() и сразу возвращается:
// сессия закрывается в отдельном потоке (это прерывает блокирующие вызовы), результат отбрасывается.
class HttpCancel : public std::enable_shared_from_this<HttpCancel>
{
public:
    bool cancelled() const { return m_cancelled.load(); }

    // Общий дедлайн запроса: проверяется между чтениями
    bool expired(unsigned long long ms) const { return GetTickCount64() - m_start > ms; }

    // Запомнить сессию. false — уже отменено, сессию закрывает вызывающий.
    bool attach(HINTERNET s)
    {
        std::lock_guard<std::mutex> g(m_mx);
        if (m_cancelled.load())
            return false;
        m_session = s;
        return true;
    }

    // Дочерние хэндлы закрываются вместе с сессией при отмене — повторно их не трогаем
    void closeChild(HINTERNET h)
    {
        std::lock_guard<std::mutex> g(m_mx);
        if (m_session)
            WinHttpCloseHandle(h);
    }

    void closeSession(HINTERNET s)
    {
        std::lock_guard<std::mutex> g(m_mx);
        if (m_session == s) {
            m_session = nullptr;
            WinHttpCloseHandle(s);
        }
    }

    void cancel()
    {
        if (m_cancelled.exchange(true))
            return;
        std::thread([self = shared_from_this()] {
            std::lock_guard<std::mutex> g(self->m_mx);
            if (self->m_session) {
                const HINTERNET s = self->m_session;
                self->m_session = nullptr;
                WinHttpCloseHandle(s);
            }
        }).detach();
    }

private:
    std::mutex m_mx;
    std::atomic_bool m_cancelled{false};
    HINTERNET m_session = nullptr;
    const ULONGLONG m_start = GetTickCount64();
};

// RAII-хэндл WinHTTP, который закрывается через HttpCancel (без двойного закрытия при отмене)
struct HttpHandle
{
    HINTERNET h = nullptr;
    HttpCancel* c = nullptr;
    bool isSession = false;
    HttpHandle(HttpCancel* ctl, bool session, HINTERNET x = nullptr) : h(x), c(ctl), isSession(session) {}
    ~HttpHandle()
    {
        if (!h)
            return;
        if (isSession)
            c->closeSession(h);
        else
            c->closeChild(h);
    }
    // Для сессии: зарегистрировать в HttpCancel; при уже случившейся отмене закрыть самим
    bool attach()
    {
        if (c->attach(h))
            return true;
        WinHttpCloseHandle(h);
        h = nullptr;
        return false;
    }
    HttpHandle(const HttpHandle&) = delete;
    HttpHandle& operator=(const HttpHandle&) = delete;
};
