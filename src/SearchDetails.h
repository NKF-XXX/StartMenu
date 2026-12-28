#pragma once
#include <QHash>
#include <QList>
#include <QWidget>

#include "Config.h"
#include "FileSearch.h"
#include "RecentProjects.h"

class IconCache;

// Правая часть поиска: что выбрано, что с ним можно сделать и (у Unreal и After Effects) недавние проекты.
// Клавиатура: → из списка — сюда, стрелки — по кнопкам и проектам, Enter — выполнить, ← или Esc — обратно.
class SearchDetails : public QWidget
{
    Q_OBJECT
public:
    enum class Type { None, Window, App, Setting, Project, Calc, Timer, Command, Files, Web, Document };
    enum class Action { Open, Pin, Admin, Folder, CopyPath };

    explicit SearchDetails(IconCache* icons, QWidget* parent = nullptr);

    void setItem(const Item& item, Type type, const RecentProjects::Project& project = {}, const FileSearch::Hit& file = {});
    void clear() { setItem({}, Type::None); }
    void refresh();                    // обновились недавние проекты
    bool enter();                      // взять фокус клавиатуры; false — нечего выбирать
    void leave();
    bool hasKeys() const { return m_focus >= 0; }
    bool key(int key);                 // false — клавиша не наша
    void activate(int index);          // кнопки по порядку, за ними проекты

    // Для самопроверки
    QList<Action> actions() const { return m_actions; }
    int projectCount() const { return int(m_projects.size()); }
    int focusIndex() const { return m_focus; }

signals:
    void launched();
    void notFound(const QString& name);
    void menuCommand(const QString& path); // команда самого меню — выполняет окно меню
    void pinRequested(const Item& item);
    void keysChanged();

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    void layout();
    int count() const { return int(m_actions.size() + m_shown); }
    int at(const QPoint& pos) const;
    QString label(Action a) const;
    QString subtitle() const;
    void pin();

    IconCache* m_icons;
    Item m_item;
    Type m_type = Type::None;
    RecentProjects::Project m_project;
    FileSearch::Hit m_file;            // найденный файл: дата и размер
    QString m_location;                // exe программы или файл
    int m_windows = 0;                 // открытых окон у программы
    QList<Action> m_actions;
    QList<RecentProjects::Project> m_projects;
    QList<QRect> m_rects;              // кнопки, затем строки проектов
    QRect m_head, m_preview, m_projectsHead;
    int m_shown = 0;                   // сколько проектов помещается
    int m_focus = -1;
    int m_hover = -1;
};
