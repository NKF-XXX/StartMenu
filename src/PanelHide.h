#pragma once
#include <QtGlobal>

// Автоскрытие панели: когда ей быть на экране. Чистая логика, без окон — проверяется в --selftest-taskbar.
// Сама не выскакивает: ни уведомление, ни мигание программы её не вызывают — только край экрана, меню «Пуск» и открытые окошки
namespace PanelHide
{
    inline constexpr int Never = 0, Always = 1, WhenCovered = 2;
    inline constexpr int EdgeMs = 150; // задержались у края: случайный пролёт мыши панель не вызывает
    inline constexpr int AwayMs = 600; // увели мышь: успеть вернуться
    inline constexpr int SlideMs = 160;

    struct Input
    {
        int mode = Never;
        bool atEdge = false;     // мышь у самого края экрана
        bool over = false;       // мышь над панелью
        bool busy = false;       // открыто окошко, меню, превью или что-то тащат
        bool covered = false;    // окно заходит на место панели
        bool fullscreen = false; // игра или видео на весь экран
        bool menuOpen = false;   // открыто меню «Пуск»
    };

    struct State
    {
        bool shown = true;
        qint64 since = -1; // с какого времени ждём, чтобы показать или спрятать
    };

    inline bool step(State& s, const Input& in, qint64 now)
    {
        const auto set = [&s](bool on) {
            s.shown = on;
            s.since = -1;
            return on;
        };
        if (in.mode == Never || in.menuOpen)
            return set(true);
        if (in.fullscreen)
            return set(false);
        if (s.shown ? in.busy || in.over : false)
            return set(true);
        if (in.busy || (in.mode == WhenCovered && !in.covered))
            return set(true);
        if (!s.shown && !in.atEdge)
            return set(false);
        if (s.since < 0)
            s.since = now;
        if (now - s.since >= (s.shown ? AwayMs : EdgeMs))
            return set(!s.shown);
        return s.shown;
    }
}
