#pragma once
#include "GlassPane.h"
#include "FileSearch.h"
#include "RecentProjects.h"
#include "SearchExtras.h"
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QVariantAnimation>
#include <QWidget>
#include <QElapsedTimer>
#include <future>
#include <functional>
#include <memory>

#include "Config.h"
#include "HoverFade.h"
#include "PlayerSpill.h"
#include "Settings.h"

class AppList;
class SearchDetails;
class IconCache;
class QueryList;
class QTimer;
class QLabel;
class QPixmap;
class Sidebar;
class Workspace;
class MediaPlayer;
class PlayerWindow;
class WidgetBase;
class FoldRow;
class FoldFlight;
class SlotHint;
struct WidgetInfo;
class ClipboardView;
class SystemStats;
class MenuGhost;
class LayerShift;
class AllAppsButton;
class RecentRow;
namespace ClipboardStore { struct Entry; }

// Своё «матовое стекло» (размытие снимка экрана) — общее для меню и панели плеера.
QImage frostedGlass(const QImage& src, int radius);

// Окно меню. Живёт в отдельном процессе (StartMenu.exe --menu): закрылось окно — процесс завершился,
// и вся память, которую успели занять Shell и иконки, вернулась системе.
class StartWindow : public QWidget
{
    Q_OBJECT
public:
    static QRect menuArea(const QScreen* screen);   // место для меню и карточек на столе: экран без панели
    std::function<QRect(const QString& id, const QPoint& corner, const QPoint& cursor)> deskRect;   // место карточки на столе; не задано — вытаскивать нельзя
    static QString menuCss();   // вид контекстных меню и подсказок; карточкам на столе его даёт DeskLayer
    // preview — не закрываться при потере фокуса (для окна настроек); persistent — режим «наготове»:
    // при закрытии окно прячется и ждёт следующего Win, процесс не завершается
    explicit StartWindow(bool preview = false, bool persistent = false);
    ~StartWindow() override;

    void popup();
    void closeFromHost();      // повторное нажатие Win пришло из процесса трея
    void reloadSettings();     // окно настроек сохранило изменения
    void openRequested();            // меню запущено заново: показать себя или только поиск, если просили его
    void popupSearch(const QString& text = {}); // лупа на панели: одно поле внизу экрана, находки встают над ним
    bool isSearchBar() const { return m_bar; }
    void setQuery(const QString& q); // для проверки: открыть сразу с поиском (--query)
    void demoUndo();   // --render --undo-demo: показать тост «Вернуть»
    void reloadTiles();        // конфигурацию плиток поменяли снаружи (синхронизация с Windows)
    void prefetchApps();       // после показа: список приложений из кэша + обновление в фоне
    void prepareHidden();      // режим «наготове»: всё загрузить и отрисовать в памяти, но не показывать
    void showFromStandby();    // сигнал «показать»: свежие настройки и плитки — и на экран
    QImage renderWithPlayer();
    // Для снимков и --selftest-menu: свой список приложений вместо настоящего, правая часть поиска и список
    void setNewAppsForTest(const QHash<QString, qint64>& apps) { m_newApps = apps; }
    void setAppsForTest(const QList<Item>& apps) { m_apps = apps; m_appsLoaded = true; }
    SearchDetails* detailsForTest() const { return m_details; }
    AppList* listForTest() const { return m_list; }
    QueryList* queriesForTest();         // как после щелчка по полю поиска
    void rememberQueryForTest() { rememberQuery(); }
    void barForTest();                   // узкая строка поиска, как по лупе на панели
    const SearchExtras::Arranged& foundForTest() const { return m_found; }
    void jumpScopeForTest(int scope) { jumpScope(scope); }
    QString scopeLabelForTest(int scope) const { return scopeLabel(scope); }
    bool filesPendingForTest() const;
    // Для --selftest-fold: разложить виджеты и достать окно виджета
    WidgetBase* widgetForTest(const QString& id) const { return m_widgets.value(id); }
    void joinWindowStackForTest(const QString& id, const QString& host) { joinWindowStack(id, host); }
    void leaveWindowStackForTest(const QString& id) { leaveWindowStack(id); }
    bool dockAtForTest(const QString& id, const QPoint& global) { return dockAt(id, global); }
    bool undoForTest();
    Workspace* workspaceForTest() const { return m_workspace; }
    // Разложить виджеты вокруг menu, не показывая само меню
    void layoutWidgetsForTest(const QRect& menu); // для --render: меню + панель плеера над ним
    static inline QRect s_testArea;                // самопроверка: «рабочая область» другого экрана (пусто — настоящая)
    FoldRow* foldRowForTest() const;
    FoldFlight* flightForTest(const QString& id) const;
    void hideForTest() { m_testShown = false; syncWidgets(); }   // меню закрылось
    // Для --selftest-menu: смена слоя и идёт ли переход
    void switchLayerForTest(int i) { switchLayer(i); }
    bool layerFading() const;
    QPoint layerAddForTest() const { return m_layerAdd.center(); }
    QList<QRect> layerRectsForTest() const { return m_layerRects + QList<QRect>{m_layerAdd}; }
    QRect layerMoreForTest() const { return m_layerMore; }
    int layerAtForTest(const QPoint& pos) const { return layerAt(pos); }
    void fillLayersMenuForTest(QMenu& menu) const { fillLayersMenu(menu); }
    QWidget* allAppsForTest() const;
    RecentRow* recentRowForTest() const { return m_recent; }
    bool layerAddHot() const { return m_layerHover == -2; }
    // Ещё гаснет прошлое меню на этом же месте — с какой прозрачности продолжать появление; 0 — не гаснет
    qreal ghostOpacity(const QRect& home) const;
    void toggleFold(const QString& id, const QPoint& at = {});   // at — где нажали (null — клавиатура)
    void setFoldFocus(const QString& id);
    QString foldFocus() const { return m_foldFocus; }
    void cycleFoldFocus(int step);
    QRect homeGeometry() const { return m_home; }
    void clipboardChanged();   // трей записал новое в историю буфера обмена
    void itemsChangedOutside(); // плитки изменили другим процессом — перечитать
    void prepareRender(bool clipboard); // для --render: вид буфера и значения монитора без показа окна

signals:
    void settingsApplied();                       // настройки перечитаны и применены
    void deskDropRequested(const QString& id, const QRect& at);   // виджет вытащили мышью на стол
    void deskToggleRequested(const QString& id);  // «На рабочий стол» / «Убрать со стола» в меню виджета

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void moveEvent(QMoveEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool focusNextPrevChild(bool next) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    bool event(QEvent* e) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    bool eventFilter(QObject* watched, QEvent* e) override; // края окна: изменение размера мышью

private:
    enum Edge { EdgeLeft = 1, EdgeRight = 2, EdgeTop = 4 };
    int edgesAt(const QPoint& local) const;
    void setEdgeCursor(int edges);
    void resizeTo(const QPoint& globalPos);
    void finishResize();
    void refreshBackdrop();
    void leaveGhost();      // перед скрытием: снимок, который погаснет вместо окна
    std::unique_ptr<MenuGhost> m_ghost;
    QHash<QObject*, GlassPane> m_menuGlass;   // стиль «Стекло»: пластины открытых контекстных меню
    QRect m_ghostHome;      // где стояло меню, когда ушло
    void tuneBackground(bool blur, bool fromSettings = false);
    void seeUnderMenu(const QRect& geo);
    void startSeeing(const QRect& geo);
    void openStep(const char* what);
    std::future<QColor> m_underSoon;   // цвет под меню снимается, пока меню готовится
    QElapsedTimer m_openClock;         // замер открытия — в журнал
    QString m_openSteps;
    using Shots = QList<std::pair<QPointer<QWidget>, QPixmap>>;
    Shots lookShots();                    // меню, плеер и виджеты, как они выглядят сейчас
    static void fadeShots(const Shots& before); // непрозрачность и размытие ведут ползунком в правом клике
    enum class View { Tiles, AllApps, Search, Clipboard };
    void applyStyle();
    void layoutChildren();     // поле поиска сверху, под ним плитки/список
    void layoutLayers(bool compactPlayer);   // вкладки слоёв, «…» и «+ Слой»
    void fillLayersMenu(QMenu& menu) const;
    void layersMenu();
    void renameLayer(int i);
    void placeAllApps(bool compactPlayer);   // «Все приложения ›» справа вверху; узко — значком или никак
    void refreshRecent();                    // ряд «Недавнее»: создать, если включён, и перечитать
    void setRecentRow(bool on);              // из меню пустого места и самого ряда
    void applyEffect();
    QRect targetGeometry(QScreen* on = nullptr) const;   // on — экран меню; не задан — тот, где курсор
    static bool& grabbing();                             // идёт снимок фона: окна трогать нельзя
    void grabBackdrop(const QRect& geo);
    void setView(View v);
    void updateSearch();
    void ensureApps();
    void powerMenu(const QPoint& globalPos);
    void startDragToTiles(const Item& item);
    void setBusy(bool busy);
    void joinWindowStack(const QString& id, const QString& host);   // положить виджет id в стопку к окну host
    void leaveWindowStack(const QString& id);                    // отдельным окном рядом
    QAction* addDeskAction(QMenu& menu, const QString& id);      // «На рабочий стол» / «Убрать со стола»; nullptr — этому виджету нельзя
    void widgetMenu(const QString& id, const QPoint& globalPos);   // правый клик по виджету: настройки / убрать
    void checkFocus();

    IconCache* m_icons = nullptr;
    Sidebar* m_sidebar = nullptr;
    Workspace* m_workspace = nullptr;
    MediaPlayer* m_media = nullptr;  // плеер: компактный в строке поиска или панелью над меню
    PlayerWindow* m_playerWin = nullptr;
    // Отсвет плееров на меню (StartWindowSpill.cpp)
    void spillTick(bool snap);
    void startSpill();
    void stopSpill();
    void paintSpill(QPainter& p);
    void demoSpill();
    QTimer* m_spillTimer = nullptr;
    QElapsedTimer m_spillClock;
    PlayerSpill::Lamp m_lampTop, m_lampLow;
    qreal m_lampTopVis = 0, m_spillPhase = 0, m_spillFull = -1;
    QHash<QString, WidgetBase*> m_widgets; // виджеты рядом с меню (src/widgets) по id; создаются при первой надобности
    QTimer* m_blurTune = nullptr;          // ведут размытие: новый снимок не чаще раза в 100 мс
    bool m_backdropPending = false;        // новый снимок фона уже запланирован (или снимается сейчас)
    ClipboardView* m_clip = nullptr;
    std::unique_ptr<SystemStats> m_stats;
    QTimer* m_statsTimer = nullptr;
    QTimer* m_themeTimer = nullptr;      // раз в 30 с, пока меню на экране: не пора ли сменить тему по расписанию
    QString m_statsLine;
    QString m_clockText;             // «сб, 13 дек  18:56» для нижней строки
    int statusTextTop() const;
    int statusTextHeight() const;
    int statusHeight() const;        // высота нижней строки: у стиля своя, 0 — строка выключена в настройках
    bool versionShown() const;       // номер версии виден (нижняя строка включена и версия в ней включена)
    void startStats();
    void logClose(const QString& reason);
    bool m_closeLogged = false;
    int m_busyStale = 0;       // сколько проверок подряд «занято» висит без открытого меню
    // Слои (страницы плиток): переключатель рядом с поиском
    QList<QRect> m_layerRects;
    static constexpr int MoreStop = 10000;   // «…» в круге Tab
    int m_barFocus = -1;    // Tab дошёл до вкладок слоёв (0…n-1), дальше кнопки боковой панели
    void setBarFocus(int i);
    int m_layerDrop = -1;   // над этой вкладкой слоя держат группу
    QRect m_layerAdd;       // пусто — «+ Слой» ушёл в «…»
    QRect m_layerMore;      // «…»: пусто — все слои на виду
    QRect m_layerArea;      // всё вместе: вкладки, «…», «+ Слой»
    // «Доступна версия X» — тихая надпись внизу справа
    bool m_updateNew = false;        // есть версия новее (и о ней не попросили молчать): рядом с номером пульсирует кружок
    QString m_updateVersion;         // какая именно
    bool m_updateBusy = false;
    bool m_updateHover = false;
    qreal m_pulse = 0;               // фаза пульсации 0..1
    QTimer* m_pulseTimer = nullptr;
    QElapsedTimer m_pulseClock;      // время с начала пульсации — фаза не «прыгает», если кадр запоздал
    QRect updateRect() const;        // номер версии (+ кружок)
    class WhatsNewCard* m_whatsNew = nullptr;  // «Что нового» после обновления
    void maybeShowWhatsNew(bool force = false);
    void refreshUpdate();
    void updateMenu();
    void showUpdateCard();           // «Доступна версия…»: дата, список изменений, «Обновить»
    void startUpdate();
    class WhatsNewCard* m_updateCard = nullptr;
    bool m_notesAsked = false;       // описание этой версии уже спрашивали у GitHub
    int m_layerHover = -1;     // индекс слоя, -2 — «+», -3 — «…»
    HoverFade m_layerFade{this, [this](int i) {
        update((i == -2 ? m_layerAdd : i == -3 ? m_layerMore : m_layerRects.value(i)).adjusted(-2, -2, 2, 4));
    }};
    HoverFade m_scopeFade{this, [this](int i) { update(m_scopeRects.value(i).adjusted(-2, -2, 2, 4)); }};
    void hoverAt(const QPoint& pos);
    void resetTabHover();      // вкладки сменились или меню скрыли — подсветка сразу в ноль
    // Тост «„Figma“ откреплена · Вернуть · Ctrl+Z» в нижней строке (находка 4)
    QRect m_toastRect, m_toastBtn;
    bool m_toastHot = false;
    void paintUndoToast(QPainter& p);
    QRect toastStrip() const;   // нижняя полоса, где живёт тост
    QRect undoToastRect() const;
public:
    static QPoint growOffset(const QRect& geo, int slide);   // откуда начинается появление
private:
    int layerAt(const QPoint& pos) const;
    // Поиск: области «Все · Приложения · Параметры · Файлы» вместо слоёв (Ctrl+1…4 переходят к первому элементу области)
    SearchExtras::Arranged m_found;       // то, что сейчас в списке
    // Из чего собран список: пришли файлы — приложения и параметры не пересчитываются и не сдвигаются
    struct SearchParts
    {
        QList<Item> apps, settings, calc, links, web, projects, commands, windows, guesses;
        QStringList highlight;
        bool commandsTop = false;
        QList<Item> rows;   // строки окна настроек
    };
    SearchParts m_parts;
    int m_counts[SearchExtras::kScopes] = {};   // счётчики на вкладках
    bool m_filesView = false;                   // открыта вкладка «Файлы»: проекты и до 30 файлов
    FileSearch::Searcher* m_fileSearch = nullptr; // создаётся с первым поиском
    QList<FileSearch::Hit> m_hits;              // последний ответ индекса
    QHash<QString, FileSearch::Hit> m_docs;     // найденные файлы в списке по пути
    void findFiles();                           // спросить индекс в фоне
    void runMenuCommand(const QString& path);   // команда поиска о самом меню
    void filesArrived(const QList<FileSearch::Hit>& hits);
    void showResults(bool update);              // update — список уже на экране: выбор и прокрутка на месте
    QList<QRect> m_scopeRects;
    int m_scopeHover = -1;
    int m_scope = 0;           // выбранная область: 0 «Все» по умолчанию, после Ctrl+1…4 — она, пока выбор не уйдёт из неё
    int scopeAt(const QPoint& pos) const;
    void jumpScope(int scope);
    void paintScopes(QPainter& p);
    void layoutScopes();       // вкладки областей (ширина зависит от счётчиков)
    void layoutSearch(const QRect& content); // список слева, «Выбрано» справа
    void updateDetails();
    void projectsChanged();
    QString scopeLabel(int scope) const;
    SearchDetails* m_details = nullptr;
    QHash<QString, RecentProjects::Project> m_projects;   // результаты-проекты по пути
    void switchLayer(int i);
    void addLayer();
    QRectF layerLine(int i) const;        // где черта под вкладкой слоя i
    QRectF shownLayerLine() const;        // где черта сейчас (во время перехода — в пути)
    QPixmap contentShot();                // то, что сейчас видно на месте плиток
    void startLayerFade(const QPixmap& before, const QRectF& line, int dir);
    void endLayerFade();
    QPointer<QVariantAnimation> m_layerAnim;
    QRectF m_lineFrom;
    void paintLayers(QPainter& p);
    void sampleStats();
    void pasteFromHistory(const ClipboardStore::Entry& entry);
    bool m_panelMode = false;
    void syncPlayer();
    // Виджеты рядом с меню: где стоять (planWidgets), поставить/спрятать (syncWidgets),
    // снимки фона под ними (refreshWidgetBackdrops — сами виджеты в этот момент не на экране), сохранить положение/размер
    WidgetBase* ensureWidget(const WidgetInfo& info);
    void planWidgets(const QRect& menu, bool shown);
    void syncWidgets();
    void refreshWidgetBackdrops(const QRect& menu);
    void scheduleBackdropRefresh();
    void saveWidgetCfg(const QString& id, const std::function<void(WidgetCfg&)>& change, bool onlyThisBackdrop = false);
    bool widgetBackdropOverlaps(const WidgetBase* w) const;
    void regrabWidgetBackdrop(WidgetBase* w);
    QRect m_mediaRect;
    bool m_mediaAtRight = false;   // компактный плеер стоит у правого края верхней строки
    AppList* m_list = nullptr;
    QTimer* m_focusTimer = nullptr;
    AllAppsButton* m_allApps = nullptr;
    RecentRow* m_recent = nullptr;       // создаётся, только если включён в настройках
    QueryList* m_queries = nullptr;      // недавние запросы под пустым полем поиска
    void loadQueries();
    void syncQueries();                  // показать или спрятать список и поставить его к полю
    void rememberQuery();                // по запросу что-то открыли
    bool m_recentNotice = false;         // только что включили: не поместился — сказать об этом

    View m_view = View::Tiles;
    View m_viewBeforeSearch = View::Tiles;
    QString m_query;
    QList<Item> m_apps;
    void setAppHidden(const Item& app, bool hide); // из меню списка: записать, обновить список, «Вернуть»
    QHash<QString, qint64> m_newApps;   // путь → когда программа появилась (недавно установленные)
    void showAllApps();                 // список: сначала недавно установленные, потом всё по алфавиту, внизу «Скрытые»
    bool m_hiddenOpen = false;          // строка «Скрытые» раскрыта
    bool m_appsLoaded = false;
    bool m_appsRefreshing = false;
    void applyFreshApps(const QList<Item>& apps);

    int m_busy = 0;            // открыто контекстное меню/диалог — не закрываемся
    bool m_wasActive = false;
    quintptr m_prevForeground = 0;
    QRect m_taskbarRaisedOn; // меню открывалось над игрой на весь экран: на этом мониторе панель задач подняли
    QElapsedTimer m_openedAt;   // сколько прошло с открытия (первые 0,6 с фокус забираем обратно)
    int m_regrabs = 0;
    bool m_fileDrag = false;    // открыто под файл, который ещё несут: фокус не берём и не закрываемся, пока кнопку не отпустят
    bool m_clickedAway = false; // после открытия нажали мышью мимо меню: фокус забирать нельзя, пользователь ушёл сам
    bool m_firstPaintLogged = false;
    bool m_preview = false;
    bool m_persistent = false;
    QPointer<QVariantAnimation> m_showAnim; // текущее появление окна
    QElapsedTimer m_hiddenAt;
    bool m_hiddenByFocus = false; // спрятались из-за ухода фокуса (а не клавишей Win)  // когда спрятали — чтобы щелчок по трею сразу после этого не открыл меню снова
    bool m_closePending = false; // трей попросил закрыться, пока было открыто меню/диалог
    QImage m_backdrop;         // размытый снимок экрана под окном (своё матовое стекло)
    QRect m_searchRect;        // поле поиска (видно всегда)
    QTimer* m_caretTimer = nullptr;
    bool m_caretOn = true;
    bool m_searchFocused = false; // по полю поиска кликнули — курсор мигает и без текста
    QString m_statusName, m_statusPath, m_statusLocation; // для строки состояния (Studio)
    bool m_barHidden = false;     // последним на экране было поле поиска, а не меню
    bool m_bar = false;           // вместо меню — только поле поиска
    QImage m_barShort, m_barTall; // фон под полем и под полем с находками: оба сняты до показа
    static constexpr int BarPad = 10;
    int barHeight() const;
    void grabHome(const QRect& geo);
    void fitBar();                // начали искать или стёрли запрос — поле остаётся на месте, растёт верх
    void layoutBar();
    void leaveBar();              // понадобилось само меню
    void startSearchCaret();
    void applySearchRequest(const QString& text); // просьба с панели: курсор в поиске или сразу запрос

    int m_resizeEdges = 0;     // какие края тянем сейчас (0 — не тянем)
    int m_cursorEdges = 0;     // над какими краями сейчас курсор
    QRect m_resizeStart;
    QRect m_resizeTarget;          // куда тянут окно (применяется один раз за проход событий)
    bool m_resizeQueued = false;
    void applyResizeTarget();

    // Виджеты внутри меню (плитки-виджеты), см. design/WIDGET_DOCKING_DESIGN.md
    void setupDocking();
    void reconcileDocked();                        // settings.json (mode 4) и items.json (плитка) согласуются
    QSize widgetMinCells(const QString& id);
    QSize widgetCellsFor(const QString& id);       // во сколько ячеек встанет свободный виджет
    void previewDockDrop(const QString& id, const QPoint& global);
    // Перетаскивание виджета мышью: к краю меню, в свободное место, внутрь меню; Esc — отмена
    void onWidgetDrag(const QString& id, const QPoint& global);
    void finishWidgetDrag(const QString& id, int dx, int dy);
    void cancelWidgetDrag(const QString& id);
    QRect edgeSlot(const QString& id, int side) const;   // место в колонке у края, куда встал бы виджет
    void updateEdgeTarget(const QString& id, const QPoint& global);
    void updateDeskTarget(const QString& id, const QPoint& global);   // «Рядом с меню» или «Останется на столе»
    void hideEdgeHint();
    void writeWidgetCfg(const QString& id, const std::function<void(WidgetCfg&)>& change);   // только файл и сигнал
    // Сворачивание до строки заголовка и выбор виджета с клавиатуры (F6)
    // Свёрнутые виджеты квадратиками (FoldTiles.h, код — StartWindowFold.cpp)
    struct FoldEntry
    {
        QString id;
        int side = 1;           // 1 — левые, 2 — правые
        bool evicted = false;   // свернулся сам: в колонке не хватило места (в настройки не пишется)
    };
    int foldPlace() const;                          // Settings::widgetFold; нижняя строка выключена — над меню
    int foldRows(int width) const;
    QRect settleHome(QScreen* on);                  // где меню стоять с учётом ряда: ряд зависит от меню, меню — от ряда
    void updateHome();                              // состав ряда изменился — меню плавно поднимается или опускается
    QPoint homeShift() const;                       // сколько меню осталось проехать
    struct FoldCells
    {
        QRect strip;                                // окно ряда
        QHash<QString, QRect> cells;                // место каждого свёрнутого; у спрятанных в «⋯» — место «⋯»
        QStringList shown;                          // у кого есть свой квадратик
        QRect more;
    };
    FoldCells foldCells() const;                    // места квадратиков, на экране, для меню на своём месте
    int statusRight() const;                        // нижняя строка: левый край часов и номера версии
    void syncFold(const QHash<QString, QRect>& was);
    void foldLanded(const QString& id);
    void dropFold();                                // меню закрылось
    void foldMore(const QPoint& at);                // «⋯» в нижней строке
    FoldRow* foldRow();
    bool foldMotion() const;
    bool captureClean(const std::function<void()>& grab);   // снять экран без наших окон, не пряча их
    QList<FoldEntry> m_tiles;                       // кто сейчас квадратиком, в порядке реестра
    QHash<QString, int> m_tileIds;                  // то же на прошлой раскладке — видно, кто свернулся и раскрылся
    QHash<QString, int> m_openSeq;                  // кого раскрывали в этот раз и в каком порядке
    int m_openCount = 0;
    FoldRow* m_foldWin = nullptr;                   // ряд над меню или под ним
    FoldRow* m_foldChips = nullptr;                 // кнопки в нижней строке
    QHash<QString, QPointer<FoldFlight>> m_flights;
    QRect m_home;                                   // место меню, когда всё доехало
    QRect m_testHome;
    int m_foldRowsNow = 0;
    bool m_lifting = false, m_regrabAfter = false;
    QPointer<QVariantAnimation> m_lift;
    bool m_flyNow = false;                          // идёт нажатие: виджеты летят, а не появляются
    QString m_flyId;
    QPoint m_flyAt;
    // Стопка виджетов-окон (StartWindowStack.cpp)
    QList<WidgetInfo> widgetOrder() const;                       // порядок в колонке: стопка стоит на месте первого из неё
    QString stackHostAt(const QString& id, const QPoint& global) const;   // над каким окном-виджетом держат id
    bool showInWindowStack(QString id, int dir = 0);
    void setStackTop(QString id);                                // записать, кто сверху
    void flipWindowStack(const QString& id, int step);
    void addStackActions(QMenu& menu, const QString& id);
    bool stackActionChosen(const QAction* chosen, const QString& id);
    QString m_stackHost;                                         // отпустят сейчас — ляжет в стопку к нему
    QPointer<WidgetBase> m_flipOut;                              // кого только что пролистнули: спрятать сразу после показа нового
    SlotHint* m_edgeHint = nullptr;
    QRect m_deskDrop;        // отпустят сейчас — копия ляжет сюда, на рабочий стол
    int m_edgeSide = 0;      // к какому краю прилипнет перетаскиваемый виджет (0 — никуда)
    bool m_testShown = false;   // самопроверка: раскладывать виджеты, хотя меню не показано
    QString m_foldFocus;     // виджет, выбранный с клавиатуры
    bool tryDockDrop(const QString& id);
    bool dockAt(const QString& id, const QPoint& global);   // посадить окно виджета (или всю стопку) в меню
    void undoDock(const QList<Layout>& layouts, const QList<WidgetStack>& stacks, const QList<QPair<QString, WidgetCfg>>& cfgs);
    bool overWorkspace(const QPoint& global) const;
    void undockToWindow(const QString& id, int mode, const QPoint& globalTopLeft, const QStringList& rest = {});
    QString m_dockHover;     // какой свободный виджет сейчас тянут над плитками
    QString m_tearing;       // какой виджет сейчас отрывают от меню
    QPoint m_tearOffset;
    QHash<QString, QPoint> m_freeHold;
    QHash<QString, QPoint> m_freeAnchor;   // к какому краю меню привязан свободный виджет (при прилипании)   // пока растягивают меню: где на экране стоят свободные виджеты (не двигаются)
    QPoint m_resizePress;
};
