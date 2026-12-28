#include "NotesFlyout.h"
#include "Lang.h"
#include "Theme.h"

#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QToolTip>
#include <QWheelEvent>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

NotesFlyout::NotesFlyout(const TaskbarLook& look, bool demo)
    : Flyout(look, QStringLiteral("notes")), m_demo(demo)
{
    setMouseTracking(true);
    setAttribute(Qt::WA_AlwaysShowToolTips); // окошко обычно не активно
    const auto css = [](const QColor& c) { return c.name(QColor::HexArgb); };
    const QString box = QStringLiteral("background: %1; color: %2; border: 1px solid transparent; border-radius: %3px;"
                                       " selection-background-color: %2; selection-color: %4;")
                            .arg(css(plateColor(0.6, 0)), css(Theme::TextColor.color())).arg(qRound(rowRadius()))
                            .arg(css(Theme::Light ? QColor(Qt::white) : QColor(0x14, 0x15, 0x18)));
    const QString line = QStringLiteral("QLineEdit { %1 padding: 0 9px; } QLineEdit:focus { border-color: %2; }").arg(box, css(Theme::metaText()));
    m_new = new QLineEdit(this);
    m_new->setPlaceholderText(TXT("Новое дело"));
    m_new->setFont(textFont(Theme::Scale::FontBody));
    m_new->setStyleSheet(line);
    m_new->installEventFilter(this);
    connect(m_new, &QLineEdit::returnPressed, this, &NotesFlyout::addNew);
    m_edit = new QLineEdit(this);
    m_edit->setFont(m_new->font());
    m_edit->setStyleSheet(line);
    m_edit->hide();
    m_edit->installEventFilter(this);
    connect(m_edit, &QLineEdit::editingFinished, this, [this] { finishEdit(true); });
    m_note = new QPlainTextEdit(this);
    m_note->setPlaceholderText(TXT("Быстрая заметка…"));
    m_note->setFrameShape(QFrame::NoFrame);
    m_note->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_note->setFont(m_new->font());
    m_note->setStyleSheet(QStringLiteral("QPlainTextEdit { %1 padding: 4px 5px; } QPlainTextEdit:focus { border-color: %2; }"
                                         "QScrollBar:vertical { width: 6px; background: transparent; }"
                                         "QScrollBar::handle:vertical { background: %3; border-radius: 3px; min-height: 20px; }"
                                         "QScrollBar::add-line, QScrollBar::sub-line { height: 0; }"
                                         "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }")
                              .arg(box, css(Theme::metaText()), css(Theme::controlFill())));
    m_note->installEventFilter(this);
    m_note->viewport()->installEventFilter(this);
    m_field.bind(m_note);

    m_save.setSingleShot(true);
    m_save.setInterval(500);
    connect(&m_save, &QTimer::timeout, this, &NotesFlyout::saveNote);
    connect(m_note, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_demo)
            m_save.start();
    });
    m_undo.setSingleShot(true);
    m_undo.setInterval(10000);
    connect(&m_undo, &QTimer::timeout, this, [this] {
        m_removed.clear();
        rebuild();
    });

    m_tab = s_tab;
    if (!m_demo)
    {
        m_new->setText(s_draft);
        connect(new Notes::Watcher(this), &Notes::Watcher::changed, this, &NotesFlyout::reload);
        reload();
    }
    else
        rebuild();
}

NotesFlyout::~NotesFlyout()
{
    saveNote(); // панель выходит, а окошко ещё открыто
}

void NotesFlyout::reload() { refresh(Notes::load()); }

void NotesFlyout::refresh(const Notes::Data& d)
{
    if (d.ok)
    {
        m_data = d;
        if (!m_demo)
            m_field.apply(d.note); // набранное и не записанное остаётся
    }
    else
        m_data.ok = false;
    m_note->setReadOnly(!d.ok);
    rebuild();
}

int NotesFlyout::textRight(int) const { return innerOrigin().x() + InnerW - 30; }

void NotesFlyout::rebuild()
{
    m_btns.clear();
    const QPoint o = innerOrigin();
    for (int i = 0; i < 2; ++i)
        m_btns.append({QRect(o.x() + i * (InnerW / 2), o.y(), InnerW / 2, TabH), Tab, i});
    int y = TabH + 8;
    const bool tasks = m_tab == 0;
    m_new->setVisible(tasks);
    m_note->setVisible(!tasks);
    if (tasks)
    {
        m_new->setGeometry(o.x(), o.y() + y, InnerW, EditH);
        y += EditH + 6;
        const int h = m_data.ok ? qBound(1, count(), MaxRows) * RowH : 2 * RowH;
        m_list = QRect(o.x(), o.y() + y, InnerW, h);
        m_scroll = qBound(0, m_scroll, qMax(0, count() * RowH - h));
        for (int i = 0; m_data.ok && i < count(); ++i)
        {
            const int top = rowTop(i);
            if (top + RowH <= m_list.top() || top > m_list.bottom())
                continue;
            const auto add = [this](const QRect& r, What w, int row) {
                if (const QRect in = r.intersected(m_list); !in.isEmpty())
                    m_btns.append({in, w, row});
            };
            add(QRect(o.x(), top, 30, RowH), Check, i);
            add(QRect(o.x() + 30, top, InnerW - 60, RowH), Line, i);
            add(QRect(o.x() + InnerW - 30, top, 30, RowH), Cross, i);
        }
        y += h;
        const bool done = std::any_of(m_data.tasks.cbegin(), m_data.tasks.cend(), [](const Notes::Task& t) { return t.done; });
        if (m_data.ok && (count() > 0 || !m_removed.isEmpty()))
        {
            y += 6;
            if (done || !m_removed.isEmpty())
            {
                const QString text = m_removed.isEmpty() ? TXT("Убрать сделанные") : TXT("Вернуть");
                const int w = QFontMetrics(textFont(Theme::Scale::FontSmall)).horizontalAdvance(text) + 24;
                m_btns.append({QRect(o.x() + InnerW - w, o.y() + y, w, FootH), Clear, 0});
            }
            y += FootH;
        }
        // Поле правки едет за своей строкой
        for (int i = 0; !m_editId.isEmpty() && i < count(); ++i)
            if (m_data.tasks[i].id == m_editId)
                m_edit->setGeometry(o.x() + 30, rowTop(i) + 2, textRight(i) - o.x() - 30, RowH - 4);
    }
    else
    {
        m_note->setGeometry(o.x(), o.y() + y, InnerW, NoteH);
        y += NoteH;
    }
    setInnerSize(QSize(InnerW, y));
    update();
}

NotesFlyout::Btn NotesFlyout::at(const QPoint& pos) const
{
    for (const Btn& b : m_btns)
        if (b.r.contains(pos))
            return b;
    return {};
}

void NotesFlyout::addNew()
{
    Notes::Data d;
    if (m_demo || !Notes::add(m_new->text(), &d))
    {
        if (!d.ok)
            refresh(d);
        return; // не записалось — набранное остаётся в поле
    }
    m_new->clear();
    s_draft.clear();
    m_scroll = INT_MAX / 2; // новая — в конце списка; rebuild ограничит
    refresh(d);
}

void NotesFlyout::startEdit(int row)
{
    finishEdit(true);
    if (row < 0 || row >= count())
        return;
    m_editId = m_data.tasks[row].id;
    m_edit->setText(m_data.tasks[row].text);
    rebuild();
    m_edit->show();
    m_edit->raise();
    takeFocus(m_edit);
    m_edit->selectAll();
}

void NotesFlyout::finishEdit(bool keep)
{
    if (m_editId.isEmpty())
        return;
    const QString id = std::exchange(m_editId, {});
    const QString text = m_edit->text().trimmed();
    m_edit->hide();
    Notes::Data d;
    bool same = false;
    for (const Notes::Task& t : std::as_const(m_data.tasks))
        same = same || (t.id == id && t.text == text);
    if (keep && !same && !text.isEmpty() && !m_demo && Notes::setText(id, text, &d))
        refresh(d);
    else
        update();
}

void NotesFlyout::saveNote()
{
    m_save.stop();
    if (m_demo)
        return;
    Notes::Data d;
    if (!m_field.save(&d))
    {
        if (d.ok)
            m_save.start(); // файл занят — ещё раз
        else
            refresh(d);
    }
}

void NotesFlyout::offerUndo(const QList<Notes::Removed>& removed)
{
    if (removed.isEmpty())
        return;
    m_removed = removed;
    m_undo.start();
}

void NotesFlyout::run(const Btn& b)
{
    Notes::Data d;
    QList<Notes::Removed> took;
    switch (b.what)
    {
    case Tab:
        finishEdit(true);
        m_tab = s_tab = b.i;
        rebuild();
        break;
    case Check:
        if (b.i < count() && Notes::setDone(m_data.tasks[b.i].id, !m_data.tasks[b.i].done, &d))
            refresh(d);
        break;
    case Line: startEdit(b.i); break;
    case Cross:
        finishEdit(true);
        if (b.i < count() && Notes::remove(m_data.tasks[b.i].id, took, &d))
        {
            offerUndo(took);
            refresh(d);
        }
        break;
    case Clear:
        finishEdit(true);
        if (m_removed.isEmpty())
        {
            if (Notes::clearDone(took, &d))
            {
                offerUndo(took);
                refresh(d);
            }
        }
        else if (Notes::restore(m_removed, &d))
        {
            m_removed.clear();
            m_undo.stop();
            refresh(d);
        }
        break;
    case None: break;
    }
}

void NotesFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor fg = Theme::TextColor.color(), sub = Theme::metaText(), fill = Theme::controlFill();
    const QFont body = textFont(Theme::Scale::FontBody), small = textFont(Theme::Scale::FontSmall);
    const QPoint o = innerOrigin();
    const auto plate = [&](const QRect& r, const QColor& c) {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(r, rowRadius(), rowRadius());
    };
    for (const Btn& b : std::as_const(m_btns))
        if (b.what == Tab)
        {
            const bool on = b.i == m_tab, hot = b == m_hover;
            if (on || hot)
                plate(b.r.adjusted(b.i ? 2 : 0, 0, b.i ? 0 : -2, 0), plateColor(on ? 1 : 0.6, 0));
            p.setFont(textFont(Theme::Scale::FontBody, on));
            p.setPen(on || hot ? fg : sub);
            p.drawText(b.r, Qt::AlignCenter, b.i == 0 ? TXT("Дела") : TXT("Заметка"));
        }
        else if (b.what == Clear)
        {
            const bool hot = b == m_hover;
            plate(b.r, plateColor(hot ? 1 : 0.6, hot && b == m_press ? 1 : 0));
            p.setFont(small);
            p.setPen(fg);
            p.drawText(b.r, Qt::AlignCenter, m_removed.isEmpty() ? TXT("Убрать сделанные") : TXT("Вернуть"));
        }
    if (m_tab != 0)
        return;
    if (!m_data.ok)
    {
        p.setFont(small);
        p.setPen(sub);
        p.drawText(m_list, Qt::AlignCenter | Qt::TextWordWrap, TXT("Не удалось прочитать заметки — изменения не сохраняются"));
        return;
    }
    if (count() == 0)
    {
        p.setFont(body);
        p.setPen(sub);
        p.drawText(m_list, Qt::AlignCenter, TXT("Нет дел"));
        return;
    }
    if (m_data.open() > 0)
    {
        p.setFont(small);
        p.setPen(sub);
        p.drawText(QRect(o.x() + 2, m_list.bottom() + 7, InnerW / 2, FootH), Qt::AlignLeft | Qt::AlignVCenter, TXT("Дел: %1").arg(m_data.open()));
    }
    p.save();
    p.setClipRect(m_list);
    const bool hoverRow = m_hover.what == Check || m_hover.what == Line || m_hover.what == Cross;
    for (int i = 0; i < count(); ++i)
    {
        const QRect row(o.x(), rowTop(i), InnerW, RowH);
        if (!row.intersects(m_list))
            continue;
        const Notes::Task& t = m_data.tasks[i];
        const bool hot = hoverRow && m_hover.i == i;
        if (hot)
            plate(row.adjusted(0, 1, 0, -1), plateColor(1, m_press == m_hover && m_press.what == Line ? 1 : 0));
        const QRectF box(row.left() + 7, row.center().y() - 7.5, 16, 16);
        if (t.done)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(box, 4, 4);
            p.setPen(QPen(Theme::onFill(fill), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF{box.topLeft() + QPointF(4, 8.4), box.topLeft() + QPointF(7, 11.2), box.topLeft() + QPointF(12, 5.2)});
        }
        else
        {
            p.setPen(QPen(hot && m_hover.what == Check ? fg : sub, 1.4));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(box.adjusted(0.7, 0.7, -0.7, -0.7), 4, 4);
        }
        if (t.id != m_editId)
        {
            QFont f = body;
            f.setStrikeOut(t.done);
            const QRect tr(row.left() + 34, row.top(), textRight(i) - row.left() - 36, row.height());
            p.setFont(f);
            p.setPen(t.done ? sub : fg);
            p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(t.text.simplified(), Qt::ElideRight, tr.width()));
        }
        if (hot)
        {
            const QPointF c(row.right() - 14, row.center().y() + 0.5);
            p.setPen(QPen(m_hover.what == Cross ? fg : sub, 1.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(c + QPointF(-4, -4), c + QPointF(4, 4));
            p.drawLine(c + QPointF(-4, 4), c + QPointF(4, -4));
        }
    }
    p.restore();
    if (const int all = count() * RowH; all > m_list.height()) // тонкий бегунок прокрутки в поле окна
    {
        const qreal h = qMax<qreal>(20, qreal(m_list.height()) * m_list.height() / all);
        const qreal top = m_list.top() + (m_list.height() - h) * m_scroll / (all - m_list.height());
        p.setPen(Qt::NoPen);
        p.setBrush(plateColor(1, 1));
        p.drawRoundedRect(QRectF(m_list.right() + 4, top, 3, h), 1.5, 1.5);
    }
}

QImage NotesFlyout::snapshot(const Notes::Data& d, int tab, bool undo)
{
    m_data = d;
    m_tab = tab;
    if (undo)
        m_removed = {{0, {}}};
    m_note->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // у непоказанного окна бегунок рисовался бы всегда
    m_note->setPlainText(d.note);
    rebuild();
    ensurePolished();
    QImage img(size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}

bool NotesFlyout::event(QEvent* e)
{
    // Подсказка с полным текстом — только у обрезанной задачи
    if (e->type() == QEvent::ToolTip)
    {
        auto* he = static_cast<QHelpEvent*>(e);
        const Btn b = at(he->pos());
        if (b.what == Line && b.i < count()
            && QFontMetrics(textFont(Theme::Scale::FontBody)).horizontalAdvance(m_data.tasks[b.i].text) > textRight(b.i) - innerOrigin().x() - 36)
            QToolTip::showText(he->globalPos(), Qt::convertFromPlainText(m_data.tasks[b.i].text, Qt::WhiteSpaceNormal), this);
        else
            QToolTip::hideText();
        return true;
    }
    return Flyout::event(e);
}

void NotesFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const Btn b = at(e->position().toPoint());
    if (b == m_hover)
        return;
    m_hover = b;
    setCursor(b.what == None ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}

void NotesFlyout::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
        m_press = m_hover = at(e->position().toPoint());
    update();
}

void NotesFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    const Btn was = std::exchange(m_press, {}), b = at(e->position().toPoint());
    update();
    if (e->button() == Qt::LeftButton && was.what != None && was == b)
        run(b);
}

void NotesFlyout::wheelEvent(QWheelEvent* e)
{
    e->accept();
    if (m_tab != 0 || e->angleDelta().y() == 0 || count() * RowH <= m_list.height())
        return;
    finishEdit(true);
    m_scroll -= e->angleDelta().y() * RowH * 2 / 120;
    rebuild();
    m_hover = at(e->position().toPoint());
}

void NotesFlyout::leaveEvent(QEvent*)
{
    m_hover = {};
    update();
}

void NotesFlyout::hideEvent(QHideEvent* e)
{
    if (!(GetAsyncKeyState(VK_ESCAPE) & 0x8000)) // щёлкнули мимо — правку сохраняем, Esc — нет
        finishEdit(true);
    m_editId.clear();
    saveNote();
    if (!m_demo)
        s_draft = m_new->text();
    Flyout::hideEvent(e);
}

// Окошко фокус не берёт (игра не сворачивается). Щёлкнули по полю — человек хочет печатать: только тогда берём
bool NotesFlyout::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::MouseButtonPress)
    {
        QWidget* field = o == m_new ? static_cast<QWidget*>(m_new) : o == m_edit ? static_cast<QWidget*>(m_edit)
                         : (o == m_note || o == m_note->viewport()) ? static_cast<QWidget*>(m_note) : nullptr;
        if (field && !isActiveWindow())
            takeFocus(field);
    }
    if (o == m_edit && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape)
    {
        m_editId.clear(); // окошко закроет опрос Esc в Flyout, прежний текст остаётся
        m_edit->hide();
        return true;
    }
    return Flyout::eventFilter(o, e);
}

void NotesFlyout::focusNew()
{
    finishEdit(true);
    m_tab = 0;
    rebuild();
    takeFocus(m_new);
}

void NotesFlyout::takeFocus(QWidget* w)
{
    const HWND h = reinterpret_cast<HWND>(winId());
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~WS_EX_NOACTIVATE);
    SetForegroundWindow(h);
    SetFocus(h);
    w->setFocus(Qt::MouseFocusReason);
}
