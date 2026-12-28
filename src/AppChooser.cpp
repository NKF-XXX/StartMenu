#include "AppChooser.h"
#include "SearchExtras.h"

#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

#include "IconCache.h"
#include "Lang.h"
#include "Shell.h"
#include "Theme.h"
#include "settings/Components.h"

namespace
{
    constexpr int TypeRole = Qt::UserRole, AppRole = Qt::UserRole + 1, CheckRole = Qt::UserRole + 2, PresentRole = Qt::UserRole + 3;
    constexpr int HeadH = 26, FoldH = 36, ChipMax = 160;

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

    QColor mix(const QColor& c, double a)
    {
        QColor out = c;
        out.setAlphaF(float(a));
        return out;
    }

    QFont px(int size)
    {
        QFont f = SetUi::font(SetUi::Font::Body);
        f.setPixelSize(size);
        return f;
    }

    class RowDelegate : public QStyledItemDelegate
    {
    public:
        RowDelegate(int rowH, const bool* keyRing, const QString& present, QObject* parent)
            : QStyledItemDelegate(parent), m_h(rowH), m_ring(keyRing), m_present(present) {}
        QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& i) const override
        {
            const auto type = AppChoice::Row(i.data(TypeRole).toInt());
            return QSize(100, type == AppChoice::Row::App ? m_h : type == AppChoice::Row::Fold ? FoldH : HeadH);
        }
        void paint(QPainter* g, const QStyleOptionViewItem& o, const QModelIndex& i) const override
        {
            const SetUi::Palette& p = SetUi::pal();
            const auto type = AppChoice::Row(i.data(TypeRole).toInt());
            const QRect r = o.rect;
            g->save();
            g->setRenderHint(QPainter::Antialiasing);
            g->setRenderHint(QPainter::SmoothPixmapTransform);
            if (type != AppChoice::Row::App && type != AppChoice::Row::Fold)
            {
                QFont f = SetUi::font(SetUi::Font::Small);
                f.setWeight(QFont::DemiBold);
                g->setFont(f);
                g->setPen(p.subText);
                g->drawText(r.adjusted(8, 0, 0, -4), Qt::AlignLeft | Qt::AlignBottom, i.data().toString());
                g->restore();
                return;
            }
            const bool current = o.state & QStyle::State_Selected, ring = current && *m_ring && o.widget && o.widget->hasFocus();
            if (current || (o.state & QStyle::State_MouseOver))
            {
                g->setPen(Qt::NoPen);
                g->setBrush(mix(p.text, 0.06));
                g->drawRoundedRect(r, 6, 6);
            }
            if (type == AppChoice::Row::Fold)
            {
                // Уголок: вправо — свёрнуто, вниз — раскрыто
                const bool open = i.data(CheckRole).toBool();
                const QPointF c(r.left() + 16.5, r.center().y() + 1);
                g->setPen(QPen(p.subText, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                g->drawPolyline(open ? QPolygonF({c + QPointF(-4, -2), c + QPointF(0, 2), c + QPointF(4, -2)})
                                     : QPolygonF({c + QPointF(-2, -4), c + QPointF(2, 0), c + QPointF(-2, 4)}));
                g->setFont(px(12));
                g->drawText(r.adjusted(35, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter, i.data().toString());
            }
            else
            {
                const bool present = i.data(PresentRole).toBool(), on = i.data(CheckRole).toBool();
                const QRectF box(r.left() + 8, r.center().y() - 8, 17, 17);
                const auto tick = [&](const QColor& color) {
                    g->setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    g->setBrush(Qt::NoBrush);
                    g->drawPolyline(QPolygonF({box.topLeft() + QPointF(4.4, 8.8), box.topLeft() + QPointF(7.4, 11.8), box.topLeft() + QPointF(12.8, 5.6)}));
                };
                if (present)
                    tick(p.subText);
                else
                {
                    g->setPen(on ? Qt::NoPen : QPen(mix(p.text, 0.5), 1.2));
                    g->setBrush(on ? QBrush(p.accentFill) : QBrush(Qt::NoBrush));
                    g->drawRoundedRect(on ? box : box.adjusted(0.6, 0.6, -0.6, -0.6), 4, 4);
                    if (on)
                        tick(p.onAccent);
                }
                const QRect icon(r.left() + 35, r.center().y() - 12, 26, 26);
                const QIcon pic = i.data(Qt::DecorationRole).value<QIcon>();
                if (pic.isNull()) // значок ещё не загружен
                {
                    g->setPen(Qt::NoPen);
                    g->setBrush(mix(p.text, 0.09));
                    g->drawRoundedRect(icon, 5, 5);
                }
                else
                    pic.paint(g, icon);
                int right = r.right() - 8;
                if (present)
                {
                    g->setFont(px(12));
                    g->setPen(p.subText);
                    g->drawText(QRect(r.left(), r.top(), r.width() - 8, r.height()), Qt::AlignRight | Qt::AlignVCenter, m_present);
                    right -= QFontMetrics(px(12)).horizontalAdvance(m_present) + 12;
                }
                const QFont f = px(13);
                g->setFont(f);
                g->setPen(present ? p.subText : p.text);
                const int x = r.left() + 71;
                g->drawText(QRect(x, r.top(), right - x, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                            QFontMetrics(f).elidedText(i.data().toString(), Qt::ElideRight, right - x));
            }
            if (ring)
                SetUi::drawFocusRing(*g, QRectF(r).adjusted(3, 3, -3, -3), 4);
            g->restore();
        }

    private:
        int m_h;
        const bool* m_ring;
        QString m_present;
    };

    QPushButton* button(const QString& text, const char* name, QWidget* parent = nullptr)
    {
        auto* b = new QPushButton(text, parent);
        b->setObjectName(QString::fromLatin1(name));
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::TabFocus);
        b->setAutoDefault(false);
        return b;
    }

    QString rgba(const QColor& c)
    {
        return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
    }
}

// ---------- логика ----------

AppChoice::AppChoice(const QList<Entry>& apps, const QList<Item>& recent) : m_apps(apps)
{
    for (const Item& it : recent)
        for (int i = 0; i < m_apps.size(); ++i)
            if (!m_apps[i].service && m_apps[i].item.path.compare(it.path, Qt::CaseInsensitive) == 0)
            {
                if (m_recent.size() < 3 && !m_recent.contains(i))
                    m_recent << i;
                break;
            }
}

int AppChoice::serviceCount() const
{
    int n = 0;
    for (const Entry& e : m_apps)
        n += e.service;
    return n;
}

QList<AppChoice::Line> AppChoice::lines() const
{
    QList<Line> out, plain, service;
    const QString q = m_query.trimmed();
    for (int i = 0; i < m_apps.size(); ++i)
        if (q.isEmpty() || asked(m_apps[i].name, q))
            (m_apps[i].service ? service : plain) << Line{Row::App, i};
    if (q.isEmpty() && !m_recent.isEmpty())
    {
        out << Line{Row::RecentHead};
        for (const int i : m_recent)
            out << Line{Row::App, i};
    }
    if (!plain.isEmpty())
        out << Line{Row::AllHead} << plain;
    if (!service.isEmpty())
    {
        if (q.isEmpty())
        {
            out << Line{Row::Fold};
            if (m_open)
                out << service;
        }
        else
            out << Line{Row::ServiceHead} << service; // найденное не прячем
    }
    return out;
}

bool AppChoice::toggle(int app)
{
    if (app < 0 || app >= m_apps.size() || m_apps[app].present)
        return false;
    if (!m_marked.removeOne(app))
        m_marked << app;
    return true;
}

QList<Item> AppChoice::result() const
{
    QList<Item> out;
    for (const int i : m_marked)
        out << m_apps[i].item;
    return out;
}

// ---------- окно ----------

QString AppChooser::ownStyle()
{
    SetUi::updatePalette();
    const SetUi::Palette& p = SetUi::pal();
    return SetUi::styleSheet()
        + QStringLiteral(
              "QWidget#plain, QStackedWidget { background: transparent; }"
              "QLineEdit { background: %1; border: 1px solid %2; border-radius: 6px; padding: 4px 6px 4px 30px; min-height: 24px; }"
              "QLineEdit:focus { border: 2px solid %3; padding: 3px 5px 3px 29px; }"
              "QListWidget { background: transparent; border: none; outline: none; }"
              "QFrame#line { background: %4; border: none; }"
              "QPushButton { border: 1px solid %2; border-radius: 6px; padding: 4px 14px; min-height: 20px; }"
              "QPushButton:focus { border: 2px solid %3; padding: 3px 13px; }"
              "QPushButton#primary:focus { border: 2px solid %3; }"
              "QPushButton#chip { background: %1; border: 1px solid transparent; padding: 0 8px; min-height: 26px; }"
              "QPushButton#chip:hover { border-color: %2; }"
              "QPushButton#chip:focus { border: 2px solid %3; padding: 0 7px; }"
              "QScrollBar:vertical { background: transparent; width: 6px; margin: 0; }"
              "QScrollBar::handle:vertical { background: %5; border-radius: 3px; min-height: 32px; }"
              "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
              "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }")
              .arg(rgba(p.light ? p.controlHover : p.control), rgba(p.controlBorder), rgba(SetUi::alpha(p.text, 153)), rgba(p.cardBorder), rgba(SetUi::alpha(p.text, 125)));
}

AppChooser::AppChooser(QWidget* parent, const QString& title, const QString& present, const AppChoice& choice,
                       std::function<QPixmap(const Item&)> icon, const QSize& room)
    : Ask::Window(parent, title, ownStyle()), m_choice(choice), m_present(present), m_icon(std::move(icon))
{
    const int W = qMin(560, room.width() - 32), H = qMin(600, room.height() - 16);
    setFixedSize(W, H);
    m_rowH = H < 520 ? 36 : 40;

    QVBoxLayout* root = body();
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(8);
    if (auto* head = qobject_cast<QLabel*>(root->itemAt(0)->widget()))
    {
        QFont f = head->font();
        f.setPixelSize(15);
        head->setFont(f);
        head->setTextFormat(Qt::PlainText);
        head->setText(QFontMetrics(f).elidedText(title, Qt::ElideRight, W - 32)); // название группы бывает длинным
        head->setToolTip(head->text() == title ? QString() : title);
        head->setMinimumHeight(24);
    }

    m_search = new QLineEdit(this);
    m_search->setFixedHeight(34);
    m_search->setPlaceholderText(TXT("Найти программу"));
    m_search->setAccessibleName(TXT("Найти программу"));
    {
        // Лупа — своей надписью внутри поля: значок-действие QLineEdit со стилем окна встаёт криво
        const qreal dpr = devicePixelRatioF();
        QPixmap pm(QSize(14, 14) * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter g(&pm);
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(QPen(SetUi::pal().subText, 1.3, Qt::SolidLine, Qt::RoundCap));
        g.drawEllipse(QPointF(6, 6), 4.2, 4.2);
        g.drawLine(QPointF(9.2, 9.2), QPointF(12.5, 12.5));
        g.end();
        auto* lens = new QLabel(m_search);
        lens->setPixmap(pm);
        lens->setGeometry(11, 10, 14, 14);
        lens->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    m_search->setClearButtonEnabled(true);
    root->addWidget(m_search);

    m_stack = new QStackedWidget(this);
    m_list = new QListWidget;
    m_list->setItemDelegate(new RowDelegate(m_rowH, &m_keyRing, m_present, m_list));
    m_list->setMouseTracking(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setAccessibleName(TXT("Программы"));
    m_list->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);
    m_stack->addWidget(m_list);
    auto* empty = new QWidget;
    empty->setObjectName(QStringLiteral("plain"));
    auto* ev = new QVBoxLayout(empty);
    ev->setContentsMargins(0, 24, 0, 0);
    ev->setSpacing(10);
    auto* none = new QLabel(TXT("Ничего не найдено"));
    QFont nf = px(13);
    nf.setWeight(QFont::DemiBold);
    none->setFont(nf);
    none->setAlignment(Qt::AlignCenter);
    m_clear = button(TXT("Очистить поиск"), "plainBtn");
    connect(m_clear, &QPushButton::clicked, this, [this] {
        m_search->clear();
        m_search->setFocus();
    });
    ev->addWidget(none);
    ev->addWidget(m_clear, 0, Qt::AlignHCenter);
    ev->addStretch(1);
    m_stack->addWidget(empty);
    root->addWidget(m_stack, 1);

    auto* line = new QFrame(this);
    line->setObjectName(QStringLiteral("line"));
    line->setFixedHeight(1);
    root->addWidget(line);

    // Полоса отмеченного: место занято всегда, список не прыгает
    m_bar = new QWidget(this);
    m_bar->setObjectName(QStringLiteral("plain"));
    m_bar->setFixedHeight(32);
    m_chips = new QHBoxLayout(m_bar);
    m_chips->setContentsMargins(0, 2, 0, 2);
    m_chips->setSpacing(6);
    root->addWidget(m_bar);

    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(8);
    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("sub"));
    m_hint->setFont(px(12));
    m_hint->setMinimumWidth(1);
    bottom->addWidget(m_hint, 1);
    m_add = button(TXT("Добавить"), "primary");
    m_cancel = button(TXT("Отмена"), "plainBtn");
    for (QPushButton* b : {m_add, m_cancel})
    {
        b->setFixedHeight(32);
        bottom->addWidget(b);
    }
    connect(m_add, &QPushButton::clicked, this, &AppChooser::tryAccept);
    connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
    root->addLayout(bottom);

    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& q) {
        m_choice.setQuery(q);
        rebuild();
    });
    m_search->installEventFilter(this);

    // Значки — порциями, чтобы окно открылось сразу
    m_icons.resize(m_choice.apps().size());
    if (!m_icon)
        for (int i = 0; i < m_icons.size(); ++i)
            m_icons[i] = QIcon(IconCache::letterIcon(m_choice.apps()[i].name, 52));
    rebuild();
    updateBar();
    if (m_icon)
    {
        auto* loader = new QTimer(this);
        connect(loader, &QTimer::timeout, this, [this, loader] {
            for (int k = 0; k < 8 && m_loaded < m_icons.size(); ++k, ++m_loaded)
            {
                const AppChoice::Entry& e = m_choice.apps()[m_loaded];
                QPixmap pm = m_icon(e.item);
                if (pm.isNull())
                    pm = IconCache::letterIcon(e.name, 52);
                m_icons[m_loaded] = QIcon(pm);
            }
            refreshRows();
            if (m_loaded >= m_icons.size())
                loader->stop();
        });
        loader->start(0);
    }
    m_search->setFocus();
}

void AppChooser::setQuery(const QString& q)
{
    m_search->setText(q);
}

void AppChooser::rebuild()
{
    const QList<AppChoice::Line> lines = m_choice.lines();
    const QString q = m_choice.query();
    m_list->clear();
    int first = -1;
    for (const AppChoice::Line& l : lines)
    {
        const QString text = l.type == AppChoice::Row::App ? m_choice.apps()[l.app].name
                             : l.type == AppChoice::Row::RecentHead ? TXT("Недавние")
                             : l.type == AppChoice::Row::AllHead ? TXT("Все программы")
                             : l.type == AppChoice::Row::ServiceHead ? TXT("Служебные") : TXT("Служебные (%1)").arg(m_choice.serviceCount());
        auto* it = new QListWidgetItem(text, m_list);
        it->setData(TypeRole, int(l.type));
        it->setData(AppRole, l.app);
        const bool act = l.type == AppChoice::Row::App || l.type == AppChoice::Row::Fold;
        it->setFlags(act ? Qt::ItemIsEnabled | Qt::ItemIsSelectable : Qt::NoItemFlags);
        if (l.type == AppChoice::Row::App && first < 0)
            first = m_list->count() - 1;
    }
    refreshRows();
    // Нашли — первое получает выбор: Enter его отметит
    if (!q.isEmpty() && first >= 0)
        m_list->setCurrentRow(first);
    else
        m_list->setCurrentRow(-1);
    m_list->scrollToTop();
    m_stack->setCurrentIndex(!q.isEmpty() && lines.isEmpty() ? 1 : 0);
    updateBar();
}

void AppChooser::refreshRows()
{
    const QFontMetrics fm(px(13));
    for (int i = 0; i < m_list->count(); ++i)
    {
        QListWidgetItem* it = m_list->item(i);
        const auto type = AppChoice::Row(it->data(TypeRole).toInt());
        if (type == AppChoice::Row::Fold)
        {
            const bool open = m_choice.serviceOpen();
            it->setData(CheckRole, open);
            it->setData(Qt::AccessibleTextRole, (open ? TXT("%1, раскрыто") : TXT("%1, свёрнуто")).arg(it->text()));
        }
        if (type != AppChoice::Row::App)
            continue;
        const int app = it->data(AppRole).toInt();
        const AppChoice::Entry& e = m_choice.apps()[app];
        const bool on = m_choice.marked(app);
        it->setData(CheckRole, on);
        it->setData(PresentRole, e.present);
        it->setData(Qt::DecorationRole, m_icons.value(app));
        it->setData(Qt::AccessibleTextRole, e.present ? e.name + QStringLiteral(", ") + m_present : (on ? TXT("%1, отмечено") : TXT("%1, не отмечено")).arg(e.name));
        it->setToolTip(fm.horizontalAdvance(e.name) > width() - 32 - 90 ? e.name : QString());
    }
    m_list->viewport()->update();
}

void AppChooser::toggle(int app)
{
    if (!m_choice.toggle(app))
        return;
    refreshRows();
    updateBar();
}

void AppChooser::activate(int row)
{
    const QListWidgetItem* it = m_list->item(row);
    if (!it)
        return;
    const auto type = AppChoice::Row(it->data(TypeRole).toInt());
    if (type == AppChoice::Row::App)
        toggle(it->data(AppRole).toInt());
    else if (type == AppChoice::Row::Fold)
    {
        m_choice.setServiceOpen(!m_choice.serviceOpen());
        rebuild();
        for (int i = 0; i < m_list->count(); ++i)
            if (AppChoice::Row(m_list->item(i)->data(TypeRole).toInt()) == AppChoice::Row::Fold)
            {
                m_list->setCurrentRow(i);
                m_list->scrollToItem(m_list->item(i), m_choice.serviceOpen() ? QAbstractItemView::PositionAtTop : QAbstractItemView::EnsureVisible);
            }
    }
}

void AppChooser::setNote(const QString& text)
{
    m_note = text;
    updateBar();
}

void AppChooser::updateBar()
{
    if (!m_add)
        return;
    while (QLayoutItem* it = m_chips->takeAt(0))
    {
        if (QWidget* w = it->widget())
        {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete it;
    }
    const QList<int>& marked = m_choice.order();
    const int room = width() - 32;
    if (marked.isEmpty())
    {
        auto* l = new QLabel(m_note.isEmpty() ? TXT("Отметьте программы — они соберутся здесь.") : m_note, m_bar);
        l->setObjectName(QStringLiteral("sub"));
        l->setFont(px(12));
        m_chips->addWidget(l);
    }
    else
    {
        const auto chip = [this](const QString& text) {
            auto* b = button(text, "chip", m_bar);
            b->setFixedHeight(28);
            b->setFont(px(13));
            b->ensurePolished();
            return b;
        };
        QPushButton* more = chip(TXT("ещё %1").arg(marked.size()));
        int used = 0, shown = 0;
        for (const int app : marked)
        {
            const QString name = m_choice.apps()[app].name;
            QPushButton* b = chip(QFontMetrics(px(13)).elidedText(name, Qt::ElideRight, ChipMax).replace(QLatin1Char('&'), QStringLiteral("&&")) + QStringLiteral("  ×"));
            const int w = b->sizeHint().width() + 6;
            const bool last = shown + 1 == marked.size();
            if (shown > 0 && used + w + (last ? 0 : more->sizeHint().width()) > room)
            {
                b->hide();
                b->deleteLater();
                break;
            }
            b->setToolTip(name);
            b->setAccessibleName(TXT("Убрать из отмеченного: %1").arg(name));
            b->setProperty("app", app);
            b->installEventFilter(this);
            connect(b, &QPushButton::clicked, this, [this, app] {
                toggle(app);
                m_search->setFocus();
            });
            m_chips->addWidget(b);
            b->show();
            used += w;
            ++shown;
        }
        if (shown < marked.size())
        {
            const QList<int> rest = marked.mid(shown);
            more->setText(TXT("ещё %1").arg(rest.size()));
            connect(more, &QPushButton::clicked, this, [this, rest, more] {
                QMenu menu(this);
                for (const int app : rest)
                    menu.addAction(m_choice.apps()[app].name + QStringLiteral("  ×"), this, [this, app] { toggle(app); });
                menu.exec(more->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
            }, Qt::QueuedConnection); // выбор в меню пересобирает полосу вместе с этой кнопкой
            m_chips->addWidget(more);
            more->show();
        }
        else
        {
            more->hide();
            more->deleteLater();
        }
    }
    m_chips->addStretch(1);
    const int n = int(marked.size());
    m_add->setText(!m_action.isEmpty() ? m_action : n ? TXT("Добавить (%1)").arg(n) : TXT("Добавить"));
    m_add->setEnabled(n > 0);
    m_hint->setText(!m_choice.query().isEmpty() ? (m_choice.lines().isEmpty() ? QString() : TXT("Enter — отметить")) : n ? TXT("Ctrl+Enter — добавить") : QString());
    retab();
}

// Порядок Tab: поиск → список → отмеченное → «Добавить» → «Отмена»
void AppChooser::retab()
{
    QList<QWidget*> chain{m_search, m_list, m_clear};
    for (int i = 0; i < m_chips->count(); ++i)
        if (auto* b = qobject_cast<QPushButton*>(m_chips->itemAt(i)->widget()))
            chain << b;
    chain << m_add << m_cancel;
    for (int i = 1; i < chain.size(); ++i)
        setTabOrder(chain[i - 1], chain[i]);
}

void AppChooser::step(int dir)
{
    const int from = m_list->currentRow();
    for (int i = from < 0 ? (dir > 0 ? 0 : -1) : from + dir; i >= 0 && i < m_list->count(); i += dir)
        if (m_list->item(i)->flags() & Qt::ItemIsSelectable)
        {
            m_list->setCurrentRow(i);
            m_list->scrollToItem(m_list->item(i));
            return;
        }
    if (dir < 0)
        m_list->scrollToTop();
}

void AppChooser::tryAccept()
{
    if (!m_choice.order().isEmpty())
        accept();
}

void AppChooser::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape && !m_search->text().isEmpty())
    {
        m_search->clear();
        m_search->setFocus();
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
    {
        if (e->modifiers() & Qt::ControlModifier)
            tryAccept();
        else if (auto* b = qobject_cast<QPushButton*>(focusWidget()))
            b->click();
        return;
    }
    Ask::Window::keyPressEvent(e);
}

bool AppChooser::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::KeyPress)
    {
        const auto* k = static_cast<QKeyEvent*>(e);
        const int key = k->key();
        const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
        if (enter && (k->modifiers() & Qt::ControlModifier))
        {
            tryAccept();
            return true;
        }
        if (o == m_search && (key == Qt::Key_Down || key == Qt::Key_Up))
        {
            step(key == Qt::Key_Down ? 1 : -1);
            return true;
        }
        if ((o == m_search && enter) || (o == m_list && (enter || key == Qt::Key_Space)))
        {
            activate(m_list->currentRow()); // Enter отмечает, а не добавляет
            return true;
        }
        if (o == m_list)
        {
            m_keyRing = true;
            m_list->viewport()->update();
        }
        if ((key == Qt::Key_Delete || key == Qt::Key_Backspace) && o->property("app").isValid())
        {
            toggle(o->property("app").toInt());
            m_search->setFocus();
            return true;
        }
    }
    if (o == m_list && e->type() == QEvent::FocusIn)
    {
        const auto why = static_cast<QFocusEvent*>(e)->reason();
        m_keyRing = why == Qt::TabFocusReason || why == Qt::BacktabFocusReason || why == Qt::ShortcutFocusReason;
        if (m_keyRing && m_list->currentRow() < 0)
            step(1);
    }
    if (m_list && o == m_list->viewport() && (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease))
    {
        const auto* me = static_cast<QMouseEvent*>(e);
        if (e->type() == QEvent::MouseButtonPress)
            m_keyRing = false;
        else if (me->button() == Qt::LeftButton)
            if (const QListWidgetItem* it = m_list->itemAt(me->position().toPoint()); it && (it->flags() & Qt::ItemIsSelectable))
            {
                const int row = m_list->row(it);
                QMetaObject::invokeMethod(this, [this, row] { activate(row); }, Qt::QueuedConnection);
            }
    }
    return Ask::Window::eventFilter(o, e);
}

// Выдуманный список: ни показа на экране, ни настоящих программ
QStringList AppChooser::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("окно программ: ") + what;
    };
    const auto app = [](const char* name, bool service = false, bool present = false) {
        const QString n = QString::fromUtf8(name);
        return AppChoice::Entry{Item{n, QStringLiteral("demo:") + n, {}, {}}, n, service, present};
    };
    const QList<AppChoice::Entry> apps{app("7-Zip File Manager"), app("7-Zip Help", true), app("Blender"), app("Discord"),
                                       app("Uninstall Demo", true), app("Unreal Editor", false, true)};
    const QList<Item> recent{apps[5].item, apps[2].item};
    const auto count = [](const AppChoice& c, AppChoice::Row type) {
        int n = 0;
        for (const AppChoice::Line& l : c.lines())
            n += l.type == type;
        return n;
    };
    {
        AppChoice c(apps, recent);
        check(count(c, AppChoice::Row::App) == 6 && count(c, AppChoice::Row::Fold) == 1, QStringLiteral("недавние + все программы без служебных"));
        c.setServiceOpen(true);
        check(count(c, AppChoice::Row::App) == 8, QStringLiteral("служебные не раскрываются"));
        c.setServiceOpen(false);
        c.setQuery(QStringLiteral("help"));
        check(count(c, AppChoice::Row::ServiceHead) == 1 && count(c, AppChoice::Row::App) == 1, QStringLiteral("служебное не находится поиском"));
        c.setQuery({});
        check(!c.toggle(5) && c.result().isEmpty(), QStringLiteral("уже добавленное отмечается"));
        c.toggle(3);
        c.toggle(2);
        check(c.result().size() == 2 && c.result()[0].name == QLatin1String("Discord"), QStringLiteral("порядок отметки или повторы"));
    }
    const auto key = [](QWidget* w, int k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QKeyEvent press(QEvent::KeyPress, k, mods);
        QCoreApplication::sendEvent(w, &press);
    };
    const QString lang = Lang::current();
    for (const char* code : {"ru", "de", "fr"})
    {
        Lang::load(QString::fromLatin1(code));
        for (const QSize room : {QSize(1920, 1032), QSize(853, 432)})
        {
            AppChooser d(nullptr, TXT("Добавить в «%1»").arg(QString(60, QLatin1Char('W'))), TXT("уже в группе"), AppChoice(apps, recent), {}, room);
            d.setAttribute(Qt::WA_DontShowOnScreen);
            d.show();
            QCoreApplication::processEvents();
            const QSize size = d.size();
            const QString where = QStringLiteral(" (%1, %2)").arg(QLatin1String(code)).arg(room.height());
            check(size.width() <= room.width() - 32 && size.height() <= room.height() - 16, QStringLiteral("окно не помещается") + where);
            key(d.m_search, Qt::Key_Return);
            check(d.result().isEmpty() && d.isVisible(), QStringLiteral("Enter в пустом поиске что-то добавил") + where);
            d.setQuery(QStringLiteral("dis"));
            key(d.m_search, Qt::Key_Return);
            check(d.result().size() == 1 && d.isVisible() && d.result()[0].name == QLatin1String("Discord"), QStringLiteral("Enter в поиске не отметил") + where);
            d.setQuery(QStringLiteral("zzzz"));
            check(d.m_stack->currentIndex() == 1 && d.size() == size, QStringLiteral("пустой поиск") + where);
            d.setQuery(QStringLiteral("blend"));
            key(d.m_search, Qt::Key_Return);
            check(d.result().size() == 2 && d.size() == size, QStringLiteral("отметки не пережили поиск") + where);
            key(&d, Qt::Key_Escape);
            check(d.m_search->text().isEmpty() && d.isVisible(), QStringLiteral("Esc не очистил поиск") + where);
            for (const int i : {0, 1, 4})
                d.toggle(i);
            QCoreApplication::processEvents();
            const auto widgets = d.findChildren<QWidget*>();
            for (QWidget* w : widgets)
            {
                auto* l = qobject_cast<QLabel*>(w);
                auto* b = qobject_cast<QPushButton*>(w);
                if (!w->isVisible() || (!l && !b) || (l && l == d.body()->itemAt(0)->widget()) || l == d.m_hint)
                    continue;
                check(w->width() >= w->sizeHint().width() && w->mapTo(&d, QPoint(w->width(), 0)).x() <= d.width() - 15,
                      QStringLiteral("обрезано по ширине: «%1»").arg(b ? b->text() : l->text()) + where);
            }
            check(d.m_hint->width() >= d.m_hint->sizeHint().width(), QStringLiteral("обрезана подсказка клавиш") + where);
            key(d.m_search, Qt::Key_Return, Qt::ControlModifier);
            check(!d.isVisible() && d.QDialog::result() == QDialog::Accepted, QStringLiteral("Ctrl+Enter не добавил") + where);
        }
    }
    Lang::load(lang);

    // Служебное отличается от программ; одна программа — один ключ
    const auto service = [](const char* name, const char* id) { return WinShell::isServiceEntry(QString::fromUtf8(name), QString::fromUtf8(id)); };
    check(service("7-Zip Help", "{6D80}\\7-Zip\\7-zip.chm") && service("Деинсталлировать Telegram", "C:\\x\\unins000.exe") && service("Node.js command prompt", "Microsoft.AutoGenerated.{1}")
              && service("Git Release Notes", "{6D80}\\Git\\ReleaseNotes.html") && service("Application Verifier (X64)", "{1AC1}\\appverif.exe"),
          QStringLiteral("служебное не распознано"));
    check(!service("Удаленный рабочий стол Chrome", "Chrome._crx_abc") && !service("Командная строка", "{1AC1}\\cmd.exe") && !service("Get Help", "Microsoft.GetHelp_8w!App")
              && !service("Blender 5.0", "{6D80}\\Blender\\blender.exe"),
          QStringLiteral("настоящая программа попала в служебные"));
    check(WinShell::programKey(Item{{}, QStringLiteral("C:/Demo/App.exe"), {}, {}}) == WinShell::programKey(Item{{}, QStringLiteral("c:\\demo\\app.exe"), {}, {}})
              && WinShell::programKey(Item{{}, QStringLiteral("C:/Demo/App.exe"), QStringLiteral("--a"), {}}) != WinShell::programKey(Item{{}, QStringLiteral("C:/Demo/App.exe"), {}, {}}),
          QStringLiteral("ключ программы"));
    return bad;
}
