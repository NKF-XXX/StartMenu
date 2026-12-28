#pragma once
#include <QIcon>
#include <QHash>
#include <QList>
#include <QRect>
#include <QTimer>
#include <QUrl>

#include "WidgetBase.h"

// Виджет «Недавние файлы и папки»: вкладка «Недавние» (ярлыки из %APPDATA%\Microsoft\Windows\Recent, до 30)
// и вкладка «Папки» (быстрые папки пользователя). Рисуется сам, прокрутка колесом.
// Список читается при показе и раз в 20 с, пока виджет виден.
class RecentWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit RecentWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("recent"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }   // заголовок рисует основа
    QSize defaultSize() const override { return QSize(300, 360); }
    QSize minSize() const override { return QSize(220, 160); }

    void setTestState(int tab);   // для снимков: подставные файлы

    // свёрнутый вид
    QString foldTitle() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    void foldChanged(bool folded) override;
    void asleepChanged(bool asleep) override;

    static QStringList selfTest();   // --selftest-menu; выдуманные пути, диск не читается

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    struct Row
    {
        QString name;
        QString sub;       // папка (для «Недавних») или путь (для «Папок»)
        QString when;      // «сегодня» / «вчера» / дата; у папок пусто
        QString iconKey;   // путь для кеша значков
        QUrl url;          // что открыть
        qint64 mtime = 0;  // время ярлыка (unix-секунды), из него считается «when»
        bool trash = false;
    };

    void reload();
    void applyRecent(const QList<Row>& rows);
    void buildFolders();
    QIcon iconFor(const Row& r);
    QRect listRect() const;
    QRect tabRect(int i) const;
    int rowAt(const QPoint& pt) const;
    int maxScroll() const;
    int rowH() const;
    int shownRows() const;
    void startDrag(const Row& r);
    static QString emptyText(int tab);
    const QList<Row>& rows() const { return m_tab == 0 ? m_recent : m_folders; }

    QTimer m_timer;
    QList<Row> m_recent, m_folders;
    QHash<QString, QIcon> m_icons;
    bool m_loading = false;   // фоновое чтение списка ещё идёт
    int m_tab = 0;
    int m_wheel = 0;   // недокрученный остаток колеса
    int m_scroll = 0;
    int m_hover = -1;      // строка под курсором (>=0) или вкладка (-2 - индекс)
    QPoint m_pressPos;
    int m_press = -1;      // что нажато: строка, -2 - вкладка, -1 - ничего
};
