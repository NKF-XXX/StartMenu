// Панель: текст песни над островком музыки — когда показывать, где и по какому времени. Рисует LyricsPane, ищет Lyrics::Loader
#include "TaskbarWindow.h"
#include "Flyout.h"
#include "Lang.h"
#include "Lyrics.h"
#include "LyricsPane.h"
#include "PanelScreen.h"
#include "Settings.h"
#include "Shell.h"
#include "TaskbarPreview.h"
#include "TaskbarSide.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QMenu>
#include <QTimer>

// Столбиком над музыкой места нет, а на втором мониторе музыки нет
bool TaskbarWindow::lyricsOn() const { return Settings::get().taskbarLyrics && !m_preview && !TaskbarSide::on() && !PanelScreen::second(); }

QRect TaskbarWindow::musicRect() const
{
    for (const Cell& c : m_layout.cells)
    {
        if (c.item < 0 || c.item >= m_items.size())
            continue;
        const QString& id = m_items[c.item].widgetId;
        if (id == QLatin1String("player") || (id == QLatin1String("~event") && m_evtOn && m_evt.kind == 8))
            return c.rect;
    }
    return {};
}

// Зовут смена трека, пауза, настройки и свой таймер: островок музыки мог переехать, а окошко — открыться
void TaskbarWindow::syncLyrics()
{
    if (!lyricsOn() || !m_media)
    {
        if (m_lyrTimer)
            m_lyrTimer->stop();
        delete m_lyrPane.data();
        delete m_lyrics;
        m_lyrics = nullptr;
        return;
    }
    const State& s = m_state;
    if (!m_lyrics)
    {
        m_lyrics = new Lyrics::Loader(this);
        connect(m_lyrics, &Lyrics::Loader::changed, this, [this] {
            if (m_lyrPane)
                m_lyrPane->setLines(m_lyrics->lines());
            syncLyrics();
        });
    }
    if (!m_lyrPane)
    {
        m_lyrPane = new LyricsPane(this);
        m_lyrPane->setTextFont(textFont(18, true));
        m_lyrPane->level = [this] { return double(outputLevel()); };
        m_lyrPane->setTrack(s.title, s.artist, false); // включили посреди песни — название и так видно
        m_lyrPane->setLines(m_lyrics->lines());
    }
    if (!m_lyrTimer)
    {
        m_lyrTimer = new QTimer(this);
        m_lyrTimer->setInterval(LyricsPane::SyncMs);
        connect(m_lyrTimer, &QTimer::timeout, this, &TaskbarWindow::syncLyrics);
    }
    if (s.playerPresent && !s.title.isEmpty())
    {
        m_lyrPane->setTrack(s.title, s.artist, s.playing); // раньше загрузки: строки из кэша приходят сразу
        m_lyrics->setTrack(s.title, s.artist, s.durMs);
        m_lyrPane->setNote(m_lyrics->none() ? TXT("Текст не найден") : QString());
    }
    LyricsPane::Now now;
    const QRect music = musicRect();
    now.open = s.playerPresent && !music.isEmpty() && isVisible() && !m_fullscreen && !m_gameShow && !focusOn() && !m_dragging && !m_resizing && !m_freeDrag && m_hide.off <= 0
               && m_hide.state.shown && !m_menuOpen && !QApplication::activePopupWidget() && !Flyout::current() && !(m_previewWin && m_previewWin->isVisible());
    now.playing = s.playing;
    const int shift = m_lyrics->shift() - Settings::get().taskbarLyricsDelay * 100; // своё у песни и общее для всех
    now.pos = s.posMs + shift;
    if (s.durMs > 0)
        now.pos = TaskbarAnim::shownPos(s.posMs, s.durMs, s.playing && s.posStamp > 0, QDateTime::currentMSecsSinceEpoch() - s.posStamp, 0) + shift;
    now.music = toGlobal(music);
    now.bar = toGlobal(QRect(0, m_layout.top, width(), height() - m_layout.top));
    now.below = Settings::get().panelOut().y() < 0;
    now.wholeLine = Settings::get().taskbarLyricsLight == 1;
    now.animate = canAnimate();
    if (m_fullscreen || !isVisible())
        m_lyrPane->vanish();      // над игрой ничего не доигрываем
    else
        m_lyrPane->sync(now);
    if (s.playerPresent && !m_lyrTimer->isActive())
        m_lyrTimer->start();
    else if (!s.playerPresent && !m_lyrPane->isVisible())
        m_lyrTimer->stop();
}

void TaskbarWindow::addLyricsMenu(QMenu& sub)
{
    if (!m_lyrics)
        return;
    const auto shift = [this](int ms) {
        if (m_lyrics)
            m_lyrics->addShift(ms);
    };
    if (!m_lyrics->lines().isEmpty())
    {
        connect(sub.addAction(TXT("Текст отстаёт: раньше на 0,5 с")), &QAction::triggered, this, [shift] { shift(500); });
        connect(sub.addAction(TXT("Текст спешит: позже на 0,5 с")), &QAction::triggered, this, [shift] { shift(-500); });
        connect(sub.addAction(TXT("Это не та песня")), &QAction::triggered, this, [this] {
            if (m_lyrics)
                m_lyrics->nextVariant();
        });
        sub.addSeparator();
    }
    else
    {
        sub.addAction(TXT("Текст не найден"))->setEnabled(false);
        sub.addSeparator();
    }
    connect(sub.addAction(TXT("Сдвиг для всех песен…")), &QAction::triggered, this, [] {
        WinShell::startSelf({QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("taskbar.lyricsDelay")});
    });
    connect(sub.addAction(TXT("Папка со своими текстами (.lrc)")), &QAction::triggered, this, [] {
        QDir().mkpath(Lyrics::folder());
        WinShell::open(QDir::toNativeSeparators(Lyrics::folder()));
    });
}
