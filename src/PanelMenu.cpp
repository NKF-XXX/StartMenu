#include "PanelMenu.h"
#include <QElapsedTimer>
#include <QCoreApplication>
#include "Flyout.h"
#include "Settings.h"
#include "Theme.h"

#include <QAction>
#include <QApplication>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QScreen>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTimer>
#include <QWidgetAction>
#include <algorithm>

#include <windows.h>

namespace
{
    constexpr int RowH = 32;        // высота пункта
    constexpr int SepH = 8;         // высота разделителя
    constexpr int PadX = 12;        // отступ текста от края пункта
    constexpr int IconPx = 16;
    constexpr int ColGap = 8;
    constexpr int MaxText = 380;

    QList<PanelMenu*>& openMenus()
    {
        static QList<PanelMenu*> list;
        return list;
    }

    QColor withAlpha(QColor c, int a)
    {
        c.setAlpha(std::clamp(a, 0, 255));
        return c;
    }

    QString plainText(QString t)
    {
        QString out;
        for (int i = 0; i < t.size(); ++i)
        {
            if (t[i] == QLatin1Char('&') && i + 1 < t.size())
                ++i; // «&&» → «&», одиночный «&» — признак горячей клавиши
            out += t[i];
        }
        return out;
    }
}

// Рисование пунктов: подложка наведения рисуется самим меню (она плавно переезжает), пункты рисуют только содержимое
// Есть ли в меню значки или переключатели: только тогда слева остаётся колонка под них
static bool hasMarks(const QMenu* menu)
{
    const QList<QAction*> rows = menu->actions();
    return std::any_of(rows.cbegin(), rows.cend(), [](const QAction* a) { return a->isCheckable() || !a->icon().isNull(); });
}

class PanelMenuStyle : public QProxyStyle
{
public:
    PanelMenuStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("fusion"))) {}

    int pixelMetric(PixelMetric m, const QStyleOption* opt, const QWidget* w) const override
    {
        switch (m)
        {
        case PM_MenuPanelWidth:
        {
            const auto* menu = qobject_cast<const PanelMenu*>(w);
            return menu && menu->look().menuStyle ? 0 : PanelMenu::Shadow;
        }
        case PM_MenuHMargin:
        case PM_MenuVMargin: return 4;
        case PM_SubMenuOverlap: return 0;
        case PM_SmallIconSize: return IconPx;
        case PM_MenuScrollerHeight: return 16;
        case PM_MenuTearoffHeight: return 0;
        case PM_MenuDesktopFrameWidth: return 0;
        default: return QProxyStyle::pixelMetric(m, opt, w);
        }
    }

    int styleHint(StyleHint h, const QStyleOption* opt, const QWidget* w, QStyleHintReturn* ret) const override
    {
        switch (h)
        {
        case SH_Menu_Mask: return 0;
        case SH_Menu_SubMenuPopupDelay: return 110;
        case SH_Menu_SloppySubMenus: return 1;
        case SH_Menu_MouseTracking: return 1;
        case SH_Menu_KeyboardSearch: return 1;
        case SH_Menu_AllowActiveAndDisabled: return 0;
        case SH_Menu_SpaceActivatesItem: return 1;
        case SH_Menu_FlashTriggeredItem: return 0;
        case SH_Menu_Scrollable: return 1;
        default: return QProxyStyle::styleHint(h, opt, w, ret);
        }
    }

    QSize sizeFromContents(ContentsType ct, const QStyleOption* opt, const QSize& cs, const QWidget* w) const override
    {
        if (ct != CT_MenuItem)
            return QProxyStyle::sizeFromContents(ct, opt, cs, w);
        const auto* mi = qstyleoption_cast<const QStyleOptionMenuItem*>(opt);
        if (!mi)
            return cs;
        if (mi->menuItemType == QStyleOptionMenuItem::Separator)
            return QSize(24, SepH);
        const QFontMetrics fm(w ? w->font() : mi->font);
        const QString t = plainText(mi->text);
        const QString left = t.section(QLatin1Char('\t'), 0, 0), right = t.section(QLatin1Char('\t'), 1);
        int width = PadX + std::min(fm.horizontalAdvance(left) + 2, MaxText);
        if (const int col = column(mi, w))
            width += col + ColGap;
        if (!right.isEmpty())
            width += 24 + fm.horizontalAdvance(right);
        width += mi->menuItemType == QStyleOptionMenuItem::SubMenu ? 32 : PadX + 4;
        return QSize(std::max(width, PanelMenu::MinWidth - 2 * pixelMetric(PM_MenuHMargin, opt, w)), RowH); // короткое меню: строки и разделители во всю ширину
    }

    void drawPrimitive(PrimitiveElement pe, const QStyleOption* opt, QPainter* p, const QWidget* w) const override
    {
        if (pe == PE_PanelMenu || pe == PE_FrameMenu)
            return; // фон и рамку рисует PanelMenu::paintEvent
        QProxyStyle::drawPrimitive(pe, opt, p, w);
    }

    void drawControl(ControlElement ce, const QStyleOption* opt, QPainter* p, const QWidget* w) const override
    {
        if (ce == CE_MenuEmptyArea)
            return;
        if (ce == CE_MenuScroller)
        {
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(Theme::SubText.color(), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF c = QRectF(opt->rect).center();
            const qreal d = (opt->state & State_DownArrow) ? 1 : -1;
            p->drawPolyline(QPolygonF({QPointF(c.x() - 4, c.y() - d * 2), QPointF(c.x(), c.y() + d * 2), QPointF(c.x() + 4, c.y() - d * 2)}));
            p->restore();
            return;
        }
        if (ce != CE_MenuItem)
        {
            QProxyStyle::drawControl(ce, opt, p, w);
            return;
        }
        const auto* mi = qstyleoption_cast<const QStyleOptionMenuItem*>(opt);
        if (!mi)
            return;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = mi->rect;
        if (mi->menuItemType == QStyleOptionMenuItem::Separator)
        {
            p->setPen(withAlpha(Theme::TextColor.color(), Theme::Light ? 34 : 38));
            const int y = r.center().y();
            p->drawLine(r.left() + 8, y, r.right() - 8, y);
            p->restore();
            return;
        }
        const bool enabled = mi->state & State_Enabled;
        const bool sel = (mi->state & State_Selected) && enabled;
        const QColor text = enabled ? Theme::TextColor.color() : withAlpha(Theme::SubText.color(), 150);
        int x = r.left() + PadX;
        const int col = column(mi, w);
        const QRect colRect(x, r.center().y() - IconPx / 2 + 1, IconPx, IconPx);
        if (mi->checkType != QStyleOptionMenuItem::NotCheckable && mi->checked)
        {
            const QPointF c = QRectF(colRect).center();
            p->setBrush(Qt::NoBrush);
            if (mi->checkType == QStyleOptionMenuItem::Exclusive)
            {
                p->setPen(Qt::NoPen);
                p->setBrush(enabled ? Theme::controlText() : text);
                p->drawEllipse(c, 3.0, 3.0);
            }
            else
            {
                p->setPen(QPen(enabled ? Theme::controlText() : text, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p->drawPolyline(QPolygonF({QPointF(c.x() - 4.5, c.y() + 0.5), QPointF(c.x() - 1.5, c.y() + 3.5), QPointF(c.x() + 4.5, c.y() - 3.5)}));
            }
        }
        else if (!mi->icon.isNull())
        {
            const qreal dpr = w ? w->devicePixelRatioF() : 1.0;
            const QPixmap pm = mi->icon.pixmap(QSize(IconPx, IconPx), dpr, enabled ? QIcon::Normal : QIcon::Disabled);
            p->setRenderHint(QPainter::SmoothPixmapTransform);
            p->drawPixmap(colRect, pm, QRectF(QPointF(0, 0), QSizeF(pm.size())));
        }
        if (col)
            x += col + ColGap;
        const bool sub = mi->menuItemType == QStyleOptionMenuItem::SubMenu;
        const int rightPad = sub ? 32 : PadX + 4;
        const QString t = plainText(mi->text);
        const QString left = t.section(QLatin1Char('\t'), 0, 0), shortcut = t.section(QLatin1Char('\t'), 1);
        int textRight = r.right() - rightPad + 1;
        p->setPen(text);
        const QFont font = w ? w->font() : mi->font;
        const QFontMetrics fm(font);
        p->setFont(font);
        if (!shortcut.isEmpty())
        {
            const int sw = fm.horizontalAdvance(shortcut);
            p->setPen(withAlpha(Theme::SubText.color(), enabled ? 255 : 150));
            p->drawText(QRect(textRight - sw, r.top(), sw, r.height()), Qt::AlignVCenter | Qt::AlignRight, shortcut);
            textRight -= sw + 24;
            p->setPen(text);
        }
        const QRect tr(x, r.top(), std::max(0, textRight - x), r.height());
        p->drawText(tr, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, fm.elidedText(left, Qt::ElideRight, tr.width()));
        if (sub)
        {
            const QPointF c(r.right() - 17, r.center().y());
            p->setPen(QPen(sel ? Theme::TextColor.color() : withAlpha(Theme::SubText.color(), enabled ? 255 : 150), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPolyline(QPolygonF({QPointF(c.x() - 1.8, c.y() - 4), QPointF(c.x() + 1.8, c.y()), QPointF(c.x() - 1.8, c.y() + 4)}));
        }
        p->restore();
    }

private:
    // Ширина колонки значка/галочки: нужна, только если в меню есть значки или стоящие галки
    static int column(const QStyleOptionMenuItem* mi, const QWidget* w)
    {
        const auto* menu = qobject_cast<const QMenu*>(w);
        const bool need = menu ? hasMarks(menu) : (mi->menuHasCheckableItems || mi->maxIconWidth > 0);
        return need ? IconPx : 0;
    }
};

// Строка-ползунок меню: подпись слева, трек, число справа (вид — как у FlyoutSlider)
class PanelMenuSlider : public QWidget
{
public:
    PanelMenuSlider(const TaskbarLook& look, const QString& label, int min, int max, int value, const std::function<void(int)>& changed,
                    const std::function<QString(int)>& format, QWidget* parent)
        : QWidget(parent), m_look(look), m_label(label), m_min(min), m_max(std::max(min + 1, max)), m_value(std::clamp(value, min, std::max(min + 1, max))),
          m_changed(changed), m_format(format)
    {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus); // стрелки двигают ползунок, когда пункт выбран с клавиатуры
        setAttribute(Qt::WA_TranslucentBackground);
        m_knob.setDuration(120);
        connect(&m_knob, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_knobV = v.toReal();
            update();
        });
        m_shown = m_value;
        m_glide.setDuration(130);
        m_glide.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_glide, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_shown = v.toReal();
            update();
        });
    }

    QSize sizeHint() const override
    {
        return QSize(labelX() + shared(&PanelMenuSlider::labelW) + 14 + 120 + 10 + shared(&PanelMenuSlider::numW) + PadX, RowH + 4);
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
        const QFontMetrics fm(font());
        p.setFont(font());
        p.setPen(text);
        p.drawText(QRect(labelX(), 0, fm.horizontalAdvance(m_label) + 2, height()), Qt::AlignLeft | Qt::AlignVCenter, m_label);
        const QRectF t = track();
        const qreal cy = height() / 2.0;
        const qreal th = m_look.style == 2 ? 3 : (m_look.style == 3 ? 6 : 4);
        const qreal rr = m_look.style == 2 ? 1 : th / 2;
        const qreal k = (m_shown - m_min) / (m_max - m_min);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, Theme::Light ? 40 : 52));
        p.drawRoundedRect(QRectF(t.left(), cy - th / 2, t.width(), th), rr, rr);
        p.setBrush(Theme::controlFill());
        if (k > 0)
            p.drawRoundedRect(QRectF(t.left(), cy - th / 2, t.width() * k, th), rr, rr);
        // Бегунок: сплошной, с кольцом цвета меню (отделяется от заливки трека); наведение и перетаскивание чуть увеличивают
        const qreal tx = t.left() + t.width() * k;
        TaskbarLook lk = m_look;
        lk.dense = 1;
        p.setPen(QPen(withAlpha(Flyout::fillColor(lk), 255), 1.5));
        p.setBrush(text);
        const qreal grow = 3.5 * m_knobV;
        if (m_look.style == 2)
            p.drawRoundedRect(QRectF(tx - 4 - grow / 2, cy - 8 - grow / 2, 8 + grow, 16 + grow), 2, 2);
        else
        {
            const qreal d = (m_look.style == 3 ? 16 : 14) + grow;
            p.drawEllipse(QPointF(tx, cy), d / 2, d / 2);
        }
        p.setPen(sub);
        p.drawText(QRect(width() - PadX - numW(), 0, numW(), height()), Qt::AlignRight | Qt::AlignVCenter, valueText(m_value));
    }
    void keyPressEvent(QKeyEvent* e) override
    {
        const int step = std::max(1, (m_max - m_min) / 10);
        switch (e->key())
        {
        case Qt::Key_Left: setValue(m_value - 1); break;
        case Qt::Key_Right: setValue(m_value + 1); break;
        case Qt::Key_PageDown: setValue(m_value - step); break;
        case Qt::Key_PageUp: setValue(m_value + step); break;
        case Qt::Key_Home: setValue(m_min); break;
        case Qt::Key_End: setValue(m_max); break;
        default: QWidget::keyPressEvent(e); return;
        }
        e->accept();
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        m_drag = true;
        setFromX(e->position().x());
        knobTo(1);
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (m_drag)
            setFromX(e->position().x());
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        m_drag = false;
        knobTo(rect().contains(e->position().toPoint()) ? 0.5 : 0);
        e->accept(); // отпускание на ползунке меню не закрывает
    }
    void wheelEvent(QWheelEvent* e) override
    {
        const int dy = e->angleDelta().y();
        if (dy != 0)
            setValue(m_value + (dy > 0 ? 1 : -1));
        e->accept();
    }
    void enterEvent(QEnterEvent*) override { knobTo(m_drag ? 1 : 0.5); }
    void leaveEvent(QEvent*) override { knobTo(m_drag ? 1 : 0); }

private:
    QString valueText(int v) const { return m_format ? m_format(v) : QString::number(v); }
    int labelW() const { return QFontMetrics(font()).horizontalAdvance(m_label); }
    // Самое большое значение среди ползунков этого меню: дорожки начинаются и кончаются на одной линии
    int shared(int (PanelMenuSlider::*width)() const) const
    {
        int w = (this->*width)();
        if (const QMenu* menu = qobject_cast<const QMenu*>(parentWidget()))
            for (const QAction* a : menu->actions())
                if (const auto* wa = qobject_cast<const QWidgetAction*>(a))
                    if (const auto* s = dynamic_cast<const PanelMenuSlider*>(wa->defaultWidget()))
                        w = std::max(w, (s->*width)());
        return w;
    }
    int numW() const
    {
        const QFontMetrics fm(font());
        int w = 0;
        for (int v = m_min; v <= m_max; ++v) // самая длинная подпись: числа и, например, «Все»
            w = std::max(w, fm.horizontalAdvance(valueText(v)));
        return w + 2;
    }
    // Подпись — вровень с текстом остальных пунктов: у меню с галочками или значками перед текстом колонка
    int labelX() const
    {
        const QMenu* menu = qobject_cast<const QMenu*>(parentWidget());
        if (menu && !qobject_cast<const PanelMenu*>(menu))
            return 34; // галочка и отступ пункта в стиле меню (StartWindow::applyStyle)
        return PadX + (menu && hasMarks(menu) ? IconPx + ColGap : 0);
    }
    QRectF track() const
    {
        const int l = labelX() + shared(&PanelMenuSlider::labelW) + 14 + 8; // + половина бегунка
        const int r = width() - PadX - shared(&PanelMenuSlider::numW) - 10 - 8;
        return QRectF(l, 0, std::max(1, r - l), height());
    }
    void setFromX(qreal x)
    {
        const QRectF t = track();
        setValue(m_min + qRound((x - t.left()) / t.width() * (m_max - m_min)));
    }
    void setValue(int v)
    {
        v = std::clamp(v, m_min, m_max);
        if (v == m_value)
            return;
        m_value = v;
        m_glide.stop();
        if (Theme::motion()) // щелчок по дорожке, колёсико, стрелки: бегунок доезжает, а не прыгает
        {
            m_glide.setStartValue(m_shown);
            m_glide.setEndValue(static_cast<qreal>(v));
            m_glide.start();
        }
        else
            m_shown = v;
        update();
        if (m_changed)
            m_changed(v);
    }
    void knobTo(qreal to)
    {
        if (!Theme::motion())
        {
            m_knobV = to;
            update();
            return;
        }
        m_knob.stop();
        m_knob.setStartValue(m_knobV);
        m_knob.setEndValue(to);
        m_knob.setEasingCurve(QEasingCurve::OutCubic);
        m_knob.start();
    }

    TaskbarLook m_look;
    QString m_label;
    int m_min, m_max, m_value;
    std::function<void(int)> m_changed;
    std::function<QString(int)> m_format;
    bool m_drag = false;
    qreal m_knobV = 0;
    QVariantAnimation m_knob, m_glide;
    qreal m_shown = 0; // где бегунок нарисован
};

QWidgetAction* PanelMenu::addSlider(const QString& label, int min, int max, int value, const std::function<void(int)>& changed,
                                    const std::function<QString(int)>& format)
{
    return addSliderTo(this, m_look, label, min, max, value, changed, format);
}

QAction* PanelMenu::execOrShot(QMenu& menu, const QPoint& globalPos)
{
    const QString file = qEnvironmentVariable("STARTMENU_SHOT_MENU");
    if (file.isEmpty())
        return menu.exec(globalPos);
    menu.ensurePolished();
    menu.resize(menu.sizeHint());
    menu.grab().save(file);
    return nullptr;
}

QWidgetAction* PanelMenu::addSliderTo(QMenu* menu, const TaskbarLook& look, const QString& label, int min, int max, int value,
                                      const std::function<void(int)>& changed, const std::function<QString(int)>& format)
{
    auto* act = new QWidgetAction(menu);
    auto* w = new PanelMenuSlider(look, label, min, max, value, changed, format, menu);
    w->setFont(menu->font());
    act->setDefaultWidget(w);
    menu->addAction(act);
    return act;
}

// ---------- чистая раскладка ----------

QPoint PanelMenu::placeRoot(const QRect& area, const QPoint& anchor, const QSize& size, int shadow, int gap)
{
    const int vw = size.width() - 2 * shadow, vh = size.height() - 2 * shadow;
    int vx = std::min(anchor.x(), area.right() + 1 - vw);
    vx = std::max(vx, area.left());
    int vy = anchor.y() - gap - vh;
    if (anchor.y() < area.top()) // панель у верхнего края: меню под ней
        vy = area.top() + gap;
    else if (vy < area.top())
        vy = area.top(); // слишком высокое для экрана: прижимаем к верху, дальше работает прокрутка QMenu
    return QPoint(vx - shadow, vy - shadow);
}

QPoint PanelMenu::placeSide(const QRect& area, int y, const QRect& bar, bool left, const QSize& size, int shadow, int gap)
{
    const int vw = size.width() - 2 * shadow, vh = size.height() - 2 * shadow;
    const int vx = left ? bar.right() + 1 + gap : bar.left() - gap - vw;
    const int vy = std::max(area.top(), std::min(y, area.bottom() + 1 - vh));
    return QPoint(vx - shadow, vy - shadow);
}

PanelMenu::Sub PanelMenu::placeSub(const QRect& area, const QRect& parentVisible, const QRect& itemRect, const QSize& size, int shadow, int vpad)
{
    constexpr int Gap = 2;
    const int vw = size.width() - 2 * shadow, vh = size.height() - 2 * shadow;
    Sub s;
    int vx = parentVisible.right() + 1 + Gap;
    if (vx + vw > area.right() + 1)
    {
        s.left = true;
        vx = parentVisible.left() - Gap - vw;
        if (vx < area.left())
        {
            // нет места ни справа, ни слева: остаёмся у края экрана и перекрываем родителя
            s.left = false;
            vx = std::max(area.left(), area.right() + 1 - vw);
        }
    }
    int vy = itemRect.top() - vpad;
    if (vy + vh > area.bottom() + 1)
    {
        vy = itemRect.bottom() + 1 + vpad - vh;
        s.up = true;
        if (vy + vh > area.bottom() + 1)
            vy = area.bottom() + 1 - vh;
    }
    if (vy < area.top())
        vy = area.top();
    s.pos = QPoint(vx - shadow, vy - shadow);
    return s;
}

QColor PanelMenu::plateColor(const TaskbarLook& lk, qreal strength)
{
    // На «жидком стекле» обычная подложка почти не видна — как и у флайаутов, берём лёгкий тон
    QColor c = Settings::get().effect == Settings::Effect::Liquid ? (Theme::Light ? QColor(0, 0, 0, 15) : QColor(255, 255, 255, 15)) : Theme::TileHover.color();
    int a = qRound(std::max(c.alpha() * lk.plateK, Theme::Light ? 30.0 : 40.0) * strength); // пункт меню читается плотнее ячейки панели
    c.setAlpha(std::clamp(a, 0, 255));
    return c;
}

// ---------- меню ----------

PanelMenu::PanelMenu(const TaskbarLook& look, QWidget* parent) : QMenu(parent), m_look(look)
{
    if (m_look.menuStyle)
    {
        m_look.glass = false;
        m_look.radius = Theme::Radius;
    }
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAutoFillBackground(false);
    setStyle(new PanelMenuStyle); // принадлежит меню: ниже
    style()->setParent(this);
    QFont f = QApplication::font();
    if (!look.textFamilies.isEmpty())
    {
        f.setFamilies(look.textFamilies);
        f.setHintingPreference(QFont::PreferNoHinting);
    }
    f.setWeight(QFont::Normal);
    f.setPixelSize(std::max(7, 13 + look.textDelta));
    setFont(f);
    setToolTipsVisible(true);

    m_showAnim.setDuration(ShowMs);
    m_showAnim.setStartValue(0.0);
    m_showAnim.setEndValue(1.0);
    connect(&m_showAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        const qreal e = TaskbarAnim::easeOutCubic(v.toReal());
        setWindowOpacity(e);
        const int off = qRound((1 - e) * Theme::Scale::PopInShift);
        if (m_root)
            move(m_final + m_toBar * off);
        else
            move(m_final + QPoint(m_flipLeft ? off : -off, 0));
    });
    m_hideAnim.setDuration(HideMs);
    m_hideAnim.setStartValue(1.0);
    m_hideAnim.setEndValue(0.0);
    connect(&m_hideAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        const qreal o = v.toReal();
        setWindowOpacity(o * m_hideAnimFrom);
        if (m_root) // уходит чуть к панели, как флайауты
            move(m_final + m_toBar * qRound((1 - o) * Theme::Scale::PopOutShift));
    });
    connect(&m_hideAnim, &QVariantAnimation::finished, this, [this] {
        m_closing = false;
        QMenu::setVisible(false);
        setWindowOpacity(1.0);
    });
    m_pressAnim.setStartValue(0.0);
    m_pressAnim.setEndValue(1.0);
    m_pressAnim.setDuration(70);
    connect(&m_pressAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_pressK = v.toReal();
        update();
    });
    m_hlAnim.setStartValue(0.0);
    m_hlAnim.setEndValue(1.0);
    connect(&m_hlAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        const qreal e = TaskbarAnim::easeOutCubic(v.toReal());
        m_hlRect = QRectF(TaskbarAnim::lerp(m_hlFrom.x(), m_hlTo.x(), e), TaskbarAnim::lerp(m_hlFrom.y(), m_hlTo.y(), e),
                          TaskbarAnim::lerp(m_hlFrom.width(), m_hlTo.width(), e), TaskbarAnim::lerp(m_hlFrom.height(), m_hlTo.height(), e));
        m_hlOp = TaskbarAnim::lerp(m_hlOpFrom, m_hlOpTo, e);
        update();
    });

    m_raiseTimer = new QTimer(this);
    m_raiseTimer->setInterval(60);
    connect(m_raiseTimer, &QTimer::timeout, this, [] { raiseOpen(); });
}

PanelMenu::~PanelMenu()
{
    openMenus().removeAll(this);
}

PanelMenu* PanelMenu::addMenu(const QString& title)
{
    auto* sub = new PanelMenu(m_look, this);
    sub->setTitle(title);
    QMenu::addMenu(sub);
    return sub;
}

PanelMenu* PanelMenu::addMenu(const QIcon& icon, const QString& title)
{
    PanelMenu* sub = addMenu(title);
    sub->menuAction()->setIcon(icon);
    return sub;
}

QSize PanelMenu::sizeHint() const
{
    QSize s = QMenu::sizeHint();
    s.setWidth(std::max(s.width(), MinWidth + 2 * edge()));
    return s;
}

QAction* PanelMenu::execAbove(const QPoint& at, const QRect& keepOut)
{
    m_keepOut = keepOut;
    m_root = true;
    m_rootPos = placeRoot(areaAt(at), at, sizeHint(), edge());
    m_toBar = QPoint(0, m_rootPos.y() + edge() < at.y() ? 1 : -1);
    if (const Settings& s = Settings::get(); s.panelSide() && keepOut.height() > keepOut.width())
    {
        m_rootPos = placeSide(areaAt(at), at.y(), keepOut, s.panelLeft(), sizeHint(), edge());
        m_toBar = s.panelOut();
    }
    return exec(m_rootPos);
}

QRect PanelMenu::areaAt(const QPoint& p) const
{
    const QScreen* scr = QGuiApplication::screenAt(p);
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1040);
    const PanelMenu* r = this;
    while (r->m_keepOut.isNull() && qobject_cast<const PanelMenu*>(r->parentWidget()))
        r = static_cast<const PanelMenu*>(r->parentWidget());
    const QRect k = r->m_keepOut;
    if (!k.isNull() && k.height() > k.width() && Settings::get().panelSide()) // панель столбиком: меню сбоку от неё
        Settings::get().panelLeft() ? a.setLeft(std::max(a.left(), k.right() + 1)) : a.setRight(std::min(a.right(), k.left() - 1));
    else if (!k.isNull() && k.top() > a.top() && k.top() <= a.bottom() && k.right() >= a.left() && k.left() <= a.right())
        a.setBottom(k.top() - 1); // панель стоит внизу: меню целиком выше неё
    else if (!k.isNull() && k.top() <= a.top() && k.bottom() + 1 >= a.top() && k.bottom() < a.center().y())
        a.setTop(k.bottom() + 1); // панель сверху: меню целиком ниже
    else if (!k.isNull() && k.bottom() < a.top() && Settings::get().panelTop())
        a.setTop(std::max(a.top(), k.bottom() + 1));
    return a;
}

QRect PanelMenu::visibleRect() const
{
    return QRect(m_final + QPoint(edge(), edge()), size() - QSize(2 * edge(), 2 * edge()));
}

void PanelMenu::place()
{
    if (m_root)
        m_final = m_rootPos;
    else if (auto* par = qobject_cast<PanelMenu*>(parentWidget()); par && par->isVisible() && par->menuAction())
    {
        const QRect item = par->actionGeometry(menuAction()).translated(par->m_final);
        const Sub s = placeSub(areaAt(item.center()), par->visibleRect(), item, size(), edge(), 4);
        m_final = s.pos;
        m_flipLeft = s.left;
    }
    else
        m_final = pos();
    move(m_final);
}

void PanelMenu::prepareSnapshot(QAction* active)
{
    m_snapshot = true;
    m_animated = false;
    resize(sizeHint());
    setActiveAction(active);
    m_hlAction = active;
    m_hlRect = active ? QRectF(actionGeometry(active)) : QRectF();
    m_hlOp = active ? 1 : 0;
}

void PanelMenu::raiseOpen()
{
    const QList<PanelMenu*>& list = openMenus();
    if (list.isEmpty())
        return;
    // Поднимаем, только если над последним меню оказалось чужое окно (панель, флайаут, TOPMOST другой программы)
    HWND prev = reinterpret_cast<HWND>(list.last()->winId());
    bool foreign = false;
    for (prev = GetWindow(prev, GW_HWNDPREV); prev; prev = GetWindow(prev, GW_HWNDPREV))
    {
        const bool ours = std::any_of(list.cbegin(), list.cend(), [prev](PanelMenu* m) { return reinterpret_cast<HWND>(m->winId()) == prev; });
        if (!ours && IsWindowVisible(prev))
        {
            foreign = true;
            break;
        }
    }
    if (!foreign)
        return;
    for (PanelMenu* m : list)
        SetWindowPos(reinterpret_cast<HWND>(m->winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// Ползунок непрозрачности меняет фон самого меню: перерисоваться должно всё, а не только его строка
QStringList PanelMenu::selfTest()
{
    struct Spy : QObject
    {
        QRegion seen;
        bool eventFilter(QObject*, QEvent* e) override
        {
            if (e->type() == QEvent::Paint)
                seen += static_cast<QPaintEvent*>(e)->region();
            return false;
        }
    } spy;
    TaskbarLook look;
    look.menuStyle = true;
    PanelMenu m(look);
    m.setAttribute(Qt::WA_DontShowOnScreen);
    m.m_snapshot = true; // экран не снимать
    m.addAction(QStringLiteral("a"));
    m.addSlider(QStringLiteral("b"), 0, 100, 50, [](int) { PanelMenu::refreshOpen(); });
    m.addAction(QStringLiteral("c"));
    m.show();
    const auto settle = [] {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 300)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    };
    settle();
    m.installEventFilter(&spy);
    for (QWidget* s : m.findChildren<QWidget*>())
        if (dynamic_cast<PanelMenuSlider*>(s))
        {
            QKeyEvent key(QEvent::KeyPress, Qt::Key_PageDown, Qt::NoModifier);
            QCoreApplication::sendEvent(s, &key);
        }
    settle();
    const bool all = QRegion(m.rect()).subtracted(spy.seen).isEmpty();
    m.close();
    return all ? QStringList() : QStringList{QStringLiteral("меню панели: ползунок непрозрачности перерисовал не всё меню")};
}

void PanelMenu::refreshOpen()
{
    for (QWidget* m : std::as_const(openMenus()))
        m->update();
}

void PanelMenu::showEvent(QShowEvent* e)
{
    QMenu::showEvent(e);
    m_closing = false;
    m_hideAnim.stop();
    place();
    if (m_look.glass && !m_snapshot)
        m_glass.grab(visibleRect()); // само меню ещё не на экране
    if (m_look.menuStyle && !m_snapshot)
    {
        m_pane.grab(visibleRect());
        MenuPane::blur(this);
    }
    if (!openMenus().contains(this))
        openMenus().append(this);
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    m_raiseTimer->start();
    if (animOn())
    {
        setWindowOpacity(0);
        m_showAnim.stop();
        m_showAnim.start();
    }
}

void PanelMenu::hideEvent(QHideEvent* e)
{
    QMenu::hideEvent(e);
    m_raiseTimer->stop();
    m_showAnim.stop();
    openMenus().removeAll(this);
    m_hlAction = nullptr;
    m_hlOp = 0;
    m_hlAnim.stop();
    m_pressAnim.stop();
    m_pressK = 0;
}

void PanelMenu::setVisible(bool visible)
{
    if (!visible)
    {
        if (m_closing)
            return;
        if (isVisible() && animOn() && windowOpacity() > 0.05)
        {
            startClose();
            return;
        }
    }
    QMenu::setVisible(visible);
}

void PanelMenu::startClose()
{
    m_closing = true;
    m_showAnim.stop();
    m_hideAnimFrom = windowOpacity();
    m_hideAnim.stop();
    m_hideAnim.start();
}

void PanelMenu::mousePressEvent(QMouseEvent* e)
{
    if (m_closing)
        return;
    // Нажатие на пункт: подложка усиливается (остаётся до конца закрытия меню — клик виден)
    if (e->button() == Qt::LeftButton && Theme::motion() && !m_snapshot)
    {
        QAction* a = actionAt(e->position().toPoint());
        if (a && a->isEnabled() && !a->isSeparator() && !a->menu())
        {
            m_pressAnim.stop();
            m_pressAnim.start();
        }
    }
    QMenu::mousePressEvent(e);
}

void PanelMenu::mouseReleaseEvent(QMouseEvent* e)
{
    if (!m_closing)
        QMenu::mouseReleaseEvent(e);
}

void PanelMenu::keyPressEvent(QKeyEvent* e)
{
    if (!m_closing)
        QMenu::keyPressEvent(e);
}

// Подсветка пункта плавно переезжает к новому пункту; пропадает плавно, когда курсор ушёл с меню
void PanelMenu::syncHighlight()
{
    QAction* a = activeAction();
    if (qobject_cast<QWidgetAction*>(a))
        a = nullptr; // строка-ползунок: подложку наведения не рисуем
    if (a == m_hlAction)
        return;
    m_hlAction = a;
    const QRectF to = a ? QRectF(actionGeometry(a)) : m_hlRect;
    const qreal toOp = a ? 1.0 : 0.0;
    if (!animOn())
    {
        m_hlRect = to;
        m_hlOp = toOp;
        return;
    }
    m_hlFrom = m_hlRect;
    m_hlOpFrom = m_hlOp;
    if (a && m_hlOp < 0.05)
        m_hlFrom = to; // подсветка появляется на месте, а не «летит» издалека
    m_hlTo = to;
    m_hlOpTo = toOp;
    m_hlAnim.stop();
    m_hlAnim.setDuration(a ? m_look.hoverUpMs : m_look.hoverDownMs);
    m_hlAnim.start();
}

void PanelMenu::paintEvent(QPaintEvent* e)
{
    syncHighlight();
    const MenuPane::BrightText bright(m_look.menuStyle);
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        TaskbarLook lk = m_look;
        lk.radius = std::min<qreal>(m_look.radius, 8);   // меню 8 → пункт 6
        lk.dense = 1; // меню целиком непрозрачное: читается на любом фоне и поверх любых окон
        if (m_look.menuStyle)
            m_pane.paint(p, rect(), visibleRect());
        else
            Flyout::paintIsland(p, QRectF(rect().adjusted(Shadow, Shadow, -Shadow, -Shadow)), lk, m_glass.face(visibleRect(), lk.radius));
        if (m_hlOp > 0.01 && !m_hlRect.isNull())
        {
            const qreal rad = std::min<qreal>(m_look.platePill ? 6 : m_look.plateRadius, 6);
            p.setPen(Qt::NoPen);
            p.setBrush(plateColor(m_look, m_hlOp * (1 + 0.8 * m_pressK)));
            p.drawRoundedRect(m_hlRect.adjusted(m_look.plateInset, 0, -m_look.plateInset, 0), rad, rad);
        }
    }
    QMenu::paintEvent(e);
}
