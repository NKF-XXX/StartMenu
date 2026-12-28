#include "NotesWidget.h"
#include "../Config.h"
#include "../Lang.h"
#include "../Theme.h"
#include "../Glyphs.h"

#include <QMenu>
#include <QApplication>
#include <QButtonGroup>
#include <QEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QPainter>
#include <QTextDocument>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTemporaryDir>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <utility>

// Строка задачи: флажок и текст, между ними 8 px (стиль сам клеит текст вплотную к флажку); длинный текст — с «…»
class TaskDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QPersistentModelIndex editing;   // под полем правки текст не рисуется

    // Место под текст в строке
    static QRect textRect(const QStyleOptionViewItem& opt)
    {
        QStyle* st = opt.widget ? opt.widget->style() : QApplication::style();
        const QRect box = st->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &opt, opt.widget);
        const int x = box.right() + 1 + 8;
        return QRect(x, opt.rect.top(), std::max(0, opt.rect.right() + 1 - 4 - x), opt.rect.height());
    }

    // Подсказка с полным текстом — только у обрезанной задачи
    bool helpEvent(QHelpEvent* e, QAbstractItemView* view, const QStyleOptionViewItem& option, const QModelIndex& index) override
    {
        if (e->type() != QEvent::ToolTip)
            return QStyledItemDelegate::helpEvent(e, view, option, index);
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = index.data().toString();
        if (index.isValid() && QFontMetrics(opt.font).horizontalAdvance(text) > textRect(opt).width())
            QToolTip::showText(e->globalPos(), Qt::convertFromPlainText(text, Qt::WhiteSpaceNormal), view);
        else
            QToolTip::hideText();
        return true;
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        opt.state &= ~QStyle::State_HasFocus;
        QStyle* st = opt.widget ? opt.widget->style() : QApplication::style();
        st->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);   // фон и флажок
        if (editing == index)
            return;
        const QRect tr = textRect(opt);
        p->save();
        p->setFont(opt.font);
        p->setPen(opt.palette.color(QPalette::Text));
        p->drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(opt.font).elidedText(text, Qt::ElideRight, tr.width()));
        p->restore();
    }
};

// Поле заметки и список дел показывают только целые строки: лишнюю высоту забирает нижний отступ
namespace
{
class WholeLines : public QPlainTextEdit
{
public:
    using QPlainTextEdit::QPlainTextEdit;

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        const int lh = fontMetrics().lineSpacing(), room = contentsRect().height() - int(document()->documentMargin());
        setViewportMargins(0, 0, 0, lh > 0 && room > lh ? room % lh : 0);
        QPlainTextEdit::resizeEvent(e);
    }
};

class WholeRows : public QListWidget
{
public:
    using QListWidget::QListWidget;

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        const int rh = count() ? sizeHintForRow(0) : 0, room = contentsRect().height();
        setViewportMargins(0, 0, 0, rh > 0 && room > rh ? room % rh : 0);
        QListWidget::resizeEvent(e);
    }
};
}

NotesWidget::NotesWidget(QWidget* owner)
    : WidgetBase(owner)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 14);   // снизу место под уголок растягивания
    root->setSpacing(6);

    auto* tabs = new QHBoxLayout;
    tabs->setSpacing(4);
    m_tabNote = new QToolButton(this);
    m_tabNote->setText(TXT("Заметка"));
    m_tabTasks = new QToolButton(this);
    m_tabTasks->setText(TXT("Список"));   // «Дела» — только в календаре
    auto* group = new QButtonGroup(this);
    for (QToolButton* b : {m_tabNote, m_tabTasks})
    {
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setCursor(Qt::PointingHandCursor);
        group->addButton(b);
        tabs->addWidget(b);
    }
    m_tabNote->setChecked(true);
    tabs->addStretch(1);   // пустое место справа от вкладок — за него тянут панель
    root->addLayout(tabs);

    m_pages = new QStackedWidget(this);
    root->addWidget(m_pages, 1);

    m_note = new WholeLines(m_pages);
    m_note->setPlaceholderText(TXT("Быстрая заметка…"));
    m_note->setFrameShape(QFrame::NoFrame);
    m_noteField.bind(m_note);
    m_pages->addWidget(m_note);

    auto* tasksPage = new QWidget(m_pages);
    auto* tl = new QVBoxLayout(tasksPage);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(6);
    m_list = new WholeRows(tasksPage);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // длинная задача обрезается «…», а не двигает список вбок
    m_delegate = new TaskDelegate(m_list);
    m_list->setItemDelegate(m_delegate);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    m_list->setSelectionMode(QAbstractItemView::NoSelection);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    tl->addWidget(m_list, 1);
    // Уборка — своей строкой над полем: у поля остаётся только добавление
    m_clear = new QPushButton(tasksPage); // надпись и видимость ставит fitClear
    m_clear->setFocusPolicy(Qt::NoFocus);
    m_clear->setCursor(Qt::PointingHandCursor);
    tl->addWidget(m_clear, 0, Qt::AlignRight);
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    m_input = new QLineEdit(tasksPage);
    m_input->setPlaceholderText(TXT("Новый пункт, Enter — добавить"));
    row->addWidget(m_input, 1);
    m_add = new QPushButton(QStringLiteral("+"), tasksPage);
    m_add->setToolTip(TXT("Добавить"));
    m_add->setAccessibleName(TXT("Добавить"));
    m_add->setFocusPolicy(Qt::NoFocus);
    m_add->setCursor(Qt::PointingHandCursor);
    m_add->setFixedWidth(28);
    row->addWidget(m_add);
    tl->addLayout(row);
    m_pages->addWidget(tasksPage);

    connect(m_tabNote, &QToolButton::clicked, this, [this] { m_pages->setCurrentIndex(0); });
    connect(m_tabTasks, &QToolButton::clicked, this, [this] { m_pages->setCurrentIndex(1); });
    connect(m_clear, &QPushButton::clicked, this, [this] { m_removed.isEmpty() ? clearDone() : undoClear(); });
    m_undoTimer.setSingleShot(true);
    m_undoTimer.setInterval(10000);
    connect(&m_undoTimer, &QTimer::timeout, this, &NotesWidget::forgetCleared);
    connect(m_input, &QLineEdit::returnPressed, this, [this] { addTask(m_input->text()); });
    connect(m_add, &QPushButton::clicked, this, [this] {
        if (!m_input->text().trimmed().isEmpty())
            addTask(m_input->text());
        else
            beginEdit(m_input);   // писать ещё нечего — ставим курсор в поле
    });
    connect(m_note, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_loading)
            m_saveTimer.start();
    });
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) {
        if (m_loading)
            return;
        styleItem(it);
        Notes::Data d;
        if (Notes::setDone(it->data(Qt::UserRole).toString(), it->checkState() == Qt::Checked, &d))
            QMetaObject::invokeMethod(this, [this, d] { apply(d); }, Qt::QueuedConnection); // список не меняем изнутри его же сигнала
        fitClear();
    });

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(500);
    connect(&m_saveTimer, &QTimer::timeout, this, &NotesWidget::save);

    // Мышь по полям ввода — повод включить приём фокуса; Esc — выключить
    m_note->viewport()->installEventFilter(this);
    m_note->installEventFilter(this);
    m_input->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);
    setAttribute(Qt::WA_AlwaysShowToolTips);   // окно обычно не активно, а подсказка у длинной задачи нужна

    applyStyle();
    connect(new Notes::Watcher(this), &Notes::Watcher::changed, this, &NotesWidget::reloadExternal);
    load();
    resize(defaultSize());
    fitClear();
}

NotesWidget::~NotesWidget()
{
    finishTaskEdit(true);
    save(); // пишет, только если заметку меняли
}

QString NotesWidget::widgetTitle()
{
    return TXT("Заметки и список");
}

void NotesWidget::showPage(int index)
{
    m_pages->setCurrentIndex(index);
    (index == 0 ? m_tabNote : m_tabTasks)->setChecked(true);
}

void NotesWidget::applyStyle()
{
    const QString text = Theme::TextColor.css();
    const QString sub = Theme::SubText.css();
    const QString acc = Theme::Rgba::from(Theme::controlFill(), 255).css();
    const QString field = Theme::TileBg.css();
    const QString hover = Theme::TileHover.css();
    setStyleSheet(QStringLiteral(
        "QToolButton{color:%1;background:transparent;border:none;border-radius:6px;padding:4px 10px;}"
        "QToolButton:hover{background:%4;}"
        "QToolButton:checked{background:%5;color:%2;}"
        "QPlainTextEdit,QLineEdit{color:%2;background:%3;border:none;border-radius:6px;padding:4px 6px;"
        "selection-background-color:%6;selection-color:%7;}"
        "QListWidget{color:%2;background:transparent;outline:none;}"
        "QListWidget::item{padding:3px 4px;}"
        "QListWidget::indicator{width:14px;height:14px;border-radius:4px;border:1px solid %1;}"
        "QListWidget::indicator:checked{background:%6;border-color:%6;image:url(%8);}"
        "QPushButton{color:%2;background:%3;border:none;border-radius:6px;padding:5px 8px;}"
        "QPushButton:hover{background:%4;}"
        "QScrollBar:vertical{width:6px;background:transparent;}"
        "QScrollBar::handle:vertical{background:%1;border-radius:3px;min-height:20px;}"
        "QScrollBar::add-line,QScrollBar::sub-line{height:0;}")
                      .arg(sub, text, field, hover, Theme::ChipBg.css(), acc, Theme::onControl().name(),
                          Theme::onControl().lightness() < 128 ? QStringLiteral(":/res/check-dark.png") : QStringLiteral(":/res/check.png")));
}

void NotesWidget::showEvent(QShowEvent* e)
{
    applyStyle();   // тема могла смениться
    if (!m_edit)
        load();
    WidgetBase::showEvent(e);
    layout()->setContentsMargins(12, titleH() ? titleH() + 6 : 12, 12, 14);
    fitClear();
}

void NotesWidget::hideEvent(QHideEvent* e)
{
    endEdit(false);
    if (m_saveTimer.isActive())
    {
        m_saveTimer.stop();
        save();
    }
    WidgetBase::hideEvent(e);
}

void NotesWidget::resizeEvent(QResizeEvent* e)
{
    WidgetBase::resizeEvent(e);   // раскладку делает QLayout
    layout()->setContentsMargins(12, titleH() ? titleH() + 6 : 12, 12, 14);
    fitClear();
}

// Есть отмеченные — «Убрать сделанные»; только что убрали — «Вернуть»; иначе строки нет
void NotesWidget::fitClear()
{
    if (!m_clear)
        return;
    if (m_removed.isEmpty())
        m_clear->setText(TXT("Убрать сделанные"));
    m_clear->setVisible(!m_removed.isEmpty() || m_list->count() > openCount());
}

// ---- хранение ----

void NotesWidget::load()
{
    apply(Notes::load());
}

void NotesWidget::reloadExternal()
{
    if (m_edit)
        m_reloadPending = true; // перестроим список, когда правка закончится
    else
        load();
}

// Файл мог не прочитаться (антивирус, OneDrive держат его; битый JSON): тогда на экране остаётся прежнее, а NotesStore не пишет.
void NotesWidget::apply(const Notes::Data& d)
{
    m_note->setPlaceholderText(d.ok ? TXT("Быстрая заметка…") : TXT("Не удалось прочитать заметки — изменения не сохраняются"));
    if (!d.ok)
        return;
    m_loading = true;
    // Строки меняются на месте: прокрутка и открытые подсказки не прыгают
    while (m_list->count() > d.tasks.size())
        delete m_list->takeItem(m_list->count() - 1);
    for (int i = 0; i < d.tasks.size(); ++i)
    {
        const Notes::Task& t = d.tasks[i];
        QListWidgetItem* it = m_list->item(i);
        if (!it)
        {
            it = new QListWidgetItem(m_list);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        }
        it->setData(Qt::UserRole, t.id);
        it->setText(t.text);
        it->setCheckState(t.done ? Qt::Checked : Qt::Unchecked);
        styleItem(it);
    }
    m_noteField.apply(d.note);
    m_loading = false;
    QResizeEvent again(m_list->size(), m_list->size());   // число строк сменилось
    QApplication::sendEvent(m_list, &again);
    fitClear();
}

void NotesWidget::save()
{
    m_saveTimer.stop();
    Notes::Data d;
    if (m_noteField.save(&d))
        return;
    if (d.ok)
        m_saveTimer.start(); // файл занят другим окном — попробуем ещё
    else
        apply(d);
}

// ---- задачи ----

void NotesWidget::addTask(const QString& text)
{
    Notes::Data d;
    if (!Notes::add(text, &d))
    {
        apply(d); // не записалось — набранное остаётся в поле
        return;
    }
    m_input->clear();
    apply(d);
}

void NotesWidget::styleItem(QListWidgetItem* it)
{
    const bool done = it->checkState() == Qt::Checked;
    QFont f = it->font();
    f.setStrikeOut(done);
    it->setFont(f);
    it->setForeground(done ? Theme::SubText.color() : Theme::TextColor.color());
}

// Убранное сразу уходит и из файла; 10 секунд его можно вернуть (память программы, файл всегда цел)
void NotesWidget::foldMenu(QMenu& menu)
{
    if (m_list->count() > openCount())
        connect(menu.addAction(TXT("Убрать сделанные")), &QAction::triggered, this, &NotesWidget::clearDone);
}

void NotesWidget::clearDone()
{
    finishTaskEdit(true);
    QList<Notes::Removed> took;
    Notes::Data d;
    if (!Notes::clearDone(took, &d))
        return;
    apply(d);
    offerUndo(took);
}

void NotesWidget::removeTask(int row)
{
    finishTaskEdit(true);
    const QListWidgetItem* it = m_list->item(row);
    QList<Notes::Removed> took;
    Notes::Data d;
    if (!it || !Notes::remove(it->data(Qt::UserRole).toString(), took, &d))
        return;
    apply(d);
    offerUndo(took);
}

void NotesWidget::offerUndo(const QList<Notes::Removed>& took)
{
    if (took.isEmpty())
        return;
    m_removed = took;
    m_clear->setText(TXT("Вернуть"));
    m_clear->setVisible(true);
    m_undoTimer.start();
}

void NotesWidget::undoClear()
{
    finishTaskEdit(true);
    Notes::Data d;
    if (!Notes::restore(m_removed, &d))
        return;
    forgetCleared();
    apply(d);
}

void NotesWidget::forgetCleared()
{
    m_undoTimer.stop();
    m_removed.clear();
    fitClear();
}

// ---- правка задачи на месте ----

void NotesWidget::startTaskEdit(int row)
{
    finishTaskEdit(true);
    QListWidgetItem* it = m_list->item(row);
    if (!it)
        return;
    m_list->scrollToItem(it);
    QStyleOptionViewItem opt;
    opt.initFrom(m_list);
    opt.widget = m_list;
    opt.features = QStyleOptionViewItem::HasCheckIndicator | QStyleOptionViewItem::HasDisplay;
    opt.rect = m_list->visualItemRect(it);
    const QRect tr = TaskDelegate::textRect(opt);

    m_editRow = m_list->model()->index(row, 0);
    m_delegate->editing = m_editRow;
    m_edit = new QLineEdit(it->text(), m_list->viewport());
    m_edit->setStyleSheet(QStringLiteral("QLineEdit{padding:0 3px;}"));
    m_edit->setGeometry(tr.adjusted(-4, 1, 0, -1));
    m_edit->installEventFilter(this);
    connect(m_edit, &QLineEdit::returnPressed, this, [this] {
        finishTaskEdit(true);
        endEdit(true);
    });
    m_edit->show();
    m_edit->selectAll();
    beginEdit(m_edit);
}

// keep = false — отмена; пустой текст тоже оставляет прежний
void NotesWidget::finishTaskEdit(bool keep)
{
    if (!m_edit)
        return;
    QLineEdit* edit = m_edit;
    m_edit = nullptr;   // hide() ниже пришлёт FocusOut — второй раз не заходить
    const QString text = edit->text().trimmed();
    QListWidgetItem* it = m_editRow.isValid() ? m_list->item(m_editRow.row()) : nullptr;
    m_editRow = QPersistentModelIndex();
    m_delegate->editing = QPersistentModelIndex();
    edit->hide();
    edit->deleteLater();
    if (keep && it && !text.isEmpty() && text != it->text())
    {
        Notes::Data d;
        if (Notes::setText(it->data(Qt::UserRole).toString(), text, &d))
            apply(d);
    }
    m_list->viewport()->update();
    if (std::exchange(m_reloadPending, false))
        load();
}

// ---- ввод с клавиатуры в безфокусном окне ----

void NotesWidget::beginEdit(QWidget* target)
{
    if (!m_editing && isDocked())
    {
        // Внутри меню своего окна нет: меню и так активно, достаточно фокуса
        m_editing = true;
        emit busyChanged(true);
    }
    if (!m_editing)
    {
        QWindow* w = windowHandle();
        if (!w)
            return;
        m_editing = true;
        emit busyChanged(true);   // меню: «занято», не закрываться, пока мы забираем активность
        w->setFlag(Qt::WindowDoesNotAcceptFocus, false);   // снимает WS_EX_NOACTIVATE без пересоздания окна
        w->requestActivate();
    }
    target->setFocus(Qt::MouseFocusReason);
}

void NotesWidget::endEdit(bool giveBackToMenu)
{
    finishTaskEdit(true);
    if (!m_editing)
        return;
    m_editing = false;
    if (QWidget* fw = focusWidget())
        fw->clearFocus();
    if (QWindow* w = isDocked() ? nullptr : windowHandle())
        w->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    if (giveBackToMenu && parentWidget() && !isDocked())
        if (QWindow* mw = parentWidget()->window()->windowHandle())
            mw->requestActivate();
    emit busyChanged(false);
    if (m_saveTimer.isActive())
        save();
}

bool NotesWidget::event(QEvent* e)
{
    // Активность ушла (клик в меню, в другое окно) — возвращаем безфокусный режим
    if (e->type() == QEvent::WindowDeactivate && m_editing)
        endEdit(false);
    return WidgetBase::event(e);
}

bool NotesWidget::eventFilter(QObject* obj, QEvent* e)
{
    if (e->type() == QEvent::MouseButtonPress && obj == m_list->viewport() && m_edit)
    {
        finishTaskEdit(true);   // щелчок мимо поля правки сохраняет
        endEdit(true);
    }
    if (e->type() == QEvent::ContextMenu && obj == m_list->viewport())
    {
        const auto* ce = static_cast<QContextMenuEvent*>(e);
        const QPersistentModelIndex idx = m_list->indexAt(ce->pos());
        if (!idx.isValid())
            return false;   // мимо дел — меню виджета
        QMenu menu(this);
        const QAction* change = menu.addAction(TXT("Изменить"));
        const QAction* remove = menu.addAction(TXT("Удалить"));
        emit busyChanged(true);
        const QAction* chosen = menu.exec(ce->globalPos());
        emit busyChanged(false);
        if (chosen && idx.isValid())
        {
            if (chosen == change)
                startTaskEdit(idx.row());
            else if (chosen == remove)
                removeTask(idx.row());
        }
        return true;
    }
    if (e->type() == QEvent::MouseButtonDblClick && obj == m_list->viewport())
    {
        // по тексту — правка; галочка работает как раньше
        const auto* me = static_cast<QMouseEvent*>(e);
        const QPoint pos = me->position().toPoint();
        if (const QModelIndex idx = m_list->indexAt(pos); idx.isValid() && me->button() == Qt::LeftButton)
        {
            QStyleOptionViewItem opt;
            opt.initFrom(m_list);
            opt.widget = m_list;
            opt.features = QStyleOptionViewItem::HasCheckIndicator | QStyleOptionViewItem::HasDisplay;
            opt.rect = m_list->visualRect(idx);
            if (pos.x() >= TaskDelegate::textRect(opt).left() - 4)
            {
                startTaskEdit(idx.row());
                return true;
            }
        }
    }
    if (m_edit && obj == m_edit)
    {
        const int key = e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride ? static_cast<QKeyEvent*>(e)->key() : 0;
        if (key == Qt::Key_Escape)
        {
            e->accept();
            if (e->type() == QEvent::KeyPress)
            {
                finishTaskEdit(false);
                endEdit(true);
            }
            return true;
        }
        if (e->type() == QEvent::FocusOut && static_cast<QFocusEvent*>(e)->reason() != Qt::PopupFocusReason)
            finishTaskEdit(true);   // своё меню «копировать/вставить» правку не завершает
        return false;
    }
    if (e->type() == QEvent::MouseButtonPress)
    {
        if (obj == m_note->viewport())
            beginEdit(m_note);
        else if (obj == m_input)
            beginEdit(m_input);
    }
    else if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape
             && (obj == m_note || obj == m_input))
    {
        endEdit(true);
        return true;
    }
    return WidgetBase::eventFilter(obj, e);
}

QStringList NotesWidget::selfTest()
{
    QStringList fails = Notes::selfTest();
    const auto check = [&fails](bool ok, const char* what) {
        if (!ok)
            fails << QStringLiteral("notes: ") + QString::fromUtf8(what);
    };
    QTemporaryDir tmp;
    Notes::setTestPath(tmp.filePath(QStringLiteral("notes.json")));
    const auto stored = [] {
        QStringList out;
        for (const Notes::Task& t : Notes::load().tasks)
            out << t.text + (t.done ? QStringLiteral("+") : QString());
        return out.join(QLatin1Char(' '));
    };
    {
        NotesWidget w(nullptr);
        for (const char* t : {"a", "b", "c", "d"})
            w.addTask(QLatin1String(t));
        w.m_list->item(0)->setCheckState(Qt::Checked);
        w.m_list->item(2)->setCheckState(Qt::Checked);
        check(stored() == QLatin1String("a+ b c+ d"), "галочки пишутся по одной");
        check(!w.m_clear->isHidden() && w.m_clear->text() == TXT("Убрать сделанные"), "есть отмеченные — есть «Убрать сделанные»");
        w.clearDone();
        check(stored() == QLatin1String("b d") && w.m_clear->text() == TXT("Вернуть") && w.m_undoTimer.isActive(), "«Убрать сделанные» → «Вернуть»");
        Notes::add(QStringLiteral("e")); // добавили в островке панели
        w.reloadExternal();
        check(w.m_list->count() == 3 && !w.m_removed.isEmpty(), "чужая задача появилась, «Вернуть» на месте");
        w.undoClear();
        check(stored() == QLatin1String("a+ b c+ d e"), "задачи вернулись на свои места");
        check(w.m_clear->text() == TXT("Убрать сделанные") && !w.m_clear->isHidden() && !w.m_undoTimer.isActive(), "после возврата кнопка прежняя");
        w.removeTask(1);
        check(stored() == QLatin1String("a+ c+ d e") && w.m_clear->text() == TXT("Вернуть"), "одно дело удалено, есть «Вернуть»");
        w.undoClear();
        check(stored() == QLatin1String("a+ b c+ d e"), "удалённое дело вернулось на место");
        const int was = w.m_list->count();
        w.m_input->setText(QStringLiteral("p"));
        w.m_add->click();
        check(w.m_list->count() == was + 1 && w.m_input->text().isEmpty(), "«+» у поля добавляет пункт");
        w.m_add->click();
        check(w.m_list->count() == was + 1, "«+» с пустым полем ничего не пишет");
        w.removeTask(was);

        const auto retype = [&w](const QString& text, bool keep) {
            w.startTaskEdit(1);
            if (w.m_edit)
                w.m_edit->setText(text);
            w.finishTaskEdit(keep);
        };
        retype(QStringLiteral(" x "), true);
        check(stored() == QLatin1String("a+ x c+ d e"), "правка сохраняется");
        retype(QStringLiteral("   "), true);
        check(stored() == QLatin1String("a+ x c+ d e"), "пустой текст оставляет прежний");
        retype(QStringLiteral("zz"), false);
        check(stored() == QLatin1String("a+ x c+ d e"), "отмена правки");

        // Пока правят строку, чужое обновление ждёт и правку не сбивает
        w.startTaskEdit(1);
        if (w.m_edit)
            w.m_edit->setText(QStringLiteral("y"));
        Notes::add(QStringLiteral("f"));
        w.reloadExternal();
        check(w.m_edit && w.m_edit->text() == QLatin1String("y") && w.m_list->count() == 5, "правка переживает чужое обновление");
        w.finishTaskEdit(true);
        check(stored() == QLatin1String("a+ y c+ d e f") && w.m_list->count() == 6, "после правки список свежий");

        // Напечатанная и ещё не записанная заметка не стирается чужой
        w.m_note->setPlainText(QStringLiteral("моё"));
        Notes::setNote(QStringLiteral("чужое"), {});
        w.reloadExternal();
        check(w.m_note->toPlainText() == QStringLiteral("моё"), "поле с набранным не тронуто");
        w.save();
        check(Notes::load().note.contains(QStringLiteral("моё")) && Notes::load().note.contains(QStringLiteral("чужое")), "обе версии заметки сохранены");
        check(w.m_note->toPlainText() == Notes::load().note, "поле показывает итог");
        w.clearDone();   // и закрываем, не дожидаясь конца «Вернуть»
    }
    check(stored() == QLatin1String("y d e f"), "закрытие во время «Вернуть»: файл цел");
    {
        NotesWidget w(nullptr);
        check(w.m_list->count() == 4 && w.m_removed.isEmpty(), "перечитано после закрытия");
    }
    Notes::setTestPath({});
    return fails;
}

QString NotesWidget::foldTitle() const
{
    return TXT("Заметки");
}

int NotesWidget::openCount() const
{
    int open = 0;
    for (int i = 0; i < m_list->count(); ++i)
        open += m_list->item(i)->checkState() != Qt::Checked;
    return open;
}

FoldInfo NotesWidget::foldInfo() const
{
    FoldInfo i;
    if (const int open = openCount(); open > 0)
        i.value = QString::number(open);
    i.tip = foldSummary();
    return i;
}

QString NotesWidget::foldSummary() const
{
    if (const int open = openCount(); open > 0)
        return TXT("В списке: %1").arg(open);
    return m_note->toPlainText().section(QLatin1Char('\n'), 0, 0).trimmed();
}

void NotesWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, Glyphs::Kind::Pencil, r, c, Theme::PanelBg.color());
}

void NotesWidget::foldChanged(bool folded)
{
    if (folded)
        endEdit(true);   // поля спрятаны — фокус обратно меню
}
