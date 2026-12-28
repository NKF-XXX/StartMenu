#pragma once
#include "ClaudeHooks.h"
#include "MenuPane.h"
#include "TaskbarWindow.h"
#include <QImage>
#include <QVariantAnimation>
#include <QWidget>

// Список сессий Claude Code над его значком: проект, состояние и сколько оно длится. Показывается по наведению, фокус не берёт.
class ClaudeList : public QWidget
{
    Q_OBJECT
public:
    static constexpr int MaxRows = 6;
    ClaudeList(const TaskbarLook& look, const QList<ClaudeSessions::Session>& list);

    void setSessions(const QList<ClaudeSessions::Session>& list);
    void setLook(const TaskbarLook& look) { m_look = look; }
    void showAbove(const QRect& anchor);   // глобальные логические px
    void hideNow();
    bool containsCursor() const;
    QImage snapshot(int hover, qint64 now); // для --render-taskbar
    static void paintMark(QPainter& p, const QPointF& c, ClaudeSessions::What w);

signals:
    void chosen();
    void left();

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override;

private:
    int rows() const { return static_cast<int>(qMin<qsizetype>(m_list.size(), MaxRows)); }
    QRect rowRect(int i) const;
    QFont font(int px, bool number, bool bold = false) const;
    void place();
    void paint(QPainter& p, qint64 now);
    int edge() const { return m_look.menuStyle ? 0 : 6; } // поле под тень
    MenuPane m_pane;

    TaskbarLook m_look;
    QList<ClaudeSessions::Session> m_list;
    QRect m_anchor;
    int m_hover = -1;
    bool m_closing = false;
    QVariantAnimation m_fade;
};
