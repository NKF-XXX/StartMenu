#include "IconFilm.h"

#include "OwnIcons.h"
#include "Settings.h"
#include "Theme.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QPainter>
#include <QWidget>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

namespace
{
    // Фильмы нужного размера: сам столбик после нарезки в памяти не держим
    QHash<QString, QHash<int, IconFilm::Film>> s_films;

    qint64 now()
    {
        static const QElapsedTimer clock = [] { QElapsedTimer t; t.start(); return t; }();
        return clock.elapsed();
    }

    // Батарею и блокировку спрашиваем у Windows не чаще раза в три секунды
    struct Power
    {
        bool battery = false, away = false;
    };
    const Power& power()
    {
        static Power p;
        static qint64 at = -10000;
        if (now() - at < 3000)
            return p;
        at = now();
        SYSTEM_POWER_STATUS s{};
        p.battery = GetSystemPowerStatus(&s) && s.ACLineStatus == 0;
        QUERY_USER_NOTIFICATION_STATE st = QUNS_ACCEPTS_NOTIFICATIONS;
        p.away = SUCCEEDED(SHQueryUserNotificationState(&st)) && st == QUNS_NOT_PRESENT;
        return p;
    }
}

int IconFilm::Film::at(qint64 ms) const
{
    if (ends.isEmpty() || ends.last() <= 0)
        return 0;
    const int t = int(ms % ends.last());
    return qMin(int(std::upper_bound(ends.cbegin(), ends.cend(), t) - ends.cbegin()), int(ends.size()) - 1);
}

int IconFilm::Film::left(qint64 ms) const
{
    return ends.isEmpty() || ends.last() <= 0 ? 1000 : ends[at(ms)] - int(ms % ends.last());
}

QImage IconFilm::pack(const QList<QImage>& frames, const QList<int>& delays)
{
    if (frames.size() < 2 || frames.size() != delays.size())
        return {};
    const int side = frames.first().width();
    QImage out(side, side * int(frames.size()), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    QStringList ms;
    for (int i = 0; i < frames.size(); ++i)
    {
        p.drawImage(0, side * i, frames[i]);
        ms << QString::number(delays[i]);
    }
    p.end();
    out.setText(QStringLiteral("delays"), ms.join(QLatin1Char(',')));
    return out;
}

QList<int> IconFilm::delaysOf(const QImage& strip)
{
    QList<int> out;
    for (const QString& s : strip.text(QStringLiteral("delays")).split(QLatin1Char(','), Qt::SkipEmptyParts))
        out << qBound(20, s.toInt(), MaxMs);
    // Подпись не сходится с картинкой — файл испорчен
    return strip.width() > 0 && out.size() >= 2 && out.size() <= MaxFrames * 2 && strip.height() == strip.width() * out.size() ? out : QList<int>{};
}

QString IconFilm::fileOf(const QString& still)
{
    return still.endsWith(QLatin1String(".png")) ? still.chopped(4) + QStringLiteral("-film.png") : QString();
}

const IconFilm::Film* IconFilm::film(const QString& still, int px)
{
    if (still.isEmpty() || px <= 0)
        return nullptr;
    auto& sizes = s_films[still];
    if (const auto it = sizes.constFind(px); it != sizes.cend())
        return it->frames.isEmpty() ? nullptr : &*it;
    if (sizes.size() >= 4)   // одна программа в четырёх размерах сразу не бывает — остались от прежнего масштаба
        sizes.clear();
    Film f;
    const QString file = fileOf(still);
    if (QImage strip; QFileInfo::exists(file) && strip.load(file, "PNG"))
        if (const QList<int> ms = delaysOf(strip); !ms.isEmpty())
        {
            const int side = strip.width();
            strip = strip.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            int end = 0;
            for (int i = 0; i < ms.size(); ++i)
            {
                QImage one = strip.copy(0, side * i, side, side);
                while (one.width() >= px * 2)
                    one = one.scaled(one.width() / 2, one.height() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                f.frames << QPixmap::fromImage(one.scaled(px, px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
                f.ends << (end += ms[i]);
            }
        }
    const auto it = sizes.insert(px, f);
    return it->frames.isEmpty() ? nullptr : &*it;
}

void IconFilm::forget() { s_films.clear(); }

IconFilm::Play IconFilm::effective(int wish)
{
    if (!Theme::motion() || Settings::get().noMotion || wish == Never)
        return Never;
    return wish == Always && power().battery ? Hover : Play(wish);
}

bool IconFilm::away() { return power().away; }

FilmPlayer::FilmPlayer(QWidget* w) : m_w(w)
{
    m_timer.setSingleShot(true);
    m_timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&m_timer, &QTimer::timeout, w, [this] { tick(); });
}

QPixmap FilmPlayer::frame(const QString& still, int px, int wish, bool over, const QRect& area, bool hold)
{
    const IconFilm::Play play = IconFilm::effective(wish);
    const IconFilm::Film* f = play == IconFilm::Never ? nullptr : IconFilm::film(still, px);
    if (!f)
        return {};
    qint64 ms = now();
    if (play == IconFilm::Hover)
    {
        if (!over)
        {
            m_over.remove(still);
            return f->frames.first();
        }
        if (!m_over.contains(still))
            m_over.insert(still, ms);
        ms -= m_over.value(still);
    }
    if (!hold)
    {
        m_areas += area;
        // Несколько фильмов идут одним тактом, не чаще 25 раз в секунду
        const int wait = qMax(40, f->left(ms));
        if (!m_timer.isActive() || m_timer.remainingTime() > wait)
            m_timer.start(wait);
    }
    return f->frames[f->at(ms)];
}

void FilmPlayer::tick()
{
    if (IconFilm::away())
    {
        m_timer.start(3000);
        return;
    }
    const QRegion areas = std::exchange(m_areas, {});
    if (m_w->isVisible())
        m_w->update(areas);
}
