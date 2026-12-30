#include "LyricsPane.h"
#include "Settings.h"
#include "Shell.h"
#include "Skin.h"
#include "Theme.h"

#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>
#include <algorithm>
#include <cmath>

#include <windows.h>

namespace
{
constexpr double Small = 0.72, RowH = 24, DotGap = 18;
constexpr int Gap = 10, Side = 19, IntroMs = 4000, PauseMs = 4000, LeaveMs = 900, EndMs = 3500;
constexpr double NoteMs = 2500;

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
}

void LyricsPane::Spring::step(double dt, bool animate)
{
    if (!animate)
    {
        x = to;
        v = 0;
        return;
    }
    const int n = std::max(1, int(std::ceil(dt / 0.004)));
    const double h = dt / n;
    for (int i = 0; i < n; ++i)
    {
        v += ((to - x) * k - v * c) * h;
        x += v * h;
    }
}

bool LyricsPane::Spring::rest() const { return std::abs(to - x) < 0.004 && std::abs(v) < 0.04; }

LyricsPane::LyricsPane(QWidget* bar)
    : QWidget(bar, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint | Qt::WindowStaysOnTopHint),
      m_tick(this, [this](double ms) { return step(ms); })
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    m_clock.start();
}

void LyricsPane::setTextFont(QFont f)
{
    f.setPixelSize(18);
    f.setWeight(QFont::DemiBold);
    f.setHintingPreference(QFont::PreferNoHinting);   // слова растут и плывут по долям пикселя
    m_font = f;
}

double LyricsPane::position() const
{
    return double(m_now.pos) + (m_now.playing ? (m_sim >= 0 ? m_sim : double(m_clock.elapsed())) : 0);
}

double LyricsPane::maxWidth() const
{
    const QScreen* scr = QGuiApplication::screenAt(m_now.bar.center());
    return std::min(440.0, (scr ? scr->geometry().width() : 1920) - 60.0);
}

QList<Lyrics::Word> LyricsPane::plain(const QString& text)
{
    QList<Lyrics::Word> out;
    for (const QString& s : text.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        out.append({s, -1, -1, true});
    return out;
}

// Ряды примерно одной ширины: самая узкая ширина, при которой рядов столько же
LyricsPane::Measure LyricsPane::measure(const QList<Lyrics::Word>& words, double scale) const
{
    Measure m;
    if (words.isEmpty())
    {
        m = {48, RowH, {{-DotGap, RowH / 2}, {0, RowH / 2}, {DotGap, RowH / 2}}};
        return m;
    }
    const QFontMetricsF fm(m_font);
    const double space = fm.horizontalAdvance(QLatin1Char(' '));
    QList<double> w;
    for (const Lyrics::Word& x : words)
        w << fm.horizontalAdvance(x.text);
    const auto rows = [&](double max) {
        QList<int> starts{0};
        double cur = w[0];
        for (int i = 1; i < w.size(); ++i)
        {
            const double add = (words[i].gap ? space : 0) + w[i];
            if (cur + add > max)
            {
                starts << i;
                cur = w[i];
            }
            else
                cur += add;
        }
        return starts;
    };
    double hi = maxWidth(), lo = hi / 2;
    QList<int> best = rows(hi);
    if (best.size() > 1)
        for (int i = 0; i < 8; ++i)
        {
            const double mid = (lo + hi) / 2;
            if (const QList<int> r = rows(mid); r.size() == best.size())
            {
                best = r;
                hi = mid;
            }
            else
                lo = mid;
        }
    QString all;
    for (const Lyrics::Word& x : words)
        all += x.text;
    const bool rtl = all.isRightToLeft();
    for (qsizetype r = 0; r < best.size(); ++r)
    {
        const int from = best[r], to = r + 1 < best.size() ? best[r + 1] : int(w.size());
        double width = 0;
        for (int i = from; i < to; ++i)
            width += w[i] + (i > from && words[i].gap ? space : 0);
        double x = -width / 2;
        for (int i = from; i < to; ++i)
        {
            x += i > from && words[i].gap ? space : 0;
            m.at << QPointF((rtl ? -1 : 1) * (x + w[i] / 2) * scale, (double(r) + 0.5) * RowH * scale);
            x += w[i];
        }
        m.w = std::max(m.w, width * scale);
    }
    m.h = double(best.size()) * RowH * scale;
    return m;
}

LyricsPane::LineView& LyricsPane::view(int key, const QList<Lyrics::Word>& words, bool rtl)
{
    for (LineView& l : m_views)
        if (l.key == key && !l.leaving)
            return l;
    LineView l;
    l.key = key;
    const bool exact = key >= 0 && key < m_lines.size() && m_lines[key].exact;
    const QFont f = m_font;
    const QFontMetricsF fm(f);
    if (words.isEmpty())
        l.words.resize(3);
    for (const Lyrics::Word& x : words)
    {
        WordView v;
        v.w = fm.horizontalAdvance(x.text);
        v.path.addText(QPointF(-v.w / 2, (fm.ascent() - fm.descent()) / 2), f, x.text);
        v.at = exact ? x.at : -1; // время слова неизвестно — светится вся строка: догадка расходится с певцом
        v.till = x.till;
        v.rtl = rtl;
        l.words.push_back(std::move(v));
    }
    m_views.push_back(std::move(l));
    return m_views.back();
}

void LyricsPane::place(LineView& l, const Measure& m, double top, double scale, bool now, double wait)
{
    for (size_t i = 0; i < l.words.size() && qsizetype(i) < m.at.size(); ++i)
    {
        WordView& w = l.words[i];
        const QPointF at = m.at[qsizetype(i)];
        if (!w.placed) // новая строка поднимается снизу
        {
            w.placed = true;
            w.x.x = w.x.to = at.x();
            w.y.x = w.y.to = top + at.y() + 22;
        }
        w.wait = wait;
        w.tx = at.x();
        w.ty = top + at.y();
        w.ts = scale;
        w.to = 1;
        w.bright.to = now ? 1 : 0;
    }
}

void LyricsPane::setTrack(const QString& title, const QString& artist, bool intro)
{
    if (title == m_title && artist == m_artist)
        return;
    m_title = title;
    m_artist = artist;
    m_lines.clear();
    m_note.clear();
    m_intro = intro ? IntroMs : 0;
    for (LineView& l : m_views)       // ключи строк у новой песни те же самые — прежние больше не находим
        if (!l.leaving)
            l.key = Hidden;
    m_shown = Hidden - 1;             // разложить заново
}

// Текста нет: говорим об этом под названием, иначе панелька показывается и молча уходит
void LyricsPane::setNote(const QString& note)
{
    if (note == m_note)
        return;
    m_note = note;
    if (!note.isEmpty() && m_intro > 0)
        m_intro = std::max(m_intro, NoteMs);
    if (m_shown == Title)
        m_shown = Hidden - 1; // разложить заново
}

void LyricsPane::setLines(const QList<Lyrics::Line>& lines)
{
    m_lines = lines;
    for (LineView& l : m_views)
        if (!l.leaving && l.key >= 0)
            l.key = Hidden;
    if (m_shown != Title)
        m_shown = Hidden - 1;
}

int LyricsPane::stateNow() const
{
    if (!m_now.open || (!m_now.playing && m_pause >= PauseMs))
        return Hidden;
    const qint64 pos = qint64(position());
    const int i = Lyrics::lineAt(m_lines, pos);
    if (i < 0)                        // до первой строки: название новой песни, потом ничего
        return m_intro > 0 && !m_title.isEmpty() ? Title : Hidden;
    const Lyrics::Line& l = m_lines[i];
    if (i + 1 < m_lines.size())
        return i;
    if (l.text.isEmpty())             // дальше текста нет
        return Hidden;
    return pos < l.words.last().till + EndMs ? i : Hidden;
}

void LyricsPane::lay(int key)
{
    m_shown = key;
    m_kicks.clear();
    QList<int> keep;
    const bool open = key != Hidden;
    m_up.to = open ? 1 : 0;
    if (open)
    {
        const bool title = key == Title;
        const QList<Lyrics::Word> words = title ? plain(m_title) : m_lines[key].words;
        QList<Lyrics::Word> next;
        bool hasNext = false;
        int nextKey = Artist;
        if (title)
        {
            next = plain(m_note.isEmpty() ? m_artist : m_note);
            hasNext = !next.isEmpty();
            nextKey = m_note.isEmpty() ? Artist : Note;
        }
        else if (key + 1 < m_lines.size() && !m_lines[key + 1].text.isEmpty())
        {
            next = m_lines[key + 1].words;
            hasNext = true;
            nextKey = key + 1;
        }
        const Measure m = measure(words, 1);
        Measure n;
        double h = 10 + m.h + 11, w = m.w;
        if (hasNext)
        {
            n = measure(next, Small);
            h += n.h + 4;
            w = std::max(w, n.w);
        }
        place(view(key, words, (title ? m_title : m_lines[key].text).isRightToLeft()), m, 10 - h, 1, true, 0);
        keep << key;
        if (hasNext)
        {
            place(view(nextKey, next, (!title ? m_lines[nextKey].text : m_note.isEmpty() ? m_artist : m_note).isRightToLeft()), n, 10 - h + m.h + 4, Small, false, 60);
            keep << nextKey;
        }
        m_w.to = w + 2 * Side;
        m_h.to = h + 2;
    }
    else
    {
        m_w.to = m_now.music.width();
        m_h.to = 44;
    }
    for (LineView& l : m_views)
        if (!l.leaving && !keep.contains(l.key))
        {
            l.leaving = true;
            for (WordView& w : l.words)
            {
                w.wait = 0;
                w.tx = w.x.to * Small;
                w.ty = w.y.to + (open ? -34 : 20);
                w.ts = Small;
                w.to = 0;
            }
        }
}

// Удар — громкость заметно выше недавней средней; это не точный темп, а то, что слышно
void LyricsPane::beat(double ms)
{
    m_since += ms;
    const double lv = level && m_now.playing ? level() : -1;
    if (lv < 0)
        return;
    if (m_avg < 0) // первый замер — не удар
        m_avg = m_prev = lv;
    m_avg += (lv - m_avg) * (1 - std::exp(-ms / 420));
    const double over = lv - m_avg, rise = lv - m_prev;
    m_prev += (lv - m_prev) * (1 - std::exp(-ms / 60));
    m_dev += (std::abs(over) - m_dev) * (1 - std::exp(-ms / 1500));
    // Порог — от того, как сильно громкость гуляет обычно: у плотной музыки удары едва выше среднего
    if (over < std::max(0.012, m_dev * 0.9) || rise < std::max(0.008, m_dev * 0.35) || m_since < 260)
        return;
    m_since = 0;
    const double force = std::clamp(0.3 + 0.25 * over / std::max(0.012, m_dev), 0.4, 1.0);
    m_hop.v += 95 * force;
    const double pos = position();
    for (const LineView& l : m_views)
        if (!l.leaving && l.key == m_shown)
            for (size_t i = 0; i < l.words.size(); ++i)
            {
                const WordView& w = l.words[i];
                const bool sung = m_now.wholeLine || w.at < 0 || (pos >= w.at - 100 && pos <= w.till + 200);
                m_kicks.push_back({double(i) * 22, l.key, i, (sung ? 105 : 34) * force});
            }
}

void LyricsPane::advance(double ms)
{
    const double dt = std::min(0.05, ms / 1000);
    const bool an = m_now.animate;
    m_intro = std::max(0.0, m_intro - ms);
    m_pause = m_now.playing ? 0 : m_pause + ms;
    if (const int key = stateNow(); key != m_shown)
        lay(key);
    if (an && m_shown != Hidden)
        beat(ms);
    for (Kick& k : m_kicks)
        if ((k.wait -= ms) <= 0)
            for (LineView& l : m_views)
                if (l.key == k.key && !l.leaving && k.word < l.words.size())
                    l.words[k.word].hop.v += k.force;
    std::erase_if(m_kicks, [](const Kick& k) { return k.wait <= 0; });
    for (Spring* s : {&m_w, &m_h, &m_up, &m_hop, &m_x})
        s->step(dt, an);
    const double pos = position();
    for (LineView& l : m_views)
    {
        if (l.leaving)
            l.life += an ? ms : LeaveMs;
        for (WordView& w : l.words)
        {
            if ((w.wait -= ms) <= 0 || !an)
            {
                w.x.to = w.tx;
                w.y.to = w.ty;
                w.s.to = w.ts;
                w.o.to = w.to;
            }
            w.lift.to = !m_now.wholeLine && l.key == m_shown && w.at >= 0 && pos >= w.at && w.o.to > 0 ? 2 : 0; // спетое слово остаётся чуть выше
            for (Spring* s : {&w.x, &w.y, &w.s, &w.o, &w.hop, &w.lift, &w.bright})
                s->step(dt, an);
        }
    }
    std::erase_if(m_views, [](const LineView& l) { return l.leaving && l.life >= LeaveMs; });
}

bool LyricsPane::step(double ms)
{
    advance(ms);
    if (m_shown == Hidden && m_up.x < 0.03 && m_up.v <= 0)
    {
        vanish();
        return false;                 // разбудит sync
    }
    // Всё улеглось и свет никуда не идёт — кадр был бы таким же
    const double pos = position();
    const auto still = [](const Spring& s) { return std::abs(s.to - s.x) < 0.02 && std::abs(s.v) < 0.3; };
    bool moves = !isVisible() || !still(m_w) || !still(m_h) || !still(m_up) || !still(m_hop) || !still(m_x);
    for (const LineView& l : m_views)
        for (const WordView& w : l.words)
            moves = moves || l.leaving || w.wait > 0 || !still(w.x) || !still(w.y) || !still(w.s) || !still(w.o) || !still(w.hop) || !still(w.lift) || !still(w.bright)
                    || (!m_now.wholeLine && w.at >= 0 && pos >= w.at - ms && pos <= w.till + ms * 2);
    if (moves || m_moved)
        moveWindow();
    m_moved = moves;                  // после остановки — ещё один, последний кадр
    // На паузе всё улеглось — стоим; sync разбудит
    if (!m_now.playing && m_hop.rest() && m_up.rest() && m_w.rest() && m_h.rest() && m_views.size() <= 2)
        return m_pause < 900;
    return true;
}

void LyricsPane::moveWindow()
{
    const double up = m_up.x, mw = m_now.music.width();
    const int w = std::max(40, qRound(mw + (m_w.x - mw) * clamp01(up))), h = std::max(30, qRound(m_h.x));
    // Уход: край панельки едет от дальнего края полосы до зазора над ней
    const double hop = m_hop.x * 0.7;
    int y;
    if (m_now.below)
        y = qRound(m_now.bar.top() + (m_now.bar.height() + Gap) * up + hop);
    else
        y = qRound(m_now.bar.top() + m_now.bar.height() - (m_now.bar.height() + Gap) * up - hop) - h;
    int x = qRound(m_x.x - w / 2.0);
    if (const QScreen* scr = QGuiApplication::screenAt(m_now.bar.center()))
    {
        const QRect g = scr->geometry().adjusted(6, 0, -6, 0);
        x = std::max(g.left(), std::min(x, g.right() + 1 - w));
    }
    const QRect r(x, y, w, h);
    const bool fresh = !isVisible();
    setWindowOpacity(clamp01(up * 2.4 - 0.15));
    if (r != m_rect || fresh)
    {
        m_rect = r;
        setGeometry(r);
    }
    if (fresh)
    {
        // Стекло живое: панелька стоит минутами, снимок экрана под ней успел бы устареть
        const bool glass = Settings::get().shownEffect() != Settings::Effect::None;
        WinShell::setAcrylic(this, glass, Theme::Rgba::from(Theme::PanelBg.color(), 1).color(), true);
        WinShell::setCornerRadius(this, glass ? Theme::Radius : 0);
        show();
        // Сразу под панелью: уходит за островок музыки, а не поверх него
        if (const QWidget* bar = parentWidget())
            SetWindowPos(reinterpret_cast<HWND>(winId()), reinterpret_cast<HWND>(bar->winId()), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    repaint();
}

void LyricsPane::sync(const Now& now)
{
    const bool jump = !isVisible();
    m_now = now;
    m_clock.restart();
    m_x.to = now.music.center().x() + 0.5;
    if (jump)
    {
        m_x.x = m_x.to;
        m_x.v = 0;
    }
    if (m_tick.active())
        return;
    // Спрятанная панелька и пауза не тикают: проверяем раз в вызов, не пора ли двигаться
    m_pause = now.playing ? 0 : m_pause + SyncMs;
    if (stateNow() != (isVisible() ? m_shown : Hidden) || (isVisible() && now.playing))
        m_tick.kick();
    else if (!isVisible())
        m_intro = std::max(0.0, m_intro - SyncMs);
}

void LyricsPane::vanish()
{
    if (isVisible())
        hide();
    m_views.clear();
    m_kicks.clear();
    m_shown = Hidden;
    m_up.x = m_up.v = m_up.to = 0;
    m_hop.x = m_hop.v = 0;
    m_h.x = 44;
    m_h.v = 0;
    m_rect = {};
}

void LyricsPane::paintEvent(QPaintEvent*)
{
    const qreal dpr = devicePixelRatioF();
    QImage layer((QSizeF(size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
    layer.setDevicePixelRatio(dpr);
    layer.fill(Qt::transparent);
    const QColor ink = Theme::TextColor.color();
    QColor dim = ink;
    dim.setAlphaF(float(ink.alphaF() * 0.52));
    const double pos = position();
    {
        QPainter p(&layer);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const double cx = width() / 2.0, bottom = height();
        const double shown = clamp01((m_up.x - 0.55) * 3); // текст гаснет раньше, чем панелька заедет за музыку
        for (const LineView& l : m_views)
            for (const WordView& w : l.words)
            {
                const double op = clamp01(w.o.x) * shown;
                if (!w.placed || op < 0.004)
                    continue;
                p.save();
                p.setOpacity(op);
                p.translate(cx + w.x.x, bottom + w.y.x - w.hop.x - w.lift.x);
                if (w.path.isEmpty() && w.w == 0)
                {
                    const double r = 4 * (w.s.x + w.hop.x * 0.07);
                    p.setBrush(ink);
                    p.drawEllipse(QPointF(0, 0), r, r);
                    p.restore();
                    continue;
                }
                const double s = w.s.x + w.hop.x * 0.006;
                p.scale(s, s);
                const double k = m_now.wholeLine || w.at < 0 ? clamp01(w.bright.x) : clamp01((pos - w.at) / std::max(1.0, double(w.till - w.at)));
                const auto mix = [&](double t) {
                    QColor c = ink;
                    c.setAlphaF(float(dim.alphaF() + (ink.alphaF() - dim.alphaF()) * t));
                    return c;
                };
                if (m_now.wholeLine || w.at < 0 || k <= 0 || k >= 1)
                    p.setBrush(mix(k));
                else // свет плавно идёт по буквам
                {
                    const double head = k * 1.4 * w.w, tail = head - 0.4 * w.w;
                    QLinearGradient g(w.rtl ? QPointF(w.w / 2 - tail, 0) : QPointF(tail - w.w / 2, 0), w.rtl ? QPointF(w.w / 2 - head, 0) : QPointF(head - w.w / 2, 0));
                    g.setColorAt(0, ink);
                    g.setColorAt(1, dim);
                    p.setBrush(g);
                }
                p.drawPath(w.path);
                p.restore();
            }
        // Края мягкие: строки уходят, а не обрезаются
        p.setOpacity(1);
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        QLinearGradient fade(0, 0, 0, bottom);
        fade.setColorAt(0, Qt::transparent);
        fade.setColorAt(std::min(0.45, 12 / bottom), Qt::black);
        fade.setColorAt(std::max(0.55, 1 - 9 / bottom), Qt::black);
        fade.setColorAt(1, Qt::transparent);
        p.fillRect(QRectF(0, 0, width(), bottom), fade);
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    Skin::current().paintPanel(p, rect(), {}, Settings::get().shownEffect() == Settings::Effect::None ? 0 : 1);
    p.drawImage(QPointF(0, 0), layer);
}

QImage LyricsPane::shot(const Now& now, int ms, qreal dpr)
{
    m_now = now;
    m_sim = 0;
    m_x.x = m_x.to = now.music.center().x() + 0.5;
    for (int t = 0; t < ms; t += 8)
    {
        advance(8);
        m_sim += 8;
    }
    const int w = std::max(40, qRound(m_w.x)), h = std::max(30, qRound(m_h.x));
    resize(w, h);
    QImage out((QSizeF(w, h) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    render(&out, {}, {}, QWidget::DrawChildren);
    m_sim = -1;
    return out;
}

QStringList LyricsPane::selfTest()
{
    QStringList bad;
    // Сколько ударов поймано за 10 с при 120 в минуту; depth — насколько удар громче остального
    const auto hits = [](double depth) {
        LyricsPane pane(nullptr);
        pane.setTextFont(QFont());
        pane.setLines(Lyrics::parse(QStringLiteral("[00:00.00]Раз два три\n[00:20.00]Четыре"), 40000));
        Now now;
        now.open = now.playing = true;
        now.music = QRect(400, 1000, 260, 44);
        now.bar = QRect(0, 1000, 1920, 50);
        pane.m_now = now;
        pane.m_sim = 0;
        double t = 0;
        pane.level = [&t, depth] { return 1 - depth + depth * std::exp(-std::fmod(std::floor(t / 40) * 40, 500) / 90); }; // замер раз в 40 мс, как на панели
        int n = 0;
        for (; t < 10000; t += 8)
        {
            const double was = pane.m_since;
            pane.advance(8);
            pane.m_sim += 8;
            n += pane.m_since < was;
        }
        return n;
    };
    for (const double depth : {0.8, 0.3, 0.08})
        if (const int n = hits(depth); n < 16 || n > 22)
            bad << QStringLiteral("текст песни: поймано ударов %1 из 20 при глубине %2").arg(n).arg(depth);
    if (const int n = hits(0); n > 0)
        bad << QStringLiteral("текст песни: ровный звук дал ударов: %1").arg(n);
    return bad;
}
