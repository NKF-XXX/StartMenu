#pragma once
#include "Ask.h"
#include <QList>
#include <QPixmap>
#include <QSet>
#include <QStringList>
#include <functional>

#include "Config.h"

class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;

// Выбор программ без окна: что показано, что отмечено. Список программ приходит снаружи
class AppChoice
{
public:
    struct Entry
    {
        Item item;
        QString name;                  // как показывать
        bool service = false;          // справка, сайт, деинсталлятор — внизу за строкой «Служебные»
        bool present = false;          // уже есть: не отмечается
    };
    enum class Row { RecentHead, AllHead, ServiceHead, Fold, App };
    struct Line
    {
        Row type = Row::App;
        int app = -1;
    };

    AppChoice() = default;
    AppChoice(const QList<Entry>& apps, const QList<Item>& recent);

    const QList<Entry>& apps() const { return m_apps; }
    const QString& query() const { return m_query; }
    void setQuery(const QString& q) { m_query = q.trimmed(); }
    bool serviceOpen() const { return m_open; }
    void setServiceOpen(bool on) { m_open = on; }
    int serviceCount() const;
    QList<Line> lines() const;         // строки списка: заголовки и программы
    bool toggle(int app);              // false — уже есть
    bool marked(int app) const { return m_marked.contains(app); }
    const QList<int>& order() const { return m_marked; } // отмеченное — в порядке отметки
    QList<Item> result() const;

private:
    QList<Entry> m_apps;
    QList<int> m_recent, m_marked;
    QString m_query;
    bool m_open = false;
};

// Окно «Добавить программы»: поиск, один список с галочками, полоса отмеченного, «Добавить (N)». Размер постоянный
class AppChooser : public Ask::Window
{
    Q_OBJECT
public:
    // present — подпись у того, что уже есть («уже в группе»); icon — настоящий значок (пусто — буквы); room — место на экране
    AppChooser(QWidget* parent, const QString& title, const QString& present, const AppChoice& choice,
               std::function<QPixmap(const Item&)> icon, const QSize& room);

    QList<Item> result() const { return m_choice.result(); }
    void setQuery(const QString& q);
    void toggle(int app);
    void setNote(const QString& text); // строка внизу, пока ничего не отмечено
    void setAction(const QString& text) { m_action = text; updateBar(); } // вместо «Добавить (N)»
    static QStringList selfTest();

protected:
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    static QString ownStyle();
    void rebuild();
    void refreshRows();
    void updateBar();
    void retab();
    void step(int dir);
    void activate(int row);            // отметить строку или раскрыть «Служебные»
    void tryAccept();

    AppChoice m_choice;
    QString m_present, m_action;
    std::function<QPixmap(const Item&)> m_icon;
    QList<QIcon> m_icons;
    int m_loaded = 0, m_rowH = 40;
    bool m_keyRing = false;

    QLineEdit* m_search = nullptr;
    QStackedWidget* m_stack = nullptr; // список | «ничего не найдено»
    QListWidget* m_list = nullptr;
    QPushButton* m_clear = nullptr;
    QWidget* m_bar = nullptr;          // полоса отмеченного
    QHBoxLayout* m_chips = nullptr;
    QLabel* m_hint = nullptr;
    QString m_note;
    QPushButton* m_add = nullptr;
    QPushButton* m_cancel = nullptr;
};
