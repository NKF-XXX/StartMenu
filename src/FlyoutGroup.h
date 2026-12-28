#pragma once
#include <QHash>

#include "Flyout.h"
#include "GroupStack.h"
#include "TrayIcons.h"

class GroupTile;
class AppTile;

// Поповер стопки группы: заголовок «02 Графика   04», вкладки (если их несколько) и плитки 80×72. Клик запускает и закрывает.
class GroupFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int TileW = 80, TileH = 72, TileGap = 4, HeadH = 28, TabsH = 30, MinCols = 3, MaxRows = 5;
    GroupFlyout(const TaskbarLook& look, const GroupStack::Stack& stack);
    static int columnsFor(int count);   // 3…6 колонок: до 4 — пока хватает двух рядов

signals:
    void launched(const Item& item);

protected:
    void paintEvent(QPaintEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    void rebuild();
    void layoutTiles();
    void loadNext();                    // значки — по одному за проход цикла событий: поповер открывается сразу

    GroupStack::Stack m_stack;
    int m_tab = 0, m_folder = -1, m_top = 0, m_cols = MinCols, m_rows = 0;
    QList<QWidget*> m_heads;
    QList<GroupTile*> m_tiles;
    QHash<QString, QPixmap> m_icons;
    QTimer m_load;
};

// «+N» на панели: программы, которым не хватило места, такими же плитками, что у стопки группы.
// Что делать по клику, решает панель (как у самого значка).
class AppsFlyout : public Flyout
{
    Q_OBJECT
public:
    AppsFlyout(const TaskbarLook& look, const QList<AppFace>& apps);

signals:
    void picked(const QString& key, Qt::MouseButton button);

protected:
    void paintEvent(QPaintEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    void layoutTiles();

    QList<AppTile*> m_tiles;
    int m_top = 0, m_cols = GroupFlyout::MinCols, m_rows = 1;
};

class TrayTile;

// Стрелка трея: спрятанные значки сеткой в окошке, как у Windows. Что делать по нажатию, решает панель
class TrayFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int Cell = 40, CellGap = 4;
    using Face = TrayBoxFace;
    TrayFlyout(const TaskbarLook& look, const QList<Face>& faces);
    void setFaces(const QList<Face>& faces); // список сменился, пока окошко открыто
    static int columnsFor(int n);

signals:
    void picked(const TrayApp& app, Qt::MouseButton button, const QRect& tile); // tile — место плитки на экране, логические px

private:
    QList<TrayTile*> m_tiles;
};
