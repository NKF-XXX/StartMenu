#pragma once
#include <QFont>
#include <QList>
#include <QWidget>

#include "Config.h"
#include "Glide.h"
#include "HoverFade.h"

class IconCache;
class QMenu;

// Список приложений колонками (как «Все приложения»), он же — результаты поиска.
// Один виджет, рисуется в paintEvent; листается колесом вбок.
class AppList : public QWidget
{
    Q_OBJECT
public:
    explicit AppList(IconCache* icons, QWidget* parent = nullptr);

    // sections: перед элементом с этим индексом — заголовок раздела (поиск: «Лучшее совпадение», «Приложения»…).
    // Поиск: best — элемент, который рисуется крупно (с подписью bestSub), wide — колонки пошире.
    void setItems(QList<Item> items, bool letterHeaders, const QString& title,
                  const QList<QPair<int, QString>>& sections = {}, const QStringList& highlight = {},
                  int best = -1, const QString& bestSub = {}, bool wide = false, int plainFrom = -1); // с plainFrom букв нет
    void moveSelection(int dx, int dy);
    void activateSelected();
    bool menuForSelected();              // Menu / Shift+F10
    void selectItem(int item);           // выбрать элемент и показать его (поиск: Ctrl+1…4)
    int selectedItem() const { return m_selected; }
    // Поиск с правой частью: одна колонка, листается по вертикали (задаётся до setItems)
    void setSingleColumn(bool on);
    bool singleColumn() const { return m_single; }
    // Поиск: с этого элемента — строки «продолжить поиск» (значок линией вместо программы, у первой — клавиша)
    void setLinks(int first, const QString& key);
    // Поиск: с этого элемента — найденные файлы (значок по типу, справа папка, своё меню); needle — что подсветить
    struct FileRow
    {
        QString folder;
        bool dir = false;
    };
    void setFiles(int first, const QList<FileRow>& rows, const QString& needle);
    // Пришли файлы, список уже на экране: прокрутка и нажатие не сбиваются, выбранной становится select
    void updateItems(QList<Item> items, const QList<QPair<int, QString>>& sections, const QStringList& highlight,
                     int best, const QString& bestSub, int select);
    QList<Item> items() const { return m_items; }
    int count() const { return int(m_items.size()); }
    // Для --selftest-menu
    int scrollPos() const { return m_scroll; }
    void restoreScroll(int x) { setScroll(x); } // список пересобран, место то же
    int scrollTarget() const { return m_glide.target; }
    bool gliding() const { return m_ticker.active(); }
    qreal litForTest(int item) const { return m_hoverFade.at(rowOfItem(item)); }

signals:
    void launched();
    void notFound(const QString& name);  // файла программы нет
    void menuCommand(const QString& path); // команда самого меню («Новая группа»): выполняет окно меню, оно не закрывается
    void pinRequested(const Item& item, int g, int tab); // см. Workspace::pinItem
    void hideRequested(const Item& item, bool hide); // убрать из «Все приложения» / вернуть
    void selectionChanged(int item);
    void dragRequested(const Item& item); // потянули строку — её можно бросить в группу плиток
    void busyChanged(bool busy);

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    struct Row
    {
        int item = -1;         // -1 — заголовок-буква
        QString letter;
        QRect rect;            // в координатах содержимого (без прокрутки)
    };
    void relayout();
    void setHover(int row);
    void rehover();            // список прокрутили — подсветка у той строки, что теперь под курсором
    void repaintRow(int row);
    int rowAt(const QPoint& view) const;
    int rowOfItem(int item) const;
    void setScroll(int x);
    void scrollAnimated(int x);
    void ensureVisible(int item);
    void itemMenu(int item, const QPoint& globalPos);
    void launch(const Item& item, bool admin = false);
    bool isFile(int item) const { return m_fileFirst >= 0 && item >= m_fileFirst && item < m_fileFirst + m_files.size(); }
    void fileMenu(int item, const QPoint& globalPos);
    void addPinMenu(QMenu& menu);            // «Закрепить в группе»

    IconCache* m_icons;
    QFont m_font;
    QFont m_headerFont;
    QList<Item> m_items;
    QList<Row> m_rows;
    QString m_title;
    QList<QPair<int, QString>> m_sections;
    QStringList m_highlight;
    bool m_letters = false;
    bool m_single = false;
    int m_contentH = 0;
    int m_links = -1;
    int m_plainFrom = -1;
    QString m_linkKey;
    int m_fileFirst = -1;
    QList<FileRow> m_files;
    QString m_needle;
    QPoint offset() const { return m_single ? QPoint(0, m_scroll) : QPoint(m_scroll, 0); }
    int maxScroll() const;
    int m_contentW = 0;
    int m_best = -1;           // элемент, нарисованный крупно
    QString m_bestSub;
    bool m_wide = false;
    int m_colW = 270;          // ширина колонки (в поиске шире)
    int colW() const { return m_colW; }
    int m_scroll = 0;
    QRect barHandle() const;            // полоса прокрутки: её можно тянуть мышью
    bool onBar(const QPoint& pos) const;
    bool m_barDrag = false, m_barHot = false;
    int m_barGrab = 0;
    int m_hover = -1;          // строка
    int m_pressed = -1;        // строка
    int m_selected = -1;       // элемент
    QPoint m_pressPos;
    QPoint m_mouse;            // где курсор над списком
    bool m_mouseIn = false;
    HoverFade m_hoverFade{this, [this](int row) { repaintRow(row); }};
    Glide m_glide;             // плавная прокрутка: m_scroll — то, что нарисовано сейчас
    FrameTicker m_ticker;
};
