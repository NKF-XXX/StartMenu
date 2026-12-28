#pragma once
#include "Flyout.h"
#include "NotesStore.h"

class QLineEdit;
class QPlainTextEdit;

// Окошко заметок над островком: вкладка «Дела» (новое дело, галочки, правка по клику, крестик, «Убрать сделанные» с «Вернуть»)
// и вкладка «Заметка» (свободный текст). Данные — NotesStore, общие с виджетом меню.
class NotesFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int InnerW = 304, TabH = 28, EditH = 34, RowH = 32, MaxRows = 8, NoteH = 232, FootH = 30;
    explicit NotesFlyout(const TaskbarLook& look, bool demo = false); // demo — для снимков: файл не читается и не пишется
    ~NotesFlyout() override;

    void focusNew();   // «Новое дело»
    QImage snapshot(const Notes::Data& d, int tab, bool undo);

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    enum What { None, Tab, Check, Line, Cross, Clear };
    struct Btn
    {
        QRect r;
        What what = None;
        int i = 0;
        bool operator==(const Btn& o) const { return what == o.what && i == o.i; }
    };
    void reload();
    void refresh(const Notes::Data& d);
    void rebuild();                 // кнопки, поля и высота окна
    Btn at(const QPoint& pos) const;
    void run(const Btn& b);
    void addNew();
    void startEdit(int row);
    void finishEdit(bool keep);
    void saveNote();
    void offerUndo(const QList<Notes::Removed>& removed);
    void takeFocus(QWidget* w);
    int count() const { return static_cast<int>(m_data.tasks.size()); }
    int rowTop(int i) const { return m_list.top() + i * RowH - m_scroll; }
    int textRight(int row) const;

    Notes::Data m_data;
    QList<Notes::Removed> m_removed;   // пока можно «Вернуть»
    Notes::Field m_field;
    QList<Btn> m_btns;
    QLineEdit* m_new = nullptr;
    QLineEdit* m_edit = nullptr;       // правка строки на месте
    QPlainTextEdit* m_note = nullptr;
    QString m_editId;
    QRect m_list;                      // область строк
    int m_tab = 0, m_scroll = 0;
    bool m_demo = false;
    Btn m_hover, m_press;
    QTimer m_undo, m_save;
    static inline QString s_draft;     // набранное и не добавленное — вернётся при следующем открытии
    static inline int s_tab = 0;
};
