#pragma once
#include "GlassPane.h"
#include "MenuPane.h"
#include <QColor>
#include <QDate>
#include <QElapsedTimer>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <functional>

#include "TaskbarWindow.h"

// Чистая календарная арифметика: отдельно от окна, чтобы проверять в --selftest-taskbar
namespace FlyoutCal
{
    // Сколько клеток первое число месяца отстоит от начала недели; firstDow — первый день недели (Qt: 1 понедельник … 7 воскресенье)
    int firstOffset(const QDate& firstOfMonth, int firstDow);
    // Сколько недель (строк) занимает месяц: 4…6
    int weekRows(const QDate& firstOfMonth, int firstDow);
    // Дата в левом верхнем углу сетки месяца
    QDate gridStart(const QDate& firstOfMonth, int firstDow);
    // Первое число месяца со сдвигом в месяцах от даты
    QDate monthStart(const QDate& date, int shift);
}

// Значки всплывающих панелей (линии, как в Glyphs)
enum class FIcon { Wifi, WifiOff, Bluetooth, Airplane, BatterySaver, Bell, ChevronRight, ChevronDown, ChevronUp, ChevronLeft, Check, Lock, Ethernet, Refresh, Battery, Gear, External };
void drawFlyoutIcon(QPainter& p, FIcon icon, const QRectF& box, const QColor& color, int bars = 4);

// Всплывающая панель над островом панели задач: безрамочное окно-остров в стиле текущего вида панели.
// Не берёт фокус (WS_EX_NOACTIVATE), поэтому клик по ней не ломает фокус игры; закрывается по клику мимо, Esc,
// смене активного окна и повторному клику по кнопке-триггеру. Открыта может быть только одна — или пара: главное окно
// и спутник сбоку от него (окошко дня у календаря). Щелчок и фокус в любом из пары не закрывают другое,
// щелчок мимо обоих закрывает оба, Esc снимает по слою. current() — главное окно.
class QScreen;
// Меню чужой программы, открытое из нашего окошка (правый щелчок по значку трея): пока оно на экране, окошко не закрываем
struct FlyoutGuest
{
    static constexpr int WaitMs = 2000;              // столько ждём, пока программа покажет меню
    bool on = false;
    quint32 owner = 0, front = 0;                    // чей значок; кто вышел вперёд (у Steam меню рисует другой процесс)
    quintptr window = 0;
    qint64 until = 0;
    void start(quint32 pid, qint64 now) { *this = {true, pid, 0, 0, now + WaitMs}; }
    bool owns(quint32 pid) const { return on && pid && (pid == owner || pid == front); }
    // Вперёд вышло чужое окно: true — это меню, ждём; false — программа открыла окно или ушли совсем
    bool front_(quintptr w, quint32 pid, qint64 now)
    {
        if (!on || (now > until && w != window))
            return false;
        front = pid;
        window = w;
        return true;
    }
    void chosen() { until = 0; }                     // в меню нажали: следующее окно — уже результат
};

class Flyout : public QWidget
{
    Q_OBJECT
public:
    static constexpr int Shadow = 6;   // прозрачное поле вокруг острова под тень
    static constexpr int Pad = 12;     // отступ содержимого от края острова
    static constexpr int Gap = 8;      // зазор между панелью и островом-триггером
    static constexpr int Side = 10;    // зазор между островами пары

    Flyout(const TaskbarLook& look, const QString& tag);
    ~Flyout() override;

    static bool opensDown(const QRect& anchor, int height, const QScreen* scr); // над anchor не помещается, а он у верхнего края (панель сверху)
    static bool opensAside(const QRect& anchor, const QScreen* scr); // панель столбиком: окошко — сбоку от неё
    static QPoint asidePos(const QRect& anchor, const QSize& size, const QRect& screen, int gap); // size — без полей под тень
    static int roomFor(const QRect& anchor, const QScreen* scr);                // сколько окну есть по высоте
    static Flyout* current();                      // открытая и не гаснущая панель; nullptr — нет
    static qint64 closedAt(const QString& tag);    // когда панель с этим тегом последний раз закрылась (мс с эпохи); 0 — не закрывалась

    const QString& tag() const { return m_tag; }
    const TaskbarLook& look() const { return m_look; }
    const QString& triggerId() const { return m_triggerId; }
    void setTrigger(const QString& id, const QRect& globalIsland) { m_triggerId = id; m_trigger = globalIsland; }

    void popup(const QRect& anchor);               // показать над островом anchor (глобальные логические px) с плавным появлением
    void popupAt(const QPoint& cursor);            // у курсора: окошко не от панели, а из Проводника
    void setReserve(int inner) { m_reserve = inner + 2 * (Shadow + Pad); } // у курсора: до такой высоты содержимое может вырасти вниз
    static QPoint freePos(const QPoint& cursor, const QSize& size, int reserve, const QRect& screen); // место у курсора: вниз от него и целиком на экране
    void finishShow() { m_anim.stop(); m_t = 1; place(); } // проверка: сразу на месте, без появления
    void setMenuStyle();                           // окошко виджета из меню: фон, прозрачность и углы как у меню, двигается мышью
    bool menuStyle() const { return m_menu; }
    void moveTo(const QPoint& topLeft);            // человек сдвинул окошко: дальше оно стоит там, но не выходит за экран
    void reanchor(const QRect& anchor);            // тот же остров другой кнопкой: перенести панель
    void closeAnimated();                          // плавно скрыть и удалить
    bool closing() const { return m_closing; }

    void attach(Flyout* host);                     // связать в пару без показа (снимки и самопроверки)
    void popupBeside(Flyout* host);                // связать и показать сбоку от host, нижние края на одной линии
    Flyout* companion() const;                     // открытый спутник; nullptr — нет
    static QPoint besidePos(const QRect& hostIsland, const QSize& size, const QRect& screen); // место окна спутника
    void escape();                                 // Esc: слой внутри спутника → спутник → слой внутри главного → главное
    virtual bool stepBack() { return false; }      // убрать верхний слой внутри окна; false — убирать нечего
    virtual bool wantsDrop() const { return false; } // сюда можно перетащить файл из Проводника
    void hold(bool on);                            // открыто системное окно (выбор файла): пару не закрывать
    bool held() const { return m_held; }

    // Размер содержимого (без полей); окно подгоняется, нижняя кромка остаётся над триггером
    void setInnerSize(const QSize& inner);
    QPoint innerOrigin() const { return QPoint(edge() + Pad, edge() + Pad); }   // левый верх содержимого в координатах окна
    QRect islandRect() const { return rect().adjusted(edge(), edge(), -edge(), -edge()); }
    qreal itemRadius() const;                      // скругление плиток внутри (остров 12 → плитка 8 → строка 6)
    qreal rowRadius() const;                       // скругление подложки строки и кнопки
    QFont numFont(int px, bool bold = true) const;
    QFont textFont(int px, bool bold = false) const;
    QColor plateColor(qreal hover, qreal down) const;   // подложка кнопки: основа, наведение, нажатие
    void awaitGuest(quintptr hwnd);                      // сейчас программа этого окна покажет своё меню
    static QColor groupFill();                           // подложка секции (список сетей и т. п.)
    // Не прозрачнее этого (0…255): панель читается поверх любых окон, что бы ни стояло в «эффекте фона»
    static constexpr int MinFillDark = 235;
    static constexpr int MinFillLight = 240;
    // Нейтральный фон панели → ролевая поверхность темы (одна температура серого с меню); свой цветной фон человека не трогаем
    static QColor toned(const QColor& base);
    static QColor fillColor(const TaskbarLook& look);    // заливка острова панели: цвет панели с учётом вида, плотность не ниже MinFill*
    static void paintIsland(QPainter& p, const QRectF& r, const TaskbarLook& look, const QImage& glass = {});   // фон острова: тень, плотная заливка, рамка (без бликов)
    // Ползунок панели (флайаут и микшер в нём — один вид): трек, заливка до frac и бегунок; grow — рост бегунка, px
    static void paintSlider(QPainter& p, const TaskbarLook& look, qreal left, qreal width, qreal cy, qreal frac, qreal grow,
                            const QColor& fill, bool muted);

signals:
    void closed();

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;     // Esc, когда клавиатура у окошка: короткое нажатие опрос мог пропустить
    void dragPress(const QMouseEvent* e);          // нажали — возможно, понесут окошко
    bool dragMove(const QMouseEvent* e);           // true — окошко несут: наведение и щелчок не считаются
    bool dragRelease();                            // true — несли, это был не щелчок
    void grabFocus(QWidget* w);                    // окошко фокус не берёт: только когда человек хочет печатать

private:
    int edge() const { return m_menu ? 0 : Shadow; } // в стиле меню поля под тень нет: стекло Windows залило бы и его
    void place();                                  // позиция по якорю, с учётом экрана и сдвига анимации
    void appear();                                 // плавное появление
    bool foreground() const;                       // клавиатура у этого окна
    bool overPair(const QPoint& global) const;     // над островом окна, спутника или кнопки-триггера
    void applyBlur();
    void pollInput();
    void finishClose();

    TaskbarLook m_look;
    QString m_tag, m_triggerId;
    QRect m_anchor, m_trigger;
    QPoint slide() const; // насколько окошко ещё не доехало
    QPoint m_out{0, 1};  // в сторону панели: оттуда выезжает и туда уходит
    bool m_down = false; // раскрыто вниз от панели
    QTimer m_poll;
    QVariantAnimation m_anim;
    // «Стекло»: снимок экрана под окном в момент открытия (физические px) и готовая пластина для текущего места и размера
    void grabGlass();
    const QImage& glassFace();
    GlassPane m_glass;
    bool m_menu = false, m_dragging = false;
    QPoint m_dragFrom, m_dragAt;                   // мышь и угол окна в момент нажатия; m_dragFrom пуст — не несут
    MenuPane m_pane;
    qreal m_t = 1;                                 // прогресс появления 0…1 (прозрачность и сдвиг)
    int m_reserve = 0;
    bool m_moved = false;
    QPoint m_movedTo;
    bool m_free = false;                           // у курсора, а не над островом
    bool m_closing = false, m_wasDown = false, m_wasEsc = false;
    quintptr m_fg = 0;
    FlyoutGuest m_guest;
    QPointer<Flyout> m_mate;                       // у главного — спутник
    QPointer<Flyout> m_host;                       // у спутника — главное окно
    bool m_held = false, m_dragWait = false, m_done = false;
};

// Подсказка первого раза над островом: заголовок, пара строк и две текстовые кнопки (обе закрывают её навсегда)
class HintFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int InnerW = 276;             // с полями Pad — 300
    HintFlyout(const TaskbarLook& look, const QString& title, const QString& text, const QString& later, const QString& ok);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString m_title, m_text;
};

// Общая основа элементов внутри панели: наведение и нажатие, сигнал clicked по отпусканию внутри
class FlyoutItem : public QWidget
{
    Q_OBJECT
public:
    explicit FlyoutItem(Flyout* owner);
    Flyout* owner() const { return m_owner; }
    void setHighlighted(bool on) { m_hl = on; update(); }

signals:
    void clicked();

protected:
    bool hot() const { return m_hot; }
    bool down() const { return m_down; }
    // Плавные значения 0…1 (ease-out): наведение ≈120 мс, нажатие вниз ≈70 мс / отпускание ≈160 мс, вспышка после клика 180 мс, «включено» 150 мс
    qreal hotK() const;
    qreal pressK() const;
    qreal flashK() const { return m_flashV; }
    qreal onK() const;
    void setOnTarget(bool on);
    virtual bool hitClick(const QPoint&) const { return true; }   // можно сузить зону нажатия
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    bool m_hl = false;

private:
    void kick();
    void tick();
    Flyout* m_owner;
    bool m_hot = false, m_down = false, m_onT = false;
    qreal m_hotV = 0, m_pressV = 0, m_flashV = 0, m_onV = 0;
    QTimer m_tick;
    QElapsedTimer m_clock;
};

// Плитка-переключатель: значок, название, состояние; включённая — светлой заливкой (Theme::controlFill). Справа может быть шеврон (отдельное нажатие).
// Плитка-ссылка (setLink) не переключает, а открывает параметры Windows: справа «↗».
class FlyoutTile : public FlyoutItem
{
    Q_OBJECT
public:
    FlyoutTile(Flyout* owner, FIcon icon);
    void setTitle(const QString& t) { m_title = t; update(); }
    void setSubtitle(const QString& t) { m_sub = t; update(); }
    void setOn(bool on) { m_on = on; setOnTarget(on); update(); }
    void setDim(bool on) { m_dim = on; update(); }      // недоступна: приглушена
    void setChevron(FIcon icon, bool show);
    void setIcon(FIcon icon) { m_icon = icon; update(); }
    void setLink(bool on) { m_link = on; update(); }
    bool link() const { return m_link; }

signals:
    void chevronClicked();

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    bool hitClick(const QPoint& p) const override { return !(m_chevron && chevronRect().contains(p)); }

private:
    QRect chevronRect() const { return QRect(width() - 34, 0, 34, height()); }
    FIcon m_icon, m_chevIcon = FIcon::ChevronRight;
    QString m_title, m_sub;
    bool m_on = false, m_dim = false, m_chevron = false, m_chevHot = false, m_link = false;
};

// Ползунок 0…100 со значком слева (по значку — своё действие, например «без звука») и числом справа
class FlyoutSlider : public QWidget
{
    Q_OBJECT
public:
    FlyoutSlider(Flyout* owner, bool fixedIcon = false);
    int value() const { return m_value; }
    bool dragging() const { return m_drag; }
    void setValue(int v);                      // без сигнала; заливка трека доезжает плавно
    void setDraw(const std::function<void(QPainter&, const QRectF&, const QColor&)>& f) { m_draw = f; update(); }
    void setMutedLook(bool on) { m_muted = on; update(); }
    void setHighlighted(bool on) { m_hl = on; update(); }

signals:
    void valueChanged(int v);                  // при перетаскивании
    void iconClicked();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void showEvent(QShowEvent*) override;

private:
    void kick();
    void tick();
    QRect iconRect() const { return QRect(8, 0, 32, height()); }   // центр 24 — общая ось значков панели
    static constexpr int PadR = 12;            // правое поле чисел, как у разделителей микшера
    QRect trackRect() const { return QRect(46, 0, width() - 46 - 40 - PadR, height()); }
    void setFromX(int x);
    Flyout* m_owner;
    std::function<void(QPainter&, const QRectF&, const QColor&)> m_draw;
    int m_value = 0;
    bool m_drag = false, m_iconHot = false, m_muted = false, m_hl = false, m_fixed = false, m_hover = false, m_snap = true;
    qreal m_shown = 0;                         // показываемое значение трека (догоняет m_value)
    qreal m_knobV = 0;                         // 0 — покой, 0.5 — наведение, 1 — перетаскивание
    QTimer m_tick;
    QElapsedTimer m_clock;
};

// Строка списка: значок (или полоски сигнала), название, подпись, значок справа
class FlyoutRow : public FlyoutItem
{
    Q_OBJECT
public:
    explicit FlyoutRow(Flyout* owner);
    void setIcon(FIcon icon, int bars = 4) { m_icon = icon; m_bars = bars; m_hasIcon = true; update(); }
    void setText(const QString& t, const QString& sub = QString()) { m_text = t; m_sub = sub; update(); }
    void setAccent(bool on) { m_accent = on; update(); }     // выбранная строка (подключённая сеть, устройство по умолчанию): жирный, цвет Theme::controlText
    void setTrailing(FIcon icon, bool show) { m_trail = icon; m_hasTrail = show; update(); }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    FIcon m_icon = FIcon::Wifi, m_trail = FIcon::Check;
    int m_bars = 4;
    QString m_text, m_sub;
    bool m_hasIcon = false, m_hasTrail = false, m_accent = false;
};

// Текстовая ссылка: название (слева или справа), по наведению ярче
class FlyoutLink : public FlyoutItem
{
    Q_OBJECT
public:
    FlyoutLink(Flyout* owner, const QString& text, Qt::Alignment align = Qt::AlignLeft);
    void setText(const QString& t) { m_text = t; update(); }
    int idealWidth() const;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString m_text;
    Qt::Alignment m_align;
};
