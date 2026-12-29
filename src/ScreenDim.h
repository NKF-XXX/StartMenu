#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <algorithm>

// Сильное затемнение: темнее, чем умеет монитор. Поверх всех экранов лежит чёрное полупрозрачное окно, мышь проходит сквозь него.
// На снимки и запись экрана не попадает. Нигде не хранится: процесс закрылся — экран снова светлый.
// Окно одно на все процессы панели (второй монитор — отдельный процесс): кто первый затемнил, тот и хозяин, остальные шлют ему число.
class ScreenDim : public QObject
{
    Q_OBJECT
public:
    static constexpr int MaxCover = 90;       // %, темнее не бывает: экран должен читаться
    static ScreenDim* get();
    int level() const;                        // 0…100: сила затемнения; 0 — выключено
    void set(int pct);
    bool hasHotkey() const { return m_hotkey; } // Ctrl+Alt+Home выключает; сочетание занимаем, только пока темно

    // Чистые функции (проверяются в --selftest-taskbar)
    static int alphaOf(int pct) { return (std::clamp(pct, 0, 100) * MaxCover * 255 + 5000) / 10000; }
    // Колесо над «Яркостью»: ниже нуля монитора — затемнение, вверх — сначала снять его. Возвращает новое затемнение,
    // в rest — сколько процентов досталось монитору. atZero — монитор уже постоял на нуле: с разгона в темноту не проваливаемся
    static int wheel(int dim, int light, int add, bool atZero, int* rest);

    // --selftest-dim: на секунду темнит настоящий экран и меряет его; в stderr — отчёт, возвращает число ошибок
    int selfTest();

signals:
    void changed();

private:
    ScreenDim() = default;
    bool open();
    void close();
    void place();
    void raise();
    void step();
    static qintptr __stdcall proc(void* h, unsigned msg, quintptr w, qintptr l);

    void* m_hwnd = nullptr;
    void* m_hooks[2] = {};
    int m_level = 0;
    qreal m_alpha = 0;                        // показанная непрозрачность 0…255, догоняет заданную
    bool m_hotkey = false;
    QTimer m_fade, m_top;
    QElapsedTimer m_clock;
};
