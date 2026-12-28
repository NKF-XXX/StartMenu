#pragma once
#include <QHash>
#include <QIcon>
#include <QList>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QStringList>
#include <functional>

#include "WidgetBase.h"

// Виджет «Полка файлов»: сюда бросают файлы и папки, они лежат ссылками на путь (копий нет),
// их можно перетащить наружу (Проводник, рабочий стол, окно программы) или открыть двойным щелчком.
// Рисуется сам, прокрутка колесом. Хранение: %LOCALAPPDATA%\StartMenu\widgets\shelf.json (только пути, до 60).
class ShelfWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit ShelfWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("shelf"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override { return QSize(300, 320); }
    QSize minSize() const override { return QSize(220, 160); }

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    FoldInfo foldInfo() const override;
    QString foldHint() const override;
    bool foldDrop(const QMimeData* mime, bool commit) override;
    QRect foldHeader() const override;

    static QStringList selfTest();   // --selftest-menu; полка и файлы — только во временной папке

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void foldMenu(QMenu& menu) override;
    void showEvent(QShowEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    struct Item
    {
        QString path;       // с прямыми слешами
        bool exists = true;
    };

    static QString file();           // shelf.json (самопроверка подставляет свой)
    static QStringList menuTexts(bool exists);
    void load();
    void edit(const std::function<bool(const QString&, QStringList*)>& op);
    void setPaths(const QStringList& paths);
    void reloadIfChanged();
    void refreshExists();
    void applyExists(const QStringList& paths, const QList<bool>& res);
    QIcon iconFor(const Item& it);
    QRect listRect() const;
    QRect removeRect(int row) const;
    int rowAt(const QPoint& pt) const;
    int maxScroll() const;
    int rowH() const;
    int shownRows() const;
    void removeAt(int i);
    void removePath(const QString& path);
    void clearAll();
    void addFrom(const QMimeData* mime);
    void startDrag(int i);

    static inline QString s_testFile;
    QList<Item> m_items;
    QString m_stamp;        // каким мы последний раз видели shelf.json: его правит и панель
    QHash<QString, QIcon> m_icons;
    int m_wheel = 0;   // недокрученный остаток колеса
    int m_scroll = 0;
    int m_hover = -1;
    int m_press = -1;          // строка, на которой нажали (не на «×»)
    int m_pressX = -1;         // строка, на «×» которой нажали
    QPoint m_pressPos;
    bool m_dragOver = false;   // над виджетом тянут файлы
    bool m_ownDrag = false;    // тянем сами из полки
    bool m_checking = false;   // фоновая проверка существования идёт
    bool m_recheck = false;    // пока шла проверка, попросили ещё одну
};
