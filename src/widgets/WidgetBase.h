#pragma once
#include <QImage>
#include <QPoint>
#include <QList>
#include <QPointer>

#include "../FloatingPanel.h"
#include "../FoldTiles.h"

class QPainter;
class QVariantAnimation;
class WidgetChevron;
class QTimer;
class QMenu;
class QMimeData;
class WidgetFoldOverlay;
class WidgetStackDots;

// Вид «строка» на рабочем столе: столбики «значение, под ним подпись», как у островка панели
struct RowInfo
{
    struct Col
    {
        QString top, bottom;
    };
    QList<Col> cols;
    bool icon = true;          // значок виджета слева (или обложка)
    QImage cover;
    bool alert = false, dim = false;
    qreal bar = -1;            // 0..1 — полоска снизу
    int button = 0;            // кнопка справа: 1 — играть, 2 — пауза; нажатие — foldMiddle()
};

// Основа любого виджета рядом с меню: фон как у меню (стекло/размытие/цвет), режимы выкл/слева/справа/свободно,
// перетаскивание и растягивание (FloatingPanel). Где стоять и какого размера быть, решает меню (StartWindow::syncWidgets)
// по настройкам Settings::widgetCfg(id()); сам виджет только рисует содержимое.
// Новый виджет: наследник + запись в WidgetRegistry.cpp (см. design/HANDOFF.md, «Виджеты, этап A»).
class WidgetBase : public FloatingPanel
{
    Q_OBJECT
public:
    explicit WidgetBase(QWidget* owner);

    virtual QString id() const = 0;          // как в WidgetRegistry и в settings.json
    virtual QString title() const = 0;       // название на текущем языке
    static constexpr int DefaultWidth = 300; // одна ширина по умолчанию: колонка рядом с меню ровная
    virtual QSize defaultSize() const = 0;   // размер «по содержимому»; меняется — шлите preferredSizeChanged
    virtual QSize minSize() const = 0;       // меньше растянуть нельзя
    virtual bool resizable() const { return true; }
    // Высота «по содержимому» не влезла и урезана до limit: виджет может взять чуть меньше (например, без пустой полстроки)
    virtual int fittedHeight(int limit) const { return limit; }
    // Настройки перечитаны (окно настроек, другой процесс): виджет подстраивает состав и содержимое под Settings
    virtual void settingsReloaded() {}

    // Решение меню: 0 — не показан, 1 — слева, 2 — справа, 3 — свободно; geo — где стоять
    void setPlan(int placement, const QRect& geo);
    int placement() const { return m_placement; }
    QRect plannedGeometry() const { return m_planned; }

    // Для «своего размытия»: снимок экрана под plannedGeometry. Самой панели в этот момент на экране быть не должно.
    void prepareBackdrop(const QRect& menu);
    bool backdropMatches(const QRect& menu) const;   // снимок сделан для того же места и подходящего размера
    void applyEffect();
    // Готовая картинка под виджетом вместо снимка экрана (обои — у виджета на столе); origin — где её левый верх
    void setBackdropImage(const QImage& sharp, const QPoint& origin);

    // Анимация появления: проявление + лёгкий сдвиг от меню. Меню умножает на неё свою прозрачность и сдвигает положение.
    qreal introOpacity() const { return m_intro; }
    qreal opacityFactor() const { return m_veiled ? 0.0 : m_intro * m_ghost; }   // появление и «призрак» при перетаскивании
    QPoint introOffset() const;

    static bool animationsEnabled();   // анимации включены настройкой приложения

    // ---- сворачивание до строки заголовка (у края и свободный; внутри меню — нет) ----
    static constexpr int FoldHeight = 40;
    static constexpr int ChevronReserve = 22;   // сколько места справа в заголовке оставить под шеврон
    int foldReserve() const { return isDocked() || isDesk() || titleH() ? 0 : ChevronReserve; }   // внутри меню и на столе шеврона нет

    // ---- общий заголовок: его рисует основа у виджетов без своего (hasOwnTitle), содержимое занимает body() ----
    static constexpr int TitleH = 28;
    int titleH() const { return !hasOwnTitle() && (!m_docked || m_titled) && titleFits() ? TitleH : 0; }
    QRect body() const { return rect().adjusted(0, titleH(), 0, 0); }
    void setTitled(bool on) { m_titled = on; }   // заголовок нужен и внутри чужого окна (окошко над островком)
    virtual bool hasOwnTitle() const { return true; }
    virtual bool titleFits() const { return height() - TitleH >= minSize().height(); }   // тесно — место важнее
    virtual QString heading() const { return title(); }
    void setFolded(bool on, bool animate);
    bool isFolded() const { return m_folded; }
    bool isFolding() const;            // идёт анимация: окно полной высоты, видна только верхняя часть
    int shownHeight(int full) const;   // сколько из полной высоты full занимает панель сейчас
    void setFoldFocus(bool on);        // выбран с клавиатуры (F6): шеврон виден и в рамке
    virtual bool enterKeys() { return false; }   // выбран, нажали «вниз»: взять клавиатуру внутрь, если там есть что делать
    void landFrom(const QRect& global) { m_landFrom = global; }   // из места, где отпустили, плавно доехать в колонку
    // Что показывать в свёрнутой строке: значок, короткое название и главное значение
    virtual QString foldTitle() const { return title(); }
    virtual QString foldSummary() const { return {}; }
    virtual bool foldAlert() const { return false; }   // значение — сигнал (звук выключен, нагрузка, лимит)
    virtual void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const;
    // Значки для свёрнутой строки, которых нет в Glyphs: циферблат (часы; с кнопкой сверху — таймер) и столбики
    static void paintDialIcon(QPainter& p, const QRectF& r, const QColor& c, bool stem);
    static void paintBarsIcon(QPainter& p, const QRectF& r, const QColor& c);
    static void paintGaugeIcon(QPainter& p, const QRectF& r, const QColor& c);

    // ---- сворачивание в квадратик (Settings::widgetFold): окно спрятано, значение показывает FoldTile ----
    void setTiled(bool on);
    void setTiledUnder(const WidgetBase& top);   // лежал в стопке под top: улетит с его места
    bool isTiled() const { return m_tiled; }
    void setTileLive(bool on);         // меню на экране: обновлять значение
    // Снимок для полёта: содержимое без фона, место и фон под ним в момент сворачивания (пусто — окна не было на экране)
    const QPixmap& foldShot() const { return m_shot; }
    QRect foldShotGeometry() const { return m_shotGeo; }
    const QImage& foldShotBackdrop() const { return m_shotBack; }
    void dropFoldShot();
    QPixmap contentPixmap();
    const QImage& backdropCrop() const { return m_backdropCrop; }
    void dropBackdrop();
    void setVeiled(bool on);           // окно на месте, но прозрачное: вместо него летит карточка
    bool isVeiled() const { return m_veiled; }
    void setDense(bool on);            // стоит поверх края меню: фон плотный
    void setFoldAway(int place, bool toRight);   // куда уйдёт (FoldLayout::Place) — это показывает значок
    QPoint takeTogglePoint();          // где нажали, чтобы свернуть (null — не мышью)
    virtual FoldInfo foldInfo() const;

    // ---- карточка на столе закрыта чужим окном (DeskLayer): окно на месте, но опросы и перерисовка стоят ----
    void setAsleep(bool on);           // true можно звать повторно: перечитанные настройки могли завести таймеры снова
    bool isAsleep() const { return m_asleep; }

    // ---- вид «строка» (только на рабочем столе): та же свёрнутость, но рисуется в две линии ----
    static constexpr int RowHeight = 48;
    void setRow(bool on);
    bool isRow() const { return m_row; }
    QSize rowSize() const;             // ширина — по содержимому
    virtual RowInfo rowInfo() const;   // по умолчанию — из foldInfo()
    virtual QString foldHint() const { return {}; }                 // что делают колесо и средняя кнопка
    virtual bool foldWheel(int steps) { Q_UNUSED(steps); return false; }
    virtual bool foldMiddle() { return false; }
    virtual bool foldDrop(const QMimeData* mime, bool commit) { Q_UNUSED(mime); Q_UNUSED(commit); return false; }
    virtual void foldMenu(QMenu& menu) { Q_UNUSED(menu); }          // быстрые действия сверху в меню правой кнопки
    virtual QRect foldHeader() const { return titleH() ? QRect(0, 1, width(), 34) : QRect(); }                 // строка заголовка, которая нажимается целиком (пусто — только значок)

    // ---- стопка окон: несколько виджетов на одном месте, виден один; точки справа ----
    void setStack(int count, int active);         // count < 2 — не в стопке
    void adoptBackdrop(const WidgetBase& from);   // встаёт на то же место: снимок фона уже есть
    void startFlip(const QPixmap& from, int dir); // звать до показа: прежнее содержимое уезжает, своё приезжает
    void endFlip();
    // Нужно ли колесо самому виджету в этой точке. Нет — листается стопка: широкая полоса справа и заголовок листают всегда
    virtual bool wheelIsOwn(const QPoint& local) const;
    bool eventFilter(QObject* o, QEvent* e) override;

    // «В меню»: host — рабочая область меню; виджет становится её дочерним (не окном) и рисует карточку плитки.
    // nullptr — вернуть отдельным окном рядом с меню. В режиме «в меню» нельзя трогать winId/прозрачность окна.
    void setDocked(QWidget* host);
    bool isDocked() const { return m_docked; }

    // Плавная перестановка колонки: где показать панель прямо сейчас (план меню, если ехать не нужно).
    // allow = false — не ехать плавно (например, меню само растягивают).
    QRect glideGeometry(const QRect& menu, bool allow);

    // Плавное исчезновение (≤140 мс) и скрытие; без анимаций или при перетаскивании — скрывает сразу
    void fadeOutAndHide();
    bool isFadingOut() const;
    void abortFade(bool hideNow);   // отменить исчезновение: hideNow — спрятать сразу, иначе панель остаётся

signals:
    void stackStep(int step);     // колесо: +1 — следующий
    void stackPick(int index);    // нажали точку
    void introStep();              // кадр анимации (появление, перестановка, «призрак») — меню пересчитает прозрачность и положение
    void preferredSizeChanged();
    void foldToggleRequested();    // шеврон или двойной клик: меню запишет настройку и свернёт/развернёт
    void menuRequested(const QString& id, const QPoint& global);   // правый клик по виджету — меню решает, что показать   // содержимое выросло/уменьшилось — меню переставит панель

protected:
    virtual void paintContent(QPainter& p) { Q_UNUSED(p); }   // своё рисование поверх фона (или дочерние виджеты)

    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent*) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void interactionChanged(bool active) override;
    void hoverChanged(bool over) override;
    bool headerAt(const QPoint& local) const override;
    void headerState(bool hot, bool pressed) override;
    qreal headerGlow() const { return m_headGlow; }   // 0..1 — название в заголовке ярче
    virtual void headerGlowChanged() {}
    virtual void tileLiveChanged(bool on) { Q_UNUSED(on); }   // квадратик на экране: данные, которые обычно читает показ окна
    void childEvent(QChildEvent* e) override;

    virtual void asleepChanged(bool asleep) { Q_UNUSED(asleep); }   // остановить свои таймеры; проснулся — сразу обновиться

    // Свёрнутый виджет: как часто обновлять значение (0 — не нужно), сам опрос и смена состояния (остановить лишние таймеры)
    virtual int foldPollMs() const { return 0; }
    virtual void foldTick() {}
    virtual void foldChanged(bool folded) { Q_UNUSED(folded); }

private:
    friend class WidgetFoldOverlay;
    friend class WidgetChevron;
    friend class WidgetStackDots;
    void placeStackDots();
    void stackWheel(int delta);
    void paintHeaderPlate(QPainter& p);
    void ensureFoldUi();
    void updateFoldUi();
    void hideContent();
    void showContent();
    void updatePoll();
    int panelHeight() const;
    void paintBackground(QPainter& p, int h);
    void paintFoldOverlay(QPainter& p);
    void paintRow(QPainter& p);
    void paintTitle(QPainter& p) const;
    QRect rowButton() const;           // пусто — кнопки нет
    void rowChanged();                 // значение обновилось: перерисовать, а стало шире или уже — сказать хозяину
    void updateCrop();
    void startIntro();
    void setGhost(bool on);
    void stopAnimations();

    WidgetStackDots* m_dots = nullptr;
    int m_stackCount = 0, m_stackActive = 0, m_stackWheel = 0;
    QVariantAnimation* m_flipAnim = nullptr;
    QPixmap m_flipFrom, m_flipTo;
    int m_flipDir = 1;
    bool m_flipping = false, m_noIntro = false;

    QVariantAnimation* m_fadeAnim = nullptr;
    qreal m_fadeFrom = 1.0;
    QVariantAnimation* m_ghostAnim = nullptr;
    qreal m_ghost = 1.0;     // 1 — обычная, 0.92 — пока панель тянут
    QVariantAnimation* m_glideAnim = nullptr;
    qreal m_glideT = 1.0;    // 0..1 — ход перестановки
    bool m_glideStarting = false;
    int m_glideMs = 200;
    QRect m_glideTarget;     // куда едем, относительно угла меню (левого — слева, правого — справа)
    QPoint m_glideFrom;
    QRect m_shown;           // где панель показана сейчас (так же относительно)
    bool m_haveShown = false;
    int m_shownPlacement = 0;

    QVariantAnimation* m_introAnim = nullptr;
    qreal m_intro = 1.0;     // 0..1 — ход проявления
    qreal m_shift = 0.0;     // 1..0 — доля оставшегося сдвига (с перебросом)
    int m_placement = 0;
    QRect m_planned;
    bool m_docked = false;
    bool m_tiled = false, m_tileLive = false, m_veiled = false, m_dense = false;
    bool m_bare = false;         // рисуется снимок для полёта: без фона, значка и подсветки
    QPixmap m_shot;
    QRect m_shotGeo;
    QImage m_shotBack;
    int m_away = 3;              // FoldLayout::Line
    bool m_awayRight = true;
    QPoint m_toggleAt;
    qreal m_headGlow = 0;
    bool m_headDown = false;
    QVariantAnimation* m_headAnim = nullptr;
    bool m_folded = false;
    bool m_titled = false;
    bool m_asleep = false;
    bool m_row = false, m_rowPress = false;
    int m_rowWheel = 0;
    mutable int m_rowW = 0;            // показанная ширина: сужается не сразу, иначе строка дрожит на каждой цифре
    bool m_hover = false;
    bool m_foldFocus = false;
    bool m_foldStarting = false;
    qreal m_fold = 0.0;      // 0 развёрнут … 1 свёрнут
    QVariantAnimation* m_foldAnim = nullptr;
    WidgetFoldOverlay* m_overlay = nullptr;   // строка свёрнутого виджета поверх содержимого
    WidgetChevron* m_chevron = nullptr;
    QTimer* m_poll = nullptr;
    QList<QPointer<QWidget>> m_hidden;        // дочерние, спрятанные при сворачивании
    QRect m_landFrom;
    QPointer<QWidget> m_owner;          // окно меню — куда вернуться при откреплении
    Qt::WindowFlags m_windowFlags;      // флаги отдельного окна
    QImage m_backdrop;       // снимок от левого верха панели, высотой не меньше меню
    QImage m_backdropCrop;   // его верхняя часть по текущему размеру панели
    QImage m_backdropSharp;  // тот же снимок без размытия (кромка жидкого стекла)
    QPoint m_backdropRel;    // для какого места снимали: левый верх панели минус левый верх меню
    QSize m_backdropSize;    // какой участок снят (с запасом сверху — панель может подрасти вверх)
    mutable QPoint m_backdropOrigin;   // где этот участок на экране сейчас (меню могли сдвинуть)
    QRect m_cropFor;         // для какого места панели вырезан m_backdropCrop
    bool m_backdropTried = false;   // снимок уже пробовали сделать (даже если не вышло — не повторяем без нужды)
};
