#include "TimerFlyout.h"
#include "Glyphs.h"
#include "Lang.h"
#include "Theme.h"
#include "TimeDial.h"

#include <QCursor>
#include <QDateTime>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
constexpr int Chips[] = {5, 10, 25, 45};
}

TimerFlyout::TimerFlyout(const TaskbarLook& look, const std::function<QColor(int)>& color)
    : Flyout(look, QStringLiteral("timer")), m_color(color)
{
    setMouseTracking(true);
    m_name = new QLineEdit(this);
    m_name->setPlaceholderText(TXT("Название или «10 рендер»"));
    m_name->setMaxLength(60);
    m_name->setFont(textFont(Theme::Scale::FontBody));
    const auto css = [](const QColor& c) { return c.name(QColor::HexArgb); };
    m_name->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid transparent; border-radius: %3px; padding: 0 9px;"
                                         " selection-background-color: %5; selection-color: %6; }"
                                         "QLineEdit:focus { border-color: %4; }")
                              .arg(css(plateColor(0.6, 0)), css(Theme::TextColor.color())).arg(qRound(rowRadius())).arg(css(Theme::metaText()), css(Theme::TextColor.color()), css(Theme::Light ? QColor(Qt::white) : QColor(0x14, 0x15, 0x18))));
    m_name->installEventFilter(this);
    m_dial = new TimeDial(this, TimeDial::Kind::Timer);
    connect(m_dial, &TimeDial::edited, this, [this] {
        syncDial();
        update();
    });
    connect(m_dial, &TimeDial::focusAsked, this, [this] { isActiveWindow() ? m_dial->setFocus(Qt::MouseFocusReason) : takeFocus(m_dial); });
    connect(m_dial, &TimeDial::entered, this, &TimerFlyout::start);
    connect(m_name, &QLineEdit::returnPressed, this, [this] {
        // «10 рендер» — сразу и время, и название; без числа — время с циферблата
        const TimerFile::Parsed t = TimerFile::parseText(m_name->text(), false);
        if (t.ms > 0)
        {
            m_name->clear();
            launch(t.name, t.ms);
        }
        else
            start();
    });
    m_rename = new QLineEdit(this);
    m_rename->setObjectName(QStringLiteral("rename"));
    m_rename->setPlaceholderText(TXT("Название"));
    m_rename->setMaxLength(40);
    m_rename->setFont(m_name->font());
    m_rename->setStyleSheet(m_name->styleSheet());
    m_rename->hide();
    m_rename->installEventFilter(this);
    connect(m_rename, &QLineEdit::editingFinished, this, &TimerFlyout::commitName);
    connect(m_rename, &QLineEdit::returnPressed, this, [this] { tune({}, false); });
    connect(&m_tick, &QTimer::timeout, this, [this] {
        syncDial();
        update();
    });
    m_tick.start(250);
    rebuild();
}

qint64 TimerFlyout::now() const { return m_prevNow > 0 ? m_prevNow : QDateTime::currentMSecsSinceEpoch(); }

void TimerFlyout::setData(const QList<TimerFile::Run>& runs, const QList<TimerFile::Recent>& recent)
{
    m_runs = runs;
    if (recent != m_recent) // запустили новый: «Вернуть» стёрло бы его
        m_removed.clear();
    m_recent = recent;
    if (tuned() < 0) // закончился или убрали, пока правили
        m_tuneKey.clear();
    rebuild();
}

int TimerFlyout::tuned() const
{
    for (int i = 0; i < rows() && !m_tuneKey.isEmpty(); ++i)
        if (m_runs[i].key == m_tuneKey && !m_runs[i].over())
            return i;
    return -1;
}

void TimerFlyout::tune(const QString& key, bool focus)
{
    commitName();
    m_tuneKey = key;
    const int i = tuned();
    if (i < 0)
        m_tuneKey.clear();
    else
        m_rename->setText(m_runs[i].name);
    rebuild();
    if (i >= 0 && focus)
    {
        takeFocus(m_rename);
        m_rename->selectAll();
    }
}

void TimerFlyout::commitName()
{
    const int i = tuned();
    if (i < 0 || m_rename->text().simplified() == m_runs[i].name)
        return;
    m_runs[i].name = m_rename->text().simplified();
    emit renamed(m_tuneKey, m_runs[i].name);
}

void TimerFlyout::hideEvent(QHideEvent* e)
{
    if (!(GetAsyncKeyState(VK_ESCAPE) & 0x8000)) // закрыли щелчком мимо — название сохраняем, Esc — нет
        commitName();
    m_tuneKey.clear();
    Flyout::hideEvent(e);
}

void TimerFlyout::rebuild()
{
    m_btns.clear();
    const QPoint o = innerOrigin();
    m_name->setGeometry(QRect(o, QSize(InnerW, EditH)));
    int y = EditH + 8;
    constexpr int G = 6, W = (InnerW - 4 * G) / 5;
    for (int i = 0; i < 5; ++i)
        m_btns.append({QRect(o.x() + i * (W + G), o.y() + y, i < 4 ? W : InnerW - 4 * (W + G), ChipH), i < 4 ? Chip : Clear, i < 4 ? i : 0});
    y += ChipH + 8;
    m_dial->setGeometry(QRect(o.x() + (InnerW - DialD) / 2, o.y() + y, DialD, DialD));
    y += DialD + 6;
    constexpr int DotW = 30;
    for (int c = 0; c < TimerFile::Colors; ++c)
        m_btns.append({QRect(o.x() + (InnerW - DotW * TimerFile::Colors) / 2 + c * DotW, o.y() + y, DotW, 28), NewDot, c});
    y += 28 + 6;
    m_btns.append({QRect(o.x(), o.y() + y, 44, ChipH), Minus, 0});
    m_btns.append({QRect(o.x() + 44 + G, o.y() + y, InnerW - 2 * (44 + G), ChipH), Go, 0});
    m_btns.append({QRect(o.x() + InnerW - 44, o.y() + y, 44, ChipH), Plus, 0});
    y += ChipH;
    syncDial();
    if (rows() > 0)
        y += 8;
    m_rowsTop = y;
    const int tn = tuned();
    for (int i = 0; i < rows(); ++i, y += RowH + (i - 1 == tn && tn >= 0 ? TuneH : 0))
    {
        const int top = o.y() + y + 6, right = o.x() + InnerW;
        if (m_runs[i].over())
        {
            m_btns.append({QRect(right - 140, top, 68, 32), Again, i});
            m_btns.append({QRect(right - 68, top, 68, 32), Done, i});
        }
        else
        {
            m_btns.append({QRect(right - 68, top, 32, 32), Toggle, i});
            m_btns.append({QRect(right - 32, top, 32, 32), Cross, i});
            if (i == tn)
            {
                m_rename->setGeometry(QRect(o.x() + 10, o.y() + y, InnerW - 86, 27));
                const int ty = o.y() + y + RowH + 2;
                for (int c = 0; c < TimerFile::Colors; ++c)
                    m_btns.append({QRect(o.x() + 10 + c * 25, ty, 25, 28), Dot, c});
                m_btns.append({QRect(right - 134, ty, 65, 28), Shift, -5});
                m_btns.append({QRect(right - 65, ty, 65, 28), Shift, 5});
            }
            else if (m_runs[i].key.startsWith(QLatin1Char('#'))) // таймер самого виджета правят в виджете
                m_btns.append({QRect(o.x() + 8, o.y() + y + 1, InnerW - 84, RowH - 2), Row, i});
        }
    }
    m_rename->setVisible(tn >= 0);
    const int limit = m_room > 0 ? m_room - 2 * Pad : 100000;
    m_recentShown = qBound(0, (limit - y - 26) / RecentH, static_cast<int>(m_recent.size()));
    if (m_recentShown > 0 || !m_removed.isEmpty())
    {
        int right = o.x() + InnerW + 4;
        const auto head = [&](What what, const QString& text) {
            const int w = QFontMetrics(textFont(Theme::Scale::FontSmall)).horizontalAdvance(text) + 18;
            m_btns.append({QRect(right - w, o.y() + y, w, 25), what, 0});
            right -= w + 2;
        };
        if (m_recent.size() > 1)
            head(RecentAll, TXT("Убрать все"));
        if (!m_removed.isEmpty())
            head(RecentBack, TXT("Вернуть"));
        y += 26;
    }
    m_recentTop = y;
    for (int i = 0; i < m_recentShown; ++i, y += RecentH)
    {
        m_btns.append({QRect(o.x() - 4, o.y() + y, InnerW + 8 - 36, RecentH), RecentRow, i});
        m_btns.append({QRect(o.x() + InnerW + 4 - 34, o.y() + y, 34, RecentH), RecentCross, i});
    }
    setInnerSize(QSize(InnerW, y));
    update();
}

TimerFlyout::Btn TimerFlyout::at(const QPoint& pos) const
{
    for (const Btn& b : m_btns)
        if (b.r.contains(pos))
            return b;
    return {};
}

void TimerFlyout::keepRecent(const QList<TimerFile::Recent>& list)
{
    m_recent = list;
    rebuild();
    m_hover = at(mapFromGlobal(QCursor::pos())); // строки сдвинулись под курсором
    setCursor(m_hover.what == None ? Qt::ArrowCursor : Qt::PointingHandCursor);
    emit recentChanged(list);
}

void TimerFlyout::setRoom(int room)
{
    m_room = room;
    rebuild();
}

void TimerFlyout::start()
{
    const int sec = m_dial->value();
    if (sec <= 0)
        return;
    const QString name = m_name->text();
    m_name->clear();
    m_dial->setPart(TimeDial::Part::Minutes);
    setTime(0); // следующий таймер — снова с нуля
    launch(name, sec * 1000LL);
}

// Таймер идёт сразу, полёт — только показ
void TimerFlyout::launch(const QString& name, qint64 ms)
{
    const int inset = qRound(m_dial->width() * 4 / 232.0); // по внешний край кольца
    const QRect ring(m_dial->mapToGlobal(QPoint(inset, inset)), m_dial->size() - QSize(2 * inset, 2 * inset)); // до сигнала: окошко подрастёт вверх
    const QColor color = m_color(newColor());
    m_dial->vanish();
    emit started(name, ms, std::exchange(m_newColor, -1));
    emit launched(ring, color);
}

void TimerFlyout::step(int dir)
{
    const int t = m_dial->value();
    if (m_dial->part() == TimeDial::Part::Hours)
        m_dial->nudge(m_dial->part(), dir);
    else if (m_dial->part() == TimeDial::Part::Seconds)
        setTime((dir > 0 ? t / 5 + 1 : (t + 4) / 5 - 1) * 5);
    else
    {
        // До 10 минут — по одной, до часа — по пять, дальше — по четверть часа. От 21:40 вверх — 25, вниз — 20
        const int m = dir > 0 ? t / 60 : (t + 59) / 60 - 1, by = m < 10 ? 1 : m < 60 ? 5 : 15;
        setTime(m < 0 ? 0 : (m / by + (dir > 0 ? 1 : 0)) * by * 60);
    }
}

void TimerFlyout::setTime(int sec)
{
    m_dial->setValue(qBound(0, sec, TimeDial::DaySec));
    syncDial();
    update();
}

int TimerFlyout::newColor() const
{
    if (m_newColor >= 0)
        return m_newColor;
    QJsonArray list;
    for (const TimerFile::Run& r : m_runs)
        if (r.key.startsWith(QLatin1Char('#')) && !r.over())
            list.append(QJsonObject{{QLatin1String("color"), r.color}});
    return TimerFile::freeColor(list);
}

void TimerFlyout::syncDial()
{
    const int sec = m_dial->value();
    m_dial->setFill(m_color(newColor()));
    m_dial->setSub(sec > 0 ? TXT("до %1").arg(Lang::locale().toString(QDateTime::fromMSecsSinceEpoch(now() + sec * 1000LL).time(), QStringLiteral("HH:mm"))) : QString());
}

void TimerFlyout::run(const Btn& b)
{
    switch (b.what)
    {
    case Chip: setTime(m_dial->value() + Chips[b.i] * 60); break;
    case Clear:
        m_dial->setPart(TimeDial::Part::Minutes);
        setTime(0);
        break;
    case Minus: step(-1); break;
    case Plus: step(1); break;
    case Go: start(); break;
    case Toggle: emit acted(m_runs[b.i], m_runs[b.i].paused() ? TimerFile::Act::Resume : TimerFile::Act::Pause); break;
    case Cross: emit acted(m_runs[b.i], TimerFile::Act::Reset); break;
    case Again: emit again(m_runs[b.i]); break;
    case Done: emit dismissed(m_runs[b.i]); break;
    case RecentRow: emit started(m_recent[b.i].name, m_recent[b.i].ms, -1); break;
    case RecentCross:
    case RecentAll:
    {
        QList<TimerFile::Recent> list = m_recent;
        if (m_removed.isEmpty())
            m_removed = list;
        if (b.what == RecentAll)
            list.clear();
        else
            list.removeAt(b.i);
        keepRecent(list);
        break;
    }
    case RecentBack: keepRecent(std::exchange(m_removed, {})); break;
    case NewDot:
        m_newColor = b.i;
        syncDial();
        update();
        break;
    case Row: tune(m_runs[b.i].key, true); break;
    case Dot:
        if (const int i = tuned(); i >= 0 && m_runs[i].color != b.i)
            emit recolored(m_tuneKey, b.i);
        break;
    case Shift:
        if (tuned() >= 0)
            emit shifted(m_tuneKey, b.i * 60000LL);
        break;
    case None: break;
    }
}

void TimerFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor fg = Theme::TextColor.color(), sub = Theme::metaText(), fill = Theme::controlFill();
    const QFont body = textFont(Theme::Scale::FontBody), small = textFont(Theme::Scale::FontSmall), num = numFont(Theme::Scale::FontSmall, false);
    const QPoint o = innerOrigin();
    const int tn = tuned();
    for (int i = 0; i < rows(); ++i)
    {
        const TimerFile::Run& r = m_runs[i];
        const QRect row(o.x(), o.y() + rowTop(i), InnerW, RowH);
        const bool canTune = i != tn && !r.over() && r.key.startsWith(QLatin1Char('#')), hotRow = canTune && m_hover.what == Row && m_hover.i == i;
        if (hotRow)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(plateColor(1, m_press == m_hover ? 1 : 0));
            p.drawRoundedRect(QRect(row.left() + 8, row.top() + 1, InnerW - 84, RowH - 2), rowRadius(), rowRadius());
        }
        const QRectF mark(row.left() + 2, row.center().y() - 13, 2, 27);
        p.fillRect(mark, plateColor(1, 0));
        const qreal done = r.over() ? 1 : r.done(now());
        p.fillRect(mark.adjusted(0, mark.height() * (1 - done), 0, 0), m_color(r.color));
        const QRect t(row.left() + 14, row.top(), row.width() - 14 - (r.over() ? 148 : canTune ? 104 : 76), row.height());
        p.setFont(body);
        p.setPen(fg);
        if (i != tn)
            p.drawText(QRect(t.left(), t.top() + 4, t.width(), 19), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(body).elidedText(r.name.isEmpty() ? TXT("Таймер") : r.name, Qt::ElideRight, t.width()));
        if (canTune)
            Glyphs::draw(p, Glyphs::Kind::Pencil, QRectF(row.right() - 97, row.center().y() - 6, 13, 13), hotRow ? fg : sub, Qt::transparent);
        p.setFont(num);
        p.setPen(sub);
        p.drawText(QRect(t.left(), t.top() + (i == tn ? 27 : 22), t.width(), 17), Qt::AlignLeft | Qt::AlignVCenter,
                   r.over() ? TXT("Время вышло") : (r.paused() ? TXT("на паузе %1") : TXT("осталось %1")).arg(TimerFile::left(r.remaining(now()))));
    }
    if (m_recentShown > 0 || !m_removed.isEmpty())
    {
        p.setFont(small);
        p.setPen(sub);
        p.drawText(QRect(o.x(), o.y() + m_recentTop - 22, InnerW, 18), Qt::AlignLeft | Qt::AlignVCenter, TXT("Недавние"));
    }
    for (const Btn& b : std::as_const(m_btns))
    {
        const bool hot = b == m_hover, down = hot && b == m_press;
        if (b.what == Row) // нарисована вместе со строкой
            continue;
        const bool few = b.what == Shift && b.i < 0 && tn >= 0 && m_runs[tn].remaining(now()) + b.i * 60000LL < 1000;
        p.setOpacity(((b.what == Go || b.what == Clear) && m_dial->value() <= 0) || few ? 0.4 : 1);
        const bool solid = b.what == Go || b.what == Done;
        const bool quiet = b.what == Toggle || b.what == Cross || b.what == RecentRow || b.what == Dot || b.what == NewDot || b.what == Clear
            || b.what == RecentCross || b.what == RecentAll || b.what == RecentBack; // подложка только под курсором
        if (!quiet || (hot && !(b.what == Clear && m_dial->value() <= 0)))
        {
            p.setPen(Qt::NoPen);
            QColor c = solid ? fill : plateColor(quiet ? 1 : hot ? 1 : 0.6, down ? 1 : 0);
            if (solid && hot)
                c.setAlphaF(static_cast<float>(c.alphaF() * (down ? 0.8 : 0.9)));
            p.setBrush(c);
            p.drawRoundedRect(b.r, rowRadius(), rowRadius());
        }
        const QColor ink = solid ? Theme::onFill(fill) : quiet && !hot ? sub : fg;
        const QPointF c = QRectF(b.r).center();
        QString text;
        switch (b.what)
        {
        case Chip: text = QStringLiteral("+%1").arg(Chips[b.i]); break;
        case Clear: text = TXT("Сброс"); break;
        case Go: text = TXT("Запустить"); break;
        case RecentAll: text = TXT("Убрать все"); break;
        case RecentBack: text = TXT("Вернуть"); break;
        case Shift: text = b.i < 0 ? TXT("−5 мин") : TXT("+5 мин"); break;
        case Dot:
        case NewDot:
            p.setPen(Qt::NoPen);
            p.setBrush(m_color(b.i));
            p.drawEllipse(c, 6, 6);
            if (b.what == NewDot ? newColor() == b.i : tn >= 0 && m_runs[tn].color == b.i)
            {
                p.setPen(QPen(fg, 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(c, 9, 9);
            }
            break;
        case Again: text = TXT("+5 мин"); break;
        case Done: text = TXT("Готово"); break;
        case Minus:
        case Plus:
            p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(c - QPointF(5, 0), c + QPointF(5, 0));
            if (b.what == Plus)
                p.drawLine(c - QPointF(0, 5), c + QPointF(0, 5));
            break;
        case Cross:
        case RecentCross:
            p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(c + QPointF(-4, -4), c + QPointF(4, 4));
            p.drawLine(c + QPointF(-4, 4), c + QPointF(4, -4));
            break;
        case Toggle:
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            if (m_runs[b.i].paused())
                p.drawPolygon(QPolygonF{c + QPointF(-3.5, -5.5), c + QPointF(5.5, 0), c + QPointF(-3.5, 5.5)});
            else
            {
                p.drawRoundedRect(QRectF(c.x() - 4.5, c.y() - 5.5, 3, 11), 1, 1);
                p.drawRoundedRect(QRectF(c.x() + 1.5, c.y() - 5.5, 3, 11), 1, 1);
            }
            break;
        case RecentRow:
        {
            const TimerFile::Recent& r = m_recent[b.i];
            const QString min = r.ms % 60000 ? TimerFile::left(r.ms) : TXT("%1 мин").arg(r.ms / 60000);
            const int mw = QFontMetrics(num).horizontalAdvance(min);
            p.setPen(Qt::NoPen);
            p.setBrush(hot ? fg : sub);
            const QPointF at(b.r.left() + 14, c.y()); // щелчок сразу запускает
            p.drawPolygon(QPolygonF{at + QPointF(-3, -4.5), at + QPointF(4.5, 0), at + QPointF(-3, 4.5)});
            p.setFont(num);
            p.setPen(sub);
            p.drawText(b.r.adjusted(0, 0, -10, 0), Qt::AlignRight | Qt::AlignVCenter, min);
            p.setFont(body);
            p.setPen(fg);
            const QRect t = b.r.adjusted(28, 0, -mw - 22, 0);
            p.drawText(t, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(body).elidedText(r.name.isEmpty() ? TXT("Таймер") : r.name, Qt::ElideRight, t.width()));
            break;
        }
        case Row:
        case None: break;
        }
        if (!text.isEmpty())
        {
            p.setFont(b.what == Chip ? numFont(Theme::Scale::FontBody, false) : b.what == Again || b.what == Done || b.what == Shift || b.what == RecentAll || b.what == RecentBack ? small : body);
            p.setPen(ink);
            p.drawText(b.r, Qt::AlignCenter, text);
        }
    }
}

QImage TimerFlyout::snapshot(qint64 now, int sec)
{
    m_prevNow = now;
    setTime(sec);
    rebuild();
    ensurePolished();
    QImage img(size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}

void TimerFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const Btn b = at(e->position().toPoint());
    if (b == m_hover)
        return;
    m_hover = b;
    setCursor(b.what == None ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}

void TimerFlyout::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
        m_press = m_hover = at(e->position().toPoint());
    update();
}

void TimerFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    const Btn was = std::exchange(m_press, {}), b = at(e->position().toPoint());
    update();
    if (e->button() == Qt::LeftButton && was.what != None && was == b)
        run(b);
}

void TimerFlyout::wheelEvent(QWheelEvent* e)
{
    if (const int n = m_dial->notches(e)) // колесо в любом месте окошка крутит выбранную часть
        m_dial->nudge(m_dial->part(), n);
    e->accept();
}

void TimerFlyout::leaveEvent(QEvent*)
{
    m_hover = {};
    update();
}

// Окошко фокус не берёт (игра не сворачивается). Щёлкнули по полю — человек хочет печатать: только тогда берём
bool TimerFlyout::eventFilter(QObject* o, QEvent* e)
{
    if ((o == m_name || o == m_rename) && e->type() == QEvent::MouseButtonPress && !isActiveWindow())
        takeFocus(static_cast<QWidget*>(o));
    if (o == m_rename && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape)
    {
        m_tuneKey.clear(); // окошко закроет опрос Esc в Flyout, прежнее название остаётся
        rebuild();
        return true;
    }
    return Flyout::eventFilter(o, e);
}

void TimerFlyout::takeFocus(QWidget* w)
{
    const HWND h = reinterpret_cast<HWND>(winId());
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~WS_EX_NOACTIVATE);
    SetForegroundWindow(h);
    SetFocus(h);
    w->setFocus(Qt::MouseFocusReason);
}
