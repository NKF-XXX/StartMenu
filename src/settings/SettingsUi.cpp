#include "SettingsUi.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <utility>
#include "../Settings.h"
#include "../Theme.h"

#include <QPainter>
#include <QWidget>
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#include <windows.h>
#endif

namespace SetUi
{
namespace
{
    Palette g_pal;
    bool g_ready = false;

    QColor hex(const char* s) { return QColor(QString::fromLatin1(s)); }

    double channel(double c) { return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
    double luminance(const QColor& c)
    {
        return 0.2126 * channel(c.redF()) + 0.7152 * channel(c.greenF()) + 0.0722 * channel(c.blueF());
    }

    // Цвет «поверх» фона (для полупрозрачных — как он реально выглядит)
    QColor over(const QColor& top, const QColor& bottom)
    {
        const double a = top.alphaF();
        return QColor::fromRgbF(float(top.redF() * a + bottom.redF() * (1 - a)), float(top.greenF() * a + bottom.greenF() * (1 - a)),
                                float(top.blueF() * a + bottom.blueF() * (1 - a)));
    }

    double g_dense = 1;
    bool g_swapped = false;
    QColor g_under;

    Palette compute()
    {
        Palette p;
        p.light = Theme::Light != g_swapped;
        if (p.light)
        {
            p.window = hex("#E9EBF0");
            p.nav = hex("#DDE0E8");
            p.card = hex("#FFFFFF");
            p.cardBorder = QColor(0, 0, 0, 36);
            p.divider = QColor(0, 0, 0, 26);
            p.hover = QColor(0, 0, 0, 9);
            p.pressed = QColor(0, 0, 0, 16);
            p.text = hex("#1B1D23");
            p.subText = hex("#5B606B");
            p.disabledText = hex("#A3A7B0");
            p.control = hex("#FBFBFC");
            p.controlHover = hex("#F0F0F3");
            p.controlBorder = hex("#CFD1D7");
            p.trackOff = hex("#6E737D");
        }
        else
        {
            p.window = hex("#17181C");
            p.nav = hex("#0F1013");
            p.card = hex("#26282F");
            p.cardBorder = QColor(255, 255, 255, 36);
            p.divider = QColor(255, 255, 255, 24);
            p.hover = QColor(255, 255, 255, 11);
            p.pressed = QColor(255, 255, 255, 20);
            p.text = hex("#ECEEF2");
            p.subText = hex("#A9AEBA");
            p.disabledText = hex("#6C707B");
            p.control = hex("#343740");
            p.controlHover = hex("#3E424D");
            p.controlBorder = hex("#515665");
            p.trackOff = hex("#9095A0");
        }
        // Пояснения должны читаться и на карточке, и на фоне окна
        p.subText = ensureContrast(ensureContrast(p.subText, p.card, 4.6), p.window, 4.6);

        if (g_dense < 0.6) // сквозь окно видно обои: серые пояснения ближе к основному тексту
            p.subText = over(alpha(p.text, 150), p.subText);
        p.windowFill = alpha(p.window, std::max(2, int(255 * g_dense + 0.5))); // совсем прозрачное пропускало бы щелчки
        p.navFill = alpha(p.nav, int(255 * (0.25 + 0.75 * g_dense) + 0.5));
        p.cardFill = alpha(p.card, int(255 * (0.45 + 0.55 * g_dense) + 0.5));
        p.trayFill = alpha(p.window, int(255 * (0.3 + 0.7 * g_dense) + 0.5));
        p.navBack = g_under.isValid() ? over(p.navFill, over(p.windowFill, g_under)) : p.nav;

        const QColor acc = Theme::Accent.color();
        p.accent = ensureContrast(ensureContrast(acc, p.card, 3.0), p.window, 3.0);
        p.accentText = ensureContrast(ensureContrast(acc, p.card, 4.6), p.window, 4.6);

        // «Включено» и главные кнопки — светлая заливка в тёмной теме и тёмная в светлой (как плитки быстрых настроек);
        // акцент владельца остаётся у индикаторов, предупреждений и «Сбросить»
        const QColor white(Qt::white), ink = hex("#101114");
        QColor fill = p.light ? hex("#1B1D23") : hex("#ECEEF2");
        p.onAccent = p.light ? white : ink;
        p.accentFill = fill;
        return p;
    }
}

const Palette& pal()
{
    if (!g_ready)
        updatePalette();
    return g_pal;
}

bool updatePalette()
{
    const Palette p = compute();
    const bool changed = !g_ready || p.light != g_pal.light || p.accentFill != g_pal.accentFill || p.accent != g_pal.accent || p.subText != g_pal.subText;
    g_pal = p;
    g_ready = true;
    return changed;
}

void setGlass(double dense, bool swapped, const QColor& under)
{
    g_dense = std::clamp(dense, 0.0, 1.0);
    g_swapped = swapped;
    g_under = under;
}

namespace
{
    // Подсветка одной кнопки: рисуется поверх неё полупрозрачным слоем, поэтому видна на любом фоне
    class Glow : public QObject
    {
    public:
        explicit Glow(QWidget* w) : QObject(w), m_w(w), m_hot(new Tween(w, &m_h, 140)), m_down(new Tween(w, &m_d, 90)) { w->installEventFilter(this); }
        void enter() { m_hot->to(1); }

    protected:
        bool eventFilter(QObject* o, QEvent* e) override
        {
            if (o != m_w || m_inside)
                return false;
            switch (e->type())
            {
            case QEvent::Leave:
                m_hot->to(0);
                m_down->to(0);
                break;
            case QEvent::MouseButtonPress: m_down->to(1); break;
            case QEvent::MouseButtonRelease: m_down->to(0); break;
            case QEvent::Paint:
            {
                if ((m_h <= 0.001 && m_d <= 0.001) || !m_w->isEnabled())
                    return false;
                m_inside = true;
                o->event(e);
                m_inside = false;
                const bool filled = m_w->objectName() == QLatin1String("primary");
                QColor c = pal().light != filled ? QColor(0, 0, 0) : QColor(255, 255, 255);
                c.setAlphaF(float(std::min(0.10 * m_h + 0.08 * m_d, 0.2)));
                QPainter p(m_w);
                p.setRenderHint(QPainter::Antialiasing);
                p.setPen(Qt::NoPen);
                p.setBrush(c);
                p.drawRoundedRect(QRectF(m_w->rect()), 6, 6);
                return true;
            }
            default: break;
            }
            return false;
        }

    private:
        QWidget* m_w;
        qreal m_h = 0, m_d = 0;
        Tween *m_hot, *m_down;
        bool m_inside = false;
    };

    class GlowMaker : public QObject
    {
    public:
        using QObject::QObject;

    protected:
        bool eventFilter(QObject* o, QEvent* e) override
        {
            if (e->type() != QEvent::Enter || !o->isWidgetType())
                return false;
            auto* w = static_cast<QWidget*>(o);
            const bool field = qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w)
                || (qobject_cast<QLineEdit*>(w) && !qobject_cast<QComboBox*>(w->parentWidget()) && !qobject_cast<QAbstractSpinBox*>(w->parentWidget()));
            if (!field && !qobject_cast<QPushButton*>(w) && !qobject_cast<QToolButton*>(w))
                return false;
            Glow* glow = nullptr;
            for (QObject* c : w->children())
                if ((glow = dynamic_cast<Glow*>(c)))
                    break;
            if (!glow)
                glow = new Glow(w);
            glow->enter();
            return false;
        }
    };
    bool g_glow = false;
}

void installHoverGlow()
{
    if (std::exchange(g_glow, true) || !qApp)
        return;
    qApp->installEventFilter(new GlowMaker(qApp));
}

double contrast(const QColor& a, const QColor& b)
{
    double la = luminance(a), lb = luminance(b);
    if (la < lb)
        std::swap(la, lb);
    return (la + 0.05) / (lb + 0.05);
}

QColor ensureContrast(QColor fg, const QColor& bg, double ratio)
{
    if (fg.alpha() < 255)
        fg = over(fg, bg);
    if (contrast(fg, bg) >= ratio)
        return fg;
    const bool darken = luminance(bg) > 0.4;
    float h = 0, s = 0, l = 0, a = 1;
    fg.getHslF(&h, &s, &l, &a);
    for (int i = 0; i < 60 && contrast(fg, bg) < ratio; ++i)
    {
        l = std::clamp(l + (darken ? -0.015f : 0.015f), 0.0f, 1.0f);
        fg = QColor::fromHslF(h < 0 ? 0 : h, s, l);
    }
    return fg;
}

void drawFocusRing(QPainter& g, const QRectF& control, qreal radius)
{
    g.save();
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(alpha(pal().text, 153), Theme::Scale::FocusRing));
    const qreal off = 1 + Theme::Scale::FocusRing / 2;
    QRectF ring = control.adjusted(-off, -off, off, off);
    // Не влезает в виджет — прижимаем к его краю: обрезанное кольцо выглядело уголками
    if (const auto* w = dynamic_cast<const QWidget*>(g.device()))
    {
        const qreal half = Theme::Scale::FocusRing / 2;
        ring &= QRectF(w->rect()).adjusted(half, half, -half, -half);
    }
    g.drawRoundedRect(ring, radius + off, radius + off);
    g.restore();
}

QColor alpha(QColor c, int a)
{
    c.setAlpha(std::clamp(a, 0, 255));
    return c;
}

int cardRadius()
{
    return std::clamp(Theme::GroupRadius, 4, 10);
}

QFont font(Font role)
{
    static const QStringList text{QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")};
    static const QStringList display{QStringLiteral("Segoe UI Variable Display"), QStringLiteral("Segoe UI")};
    QFont f;
    int px = 13;
    QFont::Weight w = QFont::Normal;
    bool big = false;
    switch (role)
    {
    case Font::Body:       px = 13; break;
    case Font::PageTitle:  px = 26; w = QFont::DemiBold; big = true; break;
    case Font::GroupTitle: px = 14; w = QFont::DemiBold; break;
    case Font::RowTitle:   px = 14; break;
    case Font::RowDesc:    px = 12; break;
    case Font::Small:      px = 11; break;
    case Font::Nav:        px = 14; break;
    }
    f.setFamilies(big ? display : text);
    f.setPixelSize(px);
    f.setWeight(w);
    return f;
}

QString styleSheet()
{
    const Palette& p = pal();
    auto c = [](const QColor& col) {
        return QStringLiteral("rgba(%1,%2,%3,%4)").arg(col.red()).arg(col.green()).arg(col.blue()).arg(col.alpha());
    };
    const QColor handle = p.light ? QColor(Qt::white) : hex("#45474F");
    const QColor groove = p.light ? QColor(0, 0, 0, 60) : QColor(255, 255, 255, 50);
    QString s = QStringLiteral(R"(
        QToolTip { background: %CARD%; color: %TEXT%; border: 1px solid %CBORDER%; padding: 4px 6px; }
        QLabel { color: %TEXT%; background: transparent; }
        QLabel:disabled { color: %DIS%; }
        QLabel#rowDesc, QLabel#sub, QLabel#navGroup { color: %SUB%; }
        QLabel#rowTitle:disabled { color: %SUB%; }
        QLabel#rowDesc:disabled, QLabel#sub:disabled, QLabel#hint:disabled { color: %DOFF%; }
        QLabel#notice { color: %TEXT%; background: %CARD%; border: 1px solid %CBORDER%; border-radius: 8px; padding: 10px 14px; }
        QLabel#chip { color: %SUB%; border: 1px solid %CBORDER%; border-radius: 8px; padding: 0px 6px; }
        QLabel#chip:disabled { color: %DIS%; border-color: %DIV%; }
        QPushButton, QToolButton { background: %CTRL%; color: %TEXT%; border: 1px solid %CBORDER%; border-radius: 6px; padding: 5px 14px; min-height: 20px; }
        QPushButton:hover, QToolButton:hover { background: %CTRLH%; }
        QPushButton:pressed, QToolButton:pressed { background: %CTRL%; color: %SUB%; }
        QPushButton:focus { border: 2px solid %RING%; padding: 4px 13px; }
        QToolButton:focus { border: 2px solid %RING%; padding: 4px 13px; }
        QPushButton, QToolButton { outline: none; }
        QPushButton:disabled, QToolButton:disabled { color: %DIS%; border-color: %DIV%; }
        QToolButton#flat { background: transparent; border: 1px solid transparent; padding: 2px 6px; color: %SUB%; }
        QToolButton#link { background: transparent; border: 1px solid transparent; padding: 2px 6px; }
        QToolButton#link:hover { background: %CTRLH%; }
        QToolButton#flat:focus { border: 2px solid %RING%; padding: 1px 5px; }
        QToolButton#link:focus { border: 2px solid %RING%; padding: 1px 5px; }
        QToolButton#flat:hover { background: %CTRLH%; color: %TEXT%; }
        QToolButton#flat:disabled { color: transparent; }
        QPushButton#primary { background: %FILL%; color: %ONACC%; border: 1px solid %FILL%; font-weight: 600; }
        QPushButton#primary:hover { background: %FILLH%; border-color: %FILLH%; }
        QPushButton#primary:focus { border: 2px solid %RING%; padding: 4px 13px; }
        QPushButton#primary:disabled { background: %CTRL%; color: %DIS%; border-color: %DIV%; }
        QComboBox, QSpinBox, QTimeEdit, QLineEdit { background: %CTRL%; color: %TEXT%; border: 1px solid %CBORDER%; border-radius: 6px;
            padding: 4px 8px; min-height: 20px; selection-background-color: %FILL%; selection-color: %ONACC%; }
        QComboBox:hover, QSpinBox:hover, QTimeEdit:hover, QLineEdit:hover { background: %CTRLH%; }
        QComboBox:focus, QSpinBox:focus, QTimeEdit:focus, QLineEdit:focus { border: 2px solid %RING%; padding: 3px 7px; }
        QLineEdit#search:focus { padding-left: 29px; }
        QComboBox:disabled, QSpinBox:disabled, QTimeEdit:disabled, QLineEdit:disabled { color: %DIS%; border-color: %DIV%; }
        QLineEdit#search { padding-left: 30px; }
        QComboBox QAbstractItemView { background: %CARD%; color: %TEXT%; border: none; outline: 0; padding: 4px;
            selection-background-color: %CTRLH%; selection-color: %TEXT%; }
        QSlider { min-height: 22px; background: transparent; }
        QSlider::groove:horizontal { height: 4px; background: %GROOVE%; border-radius: 2px; }
        QSlider::sub-page:horizontal { background: %FILL%; border-radius: 2px; }
        QSlider::handle:horizontal { width: 18px; height: 18px; margin: -7px 0; border-radius: 9px; border: 1px solid %CBORDER%;
            background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5, stop:0 %FILL%, stop:0.42 %FILL%, stop:0.5 %HANDLE%, stop:1 %HANDLE%); }
        QSlider::handle:horizontal:hover { background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5,
            stop:0 %FILL%, stop:0.55 %FILL%, stop:0.62 %HANDLE%, stop:1 %HANDLE%); }
        QSlider::handle:horizontal:focus { border: 2px solid %RING%; margin: -8px 0; width: 18px; height: 18px; border-radius: 10px; }
        QSlider::sub-page:horizontal:disabled { background: %DIS%; }
        QSlider::handle:horizontal:disabled { background: %CTRL%; border-color: %DIV%; }
        QScrollArea { background: transparent; border: none; }
        QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
        QScrollBar::handle:vertical { background: %SCROLL%; border-radius: 3px; min-height: 32px; }
        QScrollBar::handle:vertical:hover { background: %SCROLLH%; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }
        QMenu { background: %CARD%; color: %TEXT%; border: 1px solid %CBORDER%; padding: 4px; }
        QMenu::item { padding: 5px 18px; border-radius: 4px; }
        QMenu::item:selected { background: %FILL%; color: %ONACC%; }
    )");
    if (g_glow) // подсветку рисует Glow, плавно: мгновенная из стилей ей мешала бы
        for (const QString& line : {QStringLiteral("QPushButton:hover, QToolButton:hover { background: %CTRLH%; }"),
                                    QStringLiteral("QToolButton#link:hover { background: %CTRLH%; }"),
                                    QStringLiteral("QPushButton#primary:hover { background: %FILLH%; border-color: %FILLH%; }"),
                                    QStringLiteral("QComboBox:hover, QSpinBox:hover, QTimeEdit:hover, QLineEdit:hover { background: %CTRLH%; }")})
            s.remove(line);
    s.replace(QStringLiteral("QToolButton#flat:hover { background: %CTRLH%;"), g_glow ? QStringLiteral("QToolButton#flat:hover {") : QStringLiteral("QToolButton#flat:hover { background: %CTRLH%;"));
    s.replace(QStringLiteral("%CARD%"), c(p.card))
        .replace(QStringLiteral("%TEXT%"), c(p.text))
        .replace(QStringLiteral("%SUB%"), c(p.subText))
        .replace(QStringLiteral("%DIS%"), c(p.disabledText))
        // Пояснение выключенной строки читают, решая, включать ли: тусклее обычного, но не ниже 3,5:1
        .replace(QStringLiteral("%DOFF%"), c(ensureContrast(ensureContrast(p.disabledText, p.card, 3.7), p.window, 3.7)))
        .replace(QStringLiteral("%CBORDER%"), c(p.controlBorder))
        .replace(QStringLiteral("%DIV%"), c(p.divider))
        .replace(QStringLiteral("%CTRL%"), c(p.control))
        .replace(QStringLiteral("%CTRLH%"), c(p.controlHover))
        .replace(QStringLiteral("%ACCTXT%"), c(p.accentText))
        .replace(QStringLiteral("%RING%"), c(alpha(p.text, 153)))
        .replace(QStringLiteral("%FILLH%"), c(p.light ? p.accentFill.lighter(112) : p.accentFill.darker(110)))
        .replace(QStringLiteral("%FILL%"), c(p.accentFill))
        .replace(QStringLiteral("%ONACC%"), c(p.onAccent))
        .replace(QStringLiteral("%GROOVE%"), c(groove))
        .replace(QStringLiteral("%HANDLE%"), c(handle))
        .replace(QStringLiteral("%SCROLLH%"), c(alpha(p.text, 110)))
        .replace(QStringLiteral("%SCROLL%"), c(alpha(p.text, 55)));
    return s;
}

bool animationsEnabled()
{
    if (Settings::get().noMotion)
        return false;
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0) && !on)
        return false;
#endif
    return true;
}

// ---------- Tween ----------

Tween::Tween(QWidget* target, qreal* value, int ms) : QVariantAnimation(target), m_target(target), m_value(value)
{
    setDuration(ms);
    setEasingCurve(QEasingCurve::OutCubic);
    connect(this, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        *m_value = v.toReal();
        if (onStep)
            onStep(*m_value);
        m_target->update();
    });
}

void Tween::to(qreal target)
{
    if (state() != Running && qFuzzyCompare(1.0 + *m_value, 1.0 + target))
        return;
    if (!animationsEnabled() || !m_target->isVisible())
    {
        jump(target);
        return;
    }
    stop();
    setStartValue(*m_value);
    setEndValue(target);
    start();
}

void Tween::jump(qreal target)
{
    stop();
    *m_value = target;
    if (onStep)
        onStep(target);
    m_target->update();
}
}
