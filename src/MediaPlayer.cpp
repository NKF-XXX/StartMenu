#include "MediaPlayer.h"
#include "Lang.h"
#include "MediaSession.h"
#include "PanelMenu.h"
#include "PlayerSpill.h"
#include "Settings.h"
#include "Config.h"
#include "AppIcon.h"
#include "IconCache.h"
#include "Shell.h"
#include "Demo.h"
#include "Skin.h"
#include "Theme.h"

#include <QContextMenuEvent>
#include <QDateTime>
#include <cmath>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>

#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>

MediaPlayer::MediaPlayer(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAttribute(Qt::WA_NoSystemBackground);
    m_tick = new QTimer(this);
    m_tick->setInterval(500);
    connect(m_tick, &QTimer::timeout, this, [this] {
        if (isVisible() && m_panel && m_playing && m_durationMs > 0 && !m_anim->isActive())
            update();
    });
    m_anim = new QTimer(this); // таймеры работают, только пока плеер на экране (см. showEvent/hideEvent)
    m_anim->setInterval(33);
    connect(m_anim, &QTimer::timeout, this, &MediaPlayer::animate);
    connect(PlayerSpill::levelClock(), &QVariantAnimation::valueChanged, this, [this] { update(); }); // силу подсветки меняют ползунком
    hide(); // только после таймеров: hide() вызывает hideEvent, а он их останавливает
    if (Demo::active())
    {
        // Снимки для страницы проекта: выдуманный трек вместо того, что играет у пользователя.
        // Позиция замирает на 1:24 (часы позиции не идут).
        apply(Demo::player());
        m_posClock.invalidate();
        return;
    }
    if (qEnvironmentVariableIsSet("STARTMENU_NO_MEDIA"))
        return; // снимки без демо-режима: настоящий плеер пользователя в кадр не попадает
    // Ответ приходит из фонового потока — передаём в окно через очередь событий Qt.
    QPointer<MediaPlayer> self(this);
    m_watcher = std::make_unique<Media::Watcher>([self](const Media::State& s) {
        if (!self)
            return;
        QMetaObject::invokeMethod(self, [self, s] {
            if (self)
                self->apply(s);
        }, Qt::QueuedConnection);
    });
}

MediaPlayer::~MediaPlayer()
{
    m_watcher.reset(); // сначала останавливаем фоновый поток
}

bool MediaPlayer::hasMedia() const
{
    return (m_widgetKind != 0 || Settings::get().mediaPlayer > 0) && m_present && !m_dismissed;
}

void MediaPlayer::setWidgetLayout(int kind)
{
    if (m_widgetKind == kind)
        return;
    m_widgetKind = kind;
    m_panel = kind == 2;
    resetHover();
    endTrackFade();
    setCursor(Qt::ArrowCursor);
    updateAnimTimer();
    update();
}

bool MediaPlayer::wantsPanel() const
{
    return Settings::get().mediaPlayer == 2;
}

void MediaPlayer::setPanel(bool panel)
{
    if (m_panel == panel)
        return;
    m_panel = panel;
    resetHover();
    endTrackFade();
    updateAnimTimer();
    update();
}

void MediaPlayer::refresh()
{
    if (m_watcher)
        m_watcher->refresh();
}

void MediaPlayer::command(Media::Command c, qint64 ms)
{
    if (m_watcher)
        m_watcher->command(c, ms);
}

bool MediaPlayer::light(QColor& a, QColor& b) const
{
    if (!hasMedia() || !m_playing)
        return false;
    if (Settings::get().mediaColor && m_glowA.isValid())
    {
        a = m_glowA;
        b = m_glowB;
    }
    else
        a = b = Theme::playerNeutral();
    return true;
}

void MediaPlayer::playPause()
{
    command(Media::Command::PlayPause);
}

void MediaPlayer::setWindowShown(bool shown)
{
    if (m_watcher)
        m_watcher->setActive(shown);
}

void MediaPlayer::setAsleep(bool on)
{
    if (on == m_asleep)
        return;
    m_asleep = on;
    setWindowShown(!on);
    if (on)
        m_tick->stop();
    else
    {
        refresh();
        if (isVisible())
            m_tick->start();
        update();
    }
    updateAnimTimer();
}

// Значок источника звука: берём у Windows (Spotify — его логотип, браузер — значок браузера). Не нашли — наша иконка.
void MediaPlayer::resolveApp(const QString& appId)
{
    m_app = appId;
    QImage icon;
    const QString path = WinShell::mediaSourcePath(appId);
    if (!path.isEmpty())
        icon = WinShell::loadIcon(path, 128).toImage();
    if (icon.isNull())
        icon = AppIcon::render(128);
    const IconCache::Backdrop b = IconCache::makeBackdrop(icon);
    m_appIcon = icon;
    m_appSoft = b.soft;
    m_appPlate = b.plate;
}

void MediaPlayer::playerColors(QColor& tint, QColor& glowA, QColor& glowB) const
{
    if (Settings::get().mediaColor && m_glowA.isValid())
    {
        tint = glowA = m_glowA;   // кнопка «играть» и полоса — одного цвета
        glowB = m_glowB;
        if (const QColor back = Settings::menuBack(); back.isValid() && !Theme::Light && Theme::PanelBg.a < 128)
        {
            tint = glowA = Theme::apartFrom(glowA, back);
            glowB = Theme::apartFrom(glowB, back);
        }
    }
    else
    {
        tint = Theme::playerNeutral();
        glowA = glowB = QColor(110, 110, 116); // подсветка без цвета: приглушённая, чтобы не слепила белым
    }
}

namespace
{
    // Обложка «на полпути»: прошлая и поверх неё новая с силой t
    QImage mixImages(const QImage& a, const QImage& b, qreal t)
    {
        if (a.isNull() || b.isNull())
            return t < 0.5 ? a : b;
        QImage out(b.size(), QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::transparent);
        QPainter p(&out);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QImage under = a.scaled(b.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawImage((b.width() - under.width()) / 2, (b.height() - under.height()) / 2, under);
        p.setOpacity(t);
        p.drawImage(0, 0, b);
        return out;
    }
}

MediaPlayer::Track MediaPlayer::shownTrack() const
{
    Track now{m_art, m_artBlur, m_appIcon, m_appSoft, m_appPlate, {}, {}, {}, m_title, m_artist, 1};
    playerColors(now.tint, now.glowA, now.glowB);
    if (m_trk >= 1)
        return now;
    // Переход перебили новым треком: продолжаем с того, что сейчас на экране
    now.art = mixImages(m_from.art, now.art, m_trk);
    now.artBlur = mixImages(m_from.artBlur, now.artBlur, m_trk);
    if (m_trk < 0.5)
    {
        now.appIcon = m_from.appIcon;
        now.appSoft = m_from.appSoft;
        now.appPlate = m_from.appPlate;
    }
    now.tint = Skin::mix(m_from.tint, now.tint, m_trk);
    now.glowA = Skin::mix(m_from.glowA, now.glowA, m_trk);
    now.glowB = Skin::mix(m_from.glowB, now.glowB, m_trk);
    if (m_from.title != m_title || m_from.artist != m_artist)
    {
        const qreal old = m_from.textAlpha * (1 - qMin(1.0, m_trk / 0.6)), fresh = qMax(0.0, (m_trk - 0.4) / 0.6);
        if (old > fresh)
        {
            now.title = m_from.title;
            now.artist = m_from.artist;
        }
        now.textAlpha = qMax(old, fresh);
    }
    return now;
}

void MediaPlayer::endTrackFade()
{
    m_trk = 1;
    m_from = {};
    m_trkTick.stop();
}

void MediaPlayer::repaintPart(int part)
{
    if (part == Skin::MediaBody)
        update();
    else
        update(partRect(part).adjusted(-2, -2, 2, 2));
}

void MediaPlayer::resetHover()
{
    m_hover = m_pressed = -1;
    m_hoverFade.clear();
    m_pressFade.clear();
}

void MediaPlayer::apply(const Media::State& s)
{
    const bool before = hasMedia();
    const Track was = shownTrack();
    bool newTrack = false;
    if (const QString app = QString::fromStdWString(s.app); app != m_app || m_appIcon.isNull())
        resolveApp(app);
    m_present = s.present;
    m_title = QString::fromStdWString(s.title);
    m_artist = QString::fromStdWString(s.artist);
    m_playing = s.playing;
    m_canPrev = s.canPrev;
    m_canNext = s.canNext;
    m_canSeek = s.canSeek;
    m_durationMs = s.durationMs;
    if (m_seekFrac < 0) // пока тянут ползунок, позицию от плеера не принимаем
    {
        m_positionMs = s.positionMs;
        m_posClock.start();
    }
    const QString key = m_title + QLatin1Char('|') + m_artist;
    // Обложка обрабатывается при смене трека — и ещё когда она пришла позже (Spotify присылает её с задержкой
    // уже после смены трека; раньше такая обложка терялась до следующего трека).
    const bool artArrived = key == m_key && m_art.isNull() && !s.art.empty() && !qEnvironmentVariableIsSet("STARTMENU_NO_ART");
    if (key != m_key || artArrived)
    {
        newTrack = true;
        m_key = key;
        m_art = s.art.empty() ? QImage() : QImage::fromData(s.art.data(), int(s.art.size()));
        if (qEnvironmentVariableIsSet("STARTMENU_NO_ART"))
            m_art = QImage(); // для снимков: показать заглушку вместо обложки
        // Размытая обложка для фона панели: сжать до крошечной и растянуть обратно — получается мягкое пятно.
        m_artBlur = m_art.isNull() ? m_appSoft.scaled(240, 240, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                   : m_art.scaled(24, 24, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
                                         .scaled(240, 240, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        // Цвета подсветки: левая и правая половины обложки, насыщеннее и светлее; без обложки — акцент.
        const auto vivid = Theme::coverColor;
        if (!m_art.isNull())
        {
            // Самые «сочные» цвета обложки: из уменьшенной до 16×16 картинки берём насыщенный и заметный цвет,
            // второй — тоже яркий, но другого оттенка. Среднее по картинке дало бы серый.
            const QImage small16 = m_art.scaled(16, 16, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
            QColor best, second;
            qreal bestScore = -1, secondScore = -1;
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                {
                    const QColor c = small16.pixelColor(x, y);
                    const qreal score = c.hsvSaturationF() * (0.35 + 0.65 * c.valueF());
                    if (score > bestScore)
                    {
                        bestScore = score;
                        best = c;
                    }
                }
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                {
                    const QColor c = small16.pixelColor(x, y);
                    qreal dh = std::abs(c.hsvHueF() - best.hsvHueF());
                    dh = qMin(dh, 1.0 - dh);
                    if (dh < 0.08)
                        continue; // слишком похож на первый
                    const qreal score = c.hsvSaturationF() * (0.35 + 0.65 * c.valueF());
                    if (score > secondScore)
                    {
                        secondScore = score;
                        second = c;
                    }
                }
            m_glowA = vivid(best);
            m_glowB = (second.isValid() && secondScore > 0.12) ? vivid(second) : [&] {
                QColor h = m_glowA.toHsl(); // обложка почти одного цвета — берём соседний оттенок
                h.setHslF(std::fmod(h.hslHueF() + 0.08f + 1.0f, 1.0f), h.hslSaturationF(), h.lightnessF());
                return h.toRgb();
            }();
        }
        else
        {
            m_glowA = QColor();
            m_glowB = QColor();
        }
    }
    // Скрыт крестиком — пока где-нибудь снова не включат музыку или видео.
    // Сначала ждём, что пауза дошла до плеера (иначе первый же ответ «ещё играет» вернул бы плеер обратно).
    if (m_dismissed)
    {
        if (!s.present || !s.playing)
            m_sawPause = true;
        else if (m_sawPause)
            m_dismissed = false;
    }
    updateAnimTimer();
    if (newTrack)
    {
        // Плавно — только когда прошлый трек был на большой панели перед глазами
        if (before && hasMedia() && m_panel && isVisible() && Theme::motion())
        {
            m_from = was;
            m_trk = 0;
            m_trkTick.kick();
        }
        else
            endTrackFade();
    }
    if (before != hasMedia())
        emit availabilityChanged();
    update();
}

QRect MediaPlayer::partRect(int part) const
{
    if (m_widgetKind == 2)
        return Skin::mediaCardRect(rect(), part);
    return m_panel ? Skin::mediaPanelRect(rect(), part, Settings::get().mediaArt == 1) : Skin::mediaPartRect(rect(), part);
}

qint64 MediaPlayer::position() const
{
    qint64 pos = m_positionMs;
    if (m_playing && m_posClock.isValid())
        pos += m_posClock.elapsed();
    return qBound<qint64>(0, pos, m_durationMs);
}

int MediaPlayer::partAt(const QPoint& pos) const
{
    for (int part : {int(Skin::MediaPrev), int(Skin::MediaPlay), int(Skin::MediaNext), int(Skin::MediaClose), int(Skin::MediaCollapse)})
        if (partRect(part).contains(pos))
            return part;
    if (m_panel && m_durationMs > 0 && partRect(Skin::MediaSeek).adjusted(-4, -6, 4, 6).contains(pos))
        return Skin::MediaSeek;
    return rect().contains(pos) ? int(Skin::MediaBody) : -1;
}

qreal MediaPlayer::seekFracAt(const QPoint& pos) const
{
    const QRect sr = partRect(Skin::MediaSeek);
    return qBound(0.0, double(pos.x() - sr.left()) / qMax(1, sr.width()), 1.0);
}

void MediaPlayer::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    MediaPaint m;
    m.r = rect();
    m.title = m_title;
    m.artist = m_artist;
    m.art = m_art;
    m.appIcon = m_appIcon;
    m.appSoft = m_appSoft;
    m.appPlate = m_appPlate;
    m.playing = m_playing;
    m.canPrev = m_canPrev;
    m.canNext = m_canNext;
    m.hover = m_hover;
    m.pressed = m_pressed;
    for (int i = 0; i < int(m.lit.size()); ++i)
    {
        m.lit[size_t(i)] = m_hoverFade.at(i);
        m.push[size_t(i)] = m_pressFade.at(i);
    }
    // Цвет плеера: из обложки или нейтральный — то же правило у плеера на панели и у отсвета
    const Settings& s = Settings::get();
    QColor tint, ca, cb;
    playerColors(tint, ca, cb);
    if (m_trk < 1)
    {
        tint = Skin::mix(m_from.tint, tint, m_trk);
        ca = Skin::mix(m_from.glowA, ca, m_trk);
        cb = Skin::mix(m_from.glowB, cb, m_trk);
        m.trk = m_trk;
        m.prevArt = m_from.art;
        m.prevArtBlur = m_from.artBlur;
        m.prevAppIcon = m_from.appIcon;
        m.prevAppSoft = m_from.appSoft;
        m.prevAppPlate = m_from.appPlate;
        m.prevTitle = m_from.title;
        m.prevArtist = m_from.artist;
        m.prevTextAlpha = m_from.textAlpha;
    }
    m.tintA = m.tintB = tint;
    if (!m_panel)
    {
        Skin::current().paintMediaPlayer(p, m);
        return;
    }
    m.panel = true;
    m.card = m_widgetKind == 2;
    m.positionMs = position();
    m.durationMs = m_durationMs;
    m.canSeek = m_canSeek;
    m.seekFrac = m_seekFrac;
    m.artBackground = !m.card && s.mediaArt == 1 && !m_artBlur.isNull();
    m.artOpacity = s.mediaArtOpacity / 100.0;
    m.artBlur = m_artBlur;
    m.wavePhase = m_phase;
    static const bool demo = qEnvironmentVariableIsSet("STARTMENU_DEMO_GLOW");
    if (demo)
    {
        bool num = false; // STARTMENU_DEMO_GLOW=0.2 — подсветка на заданном уровне (снимки «тихо/громко»)
        const double lv = qEnvironmentVariable("STARTMENU_DEMO_GLOW").toDouble(&num);
        const_cast<MediaPlayer*>(this)->m_amp = 1.0;
        const_cast<MediaPlayer*>(this)->m_glow = num && lv > 0 && lv <= 1 ? lv : 0.85;
        const_cast<MediaPlayer*>(this)->m_phase = 2.0;
    }
    m.waveAmp = s.mediaWave ? m_amp : 0.0;
    if (const qreal k = PlayerSpill::shown(PlayerSpill::Glow); k > 0)
    {
        m.glow = Theme::motion() || demo ? m_glow : (m_playing ? 0.45 : 0.0); // «Без анимации»: свет ровный, не в ритм
        m.glowA = ca;
        m.glowB = cb;
        m.glowK = k;
    }
    m.panelRadius = s.shownEffect() == Settings::Effect::Acrylic ? Skin::glassRadius() : Theme::Radius;
    Skin::current().paintMediaPanel(p, m);
}

// ---------- волна ----------

float MediaPlayer::audioLevel()
{
    // Не пик устройства по умолчанию: он после громкости Windows (на 10 % — почти ноль) и молчит, если плеер
    // играет на другое устройство. Берём максимум по устройствам и играющим сессиям и нормируем по недавнему максимуму
    const float v = m_meter.peak();
    if (v < 0)
        return 0.5f;
    return float(m_gain.feed(v, QDateTime::currentMSecsSinceEpoch()));
}

void MediaPlayer::updateAnimTimer()
{
    if (!m_anim)
        return;
    const Settings& s = Settings::get();
    const bool want = Theme::motion() && m_panel && isVisible() && !m_asleep && (s.mediaWave || s.mediaGlow) && (m_playing || m_amp > 0.01 || m_glow > 0.01);
    if (want && !m_anim->isActive())
        m_anim->start();
    else if (!want && m_anim->isActive())
    {
        m_anim->stop();
        m_amp = 0;
        if (!Theme::motion())
            update();
    }
}

void MediaPlayer::animate()
{
    const qreal peak = m_playing ? double(audioLevel()) : 0.0;
    const qreal target = m_playing ? 0.3 + 0.7 * peak : 0.0;
    m_level += (target - m_level) * 0.25;
    m_amp += (m_level - m_amp) * 0.3;
    // Подсветка «в ритм»: удар — вспышка сразу, затухание плавное.
    m_env = qMax(peak, m_env * 0.86);
    const qreal glowTarget = m_playing ? 0.15 + 0.85 * std::pow(m_env, 1.6) : 0.0;
    m_glow += (glowTarget - m_glow) * (glowTarget > m_glow ? 0.55 : 0.12);
    if (m_playing)
        m_phase += 0.16;
    if (!m_playing && m_amp < 0.01 && m_glow < 0.01)
        updateAnimTimer();
    if (Settings::get().mediaGlow)
        update(); // подсветка занимает всю панель
    else
        update(partRect(Skin::MediaSeek).adjusted(-60, -12, 60, 12));
}

void MediaPlayer::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    m_tick->start();
    updateAnimTimer();
}

void MediaPlayer::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    if (m_tick)
        m_tick->stop();
    if (m_anim)
        m_anim->stop();
    m_meter.reset();
    resetHover();
    endTrackFade();
}

// ---------- мышь ----------

void MediaPlayer::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    if (m_seekFrac >= 0)
    {
        m_seekFrac = seekFracAt(pos);
        update();
        return;
    }
    const int h = partAt(pos);
    if (h != m_hover)
    {
        if (h == Skin::MediaSeek || m_hover == Skin::MediaSeek)
            update(partRect(Skin::MediaSeek).adjusted(-10, -14, 10, 14)); // ручка ползунка под курсором крупнее
        m_hover = h;
        m_hoverFade.set(m_panel && h == Skin::MediaBody ? HoverFade::None : h); // у большой панели пустое место не светится
        // Подсказка у каждой кнопки: что она сделает
        switch (h)
        {
        case Skin::MediaPrev:     setToolTip(TXT("Предыдущий трек")); break;
        case Skin::MediaPlay:     setToolTip(m_playing ? TXT("Пауза") : TXT("Играть")); break;
        case Skin::MediaNext:     setToolTip(TXT("Следующий трек")); break;
        case Skin::MediaClose:    setToolTip(TXT("Пауза и скрыть плеер — появится снова, когда заиграет музыка")); break;
        case Skin::MediaCollapse: setToolTip(TXT("Свернуть в строку поиска")); break;
        case Skin::MediaSeek:     setToolTip(TXT("Перемотать")); break;
        default:
            if (m_panel)
                setToolTip(QString());
            else
            {
                QString tip = m_artist.isEmpty() ? m_title : m_title + QStringLiteral(" — ") + m_artist;
                if (m_widgetKind == 0)
                    tip += TXT("\nКлик — открыть большой плеер");
                setToolTip(tip);
            }
        }
        const bool clickable = (h > int(Skin::MediaBody) && (h != Skin::MediaSeek || m_canSeek)) ||
                               (!m_panel && m_widgetKind == 0 && h == Skin::MediaBody);
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }
}

void MediaPlayer::leaveEvent(QEvent*)
{
    if (m_seekFrac >= 0)
        return;
    m_hover = -1;
    m_hoverFade.set(HoverFade::None);
    m_pressFade.set(HoverFade::None);
    update();
}

void MediaPlayer::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const int part = partAt(e->position().toPoint());
    if (m_widgetKind != 0 && part == Skin::MediaBody)
    {
        e->ignore();   // пустое место в виджете — за него виджет можно тянуть
        return;
    }
    m_pressed = part;
    if (part == Skin::MediaPrev || part == Skin::MediaPlay || part == Skin::MediaNext || part == Skin::MediaClose
        || part == Skin::MediaCollapse)
        m_pressFade.set(part);
    if (m_pressed == Skin::MediaSeek && m_canSeek)
        m_seekFrac = seekFracAt(e->position().toPoint());
    update();
}

void MediaPlayer::mouseReleaseEvent(QMouseEvent* e)
{
    const int part = partAt(e->position().toPoint());
    const int pressed = m_pressed;
    m_pressed = -1;
    m_pressFade.set(HoverFade::None);
    if (m_seekFrac >= 0)
    {
        // Отпустили ползунок — перематываем туда.
        const qint64 ms = qint64(m_seekFrac * m_durationMs);
        m_seekFrac = -1;
        m_positionMs = ms;
        m_posClock.start();
        command(Media::Command::Seek, ms);
        update();
        return;
    }
    update();
    if (e->button() != Qt::LeftButton || part != pressed)
        return;
    switch (part)
    {
    case Skin::MediaPlay:
        m_positionMs = position(); // зафиксировать позицию на паузе
        m_posClock.start();
        m_playing = !m_playing; // сразу показываем новое состояние, не дожидаясь плеера
        command(Media::Command::PlayPause);
        updateAnimTimer();
        break;
    case Skin::MediaNext:
        if (m_canNext)
            command(Media::Command::Next);
        break;
    case Skin::MediaPrev:
        if (m_canPrev)
            command(Media::Command::Previous);
        break;
    case Skin::MediaClose:
        // Ставим на паузу и прячем; приложение-плеер не закрываем.
        m_sawPause = !m_playing;
        if (m_playing)
            command(Media::Command::Pause);
        m_playing = false;
        m_dismissed = true;
        resetHover();
        emit availabilityChanged();
        break;
    case Skin::MediaCollapse:
        setMode(1); // свернуть в строку поиска
        break;
    case Skin::MediaBody:
        if (!m_panel && m_widgetKind == 0)
            setMode(2); // клик по треку в компактном — раскрыть панель
        break;
    default:
        break;
    }
}

void MediaPlayer::setMode(int mode)
{
    // Настройку берём свежую из файла (её могло поменять окно настроек) и сообщаем окну настроек.
    Settings& s = Settings::get();
    {
        const FileLock lock;
        s.load();
        s.mediaPlayer = mode;
        s.save();
    }
    s.apply();
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
    resetHover();
    emit availabilityChanged();
}

void MediaPlayer::saveLight()
{
    Settings& s = Settings::get();
    const bool glow = s.mediaGlow, spill = s.playerSpill;
    const int glowLevel = s.mediaGlowLevel, spillLevel = s.playerSpillLevel;
    {
        const FileLock lock;
        s.load(); // остальное могли сменить в окне настроек
        s.mediaGlow = glow;
        s.mediaGlowLevel = glowLevel;
        s.playerSpill = spill;
        s.playerSpillLevel = spillLevel;
        s.save();
    }
    for (const wchar_t* name : {L"Local\\StartMenu.App.SettingsReload", L"Local\\StartMenu.App.TaskbarReload"})
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
}

void MediaPlayer::contextMenuEvent(QContextMenuEvent* e)
{
    QMenu menu(this);
    const Settings& s = Settings::get();
    auto add = [&](const QString& text, bool checked) {
        QAction* a = menu.addAction(text);
        a->setCheckable(true);
        a->setChecked(checked);
        return a;
    };
    // В виджете «Плеер» вид (строка/карточка) зависит от размера виджета, а выключается он в настройках — этих пунктов там нет
    const bool inWidget = m_widgetKind != 0;
    const bool bigView = inWidget ? m_widgetKind == 2 : s.mediaPlayer == 2;
    QAction *big = nullptr, *compactAct = nullptr, *artThumb = nullptr, *artBg = nullptr, *off = nullptr;
    if (!inWidget)
    {
        big = add(TXT("Большой — над меню"), s.mediaPlayer == 2);
        compactAct = add(TXT("Компактный — в строке поиска"), s.mediaPlayer == 1);
        menu.addSeparator();
        artThumb = add(TXT("Обложка миниатюрой"), s.mediaArt == 0);
        artBg = add(TXT("Обложка на весь фон"), s.mediaArt == 1);
        artThumb->setEnabled(bigView);
        artBg->setEnabled(bigView);
    }
    QAction* wave = add(TXT("Волна на ползунке"), s.mediaWave);
    wave->setEnabled(bigView);
    menu.addSeparator();
    QAction* colorArt = add(TXT("Цвет из обложки"), s.mediaColor);
    // Сила света — ползунками: видно сразу, запись после паузы. Крайнее левое положение выключает
    const auto percent = [](int v) { return v < 1 ? TXT("Выкл") : QStringLiteral("%1%").arg(v); };
    const auto slider = [&](const QString& text, bool Settings::*on, int Settings::*level) {
        PanelMenu::addSliderTo(&menu, TaskbarLook(), text, 0, 100, s.*on ? s.*level : 0, [this, on, level](int v) {
            Settings& w = Settings::get();
            w.*on = v > 0;
            if (v > 0)
                w.*level = v;
            updateAnimTimer();
            update();
            if (!m_lightSave)
            {
                m_lightSave = new QTimer(this);
                m_lightSave->setSingleShot(true);
                connect(m_lightSave, &QTimer::timeout, this, &MediaPlayer::saveLight);
            }
            m_lightSave->start(250); // пишем, когда ползунок остановился: запись посреди движения даёт рывки
        }, percent);
    };
    if (bigView)
        slider(TXT("Подсветка плеера"), &Settings::mediaGlow, &Settings::mediaGlowLevel);
    if (!inWidget)
        slider(TXT("Отсвет на меню"), &Settings::playerSpill, &Settings::playerSpillLevel);
    if (!inWidget)
    {
        menu.addSeparator();
        off = menu.addAction(TXT("Не показывать плеер"));
    }
    emit busyChanged(true);
    QAction* chosen = PanelMenu::execOrShot(menu, e->globalPos());
    emit busyChanged(false);
    if (m_lightSave && m_lightSave->isActive()) // иначе load() ниже вернул бы прежнюю силу
    {
        m_lightSave->stop();
        saveLight();
    }
    if (!chosen)
        return;
    if (chosen == big)
        setMode(2);
    else if (chosen == compactAct)
        setMode(1);
    else if (chosen == off)
        setMode(0);
    else
    {
        Settings& w = Settings::get();
        const FileLock lock;
        w.load();
        if (chosen == artThumb)
            w.mediaArt = 0;
        else if (chosen == artBg)
            w.mediaArt = 1;
        else if (chosen == wave)
            w.mediaWave = !w.mediaWave;
        else if (chosen == colorArt)
            w.mediaColor = !w.mediaColor;
        w.save();
        w.apply();
        for (const wchar_t* name : {L"Local\\StartMenu.App.SettingsReload", L"Local\\StartMenu.App.TaskbarReload"})
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
            {
                SetEvent(ev);
                CloseHandle(ev);
            }
        updateAnimTimer();
        update();
    }
}
