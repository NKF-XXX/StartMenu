#include "FoldTiles.h"
#include "Lang.h"
#include "LiquidGlass.h"
#include "Settings.h"
#include "Shell.h"
#include "Skin.h"
#include "StartWindow.h"
#include "Theme.h"
#include "widgets/WidgetBase.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEasingCurve>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
    constexpr int kMaxRadius = 14;      // у стилей с большим скруглением квадратик 48 px не должен стать кругом
    constexpr int kSidesGap = 16;       // между левыми и правыми, чтобы читались двумя группами
    constexpr int kMoreW = 28;
    constexpr int kTipDelay = 450;

    // На время рисования — другое скругление панелей (фон у всех панелей рисует стиль, радиус берёт из темы)
    struct RadiusGuard
    {
        explicit RadiusGuard(int r) : was(Theme::Radius) { Theme::Radius = r; }
        ~RadiusGuard() { Theme::Radius = was; }
        RadiusGuard(const RadiusGuard&) = delete;
        RadiusGuard& operator=(const RadiusGuard&) = delete;
        int was;
    };

    int tileRadius() { return std::min(Theme::Radius, kMaxRadius); }

    QColor ink(qreal a)
    {
        QColor c = Theme::TextColor.color();
        c.setAlphaF(float(a));
        return c;
    }

    int perRow(int n, int rows) { return (n + rows - 1) / rows; }

    void copyScreenFlag(const QWidget* from, QWidget* to)
    {
        if (from && from->window()->testAttribute(Qt::WA_DontShowOnScreen))
            to->setAttribute(Qt::WA_DontShowOnScreen);   // самопроверки ничего не показывают на экране
    }

    // Обложка, уменьшенная под квадратик: уменьшать исходник на каждом кадре дорого
    const QPixmap& smallCover(const QImage& img, int px)
    {
        static qint64 key = 0;
        static int size = 0;
        static QPixmap pm;
        if (key != img.cacheKey() || size != px)
        {
            key = img.cacheKey();
            size = px;
            const QImage s = img.scaled(px, px, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            pm = QPixmap::fromImage(s.copy((s.width() - px) / 2, (s.height() - px) / 2, px, px));
        }
        return pm;
    }

    QEasingCurve bezier(qreal x1, qreal y1, qreal x2, qreal y2)
    {
        QEasingCurve c(QEasingCurve::BezierSpline);
        c.addCubicBezierSegment(QPointF(x1, y1), QPointF(x2, y2), QPointF(1, 1));
        return c;
    }

    qreal span(qreal t, qreal from, qreal to) { return std::clamp((t - from) / (to - from), 0.0, 1.0); }

    qreal pathLength(const QRectF& a, const QRectF& b)
    {
        return std::max({std::abs(a.left() - b.left()), std::abs(a.right() - b.right()), std::abs(a.top() - b.top()), std::abs(a.bottom() - b.bottom()), 1.0});
    }
}

// ---------- раскладка ----------

namespace FoldLayout
{
int rowsFor(int left, int right, int width)
{
    if (left + right <= 0)
        return 0;
    for (int n = 1; n < left + right; ++n)
    {
        const int a = perRow(left, n), b = perRow(right, n);
        if ((a + b) * Step - Gap + (a && b ? kSidesGap : 0) <= width)
            return n;
    }
    return left + right;
}

int reserve(int rows) { return std::max(0, rows) * Step; }

QRect menuWithRow(const QRect& base, const QRect& area, int rows, bool below, int margin, bool hang)
{
    if (rows <= 0)
        return base;
    const int extra = reserve(rows);
    if (hang)
    {
        const int y = base.y() + (below ? 0 : extra), end = area.y() + area.height() - margin - (below ? extra : 0);
        return QRect(base.x(), y, base.width(), std::max(1, std::min(base.height(), end - y)));
    }
    const int bottom = base.y() + base.height() - (below ? extra : 0);
    const int top = area.top() + margin + (below ? 0 : extra);
    const int h = std::max(1, std::min(base.height(), bottom - top));
    return QRect(base.x(), bottom - h, base.width(), h);
}

Cells place(const QRect& menu, const QRect& area, bool below, int left, int right, const QList<QRect>& busy)
{
    Cells out;
    const int rows = rowsFor(left, right, menu.width());
    if (!rows)
        return out;
    const int a = perRow(left, rows), b = perRow(right, rows);
    const int height = rows * Step - Gap;
    const int columns = std::max(1, (menu.width() + Gap) / Step);

    // Ряд 0 — ближний к меню
    const auto cellAt = [&](int base, int row, int col, bool toRight) {
        const int y = below ? base + row * Step : base + height - Cell - row * Step;
        return QRect(toRight ? menu.x() + menu.width() - Cell - col * Step : menu.x() + col * Step, y, Cell, Cell);
    };
    const auto blocked = [&](const QRect& cell) {
        return std::any_of(busy.cbegin(), busy.cend(), [&](const QRect& r) { return r.intersects(cell); });
    };
    const auto fill = [&](int base, bool skip) {
        Cells c;
        for (const bool toRight : {false, true})
        {
            const int count = toRight ? right : left, per = toRight ? b : a;
            const int limit = skip ? std::max(per, columns - (toRight ? a : b)) : per;
            QList<QRect>& list = toRight ? c.right : c.left;
            const auto taken = [&](const QRect& cell) {
                for (const QList<QRect>* l : {&c.left, &c.right})
                    for (const QRect& r : *l)
                        if (r.intersects(cell))
                            return true;
                return false;
            };
            // Сначала свободные места; не хватило — поверх занятого, но не друг на друга
            for (const bool strict : {true, false})
                for (int r = 0; r < rows; ++r)
                    for (int col = 0; col < limit && list.size() < count; ++col)
                        if (const QRect cell = cellAt(base, r, col, toRight); !taken(cell) && !(skip && strict && blocked(cell)))
                            list.append(cell);
        }
        c.strip = QRect(menu.x(), base, menu.width(), height);
        return c;
    };

    if (below)
    {
        const int base = menu.y() + menu.height() + Gap;
        out = fill(base, false);
        for (const QList<QRect>* l : {&out.left, &out.right})
            for (const QRect& cell : *l)
                if (blocked(cell))
                    return fill(base, true);
        return out;
    }

    int base = menu.y() - Gap - height;
    const int highest = area.top() + 4;
    for (const QRect& r : busy)   // панель плеера во всю ширину меню обойти нельзя — только над ней
        if (r.width() >= menu.width() && r.intersects(QRect(menu.x(), base, menu.width(), height)) && r.y() - Gap - height >= highest)
            base = r.y() - Gap - height;
    const int low = base;
    for (int guard = 0; guard <= busy.size(); ++guard)
    {
        out = fill(base, false);
        int top = base + height + Gap;
        for (const QList<QRect>* l : {&out.left, &out.right})
            for (const QRect& cell : *l)
                for (const QRect& r : busy)
                    if (r.intersects(cell))
                        top = std::min(top, r.y());
        if (top == base + height + Gap)
            return out;   // ничего не задели
        if (top - Gap - height < highest)
            break;        // выше экрана ряд не поднимаем
        base = top - Gap - height;
    }
    return fill(low, true);
}

Chips chips(int count, int leftLimit, int rightEdge, int top)
{
    Chips out;
    if (count <= 0)
        return out;
    const int room = rightEdge - leftLimit;
    int n = count;
    if (count * (ChipW + ChipGap) - ChipGap > room)
        n = std::clamp((room - kMoreW) / (ChipW + ChipGap), 0, count - 1);
    int x = rightEdge;
    if (n < count)
    {
        out.more = QRect(x - kMoreW, top, kMoreW, ChipH);
        x -= kMoreW + ChipGap;
    }
    x -= n * (ChipW + ChipGap) - ChipGap;
    for (int i = 0; i < n; ++i, x += ChipW + ChipGap)
        out.cells.append(QRect(x, top, ChipW, ChipH));
    return out;
}

QEasingCurve moveCurve()
{
    return bezier(0.3, 0, 0.15, 1);
}

QRectF mix(const QRectF& a, const QRectF& b, qreal t)
{
    const auto k = [t](qreal x, qreal y) { return x + (y - x) * t; };
    return QRectF(QPointF(k(a.left(), b.left()), k(a.top(), b.top())), QPointF(k(a.right(), b.right()), k(a.bottom(), b.bottom())));
}
}

// ---------- квадратик ----------

FoldTile::FoldTile(const QString& id, WidgetBase* w, bool chip, QWidget* parent)
    : QAbstractButton(parent), m_id(id), m_w(w), m_chip(chip)
{
    setFocusPolicy(Qt::NoFocus);   // клавиатуру ведёт меню (F6): окно ряда фокус не берёт
    setCursor(Qt::PointingHandCursor);
    setAcceptDrops(true);
    for (QVariantAnimation* a : {&m_hotAnim, &m_flashAnim})
        a->setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_hotAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { m_hot = v.toReal(); update(); });
    connect(&m_flashAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { m_flash = v.toReal(); update(); });
    m_levelTimer.setSingleShot(true);
    m_levelTimer.setInterval(800);
    connect(&m_levelTimer, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    m_tipTimer.setSingleShot(true);
    connect(&m_tipTimer, &QTimer::timeout, this, &FoldTile::showTip);
    refresh(true);
}

void FoldTile::refresh(bool force)
{
    if (!m_w)
    {
        setAccessibleName(TXT("Ещё свёрнутые виджеты"));
        return;
    }
    const FoldInfo now = m_w->foldInfo();
    if (!force && now == m_info)
        return;
    m_info = now;
    setAccessibleName(QStringList{m_w->foldTitle(), now.tip.isEmpty() ? now.value : now.tip, TXT("свёрнут")}.filter(QRegularExpression(QStringLiteral("."))).join(QStringLiteral(", ")));
    update();
}

void FoldTile::setBackdrop(const QImage& img)
{
    m_back = img;
    update();
}

void FoldTile::setRing(bool on)
{
    if (m_ring == on)
        return;
    m_ring = on;
    update();
}

void FoldTile::flash(qreal from, int ms)
{
    m_flashAnim.stop();
    m_flashAnim.setStartValue(from);
    m_flashAnim.setEndValue(0.0);
    m_flashAnim.setDuration(ms);
    m_flashAnim.start();
}

void FoldTile::showLevel()
{
    m_levelTimer.start();
    update();
}

bool FoldTile::wheel(int steps)
{
    if (!m_w || !steps || !m_w->foldWheel(steps))
        return false;
    refresh();
    showLevel();
    if (underMouse())
        showTip();
    return true;
}

void FoldTile::setHot(bool on)
{
    m_hotAnim.stop();
    if (!Theme::motion())
    {
        m_hot = on ? 1 : 0;
        update();
        return;
    }
    m_hotAnim.setStartValue(m_hot);
    m_hotAnim.setEndValue(on ? 1.0 : 0.0);
    m_hotAnim.setDuration(100);
    m_hotAnim.start();
}

void FoldTile::showTip()
{
    if (!isVisible())
        return;
    if (!m_w)
        FoldTip::show(this, TXT("Ещё свёрнутые виджеты"), {});
    else
        FoldTip::show(this, m_info.tip.isEmpty() ? m_w->foldTitle() : m_w->foldTitle() + QStringLiteral(" · ") + m_info.tip, m_w->foldHint());
}

void FoldTile::enterEvent(QEnterEvent* e)
{
    setHot(true);
    m_tipTimer.start(FoldTip::warm() ? 0 : kTipDelay);
    QAbstractButton::enterEvent(e);
}

void FoldTile::leaveEvent(QEvent* e)
{
    setHot(false);
    m_wheel = 0;
    m_tipTimer.stop();
    FoldTip::hideFor(this);
    QAbstractButton::leaveEvent(e);
}

void FoldTile::hideEvent(QHideEvent* e)
{
    m_tipTimer.stop();
    FoldTip::hideFor(this);
    m_hotAnim.stop();
    m_hot = 0;
    QAbstractButton::hideEvent(e);
}

void FoldTile::mousePressEvent(QMouseEvent* e)
{
    m_tipTimer.stop();
    FoldTip::hideFor(this);
    if (e->button() == Qt::MiddleButton && m_w && m_w->foldMiddle())
        refresh(true);
    QAbstractButton::mousePressEvent(e);
    e->accept();   // пустых мест у квадратика нет: меню под ним (нижняя строка) нажатие не получает
}

void FoldTile::mouseReleaseEvent(QMouseEvent* e)
{
    const bool hit = e->button() == Qt::LeftButton && isDown() && rect().contains(e->position().toPoint());
    QAbstractButton::mouseReleaseEvent(e);
    e->accept();
    if (hit)
        emit pressedAt(m_id, e->globalPosition().toPoint());
}

void FoldTile::wheelEvent(QWheelEvent* e)
{
    m_wheel += e->angleDelta().y();
    const int steps = m_wheel / 120;
    m_wheel -= steps * 120;
    wheel(steps);
    e->accept();
}

void FoldTile::contextMenuEvent(QContextMenuEvent* e)
{
    m_tipTimer.stop();
    FoldTip::hideFor(this);
    emit menuAt(m_id, e->globalPos());
    e->accept();
}

void FoldTile::dragEnterEvent(QDragEnterEvent* e)
{
    if (!m_w || !m_w->foldDrop(e->mimeData(), false))
        return e->ignore();
    m_drop = true;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    update();
}

void FoldTile::dragLeaveEvent(QDragLeaveEvent* e)
{
    m_drop = false;
    update();
    e->accept();
}

void FoldTile::dropEvent(QDropEvent* e)
{
    m_drop = false;
    if (m_w && m_w->foldDrop(e->mimeData(), true))
    {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        flash(0.16, 300);
    }
    refresh(true);
}

void FoldTile::paintPlate(QPainter& p, const QRect& r, const QImage& backdrop, const QString& id)
{
    int effect = int(Settings::get().effect);
    // Стекло Windows залило бы всё окно ряда, а у своего размытия снимка может ещё не быть: тогда плотная подложка
    if (Settings::get().effect == Settings::Effect::Acrylic || (Settings::get().grabsBackdrop() && backdrop.isNull()))
    {
        QColor bg = Theme::PaleInk ? Theme::Surface::window() : Theme::PanelBg.color(); // белый текст — на тёмной подложке
        bg.setAlpha(245);
        QPainterPath path;
        path.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius, Theme::Radius);
        p.fillPath(path, bg);
        effect = 0;
    }
    if (effect == 0 && Theme::PanelBg.a < 170)   // в стиле «Стекло» без эффекта заливки почти нет — значение терялось бы на обоях
    {
        QColor bg = Theme::PaleInk ? Theme::Surface::window() : Theme::PanelBg.color(); // белый текст — на тёмной подложке
        bg.setAlpha(170);
        QPainterPath path;
        path.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius, Theme::Radius);
        p.fillPath(path, bg);
    }
    if (r.width() > 160)
        Skin::current().paintPanel(p, r, backdrop, effect);
    else
        Skin::current().Skin::paintPanel(p, r, backdrop, effect);   // блики стилей рассчитаны на большие панели
    if (!id.isEmpty())
        Skin::current().paintWidgetCard(p, r, id, Theme::Radius);
}

void FoldTile::paintFace(QPainter& p, const QRectF& r, const WidgetBase* w, const FoldInfo& info, bool chip, bool level)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    const QColor main = info.alert ? Theme::Signal.color() : Theme::TextColor.color();
    const QColor text = info.dim && !info.alert ? Theme::SubText.color() : main;
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(Theme::Scale::FontSmall);
    f.setFeature(QFont::Tag("tnum"), 1);
    const auto icon = [&](const QPointF& c, qreal size) {
        if (!w)
            return;
        p.save();
        p.translate(c);
        p.scale(size / 16, size / 16);
        w->paintFoldIcon(p, QRectF(-8, -8, 16, 16), info.value.isEmpty() || !info.dim ? main : text);
        p.restore();
    };
    const auto cover = [&](const QRectF& box, qreal radius) {
        const int px = qCeil(box.width() * p.device()->devicePixelRatioF());
        QPainterPath path;
        path.addRoundedRect(box, radius, radius);
        p.save();
        p.setClipPath(path, Qt::IntersectClip);
        if (info.dim)
            p.setOpacity(p.opacity() * 0.45);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(box, smallCover(info.cover, px), QRectF(0, 0, px, px));
        p.restore();
        if (info.dim)   // пауза
        {
            const qreal h = box.height() * 0.26, bw = std::max(2.0, box.width() * 0.07);
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TextColor.color());
            for (const qreal dx : {-bw * 1.7, bw * 0.7})
                p.drawRoundedRect(QRectF(box.center().x() + dx, box.center().y() - h / 2, bw, h), 1, 1);
        }
    };

    if (chip)
    {
        const qreal cy = r.center().y();
        if (!info.cover.isNull())
            cover(QRectF(r.center().x() - 9, cy - 9, 18, 18), 4);
        else
        {
            const QFontMetrics fm(f);
            const bool drawIcon = info.sub.isEmpty();
            const int tw = info.value.isEmpty() ? 0 : fm.horizontalAdvance(info.value);
            const qreal iw = drawIcon ? 14 : 0, gap = drawIcon && tw ? 4 : 0;
            qreal x = r.center().x() - (iw + gap + tw) / 2;
            if (drawIcon)
                icon(QPointF(x + 7, cy), 14);
            p.setFont(f);
            p.setPen(text);
            p.drawText(QRectF(x + iw + gap, r.top(), tw + 2, r.height()), Qt::AlignLeft | Qt::AlignVCenter, info.value);
        }
    }
    else if (!info.cover.isNull())
        cover(r.adjusted(1, 1, -1, -1), std::max(1, tileRadius() - 1));
    else if (!info.sub.isEmpty())
    {
        QFont big = f;
        big.setPixelSize(15);
        big.setWeight(QFont::DemiBold);
        p.setFont(big);
        p.setPen(text);
        p.drawText(QRectF(r.left(), r.top() + 7, r.width(), 19), Qt::AlignCenter, info.value);
        QFont small = f;
        small.setPixelSize(Theme::Scale::FontCaption);
        p.setFont(small);
        p.setPen(Theme::SubText.color());
        p.drawText(QRectF(r.left() + 1, r.top() + 26, r.width() - 2, 14), Qt::AlignCenter, QFontMetrics(small).elidedText(info.sub, Qt::ElideRight, int(r.width()) - 2));
    }
    else if (info.value.isEmpty())
        icon(r.center(), 20);
    else
    {
        icon(QPointF(r.center().x(), r.top() + 16), 18);
        p.setFont(f);
        p.setPen(text);
        p.drawText(QRectF(r.left(), r.top() + 27, r.width(), 15), Qt::AlignCenter, info.value);
    }

    const qreal bar = level && info.level >= 0 ? info.level : info.bar;
    if (bar >= 0)
    {
        const qreal pad = chip ? 8 : 9;
        const QRectF track(r.left() + pad, r.bottom() - (chip ? 3 : 5), r.width() - 2 * pad, 2);
        p.setPen(Qt::NoPen);
        p.setBrush(info.cover.isNull() ? ink(0.18) : QColor(0, 0, 0, 120));
        p.drawRoundedRect(track, 1, 1);
        p.setBrush(info.cover.isNull() ? main : QColor(255, 255, 255));
        p.drawRoundedRect(QRectF(track.topLeft(), QSizeF(track.width() * std::min(bar, 1.0), 2)), 1, 1);
    }
    p.restore();
}

void FoldTile::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const RadiusGuard guard(m_chip ? int(Theme::Scale::RadiusRow) : tileRadius());
    const QRect box = m_chip ? rect().adjusted(0, 3, 0, -3) : rect();
    if (!m_chip)
        paintPlate(p, box, m_back, m_w ? m_w->id() : QString());
    else
    {
        p.fillRect(rect(), QColor(0, 0, 0, 1));
        p.setPen(QPen(ink(0.10), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius, Theme::Radius);
    }
    const qreal over = isDown() || m_drop ? 0.15 : std::max(0.08 * m_hot, m_flash);
    if (over > 0)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(ink(over));
        p.drawRoundedRect(QRectF(box), Theme::Radius, Theme::Radius);
    }
    if (m_w)
        paintFace(p, QRectF(box), m_w, m_info, m_chip, m_levelTimer.isActive());
    else
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TextColor.color());
        for (int i = -1; i <= 1; ++i)
            p.drawEllipse(QRectF(box).center() + QPointF(i * 5, 0), 1.5, 1.5);
    }
    if (m_ring)
    {
        p.setPen(QPen(Theme::TextColor.color(), Theme::Scale::FocusRing));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(box).adjusted(1, 1, -1, -1), Theme::Radius, Theme::Radius);
    }
}

// ---------- ряд ----------

FoldRow::FoldRow(QWidget* owner, bool chips)
    : QWidget(owner, chips ? Qt::Widget : Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint), m_chips(chips)
{
    if (!chips)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        copyScreenFlag(owner, this);
    }
    m_move.setStartValue(0.0);
    m_move.setEndValue(1.0);
    m_move.setDuration(280);
    m_move.setEasingCurve(FoldLayout::moveCurve());
    connect(&m_move, &QVariantAnimation::valueChanged, this, &FoldRow::step);
    // Значения собирают сами виджеты (у каждого свой опрос); здесь только перерисовать изменившееся
    m_poll.setInterval(500);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        for (FoldTile* t : std::as_const(m_tiles))
            t->refresh();
    });
    hide();
}

void FoldRow::place(const QRect& strip, const QPoint& anchor, const QList<Item>& items, bool animate)
{
    const QPoint shift = m_to.isEmpty() ? QPoint() : anchor - m_anchor;
    m_anchor = anchor;
    for (QHash<QString, QRect>* h : {&m_from, &m_to, &m_now})
        for (QRect& r : *h)
            r.translate(shift);
    const QPoint parentAt = m_chips && parentWidget() ? parentWidget()->geometry().topLeft() : QPoint();
    if (const QRect local = strip.translated(-parentAt); local != geometry())
        setGeometry(local);

    QHash<QString, QRect> from, to;
    for (const Item& it : items)
    {
        FoldTile* t = m_tiles.value(it.id);
        if (!t)
        {
            t = new FoldTile(it.id, it.w, m_chips, this);
            m_tiles.insert(it.id, t);
            connect(t, &FoldTile::pressedAt, this, [this](const QString& id, const QPoint& at) {
                if (id.isEmpty())
                    emit moreAt(at);
                else
                    emit pressedAt(id, at);
            });
            connect(t, &FoldTile::menuAt, this, [this](const QString& id, const QPoint& at) {
                if (id.isEmpty())
                    emit moreAt(at);
                else
                    emit menuAt(id, at);
            });
        }
        from.insert(it.id, m_now.value(it.id, it.rect));
        to.insert(it.id, it.rect);
        t->setVisible(!it.flying);
    }
    for (auto it = m_tiles.begin(); it != m_tiles.end();)
        if (to.contains(it.key()))
            ++it;
        else
        {
            it.value()->hide();
            it.value()->deleteLater();
            it = m_tiles.erase(it);
        }
    if (to != m_to)   // едут ровно туда — не начинаем заново
    {
        m_move.stop();
        m_from = from;
        m_to = to;
        if (animate && isVisible() && from != to)
            m_move.start();
    }
    else if (!animate)
        m_move.stop();
    step();
}

void FoldRow::step()
{
    const qreal t = m_move.state() == QAbstractAnimation::Running ? m_move.currentValue().toReal() : 1.0;
    const QPoint origin = (m_chips && parentWidget() ? parentWidget()->geometry().topLeft() : QPoint()) + pos();
    m_now.clear();
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it)
    {
        const QRect r(FoldLayout::mix(m_from.value(it.key()), m_to.value(it.key()), t).topLeft().toPoint(), m_to.value(it.key()).size());
        m_now.insert(it.key(), r);
        it.value()->setGeometry(r.translated(-origin));
    }
    updateBackdrops();
    update();
}

QRect FoldRow::tileRect(const QString& id) const
{
    return m_now.value(id);
}

QList<QRect> FoldRow::tileRects() const
{
    QList<QRect> out;
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it)
        out.append(tileRect(it.key()));
    return out;
}

void FoldRow::setRing(const QString& id)
{
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it)
        it.value()->setRing(!id.isEmpty() && (it.key() == id || (it.key().isEmpty() && !m_tiles.contains(id))));
}

bool FoldRow::backdropFits(const QRect& strip) const
{
    return m_chips || !Settings::get().grabsBackdrop() || m_grabbed.contains(strip);
}

// Windows хранит последнюю картинку спрятанного окна и при показе на миг выводит её: старые квадратики мелькали
// на местах раньше, чем прилетит карточка. Поэтому сначала стираем, потом прячем
void FoldRow::clearAndHide()
{
    for (FoldTile* t : std::as_const(m_tiles))
        t->hide();
    if (isVisible())
        repaint();
    hide();
}

void FoldRow::dropBackdrop()
{
    m_backdrop = m_sharp = {};
    m_grabbed = {};
}

void FoldRow::prepareBackdrop(const QRect& strip)
{
    dropBackdrop();
    if (m_chips || !Settings::get().grabsBackdrop())
        return;
    QScreen* screen = QGuiApplication::screenAt(strip.center());
    if (!screen)
        return;
    // С запасом на второй ряд; жидкому стеклу нужен и фон вокруг
    const QRect sg = screen->geometry();
    const QRect want = strip.adjusted(-LiquidGlassMargin, -FoldLayout::Step - LiquidGlassMargin, LiquidGlassMargin, FoldLayout::Step + LiquidGlassMargin).intersected(sg);
    const QPixmap shot = screen->grabWindow(0, want.x() - sg.x(), want.y() - sg.y(), want.width(), want.height());
    m_sharp = shot.toImage();
    m_backdrop = frostedGlass(m_sharp, qRound(Settings::get().blurRadius * shot.devicePixelRatio()));
    m_backdrop.setDevicePixelRatio(shot.devicePixelRatio());
    m_grabbed = want;
    updateBackdrops();
}

void FoldRow::updateBackdrops()
{
    if (m_chips)
        return;
    const bool liquid = Settings::get().effect == Settings::Effect::Liquid;
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it)
    {
        QImage crop;
        const QRect r = tileRect(it.key());
        if (!m_backdrop.isNull() && m_grabbed.contains(r))
        {
            const qreal d = m_backdrop.devicePixelRatio();
            const QPoint off = r.topLeft() - m_grabbed.topLeft();
            const QRect src(qRound(off.x() * d), qRound(off.y() * d), qRound(r.width() * d), qRound(r.height() * d));
            crop = liquid ? liquidGlass(m_backdrop, m_sharp, src, tileRadius(), d, Theme::Light, Settings::get().glassStrength / 100.f, Settings::get().filmStrength(), Settings::get().glassFilmAll) : m_backdrop.copy(src);
            crop.setDevicePixelRatio(d);
        }
        it.value()->setBackdrop(crop);
    }
}

void FoldRow::paintEvent(QPaintEvent*)
{
    if (m_chips)
        return;
    // Зазоры между квадратиками держат мышь (1/255 не видно): промах на пару точек не должен закрыть меню
    QPainter p(this);
    for (const FoldTile* t : std::as_const(m_tiles))
        p.fillRect(t->geometry().adjusted(-FoldLayout::Gap / 2, -FoldLayout::Gap / 2, FoldLayout::Gap / 2, FoldLayout::Gap / 2), QColor(0, 0, 0, 1));
}

void FoldRow::showEvent(QShowEvent* e)
{
    for (FoldTile* t : std::as_const(m_tiles))
        t->refresh(true);
    m_poll.start();
    QWidget::showEvent(e);
}

void FoldRow::hideEvent(QHideEvent* e)
{
    m_poll.stop();
    m_move.stop();   // снимок фона остаётся до закрытия меню: следующее сворачивание начнётся сразу
    QWidget::hideEvent(e);
}

// ---------- подсказка ----------

namespace
{
    QPointer<FoldTip> g_tip;
    QElapsedTimer g_tipHidden;
}

FoldTip::FoldTip(QWidget* owner)
    : QWidget(owner, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    copyScreenFlag(owner, this);
}

bool FoldTip::warm()
{
    return (g_tip && g_tip->isVisible()) || (g_tipHidden.isValid() && g_tipHidden.elapsed() < 300);
}

static QFont tipFont()
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(Theme::Scale::FontSmall);
    return f;
}

void FoldTip::setText(const QString& head, const QString& hint)
{
    m_head = head;
    m_hint = hint;
    const QFontMetrics fm(tipFont());
    const int w = std::max(fm.horizontalAdvance(m_head), fm.horizontalAdvance(m_hint));
    resize(std::min(w, 460) + 22, 12 + fm.height() * (m_hint.isEmpty() ? 1 : 2) + (m_hint.isEmpty() ? 0 : 3));
    update();
}

void FoldTip::show(QWidget* tile, const QString& head, const QString& hint)
{
    QWidget* owner = tile->window();
    if (!g_tip || g_tip->parentWidget() != owner)
    {
        delete g_tip.data();
        g_tip = new FoldTip(owner);
    }
    g_tip->m_tile = tile;
    g_tip->setText(head, hint);
    const QRect t(tile->mapToGlobal(QPoint()), tile->size());
    QScreen* screen = QGuiApplication::screenAt(t.center());
    const QRect avail = (screen ? screen : QGuiApplication::primaryScreen())->geometry();
    int y = t.top() - 8 - g_tip->height();
    if (y < avail.top() + 4)
        y = t.bottom() + 9;
    g_tip->move(std::clamp(t.center().x() - g_tip->width() / 2, avail.left() + 4, std::max(avail.left() + 4, avail.right() - 3 - g_tip->width())), y);
    static_cast<QWidget*>(g_tip)->show();
    g_tip->raise();
}

void FoldTip::hideFor(QWidget* tile)
{
    if (!g_tip || !g_tip->isVisible() || g_tip->m_tile != tile)
        return;
    g_tip->hide();
    g_tipHidden.start();
}

QImage FoldTip::renderForTest(QWidget* owner, const QString& head, const QString& hint)
{
    FoldTip tip(owner);
    tip.setText(head, hint);
    QImage img(tip.size() * 2, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(2);
    img.fill(Qt::transparent);
    tip.render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}

void FoldTip::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(ink(0.12), 1));
    p.setBrush(Theme::Surface::flyout());
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    const QFont f = tipFont();
    const QFontMetrics fm(f);
    p.setFont(f);
    const int w = width() - 22;
    const QColor text = Theme::textOn(Theme::Surface::flyout());
    p.setPen(text);
    p.drawText(QRect(11, 6, w, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(m_head, Qt::ElideRight, w));
    if (!m_hint.isEmpty())
    {
        p.setPen(text == Theme::TextColor.color() ? Theme::SubText.color() : text);
        p.drawText(QRect(11, 6 + fm.height() + 3, w, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(m_hint, Qt::ElideRight, w));
    }
}

// ---------- полёт ----------

FoldFlight::FoldFlight(QWidget* owner, const QString& id, WidgetBase* w, bool chip)
    : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint), m_id(id), m_w(w), m_chip(chip)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_DeleteOnClose, false);
    copyScreenFlag(owner, this);
    if (chip)
        m_face = QSizeF(FoldLayout::ChipW, FoldLayout::ChipH);
    if (w)
        m_info = w->foldInfo();
    m_anim.setStartValue(0.0);
    m_anim.setEndValue(1.0);
    connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { apply(v.toReal()); });
    connect(&m_anim, &QVariantAnimation::finished, this, [this] {
        m_flying = false;
        if (m_frames > 1)
        {
            const QString line = QStringLiteral("полёт виджета: %1 кадров за %2 мс, самый долгий кадр %3 мс, первый шаг через %4 мс на %5 мс хода").arg(m_frames).arg(m_anim.duration())
                                     .arg(m_worst / 1e6, 0, 'f', 1).arg(m_firstWait, 0, 'f', 1).arg(m_firstMove, 0, 'f', 1);
            if (QStandardPaths::isTestModeEnabled())
                fprintf(stderr, "%s\n", line.toUtf8().constData());
            else
                WinShell::log(line);
        }
        emit landed(m_id);
    });
    m_guardTimer.setSingleShot(true);
    connect(&m_guardTimer, &QTimer::timeout, this, &FoldFlight::endGuard);
}

void FoldFlight::setContent(const QPixmap& content, const QImage& backdrop)
{
    m_content = content;
    m_back = backdrop;
}

void FoldFlight::setBase(qreal opacity)
{
    m_base = opacity;
    if (const qreal o = m_base * m_veil; !qFuzzyCompare(o + 1, windowOpacity() + 1))
        setWindowOpacity(o);
}

void FoldFlight::setGuard(const QPoint& global)
{
    m_guard = global;
    m_guarded = true;
    m_guardTimer.start(int(GetDoubleClickTime()));
}

void FoldFlight::endGuard()
{
    m_guarded = false;
    if (!m_flying && !m_card)
        finish();
    else
        update();
}

void FoldFlight::cover()
{
    QRectF all = m_a.united(m_b).united(m_cur);
    if (m_guarded)
        all = all.united(QRectF(m_guard - QPoint(12, 12), QSizeF(24, 24)));
    const QRect box = all.toAlignedRect().adjusted(-2, -2, 2, 2);
    if (box != geometry())
        setGeometry(box);
}

void FoldFlight::fly(const QRect& from, const QRect& to, bool folding, int scaleMs)
{
    m_a = m_cur = from;
    m_b = to;
    m_folding = folding;
    m_scale = scaleMs;
    m_whole = pathLength(m_a, m_b);
    m_content0 = m_contentA = folding ? 1 : 0;
    m_icon0 = m_iconA = folding ? 0 : 1;
    m_veil = m_veilA = m_under && folding ? 0 : 1;
    // Значок стоит в том углу карточки, куда она едет (или откуда растёт)
    const QRectF big = folding ? m_a : m_b, small = folding ? m_b : m_a;
    m_faceRight = small.center().x() > big.center().x();
    m_faceBottom = small.center().y() > big.center().y();
    const bool distant = QLineF(m_a.center(), m_b.center()).length() > 600;
    start(distant ? FoldLayout::FarMs : folding ? FoldLayout::FoldMs : FoldLayout::UnfoldMs);
}

void FoldFlight::start(int ms)
{
    m_flying = m_card = true;
    m_denseA = m_dense;
    m_veilA = m_veil;
    m_clock.invalidate();
    m_frames = 0;
    m_worst = 0;
    m_anim.stop();
    QSignalBlocker still(m_anim);   // смена длительности сама шлёт шаг — карточка прыгнула бы на середину
    m_anim.setDuration(std::max(1, qRound(ms * std::clamp(m_scale / 140.0, 0.5, 2.0))));
    m_anim.setCurrentTime(0);
    still.unblock();
    apply(0);
    cover();
    show();
    raise();
    m_since.start();
    m_anim.start();
}

void FoldFlight::turn(const QRect& to, bool folding, int scaleMs)
{
    m_folding = folding;
    m_scale = scaleMs;
    m_a = m_cur;
    m_b = to;
    m_contentA = m_content0;
    m_iconA = m_icon0;
    start(qRound((folding ? FoldLayout::FoldMs : FoldLayout::UnfoldMs) * std::clamp(pathLength(m_a, m_b) / m_whole, 0.55, 1.0)));
}

void FoldFlight::redirect(const QRect& to)
{
    if (!m_flying || QRectF(to) == m_b)
        return;
    const int left = std::max(120, m_anim.duration() - m_anim.currentTime());
    const qreal k = std::clamp(m_scale / 140.0, 0.5, 2.0);
    m_a = m_cur;
    m_b = to;
    m_contentA = m_content0;
    m_iconA = m_icon0;
    start(qRound(left / k));
}

void FoldFlight::guardOnly()
{
    if (!m_guarded)
        return finish();
    m_a = m_b = m_cur = QRectF(m_guard, QSizeF(1, 1));
    cover();
    show();
    raise();
}

void FoldFlight::landNow()
{
    m_card = false;
    if (!m_guarded)
        finish();
    else
        update();
}

void FoldFlight::finish()
{
    m_anim.stop();
    m_guardTimer.stop();
    m_flying = m_card = m_guarded = false;
    hide();
    deleteLater();
}

void FoldFlight::setTimeForTest(int ms)
{
    m_anim.pause();
    m_anim.setCurrentTime(ms);
}

void FoldFlight::apply(qreal t)
{
    // Раскрытие трогается живее, но без скачка на первом кадре
    static const QEasingCurve in = FoldLayout::moveCurve(), out = bezier(0.2, 0.2, 0.1, 1);
    if (t > 0)
    {
        if (m_clock.isValid())
            m_worst = std::max(m_worst, m_clock.nsecsElapsed());
        m_clock.start();
        if (++m_frames == 1)
        {
            m_firstWait = m_since.nsecsElapsed() / 1e6;
            m_firstMove = t * m_anim.duration();
        }
    }
    const QRectF before = m_cur;
    m_dense = t < 0.15 ? m_denseA + (1 - m_denseA) * t / 0.15 : 1 - span(t, 0.85, 1);
    m_cur = FoldLayout::mix(m_a, m_b, (m_folding ? in : out).valueForProgress(t));
    if (m_folding)
    {
        m_content0 = m_contentA * (1 - span(t, 0, 0.5));
        m_icon0 = m_iconA + (1 - m_iconA) * span(t, 0.25, 0.75);
    }
    else
    {
        m_content0 = m_contentA + (1 - m_contentA) * span(t, 0.10, 0.55);
        m_icon0 = m_iconA * (1 - span(t, 0, 0.35));
    }
    m_veil = !m_under ? m_veilA + (1 - m_veilA) * span(t, 0, 0.3)
             : m_folding ? m_veilA + (1 - m_veilA) * span(t, 0.05, 0.35)
                         : m_veilA * (1 - span(t, 0.5, 0.85));
    setBase(m_base);
    update(before.united(m_cur).toAlignedRect().adjusted(-2, -2, 2, 2).translated(-pos()));
}

void FoldFlight::paintCard(QPainter& p) const
{
    if (m_cur.width() < 2 || m_cur.height() < 2)
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QRect r(QPoint(qRound(m_cur.left()), qRound(m_cur.top())), QPoint(qRound(m_cur.right()) - 1, qRound(m_cur.bottom()) - 1));
    // Рисуем по целым точкам, а на экран кладём ровно в дробное место: иначе у конца пути карточка дрожит по пикселю
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.translate(m_cur.topLeft());
    p.scale(m_cur.width() / r.width(), m_cur.height() / r.height());
    p.translate(-r.topLeft());
    const qreal small = 1 - span(r.width() + r.height(), m_face.width() + m_face.height(), 400);
    const int radiusTo = m_chip ? int(Theme::Scale::RadiusRow) : tileRadius();
    const RadiusGuard guard(qRound(Theme::Radius + (radiusTo - Theme::Radius) * small));

    QImage back;
    if (!m_back.isNull())
    {
        const qreal d = m_back.devicePixelRatio();
        back = m_back.copy(0, 0, qRound(r.width() * d), qRound(r.height() * d));
        back.setDevicePixelRatio(d);
        if (r.width() * d > m_back.width() + 1 || r.height() * d > m_back.height() + 1)
            back = {};
    }
    // У самого места фон — уже фон квадратика: подмена карточки на него незаметна. Смешиваем снимки, а не плашки: иначе на полпути светлеет
    if (const qreal k = span(small, 0.55, 0.95); !m_chip && !m_tileBack.isNull() && k > 0)
    {
        const qreal d = m_tileBack.devicePixelRatio();
        const QSize px(qRound(r.width() * d), qRound(r.height() * d));
        QImage land = m_tileBack.size() == px ? m_tileBack : m_tileBack.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        land.setDevicePixelRatio(d);
        if (back.isNull() || k >= 1)
            back = land;
        else
        {
            QPainter mixer(&back);
            mixer.setOpacity(k);
            mixer.drawImage(QRectF(QPointF(), QSizeF(r.size())), land);
        }
    }
    // В нижней строке подложки нет: у самого места карточка растворяется
    p.setOpacity(m_chip ? span(r.height(), FoldLayout::ChipH, 120) : 1.0);
    FoldTile::paintPlate(p, r, back);
    if (Settings::get().effect == Settings::Effect::None && m_dense > 0.004)
    {
        // Без стекла панель просвечивает: в полёте под карточкой читались бы соседи
        QColor bg = Theme::PaleInk ? Theme::Surface::window() : Theme::PanelBg.color(); // белый текст — на тёмной подложке
        bg.setAlpha(255);
        QPainterPath path;
        path.addRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), Theme::Radius, Theme::Radius);
        p.setOpacity(p.opacity() * m_dense * 0.9);
        p.fillPath(path, bg);
    }
    p.setOpacity(1);
    if (m_content0 > 0.004 && !m_content.isNull())
    {
        QPainterPath clip;
        clip.addRoundedRect(QRectF(r), Theme::Radius, Theme::Radius);
        p.save();
        p.setClipPath(clip, Qt::IntersectClip);
        p.setOpacity(m_content0);
        // Содержимое уменьшается вместе с карточкой, а не обрезается её краем
        const QSizeF full = m_content.deviceIndependentSize();
        const qreal k = std::min(1.0, std::max(r.width() / full.width(), r.height() / full.height()));
        p.drawPixmap(QRectF(r.topLeft(), full * k), m_content, QRectF(m_content.rect()));
        p.restore();
    }
    if (m_icon0 > 0.004)
    {
        const QSizeF f = m_face;
        const QRectF face(QPointF(m_faceRight ? r.right() + 1 - f.width() : r.left(), m_faceBottom ? r.bottom() + 1 - f.height() : r.top()), f);
        p.setOpacity(m_icon0);
        p.setClipRect(QRectF(r), Qt::IntersectClip);
        FoldTile::paintFace(p, m_chip ? face.adjusted(0, 3, 0, -3) : face, m_w, m_info, m_chip, false);
    }
    p.restore();
}

void FoldFlight::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.translate(-pos());
    if (m_card)
        paintCard(p);
    if (m_guarded)
    {
        // Полностью прозрачные точки Windows пропускает к окну под ними — держим точку нажатия заливкой 1/255
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 1));
        p.drawEllipse(QPointF(m_guard), 12, 12);
    }
}

void FoldFlight::mousePressEvent(QMouseEvent* e)
{
    e->accept();
    const QPoint at = e->globalPosition().toPoint();
    if (m_guarded && (at - m_guard).manhattanLength() <= 14)
        return;   // второй щелчок двойного клика
    if (m_flying && e->button() == Qt::LeftButton && m_cur.contains(at))
        emit cardPressed(m_id, at);
}
