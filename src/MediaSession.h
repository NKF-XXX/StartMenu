#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Что сейчас играет в Windows (Spotify, браузер, любой плеер с системными медиа-кнопками)
// и управление им. Работает в своём фоновом потоке; Qt здесь нет намеренно —
// заголовки C++/WinRT конфликтуют с макросами Qt, поэтому они живут только в MediaSession.cpp.
namespace Media
{
    struct State
    {
        bool present = false;          // есть ли вообще что-то, чем можно управлять
        std::wstring title, artist, app;
        bool playing = false;
        bool canPrev = false, canNext = false;
        std::vector<std::uint8_t> art; // обложка (PNG/JPEG как есть), может быть пустой
        // Позиция в треке (мс). duration = 0 — плеер её не сообщает (ползунок не показываем).
        std::int64_t positionMs = 0, durationMs = 0;
        bool canSeek = false;
    };

    // Кого показывать, если звук отдают несколько программ. Голосовое в Telegram или прослушивание файла в QuickLook
    // не вытесняют музыку: такие программы видны, только когда других плееров нет, и только пока играют. На паузе — ещё SideKeepSec:
    // QuickLook после закрытия просмотра не убирает свой трек никогда, а открыть его снова из панели нельзя.
    struct Source
    {
        std::wstring app;              // SourceAppUserModelId
        bool playing = false;
        bool current = false;          // её выбрала Windows
        bool mine = false;             // её показываем сейчас
        bool fresh = false;            // на паузе, но только что играла: не прячем сразу, чтобы можно было продолжить
    };
    constexpr int SideKeepSec = 10;
    bool sideApp(const std::wstring& app);           // мессенджер, почта или просмотр файлов
    int pickSource(const std::vector<Source>& list); // номер в списке; -1 — некого

    // Позиция от плеера разошлась с досчитанной: перемотали или начали сначала. Мелкая разница — обычная неточность, мс
    constexpr bool isJump(std::int64_t expectedMs, std::int64_t reportedMs)
    {
        const std::int64_t d = expectedMs - reportedMs;
        return d > 700 || d < -700;
    }

    enum class Command { PlayPause, Pause, Next, Previous, Seek };

    class Watcher
    {
    public:
        // onChange вызывается из фонового потока — в Qt передавайте результат через QueuedConnection.
        explicit Watcher(std::function<void(const State&)> onChange);
        ~Watcher();
        void command(Command c, std::int64_t ms = 0); // ms — куда перемотать (для Seek)
        void refresh();
        // false — окно меню спрятано: частые события «позиция трека изменилась» не обрабатываем
        // (позиция всё равно перечитывается при показе), чтобы спрятанное меню не просыпалось каждую секунду.
        void setActive(bool active);

    private:
        struct Impl;
        std::shared_ptr<Impl> d;
    };
}
