#pragma once
#include <QColor>
#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>

struct Item
{
    QString name;
    QString path;   // exe, .lnk, .uproject, папка, shell:AppsFolder\... — всё, что понимает ShellExecute
    QString args;
    QString icon;   // откуда брать иконку, если не из path (например, для страниц «Параметров»)
};

enum class TileSize { Small, Medium, Wide, Large };

struct Tile
{
    Item item;                 // у папки: item.name — название, path пустой
    TileSize size = TileSize::Medium;
    bool isFolder = false;
    int label = -1;            // подпись: -1 — как у группы, 0 — скрыта, 1 — видна
    QString image;             // своё изображение вместо фона и иконки (путь к файлу)
    QList<Item> children;      // содержимое папки
    QString widget;            // id прикреплённого виджета (WidgetRegistry); пусто — обычная плитка
    QSize cells{0, 0};         // размер виджета в ячейках: 2…16 × 2…8

    QStringList stack;         // стопка: все виджеты этого места по порядку, widget — видимый из них; пусто — виджет один

    bool isWidget() const { return !widget.isEmpty(); }
    bool isStack() const { return stack.size() > 1; }
    QStringList widgetIds() const { return isStack() ? stack : isWidget() ? QStringList{widget} : QStringList{}; }
    void setWidgetIds(const QStringList& ids);   // видимый остаётся, если он в списке, иначе — первый
};

// Где в раскладке лежит плитка-виджет (все индексы -1, если не найдена)
struct WidgetSpot
{
    int layout = -1;
    int group = -1;
    int tab = -1;
    int tile = -1;
    bool valid() const { return layout >= 0; }
};

struct Tab
{
    QString title;
    QList<Tile> tiles;
};

// Группа — это одна или несколько вкладок с общей рамкой. Видны плитки только активной вкладки.
struct Group
{
    QString id;                // устойчивый id; появляется, когда группу закрепили на панели задач (Settings::taskbarPins, "group:<id>")
    QList<Tab> tabs{Tab{}};    // всегда минимум одна вкладка
    int activeTab = 0;
    bool clean = false;        // true — у группы нет фона, зато у каждой плитки свой
    QColor color;              // свой цвет фона группы (с прозрачностью); пустой — как в настройках
    int width = 8;             // ширина в ячейках сетки; у блока свободных ярлыков 0 — «по размеру ярлыков»
    int widthBeforeWidget = -1; // ширина до того, как её растянул виджет; -1 — не растягивал (виджет ушёл — вернём)
    int column = 0;            // в какой колонке рабочего пространства стоит группа
    bool joinPrev = false;     // стоит справа от предыдущей группы своей колонки (в одном ряду)
    int labels = -1;           // подписи плиток: -1 — как в настройках, 0 — скрыты, 1 — видны
    bool listMode = false;     // вид «список»: строки (значок + название) вместо квадратных плиток
    bool loose = false;        // «свободные ярлыки»: без рамки и заголовка, плитки сами выстраиваются рядами
    int alignH = 0;            // свободные ярлыки: где стоят плитки внутри растянутого блока — 0 слева, 1 по центру, 2 справа
    int alignV = 1;            // по вертикали между соседними группами — 0 сверху, 1 по центру, 2 снизу

    // Короткий доступ к активной вкладке — почти весь код работает именно с ней.
    QList<Tile>& tiles() { return tabs[activeTab].tiles; }
    const QList<Tile>& tiles() const { return tabs[activeTab].tiles; }
    QString& title() { return tabs[activeTab].title; }
    const QString& title() const { return tabs[activeTab].title; }
};

class QJsonObject;

// Замок на файлы настроек между процессами: трей, меню, окно настроек и «Закрепить» из Проводника
// читают и пишут одни и те же settings.json / items.json / историю буфера. Без замка запись одного процесса
// могла не пройти, пока другой держит файл открытым на чтение, а два «прочитал-поменял-записал» — затереть друг друга.
// Можно вкладывать (в одном потоке замок берётся повторно). Ждём не дольше 3 с — потом работаем без него.
class FileLock
{
public:
    FileLock();
    ~FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

private:
    bool m_owned = false;
};

// Чтение JSON без потери данных: битый файл копируется в «имя.broken-<время>», а не затирается при следующей записи.
// ok = false — файл есть, но прочитать его не удалось (занят антивирусом и т.п.): тогда сохранять поверх нельзя.
// broken = true — файл прочитан, но испорчен (не JSON) или пуст.
QJsonObject readJsonFile(const QString& path, bool* ok = nullptr, bool* broken = nullptr);
// То же, но вместо занятого или испорченного файла берётся «имя.bak». failed = true — данных нет, сохранять поверх нельзя.
// lost = true — файл испорчен, и копия не выручила: прежние данные пропали из программы
QJsonObject readJsonOrBackup(const QString& path, bool* failed, bool* lost = nullptr);
// Перед перезаписью — копия «имя.bak» (одна, последняя). Испорченный файл хорошую копию не затирает.
void keepBackup(const QString& path);

// Рабочее пространство (набор раскладки): свои группы плиток. Например, «Работа» и «Игры».
struct Layout
{
    QString name;
    QList<Group> groups;
};

// Своя настройка подписи у группы (tile < 0) или плитки — чтобы вернуть после общего выбора «с подписями / без»
struct LabelOverride
{
    int layout = 0, group = 0, tab = -1, tile = -1;
    QString key;       // что это за группа или плитка: место могло смениться, пока открыто окно настроек
    int value = -1;    // 0 — скрыты, 1 — видны
};

// Всё закреплённое: пространства с группами плиток и папки боковой панели.
// Файл: %APPDATA%/StartMenu/items.json
class Config
{
public:
    static Config& instance();

    // Почти весь код работает с группами активного пространства.
    QList<Group>& groups() { return m_layouts[m_active].groups; }
    QList<Layout>& layouts() { return m_layouts; }
    int activeLayout() const { return m_active; }
    void setActiveLayout(int i);
    int previousLayout() const { return m_previous; } // с какого слоя пришли; -1 — ещё не переключали
    QList<Item>& sidebar() { return m_sidebar; }

    // Синхронизация с «Закрепить на начальном экране» Windows (см. PinSync).
    QStringList& pinSeen() { return m_pinSeen; }
    bool pinFolderKnown() const { return m_pinKnown; }
    void setPinFolderKnown() { m_pinKnown = true; }
    // То же для закреплённого «Пуска» Windows 11 (start2.bin): что уже видели и когда файл менялся.
    QStringList& startSeen() { return m_startSeen; }
    qint64 startStamp() const { return m_startStamp; }
    void setStartStamp(qint64 v) { m_startStamp = v; }

    void load();
    bool damaged() const { return m_damaged; } // плитки пропали из-за испорченного файла
    void save() const;
    void normalize();          // чинит индексы колонок, пустые папки и ширины после правок
    // Плитки-виджеты (id виджета уникален по всем слоям и вкладкам)
    WidgetSpot findWidget(const QString& id) const;
    bool removeWidgetTile(const QString& id);
    void insertWidgetDefault(const QString& id, QSize cells);   // в конец блока свободных ярлыков последней колонки активного слоя
    QList<LabelOverride> resetLabelOverrides();// убрать частные «подписи вкл/выкл» у всех групп и плиток — главной становится общая настройка; вернёт убранное
    void restoreLabelOverrides(const QList<LabelOverride>& list);
    // Слепок плиток для «Вернуть»: открытая вкладка и видимый виджет стопки — не правки и в него не входят
    static QByteArray stamp(QList<Group> groups);
    QByteArray stamp() const;    // всех слоёв
    QString filePath() const;
    // Для --render --items: читать раскладку из другого файла (копии), а не из настоящего items.json
    void setFileOverride(const QString& path) { m_fileOverride = path; }

    static Item itemFromPath(const QString& path);
    static Item itemFromUrl(const QString& url);   // ссылка на сайт: название — по адресу («youtube.com» → «YouTube»)
    static bool isWebLink(const QString& path);
    // Набранное похоже на адрес: без пробелов и есть точка между буквами, либо localhost, IP или явная схема
    static bool looksLikeAddress(const QString& text);
    // Как имя плитки показывается: без «.exe/.lnk/.url» и без хвоста «— ярлык» (находка 15)
    static QString displayName(const QString& name);
    static void normalizeGroups(QList<Group>& groups);

private:
    QList<Layout> m_layouts{Layout{}};
    int m_active = 0;
    int m_previous = -1;
    QList<Item> m_sidebar;
    QStringList m_pinSeen;
    bool m_pinKnown = false;
    QStringList m_startSeen;
    qint64 m_startStamp = 0;   // 0 — ещё ни разу не синхронизировали
    QString m_fileOverride;
    bool m_damaged = false;
    bool m_loadFailed = false; // items.json не прочитался — не сохраняем, чтобы не затереть плитки пустыми
    mutable bool m_widgetsUnified = false; // load() перевёл плитку codexlimits в claudelimits: save() сначала копирует прежний файл (items.before-widgets.json)
};
