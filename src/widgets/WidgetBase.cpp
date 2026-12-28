#include "WidgetBase.h"
#include "../LiveRim.h"
#include <QContextMenuEvent>
#include "../Config.h"
#include "../Settings.h"
#include "../Shell.h"
#include "../Skin.h"
#include "../StartWindow.h"
#include "../Theme.h"
#include "../LiquidGlass.h"
#include "../Glyphs.h"
#include "../Lang.h"

#include <QAbstractButton>
#include <QAccessible>
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QEasingCurve>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <utility>

// Шеврон в правом верхнем углу: у развёрнутого виден под мышью, у свёрнутого — всегда
class WidgetChevron : public QAbstractButton
{
public:
    static constexpr int W = 30, H = 28;

    explicit WidgetChevron(QWidget* parent) : QAbstractButton(parent)
    {
        setFixedSize(W, H);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        m_anim.setDuration(100);
        m_anim.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_alpha = v.toReal();
            update();
        });
        connect(&m_anim, &QVariantAnimation::finished, this, [this] {
            if (!m_shown)
                hide();
        });
        hide();
    }

    // away — куда уйдёт виджет (FoldLayout::Place): «строкой» — обычный шеврон
    void setState(bool shown, bool folded, bool ring, int away, bool awayRight, bool headHot)
    {
        const bool focused = ring && !m_ring;
        m_folded = folded;
        m_ring = ring;
        m_away = away;
        m_awayRight = awayRight;
        m_headHot = headHot;
        const QString tip = folded ? TXT("Развернуть") : TXT("Свернуть");
        setAccessibleName(tip);
        setToolTip(tip);
        if (focused)   // фокус ввода остаётся у меню — чтецу экрана о выборе сообщаем сами
        {
            QAccessibleEvent ev(this, QAccessible::Focus);
            QAccessible::updateAccessibility(&ev);
        }
        update();
        if (shown == m_shown)
            return;
        m_shown = shown;
        m_anim.stop();
        if (shown)
            show();
        if (!Theme::motion() || !parentWidget()->isVisible())
        {
            m_alpha = shown ? 1.0 : 0.0;
            setVisible(shown);
            return;
        }
        m_anim.setStartValue(m_alpha);
        m_anim.setEndValue(shown ? 1.0 : 0.0);
        m_anim.start();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (static_cast<WidgetBase*>(parentWidget())->m_bare)
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(m_alpha);
        const QPointF c(width() / 2.0, height() / 2.0);
        const bool hot = underMouse() || isDown() || m_headHot;
        const QRectF plate(c.x() - 11, c.y() - 10, 22, 20);
        if (hot && !m_headHot)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::ChipBg.color());
            p.drawRoundedRect(plate, 6, 6);
        }
        if (m_ring || hasFocus())
        {
            p.setPen(QPen(Theme::TextColor.color(), Theme::Scale::FocusRing));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(plate, 6, 6);
        }
        if (m_away != FoldLayout::Line)
        {
            // Рамка с квадратиком в том углу, куда виджет уйдёт
            const QColor ink = hot || m_ring ? Theme::TextColor.color() : Theme::SubText.color();
            const QRectF frame(c.x() - 6.5, c.y() - 6, 13, 12);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(ink, 1.4));
            p.drawRoundedRect(frame, 3, 3);
            const bool up = m_away == FoldLayout::Above;
            const QRectF dot(m_awayRight ? frame.right() - 7.2 : frame.left() + 2.2, up ? frame.top() + 2.2 : frame.bottom() - 7.2, 5, 5);
            if (hot)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(ink);
                p.drawRoundedRect(dot, 1.2, 1.2);
            }
            else
            {
                p.setPen(QPen(ink, 1.1));
                p.drawRoundedRect(dot.adjusted(0.5, 0.5, -0.5, -0.5), 1, 1);
            }
            return;
        }
        p.setPen(QPen(hot || m_ring ? Theme::TextColor.color() : Theme::SubText.color(), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const qreal d = m_folded ? 2.5 : -2.5;   // свёрнут — «вниз», развёрнут — «вверх»
        const QPointF pts[3] = {{c.x() - 4.5, c.y() - d}, {c.x(), c.y() + d}, {c.x() + 4.5, c.y() - d}};
        p.drawPolyline(pts, 3);
    }

    void mousePressEvent(QMouseEvent* e) override
    {
        m_byMouse = true;
        QAbstractButton::mousePressEvent(e);
    }

    void keyPressEvent(QKeyEvent* e) override
    {
        m_byMouse = false;
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
            click();
        else
            QAbstractButton::keyPressEvent(e);   // пробел — там же
    }

public:
    bool byMouse() const { return m_byMouse; }

private:
    bool m_byMouse = false;
    QVariantAnimation m_anim;
    qreal m_alpha = 0;
    bool m_shown = false;
    bool m_folded = false;
    bool m_ring = false;
    int m_away = FoldLayout::Line;
    bool m_awayRight = true;
    bool m_headHot = false;
};

// Строка свёрнутого виджета поверх содержимого; пока виджет раскрывается — стирает то, что ниже видимой части.
// Мышь у свёрнутого — только основе (перетаскивание, двойной клик): спрятанные кнопки содержимого нажать нельзя.
class WidgetFoldOverlay : public QWidget
{
public:
    explicit WidgetFoldOverlay(WidgetBase* w) : QWidget(w), m_w(w) { hide(); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        m_w->paintFoldOverlay(p);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        e->accept();
        m_w->m_rowPress = m_w->m_row
                          && (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && m_w->rowButton().contains(e->position().toPoint())));
        if (!m_w->m_rowPress)
            m_w->FloatingPanel::mousePressEvent(e);
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        m_w->FloatingPanel::mouseMoveEvent(e);
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (m_w->m_rowPress)
        {
            m_w->m_rowPress = false;
            if ((e->button() == Qt::MiddleButton || m_w->rowButton().contains(e->position().toPoint())) && m_w->foldMiddle())
            {
                m_w->rowChanged();
                QTimer::singleShot(300, m_w, [w = m_w] { w->rowChanged(); });   // плеер отвечает не сразу
            }
        }
        else
            m_w->FloatingPanel::mouseReleaseEvent(e);
        e->accept();
    }
    void wheelEvent(QWheelEvent* e) override
    {
        e->accept();
        if (!m_w->m_row)
            return;
        m_w->m_rowWheel += e->angleDelta().y();
        const int steps = m_w->m_rowWheel / 120;
        m_w->m_rowWheel -= steps * 120;
        if (steps && m_w->foldWheel(steps))
            m_w->rowChanged();
    }

private:
    WidgetBase* m_w;
};

WidgetBase::WidgetBase(QWidget* owner)
    : FloatingPanel(owner)
{
    // Самопроверки рисуют меню, не показывая его, — и окна виджетов тоже не должны появляться на экране
    if (owner && owner->testAttribute(Qt::WA_DontShowOnScreen))
        setAttribute(Qt::WA_DontShowOnScreen);
    const auto toggle = [this](const QPoint& at) {
        if (m_docked || m_placement == 0)
            return;
        if (isDesk())   // на столе — строка или карточка; второй щелчок двойного не переключает обратно
        {
            if (isToggleEcho(at))
                return;
            markToggle(at);
        }
        m_toggleAt = at;
        emit foldToggleRequested();
    };
    connect(this, &FloatingPanel::headerClicked, this, toggle);
    connect(this, &FloatingPanel::headerDoubleClicked, this, toggle);   // у тесных виджетов заголовка нет — привычка остаётся
    hide();
}

void WidgetBase::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, Glyphs::Kind::Window, r, c, Theme::PanelBg.color());
}

void WidgetBase::paintDialIcon(QPainter& p, const QRectF& r, const QColor& c, bool stem)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c, 1.4, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    const QRectF face = stem ? r.adjusted(2, 3, -2, -1) : r.adjusted(1.5, 1.5, -1.5, -1.5);
    p.drawEllipse(face);
    p.drawLine(face.center(), QPointF(face.center().x(), face.top() + 3));
    p.drawLine(face.center(), QPointF(face.center().x() + 3, face.center().y() + 1));
    if (stem)
        p.drawLine(QPointF(face.center().x(), r.top() + 1), QPointF(face.center().x(), face.top()));
}

void WidgetBase::paintGaugeIcon(QPainter& p, const QRectF& r, const QColor& c)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    const QPointF o(r.center().x(), r.top() + 9.5);
    p.drawArc(QRectF(o - QPointF(6.2, 6.2), QSizeF(12.4, 12.4)), -25 * 16, 230 * 16);
    p.drawLine(o, o + QPointF(2.6, -2.8));
}

void WidgetBase::paintBarsIcon(QPainter& p, const QRectF& r, const QColor& c)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c, 2, Qt::SolidLine, Qt::RoundCap));
    const qreal b = r.bottom() - 2;
    const qreal h[3] = {5, 11, 8};
    for (int i = 0; i < 3; ++i)
    {
        const qreal x = r.left() + 3 + i * 5;
        p.drawLine(QPointF(x, b), QPointF(x, b - h[i]));
    }
}

bool WidgetBase::isFolding() const
{
    return m_foldAnim && m_foldAnim->state() == QAbstractAnimation::Running;
}

int WidgetBase::shownHeight(int full) const
{
    return full + qRound((std::min(FoldHeight, full) - full) * m_fold);
}

int WidgetBase::panelHeight() const
{
    return isFolding() ? shownHeight(height()) : height();
}

void WidgetBase::ensureFoldUi()
{
    if (m_overlay)
        return;
    m_overlay = new WidgetFoldOverlay(this);
    m_chevron = new WidgetChevron(this);
    connect(m_chevron, &QAbstractButton::clicked, this, [this] {
        m_toggleAt = m_chevron->byMouse() ? QCursor::pos() : QPoint();
        emit foldToggleRequested();
    });
}

// ---------- стопка окон ----------

// Точки столбиком у правого края, у видимого виджета — чёрточка (как у стопки внутри меню)
class WidgetStackDots : public QWidget
{
public:
    static constexpr int D = 4, Long = 12, Step = 5, W = 11, Pad = 5;
    explicit WidgetStackDots(WidgetBase* w) : QWidget(w), m_w(w) { setCursor(Qt::PointingHandCursor); }
    static int heightFor(int count) { return (count - 1) * (D + Step) + Long + 2 * Pad; }

protected:
    QRect dot(int i) const
    {
        int y = Pad;
        for (int k = 0; k < i; ++k)
            y += (k == m_w->m_stackActive ? Long : D) + Step;
        return QRect((W - D) / 2, y, D, i == m_w->m_stackActive ? Long : D);
    }
    void paintEvent(QPaintEvent*) override
    {
        if (m_w->m_bare)
            return;   // снимок содержимого для полёта — без точек
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < m_w->m_stackCount; ++i)
        {
            QColor c = Theme::TextColor.color();
            c.setAlphaF(i == m_w->m_stackActive ? 0.95f : 0.4f);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(dot(i)), 2, 2);
        }
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton)
        {
            e->ignore();
            return;
        }
        for (int i = 0; i < m_w->m_stackCount; ++i)
            if (const QRect r = dot(i); e->position().y() >= r.top() - 2 && e->position().y() <= r.bottom() + 3)
            {
                if (i != m_w->m_stackActive)
                    emit m_w->stackPick(i);
                return;
            }
    }
    void wheelEvent(QWheelEvent* e) override
    {
        e->accept();
        m_w->stackWheel(e->angleDelta().y());
    }

private:
    WidgetBase* m_w;
};

void WidgetBase::setStack(int count, int active)
{
    if (count < 2)
        count = active = 0;
    if (count == m_stackCount && active == m_stackActive)
        return;
    m_stackCount = count;
    m_stackActive = active;
    if (count && !m_dots)
        m_dots = new WidgetStackDots(this);
    placeStackDots();
}

void WidgetBase::placeStackDots()
{
    if (!m_dots)
        return;
    m_dots->setVisible(m_stackCount > 1 && !m_docked && !m_folded && !isFolding());
    const int h = WidgetStackDots::heightFor(std::max(2, m_stackCount));
    // В поле справа от содержимого: графики и ползунки точки не задевают
    m_dots->setGeometry(width() - WidgetStackDots::W - 1, (height() - h) / 2, WidgetStackDots::W, h);
    m_dots->raise();
    m_dots->update();
}

void WidgetBase::stackWheel(int delta)
{
    if (!delta || m_stackCount < 2 || isBusy())
        return;
    if ((m_stackWheel > 0) != (delta > 0))
        m_stackWheel = 0;
    m_stackWheel += delta;
    if (qAbs(m_stackWheel) < 120)
        return;
    const int step = m_stackWheel < 0 ? 1 : -1;
    m_stackWheel = 0;
    emit stackStep(step);
}

// Сюда колесо доходит, если содержимому оно не нужно (список, громкость); над точками листает всегда
bool WidgetBase::event(QEvent* e)
{
    const bool r = FloatingPanel::event(e);
    if (e->type() == QEvent::Wheel && !e->isAccepted() && m_stackCount > 1 && !m_docked && !m_folded)
    {
        e->accept();
        stackWheel(static_cast<QWheelEvent*>(e)->angleDelta().y());
    }
    return r;
}

bool WidgetBase::wheelIsOwn(const QPoint& local) const
{
    constexpr int Strip = 56;
    return local.x() < width() - Strip && local.y() >= HeaderZone;
}

// Раньше содержимого: иначе громкость или список забрали бы колесо себе
bool WidgetBase::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::Wheel && o->isWidgetType() && isVisible() && !m_folded)
    {
        auto* on = static_cast<QWidget*>(o);
        auto* we = static_cast<QWheelEvent*>(e);
        if ((on == this || isAncestorOf(on)) && on->window() == window())
        {
            const QPoint local = on->mapTo(this, we->position().toPoint());
            if (!m_docked && m_stackCount > 1 && !wheelIsOwn(local))
            {
                e->accept();
                stackWheel(we->angleDelta().y());
                return true;
            }
            if (m_docked && parentWidget() && !wheelIsOwn(local))   // плитка в меню: стопку листает рабочая область
            {
                const WidgetSpot sp = Config::instance().findWidget(id());
                if (sp.valid() && Config::instance().layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].isStack())
                {
                    QWheelEvent up(mapToParent(QPointF(local)), we->globalPosition(), we->pixelDelta(), we->angleDelta(), we->buttons(), we->modifiers(),
                                   we->phase(), we->inverted());
                    QCoreApplication::sendEvent(parentWidget(), &up);
                    e->accept();
                    return true;
                }
            }
        }
    }
    return FloatingPanel::eventFilter(o, e);
}

void WidgetBase::adoptBackdrop(const WidgetBase& from)
{
    m_backdrop = from.m_backdrop;
    m_backdropSharp = from.m_backdropSharp;
    m_backdropRel = from.m_backdropRel;
    m_backdropSize = from.m_backdropSize;
    m_backdropOrigin = from.m_backdropOrigin;
    m_backdropTried = from.m_backdropTried;
    m_cropFor = {};
}

void WidgetBase::startFlip(const QPixmap& from, int dir)
{
    endFlip();
    m_noIntro = true;
    if (from.isNull() || !animationsEnabled())
        return;
    m_flipFrom = from;
    m_flipTo = contentPixmap();
    m_flipDir = dir;
    m_flipping = true;
    hideContent();
    if (!m_flipAnim)
    {
        m_flipAnim = new QVariantAnimation(this);
        m_flipAnim->setDuration(180);
        m_flipAnim->setEasingCurve(QEasingCurve::OutCubic);
        m_flipAnim->setStartValue(0.0);
        m_flipAnim->setEndValue(1.0);
        connect(m_flipAnim, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
        connect(m_flipAnim, &QVariantAnimation::finished, this, &WidgetBase::endFlip);
    }
    m_flipAnim->start();
}

void WidgetBase::endFlip()
{
    if (!m_flipping)
        return;
    m_flipping = false;
    m_flipAnim->stop();
    m_flipFrom = m_flipTo = {};
    showContent();
    update();
}

void WidgetBase::updateFoldUi()
{
    placeStackDots();
    if (!m_overlay)
        return;
    const bool overlay = !m_docked && (m_folded || isFolding());
    m_overlay->setGeometry(rect());
    m_overlay->setAttribute(Qt::WA_TransparentForMouseEvents, !m_folded);
    if (m_folded && !m_row)
        m_overlay->setCursor(Qt::SizeAllCursor);
    else
        m_overlay->unsetCursor();
    m_overlay->setVisible(overlay);
    m_chevron->move(width() - WidgetChevron::W - 2, m_folded ? (FoldHeight - WidgetChevron::H) / 2 : 0);
    m_overlay->raise();
    m_chevron->raise();
    if (m_row)
        grip()->raise();   // за угол строку раскрывают в карточку
    m_chevron->setState(!m_docked && !isDesk() && (m_folded || m_hover || m_foldFocus), m_folded, m_foldFocus, m_folded ? int(FoldLayout::Line) : m_away,
                        m_awayRight, m_headGlow > 0.5);
    m_overlay->update();
}

void WidgetBase::hideContent()
{
    for (QWidget* c : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
    {
        if (c == m_overlay || c == m_chevron || c == m_dots || c == grip() || c->isWindow())
            continue;
        if (c->testAttribute(Qt::WA_WState_ExplicitShowHide) && c->testAttribute(Qt::WA_WState_Hidden))
            continue;   // спрятан самим виджетом — не наше дело
        c->hide();
        m_hidden.append(c);
    }
}

void WidgetBase::showContent()
{
    for (const QPointer<QWidget>& c : std::as_const(m_hidden))
        if (c)
            c->show();
    m_hidden.clear();
}

void WidgetBase::updatePoll()
{
    const int ms = m_folded && !m_asleep && (isVisible() || m_tileLive) ? foldPollMs() : 0;
    if (ms <= 0)
    {
        if (m_poll)
            m_poll->stop();
        return;
    }
    if (!m_poll)
    {
        m_poll = new QTimer(this);
        connect(m_poll, &QTimer::timeout, this, [this] {
            foldTick();
            rowChanged();
        });
    }
    foldTick();
    m_poll->start(ms);
}

void WidgetBase::setAsleep(bool on)
{
    if (!on && !m_asleep)
        return;
    m_asleep = on;
    updatePoll();
    asleepChanged(on);
    if (!on)
        rowChanged();
}

void WidgetBase::setFolded(bool on, bool animate)
{
    if (m_docked || on == m_folded)
        return;
    endFlip();
    ensureFoldUi();
    // Матовое стекло Windows заливает всё окно целиком — там «сворачивать по частям» нечем
    animate = animate && isVisible() && !isBusy() && animationsEnabled() && Theme::motion()
              && Settings::get().shownEffect() != Settings::Effect::Acrylic;
    m_folded = on;
    if (on)
    {
        if (layout())   // раскладка верхнего окна не дала бы сжать его до строки
            layout()->setSizeConstraint(QLayout::SetNoConstraint);
        setMinimumSize(0, 0);
        if (!m_row)   // строку как раз сейчас могут тянуть за угол
            setResizable(false);
        hideContent();
    }
    else
    {
        if (layout())
            layout()->setSizeConstraint(QLayout::SetDefaultConstraint);
        showContent();
    }
    foldChanged(on);
    updatePoll();
    if (m_foldAnim)
        m_foldAnim->stop();
    if (animate)
    {
        if (!m_foldAnim)
        {
            m_foldAnim = new QVariantAnimation(this);
            m_foldAnim->setDuration(150);
            m_foldAnim->setEasingCurve(QEasingCurve::OutCubic);
            connect(m_foldAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                m_fold = v.toReal();
                update();
                if (!m_foldStarting)
                    emit introStep();
            });
            connect(m_foldAnim, &QVariantAnimation::finished, this, [this] {
                updateFoldUi();
                emit introStep();
            });
        }
        m_foldAnim->setStartValue(m_fold);
        m_foldAnim->setEndValue(on ? 1.0 : 0.0);
        m_foldStarting = true;
        m_foldAnim->start();
        m_foldStarting = false;
    }
    else
        m_fold = on ? 1.0 : 0.0;
    updateFoldUi();
    update();
}

// ---------- квадратик ----------

void WidgetBase::setTiled(bool on)
{
    if (on == m_tiled)
        return;
    if (on)
    {
        dropFoldShot();
        if (isVisible() && !m_folded && !isFadingOut())   // снимок — до того, как содержимое спрячется
        {
            m_shot = contentPixmap();
            m_shotGeo = geometry();
            m_shotBack = m_backdropCrop;
        }
        m_tiled = true;
        setDense(false);
        setFolded(true, false);
        return;
    }
    setTileLive(false);
    m_tiled = false;
    dropFoldShot();
}

void WidgetBase::setTiledUnder(const WidgetBase& top)
{
    if (m_tiled)
        return;
    QPixmap shot;
    if (!top.m_shot.isNull() && !m_folded && !isVisible())
    {
        resize(top.m_shotGeo.size());
        shot = contentPixmap();
    }
    setTiled(true);
    if (shot.isNull())
        return;
    m_shot = shot;
    m_shotGeo = top.m_shotGeo;
    m_shotBack = top.m_shotBack;
}

void WidgetBase::setTileLive(bool on)
{
    on = on && m_tiled;
    if (on == m_tileLive)
        return;
    m_tileLive = on;
    tileLiveChanged(on);
    updatePoll();
}

void WidgetBase::dropFoldShot()
{
    m_shot = {};
    m_shotGeo = {};
    m_shotBack = {};
}

QPixmap WidgetBase::contentPixmap()
{
    const qreal d = devicePixelRatioF();
    QPixmap pm(QSize(qCeil(width() * d), qCeil(height() * d)));
    pm.setDevicePixelRatio(d);
    pm.fill(Qt::transparent);
    m_bare = true;
    render(&pm, QPoint(), QRegion(), QWidget::DrawChildren);
    m_bare = false;
    return pm;
}

void WidgetBase::dropBackdrop()
{
    m_backdrop = {};
    m_backdropCrop = {};
    m_backdropTried = false;
}

void WidgetBase::setVeiled(bool on)
{
    if (m_veiled == on)
        return;
    m_veiled = on;
    if (!m_docked && isVisible())
        update();
}

void WidgetBase::setDense(bool on)
{
    if (m_dense == on)
        return;
    m_dense = on;
    update();
}

void WidgetBase::setFoldAway(int place, bool toRight)
{
    if (m_away == place && m_awayRight == toRight)
        return;
    m_away = place;
    m_awayRight = toRight;
    updateFoldUi();
}

QPoint WidgetBase::takeTogglePoint()
{
    return std::exchange(m_toggleAt, QPoint());
}

FoldInfo WidgetBase::foldInfo() const
{
    FoldInfo i;
    i.tip = foldSummary();
    i.alert = foldAlert();
    return i;
}

// ---------- заголовок-кнопка ----------

bool WidgetBase::headerAt(const QPoint& local) const
{
    if (m_docked || m_placement == 0 || local.x() < 0 || local.x() >= width() || local.y() < 0)
        return false;
    if (m_folded)
        return local.y() < (m_row ? RowHeight : FoldHeight);   // свёрнутый строкой — сам весь заголовок
    const QRect r = foldHeader();
    return !r.isEmpty() && local.y() <= r.bottom() && local.x() >= r.left() && local.x() <= r.right();
}

void WidgetBase::headerState(bool hot, bool pressed)
{
    m_headDown = pressed;
    if (!m_headAnim)
    {
        m_headAnim = new QVariantAnimation(this);
        m_headAnim->setDuration(100);
        m_headAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_headAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_headGlow = v.toReal();
            headerGlowChanged();
            updateFoldUi();
            update();
        });
    }
    const qreal to = hot ? 1.0 : 0.0;
    m_headAnim->stop();
    if (Theme::motion() && isVisible() && m_headGlow != to)
    {
        m_headAnim->setStartValue(m_headGlow);
        m_headAnim->setEndValue(to);
        m_headAnim->start();
        return;
    }
    m_headGlow = to;
    headerGlowChanged();
    updateFoldUi();
    update();
}

void WidgetBase::paintHeaderPlate(QPainter& p)
{
    if (m_bare || m_headGlow <= 0 || m_docked)
        return;
    const QRect r = m_folded ? QRect(0, 0, width(), m_row ? RowHeight : FoldHeight) : QRect(0, foldHeader().top(), width(), foldHeader().height());
    QColor c = Theme::TextColor.color();
    c.setAlphaF(float((m_headDown ? 0.15 : 0.08) * m_headGlow));
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRoundedRect(QRectF(r).adjusted(4, 4, -4, -4), 6, 6);
}

void WidgetBase::setFoldFocus(bool on)
{
    if (m_foldFocus == on)
        return;
    m_foldFocus = on;
    ensureFoldUi();
    updateFoldUi();
}

void WidgetBase::hoverChanged(bool over)
{
    m_hover = over;
    if (m_docked || (!over && !m_overlay))
        return;
    ensureFoldUi();
    updateFoldUi();
}

void WidgetBase::childEvent(QChildEvent* e)
{
    FloatingPanel::childEvent(e);
    if (e->added() && m_overlay && m_chevron && e->child() != m_overlay && e->child() != m_chevron)
    {
        m_overlay->raise();
        m_chevron->raise();
    }
    if (e->added() && m_dots && e->child() != m_dots)
        m_dots->raise();
}

void WidgetBase::paintBackground(QPainter& p, int h)
{
    const QRect box(0, 0, width(), h);
    const int effect = int(Settings::get().shownEffect());
    // Своё размытие без снимка фона (пока тянут или растягивают — снимок старый) — рисуем сплошной фон,
    // иначе панель становилась прозрачной и сливалась с окнами под ней
    if (m_dense || (Settings::get().grabsBackdrop() && m_backdropCrop.isNull() && isBusy()))   // только пока тянут/растягивают
    {
        // Плотная подложка цветом фона (при «Непрозрачности» 0 % заливка стиля сама прозрачная)
        QColor bg = Theme::PanelBg.color();
        bg.setAlpha(245);
        QPainterPath path;
        path.addRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius, Theme::Radius);
        p.fillPath(path, bg);
    }
    QImage back = m_backdropCrop;
    if (!back.isNull() && h < height())
    {
        const qreal dpr = back.devicePixelRatio();
        back = back.copy(0, 0, back.width(), qRound(h * dpr));
        back.setDevicePixelRatio(dpr);
    }
    Skin::current().paintPanel(p, box, back, effect);
    Skin::current().paintWidgetCard(p, box, id(), effect == 1 ? Skin::glassRadius() : Theme::Radius);
}

void WidgetBase::setRow(bool on)
{
    if (on == m_row)
        return;
    m_row = on;
    m_rowPress = false;
    m_rowW = 0;
    setFolded(on, false);
    updateFoldUi();
    update();
}

void WidgetBase::rowChanged()
{
    update();
    if (!m_row)
        return;
    if (m_overlay)
        m_overlay->update();
    if (!isBusy() && rowSize().width() != width())
        emit preferredSizeChanged();
}

RowInfo WidgetBase::rowInfo() const
{
    const FoldInfo f = foldInfo();
    RowInfo r;
    r.alert = f.alert;
    r.dim = f.dim;
    r.bar = f.bar;
    r.cover = f.cover;
    const QString summary = foldSummary();
    if (f.value.isEmpty() && summary.isEmpty())
        r.cols = {{foldTitle(), {}}};
    else
        r.cols = {{f.value.isEmpty() ? summary : f.value, foldTitle()}};
    return r;
}

namespace
{
constexpr int RowPad = 12, RowIcon = 18, RowGap = 10, RowBtn = 28, RowTextMax = 220;

QFont rowFont(bool top)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(top ? 14 : 11);
    f.setWeight(top ? QFont::DemiBold : QFont::Normal);
    f.setFeature(QFont::Tag("tnum"), 1);
    return f;
}

int rowColWidth(const RowInfo::Col& c)
{
    return std::min(RowTextMax, std::max(QFontMetrics(rowFont(true)).horizontalAdvance(c.top), QFontMetrics(rowFont(false)).horizontalAdvance(c.bottom)) + 1);
}
}

QSize WidgetBase::rowSize() const
{
    const RowInfo r = rowInfo();
    int w = RowPad * 2 + (r.cover.isNull() ? r.icon ? RowIcon + RowGap : 0 : 32 + RowGap) + (r.button ? RowBtn + RowGap - 4 : 0);
    for (int i = 0; i < r.cols.size(); ++i)
        w += rowColWidth(r.cols[i]) + (i ? RowGap * 2 + 1 : 0);
    w = (w + 7) / 8 * 8;
    if (w > m_rowW || w < m_rowW - 16)
        m_rowW = w;
    return {m_rowW, RowHeight};
}

QRect WidgetBase::rowButton() const
{
    return m_row && rowInfo().button ? QRect(width() - RowPad + 4 - RowBtn, (RowHeight - RowBtn) / 2, RowBtn, RowBtn) : QRect();
}

void WidgetBase::paintRow(QPainter& p)
{
    if (!isBusy() && rowSize().width() != width())   // данные пришли позже, чем строку положили
        QTimer::singleShot(0, this, [this] {
            if (m_row && !isBusy() && rowSize().width() != width())
                emit preferredSizeChanged();
        });
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    paintBackground(p, height());
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    paintHeaderPlate(p);
    const RowInfo r = rowInfo();
    const QColor sub = Theme::SubText.color(), main = r.alert ? Theme::Signal.color() : r.dim ? sub : Theme::TextColor.color();
    int x = RowPad;
    if (!r.cover.isNull())
    {
        const QRectF box(8, 8, 32, 32);
        QPainterPath clip;
        clip.addRoundedRect(box, 5, 5);
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setClipPath(clip);
        const QSizeF s = QSizeF(r.cover.size()).scaled(box.size(), Qt::KeepAspectRatioByExpanding);
        p.drawImage(QRectF(box.center() - QPointF(s.width() / 2, s.height() / 2), s), r.cover);
        p.restore();
        x = 8 + 32 + RowGap;
    }
    else if (r.icon)
    {
        p.save();
        paintFoldIcon(p, QRectF(x, (RowHeight - RowIcon) / 2.0, RowIcon, RowIcon), main);
        p.restore();
        x += RowIcon + RowGap;
    }
    const QFont tf = rowFont(true), bf = rowFont(false);
    for (int i = 0; i < r.cols.size(); ++i)
    {
        const RowInfo::Col& c = r.cols[i];
        if (i)
        {
            QColor line = Theme::TextColor.color();
            line.setAlphaF(0.16);
            p.fillRect(QRectF(x + RowGap, 13, 1, RowHeight - 26), line);
            x += RowGap * 2 + 1;
        }
        const int w = rowColWidth(c);
        p.setFont(tf);
        p.setPen(i == 0 ? main : Theme::TextColor.color());
        const QRect top = c.bottom.isEmpty() ? QRect(x, 0, w, RowHeight) : QRect(x, 6, w, 20);
        p.drawText(top, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(tf).elidedText(c.top, Qt::ElideRight, w));
        p.setFont(bf);
        p.setPen(sub);
        p.drawText(QRect(x, 25, w, 16), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(bf).elidedText(c.bottom, Qt::ElideRight, w));
        x += w;
    }
    if (const QRectF b = rowButton(); !b.isEmpty())
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TextColor.color());
        const QPointF c = b.center();
        if (r.button == 2)
        {
            p.drawRoundedRect(QRectF(c.x() - 5, c.y() - 6, 3.5, 12), 1, 1);
            p.drawRoundedRect(QRectF(c.x() + 1.5, c.y() - 6, 3.5, 12), 1, 1);
        }
        else
            p.drawPolygon(QPolygonF{c + QPointF(-4, -6.5), c + QPointF(6.5, 0), c + QPointF(-4, 6.5)});
    }
    if (r.bar >= 0)
    {
        const QRectF track(RowPad, RowHeight - 5, width() - 2 * RowPad, 2);
        QColor back = Theme::TextColor.color();
        back.setAlphaF(0.16);
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.drawRoundedRect(track, 1, 1);
        p.setBrush(main);
        p.drawRoundedRect(QRectF(track.topLeft(), QSizeF(track.width() * std::min(1.0, r.bar), 2)), 1, 1);
    }
}

void WidgetBase::paintFoldOverlay(QPainter& p)
{
    if (m_row)
    {
        paintRow(p);
        return;
    }
    const int h = panelHeight();
    if (!m_folded)
    {
        // Раскрываемся: содержимое уже на месте, всё ниже видимой части — прозрачно
        QPainterPath all, shown;
        all.addRect(QRectF(rect()));
        shown.addRoundedRect(QRectF(0, 0, width(), h), Theme::Radius, Theme::Radius);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillPath(all.subtracted(shown), Qt::transparent);
        return;
    }
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    paintBackground(p, h);
    paintHeaderPlate(p);

    p.setRenderHint(QPainter::TextAntialiasing);
    p.setOpacity(m_fold);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const bool alert = foldAlert();
    p.save();
    paintFoldIcon(p, QRectF(12, (FoldHeight - 16) / 2.0, 16, 16), alert ? Theme::Signal.color() : text);
    p.restore();
    QFont tf = Skin::current().font(Skin::Font::ListRow);
    tf.setPixelSize(13);
    QFont vf = tf;
    vf.setFeature(QFont::Tag("tnum"), 1);
    tf.setWeight(QFont::DemiBold);
    const QFontMetrics tfm(tf), vfm(vf);
    const int left = 36, avail = std::max(0, width() - left - WidgetChevron::W - 6);
    const QString name = foldTitle(), value = foldSummary();
    // Название занимает, сколько нужно; тесно — не больше половины, дальше сокращается значение
    const int nameW = value.isEmpty() ? avail
                                      : std::min(tfm.horizontalAdvance(name) + 1, std::max(avail - vfm.horizontalAdvance(value) - 10, avail / 2));
    p.setFont(tf);
    p.setPen(text);
    p.drawText(QRect(left, 0, nameW, FoldHeight), Qt::AlignLeft | Qt::AlignVCenter, tfm.elidedText(name, Qt::ElideRight, nameW));
    const int vw = avail - nameW - 10;
    if (!value.isEmpty() && vw > 16)
    {
        p.setFont(vf);
        p.setPen(alert ? Theme::Signal.color() : sub);
        p.drawText(QRect(left + nameW + 10, 0, vw, FoldHeight), Qt::AlignRight | Qt::AlignVCenter, vfm.elidedText(value, Qt::ElideRight, vw));
    }
}

void WidgetBase::setPlan(int placement, const QRect& geo)
{
    m_placement = placement;
    m_planned = geo;
    if (geo != m_cropFor)
        updateCrop();   // панель подросла или сдвинулась внутри снятого участка — новый вырез, без пересъёмки
    setAnchored(placement == 1 || placement == 2);
    setFreeDrag(placement != 0);   // и у края: взяли и перенесли
    setResizable(placement != 0 && resizable() && !m_folded);
}

void WidgetBase::prepareBackdrop(const QRect& menu)
{
    m_backdrop = {};
    m_backdropCrop = {};
    m_backdropTried = false;
    if (!Settings::get().grabsBackdrop() || m_placement == 0)
        return;
    const QRect geo = m_planned;
    // Снимаем с запасом: выше панели и не ниже высоты меню — содержимое может подрасти (и вверх, если панель
    // прижата низом), а пересъёмка — это пауза меню на ~60 мс (рывок при открытии)
    // Колонка у края ещё и «подтягивается» вверх, когда соседа свернули, — снимаем от верха меню.
    constexpr int kAbove = 200;
    // Жидкому стеклу — ещё и по бокам: кромка показывает фон за краем панели
    const int side = Settings::get().effect == Settings::Effect::Liquid ? LiquidGlassMargin : 0;
    const int top = std::min(geo.y(), menu.top()) - kAbove;
    const int bottom = std::max(geo.y() + std::max(geo.height(), menu.height()), menu.bottom() + 1);
    QRect want(geo.x() - side, top, geo.width() + 2 * side, bottom - top);
    m_backdropRel = want.topLeft() - menu.topLeft();
    m_backdropSize = want.size();
    m_backdropOrigin = want.topLeft();
    m_backdropTried = true;
    QScreen* screen = QGuiApplication::screenAt(geo.center());
    if (!screen)
        return;
    const QRect sg = screen->geometry();
    const QRect shotRect = want.intersected(sg);   // не за пределы экрана
    if (shotRect.isEmpty())
        return;
    m_backdropRel = shotRect.topLeft() - menu.topLeft();   // что сняли на самом деле
    m_backdropSize = shotRect.size();
    m_backdropOrigin = shotRect.topLeft();
    const QPixmap shot = screen->grabWindow(0, shotRect.x() - sg.x(), shotRect.y() - sg.y(), shotRect.width(), shotRect.height());
    m_backdropSharp = shot.toImage();
    m_backdrop = frostedGlass(m_backdropSharp, qRound(Settings::get().blurRadius * shot.devicePixelRatio()));
    m_backdrop.setDevicePixelRatio(shot.devicePixelRatio());
    updateCrop();
}

void WidgetBase::setBackdropImage(const QImage& sharp, const QPoint& origin)
{
    const qreal dpr = sharp.devicePixelRatio();
    m_backdropSharp = sharp;
    m_backdrop = frostedGlass(sharp, qRound(Settings::get().blurRadius * dpr));
    m_backdrop.setDevicePixelRatio(dpr);
    m_backdropOrigin = origin;
    m_backdropSize = (QSizeF(sharp.size()) / dpr).toSize();
    m_backdropTried = true;
    updateCrop();
    update();
}

bool WidgetBase::backdropMatches(const QRect& menu) const
{
    const QRect grabbed(m_backdropRel, m_backdropSize);
    const QRect planned = m_planned.translated(-menu.topLeft());
    const int side = Settings::get().effect == Settings::Effect::Liquid ? LiquidGlassMargin : 0;
    if (!m_backdropTried || grabbed.width() > planned.width() + 2 * side || !grabbed.contains(planned))
        return false;
    m_backdropOrigin = menu.topLeft() + m_backdropRel;
    return true;
}

// Пока панель тянут или растягивают, снимок под ней устарел — рисуем без него; после отпускания меню снимет новый
void WidgetBase::interactionChanged(bool active)
{
    if (active)
    {
        m_backdropCrop = {};
        if (m_introAnim)
            m_introAnim->stop();
        m_intro = 1.0;
        m_shift = 0.0;
    }
    else
        updateCrop();
    setGhost(active && isDragging());
    update();
}

bool WidgetBase::animationsEnabled()
{
    return !Settings::get().noMotion;
}

// «Призрак»: пока панель тянут, она чуть прозрачнее; отпустили — плавно возвращается
void WidgetBase::setGhost(bool on)
{
    const bool enabled = animationsEnabled();
    const qreal to = (on && enabled) ? 0.92 : 1.0;
    const bool running = m_ghostAnim && m_ghostAnim->state() == QAbstractAnimation::Running;
    if (!running && m_ghost == to)
        return;
    if (!enabled)
    {
        if (m_ghostAnim)
            m_ghostAnim->stop();
        m_ghost = 1.0;
        emit introStep();
        return;
    }
    if (!m_ghostAnim)
    {
        m_ghostAnim = new QVariantAnimation(this);
        connect(m_ghostAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_ghost = v.toReal();
            emit introStep();
        });
    }
    m_ghostAnim->stop();
    m_ghostAnim->setDuration(on ? 100 : 150);
    m_ghostAnim->setStartValue(m_ghost);
    m_ghostAnim->setEndValue(to);
    m_ghostAnim->start();
}

// Перестановка колонки. Положение считаем от угла меню (слева — левого, справа — правого), поэтому
// движение самого меню и его растягивание «едущей» панель не делают — только смена места в колонке.
// Двигаем только левый верх; размер меняется сразу.
QRect WidgetBase::glideGeometry(const QRect& menu, bool allow)
{
    const QPoint anchor = m_placement == 2 ? menu.topRight() : menu.topLeft();
    const QRect target = m_planned.translated(-anchor);
    const bool column = m_placement == 1 || m_placement == 2;
    if (m_landFrom.isValid())   // отпустили после перетаскивания: едем из этой точки
    {
        if (column)
        {
            if (m_glideAnim)
                m_glideAnim->stop();
            m_shown = m_landFrom.translated(-anchor);
            m_glideTarget = {};
            m_haveShown = true;
            m_shownPlacement = m_placement;
        }
        m_landFrom = {};
    }
    const bool can = allow && column && isVisible() && m_haveShown && m_shownPlacement == m_placement && animationsEnabled();
    m_shownPlacement = m_placement;
    m_haveShown = true;
    if (!can || isBusy())
    {
        if (m_glideAnim)
            m_glideAnim->stop();
        m_glideTarget = target;
        // Растягивают: левый край стоит на месте — запоминаем, где панель на самом деле, чтобы после отпускания плавно доехать
        m_shown = isResizing() ? QRect(geometry().topLeft() - introOffset() - anchor, target.size()) : target;
        return m_planned;
    }
    bool running = m_glideAnim && m_glideAnim->state() == QAbstractAnimation::Running;
    const bool changed = target != m_glideTarget;
    if (changed || (!running && m_shown.topLeft() != target.topLeft()))
    {
        m_glideTarget = target;
        m_glideFrom = m_shown.topLeft();
        if (m_glideFrom != target.topLeft())
        {
            if (!m_glideAnim)
            {
                m_glideAnim = new QVariantAnimation(this);
                m_glideAnim->setStartValue(0.0);
                m_glideAnim->setEndValue(1.0);
                m_glideAnim->setEasingCurve(QEasingCurve::OutCubic);
                connect(m_glideAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                    m_glideT = v.toReal();
                    if (!m_glideStarting)
                        emit introStep();
                });
                connect(m_glideAnim, &QVariantAnimation::finished, this, [this] { emit introStep(); });
            }
            m_glideAnim->stop();
            // changed — соседей подвинули (200 мс); не changed — доезд после растягивания (150 мс)
            m_glideAnim->setDuration(changed ? 280 : 150);
            m_glideT = 0.0;
            m_glideStarting = true;
            m_glideAnim->start();
            m_glideStarting = false;
            running = true;
        }
        else if (m_glideAnim)
        {
            m_glideAnim->stop();
            running = false;
        }
    }
    QPoint pos = target.topLeft();
    if (running)
        pos = m_glideFrom + (target.topLeft() - m_glideFrom) * m_glideT;
    m_shown = QRect(pos, target.size());
    return m_shown.translated(anchor);
}

// Плавно гасим панель и прячем. Само меню закрывается сразу, поэтому ждать его нечего — ≤140 мс, без вспышек
void WidgetBase::fadeOutAndHide()
{
    if (!isVisible())
        return;
    if (m_fadeAnim && m_fadeAnim->state() == QAbstractAnimation::Running)
        return;
    if (!animationsEnabled() || isBusy() || m_docked)
    {
        hide();
        return;
    }
    if (!m_fadeAnim)
    {
        m_fadeAnim = new QVariantAnimation(this);
        m_fadeAnim->setStartValue(0.0);
        m_fadeAnim->setEndValue(1.0);
        connect(m_fadeAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            setWindowOpacity(m_fadeFrom * (1.0 - v.toReal()));
        });
        connect(m_fadeAnim, &QVariantAnimation::finished, this, [this] { hide(); });
    }
    m_fadeFrom = windowOpacity();
    m_fadeAnim->setDuration(std::clamp(Settings::get().animationMs, 80, 140));
    m_fadeAnim->start();
}

bool WidgetBase::isFadingOut() const
{
    return m_fadeAnim && m_fadeAnim->state() == QAbstractAnimation::Running;
}

void WidgetBase::abortFade(bool hideNow)
{
    if (!isFadingOut())
        return;
    m_fadeAnim->stop();
    if (hideNow)
        hide();
}

void WidgetBase::stopAnimations()
{
    for (QVariantAnimation* a : {m_introAnim, m_fadeAnim, m_ghostAnim, m_glideAnim, m_foldAnim, m_headAnim})
        if (a)
            a->stop();
}

// Снимок обычно выше панели — берём его верхнюю часть (верх снимка = верх панели)
void WidgetBase::updateCrop()
{
    m_backdropCrop = {};
    m_cropFor = {};
    if (m_backdrop.isNull() || isBusy())
        return;
    const qreal dpr = m_backdrop.devicePixelRatio();
    const QPoint off = m_planned.topLeft() - m_backdropOrigin;   // где панель внутри снятого участка
    const QRect src(qRound(off.x() * dpr), qRound(off.y() * dpr), qRound(width() * dpr), qRound(height() * dpr));
    if (off.x() < 0 || off.y() < 0 || !m_backdrop.rect().contains(src))
        return;   // вне снимка — рисуем без него (меню снимет новый)
    if (Settings::get().effect == Settings::Effect::Liquid)   // кромка — по краю самой панели, фон вокруг берём из снимка
        m_backdropCrop = liquidGlass(m_backdrop, m_backdropSharp, src, Theme::Radius, dpr, Theme::Light, Settings::get().glassStrength / 100.f, Settings::get().filmStrength(), Settings::get().glassFilmAll);
    else
        m_backdropCrop = m_backdrop.copy(src);
    m_cropFor = m_planned;
    m_backdropCrop.setDevicePixelRatio(dpr);
}

void WidgetBase::applyEffect()
{
    if (m_docked)
        return;   // winId() у дочернего виджета создал бы лишнее нативное окно
    LiveRim::watch(this);
    const auto effect = Settings::get().shownEffect();
    // Оттенок стекла рисуем сами (paintPanel) — Windows почти не учитывает его прозрачность
    WinShell::setAcrylic(this, effect == Settings::Effect::Acrylic, Theme::Rgba::from(Theme::PanelBg.color(), 1).color());
    if (effect == Settings::Effect::Acrylic)
        WinShell::setCornerRadius(this, Theme::Radius);
    else
        WinShell::setRoundCorners(this, false);
}

QPoint WidgetBase::introOffset() const
{
    if (m_shift == 0.0)
        return {};
    int dir = m_placement == 1 ? -1 : 1;
    if (m_placement == 3 && parentWidget() && m_planned.center().x() < parentWidget()->geometry().center().x())
        dir = -1;
    return QPoint(qRound(dir * 14 * m_shift), 0);
}

void WidgetBase::startIntro()
{
    const auto& st = Settings::get();
    if (m_introAnim)
        m_introAnim->stop();
    if (st.noMotion || st.animation == Settings::Animation::None || st.animationMs <= 0 || isBusy() || m_veiled || m_noIntro)
    {
        m_noIntro = false;
        m_intro = 1.0;
        m_shift = 0.0;
        return;
    }
    if (!m_introAnim)
    {
        m_introAnim = new QVariantAnimation(this);
        m_introAnim->setStartValue(0.0);
        m_introAnim->setEndValue(1.0);
        connect(m_introAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            const qreal t = v.toReal();
            m_intro = QEasingCurve(QEasingCurve::OutCubic).valueForProgress(t);
            QEasingCurve back(QEasingCurve::OutBack);
            back.setOvershoot(1.2);
            m_shift = 1.0 - back.valueForProgress(t);   // с перебросом уходит чуть за ноль и возвращается
            emit introStep();
        });
        connect(m_introAnim, &QVariantAnimation::finished, this, [this] {
            m_intro = 1.0;
            m_shift = 0.0;
            emit introStep();
        });
    }
    m_introAnim->setDuration(std::clamp(st.animationMs * 2, 260, 320));
    m_intro = 0.0;
    m_shift = 1.0;
    m_introAnim->start();
}

void WidgetBase::showEvent(QShowEvent* e)
{
    if (!m_docked)   // внутри меню нет своего окна: ни проявления окна, ни эффекта Windows
    {
        startIntro();
        applyEffect();
    }
    FloatingPanel::showEvent(e);
    updatePoll();
    updateFoldUi();
}

void WidgetBase::hideEvent(QHideEvent* e)
{
    endFlip();
    stopAnimations();
    m_intro = 1.0;
    m_shift = 0.0;
    m_ghost = 1.0;
    m_haveShown = false;
    if (!m_tiled)   // свернули в квадратик — раскроют, скорее всего, тут же: пересъёмка — лишняя пауза
        dropBackdrop();   // к следующему показу экран может быть другим
    m_veiled = false;
    m_headGlow = 0;
    m_headDown = false;
    m_fold = m_folded ? 1.0 : 0.0;
    m_hover = false;
    m_foldFocus = false;
    m_landFrom = {};
    if (m_poll)
        m_poll->stop();
    updateFoldUi();
    FloatingPanel::hideEvent(e);
}

void WidgetBase::resizeEvent(QResizeEvent* e)
{
    FloatingPanel::resizeEvent(e);
    updateCrop();
    updateFoldUi();
}

void WidgetBase::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!m_docked)
    {
        const int h = panelHeight();
        if (!m_bare)
            paintBackground(p, h);
        if (!m_folded)
            paintHeaderPlate(p);
        if (m_folded)
            return;   // строку рисует накладка
        if (h < height())
        {
            QPainterPath clip;
            clip.addRoundedRect(QRectF(0, 0, width(), h), Theme::Radius, Theme::Radius);
            p.setClipPath(clip);
        }
        if (m_flipping && !m_bare)
        {
            const qreal k = m_flipAnim->currentValue().toReal(), h2 = height();
            QPainterPath clip;
            clip.addRoundedRect(QRectF(rect()), Theme::Radius, Theme::Radius);
            p.setClipPath(clip, Qt::IntersectClip);
            p.setOpacity(1 - k);
            p.drawPixmap(QPointF(0, -m_flipDir * k * h2), m_flipFrom);
            p.setOpacity(k);
            p.drawPixmap(QPointF(0, m_flipDir * (1 - k) * h2), m_flipTo);
            return;
        }
    }
    paintTitle(p);
    paintContent(p);
}

void WidgetBase::paintTitle(QPainter& p) const
{
    if (!titleH())
        return;
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(13);
    f.setWeight(QFont::DemiBold);
    const QRect r(12, 4, width() - 24 - (m_docked || isDesk() ? 0 : ChevronReserve), TitleH);
    p.save();
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setFont(f);
    p.setPen(Theme::TextColor.color());
    p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(heading(), Qt::ElideRight, r.width()));
    p.restore();
}

void WidgetBase::setDocked(QWidget* host)
{
    if (host ? (m_docked && parentWidget() == host) : !m_docked)
        return;
    endFlip();
    setStack(0, 0);
    stopAnimations();
    setTiled(false);
    setVeiled(false);
    setDense(false);
    if (host && m_folded)
        setFolded(false, false);   // в меню виджет всегда развёрнут; настройка сохраняется и вернётся у края
    m_intro = 1.0;
    m_shift = 0.0;
    m_ghost = 1.0;
    m_haveShown = false;
    m_foldFocus = false;
    m_backdrop = {};
    m_backdropCrop = {};
    m_backdropTried = false;
    const bool wasVisible = isVisible();
    hide();
    if (host)
    {
        if (!m_docked)
        {
            m_owner = parentWidget();
            m_windowFlags = windowFlags();
        }
        m_docked = true;
        updateFoldUi();
        setFreeDrag(false);    // нажатия на пустом месте уходят рабочей области: там своё перетаскивание плиток
        setResizable(false);   // размер — ячейками, через рабочую область
        m_placement = 0;
        // Окном у виджета уже мог быть свой HWND (winId() для снимка фона). Внутри меню он не нужен и вреден:
        // дочернее системное окно в прозрачном меню Windows не рисует — виджет оставался пустым
        setAttribute(Qt::WA_NativeWindow, false);
        setParent(host, Qt::Widget);
        setUpdatesEnabled(true);   // Qt мог оставить перерисовку выключенной после смены родителя — виджет не рисовался
    }
    else
    {
        m_docked = false;
        setParent(m_owner, m_windowFlags);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowOpacity(1.0);   // пока тащили над плитками, был полупрозрачным
    }
    Q_UNUSED(wasVisible);   // показывать решает тот, кто размещает (рабочая область или меню)
}

void WidgetBase::contextMenuEvent(QContextMenuEvent* e)
{
    // Поля ввода внутри виджета показывают своё меню (копировать/вставить) — сюда приходит клик мимо них
    emit menuRequested(id(), e->globalPos());
    e->accept();
}
