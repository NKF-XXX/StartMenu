#pragma once
#include <QHash>
#include <QPixmap>
#include <QWidget>

#include "ClipboardStore.h"
#include "Glide.h"

// Список истории буфера обмена (вид меню, как «Все приложения»).
// Клик / Enter — вставить в окно, где был курсор до открытия меню; ПКМ — скопировать, закрепить, удалить.
class ClipboardView : public QWidget
{
    Q_OBJECT
public:
    explicit ClipboardView(QWidget* parent = nullptr);
    void reload();
    void moveSelection(int dy);
    void activateSelected();
    int count() const { return int(m_items.size()); }
    // Для --selftest-menu
    int scrollPos() const { return m_scroll; }
    int scrollTarget() const { return m_glide.target; }
    bool gliding() const { return m_ticker.active(); }

    // Меню записи — общее со виджетом «Буфер обмена». Копирование, закрепление и удаление делает само,
    // вставку отдаёт вызвавшему
    enum class Chosen { Nothing, Paste, Copied, Changed };
    static Chosen execEntryMenu(QWidget* parent, const ClipboardStore::Entry& entry, const QPoint& global);

signals:
    void pasteRequested(const ClipboardStore::Entry& entry); // вставить в предыдущее окно
    void busyChanged(bool busy);

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    int rowAt(const QPoint& pos) const;
    QRect rowRect(int i) const;
    QRect clearRect() const;
    int rowHeight(int i) const;
    int rowTop(int i) const;      // место строки от начала списка
    int maxScroll() const;
    void ensureVisible(int i);
    QPixmap thumb(const ClipboardStore::Entry& e);

    QList<ClipboardStore::Entry> m_items;
    QStringList m_previews;           // первые 400 символов каждой записи — для отрисовки
    QHash<QString, QPixmap> m_thumbs;
    int m_hover = -1, m_selected = 0;
    bool m_clearHover = false;
    int m_scroll = 0;   // то, что нарисовано сейчас
    int m_wheel = 0;    // недокрученный остаток колеса
    Glide m_glide;      // цель — всегда начало строки, доезд плавный
    FrameTicker m_ticker;
    void jumpScroll(int y);
};
