#pragma once
#include <QHash>
#include <QJsonArray>

#include "WidgetBase.h"

class ClickWatch;

// Виджет «Свои островки»: все островки человека карточками в меню. Сценарий исполняет панель (IslandLink), здесь — вид и нажатия.
class IslandsWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit IslandsWidget(QWidget* owner);
    ~IslandsWidget() override;

    static QString widgetId() { return QStringLiteral("islands"); }
    static QString widgetTitle();
    static QList<QRect> cells(const QRect& area, int count); // места карточек; меньше count — остальные не поместились
    static QStringList selfTest();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }
    QSize defaultSize() const override;
    QSize minSize() const override { return QSize(132, 60); }
    void settingsReloaded() override;
    void setDemo(const QStringList& folders); // для снимков

    QString foldSummary() const override;
    FoldInfo foldInfo() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    bool wheelIsOwn(const QPoint& local) const override;

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void tileLiveChanged(bool on) override;
    void asleepChanged(bool asleep) override;
    bool event(QEvent* e) override;

private:
    void reload(bool ask);
    void live(bool on);
    QRect area() const;
    int at(const QPoint& pos) const;     // номер карточки; -1 — мимо
    void setHover(int i);
    void clicked(const QPoint& pos);
    void showMenu(const QString& folder, const QJsonArray& items);
    void drawCard(QPainter& p, const QRect& r, const QString& folder, bool hot) const;

    ClickWatch* m_click = nullptr;
    QStringList m_folders;
    int m_hover = -1, m_drop = -1, m_wheel = 0;
    bool m_demo = false, m_live = false, m_asked = false;
};
