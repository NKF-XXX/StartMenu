#pragma once

#include <algorithm>
#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>
#include <functional>

// Положение «свободного» виджета: смещение его левого верхнего угла от левого верхнего угла меню.
// set == false — человек положение ещё не выбирал, виджет стоит на месте по умолчанию.
struct WidgetPos
{
    bool set = false;
    int dx = 0;
    int dy = 0;

    bool operator==(const WidgetPos&) const = default;
    static WidgetPos fromJson(const QJsonValue& v);
    QJsonValue toJson() const;
};

// Настройки одного виджета рядом с меню (src/widgets). В файле: "widgets": {"mixer": {"mode": 1, "pos": {...}, "w": 0, "h": 0}}
struct WidgetCfg
{
    QString id;                      // как в WidgetRegistry: «mixer»…
    int mode = 0;                    // 0 — выкл, 1 — слева от меню, 2 — справа от меню, 3 — свободно (тянуть мышью), 4 — в меню (плитка в items.json)
    int back = 3;                    // 1..3 — в какой режим вернуться при откреплении из меню
    WidgetPos pos;                  // где стоит в режиме «свободно»
    QSize size{0, 0};                // размер, заданный мышью за правый нижний угол; 0 — по содержимому (своя ширина/высота отдельно)
    bool collapsed = false;          // свёрнут до строки заголовка (у края и свободный; в меню не действует)
    QJsonArray panelSpot;            // где и какой ширины стоял на панели, пока его с неё не убрали выбором места: элементы с номером "at"
    QJsonObject last;                // где стоял до выключения переключателем: {"mode", "panel": [элементы с номером "at"], "stack", "at", "top"}

    bool operator==(const WidgetCfg&) const = default;
    // Отпустили после перетаскивания: side 1/2 — в колонку у левого/правого края, 0 — свободно по смещению от меню
    void placeAt(int side, const QPoint& offset);
    static WidgetCfg fromJson(const QString& id, const QJsonValue& v);
    QJsonValue toJson() const;
};

// Стопка виджетов-окон: стоят на одном месте, виден top. Место, размер и сторона (mode, pos, size, collapsed) у всех одинаковые.
// Стопка внутри меню хранится отдельно, в плитке (Tile::stack).
struct WidgetStack
{
    QStringList ids;
    QString top;
    int mode = 3;       // общий режим 1..3; у кого он другой (сменили в настройках) — тот из стопки вышел

    bool operator==(const WidgetStack&) const = default;
};

// Виджет на рабочем столе (DeskLayer). Отдельно от widgets: это копия, место рядом с меню остаётся за виджетом
struct DeskItem
{
    QString id;             // как в WidgetRegistry
    QString screen;         // монитор: «имя|серийный номер»
    bool primary = true;    // стоял на основном: сменили монитор — встанет на новый основной
    QPoint pos;             // от левого верхнего угла монитора
    bool placed = true;     // false — положили из меню панели: место выберет DeskLayer
    QSize size{0, 0};       // размер карточки; 0 — по содержимому
    bool row = false;       // вид «строка», как островок панели
    bool top = false;       // поверх окон
    bool fixed = false;     // не двигать

    bool operator==(const DeskItem&) const = default;
    static DeskItem fromJson(const QJsonValue& v);
    QJsonValue toJson() const;
};

// Кнопка на боковой панели в порядке сверху вниз. id: «tiles», «apps», «clipboard», «sound», «theme», «run», «settings», «power»,
// «spacer» (пустое место: что выше — прижато к верху, что ниже — к низу), «folder:<путь>» (папка быстрого доступа), «c:<id>» (своя кнопка).
struct SideEntry
{
    QString id;
    bool visible = true;

    bool operator==(const SideEntry&) const = default;
};

// Своя кнопка боковой панели: значок из набора (glyph) или из файла (icon, а если пусто — из того, что она запускает).
struct SideCustom
{
    QString id;      // «1», «2»… — внутри файла настроек, на экране не виден
    QString name;
    QString tip;     // подсказка; пусто — название
    QString glyph;   // имя значка из Glyphs; пусто — значок из файла
    QString icon;    // файл, откуда взять значок (exe, ярлык, картинка)
    QString path;    // что запускать: программа, папка, ссылка
    QString args;

    bool operator==(const SideCustom&) const = default;
};

// Элемент нижней панели задач: плоский упорядоченный список. span — ширина в «ячейках» (1 — значок, 2–3 — со значением).
struct TaskbarItem
{
    QString instanceId;   // уникален внутри панели
    QString widgetId;     // что это: «start», «apps», «lang», «net», «sound», «battery», «clock»…
    int span = 1;
    int edge = 0;         // выравнивание: 0 — в центральном блоке, 1 — у левого края экрана, 2 — у правого (у «start» и «apps» всегда 0)
    int join = -1;        // остров: -1 — авто (по классу элемента), 0 — отдельный, 1 — слит с предыдущим элементом той же группы
    // Свободное положение острова по оси X (хранится у первого элемента острова). anchor 0 — человек остров не двигал (естественная раскладка),
    // 1 — dx от левого края панели до левого края острова, 2 — от центра панели (смещение центра острова; только старые файлы), 3 — от правого края
    // (dx <= 0, до правого края острова), 4 / 5 — от левого / правого края дока «Пуск + программы» (dx — расстояние до этого края)
    int dx = 0;
    int anchor = 0;
    int dx2 = 0, anchor2 = 0; // то же для другой ориентации панели (лежачая ↔ столбиком): меняет местами Settings::alignItems
    int join2 = -2, edge2 = -1, ord2 = -1; // там же: слипание, край и место в списке; -2 / -1 — своих ещё нет, берутся нынешние

    static TaskbarItem fromJson(const QJsonObject& o);
    QJsonObject toJson() const;
    bool operator==(const TaskbarItem&) const = default;
};

// Настройки внешнего вида и поведения. Файл: %APPDATA%/StartMenu/settings.json
// Окно настроек (StartMenu.exe --settings) меняет файл и шлёт сигнал открытому меню и процессу трея.
struct Settings
{
    enum class Effect { None, Acrylic, Blur, Liquid }; // фон: сплошной / матовое стекло Windows / своё размытие / жидкое стекло
    enum class Position { Center, Left, StartButton }; // StartButton — над кнопкой «Пуск» нашей панели
    enum class Animation { None, Fade, Slide };

    int skin = 0;                    // стиль оформления (Skin::Kind)
    int theme = 2;                   // тема: 0 — тёмная, 1 — светлая, 2 — как в Windows, 3 — по расписанию (день светлая, вечер тёмная)
    int lightFromMin = 7 * 60;       // по расписанию: с какой минуты суток включается светлая тема (07:00)
    int darkFromMin = 20 * 60;       // и с какой — тёмная (20:00)
    bool noMotion = false;           // «Без анимации»: движения нет нигде; части (появление меню, волна…) сохраняют свой выбор
    bool themeFade = true;           // плавная смена темы, пока меню на экране
    static bool scheduleLight(int lightFrom, int darkFrom, int minuteOfDay); // попадает ли время в «светлый» промежуток
    QString language = QStringLiteral("auto"); // язык интерфейса: «auto» — как в Windows, или код («en», «de»…)
    int preset = 1;                  // готовый набор: 0 — «Свои настройки», 1 стандартный, 5 компактный, 6 прозрачный, 7 сплошной, 8 крупный

    // Фон
    QColor background{20, 20, 22};
    // Ползунок фона ведут в меню: значения сразу уходят панели одним числом, не через файл
    static unsigned packBackground(int opacity, int barOpacity, int blur) { return unsigned(opacity & 0xFF) | unsigned(barOpacity & 0xFF) << 8 | unsigned(blur & 0xFF) << 16; }
    void takeBackground(unsigned v)
    {
        opacity = std::clamp(int(v & 0xFF), 0, 100);
        taskbarOpacity = std::clamp(int(v >> 8 & 0xFF), 0, 100);
        blurRadius = std::clamp(int(v >> 16 & 0xFF), 4, 120);
    }
    static inline QColor underMenu;      // средний цвет экрана под меню перед открытием; не снимали — пустой
    static QColor menuBack();            // он же с заливкой меню: на чём на самом деле стоит текст
    static bool wantsDeep(const QColor& back, bool was = false); // тёмная тема над светлым: белый текст уже не прочитать
    static bool wantsPale(const QColor& back, bool was = false); // was — уже белый: зазор, чтобы на границе цвет не мигал
    static int lightOpacity(int percent, int thicker); // светлая тема: фон плотнее, чем на ползунке, но 0 — это 0
    int opacity = 96;                // %, непрозрачность фона панели
    Effect effect = Effect::None;
    int blurRadius = 40;             // сила своего размытия (Effect::Blur и Liquid)
    int glassStrength = 60;          // «Сила стекла» для жидкого стекла, 0..100
    int glassFilm = 50;              // мыльная плёнка на жидком стекле, 0..100: 0 — нет совсем
    float filmStrength() const { return glassFilm / 50.f; }
    bool glassFilmAll = false;       // мыльная плёнка на всём жидком стекле, а не только по краю
    bool grabsBackdrop() const { return effect == Effect::Blur || effect == Effect::Liquid; } // фон рисуем сами из снимка экрана
    // Обои движутся (Wallpaper Engine, Lively…): снимок под меню застыл бы, поэтому «Размытие» и подложку
    // «Жидкого стекла» рисует сама Windows, как под панелью; край, блик и плёнку стекла кладём сверху (Skin::paintPanel).
    // Не настройка: меню проверяет при каждом открытии
    static inline bool ownWindow = false;   // окно настроек: фон у него свой, плотный — текст не осветляем
    double paperGlare() const;              // 0…1: насколько светлые обои мешают светлому тексту
    static inline bool liveWallpaper = false;
    bool usesShot() const { return grabsBackdrop() && !liveWallpaper; } // большим окнам нужен снимок экрана: при живых обоях их фон размывает Windows
    Effect shownEffect() const { return grabsBackdrop() && liveWallpaper ? Effect::Acrylic : effect; }
    int radius = 12;                 // скругление углов окна
    QColor accent{76, 141, 255};
    bool systemAccent = false;       // брать акцентный цвет из Windows
    QColor textColor{237, 239, 244};
    QColor groupColor{255, 255, 255};
    int groupOpacity = 6;            // %, фон групп «с фоном»
    int tileOpacity = 6;             // %, фон плиток в «чистых» группах
    bool border = true;              // тонкая рамка по краю окна
    QString avatarPath;              // своя картинка профиля; пусто — из учётной записи Windows

    // Плитки
    int cell = 46;                   // размер ячейки, px (средняя плитка = 2 ячейки)
    bool showLabels = true;
    bool adaptive = true;            // плитки и группы подстраиваются под размер окна
    int fontPx = 12;

    // Окно
    int width = 1400;
    int height = 520;
    Position position = Position::Center;
    int bottomGap = 12;
    Animation animation = Animation::Slide;
    int animationMs = 140;

    // Поведение
    int startMenuKind = 0;           // 0 — наше меню (острова), 1 — родное меню Windows
    bool winKey = true;              // одиночное нажатие Win открывает меню
    bool startButton = true;         // клик по кнопке «Пуск» на панели задач открывает меню
    bool recentProjects = true;      // недавние проекты Unreal и After Effects в меню программ и в поиске
    bool closeOnLaunch = true;       // закрывать меню после запуска приложения
    bool fileSearch = true;         // файлы в поиске меню (нужна служба Windows Search)
    QStringList islandsWidgetOff;            // виджет «Свои островки»: какие в нём не показывать (папки)
    QString countdownMain;                   // виджет «Сколько осталось»: id дела крупно; пусто — ближайшее
    QStringList searchSites;         // свои сайты: «слово адрес с %s» — «гх котики» ищет сразу там
    QString searchEngine = QStringLiteral("google"); // google, yandex, bing, duckduckgo или свой адрес с «%s»
    QStringList hiddenApps;          // убраны из «Все приложения» (в поиске остаются): «путь\nназвание»
    bool appHidden(const QString& path) const;
    void setAppHidden(const QString& path, const QString& name, bool hide);
    bool newGroupHint = false;       // «+ Новая группа» на пустом месте меню под курсором
    bool tileHoverZoom = true;      // значок плитки под курсором плавно подрастает
    int tileZoomSize = 15;          // на сколько подрастает, %
    int tileZoomMs = 150;           // за сколько подрастает, мс
    int iconFilmMenu = 0;           // живые значки в меню: 0 — играют всегда, 1 — под курсором, 2 — стоят
    int iconFilmPanel = 0;          // то же на панели
    bool recentQueries = true;      // недавние запросы под пустым полем поиска (recent-searches.json)
    bool recentRow = false;          // ряд «Недавнее» внизу меню; выключен — файлы не читаются
    bool standby = true;            // держать меню наготове (открывается мгновенно, +≈10 МБ в простое)
    bool reserveMemory = false;      // + закрепить его память в ОЗУ: мгновенно даже когда ОЗУ занята рендером
    int tileFill = 0;                // фон плитки из иконки: 0 — нет, 1 — цвет иконки, 2 — размытая иконка
    int tileFillOpacity = 85;        // %, непрозрачность этой заливки (100 — полностью)
    int folderView = 0;              // вид папок в меню: 0 — как у группы, 1 — строкой, 2 — плиткой
    int linkView = 0;                // то же для ссылок на сайты
    // Виджеты рядом с меню (микшер и др.) — по записи на виджет. Старые ключи widgetMixer/widgetMixerPos переносятся при загрузке.
    QList<WidgetCfg> widgets;
    QList<WidgetStack> widgetStacks;
    QList<DeskItem> desktopWidgets;   // на рабочем столе; каждый виджет — не больше одного раза
    bool onDesktop(const QString& id) const;
    bool wantsStandby() const { return standby || reserveMemory || !desktopWidgets.isEmpty(); }   // виджеты стола живут в процессе меню
    const WidgetStack* widgetStack(const QString& id) const;             // в какой стопке; nullptr — ни в какой
    bool joinWidgetStack(const QString& id, const QString& host, const QSize& size);   // id (со своей стопкой) — сверху к host, на его место
    void leaveWidgetStack(const QString& id);
    void syncWidgetStack(const QString& id);   // у id поменяли место или размер — то же остальным; выключили или унесли в меню — вышел
    void sanitizeWidgetStacks();
    bool snapWidgets = true;         // свободные виджеты прилипают к краям меню и друг друга, показывают направляющие (Alt — без прилипания)
    int widgetFold = 0;              // куда сворачивается виджет: 0 — квадратиком над меню, 1 — под меню, 2 — в нижнюю строку меню, 3 — на месте, до заголовка
    const WidgetCfg& widgetCfg(const QString& id) const;   // записи нет — значения по умолчанию (выключен)
    WidgetCfg& editWidget(const QString& id);              // записи нет — создаёт
    int mediaPlayer = 1;             // плеер: 0 — выключен, 1 — компактный в строке поиска, 2 — панель над меню
    int mediaArt = 0;                // обложка в панели: 0 — миниатюра, 1 — на весь фон
    int mediaArtOpacity = 45;        // %, яркость обложки-фона
    bool mediaWave = true;           // волна на ползунке, пока играет
    bool mediaGlow = true;           // подсветка снизу панели в ритм музыки
    int mediaGlowLevel = 100;        // её сила у плеера в меню и на панели, % (1…100)
    bool playerSpill = true;         // отсвет плееров (большого и на панели) на меню
    int playerSpillLevel = 60;       // его сила, % (10…100)
    QString linkBrowser;             // чем открывать ссылки на сайты: пусто — браузер по умолчанию, иначе путь к exe
    bool clipboardHistory = false;   // история буфера обмена (кнопка слева, точка — есть новое); включается в мастере
    bool systemMonitor = false;      // ЦП / ОЗУ / ГП / диск в нижней строке меню
    int monitorMetrics = 15;         // что показывает монитор: биты 1 — ЦП, 2 — ОЗУ, 4 — ГП, 8 — диск C, 16 — видеопамять
    bool statusBar = true;           // нижняя строка меню вообще (выкл — высота 0, место отдаётся плиткам)
    bool statusTip = true;           // в ней: что за плитка под курсором (название и путь)
    bool statusClock = false;        // в ней: часы и дата
    bool statusVersion = true;       // в ней: номер версии и значок обновления
    // Боковая панель: порядок и видимость кнопок (пусто — как по умолчанию) и свои кнопки (до 8)
    QList<SideEntry> sideLayout;
    QList<SideCustom> sideCustom;
    // Своя панель задач (отдельный процесс --taskbar). Список пуст и ключа в файле нет — набор по умолчанию.
    bool taskbarEnabled = false;
    bool taskbarHideNative = true;   // пока наша панель работает, родная прячется (автоскрытие); снимается при выходе
    bool taskbarReserve = true;      // панель — AppBar: резервирует место внизу экрана (выкл — плавает поверх окон)
    int taskbarWaitSideX = -1, taskbarShelfSideX = -1; // те же места, когда панель сбоку: там своя длина
    int& waitPlace() { return panelSide() ? taskbarWaitSideX : taskbarWaitX; }
    int& shelfPlace() { return panelSide() ? taskbarShelfSideX : taskbarShelfX; }
    int taskbarWaitX = -1;           // то же для «Ждёт вас»; -1 — у часов
    int taskbarShelfX = -1;          // куда человек поставил «Полку» (середина, логические px); -1 — у программ
    int taskbarSide = 0;             // край экрана: 0 — снизу, 1 — сверху, 2 — слева, 3 — справа
    bool panelTop() const { return taskbarEnabled && taskbarSide == 1; } // меню и окошки тогда раскрываются вниз
    bool panelLeft() const { return taskbarEnabled && taskbarSide == 2; }
    bool panelRight() const { return taskbarEnabled && taskbarSide == 3; }
    bool panelSide() const { return panelLeft() || panelRight(); }       // панель столбиком: всё раскрывается вбок
    bool panelHangs() const { return panelTop(); }                        // меню «Пуск» висит от верха экрана: поиск вверху, ряды и плеер под ним
    QPoint panelOut() const { return panelLeft() ? QPoint(-1, 0) : panelRight() ? QPoint(1, 0) : QPoint(0, panelTop() ? -1 : 1); } // в сторону панели
    int panelThick() const { return panelSide() ? 66 : 50; }             // сколько места у края занимает панель, логические px
    int taskbarScreens = 0;          // другие мониторы: 0 — панель Windows, 1 — повтор основной, 2 — только «Пуск», 3 — свои островки (taskbarItems2)
    int taskbarScreenApps = 1;       // окна на панелях: 0 — все везде, 1 — на основной все, на других только свои, 2 — на каждой только свои
    int taskbarAutoHide = 0;         // прятать панель: 0 — нет, 1 — всегда, 2 — когда на неё заходит окно (место тогда не резервируем)
    bool taskbarReserves() const { return taskbarReserve && taskbarAutoHide == 0; }
    bool taskbarInk = true;          // островок под курсором заливается светлым, текст меняет цвет на противоположный
    int taskbarHoverFx = 0;          // эффект кнопок дока: 0 — только подсветка, 1 — увеличение как в macOS, 2 — прыжок
    int taskbarStyle = 0;            // вид островов: 0 — как у меню, 1 Классический, 2 Studio, 3 Bento, 4 Fluent (5, «Стекло», — только вместе с меню)
    int taskbarTheme = -1;           // тема панели: -1 — как у меню, 0 тёмная, 1 светлая, 2 как в Windows (действует только в процессе панели)
    static inline bool secondPanel = false;  // этот процесс — панель не основного монитора: свой состав он видит как taskbarItems, основной — как taskbarItems2
    static inline bool panelProcess = false; // этот процесс — панель задач (--taskbar): у неё может быть своя тема
    int panelAccent = 0;             // цвет активных элементов панели: 0 — монохром (белый/серый), 1 — цвет акцента
    int taskbarMode = 0;             // раскладка: 0 — острова по краям, 1 — острова вместе по центру, 2 — сплошная подложка и острова на ней
    int taskbarMatch = 0;            // фон: 0 — панель как меню, 1 — меню как панель (тёмное и плотное), 2 — каждый по-своему
    int taskbarOpacity = 86;         // непрозрачность фона панели (при 1 и 2), %
    int taskbarMenuEffect = -1;      // при 1 размытие выключили общей галочкой: какой effect вернуть меню потом
    void restoreMenuEffect();        // фон больше не «меню как панель» — у меню снова своё стекло
    bool taskbarBlur = true;         // своё размытие (при 2); при общем фоне — effect, как у меню
    bool taskbarGlass() const { return taskbarMatch != 2 ? effect != Effect::None : taskbarBlur; }
    int taskbarLook = 1;             // вид: 0 — острова, 1 — сплошная полоса, 2 — она же с чёрточками, 3 — одна плашка, 4 — по ситуации (PanelKind::Kind)
    bool taskbarCells36V1 = false;   // ячейки «загрузки», языка и звука сузились до 36 px: стоявшие вплотную группы один раз подтянуты
    bool taskbarCalWeeks = false;    // календарь по клику на часы: номера недель слева от сетки
    bool taskbarAmbient = false;     // мягкая подсветка полосы от острова плеера, пока играет музыка («дыхание»)
    int taskbarAmbientLevel = 40;    // её насыщенность, %
    bool taskbarSoundExpand = true;  // остров звука раскрывается: быстрые кнопки рядом со значком громкости
    int taskbarSoundBtns = 63;       // какие кнопки: биты 1 Wi-Fi, 2 Bluetooth, 4 режим полёта, 8 «не беспокоить», 16 микрофон, 32 вывод звука
    bool taskbarClockNearV1 = false; // одинокие часы у дальнего края уже один раз придвинуты к правой группе (дальше место — выбор человека)
    bool taskbarSoundHintSeen = false; // подсказка первого раза у острова звука уже показана (память программы, не настройка)
    bool taskbarPrivacyDot = true;   // точка на значке звука (или микрофона), пока программа использует микрофон или камеру
    bool taskbarClockWeather = false; // часы: температура в строке даты (из кэша виджета погоды, без своих запросов)
    bool taskbarShotIsland = true;   // временный остров «Снимок экрана» на 6 с
    bool taskbarColorIsland = true;  // остров с цветом: скопировали #RRGGBB — клик отдаёт его для Unreal
    bool taskbarDownloads = true;    // остров загрузки: файл качается в папку «Загрузки»
    bool taskbarWait = true;         // «Ждёт вас»: закончившееся и ждущее ответа — одним островом
    int taskbarAttention = 0;        // напоминание привлекает внимание: 0 — заметно (капля, мигание, пульс), 1 — спокойно, 2 — без движения
    bool taskbarEdge = true;         // живая кромка: верхняя линия панели — ход таймера или рендера
    bool taskbarPalette = true;      // «Палитра»: цвета, скопированные сегодня
    bool taskbarReturn = true;       // «Вернуться к делу»: после перерыва — где остановились
    bool taskbarAppIslands = true;   // острова под программу: стоят, пока она впереди
    QMap<QString, int> taskbarAppItems; // какие: имя exe в нижнем регистре → биты TaskbarWindow::CtxBit
    QString calendarLink;            // «Следующая встреча»: ссылка iCal, зашифрована (CalendarFeed::seal); пусто — выключено
    bool taskbarIslands = false;               // свои островки со сценариями (UserIsland): по умолчанию выключены
    QString taskbarAuto = QStringLiteral("wav"); // «Автообработка»: что делать с брошенным файлом — формат или half (сжать в 2 раза)
    bool taskbarShelf = true;        // «Полка на панели»: остров для файлов
    bool taskbarCopyIsland = false;  // временный остров «Скопировано» (только тип, без содержимого)
    bool taskbarCapsule = true;      // остров событий меняет размер под содержимое; в нём же музыка, таймер и громкость
    bool taskbarLyrics = false;      // текст песни над островком музыки: название и исполнитель уходят на lrclib.net
    int taskbarLyricsLight = 0;      // 0 — свет идёт по словам, 1 — светится вся строка
    int taskbarLyricsDelay = 0;      // десятые доли секунды: на сколько текст любой песни идёт позже (звук в Bluetooth-наушниках запаздывает)
    bool taskbarGraphs = true;       // «Монитор» и «Скорость интернета» на панели: линия за последние полминуты вместо полоски
    bool taskbarCapsIsland = false;  // временный остров «Caps Lock включён» на 2 с
    int taskbarTimerTear = 300;      // на сколько px увести таймер вверх, чтобы он отцепился от панели
    int taskbarFocusMin = 50;        // «Фокус» по среднему клику на часы: 25, 50 или 90 минут
    bool taskbarProgress = true;     // линия под значком программы показывает её прогресс (ITaskbarList3)
    bool taskbarBadges = true;       // бейджи, которые программы ставят на свой значок (число сообщений и т. п.)
    bool taskbarNumbers = true;      // Win+1…9, 0 — программы дока; зажатая Win показывает номера
    bool taskbarMiddleClose = false; // средний клик по значку программы: закрыть окно (иначе — новое окно, как в Windows)
    bool taskbarAppVolume = true;    // колесо над значком программы — её громкость, Ctrl и клик — без звука
    bool taskbarRender = true;       // сторож рендера: остров, пока After Effects, Media Encoder, Unreal или Blender рендерят
    bool taskbarRenderSleep = false; // после рендера — сон с отсчётом 60 с (для отдельного рендера — кнопка на острове)
    int taskbarGameBar = 0;          // меню открыли поверх игры на весь экран: 0 — панель вместе с меню, 1 — не показывать
    int taskbarGameItems = 1;        // что на ней тогда: 0 — звук, плеер, часы, 1 — вся панель
    bool taskbarNotify = true;       // у часов — тихий счётчик уведомлений Windows (только количество)
    int taskbarTrayColor = 1;        // значки трея: 0 — монохром, 1 — как в приложении
    // Вид панели с учётом «как у меню»: skin 0 Классический → 1, 1 Studio → 2, 2 Bento → 3, 3 Fluent и 4 Стекло → 4
    int taskbarStyleEff() const { return taskbarStyle >= 1 && taskbarStyle <= 4 ? taskbarStyle : (skin >= 0 && skin <= 4 ? skin + 1 : 1); }
    mutable QList<TaskbarItem> taskbarItems;
    mutable QList<TaskbarItem> taskbarItems2; // состав панелей других мониторов (режим «свои островки»)
    mutable bool itemsVertical = false;      // места островов в taskbarItems сейчас — для панели столбиком (у лежачей и стоячей они свои)
    void alignItems(bool vertical) const;
    mutable bool panelsSwapped = false;
    void swapPanels() const;         // процесс второй панели в режиме «свои островки»: списки меняются местами
    mutable bool taskbarItems2Set = false;
    mutable bool taskbarItemsSet = false;    // человек менял состав (пустой список — это тоже выбор)
    int taskbarTrayOpen = 0;         // стрелка трея: 0 — значки раскрываются на панели, 1 — в окошке рядом с ней
    bool taskbarTrayNewFold = false; // новые, ещё не виденные значки сразу уходят за стрелку
    bool taskbarTrayAdded = false;   // «Трей» уже один раз добавлен в сохранённый список (дальше состав — выбор человека)
    bool taskbarTrayAll = true;      // трей: показывать и значки без подсказки и без IsPromoted (иначе — с подсказкой или закреплённые)
    bool taskbarTrayNative = true;   // трей: свой приёмник Shell_NotifyIcon (TrayHost) — клик и правый клик как в Windows, родные меню
    bool taskbarTrayMaxV2 = false;   // «максимум значков» уже переведён на «все» (0): сохранённое когда-то умолчание 8 один раз заменяется на 0
    bool taskbarFreeV2 = true;       // положения островов записаны по новым правилам (якорь только у перетащенного); у файла без флага один раз сбрасываются
    QStringList taskbarPins;         // закреплённые программы (полные пути) и группы меню ("group:<id>", см. GroupStack)
    // Трей: какие значки показывать на острове. Остальные запущенные — «свёрнутые» (прячутся за шевроном, раскрываются по нажатию).
    QStringList taskbarTrayHidden;   // свёрнутые значки: путь exe в нижнем регистре, «/» (TrayApp::key); пусто — все видны
    QStringList taskbarTrayKnown;    // все значки, что когда-либо видели: «путь|имя» (до 64), чтобы выбирать и не запущенные сейчас
    QStringList taskbarTrayGone;     // скрытые полностью: путь exe как у Hidden; нигде в панели не показываются (ни на острове, ни за шевроном). Сильнее Hidden
    enum class TrayState { Shown, Folded, Gone };
    TrayState trayState(const QString& key) const { return taskbarTrayGone.contains(key) ? TrayState::Gone : (taskbarTrayHidden.contains(key) ? TrayState::Folded : TrayState::Shown); }
    void setTrayState(const QString& key, TrayState st);   // один ключ живёт ровно в одном из списков Hidden / Gone
    static constexpr int TrayKnownMax = 64;
    static QString trayKey(const QString& path);   // нормализация пути для taskbarTrayHidden и ключа записи Known
    static QString trayEntryKey(const QString& e) { return trayKey(e.section(QLatin1Char('|'), 0, 0)); }
    static QString trayEntryName(const QString& e) { const int i = e.indexOf(QLatin1Char('|')); return i < 0 ? e : e.mid(i + 1); }
    // Папка программы меняется с каждым обновлением (магазин Windows, app-1.2.3, драйверы): путь без версии, иначе пусто
    static QString trayFamily(const QString& key);
    QStringList trayStrangers(const QStringList& keys) const; // из keys — те, кого трей ещё не видел ни в этой, ни в прежней версии
    static bool trayFileGone(const QString& key);  // файла точно нет; отключённый диск и «нет доступа» — не повод забывать
    // Забыть переехавшие и удалённые программы. fresh — только что впервые увиденные: наследуют выбор прежней версии;
    // пусто — полная уборка, вместе с теми, у кого версий не бывает
    void tidyTray(const QStringList& fresh, const std::function<bool(const QString&)>& gone = trayFileGone);
    void readTray(const QJsonObject& o);
    void writeTray(QJsonObject& o) const;           // только то, что не по умолчанию
    // save() не пишет списки трея из памяти (у процесса они могут быть устаревшими — «воскресали» сброшенные), а переносит их из файла.
    static void keepTrayFromDisk(QJsonObject& o, const QJsonObject& disk);
    // Правит только поля трея в файле под замком (остальное не трогает), обновляет их у этого процесса и будит окно настроек
    // (wakeWindow = false — когда правка идёт из самого окна настроек). Это единственный способ изменить списки трея.
    // edit получает копию с актуальными полями из файла. false — файл не прочитался, ничего не записано.
    static bool editTray(const std::function<void(Settings&)>& edit, bool wakeWindow = true);
    static void reloadTray();        // подтянуть списки трея, если файл изменил другой процесс или человек (дёшево: смотрит время файла)
    bool showHints = false;          // подсказки клавиш и счётчики групп/плиток
    // Микшер громкости: какие приложения показывать
    QStringList mixerHidden;         // скрытые приложения: имя exe в нижнем регистре («nvidia broadcast.exe»); «system-sounds» скрыть нельзя
    bool mixerShowIdle = true;       // показывать и молчащие приложения (а не только играющие прямо сейчас)
    QStringList mixerKnown;          // все, что когда-либо видели в сессиях: «имя.exe|красивое имя» (до 64), чтобы выбирать в настройках
    static constexpr int MixerKnownMax = 64;
    static QString mixerEntryKey(const QString& e) { return e.section(QLatin1Char('|'), 0, 0).toLower(); }   // имя exe из записи mixerKnown
    static QString mixerEntryName(const QString& e) { const int i = e.indexOf(QLatin1Char('|')); return i < 0 ? e : e.mid(i + 1); }
    void readMixer(const QJsonObject& o);
    void writeMixer(QJsonObject& o) const;   // только то, что не по умолчанию
    // Правит только поля микшера в файле под замком (остальное не трогает) и обновляет их у этого процесса; будит окно настроек.
    // edit получает копию с актуальными полями из файла. false — файл не прочитался, ничего не записано.
    static bool editMixer(const std::function<void(Settings&)>& edit);
    static void reloadMixer();       // подтянуть поля микшера, если файл изменил другой процесс (дёшево: смотрит время файла)
    // Пункты меню кнопки питания (что показывать)
    bool powerLock = true;           // Блокировка
    bool powerSignOut = true;        // Выход из системы
    bool powerSleep = true;          // Спящий режим
    bool powerHibernate = true;      // Гибернация (если включена в Windows)
    bool powerRestart = true;        // Перезагрузка
    bool powerShutdown = true;       // Завершение работы
    // Лимиты ИИ (виджеты Claude / ChatGPT / Gemini). Читать файлы входа этих программ и обращаться к их серверам можно только с явного согласия.
    bool limitsConsent = false;
    bool limitsConsentMigrated = false;   // согласие выставлено само при переходе: виджеты лимитов у человека уже работали
    static bool limitsUsedBefore(const QJsonObject& o, bool cachePresent);   // по сохранённым настройкам: пользовались ли виджетами лимитов (чистая функция)
    static QString limitsDataPath(const QString& widgetId);                  // %LOCALAPPDATA%/StartMenu/widgets/<id>.json: флаг и кэш виджета
    static QStringList limitsWidgetIds();                                    // claudelimits, codexlimits, geminilimits
    // Единые виджеты (меню и панель, WidgetCatalog): общие настройки
    int sysmonMetrics = 3;           // «Монитор»: какие метры показывать, биты 1 — ЦП, 2 — ОЗУ, 4 — ГП, 8 — диск C (хотя бы один)
    bool sysmonNet = false;          // «Монитор» в меню и на столе: строка сети (раньше шла вместе со всеми четырьмя метрами)
    int limitsServices = 1;          // «Лимиты ИИ»: какие сервисы, биты 1 — Claude, 2 — ChatGPT (хотя бы один)
    // Города — один список на всех: виджет «Часы», часы панели и элемент «Время в городах» (идентификаторы поясов IANA), до ClockZonesMax; пустой список — без мирового времени
    static constexpr int ClockZonesMax = 6;
    QStringList clockZones{QStringLiteral("Europe/London"), QStringLiteral("America/New_York"), QStringLiteral("Asia/Tokyo")};
    static QStringList clockZonesFrom(const QJsonValue& v, const QStringList& fallback);   // чужие значения отбрасываются
    bool taskbarCities = false;      // показывать эти города прямо в часах панели
    QStringList panelZones() const;  // города, которые видны на панели: в часах или в своём элементе
    bool widgetsUnifiedV1 = false;   // виджеты меню и элементы панели уже объединены (миграция один раз при загрузке)
    mutable bool unifiedUnsaved = false;   // load() объединил старые данные, файл ещё старый: save() сначала делает копию settings.before-widgets.json
    static int sysmonMask(int v) { v &= 31; return v ? v : 3; } // 16 — видеопамять
    static int limitsMask(int v) { v &= 3; return v ? v : 1; }
    // Правит только общие поля виджетов (sysmonMetrics, limitsServices) в файле под замком и обновляет их у этого процесса;
    // будит окно настроек. false — файл не прочитался, ничего не записано.
    static bool editWidgetOpts(const std::function<void(Settings&)>& edit);
    // Миграция «единые виджеты» (Settings::load): старые виды панели cpu/ram/gpu/storage, claude/chatgpt (и совсем старые
    // monitor, limits) и виджет меню codexlimits сводятся к sysmon / ailimits / claudelimits; маски — по тому, что стояло.
    // Возвращает true, если что-то поменялось. Чистая функция над разобранными данными (без файлов).
    static bool unifyWidgets(Settings& s);   // правит s.taskbarItems (до sanitize), s.widgets и маски
    bool checkUpdates = true;        // иногда (раз в 30 минут) спрашивать GitHub о новой версии
    QString hiddenUpdate;            // версия, о которой человек попросил больше не напоминать
    QString lastSeenVersion;         // версия, для которой человек уже видел карточку «Что нового»
    bool showWhatsNew = true;        // показывать карточку «Что нового» после обновления
    bool autoUpdate = false;         // сама скачивать и ставить новую версию (раз в сутки, не во время игры)
    qint64 lastAutoUpdate = 0;       // когда последний раз запускали автоустановку (секунды Unix)
    bool mediaColor = true;          // цвета обложки у плеера в меню, плеера на панели и отсвета; выключено — нейтральные

    // Вид каждого стиля отдельно: {"0": {...}, "1": {...}} — смена стиля не затирает настройки другого.
    mutable QJsonObject styles;

    static Settings& get();
    bool loadFailed = false; // settings.json не прочитался — сохранять поверх нельзя
    void load();
    void save() const;
    void apply() const;
    bool restoreStyle(int newSkin);  // переключить стиль; true — у него был сохранённый вид, он восстановлен
    void readLook(const QJsonObject& o);
    QJsonObject lookJson() const;              // переносит значения в Theme
    static QString filePath();
    static QColor windowsAccent();
    static bool windowsLight();      // в Windows включена светлая тема приложений
    // Стиль Fluent берёт цвет у обоев, пока человек не выбрал свой: фон и акцент — каждый сам по себе
    static constexpr QRgb FluentBack = 0xFF1A1C24, FluentAccent = 0xFF8CB8FF;
    bool paperBack() const { return skin == 3 && background.rgb() == FluentBack; }
    bool paperAccent() const { return skin == 3 && !systemAccent && accent.rgb() == FluentAccent; }
    bool wantsLight() const;         // какая тема должна быть сейчас
    int themeEff() const { return panelProcess && taskbarTheme >= 0 ? taskbarTheme : theme; } // тема этого процесса: 0..3
};

// Можно ли виджету лимитов читать файл входа и ходить в сеть: нужны согласие владельца и включённый виджет.
// Чистая функция: все места чтения токена и запросов проверяют только её (и --selftest-taskbar).
inline bool allowLimitsAccess(bool consent, bool widgetEnabled = true)
{
    return consent && widgetEnabled;
}
