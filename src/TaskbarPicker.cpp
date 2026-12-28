#include "TaskbarPicker.h"
#include "SearchExtras.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

#include "Lang.h"
#include "Settings.h"
#include "TaskbarModel.h"
#include "TaskbarWindow.h"
#include "Theme.h"
#include "UserIsland.h"
#include "settings/Components.h"

namespace
{
    constexpr int IdRole = Qt::UserRole, OnRole = Qt::UserRole + 1, CanRole = Qt::UserRole + 2;
    constexpr int HeadH = 26, LeftW = 300, Gutter = 10;

    // Порядок строк: по группам, внутри — от частого к редкому (порядок видов в меню «Добавить» не меняется)
    QStringList order()
    {
        QStringList out{"start", "apps", "search", "context", "taskview", "desktops", "desktop", "sound", "mic", "player",
                        "lang", "net", "netspeed", "brightness", "battery", "tray", "sysmon", "energy", "ailimits", "clock", "notify", "timer", "zones",
                        "notes", "auto", "screentext", "power"};
        for (const Taskbar::Kind& k : Taskbar::kinds())
            if (!out.contains(k.id))
                out << k.id;
        return out;
    }

    // Из чего состоит элемент: бит маски и название. Пусто — частей нет
    QList<std::pair<int, QString>> partsOf(const QString& id)
    {
        if (id == QLatin1String("sysmon"))
            return {{1, TXT("ЦП")}, {2, TXT("ОЗУ")}, {4, TXT("Видеокарта")}, {16, TXT("Видеопамять")}, {8, TXT("Диск C:")}};
        if (id == QLatin1String("ailimits"))
            return {{1, QStringLiteral("Claude")}, {2, QStringLiteral("ChatGPT")}};
        return {};
    }

    int maskOf(const QString& id)
    {
        const Settings& s = Settings::get();
        return id == QLatin1String("sysmon") ? Settings::sysmonMask(s.sysmonMetrics) : id == QLatin1String("ailimits") ? Settings::limitsMask(s.limitsServices) : 0;
    }

    QString fold(const QString& s) { return s.toLower().replace(QChar(0x0451), QChar(0x0435)); } // ё → е

    // Подходит ли строка запросу — как набран или в другой раскладке («фа» = «af»)
    bool asked(const QString& hay, const QString& query)
    {
        const QString h = fold(hay);
        if (h.contains(fold(query)))
            return true;
        for (const QString& v : SearchExtras::variants(query))
            if (!v.isEmpty() && h.contains(fold(v)))
                return true;
        return false;
    }

    // Значки строк: линиями в квадрате 16×16
    void drawKind(QPainter& g, const QString& id, const QRectF& box, const QColor& color)
    {
        g.save();
        g.setRenderHint(QPainter::Antialiasing);
        g.translate(box.topLeft());
        g.scale(box.width() / 16.0, box.height() / 16.0);
        g.setPen(QPen(color, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        g.setBrush(Qt::NoBrush);
        const auto line = [&g](qreal x1, qreal y1, qreal x2, qreal y2) { g.drawLine(QPointF(x1, y1), QPointF(x2, y2)); };
        const auto rect = [&g](qreal x, qreal y, qreal w, qreal h, qreal r = 1.5) { g.drawRoundedRect(QRectF(x, y, w, h), r, r); };
        const auto poly = [&g](std::initializer_list<QPointF> p) { g.drawPolyline(QPolygonF(QList<QPointF>(p))); };
        const auto circle = [&g](qreal x, qreal y, qreal r) { g.drawEllipse(QPointF(x, y), r, r); };
        const auto dot = [&g, &color](qreal x, qreal y, qreal r = 0.9) {
            g.save();
            g.setPen(Qt::NoPen);
            g.setBrush(color);
            g.drawEllipse(QPointF(x, y), r, r);
            g.restore();
        };
        if (id == QLatin1String("start"))
        {
            for (const qreal x : {2.0, 9.0})
                for (const qreal y : {2.0, 9.0})
                    rect(x, y, 5, 5, 1);
        }
        else if (id == QLatin1String("apps") || id == QLatin1String("context"))
        {
            rect(1.5, 2.5, 13, 11);
            line(1.5, 5.8, 14.5, 5.8);
            if (id == QLatin1String("context"))
                dot(12, 4.2);
        }
        else if (id == QLatin1String("search"))
        {
            circle(6.8, 6.8, 4.6);
            line(10.3, 10.3, 14, 14);
        }
        else if (id == QLatin1String("taskview"))
        {
            rect(1.5, 3.5, 8.5, 9);
            rect(12, 3.5, 2.5, 3.5, 0.8);
            rect(12, 9, 2.5, 3.5, 0.8);
        }
        else if (id == QLatin1String("desktops"))
        {
            rect(1.5, 3.5, 5.5, 9);
            rect(9, 3.5, 5.5, 9);
        }
        else if (id == QLatin1String("desktop"))
        {
            rect(1.5, 2.5, 13, 9);
            line(8, 11.5, 8, 14);
            line(5, 14, 11, 14);
        }
        else if (id == QLatin1String("sound"))
        {
            poly({{2, 6}, {4.5, 6}, {8, 3}, {8, 13}, {4.5, 10}, {2, 10}, {2, 6}});
            g.drawArc(QRectF(6.5, 4.5, 6, 7), -60 * 16, 120 * 16);
            g.drawArc(QRectF(6, 2.5, 9, 11), -55 * 16, 110 * 16);
        }
        else if (id == QLatin1String("mic"))
        {
            rect(5.5, 1.5, 5, 8.5, 2.5);
            g.drawArc(QRectF(3.5, 3.5, 9, 8.5), 180 * 16, 180 * 16);
            line(8, 12, 8, 14.5);
        }
        else if (id == QLatin1String("player"))
        {
            circle(4.3, 12, 2.2);
            circle(11.8, 10.5, 2.2);
            poly({{6.5, 12}, {6.5, 3.5}, {14, 2}, {14, 10.5}});
        }
        else if (id == QLatin1String("lang"))
        {
            rect(1.5, 3.5, 13, 9);
            for (const qreal x : {4.3, 6.8, 9.3, 11.8})
                dot(x, 6.4, 0.7);
            line(5, 10, 11, 10);
        }
        else if (id == QLatin1String("net"))
        {
            g.drawArc(QRectF(0.5, 3, 15, 15), 45 * 16, 90 * 16);
            g.drawArc(QRectF(3.5, 6, 9, 9), 45 * 16, 90 * 16);
            dot(8, 12.4, 1.2);
        }
        else if (id == QLatin1String("netspeed"))
        {
            line(5, 3, 5, 13);
            line(2.5, 10.5, 5, 13);
            line(7.5, 10.5, 5, 13);
            line(11, 3, 11, 13);
            line(8.5, 5.5, 11, 3);
            line(13.5, 5.5, 11, 3);
        }
        else if (id == QLatin1String("notify"))
        {
            g.drawArc(QRectF(4, 3, 8, 8), 0, 180 * 16);
            line(4, 7, 4, 11);
            line(12, 7, 12, 11);
            line(3, 12, 13, 12);
            line(7, 14.4, 9, 14.4);
        }
        else if (id == QLatin1String("brightness"))
        {
            circle(8, 8, 3);
            for (int a = 0; a < 8; ++a)
            {
                g.save();
                g.translate(8, 8);
                g.rotate(a * 45);
                line(0, 5.2, 0, 6.8);
                g.restore();
            }
        }
        else if (id == QLatin1String("battery"))
        {
            rect(1.5, 4.5, 11.5, 7);
            line(14.8, 6.8, 14.8, 9.2);
            line(4, 6.8, 4, 9.2);
            line(6.5, 6.8, 6.5, 9.2);
        }
        else if (id == QLatin1String("tray"))
        {
            rect(1.5, 3.5, 13, 9);
            for (const qreal x : {5.0, 8.0, 11.0})
                dot(x, 8, 1.0);
        }
        else if (id == QLatin1String("sysmon"))
        {
            rect(4, 4, 8, 8);
            for (const qreal x : {6.3, 9.7})
            {
                line(x, 1.5, x, 4);
                line(x, 12, x, 14.5);
                line(1.5, x, 4, x);
                line(12, x, 14.5, x);
            }
        }
        else if (id == QLatin1String("energy"))
            poly({{9, 1.5}, {3.5, 9}, {7.5, 9}, {7, 14.5}, {12.5, 7}, {8.5, 7}, {9, 1.5}});
        else if (id == QLatin1String("ailimits"))
        {
            line(8, 2, 8, 14);
            line(2, 8, 14, 8);
            line(3.8, 3.8, 12.2, 12.2);
            line(12.2, 3.8, 3.8, 12.2);
        }
        else if (id == QLatin1String("clock"))
        {
            circle(8, 8, 6.3);
            poly({{8, 4.5}, {8, 8}, {10.8, 9.5}});
        }
        else if (id == QLatin1String("timer"))
        {
            circle(8, 9, 5.5);
            line(8, 9, 8, 6);
            line(6.2, 1.5, 9.8, 1.5);
            line(8, 1.5, 8, 3.5);
        }
        else if (id == QLatin1String("zones"))
        {
            circle(8, 8, 6.3);
            line(1.7, 8, 14.3, 8);
            g.drawEllipse(QRectF(5, 1.7, 6, 12.6));
        }
        else if (id == QLatin1String("notes"))
        {
            for (const qreal y : {4.0, 8.0, 12.0})
            {
                line(6.5, y, 14, y);
                dot(2.8, y, 1.1);
            }
        }
        else if (id == QLatin1String("auto"))
        {
            poly({{9.5, 1.5}, {3.5, 1.5}, {3.5, 14.5}, {12.5, 14.5}, {12.5, 4.5}, {9.5, 1.5}, {9.5, 4.5}, {12.5, 4.5}});
            line(5.8, 8, 10.2, 8);
            line(5.8, 11, 10.2, 11);
        }
        else if (id == QLatin1String("screentext"))
        {
            poly({{1.5, 4.5}, {1.5, 1.5}, {4.5, 1.5}});
            poly({{11.5, 1.5}, {14.5, 1.5}, {14.5, 4.5}});
            poly({{14.5, 11.5}, {14.5, 14.5}, {11.5, 14.5}});
            poly({{4.5, 14.5}, {1.5, 14.5}, {1.5, 11.5}});
            line(4.5, 5.8, 11.5, 5.8);
            line(4.5, 8.2, 11.5, 8.2);
            line(4.5, 10.6, 9, 10.6);
        }
        else if (id == QLatin1String("power"))
        {
            g.drawArc(QRectF(2.5, 3, 11, 11), 125 * 16, 290 * 16);
            line(8, 1.5, 8, 7.5);
        }
        else if (UserIsland::isMine(id)) // </>
        {
            poly({{5, 4}, {1.5, 8}, {5, 12}});
            poly({{11, 4}, {14.5, 8}, {11, 12}});
            line(9.3, 2.5, 6.7, 13.5);
        }
        else
            rect(2.5, 2.5, 11, 11);
        g.restore();
    }

    QColor mix(const QColor& c, double a)
    {
        QColor out = c;
        out.setAlphaF(float(a));
        return out;
    }

    QFont rowFont()
    {
        QFont f = SetUi::font(SetUi::Font::Body);
        f.setPixelSize(13);
        return f;
    }
    int nameWidth(int rowW) { return rowW - 40 - 40 - 8 - 8; } // значок слева, переключатель справа

    // Длинное название (на французском) переносится на вторую строку, а не обрезается
    bool twoLines(const QString& name, int w) { return QFontMetrics(rowFont()).horizontalAdvance(name) > w; }
    QFont smallRowFont()
    {
        QFont f = rowFont();
        f.setPixelSize(12);
        return f;
    }
    bool nameFits(const QString& name, int w, int h)
    {
        if (!twoLines(name, w))
            return true;
        const QRect r = QFontMetrics(smallRowFont()).boundingRect(QRect(0, 0, w, 1000), Qt::TextWordWrap, name);
        return r.width() <= w && r.height() <= h;
    }

    QRect toggleRect(const QRect& row) { return QRect(row.right() + 1 - 48, row.center().y() - 9, 40, 20); }

    // Цвет значка — по группе, в тех же тонах, что разделы настроек
    QColor groupTint(const QString& id)
    {
        const Taskbar::Kind* k = Taskbar::kind(id);
        const QString c = k ? k->category : QString();
        const QColor t = c == TXT("Окна и запуск")   ? QColor(0x6F, 0xA8, 0xFF)
                         : c == TXT("Звук и музыка") ? QColor(0xE5, 0x8B, 0xB5)
                         : c == TXT("Состояние ПК")  ? QColor(0x4F, 0xC9, 0xB8)
                         : c == TXT("Время")         ? QColor(0xE3, 0xC0, 0x4F)
                                                     : QColor(0xB0, 0x8C, 0xFF);
        return SetUi::ensureContrast(t, SetUi::pal().card, 3.2);
    }

    class RowDelegate : public QStyledItemDelegate
    {
    public:
        RowDelegate(int rowH, const bool* keyRing, QObject* parent) : QStyledItemDelegate(parent), m_h(rowH), m_ring(keyRing) {}
        QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& i) const override
        {
            return QSize(100, i.data(IdRole).toString().isEmpty() ? HeadH : m_h);
        }
        void paint(QPainter* g, const QStyleOptionViewItem& o, const QModelIndex& i) const override
        {
            const SetUi::Palette& p = SetUi::pal();
            const QString id = i.data(IdRole).toString();
            const QRect r = o.rect;
            g->save();
            g->setRenderHint(QPainter::Antialiasing);
            if (id.isEmpty())
            {
                QFont f = SetUi::font(SetUi::Font::Small);
                f.setWeight(QFont::DemiBold);
                g->setFont(f);
                g->setPen(p.subText);
                g->drawText(r.adjusted(8, 0, 0, -4), Qt::AlignLeft | Qt::AlignBottom, i.data().toString());
                g->restore();
                return;
            }
            const bool selected = o.state & QStyle::State_Selected;
            if (selected || (o.state & QStyle::State_MouseOver))
            {
                g->setPen(Qt::NoPen);
                g->setBrush(mix(p.text, selected ? 0.11 : 0.06));
                g->drawRoundedRect(r, 6, 6);
            }
            const bool on = i.data(OnRole).toBool(), can = i.data(CanRole).toBool();
            const QColor name = can || on ? p.text : p.subText;
            drawKind(*g, id, QRectF(r.left() + 10, r.center().y() - 8.5, 18, 18), can || on ? groupTint(id) : name);
            const int w = nameWidth(r.width());
            const QString title = i.data().toString();
            const bool wrap = twoLines(title, w) && nameFits(title, w, r.height());
            const QFont f = wrap ? smallRowFont() : rowFont();
            g->setFont(f);
            g->setPen(name);
            g->drawText(QRect(r.left() + 40, r.top(), w, r.height()), Qt::AlignLeft | Qt::AlignVCenter | (wrap ? Qt::TextWordWrap : 0),
                        wrap ? title : QFontMetrics(f).elidedText(title, Qt::ElideRight, w));

            // Переключатель — как в настройках
            const QRectF track = toggleRect(r);
            const QColor off = can || on ? p.trackOff : p.disabledText;
            g->setPen(QPen(on ? p.accentFill : off, 1));
            g->setBrush(on ? QBrush(p.accentFill) : QBrush(Qt::NoBrush));
            g->drawRoundedRect(track.adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
            g->setPen(Qt::NoPen);
            g->setBrush(on ? p.onAccent : off);
            g->drawEllipse(QPointF(track.left() + (on ? 30 : 10), track.center().y()), 6, 6);
            if (selected && *m_ring && (o.widget && o.widget->hasFocus()))
                SetUi::drawFocusRing(*g, QRectF(r).adjusted(3, 3, -3, -3), 4);
            g->restore();
        }

    private:
        int m_h;
        const bool* m_ring;
    };

    QString rgba(const QColor& c)
    {
        return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
    }

    QPushButton* button(const QString& text, const char* name, QWidget* parent = nullptr)
    {
        auto* b = new QPushButton(text, parent);
        b->setObjectName(QString::fromLatin1(name));
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::TabFocus); // кольцо фокуса — только тому, кто ходит клавиатурой
        b->setAutoDefault(false);
        return b;
    }

    QLabel* label(const char* name, int px, bool wrap, QWidget* parent = nullptr)
    {
        auto* l = new QLabel(parent);
        l->setObjectName(QString::fromLatin1(name));
        QFont f = SetUi::font(SetUi::Font::Body);
        f.setPixelSize(px);
        l->setFont(f);
        l->setWordWrap(wrap);
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    void clearLayout(QLayout* l)
    {
        while (QLayoutItem* it = l->takeAt(0))
        {
            if (QWidget* w = it->widget())
            {
                w->hide();
                w->setParent(nullptr);
                w->deleteLater();
            }
            else if (QLayout* sub = it->layout())
                clearLayout(sub);
            delete it;
        }
    }
}

QString TaskbarPicker::lookKey()
{
    return Lang::current() + ownStyle();
}

QString TaskbarPicker::ownStyle()
{
    SetUi::updatePalette();
    const SetUi::Palette& p = SetUi::pal();
    const QColor ring = SetUi::alpha(p.text, 153);
    // В светлой теме почти белая заливка кнопок на белом не видна
    const QColor fill = p.light ? p.controlHover : p.control, chosen = p.light ? p.controlHover.darker(105) : p.controlHover;
    QString s = SetUi::styleSheet();
    s += QStringLiteral(
             "QWidget#host, QWidget#plain, QStackedWidget { background: transparent; }"
             "QLineEdit { background: %1; border: 1px solid %2; border-radius: 6px; padding: 4px 6px 4px 30px; min-height: 24px; }"
             "QLineEdit:focus { border: 2px solid %3; padding: 3px 5px 3px 29px; }"
             "QListWidget { background: transparent; border: none; outline: none; }"
             "QFrame#line { background: %4; border: none; }"
             "QFrame#segments { background: %1; border-radius: 7px; }"
             "QPushButton { border: 1px solid %2; border-radius: 6px; padding: 4px 14px; min-height: 20px; }"
             "QPushButton:focus { border: 2px solid %3; padding: 3px 13px; }"
             "QPushButton#seg { background: transparent; border: 1px solid transparent; border-radius: 5px; padding: 0 10px; min-height: 24px; }"
             "QPushButton#seg:checked { background: %5; border-color: %2; }"
             "QPushButton#seg:focus { border: 2px solid %3; padding: 0 9px; }"
             "QPushButton#chip { background: %1; border: 1px solid transparent; padding: 0 8px; min-height: 26px; min-width: 12px; }"
             "QPushButton#chip:hover { border-color: %2; }"
             "QPushButton#chip:checked, QPushButton#chip:checked:disabled { background: %5; border: 1px solid %6; color: %7; }"
             "QPushButton#chip:focus { border: 2px solid %3; padding: 0 7px; }"
             "QPushButton#link { background: transparent; border: 1px solid transparent; padding: 1px 0; min-height: 16px; text-align: left; text-decoration: underline; }"
             "QPushButton#link:focus { border: 2px solid %3; padding: 0; }"
             "QFrame#undo { background: %1; border-radius: 6px; }"
             "QPushButton#undoBtn { min-height: 18px; padding: 2px 10px; font-weight: 600; }"
             "QScrollArea#plate { background: %8; border: none; border-radius: 8px; }"
             "QScrollArea#plate > QWidget#qt_scrollarea_viewport, QScrollArea#plate QLabel { background: transparent; }"
             "QScrollBar:vertical { background: transparent; width: 6px; margin: 0; }"
             "QScrollBar::handle:vertical { background: %9; border-radius: 3px; min-height: 32px; }"
             "QScrollBar:horizontal { background: transparent; height: 6px; margin: 0 6px; }"
             "QScrollBar::handle:horizontal { background: %9; border-radius: 3px; min-width: 32px; }"
             "QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }"
             "QScrollBar::add-page, QScrollBar::sub-page { background: none; }")
             .arg(rgba(fill), rgba(p.controlBorder), rgba(ring), rgba(p.cardBorder), rgba(chosen), rgba(SetUi::alpha(p.text, 120)),
                  rgba(p.text), Theme::PanelBg.color().name(), rgba(SetUi::alpha(p.text, 125)));
    return s;
}

TaskbarPicker::TaskbarPicker(TaskbarWindow* bar, QWidget* parent, const QSize& room)
    : Ask::Window(parent, TXT("Добавить на панель"), ownStyle()), m_bar(bar) // так же, как пункт меню
{
    m_look = lookKey();
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    const QScreen* sc = bar && bar->screen() ? bar->screen() : screen();
    const QSize space = room.isValid() ? room : sc->availableGeometry().size();
    const int W = qMin(800, space.width() - 32), H = qMin(600, space.height() - 16);
    setFixedSize(W, H);
    if (H < 520)
    {
        m_rowH = 32;
        m_plateH = 72;
    }
    m_rightW = W - 16 * 2 - LeftW - 16 * 2 - 1;

    QVBoxLayout* root = body();
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(12);

    // Шапка: заголовок и переключатель «Все» | «На панели»
    QLayoutItem* first = root->takeAt(0);
    auto* title = qobject_cast<QLabel*>(first->widget());
    delete first;
    QFont tf = title->font();
    tf.setPixelSize(15);
    title->setFont(tf);
    auto* head = new QHBoxLayout;
    head->addWidget(title, 1);
    auto* segments = new QFrame(this);
    segments->setObjectName(QStringLiteral("segments"));
    segments->setFixedHeight(32);
    auto* sl = new QHBoxLayout(segments);
    sl->setContentsMargins(2, 2, 2, 2);
    sl->setSpacing(2);
    auto* group = new QButtonGroup(this);
    m_all = button(TXT("Все"), "seg", segments);
    m_onPanel = button(QString(), "seg", segments);
    for (QPushButton* b : {m_all, m_onPanel})
    {
        b->setCheckable(true);
        group->addButton(b);
        sl->addWidget(b);
    }
    m_all->setChecked(true);
    connect(m_all, &QPushButton::clicked, this, [this] { setFilter(false); });
    connect(m_onPanel, &QPushButton::clicked, this, [this] { setFilter(true); });
    head->addWidget(segments);
    root->addLayout(head);

    auto* middle = new QHBoxLayout;
    middle->setSpacing(16);

    // Слева: поиск и список
    auto* leftBox = new QVBoxLayout;
    leftBox->setSpacing(8);
    m_search = new QLineEdit(this);
    m_search->setFixedSize(LeftW, 34);
    m_search->setPlaceholderText(TXT("Найти элемент"));
    m_search->setAccessibleName(TXT("Найти элемент"));
    {
        // Лупа — своей надписью внутри поля: значок-действие QLineEdit со стилем окна встаёт криво
        const qreal dpr = devicePixelRatioF();
        QPixmap pm(QSize(14, 14) * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter g(&pm);
        drawKind(g, QStringLiteral("search"), QRectF(0, 0, 14, 14), SetUi::pal().subText);
        g.end();
        auto* lens = new QLabel(m_search);
        lens->setPixmap(pm);
        lens->setGeometry(11, 10, 14, 14);
        lens->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    m_search->setClearButtonEnabled(true);
    leftBox->addWidget(m_search);
    m_left = new QStackedWidget(this);
    m_left->setFixedWidth(LeftW);
    m_list = new QListWidget;
    m_list->setItemDelegate(new RowDelegate(m_rowH, &m_keyRing, m_list));
    m_list->setMouseTracking(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setAccessibleName(TXT("Добавить на панель"));
    m_list->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);
    m_left->addWidget(m_list);
    auto* empty = new QWidget;
    empty->setObjectName(QStringLiteral("plain"));
    auto* ev = new QVBoxLayout(empty);
    ev->setContentsMargins(0, 24, 0, 0);
    ev->setSpacing(10);
    m_emptyTitle = label("title", 13, true);
    QFont ef = m_emptyTitle->font();
    ef.setWeight(QFont::DemiBold);
    m_emptyTitle->setFont(ef);
    m_emptyTitle->setAlignment(Qt::AlignCenter);
    m_emptyClear = button(TXT("Очистить поиск"), "plainBtn");
    connect(m_emptyClear, &QPushButton::clicked, this, [this] {
        m_search->clear();
        m_search->setFocus();
    });
    ev->addWidget(m_emptyTitle);
    ev->addWidget(m_emptyClear, 0, Qt::AlignHCenter);
    ev->addStretch(1);
    m_left->addWidget(empty);
    leftBox->addWidget(m_left, 1);
    middle->addLayout(leftBox);

    auto* line = new QFrame(this);
    line->setObjectName(QStringLiteral("line"));
    line->setFixedWidth(1);
    middle->addWidget(line);

    // Справа: подробности выбранного
    m_right = new QStackedWidget(this);
    m_right->setFixedWidth(m_rightW);
    auto* detail = new QWidget;
    detail->setObjectName(QStringLiteral("plain"));
    auto* dv = new QVBoxLayout(detail);
    dv->setContentsMargins(0, 0, 0, 0);
    dv->setSpacing(10);
    m_scroll = new QScrollArea;
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFocusPolicy(Qt::NoFocus);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_host = new QWidget;
    m_host->setObjectName(QStringLiteral("host"));
    auto* hv = new QVBoxLayout(m_host);
    hv->setContentsMargins(0, 0, 0, 0);
    hv->setSpacing(10);
    m_name = label("title", 15, true);
    QFont nf = m_name->font();
    nf.setWeight(QFont::DemiBold);
    m_name->setFont(nf);
    m_desc = label("sub", 13, true);
    auto* about = new QVBoxLayout;
    about->setSpacing(2);
    about->addWidget(m_name);
    about->addWidget(m_desc);
    hv->addLayout(about);
    m_plate = new QScrollArea;
    m_plate->setObjectName(QStringLiteral("plate"));
    m_plate->setFixedHeight(m_plateH);
    m_plate->setWidgetResizable(true);
    m_plate->setFocusPolicy(Qt::NoFocus);
    m_plate->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_preview = new QLabel;
    m_preview->setAlignment(Qt::AlignCenter);
    m_plate->setWidget(m_preview);
    hv->addWidget(m_plate);
    m_settings = new QWidget;
    m_settings->setObjectName(QStringLiteral("plain"));
    auto* st = new QVBoxLayout(m_settings);
    st->setContentsMargins(0, 0, 0, 0);
    st->setSpacing(8);
    hv->addWidget(m_settings);
    hv->addStretch(1);
    m_scroll->setWidget(m_host);
    dv->addWidget(m_scroll, 1);
    // Снаружи прокрутки: на низком экране кнопка и пометка остаются на виду
    m_more = button(TXT("Добавить ещё один"), "plainBtn");
    connect(m_more, &QPushButton::clicked, this, [this] {
        emit addRequested(current(), spanOf(current()));
        sync();
    });
    dv->addWidget(m_more, 0, Qt::AlignLeft);
    auto* noteBox = new QVBoxLayout;
    noteBox->setSpacing(2);
    m_note = label("sub", 12, true);
    m_consent = button(TXT("Разрешить чтение…"), "link");
    QFont cf = m_consent->font();
    cf.setPixelSize(12);
    m_consent->setFont(cf);
    connect(m_consent, &QPushButton::clicked, this, &TaskbarPicker::askConsent);
    noteBox->addWidget(m_note);
    noteBox->addWidget(m_consent, 0, Qt::AlignLeft);
    dv->addLayout(noteBox);
    m_right->addWidget(detail);
    m_hint = label("sub", 13, true);
    m_hint->setAlignment(Qt::AlignCenter);
    m_right->addWidget(m_hint);
    middle->addWidget(m_right);
    root->addLayout(middle, 1);

    // Низ: пометка (или «… убран · Вернуть») и «Готово»
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(8);
    m_bottom = new QStackedWidget(this);
    m_bottom->setFixedHeight(32);
    auto* saved = label("sub", 12, false);
    saved->setText(TXT("Изменения сразу видны на панели."));
    m_bottom->addWidget(saved);
    auto* undoBar = new QFrame;
    undoBar->setObjectName(QStringLiteral("undo"));
    auto* ul = new QHBoxLayout(undoBar);
    ul->setContentsMargins(12, 2, 4, 2);
    m_undoText = label("title", 12, false);
    m_undoText->setMinimumWidth(1);
    m_undo = button(TXT("Вернуть"), "undoBtn");
    connect(m_undo, &QPushButton::clicked, this, [this] {
        const QString id = m_undoId;
        if (id.isEmpty())
            return;
        toggle(id);
        m_list->setFocus();
    });
    ul->addWidget(m_undoText, 1);
    ul->addWidget(m_undo);
    m_bottom->addWidget(undoBar);
    m_done = button(TXT("Готово"), "plainBtn");
    m_done->setFixedHeight(32);
    connect(m_done, &QPushButton::clicked, this, &QDialog::close);
    bottom->addWidget(m_bottom, 1);
    bottom->addWidget(m_done);
    root->addLayout(bottom);

    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& q) {
        if (!q.trimmed().isEmpty() && m_onlyPlaced) // ищем всегда по всем
        {
            m_onlyPlaced = false;
            m_all->setChecked(true);
        }
        rebuildList(q.trimmed().isEmpty());
    });
    m_search->installEventFilter(this);
    connect(m_list, &QListWidget::currentItemChanged, this, [this] { showDetail(); });
    auto* back = new QShortcut(QKeySequence::Undo, this);
    connect(back, &QShortcut::activated, m_undo, [this] {
        if (!m_undoId.isEmpty())
            m_undo->click();
    });

    sync();
    rebuildList(false);
    // Открыли — выбран первый, которого на панели ещё нет
    for (const QString& id : order())
        if (Taskbar::kind(id) && !placed(id) && canToggle(id))
        {
            select(id);
            break;
        }
    m_search->setFocus();

    // Музыка, значки трея, мониторы отвечают когда захотят — спрашиваем раз в секунду
    auto* poll = new QTimer(this);
    connect(poll, &QTimer::timeout, this, [this] {
        if (!m_bar || !isVisible())
            return;
        const TaskbarWindow::Presence pr = m_bar->presence();
        const int state = int(pr.battery) | int(pr.light) << 1 | int(pr.mic) << 2 | int(pr.player) << 3 | int(pr.tray) << 4;
        if (state != m_state || m_bar->pickerUndoId() != m_undoId)
            sync();
    });
    poll->start(1000);
    if (sc && !room.isValid())
        move(sc->availableGeometry().center() - QPoint(W / 2, H / 2));
}

QString TaskbarPicker::current() const
{
    const QListWidgetItem* it = m_list->currentItem();
    return it && m_left->currentIndex() == 0 ? it->data(IdRole).toString() : QString();
}

void TaskbarPicker::select(const QString& id)
{
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(IdRole).toString() == id)
        {
            m_list->setCurrentRow(i);
            m_list->scrollToItem(m_list->item(i));
            return;
        }
}

void TaskbarPicker::setFilter(bool onPanel)
{
    m_onlyPlaced = onPanel;
    (onPanel ? m_onPanel : m_all)->setChecked(true);
    if (!m_search->text().isEmpty())
    {
        const QSignalBlocker block(m_search);
        m_search->clear();
    }
    m_listed = QSet<QString>(m_placed.keyBegin(), m_placed.keyEnd());
    rebuildList(true);
}

void TaskbarPicker::setQuery(const QString& q)
{
    m_search->setText(q);
}

// Ищем по названию, описанию, синонимам и частям — всегда по всем элементам
QStringList TaskbarPicker::matching(const QString& query) const
{
    const QString q = query.trimmed();
    QStringList out;
    for (const QString& id : order())
    {
        const Taskbar::Kind* k = Taskbar::kind(id);
        if (!k)
            continue;
        if (q.isEmpty())
        {
            if (!m_onlyPlaced || placed(id) || m_listed.contains(id))
                out << id;
            continue;
        }
        QString hay = k->title + QLatin1Char(' ') + k->desc + QLatin1Char(' ') + k->words + QLatin1Char(' ') + id;
        for (const auto& part : partsOf(id))
            hay += QLatin1Char(' ') + part.second;
        if (asked(hay, q))
            out << id;
    }
    return out;
}

void TaskbarPicker::rebuildList(bool keepCurrent)
{
    const QListWidgetItem* was = m_list->currentItem();
    const QString keep = keepCurrent && was ? was->data(IdRole).toString() : QString();
    const QString q = m_search->text().trimmed();
    const QStringList ids = matching(q);
    {
        const QSignalBlocker block(m_list);
        m_list->clear();
        QString group;
        for (const QString& id : ids)
        {
            const Taskbar::Kind* k = Taskbar::kind(id);
            if (k->category != group)
            {
                group = k->category;
                auto* h = new QListWidgetItem(group, m_list);
                h->setFlags(Qt::NoItemFlags);
            }
            auto* it = new QListWidgetItem(k->title, m_list);
            it->setData(IdRole, id);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        }
    }
    refreshRows();
    int row = -1, first = -1, byName = -1;
    for (int i = 0; i < m_list->count(); ++i)
    {
        const QString id = m_list->item(i)->data(IdRole).toString();
        if (id.isEmpty())
            continue;
        if (first < 0)
            first = i;
        if (byName < 0 && !q.isEmpty() && fold(m_list->item(i)->text()).contains(fold(q)))
            byName = i;
        if (id == keep)
            row = i;
    }
    if (!ids.isEmpty())
        m_list->setCurrentRow(row >= 0 ? row : byName >= 0 ? byName : first);
    m_list->doItemsLayout();
    m_list->scrollToTop();
    if (byName > 0)
        m_list->scrollToItem(m_list->item(byName));

    const bool none = ids.isEmpty();
    m_left->setCurrentIndex(none ? 1 : 0);
    m_emptyTitle->setText(q.isEmpty() ? TXT("На панели пока ничего нет") : TXT("Ничего не найдено"));
    m_emptyClear->setVisible(!q.isEmpty());
    m_hint->setText(q.isEmpty() ? QString() : TXT("Попробуйте другое слово, например «звук» или «сеть»."));
    m_right->setCurrentIndex(none ? 1 : 0);
    showDetail();
}

bool TaskbarPicker::canToggle(const QString& id) const
{
    if (placed(id) || !m_bar)
        return true;
    const TaskbarWindow::Presence pr = m_bar->presence();
    if (id == QLatin1String("battery"))
        return pr.battery;
    if (id == QLatin1String("brightness"))
        return pr.light;
    if (id == QLatin1String("mic"))
        return pr.mic;
    return true;
}

int TaskbarPicker::spanOf(const QString& id) const
{
    const Taskbar::Kind* k = Taskbar::kind(id);
    return m_span.value(id, k ? std::clamp(k->defSpan, k->minSpan, k->maxSpan) : 1);
}

void TaskbarPicker::refreshRows()
{
    const int room = nameWidth(LeftW - Gutter);
    for (int i = 0; i < m_list->count(); ++i)
    {
        QListWidgetItem* it = m_list->item(i);
        const QString id = it->data(IdRole).toString();
        if (id.isEmpty())
            continue;
        const bool on = placed(id), can = canToggle(id);
        it->setData(OnRole, on);
        it->setData(CanRole, can);
        it->setData(Qt::AccessibleTextRole, (on ? TXT("%1, стоит на панели") : can ? TXT("%1, не на панели") : TXT("%1, на этом ПК недоступен")).arg(it->text()));
        it->setToolTip(nameFits(it->text(), room, m_rowH) ? QString() : it->text());
    }
    m_list->viewport()->update();
}

void TaskbarPicker::sync()
{
    m_placed.clear();
    for (const TaskbarItem& it : std::as_const(Settings::get().taskbarItems))
    {
        m_placed.insert(it.widgetId, it.span);
        m_span.insert(it.widgetId, it.span);
    }
    if (m_bar)
    {
        const TaskbarWindow::Presence pr = m_bar->presence();
        m_state = int(pr.battery) | int(pr.light) << 1 | int(pr.mic) << 2 | int(pr.player) << 3 | int(pr.tray) << 4;
        m_undoId = m_bar->pickerUndoId();
    }
    m_onPanel->setText(QStringLiteral("✓ ") + TXT("На панели") + QStringLiteral(" · %1").arg(m_placed.size()));
    bool stale = false; // в фильтре «На панели» появилось новое
    if (m_onlyPlaced)
        for (auto it = m_placed.keyBegin(); it != m_placed.keyEnd(); ++it)
            stale = stale || !m_listed.contains(*it);
    if (stale)
    {
        m_listed += QSet<QString>(m_placed.keyBegin(), m_placed.keyEnd());
        rebuildList(true);
    }
    else
    {
        refreshRows();
        showDetail();
    }
    updateBottom();
}

void TaskbarPicker::updateBottom()
{
    const Taskbar::Kind* k = m_undoId.isEmpty() ? nullptr : Taskbar::kind(m_undoId);
    if (k)
    {
        const QString text = TXT("«%1» убран с панели").arg(k->title);
        const int room = width() - 32 - 8 - m_done->sizeHint().width() - m_undo->sizeHint().width() - 24;
        m_undoText->setText(QFontMetrics(m_undoText->font()).elidedText(text, Qt::ElideMiddle, room));
        m_undoText->setToolTip(text);
    }
    m_bottom->setCurrentIndex(k ? 1 : 0);
}

void TaskbarPicker::showDetail()
{
    const QString id = current();
    const Taskbar::Kind* k = id.isEmpty() ? nullptr : Taskbar::kind(id);
    if (!k)
    {
        retab();
        return;
    }
    const bool other = m_name->text() != k->title;
    m_name->setText(k->title);
    m_desc->setText(k->desc);
    const qreal dpr = devicePixelRatioF();
    const QImage img = m_bar ? m_bar->renderElement(id, spanOf(id), dpr) : QImage();
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    m_preview->setPixmap(pm);
    m_preview->setMinimumWidth(img.isNull() ? 0 : qRound(img.width() / dpr) + 16); // рисунок всегда 1:1: шире подложки — прокрутка вбок
    m_preview->setAccessibleName(TXT("Как выглядит на панели"));
    buildSettings(id);
    m_more->setVisible(k->multi && placed(id));
    showNote(id);
    if (other)
    {
        m_scroll->verticalScrollBar()->setValue(0);
        m_plate->horizontalScrollBar()->setValue(0);
    }
    retab();
}

void TaskbarPicker::buildSettings(const QString& id)
{
    const Taskbar::Kind* k = Taskbar::kind(id);
    const QList<std::pair<int, QString>> parts = partsOf(id);
    const bool tray = id == QLatin1String("tray");
    const QList<int> choices = k->minSpan < k->maxSpan && !k->stretch ? Taskbar::spanChoices(*k, spanOf(id), true) : QList<int>();
    QString sig = id;
    for (const int c : choices)
        sig += QLatin1Char(',') + QString::number(c);
    auto* box = static_cast<QVBoxLayout*>(m_settings->layout());
    if (sig != m_shown)
    {
        m_shown = sig;
        clearLayout(box);
        // Подпись и кнопки в ряд; не помещаются — следующим рядом под кнопками
        const auto addRow = [this, box](const QString& title, const QList<QPushButton*>& chips) {
            auto* caption = label("sub", 12, false, m_settings);
            caption->setText(title);
            const int indent = QFontMetrics(caption->font()).horizontalAdvance(title) + 4;
            auto* row = new QHBoxLayout;
            row->setSpacing(6);
            row->addWidget(caption);
            int used = indent;
            for (QPushButton* b : chips)
            {
                b->setParent(m_settings);
                b->ensurePolished();
                const int w = b->sizeHint().width() + 6;
                if (used + w > m_rightW - 8 && used > indent)
                {
                    row->addStretch(1);
                    box->addLayout(row);
                    row = new QHBoxLayout;
                    row->setSpacing(6);
                    row->addSpacing(indent <= m_rightW / 2 ? indent : 0);
                    used = indent <= m_rightW / 2 ? indent : 0;
                }
                row->addWidget(b);
                b->show();
                used += w;
            }
            row->addStretch(1);
            box->addLayout(row);
            caption->show();
        };
        if (!parts.isEmpty())
        {
            QList<QPushButton*> chips;
            for (const auto& [bit, title] : parts)
            {
                auto* b = button(title, "chip");
                b->setCheckable(true);
                b->setProperty("bit", bit);
                b->setAccessibleName(title + QStringLiteral(": ") + k->title);
                connect(b, &QPushButton::clicked, this, [this, id, bit](bool on) {
                    const int mask = maskOf(id);
                    emit partsRequested(id, on ? mask | bit : mask & ~bit);
                    sync();
                });
                chips << b;
            }
            addRow(TXT("Показывать"), chips);
        }
        if (!choices.isEmpty())
        {
            const QStringList two{TXT("Узкий"), TXT("Широкий")}, three{TXT("Узкий"), TXT("Средний"), TXT("Широкий")};
            const bool words = !tray && parts.isEmpty() && (choices.size() == 2 || choices.size() == 3);
            const QString title = tray ? TXT("Значков не больше") : !parts.isEmpty() ? TXT("Ширина одной шкалы")
                                  : words ? TXT("Размер") : TXT("Ширина, ячеек");
            QList<QPushButton*> chips;
            for (int i = 0; i < choices.size(); ++i)
            {
                const int s = choices[i];
                const QString text = words ? (choices.size() == 2 ? two[i] : three[i]) : tray && s == 0 ? TXT("Все") : QString::number(s);
                auto* b = button(text, "chip");
                b->setCheckable(true);
                b->setProperty("span", s);
                b->setAccessibleName(title + QLatin1Char(' ') + text + QStringLiteral(": ") + k->title);
                connect(b, &QPushButton::clicked, this, [this, id, s] {
                    m_span.insert(id, s);
                    m_touched.insert(id);
                    if (placed(id))
                        emit spanRequested(id, s);
                    sync();
                });
                chips << b;
            }
            addRow(title, chips);
        }
    }
    const int mask = maskOf(id);
    const auto buttons = m_settings->findChildren<QPushButton*>();
    for (QPushButton* b : buttons)
    {
        if (b->property("bit").isValid())
        {
            const int bit = b->property("bit").toInt();
            b->setChecked(mask & bit);
            b->setEnabled(mask != bit); // последнюю часть не снять
            b->setToolTip(mask == bit ? TXT("Нужна хотя бы одна") : QString());
        }
        else
            b->setChecked(b->property("span").toInt() == spanOf(id));
    }
}

void TaskbarPicker::showNote(const QString& id)
{
    const TaskbarWindow::Presence pr = m_bar ? m_bar->presence() : TaskbarWindow::Presence();
    const bool consent = id == QLatin1String("ailimits") && !Settings::get().limitsConsent;
    QString note;
    if (id == QLatin1String("battery") && !pr.battery)
        note = TXT("На этом ПК нет батареи.");
    else if (id == QLatin1String("brightness") && !pr.light)
        note = TXT("Этот монитор не меняет яркость.");
    else if (id == QLatin1String("mic") && !pr.mic)
        note = TXT("На этом ПК нет микрофона.");
    else if (id == QLatin1String("player") && !pr.player)
        note = TXT("Сейчас музыка не играет: на панели появится, когда включите.");
    else if (id == QLatin1String("tray") && !pr.tray)
        note = TXT("Значков в трее сейчас нет: появится вместе с первым.");
    else if (consent)
        note = TXT("Нужно разрешение читать данные входа, иначе будут прочерки.");
    m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
    m_consent->setVisible(consent);
}

void TaskbarPicker::askConsent()
{
    if (!Ask::confirm(this, TXT("Разрешить чтение данных входа"),
                      TXT("Виджет читает токен входа из файла Claude или ChatGPT на этом компьютере и узнаёт расход лимитов подписки. "
                          "Токен уходит только в запросе к самому сервису. Выключить можно в настройках, раздел «Виджеты»."),
                      TXT("Разрешить")))
        return;
    emit consentRequested();
    sync();
}

void TaskbarPicker::toggle(const QString& id)
{
    if (!Taskbar::kind(id))
        return;
    select(id);
    if (placed(id))
    {
        m_touched.remove(id);
        emit removeRequested(id);
    }
    else if (!canToggle(id))
        return;
    else if (m_bar && m_bar->pickerUndoId() == id)
    {
        const bool chosen = m_touched.contains(id);
        const int span = spanOf(id);
        emit undoRequested(); // только что убранный — на прежнее место
        if (chosen)
            emit spanRequested(id, span);
    }
    else
        emit addRequested(id, spanOf(id));
    sync();
}

void TaskbarPicker::step(int dir)
{
    for (int i = m_list->currentRow() + dir; i >= 0 && i < m_list->count(); i += dir)
        if (!m_list->item(i)->data(IdRole).toString().isEmpty())
        {
            m_list->setCurrentRow(i);
            m_list->scrollToItem(m_list->item(i));
            return;
        }
    if (dir < 0)
        m_list->scrollToTop();
}

// Порядок Tab: поиск → список → настройки → кнопка → «Вернуть» → «Готово» → переключатель
void TaskbarPicker::retab()
{
    if (!m_done)
        return;
    QList<QWidget*> chain{m_search, m_list, m_emptyClear};
    const auto chips = m_settings->findChildren<QPushButton*>();
    for (QPushButton* b : chips)
        chain << b;
    chain << m_more << m_consent << m_undo << m_done << m_all << m_onPanel;
    for (int i = 1; i < chain.size(); ++i)
        setTabOrder(chain[i - 1], chain[i]);
}

void TaskbarPicker::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape && !m_search->text().isEmpty())
    {
        m_search->clear();
        m_search->setFocus();
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
    {
        if (auto* b = qobject_cast<QPushButton*>(focusWidget()))
            b->click();
        return;
    }
    Ask::Window::keyPressEvent(e);
}

bool TaskbarPicker::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::KeyPress && (o == m_search || o == m_list))
    {
        const auto* k = static_cast<QKeyEvent*>(e);
        const int key = k->key();
        const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
        // В пустом поиске Ctrl+Z возвращает убранный элемент, а не набранный текст
        if (o == m_search && k->matches(QKeySequence::Undo) && m_search->text().isEmpty() && !m_undoId.isEmpty())
        {
            m_undo->click();
            return true;
        }
        if (o == m_search && (key == Qt::Key_Down || key == Qt::Key_Up))
        {
            step(key == Qt::Key_Down ? 1 : -1);
            return true;
        }
        if (enter || (o == m_list && key == Qt::Key_Space))
        {
            if (const QString id = current(); !id.isEmpty())
                toggle(id);
            return true;
        }
        if (o == m_list)
        {
            m_keyRing = true;
            m_list->viewport()->update();
        }
    }
    if (o == m_list && e->type() == QEvent::FocusIn)
    {
        const auto why = static_cast<QFocusEvent*>(e)->reason();
        m_keyRing = why == Qt::TabFocusReason || why == Qt::BacktabFocusReason || why == Qt::ShortcutFocusReason;
    }
    if (o == m_list->viewport() && (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease
                                    || e->type() == QEvent::MouseButtonDblClick))
    {
        const auto* me = static_cast<QMouseEvent*>(e);
        if (e->type() != QEvent::MouseButtonRelease)
            m_keyRing = false;
        else if (me->button() == Qt::LeftButton)
        {
            const QListWidgetItem* it = m_list->itemAt(me->position().toPoint());
            const QString id = it ? it->data(IdRole).toString() : QString();
            // Щелчок по переключателю добавляет и убирает; по остальной строке — только показывает
            if (!id.isEmpty() && toggleRect(m_list->visualItemRect(it)).adjusted(-8, -8, 8, 8).contains(me->position().toPoint()))
                QMetaObject::invokeMethod(this, [this, id] { toggle(id); }, Qt::QueuedConnection);
        }
    }
    return Ask::Window::eventFilter(o, e);
}

// Окно и панель вместе: переключатели, ширина, части, «Вернуть», поиск, клавиши и длинные языки. Файл настроек — временный
QStringList TaskbarPicker::selfTest(TaskbarWindow* bar)
{
    QStringList bad;
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("окно элементов: ") + what;
    };
    Settings& s = Settings::get();
    const Settings saved = s;
    const QString lang = Lang::current();
    s.taskbarItems = {{QStringLiteral("start"), QStringLiteral("start"), 1}, {QStringLiteral("player"), QStringLiteral("player"), 7}, {QStringLiteral("clock"), QStringLiteral("clock"), 2}};
    s.taskbarItemsSet = true;
    s.sysmonMetrics = 3;
    s.limitsConsent = false;
    s.save();
    bar->setTestPresence({});
    bar->reloadSettings();
    const auto spanOnDisk = [](const char* id) {
        for (const TaskbarItem& it : std::as_const(Settings::get().taskbarItems))
            if (it.widgetId == QLatin1String(id))
                return it.span;
        return -1;
    };
    const auto ids = [] {
        QStringList out;
        for (const TaskbarItem& it : std::as_const(Settings::get().taskbarItems))
            out << it.widgetId + QLatin1Char(':') + QString::number(it.span);
        return out.join(QLatin1Char(' '));
    };
    const auto key = [](QWidget* w, int k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QKeyEvent press(QEvent::KeyPress, k, mods);
        QCoreApplication::sendEvent(w, &press);
    };
    {
        TaskbarPicker p(bar, nullptr, QSize(1920, 1032));
        bar->bindPicker(&p);
        p.setAttribute(Qt::WA_DontShowOnScreen);
        p.show(); // стиль и настоящие размеры — только у показанного окна
        QCoreApplication::processEvents();
        const QSize size = p.size();
        check(size == QSize(800, 600), QStringLiteral("размер не 800×600"));
        const auto chip = [&p](const char* prop, int value) -> QPushButton* {
            const auto list = p.m_settings->findChildren<QPushButton*>();
            for (QPushButton* b : list)
                if (b->property(prop).isValid() && b->property(prop).toInt() == value)
                    return b;
            return nullptr;
        };
        const auto rows = [&p] {
            int n = 0;
            for (int i = 0; i < p.m_list->count(); ++i)
                n += !p.m_list->item(i)->data(IdRole).toString().isEmpty();
            return n;
        };
        check(rows() == int(Taskbar::kinds().size()), QStringLiteral("в списке не все элементы"));
        check(!p.current().isEmpty() && !p.placed(p.current()), QStringLiteral("при открытии выбран не тот элемент"));

        p.select(QStringLiteral("player"));
        check(p.placed(QStringLiteral("player")) && chip("span", 7) && chip("span", 7)->isChecked(), QStringLiteral("показана не та ширина, что на панели"));
        if (auto* b = chip("span", 4))
            b->click();
        check(spanOnDisk("player") == 4, QStringLiteral("ширина не дошла до панели"));

        p.setQuery(TXT("громкость"));
        QCoreApplication::processEvents();
        check(rows() == 1 && p.current() == QLatin1String("sound"), QStringLiteral("«громкость» не находит только «Звук»"));
        check(p.size() == size, QStringLiteral("размер меняется от поиска"));
        key(p.m_search, Qt::Key_Return);
        check(spanOnDisk("sound") > 0, QStringLiteral("Enter в поиске не добавил"));
        key(p.m_search, Qt::Key_Return);
        check(spanOnDisk("sound") < 0, QStringLiteral("второй Enter не убрал"));
        p.setQuery(QStringLiteral("zzzz"));
        check(p.m_left->currentIndex() == 1 && p.m_right->currentIndex() == 1 && p.size() == size, QStringLiteral("пустой поиск без слов или меняет размер"));
        key(&p, Qt::Key_Escape);
        check(p.m_search->text().isEmpty() && p.isVisible() && p.m_left->currentIndex() == 0, QStringLiteral("Esc не очистил поиск"));

        p.setFilter(true);
        check(rows() == p.m_placed.size() && p.size() == size, QStringLiteral("фильтр «На панели» показывает не то"));
        const int shown = rows();
        p.toggle(QStringLiteral("player"));
        check(rows() == shown, QStringLiteral("убранная строка пропала из-под руки"));
        p.toggle(QStringLiteral("player"));
        p.setFilter(false);

        const QString before = ids();
        p.toggle(QStringLiteral("player"));
        check(spanOnDisk("player") < 0 && p.m_undoId == QLatin1String("player") && p.m_bottom->currentIndex() == 1,
              QStringLiteral("после «убрать» нет «Вернуть»"));
        p.toggle(QStringLiteral("player"));
        check(ids() == before && p.m_bottom->currentIndex() == 0, QStringLiteral("включение не вернуло на прежнее место"));
        p.toggle(QStringLiteral("player"));
        p.m_undo->click();
        check(ids() == before, QStringLiteral("«Вернуть» не вернуло на прежнее место"));
        p.toggle(QStringLiteral("player"));
        key(p.m_search, Qt::Key_Z, Qt::ControlModifier);
        check(ids() == before, QStringLiteral("Ctrl+Z не вернул"));
        p.toggle(QStringLiteral("player"));
        key(&p, Qt::Key_Escape); // ничего не набрано — закроет; открываем снова тем же окном
        p.show();
        p.toggle(QStringLiteral("lang"));
        check(p.m_undoId.isEmpty() && p.m_bottom->currentIndex() == 0, QStringLiteral("панель изменили — «Вернуть» должно пропасть"));
        p.toggle(QStringLiteral("player"));
        check(spanOnDisk("player") == 4, QStringLiteral("убранный элемент добавился не с той шириной"));

        p.select(QStringLiteral("sysmon"));
        check(!p.placed(QStringLiteral("sysmon")), QStringLiteral("«Монитора» на панели нет"));
        p.setQuery(TXT("Видеокарта"));
        check(p.current() == QLatin1String("sysmon"), QStringLiteral("видеокарта не находится поиском"));
        p.setQuery(QString());
        if (chip("bit", 4) && chip("bit", 16))
        {
            chip("bit", 4)->click();
            chip("bit", 16)->click();
        }
        check(Settings::sysmonMask(Settings::get().sysmonMetrics) == 23, QStringLiteral("части «Монитора» не сохранились"));
        p.toggle(QStringLiteral("sysmon"));
        check(spanOnDisk("sysmon") > 0, QStringLiteral("переключатель не добавил «Монитор»"));
        p.toggle(QStringLiteral("sysmon"));
        check(spanOnDisk("sysmon") < 0, QStringLiteral("переключатель не убрал «Монитор»"));
        for (const int bit : {1, 2, 4})
            if (chip("bit", bit))
                chip("bit", bit)->click();
        check(Settings::get().sysmonMetrics == 16 && chip("bit", 16) && !chip("bit", 16)->isEnabled(), QStringLiteral("последнюю часть можно снять"));

        TaskbarWindow::Presence none;
        none.battery = false;
        bar->setTestPresence(none);
        p.sync();
        p.select(QStringLiteral("battery"));
        p.toggle(QStringLiteral("battery"));
        check(spanOnDisk("battery") < 0 && !p.m_note->text().isEmpty(), QStringLiteral("батареи нет, а добавить можно или нет пометки"));
        bar->setTestPresence({});
        p.select(QStringLiteral("ailimits"));
        check(!p.m_consent->isHidden(), QStringLiteral("у «Лимитов ИИ» без согласия нет ссылки"));
    }
    // Описания — у каждого, на всех языках; ничего не обрезано на длинных языках и низком экране
    s.sysmonMetrics = 31;
    s.save();
    bar->reloadSettings();
    for (const char* code : {"de", "fr", "en"})
    {
        Lang::load(QString::fromLatin1(code));
        for (const Taskbar::Kind& k : Taskbar::kinds())
        {
            bool cyrillic = false;
            for (const QChar c : k.desc + k.words.section(QLatin1Char(' '), 0, 0))
                cyrillic = cyrillic || (c.unicode() >= 0x400 && c.unicode() < 0x500);
            check(!k.desc.isEmpty() && !cyrillic, QStringLiteral("нет описания (%1): %2").arg(QLatin1String(code), k.id));
        }
        for (const QSize room : {QSize(1920, 1032), QSize(853, 432)})
        {
            TaskbarPicker p(bar, nullptr, room);
            bar->bindPicker(&p);
            p.setAttribute(Qt::WA_DontShowOnScreen);
            p.show();
            const QSize size = p.size();
            check(size.width() <= room.width() - 32 && size.height() <= room.height() - 16, QStringLiteral("окно не помещается на экране"));
            for (const Taskbar::Kind& k : Taskbar::kinds())
            {
                p.select(k.id);
                QCoreApplication::processEvents();
                const QString where = QStringLiteral("%1/%2 %3").arg(QLatin1String(code), k.id).arg(room.height());
                check(nameFits(k.title, nameWidth(LeftW - Gutter), p.m_rowH), QStringLiteral("название не входит в строку: ") + where);
                const auto widgets = p.findChildren<QWidget*>();
                for (QWidget* w : widgets)
                {
                    auto* l = qobject_cast<QLabel*>(w);
                    auto* b = qobject_cast<QPushButton*>(w);
                    if (!w->isVisible() || (!b && (!l || l->wordWrap() || l == p.m_preview || l == p.m_undoText)))
                        continue;
                    const int right = w->mapTo(&p, QPoint(w->width(), 0)).x();
                    check(w->width() >= w->sizeHint().width() && right <= p.width() - 15,
                          QStringLiteral("обрезано по ширине: %1 «%2»").arg(where, b ? b->text() : l->text()));
                }
                check(p.m_host->width() <= p.m_rightW && p.m_host->minimumSizeHint().width() <= p.m_rightW, QStringLiteral("правая часть шире окна: ") + where);
            }
            check(p.size() == size, QStringLiteral("размер меняется от выбора"));
        }
    }
    Lang::load(lang);
    s = saved;
    s.save();
    bar->setTestPresence({});
    bar->reloadSettings();
    return bad;
}
