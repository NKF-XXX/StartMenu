#include "SettingsWindow.h"
#include "LookFade.h"
#include "Theme.h"
#include "PlayBox.h"
#include "WelcomeApply.h"
#include "SearchExtras.h"
#include "Ask.h"
#include "Backups.h"
#include "Glyphs.h"
#include "Lang.h"
#include "Shell.h"
#include "TaskbarModel.h"
#include "settings/Previews.h"
#include "settings/SettingsSearch.h"
#include "SearchWords.h"
#include "widgets/WidgetRegistry.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <utility>
#include <QCursor>
#include <QPushButton>
#include <QScreen>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

using namespace SetUi;

namespace
{
    void signalEvent(const wchar_t* name)
    {
#ifdef _WIN32
        if (HANDLE h = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
        {
            SetEvent(h);
            CloseHandle(h);
        }
#else
        Q_UNUSED(name)
#endif
    }

    QColor mix(const QColor& a, const QColor& b, qreal k)
    {
        return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * k), float(a.greenF() + (b.greenF() - a.greenF()) * k),
                                float(a.blueF() + (b.blueF() - a.blueF()) * k), float(a.alphaF() + (b.alphaF() - a.alphaF()) * k));
    }

    // Виджет, чья это строка «включить»; пусто — строка не о виджете
    QString widgetOfRow(const QString& rowId)
    {
        for (const WidgetInfo& w : WidgetRegistry::all())
            if (rowId == QStringLiteral("widgets.") + w.id)
                return w.id;
        return {};
    }

    // Спрашивают, как убрать: «убрать», «выключить», «удалить»…
    bool asksRemove(const SettingsSearch::Query& q)
    {
        const QStringList off = SearchWords::words(TXT("выключить отключить убрать выключение отключение")) + SearchWords::words(TXT("удалить удаление"));
        for (const SearchWords::Word& w : q.need + q.optional)
            for (const QString& o : off)
                if (w.stems.contains(SearchWords::stem(o)))
                    return true;
        return false;
    }

    // Значки разделов — линиями, в духе Glyphs
    void drawSectionIcon(QPainter& p, SectionIcon icon, const QRectF& box, const QColor& c, const QColor&)
    {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        const qreal s = box.width() / 20.0;
        p.translate(box.topLeft());
        p.scale(s, s);
        const QPen pen(c, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        switch (icon)
        {
        case SectionIcon::Appearance: // палитра
        {
            QPainterPath path;
            path.moveTo(10, 2.5);
            path.cubicTo(4.5, 2.5, 2.5, 6.5, 2.5, 10);
            path.cubicTo(2.5, 14.5, 6, 17.5, 10, 17.5);
            path.cubicTo(12, 17.5, 12, 15.5, 11, 14.5);
            path.cubicTo(10, 13.2, 11, 12, 12.5, 12);
            path.lineTo(14.5, 12);
            path.cubicTo(16.5, 12, 17.5, 10.8, 17.5, 9);
            path.cubicTo(17.5, 5.3, 14.2, 2.5, 10, 2.5);
            p.drawPath(path);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawEllipse(QPointF(6.5, 9), 1.2, 1.2);
            p.drawEllipse(QPointF(9, 6), 1.2, 1.2);
            p.drawEllipse(QPointF(13, 6.5), 1.2, 1.2);
            break;
        }
        case SectionIcon::Window: // окно меню
            p.drawRoundedRect(QRectF(2.5, 3.5, 15, 13), 2.5, 2.5);
            p.drawLine(QPointF(2.5, 7.5), QPointF(17.5, 7.5));
            p.drawLine(QPointF(5.5, 11), QPointF(9, 11));
            p.drawLine(QPointF(5.5, 13.5), QPointF(12, 13.5));
            break;
        case SectionIcon::Motion: // шар со следом движения
            p.drawEllipse(QPointF(12.5, 10), 5, 5);
            p.drawLine(QPointF(3.5, 6.5), QPointF(6.5, 6.5));
            p.drawLine(QPointF(1.8, 10), QPointF(5, 10));
            p.drawLine(QPointF(3.5, 13.5), QPointF(6.5, 13.5));
            break;
        case SectionIcon::Widgets: // ползунки микшера
            for (int i = 0; i < 3; ++i)
            {
                const qreal x = 5 + i * 5;
                const qreal knob = i == 0 ? 7 : i == 1 ? 12.5 : 9;
                p.drawLine(QPointF(x, 3), QPointF(x, knob - 2));
                p.drawLine(QPointF(x, knob + 2), QPointF(x, 17));
                p.drawEllipse(QPointF(x, knob), 1.8, 1.8);
            }
            break;
        case SectionIcon::Taskbar: // экран с панелью внизу
            p.drawRoundedRect(QRectF(2.5, 3.5, 15, 13), 2.5, 2.5);
            p.drawLine(QPointF(2.5, 11.5), QPointF(17.5, 11.5));
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            for (int i = 0; i < 3; ++i)
                p.drawEllipse(QPointF(6 + i * 4, 14), 0.95, 0.95);
            break;
        case SectionIcon::Keys: // клавиатура
            p.drawRoundedRect(QRectF(2, 5, 16, 10.5), 2, 2);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            for (int i = 0; i < 4; ++i)
            {
                p.drawEllipse(QPointF(5.2 + i * 3.2, 8.3), 0.9, 0.9);
                if (i == 0 || i == 3)
                    p.drawEllipse(QPointF(5.2 + i * 3.2, 11), 0.9, 0.9);
            }
            p.setPen(pen);
            p.drawLine(QPointF(8, 12.4), QPointF(12, 12.4));
            break;
        case SectionIcon::Data: // база/копии
            p.drawEllipse(QRectF(3.5, 2.5, 13, 4.5));
            p.drawLine(QPointF(3.5, 4.75), QPointF(3.5, 15.25));
            p.drawLine(QPointF(16.5, 4.75), QPointF(16.5, 15.25));
            p.drawArc(QRectF(3.5, 7.75, 13, 4.5), 180 * 16, 180 * 16);
            p.drawArc(QRectF(3.5, 13, 13, 4.5), 180 * 16, 180 * 16);
            break;
        case SectionIcon::About: // «i» в круге
            p.drawEllipse(QPointF(10, 10), 7.5, 7.5);
            p.drawLine(QPointF(10, 9), QPointF(10, 14));
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawEllipse(QPointF(10, 6.3), 1.1, 1.1);
            break;
        }
        p.restore();
    }

    // У каждого раздела свой цвет значка: разделы видно не читая. Оранжевого нет — он только сигнал
    QColor sectionColor(SectionIcon icon)
    {
        QColor c;
        switch (icon)
        {
        case SectionIcon::Appearance: c = QColor(0xB0, 0x8C, 0xFF); break;
        case SectionIcon::Window:     c = QColor(0x6F, 0xA8, 0xFF); break;
        case SectionIcon::Motion:     c = QColor(0xDA, 0x8C, 0xF2); break;
        case SectionIcon::Widgets:    c = QColor(0x4F, 0xC9, 0xB8); break;
        case SectionIcon::Taskbar:    c = QColor(0x8F, 0xCB, 0x6B); break;
        case SectionIcon::Keys:       c = QColor(0xE3, 0xC0, 0x4F); break;
        case SectionIcon::Data:       c = QColor(0x5C, 0xC3, 0xEA); break;
        case SectionIcon::About:      c = QColor(0xE5, 0x8B, 0xB5); break;
        }
        return SetUi::ensureContrast(c, pal().nav, 3.2);
    }

    // Кнопка раздела в левой панели
    class NavButton : public QAbstractButton
    {
    public:
        NavButton(const QString& text, SectionIcon icon, QWidget* parent) : QAbstractButton(parent), m_icon(icon)
        {
            setText(text);
            setCheckable(true);
            setAutoExclusive(true);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            m_hoverAnim = new Tween(this, &m_hover, 120);
            m_selAnim = new Tween(this, &m_sel, 200);
            connect(this, &QAbstractButton::toggled, this, [this](bool on) { m_selAnim->to(on ? 1 : 0); }); // checkStateSet при щелчке мышью не вызывается
        }
        QSize sizeHint() const override
        {
            const QFontMetrics fm(SetUi::font(Font::Nav));
            return {S16 + 20 + S12 + fm.horizontalAdvance(text()) + S16, 40};
        }

    protected:
        void enterEvent(QEnterEvent*) override { m_hoverAnim->to(1); }
        void leaveEvent(QEvent*) override { m_hoverAnim->to(0); }
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(0, 2, 0, -2);
            QColor bg = alpha(p.hover, int(p.hover.alpha() * m_hover));
            if (m_sel > 0.01)
                bg = mix(bg, p.pressed, m_sel);
            g.setPen(Qt::NoPen);
            g.setBrush(bg);
            g.drawRoundedRect(r, 6, 6);
            if (m_sel > 0.01)
            {
                // Акцентная полоска слева, вырастает при выборе
                const qreal h = 16 * m_sel;
                g.setBrush(p.accent);
                g.drawRoundedRect(QRectF(r.left() + 1, r.center().y() - h / 2, 3, h), 1.5, 1.5);
            }
            const QColor fg = isChecked() ? p.text : mix(p.subText, p.text, m_hover);
            drawSectionIcon(g, m_icon, QRectF(S16, r.center().y() - 10, 20, 20), sectionColor(m_icon), p.navBack);
            g.setFont(SetUi::font(Font::Nav));
            g.setPen(fg);
            const QRectF tr(S16 + 20 + S12, r.top(), width() - (S16 + 20 + S12) - S8, r.height());
            g.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(g.font()).elidedText(text(), Qt::ElideRight, int(tr.width())));
            if (hasFocus())
                SetUi::drawFocusRing(g, r.adjusted(3, 1, -3, -1), 4); // кольцо рисуется снаружи — оставляем ему место
        }

    private:
        SectionIcon m_icon;
        qreal m_hover = 0, m_sel = 0;
        Tween* m_hoverAnim = nullptr;
        Tween* m_selAnim = nullptr;
    };

    // Вкладка раздела в левой панели, под его названием
    class SubButton : public QAbstractButton
    {
    public:
        static constexpr int H = 30, Left = S16 + 20 + S12;
        SubButton(const QString& text, QWidget* parent) : QAbstractButton(parent)
        {
            setText(text);
            setAccessibleName(text);
            setCheckable(true);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setFixedHeight(H);
            m_hoverAnim = new Tween(this, &m_hover, 120);
            // Кнопка появляется у правого края, когда курсор над вкладкой. С клавиатуры — Delete, как у строк
            reset = new ResetButton(TXT("Вернуть всю вкладку к значениям по умолчанию"), this);
            reset->setAccessibleName(reset->toolTip() + QStringLiteral(": ") + text);
            reset->setFocusPolicy(Qt::NoFocus);
            reset->hide();
        }
        ResetButton* reset = nullptr;
        std::function<bool()> canReset;
        QSize sizeHint() const override { return {Left + QFontMetrics(SetUi::font(Font::Nav)).horizontalAdvance(text()) + ResetW + S4, H}; }
        void setMark(bool on)
        {
            if (on == m_mark)
                return;
            m_mark = on;
            setToolTip(!on ? QString() : !canReset || canReset() ? TXT("Есть изменённые настройки") : TXT("Изменены только ваши личные списки. Сбросить их можно внутри вкладки"));
            setAccessibleDescription(toolTip());
            offerReset();
            update();
        }

    protected:
        void enterEvent(QEnterEvent*) override
        {
            m_over = true;
            offerReset();
            m_hoverAnim->to(1);
        }
        void leaveEvent(QEvent*) override
        {
            m_over = false;
            offerReset();
            m_hoverAnim->to(0);
        }
        void keyPressEvent(QKeyEvent* e) override
        {
            if (e->key() == Qt::Key_Delete && m_mark && canReset && canReset())
                reset->click();
            else
                QAbstractButton::keyPressEvent(e);
        }
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(Left - S12, 1, 0, -1);
            g.setPen(Qt::NoPen);
            g.setBrush(isChecked() ? p.pressed : alpha(p.hover, int(p.hover.alpha() * m_hover)));
            g.drawRoundedRect(r, 6, 6);
            g.setFont(SetUi::font(Font::Nav));
            g.setPen(isChecked() ? p.text : mix(p.subText, p.text, m_hover));
            const QRectF tr(Left, r.top(), width() - Left - ResetW, r.height());
            const QString t = g.fontMetrics().elidedText(text(), Qt::ElideRight, int(tr.width()));
            g.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, t);
            if (!reset->isHidden())
                reset->setShown(m_hover);
            if (m_mark)
            {
                g.setPen(Qt::NoPen);
                g.setBrush(p.subText);
                g.drawEllipse(QPointF(Left + g.fontMetrics().horizontalAdvance(t) + 6, r.center().y() - 5), 2.5, 2.5);
            }
            if (hasFocus())
                SetUi::drawFocusRing(g, r.adjusted(3, 2, -3, -2), 4);
        }

    private:
        static constexpr int ResetW = 28;
        void offerReset()
        {
            const bool on = m_over && m_mark && canReset && canReset(); // только личное (скрытые значки, города): остаётся точка
            if (on)
            {
                reset->setGeometry(width() - ResetW - 1, (H - ResetW) / 2, ResetW, ResetW); // у правого края: рядом с названием её легко задеть
                reset->setShown(SetUi::animationsEnabled() ? m_hover : 1);
            }
            reset->setVisible(on);
        }
        qreal m_hover = 0;
        bool m_mark = false, m_over = false;
        Tween* m_hoverAnim = nullptr;
    };

    // Список вкладок раздела: раскрывается по высоте
    class SubList : public QWidget
    {
    public:
        explicit SubList(QWidget* parent) : QWidget(parent)
        {
            auto* v = new QVBoxLayout(m_in); // сам список всегда полной высоты, раскрытие только открывает его
            v->setContentsMargins(0, 0, 0, S4);
            v->setSpacing(0);
            setFixedHeight(0);
            hide();
            m_anim.setDuration(160);
            m_anim.setEasingCurve(QEasingCurve::OutCubic);
            connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& h) {
                setFixedHeight(h.toInt());
                if (parentWidget() && parentWidget()->layout())
                    parentWidget()->layout()->activate(); // разделы ниже сдвигаются тем же кадром
            });
            connect(&m_anim, &QVariantAnimation::finished, this, [this] { setVisible(m_open); });
        }
        SubButton* add(const QString& title)
        {
            auto* b = new SubButton(title, m_in);
            m_in->layout()->addWidget(b);
            m_group->addButton(b); // своя группа: autoExclusive ищет по всем вложенным и снимал бы выбор с разделов
            buttons.append(b);
            return b;
        }
        void open(bool on)
        {
            on = on && !buttons.isEmpty();
            if (on == m_open)
                return;
            m_open = on;
            const int full = on ? int(buttons.size()) * SubButton::H + S4 : 0;
            m_anim.stop();
            if (!window()->isVisible() || !SetUi::animationsEnabled())
            {
                setFixedHeight(full);
                setVisible(on);
                return;
            }
            setVisible(true);
            m_anim.setStartValue(height());
            m_anim.setEndValue(full);
            m_anim.start();
        }
        QList<SubButton*> buttons;

    protected:
        void resizeEvent(QResizeEvent*) override { m_in->setGeometry(0, 0, width(), int(buttons.size()) * SubButton::H + S4); }

    private:
        bool m_open = false;
        QWidget* m_in = new QWidget(this);
        QButtonGroup* m_group = new QButtonGroup(this);
        QVariantAnimation m_anim;
    };

    // Фон левой панели и линия справа
    class NavPanel : public QWidget
    {
    public:
        using QWidget::QWidget;

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter g(this);
            g.fillRect(rect(), pal().navFill);
            g.fillRect(QRect(width() - 1, 0, 1, height()), pal().divider);
        }
    };

    // Нижняя полоса с кнопками: линия сверху
    class BottomBar : public QWidget
    {
    public:
        using QWidget::QWidget;

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter g(this);
            g.fillRect(QRect(0, 0, width(), 1), pal().divider);
        }
    };

    // Результат поиска: название (найденное подсвечено) и «раздел · пояснение»
    class ResultItem : public QAbstractButton
    {
    public:
        ResultItem(const QString& title, const QString& sub, const QStringList& terms, QWidget* parent = nullptr)
            : QAbstractButton(parent), m_sub(sub), m_terms(terms)
        {
            setText(title);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setToolTip(sub);
            setAccessibleName(title);
            setAccessibleDescription(sub);
            m_hoverAnim = new Tween(this, &m_hover, 120);
        }
        QSize sizeHint() const override { return {360, 58}; }

    protected:
        void enterEvent(QEnterEvent*) override { m_hoverAnim->to(1); }
        void leaveEvent(QEvent*) override { m_hoverAnim->to(0); }
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(3, 2, -3, -2);
            g.setPen(Qt::NoPen);
            g.setBrush(alpha(p.hover, int(p.hover.alpha() * (m_hover + (hasFocus() ? 1 : 0)))));
            g.drawRoundedRect(r, 6, 6);
            if (property("picked").toBool())
            {
                g.setBrush(p.hover);
                g.drawRoundedRect(r, 6, 6);
                SetUi::drawFocusRing(g, r, 6);
            }

            const QFont tf = SetUi::font(Font::RowTitle);
            QFont hf = tf;
            hf.setWeight(QFont::DemiBold);
            const QFontMetrics fm(tf), hm(hf);
            const int x0 = S16, w = width() - S16 - 40;
            const int ty = 9;
            // Название: первое совпадение — акцентом и жирнее
            const QString t = fm.elidedText(text(), Qt::ElideRight, w);
            int pos = -1, len = 0;
            for (const QString& term : m_terms)
                if ((pos = int(t.indexOf(term, 0, Qt::CaseInsensitive))) >= 0)
                {
                    len = int(term.size());
                    break;
                }
            int x = x0;
            auto part = [&](const QString& s, bool hi) {
                g.setFont(hi ? hf : tf);
                g.setPen(hi ? p.accentText : p.text);
                g.drawText(QRect(x, ty, w, fm.height() + 2), Qt::AlignLeft | Qt::AlignVCenter, s);
                x += (hi ? hm : fm).horizontalAdvance(s);
            };
            if (pos < 0)
                part(t, false);
            else
            {
                part(t.left(pos), false);
                part(t.mid(pos, len), true);
                part(t.mid(pos + len), false);
            }
            g.setFont(SetUi::font(Font::RowDesc));
            g.setPen(p.subText);
            const QFontMetrics sm(g.font());
            g.drawText(QRect(x0, ty + fm.height() + 4, w, sm.height() + 2), Qt::AlignLeft | Qt::AlignVCenter,
                       sm.elidedText(m_sub, Qt::ElideRight, w));
            // Стрелка «›»
            g.setPen(QPen(p.subText, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF c(width() - 22.0, height() / 2.0);
            const QPointF pts[3] = {c + QPointF(-2.5, -5), c + QPointF(2.5, 0), c + QPointF(-2.5, 5)};
            g.drawPolyline(pts, 3);
        }

    private:
        QString m_sub;
        QStringList m_terms;
        qreal m_hover = 0;
        Tween* m_hoverAnim = nullptr;
    };

    // Подсветка одного элемента внутри большой строки-списка («Элементы панели»): вспыхнула и погасла
    class ElementFlash : public QWidget
    {
    public:
        explicit ElementFlash(QWidget* target) : QWidget(target)
        {
            setObjectName(QStringLiteral("elementFlash"));
            setAttribute(Qt::WA_TransparentForMouseEvents);
            setGeometry(target->rect());
            raise();
            show();
            auto* a = new QVariantAnimation(this);
            a->setDuration(animationsEnabled() ? 1800 : 1200);
            a->setStartValue(1.0);
            a->setKeyValueAt(0.6, 1.0);
            a->setEndValue(animationsEnabled() ? 0.0 : 1.0); // без анимации — просто постоит и исчезнет
            connect(a, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                m_k = v.toReal();
                update();
            });
            connect(a, &QVariantAnimation::finished, this, &QWidget::deleteLater);
            a->start();
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            g.setPen(Qt::NoPen);
            g.setBrush(alpha(pal().accent, int(56 * m_k)));
            g.drawRoundedRect(QRectF(rect()), 6, 6);
        }

    private:
        qreal m_k = 1;
    };

    const QString PanelElement = QStringLiteral("taskbar.kind."); // элемент панели в поиске: «taskbar.kind.netspeed»

    QPixmap searchIcon(const QColor& c)
    {
        const qreal dpr = qApp->devicePixelRatio();
        QPixmap pm(QSize(16, 16) * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(c, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(6.5, 6.5), 4.5, 4.5);
        p.drawLine(QPointF(10, 10), QPointF(14, 14));
        return pm;
    }
}

// Смена раздела: снимок новой страницы проявляется со сдвигом вверх. Анимируется только этот слой.
constexpr int CaptionH = 36, EdgeGrip = 6;

// Кнопка заголовка: 0 — свернуть, 1 — развернуть, 2 — закрыть
class CaptionButton : public QAbstractButton
{
public:
    CaptionButton(int kind, const QString& name, QWidget* parent) : QAbstractButton(parent), m_kind(kind)
    {
        setFixedSize(44, CaptionH);
        setFocusPolicy(Qt::NoFocus);
        setAccessibleName(name);
        m_anim = new Tween(this, &m_hover, 120);
    }

protected:
    void enterEvent(QEnterEvent*) override { m_anim->to(1); }
    void leaveEvent(QEvent*) override { m_anim->to(0); }
    void paintEvent(QPaintEvent*) override
    {
        const Palette& c = pal();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal k = qMin(1.0, m_hover + (isDown() ? 0.3 : 0.0));
        const QColor plate = m_kind == 2 ? QColor(196, 43, 28) : c.light ? QColor(0, 0, 0) : QColor(255, 255, 255);
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(plate, qRound((m_kind == 2 ? 255 : 26) * k)));
        p.drawRoundedRect(QRectF(rect()).adjusted(3, 4, -3, -4), 6, 6);
        p.setPen(QPen(m_kind == 2 ? mix(c.text, QColor(Qt::white), k) : c.text, 1.2, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        const QPointF o = QRectF(rect()).center();
        if (m_kind == 0)
            p.drawLine(o + QPointF(-5, 0), o + QPointF(5, 0));
        else if (m_kind == 1)
            p.drawRoundedRect(QRectF(o.x() - 4.5, o.y() - 4.5, 9, 9), 1.5, 1.5);
        else
        {
            p.drawLine(o + QPointF(-4.5, -4.5), o + QPointF(4.5, 4.5));
            p.drawLine(o + QPointF(-4.5, 4.5), o + QPointF(4.5, -4.5));
        }
    }

private:
    int m_kind;
    qreal m_hover = 0;
    Tween* m_anim;
};

// Полоса заголовка: значок, название, кнопки. Тянут и растягивают окно через nativeEvent
class CaptionBar : public QWidget
{
public:
    explicit CaptionBar(QWidget* w) : QWidget(w)
    {
        auto* l = new QHBoxLayout(this);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(0);
        l->addStretch(1);
        const QString names[3] = {TXT("Свернуть"), TXT("Развернуть"), TXT("Закрыть")};
        for (int i = 0; i < 3; ++i)
            l->addWidget(buttons[i] = new CaptionButton(i, names[i], this));
    }
    CaptionButton* buttons[3] = {};

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        QApplication::windowIcon().paint(&p, QRect(S16, (height() - 16) / 2, 16, 16));
        p.setFont(SetUi::font(Font::Small));
        p.setPen(pal().text);
        p.drawText(QRect(S16 + 16 + S8, 0, width() - 200, height()), Qt::AlignLeft | Qt::AlignVCenter, window()->windowTitle());
    }
};

class PageFade : public QWidget
{
public:
    explicit PageFade(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
        m_anim = new QVariantAnimation(this);
        m_anim->setDuration(180);
        m_anim->setEasingCurve(QEasingCurve::OutCubic);
        m_anim->setStartValue(0.0);
        m_anim->setEndValue(1.0);
        connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_t = v.toReal();
            update();
        });
        connect(m_anim, &QVariantAnimation::finished, this, &QWidget::hide);
    }
    void play(const QPixmap& pm)
    {
        m_pix = pm;
        m_t = 0;
        raise();
        show();
        m_anim->stop();
        m_anim->start();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source); // под слоем уже новая страница: заменяем её, а не красим поверх
        p.fillRect(rect(), pal().windowFill);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setOpacity(m_t);
        p.drawPixmap(QPointF(0, (1 - m_t) * 10), m_pix);
    }

private:
    QVariantAnimation* m_anim;
    QPixmap m_pix;
    qreal m_t = 1;
};

SettingsWindow::SettingsWindow()
{
    setWindowTitle(TXT("Настройки меню «Пуск»"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint);
    setAttribute(Qt::WA_TranslucentBackground); // фон кладём сами: он прозрачный настолько же, насколько меню
    SetUi::installHoverGlow();
    if (!qEnvironmentVariableIsSet("STARTMENU_SHOT_KEEP")) // для снимков (--side-demo): оставить настройки из памяти
        Settings::get().load();
    updatePalette();
    setFont(SetUi::font(Font::Body));

    m_ctx = new SettingsContext(this);
    connect(m_ctx, &SettingsContext::saved, this, &SettingsWindow::refreshLook); // сменилась тема или акцент — перекрасить окно
    connect(m_ctx, &SettingsContext::edited, this, [this] {
        refreshLook();
        // Ползунок фона ведут здесь — меню и панель идут за ним сразу
        const Settings& s = Settings::get();
        const unsigned now = Settings::packBackground(s.opacity, s.taskbarOpacity, s.blurRadius);
        if (std::exchange(m_sentBack, now) == now || testAttribute(Qt::WA_DontShowOnScreen))
            return;
#ifdef _WIN32
        if (WinShell::postLive(WinShell::LiveMenu, now) == 0) // открытое меню само передаст панели
            if (const HWND bar = FindWindowW(nullptr, L"StartMenu Taskbar"))
                PostMessageW(bar, WinShell::liveMessage(), now, 0);
#endif
    });
    m_sentBack = Settings::packBackground(Settings::get().opacity, Settings::get().taskbarOpacity, Settings::get().blurRadius);
    m_underTimer = new QTimer(this);
    m_underTimer->setSingleShot(true);
    m_underTimer->setInterval(200);
    connect(m_underTimer, &QTimer::timeout, this, [this] {
        seeUnder();
        refreshLook();
    });
    connect(m_ctx, &SettingsContext::edited, this, &SettingsWindow::dropUndo); // после новой правки откат стёр бы и её
    connect(m_ctx, &SettingsContext::languageChangeRequested, this, &SettingsWindow::languageChanged);

    m_sections = allSections();
    for (const SectionDef& d : m_sections)
    {
        m_indexes.append(d.index ? d.index() : SectionIndex());
        m_pages.append(nullptr);
    }

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, CaptionH, 0, 0);
    root->setSpacing(0);
    root->addWidget(buildNav());
    auto* bar = new CaptionBar(this);
    m_caption = bar;
    connect(bar->buttons[0], &QAbstractButton::clicked, this, &QWidget::showMinimized);
    connect(bar->buttons[1], &QAbstractButton::clicked, this, &SettingsWindow::toggleFull);
    connect(bar->buttons[2], &QAbstractButton::clicked, this, &QWidget::close);

    auto* right = new QWidget;
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(0);
    auto* host = new QWidget;
    auto* hl = new QVBoxLayout(host);
    hl->setContentsMargins(0, 0, 0, 0);
    m_stack = new QStackedWidget;
    hl->addWidget(m_stack);
    m_fade = new PageFade(host);
    host->installEventFilter(this); // слой анимации — по размеру области страниц
    rv->addWidget(host, 1);
    rv->addWidget(buildBottomBar());
    root->addWidget(right, 1);

    // Страница результатов поиска
    m_results = new SettingsPage(TXT("Поиск по настройкам"));
    auto* box = new QWidget;
    m_resultsBox = new QVBoxLayout(box);
    m_resultsBox->setContentsMargins(0, 0, 0, 0);
    m_resultsBox->setSpacing(S8);
    m_results->addWidget(box);
    m_stack->addWidget(m_results);

    auto* find = new QShortcut(QKeySequence::Find, this);
    connect(find, &QShortcut::activated, this, [this] {
        m_search->setFocus(Qt::ShortcutFocusReason);
        m_search->selectAll();
    });

    auto* shut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    connect(shut, &QShortcut::activated, this, &QWidget::close);

    applyStyle();
    showSection(0, false);

    // Размер и место: у верхнего края экрана, чтобы не перекрывать меню предпросмотра снизу
    QSize size(1000, 720);
    setMinimumSize(820, 500);
    if (QScreen* s = QGuiApplication::primaryScreen())
    {
        const QRect r = s->availableGeometry();
        size = size.boundedTo(QSize(r.width() - 40, r.height() - 80));
        resize(size);
        move(r.center().x() - width() / 2, r.top() + 40);
    }
    else
        resize(size);
}

QWidget* SettingsWindow::buildNav()
{
    auto* nav = new NavPanel;
    m_navPanel = nav;
    auto* v = new QVBoxLayout(nav);
    v->setContentsMargins(S12, S16, S12, S16);
    v->setSpacing(2);

    m_search = new QLineEdit;
    m_search->setPlaceholderText(TXT("Найти настройку"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(32);
    m_search->setObjectName(QStringLiteral("search"));
    m_search->setAccessibleName(TXT("Найти настройку"));
    m_search->setAccessibleDescription(TXT("Поиск по всем разделам настроек. Стрелки вверх и вниз — выбрать, Enter — открыть, Esc — очистить"));
    m_search->installEventFilter(this);
    m_searchIcon = new QLabel(m_search); // лупа слева в поле (место под неё — padding-left в QSS)
    m_searchIcon->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_searchIcon->setFixedSize(16, 16);
    v->addWidget(m_search);
    v->addSpacing(S12);
    connect(m_search, &QLineEdit::textChanged, this, &SettingsWindow::runSearch);
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        // Enter — выбранный стрелками или первый результат
        const QList<QAbstractButton*> items = resultItems();
        if (!items.isEmpty())
            openSetting(items[qBound(0, m_pick, int(items.size()) - 1)]->property("rowId").toString(), true);
    });

    // Разделы с раскрытыми вкладками в низкое окно не влезают — список прокручивается
    auto* listHost = new QWidget;
    auto* list = new QVBoxLayout(listHost);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(2);
    m_navScroll = new QScrollArea;
    m_navScroll->setFrameShape(QFrame::NoFrame);
    m_navScroll->setFocusPolicy(Qt::NoFocus);
    m_navScroll->setWidgetResizable(true);
    m_navScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_navScroll->setWidget(listHost);
    m_navScroll->viewport()->setAutoFillBackground(false);
    listHost->setAutoFillBackground(false);

    int widest = 0;
    for (int i = 0; i < m_sections.size(); ++i)
    {
        if (!m_sections[i].group.isEmpty())
        {
            if (i > 0)
                list->addSpacing(S8);
            auto* head = new QLabel(m_sections[i].group);
            head->setObjectName(QStringLiteral("navGroup"));
            head->setFont(SetUi::font(Font::Small));
            head->setContentsMargins(S16, S4, 0, 2);
            widest = qMax(widest, head->sizeHint().width());
            list->addWidget(head);
        }
        auto* b = new NavButton(m_sections[i].title, m_sections[i].icon, nav);
        b->setToolTip(m_sections[i].title);
        b->setAccessibleName(m_sections[i].title);
        b->setAccessibleDescription(TXT("Раздел настроек"));
        widest = qMax(widest, b->sizeHint().width());
        connect(b, &QAbstractButton::clicked, this, [this, i] {
            if (!m_search->text().isEmpty())
            {
                m_current = i;     // очистка сама покажет этот раздел
                m_search->clear();
            }
            showSection(i);
        });
        m_nav.append(b);
        list->addWidget(b);
        auto* subs = new SubList(listHost);
        m_subs.append(subs);
        list->addWidget(subs);
    }
    list->addStretch(1);
    v->addWidget(m_navScroll, 1);
    v->addSpacing(S8);
    // Отбор поиска с видимым входом: «что я тут менял?» Кнопка пишет слово в поле поиска — там же его и отменить
    m_changedBtn = actionButton(TXT("Изменённые настройки"));
    m_changedBtn->setAccessibleDescription(TXT("Показать все настройки, отличающиеся от значений по умолчанию"));
    m_changedBtn->setToolTip(m_changedBtn->accessibleDescription());
    v->addWidget(m_changedBtn);
    widest = qMax(widest, m_changedBtn->sizeHint().width());
    connect(m_changedBtn, &QPushButton::clicked, this, [this] {
        const QString word = TXT("изменено");
        if (m_stack->currentWidget() == m_results && m_search->text() == word)
            m_search->clear(); // второе нажатие — назад в раздел
        else if (m_search->text() == word)
            runSearch(word);
        else
            m_search->setText(word);
    });
    // Ширина — по самому длинному названию раздела на текущем языке
    nav->setFixedWidth(qBound(NavWidth - 28, widest + 2 * S12 + 4, NavWidth + 60));
    return nav;
}

QWidget* SettingsWindow::buildBottomBar()
{
    auto* bar = new BottomBar;
    m_bottom = bar;
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(S24, S12, S24, S12);
    h->setSpacing(S8);
    auto* preview = actionButton(TXT("Показать меню"));
    m_previewBtn = preview;
    preview->setToolTip(TXT("Открыть меню, которое не закрывается само, чтобы видеть изменения"));
    preview->setAccessibleDescription(TXT("Открыть меню, которое не закрывается само, чтобы видеть изменения"));
    connect(preview, &QPushButton::clicked, this, &SettingsWindow::openPreview);
    h->addWidget(preview);
    h->addStretch(1);
    m_undoBtn = actionButton(TXT("Отменить сброс"));
    m_undoBtn->setAccessibleDescription(TXT("Вернуть настройки, которые были до сброса"));
    connect(m_undoBtn, &QPushButton::clicked, this, &SettingsWindow::undoReset);
    h->addWidget(m_undoBtn);
    m_undoBtn->hide();
    // «Сбросить всё» здесь нет: редкое и опасное живёт строкой в «Копии и переносе», не вплотную к сбросу раздела
    m_resetSection = actionButton(TXT("Сбросить раздел"));
    m_resetSection->setAccessibleDescription(TXT("Вернуть настройки открытого раздела к значениям по умолчанию"));
    connect(m_resetSection, &QPushButton::clicked, this, &SettingsWindow::resetSection);
    h->addWidget(m_resetSection);
    return bar;
}

SettingsPage* SettingsWindow::page(int index)
{
    if (index < 0 || index >= m_sections.size())
        return nullptr;
    if (!m_pages[index])
    {
        const SectionDef& d = m_sections[index];
        SettingsPage* p = d.create ? d.create(*m_ctx) : nullptr;
        if (!p)
            p = new SettingsPage(d.title);
        m_pages[index] = p;
        m_stack->addWidget(p);
        addCrossLinks(p);
        if (p->tabCount() > 1)
        {
            auto* subs = static_cast<SubList*>(m_subs[index]);
            int widest = 0;
            for (int k = 0; k < p->tabCount(); ++k)
            {
                SubButton* b = subs->add(p->tabTitle(k));
                widest = qMax(widest, b->sizeHint().width());
                b->setChecked(k == p->currentTab());
                b->canReset = [p, k] { return !p->resettable(k).isEmpty(); };
                connect(b->reset, &QAbstractButton::clicked, this, [this, index, k] { resetTab(index, k); });
                connect(b, &QAbstractButton::clicked, this, [this, p, index, k] {
                    if (!m_search->text().isEmpty())
                    {
                        m_current = index;
                        m_search->clear();
                    }
                    p->setTab(k);
                    showSection(index);
                });
            }
            m_navPanel->setFixedWidth(qBound(m_navPanel->width(), widest + 2 * S12, NavWidth + 60));
            connect(p, &SettingsPage::tabChanged, subs, [subs](int k) { subs->buttons[k]->setChecked(true); });
            connect(p, &SettingsPage::marksChanged, subs, [subs, p] {
                for (int k = 0; k < subs->buttons.size(); ++k)
                    subs->buttons[k]->setMark(p->tabMarked(k));
            });
        }
    }
    return m_pages[index];
}

// «Это задаётся там-то» в пояснении строки — с кнопкой туда
void SettingsWindow::addCrossLinks(SettingsPage* p)
{
    for (SettingRow* r : p->findChildren<SettingRow*>())
        if (r->matches(QStringLiteral("taskbar.clockWeather")))
        {
            // Город вводят в самом виджете, в меню: отсюда помогаем только включить его, пока он выключен
            QPushButton* go = actionButton(TXT("Включить виджет «Погода» →"));
            go->setObjectName(QStringLiteral("weatherCity"));
            go->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
            r->addBelow(go);
            m_ctx->showWhen(go, [](const Settings& s) { return s.widgetCfg(QStringLiteral("weather")).mode == 0; });
            connect(go, &QPushButton::clicked, this, [this] { openSetting(QStringLiteral("widgets.weather")); });
        }
}

void SettingsWindow::showSection(int index, bool animate)
{
    SettingsPage* p = page(index);
    if (!p)
        return;
    m_current = index;
    if (!m_nav[index]->isChecked())
        m_nav[index]->setChecked(true);
    openSubs(index);
    m_resetSection->setEnabled(m_sections[index].reset != nullptr);
    m_resetSection->setToolTip(m_sections[index].reset ? QString() : TXT("В этом разделе нечего сбрасывать"));
    switchTo(p, animate);
    updateUndo();
}

void SettingsWindow::openSubs(int index)
{
    for (int i = 0; i < m_subs.size(); ++i)
        static_cast<SubList*>(m_subs[i])->open(i == index);
    if (index >= 0)
        QTimer::singleShot(200, this, [this, index] { // в низком окне открытый раздел — на виду
            if (m_current == index && m_subs[index]->isVisible())
            {
                m_navScroll->ensureWidgetVisible(m_subs[index], 0, 0);
                m_navScroll->ensureWidgetVisible(m_nav[index], 0, m_sections[index].group.isEmpty() ? 0 : 28); // вместе с заголовком группы
            }
        });
}

void SettingsWindow::updateUndo()
{
    if (m_undoBtn)
        m_undoBtn->setVisible(m_before && (m_undoSection < 0 || (m_undoSection == m_current && m_stack->currentWidget() != m_results)));
}

void SettingsWindow::switchTo(QWidget* w, bool animate)
{
    if (m_stack->currentWidget() == w)
        return;
    // Фокус со скрытой страницы Qt переносит на первую вкладку новой — с рамкой, будто её выбрали
    if (QWidget* f = focusWidget(); f && qobject_cast<SettingsPage*>(m_stack->currentWidget()) && m_stack->currentWidget()->isAncestorOf(f))
        setFocus(Qt::OtherFocusReason);
    m_stack->setCurrentWidget(w);
    fixTabOrder(w);
    if (!animate || !animationsEnabled() || !isVisible())
        return;
    // Раскладка новой страницы должна быть готова до снимка
    for (int i = 0; i < 2; ++i)
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    m_fade->setGeometry(m_stack->geometry());
    m_fade->play(w->grab());
}

// Страницы создаются позже нижней полосы, поэтому по умолчанию Tab шёл бы «разделы → нижние кнопки → страница».
// При каждой смене страницы ставим порядок заново: последний раздел → контролы страницы по порядку → кнопки внизу.
void SettingsWindow::fixTabOrder(QWidget* page)
{
    if (!page || m_nav.isEmpty() || !m_previewBtn || !m_resetSection)
        return;
    QList<QWidget*> chain;
    for (QWidget* c : page->findChildren<QWidget*>())
        if ((c->focusPolicy() & Qt::TabFocus) && !c->focusProxy() && c->window() == window())   // скрытые Tab пропускает сам (свёрнутое «Дополнительно»)
            chain.append(c);
    chain.prepend(m_changedBtn);
    QList<QWidget*> left{m_search};
    for (int i = 0; i < m_nav.size(); ++i)
    {
        left.append(m_nav[i]);
        for (SubButton* b : std::as_const(static_cast<SubList*>(m_subs[i])->buttons))
            left.append(b);
    }
    chain = left + chain;
    chain.append({m_previewBtn, m_undoBtn, m_resetSection});
    for (int i = 1; i < chain.size(); ++i)
        QWidget::setTabOrder(chain[i - 1], chain[i]);
}

bool SettingsWindow::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_search && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape
        && !m_search->text().isEmpty())
    {
        m_search->clear();
        return true;
    }
    if (o == m_search && e->type() == QEvent::KeyPress && !m_search->text().isEmpty())
        if (const int key = static_cast<QKeyEvent*>(e)->key(); key == Qt::Key_Up || key == Qt::Key_Down)
        {
            pickResult(key == Qt::Key_Down ? 1 : -1);
            return true;
        }
    if (o == m_search && e->type() == QEvent::Resize)
        m_searchIcon->move(11, (m_search->height() - 16) / 2);
    if (m_fade && o == m_fade->parentWidget() && e->type() == QEvent::Resize)
        m_fade->setGeometry(m_stack->geometry());
    return QWidget::eventFilter(o, e);
}

QList<QAbstractButton*> SettingsWindow::resultItems() const
{
    QList<QAbstractButton*> out;
    for (QAbstractButton* b : m_results->findChildren<QAbstractButton*>())
        if (!b->property("rowId").toString().isEmpty())
            out.append(b);
    return out;
}

void SettingsWindow::pickResult(int by)
{
    if (m_stack->currentWidget() != m_results)
        runSearch(m_search->text()); // строку уже открыли — вернуть список
    const QList<QAbstractButton*> items = resultItems();
    if (items.isEmpty())
        return;
    m_pick = m_pick < 0 ? 0 : qBound(0, m_pick + by, int(items.size()) - 1);
    for (int i = 0; i < items.size(); ++i)
    {
        items[i]->setProperty("picked", i == m_pick);
        items[i]->update();
    }
    if (m_pick == 0)
        m_results->scrollArea()->verticalScrollBar()->setValue(0);
    else
        m_results->scrollArea()->ensureWidgetVisible(items[m_pick], 0, S24);
}

void SettingsWindow::focusRow(SettingRow* row)
{
    const auto usable = [this](QWidget* w) {
        return (w->focusPolicy() & Qt::TabFocus) && !w->focusProxy() && w->isEnabled() && w->isVisibleTo(this) && !w->property("rowReset").toBool();
    };
    QList<QWidget*> own;
    for (QWidget* from : {row->control(), static_cast<QWidget*>(row)})
    {
        if (!from || !own.isEmpty())
            continue;
        if (usable(from))
            own.append(from);
        for (QWidget* w : from->findChildren<QWidget*>())
            if (usable(w))
                own.append(w);
    }
    QWidget* target = own.isEmpty() ? nullptr : own.first();
    for (QWidget* w : std::as_const(own)) // в наборе карточек — выбранная
        if (const auto* b = qobject_cast<QAbstractButton*>(w); b && b->isChecked())
        {
            target = w;
            break;
        }
    // Строка погашена или без своих элементов — берём ближайший ниже неё
    if (!target)
    {
        QWidget* page = m_stack->currentWidget();
        const int top = row->mapTo(page, QPoint()).y();
        int best = INT_MAX;
        for (QWidget* w : page->findChildren<QWidget*>())
            if (const int y = w->mapTo(page, QPoint()).y(); usable(w) && y >= top && y < best)
            {
                best = y;
                target = w;
            }
    }
    if (target)
        target->setFocus(Qt::TabFocusReason);
}

int SettingsWindow::sectionOf(const QString& rowId)
{
    for (int i = 0; i < m_indexes.size(); ++i)
        for (const SettingInfo& info : m_indexes[i].list())
            if (info.id == rowId)
                return i;
    // Строки, которых нет в индексе, но раздел уже создан
    for (int i = 0; i < m_pages.size(); ++i)
        if (m_pages[i])
            for (SettingRow* r : m_pages[i]->findChildren<SettingRow*>())
                if (r->matches(rowId))
                    return i;
    return -1;
}

void SettingsWindow::runSearch(const QString& text)
{
    namespace S = SettingsSearch;
    const QString q = S::normalize(text);
    if (q.isEmpty())
    {
        if (m_current >= 0)
            showSection(m_current);
        return;
    }
    if (S::asksChanged(q))
        return showChanged();
    const S::Query query = S::parse(q);
    QStringList terms; // что подсветить в названиях
    for (const S::Word& w : query.need + query.optional)
    {
        terms << w.raw;
        terms << w.stems;
    }

    struct Hit
    {
        int section;
        SettingInfo info;
        int score;
    };
    QList<Hit> hits, similar; // similar — похожее, на случай когда точного нет
    const bool removing = asksRemove(query);
    auto consider = [&](int si, const SettingInfo& info) {
        const S::Doc doc{S::normalize(info.title), S::normalize(m_sections[si].title), S::normalize(info.keywords),
                         S::normalize(info.scope + QLatin1Char(' ') + info.desc), S::normalize(S::extraFor(info.id))};
        if (int score = S::score(query, doc); score >= 0)
        {
            // Убирать можно только включённое: такие виджеты — первыми
            if (const QString id = widgetOfRow(info.id); removing && !id.isEmpty() && Settings::get().widgetCfg(id).mode != 0)
                score += 20;
            hits.append({si, info, score});
        }
        else if (const int close = S::closeness(query, doc); close > 0)
            similar.append({si, info, close});
    };
    QSet<QString> seen;
    // Страницы создаём все: что строка скрыта условием, видно только по ней самой
    for (int si = 0; si < m_sections.size(); ++si)
        page(si);
    // Строки, скрытые зависимостью (например, «напоминать снова», когда нечего напоминать), не показываем
    for (SettingsPage* pg : m_pages)
        if (pg)
            for (SettingRow* r : pg->findChildren<SettingRow*>())
                if (r->isHidden())
                {
                    seen.insert(r->id());
                    for (const QString& a : r->aliases())
                        seen.insert(a);
                }
    for (int si = 0; si < m_indexes.size(); ++si)
        for (const SettingInfo& info : m_indexes[si].list())
            if (!seen.contains(info.id))
            {
                seen.insert(info.id);
                consider(si, info);
            }
    // Уже созданные разделы: строки, которые не попали в индекс
    for (int si = 0; si < m_pages.size(); ++si)
        if (m_pages[si])
            for (SettingRow* r : m_pages[si]->findChildren<SettingRow*>())
                if (!r->id().isEmpty() && !seen.contains(r->id()))
                {
                    seen.insert(r->id());
                    consider(si, {r->id(), r->title(), r->description(), r->keywords()});
                }
    // Элементы панели — каждый отдельным результатом: по названию («скорость интернета») человек ищет его, а не список
    for (int si = 0; si < m_sections.size(); ++si)
        if (m_sections[si].id == QLatin1String("taskbar"))
            for (const Taskbar::Kind& k : Taskbar::kinds())
                consider(si, {PanelElement + k.id, k.title, k.desc, k.words, TXT("На панели")});
    // Набрано не в той раскладке («gfytkm» = «панель») — ищем как задумано
    if (hits.isEmpty() && !m_swapped)
        for (const QString& v : SearchExtras::variants(text.trimmed()))
            if (S::normalize(v) != q)
            {
                m_swapped = true;
                runSearch(v);
                m_swapped = false;
                if (m_found)
                    return;
            }
    m_found = !hits.isEmpty();
    const auto byScore = [](const Hit& a, const Hit& b) { return a.score > b.score; };
    std::stable_sort(hits.begin(), hits.end(), byScore);

    constexpr int Shown = 60, Similar = 8; // длиннее список бесполезен: проще уточнить запрос
    QString header = hits.size() > Shown ? TXT("Показано %1 из %2 — уточните запрос").arg(Shown).arg(hits.size()) : TXT("Найдено: %1").arg(hits.size());
    if (hits.isEmpty() && !similar.isEmpty())
    {
        std::stable_sort(similar.begin(), similar.end(), byScore);
        hits = similar.mid(0, Similar);
        header = TXT("Точного совпадения нет. Похожее:");
    }
    QList<Found> found;
    for (const Hit& h : hits.mid(0, Shown))
        found.append(describe(h.section, h.info));
    showResults(header, found, terms, TXT("Ничего не нашлось. Попробуйте другое слово."));
}

void SettingsWindow::showChanged()
{
    QList<Found> found;
    QSet<QString> seen;
    for (int si = 0; si < m_sections.size(); ++si)
        for (SettingRow* r : page(si)->findChildren<SettingRow*>())
        {
            if (!r->isModified() || r->isHidden() || r->id().isEmpty() || seen.contains(r->id()))
                continue;
            seen.insert(r->id());
            SettingInfo info{r->id(), r->title(), {}, {}, {}};
            for (const SettingInfo& i : m_indexes[si].list())
                if (i.id == r->id())
                    info.scope = i.scope; // «Микшер · …»: названия строк повторяются
            found.append(describe(si, info));
        }
    showResults(TXT("Изменённые настройки: %1").arg(found.size()), found, {}, TXT("Всё по умолчанию: изменённых настроек нет."));
}

// Строка результата: под названием — путь, по нему настройку найдут и без поиска
SettingsWindow::Found SettingsWindow::describe(int section, const SettingInfo& info)
{
    QString sub = m_sections[section].title;
    const bool element = info.id.startsWith(PanelElement); // лежит внутри строки «Элементы панели»
    if (const SettingsPage* pg = page(section))
        for (const SettingRow* r : pg->findChildren<SettingRow*>())
            if (r->matches(element ? QStringLiteral("taskbar.items") : info.id))
            {
                if (const QString path = pg->pathOf(r); !path.isEmpty())
                    sub += QStringLiteral(" › ") + path;
                if (element)
                    sub += QStringLiteral(" › ") + r->title();
            }
    QStringList notes{info.desc};
    if (const QString id = widgetOfRow(info.id); !id.isEmpty())
    {
        // Одна фраза на все виджеты; у включённого — впереди, чтобы не обрезалась
        const QString how = TXT("Убрать: выключите здесь или правый щелчок по виджету");
        notes.insert(Settings::get().widgetCfg(id).mode != 0 ? 0 : notes.size(), how);
    }
    for (const QString& n : std::as_const(notes))
        if (!n.isEmpty())
            sub += QStringLiteral(" · ") + n;
    return {info.id, info.scope.isEmpty() ? info.title : info.scope + QStringLiteral(" · ") + info.title, sub};
}

void SettingsWindow::showResults(const QString& header, const QList<Found>& found, const QStringList& terms, const QString& empty)
{
    // Пересобрать список
    m_pick = -1;
    while (QLayoutItem* it = m_resultsBox->takeAt(0))
    {
        delete it->widget();
        delete it;
    }
    if (found.isEmpty())
    {
        auto* none = new QLabel(empty);
        none->setObjectName(QStringLiteral("sub"));
        none->setWordWrap(true);
        m_resultsBox->addWidget(none);
    }
    else
    {
        auto* g = new SettingGroup(header);
        for (const Found& f : found)
        {
            auto* item = new ResultItem(f.name, f.sub, terms);
            const QString id = f.id;
            item->setProperty("rowId", id);
            // Фокус на строке бывает только с клавиатуры (Tab и пробел)
            connect(item, &QAbstractButton::clicked, this, [this, id, item] { openSetting(id, item->hasFocus()); });
            g->addWidget(item, false);
        }
        m_resultsBox->addWidget(g);
    }
    switchTo(m_results, m_stack->currentWidget() != m_results);
    m_results->scrollArea()->verticalScrollBar()->setValue(0);
    m_resetSection->setEnabled(false);
    updateUndo();
    // Ищем по всем разделам — ни один не подсвечен
    openSubs(-1);
    if (m_current >= 0 && m_nav[m_current]->isChecked())
    {
        m_nav[m_current]->setAutoExclusive(false);
        m_nav[m_current]->setChecked(false);
        m_nav[m_current]->setAutoExclusive(true);
    }
}

// «Элементы панели» открыть, список выключенных раскрыть, нужный элемент показать и подсветить
void SettingsWindow::openPanelElement(const QString& kindId)
{
    const int si = sectionOf(QStringLiteral("taskbar.items"));
    const Taskbar::Kind* kind = Taskbar::kind(kindId);
    if (si < 0 || !kind)
        return;
    showSection(si);
    SettingsPage* p = m_pages[si];
    SettingRow* row = nullptr;
    for (SettingRow* r : p->findChildren<SettingRow*>())
        if (r->matches(QStringLiteral("taskbar.items")))
            row = r;
    if (!row || !row->control())
        return;
    p->scrollToWidget(row, false);
    const QString name = TXT("Показывать на панели: %1").arg(kind->title);
    QWidget* list = row->control();
    const auto find = [list, name]() -> Toggle* {
        for (Toggle* t : list->findChildren<Toggle*>())
            if (t->accessibleName() == name && t->isVisibleTo(list))
                return t;
        return nullptr;
    };
    if (!find())
        for (QPushButton* more : list->findChildren<QPushButton*>())
            if (more->isCheckable() && more->isVisibleTo(list)) // «Ещё элементы (N)»
                more->setChecked(true);
    Toggle* toggle = find();
    if (!toggle)
        return;
    QPointer<Toggle> guard(toggle);
    QPointer<SettingsPage> pg(p);
    QTimer::singleShot(animationsEnabled() ? 120 : 0, this, [guard, pg] {
        if (!guard || !pg)
            return;
        pg->scrollToWidget(guard->parentWidget());
        guard->setFocus(Qt::TabFocusReason);
        new ElementFlash(guard->parentWidget());
    });
}

void SettingsWindow::openSetting(const QString& rowId, bool focus)
{
    if (rowId.startsWith(PanelElement))
        return openPanelElement(rowId.mid(PanelElement.size()));
    const int si = sectionOf(rowId);
    if (si < 0)
        return;
    showSection(si);
    SettingsPage* p = m_pages[si];
    SettingRow* row = nullptr;
    for (SettingRow* r : p->findChildren<SettingRow*>())
        if (r->matches(rowId))
            row = r;
    if (!row)
        return;
    QPointer<SettingRow> guard(row);
    QPointer<SettingsPage> pg(p);
    // Сначала дать странице появиться, потом прокрутить и подсветить
    p->scrollToWidget(row, false); // нужная вкладка и группа — сразу, без мелькания прежней
    QTimer::singleShot(animationsEnabled() ? 120 : 0, this, [this, guard, pg, focus] {
        if (!guard || !pg)
            return;
        pg->scrollToWidget(guard);
        if (guard->isVisibleTo(pg))
            QTimer::singleShot(animationsEnabled() ? 220 : 0, guard, [this, guard, focus] {
                if (!guard)
                    return;
                guard->flash();
                if (focus)
                    focusRow(guard);
            });
    });
}

void SettingsWindow::applyStyle()
{
    const Palette& p = pal();
    QPalette qp;
    qp.setColor(QPalette::Window, p.window);
    qp.setColor(QPalette::WindowText, p.text);
    qp.setColor(QPalette::Base, p.control);
    qp.setColor(QPalette::AlternateBase, p.card);
    qp.setColor(QPalette::Text, p.text);
    qp.setColor(QPalette::Button, p.control);
    qp.setColor(QPalette::ButtonText, p.text);
    qp.setColor(QPalette::Highlight, p.accentFill);
    qp.setColor(QPalette::HighlightedText, p.onAccent);
    qp.setColor(QPalette::ToolTipBase, p.card);
    qp.setColor(QPalette::ToolTipText, p.text);
    qp.setColor(QPalette::PlaceholderText, p.subText);
    qp.setColor(QPalette::Link, p.accentText);
    for (QPalette::ColorRole r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        qp.setColor(QPalette::Disabled, r, p.disabledText);
    // Сначала стили, потом цвета: при смене стилей Qt возвращает окну прежние цвета, и фон оставался от старой темы
    setStyleSheet(SetUi::styleSheet());
    setPalette(qp);
    m_searchIcon->setPixmap(searchIcon(p.subText));
#ifdef _WIN32
    // Заголовок окна в цвет темы (Windows 10 2004+ / 11)
    const BOOL dark = p.light ? FALSE : TRUE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
#endif
    update();
}

void SettingsWindow::reloadFromDisk()
{
    Settings& s = Settings::get();
    if (m_ctx->pending()) // своя правка ещё не записана: берём только места островков, остальное не затираем
    {
        Settings disk = s;
        disk.load();
        s.taskbarItems2 = disk.taskbarItems2; // этот состав меняют только на самой второй панели
        s.taskbarItems2Set = disk.taskbarItems2Set;
        for (TaskbarItem& it : s.taskbarItems)
            for (const TaskbarItem& d : std::as_const(disk.taskbarItems))
                if (d.instanceId == it.instanceId)
                {
                    it.anchor = d.anchor;
                    it.dx = d.dx;
                }
        return;
    }
    const QList<TaskbarItem> was = s.taskbarItems;
    s.load();
    if (s.taskbarItems == was) // панель после сброса сама досаживает островки — «Отменить сброс» при этом остаётся
        dropUndo(); // меню поменяло настройки — это тоже новая правка
    m_ctx->refreshAll();
    m_sentBack = Settings::packBackground(s.opacity, s.taskbarOpacity, s.blurRadius);
    refreshLook();
}

void SettingsWindow::lookFromMenu(unsigned packed)
{
    m_sentBack = packed;
    Settings::get().takeBackground(packed);
    Settings::get().apply();
    refreshLook();
}

void SettingsWindow::seeUnder()
{
#ifdef _WIN32
    if (!isVisible() || isMinimized() || testAttribute(Qt::WA_DontShowOnScreen))
        return;
    const HWND h = reinterpret_cast<HWND>(winId());
    RECT r{};
    if (!GetWindowRect(h, &r) || !SetWindowDisplayAffinity(h, 0x11 /*WDA_EXCLUDEFROMCAPTURE*/)) // окно остаётся на экране, но в снимок не попадает
        return;
    DwmFlush();
    if (const QColor c = WinShell::screenMean(QRect(r.left, r.top, r.right - r.left, r.bottom - r.top)); c.isValid())
        m_under = c;
    SetWindowDisplayAffinity(h, WDA_NONE);
#endif
}

void SettingsWindow::refreshLook()
{
    double dense = Theme::PanelBg.a / 255.0;
    const bool shot = testAttribute(Qt::WA_DontShowOnScreen);
    if (shot) // снимки: окно сплошное, если не попросили иначе
    {
        dense = qEnvironmentVariableIsSet("STARTMENU_SHOT_GLASS") ? qEnvironmentVariableIntValue("STARTMENU_SHOT_GLASS") / 100.0 : 1.0;
        m_under = QColor(qEnvironmentVariable("STARTMENU_SHOT_UNDER"));
    }
    const QColor base = Theme::Light ? QColor(0xE9, 0xEB, 0xF0) : QColor(0x17, 0x18, 0x1C);
    const QColor back = Theme::sunk(m_under, base, dense);
    m_pale = dense < 0.9 && m_under.isValid() && (Theme::Light ? Settings::wantsPale(back, m_pale) : Settings::wantsDeep(back, m_pale));
    // Кадр «до» — только если цвета правда сменятся
    QPixmap before;
    if (isVisible() && !shot && Settings::get().themeFade && Theme::motion() && (Theme::Light != m_pale) != pal().light)
    {
        m_noBack = true;
        before = grab();
        m_noBack = false;
    }
    SetUi::setGlass(dense, m_pale, m_under);
    if (updatePalette())
        applyStyle();
    if (!shot && std::exchange(m_blurOn, dense < 0.995) != (dense < 0.995))
        WinShell::setAcrylic(this, dense < 0.995, QColor(0, 0, 0, 1), true);
    update();
    if (!before.isNull())
        new LookFade(this, before);
}

void SettingsWindow::paintEvent(QPaintEvent*)
{
    if (m_noBack)
        return;
    QPainter p(this);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), pal().windowFill);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    if (const QWidget* nav = layout()->itemAt(0)->widget()) // левая полоса — до самого верха
    {
        p.fillRect(QRect(0, 0, nav->width(), CaptionH), pal().navFill);
        p.fillRect(QRect(nav->width() - 1, 0, 1, CaptionH), pal().divider);
    }
}

int SettingsWindow::hitAt(const QPoint& global) const
{
    const QPoint at = mapFromGlobal(global);
    if (!rect().contains(at))
        return 0;
#ifdef _WIN32
    if (m_normal.isNull())
    {
        const bool l = at.x() < EdgeGrip, r = at.x() >= width() - EdgeGrip, t = at.y() < EdgeGrip, b = at.y() >= height() - EdgeGrip;
        if (t || b || l || r)
            return t ? (l ? HTTOPLEFT : r ? HTTOPRIGHT : HTTOP) : b ? (l ? HTBOTTOMLEFT : r ? HTBOTTOMRIGHT : HTBOTTOM) : l ? HTLEFT : HTRIGHT;
    }
    if (at.y() < CaptionH && !qobject_cast<QAbstractButton*>(childAt(at)))
        return HTCAPTION;
#endif
    return 0;
}

void SettingsWindow::toggleFull()
{
    if (!m_normal.isNull())
        setGeometry(std::exchange(m_normal, QRect()));
    else if (const QScreen* s = screen())
    {
        m_normal = geometry();
        setGeometry(s->availableGeometry());
    }
}

void SettingsWindow::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
#ifdef _WIN32
    if (!testAttribute(Qt::WA_DontShowOnScreen))
    {
        WinShell::markLive(this, WinShell::LiveSettings);
        const int round = 2; // DWMWCP_ROUND: углы и тень как у обычных окон Windows 11
        DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
    }
#endif
    seeUnder();
    refreshLook();
}

void SettingsWindow::moveEvent(QMoveEvent* e)
{
    QWidget::moveEvent(e);
    m_underTimer->start();
}

void SettingsWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    m_caption->setGeometry(0, 0, width(), CaptionH);
    if (isVisible() && e->oldSize().width() != width() && m_current >= 0 && m_pages[m_current])
        m_pages[m_current]->settle();
    m_underTimer->start();
}

bool SettingsWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result)
{
#ifdef _WIN32
    const MSG* m = static_cast<const MSG*>(message);
    if (m->message == WM_NCHITTEST)
    {
        if (const int hit = hitAt(QCursor::pos()))
        {
            *result = hit;
            return true;
        }
    }
    else if (m->message == WM_SETCURSOR && LOWORD(m->lParam) >= HTLEFT && LOWORD(m->lParam) <= HTBOTTOMRIGHT)
    {
        // Стрелки у краёв Windows ставит только окнам со своей рамкой
        const int hit = LOWORD(m->lParam);
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(hit == HTLEFT || hit == HTRIGHT ? 32644 /*IDC_SIZEWE*/ : hit == HTTOP || hit == HTBOTTOM ? 32645 /*IDC_SIZENS*/
                                                        : hit == HTTOPLEFT || hit == HTBOTTOMRIGHT ? 32642 /*IDC_SIZENWSE*/ : 32643 /*IDC_SIZENESW*/)));
        *result = TRUE;
        return true;
    }
    else if (m->message == WM_NCLBUTTONDOWN && m->wParam >= HTLEFT && m->wParam <= HTBOTTOMRIGHT)
    {
        // Без рамки Windows сама размер не меняет — просим её явно
        ReleaseCapture();
        PostMessageW(m->hwnd, WM_SYSCOMMAND, SC_SIZE + (m->wParam - HTLEFT + 1), 0);
        *result = 0;
        return true;
    }
    else if (m->message == WM_NCLBUTTONDBLCLK && m->wParam == HTCAPTION)
    {
        toggleFull();
        *result = 0;
        return true;
    }
    else if (m->message == WM_NCLBUTTONDOWN && m->wParam == HTCAPTION && !m_normal.isNull())
    {
        *result = 0; // развёрнутое не таскаем: сначала двойной щелчок или кнопка
        return true;
    }
    if (m->message == WinShell::liveMessage())
    {
        lookFromMenu(unsigned(m->wParam));
        *result = 0;
        return true;
    }
#endif
    return QWidget::nativeEvent(type, message, result);
}

void SettingsWindow::resetSection()
{
    if (m_current < 0 || !m_sections[m_current].reset)
        return;
    const SectionDef& d = m_sections[m_current];
    if (!Ask::confirm(this, TXT("Сбросить раздел"),
                              TXT("Вернуть настройки раздела «%1» к значениям по умолчанию? Личное останется: свои кнопки, календарь, города, значки трея.").arg(d.title) + QLatin1Char(' ') + (d.id == QLatin1String("appearance") ? TXT("Стиль меню не изменится.") + QLatin1Char(' ') : QString())
                                  + TXT("Отменить можно сразу после сброса, до следующей правки."), TXT("Сбросить"), Ask::Kind::Danger))
        return;
    applyReset(d.reset);
    m_undoSection = m_current;
    m_undoBtn->setText(TXT("Отменить сброс «%1»").arg(d.title));
    updateUndo();
}

void SettingsWindow::resetTab(int section, int tab)
{
    SettingsPage* p = page(section);
    const QList<SettingRow*> rows = p ? p->resettable(tab) : QList<SettingRow*>();
    if (rows.isEmpty())
        return;
    if (!m_search->text().isEmpty())
    {
        m_current = section;
        m_search->clear();
    }
    p->setTab(tab); // показать, что вернулось
    showSection(section);
    applyReset([this, &rows](Settings&, const Settings&) { m_ctx->resetRows(rows); });
    m_undoSection = section;
    m_undoBtn->setText(TXT("Отменить сброс «%1»").arg(p->tabTitle(tab)));
    updateUndo();
}

void SettingsWindow::applyReset(const std::function<void(Settings&, const Settings&)>& fn)
{
    m_ctx->saveNow();
    Settings& s = Settings::get();
    auto before = std::make_unique<Settings>(s);
    const Settings def = m_ctx->defaults();
    auto guard = m_ctx->presetScope();
    fn(s, def);
    m_ctx->refreshAll();
    m_ctx->changed();
    m_before = std::move(before); // после changed(): сам сброс — не «новая правка»
    m_undoSection = -1; // сброс всего: отмена касается всех разделов и видна в каждом
    m_undoBtn->setText(TXT("Отменить сброс всех настроек"));
    updateUndo();
}

void SettingsWindow::giveBack()
{
    applyReset([](Settings& s, const Settings&) { Wizard::giveBack(s); });
    m_undoSection = m_current;
    m_undoBtn->setText(TXT("Отменить: снова StartMenu"));
    updateUndo();
}

void SettingsWindow::dropUndo()
{
    m_before.reset();
    if (m_undoBtn)
        m_undoBtn->hide();
}

void SettingsWindow::undoReset()
{
    if (!m_before)
        return;
    {
        const auto before = std::move(m_before); // changed() ниже не должен отобрать копию из-под рук
        auto guard = m_ctx->presetScope();
        const Settings back = *before;
        Settings::get() = back;
        // Списки трея пишутся сразу в файл, мимо обычного сохранения
        Settings::editTray([&back](Settings& st) { st.taskbarTrayHidden = back.taskbarTrayHidden; st.taskbarTrayGone = back.taskbarTrayGone; }, false);
        Settings::get().apply();
        m_ctx->refreshAll();
        m_ctx->changed();
    }
    dropUndo();
    if (m_undoSection >= 0)   // показать, что вернулось
    {
        m_current = m_undoSection;
        const QSignalBlocker quiet(m_search);
        m_search->clear();
        showSection(m_current);
    }
}

void SettingsWindow::resetAll()
{
    if (!Ask::confirm(this, TXT("Сбросить всё"),
                              TXT("Вернуть все настройки к значениям по умолчанию? Стиль, язык, резервные копии меню "
                                  "и системные переключатели (автозапуск, Проводник) не изменятся. Свои кнопки, календарь, города и значки трея тоже останутся. "
                                  "Прежние настройки сохранятся в копиях."), TXT("Сбросить"), Ask::Kind::Danger))
        return;
    m_ctx->saveNow();
    if (!Backups::snapshot()
        && !Ask::confirm(this, TXT("Сбросить всё"), TXT("Копию прежних настроек сохранить не удалось. Всё равно сбросить?"), TXT("Сбросить"), Ask::Kind::Danger))
        return;
    applyReset([this](Settings& s, const Settings& def) {
        for (const SectionDef& d : m_sections)
            if (d.reset)
                d.reset(s, def);
    });
}

// Меню встаёт снизу поверх всех окон: настройки уходят вверх и, если надо, становятся ниже
void SettingsWindow::makeRoomForMenu()
{
    if (isMaximized() || !screen())
        return;
    const QRect area = screen()->availableGeometry();
    const int gap = 8, frame = frameGeometry().height() - height();
    const int menuTop = area.bottom() + 1 - Settings::get().height - 2 * gap;
    if (frameGeometry().bottom() < menuTop)
        return;
    const int room = menuTop - gap - (area.top() + gap) - frame;
    resize(width(), std::clamp(room, std::min(minimumHeight(), height()), height()));
    move(x(), area.top() + gap);
}

void SettingsWindow::openPreview()
{
    makeRoomForMenu();
    if (PlayBox::active()) // настоящее меню владельца не трогаем
        return PlayBox::self({QStringLiteral("--menu")});
    m_previewStarted = true;
#ifdef _WIN32
    if (HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\StartMenu.App.Menu"))
    {
        CloseHandle(m);
        signalEvent(L"Local\\StartMenu.App.Show"); // меню уже запущено (наготове) — показать
        return;
    }
#endif
    WinShell::startSelf(QStringList{QStringLiteral("--menu"), QStringLiteral("--preview")});
}

void SettingsWindow::keyPressEvent(QKeyEvent* e)
{
    if (e->key() != Qt::Key_Escape || e->modifiers() != Qt::NoModifier)
        return QWidget::keyPressEvent(e);
    if (!m_search->text().isEmpty())
    {
        m_search->clear();
        return;
    }
    QWidget* f = focusWidget();
    const auto* combo = qobject_cast<QComboBox*>(f);
    if (f != m_search && (qobject_cast<QLineEdit*>(f) || qobject_cast<QAbstractSpinBox*>(f) || (combo && combo->isEditable())))
    {
        setFocus(Qt::OtherFocusReason); // поле теряет фокус и сохраняет введённое
        return;
    }
    close();
}

void SettingsWindow::closeEvent(QCloseEvent* e)
{
    if (QWidget* f = focusWidget())
        f->clearFocus(); // недописанное название сохраняется, как при щелчке мимо
    // Ссылка на календарь без Enter никуда не записана: один раз показываем её и не закрываемся
    if (auto* link = findChild<QLineEdit*>(QStringLiteral("calendarLink"));
        link && !link->text().trimmed().isEmpty() && link->text() != m_warnedLink)
    {
        m_warnedLink = link->text();
        e->ignore();
        m_search->clear();
        openSetting(QStringLiteral("taskbar.meeting"));
        link->setFocus(Qt::TabFocusReason);
        for (QLabel* note : link->parentWidget()->findChildren<QLabel*>())
            if (note->property("calendarNote").toBool())
            {
                note->setText(TXT("Ссылка ещё не подключена: нажмите Enter. Если закрыть окно ещё раз, она пропадёт."));
                note->show();
            }
        return;
    }
    if (m_ctx->pending())
        m_ctx->saveNow();
    if (m_previewStarted)
        signalEvent(L"Local\\StartMenu.App.Close");
    QWidget::closeEvent(e);
}
