#pragma once
#include <QFont>
#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QElapsedTimer>
#include <QSet>
#include <QTimer>
#include <QList>
#include <QMargins>
#include <QWidget>
#include <functional>

#include "Config.h"
#include "Glide.h"
#include "HoverFade.h"
#include "IconFilm.h"
#include "Theme.h"

class IconCache;
class QMenu;
class QAction;
class QAbstractButton;

// Рабочее пространство: колонки групп с плитками. Всё рисуется одним виджетом в paintEvent.
// Мышью: перетаскивание плиток (между группами, в пустое место — новая группа, на центр другой плитки — папка),
// перетаскивание групп за заголовок, ширина группы — за правый край, файлы из Проводника — прямо в группу.
class Workspace : public QWidget
{
    Q_OBJECT
public:
    explicit Workspace(IconCache* icons, QWidget* parent = nullptr);

    void reload();
    void applyTheme();         // шрифты и размеры поменялись в настройках
    bool closeFolder();        // true, если была открыта папка
    // Для --selftest-menu
    QPoint scrollPos() const { return {m_scrollX, m_scrollY}; }
    QPoint scrollTarget() const { return {m_glideX.target, m_glideY.target}; }
    bool gliding() const { return m_scroller.active(); }
    void moveFocus(int dx, int dy);   // стрелки: выбор плитки с клавиатуры
    bool stepFocus(int step);         // Tab: следующая плитка; false — плитки кончились
    void dropFocus();
    bool activateFocus();      // Enter по выбранной плитке
    bool focusMenu();          // Menu / Shift+F10: меню выбранной плитки (в открытой папке — ярлыка)
    bool focusRemove();        // Delete: открепить выбранное
    bool focusRename();        // F2: переименовать выбранное
    // Закрепить из «Всех приложений» и поиска. g: номер группы (tab — вкладка), -1 новая группа, -2 отдельным ярлыком,
    // -3 первая группа. Внизу — сообщение, куда попало.
    void pinItem(const Item& item, int g, int tab = -1);
    void showNotice(const QString& text);          // сообщение внизу без кнопки, на месте «Вернуть»
    void showNotFound(const QString& name);        // программа не запустилась: файла нет
    // Удаление из меню группы (вопрос уже задан): с «Вернуть»
    void deleteGroup(int g);
    void deleteTab(int g);                         // открытую вкладку
    static const char* itemMime();    // перетаскивание из «Всех приложений»
    int groupCount() const { return int(m_geo.size()); }
    QRect tileViewRect(int g, int t) const { return toView(m_geo.value(g).tiles.value(t)); } // для самопроверки
    // Для --selftest-menu: где плитка нарисована сейчас (с переездом) и насколько сжата нажатием
    QRect tileShownRect(int g, int t) const { return toView(shownTile(g, t)); }
    qreal tileScale(int g, int t) const;
    qreal tileZoom(int g, int t) const { return zoomAt(tabKey(g, t)); } // значок под курсором: 0 — обычный, 1 — подрос
    QRect dropGapRect() const { return m_gap.isValid() ? toView(m_gap) : QRect(); }
    QRect groupViewRect(int g) const { return toView(m_geo.value(g).frame); }

    // Отмена (находка 4): плитка, группа, вкладка уходят сразу; 6 с внизу «Вернуть» и пунктир на месте,
    // а Ctrl+Z работает и после — пока меню не закрыли и плитки не поменяли чем-то ещё
    static constexpr int UndoMs = 6000;
    bool toastShown() const { return m_undo.valid && !m_undo.expired; } // сообщение внизу видно (с кнопкой «Вернуть» или без)
    void expireToast();                // время вышло: сообщение гаснет, Ctrl+Z остаётся
    void forgetUndo() { m_past.clear(); clearUndo(); } // меню закрыли
    bool undoAvailable() const { return m_undo.valid && m_undo.canUndo; }
    QString toastText() const { return m_undo.text; }
    qreal undoLeft() const;            // 1 → 0: остаток времени
    static bool fileGone(const QString& path); // в фоне: обращается к диску
    void setMissingForTest(const QSet<QString>& paths) { m_missing = paths; }
    bool missingForTest(const Item& item) const { return isMissing(item); }
    bool undoRemove();                 // вернуть как было
    QList<Layout> layoutsNoPreview() const;   // слои без пунктирной плитки «сюда встанет»: она на время показа лежит среди настоящих
    void refitTiles() { m_fits.remove(fitKey()); }   // следующая раскладка подберёт размер плиток заново
    void commitForTest() { finish(); }
    void ungroup(int g, int t);        // папку — на отдельные плитки
    void takeOut(int child);           // программу — из открытой папки рядом с ней
    void setAllLabelsForTest(bool on) { setAllLabels(on); }
    bool titleCoveredForTest(int g) const { return titleCovered(g, 0); }
    void offerUndo(const QString& text, std::function<void()> restore); // «Вернуть» для того, что лежит вне плиток
    void offerLayerUndo(QList<Layout> before, int active, const QString& name); // «Вернуть» после удаления слоя
    void demoUndo();                   // только для --render --undo-demo: «открепить» последнюю плитку в памяти
    void pauseUndo(bool on);           // курсор над тостом: отсчёт стоит
    void focusGroupNumber(int n);      // Alt+N: выбрать первую плитку группы с номером N (находка 11)
    void showNumbers(bool on);         // пока зажат Alt — на месте «+» стоит номер группы
    bool numbersShown() const { return m_numbers; }
    int groupNumber(int g) const { return m_number.value(g); }
    QRect addViewRect(int g) const { return toView(addRect(g)); }   // «+» в заголовке группы; пусто — нет
    // Программы в группу (в открытую вкладку) или отдельными ярлыками; отменяется «Вернуть» и Ctrl+Z
    void addApps(int g, const QList<Item>& apps);
    // Ставит рабочую область в full; если под группами есть место на ряд высотой rowH — оставляет его и возвращает true
    bool placeAbove(const QRect& full, int rowH);
    void placeFull(const QRect& full);   // ряда нет — вся область плиткам
    void refit() { m_fits.clear(); }     // проверки: плитки подменили целиком — подобрать размер заново
    static qreal undoFraction(qint64 elapsedMs, qint64 pausedMs);   // 1 → 0 по прошедшему времени без пауз

    // ---------- плитки-виджеты ----------
    // Связь с окном меню — только через эти колбэки и сигналы ниже.
    std::function<QWidget*(const QString& id)> widgetFor;   // живой QWidget виджета, уже перенесённый в Workspace (dockInto), или nullptr
    std::function<int(const QPoint& global, bool hover)> layerDrop;   // над какой вкладкой чужого слоя курсор с группой (-1 — ни над какой); hover — подсветить её
    void moveGroupToLayer(int g, int layer);
    std::function<bool()> tearOffToDesk;   // оторванный виджет отпустили над столом: туда ляжет копия, плитка остаётся
    std::function<void(const QString& id)> widgetReleased;  // плитки виджета больше нет ни в одном слое: Workspace спрятал его и забыл
    std::function<void(const QString& id)> widgetAdopt;     // виджет сейчас встанет в меню: записать это в настройки
    std::function<QSize(const QString& id)> widgetCells;    // его обычный размер в ячейках
    std::function<QSize(const QString& id)> minCellsFor;    // наименьший размер в ячейках; не задан — 2×2

    struct WidgetDropInfo
    {
        bool valid = false;
        bool newGroup = false;   // пустое место колонки: в блок свободных ярлыков
        int group = -1;
        int index = -1;
        int column = -1;         // экранная колонка (для newGroup)
        int shifted = 0;         // сколько плиток сдвинется
        QRect target;            // где встанет виджет, в координатах Workspace
    };
    // Куда встанет виджет, если отпустить в viewPos. grabOffset — точка захвата внутри виджета (от левого верхнего угла).
    WidgetDropInfo widgetDropAt(const QPoint& viewPos, QSize cells, const QString& id = {}, const QPoint& grabOffset = {}) const;
    void previewWidgetDrop(const QPoint& viewPos, QSize cells, const QString& id = {}, const QPoint& grabOffset = {}); // пунктирная рамка-цель
    void clearWidgetDropPreview();
    bool dockWidget(const QString& id, QSize cells, const QPoint& viewPos, const QPoint& grabOffset = {}); // вставить/переставить и сохранить
    bool setDockCells(const QString& id, QSize cells);   // размер в ячейках (с пределами), сохраняет
    QRect widgetViewRect(const QString& id) const;       // где стоит на экране (пусто — не видна)
    void showWidgetMenu(const QString& id, const QPoint& globalPos);
    // Команда из поиска: «group» — новая группа, «site» — ссылка на сайт, «scene» — сцена из открытых окон
    void searchAction(const QString& what);
    std::function<void(QMenu&, const QString&)> widgetMenuTop;   // действия и галочки виджета: сами виджеты держит окно меню
    bool cancelDrag();                                   // Escape: отменить перетаскивание/отрыв/ресайз
    bool snapshotMode() const;                           // дочерние виджеты спрятаны, вместо них рисуются снимки
    // Стопка: несколько виджетов на одном месте, виден один (WorkspaceStack.cpp)
    bool flipStack(const QString& id, int step);         // id — любой виджет стопки; +1 — следующий, по кругу
    bool showInStack(const QString& id, int direction = 0);
    bool addToStack(const QString& id, const QString& host);   // положить id в стопку к host и показать его
    static QList<QRect> sceneCells(int count, const QRect& r); // где на плитке сцены стоят значки программ
    static QString tilesLayer();   // пустой слой: имя того, где остались плитки (пусто — плиток нет нигде)
    static void fillWidgetMenu(QMenu& menu, qreal dpr); // виджеты, которых нет в меню: по разделам, со значками
    bool addWidgetAt(const QString& id, const QPoint& viewPos); // выключенный виджет — плиткой в это место
    bool takeFromStack(const QString& id);               // отдельной плиткой рядом
    void placeDocked();                                  // разложить дочерние виджеты по их плиткам

signals:
    void widgetTilesRemoved(const QStringList& ids);     // плитки пропали попутно (удалили группу/вкладку)
    void widgetTearOff(const QString& id, const QPoint& globalCursor, const QPoint& grabOffset); // вытащили за край (Config ещё не менялся)
    void widgetDragMoved(const QString& id, const QPoint& globalCursor);
    void widgetTearOffCancelled(const QString& id);      // вернули в рабочую область, отпустили внутри меню или Escape
    void deskToggleRequested(const QString& id);   // «На рабочий стол» / «Убрать со стола»
    void widgetAdded(const QString& id, bool ok);  // «Добавить виджет»: ok — встал плиткой, иначе места не нашлось
    // rest — остальные из той же стопки: уезжают вместе с id
    void widgetUndock(const QString& id, int mode, const QPoint& globalTopLeft, const QStringList& rest); // плитка убрана: 0 скрыть, 1 слева, 2 справа, 3 свободно
    void dockResizeRequested(const QString& id, QSize cells); // размер плитки-виджета изменён (уже сохранён)
    void launched();
    void settingsOpened(); // открыли «Настройки меню…» — меню закрывается, чтобы не путать с предпросмотром
    void busyChanged(bool busy);
    void backgroundTuned(bool blur); // фон меню ведут ползунком (настройки в памяти уже новые); blur — сменилось и размытие
    void layersRestored();     // «Вернуть» вернул удалённый слой — перерисовать кнопки слоёв
    void undoChanged();        // тост «Вернуть» появился, погас или идёт отсчёт — перерисовать нижнюю строку
    void allAppsRequested();   // кнопка «Все приложения» в подсказке пустого меню
    void recentRowRequested(bool on); // «Недавнее внизу» в меню пустого места
    void hoverInfo(const QString& name, const QString& path, const QString& location); // для строки состояния (Studio)

protected:
    QRect emptyButtonRect() const; // кнопка в подсказке пустого меню
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    enum class Hit { None, Tile, Header, Tab, Grip, Group, FolderItem, FolderTitle, FolderPanel, WidgetCorner, StackDot, Add };
    struct HitInfo
    {
        Hit kind = Hit::None;
        int g = -1;
        int t = -1;
        int edges = 0;   // WidgetCorner: какие края тянут (1 лево, 2 верх, 4 право, 8 низ); StackDot: номер виджета
        bool operator==(const HitInfo& o) const { return kind == o.kind && g == o.g && t == o.t; }
    };
    enum class DropKind { None, Insert, IntoFolder, NewGroup, MoveGroup, JoinRow };
    struct Drop
    {
        DropKind kind = DropKind::None;
        int g = -1;
        int index = -1;
        int column = -1;
        QRect indicator;       // в координатах содержимого
        bool widget = false;   // цель для плитки-виджета: indicator — её будущий прямоугольник
        int shifted = 0;
        QString hint;          // виджет: подпись «куда встанет» над рамкой
        int alignV = -1;       // новый столбец свободных ярлыков: 0 верх, 1 центр, 2 низ (-1 — как обычно)
    };
    struct Source               // что тащим: плитку (child = -1) или элемент папки
    {
        int g = -1;
        int t = -1;
        int child = -1;
    };
    enum class Mode { Idle, Pressed, DragTile, DragGroup, Resize, AlignDrag, TearOff, WidgetResize };

    struct GroupGeo
    {
        QRect frame;
        QRect header;
        QRect body;
        QList<QRect> tiles;
    };
    struct ColumnGeo
    {
        int x;
        int width;
        int bottom;
    };

    // Виджет тянут над меню: он встаёт отдельным блоком (не в группу). Группы раздвигаются вживую,
    // на будущем месте — пунктирная плитка. Цель считается по раскладке ДО показа — без дрожания.
    struct BlockTarget
    {
        bool valid = false;
        bool newColumn = false;   // новый столбец перед column (column == число столбцов — справа от всех)
        int column = -1;          // экранный столбец
        int before = -1;          // внутри столбца: перед этой группой (-1 — в конец)
        QString stackWith;        // держат над серединой другого виджета — в стопку к нему
        bool operator==(const BlockTarget&) const = default;
    };
    struct BaseGeo
    {
        QList<GroupGeo> geo;
        QList<ColumnGeo> columns;
        QList<int> visualCol;
        QList<bool> rowStart;
        QList<int> colValue;   // номер экранной колонки (как в visualCol) для каждого столбца раскладки
    };
    BlockTarget computeBlockTarget(const QPoint& view, QSize cells, const QPoint& grabOffset, const BaseGeo& b) const;
    static void insertBlock(QList<Group>& groups, const BlockTarget& t, const Tile& tile, const BaseGeo& b);
    void beginBlockPreview(const QString& id);
    void updateBlockPreview(const QPoint& view, QSize cells, const QPoint& grabOffset);
    bool endBlockPreview(bool commit, const Tile& tile);
    QString stackTargetAt(const QPoint& view);
    QRect m_pvStackKeep;       // пока курсор здесь, цель «в стопку» не меняется
    static constexpr int StackStrip = 18, StackPeek = 6;   // полоска с точками справа и край карточки, которая лежит ниже
    QRect dockedRect(const Tile& tile, const QRect& r) const;      // где в плитке стоит сам виджет
    static QRect stackDotRect(const QRect& r, int count, int active, int i);
    int stackDotAt(const Tile& tile, const QRect& r, const QPoint& cp) const;
    void paintStackDots(QPainter& p, const Tile& tile, const QRect& r);
    void paintFlip(QPainter& p, const Tile& tile, const QRect& r);
    void endFlip();
    bool stackWheel(QWheelEvent* e);
    void addStackMenu(QMenu& menu, const QString& id);
    bool stackChosen(const QAction* chosen, const QString& id);
    QSize minCells(const Tile& tile) const;                        // у стопки — по самому большому из минимумов
    struct Flip
    {
        QString id;                // какой виджет въезжает; пусто — стопка стоит
        QPixmap from, to;
        int dir = 1;
        qreal k = 1;
    } m_flip;
    class QVariantAnimation* m_flipAnim = nullptr;
    int m_wheelSum = 0;
    QElapsedTimer m_scrolledAt;    // меню листали колесом только что: стопка под курсором не перехватывает
    QTimer m_stackSave;            // запись, когда листать перестали
    bool m_pv = false;
    QList<Group> m_pvOrig, m_pvBase;
    BaseGeo m_pvGeo;
    BlockTarget m_pvTarget;
    QSize m_pvCells;
    Tile m_pvTile;   // плитка виджета, который тащат внутри меню (индексы групп во время показа другие)
    QString m_pvId;
    int m_pvCell = 0;          // ячейка на время показа не меняется — иначе всё мельчает и цель «уезжает» от курсора
    bool m_pvReflowed = false;

    // Плавная перестройка: группы переезжают с прежних мест на новые
    QString groupKey(const Group& g) const;
    // landId — виджет, который только что отпустили в landFrom (координаты содержимого): он едет оттуда
    void relayoutAnimated(bool save = false, const QString& landId = {}, const QRect& landFrom = {});
    bool insideMenu(const QPoint& viewPos) const;
    QStringList m_geoKeys;     // ключи групп той раскладки, что сейчас в m_geo
    QList<GroupGeo> m_animFrom, m_animTo;
    class QVariantAnimation* m_layoutAnim = nullptr;

    // Нажатие и переезд плиток: только рисование, раскладка не меняется
    struct Squeeze
    {
        Tween scale;
        bool release = false;   // отпустили раньше, чем дожалась, — вернуть после
    };
    struct Slide
    {
        QMarginsF from, to;     // поправки к прямоугольнику плитки: лево, верх, право, низ
        Tween k;
        QMarginsF now() const;
    };
    QHash<quint64, Squeeze> m_squeeze;
    QHash<quint64, Slide> m_slide;
    QRect m_gap;                     // куда встанет плитка, которую тащат (соседи расступились)
    quint64 m_landing = ~0ull;       // только что брошенная — поверх остальных, пока едет
    FrameTicker m_motion;
    bool motionStep();
    void pressTile(quint64 key);
    void releaseTile(quint64 key);
    void slideTo(quint64 key, const QMarginsF& to);
    QRect shownTile(int g, int t) const;
    void updateGap();                // соседи расступаются под перетаскиваемую плитку
    QHash<QString, QList<QRect>> shownTiles() const;   // где плитки видны сейчас (координаты окна), по содержимому
    void landTiles(QHash<QString, QList<QRect>> was);   // после перестановки — доехать с прежних мест

    void relayout();
    void scanDirs(bool recheck);       // какие плитки — папки на диске (в фоне)
    void setViewMode(bool folders, int mode); // общий вид папок или ссылок
    QTimer m_dirTimer;                 // ждём ответы медленных дисков
    int m_dirVersion = 0;
    // Свободные ярлыки не имеют ни заголовка, ни рамки-подложки: высота шапки и отступы у них нулевые
    // Небольшой запас вокруг — чтобы уголки подсветки наведения у плиток не обрезались краем окна и соседями
    // По бокам отступ как у групп — плитки блока стоят ровно под плитками групп своей колонки; сверху и снизу — запас в 8 px.
    // Левый край групп: у «Студии» фон группы выступает влево — плитки сдвинуты, чтобы он встал на линию поиска
    static int leftEdge() { return Theme::ContentInsetX + Theme::GroupBleed; }
    // Блок из одних виджетов: карточки встают по краю групп, без своих полей (в «Студии» поля остаются)
    static bool bareWidgets(const Group& g);
    static bool widgetsOnly(const Group& g);
    static int headerOf(const Group& g) { return !g.loose ? Theme::GroupHeader : bareWidgets(g) ? 0 : widgetsOnly(g) ? 6 : 8; }   // 6 — верх карточки группы в «Студии»
    static int padOf(const Group& g) { return bareWidgets(g) ? 0 : Theme::GroupPad; }
    static int padBottomOf(const Group& g) { return !g.loose ? Theme::GroupPad : bareWidgets(g) ? 0 : 8; }
    void finish();                         // нормализовать, сохранить, перестроить
    void setScroll(int x, int y);
    QPoint toContent(const QPoint& view) const { return view + QPoint(m_scrollX, m_scrollY); }
    QRect toView(const QRect& r) const { return r.translated(-m_scrollX, -m_scrollY); }

    HitInfo hitTest(const QPoint& view) const;
    QRect titleRect(int g) const;
    QRect tabRect(int g, int tab) const;
    QRect tabHitRect(int g, int tab) const;   // цель нажатия: во всю высоту заголовка
    QString tabLabel(int g, int tab) const;
    QString tabText(int g, int tab) const;    // подпись вкладки, обрезанная, если вкладкам тесно
    QRect addRect(int g) const;               // «+» в заголовке (координаты содержимого)
    void paintAdd(QPainter& p, int g);
    void syncAddButtons();                    // невидимые кнопки под «+»: имя для доступности
    // Выбор программ с поиском и галочками; present — пути, что уже есть (отмечены и неактивны). Отмена — пусто
    QList<Item> pickApps(const QString& title, const QList<Item>& present, const QString& presentNote,
                         const QList<Item>& marked = {}, const QString& note = {}); // окно «Добавить программы»; marked — отмечены сразу
    bool pickScene(const Item& scene, Item& out); // состав сцены из списка программ; scene без пути — новая
    QList<Item> menuItems() const;            // все программы, что уже лежат в меню
    void pickAppsFor(int g);                  // «+» и «Программу…» в меню группы
    void addLooseApps(const QList<Item>& apps, int column);
    QRect gripRect(int g) const;
    int columnAt(int contentX) const;

    Drop computeTileDrop(const QPoint& view, const Source& src) const;
    Drop computeWidgetDrop(const QPoint& view, QSize cells, const Source& src, const QString& id,
                           const QPoint& grabOffset = {}) const;
    static int packWidthOf(const Group& g) { return g.width > 0 ? g.width : Theme::GroupDefaultCells; }
    QSize minCells(const QString& id) const;
    Source widgetSource(const QString& id) const;     // плитка-виджет на активной вкладке активного слоя
    bool isWidgetAt(int g, int t) const;
    static constexpr int WidgetBand = 6;   // кромка плитки-виджета: за неё тянут размер, сам виджет стоит внутри
    static int widgetEdges(const QRect& tile, const QPoint& cp);
    bool applyDockCells(const QString& id, QSize cells); // без сохранения
    void undockWidget(const QString& id, int mode, const QPoint& globalTopLeft, bool wholeStack = false);
    bool roomToTheRight(const QString& id); // новый блок ушёл под нижний край или ужал плитки — столбец справа, если там лучше
    void paintWidgetCard(QPainter& p, const Tile& tile, const QRect& r);
    void syncWidgetIds(bool emitRemoved);   // плитки-виджеты, пропавшие из Config: отпустить, сообщить
    void beginWidgetDrag();
    void endWidgetDrag();
    QSet<QString> m_widgetIds;              // какие плитки-виджеты были в Config (все слои)
    QHash<QString, QPointer<QWidget>> m_docked;
    QHash<QString, QPixmap> m_shots;        // снимки виджетов для режима снимков
    bool m_shotsActive = false;
    QSet<QString> m_intent;                 // убраны явно (открепить/скрыть) — не попадают в widgetTilesRemoved
    bool m_widgetDrag = false;              // тащим плитку-виджет: захват мыши и Escape
    QString m_dragWidget;
    QSize m_resizeOrig;
    QRect m_resizeTile;    // где стояла плитка-виджет в начале ресайза (вид)
    int m_resizeSides = 0; // какие края тянут
    int m_resizeGroupW = 0; // ширина группы в начале (для отмены)
    Drop computeGroupDrop(const QPoint& view, int srcGroup) const;
    void applyTileDrop(const Drop& d, QList<Tile> moving, const Source& src);
    bool barPinned(int g) const;                 // группа закреплена на панели задач
    void pinGroupToBar(int g, bool pin);
    void applyGroupDrop(const Drop& d, int srcGroup);
    Tile sourceTile(const Source& src) const;

    void paintTile(QPainter& p, const Tile& tile, const QRect& r, bool withBg, qreal hover, bool pressed,
                   bool showLabel = true, qreal zoom = 0);
    void paintRow(QPainter& p, const Tile& tile, const QRect& r, qreal hover, bool pressed); // плитка строкой
    static bool labelVisible(const Group& g, const Tile& t); // плитка → группа → общая настройка
    QPixmap tileImage(const QString& path, const QSize& size); // своё изображение, обрезанное под плитку
    QHash<QString, QPixmap> m_images;
    void animate();            // один кадр подсветки
    bool scrollStep(double ms);   // кадр прокрутки: false — доехали
    void startAnimation();
    void scrollAnimated(int x, int y);
    void ensureVisible(const QRect& contentRect);
    static quint64 tileKey(int g, int t) { return (quint64(quint32(g)) << 32) | quint32(t); }
    void paintIcon(QPainter& p, const Item& item, const QRect& r, qreal zoom = 0, qreal grow = 0, int film = 0); // film: 0 — просто значок, 1 — живой, 2 — живой и под курсором
    // zoom 0…1 — насколько подрос под курсором, grow — прибавка с каждой стороны (доля ширины)

    bool folderOpen() const;
    const Tile& openFolder() const;
    int folderColumns() const;
    QRect folderPanelRect() const;
    QRect folderItemRect(int i) const;

    void tileMenu(int g, int t, const QPoint& globalPos);
    void changeIcon(const Item& item, bool back);   // «Сменить значок…» и «Вернуть обычный значок»
    void groupMenu(int g, const QPoint& globalPos);
    void looseMenu(int g, const QPoint& globalPos);   // меню блока свободных ярлыков
    void reveal(const std::function<bool(const Tile&)>& which);   // прокрутить к плитке
    bool addLooseTiles(const QList<Tile>& tiles, int savedColumn); // свободные ярлыки в колонку: в её блок свободных или в новый
    void emptyMenu(const QPoint& view, const QPoint& globalPos);
    void folderItemMenu(int child, const QPoint& globalPos);
    void launchItem(const Item& item, bool admin = false);
    bool focusValid() const;                       // выбранная клавиатурой плитка существует
    void removeTile(int g, int t);                 // открепить плитку (папку — после вопроса)
    void renameTile(int g, int t);
    void removeFolderChild(int child);
    void renameFolderChild(int child);
    bool askText(const QString& title, const QString& label, QString& value);
    bool askLink(Item& out, const QString& current = {}, const QString& currentName = {}); // адрес и название сайта одним окном
    QAction* addCheck(QMenu& menu, const QString& text, bool checked);
    void setAllLabels(bool on);   // общая настройка + сброс частных выборов у групп и плиток
    bool writeAllLabels(bool on); // только общая настройка подписей; вернёт прежнюю

    IconCache* m_icons;
    // Пропавшие программы: файла или цели ярлыка больше нет. Ищет фон при каждом открытии меню; такие плитки бледные
    QSet<QString> m_missing;                  // пути строчными
    bool m_missingBusy = false;
    void checkMissing();
    bool isMissing(const Item& item) const { return !m_missing.isEmpty() && m_missing.contains(item.path.toLower()); }
    QFont m_titleFont;
    QFont m_tileFont;

    QList<GroupGeo> m_geo;     // индекс = индекс группы в Config
    QList<int> m_visualCol;    // в какой колонке группа стоит на экране (при узком окне может отличаться от сохранённой)
    QList<bool> m_rowStart;    // группа начинает ряд (а не стоит справа от соседней)
    QList<int> m_number;       // номер группы, как читает глаз: рядами сверху вниз, в ряду слева направо
    QList<int> m_usedPx;       // у блока свободных ярлыков: сколько пикселей по ширине занимают сами плитки
    bool looseHasSlack(int g) const; // блок шире своих плиток — плитки можно двигать влево/вправо
    void emitHoverInfo();
    bool m_reflowed = false;   // окно узкое — группы перестроены в меньшее число колонок
    int savedColumnFor(int visualCol) const; // экранная колонка → сохранённая (правки не портят исходную раскладку)
    // Пока тянут край группы, ячейку не пересчитываем — иначе ширина «убегает» от курсора.
    // Подобранный размер клетки держится: его меняют размер окна, настройки плиток и новое, не влезшее по ширине.
    // Перенос и удаление — нет, лишнее уходит в прокрутку. На каждый слой и высоту ряда «Недавнее» — свой.
    struct Fit
    {
        double cell = 0;
        int columns = 0;          // во сколько колонок перестроено (0 — как сохранено)
        bool row = false;         // поместился ли ряд под группами
        int tiles = 0;            // сколько плиток было: стало больше — значит, добавили
    };
    QHash<QString, Fit> m_fits;
    QList<int> m_fitFor;          // размер окна и настройки, под которые подобрано
    int m_reserve = 0;            // сколько места снизу просит ряд «Недавнее»
    bool m_probing = false;       // примерка под ряд: подбирать заново и не запоминать
    QString fitKey() const;
    void checkFit();              // сменился размер окна или настройки плиток — подобранное забыть

    int m_frozenCell = 0;
    double m_cellExact = 0;   // ячейка до округления: пока тянут окно, рисуем с дробным масштабом — без ступенек в 1 px
    QList<int> m_frozenVisual;
    bool m_frozenReflowed = false;
    QList<ColumnGeo> m_columns;
    QSize m_content;
    int m_scrollX = 0;
    // Полосы прокрутки: 1 — вниз, 2 — вбок. Взяться можно за полоску у края шире нарисованной
    QRect barHandle(int axis) const;
    int barAt(const QPoint& pos) const;
    // «+ Группа» на свободном месте: видна, пока курсор там (правый клик знают не все)
    QRect newGroupRect() const;
    void setNewGroupState(int state);
    bool onShelf(const QPoint& pos) const;
    QRect dropShelf() const;   // «Убрать из меню» внизу, пока тащат плитку
    int m_newGroup = 0;        // 0 скрыта, 1 видна, 2 под курсором
    int m_barDrag = 0, m_barHot = 0, m_barGrab = 0;
    int m_scrollY = 0;

    HitInfo m_hover;
    // Плавная подсветка вкладок в заголовках групп; ключ — группа и вкладка
    static int tabKey(int g, int t) { return (g << 16) | t; }
    void syncTabHover()     // подсветка в заголовке: вкладки и «+»
    {
        m_tabFade.set(m_hover.kind == Hit::Tab ? tabKey(m_hover.g, m_hover.t) : HoverFade::None);
        m_addFade.set(m_hover.kind == Hit::Add ? m_hover.g : HoverFade::None);
    }
    void repaintTab(int key);
    // Значок под курсором подрастает; ключ — как у вкладок, у ярлыков открытой папки группа FolderKey
    static constexpr int FolderKey = 0x7fff;
    void syncZoom();
    void repaintZoom(int key);
    qreal zoomAt(int key) const;
    FilmPlayer m_films{this};   // живые значки
    HoverFade m_zoom{this, [this](int key) { repaintZoom(key); }, 150, 180};
    HoverFade m_tabFade{this, [this](int key) { repaintTab(key); }};
    HoverFade m_addFade{this, [this](int g) { update(toView(addRect(g)).adjusted(-2, -2, 2, 2)); }};
    bool m_numbers = false;
    QList<QAbstractButton*> m_addButtons;
    Mode m_mode = Mode::Idle;
    HitInfo m_press;
    QPoint m_pressPos;
    QPoint m_dragPos;
    QPoint m_dragOffset;
    QSize m_dragSize;
    Source m_dragSrc;
    Drop m_drop;

    int m_folderG = -1;
    int m_folderT = -1;

    // Плавность: уровень подсветки каждой плитки (0…1) и доезд прокрутки (m_scrollX/Y — то, что нарисовано сейчас).
    QHash<quint64, qreal> m_fade;
    QTimer m_anim;
    Glide m_glideX, m_glideY;
    FrameTicker m_scroller;

    // Выбор с клавиатуры
    int m_focusG = -1;
    int m_focusT = -1;
    int m_folderFocus = -1;    // выбранный стрелками ярлык открытой папки
    bool m_emptyHover = false;
    int m_emptyFocus = -1;     // та же кнопка, выбранная клавишами (Tab)
    void pressEmptyButton(int i);
    void renameGroup(int g);
    int m_emptyHot = -1;       // кнопка пустого меню под курсором: 0 «Выбрать приложения…», 1 «Все приложения»

    struct Undo
    {
        bool valid = false;
        QList<Group> groups;   // раскладка активного слоя до открепления
        std::function<void()> restore; // задано — вернуть этим, плитки не трогать
        QList<Layout> layouts; // не пусто — вернуть удалённый слой (тогда groups не нужны, layout — какой был открыт)
        int layout = -1;
        int g = -1;
        QRect ghost;           // где стояла плитка (координаты содержимого)
        QString text;          // что написано внизу
        bool canUndo = false;  // false — просто сообщение, без «Вернуть»
        bool expired = false;  // сообщение уже погасло
        bool silent = false;   // записано само, без сообщения: переименовали, сменили размер, ширину, цвет
        QByteArray stamp;      // плитки сразу после действия: поменялись — вернуть уже нельзя
        qint64 paused = 0;     // сколько уже простояли на паузе
    } m_undo;
    // Прежние шаги для Ctrl+Z подряд. У каждого отпечаток плиток сразу после своего действия: шаг годится, только пока плитки ровно такие
    QList<Undo> m_past;
    QList<Group> m_lastGroups;         // плитки открытого слоя после последней записанной правки
    QList<QByteArray> m_lastStamps;    // отпечатки всех слоёв тогда же
    int m_lastLayer = -1;
    bool m_noRecord = false;           // идёт сама отмена (или правка, которую одними плитками не вернуть)
    void remember();
    void noteChange();                 // после любой записи плиток: сделать её шагом отмены
    void keepUndo();                   // нынешний шаг — в прежние
    void nextUndo();                   // достать прежний шаг, если плитки снова такие, как после него
    QElapsedTimer m_undoClock;
    QElapsedTimer m_undoPauseClock;
    bool m_undoPaused = false;
    QTimer m_undoTick;
    QTimer m_bgSave;                   // фон из правого клика: запись, когда ползунок остановился
    void addBackgroundSliders(QMenu& menu);
    void saveBackground();
public:
    QStringList selfTestBackground(); // ползунки фона; файл настроек — временный
private:
    void setUndo(QList<Group> before, const QString& text, int g, const QRect& ghost);
    void startToast();
    void clearUndo();
    void dropStaleUndo();            // плитки поменяли чем-то ещё — прежний снимок неверен
    void offerMoveUndo(const QList<Group>& before, const Tile& moved); // перенос плитки или виджета
    QRect undoGhostRect() const;     // в координатах вида; пусто — место занято соседями

    // Имя группы правят прямо в заголовке (новая группа — сразу)
    class QLineEdit* m_titleEdit = nullptr;
    int m_titleEditG = -1;
    void beginTitleEdit(int g);
    bool titleCovered(int g, int tab) const; // название вкладки сейчас под полем переименования
    void endTitleEdit(bool commit);

    // Плитку держат над скрытой вкладкой другой группы — через 400 мс вкладка открывается (находка 13)
    QTimer m_tabTimer;
    int m_tabHoverG = -1, m_tabHoverT = -1;
    void watchTabHover(const QPoint& view);

    // Подсказка плитки через 300 мс (штатная — ~700)
    QTimer m_tipTimer;
    QString tipFor(const HitInfo& h) const;
    // Пустое меню: две кнопки
    QRect emptyButtonRect2() const;
    void pickAppsToNewGroup();                     // «Выбрать приложения…» в пустом меню
    int findNewGroup(int hint) const;              // только что созданная пустая группа «Новая группа»
    class QLabel* m_titleHint = nullptr;
};
