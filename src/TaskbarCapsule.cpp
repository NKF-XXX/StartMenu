// Панель: капсула — остров событий, который меняет размер под содержимое. Соседи стоят на месте,
// а если свободного места нет, событие показывает карточка над панелью
#include "TaskbarWindow.h"
#include "Flyout.h"
#include "MenuPane.h"
#include "PanelScreen.h"
#include "PanelText.h"
#include "Settings.h"
#include "Shell.h"
#include "TaskbarSide.h"
#include "Theme.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTimer>
#include <QVariantAnimation>
#include <cmath>
#include <functional>

namespace
{
constexpr char EventId[] = "~event";
constexpr int VolumeMs = 1600, SlotW = 260, CardH = 60, CardGap = 8, CardPad = 12, CloseW = 34, CardShift = 14;

// Карточка над панелью: фон меню «Пуск», фокус не забирает
class CapsuleCard : public QWidget
{
public:
    std::function<void(QPainter&, const QRectF&)> body;
    std::function<void()> clicked, closed;

    explicit CapsuleCard(QWidget* owner)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setMouseTracking(true);
        m_anim.setDuration(240);
        connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            const qreal t = v.toReal();
            setWindowOpacity(qBound(0.0, t * 1.4, 1.0));
            move(m_home + m_from * (1 - t));
        });
        connect(&m_anim, &QVariantAnimation::finished, this, [this] {
            if (m_out)
                hide();
        });
    }

    // from — откуда выезжает: сдвиг в сторону панели
    void pop(const QRect& at, const QPoint& from, bool animate)
    {
        const bool fresh = !isVisible() || m_out;
        m_out = false;
        m_home = at.topLeft();
        m_from = from;
        setFixedSize(at.size());
        if (fresh)
        {
            m_pane.grab(at);
            setWindowOpacity(animate ? 0.0 : 1.0);
        }
        move(fresh && animate ? m_home + m_from : m_home);
        MenuPane::blur(this);
        show();
        if (fresh && animate)
            run(0, 1, QEasingCurve::OutCubic);
        update();
    }

    void leave(bool animate)
    {
        if (!isVisible() || m_out)
            return;
        m_out = true;
        if (animate)
            run(1, 0, QEasingCurve::InCubic);
        else
            hide();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const MenuPane::BrightText bright(true);
        m_pane.paint(p, rect(), QRect(m_home, size()));
        if (body)
            body(p, QRectF(rect()).adjusted(CardPad, 8, -CloseW, -8));
        const QRectF x = closeRect();
        if (m_overClose)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TileHover.color());
            p.drawRoundedRect(x.adjusted(2, 12, -4, -12), Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
        }
        p.setPen(QPen(m_overClose ? Theme::TextColor.color() : Theme::SubText.color(), 1.4, Qt::SolidLine, Qt::RoundCap));
        const QPointF c = x.center() - QPointF(1, 0);
        p.drawLine(c + QPointF(-4.5, -4.5), c + QPointF(4.5, 4.5));
        p.drawLine(c + QPointF(4.5, -4.5), c + QPointF(-4.5, 4.5));
    }

    void mouseMoveEvent(QMouseEvent* e) override { over(closeRect().contains(e->position())); }
    void leaveEvent(QEvent*) override { over(false); }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton || m_out || !rect().contains(e->position().toPoint()))
            return;
        if (const auto f = closeRect().contains(e->position()) ? closed : clicked) // копия: обработчик может закрыть карточку
            f();
    }

private:
    QRectF closeRect() const { return QRectF(width() - CloseW, 0, CloseW, height()); }
    void over(bool on)
    {
        if (std::exchange(m_overClose, on) != on)
            update();
    }
    void run(qreal a, qreal b, QEasingCurve::Type curve)
    {
        m_anim.stop();
        m_anim.setStartValue(a);
        m_anim.setEndValue(b);
        m_anim.setEasingCurve(curve);
        m_anim.start();
    }

    MenuPane m_pane;
    QVariantAnimation m_anim;
    QPoint m_home, m_from;
    bool m_out = false, m_overClose = false;
};

QColor faint()
{
    QColor c = Theme::SubText.color();
    c.setAlpha(70);
    return c;
}

void bar(QPainter& p, const QRectF& r, qreal k, const QColor& c)
{
    p.setPen(Qt::NoPen);
    p.setBrush(faint());
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    if (k <= 0.001)
        return;
    p.setBrush(c);
    p.drawRoundedRect(QRectF(r.left(), r.top(), qMax(r.height(), r.width() * qMin(1.0, k)), r.height()), r.height() / 2, r.height() / 2);
}

void speaker(QPainter& p, const QPointF& c, int pct, bool muted, const QColor& ink)
{
    p.save();
    p.translate(c - QPointF(10, 10));
    p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    QPainterPath body;
    body.moveTo(2, 8);
    body.lineTo(2, 12);
    body.lineTo(5, 12);
    body.lineTo(9, 15.5);
    body.lineTo(9, 4.5);
    body.lineTo(5, 8);
    body.closeSubpath();
    p.drawPath(body);
    if (muted || pct == 0)
    {
        p.drawLine(QPointF(12.5, 7.5), QPointF(17.5, 12.5));
        p.drawLine(QPointF(17.5, 7.5), QPointF(12.5, 12.5));
    }
    else
    {
        p.drawArc(QRectF(8, 6.5, 6, 7), -50 * 16, 100 * 16);
        if (pct > 50)
            p.drawArc(QRectF(6, 3.5, 11.5, 13), -50 * 16, 100 * 16);
    }
    p.restore();
}

// 1 — назад, 2 — пауза или играть, 3 — вперёд
void mediaKey(QPainter& p, const QPointF& c, int part, bool playing, const QColor& ink)
{
    p.save();
    p.translate(c - QPointF(7, 7));
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    if (part == 2 && playing)
    {
        p.drawRect(QRectF(3, 2, 3, 10));
        p.drawRect(QRectF(8, 2, 3, 10));
    }
    else if (part == 2)
        p.drawPolygon(QPolygonF({{3, 2}, {12, 7}, {3, 12}}));
    else if (part == 1)
    {
        p.drawRect(QRectF(2, 2, 2, 10));
        p.drawPolygon(QPolygonF({{12, 2}, {12, 12}, {5, 7}}));
    }
    else
    {
        p.drawRect(QRectF(10, 2, 2, 10));
        p.drawPolygon(QPolygonF({{2, 2}, {9, 7}, {2, 12}}));
    }
    p.restore();
}
}

// ---------- что показывать ----------

// Столбиком капсуле расти некуда, а на втором мониторе событий нет
bool TaskbarWindow::capsuleOn() const { return Settings::get().taskbarCapsule && !TaskbarSide::on() && !PanelScreen::second(); }

bool TaskbarWindow::capsuleTimers() const { return capsuleOn() && !m_preview; }

QString TaskbarWindow::timerHost() const
{
    return hasWidget(QStringLiteral("timer")) ? QStringLiteral("timer") : capsuleTimers() ? QString::fromLatin1(EventId) : QStringLiteral("~edge");
}

int TaskbarWindow::capsuleBase() const
{
    if (!capsuleOn() || m_preview || !overlaysAllowed())
        return 0;
    if (m_wait.labelOn && !m_wait.timers.isEmpty() && (Settings::get().taskbarEdge || m_wait.timersAsked) && !hasWidget(QStringLiteral("timer")))
        return 9;
    return m_state.playerPresent && !m_state.title.isEmpty() && !hasWidget(QStringLiteral("player")) ? 8 : 0;
}

TaskbarWindow::EventInfo TaskbarWindow::capsuleInfo(int kind) const
{
    EventInfo e;
    e.kind = kind;
    if (kind == 8)
    {
        e.title = m_state.title;
        e.sub = m_state.artist;
        e.thumb = m_state.cover;
        e.on = m_state.playing;
        e.color = m_state.glowA;
    }
    return e;
}

// Привести музыку и таймер в капсуле к тому, что есть. События не трогает: после них hideEventIsland сам вернёт основу
void TaskbarWindow::syncCapsule()
{
    if (m_preview || !capsuleOn() || !isVisible() || m_dragging || m_freeDrag || m_resizing || m_evtDrag || m_wait.hold)
        return;
    if (m_evtOn && !capsuleIsBase(m_evt.kind))
        return;
    const int base = capsuleBase(), now = m_evtOn ? m_evt.kind : 0;
    if (base == 0)
    {
        if (now != 0)
            hideEventIsland();
        return;
    }
    const EventInfo e = capsuleInfo(base);
    if (base != now || e.title != m_evt.title || e.sub != m_evt.sub)
    {
        showEventIsland(e);
        return;
    }
    if (base == 8)
    {
        const bool redraw = e.on != m_evt.on || e.thumb.cacheKey() != m_evt.thumb.cacheKey();
        m_evt = e;
        capsuleTick();
        if (redraw)
            updateItem(QLatin1String(EventId));
        return;
    }
    for (const Cell& c : std::as_const(m_layout.cells)) // таймеров стало больше или меньше
        if (m_items[c.item].widgetId == QLatin1String(EventId) && c.rect.width() != eventSize(false).width() && c.rect.width() != eventSize(true).width())
        {
            overlayRelayout(false);
            break;
        }
}

void TaskbarWindow::capsuleVolume()
{
    if (!capsuleOn() || m_preview || !isVisible() || m_fullscreen || m_gameShow || focusOn() || m_dragging || m_resizing || m_evtDrag || m_wait.hold || m_sndOpen || Flyout::current())
        return;
    if (m_evtOn && (m_evt.kind == 1 || (m_evt.kind >= 3 && m_evt.kind <= 5))) // снимок, цвет и наушники важнее
        return;
    EventInfo e;
    e.kind = 7;
    e.ms = VolumeMs;
    showEventIsland(e);
}

void TaskbarWindow::capsuleSwap()
{
    m_capOld = m_evt;
    m_capOldW = 0;
    for (const Cell& c : std::as_const(m_layout.cells))
        if (c.item >= 0 && c.item < m_items.size() && m_items[c.item].widgetId == QLatin1String(EventId))
            m_capOldW = c.rect.width();
    m_capAnim->stop();
    if (!canAnimate() || m_capOldW <= 0)
    {
        m_capT = 1;
        m_capOld = EventInfo();
        return;
    }
    m_capT = 0;
    m_capAnim->start();
}

void TaskbarWindow::capsuleTick()
{
    const bool want = m_evtOn && m_evt.kind == 8 && m_state.playing && canAnimate() && !m_gameShow && capsulePlaced();
    if (!want)
        m_capTick->stop();
    else if (!m_capTick->isActive())
        m_capTick->start();
    if (m_evtOn && m_evt.kind == 8)
        updateItem(QLatin1String(EventId));
}

// ---------- место ----------

TaskbarWindow::Placement TaskbarWindow::capsuleLayout(const Placement& base, int W) const
{
    const int item = phantomItem(EventId), full = eventSize(false).width(), pad = 2 * islPad();
    static const bool crowded = qEnvironmentVariableIsSet("STARTMENU_CAPSULE_TEST"); // проверка карточки: будто места нет
    if (crowded)
        return base;
    Placement pl = base;
    if (full <= SlotW && placeNearClock(pl, W, item, {SlotW}, true))
    {
        // Место берётся сразу под самую широкую: капсула растёт из своей середины и не перескакивает
        const QRect slot = pl.islands.last().rect;
        Placement out = base;
        addPhantomIsland(out, item, slot.left() + (slot.width() - full - pad) / 2, full + pad, islPad());
        return out;
    }
    pl = base;
    return placeNearClock(pl, W, item, {full, eventSize(false, false).width(), eventSize(true).width()}, true) ? pl : base;
}

bool TaskbarWindow::capsulePlaced() const
{
    for (const Cell& c : m_layout.cells)
        if (c.item >= 0 && c.item < m_items.size() && m_items[c.item].widgetId == QLatin1String(EventId))
            return true;
    return false;
}

// ---------- рисование ----------

QColor TaskbarWindow::capsuleColor(const EventInfo& e) const
{
    if (e.kind == 3)
        return e.color;
    if (e.kind == 5 || (e.kind == 7 && (m_state.muted || m_state.volume == 0)))
        return Theme::Signal.color();
    if (e.kind == 8 && e.color.isValid() && Settings::get().mediaColor)
        return e.color;
    if (e.kind == 9 && !m_wait.timers.isEmpty())
        return timerColor(m_wait.timers.first().color);
    return Theme::controlFill();
}

// Сплошная панель: участок самой полосы, снизу чуть плотнее. Цвета двух событий смешиваются, пока одно сменяет другое
void TaskbarWindow::paintCapsuleTint(QPainter& p, const QRectF& r, qreal rad) const
{
    QColor c = capsuleColor(m_evt);
    if (m_capT < 1 && m_capOld.kind > 0)
        c = TaskbarAnim::lerpColor(capsuleColor(m_capOld), c, m_capT);
    QLinearGradient g(r.bottomLeft(), r.topLeft());
    c.setAlphaF(0.24f);
    g.setColorAt(0, c);
    c.setAlphaF(0.09f);
    g.setColorAt(1, c);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(r, rad, rad);
}

void TaskbarWindow::paintCapsuleBody(QPainter& p, const QRectF& r, const EventInfo& e, const QColor& meta) const
{
    const QColor ink = Theme::TextColor.color(), color = capsuleColor(e);
    const qreal cy = r.center().y();
    const bool full = r.width() >= eventSizeOf(e, false).width() - 1;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (e.kind == 9)
        paintEdgeLabel(p, r, meta);
    else if (e.kind == 7)
    {
        const bool off = m_state.muted || m_state.volume == 0;
        speaker(p, QPointF(r.left() + 16, cy), m_state.volume, m_state.muted, off ? Theme::Signal.color() : ink);
        if (full)
            bar(p, QRectF(r.left() + 36, cy - 2, r.width() - 36 - 46, 4), m_state.muted ? 0 : m_state.volume / 100.0, color);
        p.setFont(numFont(Theme::Scale::FontSmall, false));
        p.setPen(m_state.muted ? meta : ink);
        drawRoll(p, QStringLiteral("cap:vol"), QString::number(m_state.volume) + QLatin1Char('%'), m_state.volume, QRectF(r.right() - 38, r.top(), 38, r.height()), Qt::AlignLeft | Qt::AlignVCenter);
    }
    else if (e.kind == 8)
    {
        const QRectF cover(r.left() + 4, cy - 16, 32, 32);
        QPainterPath clip;
        clip.addRoundedRect(cover, m_look.coverRadius, m_look.coverRadius);
        if (e.thumb.isNull())
        {
            p.fillPath(clip, Theme::TilePressed.color());
            p.setFont(textFont(16));
            p.setPen(meta);
            p.drawText(cover, Qt::AlignCenter, QStringLiteral("♪"));
        }
        else
        {
            p.save();
            p.setClipPath(clip, Qt::IntersectClip);
            p.drawPixmap(cover, e.thumb, QRectF(e.thumb.rect()));
            p.restore();
        }
        if (full)
        {
            const QList<RenderBtn> keys = eventButtonsOf(r, e);
            const QRectF side(keys.first().rect.left(), cy - 14, 84, 28);
            twoLines(p, QRectF(cover.right() + 10, r.top(), side.left() - 10 - cover.right() - 10, r.height()), textFont(Theme::Scale::FontSmall, true), textFont(Theme::Scale::FontCaption),
                     e.title, e.sub, meta);
            const bool mine = e.kind == m_evt.kind;
            const qreal hot = mine ? m_hov.value(QStringLiteral("v:0")).h : 0;
            const qreal op = p.opacity();
            if (hot < 0.996) // волна; под курсором вместо неё кнопки
            {
                p.setOpacity(op * (1 - hot));
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                const qreal t = m_clock.isValid() ? m_clock.elapsed() / 1000.0 : 0.6;
                const bool moves = e.on && (canAnimate() || m_preview);
                for (int i = 0; i < 9; ++i)
                {
                    const qreal k = !e.on ? 0.1 : !moves ? 0.4 : 0.16 + (0.35 + 0.45 * qBound(0.0, m_state.amp, 1.0)) * std::abs(std::sin(t * (2.3 + i % 4 * 0.7) + i * 1.7));
                    const qreal h = qMax(3.0, side.height() * k);
                    p.drawRoundedRect(QRectF(side.center().x() - 25.5 + i * 6, cy - h / 2, 3, h), 1.5, 1.5);
                }
            }
            if (hot > 0.004)
                for (const RenderBtn& b : keys)
                {
                    const Hov hv = m_hov.value(QStringLiteral("v:") + QString::number(b.part));
                    const bool can = b.part == 2 || (b.part == 1 ? m_state.canPrev : m_state.canNext);
                    if (const qreal k = can ? qMax(hv.h, qMax(hv.d, hv.f)) : 0; k > 0.001)
                    {
                        p.setOpacity(op * qMin(1.0, k));
                        p.setPen(Qt::NoPen);
                        p.setBrush(hv.d > 0.5 ? Theme::TilePressed.color() : Theme::TileHover.color());
                        p.drawRoundedRect(b.rect, plateRad(b.rect), plateRad(b.rect));
                    }
                    p.setOpacity(op * hot * (can ? 1 : 0.35));
                    mediaKey(p, b.rect.center(), b.part, e.on, ink);
                }
            p.setOpacity(op);
        }
        if (m_state.durMs > 0 && !m_preview)
        {
            const qint64 pos = TaskbarAnim::shownPos(m_state.posMs, m_state.durMs, m_state.playing && m_state.posStamp > 0, QDateTime::currentMSecsSinceEpoch() - m_state.posStamp, m_state.posCorr);
            bar(p, QRectF(r.left() + 4, r.bottom() - 1, r.width() - 8, 2), double(pos) / double(m_state.durMs), color);
        }
    }
    p.restore();
}

// ---------- нажатия и карточка ----------

void TaskbarWindow::eventClick(int part)
{
    if (m_evt.kind == 7)
    {
        const bool mute = !Audio::muted();
        Audio::setMuted(mute);
        applyVolume(m_state.volume, mute, true);
        capsuleVolume();
        return;
    }
    if (m_evt.kind == 8)
    {
        if (!m_media || !m_state.playerPresent)
            return;
        if (part == 1 && m_state.canPrev)
            m_media->command(Media::Command::Previous);
        else if (part == 2)
            togglePlayPause();
        else if (part == 3 && m_state.canNext)
            m_media->command(Media::Command::Next);
        else if (part == 0)
            openPlayerApp();
        return;
    }
    if (part > 0)
    {
        shotToShelf(eventFile(true), ShelfStore::filePath()); // файл сразу в «Изображениях»: на полке он должен жить
        return;
    }
    const QString file = m_evt.kind == 1 ? eventFile(false) : QString();
    if (m_evt.kind == 3)
        QGuiApplication::clipboard()->setText(ClipEvent::unrealColor(m_evt.color)); // своё копирование остров не показывает
    else if (m_evt.kind == 4)
    {
        Audio::setDefault(m_evt.device);
        pollSound();
    }
    hideEventIsland();
    if (!file.isEmpty())
        WinShell::open(file);
}

bool TaskbarWindow::capsuleCardHovered() const { return m_capCard && m_capCard->isVisible() && m_capCard->underMouse(); }

void TaskbarWindow::showCapsuleCard()
{
    auto* card = static_cast<CapsuleCard*>(m_capCard.data());
    if (!card)
    {
        card = new CapsuleCard(this);
        m_capCard = card;
        card->clicked = [this] { eventClick(0); };
        card->closed = [this] { hideEventIsland(); };
    }
    const EventInfo e = m_evt;
    const int w = eventSizeOf(e, false, false).width();
    card->body = [this, e, w](QPainter& p, const QRectF& r) { paintEventBody(p, QRectF(r.left(), r.top(), w, r.height()), e); };
    const QRect bar = toGlobal(QRect(0, m_layout.top, width(), height() - m_layout.top));
    const QSize size(w + CardPad + CloseW, CardH);
    const QPoint out = Settings::get().panelOut();
    const int y = out.y() < 0 ? bar.bottom() + 1 + CardGap : bar.top() - CardGap - size.height();
    card->pop(QRect(QPoint(bar.center().x() - size.width() / 2, y), size), out * CardShift, canAnimate());
}

void TaskbarWindow::hideCapsuleCard()
{
    if (m_capCard)
        static_cast<CapsuleCard*>(m_capCard.data())->leave(canAnimate());
}
