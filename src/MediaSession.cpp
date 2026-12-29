#include "MediaSession.h"

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <chrono>
#include <thread>

using namespace winrt;
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;

namespace Media
{
    bool sideApp(const std::wstring& app)
    {
        std::wstring s = app;
        std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
        for (const wchar_t* part : {L"telegram", L"quicklook", L"whatsapp", L"viber", L"discord", L"slack", L"teams", L"outlook", L"olk.exe", L"signal.exe", L"whispersystems", L"skype", L"powertoys"})
            if (s.find(part) != std::wstring::npos)
                return true;
        return false;
    }

    int pickSource(const std::vector<Source>& list)
    {
        const auto find = [&list](auto&& fits) {
            const auto it = std::find_if(list.begin(), list.end(), fits);
            return it == list.end() ? -1 : static_cast<int>(it - list.begin());
        };
        const auto music = [](const Source& s) { return !sideApp(s.app); };
        // Выбор Windows, если это музыка; иначе играющая музыка (сначала та, что уже показана), потом та, что на паузе
        for (const int i : {find([&](const Source& s) { return s.current && music(s); }), find([&](const Source& s) { return s.mine && s.playing && music(s); }),
                            find([&](const Source& s) { return s.playing && music(s); }), find([&](const Source& s) { return s.mine && music(s); }), find(music),
                            find([](const Source& s) { return s.current && s.playing; }), find([](const Source& s) { return s.playing; }),
                            find([](const Source& s) { return s.mine && s.fresh; })})
            if (i >= 0)
                return i;
        return -1;
    }

    // Задачи для фонового потока: «обновить» или «команда».
    struct Task
    {
        bool isCommand = false;
        Command cmd = Command::PlayPause;
        std::int64_t ms = 0;
    };

    struct Watcher::Impl
    {
        std::function<void(const State&)> onChange;
        std::thread thread;
        std::mutex m;
        std::condition_variable cv;
        std::deque<Task> queue;
        bool stop = false;
        std::atomic<bool> finished{false};
        std::atomic<bool> active{true};

        // Живут только в фоновом потоке.
        GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
        GlobalSystemMediaTransportControlsSession session{nullptr};
        event_token sessionChangedToken{}, sessionsToken{}, propsToken{}, playbackToken{}, timelineToken{};
        std::vector<std::pair<GlobalSystemMediaTransportControlsSession, event_token>> hidden; // спрятаны на паузе: ждём, когда снова заиграют
        std::chrono::steady_clock::time_point sidePlayed{};                                      // когда показанная побочная программа играла в последний раз
        bool sideWaits = false;                                                                  // показана на паузе — скоро убрать
        std::int64_t startTicks = 0; // начало шкалы трека (для перемотки)
        std::wstring lastArtKey;
        std::vector<std::uint8_t> lastArt;
        int artTries = 0;          // сколько раз пробовали получить обложку этого трека
        std::chrono::steady_clock::time_point artDue{}; // до этого времени новый трек без обложки не показываем
        bool needArtRetry = false; // трек есть, а обложки пока нет — Spotify присылает её с задержкой, повторим

        // Где трек был при последнем чтении: по нему обработчик узнаёт перемотку
        std::atomic<std::int64_t> knownPos{-1}, knownAt{0};
        std::atomic<bool> knownPlaying{false};

        static std::int64_t steadyMs()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        // Плеер сообщает позицию на момент LastUpdatedTime — досчитываем, сколько прошло с тех пор. В 100-нс тиках
        static std::int64_t ticksNow(const GlobalSystemMediaTransportControlsSessionTimelineProperties& tl, bool playing)
        {
            std::int64_t pos = tl.Position().count() - tl.StartTime().count();
            if (playing)
            {
                const std::int64_t since = (winrt::clock::now() - tl.LastUpdatedTime()).count();
                if (since > 0 && since < 36000000000LL) // не больше часа — иначе время у плеера сбито
                    pos += since;
            }
            return pos;
        }

        // Перемотали или начали трек сначала: позиция разошлась с той, что мы досчитали бы сами
        bool jumped(const GlobalSystemMediaTransportControlsSession& from) const
        {
            try
            {
                const auto tl = from.GetTimelineProperties();
                const std::int64_t known = knownPos;
                if (!tl || known < 0)
                    return false;
                const bool playing = knownPlaying;
                return isJump(known + (playing ? steadyMs() - knownAt : 0), ticksNow(tl, playing) / 10000);
            }
            catch (...) { return false; }
        }

        void push(Task t)
        {
            {
                std::lock_guard lock(m);
                // Несколько «обновить» подряд — достаточно одного.
                if (!t.isCommand && !queue.empty() && !queue.back().isCommand)
                    return;
                queue.push_back(t);
            }
            cv.notify_one();
        }

        void unsubscribeSession()
        {
            if (!session)
                return;
            try
            {
                session.MediaPropertiesChanged(propsToken);
                session.PlaybackInfoChanged(playbackToken);
                session.TimelinePropertiesChanged(timelineToken);
            }
            catch (...) {}
            session = nullptr;
        }

        void dropHidden()
        {
            for (const auto& [s, token] : hidden)
                try { s.PlaybackInfoChanged(token); } catch (...) {}
            hidden.clear();
        }

        GlobalSystemMediaTransportControlsSession chooseSession()
        {
            dropHidden();
            sideWaits = false;
            if (!manager)
                return nullptr;
            const auto top = manager.GetCurrentSession();
            if (top && !sideApp(std::wstring(top.SourceAppUserModelId())))
                return top;
            std::vector<GlobalSystemMediaTransportControlsSession> all;
            std::vector<Source> list;
            const std::wstring topApp = top ? std::wstring(top.SourceAppUserModelId()) : std::wstring();
            std::wstring mineApp;
            try { mineApp = session ? std::wstring(session.SourceAppUserModelId()) : std::wstring(); } catch (...) {} // программу уже закрыли
            for (const auto& s : manager.GetSessions())
            {
                try
                {
                    if (!s)
                        continue;
                    // Программа закрывается — Windows отдаёт пустой ответ без ошибки, обращаться к нему нельзя
                    const auto info = s.GetPlaybackInfo();
                    if (!info)
                        continue;
                    Source src;
                    src.app = std::wstring(s.SourceAppUserModelId());
                    src.playing = info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                    src.current = top && src.app == topApp;
                    src.mine = session && src.app == mineApp;
                    if (src.mine && sideApp(src.app))
                    {
                        if (src.playing)
                            sidePlayed = std::chrono::steady_clock::now();
                        src.fresh = !src.playing && info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused
                                    && std::chrono::steady_clock::now() - sidePlayed < std::chrono::seconds(SideKeepSec);
                    }
                    // Плеер только открыт, трека нет — им место не занимаем
                    if (!sideApp(src.app))
                    {
                        const auto props = s.TryGetMediaPropertiesAsync().get();
                        if (!props || props.Title().empty())
                            continue;
                    }
                    list.push_back(src);
                    all.push_back(s);
                }
                catch (...) {}
            }
            const int i = pickSource(list);
            for (std::size_t k = 0; k < all.size(); ++k)
                if (static_cast<int>(k) != i && sideApp(list[k].app) && !list[k].playing)
                    try { hidden.emplace_back(all[k], all[k].PlaybackInfoChanged([this](auto&&, auto&&) { push({}); })); } catch (...) {}
            if (i < 0)
                return nullptr;
            const Source& won = list[static_cast<std::size_t>(i)];
            sideWaits = sideApp(won.app) && !won.playing;
            if (sideApp(won.app) && won.playing)
                sidePlayed = std::chrono::steady_clock::now();
            return all[static_cast<std::size_t>(i)];
        }

        void attachSession()
        {
            auto current = chooseSession();
            if (current == session)
                return;
            unsubscribeSession();
            session = current;
            if (!session)
                return;
            propsToken = session.MediaPropertiesChanged([this](auto&&, auto&&) { push({}); });
            playbackToken = session.PlaybackInfoChanged([this](auto&&, auto&&) { push({}); });
            timelineToken = session.TimelinePropertiesChanged([this](const GlobalSystemMediaTransportControlsSession& from, auto&&) {
                if (active || jumped(from))
                    push({});
            });
        }

        std::vector<std::uint8_t> readArt(const IRandomAccessStreamReference& ref)
        {
            std::vector<std::uint8_t> out;
            if (!ref)
                return out;
            auto stream = ref.OpenReadAsync().get();
            if (!stream)
                return out;
            const auto size = static_cast<std::uint32_t>(std::min<std::uint64_t>(stream.Size(), 4u * 1024 * 1024));
            if (!size)
                return out;
            Buffer buf(size);
            auto res = stream.ReadAsync(buf, size, InputStreamOptions::None).get();
            out.assign(res.data(), res.data() + res.Length());
            return out;
        }

        State read()
        {
            State s;
            attachSession();
            if (!session)
                return s;
            s.present = true;
            s.app = std::wstring(session.SourceAppUserModelId());
            try
            {
                if (const auto info = session.GetPlaybackInfo()) // у закрывающейся программы ответ бывает пустым
                {
                    s.playing = info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                    if (const auto c = info.Controls())
                    {
                        s.canPrev = c.IsPreviousEnabled();
                        s.canNext = c.IsNextEnabled();
                        s.canSeek = c.IsPlaybackPositionEnabled();
                    }
                }
            }
            catch (...) {}
            try
            {
                const auto tl = session.GetTimelineProperties();
                if (!tl)
                    throw hresult_invalid_argument();
                const std::int64_t start = tl.StartTime().count(), end = tl.EndTime().count();
                startTicks = start;
                const std::int64_t pos = ticksNow(tl, s.playing);
                knownPos = pos / 10000;
                knownAt = steadyMs();
                knownPlaying = s.playing;
                s.durationMs = std::max<std::int64_t>(0, (end - start) / 10000);
                s.positionMs = std::clamp<std::int64_t>(pos / 10000, 0, s.durationMs);
            }
            catch (...) {}
            try
            {
                const auto props = session.TryGetMediaPropertiesAsync().get();
                if (!props)
                    throw hresult_invalid_argument();
                s.title = std::wstring(props.Title());
                s.artist = std::wstring(props.Artist());
                // Обложку читаем заново при смене трека. Spotify в момент смены трека часто ещё не готов отдать картинку —
                // поэтому, пока её нет, пробуем снова (до 20 раз с паузой около секунды), а не «запоминаем», что обложки нет.
                const std::wstring key = s.app + L"|" + s.title + L"|" + s.artist;
                if (key != lastArtKey)
                {
                    lastArtKey = key;
                    // Был трек с обложкой — новый ждёт свою до 0,4 с: иначе между двумя обложками мелькает пустая заглушка
                    artDue = lastArt.empty() ? std::chrono::steady_clock::time_point{} : std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
                    lastArt.clear();
                    artTries = 0;
                }
                if (lastArt.empty() && artTries < 20)
                {
                    ++artTries;
                    try { lastArt = readArt(props.Thumbnail()); } catch (...) {}
                }
                needArtRetry = lastArt.empty() && artTries < 20;
                s.art = lastArt;
            }
            catch (...) {}
            if (s.title.empty())
                s.present = false; // сессия есть, но трека нет (плеер только открыт) — показывать нечего
            return s;
        }

        void runCommand(Command c, std::int64_t ms)
        {
            if (!session)
                return;
            try
            {
                switch (c)
                {
                case Command::PlayPause: session.TryTogglePlayPauseAsync().get(); break;
                case Command::Pause:     session.TryPauseAsync().get(); break;
                case Command::Next:      session.TrySkipNextAsync().get(); break;
                case Command::Previous:  session.TrySkipPreviousAsync().get(); break;
                case Command::Seek:      session.TryChangePlaybackPositionAsync(startTicks + ms * 10000).get(); break;
                }
            }
            catch (...) {}
        }

        void loop()
        {
            init_apartment(apartment_type::multi_threaded);
            try
            {
                manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                sessionChangedToken = manager.CurrentSessionChanged([this](auto&&, auto&&) { push({}); });
                sessionsToken = manager.SessionsChanged([this](auto&&, auto&&) { push({}); });
            }
            catch (...) { manager = nullptr; }
            for (;;)
            {
                Task t;
                {
                    std::unique_lock lock(m);
                    cv.wait(lock, [this] { return stop || !queue.empty(); });
                    if (stop)
                        break;
                    t = queue.front();
                    queue.pop_front();
                }
                if (t.isCommand)
                    runCommand(t.cmd, t.ms);
                State s;
                needArtRetry = false;
                try { s = read(); } catch (...) {}
                if (needArtRetry && std::chrono::steady_clock::now() < artDue)
                {
                    std::unique_lock lock(m);
                    cv.wait_for(lock, std::chrono::milliseconds(60), [this] { return stop || !queue.empty(); });
                    if (!stop && queue.empty())
                        queue.push_back({});
                    continue;
                }
                std::function<void(const State&)> cb;
                {
                    std::lock_guard lock(m);
                    cb = onChange;
                }
                if (cb)
                    cb(s);
                if (needArtRetry || sideWaits)
                {
                    // Обложки ещё нет или программа на паузе и скоро уйдёт — через секунду читаем снова (если за это время ничего другого не пришло)
                    std::unique_lock lock(m);
                    cv.wait_for(lock, std::chrono::seconds(1), [this] { return stop || !queue.empty(); });
                    if (!stop && queue.empty())
                        queue.push_back({});
                }
            }
            unsubscribeSession();
            dropHidden();
            try
            {
                if (manager)
                {
                    manager.CurrentSessionChanged(sessionChangedToken);
                    manager.SessionsChanged(sessionsToken);
                }
            }
            catch (...) {}
            manager = nullptr;
            uninit_apartment();
        }
    };

    Watcher::Watcher(std::function<void(const State&)> onChange)
        : d(std::make_shared<Impl>())
    {
        d->onChange = std::move(onChange);
        d->queue.push_back({});
        // Поток держит свою ссылку на данные: если он завис на запросе к плееру, его можно отпустить
        std::shared_ptr<Impl> impl = d;
        d->thread = std::thread([impl] {
            impl->loop();
            impl->finished = true;
        });
    }

    Watcher::~Watcher()
    {
        {
            std::lock_guard lock(d->m);
            d->stop = true;
            d->onChange = nullptr; // окна уже нет — ответы больше никому не нужны
        }
        d->cv.notify_one();
        // Ждём не дольше секунды: зависший плеер (запрос к нему без ответа) не должен подвешивать закрытие
        for (int i = 0; i < 100 && !d->finished; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (d->finished && d->thread.joinable())
            d->thread.join();
        else if (d->thread.joinable())
            d->thread.detach();
    }

    void Watcher::command(Command c, std::int64_t ms) { d->push({true, c, ms}); }
    void Watcher::refresh() { d->push({}); }
    void Watcher::setActive(bool active) { d->active = active; }
}
