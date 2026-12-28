#pragma once
#include <QStringList>
#include <QWidget>

#include <functional>

#include "HoverFade.h"

// Недавние запросы поиска (recent-searches.json рядом с настройками). Запоминается только запрос, по которому
// что-то открыли; файл остаётся на этом компьютере.
namespace RecentQueries
{
    constexpr int Max = 6;
    QStringList load();
    void add(const QString& query);          // наверх списка; повтор без учёта регистра не плодится
    void remove(const QString& query);
    void clear();
    void setTestPath(const QString& file);   // самопроверки и снимки: только временный файл; пусто — настоящий
    bool testing();
}

// Список под пустым полем поиска: щелчок ищет снова, крестик убирает строку, «Очистить» — все
class QueryList : public QWidget
{
    Q_OBJECT
public:
    explicit QueryList(QWidget* parent);

    void reload();
    int count() const { return int(m_items.size()); }
    int fullHeight() const;                  // 0 — показывать нечего
    void setPlate(bool on);                  // своя подложка: список лежит поверх плиток
    // Рисует фон меню в координатах окна: подложка — то же стекло, что и всё меню
    void setMenuBack(std::function<void(QPainter&)> paint) { m_menuBack = std::move(paint); }
    bool key(int key);                       // true — клавиша обработана
    int selected() const { return m_selected; }
    QRect rowRect(int i) const;
    QRect crossRect(int i) const;
    QRect clearRect() const;

signals:
    void picked(const QString& query);
    void changed();                          // строк стало меньше
    void pressedOutside(const QPoint& global);

protected:
    bool event(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    enum { ClearPart = 1000, CrossPart = 100 };   // строка — её номер, крестик — CrossPart + номер
    int partAt(const QPoint& pos) const;
    void hoverAt(const QPoint& pos);
    void removeRow(int i);

    QStringList m_items;
    bool m_plate = false;
    std::function<void(QPainter&)> m_menuBack;
    int m_selected = -1;
    int m_hover = -1, m_pressed = -1;
    HoverFade m_fade{this, [this](int) { update(); }};
};
