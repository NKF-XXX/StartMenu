#include "FlyoutDay.h"
#include "RecentApps.h"
#include "IconCache.h"
#include "Lang.h"
#include "PlanOpen.h"
#include "RecentProjects.h"
#include "Scenes.h"
#include "Shell.h"
#include "Theme.h"
#include "TimeDial.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QEasingCurve>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpressionValidator>
#include <QSet>
#include <QSignalBlocker>
#include <QTemporaryDir>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <functional>
#include <thread>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

namespace
{
    constexpr int W = DayFlyout::InnerW;
    constexpr int HeadH = 26, RowH = 28, UndoH = 24;
    constexpr int BoxW = 14, CrossW = 24, RepeatW = 16;
    constexpr int FieldH = 32, ChipH = 28, ChipGap = 6, BtnH = 34;
    constexpr int TimeW = 62, TimeH = 44, ColonW = 21, ChipsX = 2 * TimeW + ColonW + 14;
    constexpr int DialD = 232, DialSmallD = 200;
    constexpr int DialRoom = 760, DialSmallRoom = 728; // на меньшей высоте самая длинная форма с таким кругом не встаёт
    constexpr int PickerH = 420, IconPx = 22;
    // Отметка: галочка, черта (чуть позже), пауза и переезд строки — всё в мс
    constexpr int TickMs = 160, StrikeLag = 80, StrikeMs = 180, HoldMs = 250, SlideMs = 220;

    QEasingCurve bezier(qreal x1, qreal y1, qreal x2, qreal y2)
    {
        QEasingCurve c(QEasingCurve::BezierSpline);
        c.addCubicBezierSegment({x1, y1}, {x2, y2}, {1, 1});
        return c;
    }
    qreal eased(const QEasingCurve& c, qint64 ms, int dur) { return c.valueForProgress(std::clamp(qreal(ms) / dur, 0.0, 1.0)); }
    const QEasingCurve& moving() { static const QEasingCurve c = bezier(0.3, 0, 0.15, 1); return c; }
    const QEasingCurve& reacting() { static const QEasingCurve c = bezier(0.2, 0, 0, 1); return c; }

    // Список программ: читается один раз в своём потоке и живёт до следующего раза
    QList<Item> s_apps, s_testRecent;
    bool s_appsTest = false, s_appsLoading = false;
    QElapsedTimer s_appsAge;

    QColor withAlpha(QColor c, qreal a)
    {
        c.setAlphaF(std::clamp(a, 0.0, 1.0));
        return c;
    }

    QString capFirst(QString s)
    {
        if (!s.isEmpty())
            s[0] = s[0].toUpper();
        return s;
    }

    bool moreRepeat(Plans::Repeat r) { return r == Plans::Repeat::Workdays || r == Plans::Repeat::Monthly || r == Plans::Repeat::Yearly; }

    QString weeklyShort(int dow)
    {
        switch (dow)
        {
        case 1: return TXT("Каждый пн");
        case 2: return TXT("Каждый вт");
        case 3: return TXT("Каждую ср");
        case 4: return TXT("Каждый чт");
        case 5: return TXT("Каждую пт");
        case 6: return TXT("Каждую сб");
        default: return TXT("Каждое вс");
        }
    }

    // Значок повтора: дуга со стрелкой
    void drawRepeat(QPainter& p, const QPointF& c, const QColor& color)
    {
        p.save();
        p.setPen(QPen(color, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(c.x() - 4.5, c.y() - 4.5, 9, 9), 60 * 16, 290 * 16);
        const QPointF tip = c + QPointF(4.4, -0.8);
        p.drawPolyline(QPolygonF() << tip + QPointF(-2.6, -1.4) << tip << tip + QPointF(1.0, -2.8));
        p.restore();
    }

    void drawCross(QPainter& p, const QPointF& c, const QColor& color)
    {
        p.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c + QPointF(-4, -4), c + QPointF(4, 4));
        p.drawLine(c + QPointF(-4, 4), c + QPointF(4, -4));
    }

    // Путь к файлу из буфера или перетаскивания (только свой диск и сеть Windows), иначе текст
    QString mimeTarget(const QMimeData* m)
    {
        if (!m)
            return {};
        if (m->hasUrls())
            for (const QUrl& u : m->urls())
                if (u.isLocalFile())
                    return QDir::toNativeSeparators(u.toLocalFile());
        return m->text();
    }
}

// Кнопка окошка дня: вариант выбора, главная, поле-кнопка и крестик. Tab доходит, пробел и Enter нажимают
class DayChip : public FlyoutItem
{
public:
    enum Look { Pill, Primary, Field, Cross };
    DayChip(Flyout* owner, Look look, const QString& text = {})
        : FlyoutItem(owner)
        , m_look(look)
        , m_text(text)
    {
        setFocusPolicy(Qt::TabFocus);
    }
    void setText(const QString& t)
    {
        m_text = t;
        update();
    }
    const QString& text() const { return m_text; }
    void setOn(bool on)
    {
        m_on = on;
        update();
    }
    bool on() const { return m_on; }
    void setIcon(const QPixmap& pm)
    {
        m_icon = pm;
        update();
    }
    int idealWidth() const { return QFontMetrics(owner()->textFont(12, true)).horizontalAdvance(m_text) + 22; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Flyout* f = owner();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!isEnabled())
            p.setOpacity(0.45);
        const bool filled = m_look == Primary, picked = m_on && !filled;
        const qreal rad = m_look == Pill ? f->rowRadius() + 1 : f->itemRadius();
        const QColor text = Theme::TextColor.color(), ink = filled ? Theme::onControl() : text;
        const QRectF r(rect());
        p.setPen(Qt::NoPen);
        if (filled)
        {
            p.setBrush(Theme::controlFill());
            p.drawRoundedRect(r, rad, rad);
            p.setBrush(withAlpha(Theme::onControl(), 0.07 * hotK() + 0.12 * pressK()));
            p.drawRoundedRect(r, rad, rad);
        }
        else if (picked)
        {
            p.setBrush(Theme::selectedFill(0.05 * hotK() + 0.03 * pressK()));
            p.drawRoundedRect(r, rad, rad);
        }
        else if (m_look != Cross || hotK() > 0)
        {
            p.setBrush(f->plateColor(m_look == Cross ? hotK() : 0.6 + 0.4 * hotK(), pressK()));
            p.drawRoundedRect(r, rad, rad);
        }
        if (m_look == Cross)
            drawCross(p, r.center(), hotK() > 0 ? text : Theme::metaText());
        else if (m_look == Field)
        {
            int x = 12;
            if (!m_icon.isNull())
            {
                p.drawPixmap(QRect(10, (height() - IconPx) / 2, IconPx, IconPx), m_icon);
                x = 42;
            }
            p.setFont(f->textFont(Theme::Scale::FontBody));
            p.setPen(ink);
            const int room = width() - x - (m_icon.isNull() ? 12 : 34); // справа у выбранной программы — крестик
            p.drawText(QRect(x, 0, room, height()), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(m_text, Qt::ElideRight, room));
        }
        else
        {
            p.setFont(f->textFont(m_look == Primary ? Theme::Scale::FontBody : 12, filled || picked));
            p.setPen(ink);
            p.drawText(rect(), Qt::AlignCenter, p.fontMetrics().elidedText(m_text, Qt::ElideRight, width() - 8));
        }
        if (hasFocus()) // нейтральное кольцо внутри кнопки
        {
            const qreal half = Theme::Scale::FocusRing / 2;
            p.setPen(QPen(withAlpha(ink, 0.65), Theme::Scale::FocusRing));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(half, half, -half, -half), rad - half, rad - half);
        }
    }
    void keyPressEvent(QKeyEvent* e) override
    {
        if (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
        {
            if (!e->isAutoRepeat())
                emit clicked();
            return;
        }
        QWidget::keyPressEvent(e);
    }
    void focusInEvent(QFocusEvent*) override { update(); }
    void focusOutEvent(QFocusEvent*) override { update(); }

private:
    Look m_look;
    QString m_text;
    QPixmap m_icon;
    bool m_on = false;
};

// Выбор программы: поиск, «Недавние», «Все программы». Стоит поверх формы в том же окошке
class AppPicker : public QWidget
{
public:
    std::function<void(const Item&)> onChoose;
    std::function<bool(const QString&)> onPaste;
    std::function<QPixmap(const Item&)> iconOf;
    QLineEdit* search;

    explicit AppPicker(Flyout* owner)
        : QWidget(owner)
        , search(new QLineEdit(this))
        , m_owner(owner)
    {
        setMouseTracking(true);
        search->setPlaceholderText(TXT("Поиск"));
        search->setFont(owner->textFont(Theme::Scale::FontBody));
        search->installEventFilter(this);
        connect(search, &QLineEdit::textChanged, this, [this] { rebuild(); });
    }

    void setApps(const QList<Item>& recent, const QList<Item>& all, const QList<Item>& scenes, bool loading)
    {
        m_scenes = scenes;
        m_recent = recent;
        m_all = all;
        m_loading = loading;
        rebuild();
    }
    void reset()
    {
        search->clear();
        rebuild();
    }
    QString currentName() const { return m_cur >= 0 ? m_lines[m_cur].title : QString(); }
    QStringList names() const
    {
        QStringList out;
        for (const Line& l : m_lines)
            out << l.title;
        return out;
    }
    void step(int by)
    {
        for (int left = std::abs(by); left > 0; --left)
        {
            int i = m_cur + (by > 0 ? 1 : -1);
            while (i >= 0 && i < m_lines.size() && m_lines[i].kind == Head)
                i += by > 0 ? 1 : -1;
            if (i < 0 || i >= m_lines.size())
                break;
            m_cur = i;
        }
        ensureVisible();
        update();
    }
    void choose()
    {
        if (m_cur < 0)
            return;
        const Line l = m_lines[m_cur]; // выбор перестраивает список
        if (l.kind == Link)
            onPaste(search->text());
        else
            onChoose(l.item);
    }

protected:
    void resizeEvent(QResizeEvent*) override
    {
        search->setGeometry(0, 0, width(), FieldH);
        m_scroll = std::clamp(m_scroll, 0, scrollMax());
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QColor text = Theme::TextColor.color(), meta = Theme::metaText();
        const QRect view = listRect();
        const int rw = search->width(); // справа от строк — место под бегунок
        p.setClipRect(view);
        if (m_lines.isEmpty())
        {
            p.setFont(m_owner->textFont(12));
            p.setPen(meta);
            p.drawText(QRect(8, view.top() + 8, view.width() - 16, 20), Qt::AlignLeft | Qt::AlignVCenter,
                       m_loading ? TXT("Читаю список программ…") : TXT("Ничего не найдено"));
            return;
        }
        int y = view.top() - m_scroll;
        for (int i = 0; i < m_lines.size(); ++i)
        {
            const Line& l = m_lines[i];
            const QRect r(0, y, rw, lineH(l));
            y += r.height();
            if (!r.intersects(view))
                continue;
            if (l.kind == Head)
            {
                p.setFont(m_owner->textFont(12));
                p.setPen(meta);
                p.drawText(r.adjusted(0, 8, 0, -4), Qt::AlignLeft | Qt::AlignVCenter, l.title);
                continue;
            }
            if (i == m_cur)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(m_owner->plateColor(1, 0));
                p.drawRoundedRect(QRectF(r).adjusted(0, 1, 0, -1), m_owner->rowRadius() + 1, m_owner->rowRadius() + 1);
            }
            int x = 10;
            if (l.kind == App)
            {
                p.drawPixmap(QRect(x, r.top() + (r.height() - IconPx) / 2, IconPx, IconPx), iconOf(l.item));
                x = 42;
            }
            p.setFont(m_owner->textFont(Theme::Scale::FontBody));
            p.setPen(text);
            p.drawText(QRect(x, r.top(), rw - x - 10, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(l.title, Qt::ElideRight, rw - x - 10));
        }
        p.setClipping(false);
        if (const int max = scrollMax(); max > 0)
        {
            const qreal h = std::max<qreal>(24, qreal(view.height()) * view.height() / (view.height() + max));
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(text, 0.22));
            p.drawRoundedRect(QRectF(rw + 5, view.top() + (view.height() - h) * m_scroll / max, 3, h), 1.5, 1.5);
        }
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        const int i = lineAt(e->position().toPoint());
        if (i >= 0 && i != m_cur)
        {
            m_cur = i;
            update();
        }
        i >= 0 ? setCursor(Qt::PointingHandCursor) : unsetCursor();
    }
    void mousePressEvent(QMouseEvent*) override {}
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (const int i = lineAt(e->position().toPoint()); e->button() == Qt::LeftButton && i >= 0)
        {
            m_cur = i;
            choose();
        }
    }
    void wheelEvent(QWheelEvent* e) override
    {
        e->accept();
        m_scroll = std::clamp(m_scroll - e->angleDelta().y() * 2 * RowH / 120, 0, scrollMax());
        update();
    }
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (o != search || e->type() != QEvent::KeyPress)
            return QWidget::eventFilter(o, e);
        auto* k = static_cast<QKeyEvent*>(e);
        // Вставили ссылку или скопированный файл — это и есть выбор
        if (k->matches(QKeySequence::Paste) && onPaste(mimeTarget(QGuiApplication::clipboard()->mimeData())))
            return true;
        switch (k->key())
        {
        case Qt::Key_Up: step(-1); return true;
        case Qt::Key_Down: step(1); return true;
        case Qt::Key_PageUp: step(-7); return true;
        case Qt::Key_PageDown: step(7); return true;
        case Qt::Key_Return:
        case Qt::Key_Enter: choose(); return true;
        default: break;
        }
        return false;
    }

private:
    enum Kind { Head, App, Link };
    struct Line
    {
        Kind kind;
        Item item;
        QString title;
    };

    static int lineH(const Line& l) { return l.kind == Head ? 30 : 36; }
    QRect listRect() const { return QRect(0, FieldH + 4, width(), std::max(0, height() - FieldH - 4)); }
    int scrollMax() const
    {
        int all = 0;
        for (const Line& l : m_lines)
            all += lineH(l);
        return std::max(0, all - listRect().height());
    }
    int lineAt(const QPoint& pt) const
    {
        if (!listRect().contains(pt))
            return -1;
        int y = listRect().top() - m_scroll;
        for (int i = 0; i < m_lines.size(); ++i)
        {
            const int h = lineH(m_lines[i]);
            if (pt.y() >= y && pt.y() < y + h)
                return m_lines[i].kind == Head ? -1 : i;
            y += h;
        }
        return -1;
    }
    void ensureVisible()
    {
        int y = 0;
        for (int i = 0; i < m_cur; ++i)
            y += lineH(m_lines[i]);
        if (m_cur >= 0)
            m_scroll = std::clamp(m_scroll, std::max(0, y + lineH(m_lines[m_cur]) - listRect().height()), y);
        m_scroll = std::clamp(m_scroll, 0, scrollMax());
    }
    void rebuild()
    {
        m_lines.clear();
        const QString q = search->text().trimmed();
        if (q.isEmpty())
        {
            if (!m_scenes.isEmpty())
                m_lines.append({Head, {}, TXT("Сцены")});
            for (const Item& it : std::as_const(m_scenes))
                m_lines.append({App, it, it.name});
            if (!m_recent.isEmpty())
            {
                m_lines.append({Head, {}, TXT("Недавние")});
                for (const Item& it : std::as_const(m_recent))
                    m_lines.append({App, it, it.name});
            }
            QList<Item> rest = m_all; // недавние дважды не показываем
            rest.removeIf([this](const Item& it) {
                return std::any_of(m_recent.cbegin(), m_recent.cend(), [&it](const Item& r) { return r.path == it.path; });
            });
            if (!rest.isEmpty())
                m_lines.append({Head, {}, TXT("Все программы")});
            for (const Item& it : std::as_const(rest))
                m_lines.append({App, it, it.name});
        }
        else
        {
            if (const Plans::Target t = PlanOpen::fromText(q); !t.empty())
                m_lines.append({Link, {}, TXT("Открыть %1").arg(PlanOpen::title(t))});
            for (const bool starts : {true, false}) // сначала те, что начинаются с набранного
                for (const Item& it : m_scenes + m_all)
                    if (it.name.contains(q, Qt::CaseInsensitive) && it.name.startsWith(q, Qt::CaseInsensitive) == starts)
                        m_lines.append({App, it, it.name});
        }
        m_cur = -1;
        for (int i = 0; i < m_lines.size() && m_cur < 0; ++i)
            if (m_lines[i].kind != Head)
                m_cur = i;
        m_scroll = 0;
        update();
    }

    Flyout* m_owner;
    QList<Item> m_recent, m_all, m_scenes;
    QList<Line> m_lines;
    bool m_loading = false;
    int m_cur = -1, m_scroll = 0;
};

DayFlyout::DayFlyout(const TaskbarLook& look, const QDateTime& now, bool file)
    : Flyout(look, QStringLiteral("calendar-day"))
    , m_file(file)
    , m_day(now.date())
    , m_now(now)
{
    setMouseTracking(true);
    setAttribute(Qt::WA_AlwaysShowToolTips); // окошко обычно не активно
    m_form = freshForm();
    m_icons = new IconCache(this);
    connect(m_icons, &IconCache::changed, this, [this] {
        m_picker->update();
        if (!m_form.target.app.isEmpty())
            m_appChip->setIcon(appIcon(::Item{m_form.target.name, m_form.target.app, {}, {}}, IconPx));
    });

    const QString css = fieldCss();
    const auto field = [this, &css](const QFont& f) {
        auto* e = new QLineEdit(this);
        e->setFont(f);
        e->setStyleSheet(css);
        e->installEventFilter(this);
        connect(e, &QLineEdit::returnPressed, this, &DayFlyout::submit);
        return e;
    };
    m_text = field(textFont(Theme::Scale::FontBody));
    m_hour = field(numFont(24));
    m_min = field(numFont(24));
    for (QLineEdit* e : {m_hour, m_min})
    {
        e->setAlignment(Qt::AlignCenter);
        e->setMaxLength(2);
        e->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{0,2}")), e));
        e->setPlaceholderText(QStringLiteral("––"));
        e->setContextMenuPolicy(Qt::NoContextMenu);
        // Рамка видна всегда: ясно, что сюда вписывают
        e->setStyleSheet(css + QStringLiteral("QLineEdit { padding: 0; border-color: %1; } QLineEdit:focus { border-color: %2; }")
                                   .arg(withAlpha(Theme::TextColor.color(), 0.4).name(QColor::HexArgb), Theme::TextColor.color().name(QColor::HexArgb)));
    }
    m_dial = new TimeDial(this, TimeDial::Kind::Day);
    connect(m_dial, &TimeDial::edited, this, [this](int min) {
        if (!m_dial->dragging())
            m_settle.start();
        setTime(QTime(0, 0).addSecs(min * 60));
    });
    connect(m_dial, &TimeDial::released, this, &DayFlyout::sync);
    connect(m_dial, &TimeDial::focusAsked, this, [this] { isActiveWindow() ? m_dial->setFocus(Qt::MouseFocusReason) : grabFocus(m_dial); });
    connect(m_dial, &TimeDial::entered, this, &DayFlyout::submit);
    m_settle.setSingleShot(true);
    m_settle.setInterval(700);
    connect(&m_settle, &QTimer::timeout, this, &DayFlyout::sync);
    m_what = field(textFont(Theme::Scale::FontBody));
    m_what->setPlaceholderText(TXT("не нужно"));
    connect(m_text, &QLineEdit::textChanged, this, [this](const QString& t) {
        m_form.text = t;
        m_failed = false;
        sync();
    });
    connect(m_hour, &QLineEdit::textEdited, this, [this](const QString& t) {
        if (t.toInt() > 23)
            m_hour->setText(QStringLiteral("23"));
        timeTyped();
        if (t.size() == 2 || t.toInt() > 2) // второй цифры не будет — сразу к минутам
        {
            m_min->setFocus(Qt::TabFocusReason);
            m_min->selectAll();
        }
    });
    connect(m_min, &QLineEdit::textEdited, this, [this](const QString& t) {
        if (t.toInt() > 59)
            m_min->setText(QStringLiteral("59"));
        timeTyped();
    });
    connect(m_what, &QLineEdit::textEdited, this, [this](const QString& t) {
        m_form.target.what = t;
        m_failed = false;
        sync();
    });

    const auto chip = [this](DayChip::Look l, const QString& text, std::function<void()> act) {
        auto* c = new DayChip(this, l, text);
        connect(c, &FlyoutItem::clicked, this, std::move(act));
        return c;
    };
    m_noTimeChip = chip(DayChip::Pill, TXT("Без времени"), [this] { setNoTime(!m_form.noTime); });
    m_plusHour = chip(DayChip::Pill, TXT("+1 час"), [this] {
        // За полночь не уходит: дело осталось бы на том же дне, но раньше
        const auto later = [this](const QTime& t) { setTime(QTime(0, 0).addSecs(std::min(t.hour() * 60 + t.minute() + 60, 1439) * 60)); };
        if (m_form.time.isValid())
            later(m_form.time);
        else if (formDay() == m_now.date())
            later(QTime(m_now.time().hour(), std::min((m_now.time().minute() + 4) / 5 * 5, 59)));
        else
            later(suggestedTime());
    });
    using R = Plans::Repeat;
    m_repeatChips = {chip(DayChip::Pill, TXT("Нет"), [this] { setRepeat(R::None); }),
                     chip(DayChip::Pill, capFirst(Plans::repeatText(R::Daily, m_day)), [this] { setRepeat(R::Daily); }),
                     chip(DayChip::Pill, weeklyShort(m_day.dayOfWeek()), [this] { setRepeat(R::Weekly); }),
                     chip(DayChip::Pill, TXT("Ещё…"), [this] {
                         m_more = !m_more;
                         sync();
                     })};
    for (const R r : {R::Workdays, R::Monthly, R::Yearly})
        m_moreChips << chip(DayChip::Pill, capFirst(Plans::repeatText(r, m_day)), [this, r] { setRepeat(r); });
    const QPair<int, QString> times[] = {{1, TXT("1 раз")}, {3, TXT("3 раза")}, {5, TXT("5 раз")}, {Plans::UntilAnswer, TXT("Пока не отвечу")}};
    for (const auto& [n, name] : times)
        m_timesChips << chip(DayChip::Pill, name, [this, n = n] { setTimes(n); });
    for (const int min : {5, 10, 30, 60})
        m_everyChips << chip(DayChip::Pill, min == 60 ? TXT("1 час") : TXT("%1 мин").arg(min), [this, min] { setEvery(min); });
    for (const bool on : {true, false})
        m_deskChips << chip(DayChip::Pill, on ? TXT("Когда сяду за компьютер") : TXT("Не надо"), [this, on] {
            m_form.desk = on;
            sync();
        });
    m_appButton = chip(DayChip::Field, TXT("Выбрать программу…"), [this] { openPicker(); });
    m_appButton->setAcceptDrops(true);
    m_appButton->installEventFilter(this);
    m_appChip = chip(DayChip::Field, {}, [this] { openPicker(); });
    m_appClose = chip(DayChip::Cross, {}, [this] { clearTarget(); });
    m_fileButton = chip(DayChip::Pill, TXT("Выбрать…"), [this] { chooseFile(); });
    m_add = chip(DayChip::Primary, TXT("Добавить"), [this] { submit(); });
    m_cancel = chip(DayChip::Pill, TXT("Отмена"), [this] { cancelEdit(); });

    m_picker = new AppPicker(this);
    m_picker->search->setStyleSheet(css);
    m_picker->search->installEventFilter(this); // после фильтра самого списка: щелчок берёт фокус
    m_picker->search->installEventFilter(m_picker);
    m_picker->onChoose = [this](const ::Item& app) { chooseApp(app); };
    m_picker->onPaste = [this](const QString& text) { return paste(text); };
    m_picker->iconOf = [this](const ::Item& app) { return appIcon(app, IconPx); };
    m_picker->hide();

    // Tab идёт сверху вниз
    QList<QWidget*> order{m_text, m_dial, m_hour, m_min, m_noTimeChip, m_plusHour};
    for (const QList<DayChip*>* row : {&m_repeatChips, &m_moreChips, &m_deskChips, &m_timesChips, &m_everyChips})
        for (DayChip* c : *row)
            order << c;
    order << m_appButton << m_appChip << m_appClose << m_what << m_fileButton << m_add << m_cancel;
    for (int i = 0; i + 1 < order.size(); ++i)
        setTabOrder(order[i], order[i + 1]);

    m_life.start();
    m_anim.setTimerType(Qt::PreciseTimer);
    m_anim.setInterval(8);
    connect(&m_anim, &QTimer::timeout, this, &DayFlyout::advance);
    m_undo.setSingleShot(true);
    m_undo.setInterval(10000);
    connect(&m_undo, &QTimer::timeout, this, [this] {
        m_removed.clear();
        sync();
    });
    loadForm();
}

QString DayFlyout::fieldCss() const
{
    const auto css = [](const QColor& c) { return c.name(QColor::HexArgb); };
    const QString box = QStringLiteral("background: %1; color: %2; border: 1px solid transparent; border-radius: %3px;"
                                       " selection-background-color: %2; selection-color: %4;")
                            .arg(css(plateColor(0.6, 0)), css(Theme::TextColor.color())).arg(qRound(itemRadius()))
                            .arg(css(Theme::Light ? QColor(Qt::white) : QColor(0x14, 0x15, 0x18)));
    return QStringLiteral("QLineEdit { %1 padding: 0 9px; placeholder-text-color: %3; } QLineEdit:focus { border-color: %2; }")
        .arg(box, css(Theme::metaText()), css(Theme::Light ? Theme::metaText() : Theme::SubText.color())); // на подложке поля — не ниже 4,5:1
}

DayFlyout::Form DayFlyout::freshForm() const
{
    Form f;
    f.times = m_data.lastTimes;
    f.every = m_data.lastEvery;
    return f;
}

// ---------- что получится ----------

Plans::Target DayFlyout::cooked() const
{
    Plans::Target t = m_form.target;
    if (editing() && t == m_orig.target)
        return t;
    const QString raw = t.what.trimmed();
    const QString nice = PlanOpen::fromText(raw).what;
    t.what = nice.isEmpty() ? raw : nice;
    if (t.empty())
        t.name.clear();
    return t;
}

bool DayFlyout::targetOk() const
{
    const Plans::Target t = cooked();
    if (t.empty() || (editing() && t == m_orig.target)) // не трогали — сохранить правку не мешаем
        return true;
    switch (PlanOpen::kind(t))
    {
    case PlanOpen::Kind::App: return true;
    case PlanOpen::Kind::File: return PlanOpen::check(t) != PlanOpen::Result::NoFile;
    default: return PlanOpen::check(t) != PlanOpen::Result::Refused;
    }
}

// Кнопки важнее набранного в строке; при правке строку не разбираем — она и есть название
Plans::Parsed DayFlyout::build() const
{
    Plans::Parsed p;
    if (editing())
    {
        p.text = m_form.text.trimmed();
        p.day = m_editDay;
        p.time = m_form.noTime ? QTime() : m_form.time;
        p.repeat = m_form.repeat;
    }
    else
    {
        p = Plans::parse(m_form.text, m_day, m_now);
        if (m_form.noTime)
            p.time = {};
        else if (m_form.time.isValid())
            p.time = m_form.time;
        if (m_form.repeatSet)
        {
            if (p.repeat != Plans::Repeat::None) // слова повтора в строке день не задавали
                p.day = m_day;
            p.repeat = m_form.repeat;
        }
    }
    if (p.repeat == Plans::Repeat::Workdays)
        while (p.day.dayOfWeek() > 5)
            p.day = p.day.addDays(1);
    p.times = m_form.times;
    p.every = m_form.every;
    const bool timed = p.time.isValid();
    p.desk = timed ? editing() && m_orig.desk : m_form.desk;
    // Без времени «что открыть» не работает
    p.target = timed ? cooked() : editing() && !m_orig.time.isValid() ? m_orig.target : Plans::Target();
    return p;
}

bool DayFlyout::canSubmit() const
{
    const Plans::Parsed p = build();
    if (!m_data.ok || !p.ok() || !p.day.isValid())
        return false;
    return m_form.noTime || m_form.target.empty() || (p.time.isValid() && targetOk());
}

QString DayFlyout::statusText() const
{
    if (m_failed)
        return TXT("Не записалось, попробуйте ещё раз");
    const Plans::Parsed p = build();
    if (!m_form.noTime && !m_form.target.empty() && !p.time.isValid())
        return TXT("Укажите время, когда открыть");
    const bool once = p.repeat == Plans::Repeat::None;
    if (p.ok())
    {
        if (!p.time.isValid() && p.desk && once && p.day < m_now.date())
            return TXT("Этот день уже прошёл, напоминания не будет");
        return Plans::hint(p, m_now);
    }
    if (p.time.isValid() && once && QDateTime(p.day, p.time) <= m_now)
        return TXT("Это время уже прошло, сигнала не будет");
    return {};
}

QString DayFlyout::whatHint() const
{
    const Plans::Target t = cooked();
    if (!targetOk() && PlanOpen::kind(t) == PlanOpen::Kind::File)
        return TXT("Такой файл не найден");
    return PlanOpen::fieldHint(t);
}

QString DayFlyout::ringText(const Plans::Parsed& p) const
{
    if (!p.time.isValid() || !p.target.empty() || p.times == 1)
        return {};
    QStringList at;
    for (int i = 0, n = p.times == Plans::UntilAnswer ? 3 : p.times; i < n; ++i)
        at << p.time.addSecs(i * p.every * 60).toString(QStringLiteral("H:mm"));
    if (p.times == Plans::UntilAnswer)
        return TXT("%1 и дальше").arg(at.join(QStringLiteral(", ")));
    const QString last = at.takeLast();
    return TXT("%1 и %2").arg(at.join(QStringLiteral(", ")), last);
}

// ---------- форма ----------

void DayFlyout::loadForm()
{
    const QSignalBlocker quiet(m_text);
    if (m_text->text() != m_form.text)
        m_text->setText(m_form.text);
    const bool shown = !m_form.noTime && m_form.time.isValid();
    m_hour->setText(shown ? QStringLiteral("%1").arg(m_form.time.hour(), 2, 10, QLatin1Char('0')) : QString());
    m_min->setText(shown ? QStringLiteral("%1").arg(m_form.time.minute(), 2, 10, QLatin1Char('0')) : QString());
    const Plans::Target t = cooked();
    // Файл, пока в поле не печатают, показываем одним именем
    const bool file = !m_what->hasFocus() && PlanOpen::kind(t) == PlanOpen::Kind::File && targetOk();
    m_what->setText(file ? QFileInfo(QDir::fromNativeSeparators(t.what)).fileName() : m_form.target.what);
    if (!m_what->hasFocus())
        m_what->setCursorPosition(0); // длинный адрес виден с начала
    if (m_form.chosen)
    {
        const bool app = !m_form.target.app.isEmpty();
        const QString name = app ? m_form.target.name : PlanOpen::title(t);
        m_appChip->setText(name.isEmpty() ? m_form.target.what : name);
        m_appChip->setIcon(appIcon(::Item{m_appChip->text(), m_form.target.app, {}, {}}, IconPx));
    }
    sync();
}

void DayFlyout::sync()
{
    const QDate day = formDay();
    const Plans::Repeat r = m_form.repeat;
    using R = Plans::Repeat;
    m_noTimeChip->setOn(m_form.noTime);
    m_repeatChips[0]->setOn(r == R::None);
    m_repeatChips[1]->setOn(r == R::Daily);
    m_repeatChips[2]->setOn(r == R::Weekly);
    m_repeatChips[2]->setText(weeklyShort(day.dayOfWeek()));
    m_repeatChips[3]->setOn(moreRepeat(r));
    m_moreChips[0]->setOn(r == R::Workdays);
    m_moreChips[1]->setOn(r == R::Monthly);
    m_moreChips[2]->setOn(r == R::Yearly);
    const int times[] = {1, 3, 5, Plans::UntilAnswer}, every[] = {5, 10, 30, 60};
    for (int i = 0; i < 4; ++i)
    {
        m_timesChips[i]->setOn(m_form.times == times[i]);
        m_everyChips[i]->setOn(m_form.every == every[i]);
    }
    m_deskChips[0]->setOn(m_form.desk);
    m_deskChips[1]->setOn(!m_form.desk);
    m_add->setText(editing() ? TXT("Сохранить") : TXT("Добавить"));
    m_add->setEnabled(canSubmit());
    for (QWidget* e : QList<QWidget*>{m_text, m_hour, m_min, m_what, m_dial})
        e->setEnabled(m_data.ok);
    m_dial->setSuggested(m_form.noTime ? -1 : suggestedTime().hour() * 60 + suggestedTime().minute());
    m_dial->setValue(m_form.noTime || !m_form.time.isValid() ? -1 : m_form.time.hour() * 60 + m_form.time.minute());
    const QString date = Lang::locale().toString(day, day.year() == m_now.date().year() ? QStringLiteral("d MMMM") : QStringLiteral("d MMMM yyyy"));
    m_text->setPlaceholderText(day == m_now.date() ? TXT("Записать на сегодня…") : TXT("Записать на %1…").arg(date));
    relayout();
    update();
}

// Всё ниже списка: поле, время, повтор, «напомнить», «что открыть», кнопки. apply = false — только измерить
int DayFlyout::layoutForm(int top, bool compact, bool apply)
{
    const int labelTop = compact ? 7 : 12, labelGap = compact ? 4 : 6, statusH = compact ? 18 : 22;
    const QPoint o = innerOrigin();
    QSet<QWidget*> used;
    const auto place = [&](QWidget* w, const QRect& r) {
        if (!apply)
            return;
        w->setGeometry(r.translated(o));
        used.insert(w);
    };
    if (apply)
        m_labels.clear();
    int y = top;
    const auto caption = [&](const QString& text) {
        y += labelTop;
        if (apply)
            m_labels.append({QRect(0, y, W, 16), text, false});
        y += 16 + labelGap;
    };
    const auto note = [&](const QString& text, int lines) {
        if (apply)
            m_labels.append({QRect(10, y, W - 10, lines), text, true});
        y += lines;
    };
    const auto flow = [&](const QList<DayChip*>& chips) {
        int x = 0;
        for (DayChip* c : chips)
        {
            const int w = std::min(c->idealWidth(), W);
            if (x > 0 && x + w > W)
            {
                x = 0;
                y += ChipH + ChipGap;
            }
            place(c, QRect(x, y, w, ChipH));
            x += w + ChipGap;
        }
        y += ChipH;
    };

    y += 6;
    if (apply)
        m_lineY = y;
    y += compact ? 7 : 9;
    place(m_text, QRect(0, y, W, FieldH));
    y += FieldH;

    const int dial = m_room <= 0 || m_room >= DialRoom ? DialD : m_room >= DialSmallRoom ? DialSmallD : 0;
    const int plusW = m_plusHour->idealWidth(), noW = std::min(m_noTimeChip->idealWidth(), W - plusW - ChipGap);
    if (dial)
    {
        // Кнопки управляют всем временем — стоят в его заголовке, круг под ними по центру
        y += compact ? 7 : 10;
        const int x = W - plusW - ChipGap - noW;
        if (apply)
            m_labels.append({QRect(0, y, std::max(0, x - 8), ChipH), TXT("Время"), false});
        place(m_noTimeChip, QRect(x, y, noW, ChipH));
        place(m_plusHour, QRect(W - plusW, y, plusW, ChipH));
        y += ChipH + (compact ? 4 : 6);
        place(m_dial, QRect((W - dial) / 2, y, dial, dial));
        y += dial;
    }
    else
    {
        const int timeH = 2 * ChipH + ChipGap;
        caption(TXT("Время: впишите или крутите колёсиком"));
        place(m_hour, QRect(0, y + (timeH - TimeH) / 2, TimeW, TimeH));
        place(m_min, QRect(TimeW + ColonW, y + (timeH - TimeH) / 2, TimeW, TimeH));
        place(m_noTimeChip, QRect(ChipsX, y, std::min(m_noTimeChip->idealWidth(), W - ChipsX), ChipH));
        place(m_plusHour, QRect(ChipsX, y + ChipH + ChipGap, std::min(plusW, W - ChipsX), ChipH));
        y += timeH;
    }

    caption(TXT("Повтор"));
    flow(m_repeatChips);
    if (m_more || moreRepeat(m_form.repeat))
    {
        y += ChipGap;
        flow(m_moreChips);
    }

    if (m_form.noTime)
    {
        caption(TXT("Напомнить в этот день"));
        flow(m_deskChips);
    }
    else
    {
        if (m_form.target.empty() && build().time.isValid()) // то, что открывается, звонит один раз; без времени звонить нечему
        {
            caption(TXT("Напомнить"));
            flow(m_timesChips);
            if (m_form.times != 1)
            {
                caption(TXT("Каждые"));
                flow(m_everyChips);
                y += 3;
                note(ringText(build()), 18);
            }
        }
        caption(TXT("Что открыть"));
        if (!m_form.chosen)
        {
            place(m_appButton, QRect(0, y, W, BtnH));
            y += BtnH + 3;
            if (!compact) // на низком экране место важнее подсказки
            {
                const QString hint = TXT("или вставьте ссылку: программа определится сама");
                const int h = QFontMetrics(textFont(12)).boundingRect(QRect(0, 0, W - 10, 200), Qt::TextWordWrap, hint).height();
                note(hint, std::max(17, h));
            }
        }
        else
        {
            place(m_appChip, QRect(0, y, W, BtnH));
            place(m_appClose, QRect(W - 31, y + 3, 28, 28));
            if (apply)
                m_appClose->raise();
            y += BtnH;
            const Plans::Target t = cooked();
            const bool scene = PlanOpen::kind(t) == PlanOpen::Kind::Scene; // вписывать нечего: состав — в самой сцене
            if (!scene)
                caption(PlanOpen::fieldLabel(t));
            // Выбор файла — там, где он имеет смысл: не у чата
            if (scene)
                y -= FieldH;
            else if (PlanOpen::fieldLabel(t) != TXT("Кому: @имя или ссылка на чат"))
            {
                const int bw = m_fileButton->idealWidth();
                place(m_what, QRect(0, y, W - bw - ChipGap, FieldH));
                place(m_fileButton, QRect(W - bw, y + (FieldH - ChipH) / 2, bw, ChipH));
            }
            else
                place(m_what, QRect(0, y, W, FieldH));
            y += FieldH + 3;
            note(whatHint(), 18);
        }
    }

    y += 2;
    note(statusText(), statusH - 5);
    y += 5;
    if (editing())
    {
        const int cw = std::max(96, m_cancel->idealWidth() + 8);
        place(m_add, QRect(0, y, W - cw - ChipGap, BtnH));
        place(m_cancel, QRect(W - cw, y, cw, BtnH));
    }
    else
        place(m_add, QRect(0, y, W, BtnH));
    // Прячем только лишнее: спрятать и тут же показать — пропала бы подсветка под курсором
    if (apply)
        for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (w != m_picker)
                w->setVisible(used.contains(w));
    return y + BtnH;
}

int DayFlyout::shape() const
{
    return (m_form.noTime ? 1 : 0) | (build().time.isValid() ? 2 : 0);
}

void DayFlyout::relayout()
{
    // Ведут ручку или крутят колесо: новые строки формы сдвинули бы кольцо из-под мыши. Встанут, когда закончат
    if ((m_dial->dragging() || m_settle.isActive()) && shape() != m_shape)
        return;
    m_shape = shape();
    const int limit = m_room > 0 ? m_room - 2 * Pad : 100000;
    if (m_picking)
    {
        const int h = std::clamp(std::max(m_formH, std::min(PickerH, limit)), 200, std::max(200, limit));
        for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            w->setVisible(w == m_picker);
        m_labels.clear();
        m_picker->setGeometry(QRect(innerOrigin(), QSize(W + Pad - 2, h)));
        m_picker->search->setFixedWidth(W);
        setInnerSize(QSize(W, h));
        return;
    }
    m_picker->hide();
    const int undo = m_removed.isEmpty() ? 0 : UndoH;
    const int all = static_cast<int>(entries().size()) + (m_data.ok ? 0 : 1); // последняя строка — «Не удалось прочитать дела»
    // Низкий экран: сперва тесним отступы, потом укорачиваем список — форма видна целиком
    bool compact = false;
    int formH = layoutForm(0, false, false);
    if (HeadH + RowH + undo + formH > limit)
    {
        compact = true;
        formH = layoutForm(0, true, false);
    }
    const int want = std::clamp(all, 1, MaxRows);
    m_listRows = std::clamp((limit - HeadH - undo - formH) / RowH, 1, want);
    m_scroll = std::clamp(m_scroll, 0, scrollMax());
    m_formH = layoutForm(HeadH + m_listRows * RowH + undo, compact, true);
    setInnerSize(QSize(W, m_formH));
}

void DayFlyout::type(const QString& line)
{
    m_text->setText(line);
}

void DayFlyout::timeTyped()
{
    const QString h = m_hour->text(), m = m_min->text();
    if (h.isEmpty() && m.isEmpty())
        m_form.time = {};
    else
    {
        m_form.time = QTime(std::clamp(h.toInt(), 0, 23), std::clamp(m.toInt(), 0, 59));
        m_form.noTime = false;
    }
    m_failed = false;
    sync();
}

void DayFlyout::setTime(const QTime& t)
{
    m_form.time = t;
    m_form.noTime = false;
    m_failed = false;
    loadForm();
}

void DayFlyout::setNoTime(bool on)
{
    m_form.noTime = on; // вписанное время не теряется: отжали — вернулось
    m_failed = false;
    loadForm();
}

QTime DayFlyout::suggestedTime() const
{
    if (formDay() != m_now.date())
        return QTime(12, 0);
    const int min = m_now.time().hour() * 60 + m_now.time().minute() + 30; // ближайшие круглые полчаса с запасом
    return QTime(0, 0).addSecs(std::min((min + 29) / 30 * 30, 23 * 60 + 30) * 60);
}

void DayFlyout::stepTime(bool hours, int dir)
{
    if (m_form.noTime || !m_data.ok)
        return;
    QTime t = m_form.time;
    if (!t.isValid())
        t = suggestedTime();
    else if (hours)
        t = t.addSecs(dir * 3600);
    else
    {
        const int m = t.minute(), next = dir > 0 ? (m / 5 + 1) * 5 : ((m + 4) / 5 - 1) * 5; // по пять минут
        t = QTime(t.hour(), (next + 60) % 60);
    }
    setTime(t);
}

void DayFlyout::setRepeat(Plans::Repeat r)
{
    m_form.repeat = r;
    m_form.repeatSet = true;
    if (!moreRepeat(r))
        m_more = false;
    sync();
}

void DayFlyout::setTimes(int times)
{
    m_form.times = times;
    m_form.timesSet = true;
    sync();
}

void DayFlyout::setEvery(int every)
{
    m_form.every = every;
    m_form.timesSet = true;
    sync();
}

// ---------- что открыть ----------

void DayFlyout::setTestApps(const QList<::Item>& all, const QList<::Item>& recent)
{
    s_apps = all;
    s_testRecent = recent;
    s_appsTest = !all.isEmpty();
    if (all.isEmpty())
        s_appsAge.invalidate();
    Scenes::setTestScenes({}, s_appsTest);
}

// Список программ читается долго: в своём потоке, окно не ждёт
void DayFlyout::loadApps()
{
    if (s_appsTest || s_appsLoading || (s_appsAge.isValid() && s_appsAge.elapsed() < 10 * 60000))
        return;
    if (WinShell::testRun(QStringLiteral("список программ")))
        return;
    RecentProjects::refresh();
    s_appsLoading = true;
    std::thread([] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const QList<::Item> fresh = WinShell::allApps();
        if (SUCCEEDED(co))
            CoUninitialize();
        QMetaObject::invokeMethod(qApp, [fresh] {
            s_apps = fresh;
            s_appsLoading = false;
            s_appsAge.start();
            const auto windows = QApplication::topLevelWidgets();
            for (QWidget* w : windows)
                if (auto* day = qobject_cast<DayFlyout*>(w))
                    day->fillPicker();
        }, Qt::QueuedConnection);
    }).detach();
}

// Недавние: выбранные раньше в делах, затем то, что уже знаем о запусках
QList<::Item> DayFlyout::recentApps() const
{
    QStringList chosen;
    for (auto i = m_data.items.crbegin(); i != m_data.items.crend(); ++i)
        chosen << i->target.app;
    return RecentApps::pick(s_apps, chosen, m_now, s_appsTest ? &s_testRecent : nullptr);
}

// Значок как в меню: догружается по одному, до тех пор — буква
QPixmap DayFlyout::appIcon(const ::Item& app, int size) const
{
    const qreal dpr = devicePixelRatioF();
    QPixmap pm;
    if (Scenes::isScene(app))
        return Scenes::mosaic(app.args.isEmpty() ? Scenes::byName(app.name) : app, size, dpr, [this](const ::Item& it, int px) { return appIcon(it, px); });
    if (!s_appsTest && !app.path.isEmpty() && !app.path.startsWith(QLatin1String("demo:")))
        pm = m_icons->get(app, size, dpr);
    if (pm.isNull())
    {
        pm = IconCache::letterIcon(app.name, qRound(size * dpr));
        pm.setDevicePixelRatio(dpr);
    }
    return pm;
}

void DayFlyout::fillPicker()
{
    m_picker->setApps(recentApps(), s_apps, Scenes::all(), s_appsLoading && s_apps.isEmpty());
}

void DayFlyout::openPicker()
{
    loadApps();
    m_picking = true;
    fillPicker();
    relayout();
    m_picker->reset();
    update();
    grabFocus(m_picker->search);
}

void DayFlyout::closePicker()
{
    m_picking = false;
    relayout();
    update();
    DayChip* back = m_form.chosen ? m_appChip : m_appButton;
    if (isVisible() && !back->isHidden())
        back->setFocus(Qt::TabFocusReason);
}

void DayFlyout::chooseApp(const ::Item& app)
{
    m_form.chosen = true;
    m_form.target.app = app.path;
    m_form.target.name = app.name;
    if (Scenes::isScene(app))
        m_form.target.what.clear();
    m_picking = false;
    m_failed = false;
    loadForm();
    if (!m_what->isHidden())
        grabFocus(m_what);
}

bool DayFlyout::paste(const QString& text)
{
    const Plans::Target t = PlanOpen::fromText(text);
    if (t.empty())
        return false;
    m_form.chosen = true;
    m_form.target = {{}, {}, t.what};
    m_picking = false;
    m_failed = false;
    loadForm();
    return true;
}

void DayFlyout::setWhat(const QString& what)
{
    m_form.chosen = true;
    if (PlanOpen::kind(m_form.target) == PlanOpen::Kind::Scene) // на сцену бросили файл — откроется файл
        m_form.target = {};
    m_form.target.what = what;
    m_failed = false;
    loadForm();
}

void DayFlyout::clearTarget()
{
    m_form.chosen = false;
    m_form.target = {};
    loadForm();
    if (isVisible())
        m_appButton->setFocus(Qt::TabFocusReason);
}

bool DayFlyout::dropFile(const QString& path)
{
    if (m_form.noTime || path.isEmpty())
        return false;
    if (!m_form.chosen)
        return paste(path);
    setWhat(path);
    return true;
}

void DayFlyout::chooseFile()
{
    if (WinShell::testRun(QStringLiteral("выбор файла")))
        return;
    const QPointer<DayFlyout> self(this);
    const QString now = PlanOpen::kind(cooked()) == PlanOpen::Kind::File ? m_form.target.what : QString();
    hold(true); // щелчки в системном окне пару не закрывают
    const QString file = QFileDialog::getOpenFileName(this, TXT("Выбрать файл"), now);
    if (!self)
        return;
    hold(false);
    if (closing())
        return;
    if (!file.isEmpty())
        setWhat(QDir::toNativeSeparators(file));
    grabFocus(m_what);
}

// ---------- день и дела ----------

void DayFlyout::setDay(const QDate& day)
{
    if (day == m_day)
    {
        if (!editing())
            resetScroll();
        return;
    }
    finishEdit(true);
    stopMotion();
    m_day = day;
    m_hover = {};
    m_scroll = 0;
    sync();
    resetScroll();
}

void DayFlyout::setNow(const QDateTime& now)
{
    const bool minute = now.date() != m_now.date() || now.time().hour() != m_now.time().hour() || now.time().minute() != m_now.time().minute();
    m_now = now;
    minute ? sync() : update();
}

void DayFlyout::setData(const Plans::Data& d)
{
    if (d.ok)
        m_data = d;
    else
        m_data.ok = false; // набранное остаётся, писать нельзя
    if (!editing() && !m_form.timesSet)
    {
        m_form.times = m_data.lastTimes;
        m_form.every = m_data.lastEvery;
    }
    m_hover = {};
    if (editing() && (!m_data.ok || std::none_of(m_data.items.cbegin(), m_data.items.cend(), [this](const Plans::Item& i) { return i.id == m_editId; })))
        finishEdit(false);
    sync();
    if (editing())
        showEntry(m_editId);
}

void DayFlyout::setMeetings(const QList<CalendarFeed::Meeting>& list)
{
    m_hasMeetings = true;
    m_meetings = list;
    m_hover = {};
    sync();
}

void DayFlyout::setRoom(int room)
{
    m_room = room;
    sync();
}

void DayFlyout::restoreDraft()
{
    if (!m_file || !s_hasDraft)
        return;
    m_form = s_draft;
    loadForm();
}

void DayFlyout::focusText()
{
    if (!m_picking)
        grabFocus(m_text);
}

void DayFlyout::write(const Plans::Data& d)
{
    setData(d);
    emit stored(d);
}

void DayFlyout::startEdit(const QString& id)
{
    finishEdit(true);
    for (const Plans::Item& it : std::as_const(m_data.items))
        if (it.id == id)
        {
            m_orig = it;
            m_stash = m_form;
            m_editId = id;
            m_editDay = m_day;
            Form f;
            f.text = it.text;
            f.time = it.time;
            f.noTime = !it.time.isValid();
            f.repeatSet = f.timesSet = true;
            f.repeat = it.repeat;
            f.times = it.times;
            f.every = it.every;
            f.desk = it.time.isValid() || it.desk;
            f.chosen = !it.target.empty();
            f.target = it.target;
            m_form = f;
            m_more = false;
            m_failed = false;
            m_picking = false;
            loadForm();
            showEntry(id);
            grabFocus(m_text);
            return;
        }
}

// keep: ушли с правки (другой день, щелчок мимо) — сохраняем; «Отмена» и Esc — нет
void DayFlyout::finishEdit(bool keep)
{
    if (!editing())
        return;
    Plans::Data d;
    const bool save = keep && m_file && canSubmit() && Plans::change(m_editId, build(), m_now, &d);
    m_editId.clear();
    m_form = m_stash;
    m_failed = false;
    m_picking = false;
    loadForm();
    if (save)
        write(d);
}

void DayFlyout::cancelEdit()
{
    finishEdit(false);
}

void DayFlyout::submit()
{
    if (!m_file || !canSubmit())
        return;
    const Plans::Parsed p = build();
    const QRect field(m_text->mapToGlobal(QPoint()), m_text->size()); // до записи: форма может сдвинуться
    Plans::Data d;
    const bool edit = editing();
    if (!(edit ? Plans::change(m_editId, p, m_now, &d) : Plans::add(p, m_now, &d)))
    {
        if (!d.ok)
            setData(d);
        m_failed = true; // набранное остаётся в полях
        sync();
        return;
    }
    const QString id = edit ? m_editId : d.items.isEmpty() ? QString() : d.items.last().id;
    if (edit)
    {
        m_editId.clear();
        m_form = m_stash;
    }
    else
    {
        m_form = Form();
        m_form.times = d.lastTimes;
        m_form.every = d.lastEvery;
        m_more = false;
        s_hasDraft = false;
    }
    m_failed = false;
    loadForm();
    if (!edit)
        emit added(d, p.day, field);
    write(d);
    if (!edit && p.day != m_day) // «завтра …»: показываем, куда попало
    {
        setDay(p.day);
        emit showDay(p.day);
    }
    showEntry(id);
    grabFocus(m_text); // следующее дело — сразу с текста, а не с минут
}

bool DayFlyout::stepBack()
{
    if (m_picking)
    {
        closePicker();
        return true;
    }
    if (editing())
    {
        finishEdit(false);
        return true;
    }
    return false;
}

bool DayFlyout::wantsDrop() const
{
    return !m_picking && !m_form.noTime;
}

// ---------- список дня ----------

// Всё со временем (встречи и напоминания вперемешку), потом заметки
QList<DayFlyout::Entry> DayFlyout::entries() const
{
    QList<Entry> out;
    if (m_hasMeetings)
        for (const CalendarFeed::Meeting& m : CalendarFeed::onDay(m_meetings, m_day))
            out.append({true, m, {}});
    if (m_data.ok)
        for (const Plans::Row& r : Plans::onDay(m_data, m_day))
            out.append({false, {}, r});
    const auto when = [](const Entry& e) { return e.meeting ? e.m.start.time() : e.r.time; };
    std::stable_sort(out.begin(), out.end(), [&when](const Entry& a, const Entry& b) {
        const QTime x = when(a), y = when(b);
        if (x.isValid() != y.isValid())
            return x.isValid();
        return x.isValid() && x < y;
    });
    // Сделанное — вниз (только показ); только что отмеченное ещё стоит на месте
    std::stable_partition(out.begin(), out.end(), [this](const Entry& e) { return e.meeting || !e.r.done || m_hold.contains(keyOf(e)); });
    return out;
}

// ---------- движение списка ----------

QString DayFlyout::keyOf(const Entry& e)
{
    return e.meeting ? QLatin1Char('m') + e.m.id + e.m.start.toString(Qt::ISODate) : QLatin1Char('r') + e.r.id;
}

bool DayFlyout::animated() const { return m_testMotion || (Theme::motion() && isVisible()); }

int DayFlyout::visibleRows(int all) const { return std::min(all, std::max(0, m_data.ok ? m_listRows : m_listRows - 1)); }

qreal DayFlyout::slot(int i, int all) const
{
    return (i - std::clamp(m_scroll, 0, std::max(0, all - visibleRows(all)))) * RowH;
}

qreal DayFlyout::rowY(const QList<Entry>& all, int i, qint64 now) const
{
    const qreal to = slot(i, static_cast<int>(all.size()));
    const auto s = m_slides.constFind(keyOf(all[i]));
    return s == m_slides.cend() ? to : s->from + (to - s->from) * eased(moving(), now - s->at, SlideMs);
}

// Сколько нарисовано галочки и черты (0…1)
void DayFlyout::checkShape(const Entry& e, qint64 now, qreal& tick, qreal& strike) const
{
    const qreal to = !e.meeting && e.r.done ? 1 : 0;
    tick = strike = to;
    const auto m = m_checks.constFind(keyOf(e));
    if (m == m_checks.cend() || m->on != (to > 0)) // файл поменяли со стороны — показываем как есть
        return;
    tick = m->tick + (to - m->tick) * eased(reacting(), now - m->at, TickMs);
    strike = m->strike + (to - m->strike) * eased(moving(), now - m->at - (m->on ? StrikeLag : 0), StrikeMs);
}

void DayFlyout::reorder(const std::function<void()>& change, qint64 at)
{
    struct Was { qreal y, slot; };
    QHash<QString, Was> was;
    const qint64 now = ms();
    const QList<Entry> before = entries();
    for (int i = 0; i < before.size(); ++i)
        was.insert(keyOf(before[i]), {rowY(before, i, now), slot(i, static_cast<int>(before.size()))});
    change();
    if (!animated())
        return stopMotion();
    const QList<Entry> after = entries();
    for (int i = 0; i < after.size(); ++i)
    {
        const auto w = was.constFind(keyOf(after[i]));
        if (w != was.cend() && w->slot != slot(i, static_cast<int>(after.size()))) // у кого место то же, едет как ехал
            m_slides.insert(w.key(), {w->y, at});
    }
    m_anim.start();
    update();
}

// Данные пишутся сразу; движение — только показ
void DayFlyout::toggle(const Entry& e)
{
    const bool done = !e.r.done;
    Plans::Data d;
    if (!m_file || !Plans::setDone(e.r.id, e.r.day, done, &d))
        return;
    const QString key = keyOf(e);
    const qint64 now = ms();
    Mark from;
    checkShape(e, now, from.tick, from.strike); // прерванное продолжается с того же места
    from.on = done;
    from.at = now;
    reorder([&] {
        if (done && animated())
            m_hold.insert(key, now + HoldMs);
        else
            m_hold.remove(key);
        write(d);
    }, now);
    if (animated())
        m_checks.insert(key, from);
}

void DayFlyout::advance()
{
    const qint64 now = ms();
    const QList<QString> waiting = m_hold.keys();
    for (const QString& key : waiting)
        if (const qint64 due = m_hold.value(key); due <= now)
            reorder([this, &key] { m_hold.remove(key); }, due);
    m_slides.removeIf([now](const auto& s) { return now - s.value().at >= SlideMs; });
    m_checks.removeIf([now](const auto& m) { return now - m.value().at >= StrikeLag + StrikeMs; });
    if (m_hold.isEmpty() && m_slides.isEmpty() && m_checks.isEmpty())
        m_anim.stop();
    if (underMouse()) // строки проехали под курсором
        m_hover = hitAt(mapFromGlobal(QCursor::pos()) - innerOrigin());
    update();
}

void DayFlyout::stopMotion()
{
    m_hold.clear();
    m_slides.clear();
    m_checks.clear();
    m_anim.stop();
    update();
}

int DayFlyout::scrollMax() const
{
    return std::max(0, static_cast<int>(entries().size()) - std::max(0, m_data.ok ? m_listRows : m_listRows - 1));
}

DayFlyout::Agenda DayFlyout::agenda() const
{
    const QList<Entry> all = entries();
    const int n = static_cast<int>(all.size()), shown = std::min(n, std::max(0, m_data.ok ? m_listRows : m_listRows - 1));
    Agenda a;
    a.rows = all.mid(std::clamp(m_scroll, 0, std::max(0, n - shown)), shown);
    a.more = n - shown;
    return a;
}

void DayFlyout::resetScroll()
{
    m_scroll = 0;
    if (m_day != m_now.date())
        return;
    const QList<Entry> all = entries();
    const int max = scrollMax();
    while (m_scroll < max)
    {
        const Entry& e = all[m_scroll];
        if (e.meeting ? std::max(e.m.start, e.m.end) > m_now : !e.r.done)
            break;
        ++m_scroll;
    }
    update();
}

void DayFlyout::showEntry(const QString& id)
{
    const QList<Entry> all = entries();
    const int n = static_cast<int>(all.size()), rows = std::max(1, m_data.ok ? m_listRows : m_listRows - 1);
    for (int i = 0; i < n; ++i)
        if (!all[i].meeting && all[i].r.id == id)
            m_scroll = std::clamp(m_scroll, std::max(0, i - rows + 1), i);
    m_scroll = std::clamp(m_scroll, 0, scrollMax());
    update();
}

QRect DayFlyout::rowRect(int i) const
{
    return QRect(0, HeadH + i * RowH, W, RowH);
}

int DayFlyout::textLeft() const
{
    const Agenda a = agenda();
    if (std::none_of(a.rows.cbegin(), a.rows.cend(), [](const Entry& e) { return e.meeting || e.r.time.isValid(); }))
        return BoxW + 9; // времени ни у кого нет — колонку под него не держим
    return QFontMetrics(numFont(12, false)).horizontalAdvance(QStringLiteral("88:88")) + 9 + BoxW + 9;
}

int DayFlyout::textRight(const Entry& e) const
{
    if (e.meeting)
        return e.m.join.isEmpty() ? W : W - QFontMetrics(textFont(12, true)).horizontalAdvance(TXT("Войти")) - 10;
    return W - CrossW - (e.r.repeat != Plans::Repeat::None ? RepeatW : 0);
}

QRect DayFlyout::undoRect() const
{
    const int w = QFontMetrics(textFont(12, true)).horizontalAdvance(TXT("Вернуть")) + 8;
    return QRect(W - w, HeadH + m_listRows * RowH + 2, w, UndoH - 4);
}

DayFlyout::Hit DayFlyout::hitAt(const QPoint& pt) const
{
    if (m_picking)
        return {};
    if (!m_removed.isEmpty() && undoRect().contains(pt))
        return {Part::Undo, -1};
    const QList<Entry> all = entries();
    const int n = static_cast<int>(all.size());
    if (!QRect(0, HeadH, W, visibleRows(n) * RowH).contains(pt))
        return {};
    // По тому месту, где строка сейчас; две внахлёст — чью хотели, не угадываем
    int i = -1;
    const qint64 now = ms();
    for (int k = 0; k < n; ++k)
        if (const qreal y = HeadH + rowY(all, k, now); pt.y() >= y && pt.y() < y + RowH)
        {
            if (i >= 0)
                return {};
            i = k;
        }
    if (i < 0)
        return {};
    const Entry& e = all[i];
    if (e.meeting)
        return e.m.join.isEmpty() ? Hit{} : Hit{Part::Join, i};
    if (pt.x() >= W - CrossW)
        return {Part::Cross, i};
    if (pt.x() >= textLeft() - 3)
        return {Part::Text, i};
    if (pt.x() >= textLeft() - 9 - BoxW - 6)
        return {Part::Check, i};
    return {};
}

void DayFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const Hit hit = hitAt(e->position().toPoint() - innerOrigin());
    if (!(hit == m_hover))
    {
        m_hover = hit;
        hit.part != Part::None ? setCursor(Qt::PointingHandCursor) : unsetCursor();
        update();
    }
}

void DayFlyout::mousePressEvent(QMouseEvent* e)
{
    const Hit hit = hitAt(e->position().toPoint() - innerOrigin());
    const QList<Entry> all = entries();
    m_press = hit.row >= 0 && hit.row < all.size() ? keyOf(all[hit.row]) : QString();
}

void DayFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const Hit hit = hitAt(e->position().toPoint() - innerOrigin());
    const QList<Entry> all = entries();
    const Entry entry = hit.row >= 0 && hit.row < all.size() ? all[hit.row] : Entry{};
    // Пока держали кнопку, под курсор приехала другая строка — не трогаем
    if (const QString was = std::exchange(m_press, {}); !was.isEmpty() && hit.row >= 0 && keyOf(entry) != was)
        return;
    Plans::Data d;
    switch (hit.part)
    {
    case Part::Join: emit join(entry.m); break;
    case Part::Check: toggle(entry); break;
    case Part::Text:
        if (entry.r.id != m_editId)
            startEdit(entry.r.id);
        break;
    case Part::Cross:
    {
        if (entry.r.id == m_editId)
            finishEdit(false);
        QList<Plans::Removed> took;
        if (m_file && Plans::remove(entry.r.id, took, &d) && !took.isEmpty())
        {
            m_removed = took;
            m_undo.start();
            write(d);
        }
        break;
    }
    case Part::Undo:
        if (m_file && Plans::restore(m_removed, &d))
        {
            m_removed.clear();
            m_undo.stop();
            write(d);
        }
        break;
    case Part::None: break;
    }
}

void DayFlyout::leaveEvent(QEvent* e)
{
    m_hover = {};
    unsetCursor();
    update();
    QWidget::leaveEvent(e);
}

// Колесо листает список; над остальным окошком ничего не делает
void DayFlyout::wheelEvent(QWheelEvent* e)
{
    e->accept();
    const int dy = e->angleDelta().y();
    const QPoint pt = e->position().toPoint() - innerOrigin();
    if (dy == 0 || m_picking || !QRect(0, HeadH, W, m_listRows * RowH).contains(pt))
        return;
    const int to = std::clamp(m_scroll + (dy > 0 ? -1 : 1), 0, scrollMax());
    if (to == m_scroll)
        return;
    stopMotion();
    m_scroll = to;
    m_hover = hitAt(pt);
    update();
}

void DayFlyout::keyPressEvent(QKeyEvent* e)
{
    // Ctrl+V на кнопках: ссылка или скопированный файл
    if (e->matches(QKeySequence::Paste) && !m_picking && !m_form.noTime && paste(mimeTarget(QGuiApplication::clipboard()->mimeData())))
        return;
    Flyout::keyPressEvent(e);
}

bool DayFlyout::event(QEvent* e)
{
    // Подсказка: полный текст обрезанной строки и как часто повторяется
    if (e->type() == QEvent::ToolTip)
    {
        auto* he = static_cast<QHelpEvent*>(e);
        const int y = he->pos().y() - innerOrigin().y();
        const Agenda a = agenda();
        QString tip;
        for (int i = 0; i < a.rows.size() && !m_picking; ++i)
        {
            const Entry& r = a.rows[i];
            if (y < rowRect(i).top() || y > rowRect(i).bottom())
                continue;
            const QString text = r.meeting ? r.m.title : r.r.text;
            const bool cut = QFontMetrics(textFont(13)).horizontalAdvance(text) > textRight(r) - textLeft();
            const QString repeat = r.meeting ? QString() : Plans::repeatText(r.r.repeat, r.r.day);
            if (cut || !repeat.isEmpty())
                tip = Qt::convertFromPlainText(repeat.isEmpty() ? text : text + QLatin1Char('\n') + repeat, Qt::WhiteSpaceNormal);
        }
        tip.isEmpty() ? QToolTip::hideText() : QToolTip::showText(he->globalPos(), tip, this);
        return true;
    }
    return Flyout::event(e);
}

// Окошко фокус не берёт (игра не сворачивается). Щёлкнули по полю — человек хочет печатать: только тогда берём
bool DayFlyout::eventFilter(QObject* o, QEvent* e)
{
    const bool time = o == m_hour || o == m_min;
    switch (e->type())
    {
    case QEvent::MouseButtonPress:
        if (auto* field = qobject_cast<QLineEdit*>(o); field && !isActiveWindow())
            grabFocus(field);
        break;
    case QEvent::Wheel:
        if (time)
        {
            if (const int dy = static_cast<QWheelEvent*>(e)->angleDelta().y())
            {
                m_settle.start();
                stepTime(o == m_hour, dy > 0 ? 1 : -1);
            }
            e->accept();
            return true;
        }
        break;
    case QEvent::KeyPress:
    {
        auto* k = static_cast<QKeyEvent*>(e);
        if (time && (k->key() == Qt::Key_Up || k->key() == Qt::Key_Down))
        {
            stepTime(o == m_hour, k->key() == Qt::Key_Up ? 1 : -1);
            static_cast<QLineEdit*>(o)->selectAll();
            return true;
        }
        // Скопированный файл текстом не вставляется — берём путь сами
        if (o == m_what && k->matches(QKeySequence::Paste))
            if (const QMimeData* m = QGuiApplication::clipboard()->mimeData(); m && m->hasUrls() && dropFile(mimeTarget(m)))
                return true;
        if (o == m_appButton && k->matches(QKeySequence::Paste) && paste(mimeTarget(QGuiApplication::clipboard()->mimeData())))
            return true;
        break;
    }
    case QEvent::FocusIn:
        if (time)
            QTimer::singleShot(0, static_cast<QLineEdit*>(o), &QLineEdit::selectAll); // щелчок иначе снял бы выделение
        else if (o == m_what)
            m_what->setText(m_form.target.what);
        break;
    case QEvent::FocusOut:
        if (time && !m_form.noTime && m_form.time.isValid())
        {
            m_hour->setText(QStringLiteral("%1").arg(m_form.time.hour(), 2, 10, QLatin1Char('0')));
            m_min->setText(QStringLiteral("%1").arg(m_form.time.minute(), 2, 10, QLatin1Char('0')));
        }
        else if (o == m_what && PlanOpen::kind(cooked()) == PlanOpen::Kind::File && targetOk())
            m_what->setText(QFileInfo(QDir::fromNativeSeparators(cooked().what)).fileName());
        break;
    case QEvent::DragEnter:
    case QEvent::DragMove:
        if (o == m_what || o == m_appButton)
        {
            auto* drag = static_cast<QDragMoveEvent*>(e);
            if (drag->mimeData()->hasUrls())
            {
                drag->setDropAction(Qt::CopyAction); drag->accept();
                return true;
            }
        }
        break;
    case QEvent::Drop:
        if (o == m_what || o == m_appButton)
        {
            auto* drop = static_cast<QDropEvent*>(e);
            if (drop->mimeData()->hasUrls() && dropFile(mimeTarget(drop->mimeData())))
            {
                drop->setDropAction(Qt::CopyAction); drop->accept();
                return true;
            }
        }
        break;
    default: break;
    }
    return Flyout::eventFilter(o, e);
}

void DayFlyout::hideEvent(QHideEvent* e)
{
    stopMotion();
    finishEdit(true);
    if (m_file)
    {
        s_draft = m_form;
        s_hasDraft = !m_form.text.trimmed().isEmpty() || !m_form.target.empty();
    }
    Flyout::hideEvent(e);
}

// ---------- рисование ----------

void DayFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    if (m_picking)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.translate(innerOrigin());
    const QColor text = Theme::TextColor.color(), meta = Theme::metaText();
    const QDate day = m_day;
    p.setFont(textFont(Theme::Scale::FontTitle, true));
    p.setPen(text);
    p.drawText(QRect(0, 0, W, 22), Qt::AlignLeft | Qt::AlignVCenter,
               capFirst(Lang::locale().toString(day, day.year() == m_now.date().year() ? QStringLiteral("dddd, d MMMM") : QStringLiteral("dddd, d MMMM yyyy"))));
    if (const Agenda a = agenda(); a.more > 0)
    {
        p.setFont(textFont(12));
        p.setPen(meta);
        p.drawText(QRect(0, 0, W, 22), Qt::AlignRight | Qt::AlignVCenter, TXT("Ещё %1").arg(a.more));
    }
    paintList(p);
    p.setPen(QPen(withAlpha(Theme::SubText.color(), 0.25), 1));
    p.drawLine(QPointF(0, m_lineY + 0.5), QPointF(W, m_lineY + 0.5));
    p.setFont(textFont(12));
    p.setPen(meta);
    for (const Label& l : std::as_const(m_labels))
        if (l.wrap && l.rect.height() > 24)
            p.drawText(l.rect, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, l.text);
        else
            p.drawText(l.rect, Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(l.text, Qt::ElideRight, l.rect.width()));
    if (!m_hour->isHidden() && m_dial->isHidden()) // двоеточие между часами и минутами
    {
        p.setFont(numFont(15));
        p.setPen(text);
        p.drawText(QRect(TimeW, m_hour->y() - innerOrigin().y(), ColonW, TimeH), Qt::AlignCenter, QStringLiteral(":"));
    }
}

void DayFlyout::paintList(QPainter& p)
{
    const QColor text = Theme::TextColor.color(), meta = Theme::metaText();
    const Agenda a = agenda();
    const QFont time = numFont(12, false), title = textFont(13), call = textFont(12, true);
    const int left = textLeft(), boxX = left - 9 - BoxW;
    const QList<Entry> rows = entries();
    const qint64 now = ms();
    // Уезжающая вниз строка проходит под остальными: там, где они сейчас, её не рисуем
    const auto sinking = [&](int i) {
        const auto s = m_slides.constFind(keyOf(rows[i]));
        return s != m_slides.cend() && slot(i, static_cast<int>(rows.size())) > s->from;
    };
    const qreal listH = a.rows.size() * RowH;
    QRegion under(QRect(-4, HeadH, W + 8, qRound(listH)));
    for (int i = 0; i < rows.size(); ++i)
        if (m_slides.contains(keyOf(rows[i])) && !sinking(i))
            under -= QRect(-4, qRound(HeadH + rowY(rows, i, now)), W + 8, RowH);
    p.save();
    p.setClipRect(QRectF(-4, HeadH, W + 8, listH));
    for (int i = 0; i < rows.size(); ++i)
    {
        const Entry& e = rows[i];
        const qreal y = rowY(rows, i, now);
        if (y <= -RowH || y >= listH)
            continue;
        p.save();
        if (sinking(i))
            p.setClipRegion(under, Qt::IntersectClip);
        p.translate(0, HeadH + y);
        const QRect r(0, 0, W, RowH);
        const bool edited = !e.meeting && e.r.id == m_editId;
        const bool hot = m_hover.row == i && m_hover.part != Part::None && m_hover.part != Part::Undo;
        if (hot || edited)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(plateColor(1, 0));
            p.drawRoundedRect(QRectF(r).adjusted(-4, 1, 4, -1), rowRadius(), rowRadius());
        }
        const bool faded = e.meeting ? std::max(e.m.start, e.m.end) <= m_now : e.r.done;
        const QTime at = e.meeting ? e.m.start.time() : e.r.time;
        p.setFont(time);
        p.setPen(meta);
        if (at.isValid())
            p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, at.toString(QStringLiteral("HH:mm")));
        if (!e.meeting) // галочка
        {
            const QRectF box(boxX, r.top() + (r.height() - BoxW) / 2.0, BoxW, BoxW);
            p.setPen(QPen(m_hover.part == Part::Check && m_hover.row == i ? text : meta, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(box.adjusted(0.7, 0.7, -0.7, -0.7), 4, 4);
        }
        qreal tick = 0, strike = 0;
        checkShape(e, now, tick, strike);
        if (tick > 0.001) // галочка — штрихом
        {
            const QPointF at0(boxX, r.top() + (r.height() - BoxW) / 2.0);
            const QPointF from = at0 + QPointF(3.6, 7.2), turn = at0 + QPointF(6.0, 9.6), to = at0 + QPointF(10.4, 4.6);
            const qreal one = QLineF(from, turn).length(), two = QLineF(turn, to).length(), done = tick * (one + two);
            QPolygonF line{from, done < one ? from + (turn - from) * (done / one) : turn};
            if (done > one)
                line << turn + (to - turn) * ((done - one) / two);
            QColor ink = m_hover.part == Part::Check && m_hover.row == i ? text : meta;
            if (!e.r.done)
                ink.setAlphaF(static_cast<float>(ink.alphaF() * tick));
            p.setPen(QPen(ink, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(line);
        }
        if (e.meeting && !e.m.join.isEmpty())
        {
            p.setFont(call);
            p.setPen(faded ? meta : text);
            p.drawText(r, Qt::AlignRight | Qt::AlignVCenter, TXT("Войти"));
        }
        const QRect tr(left, r.top(), textRight(e) - left, r.height());
        const QString line = e.meeting ? e.m.title : e.r.text.simplified();
        const QFontMetrics fm(title);
        const QString cut = fm.elidedText(line, Qt::ElideRight, tr.width());
        p.setFont(title);
        p.setPen(faded ? meta : text);
        p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, cut);
        if (strike > 0.001) // черта растёт слева направо
        {
            const qreal base = tr.top() + (tr.height() - fm.height()) / 2 + fm.ascent();
            p.fillRect(QRectF(tr.left(), base - fm.strikeOutPos(), fm.horizontalAdvance(cut) * strike, std::max(1, fm.lineWidth())), p.pen().color());
        }
        if (!e.meeting)
        {
            if (e.r.repeat != Plans::Repeat::None)
                drawRepeat(p, QPointF(W - CrossW - RepeatW / 2.0, r.center().y() + 0.5), meta);
            if (hot)
                drawCross(p, QPointF(W - CrossW / 2.0 + 2, r.center().y() + 0.5), m_hover.part == Part::Cross ? text : meta);
        }
        p.restore();
    }
    p.restore();
    const int n = static_cast<int>(a.rows.size());
    p.setFont(textFont(12));
    p.setPen(meta);
    if (!m_data.ok)
        p.drawText(rowRect(n), Qt::AlignLeft | Qt::AlignVCenter, TXT("Не удалось прочитать дела"));
    else if (n == 0)
        p.drawText(rowRect(0), Qt::AlignLeft | Qt::AlignVCenter, TXT("На этот день ничего нет"));
    // Тонкий бегунок прокрутки в поле окна
    if (const int all = n + a.more; a.more > 0 && n > 0)
    {
        const QRect list(0, rowRect(0).top(), W, n * RowH);
        const qreal h = std::max<qreal>(16, qreal(list.height()) * n / all);
        const qreal at = list.top() + (list.height() - h) * std::clamp(m_scroll, 0, all - n) / (all - n);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, 0.22));
        p.drawRoundedRect(QRectF(W + 5, at, 3, h), 1.5, 1.5);
    }
    if (m_removed.isEmpty())
        return;
    const QRect u = undoRect();
    p.setFont(textFont(12));
    p.setPen(meta);
    p.drawText(QRect(0, u.top(), W, u.height()), Qt::AlignLeft | Qt::AlignVCenter,
               m_removed.first().item.repeat != Plans::Repeat::None ? TXT("Убран весь повтор") : TXT("Убрано"));
    if (m_hover.part == Part::Undo)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(plateColor(1, 0));
        p.drawRoundedRect(u, rowRadius(), rowRadius());
    }
    p.setFont(textFont(12, true));
    p.setPen(text);
    p.drawText(u, Qt::AlignCenter, TXT("Вернуть"));
}

// ---------- самопроверка ----------

QStringList DayFlyout::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("окошко дня: ") + QString::fromUtf8(what);
    };
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return {QStringLiteral("окошко дня: нет временной папки")};
    const QString file = tmp.filePath(QStringLiteral("plans.json"));
    const bool hadDraft = std::exchange(s_hasDraft, false);
    Plans::setTestPath(file);
    const auto app = [](const char* name) { return ::Item{QLatin1String(name), QStringLiteral("demo:") + QLatin1String(name), {}, {}}; };
    const ::Item telegram = app("Telegram"), effects = app("Adobe After Effects");
    setTestApps({effects, app("Google Chrome"), app("Spotify"), telegram}, {effects});

    const QDate d15(2026, 12, 15), d16(2026, 12, 16), d18(2026, 12, 18), d22(2026, 12, 22);
    const QDateTime now(d15, QTime(14, 37));
    const auto make = [&now](const char* line, const QDate& day) {
        Plans::Data d;
        return Plans::add(Plans::parse(QString::fromUtf8(line), day, now), now, &d) ? d.items.last().id : QString();
    };
    const auto item = [](const QString& id) {
        for (const Plans::Item& it : Plans::load().items)
            if (it.id == id)
                return it;
        return Plans::Item{};
    };
    const auto lastItem = [] {
        const Plans::Data d = Plans::load();
        return d.items.isEmpty() ? Plans::Item{} : d.items.last();
    };
    const auto bytes = [&file] {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    const auto key = [](QWidget* w, int code) {
        QKeyEvent e(QEvent::KeyPress, code, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &e);
    };

    // Список дня
    {
        const QString note = make("забрать посылку", d15), draft = make("17:00 отправить черновик", d15);
        for (int i = 0; i < 9; ++i)
            make("дело", d22);
        const QList<CalendarFeed::Meeting> meet{
            {QStringLiteral("x"), QStringLiteral("Созвон"), QDateTime(d15, QTime(15, 30)), QDateTime(d15, QTime(16, 0)), QUrl(QStringLiteral("https://meet.google.com/abc-defg-hij"))}};
        DayFlyout day(TaskbarLook{}, now, true); // время выдуманное, а файл — настоящий временный
        day.setData(Plans::load());
        day.setMeetings(meet);
        const auto click = [&day](const QPoint& inner) {
            const QPointF at = inner + day.innerOrigin();
            QMouseEvent e(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&day, &e);
        };
        const auto wheel = [&day](const QPoint& inner, int dy) {
            const QPointF at = inner + day.innerOrigin();
            QWheelEvent e(at, at, {}, QPoint(0, dy), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(&day, &e);
        };
        const auto rowY = [&day](int i) { return day.rowRect(i).center().y(); };
        const int boxX = day.textLeft() - 9 - BoxW / 2, textX = day.textLeft() + 4, crossX = W - CrossW / 2;

        const QList<Entry> rows = day.agenda().rows;
        check(rows.size() == 3 && rows[0].meeting && rows[1].r.id == draft && rows[2].r.id == note, "порядок: встреча, напоминание, заметка");
        QString joined;
        connect(&day, &DayFlyout::join, &day, [&joined](const CalendarFeed::Meeting& m) { joined = m.id; });
        click(day.rowRect(0).center());
        check(joined == QLatin1String("x"), "щелчок по встрече со ссылкой");
        click(QPoint(boxX, rowY(1)));
        check(item(draft).done && day.agenda().rows.size() == 3 && day.agenda().rows[2].r.id == draft && Plans::load().items.first().id == note,
              "галочка: сделано и ушло вниз, в файле порядок прежний");
        click(QPoint(boxX, rowY(2)));
        check(!item(draft).done && day.agenda().rows[1].r.id == draft, "галочка снимается — строка на своём месте");

        // Отметка с движением: запись сразу, строка стоит 250 мс, потом едет
        day.m_testMotion = true;
        day.m_testNow = 1000;
        click(QPoint(boxX, rowY(1)));
        qreal tick = 0, strike = 0;
        day.checkShape(day.agenda().rows[1], 1080, tick, strike);
        check(item(draft).done && day.agenda().rows[1].r.id == draft && tick > 0.5 && strike < 0.01, "записано сразу, строка ещё на месте, галочка рисуется");
        day.m_testNow = 1250;
        day.advance();
        check(day.agenda().rows[2].r.id == draft && day.rowY(day.agenda().rows, 2, 1250) == RowH && day.rowY(day.agenda().rows, 1, 1250) == 2 * RowH,
              "пора: строки едут с того места, где стояли");
        check(day.hitAt(QPoint(boxX, rowY(1))).row == 2, "щелчок в начале пути попадает в ту строку, что видна");
        day.m_testNow = 1335;
        check(day.hitAt(QPoint(boxX, day.rowRect(1).bottom() - 2)).part == Part::None, "строки внахлёст — щелчок не в чужую");
        day.m_testNow = 1600;
        day.advance();
        check(day.m_slides.isEmpty() && day.m_checks.isEmpty() && day.rowY(day.agenda().rows, 2, 1600) == 2 * RowH, "движение закончилось");
        click(QPoint(boxX, rowY(2)));
        day.m_testNow = 1700;
        const qreal mid = day.rowY(day.agenda().rows, 1, 1700);
        click(QPoint(boxX, HeadH + qRound(mid) + RowH / 2));
        check(item(draft).done && day.m_hold.size() == 1, "отметили в пути — считается та же строка");
        click(QPoint(boxX, HeadH + qRound(mid) + RowH / 2));
        check(!item(draft).done && day.m_hold.isEmpty(), "и сняли, не дожидаясь");
        day.m_testMotion = false;
        day.m_testNow = -1;
        day.stopMotion();
        click(QPoint(crossX, rowY(1)));
        check(item(draft).id.isEmpty() && day.agenda().rows.size() == 2 && !day.m_removed.isEmpty(), "крестик убирает");
        click(day.undoRect().center());
        check(item(draft).id == draft && day.m_removed.isEmpty() && day.agenda().rows.size() == 3, "«Вернуть»");
        day.setDay(d22);
        check(day.agenda().rows.size() == MaxRows && day.agenda().more == 3, "длинный список: «Ещё N»");
        const QString top = day.agenda().rows.value(0).r.id;
        wheel(day.rowRect(1).center(), -120);
        check(day.m_scroll == 1 && day.agenda().rows.value(0).r.id != top, "колесо листает список");
        for (int i = 0; i < 6; ++i)
            wheel(day.rowRect(1).center(), -120);
        check(day.m_scroll == 3, "прокрутка упирается в конец");
        click(QPoint(textX, rowY(0)));
        check(day.editing() && day.m_form.text == QStringLiteral("дело") && day.m_add->text() == TXT("Сохранить") && !day.m_cancel->isHidden(),
              "щелчок по тексту — правка в форме");
        day.cancelEdit();
        check(!day.editing() && day.m_add->text() == TXT("Добавить") && day.m_cancel->isHidden(), "«Отмена»");
    }

    // Новое дело: строка и кнопки
    {
        QFile::remove(file);
        DayFlyout day(TaskbarLook{}, now, true);
        day.setData(Plans::load());
        check(day.m_form.times == 3 && day.m_form.every == 5 && !day.m_add->isEnabled() && day.statusText().isEmpty(), "пустая форма");
        day.type(QStringLiteral("купить хлеб"));
        check(day.statusText() == TXT("Напомнит в этот день, когда сядете за компьютер"), "подсказка дела без времени");
        key(day.m_text, Qt::Key_Return);
        check(lastItem().text == QStringLiteral("купить хлеб") && lastItem().desk && !lastItem().time.isValid() && day.m_form.text.isEmpty(), "добавление по Enter");

        day.type(QStringLiteral("завтра 9:00 позвонить"));
        check(day.statusText() == Plans::hint(Plans::parse(QStringLiteral("завтра 9:00 позвонить"), d15, now), now), "подсказка о разобранном");
        day.submit();
        check(lastItem().day == d16 && lastItem().time == QTime(9, 0) && lastItem().text == QStringLiteral("позвонить") && day.day() == d16,
              "«завтра 9:00» из строки, показан тот день");
        day.setDay(d15);

        day.setTime(QTime(16, 0));
        day.type(QStringLiteral("9:00 эфир"));
        day.submit();
        check(lastItem().time == QTime(16, 0) && lastItem().text == QStringLiteral("эфир"), "время кнопками важнее строки");
        day.setNoTime(true);
        day.type(QStringLiteral("12:00 без"));
        day.submit();
        check(!lastItem().time.isValid() && lastItem().desk && !day.m_form.noTime, "«Без времени» важнее строки");
        day.setRepeat(Plans::Repeat::Daily);
        day.type(QStringLiteral("каждую пятницу полить"));
        day.submit();
        check(lastItem().repeat == Plans::Repeat::Daily && lastItem().day == d15, "повтор кнопкой важнее строки");

        check(day.m_timesChips[0]->isHidden() && day.m_everyChips[0]->isHidden(), "без времени строк «Напомнить» нет");
        day.setTime(QTime(18, 0));
        check(!day.m_timesChips[0]->isHidden() && !day.m_everyChips[0]->isHidden(), "время задано — строки «Напомнить» есть");
        day.setTimes(1);
        check(day.m_everyChips[0]->isHidden() && !day.m_timesChips[0]->isHidden(), "«1 раз» — строки «Каждые» нет");
        day.setTimes(5);
        day.setEvery(10);
        day.type(QStringLiteral("18:00 выгрузить"));
        day.submit();
        check(lastItem().times == 5 && lastItem().every == 10 && Plans::load().lastTimes == 5 && Plans::load().lastEvery == 10, "сколько раз и как часто записаны");
        DayFlyout next(TaskbarLook{}, now, true);
        next.setData(Plans::load());
        check(next.m_form.times == 5 && next.m_form.every == 10, "последний выбор предлагается снова");

        day.setDay(d18);
        check(day.m_repeatChips[2]->text() == TXT("Каждую пт"), "повтор по дню недели выбранного дня");
        day.setTimes(3);
        day.setEvery(5);
        day.setTime(QTime(12, 40));
        check(day.ringText(day.build()) == TXT("%1 и %2").arg(QStringLiteral("12:40, 12:45"), QStringLiteral("12:50")), "подсказка о повторах сигнала");
        day.setDay(d15);
        day.setTime(QTime(9, 0));
        day.type(QStringLiteral("прошло"));
        check(day.statusText() == TXT("Это время уже прошло, сигнала не будет") && day.m_add->isEnabled(), "прошедшее время");
        day.type({});

        day.setTime({});
        day.stepTime(true, 1);
        check(day.m_form.time == QTime(15, 30), "колесо на пустом времени: ближайшие полчаса с запасом");
        day.stepTime(true, 1);
        day.stepTime(false, 1);
        check(day.m_form.time == QTime(16, 35), "колесо: час и пять минут");
        day.setTime({});
        day.m_hour->setText(QStringLiteral("7"));
        day.m_min->setText(QStringLiteral("5"));
        day.timeTyped();
        check(day.m_form.time == QTime(7, 5), "время с клавиатуры");
    }

    // Что открыть
    {
        QFile::remove(file);
        DayFlyout day(TaskbarLook{}, now, true);
        day.setData(Plans::load());
        check(!day.m_appButton->isHidden() && day.m_appChip->isHidden() && !day.paste(QStringLiteral("просто слова")), "программа не выбрана");
        check(day.paste(QStringLiteral("meet.google.com/abc")) && day.m_form.chosen && day.cooked().what == QStringLiteral("https://meet.google.com/abc")
                  && day.m_appChip->text() == QStringLiteral("Google Meet"),
              "вставка ссылки");
        check(day.m_timesChips[0]->isHidden() && day.m_everyChips[0]->isHidden() && !day.m_what->isHidden(), "с «что открыть» повторов сигнала нет");
        day.type(QStringLiteral("созвон"));
        check(!day.m_add->isEnabled() && day.statusText() == TXT("Укажите время, когда открыть"), "открывать без времени нечего");
        day.setTime(QTime(15, 0));
        check(day.m_add->isEnabled(), "со временем можно");
        day.setWhat(QStringLiteral("javascript:alert(1)"));
        check(!day.m_add->isEnabled() && day.whatHint() == TXT("Такой адрес не откроется: нужна ссылка https"), "недопустимый адрес не записывается");
        day.submit();
        check(Plans::load().items.isEmpty(), "«Добавить» недопустимое не пишет");
        day.setWhat(tmp.filePath(QStringLiteral("нет такого.aep")));
        check(!day.m_add->isEnabled() && day.whatHint() == TXT("Такой файл не найден"), "нет файла");
        day.chooseApp(telegram);
        day.setWhat(QStringLiteral("@durov"));
        check(day.m_fileButton->isHidden() && day.whatHint() == TXT("Откроется чат, текст дела будет вписан"), "Telegram: чат");
        day.setNoTime(true);
        check(day.m_what->isHidden() && day.m_appButton->isHidden() && !day.m_deskChips[0]->isHidden() && day.m_form.target.what == QStringLiteral("@durov"),
              "без времени строка «что открыть» скрыта, выбранное цело");
        day.setNoTime(false);
        check(!day.m_what->isHidden() && day.m_form.time == QTime(15, 0), "вернули время");
        day.submit();
        check(lastItem().target.app == telegram.path && lastItem().target.what == QStringLiteral("@durov") && lastItem().time == QTime(15, 0)
                  && Plans::load().lastTimes == 3 && !day.m_form.chosen,
              "дело с чатом записано");

        day.openPicker();
        check(!day.m_picker->isHidden() && day.m_add->isHidden() && day.m_picker->currentName() == telegram.name, "выбор программы: сначала недавние");
        check(day.m_picker->names().value(0) == TXT("Недавние") && day.m_picker->names().value(2) == effects.name
                  && day.m_picker->names().value(3) == TXT("Все программы"),
              "недавние: из дел, потом прочие");
        day.m_picker->search->setText(QStringLiteral("spo"));
        key(day.m_picker->search, Qt::Key_Return);
        check(day.m_picker->isHidden() && day.m_form.target.name == QStringLiteral("Spotify") && day.whatHint() == TXT("Просто запустится программа"),
              "поиск и Enter");
        day.openPicker();
        day.m_picker->search->setText(QStringLiteral("youtube.com"));
        day.m_picker->choose();
        check(day.m_form.target.app.isEmpty() && day.cooked().what == QStringLiteral("https://youtube.com"), "ссылка в поиске");
        Scenes::setTestScenes({Scenes::makeItem(QStringLiteral("Утро"), {Scenes::fromItem(::Item{QStringLiteral("Calc"), QStringLiteral("C:/Apps/calc.exe"), {}, {}})})}, true);
        day.openPicker();
        check(day.m_picker->names().value(0) == TXT("Сцены") && day.m_picker->currentName() == QStringLiteral("Утро"), "сцены — первыми");
        day.m_picker->choose();
        check(PlanOpen::kind(day.cooked()) == PlanOpen::Kind::Scene && day.m_what->isHidden() && day.m_appChip->text() == QStringLiteral("Утро") && day.targetOk(), "выбрана сцена");
        Scenes::setTestScenes({}, true);
        day.openPicker();
        check(day.stepBack() && day.m_picker->isHidden() && !day.stepBack(), "Esc закрывает выбор программы");
        day.clearTarget();
        check(day.m_form.target.empty() && !day.m_appButton->isHidden(), "крестик у программы");
    }

    // Правка
    {
        QFile::remove(file);
        Plans::Parsed p = Plans::parse(QStringLiteral("x"), d15, now);
        p.text = QStringLiteral("в 9 утра созвон");
        p.time = QTime(15, 0);
        p.times = 5;
        p.every = 7;
        p.target = {telegram.path, telegram.name, QStringLiteral("@durov")};
        Plans::Data d;
        Plans::add(p, now, &d);
        const QString id = d.items.isEmpty() ? QString() : d.items.last().id;
        Plans::Parsed plain = Plans::parse(QStringLiteral("заметка"), d15, now);
        plain.desk = false;
        Plans::add(plain, now, &d);
        const QString note = d.items.isEmpty() ? QString() : d.items.last().id;

        DayFlyout day(TaskbarLook{}, now, true);
        day.setData(Plans::load());
        day.type(QStringLiteral("черновик"));
        const QByteArray before = bytes();
        day.startEdit(id);
        check(day.editing() && day.m_form.text == p.text && day.m_form.time == p.time && day.m_form.target == p.target, "правка: поля из дела");
        day.submit();
        check(!day.editing() && bytes() == before && day.m_form.text == QStringLiteral("черновик"), "правка без изменений файл не пишет, черновик вернулся");
        day.startEdit(note);
        day.submit();
        check(bytes() == before, "правка заметки без напоминания её не включает");
        day.startEdit(id);
        day.type(QStringLiteral("не то"));
        check(day.stepBack() && !day.editing() && bytes() == before, "Esc отменяет правку");
        day.startEdit(id);
        day.type(QStringLiteral("в 9 утра созвон с Сашей"));
        day.submit();
        const Plans::Item got = item(id);
        check(got.text == QStringLiteral("в 9 утра созвон с Сашей") && got.time == p.time && got.times == 5 && got.every == 7 && got.target == p.target,
              "правка не теряет сколько раз, промежуток и что открыть; название не разбирается");
        day.startEdit(id);
        day.type(QStringLiteral("по пути"));
        day.setDay(d16);
        check(!day.editing() && item(id).text == QStringLiteral("по пути") && day.m_form.text == QStringLiteral("черновик"),
              "другой день: правка сохранена, черновик цел");

        QFile f(file);
        check(f.open(QIODevice::WriteOnly) && f.write("{") == 1, "порча файла");
        f.close();
        day.setData(Plans::load());
        check(!day.m_text->isEnabled() && !day.m_add->isEnabled() && day.m_form.text == QStringLiteral("черновик"), "нечитаемый файл: ввод выключен");
        day.submit();
        check(bytes() == "{", "нечитаемый файл не переписывается");
    }

    // Низкий экран: список сжимается, форма видна целиком
    {
        QFile::remove(file);
        for (int i = 0; i < 9; ++i)
            make("дело", d22);
        DayFlyout day(TaskbarLook{}, now, true);
        day.setData(Plans::load());
        day.setDay(d22);
        const auto fits = [&day](int room) {
            day.setRoom(room);
            const QRect inner(day.innerOrigin(), day.islandRect().size() - QSize(2 * Pad, 2 * Pad));
            for (const QWidget* w : day.findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
                if (!w->isHidden() && !inner.contains(w->geometry()))
                    return false;
            return day.islandRect().height() <= room && !day.agenda().rows.isEmpty() && !day.m_add->isHidden();
        };
        day.setTime(QTime(9, 0)); // со временем форма самая высокая
        const int tall = (day.setRoom(0), day.height());
        check(fits(680) && day.height() < tall, "680 px: всё помещается, список короче");
        check(fits(600), "600 px: тесные отступы");
        day.setRepeat(Plans::Repeat::Monthly);
        check(fits(680), "680 px со вторым рядом повторов");
        day.chooseApp(effects);
        check(fits(680), "680 px с выбранной программой");
        day.clearTarget();
        day.setTime(QTime(9, 0));
        day.m_more = true;
        day.m_removed = {Plans::Removed{}};
        const auto dialD = [&day] { return day.m_dial->isHidden() ? 0 : day.m_dial->width(); };
        check(fits(DialRoom) && dialD() == DialD, "самая длинная форма с большим кругом помещается");
        const int cx = day.m_dial->geometry().center().x() - day.innerOrigin().x();
        check(std::abs(cx - W / 2) <= 1, "круг по центру");
        check(fits(DialRoom - 1) && fits(DialSmallRoom) && dialD() == DialSmallD, "ниже — круг меньше");
        check(fits(DialSmallRoom - 1) && dialD() == 0 && !day.m_hour->isHidden(), "ещё ниже — поля вместо круга");
        day.m_removed.clear();
        day.openPicker();
        day.setRoom(680);
        check(day.islandRect().height() <= 680, "680 px: выбор программы");
    }

    setTestApps({});
    Plans::setTestPath({});
    s_hasDraft = hadDraft;
    return bad;
}
