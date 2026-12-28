#pragma once
#include "GlassPane.h"
#include "MenuPane.h"
#include "PanelShelf.h"
#include <QElapsedTimer>
#include <QList>
#include <QImage>
#include <QPixmap>
#include <QRect>
#include <QSize>
#include <QString>
#include <QWidget>

class QTimer;
class QVariantAnimation;

// Окно с живыми превью окон одной программы (как в панели задач Windows 11).
// Миниатюры рисует DWM (DwmRegisterThumbnail) — в чужие процессы ничего не внедряется.
class TaskbarPreview : public QWidget
{
    Q_OBJECT
public:
    struct Entry
    {
        quintptr hwnd = 0;
        QString title;
        QPixmap icon;
    };

    // Запомнить кадр окна, пока оно развёрнуто (не чаще раза в 3 с): свёрнутое окно DWM показать не может
    static void remember(quintptr hwnd, int everyMs = 3000); // не чаще, чем раз в everyMs

    explicit TaskbarPreview(QWidget* parent = nullptr);
    ~TaskbarPreview() override;

    // Показать над якорем (глобальные логические px: кнопка программы). Уже показано — обновить без мигания.
    void showFor(const QList<Entry>& windows, const QRect& anchorGlobal);
    void hideNow();
    static QImage snapshot(); // для --render-taskbar: без окна на экране
    bool containsCursor() const;
    // Окно закрылось (или закрывается): его карточка плавно гаснет, остальные съезжают, превью сжимается; последняя — превью гаснет целиком
    void removeWindow(quintptr hwnd);

signals:
    void windowChosen(quintptr hwnd);   // клик по миниатюре
    void closeRequested(quintptr hwnd); // клик по крестику или средний клик; окно закрывает хозяин
    void dragHeld(quintptr hwnd);       // файл подержали над миниатюрой
    void leftPreview();                 // курсор был над превью, ушёл и не вернулся за 250 мс

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void moveEvent(QMoveEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    bool event(QEvent* e) override;

private:
    struct Card
    {
        Entry e;
        QRect rect;            // вся карточка (логические px окна)
        QRect thumb;           // область миниатюры
        QRect close;           // крестик
        void* dwm = nullptr;   // HTHUMBNAIL; nullptr — не зарегистрирована
        QSize src;             // последний известный размер исходного окна
        QPixmap snap;          // снимок свёрнутого окна (PrintWindow), если удалось
        bool snapTried = false;
        bool useIcon = false;  // вместо миниатюры рисуем значок (окно свёрнуто / кадра нет)
        qreal fade = 1;        // своя прозрачность карточки 0…1 (уходящая гаснет)
    };

    int cardAt(const QPoint& p) const;
    void dragOver(const QPoint& p);
    void dragEnd();
    void layoutCards();
    static void cardGeom(Card& c, const QRect& r); // крестик и миниатюра по прямоугольнику карточки
    void morphStep(qreal t);
    void finishMorph();
    QPoint placeFor(const QRect& anchor, const QSize& size) const;
    void registerThumbs();
    void unregisterThumbs();
    void applyThumb(Card& c, bool force);
    void applyAllThumbs(bool force);
    void onWatch();
    void setHover(int card, bool onClose);
    void peekAt(int card);         // показать окно карточки поверх остальных, пока на неё навели; -1 — вернуть как было
    void peekNow(quintptr hwnd);
    void applyWindowStyle();

    QList<Card> m_cards;
    QSize m_size;
    int m_hover = -1;
    bool m_hoverClose = false;
    PanelDrag::Hold m_dragHold;    // файл держат над миниатюрой
    QTimer* m_dragTimer = nullptr;
    QElapsedTimer m_dragClock;
    int m_pressCard = -1;
    QTimer* m_peekTimer = nullptr;
    quintptr m_peekWant = 0;       // чьё окно хотим показать
    quintptr m_peekOn = 0;         // чьё окно показано сейчас
    bool m_pressClose = false;
    int m_alpha = 255;             // прозрачность миниатюр DWM (на время проявления растёт 0..255)
    bool m_entered = false;        // курсор хоть раз был над превью с момента показа
    bool m_leftSent = false;
    QElapsedTimer m_outSince;
    QTimer* m_watch = nullptr;
    QVariantAnimation* m_fade = nullptr;
    MenuPane m_pane;               // фон меню «Пуск»
    GlassPane m_glass;             // стиль «Стекло»: экран над панелью, снят перед показом
    QPoint m_basePos;              // место окна без сдвига анимации
    qreal m_curT = 1;              // текущий прогресс проявления 0…1
    bool m_closing = false;        // идёт быстрое исчезновение, потом hide()
    bool animated() const;         // анимации включены (настройка и система)
    QRect m_anchor;                // кнопка программы (глобальные px): по ней ставим сжимающееся превью
    QVariantAnimation* m_morph = nullptr; // карточка ушла: остальные съезжают, окно сжимается
    QList<QRect> m_morphFrom, m_morphTo;  // места оставшихся карточек до и после
    QSize m_morphFromSize;
    QPoint m_morphFromPos;
    QList<Card> m_gone;            // уходящие карточки (гаснут на своём месте экрана)
    QList<QPoint> m_goneOrigin;    // левый верх окна, когда карточка ушла (держим её на месте экрана)
};
