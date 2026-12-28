#include "PlayerSpill.h"

#include "Settings.h"
#include "Theme.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QVariantAnimation>
#include <algorithm>
#include <cmath>
#include <cstring>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
constexpr wchar_t Name[] = L"Local\\StartMenu.App.PlayerSpill";
constexpr quint32 Magic = 0x53504C31; // «SPL1»

struct Shared
{
    quint32 magic;
    volatile LONG seq; // нечётный — идёт запись
    quint64 window;
    qint32 l, t, w, h;
    quint32 a, b;
    float power;
};

Shared* view(const wchar_t* name)
{
    if (name) // самопроверка: своё имя, живую панель не задеваем
    {
        static Shared* test = nullptr;
        if (!test)
            if (const HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), name))
                test = static_cast<Shared*>(MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
        return test;
    }
    static Shared* live = [] {
        const HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), Name);
        return h ? static_cast<Shared*>(MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    }();
    return live;
}

// Тёмные цвета обложки на тёмном меню не видны: поднимаем светлоту, оттенок и насыщенность прежние
QColor lift(const QColor& c, bool light)
{
    QColor h = c.toHsl();
    if (const float least = light ? 0.5f : 0.62f; h.lightnessF() < least)
        h.setHslF(qMax(0.f, h.hslHueF()), h.hslSaturationF(), least);
    return h.toRgb();
}
}

namespace PlayerSpill
{
void publish(const Source& s, const wchar_t* name)
{
    Shared* m = view(name);
    if (!m)
        return;
    const quint32 a = s.a.isValid() ? s.a.rgb() : 0, b = s.b.isValid() ? s.b.rgb() : 0;
    const float power = s.a.isValid() && !s.rect.isEmpty() ? std::clamp(s.power, 0.f, 1.f) : 0.f;
    if (m->magic == Magic && m->window == s.window && m->l == s.rect.x() && m->t == s.rect.y() && m->w == s.rect.width() && m->h == s.rect.height()
        && m->a == a && m->b == b && m->power == power)
        return;
    InterlockedIncrement(&m->seq);
    m->window = s.window;
    m->l = s.rect.x();
    m->t = s.rect.y();
    m->w = s.rect.width();
    m->h = s.rect.height();
    m->a = a;
    m->b = b;
    m->power = power;
    m->magic = Magic;
    InterlockedIncrement(&m->seq);
}

bool read(Source& s, const wchar_t* name)
{
    Shared* m = view(name);
    if (!m)
        return false;
    for (int i = 0; i < 4; ++i)
    {
        const LONG before = InterlockedCompareExchange(&m->seq, 0, 0);
        Shared c;
        std::memcpy(&c, const_cast<const Shared*>(m), sizeof(c));
        MemoryBarrier();
        if ((before & 1) || before != InterlockedCompareExchange(&m->seq, 0, 0))
            continue;
        if (c.magic != Magic || c.power <= 0 || !IsWindow(reinterpret_cast<HWND>(static_cast<quintptr>(c.window))))
            return false;
        s = {QRect(c.l, c.t, c.w, c.h), QColor::fromRgb(c.a), QColor::fromRgb(c.b), c.power, static_cast<quintptr>(c.window)};
        return true;
    }
    return false;
}

QRectF toMenu(const QRect& screen, const QRect& menu, qreal dpr)
{
    return QRectF((screen.x() - menu.x()) / dpr, (screen.y() - menu.y()) / dpr, screen.width() / dpr, screen.height() / dpr);
}

namespace
{
constexpr qreal LevelTau = 90; // мс: за ползунком свет идёт мягко, но без заметного отставания

struct Levels
{
    qreal now[3] = {-1, -1, -1}; // -1 — ещё не показывали: сразу нужное значение
    QElapsedTimer clock;
    QVariantAnimation* anim = nullptr;

    static qreal target(int l)
    {
        const Settings& s = Settings::get();
        return l == Glow ? (s.mediaGlow ? s.mediaGlowLevel / 100.0 : 0) : l == Spill ? (s.playerSpill ? s.playerSpillLevel / 100.0 : 0) : (s.taskbarAmbient ? s.taskbarAmbientLevel / 100.0 : 0);
    }
    void step()
    {
        const qreal k = 1 - std::exp(-static_cast<qreal>(std::clamp(clock.restart(), qint64(1), qint64(100))) / LevelTau);
        bool moving = false;
        for (int l = 0; l < 3; ++l)
        {
            if (now[l] < 0)
                continue;
            const qreal to = target(l);
            now[l] = std::abs(to - now[l]) < 0.002 ? to : now[l] + (to - now[l]) * k;
            moving = moving || now[l] != to;
        }
        if (!moving)
            anim->stop();
    }
};
Levels& levels()
{
    static Levels l;
    return l;
}
}

QVariantAnimation* levelClock()
{
    Levels& l = levels();
    if (!l.anim)
    {
        l.anim = new QVariantAnimation(QCoreApplication::instance());
        l.anim->setStartValue(0.0);
        l.anim->setEndValue(1.0);
        l.anim->setDuration(1000);
        l.anim->setLoopCount(-1);
        QObject::connect(l.anim, &QVariantAnimation::valueChanged, l.anim, [&l] { l.step(); });
    }
    return l.anim;
}

qreal shown(Level i)
{
    Levels& l = levels();
    const qreal to = Levels::target(i);
    if (l.now[i] < 0 || !Theme::motion())
        l.now[i] = to;
    else if (l.now[i] != to && levelClock()->state() != QAbstractAnimation::Running)
    {
        l.clock.start();
        l.anim->start();
    }
    return l.now[i];
}

bool colorless(const QColor& c)
{
    const QColor r = c.toRgb();
    return qMax(r.red(), qMax(r.green(), r.blue())) - qMin(r.red(), qMin(r.green(), r.blue())) < 20;
}

qreal strength(qreal level, bool light)
{
    return (light ? 0.26 : 0.42) * std::pow(std::clamp(level, 0.0, 100.0) / 100.0, 0.8);
}

void paint(QPainter& p, const QSizeF& menu, qreal radius, const Lamp& lamp, qreal alpha, bool light, Cache& cache)
{
    alpha *= lamp.power;
    if (alpha <= 0.002 || lamp.rect.isEmpty() || !lamp.a.isValid() || menu.isEmpty())
        return;
    const qreal W = menu.width(), H = menu.height();
    const bool above = lamp.rect.center().y() < H / 2;
    const qreal gap = qMax(0.0, above ? -lamp.rect.bottom() : lamp.rect.top() - H);
    alpha *= std::exp(-gap / 180.0); // меню отодвинули от плеера — свет слабее
    const QColor a = lift(lamp.a, light), b = lift(lamp.b.isValid() ? lamp.b : lamp.a, light);
    if (colorless(lamp.a) && colorless(lamp.b.isValid() ? lamp.b : lamp.a))
        alpha *= 0.22; // без цвета свет нейтральный — едва заметный
    const qreal w = lamp.rect.width();
    // От плеера во всю ширину свет стекает вниз, от небольшого острова — стелется вдоль нижней кромки
    const qreal rx = qMax(0.42 * w, 440.0), ry = above ? std::clamp(0.62 * H, 140.0, 320.0) : std::clamp(0.46 * H, 120.0, 260.0);
    const qreal xa = lamp.rect.left() + 0.28 * w, xb = lamp.rect.left() + 0.72 * w;
    if (alpha <= 0.002 || xa - rx > W || xb + rx < 0)
        return;
    const qreal dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;
    const QString key = QStringLiteral("%1x%2@%3|%4|%5|%6|%7|%8|%9").arg(W).arg(H).arg(dpr).arg(qRound(lamp.rect.left())).arg(qRound(w)).arg(above).arg(a.rgb()).arg(b.rgb()).arg(radius);
    if (cache.key != key)
    {
        cache.key = key;
        // Только полоса, куда свет достаёт
        cache.image = QImage(QSize(qMax(1, qCeil(W * dpr)), qMax(1, qCeil(ry * dpr))), QImage::Format_ARGB32_Premultiplied);
        cache.image.fill(Qt::transparent);
        cache.image.setDevicePixelRatio(dpr);
        QPainter g(&cache.image);
        g.setRenderHint(QPainter::Antialiasing);
        const qreal top = above ? 0 : H - ry;
        QPainterPath clip;
        clip.addRoundedRect(QRectF(0, -top, W, H), radius, radius);
        g.setClipPath(clip);
        g.setPen(Qt::NoPen);
        const auto blob = [&](qreal x, QColor c) {
            QRadialGradient r(QPointF(0, 0), 1);
            for (int k = 0; k <= 10; ++k)
            {
                const qreal u = 1 - k / 10.0;
                c.setAlphaF(static_cast<float>(0.75 * u * u * (3 - 2 * u)));
                r.setColorAt(k / 10.0, c);
            }
            g.save();
            g.translate(x, above ? 0 : ry);
            g.scale(rx, ry);
            g.setBrush(r);
            g.drawEllipse(QPointF(0, 0), 1, 1);
            g.restore();
        };
        blob(xa, a);
        blob(xb, b);
    }
    p.save();
    p.setOpacity(p.opacity() * alpha);
    if (!light)
        p.setCompositionMode(QPainter::CompositionMode_Plus); // свет складывается, как у самого плеера
    p.drawImage(QPointF(0, above ? 0 : H - ry), cache.image);
    p.restore();
}

QStringList selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("отсвет: ") + QString::fromUtf8(what);
    };
    // Сила света после ползунка: без скачка, ровно до нового значения; выключенный свет гаснет. Настройки — только в памяти
    {
        Settings& s = Settings::get();
        const bool glow = s.mediaGlow, motion = Theme::MotionOn;
        const int level = s.mediaGlowLevel;
        Theme::MotionOn = false;
        s.mediaGlow = true;
        s.mediaGlowLevel = 100;
        shown(Glow);
        Theme::MotionOn = true;
        const auto run = [&](qreal to, const char* what) {
            qreal last = shown(Glow), jump = 0;
            int steps = 0;
            QEventLoop loop;
            QObject ctx;
            QObject::connect(levelClock(), &QVariantAnimation::valueChanged, &ctx, [&] {
                const qreal v = shown(Glow);
                jump = qMax(jump, std::abs(v - last));
                last = v;
                ++steps;
            });
            QTimer::singleShot(900, &loop, &QEventLoop::quit);
            loop.exec();
            if (last != to || steps < 8 || jump > 0.7 || levelClock()->state() == QAbstractAnimation::Running)
                bad << QStringLiteral("сила света: %1 — дошла до %2, шагов %3, самый большой %4").arg(QString::fromUtf8(what)).arg(last).arg(steps).arg(jump);
        };
        s.mediaGlowLevel = 20;
        run(0.2, "ползунок");
        s.mediaGlow = false;
        run(0, "выключили");
        s.mediaGlow = glow;
        s.mediaGlowLevel = level;
        Theme::MotionOn = false;
        shown(Glow);
        Theme::MotionOn = motion;
    }

    // Общая память: своё имя, окно — рабочий стол (точно существует)
    const wchar_t* name = L"Local\\StartMenu.Test.PlayerSpill";
    const Source src{QRect(300, 1390, 330, 44), QColor(255, 40, 200), QColor(120, 60, 255), 0.8f, reinterpret_cast<quintptr>(GetDesktopWindow())};
    Source got;
    check(!read(got, name), "пустая память");
    publish(src, name);
    check(read(got, name) && got.rect == src.rect && got.a == src.a && got.b == src.b && qFuzzyCompare(got.power, src.power), "запись и чтение");
    Source gone = src;
    gone.window = 1;
    publish(gone, name);
    check(!read(got, name), "окна панели нет — света нет");
    Source off = src;
    off.power = 0;
    publish(off, name);
    check(!read(got, name), "пауза — света нет");

    check(toMenu(QRect(900, 1500, 300, 60), QRect(600, 600, 1500, 750), 1.5) == QRectF(200, 600, 200, 40), "координаты при масштабе 150 %");

    // Где самое яркое место нижней кромки: идёт за островом и за меню
    const auto draw = [](const QSize& menu, const QRectF& lamp, qreal alpha = 0.4) {
        QImage img(menu, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(20, 20, 24));
        QPainter p(&img);
        Cache c;
        paint(p, menu, 8, {lamp, QColor(255, 40, 200), QColor(255, 40, 200), 1.0}, alpha, false, c);
        return img;
    };
    const auto peak = [](const QImage& img, int y) {
        int best = 0, from = 0, to = 0;
        for (int x = 0; x < img.width(); ++x)
            if (const int r = qRed(img.pixel(x, y)); r > best)
                best = r, from = to = x;
            else if (r == best)
                to = x;
        return best > 21 ? (from + to) / 2 : -1;
    };
    const QSize menu(1200, 480);
    const int y = menu.height() - 12;
    check(qAbs(peak(draw(menu, {400, 490, 300, 44}), y) - 550) <= 6, "свет не под островом");
    check(qAbs(peak(draw(menu, {700, 490, 300, 44}), y) - 850) <= 6, "остров сдвинули — свет не пошёл за ним");
    check(qAbs(peak(draw(QSize(1500, 480), {550, 490, 300, 44}), y) - 700) <= 6, "меню стало шире и съехало — свет не на месте");
    check(peak(draw(menu, {-900, 490, 300, 44}), y) < 0, "остров далеко в стороне, а меню освещено");
    const QImage low = draw(menu, {400, 490, 300, 44}), high = draw(menu, {0, -160, 1200, 150});
    check(qRed(low.pixel(550, 470)) > 40 && qRed(low.pixel(550, 10)) == 20, "свет снизу дошёл до верха");
    check(qRed(high.pixel(400, 8)) > 40 && qRed(high.pixel(400, 470)) == 20, "свет сверху дошёл до низа");
    check(qRed(draw(menu, {400, 780, 300, 44}).pixel(550, 470)) < qRed(low.pixel(550, 470)) - 10, "меню далеко от панели, а свет тот же");
    {
        QImage img(menu, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(20, 20, 24));
        QPainter p(&img);
        Cache c;
        const QColor text(236, 238, 246); // цвет текста: серый с лёгким голубым
        paint(p, menu, 8, {{400, 490, 300, 44}, text, text, 1.0}, 0.4, false, c);
        p.end();
        check(qRed(img.pixel(550, 470)) - 20 < (qRed(low.pixel(550, 470)) - 20) / 2, "свет без цвета слишком яркий");
    }
    check(strength(100, false) > strength(60, false) && strength(60, false) > strength(10, false) && strength(60, true) < strength(60, false), "сила по ползунку");
    return bad;
}
}
