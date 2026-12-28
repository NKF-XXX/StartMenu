#include "Ask.h"
#include "Lang.h"
#include "settings/Components.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <functional>

// Выбор цвета: поле «насыщенность × яркость», полоса оттенка, при надобности непрозрачность, код и сравнение «было — стало»
namespace
{
struct Hsv
{
    qreal h = 0, s = 0, v = 0, a = 1; // оттенок храним сами: у серого QColor его теряет
    QColor color() const { return QColor::fromHsvF(float(h), float(s), float(v), float(a)); }
    void set(const QColor& c)
    {
        if (c.hsvHueF() >= 0)
            h = qMin<qreal>(c.hsvHueF(), 0.9999);
        s = c.hsvSaturationF();
        v = c.valueF();
        a = c.alphaF();
    }
};

void checker(QPainter& p, const QRectF& r)
{
    p.fillRect(r, QColor(200, 200, 200));
    for (int y = 0; y * 6 < r.height(); ++y)
        for (int x = y % 2; x * 6 < r.width(); x += 2)
            p.fillRect(QRectF(r.x() + x * 6, r.y() + y * 6, 6, 6).intersected(r), QColor(150, 150, 150));
}

class Area : public QWidget
{
public:
    enum Kind { Field, Hue, Alpha };
    Area(Kind kind, Hsv& c, std::function<void()> changed) : m_kind(kind), m_c(c), m_changed(std::move(changed))
    {
        setFixedSize(360, kind == Field ? 190 : 18);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(kind == Field ? Qt::CrossCursor : Qt::PointingHandCursor);
        setAccessibleName(kind == Field ? TXT("Насыщенность и яркость") : kind == Hue ? TXT("Оттенок") : TXT("Непрозрачность"));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect();
        QPainterPath clip;
        clip.addRoundedRect(r, 6, 6);
        p.save();
        p.setClipPath(clip);
        QLinearGradient g(r.topLeft(), r.topRight());
        if (m_kind == Hue)
            for (int i = 0; i <= 6; ++i)
                g.setColorAt(i / 6.0, QColor::fromHsvF(float(i % 6 / 6.0), 1, 1));
        else
        {
            const QColor full = m_kind == Field ? QColor::fromHsvF(float(m_c.h), 1, 1) : QColor(m_c.color().rgb());
            if (m_kind == Alpha)
                checker(p, r);
            g.setColorAt(0, m_kind == Field ? QColor(Qt::white) : QColor(full.red(), full.green(), full.blue(), 0));
            g.setColorAt(1, full);
        }
        p.fillRect(r, g);
        if (m_kind == Field)
        {
            QLinearGradient dark(r.topLeft(), r.bottomLeft());
            dark.setColorAt(0, QColor(0, 0, 0, 0));
            dark.setColorAt(1, Qt::black);
            p.fillRect(r, dark);
        }
        p.restore();
        const qreal m = 8, x = m + (r.width() - 2 * m) * (m_kind == Field ? m_c.s : m_kind == Hue ? m_c.h : m_c.a);
        const QPointF at(x, m_kind == Field ? m + (r.height() - 2 * m) * (1 - m_c.v) : r.center().y());
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 150), 4));
        p.drawEllipse(at, 6, 6);
        p.setPen(QPen(Qt::white, 2));
        p.drawEllipse(at, 6, 6);
        if (hasFocus() && m_keys) // после щелчка мышью рамка не нужна
        {
            p.setPen(QPen(SetUi::pal().accent, 2));
            p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 6, 6);
        }
    }
    void mousePressEvent(QMouseEvent* e) override { pick(e->position()); }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (e->buttons() & Qt::LeftButton)
            pick(e->position());
    }
    void keyPressEvent(QKeyEvent* e) override
    {
        const qreal step = e->modifiers() & Qt::ShiftModifier ? 0.1 : 0.01;
        const qreal dx = e->key() == Qt::Key_Right ? step : e->key() == Qt::Key_Left ? -step : 0;
        const qreal dy = m_kind != Field ? 0 : e->key() == Qt::Key_Up ? step : e->key() == Qt::Key_Down ? -step : 0;
        if (dx == 0 && dy == 0)
            return QWidget::keyPressEvent(e);
        put(x() + dx, m_c.v + dy);
    }
    void focusInEvent(QFocusEvent* e) override
    {
        m_keys = e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason;
        update();
    }
    void focusOutEvent(QFocusEvent*) override { update(); }

private:
    qreal x() const { return m_kind == Field ? m_c.s : m_kind == Hue ? m_c.h : m_c.a; }
    void pick(const QPointF& at) { put((at.x() - 8) / (width() - 16), 1 - (at.y() - 8) / (height() - 16)); }
    void put(qreal x, qreal y)
    {
        x = std::clamp<qreal>(x, 0, 1);
        if (m_kind == Hue)
            m_c.h = qMin(x, 0.9999);
        else if (m_kind == Alpha)
            m_c.a = x;
        else
        {
            m_c.s = x;
            m_c.v = std::clamp<qreal>(y, 0, 1);
        }
        setAccessibleDescription(m_kind == Field ? QStringLiteral("%1 %, %2 %").arg(qRound(m_c.s * 100)).arg(qRound(m_c.v * 100))
                                 : m_kind == Hue ? QStringLiteral("%1°").arg(qRound(m_c.h * 360)) : QStringLiteral("%1 %").arg(qRound(m_c.a * 100)));
        m_changed();
    }

    Kind m_kind;
    Hsv& m_c;
    bool m_keys = false;
    std::function<void()> m_changed;
};

class Swatch : public QWidget
{
public:
    Swatch(const QColor& was, const Hsv& now) : m_was(was), m_now(now) { setFixedSize(96, 30); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        p.save();
        p.setClipPath(clip);
        checker(p, rect());
        p.fillRect(QRect(0, 0, width() / 2, height()), m_was);
        p.fillRect(QRect(width() / 2, 0, width() - width() / 2, height()), m_now.color());
        p.restore();
        p.setPen(SetUi::pal().controlBorder);
        p.drawPath(clip);
    }

private:
    QColor m_was;
    const Hsv& m_now;
};

class ColorWindow : public Ask::Window
{
public:
    ColorWindow(QWidget* parent, const QString& title, const QColor& was, bool alpha) : Ask::Window(parent, title)
    {
        m_c.set(was);
        if (!alpha)
            m_c.a = 1;
        body()->setSpacing(12);
        body()->setSizeConstraint(QLayout::SetFixedSize);
        m_edit = new QLineEdit;
        m_edit->setObjectName(QStringLiteral("colorCode"));
        m_edit->setAccessibleName(TXT("Код цвета"));
        m_edit->setFixedWidth(110);
        auto* swatch = new Swatch(was, m_c);
        const auto redraw = [this, swatch] {
            for (Area* a : m_areas)
                a->update();
            swatch->update();
        };
        for (const Area::Kind k : {Area::Field, Area::Hue, Area::Alpha})
            if (k != Area::Alpha || alpha)
            {
                m_areas << new Area(k, m_c, [this, redraw] { redraw(); showCode(); });
                body()->addWidget(m_areas.last());
            }
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        row->addWidget(m_edit);
        row->addWidget(swatch);
        row->addStretch(1);
        body()->addLayout(row);
        auto* h = new QHBoxLayout;
        h->setSpacing(8);
        m_why = new QLabel;
        m_why->setObjectName(QStringLiteral("sub"));
        m_why->setFont(SetUi::font(SetUi::Font::Small));
        h->addWidget(m_why, 1);
        auto* ok = actionButton(TXT("Готово"), true);
        ok->setDefault(true);
        auto* cancel = actionButton(TXT("Отмена"));
        h->addWidget(ok);
        h->addWidget(cancel);
        body()->addLayout(h);
        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_edit, &QLineEdit::textEdited, this, [this, redraw, ok](const QString& t) {
            // «FF5A1F» и «#ff5a1f»: решётка не обязательна
            static const QRegularExpression code(QStringLiteral("^#?([0-9a-fA-F]{6})$"));
            const auto m = code.match(t.trimmed());
            ok->setEnabled(m.hasMatch());
            m_why->setText(m.hasMatch() ? QString() : TXT("Нужно 6 знаков: 0–9, A–F"));
            if (!m.hasMatch())
                return;
            QColor c(QLatin1Char('#') + m.captured(1));
            c.setAlphaF(float(m_c.a));
            m_c.set(c);
            redraw();
        });
        m_ok = ok;
        showCode();
        m_areas.first()->setFocus();
    }
    QColor color() const { return m_c.color().toRgb(); }

private:
    void showCode()
    {
        m_edit->setText(QColor(m_c.color().rgb()).name().toUpper());
        m_ok->setEnabled(true);
        m_why->clear();
    }

    Hsv m_c;
    QList<Area*> m_areas;
    QLineEdit* m_edit = nullptr;
    QPushButton* m_ok = nullptr;
    QLabel* m_why = nullptr;
};
}

namespace Ask
{
std::unique_ptr<QDialog> makeColor(QWidget* parent, const QString& title, const QColor& was, bool alpha)
{
    return std::make_unique<ColorWindow>(parent, title, was, alpha);
}

QColor color(QWidget* parent, const QString& title, const QColor& was, bool alpha)
{
    ColorWindow w(parent, title, was, alpha);
    return w.exec() == QDialog::Accepted ? w.color() : QColor();
}
}
