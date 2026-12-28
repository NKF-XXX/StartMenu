#include "Flyout.h"
#include "LiquidGlass.h"
#include "Settings.h"
#include "Shell.h"
#include "Skin.h"
#include "StartWindow.h"
#include "Theme.h"

#include <QKeyEvent>
#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QEnterEvent>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHash>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

namespace
{
    Flyout* s_current = nullptr;

    QHash<QString, qint64>& closedMap()
    {
        static QHash<QString, qint64> m;
        return m;
    }

    QColor withAlpha(QColor c, qreal a)
    {
        c.setAlphaF(std::clamp(a, 0.0, 1.0));
        return c;
    }

    QColor mixC(const QColor& a, const QColor& b, qreal t)
    {
        t = std::clamp(t, 0.0, 1.0);
        const auto m = [t](int x, int y) { return std::clamp(qRound(x + (y - x) * t), 0, 255); };
        return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()), m(a.alpha(), b.alpha()));
    }

    // Под курсором Проводник или рабочий стол: оттуда можно тащить файл
    bool overExplorer()
    {
        POINT pt;
        if (!GetCursorPos(&pt))
            return false;
        const HWND h = GetAncestor(WindowFromPoint(pt), GA_ROOT);
        wchar_t name[64] = {};
        if (!h || !GetClassNameW(h, name, 64))
            return false;
        const QString c = QString::fromWCharArray(name);
        return c == QLatin1String("CabinetWClass") || c == QLatin1String("Progman") || c == QLatin1String("WorkerW");
    }

    QColor borderOf(const TaskbarLook& lk)
    {
        QColor c = Theme::PanelBorder.color();
        if (lk.borderK != 1.0)
            c.setAlpha(std::clamp(qRound(c.alpha() * lk.borderK), 0, 255));
        return c;
    }
}

// ---------- календарь ----------

namespace FlyoutCal
{
    int firstOffset(const QDate& f, int firstDow)
    {
        return ((f.dayOfWeek() - firstDow) % 7 + 7) % 7;
    }
    int weekRows(const QDate& f, int firstDow)
    {
        return (firstOffset(f, firstDow) + static_cast<int>(f.daysInMonth()) + 6) / 7;
    }
    QDate gridStart(const QDate& f, int firstDow)
    {
        return f.addDays(-firstOffset(f, firstDow));
    }
    QDate monthStart(const QDate& d, int shift)
    {
        return QDate(d.year(), d.month(), 1).addMonths(shift);
    }
}

// ---------- значки ----------

void drawFlyoutIcon(QPainter& p, FIcon icon, const QRectF& box, const QColor& color, int bars)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(box.center());
    const qreal k = std::min(box.width(), box.height()) / 20.0;
    p.scale(k, k);
    p.translate(-10, -10);
    const QPen pen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    switch (icon)
    {
    case FIcon::Wifi:
    case FIcon::WifiOff:
    {
        const QColor dim = withAlpha(color, color.alphaF() * 0.3);
        for (int a = 3; a >= 1; --a)
        {
            p.setPen(QPen(bars >= a + 1 ? color : dim, 1.6, Qt::SolidLine, Qt::RoundCap));
            const qreal r = a * 4.2;
            p.drawArc(QRectF(10 - r, 16 - r, 2 * r, 2 * r), 45 * 16, 90 * 16);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(bars >= 1 ? color : dim);
        p.drawEllipse(QPointF(10, 16), 1.5, 1.5);
        if (icon == FIcon::WifiOff)
        {
            p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(3.5, 3.5), QPointF(16.5, 16.5));
        }
        break;
    }
    case FIcon::Bluetooth:
    {
        QPolygonF poly;
        poly << QPointF(6, 6.5) << QPointF(14, 13.5) << QPointF(10, 17.5) << QPointF(10, 2.5) << QPointF(14, 6.5) << QPointF(6, 13.5);
        p.drawPolyline(poly);
        break;
    }
    case FIcon::Airplane:
    {
        QPainterPath path;
        path.moveTo(10, 2);
        path.cubicTo(11.2, 2, 11.6, 3.5, 11.6, 5);
        path.lineTo(11.6, 8);
        path.lineTo(18, 12);
        path.lineTo(18, 13.8);
        path.lineTo(11.6, 12);
        path.lineTo(11.6, 15.6);
        path.lineTo(13.8, 17.2);
        path.lineTo(13.8, 18.4);
        path.lineTo(10, 17.4);
        path.lineTo(6.2, 18.4);
        path.lineTo(6.2, 17.2);
        path.lineTo(8.4, 15.6);
        path.lineTo(8.4, 12);
        path.lineTo(2, 13.8);
        path.lineTo(2, 12);
        path.lineTo(8.4, 8);
        path.lineTo(8.4, 5);
        path.cubicTo(8.4, 3.5, 8.8, 2, 10, 2);
        p.setBrush(withAlpha(color, color.alphaF() * 0.9));
        p.setPen(QPen(color, 0.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        break;
    }
    case FIcon::BatterySaver:
        p.drawRoundedRect(QRectF(2.5, 5.5, 13, 9), 2, 2);
        p.drawLine(QPointF(17.3, 8.5), QPointF(17.3, 11.5));
        p.drawLine(QPointF(9, 8), QPointF(9, 12));
        p.drawLine(QPointF(7, 10), QPointF(11, 10));
        break;
    case FIcon::Battery:
    {
        p.drawRoundedRect(QRectF(2.5, 5.5, 13, 9), 2, 2);
        p.drawLine(QPointF(17.3, 8.5), QPointF(17.3, 11.5));
        const qreal w = 9.4 * std::clamp(bars, 0, 4) / 4.0;
        if (w > 0)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawRoundedRect(QRectF(4.3, 7.3, w, 5.4), 0.8, 0.8);
        }
        break;
    }
    case FIcon::Bell:
    {
        QPainterPath path;
        path.moveTo(4.5, 14);
        path.cubicTo(6, 12.5, 6, 10.5, 6, 8.5);
        path.cubicTo(6, 5.5, 8, 4, 10, 4);
        path.cubicTo(12, 4, 14, 5.5, 14, 8.5);
        path.cubicTo(14, 10.5, 14, 12.5, 15.5, 14);
        path.closeSubpath();
        p.drawPath(path);
        p.drawArc(QRectF(8, 14.2, 4, 3.6), 180 * 16, 180 * 16);
        break;
    }
    case FIcon::ChevronRight:
        p.drawPolyline(QPolygonF({QPointF(7.5, 4.5), QPointF(13, 10), QPointF(7.5, 15.5)}));
        break;
    case FIcon::ChevronLeft:
        p.drawPolyline(QPolygonF({QPointF(12.5, 4.5), QPointF(7, 10), QPointF(12.5, 15.5)}));
        break;
    case FIcon::ChevronDown:
        p.drawPolyline(QPolygonF({QPointF(4.5, 7.5), QPointF(10, 13), QPointF(15.5, 7.5)}));
        break;
    case FIcon::ChevronUp:
        p.drawPolyline(QPolygonF({QPointF(4.5, 12.5), QPointF(10, 7), QPointF(15.5, 12.5)}));
        break;
    case FIcon::External:
        p.drawLine(QPointF(6, 14), QPointF(14, 6));
        p.drawPolyline(QPolygonF({QPointF(8, 6), QPointF(14, 6), QPointF(14, 12)}));
        break;
    case FIcon::Check:
        p.drawPolyline(QPolygonF({QPointF(4, 10.5), QPointF(8.2, 14.5), QPointF(16, 5.5)}));
        break;
    case FIcon::Lock:
        p.drawRoundedRect(QRectF(5, 9, 10, 8), 1.8, 1.8);
        p.drawArc(QRectF(6.8, 3, 6.4, 8), 0, 180 * 16);
        break;
    case FIcon::Ethernet:
        p.drawRoundedRect(QRectF(3.5, 3.5, 13, 7), 1.6, 1.6);
        p.drawLine(QPointF(10, 10.5), QPointF(10, 14.5));
        p.drawLine(QPointF(4.5, 14.5), QPointF(15.5, 14.5));
        p.drawLine(QPointF(4.5, 14.5), QPointF(4.5, 17));
        p.drawLine(QPointF(15.5, 14.5), QPointF(15.5, 17));
        break;
    case FIcon::Refresh:
        p.drawArc(QRectF(4, 4, 12, 12), 40 * 16, 280 * 16);
        p.drawPolyline(QPolygonF({QPointF(13.2, 2.8), QPointF(14.6, 6.2), QPointF(11, 7)}));
        break;
    case FIcon::Gear:
        p.drawEllipse(QPointF(10, 10), 3, 3);
        for (int i = 0; i < 8; ++i)
        {
            const qreal a = i * 3.14159265358979 / 4;
            p.drawLine(QPointF(10 + 5.6 * std::cos(a), 10 + 5.6 * std::sin(a)), QPointF(10 + 8 * std::cos(a), 10 + 8 * std::sin(a)));
        }
        break;
    }
    p.restore();
}

// ---------- окно ----------

Flyout::Flyout(const TaskbarLook& look, const QString& tag)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint | Qt::WindowDoesNotAcceptFocus)
    , m_look(look)
    , m_tag(tag)
{
    if (look.menuStyle) // до раскладки содержимого: поля у окна другие
    {
        m_menu = true;
        m_look.glass = false;
        m_look.radius = Theme::Radius;
    }
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_AlwaysShowToolTips);
    setMouseTracking(true);
    setWindowTitle(QStringLiteral("StartMenu Flyout"));
    m_poll.setInterval(25);
    // Подсказки плиток — тем же шрифтом и цветом, что подсказки панели (Qt берёт их вид у окошка)
    setStyleSheet(QStringLiteral("QToolTip { background: %1; color: %2; border: 1px solid %3; padding: 5px 8px; font-size: %4px; font-family: \"%5\"; }")
                      .arg(Theme::Surface::flyout().name(), Theme::textOn(Theme::Surface::flyout()).name(), Theme::PanelBorder.color().name())
                      .arg(Theme::Scale::FontSmall)
                      .arg(textFont(Theme::Scale::FontSmall).families().join(QStringLiteral("\", \""))));
    connect(&m_poll, &QTimer::timeout, this, &Flyout::pollInput);
    m_anim.setEasingCurve(QEasingCurve::Linear);
    connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_t = v.toReal();
        setWindowOpacity(TaskbarAnim::clamp01(m_t));
        place();
    });
    connect(&m_anim, &QVariantAnimation::finished, this, [this] {
        if (m_closing)
            finishClose();
    });
}

Flyout::~Flyout()
{
    if (s_current == this)
        s_current = nullptr;
    if (m_mate && !m_mate->m_held) // спутник без главного не живёт; с открытым системным окном удалит себя сам
        delete m_mate.data();
}

Flyout* Flyout::current()
{
    return s_current && !s_current->m_closing ? s_current : nullptr;
}

qint64 Flyout::closedAt(const QString& tag)
{
    return closedMap().value(tag, 0);
}

qreal Flyout::itemRadius() const
{
    return m_look.platePill ? 8 : std::min<qreal>(8, m_look.plateRadius + 2);
}

qreal Flyout::rowRadius() const
{
    return std::min<qreal>(6, itemRadius());
}

QFont Flyout::numFont(int px, bool bold) const
{
    QFont f = QGuiApplication::font();
    if (!m_look.numFamilies.isEmpty())
    {
        f.setFamilies(m_look.numFamilies);
        f.setHintingPreference(QFont::PreferNoHinting);
        f.setWeight(QFont::Normal);
    }
    f.setPixelSize(std::max(7, px + m_look.numDelta));
    f.setFeature(QFont::Tag("tnum"), 1);
    if (bold)
        f.setWeight(QFont::Weight(m_look.numWeight));
    return f;
}

QFont Flyout::textFont(int px, bool bold) const
{
    QFont f = QGuiApplication::font();
    if (!m_look.textFamilies.isEmpty())
    {
        f.setFamilies(m_look.textFamilies);
        f.setHintingPreference(QFont::PreferNoHinting);
        f.setWeight(QFont::Normal);
    }
    f.setPixelSize(std::max(7, px + m_look.textDelta));
    if (bold)
        f.setWeight(QFont::DemiBold);
    return f;
}

// На плотной заливке «жидкое стекло» (белая дымка 46/255 в светлой теме) подложек не видно — берём обычный лёгкий тон
static QColor flyoutBase(const QColor& themed)
{
    if (Settings::get().effect == Settings::Effect::Liquid)
        return Theme::Light ? QColor(0, 0, 0, 15) : QColor(255, 255, 255, 15);
    return themed;
}

QColor Flyout::groupFill()
{
    return flyoutBase(Theme::GroupBg.color());
}

QColor Flyout::plateColor(qreal hover, qreal down) const
{
    QColor c = flyoutBase(Theme::TileBg.color());
    if (hover > 0)
        c = mixC(c, Theme::TileHover.color(), hover);
    if (down > 0)
        c = mixC(c, Theme::TilePressed.color(), down);
    if (m_look.plateK != 1.0)
        c.setAlpha(std::clamp(qRound(c.alpha() * m_look.plateK), 0, 255));
    return c;
}

namespace
{
    // Текстовая кнопка подсказки: главная — цветом текста, вторая — тише; наведение — подложка строки
    class HintButton : public FlyoutItem
    {
    public:
        HintButton(Flyout* owner, const QString& text, bool strong) : FlyoutItem(owner), m_text(text), m_strong(strong)
        {
            resize(QFontMetrics(owner->textFont(Theme::Scale::FontSmall, strong)).horizontalAdvance(text) + 16, Theme::Scale::HitMin);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            if (hotK() > 0.01 || pressK() > 0.01)
            {
                p.setPen(Qt::NoPen);
                p.setOpacity(qMax(hotK(), pressK()));
                p.setBrush(owner()->plateColor(1, pressK()));
                p.drawRoundedRect(rect(), owner()->rowRadius(), owner()->rowRadius());
                p.setOpacity(1);
            }
            p.setFont(owner()->textFont(Theme::Scale::FontSmall, m_strong));
            p.setPen(m_strong ? Theme::TextColor.color() : Theme::metaText());
            p.drawText(rect(), Qt::AlignCenter, m_text);
        }

    private:
        QString m_text;
        bool m_strong;
    };
}

HintFlyout::HintFlyout(const TaskbarLook& look, const QString& title, const QString& text, const QString& later, const QString& ok)
    : Flyout(look, QStringLiteral("hint")), m_title(title), m_text(text)
{
    const int th = QFontMetrics(textFont(Theme::Scale::FontSmall)).boundingRect(QRect(0, 0, InnerW, 1000), Qt::TextWordWrap, m_text).height();
    const int y = 22 + th + 8;
    setInnerSize(QSize(InnerW, y + Theme::Scale::HitMin - 4));
    auto* b2 = new HintButton(this, ok, true);
    auto* b1 = new HintButton(this, later, false);
    const QPoint o = innerOrigin();
    b2->move(o.x() + InnerW - b2->width() + 6, o.y() + y);
    b1->move(b2->x() - b1->width() - 2, o.y() + y);
    for (HintButton* b : {b1, b2})
        connect(b, &FlyoutItem::clicked, this, [this] { closeAnimated(); });
}

void HintFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);
    const QPoint o = innerOrigin();
    p.setFont(textFont(Theme::Scale::FontBody, true));
    p.setPen(Theme::TextColor.color());
    p.drawText(QRect(o.x(), o.y(), InnerW, 18), Qt::AlignLeft | Qt::AlignVCenter, m_title);
    p.setFont(textFont(Theme::Scale::FontSmall));
    p.setPen(Theme::SubText.color());
    p.drawText(QRect(o.x(), o.y() + 22, InnerW, height()), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_text);
}

QColor Flyout::toned(const QColor& base)
{
    const int mx = std::max({base.red(), base.green(), base.blue()}), mn = std::min({base.red(), base.green(), base.blue()});
    if (mx - mn > 12 || (Theme::Light ? mn < 210 : mx > 60)) // свой цвет или средний тон — как выбрал человек
        return base;
    QColor c = Theme::Surface::flyout();
    c.setAlpha(base.alpha());
    return c;
}

QColor Flyout::fillColor(const TaskbarLook& lk)
{
    QColor fill = toned(Theme::PanelBg.color());
    if (lk.fillK != 1.0 || lk.dense > 0)
    {
        qreal a = fill.alphaF() * lk.fillK;
        a += (1 - a) * lk.dense;
        fill.setAlphaF(std::clamp(a, 0.0, 1.0));
    }
    fill.setAlpha(std::max(fill.alpha(), Theme::Light ? MinFillLight : MinFillDark));
    return fill;
}

void Flyout::paintIsland(QPainter& p, const QRectF& r, const TaskbarLook& lk, const QImage& glass)
{
    p.setRenderHint(QPainter::Antialiasing);
    const qreal rad = lk.radius;
    const QColor fill = fillColor(lk);
    if (lk.shadow == 1)
    {
        p.save();
        QPainterPath outside;
        outside.addRect(r.adjusted(-6, -6, 6, 6));
        outside.addRoundedRect(r, rad, rad);
        p.setClipPath(outside);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, lk.shadowA / 2));
        p.drawRoundedRect(r.adjusted(-1.5, 0, 1.5, 3), rad + 1.5, rad + 1.5);
        p.setBrush(QColor(0, 0, 0, lk.shadowA));
        p.drawRoundedRect(r.adjusted(-0.5, 0, 0.5, 1.5), rad + 0.5, rad + 0.5);
        p.restore();
    }
    else if (lk.shadow == 2)
    {
        p.setPen(QPen(QColor(0, 0, 0, lk.shadowA), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(-0.5, -0.5, 0.5, 0.5), rad + 0.5, rad + 0.5);
    }
    p.setPen(Qt::NoPen);
    if (lk.glass && !glass.isNull())
        return GlassPane::paint(p, r, rad, glass);
    p.setBrush(fill);
    p.drawRoundedRect(r, rad, rad);
    if (lk.glass)
        return Skin::paintGlassCoat(p, r, rad);
    // Бликов и градиентных свечений у панели нет: они просвечивали бы фон и мешали читать текст
    p.setPen(QPen(borderOf(lk), lk.borderW));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), rad - 0.5, rad - 0.5);
}

void Flyout::setMenuStyle()
{
    if (m_menu)
        return;
    const QSize inner = size() - QSize(2 * Shadow, 2 * Shadow);
    m_menu = m_look.menuStyle = true;
    m_look.glass = false; // подложку рисует menuBack
    m_look.radius = Theme::Radius;
    resize(inner);
}

void Flyout::dragPress(const QMouseEvent* e)
{
    m_dragging = false;
    m_dragFrom = m_menu && e->button() == Qt::LeftButton ? e->globalPosition().toPoint() : QPoint();
    m_dragAt = pos();
}

bool Flyout::dragMove(const QMouseEvent* e)
{
    if (m_dragFrom.isNull() || !e->buttons().testFlag(Qt::LeftButton))
        return false;
    const QPoint by = e->globalPosition().toPoint() - m_dragFrom;
    if (!m_dragging && by.manhattanLength() < 6)
        return false;
    m_dragging = true;
    moveTo(m_dragAt + by);
    update();
    return true;
}

bool Flyout::dragRelease()
{
    m_dragFrom = QPoint();
    return std::exchange(m_dragging, false);
}

bool Flyout::event(QEvent* e)
{
    // Через UpdateRequest рисуются и дочерние кнопки; первый кадр приходит мимо него, поэтому после показа просим ещё один
    if (m_menu && e->type() == QEvent::Show)
        QTimer::singleShot(0, this, [this] { update(); });
    const MenuPane::BrightText bright(m_menu && (e->type() == QEvent::Paint || e->type() == QEvent::UpdateRequest));
    return QWidget::event(e);
}

void Flyout::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    if (m_menu)
    {
        return m_pane.paint(p, rect(), QRect(pos() - slide(), size()));
    }
    if (Theme::Light && m_look.shadow != 1)
    {
        // В светлой теме остров почти сливается с обоями: лёгкая тень (в пределах поля Shadow) отрывает его
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const QRectF r(islandRect());
        for (int i = Shadow; i >= 1; --i)
        {
            p.setBrush(QColor(0, 0, 0, 3));
            p.drawRoundedRect(r.adjusted(-i, -i + 2, i, i + 2), m_look.radius + i, m_look.radius + i);
        }
    }
    paintIsland(p, QRectF(islandRect()), m_look, glassFace());
}

void Flyout::grabGlass()
{
    m_glass = {};
    if (m_menu)
        m_pane.grab(geometry());
    if (m_look.glass)
        m_glass.grab(islandRect().translated(pos()), 360); // открытое окно может вырасти вверх
}

const QImage& Flyout::glassFace()
{
    // Пока окно выезжает, фон в нём не едет: пластина считается для места, куда оно придёт
    return m_glass.face(islandRect().translated(pos() - slide()), m_look.radius);
}

void Flyout::setInnerSize(const QSize& inner)
{
    const int extra = 2 * (edge() + Pad);
    resize(inner.width() + extra, inner.height() + extra);
    if (isVisible())
        place();
}

QPoint Flyout::freePos(const QPoint& cursor, const QSize& size, int reserve, const QRect& screen)
{
    constexpr int Edge = 8;
    const QRect a = screen.adjusted(Edge - Shadow, Edge - Shadow, Shadow - Edge, Shadow - Edge);
    const int x = std::min(cursor.x() + 2 - Shadow, a.right() + 1 - size.width());
    const int y = std::min(cursor.y() + 2 - Shadow, a.bottom() + 1 - std::max(size.height(), reserve));
    return {std::max(x, a.left()), std::max(y, a.top())};
}

QPoint Flyout::besidePos(const QRect& host, const QSize& size, const QRect& screen)
{
    constexpr int Edge = 8;
    int x = host.left() - Side - (size.width() - Shadow);
    if (x + Shadow < screen.left() + Edge) // слева нет места — справа
        x = host.right() + 1 + Side - Shadow;
    const int y = host.bottom() + 1 + Shadow - size.height();
    return {x, std::max(y, screen.top() + Edge - Shadow)};
}

bool Flyout::opensDown(const QRect& anchor, int height, const QScreen* scr)
{
    if (!scr)
        return false;
    constexpr int Near = 64; // дальше от края — это не панель: прежнее правило, прижимаем к верху
    const QRect g = scr->geometry();
    return anchor.top() - Gap - height < g.top() && anchor.top() - g.top() < Near;
}

// Панель столбиком: окошко встаёт сбоку от неё. Далеко от её края — это не панель, прежнее правило
bool Flyout::opensAside(const QRect& anchor, const QScreen* scr)
{
    constexpr int Near = 80;
    const Settings& s = Settings::get();
    if (!scr || !s.panelSide())
        return false;
    const QRect g = scr->geometry();
    return s.panelLeft() ? anchor.left() - g.left() < Near : g.right() - anchor.right() < Near;
}

QPoint Flyout::asidePos(const QRect& anchor, const QSize& size, const QRect& screen, int gap)
{
    constexpr int Edge = 8;
    const int y = std::max(screen.top() + Edge, std::min(anchor.center().y() - size.height() / 2, screen.bottom() + 1 - Edge - size.height()));
    return {Settings::get().panelLeft() ? anchor.right() + 1 + gap : anchor.left() - gap - size.width(), y};
}

QPoint Flyout::slide() const
{
    return m_out * qRound((1 - TaskbarAnim::easeOutCubic(m_t)) * (m_closing ? Theme::Scale::PopOutShift : Theme::Scale::PopInShift)); // без перелёта в любом виде панели
}

int Flyout::roomFor(const QRect& anchor, const QScreen* scr)
{
    const QRect av = scr->availableGeometry();
    if (opensAside(anchor, scr))
        return av.height() - 2 * 8;
    return Settings::get().panelTop() ? av.bottom() - anchor.bottom() - Gap - 8 : anchor.top() - av.top() - Gap - 8;
}

void Flyout::place()
{
    if (m_host)
    {
        const QRect island(m_host->pos() + m_host->islandRect().topLeft(), m_host->islandRect().size());
        const QScreen* scr = QGuiApplication::screenAt(island.center());
        if (!scr)
            scr = QGuiApplication::primaryScreen();
        const int pad = Shadow - edge(); // besidePos считает окно с полем под тень
        QPoint at = besidePos(island, size() + QSize(2 * pad, 2 * pad), scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080)) + QPoint(pad, pad);
        at.ry() += qRound((1 - TaskbarAnim::easeOutCubic(m_t)) * (m_closing ? Theme::Scale::PopOutShift : Theme::Scale::PopInShift));
        if (pos() != at)
            move(at);
        return;
    }
    if (m_anchor.isNull() && !m_moved)
        return;
    const QScreen* scr = QGuiApplication::screenAt(m_moved ? QRect(m_movedTo, size()).center() : m_anchor.center());
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    const QRect g = scr ? scr->geometry() : QRect(0, 0, 1920, 1080);
    // Qt может не знать, что панель заняла место у края: у края экрана спрашиваем меню
    const QRect av = !scr ? g : m_free || m_moved || m_menu ? StartWindow::menuArea(scr) : scr->availableGeometry();
    const QSize sz = size();
    const int Shadow = edge(); // дальше всё считается от настоящего поля окна
    constexpr int Edge = 8;
    int x = m_anchor.center().x() - sz.width() / 2;
    x = std::clamp(x, g.left() + Edge - Shadow, std::max(g.left() + Edge - Shadow, g.right() + 1 - Edge + Shadow - sz.width()));
    const bool down = !m_free && !m_moved && opensDown(m_anchor, sz.height() - 2 * Shadow, scr);
    int y = down ? m_anchor.bottom() + 1 + Gap - Shadow : m_anchor.top() - Gap - (sz.height() - Shadow);
    if (m_free || m_moved)
    {
        const QPoint at = m_moved ? freePos(m_movedTo + QPoint(Shadow - 2, Shadow - 2), sz, 0, av) : freePos(m_anchor.topLeft(), sz, m_reserve, av);
        x = at.x();
        y = at.y();
        if (m_menu) // поля нет: угол окна — это угол самого окошка
        {
            const QPoint want = m_moved ? m_movedTo : m_anchor.topLeft();
            const QRect in = av.adjusted(Edge, Edge, -Edge, -Edge);
            x = std::max(in.left(), std::min(want.x(), in.right() + 1 - sz.width()));
            y = std::max(in.top(), std::min(want.y(), in.bottom() + 1 - sz.height()));
        }
    }
    y = std::max(y, (down ? g.top() : av.top()) + Edge - Shadow);
    m_down = down;
    m_out = QPoint(0, down ? -1 : 1);
    if (!m_free && !m_moved && opensAside(m_anchor, scr))
    {
        const QPoint at = asidePos(m_anchor, sz - QSize(2 * Shadow, 2 * Shadow), av, Gap) - QPoint(Shadow, Shadow);
        x = at.x();
        y = at.y();
        m_down = false;
        m_out = Settings::get().panelOut();
    }
    const QPoint to = QPoint(x, y) + slide();
    if (pos() != to)
        move(to);
    if (m_mate)
        m_mate->place();
}

void Flyout::applyBlur()
{
    const HWND h = reinterpret_cast<HWND>(internalWinId());
    if (!h)
        return;
    if (m_menu) // как окна виджетов рядом с меню
    {
        MenuPane::blur(this);
        return;
    }
    const bool glass = Settings::get().effect != Settings::Effect::None;
    const qreal dpr = devicePixelRatioF();
    const QRect r = islandRect();
    const int d = 2 * qRound(m_look.radius * dpr);
    HRGN rgn = glass ? CreateRoundRectRgn(qRound(r.left() * dpr) + 1, qRound(r.top() * dpr) + 1, qRound((r.right() + 1) * dpr), qRound((r.bottom() + 1) * dpr), d, d) : nullptr;
    DWM_BLURBEHIND bb = {};
    bb.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
    bb.fEnable = glass ? TRUE : FALSE;
    bb.hRgnBlur = rgn;
    DwmEnableBlurBehindWindow(h, &bb);
    if (rgn)
        DeleteObject(rgn);
}

void Flyout::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (const HWND h = reinterpret_cast<HWND>(internalWinId()))
    {
        SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    applyBlur();
}

void Flyout::keyPressEvent(QKeyEvent* e)
{
    if (e->key() != Qt::Key_Escape)
        QWidget::keyPressEvent(e);
    else if (!e->isAutoRepeat())
        (m_host ? m_host.data() : this)->escape();
}

void Flyout::escape()
{
    m_wasEsc = true; // это нажатие отработано: опрос не должен снять им второй слой
    if (Flyout* mate = companion())
    {
        if (!mate->stepBack())
            mate->closeAnimated();
        return;
    }
    if (!stepBack())
        closeAnimated();
}

Flyout* Flyout::companion() const
{
    return m_mate && !m_mate->m_closing ? m_mate.data() : nullptr;
}

void Flyout::attach(Flyout* host)
{
    if (Flyout* old = host->m_mate; old && old != this)
    {
        old->m_closing = true;
        old->finishClose();
    }
    m_host = host;
    host->m_mate = this;
}

bool Flyout::foreground() const
{
    return internalWinId() && GetForegroundWindow() == reinterpret_cast<HWND>(internalWinId());
}

void Flyout::grabFocus(QWidget* w)
{
    if (!isVisible()) // самопроверка: у человека фокус не забираем
        return;
    const HWND h = reinterpret_cast<HWND>(winId());
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~WS_EX_NOACTIVATE);
    SetForegroundWindow(h);
    SetFocus(h);
    w->setFocus(Qt::MouseFocusReason);
}

void Flyout::hold(bool on)
{
    m_held = on;
    Flyout* root = m_host ? m_host.data() : this;
    if (root != this)
        root->m_held = on;
    if (on)
        return;
    // Системное окно закрылось: его щелчки и Esc к паре не относятся
    root->m_wasDown = true;
    root->m_wasEsc = true;
    root->m_fg = reinterpret_cast<quintptr>(GetForegroundWindow());
    // пока было открыто, окна пары успели закрыть — теперь их можно удалить
    if (root->m_done)
        root->deleteLater();
    if (root != this && m_done)
        deleteLater();
}

void Flyout::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    applyBlur();
}

void Flyout::popup(const QRect& anchor)
{
    if (s_current && s_current != this)
    {
        Flyout* old = s_current;
        s_current = nullptr;
        old->m_closing = true;
        old->finishClose();
    }
    s_current = this;
    m_anchor = anchor;
    m_moved = false;
    m_t = 0;
    setWindowOpacity(0);
    place();
    grabGlass();
    show();
    m_wasDown = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
    m_wasEsc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    m_fg = reinterpret_cast<quintptr>(GetForegroundWindow());
    m_poll.start();
    appear();
}

void Flyout::popupBeside(Flyout* host)
{
    attach(host);
    m_t = 0;
    setWindowOpacity(0);
    place();
    grabGlass();
    show();
    appear();
}

void Flyout::appear()
{
    m_anim.stop();
    if (!Theme::motion())
    {
        m_t = 1;
        setWindowOpacity(1);
        place();
        return;
    }
    m_anim.setDuration(Theme::Scale::PopInMs);
    m_anim.setStartValue(0.0);
    m_anim.setEndValue(1.0);
    m_anim.start();
}

void Flyout::popupAt(const QPoint& cursor)
{
    m_free = true;
    popup(QRect(cursor, QSize(1, 1)));
}

void Flyout::moveTo(const QPoint& topLeft)
{
    m_moved = true;
    m_movedTo = topLeft;
    place();
}

void Flyout::reanchor(const QRect& anchor)
{
    m_anchor = anchor;
    place();
}

void Flyout::closeAnimated()
{
    if (m_closing)
        return;
    m_closing = true;
    if (s_current == this)
        s_current = nullptr;
    if (m_mate)
        m_mate->closeAnimated();
    if (m_host && !m_host->m_closing && foreground()) // клавиатура остаётся в паре, иначе главное сочло бы это уходом
        m_host->grabFocus(m_host);
    m_poll.stop();
    m_anim.stop();
    if (const HWND h = reinterpret_cast<HWND>(internalWinId()))
        SetPropW(h, L"StartMenu.Closing", reinterpret_cast<HANDLE>(1)); // меню снимает фон: гаснущее окошко можно убрать сразу
    if (!Theme::motion())
    {
        finishClose();
        return;
    }
    m_anim.setDuration(Theme::Scale::PopOutMs);
    m_anim.setStartValue(m_t);
    m_anim.setEndValue(0.0);
    m_anim.start();
}

void Flyout::finishClose()
{
    if (m_done)
        return;
    m_done = true;
    m_poll.stop();
    m_anim.stop();
    hide();
    if (m_mate)
    {
        m_mate->m_closing = true;
        m_mate->finishClose();
    }
    closedMap()[m_tag] = QDateTime::currentMSecsSinceEpoch();
    emit closed();
    if (!m_held) // открыто системное окно этого окошка — удалим, когда оно закроется
        deleteLater();
}

bool Flyout::overPair(const QPoint& global) const
{
    const auto over = [&global](const Flyout* f) { return f && QRect(f->mapToGlobal(f->islandRect().topLeft()), f->islandRect().size()).contains(global); };
    return over(this) || over(companion()) || m_trigger.contains(global); // по самой кнопке-триггеру решает панель задач: закрыть или переключить
}

void Flyout::awaitGuest(quintptr hwnd)
{
    DWORD pid = 0;
    if (hwnd)
        GetWindowThreadProcessId(reinterpret_cast<HWND>(hwnd), &pid);
    m_guest.start(pid, QDateTime::currentMSecsSinceEpoch());
}

void Flyout::pollInput()
{
    if (m_closing)
        return;
    const bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    // Младший бит — «нажимали с прошлого опроса»: быстрый щелчок успевает пройти между двумя опросами
    const int keys = GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON);
    const bool down = (keys & 0x8000) != 0;
    const bool pressed = (down && !m_wasDown) || (!down && !m_wasDown && (keys & 1));
    // Открыто контекстное меню (например, у микшера) или системное окно: клики и Esc относятся к нему
    if (QApplication::activePopupWidget() || m_held)
    {
        m_wasDown = down;
        m_wasEsc = true; // Esc, закрывший меню, окошко не закрывает
        return;
    }
    const Flyout* mate = companion();
    if (m_dragWait) // нажали в Проводнике: может, тащат файл в окошко — решаем, когда отпустят
    {
        m_wasDown = down;
        if (down)
            return;
        m_dragWait = false;
        if (!overPair(QCursor::pos()))
            closeAnimated();
        else
            m_fg = reinterpret_cast<quintptr>(GetForegroundWindow());
        return;
    }
    // Клавиатура у пары — Esc придёт нажатием клавиши; снять им два слоя разом нельзя
    if (esc && !m_wasEsc && m_guest.on) // Esc закрыл меню программы; окошко — следующим
    {
        m_guest = {};
        m_fg = reinterpret_cast<quintptr>(GetForegroundWindow());
    }
    else if (esc && !m_wasEsc && !(mate && (foreground() || mate->foreground())))
    {
        escape();
        if (m_closing)
            return;
    }
    m_wasEsc = esc;
    if (pressed && m_guest.on && !overPair(QCursor::pos()))
    {
        POINT at = {};
        GetCursorPos(&at);
        DWORD pid = 0;
        wchar_t cls[16] = {};
        if (const HWND w = WindowFromPoint(at))
        {
            GetWindowThreadProcessId(w, &pid);
            GetClassNameW(w, cls, 16);
        }
        if (m_guest.owns(pid) || wcscmp(cls, L"#32768") == 0) // выбирают в меню программы
        {
            m_guest.chosen();
            m_wasDown = down;
            return;
        }
        m_guest = {};
    }
    if (pressed && !overPair(QCursor::pos()))
    {
        if (down && mate && mate->wantsDrop() && overExplorer())
            m_dragWait = true;
        else
        {
            closeAnimated();
            return;
        }
    }
    m_wasDown = down;
    if (m_dragWait)
        return;
    // Активное окно сменилось на чужое — как потеря фокуса (мы сами фокус не берём)
    const HWND fg = GetForegroundWindow();
    if (fg && reinterpret_cast<quintptr>(fg) != m_fg)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        // Своё обычное окно (каталог элементов, настройки) — тоже уход из окошка; панель и само окошко — нет
        const QWidget* own = pid == GetCurrentProcessId() ? QWidget::find(reinterpret_cast<WId>(fg)) : nullptr;
        const bool ordinary = own && own != this && own != mate && (own->windowFlags() & (Qt::WindowCloseButtonHint | Qt::WindowTitleHint));
        if (pid != GetCurrentProcessId() && m_guest.front_(reinterpret_cast<quintptr>(fg), pid, QDateTime::currentMSecsSinceEpoch()))
        {
            m_fg = reinterpret_cast<quintptr>(fg);
            return;
        }
        if (pid != GetCurrentProcessId() || ordinary)
        {
            closeAnimated();
            return;
        }
        m_fg = reinterpret_cast<quintptr>(fg);
    }
}

// ---------- элементы ----------

namespace
{
    // Движение значения к цели за заданное время (линейно), показывается через ease-out
    qreal approach(qreal v, qreal target, qreal dtMs, qreal upMs, qreal downMs)
    {
        const qreal ms = std::max(1.0, target > v ? upMs : downMs);
        const qreal d = dtMs / ms;
        return target > v ? std::min(target, v + d) : std::max(target, v - d);
    }
    qreal easeOut(qreal v)
    {
        v = std::clamp(v, 0.0, 1.0);
        return 1 - (1 - v) * (1 - v);
    }
}

FlyoutItem::FlyoutItem(Flyout* owner)
    : QWidget(owner)
    , m_owner(owner)
{
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    m_tick.setInterval(15);
    connect(&m_tick, &QTimer::timeout, this, &FlyoutItem::tick);
}

qreal FlyoutItem::hotK() const { return easeOut(m_hotV); }
qreal FlyoutItem::pressK() const { return easeOut(m_pressV); }
qreal FlyoutItem::onK() const { return easeOut(m_onV); }

void FlyoutItem::setOnTarget(bool on)
{
    m_onT = on;
    if (!Theme::motion() || !isVisible())
        m_onV = on ? 1 : 0;
    else
        kick();
}

void FlyoutItem::kick()
{
    if (!Theme::motion())
    {
        m_hotV = m_hot ? 1 : 0;
        m_pressV = m_down ? 1 : 0;
        m_onV = m_onT ? 1 : 0;
        m_flashV = 0;
        update();
        return;
    }
    if (!m_tick.isActive())
    {
        m_clock.restart();
        m_tick.start();
    }
}

void FlyoutItem::tick()
{
    const qreal dt = std::clamp<qreal>(m_clock.restart(), 1, 50);
    m_hotV = approach(m_hotV, m_hot ? 1 : 0, dt, 120, 120);
    m_pressV = approach(m_pressV, m_down ? 1 : 0, dt, 70, 160);
    m_onV = approach(m_onV, m_onT ? 1 : 0, dt, 150, 150);
    m_flashV = std::max(0.0, m_flashV - dt / 180);
    update();
    if (m_hotV == (m_hot ? 1 : 0) && m_pressV == (m_down ? 1 : 0) && m_onV == (m_onT ? 1 : 0) && m_flashV <= 0)
        m_tick.stop();
}

void FlyoutItem::enterEvent(QEnterEvent*)
{
    m_hot = true;
    kick();
    update();
}

void FlyoutItem::leaveEvent(QEvent*)
{
    m_hot = false;
    m_down = false;
    kick();
    update();
}

void FlyoutItem::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
    {
        m_down = true;
        kick();
        update();
    }
}

void FlyoutItem::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || !m_down)
        return;
    m_down = false;
    const bool hit = rect().contains(e->position().toPoint()) && hitClick(e->position().toPoint());
    if (hit && Theme::motion())
        m_flashV = 1;
    kick();
    update();
    if (hit)
        emit clicked();
}

FlyoutTile::FlyoutTile(Flyout* owner, FIcon icon)
    : FlyoutItem(owner)
    , m_icon(icon)
{
}

void FlyoutTile::setChevron(FIcon icon, bool show)
{
    m_chevIcon = icon;
    m_chevron = show;
    update();
}

void FlyoutTile::mouseMoveEvent(QMouseEvent* e)
{
    const bool on = m_chevron && chevronRect().contains(e->position().toPoint());
    if (on != m_chevHot)
    {
        m_chevHot = on;
        update();
    }
}

void FlyoutTile::mouseReleaseEvent(QMouseEvent* e)
{
    const bool chev = m_chevron && down() && e->button() == Qt::LeftButton && chevronRect().contains(e->position().toPoint());
    FlyoutItem::mouseReleaseEvent(e);
    if (chev)
        emit chevronClicked();
}

void FlyoutTile::paintEvent(QPaintEvent*)
{
    const Flyout* f = owner();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    if (m_dim)
        p.setOpacity(0.55);
    const qreal hk = hotK(), pk = pressK(), ok = onK();
    if (Theme::motion() && pk > 0)
    {
        const qreal sc = 1 - 0.04 * pk;   // нажатая плитка чуть сжимается
        p.translate(width() / 2.0, height() / 2.0);
        p.scale(sc, sc);
        p.translate(-width() / 2.0, -height() / 2.0);
    }
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal rad = f->itemRadius();
    const QColor on = Theme::onControl();
    const QColor fg = mixC(Theme::TextColor.color(), on, ok);
    const QColor sub = mixC(Theme::SubText.color(), withAlpha(on, 0.78), ok);
    const QColor offFill = f->plateColor(hk, pk);
    QColor fill = ok > 0 ? mixC(offFill, Theme::controlFill(), ok) : offFill;
    if (ok > 0)
        fill = mixC(fill, on, ok * (0.06 * hk + 0.14 * pk));   // включённая тускнеет при наведении и нажатии
    p.setPen(ok < 1 ? QPen(withAlpha(Theme::PanelBorder.color(), Theme::PanelBorder.color().alphaF() * 1.4 * (1 - ok)), 1) : QPen(Qt::NoPen));
    p.setBrush(fill);
    p.drawRoundedRect(r, rad, rad);
    if (flashK() > 0)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(mixC(Theme::TextColor.color(), on, ok), 0.10 * flashK()));
        p.drawRoundedRect(r, rad, rad);
    }
    if (m_chevron && (m_chevHot || down()))
    {
        QPainterPath clip;
        clip.addRoundedRect(r, rad, rad);
        p.save();
        p.setClipPath(clip);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(fg, 0.12));
        p.drawRect(chevronRect());
        p.restore();
    }
    if (m_hl)
    {
        p.setPen(QPen(withAlpha(Theme::TextColor.color(), 0.3), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(-0.5, -0.5, 0.5, 0.5), rad + 0.5, rad + 0.5);
    }
    drawFlyoutIcon(p, m_icon, QRectF(12, (height() - 20) / 2.0, 20, 20), fg);
    const int tx = 40;
    const int right = m_chevron ? width() - 34 - 4 : width() - 12;
    const QFont tf = f->textFont(13, true), sf = f->textFont(12);
    const QFontMetrics tm(tf), sm(sf);
    const int th = tm.height(), sh = m_sub.isEmpty() ? 0 : sm.height();
    const int top = (height() - th - sh) / 2;
    p.setFont(tf);
    p.setPen(fg);
    p.drawText(QRect(tx, top, right - tx, th), Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(m_title, Qt::ElideRight, right - tx));
    if (!m_sub.isEmpty())
    {
        p.setFont(sf);
        p.setPen(sub);
        p.drawText(QRect(tx, top + th, right - tx, sh), Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(m_sub, Qt::ElideRight, right - tx));
    }
    if (m_link) // в углу над названием: текст в узкой плитке не укорачивается
        drawFlyoutIcon(p, FIcon::External, QRectF(width() - 17, 3, 12, 12), sub);
    if (m_chevron)
    {
        p.setPen(QPen(withAlpha(fg, 0.2), 1));
        p.drawLine(QPointF(width() - 34.5, 12), QPointF(width() - 34.5, height() - 12));
        drawFlyoutIcon(p, m_chevIcon, QRectF(width() - 34 + 9, (height() - 16) / 2.0, 16, 16), fg);
    }
}

FlyoutSlider::FlyoutSlider(Flyout* owner, bool fixedIcon)
    : QWidget(owner)
    , m_owner(owner)
    , m_fixed(fixedIcon)
{
    setMouseTracking(true);
    m_tick.setInterval(15);
    connect(&m_tick, &QTimer::timeout, this, &FlyoutSlider::tick);
}

void FlyoutSlider::kick()
{
    if (!Theme::motion())
    {
        m_shown = m_value;
        m_knobV = m_drag ? 1 : (m_hover ? 0.5 : 0);
        update();
        return;
    }
    if (!m_tick.isActive())
    {
        m_clock.restart();
        m_tick.start();
    }
}

void FlyoutSlider::tick()
{
    const qreal dt = std::clamp<qreal>(m_clock.restart(), 1, 50);
    const qreal kt = m_drag ? 1 : (m_hover ? 0.5 : 0);
    m_knobV = approach(m_knobV, kt, dt, 120, 120);
    m_shown = approach(m_shown / 100.0, m_value / 100.0, dt, 120, 120) * 100.0;   // весь трек — за ≈120 мс
    if (std::abs(m_shown - m_value) < 0.05)
        m_shown = m_value;
    update();
    if (m_knobV == kt && m_shown == m_value)
        m_tick.stop();
}

void FlyoutSlider::showEvent(QShowEvent*)
{
    m_shown = m_value;
}

void FlyoutSlider::enterEvent(QEnterEvent*)
{
    m_hover = true;
    kick();
}

void FlyoutSlider::setValue(int v)
{
    v = std::clamp(v, 0, 100);
    if (v == m_value)
        return;
    m_value = v;
    if (isVisible() && !m_drag)
        kick();
    else
        m_shown = v;
    update();
}

void FlyoutSlider::setFromX(int x)
{
    const QRect t = trackRect();
    const int v = std::clamp(qRound((x - t.left()) * 100.0 / std::max(1, t.width())), 0, 100);
    if (v == m_value)
        return;
    m_value = v;
    if (m_snap)
        m_shown = v;   // при перетаскивании заливка идёт за курсором без отставания
    else
        kick();
    update();
    emit valueChanged(v);
}

void FlyoutSlider::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint pt = e->position().toPoint();
    if (iconRect().contains(pt))
    {
        if (!m_fixed)
            emit iconClicked();
        return;
    }
    m_drag = true;
    m_snap = false;   // первый клик в произвольную точку — заливка доезжает плавно
    setFromX(pt.x());
    m_snap = true;
    kick();
}

void FlyoutSlider::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pt = e->position().toPoint();
    const bool hot = !m_fixed && iconRect().contains(pt);
    if (hot != m_iconHot)
    {
        m_iconHot = hot;
        setCursor(hot ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    if (m_drag)
        setFromX(pt.x());
}

void FlyoutSlider::mouseReleaseEvent(QMouseEvent*)
{
    m_drag = false;
    kick();
}

void FlyoutSlider::leaveEvent(QEvent*)
{
    m_iconHot = false;
    m_hover = false;
    kick();
    update();
}

void FlyoutSlider::wheelEvent(QWheelEvent* e)
{
    const int dy = e->angleDelta().y();
    if (dy == 0)
        return;
    const int v = std::clamp(m_value + (dy > 0 ? 5 : -5), 0, 100);
    if (v != m_value)
    {
        m_value = v;
        kick();
        update();
        emit valueChanged(v);
    }
    e->accept();
}

void FlyoutSlider::paintEvent(QPaintEvent*)
{
    const TaskbarLook& lk = m_owner->look();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    if (m_iconHot)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(m_owner->plateColor(1, 0));
        p.drawRoundedRect(QRectF(iconRect()).adjusted(0, 1, 0, -1), m_owner->rowRadius(), m_owner->rowRadius());
    }
    if (m_draw)
        m_draw(p, QRectF(iconRect().left() + (iconRect().width() - 20) / 2.0, (height() - 20) / 2.0, 20, 20), m_muted ? Theme::Signal.color() : text);
    const QRect t = trackRect();
    // наведение +1,75 px, перетаскивание +3,5 px
    Flyout::paintSlider(p, lk, t.left(), t.width(), height() / 2.0, std::clamp(m_shown, 0.0, 100.0) / 100.0, 3.5 * m_knobV,
                        m_muted ? Theme::Signal.color() : Theme::controlFill(), m_muted);
    p.setFont(m_owner->numFont(12, false));
    p.setPen(sub);
    p.drawText(QRect(width() - PadR - 38, 0, 38, height()), Qt::AlignRight | Qt::AlignVCenter, QString::number(m_value));
}

void Flyout::paintSlider(QPainter& p, const TaskbarLook& lk, qreal left, qreal width, qreal cy, qreal frac, qreal grow,
                         const QColor& fill, bool muted)
{
    const QColor text = Theme::TextColor.color();
    const qreal th = lk.style == 2 ? 3 : (lk.style == 3 ? 6 : 4);
    const qreal fillW = width * std::clamp(frac, 0.0, 1.0);
    const qreal rr = lk.style == 2 ? 1 : th / 2;
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(text, Theme::Light ? 0.16 : 0.2));
    p.drawRoundedRect(QRectF(left, cy - th / 2, width, th), rr, rr);
    p.setBrush(fill);
    if (fillW > 0)
        p.drawRoundedRect(QRectF(left, cy - th / 2, fillW, th), rr, rr);
    const qreal tx = left + fillW;
    // Бегунок: сплошной, с зазором цвета панели вокруг — отделяется от заливки трека
    p.setPen(QPen(withAlpha(Flyout::fillColor(lk), 1.0), 1.5));
    p.setBrush(muted ? Theme::SubText.color() : text);
    if (lk.style == 2)
        p.drawRoundedRect(QRectF(tx - 4 - grow / 2, cy - 8 - grow / 2, 8 + grow, 16 + grow), 2, 2);
    else
    {
        const qreal d = (lk.style == 3 ? 16 : 14) + grow;
        p.drawEllipse(QPointF(tx, cy), d / 2, d / 2);
    }
    p.restore();
}

FlyoutRow::FlyoutRow(Flyout* owner)
    : FlyoutItem(owner)
{
}

void FlyoutRow::paintEvent(QPaintEvent*)
{
    const Flyout* f = owner();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color(), accent = Theme::controlText();
    if (hotK() > 0 || pressK() > 0)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(f->plateColor(hotK(), pressK()));
        p.drawRoundedRect(QRectF(rect()).adjusted(0, 1, 0, -1), f->rowRadius(), f->rowRadius());
    }
    else if (m_accent && m_hasIcon)
    {
        // Выбранная строка (текущая сеть) — своя подложка, а не только жирный шрифт
        p.setPen(Qt::NoPen);
        p.setBrush(f->plateColor(1, 0));
        p.drawRoundedRect(QRectF(rect()).adjusted(0, 1, 0, -1), f->rowRadius(), f->rowRadius());
    }
    if (flashK() > 0)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, 0.08 * flashK()));
        p.drawRoundedRect(QRectF(rect()).adjusted(0, 1, 0, -1), f->rowRadius(), f->rowRadius());
    }
    const QColor main = m_accent ? accent : text;
    int x = 12;
    if (m_hasIcon)
    {
        drawFlyoutIcon(p, m_icon, QRectF(x, (height() - 20) / 2.0, 20, 20), main, m_bars);
        x += 28;
    }
    int right = width() - 12;
    if (m_hasTrail)
    {
        drawFlyoutIcon(p, m_trail, QRectF(right - 16, (height() - 16) / 2.0, 16, 16), m_accent ? accent : sub);
        right -= 24;
    }
    const QFont tf = f->textFont(13, m_accent), sf = f->textFont(12);
    const QFontMetrics tm(tf), sm(sf);
    const int th = tm.height(), sh = m_sub.isEmpty() ? 0 : sm.height();
    const int top = (height() - th - sh) / 2;
    p.setFont(tf);
    p.setPen(main);
    p.drawText(QRect(x, top, right - x, th), Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(m_text, Qt::ElideRight, right - x));
    if (!m_sub.isEmpty())
    {
        p.setFont(sf);
        p.setPen(m_accent ? withAlpha(accent, 0.8) : sub);
        p.drawText(QRect(x, top + th, right - x, sh), Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(m_sub, Qt::ElideRight, right - x));
    }
}

FlyoutLink::FlyoutLink(Flyout* owner, const QString& text, Qt::Alignment align)
    : FlyoutItem(owner)
    , m_text(text)
    , m_align(align)
{
}

int FlyoutLink::idealWidth() const
{
    return QFontMetrics(owner()->textFont(12, true)).horizontalAdvance(m_text) + 4;
}

void FlyoutLink::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont f = owner()->textFont(12, true);
    f.setUnderline(hot());
    p.setFont(f);
    QColor c = mixC(Theme::SubText.color(), Theme::TextColor.color(), hotK());
    c.setAlphaF(c.alphaF() * (1 - 0.4 * pressK()));   // нажатая ссылка темнеет
    if (flashK() > 0)
        c = mixC(c, Theme::TextColor.color(), 0.5 * flashK());
    p.setPen(c);
    p.drawText(rect(), (m_align & Qt::AlignRight ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, QFontMetrics(f).elidedText(m_text, Qt::ElideRight, width()));
}
