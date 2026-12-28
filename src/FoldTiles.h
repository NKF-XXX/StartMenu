#pragma once
#include <QAbstractButton>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QList>
#include <QMouseEvent>
#include <QPixmap>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

class WidgetBase;
class FoldTip;

// Свёрнутые виджеты: квадратики над меню, под меню или кнопками в нижней строке, и полёт между виджетом и квадратиком.
// Кто свёрнут и где стоит меню, решает StartWindow; здесь — раскладка ряда, сами квадратики и карточка полёта.

// Что показывает квадратик
struct FoldInfo
{
    QString value;         // не длиннее пяти знаков
    QString sub;           // вторая строка (часы: дата) — тогда значка нет
    bool alert = false;    // сигнал: звук выключен, нагрузка, лимит
    bool dim = false;      // стоит на паузе
    qreal bar = -1;        // 0..1 — полоска снизу
    qreal level = -1;      // 0..1 — полоска на 0,8 с, пока крутят колесо
    QImage cover;          // обложка вместо значка
    QString tip;           // полное значение для подсказки

    bool operator==(const FoldInfo& o) const
    {
        return value == o.value && sub == o.sub && alert == o.alert && dim == o.dim && qAbs(bar - o.bar) < 0.004 && qAbs(level - o.level) < 0.004
               && cover.cacheKey() == o.cover.cacheKey() && tip == o.tip;
    }
};

namespace FoldLayout
{
    // Settings::widgetFold
    enum Place { Above = 0, Below = 1, Status = 2, Line = 3 };

    constexpr int FoldMs = 320, UnfoldMs = 360, FarMs = 400;   // скорость 140 в настройках
    QEasingCurve moveCurve();                            // общая кривая карточки, меню и ряда
    constexpr int Cell = 48, Gap = 8, Step = Cell + Gap;
    constexpr int ChipW = 60, ChipH = 28, ChipGap = 4;   // кнопка в нижней строке: нажимается 28 px, видна плашка 22

    int rowsFor(int left, int right, int width);         // сколько рядов нужно
    int reserve(int rows);                               // сколько места они занимают вместе с зазором до меню

    // Меню с учётом места под ряд: base — где меню стоит без ряда. «Под меню» — поднимается, нигде не вылезает за area
    QRect menuWithRow(const QRect& base, const QRect& area, int rows, bool below, int margin, bool hang = false); // hang — меню висит от верхнего края

    struct Cells
    {
        QList<QRect> left, right;
        QRect strip;                                     // окно ряда
    };
    // menu — где меню будет стоять; busy — что занято над меню или под ним (панель плеера, свободные виджеты).
    // Над меню ряд поднимается выше занятого, если хватает экрана; иначе занятые места пропускаются
    Cells place(const QRect& menu, const QRect& area, bool below, int left, int right, const QList<QRect>& busy);

    // Кнопки в нижней строке: справа налево от rightEdge; не влезают левее leftLimit — уходят в «⋯»
    struct Chips
    {
        QList<QRect> cells;                              // видимые, слева направо
        QRect more;                                      // «⋯» (пусто — всё поместилось)
    };
    Chips chips(int count, int leftLimit, int rightEdge, int top);

    QRectF mix(const QRectF& a, const QRectF& b, qreal t);
}

// Один квадратик (или кнопка нижней строки)
class FoldTile : public QAbstractButton
{
    Q_OBJECT
public:
    FoldTile(const QString& id, WidgetBase* w, bool chip, QWidget* parent);

    QString id() const { return m_id; }
    void refresh(bool force = false);      // перечитать значение у виджета
    void setBackdrop(const QImage& img);
    const QImage& backdrop() const { return m_back; }   // что под квадратиком (своё размытие)
    void setRing(bool on);                 // выбран с клавиатуры
    void flash(qreal from, int ms);        // «встал»: подложка гаснет
    void showLevel();                      // полоска громкости на 0,8 с
    bool wheel(int steps);

    // Содержимое квадратика — его же рисует летящая карточка
    static void paintFace(QPainter& p, const QRectF& r, const WidgetBase* w, const FoldInfo& info, bool chip, bool level);
    static void paintPlate(QPainter& p, const QRect& r, const QImage& backdrop, const QString& id = {});   // фон как у меню; id виджета — его цвет в стиле

signals:
    void pressedAt(const QString& id, const QPoint& global);   // нажали и отпустили: раскрыть
    void menuAt(const QString& id, const QPoint& global);

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void setHot(bool on);
    void showTip();

    QString m_id;
    QPointer<WidgetBase> m_w;
    bool m_chip;
    FoldInfo m_info;
    QImage m_back;
    bool m_ring = false, m_drop = false;
    qreal m_hot = 0, m_flash = 0;
    int m_wheel = 0;
    QVariantAnimation m_hotAnim, m_flashAnim;
    QTimer m_levelTimer, m_tipTimer;
};

// Ряд квадратиков: одно окно (над меню и под меню) или полоса внутри меню (нижняя строка)
class FoldRow : public QWidget
{
    Q_OBJECT
public:
    FoldRow(QWidget* owner, bool chips);

    struct Item
    {
        QString id;            // пустой — «⋯»
        WidgetBase* w = nullptr;
        QRect rect;            // на экране
        bool flying = false;   // карточка ещё в пути: место занято, квадратика не видно
    };
    // anchor — левый верх меню: ряд едет вместе с ним, и это не перестановка
    void place(const QRect& strip, const QPoint& anchor, const QList<Item>& items, bool animate);
    QRect tileRect(const QString& id) const;       // где квадратик сейчас (на экране); нет — пусто
    FoldTile* tile(const QString& id) const { return m_tiles.value(id); }
    QList<QRect> tileRects() const;
    void setRing(const QString& id);               // пустой — снять
    bool backdropFits(const QRect& strip) const;
    void prepareBackdrop(const QRect& strip);      // самого ряда на снимке быть не должно
    void clearAndHide();
    void dropBackdrop();

signals:
    void pressedAt(const QString& id, const QPoint& global);
    void menuAt(const QString& id, const QPoint& global);
    void moreAt(const QPoint& global);

protected:
    void paintEvent(QPaintEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void step();
    void updateBackdrops();

    bool m_chips;
    QHash<QString, FoldTile*> m_tiles;
    QHash<QString, QRect> m_from, m_to, m_now;     // на экране
    QPoint m_anchor;
    QVariantAnimation m_move;
    QTimer m_poll;
    QImage m_backdrop, m_sharp;
    QRect m_grabbed;
};

// Подсказка квадратика: первая строка — полное значение, вторая — что делают колесо и средняя кнопка
class FoldTip : public QWidget
{
public:
    static void show(QWidget* tile, const QString& head, const QString& hint);
    static void hideFor(QWidget* tile);
    static bool warm();                            // подсказка только что была видна — следующую показываем сразу
    static QImage renderForTest(QWidget* owner, const QString& head, const QString& hint);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    explicit FoldTip(QWidget* owner);
    void setText(const QString& head, const QString& hint);
    QString m_head, m_hint;
    QPointer<QWidget> m_tile;
};

// Карточка полёта: снимок виджета сжимается в квадратик или вырастает из него. Окно не меняет размер каждый кадр —
// карточка рисуется внутри. Ещё 500 мс после нажатия держит точку нажатия: второй щелчок двойного клика
// не должен попасть ни в соседа, ни мимо меню.
class FoldFlight : public QWidget
{
    Q_OBJECT
public:
    FoldFlight(QWidget* owner, const QString& id, WidgetBase* w, bool chip);

    void setContent(const QPixmap& content, const QImage& backdrop);
    void setTileBack(const QImage& back) { m_tileBack = back; }              // фон под квадратиком: у места карточка уже выглядит им
    void setUnder(bool on) { m_under = on; }                                 // карточка из глубины стопки: выезжает из-под верхней
    void setBase(qreal opacity);                                             // прозрачность меню
    qreal shown() const { return m_veil; }
    void setGuard(const QPoint& global);                                     // где нажали
    void fly(const QRect& from, const QRect& to, bool folding, int scaleMs);  // scaleMs — скорость анимации из настроек
    void turn(const QRect& to, bool folding, int scaleMs);                   // передумали: с того же места
    void redirect(const QRect& to);                                          // место назначения сдвинулось
    void guardOnly();                                                        // без движения: только второй щелчок
    void landNow();                                                          // карточку убрать (виджет или квадратик уже на месте)
    void finish();                                                           // досрочно, без сигналов

    bool flying() const { return m_flying; }
    bool folding() const { return m_folding; }
    QRect target() const { return m_b.toRect(); }
    QRectF current() const { return m_cur; }
    const QPixmap& content() const { return m_content; }
    void setTimeForTest(int ms);                                             // раскадровка: остановить и встать на ms
    void resumeForTest() { m_anim.resume(); }
    int durationForTest() const { return m_anim.duration(); }
    void paintCard(QPainter& p) const;                                       // в координатах экрана

signals:
    void landed(const QString& id);
    void cardPressed(const QString& id, const QPoint& global);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override { e->accept(); }

private:
    void start(int ms);
    void apply(qreal t);
    void cover();
    void endGuard();

    QString m_id;
    QPointer<WidgetBase> m_w;
    bool m_chip;
    bool m_folding = true, m_flying = false, m_card = false;
    QPixmap m_content;
    QImage m_back, m_tileBack;
    bool m_under = false;
    qreal m_veil = 1, m_veilA = 1, m_base = 1;
    QRectF m_a, m_b, m_cur;
    qreal m_content0 = 1, m_icon0 = 0, m_contentA = 1, m_iconA = 0;
    qreal m_dense = 0, m_denseA = 0;   // плотность подложки в полёте
    QElapsedTimer m_clock;         // для журнала: ровно ли шли кадры
    int m_frames = 0;
    QElapsedTimer m_since;         // от старта: сколько ждали первый шаг и насколько он велик
    qreal m_firstWait = 0, m_firstMove = 0;
    qint64 m_worst = 0;
    qreal m_whole = 1;             // длина пути целиком — чтобы разворот был короче
    int m_scale = 140;
    bool m_faceRight = true, m_faceBottom = false;
    QSizeF m_face{FoldLayout::Cell, FoldLayout::Cell};
    FoldInfo m_info;
    QVariantAnimation m_anim;
    QPoint m_guard;
    bool m_guarded = false;
    QTimer m_guardTimer;
};
