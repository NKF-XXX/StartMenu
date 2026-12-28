#pragma once
#include "WidgetBase.h"
#include "../ClipboardStore.h"

#include <QFileSystemWatcher>
#include <QHash>
#include <QPixmap>
#include <QTimer>

// Виджет «Буфер обмена»: последние записи истории (текст, картинки, файлы). Клик по записи кладёт её обратно в буфер
// и шлёт pasteRequested (меню может вставить её в прошлое окно, как делает ClipboardView).
// Обновляется, когда трей переписывает файл истории (QFileSystemWatcher), а не по таймеру.
class ClipboardWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit ClipboardWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("clipboard"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override { return QSize(DefaultWidth, 340); }
    QSize minSize() const override { return QSize(220, 140); }

    void setTestItems(const QList<ClipboardStore::Entry>& items);   // для снимков: подставные записи

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    FoldInfo foldInfo() const override;
    QRect foldHeader() const override;

    static void enableHistory();      // «Включить» в выключенном виде: та же настройка, что в параметрах
    static QStringList selfTest();    // --selftest-menu; настройки — только во временном файле

signals:
    void pasteRequested(const ClipboardStore::Entry& entry);   // запись уже в буфере; меню может нажать Ctrl+V в прошлом окне

protected:
    void paintContent(QPainter& p) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void tileLiveChanged(bool on) override;
    bool headerAt(const QPoint& local) const override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void reload();
    void watch();
    int rowHeight(int i) const;
    QRect rowRect(int i) const;       // с учётом прокрутки; пусто — не видна
    int fitFrom(int first, int* used = nullptr) const;
    int maxScroll() const;
    QRect listRect() const;
    QRect clearRect() const;
    int rowAt(const QPoint& pos) const;
    bool enabled() const;
    QPixmap thumb(const ClipboardStore::Entry& e, const QSize& box);

    QList<ClipboardStore::Entry> m_items;
    QStringList m_previews;
    QHash<QString, QPixmap> m_thumbs;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QTimer m_flashTimer;
    int m_hover = -1;
    bool m_clearHover = false;
    bool m_flash = false;     // «Скопировано» вместо заголовка
    int m_scroll = 0;    // номер первой видимой записи
    int m_wheel = 0;     // недокрученный остаток колеса
    int m_pressed = -1;       // запись под нажатой кнопкой (-2 — «Очистить»)
};
