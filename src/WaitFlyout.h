#pragma once
#include "Flyout.h"
#include "WaitLogic.h"

#include <QPixmap>

// Список «Ждёт вас» над островом
class WaitFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int InnerW = 356, RowH = 44, MaxRows = 7;
    WaitFlyout(const TaskbarLook& look, const QList<PanelWait::Item>& list, const std::function<QPixmap(const PanelWait::Item&)>& icon);
    void setItems(const QList<PanelWait::Item>& list);
    QImage snapshot(int hover);                  // для --render-taskbar

signals:
    void opened(const PanelWait::Item& it);      // строку открыли
    void again(const PanelWait::Item& it);       // «+5 мин» у таймера, «Готово» у напоминания
    void removed(const PanelWait::Item& it);     // крестик
    void dragOut(const PanelWait::Item& it);     // файл потащили наружу: перетаскивание ведёт панель, окно за это время может закрыться

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    int rows() const { return static_cast<int>(qMin<qsizetype>(m_list.size(), MaxRows)); }
    QRect rowRect(int i) const;
    QRect crossRect(int i) const;
    QRect againRect(int i) const;                // пусто — у строки такой кнопки нет
    int rowAt(const QPoint& pos) const;
    void hover(const QPoint& pos);

    QList<PanelWait::Item> m_list;
    std::function<QPixmap(const PanelWait::Item&)> m_icon;
    int m_hover = -1;
    bool m_cross = false, m_again = false;
    QString m_press;
    bool m_pressCross = false;
    QPoint m_pressPos;
    QTimer m_minute;
};
