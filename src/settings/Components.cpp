#include "Components.h"
#include "../Ask.h"
#include "Previews.h"
#include "SidebarEditor.h"
#include "../Lang.h"
#include "../Theme.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCoreApplication>
#include <QEnterEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

using namespace SetUi;

namespace
{
    QColor mix(const QColor& a, const QColor& b, qreal k)
    {
        k = qBound(0.0, k, 1.0);
        return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * k), float(a.greenF() + (b.greenF() - a.greenF()) * k),
                                float(a.blueF() + (b.blueF() - a.blueF()) * k), float(a.alphaF() + (b.alphaF() - a.alphaF()) * k));
    }

    // Ползунок не перехватывает колёсико, пока на нём нет фокуса: страница прокручивается дальше.
    class QuietSlider : public QSlider
    {
    public:
        QuietSlider() : QSlider(Qt::Horizontal) { setFocusPolicy(Qt::StrongFocus); }

    protected:
        void wheelEvent(QWheelEvent* e) override
        {
            if (hasFocus())
                QSlider::wheelEvent(e);
            else
                e->ignore();
        }
    };

    // Выпадающий список: обычно 176×32, ширина растёт под самый длинный пункт (не больше 360), плоская стрелка 12 px
    class QuietCombo : public QComboBox
    {
    public:
        static constexpr int kW = 176, kMax = 360, kH = 32;
        QuietCombo()
        {
            setFocusPolicy(Qt::StrongFocus);
            setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        }
        QSize sizeHint() const override
        {
            const QFontMetrics fm(font());
            int longest = 0;
            for (int i = 0; i < count(); ++i)
                longest = qMax(longest, fm.horizontalAdvance(itemText(i)));
            return {qBound(kW, longest + 48, kMax), kH};
        }
        QSize minimumSizeHint() const override { return sizeHint(); }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            const bool on = isEnabled();
            g.setPen(QPen(!on ? p.divider : p.controlBorder, 1));
            g.setBrush(on && underMouse() ? p.controlHover : p.control);
            g.drawRoundedRect(r, 6, 6);
            g.setFont(font());
            g.setPen(on ? p.text : p.disabledText);
            const QRect tr = rect().adjusted(12, 0, -32, 0);
            g.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(currentText(), Qt::ElideRight, tr.width()));
            g.setPen(QPen(on ? p.subText : p.disabledText, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF c(width() - 18.0, height() / 2.0);
            const QPointF pts[3] = {c + QPointF(-4, -2), c + QPointF(0, 2), c + QPointF(4, -2)};
            g.drawPolyline(pts, 3);
            if (hasFocus())
                SetUi::drawFocusRing(g, r, 6);
        }
        void showPopup() override
        {
            view()->setMinimumWidth(qMax(width(), view()->sizeHintForColumn(0) + 24));
            // Поля окошка вокруг списка красит палитра программы (тёмная): в светлой теме были чёрные полосы
            QWidget* box = view()->window();
            QPalette bp = box->palette();
            bp.setColor(QPalette::Window, pal().card);
            bp.setColor(QPalette::Base, pal().card);
            box->setPalette(bp);
            box->setObjectName(QStringLiteral("comboPop"));
            box->setStyleSheet(QStringLiteral("QFrame#comboPop { background: %1; border: 1px solid %2; }").arg(pal().card.name(), pal().controlBorder.name(QColor::HexArgb)));
            QComboBox::showPopup();
        }
        void wheelEvent(QWheelEvent* e) override
        {
            if (hasFocus())
                QComboBox::wheelEvent(e);
            else
                e->ignore();
        }
    };

    class QuietSpin : public QSpinBox
    {
    public:
        QuietSpin() { setFocusPolicy(Qt::StrongFocus); }

    protected:
        void wheelEvent(QWheelEvent* e) override
        {
            if (hasFocus())
                QSpinBox::wheelEvent(e);
            else
                e->ignore();
        }
    };

    // Карточка внутри CardPicker. kRingRoom — поле вокруг самой карточки под кольцо фокуса (иначе его обрезает край виджета)
    constexpr int kRingRoom = 3, kImgPad = S8 + 2, kCardGap = S8;
    class PickerCard : public QAbstractButton
    {
    public:
        PickerCard(const QString& label, QWidget* parent) : QAbstractButton(parent)
        {
            setText(label);
            setToolTip(label);
            setCheckable(true);
            setAutoExclusive(true);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            m_hoverAnim = new Tween(this, &m_hover, 140);
            m_selAnim = new Tween(this, &m_sel, 200);
            connect(this, &QAbstractButton::toggled, this, [this] { m_selAnim->to(isChecked() ? 1 : 0); });
        }

        QPixmap pixmap;
        QPointer<PreviewWidget> preview;
        qreal aspect = 1.6;
        int labelLines = 1;
        bool hasImage() const { return !pixmap.isNull() || preview; }

        QRectF imageRect() const
        {
            if (!hasImage())
                return {};
            const qreal w = width() - 2.0 * kImgPad;
            return QRectF(kImgPad, kImgPad, w, w / aspect);
        }

        void syncSelection() { m_selAnim->jump(isChecked() ? 1 : 0); }
        void setPreview(PreviewWidget* w)
        {
            preview = w;
        }

    protected:
        void checkStateSet() override { m_selAnim->to(isChecked() ? 1 : 0); }
        void resizeEvent(QResizeEvent*) override
        {
            if (!preview)
                return;
            const QRectF img = imageRect();
            preview->setGeometry(img.toAlignedRect());
        }
        void enterEvent(QEnterEvent*) override
        {
            m_hoverAnim->to(1);
            if (preview)
                preview->setHovered(true);
        }
        void leaveEvent(QEvent*) override
        {
            m_hoverAnim->to(0);
            if (preview)
                preview->setHovered(false);
        }
        void changeEvent(QEvent* e) override
        {
            if (e->type() == QEvent::EnabledChange && preview)
                preview->setEnabled(isEnabled());
            QAbstractButton::changeEvent(e);
        }

        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            g.setRenderHint(QPainter::SmoothPixmapTransform);
            if (!isEnabled())
                g.setOpacity(0.65);
            const qreal rad = cardRadius() + 2;
            const QRectF r = QRectF(rect()).adjusted(kRingRoom, kRingRoom, -kRingRoom, -kRingRoom);
            // Выбранная — сплошная заливка с контрастной подписью: без галочек и рамок
            const QColor bg = mix(mix(p.control, p.controlHover, m_hover), p.accentFill, m_sel);
            g.setPen(Qt::NoPen);
            g.setBrush(bg);
            g.drawRoundedRect(r, rad, rad);

            const QRectF img = imageRect();
            if (!img.isEmpty() && !pixmap.isNull())
            {
                QPainterPath clip;
                clip.addRoundedRect(img, rad - 2, rad - 2);
                g.save();
                g.setClipPath(clip);
                const QSizeF ps = QSizeF(pixmap.size()) / pixmap.devicePixelRatio();
                const qreal k = qMax(img.width() / ps.width(), img.height() / ps.height());
                const QSizeF sz = ps * k;
                g.drawPixmap(QRectF(img.center().x() - sz.width() / 2, img.center().y() - sz.height() / 2, sz.width(), sz.height()),
                             pixmap, QRectF(QPointF(0, 0), QSizeF(pixmap.size())));
                g.restore();
            }

            // Подпись: до двух строк
            g.setFont(SetUi::font(Font::Body));
            g.setPen(mix(isEnabled() ? p.text : p.disabledText, p.onAccent, m_sel));
            const QFontMetrics fm(g.font());
            const qreal top = img.isEmpty() ? kImgPad : img.bottom() + S8;
            const QRectF lr(S12 + 2, top, width() - 2.0 * (S12 + 2), fm.height() * labelLines + 2);
            g.drawText(lr, (img.isEmpty() ? Qt::AlignCenter : (Qt::AlignLeft | Qt::AlignTop)) | Qt::TextWordWrap, text());

            g.setBrush(Qt::NoBrush);
            g.setPen(QPen(mix(mix(p.controlBorder, p.subText, m_hover * 0.5), p.accentFill, m_sel), 1));
            g.drawRoundedRect(r, rad, rad);
            if (hasFocus())
                SetUi::drawFocusRing(g, r, rad);
        }

    private:
        qreal m_hover = 0, m_sel = 0;
        Tween* m_hoverAnim = nullptr;
        Tween* m_selAnim = nullptr;
    };

    // Заголовок блока «Дополнительно»: стрелка поворачивается при раскрытии
    void refitPage(QWidget* w)
    {
        for (; w; w = w->parentWidget())
            if (auto* page = qobject_cast<SettingsPage*>(w))
                return page->refit();
    }

    // Кнопка-стрелка справа в раскрывающейся строке
    class Chevron : public QAbstractButton
    {
    public:
        Chevron(qreal* open, QWidget* parent) : QAbstractButton(parent), m_open(open)
        {
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setFixedSize(32, 32);
            m_hoverAnim = new Tween(this, &m_hover, 120);
        }

    protected:
        void enterEvent(QEnterEvent*) override { m_hoverAnim->to(1); }
        void leaveEvent(QEvent*) override { m_hoverAnim->to(0); }
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
            g.setPen(Qt::NoPen);
            g.setBrush(alpha(p.hover, int(p.hover.alpha() * m_hover)));
            g.drawRoundedRect(r, 6, 6);
            g.save();
            g.translate(QRectF(rect()).center());
            g.rotate(90 * *m_open);
            g.setPen(QPen(p.subText, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF pts[3] = {{-2.5, -5}, {2.5, 0}, {-2.5, 5}};
            g.drawPolyline(pts, 3);
            g.restore();
            if (hasFocus())
                SetUi::drawFocusRing(g, r, 6);
        }

    private:
        qreal* m_open;
        qreal m_hover = 0;
        Tween* m_hoverAnim = nullptr;
    };

    // Вкладка: текст, у выбранной — черта снизу цветом текста
    class TabButton : public QAbstractButton
    {
    public:
        TabButton(const QString& title, QWidget* parent) : QAbstractButton(parent)
        {
            setText(title);
            setCheckable(true);
            setAutoExclusive(true);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setAccessibleName(title);
            m_hoverAnim = new Tween(this, &m_hover, 120);
        }
        QSize sizeHint() const override { return {QFontMetrics(SetUi::font(Font::GroupTitle)).horizontalAdvance(text()) + 18, m_height}; }
        QSize minimumSizeHint() const override { return {40, m_height}; }
        void setCompact(bool on)
        {
            m_height = on ? 32 : 38;
            updateGeometry();
        }
        void setMark(bool on)
        {
            if (on == m_mark)
                return;
            m_mark = on;
            setToolTip(on ? TXT("Есть изменённые настройки") : QString());
            setAccessibleDescription(toolTip());
            update();
        }

    protected:
        void enterEvent(QEnterEvent*) override { m_hoverAnim->to(1); }
        void leaveEvent(QEvent*) override { m_hoverAnim->to(0); }
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            g.setFont(SetUi::font(Font::GroupTitle));
            g.setPen(isChecked() ? p.text : mix(p.subText, p.text, m_hover));
            const QString t = g.fontMetrics().elidedText(text(), Qt::ElideRight, width());
            g.drawText(rect(), Qt::AlignCenter, t);
            if (m_mark) // внутри есть изменённое
            {
                g.setPen(Qt::NoPen);
                g.setBrush(p.subText);
                g.drawEllipse(QPointF((width() + g.fontMetrics().horizontalAdvance(t)) / 2.0 + 5, height() / 2.0 - 6), 3, 3);
            }
            if (isChecked())
            {
                g.setPen(Qt::NoPen);
                g.setBrush(p.text);
                g.drawRoundedRect(QRectF(0, height() - 2, width(), 2), 1, 1);
            }
            if (hasFocus())
                SetUi::drawFocusRing(g, QRectF(rect()).adjusted(2, 4, -2, -6), 4);
        }

    private:
        qreal m_hover = 0;
        int m_height = 38;
        bool m_mark = false;
        Tween* m_hoverAnim = nullptr;
    };

    // Ряд вкладок с тонкой линией под ним
    class TabBar : public QWidget
    {
    public:
        using QWidget::QWidget;

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter g(this);
            g.setPen(QPen(pal().divider, 1));
            g.drawLine(0, height() - 1, width(), height() - 1);
        }
    };

    // Раскрывающиеся группы подряд
    class FoldList : public QWidget
    {
    public:
        FoldList()
        {
            auto* v = new QVBoxLayout(this);
            v->setContentsMargins(0, 0, 0, 0);
            v->setSpacing(S16); // воздух между группами; внутри группы — только линии
        }
    };

    // Значок группы берётся по её первой строке, цвет — по разделу этой строки: разделы, которые пишут
    // другие файлы, получают значки без правок. Шрифт значков Windows (11 — Fluent Icons, 10 — MDL2).
    // Значок не должен выглядеть управлением: без шевронов, стрелок, «пуска», пустого квадрата и кольца «вернуть».
    void drawGroupGlyph(QPainter& g, const QRectF& box, const QString& rowId)
    {
        static const struct { const char* row; char16_t glyph; } glyphs[] = {
            {"appearance.background", 0xE790}, {"appearance.effect", 0xE91B}, {"appearance.radius", 0xE9A6},
            {"tiles.adaptive", 0xE8A9}, {"tiles.folderView", 0xE8B7},
            {"window.width", 0xE744}, {"motion.", 0xE8A9}, {"taskbar.hoverFx", 0xE945}, {"window.powerLock", 0xE7E8},
            {"window.recentProjects", 0xE823}, {"window.recentRow", 0xE823}, {"window.fileSearch", 0xE721},
            {"widgets.mediaWave", 0xE82F}, {"widgets.fold", 0xE90C}, {"widgets.deskFixed", 0xE7F4},
            {"taskbar.match", 0xE91B}, {"taskbar.accent", 0xE790}, {"taskbar.progress", 0xE71D}, {"taskbar.trayNative", 0xE80A},
            {"taskbar.clockWeather", 0xE823}, {"taskbar.soundExpand", 0xE767}, {"taskbar.shotIsland", 0xE7F4},
            {"taskbar.return", 0xEA8F}, {"taskbar.claude", 0xE9F5}, {"taskbar.gameBar", 0xE7FC},
            {"keys.explorerVerb", 0xE8B7}, {"keys.games", 0xE7FC},
            {"data.restore", 0xE81C}, {"data.export", 0xE8AB}, {"data.folder", 0xE8B7}, {"data.resetAll", 0xE777}, {"data.", 0xE9E9}, {"about.version", 0xE81E}, {"about.feedback", 0xE8BD},
        };
        static const struct { const char* prefix; QRgb color; } tints[] = { // те же цвета, что у значков разделов слева
            {"motion.", 0xDA8CF2}, {"appearance.noMotion", 0xDA8CF2}, {"taskbar.hoverFx", 0xDA8CF2}, {"window.animation", 0xDA8CF2},
            {"appearance.", 0xB08CFF}, {"tiles.", 0xB08CFF}, {"window.", 0x6FA8FF}, {"widgets.", 0x4FC9B8},
            {"taskbar.", 0x8FCB6B}, {"keys.", 0xE3C04F}, {"data.", 0x5CC3EA}, {"about.", 0xE58BB5}};
        char16_t glyph = 0xE9E9; // «тонкая настройка» — для «Дополнительно» и групп без своего значка
        for (const auto& x : glyphs)
            if (rowId.startsWith(QLatin1String(x.row)))
            {
                glyph = x.glyph;
                break;
            }
        QColor c = pal().subText;
        for (const auto& x : tints)
            if (rowId.startsWith(QLatin1String(x.prefix)))
            {
                c = ensureContrast(QColor::fromRgb(x.color), pal().card, 3.0);
                break;
            }
        QFont f;
        f.setFamilies({QStringLiteral("Segoe Fluent Icons"), QStringLiteral("Segoe MDL2 Assets")});
        f.setPixelSize(16);
        g.setFont(f);
        g.setPen(c);
        g.drawText(box, Qt::AlignCenter, QString(QChar(glyph)));
    }

    // Значок перед заголовком обычной (не раскрывающейся) группы
    class GroupGlyph : public QWidget
    {
    public:
        explicit GroupGlyph(const QWidget* group) : m_group(group) { setFixedSize(20, 20); }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            if (const auto* first = m_group->findChild<SettingRow*>())
            {
                QPainter g(this);
                drawGroupGlyph(g, rect(), first->id());
            }
        }

    private:
        const QWidget* m_group;
    };

    // Пометка «изменено» после названия: внутри свёрнутого есть отличия от обычного
    QString changedWord() { return TXT("изменено"); }

    // Что внутри свёрнутой группы: сколько названий влезает целиком, остальное — числом
    QString fitNames(const QStringList& names, const QFontMetrics& fm, int width)
    {
        for (qsizetype n = names.size(); n > 0; --n)
        {
            QString s = QStringList(names.mid(0, n)).join(QStringLiteral(", "));
            if (n < names.size())
                s += QLatin1Char(' ') + TXT("и ещё %1").arg(names.size() - n);
            if (fm.horizontalAdvance(s) <= width)
                return s;
        }
        return TXT("Настроек: %1").arg(names.size());
    }

    class CollapseHeader : public QAbstractButton
    {
    public:
        CollapseHeader(const QString& title, qreal* open, QWidget* parent) : QAbstractButton(parent), m_open(open)
        {
            setText(title);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            m_hoverAnim = new Tween(this, &m_hover, 120);
        }
        QSize sizeHint() const override { return {200, 54}; }
        std::function<QStringList()> summary; // что внутри — видно, пока свёрнуто
        QString glyphRow;                     // id первой строки — по нему значок
        bool mark = false;                    // внутри есть изменённое

    protected:
        void enterEvent(QEnterEvent*) override { m_hoverAnim->to(1); }
        void leaveEvent(QEvent*) override { m_hoverAnim->to(0); }
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            // Карточку рисует сама группа — здесь только подсветка под курсором
            const QRectF r = QRectF(rect()).adjusted(3, 3, -3, -3);
            const qreal rad = qMax(4, cardRadius() - 2);
            if (m_hover > 0.01)
            {
                g.setPen(Qt::NoPen);
                g.setBrush(alpha(p.hover, int(p.hover.alpha() * 2 * m_hover)));
                g.drawRoundedRect(r, rad, rad);
            }
            // Стрелка «›», при раскрытии поворачивается вниз
            g.save();
            g.translate(width() - S16 - 8, height() / 2.0);
            g.rotate(90 * *m_open);
            g.setPen(QPen(p.subText, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF pts[3] = {{-2.5, -5}, {2.5, 0}, {-2.5, 5}};
            g.drawPolyline(pts, 3);
            g.restore();
            const QStringList names = summary ? summary() : QStringList();
            drawGroupGlyph(g, QRectF(S16, height() / 2.0 - 10, 20, 20), glyphRow);
            const int left = S16 + 20 + S12;
            const QRectF box(left, 0, width() - left - S16 - 28, height());
            const QRectF line = names.isEmpty() ? box : box.adjusted(0, 8, 0, -height() / 2.0 + 1);
            g.setFont(SetUi::font(Font::GroupTitle));
            g.setPen(p.text);
            g.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, text());
            if (mark)
            {
                const qreal x = line.left() + g.fontMetrics().horizontalAdvance(text()) + S8;
                g.setFont(SetUi::font(Font::Small));
                const qreal w = g.fontMetrics().horizontalAdvance(changedWord()) + 14;
                const QRectF chip(x, line.center().y() - 8, w, 16);
                g.setPen(QPen(p.controlBorder, 1));
                g.setBrush(Qt::NoBrush);
                g.drawRoundedRect(chip, 8, 8);
                g.setPen(p.subText);
                g.drawText(chip, Qt::AlignCenter, changedWord());
            }
            if (!names.isEmpty())
            {
                g.setFont(SetUi::font(Font::Small));
                g.setPen(p.subText);
                g.drawText(box.adjusted(0, height() / 2.0 + 1, 0, -8), Qt::AlignLeft | Qt::AlignVCenter,
                           fitNames(names, g.fontMetrics(), int(box.width())));
            }
            if (hasFocus())
                SetUi::drawFocusRing(g, r, rad);
        }

    private:
        qreal* m_open;
        qreal m_hover = 0;
        Tween* m_hoverAnim = nullptr;
    };

    // Плашка «почему не действует» с кнопкой — встаёт под строку, по которой щёлкнули
    class GateNote : public QWidget
    {
    public:
        QPushButton* button;
        GateNote(const QString& why, const QString& action)
        {
            setProperty("gateNote", true);
            auto* h = new QHBoxLayout(this);
            h->setContentsMargins(S24, S4 + S8, S16, S4 + S8);
            h->setSpacing(S16);
            auto* text = new QLabel(why);
            text->setWordWrap(true);
            text->setFont(SetUi::font(Font::Body));
            h->addWidget(text, 1);
            button = actionButton(action, true);
            h->addWidget(button, 0, Qt::AlignVCenter);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            g.setPen(QPen(pal().subText, 1));
            g.setBrush(pal().control);
            g.drawRoundedRect(QRectF(rect()).adjusted(S8 + 0.5, 4.5, -S8 - 0.5, -4.5), 6, 6);
        }
    };

    SettingsPage* pageOf(QWidget* w)
    {
        for (; w; w = w->parentWidget())
            if (auto* page = qobject_cast<SettingsPage*>(w))
                return page;
        return nullptr;
    }

    // Карточка группы: фон, тонкая рамка и линии между видимыми строками
    class GroupCard : public QWidget
    {
    public:
        using QWidget::QWidget;

        bool flat = false; // вложенный блок под строкой: свой фон и черта слева
        bool bare = false; // тело раскрывающейся группы: карточку рисует она сама

    protected:
        void paintEvent(QPaintEvent*) override
        {
            const Palette& p = pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const qreal rad = cardRadius();
            int left = 1, right = width() - 2;
            if (flat)
            {
                const QRectF tray = QRectF(rect()).adjusted(S16, 0, -S8, -S8);
                g.setPen(Qt::NoPen);
                g.setBrush(p.trayFill);
                g.drawRoundedRect(tray, rad, rad);
                g.setBrush(alpha(p.subText, 150));
                g.drawRoundedRect(QRectF(tray.left(), tray.top() + S4, 3, tray.height() - S8), 1.5, 1.5);
                left = int(tray.left()) + S8;
                right = int(tray.right()) - S8;
            }
            else if (!bare)
            {
                g.setPen(QPen(p.cardBorder, 1));
                g.setBrush(p.cardFill);
                g.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
            }
            g.setRenderHint(QPainter::Antialiasing, false);
            g.setPen(QPen(p.divider, 1));
            bool first = true;
            if (QLayout* l = layout())
                for (int i = 0; i < l->count(); ++i)
                {
                    QWidget* w = l->itemAt(i)->widget();
                    if (!w || !w->isVisible())
                        continue;
                    if ((!first || bare) && !w->property("gateNote").toBool())
                        g.drawLine(left, w->y(), right, w->y());
                    first = false;
                }
        }
        // Щелчок по погашенной строке приходит сюда — показываем под ней причину
        void mousePressEvent(QMouseEvent* e) override
        {
            for (QWidget* w = childAt(e->position().toPoint()); w && w != this; w = w->parentWidget())
                if (auto* row = qobject_cast<SettingRow*>(w))
                {
                    if (SettingsPage* page = pageOf(this); page && !row->isEnabled() && e->button() == Qt::LeftButton)
                    {
                        page->showGate(row);
                        return;
                    }
                    break;
                }
            e->ignore();
        }
    };
}

// ---------- SettingsPage ----------

SettingsPage::SettingsPage(const QString& title, const QString& subtitle, QWidget* parent) : QWidget(parent), m_title(title)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // Колонка до ContentMax по центру: растяжки по бокам забирают лишнюю ширину
    auto centered = [](QWidget* col, int top, int bottom) {
        auto* host = new QWidget;
        auto* h = new QHBoxLayout(host);
        h->setContentsMargins(S24, top, S24, bottom);
        h->setSpacing(0);
        col->setMaximumWidth(ContentMax);
        h->addStretch(1);
        h->addWidget(col, 100);
        h->addStretch(1);
        return host;
    };

    auto* head = new QWidget;
    auto* hv = new QVBoxLayout(head);
    hv->setContentsMargins(0, 0, 0, 0);
    hv->setSpacing(S4);
    auto* t = new QLabel(title);
    m_pageTitle = t;
    t->setFont(SetUi::font(Font::PageTitle));
    t->setObjectName(QStringLiteral("pageTitle"));
    t->setWordWrap(true);
    hv->addWidget(t);
    if (!subtitle.isEmpty())
    {
        auto* s = new QLabel(subtitle);
        s->setObjectName(QStringLiteral("sub"));
        s->setWordWrap(true);
        hv->addWidget(s);
    }
    m_head = hv;
    QWidget* headHost = centered(head, S24 + S4, S16);
    m_headHost = headHost;
    outer->addWidget(headHost);

    m_scroll = new QScrollArea;
    m_scroll->setFocusPolicy(Qt::ClickFocus); // остановка Tab без кольца: прокрутку и так ведёт фокус по строкам
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setAccessibleName(title);
    auto* col = new QWidget;
    m_col = new QVBoxLayout(col);
    m_col->setContentsMargins(0, 0, 0, 0);
    m_col->setSpacing(S24);
    m_col->addStretch(1);
    m_root = m_col;
    QWidget* content = centered(col, S4, S24 + S8);
    m_scroll->setWidget(content);
    m_scroll->viewport()->setAutoFillBackground(false);
    content->setAutoFillBackground(false);
    outer->addWidget(m_scroll, 1);
    // Полоса прокрутки сужает колонку — шапка держит тот же правый край
    connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged, headHost, [headHost, this](int, int max) {
        // Место под полосу занято всегда: при смене вкладок ширина страницы не прыгает
        const int bar = m_scroll->verticalScrollBar()->sizeHint().width();
        headHost->layout()->setContentsMargins(S24, m_compact ? S12 : S24 + S4, S24 + bar, m_compact ? S8 : S16);
        m_col->setContentsMargins(0, 0, max > 0 ? 0 : bar, 0);
    });
}

void SettingsPage::addTab(const QString& title)
{
    if (!m_tabBar)
    {
        m_tabBar = new TabBar;
        m_tabRow = new QHBoxLayout(m_tabBar);
        m_tabRow->setContentsMargins(0, 0, 0, 0);
        m_tabRow->setSpacing(S24);
        m_tabRow->addStretch(1);
        m_head->addWidget(m_tabBar);
        m_tabBar->hide(); // вкладки показывает левая панель окна, списком под разделом
    }
    Tab t;
    t.title = title;
    t.button = new TabButton(title, m_tabBar);
    m_tabRow->insertWidget(int(m_tabs.size()), t.button);
    t.body = new QWidget;
    m_col = new QVBoxLayout(t.body);
    m_col->setContentsMargins(0, 0, 0, 0);
    m_col->setSpacing(S16);
    m_col->addStretch(1);
    m_root->insertWidget(m_root->count() - 1, t.body);
    const int i = int(m_tabs.size());
    connect(t.button, &QAbstractButton::clicked, this, [this, i] { setTab(i); });
    m_tabs.append(t);
    if (i == 0)
        setTab(0);
    else
        t.body->hide();
}

void SettingsPage::setTab(int index)
{
    if (index < 0 || index >= m_tabs.size())
        return;
    m_tabs[index].button->setChecked(true);
    if (index == m_tab)
        return;
    QScrollBar* bar = m_scroll->verticalScrollBar();
    if (m_tab >= 0)
    {
        m_tabs[m_tab].scroll = bar->value();
        // Иначе Qt отдаст фокус со скрытой вкладки первой попавшейся кнопке окна — с рамкой
        if (QWidget* f = window()->focusWidget(); f && m_tabs[m_tab].body->isAncestorOf(f))
            window()->setFocus(Qt::OtherFocusReason);
        m_tabs[m_tab].body->hide();
    }
    m_tab = index;
    m_tabs[index].body->show();
    m_pageTitle->setText(m_title + QStringLiteral(" › ") + m_tabs[index].title);
    emit tabChanged(index);
    markChanged();
    for (int i = 0; i < 2; ++i) // высота новой вкладки нужна до прокрутки
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    bar->setValue(m_tabs[index].scroll);
}

// Низкое окно: шапка не должна съедать половину — заголовок страницы меньше (а при главной карточке не нужен),
// главная строка без длинного пояснения, вкладки ниже
void SettingsPage::setCompact(bool on)
{
    if (on == m_compact)
        return;
    m_compact = on;
    const QMargins m = m_headHost->layout()->contentsMargins();
    m_headHost->layout()->setContentsMargins(m.left(), on ? S12 : S24 + S4, m.right(), on ? S8 : S16);
    QFont f = SetUi::font(Font::PageTitle);
    if (on)
        f.setPixelSize(18);
    m_pageTitle->setFont(f);
    m_pageTitle->setVisible(!(on && m_top));
    if (m_top)
        for (SettingRow* r : m_top->findChildren<SettingRow*>())
            r->setCompact(on);
    for (const Tab& t : std::as_const(m_tabs))
        static_cast<TabButton*>(t.button)->setCompact(on);
}

void SettingsPage::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    setCompact(height() < 560);
}

void SettingsPage::markChanged()
{
    if (m_marksPending)
        return;
    m_marksPending = true;
    QTimer::singleShot(0, this, &SettingsPage::updateMarks);
}

QList<SettingRow*> SettingsPage::resettable(int tab) const
{
    QList<SettingRow*> out;
    if (tab >= 0 && tab < m_tabs.size())
        for (SettingRow* r : m_tabs[tab].body->findChildren<SettingRow*>())
            if (r->resettable() && !r->isHidden())
                out.append(r);
    return out;
}

void SettingsPage::updateMarks()
{
    m_marksPending = false;
    for (Tab& t : m_tabs)
    {
        bool any = false;
        for (const SettingRow* r : t.body->findChildren<SettingRow*>())
            any = any || (r->isModified() && !r->isHidden());
        static_cast<TabButton*>(t.button)->setMark(any);
        t.marked = any;
    }
    emit marksChanged();
    for (Collapsible* c : findChildren<Collapsible*>())
        c->updateMark();
}

void SettingsPage::setGate(std::function<QString()> why, const QString& action, std::function<void()> go)
{
    m_gateWhy = std::move(why);
    m_gateAction = action;
    m_gateGo = std::move(go);
}

void SettingsPage::showGate(SettingRow* row, const QString& more)
{
    const QString why = m_gateWhy ? m_gateWhy() : QString();
    if (why.isEmpty() || !row)
        return;
    QWidget* anchor = row;
    if (auto* c = qobject_cast<Collapsible*>(row->parentWidget()); c && c->head() == row)
        anchor = c;
    auto* box = anchor->parentWidget() ? qobject_cast<QBoxLayout*>(anchor->parentWidget()->layout()) : nullptr;
    if (!box)
        return;
    if (m_gate)
    {
        m_gate->hide();
        m_gate->deleteLater();
    }
    auto* note = new GateNote(more.isEmpty() ? why : why + QLatin1Char(' ') + more, m_gateAction);
    m_gate = note;
    box->insertWidget(box->indexOf(anchor) + 1, note);
    note->show();
    connect(note->button, &QAbstractButton::clicked, this, [this, row = QPointer<SettingRow>(row)] {
        if (m_gateGo)
            m_gateGo();
        // Кнопка исчезает вместе с плашкой: фокус — на ту настройку, ради которой включали, а не куда попало
        if (row)
            for (QWidget* w : row->findChildren<QWidget*>())
                if ((w->focusPolicy() & Qt::TabFocus) && w->isEnabled() && w->isVisible() && !dynamic_cast<ResetButton*>(w))
                {
                    w->setFocus(Qt::OtherFocusReason);
                    break;
                }
    });
    refit();
    // Щёлкнули у нижнего края — подвинуть ровно настолько, чтобы причина и кнопка были видны
    QTimer::singleShot(0, note, [this, note, anchor = QPointer<QWidget>(anchor)] {
        if (!anchor)
            return;
        QWidget* view = m_scroll->viewport();
        const int over = note->mapTo(view, QPoint(0, note->height())).y() + S8 - view->height();
        const int room = anchor->mapTo(view, QPoint()).y(); // дальше начало настройки уйдёт за верх
        if (over > 0 && room > 0)
            m_scroll->verticalScrollBar()->setValue(m_scroll->verticalScrollBar()->value() + qMin(over, room));
    });
}

void SettingsPage::updateGate()
{
    if (!m_gate || (m_gateWhy && !m_gateWhy().isEmpty()))
        return;
    m_gate->hide();
    m_gate->deleteLater();
    m_gate = nullptr;
    refit();
}

SettingGroup* SettingsPage::addTop()
{
    auto* g = new SettingGroup;
    m_top = g;
    m_head->addSpacing(S8);
    m_head->addWidget(g);
    return g;
}

QString SettingsPage::pathOf(const QWidget* w) const
{
    QStringList path;
    for (const Tab& t : m_tabs)
        if (t.body->isAncestorOf(w))
            path << t.title;
    QStringList folds;
    for (const QWidget* p = w->parentWidget(); p && p != this; p = p->parentWidget())
        if (auto* c = qobject_cast<const Collapsible*>(p); c && c->head() != w)
            folds.prepend(c->title());
    path += folds;
    return path.join(QStringLiteral(" › "));
}

Collapsible* SettingsPage::addFold(const QString& title)
{
    // Последний блок колонки (перед растяжкой) уже список — встаём в него
    QLayoutItem* last = m_col->count() > 1 ? m_col->itemAt(m_col->count() - 2) : nullptr;
    auto* list = last ? dynamic_cast<FoldList*>(last->widget()) : nullptr;
    if (!list)
        addWidget(list = new FoldList);
    auto* c = new Collapsible(title);
    list->layout()->addWidget(c);
    return c;
}

SettingGroup* SettingsPage::addGroup(const QString& title)
{
    auto* g = new SettingGroup(title);
    addWidget(g);
    return g;
}

Collapsible* SettingsPage::addAdvanced(const QString& title)
{
    return addFold(title.isEmpty() ? TXT("Дополнительно") : title);
}

void SettingsPage::addWidget(QWidget* w)
{
    m_col->insertWidget(m_col->count() - 1, w);
}

QLabel* SettingsPage::addNotice(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("notice"));
    l->setWordWrap(true);
    addWidget(l);
    return l;
}

QLabel* SettingsPage::addHint(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("sub"));
    l->setWordWrap(true);
    addWidget(l);
    return l;
}

void SettingsPage::addSpacing(int px)
{
    m_col->insertSpacing(m_col->count() - 1, px);
}

// Рост глубоко вложенной группы до области прокрутки сам не доходит, и строки сплющивались.
// Раскладки пересчитываются по уровню за проход цикла событий, поэтому подгоняем несколько проходов подряд.
void SettingsPage::refit()
{
    const bool running = m_refit > 0;
    m_refit = 12;
    if (!running)
        QTimer::singleShot(0, this, &SettingsPage::refitStep);
}

// То же, но разом. Окно тянут вширь — строки меняют высоту на каждом шаге; пока проходы шли через цикл событий,
// между ними успевала нарисоваться недоделанная раскладка, и окно мелькало
void SettingsPage::settle()
{
    if (m_settling)
        return;
    m_settling = true;
    const QWidget* content = m_scroll->widget();
    QList<const QWidget*> seen;
    for (const QWidget* w : content->findChildren<QWidget*>())
        if (w->isVisible())
            seen.append(w);
    const auto state = [&seen, content] {
        size_t h = qHash(content->size());
        for (const QWidget* w : std::as_const(seen))
            h = qHashMulti(h, w->pos(), w->size(), w->minimumHeight());
        return h;
    };
    size_t was = state();
    for (int i = 0, same = 0; i < 20 && same < 4; ++i) // раскладка поднимается по уровню за проход: тихий проход — ещё не конец
    {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QEvent e(QEvent::LayoutRequest);
        QCoreApplication::sendEvent(m_scroll, &e);
        const size_t now = state();
        same = now == was ? same + 1 : 0;
        was = now;
    }
    m_settling = false;
}

void SettingsPage::refitStep()
{
    QEvent e(QEvent::LayoutRequest);
    QCoreApplication::sendEvent(m_scroll, &e);
    if (--m_refit > 0)
        QTimer::singleShot(0, this, &SettingsPage::refitStep);
}

void SettingsPage::scrollToWidget(QWidget* w, bool animate)
{
    QWidget* content = m_scroll->widget();
    if (!w || !content || !content->isAncestorOf(w))
        return;
    for (int i = 0; i < m_tabs.size(); ++i)
        if (m_tabs[i].body->isAncestorOf(w))
            setTab(i);
    for (QWidget* p = w->parentWidget(); p && p != content; p = p->parentWidget())
        if (auto* c = qobject_cast<Collapsible*>(p); c && c->head() != w)
            c->setExpanded(true, false);
    // Раскладка должна успеть пересчитаться, иначе координаты будут старые
    for (int i = 0; i < 2; ++i)
    {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        if (content->layout())
            content->layout()->activate();
        QEvent fit(QEvent::LayoutRequest);
        QCoreApplication::sendEvent(m_scroll, &fit);
    }
    QScrollBar* bar = m_scroll->verticalScrollBar();
    const int y = w->mapTo(content, QPoint(0, 0)).y();
    const int target = qBound(0, y - m_scroll->viewport()->height() / 4, bar->maximum());
    if (!animate || !animationsEnabled() || !isVisible())
    {
        bar->setValue(target);
        return;
    }
    auto* a = new QPropertyAnimation(bar, "value", bar);
    a->setDuration(260);
    a->setEasingCurve(QEasingCurve::OutCubic);
    a->setStartValue(bar->value());
    a->setEndValue(target);
    a->start(QAbstractAnimation::DeleteWhenStopped);
}

// ---------- SettingGroup ----------

SettingGroup::SettingGroup(const QString& title, QWidget* parent) : QWidget(parent)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(S8);
    m_title = new QLabel(title);
    m_title->setFont(SetUi::font(Font::GroupTitle));
    m_title->setWordWrap(true);
    auto* head = new QWidget;
    auto* h = new QHBoxLayout(head);
    h->setContentsMargins(S4, 0, 0, 0);
    h->setSpacing(S8);
    m_glyph = new GroupGlyph(this);
    h->addWidget(m_glyph);
    h->addWidget(m_title, 1);
    m_glyph->hide(); // появится с первой строкой
    v->addWidget(head);
    head->setVisible(!title.isEmpty()); // только после addWidget: без родителя show() открыл бы отдельное окно
    m_card = new GroupCard;
    m_rows = new QVBoxLayout(m_card);
    m_rows->setContentsMargins(0, 1, 0, 1);
    m_rows->setSpacing(0);
    v->addWidget(m_card);
}

SettingRow* SettingGroup::addRow(const SettingInfo& info)
{
    return addRow(new SettingRow(info));
}

SettingRow* SettingGroup::addRow(SettingRow* row)
{
    m_rows->addWidget(row);
    if (!m_title->text().isEmpty())
        m_glyph->show();
    return row;
}

void SettingGroup::setFlat()
{
    static_cast<GroupCard*>(m_card)->flat = true;
    m_rows->setContentsMargins(S16 + S4, 0, S8, S8);
}

void SettingGroup::setBare()
{
    static_cast<GroupCard*>(m_card)->bare = true;
    m_rows->setContentsMargins(0, 0, 0, 1);
}

Collapsible* SettingGroup::addFold(const SettingInfo& info)
{
    auto* c = new Collapsible(new SettingRow(info));
    m_rows->addWidget(c);
    return c;
}

void SettingGroup::addWidget(QWidget* w, bool padded)
{
    if (!padded)
    {
        m_rows->addWidget(w);
        return;
    }
    auto* box = new QWidget;
    auto* l = new QVBoxLayout(box);
    l->setContentsMargins(S16, S12, S16, S12);
    l->addWidget(w);
    m_rows->addWidget(box);
}

// ---------- SettingRow ----------

SettingRow::SettingRow(const SettingInfo& info, QWidget* parent) : QWidget(parent), m_info(info)
{
    setMouseTracking(true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(S24, S12, S16, S12);
    v->setSpacing(S8);
    m_below = v;

    auto* top = new QHBoxLayout;
    top->setSpacing(S16);
    auto* text = new QVBoxLayout;
    text->setSpacing(2);
    auto* titleLine = new QHBoxLayout;
    m_titleLine = titleLine;
    titleLine->setSpacing(S8);
    m_titleLabel = new QLabel(info.title);
    m_titleLabel->setObjectName(QStringLiteral("rowTitle"));
    m_titleLabel->setFont(SetUi::font(Font::RowTitle));
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setMinimumWidth(1); // без переноса не должен держать ширину окна
    titleLine->addWidget(m_titleLabel, 0);
    m_styleChip = new QLabel(TXT("для этого стиля"));
    m_styleChip->setObjectName(QStringLiteral("chip"));
    m_styleChip->setFont(SetUi::font(Font::Small));
    m_styleChip->setToolTip(TXT("У каждого стиля меню своё значение. При смене стиля оно не потеряется."));
    m_styleChip->hide();
    titleLine->addWidget(m_styleChip, 0, Qt::AlignVCenter);
    m_innerChip = new QLabel(changedWord());
    m_innerChip->setObjectName(QStringLiteral("chip"));
    m_innerChip->setFont(SetUi::font(Font::Small));
    m_innerChip->hide();
    titleLine->addWidget(m_innerChip, 0, Qt::AlignVCenter);
    titleLine->addStretch(1);
    text->addLayout(titleLine);
    m_descLabel = new QLabel(info.desc);
    m_descLabel->setObjectName(QStringLiteral("rowDesc"));
    m_descLabel->setFont(SetUi::font(Font::RowDesc));
    m_descLabel->setWordWrap(true);
    text->addWidget(m_descLabel);
    top->addLayout(text, 1);
    v->addLayout(top);
    m_descLabel->setVisible(!info.desc.isEmpty()); // после v->addLayout: метка уже внутри строки, а не отдельное окно

    setMinimumHeight(52);
    m_hoverAnim = new Tween(this, &m_hover, 120);
    m_dotAnim = new Tween(this, &m_dot, 200);
    m_flashAnim = new Tween(this, &m_flash, 1800);
    m_flashAnim->setEasingCurve(QEasingCurve::InQuad);

    // Единственный способ вернуть строку мышью: видимая кнопка рядом с названием. Лежит поверх раскладки,
    // чтобы её появление не двигало контрол под курсором (ползунок в момент перетаскивания).
    m_resetButton = new ResetButton(TXT("Вернуть значение по умолчанию"), this);
    m_resetButton->setProperty("rowReset", true); // поиск с клавиатуры ставит фокус не на неё
    m_resetButton->setAccessibleName(TXT("Вернуть значение по умолчанию") + QStringLiteral(": ") + info.title);
    m_resetButton->hide();
    m_titleLabel->installEventFilter(this);
    m_styleChip->installEventFilter(this);
    connect(m_resetButton, &QAbstractButton::clicked, this, [this] {
        if (!m_reset)
            return;
        if (m_resetButton->hasFocus() && m_control) // кнопка сейчас исчезнет — фокус на контрол строки
        {
            QWidget* f = m_control;
            if (!(f->focusPolicy() & Qt::TabFocus))
                for (QWidget* c : m_control->findChildren<QWidget*>())
                    if (c->focusPolicy() & Qt::TabFocus)
                    {
                        f = c;
                        break;
                    }
            f->setFocus(Qt::TabFocusReason);
        }
        m_reset();
    });
}

void SettingRow::setControl(QWidget* w, Place place)
{
    if (m_control && m_control != w)
        m_control->deleteLater();
    m_control = w;
    m_place = place;
    m_controlBelow = place == Place::Below;
    placeControl();
    updateReset();
    nameControl();
}

// Диктору: контрол называется как строка, пояснение — его описание (если автор раздела не задал своё)
void SettingRow::nameControl()
{
    if (!m_control)
        return;
    QWidget* target = m_control;
    QString desc = m_descLabel->property("plain").isValid() ? m_descLabel->property("plain").toString() : m_descLabel->text();
    if (m_modified && canReset())
        desc += (desc.isEmpty() ? QString() : QStringLiteral(" ")) + TXT("Изменено. Delete — вернуть значение по умолчанию.");
    if (auto* sr = qobject_cast<SliderRow*>(m_control))
    {
        target = sr->slider();
        for (QSpinBox* sp : sr->findChildren<QSpinBox*>())   // поле ввода числа, если оно есть, называется так же
            sp->setAccessibleName(m_info.title);
    }
    if (target->accessibleName().isEmpty() || target->property("rowTitle").toString() == target->accessibleName())
    {
        target->setAccessibleName(m_info.title);
        target->setProperty("rowTitle", m_info.title);
    }
    if (target->accessibleDescription().isEmpty() || target->property("rowDesc").toString() == target->accessibleDescription())
    {
        target->setAccessibleDescription(desc);
        target->setProperty("rowDesc", desc);
    }
}

void SettingRow::placeControl()
{
    if (!m_control)
        return;
    auto* top = static_cast<QHBoxLayout*>(m_below->itemAt(0)->layout());
    top->removeWidget(m_control);
    m_below->removeWidget(m_control);
    if (m_controlBelow)
        m_below->insertWidget(1, m_control);
    else
        top->addWidget(m_control, 0, Qt::AlignRight | Qt::AlignVCenter);
}

void SettingRow::addBelow(QWidget* w)
{
    // Живое превью под строкой — компактная картинка слева (16:10, высота ≈160), а не на всю карточку
    if (qobject_cast<PreviewWidget*>(w) && w->maximumWidth() >= QWIDGETSIZE_MAX && w->minimumSize() != w->maximumSize())
        w->setMaximumWidth(256);
    m_below->addWidget(w);
}

void SettingRow::setTitle(const QString& t)
{
    m_info.title = t;
    m_titleLabel->setText(t);
    updateTitleWrap();
    nameControl();
}

void SettingRow::setDescription(const QString& d)
{
    m_info.desc = d;
    showText();
}

void SettingRow::showText()
{
    const QString d = !m_blocked.isEmpty() ? m_blocked : m_compact ? m_shortDesc : m_info.desc;
    QString text = d;
    m_descLabel->setProperty("plain", d);
    if (m_blocked.isEmpty() && !m_compact && !m_now.isEmpty())
    {
        m_descLabel->setProperty("plain", QString(m_now + QLatin1Char(' ') + d).trimmed());
        text = QStringLiteral("<span style=\"%1font-weight:600\">%2</span> %3").arg(isEnabled() ? QStringLiteral("color:%1;").arg(pal().text.name()) : QString(), m_now.toHtmlEscaped(), d.toHtmlEscaped());
    }
    if (m_descLabel->text() != text)
        m_descLabel->setText(text);
    m_descLabel->setVisible(!text.isEmpty());
    nameControl();
}

void SettingRow::setNow(const QString& now)
{
    if (now == m_now)
        return;
    m_now = now;
    showText();
}

void SettingRow::setBlocked(const QString& reason)
{
    if (reason == m_blocked)
        return;
    const bool was = !m_blocked.isEmpty(), now = !reason.isEmpty();
    m_blocked = reason;
    if (was != now)
    {
        m_titleLabel->setEnabled(!now);
        m_styleChip->setEnabled(!now);
        if (m_control)
            m_control->setEnabled(!now);
        for (int i = 0; i < m_below->count(); ++i) // эскиз у недействующей строки не нужен
            if (auto* p = qobject_cast<PreviewWidget*>(m_below->itemAt(i)->widget()))
                p->setVisible(!now);
        if (m_link)
            m_link->setVisible(now);
        update();
    }
    showText();
    updateReset();
    refitPage(this);
}

void SettingRow::setLink(const QString& text, std::function<void()> go)
{
    m_link = new QPushButton(text);
    m_link->setCursor(Qt::PointingHandCursor);
    m_link->setAccessibleName(text + QStringLiteral(": ") + m_info.title);
    m_below->addWidget(m_link, 0, Qt::AlignLeft);
    m_link->setVisible(!m_blocked.isEmpty());
    connect(m_link, &QPushButton::clicked, this, [go = std::move(go)] { go(); });
}

void SettingRow::setCaption()
{
    m_caption = true;
    m_titleLabel->hide();
    m_below->setContentsMargins(S4, 0, S4, 0);
    setMinimumHeight(0);
}

bool SettingRow::simpleControl() const
{
    // Списки-редакторы (города, трей, кнопки) одним щелчком не возвращаем: у них свои кнопки, строке — только точка
    return m_control
           && (property("oneReset").toBool() || qobject_cast<Toggle*>(m_control) || qobject_cast<QComboBox*>(m_control) || qobject_cast<SliderRow*>(m_control)
               || qobject_cast<CardPicker*>(m_control) || qobject_cast<ColorButton*>(m_control) || qobject_cast<QAbstractSpinBox*>(m_control)
               || dynamic_cast<MetricChips*>(m_control) || m_control->findChild<ColorButton*>(QString(), Qt::FindDirectChildrenOnly));
}

// tabReset — список, у которого в строке только точка, но вместе с вкладкой он возвращается (состав панели, кнопки меню, место виджета)
bool SettingRow::resettable() const { return m_modified && m_reset && (simpleControl() || property("tabReset").toBool()); }

void SettingRow::resetValue()
{
    if (m_reset)
        m_reset();
}

bool SettingRow::canReset() const
{
    return m_modified && m_reset && m_blocked.isEmpty() && isEnabled() && simpleControl();
}

void SettingRow::updateReset()
{
    if (!m_resetButton)
        return;
    const bool on = canReset();
    m_resetButton->setVisible(on);
    m_innerChip->setVisible(m_innerModified && !m_modified); // две пометки в одной строке не нужны
    m_titleLine->setContentsMargins(0, 0, on ? m_resetButton->sizeHint().width() + S8 : 0, 0);
    m_dotAnim->to(m_modified && !on ? 1 : 0);
    setToolTip(m_modified && !on ? changedWord() : QString());
    updateTitleWrap();
    placeReset();
}

void SettingRow::placeReset()
{
    if (!m_resetButton || m_resetButton->isHidden())
        return;
    const QSize size = m_resetButton->sizeHint();
    const QFontMetrics fm(m_titleLabel->font());
    const QPoint at = m_titleLabel->mapTo(this, QPoint(0, 0));
    int x = at.x() + qMin(fm.horizontalAdvance(m_titleLabel->text()), m_titleLabel->width());
    if (!m_styleChip->isHidden())
        x = m_styleChip->mapTo(this, QPoint(0, 0)).x() + m_styleChip->width();
    x = qMin(x + S8, m_titleLine->geometry().right() + 1 - size.width());
    m_resetButton->setGeometry(x, qMax(0, at.y() + fm.height() / 2 - size.height() / 2), size.width(), size.height());
    m_resetButton->raise();
}

bool SettingRow::eventFilter(QObject* o, QEvent* e)
{
    if ((o == m_titleLabel || o == m_styleChip) && (e->type() == QEvent::Move || e->type() == QEvent::Resize))
        placeReset();
    return QWidget::eventFilter(o, e);
}

void SettingRow::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::EnabledChange)
        updateReset();
    if ((e->type() == QEvent::EnabledChange || e->type() == QEvent::StyleChange) && !m_now.isEmpty())
        showText();   // у «Сейчас …» свой цвет: сменилась тема или строка погасла
}

void SettingRow::setInnerModified(bool on)
{
    m_innerModified = on;
    updateReset();
}

void SettingRow::setCompact(bool on)
{
    m_compact = on;
    m_below->setContentsMargins(S24, on ? S8 : S12, S16, on ? S8 : S12);
    showText();
    keepHeight();
}

void SettingRow::setShortDescription(const QString& d)
{
    m_shortDesc = d;
    showText();
}

void SettingRow::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Delete && canReset())
    {
        m_reset();
        return;
    }
    QWidget::keyPressEvent(e);
}

void SettingRow::contextMenuEvent(QContextMenuEvent* e)
{
    if (!canReset())
        return QWidget::contextMenuEvent(e);
    QMenu menu(this);
    QAction* back = menu.addAction(TXT("Вернуть значение по умолчанию"));
    if (menu.exec(e->globalPos()) == back && m_reset)
        m_reset();
}

void SettingRow::setPerStyle(bool on)
{
    m_styleChip->setHidden(!on);
    updateReset();
}

void SettingRow::setModified(bool on)
{
    if (on == m_modified)
        return;
    m_modified = on;
    updateReset();
    nameControl();
    if (SettingsPage* page = pageOf(this))
        page->markChanged();
}

void SettingRow::setResetHandler(std::function<void()> fn)
{
    m_reset = std::move(fn);
    updateReset();
}

void SettingRow::flash()
{
    // Поиск привёл на погашенную строку — причина и кнопка тут же, под ней
    if (SettingsPage* page = pageOf(this); page && (!isEnabled() || property("inAdvance").toBool()))
        page->showGate(this);
    if (animationsEnabled() && isVisible())
    {
        m_flashAnim->jump(1);
        m_flashAnim->to(0);
        return;
    }
    // Без анимации — просто подсветка на полторы секунды
    m_flashAnim->jump(1);
    QTimer::singleShot(1500, this, [this] { m_flashAnim->jump(0); });
}

QRect SettingRow::dotRect() const
{
    const int cy = m_titleLabel->mapTo(this, QPoint(0, 0)).y() + qMin(m_titleLabel->height(), QFontMetrics(m_titleLabel->font()).height()) / 2;
    return QRect(4, cy - 8, 16, 16);
}

// Во вложенных группах общая раскладка недодаёт строке высоты и режет пояснение — держим нужную сами
void SettingRow::keepHeight()
{
    const int need = qMax(m_caption ? 0 : m_compact ? 44 : 52, layout()->totalHeightForWidth(width()));
    if (need == minimumHeight())
        return;
    setMinimumHeight(need);
    refitPage(this);
}

bool SettingRow::event(QEvent* e)
{
    const bool r = QWidget::event(e);
    if (e->type() == QEvent::LayoutRequest)
    {
        keepHeight();
        placeReset();
    }
    return r;
}

void SettingRow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    if (m_control && m_place == Place::Auto)
    {
        const QMargins m = m_below->contentsMargins();
        const int free = width() - m.left() - m.right() - m_control->sizeHint().width() - S16;
        const bool below = free < 220;
        if (below != m_controlBelow)
        {
            m_controlBelow = below;
            placeControl();
        }
    }
    updateTitleWrap();
    if (e->oldSize().width() != width())
    {
        for (QLayout* l : findChildren<QLayout*>()) // вложенные раскладки помнят высоту для прежнего переноса
            l->invalidate();
        layout()->invalidate(); // только здесь: в ответ на LayoutRequest это был бы бесконечный круг
    }
    keepHeight();
    placeReset();
}

void SettingRow::updateTitleWrap()
{
    // У QLabel с переносом слишком узкая «желаемая» ширина — переносим, только когда текст правда не влезает
    const QMargins m = m_below->contentsMargins();
    int avail = width() - m.left() - m.right();
    if (m_control && !m_controlBelow)
        avail -= m_control->sizeHint().width() + S16;
    if (!m_styleChip->isHidden())
        avail -= m_styleChip->sizeHint().width() + S8;
    if (m_resetButton && !m_resetButton->isHidden())
        avail -= m_resetButton->sizeHint().width() + S8;
    const bool wrap = QFontMetrics(m_titleLabel->font()).horizontalAdvance(m_info.title) > avail;
    if (wrap != m_titleLabel->wordWrap())
        m_titleLabel->setWordWrap(wrap);
}

void SettingRow::enterEvent(QEnterEvent* e)
{
    m_hoverAnim->to(1);
    QWidget::enterEvent(e);
}

void SettingRow::leaveEvent(QEvent* e)
{
    m_hoverAnim->to(0);
    QWidget::leaveEvent(e);
}

void SettingRow::paintEvent(QPaintEvent*)
{
    const Palette& p = pal();
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(3, 2, -3, -2);
    if (m_hover > 0.01 && isEnabled() && m_blocked.isEmpty() && !m_caption)
    {
        g.setPen(Qt::NoPen);
        g.setBrush(alpha(p.hover, int(p.hover.alpha() * m_hover)));
        g.drawRoundedRect(r, 6, 6);
    }
    if (m_flash > 0.01)
    {
        g.setPen(QPen(alpha(p.accent, int(200 * m_flash)), 1.5));
        g.setBrush(alpha(p.accent, int(46 * m_flash)));
        g.drawRoundedRect(r, 6, 6);
    }
    if (m_dot > 0.01)
    {
        const QRectF d = dotRect();
        g.setPen(Qt::NoPen);
        // Только отметка: у простых строк вместо неё кнопка «Вернуть»
        g.setBrush(!isEnabled() || !m_blocked.isEmpty() ? p.disabledText : alpha(p.subText, 180));
        g.drawEllipse(d.center(), 3.5 * m_dot, 3.5 * m_dot);
    }
}

// ---------- Toggle ----------

Toggle::Toggle(QWidget* parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    m_posAnim = new Tween(this, &m_pos, 160);
    m_hoverAnim = new Tween(this, &m_hover, 120);
    connect(this, &QAbstractButton::toggled, this, [this] { m_posAnim->to(isChecked() ? 1 : 0); });
}

void Toggle::checkStateSet()
{
    m_posAnim->to(isChecked() ? 1 : 0);
}

void Toggle::setStateText(bool on)
{
    m_text = on;
    updateGeometry();
    update();
}

QSize Toggle::sizeHint() const
{
    int w = 44;
    if (m_text)
    {
        const QFontMetrics fm(SetUi::font(Font::Body));
        w += qMax(fm.horizontalAdvance(TXT("Вкл")), fm.horizontalAdvance(TXT("Выкл"))) + S12;
    }
    return {w, 28};
}

void Toggle::enterEvent(QEnterEvent* e)
{
    m_hoverAnim->to(1);
    QAbstractButton::enterEvent(e);
}

void Toggle::leaveEvent(QEvent* e)
{
    m_hoverAnim->to(0);
    QAbstractButton::leaveEvent(e);
}

void Toggle::paintEvent(QPaintEvent*)
{
    const Palette& p = pal();
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    const bool en = isEnabled();
    const QRectF track(width() - 42.0, (height() - 20) / 2.0, 40, 20);

    if (m_text)
    {
        g.setFont(SetUi::font(Font::Body));
        g.setPen(en ? p.text : p.disabledText);
        g.drawText(QRectF(0, 0, track.left() - S12 + 2, height()), Qt::AlignRight | Qt::AlignVCenter,
                   isChecked() ? TXT("Вкл") : TXT("Выкл"));
    }

    const QColor off = en ? p.trackOff : p.disabledText;
    const QColor on = en ? p.accentFill : p.disabledText;
    QColor fill = alpha(on, int(255 * m_pos));
    if (en && m_hover > 0 && m_pos < 0.5)
        fill = mix(fill, p.hover, m_hover * (1 - m_pos));
    g.setPen(QPen(mix(off, on, m_pos), 1));
    g.setBrush(fill);
    g.drawRoundedRect(track.adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);

    const qreal d = 12 + 2 * m_hover * (en ? 1 : 0);
    const QPointF c(track.left() + 10 + 20 * m_pos, track.center().y());
    g.setPen(Qt::NoPen);
    g.setBrush(mix(off, en ? p.onAccent : p.window, m_pos));
    g.drawEllipse(c, d / 2, d / 2);

    if (hasFocus())
        SetUi::drawFocusRing(g, track, 10);
}

// ---------- CardPicker ----------

CardPicker::CardPicker(QWidget* parent) : QWidget(parent)
{
    QSizePolicy sp(QSizePolicy::Preferred, QSizePolicy::Preferred);
    sp.setHeightForWidth(true);
    setSizePolicy(sp);
}

int CardPicker::addCard(const QString& label, PreviewWidget* preview)
{
    auto* c = new PickerCard(label, this);
    c->aspect = m_aspect;
    if (preview)
    {
        preview->setParent(c);
        preview->setAttribute(Qt::WA_TransparentForMouseEvents);
        preview->show();
        c->setPreview(preview);
    }
    const int index = int(m_cards.size());
    m_cards.append(c);
    connect(c, &QAbstractButton::clicked, this, [this, index] {
        m_current = index;
        emit activated(index);
    });
    c->show();
    updateGeometry();
    relayout();
    return index;
}

int CardPicker::addCard(const QString& label, const QPixmap& pixmap)
{
    const int i = addCard(label, static_cast<PreviewWidget*>(nullptr));
    static_cast<PickerCard*>(m_cards[i])->pixmap = pixmap;
    updateGeometry();
    relayout();
    return i;
}

int CardPicker::addCard(const QString& label)
{
    return addCard(label, static_cast<PreviewWidget*>(nullptr));
}

void CardPicker::setCardToolTip(int index, const QString& tip)
{
    if (index >= 0 && index < m_cards.size())
        m_cards[index]->setToolTip(tip);
}

void CardPicker::setCardEnabled(int index, bool on)
{
    if (index >= 0 && index < m_cards.size())
        m_cards[index]->setEnabled(on);
}

void CardPicker::setAspect(qreal widthToHeight)
{
    m_aspect = qMax(0.3, widthToHeight);
    for (QAbstractButton* b : m_cards)
        static_cast<PickerCard*>(b)->aspect = m_aspect;
    updateGeometry();
    relayout();
}

void CardPicker::setMinCardWidth(int px)
{
    m_minW = qMax(60, px);
    updateGeometry();
    relayout();
}

void CardPicker::setCurrent(int index)
{
    m_current = index;
    if (index >= 0 && index < m_cards.size())
        m_cards[index]->setChecked(true);
    else
        for (QAbstractButton* b : m_cards)
        {
            // autoExclusive не даёт снять последнюю отметку — временно выключаем
            b->setAutoExclusive(false);
            b->setChecked(false);
            b->setAutoExclusive(true);
        }
    if (!isVisible())
        for (QAbstractButton* b : m_cards)
            static_cast<PickerCard*>(b)->syncSelection();
}

int CardPicker::columnsFor(int w) const
{
    const int n = int(m_cards.size());
    if (n == 0)
        return 1;
    const int fit = qMax(1, (w + kCardGap) / (m_minW + kCardGap));
    int cols = qMin(n, fit);
    const int rows = (n + cols - 1) / cols;
    return (n + rows - 1) / rows; // ровнее: 6 → 3+3, а не 4+2
}

int CardPicker::cardHeight(int cardW) const
{
    bool image = false;
    int lines = 1;
    const QFontMetrics fm(SetUi::font(Font::Body));
    for (QAbstractButton* b : m_cards)
    {
        auto* c = static_cast<PickerCard*>(b);
        image = image || c->hasImage();
        if (fm.horizontalAdvance(c->text()) > cardW - 2 * (S12 + 2))
            lines = 2;
    }
    for (QAbstractButton* b : m_cards)
        static_cast<PickerCard*>(b)->labelLines = lines;
    const int img = image ? int(std::ceil((cardW - 2.0 * kImgPad) / m_aspect)) + S8 : 0;
    return kImgPad + img + fm.height() * lines + S12 + 2;
}

int CardPicker::heightForWidth(int w) const
{
    const int cols = columnsFor(w);
    const int cardW = qMin(260, (w - (cols - 1) * kCardGap) / cols);
    const int rows = (int(m_cards.size()) + cols - 1) / qMax(1, cols);
    return rows * cardHeight(cardW) + qMax(0, rows - 1) * kCardGap;
}

QSize CardPicker::sizeHint() const
{
    const int n = qMax(1, int(qMin<qsizetype>(m_cards.size(), 4)));
    const int w = n * (m_minW + 30) + (n - 1) * kCardGap;
    return {w, heightForWidth(w)};
}

QSize CardPicker::minimumSizeHint() const
{
    return {m_minW, heightForWidth(m_minW)};
}

void CardPicker::resizeEvent(QResizeEvent*)
{
    relayout();
}

void CardPicker::relayout()
{
    const int cols = columnsFor(width());
    const int cardW = qMin(260, (width() - (cols - 1) * kCardGap) / cols);
    const int cardH = cardHeight(cardW);
    for (int i = 0; i < m_cards.size(); ++i)
        m_cards[i]->setGeometry((i % cols) * (cardW + kCardGap), (i / cols) * (cardH + kCardGap), cardW, cardH);
}

// ---------- ResetButton ----------

ResetButton::ResetButton(const QString& tip, QWidget* parent) : QAbstractButton(parent)
{
    setToolTip(tip);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
}

QSize ResetButton::sizeHint() const { return {Theme::Scale::HitMin, Theme::Scale::HitMin}; }

void ResetButton::setShown(qreal k)
{
    m_k = k;
    update();
}

void ResetButton::paintEvent(QPaintEvent*)
{
    const Palette& p = pal();
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    if (m_k < 1) // вырастает из точки
    {
        g.setOpacity(m_k);
        g.translate(QRectF(rect()).center());
        g.scale(0.5 + 0.5 * m_k, 0.5 + 0.5 * m_k);
        g.translate(-QRectF(rect()).center());
    }
    const QRectF r = QRectF(rect()).adjusted(3.5, 3.5, -3.5, -3.5);
    const bool hot = underMouse();
    // Как включённый переключатель: в тёмной теме белая с чёрным значком, в светлой наоборот
    g.setPen(Qt::NoPen);
    g.setBrush(isDown() ? mix(p.accentFill, p.card, 0.3) : hot ? mix(p.accentFill, p.card, 0.15) : p.accentFill);
    g.drawRoundedRect(r, 6, 6);
    const QColor ink = p.onAccent;
    // Значок «вернуть»: почти полный круг против часовой и уголок-стрелка в его начале (сетка 24×24)
    QPainterPath sign;
    sign.arcMoveTo(QRectF(3, 3, 18, 18), 180);
    sign.arcTo(QRectF(3, 3, 18, 18), 180, 317);
    sign.lineTo(3, 8);
    sign.moveTo(3, 3);
    sign.lineTo(3, 8);
    sign.lineTo(8, 8);
    constexpr qreal Px = 13;
    g.translate(QRectF(rect()).center() - QPointF(Px / 2, Px / 2));
    g.scale(Px / 24, Px / 24);
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(ink, 1.4 * 24 / Px, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    g.drawPath(sign);
    g.resetTransform();
    if (hasFocus())
        SetUi::drawFocusRing(g, r, 6);
}

// ---------- SliderRow ----------

SliderRow::SliderRow(int min, int max, const QString& suffix, QWidget* parent) : QWidget(parent), m_suffix(suffix)
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(S8);
    m_slider = new QuietSlider;
    m_slider->setRange(min, max);
    m_slider->setMinimumWidth(150);
    m_slider->setCursor(Qt::PointingHandCursor);
    h->addWidget(m_slider, 1);
    m_label = new QLabel;
    m_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(m_label);
    m_spin = new QuietSpin;
    m_spin->setRange(min, max);
    m_spin->setSuffix(suffix);
    m_spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_spin->setAlignment(Qt::AlignRight);
    m_spin->hide();
    h->addWidget(m_spin);

    connect(m_slider, &QSlider::valueChanged, this, [this](int v) {
        showValue(v);
        if (!m_slider->signalsBlocked())
            emit valueChanged(v);
    });
    connect(m_spin, &QSpinBox::valueChanged, this, [this](int v) { m_slider->setValue(v); });
    showValue(m_slider->value());
}

void SliderRow::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::EnabledChange)
        showValue(m_slider->value());
}

int SliderRow::value() const
{
    return m_slider->value();
}

void SliderRow::setValue(int v)
{
    {
        const QSignalBlocker b(m_slider);
        m_slider->setValue(v);
    }
    showValue(m_slider->value());
}

void SliderRow::setStep(int step)
{
    m_slider->setSingleStep(step);
    m_slider->setPageStep(step * 5);
    m_spin->setSingleStep(step);
}

void SliderRow::setFormatter(std::function<QString(int)> f)
{
    m_format = std::move(f);
    showValue(m_slider->value());
}

void SliderRow::setEditable(bool on)
{
    m_spin->setVisible(on);
    m_label->setVisible(!on);
}

QSize SliderRow::sizeHint() const
{
    return {300, 30};
}

void SliderRow::showValue(int v)
{
    const QString text = m_format ? m_format(v) : QString::number(v) + m_suffix;
    m_label->setText(isEnabled() ? text : QStringLiteral("—"));   // погашенный: сохранённое число сейчас не действует
    // Ширина подписи — по самому длинному значению, чтобы ползунок не прыгал
    const QFontMetrics fm(m_label->font());
    const QString wide = m_format ? m_format(m_slider->maximum()) : QString::number(m_slider->maximum()) + m_suffix;
    m_label->setMinimumWidth(qMax(fm.horizontalAdvance(wide), fm.horizontalAdvance(text)) + 4);
    {
        const QSignalBlocker b(m_spin);
        m_spin->setValue(v);
    }
}

// ---------- ColorButton ----------

ColorButton::ColorButton(QWidget* parent) : QAbstractButton(parent)
{
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    m_hoverAnim = new Tween(this, &m_hover, 120);
    connect(this, &QAbstractButton::clicked, this, [this] {
        const QColor c = Ask::color(window(), TXT("Цвет"), m_color);
        if (!c.isValid() || c == m_color)
            return;
        setColor(c);
        emit colorPicked(c);
    });
}

void ColorButton::setColor(const QColor& c)
{
    m_color = c;
    setToolTip(c.name().toUpper());
    update();
}

void ColorButton::enterEvent(QEnterEvent* e)
{
    m_hoverAnim->to(1);
    QAbstractButton::enterEvent(e);
}

void ColorButton::leaveEvent(QEvent* e)
{
    m_hoverAnim->to(0);
    QAbstractButton::leaveEvent(e);
}

void ColorButton::paintEvent(QPaintEvent*)
{
    const Palette& p = pal();
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled())
        g.setOpacity(0.45);
    const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    g.setPen(QPen(mix(p.controlBorder, p.accent, m_hover), 1 + m_hover));
    g.setBrush(p.control);
    g.drawRoundedRect(r, 7, 7);
    g.setPen(QPen(alpha(p.text, 40), 1));
    g.setBrush(m_color);
    g.drawRoundedRect(r.adjusted(3.5, 3.5, -3.5, -3.5), 4, 4);
    if (hasFocus())
        SetUi::drawFocusRing(g, r, 7);
}

// ---------- Collapsible ----------

Collapsible::Collapsible(const QString& title, QWidget* parent) : QWidget(parent)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* head = new CollapseHeader(title.isEmpty() ? TXT("Дополнительно") : title, &m_open, this);
    head->summary = [this, head] {
        QStringList names;
        for (const SettingRow* r : m_group->findChildren<SettingRow*>())
        {
            if (head->glyphRow.isEmpty())
                head->glyphRow = r->id();
            if (!m_expanded && !r->isHidden())
                names << r->title();
        }
        return names;
    };
    m_header = head;
    v->addWidget(m_header);
    init();
    m_group->setBare(); // заголовок и строки — одна карточка
}

void Collapsible::paintEvent(QPaintEvent*)
{
    if (m_head)
        return;
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    const qreal rad = cardRadius();
    g.setPen(QPen(pal().cardBorder, 1));
    g.setBrush(pal().cardFill);
    g.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
}

void Collapsible::updateMark()
{
    bool any = false;
    for (const SettingRow* r : m_group->findChildren<SettingRow*>())
        any = any || (r->isModified() && !r->isHidden());
    if (m_head)
        m_head->setInnerModified(any && !m_expanded);
    else
    {
        static_cast<CollapseHeader*>(m_header)->mark = any;
        m_header->update();
    }
}

Collapsible::Collapsible(SettingRow* head, QWidget* parent) : QWidget(parent), m_head(head)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* top = new QHBoxLayout;
    top->setContentsMargins(0, 0, S8, 0);
    top->setSpacing(0);
    top->addWidget(head, 1);
    m_header = new Chevron(&m_open, this);
    m_header->setAccessibleName(head->title());
    m_header->setAccessibleDescription(TXT("Дополнительно"));
    top->addWidget(m_header, 0, Qt::AlignVCenter);
    v->addLayout(top);
    init();
    m_group->setFlat();
}

QString Collapsible::title() const
{
    return m_head ? m_head->title() : m_header->text();
}

// Щелчок по самой строке тоже раскрывает: в стрелку можно не целиться
void Collapsible::mousePressEvent(QMouseEvent* e)
{
    if (m_head && e->button() == Qt::LeftButton && m_head->geometry().contains(e->position().toPoint()))
        setExpanded(!m_expanded);
    else
        QWidget::mousePressEvent(e);
}

void Collapsible::init()
{
    auto* v = static_cast<QVBoxLayout*>(layout());
    m_body = new QWidget;
    auto* bv = new QVBoxLayout(m_body);
    bv->setContentsMargins(0, 0, 0, 0);
    m_group = new SettingGroup;
    bv->addWidget(m_group);
    m_body->setMaximumHeight(0);
    m_body->hide();
    v->addWidget(m_body);

    m_anim = new Tween(this, &m_open, 200);
    m_anim->onStep = [this](qreal k) {
        if (m_anim->state() == QAbstractAnimation::Running)
        {
            m_body->setMaximumHeight(int(k * m_body->sizeHint().height()));
            refitPage(this);
        }
        m_header->update();
    };
    connect(m_anim, &QAbstractAnimation::finished, this, [this] {
        m_body->setMaximumHeight(m_expanded ? QWIDGETSIZE_MAX : 0);
        m_body->setVisible(m_expanded);
        refitPage(this);
    });
    connect(m_header, &QAbstractButton::clicked, this, [this] { setExpanded(!m_expanded); });
}

SettingRow* Collapsible::addRow(const SettingInfo& info)
{
    return m_group->addRow(info);
}

void Collapsible::setExpanded(bool on, bool animate)
{
    m_expanded = on;
    if (on)
        m_body->show();
    updateMark();
    if (animate)
        m_anim->to(on ? 1 : 0);
    if (!animate || m_anim->state() != QAbstractAnimation::Running)
    {
        m_anim->jump(on ? 1 : 0);
        m_body->setMaximumHeight(on ? QWIDGETSIZE_MAX : 0);
        m_body->setVisible(on);
        refitPage(this);
    }
}

// ---------- помощники ----------

QPushButton* actionButton(const QString& text, bool primary)
{
    auto* b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    if (primary)
        b->setObjectName(QStringLiteral("primary"));
    return b;
}

QWidget* hbox(const QList<QWidget*>& widgets, int spacing)
{
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(spacing);
    for (QWidget* x : widgets)
        h->addWidget(x);
    return w;
}

QComboBox* comboBox(const QStringList& items)
{
    auto* c = new QuietCombo;
    c->addItems(items);
    c->setCursor(Qt::PointingHandCursor);
    return c;
}
