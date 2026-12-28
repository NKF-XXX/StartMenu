#pragma once
#include "Ask.h"
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class TaskbarWindow;

// Окно «Элементы панели»: слева список по группам с переключателями, справа выбранный элемент — что это, рисунок 1:1 и настройки.
// Всё, что меняется здесь у стоящего на панели, видно на ней сразу. Размер окна постоянный.
class TaskbarPicker : public Ask::Window
{
    Q_OBJECT
public:
    // room — сколько места на экране (для снимков и проверок); пусто — экран панели
    explicit TaskbarPicker(TaskbarWindow* bar, QWidget* parent = nullptr, const QSize& room = {});

    void sync();                          // панель или настройки изменились — показать, как есть сейчас
    void select(const QString& id);       // выбрать строку
    void setFilter(bool onPanel);         // «Все» | «На панели»
    void setQuery(const QString& q);
    void toggle(const QString& id);       // то же, что переключатель строки
    QString current() const;
    QString look() const { return m_look; }
    static QString lookKey();             // язык и вид: изменились — окно открывают заново
    static QStringList selfTest(TaskbarWindow* bar);

signals:
    void addRequested(const QString& widgetId, int span);
    void removeRequested(const QString& widgetId);
    void undoRequested();                 // вернуть убранное на прежнее место
    void spanRequested(const QString& widgetId, int span);
    void partsRequested(const QString& widgetId, int mask); // «Монитор» и «Лимиты ИИ»: что показывать
    void consentRequested();              // разрешили читать данные входа («Лимиты ИИ»)

protected:
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    static QString ownStyle();
    QStringList matching(const QString& query) const;
    void rebuildList(bool keepCurrent);
    void refreshRows();
    void showDetail();
    void buildSettings(const QString& id);
    void showNote(const QString& id);
    void updateBottom();
    void retab();
    void step(int dir);
    void askConsent();
    bool placed(const QString& id) const { return m_placed.contains(id); }
    bool canToggle(const QString& id) const;
    int spanOf(const QString& id) const;

    TaskbarWindow* m_bar;
    QString m_look;
    int m_rowH = 36, m_plateH = 88, m_rightW = 0;

    QLineEdit* m_search = nullptr;
    QPushButton* m_all = nullptr;
    QPushButton* m_onPanel = nullptr;
    QStackedWidget* m_left = nullptr;     // список | «ничего не найдено»
    QListWidget* m_list = nullptr;
    QLabel* m_emptyTitle = nullptr;
    QPushButton* m_emptyClear = nullptr;
    QStackedWidget* m_right = nullptr;    // подробности | подсказка
    QLabel* m_hint = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_host = nullptr;
    QLabel* m_name = nullptr;
    QLabel* m_desc = nullptr;
    QScrollArea* m_plate = nullptr;
    QLabel* m_preview = nullptr;
    QWidget* m_settings = nullptr;
    QPushButton* m_more = nullptr;        // «Добавить ещё один»
    QLabel* m_note = nullptr;
    QPushButton* m_consent = nullptr;
    QStackedWidget* m_bottom = nullptr;   // пометка | «… убран с панели · Вернуть»
    QLabel* m_undoText = nullptr;
    QPushButton* m_undo = nullptr;
    QPushButton* m_done = nullptr;

    QHash<QString, int> m_placed;         // что стоит на панели: id → ширина
    QHash<QString, int> m_span;           // какая ширина показана в окне
    QSet<QString> m_touched;              // ширину выбрали здесь
    QSet<QString> m_listed;               // что было на панели, когда включили фильтр: строки не пропадают из-под руки
    QString m_shown;                      // из чего собраны настройки справа
    QString m_undoId;
    bool m_onlyPlaced = false;
    bool m_keyRing = false;               // фокус списка пришёл с клавиатуры
    int m_state = 0;                      // отпечаток признаков «есть на этом ПК» (опрос раз в секунду)
};
