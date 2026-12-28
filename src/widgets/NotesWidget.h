#pragma once
#include "WidgetBase.h"
#include "../NotesStore.h"

#include <QList>
#include <QPersistentModelIndex>
#include <QTimer>

class QButtonGroup;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QToolButton;
class TaskDelegate;

// Виджет «Заметки и дела»: быстрая заметка и список дел. Данные — widgets/notes.json (NotesStore), общие с островком панели.
// Окно виджета безфокусное, поэтому при клике в поле ввода оно на время начинает принимать фокус
// (меню при этом помечается «занято» и не закрывается); по Esc или потере активности всё возвращается обратно.
class NotesWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit NotesWidget(QWidget* owner);
    ~NotesWidget() override;

    static QString widgetId() { return QStringLiteral("notes"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }   // заголовок рисует основа
    QSize defaultSize() const override { return QSize(DefaultWidth, 320); }
    QSize minSize() const override { return QSize(200, 180); }

    void showPage(int index);   // 0 — заметка, 1 — дела (для снимков --render-widgets)

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    void foldChanged(bool folded) override;
    void foldMenu(QMenu& menu) override;
    FoldInfo foldInfo() const override;

    void startTaskEdit(int row);       // двойной клик по задаче: правка на месте
    static QStringList selfTest();     // --selftest-menu; только временный файл

protected:
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    bool event(QEvent* e) override;
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    int openCount() const;
    void applyStyle();
    void load();                        // прочитать файл и показать
    void apply(const Notes::Data& d);   // показать свежее содержимое; то, что человек печатает, не трогает
    void reloadExternal();              // файл изменили (островок панели)
    void save();                        // только заметка: задачи пишутся по одной
    void addTask(const QString& text);
    void styleItem(QListWidgetItem* it);
    void clearDone();
    void removeTask(int row);
    void offerUndo(const QList<Notes::Removed>& took);
    void undoClear();
    void forgetCleared();
    void fitClear();                    // «Убрать сделанные» — только когда есть что убирать
    void finishTaskEdit(bool keep);
    void beginEdit(QWidget* target);
    void endEdit(bool giveBackToMenu);

    QToolButton* m_tabNote = nullptr;
    QToolButton* m_tabTasks = nullptr;
    QStackedWidget* m_pages = nullptr;
    QPlainTextEdit* m_note = nullptr;
    QListWidget* m_list = nullptr;
    QLineEdit* m_input = nullptr;
    QPushButton* m_add = nullptr;
    QPushButton* m_clear = nullptr;
    QTimer m_saveTimer;
    QList<Notes::Removed> m_removed;   // убранные «Убрать сделанные», пока можно «Вернуть»
    QTimer m_undoTimer;
    TaskDelegate* m_delegate = nullptr;
    QLineEdit* m_edit = nullptr;       // правка задачи на месте
    QPersistentModelIndex m_editRow;
    Notes::Field m_noteField;
    bool m_loading = false;
    bool m_reloadPending = false;    // файл сменился, пока правили задачу
    bool m_editing = false;
};
