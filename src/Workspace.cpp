#include "Workspace.h"
#include "Ask.h"
#include "AppChooser.h"
#include "RecentApps.h"
#include "settings/Components.h"
#include <QEasingCurve>
#include <QVariantAnimation>
#include "DeskLayer.h"
#include "Lang.h"
#include "IconCache.h"
#include "Settings.h"
#include "OwnIcons.h"
#include "Skin.h"
#include "RecentProjects.h"
#include "Shell.h"
#include "Theme.h"
#include "GroupStack.h"
#include "PanelMenu.h"
#include "PanelSources.h"
#include "widgets/WidgetRegistry.h"
#include "WidgetCatalog.h"
#include "widgets/PathCheck.h"
#include <QPointer>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <objbase.h>

#include <QAbstractButton>
#include <QApplication>
#include <QGuiApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileDialog>
#include <QImageReader>
#include <QLinearGradient>
#include <QPainterPath>
#include <QtMath>
#include <QDialog>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QJsonDocument>
#include "SceneTile.h"
#include "Scenes.h"
#include <QJsonObject>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QUuid>
#include <QWheelEvent>
#include <QWidgetAction>
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <tuple>
#include <windows.h>
#include <climits>

static bool overTaskbar();

namespace
{
    // Невидимая кнопка под «+»: рисует и ловит мышь сама рабочая область, кнопка даёт имя и нажатие для доступности
    class SilentButton : public QAbstractButton
    {
    public:
        explicit SilentButton(QWidget* parent) : QAbstractButton(parent)
        {
            setAttribute(Qt::WA_TransparentForMouseEvents);
            setFocusPolicy(Qt::NoFocus);
        }

    protected:
        void paintEvent(QPaintEvent*) override {}
    };

    constexpr int AddSize = 24;               // цель «+» — не меньше 24×24
    constexpr int RecentMinArea = 240;        // меньше под группами не оставляем — ряд «Недавнее» прячется
    constexpr int RecentTallArea = 360;       // высокое меню: ряд виден и тогда, когда группы всё равно листают
}

namespace
{
    int cellsPx(int n) { return n * Theme::Cell + (n - 1) * Theme::CellGap; }
    int mediumPx() { return cellsPx(2); }

    // Папки на диске среди плиток. У каждого диска свой поток: недоступный сетевой не держит ни меню, ни остальные.
    struct DirCache
    {
        std::mutex mutex;
        std::condition_variable done;
        QHash<QString, bool> dirs;  // путь → папка ли это
        QSet<QString> busy;         // проверяются сейчас
        int version = 0;            // растёт, когда ответ меняет раскладку
    };
    DirCache& dirCache()
    {
        static DirCache* cache = new DirCache; // не удаляется: зависший на диске поток может пережить окно
        return *cache;
    }
    bool isDiskDir(const QString& path)
    {
        DirCache& c = dirCache();
        const std::lock_guard<std::mutex> lock(c.mutex);
        return c.dirs.value(path, false);
    }
    void probeDirs(const QStringList& paths)
    {
        DirCache& c = dirCache();
        QHash<QString, QStringList> byDisk;
        {
            const std::lock_guard<std::mutex> lock(c.mutex);
            for (const QString& path : paths)
                if (!c.busy.contains(path))
                {
                    c.busy.insert(path);
                    byDisk[path.left(3).toUpper()] << path;
                }
        }
        for (const QStringList& list : std::as_const(byDisk))
            std::thread([list] {
                DirCache& cache = dirCache();
                for (const QString& path : list)
                {
                    const QFileInfo fi(path);
                    const bool dir = fi.isDir();
                    const bool gone = !dir && !fi.exists(); // диск отключился — прежний ответ не забываем
                    const std::lock_guard<std::mutex> lock(cache.mutex);
                    if (!gone || !cache.dirs.contains(path))
                    {
                        if (dir != cache.dirs.value(path, false))
                            ++cache.version;
                        cache.dirs.insert(path, dir);
                    }
                    cache.busy.remove(path);
                    cache.done.notify_all();
                }
            }).detach();
    }

    // Вид папок и ссылок (общая настройка)
    enum { ViewAsGroup = 0, ViewRow = 1, ViewTile = 2 };
    bool isFolderTile(const Tile& t) { return !t.isWidget() && (t.isFolder || isDiskDir(t.item.path)); }
    bool isLinkTile(const Tile& t)
    {
        return !t.isWidget() && !t.isFolder
               && (Config::isWebLink(t.item.path) || t.item.path.endsWith(QStringLiteral(".url"), Qt::CaseInsensitive));
    }
    int viewOf(const Tile& t)
    {
        if (isFolderTile(t))
            return Settings::get().folderView;
        return isLinkTile(t) ? Settings::get().linkView : ViewAsGroup;
    }

    // Группа-список рисуется строками; плитками — только если все её элементы переведены в плитки (иначе вид смешается)
    bool listLayout(const Group& g)
    {
        return g.listMode && (g.tiles().isEmpty()
                              || !std::all_of(g.tiles().cbegin(), g.tiles().cend(), [](const Tile& t) { return viewOf(t) == ViewTile; }));
    }
    // Шаг строк в группе-списке: не выше обычной строки списка, как бы крупны ни были плитки
    int rowStep(const Group& g)
    {
        const int step = Theme::Cell + Theme::CellGap;
        const bool plain = std::none_of(g.tiles().cbegin(), g.tiles().cend(), [](const Tile& t) { return t.isWidget(); });
        return listLayout(g) && plain && !g.tiles().isEmpty() ? qMin(step, qMax(int(Theme::Scale::HitMin), Theme::ListRow) + 6) : step;
    }
    // Высота n рядов группы и место ячейки внутри неё
    int rowsPx(const Group& g, int n) { return n * rowStep(g) - Theme::CellGap; }
    bool rowTile(const Group& g, const Tile& t) { return listLayout(g) || viewOf(t) == ViewRow; }
    // В группе одни строки — ей не нужна высота под среднюю плитку
    bool rowsOnly(const Group& g)
    {
        return listLayout(g) || (!g.tiles().isEmpty()
                                 && std::all_of(g.tiles().cbegin(), g.tiles().cend(), [](const Tile& t) { return viewOf(t) == ViewRow; }));
    }

    QSize tileCells(const Tile& t, int groupWidth)
    {
        // Плитка-виджет: свой размер в ячейках, по ширине — не шире группы
        if (t.isWidget())
            return {std::clamp(t.cells.width(), 1, qMax(1, groupWidth)), std::clamp(t.cells.height(), 2, 8)};
        if (viewOf(t) == ViewRow) // строка 4×1; сохранённый размер плитки не меняется
            return {qMin(4, qMax(1, groupWidth)), 1};
        QSize c;
        switch (t.size)
        {
        case TileSize::Small: c = {1, 1}; break;
        case TileSize::Wide:  c = {4, 2}; break;
        case TileSize::Large: c = {4, 4}; break;
        default:              c = {2, 2}; break;
        }
        if (c.width() > groupWidth) // в узкую группу широкая плитка не влезает — рисуем средней
            c = {2, 2};
        return c;
    }

    // Раскладка плиток внутри группы: каждая плитка встаёт в первое свободное место (слева направо, сверху вниз).
    QList<QRect> packTiles(const QList<Tile>& tiles, int width, int& rowsOut)
    {
        QList<QList<bool>> occ;
        auto ensureRows = [&](int rows) {
            while (occ.size() < rows)
                occ.append(QList<bool>(width, false));
        };
        auto isFree = [&](int x, int y, int w, int h) {
            ensureRows(y + h);
            for (int yy = y; yy < y + h; ++yy)
                for (int xx = x; xx < x + w; ++xx)
                    if (occ[yy][xx])
                        return false;
            return true;
        };

        QList<QRect> out;
        for (const Tile& t : tiles)
        {
            const QSize c = tileCells(t, width);
            for (int y = 0;; ++y)
            {
                int found = -1;
                for (int x = 0; x + c.width() <= width; ++x)
                    if (isFree(x, y, c.width(), c.height())) { found = x; break; }
                if (found < 0)
                    continue;
                for (int yy = y; yy < y + c.height(); ++yy)
                    for (int xx = found; xx < found + c.width(); ++xx)
                        occ[yy][xx] = true;
                out.append(QRect(found, y, c.width(), c.height()));
                break;
            }
        }
        // Хвостовые пустые строки не считаем.
        int rows = int(occ.size());
        while (rows > 0 && !occ[rows - 1].contains(true))
            --rows;
        rowsOut = rows;
        return out;
    }

    constexpr int PressMs = 80, ReleaseMs = 180, SlideMs = 220;
    constexpr qreal PressScale = 0.94;

    // Плитка между раскладками (индексы после перестановки другие)
    QString tileIdentity(const Tile& t)
    {
        QString id = t.isFolder ? QStringLiteral("f") : QStringLiteral("i");
        id += t.item.path + QLatin1Char('\n') + t.item.name;
        for (const Item& c : t.children)
            id += QLatin1Char('\n') + c.path;
        return id;
    }
    QMarginsF edgesDelta(const QRect& from, const QRect& to)
    {
        return QMarginsF(from.x() - to.x(), from.y() - to.y(), from.right() - to.right(), from.bottom() - to.bottom());
    }
    // Стили сами «просаживают» нажатую плитку (SkinStyles) — гасим это, сжатие одно на всё (paintEvent)
    qreal skinPressScale()
    {
        const int kind = Skin::current().kind();
        return kind == Skin::Fluent || kind == Skin::Glass ? 0.97 : 0.96;
    }

    // Пока открыто меню или диалог, окно не должно закрываться по потере фокуса.
    struct BusyGuard
    {
        Workspace* w;
        explicit BusyGuard(Workspace* ws) : w(ws) { emit w->busyChanged(true); }
        ~BusyGuard() { emit w->busyChanged(false); }
    };

    const char* kSizeNames[] = {"Маленький", "Средний", "Широкий", "Большой"};

    // Группу g убирают с места: если она начинала ряд, а справа к ней «присоединена» следующая —
    // та становится началом ряда (иначе прилипнет к чужой группе выше).
    void detachRow(QList<Group>& groups, int g)
    {
        if (g < 0 || g >= groups.size() || groups[g].joinPrev)
            return;
        for (int j = g + 1; j < groups.size(); ++j)
            if (groups[j].column == groups[g].column)
            {
                groups[j].joinPrev = false;
                return;
            }
    }
}

Workspace::Workspace(IconCache* icons, QWidget* parent)
    : QWidget(parent), m_icons(icons), m_scroller(this, [this](double ms) { return scrollStep(ms); }),
      m_motion(this, [this](double) { return motionStep(); })
{
    setMouseTracking(true);
    setAcceptDrops(true);
    connect(m_icons, &IconCache::changed, this, qOverload<>(&QWidget::update));
    m_anim.setInterval(16); // ~60 кадров в секунду, работает только пока что-то движется
    connect(&m_anim, &QTimer::timeout, this, &Workspace::animate);
    m_undoTick.setInterval(60);
    connect(&m_undoTick, &QTimer::timeout, this, [this] {
        if (m_undo.valid && undoLeft() <= 0)
            expireToast();
        else
            emit undoChanged();
    });
    m_tabTimer.setSingleShot(true);
    m_tabTimer.setInterval(400);
    connect(&m_tabTimer, &QTimer::timeout, this, [this] {
        auto& groups = Config::instance().groups();
        if (m_mode != Mode::DragTile || m_tabHoverG < 0 || m_tabHoverG >= groups.size()
            || m_tabHoverT >= groups[m_tabHoverG].tabs.size())
            return;
        groups[m_tabHoverG].activeTab = m_tabHoverT;
        relayout();
        m_drop = onShelf(m_dragPos) ? Drop{} : computeTileDrop(m_dragPos, m_dragSrc);
        updateGap();
        update();
    });
    m_dirTimer.setInterval(250); // ответы медленных дисков о папках
    connect(&m_dirTimer, &QTimer::timeout, this, [this] {
        if (m_mode != Mode::Idle)
            return;
        int version;
        bool waiting;
        {
            DirCache& c = dirCache();
            const std::lock_guard<std::mutex> lock(c.mutex);
            version = c.version;
            waiting = !c.busy.isEmpty();
        }
        if (!waiting)
            m_dirTimer.stop();
        if (version == m_dirVersion)
            return;
        m_dirVersion = version;
        if (Settings::get().folderView != ViewAsGroup)
        {
            m_hover = {};
            m_tabFade.clear();
            m_zoom.clear();
            m_addFade.clear();
            relayout();
            update();
        }
    });
    m_tipTimer.setSingleShot(true);
    m_tipTimer.setInterval(300);
    connect(&m_tipTimer, &QTimer::timeout, this, [this] {
        if (m_mode != Mode::Idle || !isVisible())
            return;
        const QPoint local = mapFromGlobal(QCursor::pos());
        if (!rect().contains(local))
            return;
        const QString tip = tipFor(hitTest(local));
        if (!tip.isEmpty())
            QToolTip::showText(QCursor::pos(), tip, this);
    });
    applyTheme();
}

const char* Workspace::itemMime()
{
    return "application/x-startmenu-item";
}

// ---------- плавность ----------

void Workspace::syncZoom()
{
    int key = HoverFade::None;
    if (m_mode == Mode::Idle || m_mode == Mode::Pressed)
        key = m_hover.kind == Hit::Tile ? tabKey(m_hover.g, m_hover.t) : m_hover.kind == Hit::FolderItem ? tabKey(FolderKey, m_hover.t) : HoverFade::None;
    const int ms = Settings::get().tileZoomMs;
    m_zoom.setTimes(ms, ms * 1.2);   // назад чуть мягче
    m_zoom.set(Settings::get().tileHoverZoom && Theme::motion() ? key : HoverFade::None);
}

void Workspace::repaintZoom(int key)
{
    const int g = key >> 16, t = key & 0xffff;
    if (g == FolderKey)
    {
        if (folderOpen() && t < openFolder().children.size())
            update(folderItemRect(t));
    }
    else if (g < m_geo.size() && t < m_geo[g].tiles.size())
        update(toView(m_geo[g].tiles[t]).adjusted(-2, -2, 2, 2));
}

qreal Workspace::zoomAt(int key) const
{
    const qreal x = m_zoom.at(key);
    return x * x * (3 - 2 * x);   // мягкий разгон и торможение
}

void Workspace::startAnimation()
{
    syncZoom();
    if (!m_anim.isActive())
        m_anim.start();
}

void Workspace::animate()
{
    bool moving = false;

    QRegion dirty;             // что перерисовать (а не всё окно)
    const auto tileRegion = [this](quint64 key) {
        const int g = int(key >> 32), t = int(key & 0xffffffff);
        // С запасом: свечение (Bento) и уголки (Studio) выходят за плитку.
        return g < m_geo.size() && t < m_geo[g].tiles.size() ? toView(m_geo[g].tiles[t]).adjusted(-14, -14, 14, 14) : QRect();
    };

    // Подсветка наведения: быстро загорается (~100 мс), чуть медленнее гаснет (~160 мс).
    const bool hoverTile = m_hover.kind == Hit::Tile && m_mode != Mode::DragTile && m_mode != Mode::DragGroup;
    const quint64 hk = hoverTile ? tileKey(m_hover.g, m_hover.t) : ~0ull;
    if (hoverTile && !m_fade.contains(hk))
        m_fade.insert(hk, 0.0);
    for (auto it = m_fade.begin(); it != m_fade.end();)
    {
        const qreal target = (it.key() == hk) ? 1.0 : 0.0;
        const qreal v = std::clamp(it.value() + (target > it.value() ? 0.17 : -0.10), 0.0, 1.0);
        if (v <= 0.0 && target == 0.0)
        {
            dirty += tileRegion(it.key());
            it = m_fade.erase(it);
            continue;
        }
        if (it.value() != v)
            dirty += tileRegion(it.key());
        it.value() = v;
        moving |= (v != target);
        ++it;
    }

    if (!moving)
        m_anim.stop();
    if (!dirty.isEmpty())
        update(dirty);
}

bool Workspace::scrollStep(double ms)
{
    const bool x = m_glideX.step(ms), y = m_glideY.step(ms);
    m_scrollX = m_glideX.at();
    m_scrollY = m_glideY.at();
    syncAddButtons();
    placeDocked();
    update();
    return x || y;
}

// ---------- нажатие и переезд плиток ----------

QMarginsF Workspace::Slide::now() const
{
    const qreal v = k.value(MenuEase::move());
    return QMarginsF(from.left() + (to.left() - from.left()) * v, from.top() + (to.top() - from.top()) * v,
                     from.right() + (to.right() - from.right()) * v, from.bottom() + (to.bottom() - from.bottom()) * v);
}

qreal Workspace::tileScale(int g, int t) const
{
    const auto it = m_squeeze.constFind(tileKey(g, t));
    return it == m_squeeze.cend() ? 1.0 : it->scale.value(MenuEase::react());
}

void Workspace::pressTile(quint64 key)
{
    Squeeze& s = m_squeeze[key];
    if (s.scale.to == 0)
        s.scale.set(1);   // новая запись
    s.release = false;
    if (!Theme::motion())
        s.scale.set(PressScale);
    else
        s.scale.go(PressScale, PressMs, MenuEase::react());
    m_motion.kick();
    update();
}

void Workspace::releaseTile(quint64 key)
{
    const auto it = m_squeeze.find(key);
    if (it == m_squeeze.end())
        return;
    if (!Theme::motion())
        m_squeeze.erase(it);
    else if (it->scale.running() && it->scale.to < 1)
        it->release = true;   // быстрый клик: сперва дожаться, потом назад
    else
        it->scale.go(1, ReleaseMs, MenuEase::react());
    if (!m_squeeze.isEmpty())
        m_motion.kick();
    update();
}

void Workspace::slideTo(quint64 key, const QMarginsF& to)
{
    auto it = m_slide.find(key);
    if (it == m_slide.end())
    {
        if (to.isNull())
            return;
        it = m_slide.insert(key, Slide());
    }
    else if (it->to == to)
        return;   // уже туда
    it->from = it->now();
    it->to = to;
    it->k.set(0);
    if (Theme::motion())
        it->k.go(1, SlideMs, MenuEase::move());
    else
        it->k.set(1);
    m_motion.kick();
}

bool Workspace::motionStep()
{
    bool moving = false;
    QRegion dirty;
    for (auto it = m_squeeze.begin(); it != m_squeeze.end();)
    {
        const int g = int(it.key() >> 32), t = int(it.key() & 0xffffffff);
        dirty += toView(shownTile(g, t)).adjusted(-14, -14, 14, 14);
        if (!it->scale.running() && it->release && it->scale.to < 1)
        {
            it->release = false;
            it->scale.go(1, ReleaseMs, MenuEase::react());
        }
        if (!it->scale.running() && it->scale.to >= 1)
        {
            it = m_squeeze.erase(it);
            continue;
        }
        moving |= it->scale.running();
        ++it;
    }
    const bool slides = !m_slide.isEmpty();
    for (auto it = m_slide.begin(); it != m_slide.end();)
    {
        const bool run = it->k.running();
        moving |= run;
        if (!run && it->to.isNull())
        {
            if (it.key() == m_landing)
                m_landing = ~0ull;
            it = m_slide.erase(it);
        }
        else
            ++it;
    }
    if (slides)
        update();
    else
        update(dirty);
    return moving;
}

QRect Workspace::shownTile(int g, int t) const
{
    if (g < 0 || g >= m_geo.size() || t < 0 || t >= m_geo[g].tiles.size())
        return {};
    const QRect r = m_geo[g].tiles[t];
    const auto it = m_slide.constFind(tileKey(g, t));
    if (it == m_slide.cend())
        return r;
    const QMarginsF d = it->now();
    return r.adjusted(qRound(d.left()), qRound(d.top()), qRound(d.right()), qRound(d.bottom()));
}

// Плитку держат над местом вставки — соседи расступаются (а покинутая группа смыкается). Само попадание считается
// по настоящей раскладке, поэтому цель под курсором не убегает; над «в папку» и пустым местом все на местах
void Workspace::updateGap()
{
    QHash<quint64, QMarginsF> want;
    QRect gap;
    const auto& groups = Config::instance().groups();
    if (m_mode == Mode::DragTile && !m_widgetDrag && m_drop.kind == DropKind::Insert && m_drop.g >= 0 && m_drop.g < groups.size()
        && m_drop.g < m_geo.size())
    {
        const Tile dragged = sourceTile(m_dragSrc);
        const bool whole = m_dragSrc.g >= 0 && m_dragSrc.child < 0;   // тащат плитку, а не ярлык из папки
        // order — номера плиток группы в новом порядке, -1 — та, что в руке. false — в рамке группы не помещается
        auto place = [&](int g, const QList<int>& order) {
            const Group& gr = groups[g];
            const GroupGeo& geo = m_geo[g];
            QList<Tile> list;
            for (int i : order)
                list << (i < 0 ? dragged : gr.tiles()[i]);
            QList<QRect> cells;
            int rows = 0;
            if (listLayout(gr))
                for (int i = 0; i < list.size(); ++i)
                    cells << QRect(0, i, gr.width, 1);
            else
                cells = packTiles(list, gr.width > 0 ? gr.width : Theme::GroupDefaultCells, rows);
            const int shift = gr.loose ? qMax(0, int((geo.body.width() - m_usedPx.value(g)) * (gr.alignH / 2.0))) : 0;
            QList<QRect> px;
            for (const QRect& cr : std::as_const(cells))
            {
                px << QRect(geo.body.x() + shift + cr.x() * (Theme::Cell + Theme::CellGap), geo.body.y() + cr.y() * rowStep(gr),
                            cellsPx(cr.width()), rowsPx(gr, cr.height()));
                if (!geo.body.adjusted(-1, -1, 1, 1).contains(px.last()))
                    return false;
            }
            for (int k = 0; k < order.size(); ++k)
                if (order[k] < 0)
                    gap = px[k];
                else
                    want.insert(tileKey(g, order[k]), edgesDelta(px[k], geo.tiles[order[k]]));
            return true;
        };
        auto without = [&](int g) {
            QList<int> order;
            for (int t = 0; t < m_geo[g].tiles.size() && t < groups[g].tiles().size(); ++t)
                if (!(whole && g == m_dragSrc.g && t == m_dragSrc.t))
                    order << t;
            return order;
        };
        QList<int> order = without(m_drop.g);
        const int index = m_drop.index - (whole && m_drop.g == m_dragSrc.g && m_drop.index > m_dragSrc.t ? 1 : 0);
        order.insert(std::clamp(index, 0, int(order.size())), -1);
        if (place(m_drop.g, order) && whole && m_dragSrc.g != m_drop.g && m_dragSrc.g < m_geo.size())
            place(m_dragSrc.g, without(m_dragSrc.g));
    }
    m_gap = gap;
    const QList<quint64> moved = m_slide.keys();
    for (quint64 key : moved)
        if (!want.contains(key))
            slideTo(key, {});
    for (auto it = want.cbegin(); it != want.cend(); ++it)
        slideTo(it.key(), it.value());
}

QHash<QString, QList<QRect>> Workspace::shownTiles() const
{
    QHash<QString, QList<QRect>> out;
    const auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
        for (int t = 0; t < groups[g].tiles().size() && t < m_geo[g].tiles.size(); ++t)
            if (!groups[g].tiles()[t].isWidget()
                && !(m_gap.isValid() && m_dragSrc.child < 0 && m_dragSrc.g == g && m_dragSrc.t == t))   // та, что в руке
                out[tileIdentity(groups[g].tiles()[t])] << toView(shownTile(g, t));
    return out;
}

void Workspace::landTiles(QHash<QString, QList<QRect>> was)
{
    m_slide.clear();
    m_gap = {};
    m_landing = ~0ull;
    if (!Theme::motion())
    {
        update();
        return;
    }
    const auto& groups = Config::instance().groups();
    const QRect dropped(m_dragPos - m_dragOffset, m_dragSize);
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
        for (int t = 0; t < groups[g].tiles().size() && t < m_geo[g].tiles.size(); ++t)
        {
            auto it = was.find(tileIdentity(groups[g].tiles()[t]));
            if (groups[g].tiles()[t].isWidget() || it == was.end() || it->isEmpty())
                continue;
            const QRect from = it->takeFirst(), to = toView(m_geo[g].tiles[t]);
            if (from == to)
                continue;
            const quint64 key = tileKey(g, t);
            Slide s;
            s.from = edgesDelta(from, to);
            s.k.go(1, SlideMs, MenuEase::move());
            m_slide.insert(key, s);
            if (from == dropped)
                m_landing = key;
        }
    if (!m_slide.isEmpty())
        m_motion.kick();
    update();
}

void Workspace::scrollAnimated(int x, int y)
{
    if (!Theme::motion())
    {
        setScroll(x, y);
        return;
    }
    m_glideX.target = std::clamp(x, 0, qMax(0, m_content.width() - width()));
    m_glideY.target = std::clamp(y, 0, qMax(0, m_content.height() - height()));
    if (m_glideX.moving() || m_glideY.moving())
        m_scroller.kick();
}

void Workspace::ensureVisible(const QRect& r)
{
    int x = m_glideX.target, y = m_glideY.target;
    if (r.left() - 8 < x)
        x = r.left() - 8;
    else if (r.right() + 8 > x + width())
        x = r.right() + 8 - width();
    if (r.top() - 8 < y)
        y = r.top() - 8;
    else if (r.bottom() + 8 > y + height())
        y = r.bottom() + 8 - height();
    scrollAnimated(x, y);
}

// ---------- клавиатура ----------

// Значок размера: доля виджета в поле 8×6 клеток
static QIcon sizeIcon(const QSize& s, qreal dpr)
{
    QPixmap pm(QSize(22, 17) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    QColor c = Theme::TextColor.color();
    c.setAlphaF(0.18f);
    p.fillRect(QRectF(0, 0, 22, 17), c);
    c.setAlphaF(0.85f);
    p.fillRect(QRectF(0, 0, 22.0 * s.width() / 8, 17.0 * s.height() / 6), c);
    p.end();
    return QIcon(pm);
}

// Рядом со значком Qt галочку не рисует — выбранную строку выделяем жирным
static void markCurrent(QAction* a, bool on)
{
    a->setCheckable(true);
    a->setChecked(on);
    QFont f = a->font();
    f.setBold(on);
    a->setFont(f);
}

static QIcon swatchIcon(const QColor& c, qreal dpr)
{
    QPixmap pm(QSize(16, 16) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRoundedRect(QRectF(1, 1, 14, 14), 3, 3);
    p.end();
    return QIcon(pm);
}

// Значки виджетов в меню «Добавить»: линиями в квадрате 16×16, как в списке кнопок панели
static QIcon widgetIcon(const QString& id, qreal dpr)
{
    QPixmap pm(QSize(16, 16) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter g(&pm);
    g.setRenderHint(QPainter::Antialiasing);
    QColor color = Theme::TextColor.color();
    color.setAlphaF(0.85f);
    g.setPen(QPen(color, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const auto line = [&g](qreal x1, qreal y1, qreal x2, qreal y2) { g.drawLine(QPointF(x1, y1), QPointF(x2, y2)); };
    const auto rect = [&g](qreal x, qreal y, qreal w, qreal h, qreal r = 1.5) { g.drawRoundedRect(QRectF(x, y, w, h), r, r); };
    const auto poly = [&g](std::initializer_list<QPointF> p) { g.drawPolyline(QPolygonF(QList<QPointF>(p))); };
    const auto circle = [&g](qreal x, qreal y, qreal r) { g.drawEllipse(QPointF(x, y), r, r); };
    if (id == QLatin1String("clock"))
    {
        circle(8, 8, 6.3);
        poly({{8, 4.5}, {8, 8}, {10.8, 9.6}});
    }
    else if (id == QLatin1String("timer"))
    {
        circle(8, 9, 5.6);
        line(8, 9, 8, 6);
        line(6, 1.5, 10, 1.5);
        line(8, 1.5, 8, 3.4);
    }
    else if (id == QLatin1String("islands")) // </>
    {
        poly({{4.5, 4.5}, {1.5, 8}, {4.5, 11.5}});
        poly({{11.5, 4.5}, {14.5, 8}, {11.5, 11.5}});
        line(9.2, 3.5, 6.8, 12.5);
    }
    else if (id == QLatin1String("countdown"))
    {
        line(4, 2, 12, 2);
        line(4, 14, 12, 14);
        poly({{5, 2}, {5, 4.5}, {11, 11.5}, {11, 14}});
        poly({{11, 2}, {11, 4.5}, {5, 11.5}, {5, 14}});
    }
    else if (id == QLatin1String("weather"))
    {
        circle(10.5, 5, 2.4);
        line(10.5, 0.8, 10.5, 1.2);
        line(14.6, 5, 15, 5);
        line(13.6, 1.9, 13.9, 1.6);
        QPainterPath cloud(QPointF(4, 14));
        cloud.cubicTo(1, 14, 1, 10, 4, 9.8);
        cloud.cubicTo(4.5, 6.8, 9.5, 7, 9.8, 10);
        cloud.cubicTo(12.8, 10, 12.8, 14, 10, 14);
        cloud.closeSubpath();
        g.drawPath(cloud);
    }
    else if (id == QLatin1String("today"))
    {
        line(2, 14, 14, 14);
        line(4, 11.5, 4, 8);
        line(8, 11.5, 8, 2.5);
        line(12, 11.5, 12, 5.5);
    }
    else if (id == QLatin1String("player"))
    {
        circle(4.3, 12, 2.2);
        circle(11.8, 10.5, 2.2);
        poly({{6.5, 12}, {6.5, 3.5}, {14, 2}, {14, 10.5}});
    }
    else if (id == QLatin1String("mixer"))
    {
        const qreal knob[] = {10.5, 5, 8.5};
        for (int i = 0; i < 3; ++i)
        {
            const qreal x = 3 + i * 5;
            line(x, 2, x, 14);
            line(x - 1.8, knob[i], x + 1.8, knob[i]);
        }
    }
    else if (id == QLatin1String("mic"))
    {
        rect(5.5, 1.5, 5, 8.5, 2.5);
        g.drawArc(QRectF(3.5, 3.5, 9, 8.5), 180 * 16, 180 * 16);
        line(8, 12, 8, 14.5);
    }
    else if (id == QLatin1String("sysmon"))
    {
        rect(1.5, 2.5, 13, 11);
        poly({{3.5, 9}, {5.5, 9}, {7, 5}, {9, 11}, {10.5, 8}, {12.5, 8}});
    }
    else if (id == QLatin1String("energy"))
        poly({{9, 1.5}, {3.5, 9}, {8, 9}, {7, 14.5}, {12.5, 7}, {8, 7}, {9, 1.5}});
    else if (id == QLatin1String("claudelimits"))
    {
        g.drawArc(QRectF(1.5, 3, 13, 13), 0, 180 * 16);
        line(8, 9.5, 11, 6);
        line(1.5, 12, 14.5, 12);
    }
    else if (id == QLatin1String("notes"))
    {
        rect(3, 1.5, 10, 13);
        for (const qreal y : {5.0, 8.0, 11.0})
            line(5.5, y, 10.5, y);
    }
    else if (id == QLatin1String("clipboard"))
    {
        rect(3, 3, 10, 11.5);
        rect(5.5, 1.5, 5, 3, 1);
    }
    else if (id == QLatin1String("recent"))
    {
        g.drawArc(QRectF(2, 2, 12, 12), 150 * 16, -300 * 16);
        poly({{2.2, 1.8}, {2.4, 5}, {5.6, 5.2}});
        poly({{8, 5}, {8, 8}, {10.5, 9.5}});
    }
    else if (id == QLatin1String("shelf"))
    {
        poly({{2, 9}, {4, 3}, {12, 3}, {14, 9}, {14, 13.5}, {2, 13.5}, {2, 9}});
        poly({{2, 9}, {5.5, 9}, {6.5, 11}, {9.5, 11}, {10.5, 9}, {14, 9}});
    }
    else
        rect(3, 3, 10, 10);
    g.end();
    return QIcon(pm);
}

// Подпись раздела в меню: не пункт, выбрать нельзя
static void addMenuHeader(QMenu& menu, const QString& text)
{
    auto* act = new QWidgetAction(&menu);
    auto* label = new QLabel(text);
    label->setStyleSheet(QStringLiteral("color: %1; font-size: %2px; font-weight: 600; padding: 5px 10px 1px 10px; background: transparent;")
                             .arg(Theme::metaText().name(QColor::HexArgb))
                             .arg(qMax(10, Settings::get().fontPx - 1)));
    act->setDefaultWidget(label);
    act->setText(text);
    menu.addAction(act);
}

void Workspace::fillWidgetMenu(QMenu& menu, qreal dpr)
{
    const QList<std::pair<QString, QStringList>> sections{
        {TXT("Время"), {QStringLiteral("clock"), QStringLiteral("timer"), QStringLiteral("countdown"), QStringLiteral("weather"), QStringLiteral("today")}},
        {TXT("Звук и музыка"), {QStringLiteral("player"), QStringLiteral("mixer"), QStringLiteral("mic")}},
        {TXT("Состояние ПК"), {QStringLiteral("sysmon"), QStringLiteral("energy"), QStringLiteral("claudelimits")}},
        {TXT("Инструменты"), {QStringLiteral("notes"), QStringLiteral("clipboard"), QStringLiteral("recent"), QStringLiteral("shelf"), QStringLiteral("islands")}},
    };
    QStringList listed;
    for (const auto& section : sections)
        listed += section.second;
    for (int i = 0; i < sections.size(); ++i)
    {
        QStringList ids = sections[i].second;
        if (i == sections.size() - 1) // новый виджет без раздела не теряется — встаёт в последний
            for (const WidgetInfo& w : WidgetRegistry::all())
                if (!listed.contains(w.id))
                    ids << w.id;
        bool header = false;
        for (const QString& id : ids)
        {
            const WidgetInfo* w = WidgetRegistry::find(id);
            if (!w || Settings::get().widgetCfg(id).mode != 0)
                continue;
            if (!header)
            {
                addMenuHeader(menu, sections[i].first);
                header = true;
            }
            const WidgetCatalog::Entry* e = WidgetCatalog::byMenuId(id);
            menu.addAction(widgetIcon(id, dpr), e ? e->title() : w->title())->setProperty("widget", id);
        }
    }
}

void Workspace::moveFocus(int dx, int dy)
{
    if (Config::instance().groups().isEmpty())   // пустое меню: стрелки ходят по двум кнопкам подсказки
    {
        m_emptyFocus = m_emptyFocus < 0 ? 0 : std::clamp(m_emptyFocus + (dx ? dx : dy), 0, 1);
        update();
        return;
    }
    if (folderOpen())
    {
        const int n = int(openFolder().children.size()), cols = folderColumns();
        int i = m_folderFocus;
        if (i < 0 || i >= n)
            i = 0;
        else if (dx)
            i = std::clamp(i + dx, 0, n - 1);
        else if (dy < 0 && i >= cols)
            i -= cols;
        else if (dy > 0 && i / cols < (n - 1) / cols)
            i = qMin(i + cols, n - 1);   // в неполном нижнем ряду — на последний
        m_folderFocus = i;
        update();
        return;
    }
    const auto& groups = Config::instance().groups();
    const bool valid = m_focusG >= 0 && m_focusG < groups.size() && m_focusT >= 0 && m_focusT < m_geo[m_focusG].tiles.size();

    int bestG = -1, bestT = -1;
    long long bestScore = LLONG_MAX;
    const QPoint c = valid ? m_geo[m_focusG].tiles[m_focusT].center() : QPoint(-100000, -100000);
    for (int g = 0; g < groups.size(); ++g)
        for (int t = 0; t < m_geo[g].tiles.size(); ++t)
        {
            const QPoint o = m_geo[g].tiles[t].center();
            long long score;
            if (!valid)
                score = 100000LL * o.y() + o.x(); // первый раз — самая левая верхняя плитка
            else
            {
                if (g == m_focusG && t == m_focusT)
                    continue;
                // Плитка должна целиком лежать в той стороне; та, что на одной линии с выбранной, важнее любой наискосок
                const QRect& a = m_geo[m_focusG].tiles[m_focusT];
                const QRect& b = m_geo[g].tiles[t];
                const int along = dx > 0 ? b.left() - a.right() : dx < 0 ? a.left() - b.right() : dy > 0 ? b.top() - a.bottom() : a.top() - b.bottom();
                if (along < -2)
                    continue;
                const bool inLine = dx ? b.top() <= a.bottom() && b.bottom() >= a.top() : b.left() <= a.right() && b.right() >= a.left();
                const int across = dx ? qAbs(o.y() - c.y()) : qAbs(o.x() - c.x());
                score = along + (inLine ? across / 4 : 100000LL + 2LL * across);
            }
            if (score < bestScore)
            {
                bestScore = score;
                bestG = g;
                bestT = t;
            }
        }
    if (bestG < 0)
        return;
    m_focusG = bestG;
    m_focusT = bestT;
    ensureVisible(m_geo[bestG].tiles[bestT]);
    update();
}

// Tab: все плитки по порядку — столбец групп за столбцом, внутри группы как лежат. false — дальше плиток нет
bool Workspace::stepFocus(int step)
{
    if (Config::instance().groups().isEmpty())
    {
        const int to = m_emptyFocus < 0 ? (step > 0 ? 0 : 1) : m_emptyFocus + step;
        m_emptyFocus = to >= 0 && to <= 1 ? to : -1;
        update();
        return m_emptyFocus >= 0;
    }
    if (folderOpen())
    {
        moveFocus(step, 0);
        return true;
    }
    QList<QPair<int, int>> order;
    const int n = int(qMin(m_geo.size(), Config::instance().groups().size()));
    QList<int> gs;
    for (int g = 0; g < n; ++g)
        gs << g;
    std::stable_sort(gs.begin(), gs.end(), [this](int a, int b) {
        const QPoint p = m_geo[a].frame.topLeft(), q = m_geo[b].frame.topLeft();
        return p.x() != q.x() ? p.x() < q.x() : p.y() < q.y();
    });
    for (const int g : std::as_const(gs))
        for (int t = 0; t < m_geo[g].tiles.size(); ++t)
            order.append({g, t});
    const int at = int(order.indexOf({m_focusG, m_focusT}));
    const int to = at >= 0 ? at + step : step > 0 ? 0 : int(order.size()) - 1;
    if (to < 0 || to >= order.size())
    {
        dropFocus();
        return false;
    }
    m_focusG = order[to].first;
    m_focusT = order[to].second;
    ensureVisible(m_geo[m_focusG].tiles[m_focusT]);
    update();
    return true;
}

void Workspace::dropFocus()
{
    m_focusG = m_focusT = m_emptyFocus = -1;
    update();
}

bool Workspace::activateFocus()
{
    const auto& groups = Config::instance().groups();
    if (groups.isEmpty())
    {
        if (m_emptyFocus < 0)
            return false;
        pressEmptyButton(m_emptyFocus);
        return true;
    }
    if (folderOpen())
    {
        if (m_folderFocus < 0 || m_folderFocus >= openFolder().children.size())
            return false;
        launchItem(Item(openFolder().children[m_folderFocus]));
        return true;
    }
    if (!focusValid())
        return false;
    const Tile& tile = groups[m_focusG].tiles()[m_focusT];
    if (tile.isWidget())
    {
        // Enter по плитке-виджету — ввод в сам виджет
        if (QWidget* w = m_docked.value(tile.widget))
            if (auto* own = qobject_cast<WidgetBase*>(w); !own || !own->enterKeys())
                w->setFocus(Qt::TabFocusReason);
    }
    else if (tile.isFolder)
    {
        m_folderG = m_focusG;
        m_folderT = m_focusT;
        m_folderFocus = 0;
        placeDocked();
        update();
    }
    else
        launchItem(tile.item);
    return true;
}

void Workspace::applyTheme()
{
    m_titleFont = Skin::current().font(Skin::Font::GroupTitle);
    m_tileFont = font();
    m_tileFont.setPixelSize(Theme::TileFontPx);
    relayout();
    update();
}

// Какие плитки — папки на диске: узнаём вместе с загрузкой плиток, не на каждый кадр.
// recheck — перепроверить и уже известные (плитки перечитаны).
void Workspace::scanDirs(bool recheck)
{
    QStringList fresh, again;
    {
        DirCache& c = dirCache();
        const std::lock_guard<std::mutex> lock(c.mutex);
        for (const Layout& l : Config::instance().layouts())
            for (const Group& g : l.groups)
                for (const Tab& tab : g.tabs)
                    for (const Tile& t : tab.tiles)
                    {
                        const QString& path = t.item.path;
                        if (t.isWidget() || t.isFolder || path.isEmpty() || Config::isWebLink(path) || Scenes::isScene(t.item)
                            || path.startsWith(QStringLiteral("shell:"), Qt::CaseInsensitive) || path.startsWith(QStringLiteral("::")))
                            continue;
                        if (c.busy.contains(path))
                            continue;
                        if (!c.dirs.contains(path))
                            fresh << path;
                        else if (recheck)
                            again << path;
                    }
    }
    if (fresh.isEmpty() && again.isEmpty())
        return;
    probeDirs(fresh + again);
    // Локальный диск отвечает сразу — чуть ждём, чтобы меню не перестраивалось на глазах; дольше не ждём
    if (!fresh.isEmpty() && Settings::get().folderView != ViewAsGroup)
    {
        DirCache& c = dirCache();
        std::unique_lock<std::mutex> lock(c.mutex);
        c.done.wait_for(lock, std::chrono::milliseconds(40), [&] {
            return std::none_of(fresh.cbegin(), fresh.cend(), [&](const QString& p) { return c.busy.contains(p); });
        });
        m_dirVersion = c.version; // раскладка считается уже с этими ответами
    }
    m_dirTimer.start();
}

bool Workspace::fileGone(const QString& path)
{
    const auto local = [](const QString& p) { return p.size() > 3 && p.at(1) == QLatin1Char(':') && !isRemotePath(p); };
    // Диска нет вовсе (вынули флешку) — программа не пропала
    if (!local(path) || !QFileInfo::exists(path.left(2) + QLatin1Char('/')))
        return false;
    const QFileInfo fi(path);
    if (!path.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive))
        return !fi.exists();
    const QString target = fi.symLinkTarget();
    if (target.isEmpty()) // ярлыка нет или он особый (цель не файл)
        return !QDir(fi.path()).entryList({fi.fileName()}, QDir::AllEntries | QDir::System | QDir::Hidden).contains(fi.fileName(), Qt::CaseInsensitive);
    return local(target) && QFileInfo::exists(target.left(2) + QLatin1Char('/')) && !QFileInfo::exists(target);
}

void Workspace::checkMissing()
{
    if (m_missingBusy)
        return;
    QStringList paths;
    for (const Group& g : Config::instance().groups())
        for (const Tab& tab : g.tabs)
            for (const Tile& t : tab.tiles)
            {
                if (!t.isFolder && !t.isWidget() && !Scenes::isScene(t.item))
                    paths << t.item.path;
                for (const Item& c : t.children)
                    paths << c.path;
            }
    m_missingBusy = true;
    const QPointer<Workspace> guard(this);
    std::thread([guard, paths] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // ярлыки читает оболочка
        QSet<QString> gone;
        for (const QString& p : paths)
            if (fileGone(p))
                gone.insert(p.toLower());
        if (SUCCEEDED(co))
            CoUninitialize();
        if (QCoreApplication* app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [guard, gone] {
                if (!guard)
                    return;
                guard->m_missingBusy = false;
                if (guard->m_missing != gone)
                {
                    guard->m_missing = gone;
                    guard->update();
                }
            }, Qt::QueuedConnection);
    }).detach();
}

void Workspace::reload()
{
    checkMissing();
    // Группы могли смениться целиком (другое рабочее пространство) — старые индексы недействительны.
    m_folderG = m_folderT = m_folderFocus = -1;
    m_focusG = m_focusT = m_emptyFocus = -1;
    endTitleEdit(false);
    expireToast();
    dropStaleUndo();
    if (m_mode == Mode::TearOff)
        emit widgetTearOffCancelled(m_dragWidget);
    endWidgetDrag();
    m_mode = Mode::Idle;
    m_drop = {};
    m_dragSrc = {};
    m_hover = {};
    m_press = {};
    m_fade.clear();
    m_tabFade.clear();
    m_zoom.clear();
    m_addFade.clear();
    m_frozenCell = 0;
    m_pv = false;   // группы перечитаны с диска — показ «куда встанет виджет» сброшен
    {
        // Иконки плиток — заранее и в фоне: к моменту отрисовки они уже лежат в кэше на диске
        QStringList sources;
        for (const Group& g : Config::instance().groups())
            for (const Tab& tab : g.tabs)
                for (const Tile& t : tab.tiles)
                {
                    if (t.isWidget())
                        continue;
                    for (const Item& it : t.isFolder ? t.children : QList<Item>{t.item})
                        for (const Item& shown : Scenes::isScene(it) ? Scenes::members(it) : QList<Item>{it})
                            sources << (shown.icon.isEmpty() ? shown.path : shown.icon);
                }
        sources.removeDuplicates();
        IconCache::prefetch(sources);
    }
    syncWidgetIds(false); // раскладку могли сменить целиком (другой слой, правка из другого процесса)
    scanDirs(true);
    setScroll(0, 0);
    relayout();
    update();
    remember();
}

// ---------- раскладка ----------

bool Workspace::widgetsOnly(const Group& g)
{
    return g.loose && !g.tiles().isEmpty() && std::all_of(g.tiles().cbegin(), g.tiles().cend(), [](const Tile& t) { return t.isWidget(); });
}

bool Workspace::bareWidgets(const Group& g)
{
    return Skin::current().kind() != Skin::Studio && widgetsOnly(g);
}

int Workspace::savedColumnFor(int visualCol) const
{
    const auto& groups = Config::instance().groups();
    int maxSaved = -1;
    for (int g = 0; g < groups.size(); ++g)
    {
        maxSaved = qMax(maxSaved, groups[g].column);
        if (m_visualCol.value(g, -1) == visualCol)
            return groups[g].column; // в эту экранную колонку уже попала сохранённая — кладём туда же
    }
    return maxSaved + 1;             // пустая/новая колонка справа
}

void Workspace::relayout()
{
    if (m_layoutAnim)
        m_layoutAnim->stop();   // новая раскладка — переезд к старой цели больше не нужен
    m_squeeze.clear();          // ключи плиток — по номерам, после перестройки они чужие
    m_slide.clear();
    m_gap = {};
    m_landing = ~0ull;
    scanDirs(false);
    const auto& groups = Config::instance().groups();
    const int n = int(groups.size());
    m_geo = QList<GroupGeo>(n);
    m_columns.clear();

    // 1. Раскладка плиток внутри групп от размера ячейки не зависит — считаем один раз.
    QList<QList<QRect>> packed(n);
    QList<int> rows(n);
    for (int g = 0; g < n; ++g)
    {
        int r = 0;
        if (listLayout(groups[g]))
        {
            // Список: каждая плитка — строка высотой в одну ячейку на всю ширину группы
            for (int t = 0; t < groups[g].tiles().size(); ++t)
                packed[g].append(QRect(0, t, groups[g].width, 1));
            r = int(groups[g].tiles().size());
        }
        else
            packed[g] = packTiles(groups[g].tiles(), groups[g].width > 0 ? groups[g].width : Theme::GroupDefaultCells, r);
        rows[g] = qMax(r, rowsOnly(groups[g]) ? 1 : 2); // пустая группа всё равно занимает место под одну среднюю плитку
    }

    // Ширина группы в ячейках. У обычной — как задана; у блока свободных ярлыков — ровно по его плиткам плюс отступы слева и
    // справа (раньше блок занимал всю заданную ширину, и плитки «плавали» внутри пустого места).
    QList<int> effW(n), usedCells(n, 0);
    for (int g = 0; g < n; ++g)
    {
        if (!groups[g].loose)
        {
            effW[g] = groups[g].width;
            continue;
        }
        int used = 0;
        for (const QRect& cr : packed[g])
            used = qMax(used, cr.x() + cr.width());
        usedCells[g] = qMax(1, used);
        // 0 — по размеру ярлыков; иначе блок растянули (мышью или в меню) и плитки стоят внутри него слева / по центру / справа
        effW[g] = groups[g].width == 0 ? usedCells[g] : qMax(groups[g].width, usedCells[g]);
    }
    m_usedPx = QList<int>(n, 0);

    // 2. Колонки — как сохранено.
    const bool wasReflowed = m_reflowed;
    m_visualCol = QList<int>(n);
    for (int g = 0; g < n; ++g)
        m_visualCol[g] = groups[g].column;
    m_reflowed = false;

    // 3. Адаптивность: подбираем ячейку так, чтобы всё влезло в окно (и по ширине, и по высоте).
    //    Ширина всего содержимого линейно зависит от ячейки: W(C) = A·C + B — поэтому C считается сразу.
    const int gap = Theme::CellGap;
    // Колонка = ряды групп сверху вниз; в ряду группы стоят слева направо (joinPrev).
    using Rows = QList<QList<int>>;
    auto rowsOf = [&](const QList<int>& col) {
        QMap<int, Rows> out;
        for (int g = 0; g < n; ++g)
        {
            Rows& r = out[col[g]];
            if (groups[g].joinPrev && !r.isEmpty())
                r.last().append(g);
            else
                r.append(QList<int>{g});
        }
        return out;
    };
    // Ширина и высота линейно зависят от ячейки C: W = a·C + b. Для ряда считаем (a, b),
    // для колонки — самый широкий ряд, для всего — сумма колонок.
    auto cellForWidth = [&](const QList<int>& col) {
        const auto cols = rowsOf(col);
        double a = 0, b = 0;
        for (const Rows& rs : cols)
        {
            double ba = 0, bb = -1e9;
            for (const QList<int>& row : rs)
            {
                double ra = 0, rb = (row.size() - 1) * double(Theme::GroupGapX);
                for (int g : row)
                {
                    ra += effW[g];
                    rb += effW[g] * gap - gap + 2 * padOf(groups[g]);
                }
                if (ra * 46 + rb > ba * 46 + bb)
                {
                    ba = ra;
                    bb = rb;
                }
            }
            a += ba;
            b += bb;
        }
        // Отступ и слева, и справа: иначе в «Студии» (упирается в ширину) правый столбец вставал вплотную к краю окна
        b += (cols.size() - 1) * double(Theme::GroupGapX) + 2 * leftEdge();
        return a > 0 ? (width() - b) / a : 1e9;
    };
    auto cellForHeight = [&](const QList<int>& col) {
        double best = 1e9;
        for (const Rows& rs : rowsOf(col))
        {
            double a = 0, b = (rs.size() - 1) * double(Theme::GroupGapY);
            for (const QList<int>& row : rs)
            {
                // Длинный список не должен сжимать все плитки — его досматривают прокруткой
                int maxRows = 0, hdr = 0, pad = 0;
                for (int g : row)
                {
                    maxRows = qMax(maxRows, rowsOnly(groups[g]) ? qMin(rows[g], 2) : rows[g]);
                    hdr = qMax(hdr, headerOf(groups[g]));
                    pad = qMax(pad, padBottomOf(groups[g]));
                }
                a += maxRows;
                b += hdr + maxRows * gap - gap + pad;
            }
            if (a > 0)
                best = qMin(best, (height() - b - Theme::GroupBleed) / a);   // подложка у «Студии» выступает и вниз
        }
        return best;
    };

    // Переносим сохранённые колонки ЦЕЛИКОМ в самую короткую экранную колонку — группы, стоявшие друг под другом
    // (Adobe и 3D), остаются вместе.
    QList<int> saved;
    for (int g = 0; g < n; ++g)
        if (!saved.contains(groups[g].column))
            saved.append(groups[g].column);
    std::sort(saved.begin(), saved.end());
    auto reflowTo = [&](int k) {
        QHash<int, double> blockH; // высота сохранённой колонки при минимальной ячейке
        QList<int> savedCol(n);
        for (int g = 0; g < n; ++g)
            savedCol[g] = groups[g].column;
        const auto savedRows = rowsOf(savedCol);
        for (auto it = savedRows.cbegin(); it != savedRows.cend(); ++it)
            for (const QList<int>& row : it.value())
            {
                int maxRows = 0, hdr = 0;
                for (int g : row)
                {
                    maxRows = qMax(maxRows, rows[g]);
                    hdr = qMax(hdr, headerOf(groups[g]));
                }
                blockH[it.key()] += hdr + maxRows * (Theme::ReflowCell + gap) + Theme::GroupGapY;
            }
        QList<double> colH(k, 0.0);
        QHash<int, int> visualOf;
        for (int sc : saved)
        {
            const int c = int(std::min_element(colH.begin(), colH.end()) - colH.begin());
            visualOf[sc] = c;
            colH[c] += blockH[sc];
        }
        QList<int> assign(n);
        for (int g = 0; g < n; ++g)
            assign[g] = visualOf[groups[g].column];
        return assign;
    };

    checkFit();
    if (n == 0)
        m_fits.clear();   // пустое меню: первые же плитки подбираются как при первом показе

    m_cellExact = 0;
    Theme::CellFitted = Theme::Adaptive;
    if (m_frozenCell > 0 && m_frozenVisual.size() == n)
    {
        // Идёт изменение ширины группы мышью — раскладку колонок и ячейку держим как было.
        m_visualCol = m_frozenVisual;
        m_reflowed = m_frozenReflowed;
        Theme::Cell = m_frozenCell;
    }
    else if (m_pv && m_pvCell > 0 && !m_pvReflowed)
        Theme::Cell = m_pvCell;   // показ «куда встанет виджет»: масштаб как был, лишнее уходит в прокрутку
    else if (Theme::Adaptive && n > 0 && width() > 0 && height() > 0)
    {
        double cell = 0;
        int tiles = 0;   // сколько всего лежит в слое: перенос число не меняет, добавление — увеличивает
        for (const Group& gr : groups)
            for (const Tab& tab : gr.tabs)
            {
                tiles += !gr.loose && tab.tiles.isEmpty() ? 1 : 0;   // новая пустая группа тоже занимает место
                for (const Tile& t : tab.tiles)
                    tiles += t.isFolder ? int(t.children.size()) : qMax(1, int(t.widgetIds().size()));
            }
        bool keep = false;
        if (const auto held = m_fits.find(fitKey()); !m_probing && held != m_fits.end())
        {
            const QList<int> asSaved = m_visualCol;
            cell = held->cell;
            if (held->columns > 0 && held->columns < saved.size())
            {
                m_visualCol = reflowTo(held->columns);
                m_reflowed = true;
            }
            // Добавили новое, и оно ушло бы за правый край — подбираем заново; перенос размер не трогает
            keep = tiles <= held->tiles || cellForWidth(m_visualCol) >= int(cell);
            if (keep)
                held->tiles = tiles;
            else
            {
                m_visualCol = asSaved;
                m_reflowed = false;
            }
        }
        if (!keep)
        {
            int columns = 0;
            cell = qMin(cellForWidth(m_visualCol), cellForHeight(m_visualCol));
            // Порог перестройки 40 (а не 32): плитки не мельчают до нечитаемого. Гистерезис +2,
            // чтобы на границе раскладка не мигала туда-сюда.
            const double threshold = Theme::ReflowCell + (wasReflowed ? 2.0 : 0.0);
            if (cellForWidth(m_visualCol) < threshold)
            {
                for (int k = int(saved.size()) - 1; k >= 1; --k)
                {
                    const QList<int> assign = reflowTo(k);
                    if (cellForWidth(assign) >= Theme::ReflowCell || k == 1)
                    {
                        m_visualCol = assign;
                        m_reflowed = true;
                        columns = k;
                        break;
                    }
                }
                cell = qMin(cellForWidth(m_visualCol), qMax(cellForHeight(m_visualCol), double(Theme::ReflowCell)));
            }
            else if (Theme::ShowLabels)   // по высоте не влезло — лучше прокрутка, чем крошечные плитки без названий
                cell = qMin(cellForWidth(m_visualCol), qMax(cell, double(Theme::LabelMinCell)));
            cell = std::clamp(cell, double(Theme::MinCell), double(Theme::MaxCell));
            if (!m_probing)
                m_fits.insert(fitKey(), {cell, columns, m_fits.value(fitKey()).row, tiles});
        }
        Theme::Cell = int(cell);
        m_cellExact = cell;
    }
    else
        Theme::Cell = std::clamp(Settings::get().cell, int(Theme::MinCell), int(Theme::MaxCell));

    // Иконки и шрифты — пропорционально ячейке (46 px — «родной» размер).
    // Окно настроек — другой процесс: отсюда оно узнаёт размер, если подгонку выключат
    if (const WId h = window()->internalWinId(); h && Theme::Adaptive)
        SetPropW(reinterpret_cast<HWND>(h), L"StartMenu.Cell", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(Theme::Cell)));
    Theme::IconSmall = Theme::Cell * 60 / 100;
    Theme::IconMedium = Theme::Cell * 104 / 100;
    Theme::IconLarge = Theme::Cell * 174 / 100;
    // У мелких плиток шрифт уменьшается слабее самих плиток: иначе выбор 12 или 20 почти не отличался
    const int fontPx = Settings::get().fontPx;
    Theme::TileFontScaled = std::clamp(qRound(fontPx * qMax(0.75, Theme::Cell / 46.0)), qMin(11, fontPx), qMax(18, fontPx));
    m_tileFont.setPixelSize(Theme::TileFontScaled);

    m_rowStart = QList<bool>(n, true);
    int x = leftEdge();
    int maxBottom = 0;
    const auto colRows = rowsOf(m_visualCol);
    for (const Rows& rs : colRows)
    {
        int y = 0;
        int colW = 0;
        for (const QList<int>& row : rs)
        {
            int rx = x;
            int rowH = 0;
            for (int i = 0; i < row.size(); ++i)
            {
                const int gi = row[i];
                m_rowStart[gi] = (i == 0);
                const Group& g = groups[gi];
                const int bodyW = cellsPx(effW[gi]);
                const int bodyH = rowsPx(g, rows[gi]);
                GroupGeo& geo = m_geo[gi];
                const int hdr = headerOf(g), pad = padOf(g);
                geo.frame = QRect(rx, y, bodyW + 2 * pad, hdr + bodyH + padBottomOf(g));
                geo.header = QRect(rx, y, geo.frame.width(), hdr);
                geo.body = QRect(rx + pad, y + hdr, bodyW, bodyH);
                geo.tiles.clear();
                // Свободные ярлыки: плитки стоят слева / по центру / справа внутри растянутого блока
                int shiftX = 0;
                if (g.loose)
                {
                    m_usedPx[gi] = cellsPx(usedCells[gi]);
                    shiftX = int((bodyW - m_usedPx[gi]) * (g.alignH / 2.0));
                    shiftX = qMax(0, shiftX);
                }
                for (const QRect& cr : packed[gi])
                    geo.tiles.append(QRect(geo.body.x() + shiftX + cr.x() * (Theme::Cell + Theme::CellGap),
                                           geo.body.y() + cr.y() * rowStep(g),
                                           cellsPx(cr.width()), rowsPx(g, cr.height())));
                rx += geo.frame.width() + Theme::GroupGapX;
                rowH = qMax(rowH, geo.frame.height());
            }
            colW = qMax(colW, rx - Theme::GroupGapX - x);
            y += rowH + Theme::GroupGapY;
        }
        if (colW <= 0)
            continue; // в перестроенном виде колонка могла остаться пустой
        m_columns.append({x, colW, y - Theme::GroupGapY});
        maxBottom = qMax(maxBottom, y - Theme::GroupGapY);
        x += colW + Theme::GroupGapX;
    }
    {
        // Столбец из одних свободных ярлыков встаёт по высоте на одну линию с ПЛИТКАМИ соседних групп (слева и справа):
        // верх к верху, по центру или низ к низу — как будто ярлык лежит в такой же группе, только без неё.
        QSet<int> hasGroup;
        for (int g = 0; g < n; ++g)
            if (!groups[g].loose)
                hasGroup.insert(m_visualCol[g]);
        QSet<int> done;
        for (int g = 0; g < n; ++g)
        {
            const int col = m_visualCol[g];
            if (!groups[g].loose || hasGroup.contains(col) || done.contains(col))
                continue;
            done.insert(col);
            // Одни виджеты равняются на рамки групп (их карточки — как сами группы), ярлыки — на плитки
            bool frames = true;
            for (int k = 0; k < n; ++k)
                if (groups[k].loose && m_visualCol[k] == col)
                    frames = frames && widgetsOnly(groups[k]);
            // Плитки этого столбца
            int ct = 1 << 30, cb = 0, align = groups[g].alignV;
            for (int k = 0; k < n; ++k)
                if (groups[k].loose && m_visualCol[k] == col)
                    for (const QRect& r : m_geo[k].tiles)
                    {
                        ct = qMin(ct, r.top());
                        cb = qMax(cb, r.bottom() + 1);
                    }
            if (cb == 0)
                continue;
            // Видимый край карточки: у «Студии» она ниже рамки на 6 px сверху и выступает на 8 снизу
            const bool studio = Skin::current().kind() == Skin::Studio;
            const auto cardOf = [&](int k) { return studio ? m_geo[k].frame.adjusted(0, 6, 0, 8) : m_geo[k].frame; };
            // Плитки соседних столбцов; нет соседей с группами — все группы
            auto tilesSpan = [&](bool onlyNeighbours, int& top, int& bottom) {
                top = 1 << 30;
                bottom = 0;
                for (int k = 0; k < n; ++k)
                {
                    if (groups[k].loose)
                        continue;
                    if (onlyNeighbours && qAbs(m_visualCol[k] - col) != 1)
                        continue;
                    for (const QRect& r : frames ? QList<QRect>{cardOf(k)} : m_geo[k].tiles)
                    {
                        top = qMin(top, r.top());
                        bottom = qMax(bottom, r.bottom() + 1);
                    }
                }
            };
            int refTop, refBottom;
            tilesSpan(true, refTop, refBottom);
            if (refBottom == 0)
                tilesSpan(false, refTop, refBottom);
            if (refBottom == 0)
                continue;
            const int free = (refBottom - refTop) - (cb - ct);
            int dy = refTop - ct + (free > 0 ? int(free * (align / 2.0)) : 0);
            // Выше верха окна не уезжаем
            int topMost = 1 << 30, lowest = 0;
            for (int k = 0; k < n; ++k)
                if (groups[k].loose && m_visualCol[k] == col)
                {
                    topMost = qMin(topMost, m_geo[k].frame.top());
                    lowest = qMax(lowest, m_geo[k].frame.bottom() + 1);
                }
            // …и вниз за край не сталкиваем: столбец, который помещался, из-за выравнивания прокрутки не требует
            if (const int room = height() - Theme::GroupBleed - lowest; dy > 0 && room >= 0)
                dy = qMin(dy, room);
            dy = qMax(dy, -topMost);
            if (dy == 0)
                continue;
            for (int k = 0; k < n; ++k)
                if (groups[k].loose && m_visualCol[k] == col)
                {
                    GroupGeo& geo = m_geo[k];
                    geo.frame.translate(0, dy);
                    geo.header.translate(0, dy);
                    geo.body.translate(0, dy);
                    for (QRect& r : geo.tiles)
                        r.translate(0, dy);
                }
        }
        for (int g = 0; g < n; ++g)
            maxBottom = qMax(maxBottom, m_geo[g].frame.bottom() + 1);
    }
    m_content = QSize(qMax(0, x - Theme::GroupGapX), maxBottom > 0 ? maxBottom + Theme::GroupBleed : 0);
    // Номера групп — как читает глаз: рядами сверху вниз, в ряду слева направо. Так же считает Alt+цифра,
    // и в узком меню с переставленными колонками «1» и «2» остаются рядом.
    QList<int> order;
    for (int g = 0; g < n; ++g)
        if (!groups[g].loose)
            order.append(g);
    auto top = [this](int g) { return m_geo[g].frame.top(); };
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return top(a) < top(b); });
    for (int i = 0, j = 0; i < order.size(); i = j)
    {
        // Почти одна высота — один ряд
        for (j = i + 1; j < order.size() && top(order[j]) - top(order[i]) < Theme::GroupHeader / 2; ++j) {}
        std::sort(order.begin() + i, order.begin() + j,
                  [this](int a, int b) { return m_geo[a].frame.left() < m_geo[b].frame.left(); });
    }
    m_number = QList<int>(n, 0);
    for (int i = 0; i < order.size(); ++i)
        m_number[order[i]] = i + 1;
    m_geoKeys.clear();
    for (const Group& g : groups)
        m_geoKeys << groupKey(g);
    setScroll(m_scrollX, m_scrollY);
}

void Workspace::finish()
{
    Config::instance().normalize();
    Config::instance().save();
    noteChange();
    if (m_folderG >= 0)
    {
        const auto& groups = Config::instance().groups();
        if (m_folderG >= groups.size() || m_folderT >= groups[m_folderG].tiles().size()
            || !groups[m_folderG].tiles()[m_folderT].isFolder)
            m_folderG = m_folderT = m_folderFocus = -1;
    }
    m_hover = {};
    m_tabFade.clear();
    m_zoom.clear();
    m_addFade.clear();
    syncWidgetIds(true);
    relayout();
    update();
}

void Workspace::setScroll(int x, int y)
{
    m_scrollX = std::clamp(x, 0, qMax(0, m_content.width() - width()));
    m_scrollY = std::clamp(y, 0, qMax(0, m_content.height() - height()));
    m_glideX.jump(m_scrollX);
    m_glideY.jump(m_scrollY);
    m_scroller.stop();
    syncAddButtons();
    placeDocked();
    update();
}

// ---------- плитки-виджеты ----------

QSize Workspace::minCells(const QString& id) const
{
    const QSize m = minCellsFor ? minCellsFor(id) : QSize(2, 2);
    return QSize(std::clamp(m.width(), 2, 16), std::clamp(m.height(), 2, 8));
}

bool Workspace::isWidgetAt(int g, int t) const
{
    const auto& groups = Config::instance().groups();
    return g >= 0 && g < groups.size() && t >= 0 && t < groups[g].tiles().size() && groups[g].tiles()[t].isWidget();
}

Workspace::Source Workspace::widgetSource(const QString& id) const
{
    const auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size(); ++g)
        for (int t = 0; t < groups[g].tiles().size(); ++t)
            if (groups[g].tiles()[t].widget == id)
                return {g, t, -1};
    return {};
}

bool Workspace::snapshotMode() const
{
    return m_mode == Mode::DragTile || m_mode == Mode::DragGroup || m_mode == Mode::TearOff || folderOpen();
}

void Workspace::placeDocked()
{
    Config& cfg = Config::instance();
    if (m_docked.isEmpty() && m_widgetIds.isEmpty())
    {
        // Быстрый выход: плиток-виджетов не было — проверяем, не появились ли
        bool any = false;
        for (const Layout& l : cfg.layouts())
            for (const Group& g : l.groups)
                for (const Tab& tab : g.tabs)
                    for (const Tile& t : tab.tiles)
                        any = any || t.isWidget();
        if (!any)
            return;
    }
    const bool shots = snapshotMode();
    if (shots)
        endFlip();
    // Видимые сейчас: активный слой, активная вкладка, раскладка уже посчитана
    QHash<QString, QRect> visible;   // виджет → его место в плитке
    const auto& groups = cfg.groups();
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
        for (int t = 0; t < groups[g].tiles().size() && t < m_geo[g].tiles.size(); ++t)
            if (groups[g].tiles()[t].isWidget())
                visible.insert(groups[g].tiles()[t].widget, dockedRect(groups[g].tiles()[t], m_geo[g].tiles[t]));

    // Вход в режим снимков: запомнить, как виджеты выглядят, до того как спрятать
    if (shots && !m_shotsActive)
    {
        m_shots.clear();
        for (auto it = m_docked.cbegin(); it != m_docked.cend(); ++it)
            if (it.value() && it.value()->isVisible() && visible.contains(it.key()))
                m_shots.insert(it.key(), it.value()->grab());
    }
    else if (!shots && m_shotsActive)
        m_shots.clear();
    m_shotsActive = shots;

    // Все плитки-виджеты всех слоёв: видимые — на место, остальные спрятать
    QSet<QString> all;
    for (const Layout& l : cfg.layouts())
        for (const Group& g : l.groups)
            for (const Tab& tab : g.tabs)
                for (const Tile& t : tab.tiles)
                    if (t.isWidget())
                        for (const QString& id : t.widgetIds())
                            all.insert(id);
    for (const QString& id : std::as_const(all))
    {
        QWidget* w = widgetFor ? widgetFor(id) : nullptr;
        if (w && w->parentWidget() != this)
            w = nullptr; // ещё не перенесён в рабочую область — окно не трогаем
        if (!w)
        {
            m_docked.remove(id);
            continue;
        }
        m_docked.insert(id, w);
        const auto v = visible.constFind(id);
        if (v == visible.constEnd() || shots || id == m_flip.id)
        {
            w->hide();
            continue;
        }
        const QRect r = toView(*v);
        if (w->geometry() != r)
            w->setGeometry(r);
        if (!w->isVisible())
            w->show();
    }
    // Плитки уже нет, а виджет остался у нас — спрятать (отпускает его syncWidgetIds)
    for (auto it = m_docked.begin(); it != m_docked.end();)
    {
        if (!all.contains(it.key()))
        {
            if (it.value())
                it.value()->hide();
            it = m_docked.erase(it);
        }
        else
            ++it;
    }
}

void Workspace::syncWidgetIds(bool emitRemoved)
{
    QSet<QString> now;
    for (const Layout& l : Config::instance().layouts())
        for (const Group& g : l.groups)
            for (const Tab& tab : g.tabs)
                for (const Tile& t : tab.tiles)
                    if (t.isWidget())
                        for (const QString& id : t.widgetIds())
                            now.insert(id);
    QStringList removed;
    for (const QString& id : std::as_const(m_widgetIds))
        if (!now.contains(id))
            removed << id;
    m_widgetIds = now;
    if (removed.isEmpty())
    {
        m_intent.clear();
        return;
    }
    QStringList report;
    for (const QString& id : std::as_const(removed))
    {
        if (QWidget* w = m_docked.take(id))
            w->hide();
        m_shots.remove(id);
        if (widgetReleased)
            widgetReleased(id);
        if (!m_intent.contains(id))
            report << id;
    }
    m_intent.clear();
    if (emitRemoved && !report.isEmpty())
        emit widgetTilesRemoved(report);
}

void Workspace::beginWidgetDrag()
{
    if (m_widgetDrag)
        return;
    m_widgetDrag = true;
    if (isVisible())
        grabMouse(); // дочерний виджет под курсором прячется — мышь должна остаться у нас
    qApp->installEventFilter(this); // Escape — отмена
}

void Workspace::endWidgetDrag()
{
    if (!m_widgetDrag)
        return;
    m_widgetDrag = false;
    m_dragWidget.clear();
    if (QWidget::mouseGrabber() == this)
        releaseMouse();
    qApp->removeEventFilter(this);
}

bool Workspace::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_titleEdit && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape)
    {
        endTitleEdit(false);   // Esc — оставить прежнее имя; окно меню от этого не закрывается
        return true;
    }
    if (m_widgetDrag && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape)
    {
        cancelDrag();
        return true;
    }
    return QWidget::eventFilter(o, e);
}

bool Workspace::cancelDrag()
{
    if (layerDrop)
        layerDrop({}, false);   // снять подсветку вкладки слоя
    switch (m_mode)
    {
    case Mode::TearOff:
        emit widgetTearOffCancelled(m_dragWidget);
        break;
    case Mode::WidgetResize:
        if (!m_dragWidget.isEmpty() && m_resizeOrig.isValid())
        {
            applyDockCells(m_dragWidget, m_resizeOrig);
            const WidgetSpot sp = Config::instance().findWidget(m_dragWidget);
            if (sp.valid())   // группа могла вырасти вслед за виджетом — возвращаем
            {
                Group& gr = Config::instance().layouts()[sp.layout].groups[sp.group];
                gr.width = m_resizeGroupW;
                if (gr.widthBeforeWidget == gr.width)
                    gr.widthBeforeWidget = -1;
            }
        }
        m_frozenCell = 0;
        break;
    case Mode::DragTile:
        endBlockPreview(false, {});
        break;
    case Mode::DragGroup:
        break;
    default:
        return false;
    }
    const bool tileDrag = m_mode == Mode::DragTile && !m_widgetDrag;
    QHash<QString, QList<QRect>> was;
    if (tileDrag)
    {
        was = shownTiles();
        was[tileIdentity(sourceTile(m_dragSrc))].prepend(QRect(m_dragPos - m_dragOffset, m_dragSize));
    }
    m_mode = Mode::Idle;
    m_drop = {};
    m_dragSrc = {};
    endWidgetDrag();
    setCursor(Qt::ArrowCursor);
    relayout();
    if (tileDrag)
        landTiles(was);   // из руки — на прежнее место без скачка
    update();
    return true;
}

bool Workspace::applyDockCells(const QString& id, QSize cells)
{
    Config& cfg = Config::instance();
    const WidgetSpot sp = cfg.findWidget(id);
    if (!sp.valid())
        return false;
    Group& grp = cfg.layouts()[sp.layout].groups[sp.group];
    Tile& t = grp.tabs[sp.tab].tiles[sp.tile];
    const QSize mn = minCells(t);
    // Группа подстраивается под виджет сама: шире — растёт; если виджет в группе один — и сужается вместе с ним
    int tilesInGroup = 0;
    for (const Tab& tab : grp.tabs)
        tilesInGroup += int(tab.tiles.size());
    const int wantW = std::clamp(cells.width(), mn.width(), int(Theme::GroupMaxCells));
    int groupW = packWidthOf(grp);
    if (wantW > groupW || (tilesInGroup == 1 && wantW != groupW))
        groupW = std::max(wantW, int(Theme::GroupMinCells));
    const int maxW = qMax(2, groupW);
    const int minW = qMin(mn.width(), maxW);
    const QSize c(std::clamp(cells.width(), minW, maxW), std::clamp(cells.height(), mn.height(), 8));
    const bool groupChanged = groupW != packWidthOf(grp);
    if (c == t.cells && !groupChanged)
        return false;
    if (groupChanged)
    {
        if (grp.widthBeforeWidget < 0)
            grp.widthBeforeWidget = grp.width;
        grp.width = groupW;
    }
    t.cells = c;
    return true;
}

bool Workspace::setDockCells(const QString& id, QSize cells)
{
    if (!applyDockCells(id, cells))
        return false;
    finish();
    const WidgetSpot sp = Config::instance().findWidget(id);
    if (sp.valid())
        emit dockResizeRequested(id, Config::instance().layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].cells);
    return true;
}

QRect Workspace::widgetViewRect(const QString& id) const
{
    const Source s = widgetSource(id);
    if (s.g < 0 || s.g >= m_geo.size() || s.t >= m_geo[s.g].tiles.size())
        return {};
    return toView(m_geo[s.g].tiles[s.t]);
}

void Workspace::undockWidget(const QString& id, int mode, const QPoint& globalTopLeft, bool wholeStack)
{
    Config& c = Config::instance();
    QStringList rest;
    if (const WidgetSpot sp = c.findWidget(id); wholeStack && sp.valid())
        rest = c.layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].widgetIds();
    // Порядок стопки: после id — те, что шли за ним, потом те, что были до него
    if (const int at = int(rest.indexOf(id)); at >= 0)
        rest = rest.mid(at + 1) + rest.first(at);
    if (const WidgetSpot sp = c.findWidget(id); sp.valid() && sp.layout == c.activeLayout())
        refitTiles();   // под большой виджет плитки ужимались — без него подбираем размер заново
    m_intent.insert(id);
    if (!c.removeWidgetTile(id))
    {
        m_intent.remove(id);
        return;
    }
    for (const QString& other : std::as_const(rest))
    {
        m_intent.insert(other);
        c.removeWidgetTile(other);
    }
    finish();
    emit widgetUndock(id, mode, globalTopLeft, rest);
}

Workspace::WidgetDropInfo Workspace::widgetDropAt(const QPoint& viewPos, QSize cells, const QString& id,
                                                  const QPoint& grabOffset) const
{
    const Drop d = computeWidgetDrop(viewPos, cells, widgetSource(id), id, grabOffset);
    WidgetDropInfo out;
    out.valid = d.kind == DropKind::Insert || d.kind == DropKind::NewGroup;
    out.newGroup = d.kind == DropKind::NewGroup;
    out.group = d.g;
    out.index = d.index;
    out.column = d.column;
    out.shifted = d.shifted;
    out.target = out.valid ? toView(d.indicator) : QRect();
    return out;
}

void Workspace::previewWidgetDrop(const QPoint& viewPos, QSize cells, const QString& id, const QPoint& grabOffset)
{
    if (m_mode != Mode::Idle)
        return;
    beginBlockPreview(id);
    updateBlockPreview(viewPos, cells, grabOffset);
}

void Workspace::clearWidgetDropPreview()
{
    if (m_mode != Mode::Idle)
        return;
    endBlockPreview(false, {});
}

bool Workspace::dockWidget(const QString& id, QSize cells, const QPoint& viewPos, const QPoint& grabOffset)
{
    if (id.isEmpty() || folderOpen())
        return false;
    cells = QSize(std::clamp(cells.width(), 2, 16), std::clamp(cells.height(), 2, 8));
    // Лежит в другом слое — убираем оттуда (в этом слое плитку уберёт показ)
    if (widgetSource(id).g < 0)
        Config::instance().removeWidgetTile(id);
    // Показ уже идёт для этого виджета — фиксируем то, что видно (без схлопывания и повторного раздвигания)
    if (!(m_pv && m_pvId == id))
    {
        endBlockPreview(false, {});
        beginBlockPreview(id);
    }
    const QString with = stackTargetAt(viewPos);
    m_pvTarget = computeBlockTarget(viewPos, cells, grabOffset, m_pvGeo);
    m_pvTarget.stackWith = with;
    Tile t = m_pvTile;
    t.widget = id;
    if (!t.stack.contains(id))
        t.stack.clear();
    t.cells = cells;
    t.size = TileSize::Large;
    m_drop = {};
    return endBlockPreview(true, t);
}
// Куда встанет плитка-виджет: перебираем индекс вставки в группе под курсором и раскладываем через packTiles.
// Лучше та, где курсор внутри прямоугольника виджета, без сдвигов (дыра), ближе к точке захвата, с меньшим числом сдвигов.
// ---------- виджет отдельным блоком: живой показ ----------

namespace
{
    const QString& dropTileId()
    {
        static const QString id = QStringLiteral("drop:preview");   // пунктирная плитка «сюда встанет»
        return id;
    }
}

QString Workspace::groupKey(const Group& g) const
{
    // Чем узнать ту же группу в новой раскладке: блок виджета — по виджету (заготовка = тот, что тащат), группа — по содержимому
    QString k = g.title();
    for (const Tile& t : g.tiles())
    {
        if (t.isWidget())
            return QStringLiteral("w:") + (t.widget == dropTileId() ? m_pvId : t.widget);
        k += QLatin1Char('|') + t.item.path + t.item.name;
    }
    return k;
}

void Workspace::relayoutAnimated(bool save, const QString& landId, const QRect& landFrom)
{
    const QList<GroupGeo> old = m_geo;   // во время переезда — промежуточное положение, с него и продолжаем
    const QStringList oldKeys = m_geoKeys;
    if (save)
        finish();
    else
        relayout();
    m_animTo = m_geo;
    m_animFrom = m_geo;
    QHash<QString, QList<int>> oldIdx;
    for (int i = 0; i < oldKeys.size() && i < old.size(); ++i)
        oldIdx[oldKeys[i]] << i;
    bool moved = false;
    for (int g = 0; g < m_geo.size() && g < m_geoKeys.size(); ++g)
    {
        auto it = oldIdx.find(m_geoKeys[g]);
        if (it == oldIdx.end() || it->isEmpty())
            continue;   // новая группа (или заготовка) появляется сразу на месте
        const GroupGeo& o = old[it->takeFirst()];
        GroupGeo& f = m_animFrom[g];
        const QPoint d = o.frame.topLeft() - f.frame.topLeft();
        f.frame = o.frame;
        f.header = o.header;
        f.body = o.body;
        if (o.tiles.size() == f.tiles.size())
            f.tiles = o.tiles;
        else
            for (QRect& r : f.tiles)
                r.translate(d);
        moved = moved || o.frame != m_animTo[g].frame;
    }
    // Брошенный виджет едет с того места, где отпустили
    const auto& groups = Config::instance().groups();
    for (int g = 0; !landId.isEmpty() && g < m_geo.size() && g < groups.size(); ++g)
        for (int t = 0; t < m_geo[g].tiles.size() && t < groups[g].tiles().size(); ++t)
            if (groups[g].tiles()[t].widget == landId && landFrom != m_animTo[g].tiles[t])
            {
                m_animFrom[g].tiles[t] = landFrom;
                moved = true;
            }
    // Не на экране (снимок, самопроверка) и без анимаций — сразу
    if (!moved || !Theme::motion() || !isVisible() || testAttribute(Qt::WA_DontShowOnScreen))
    {
        placeDocked();
        update();
        return;
    }
    if (!m_layoutAnim)
    {
        m_layoutAnim = new QVariantAnimation(this);
        m_layoutAnim->setDuration(SlideMs);
        m_layoutAnim->setEasingCurve(MenuEase::move());
        m_layoutAnim->setStartValue(0.0);
        m_layoutAnim->setEndValue(1.0);
        connect(m_layoutAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            const double k = v.toDouble();
            auto mix = [k](const QRect& a, const QRect& b) {
                return QRect(qRound(a.x() + (b.x() - a.x()) * k), qRound(a.y() + (b.y() - a.y()) * k),
                             qRound(a.width() + (b.width() - a.width()) * k), qRound(a.height() + (b.height() - a.height()) * k));
            };
            const int n = int(qMin(m_geo.size(), qMin(m_animFrom.size(), m_animTo.size())));
            for (int g = 0; g < n; ++g)
            {
                GroupGeo& c = m_geo[g];
                c.frame = mix(m_animFrom[g].frame, m_animTo[g].frame);
                c.header = mix(m_animFrom[g].header, m_animTo[g].header);
                c.body = mix(m_animFrom[g].body, m_animTo[g].body);
                for (int t = 0; t < c.tiles.size() && t < m_animFrom[g].tiles.size() && t < m_animTo[g].tiles.size(); ++t)
                    c.tiles[t] = mix(m_animFrom[g].tiles[t], m_animTo[g].tiles[t]);
            }
            placeDocked();
            update();
        });
    }
    m_geo = m_animFrom;
    m_layoutAnim->start();
}

Workspace::BlockTarget Workspace::computeBlockTarget(const QPoint& view, QSize cells, const QPoint& grabOffset,
                                                     const BaseGeo& b) const
{
    BlockTarget t;
    if (folderOpen())
        return t;
    t.valid = true;
    const QPoint cp = toContent(view);
    // По середине виджета, а не по курсору: виджет держат за заголовок у левого края
    const int px = cp.x() - grabOffset.x() + cellsPx(cells.width()) / 2;
    const int n = int(b.columns.size());
    int c = 0;
    while (c < n && px >= b.columns[c].x + b.columns[c].width + Theme::GroupGapX / 2)
        ++c;
    if (c >= n)
    {
        t.newColumn = true;   // правее всех
        t.column = n;
        return t;
    }
    // Левая и правая четверть столбца — новый столбец рядом с ним, середина — в этот столбец между группами
    const ColumnGeo& col = b.columns[c];
    const int zone = qMax(28, col.width / 4);
    if (px < col.x + zone || px > col.x + col.width - zone)
    {
        t.newColumn = true;
        t.column = px < col.x + zone ? c : c + 1;
        return t;
    }
    t.column = c;
    for (int g = 0; g < b.geo.size() && g < b.visualCol.size(); ++g)
        if (b.visualCol[g] == b.colValue.value(c, c) && b.rowStart.value(g, true) && cp.y() < b.geo[g].frame.center().y())
        {
            t.before = g;
            break;
        }
    return t;
}

void Workspace::insertBlock(QList<Group>& groups, const BlockTarget& t, const Tile& tile, const BaseGeo& b)
{
    if (!t.valid)
        return;
    if (!t.stackWith.isEmpty())
    {
        if (tile.widget == dropTileId())
            return;
        for (Group& g : groups)
            for (Tile& host : g.tiles())
                if (host.widget == t.stackWith)
                {
                    host.widget = tile.widget;   // положили сверху — его и видно
                    host.setWidgetIds((host.isStack() ? host.stack : QStringList{t.stackWith}) + tile.widgetIds());
                    return;
                }
        return;
    }
    Group blk;
    blk.loose = true;
    blk.clean = true;
    blk.width = 0;    // по размеру виджета
    blk.alignV = 0;   // один в столбце — по верху
    blk.tiles() = {tile};
    int maxSaved = -1;
    for (const Group& g : groups)
        maxSaved = qMax(maxSaved, g.column);
    auto savedOf = [&](int vc) {
        for (int g = 0; g < groups.size() && g < b.visualCol.size(); ++g)
            if (b.visualCol[g] == b.colValue.value(vc, vc))
                return groups[g].column;
        return maxSaved + 1;
    };
    if (t.newColumn)
    {
        // Новый столбец: всё, что правее, сдвигается на столбец вправо
        const int s = t.column < b.columns.size() ? savedOf(t.column) : maxSaved + 1;
        for (Group& g : groups)
            if (g.column >= s)
                ++g.column;
        blk.column = s;
        groups.append(blk);
        return;
    }
    blk.column = savedOf(t.column);
    if (t.before >= 0 && t.before < groups.size())
    {
        groups.insert(t.before, blk);
        return;
    }
    int last = -1;
    for (int g = 0; g < groups.size(); ++g)
        if (groups[g].column == blk.column)
            last = g;
    groups.insert(last + 1, blk);
}

void Workspace::beginBlockPreview(const QString& id)
{
    if (m_pv)
        return;
    auto& groups = Config::instance().groups();
    m_pvOrig = groups;
    m_pvTile = {};
    // Свой виджет (тащат внутри меню) на время показа убираем; его блок, если опустел, — тоже
    for (int g = int(groups.size()) - 1; g >= 0; --g)
    {
        bool had = false;
        for (Tab& tab : groups[g].tabs)
            for (int i = int(tab.tiles.size()) - 1; i >= 0; --i)
                if (tab.tiles[i].widget == id)
                {
                    m_pvTile = tab.tiles[i];
                    tab.tiles.removeAt(i);
                    had = true;
                }
        if (had && groups[g].tabs.size() == 1 && groups[g].tiles().isEmpty())
        {
            detachRow(groups, g);
            groups.removeAt(g);
        }
    }
    m_pvBase = groups;
    m_pvId = id;
    m_pvCell = 0;
    relayoutAnimated();
    m_pvGeo = {m_animTo, m_columns, m_visualCol, m_rowStart, {}};
    for (int v : m_visualCol)
        if (!m_pvGeo.colValue.contains(v))
            m_pvGeo.colValue << v;
    std::sort(m_pvGeo.colValue.begin(), m_pvGeo.colValue.end());
    m_pvCell = Theme::Cell;
    m_pvReflowed = m_reflowed;
    m_pvTarget = {};
    m_pvStackKeep = {};
    m_pvCells = {};
    m_pv = true;
}

void Workspace::updateBlockPreview(const QPoint& view, QSize cells, const QPoint& grabOffset)
{
    if (!m_pv)
        return;
    cells = QSize(std::clamp(cells.width(), 2, 16), std::clamp(cells.height(), 2, 8));
    BlockTarget t = computeBlockTarget(view, cells, grabOffset, m_pvGeo);
    if (const QString with = stackTargetAt(view); !with.isEmpty())
    {
        t = {};   // место среди групп неважно — раскладка остаётся как есть
        t.valid = true;
        t.stackWith = with;
    }
    if (t == m_pvTarget && cells == m_pvCells)
        return;
    m_pvTarget = t;
    m_pvCells = cells;
    auto& groups = Config::instance().groups();
    groups = m_pvBase;
    Tile ph;
    ph.widget = dropTileId();
    ph.size = TileSize::Large;
    ph.cells = cells;
    insertBlock(groups, t, ph, m_pvGeo);
    relayoutAnimated();
}

QList<Layout> Workspace::layoutsNoPreview() const
{
    QList<Layout> out = Config::instance().layouts();
    if (const int at = Config::instance().activeLayout(); m_pv && at >= 0 && at < out.size())
        out[at].groups = m_pvOrig;
    return out;
}

bool Workspace::endBlockPreview(bool commit, const Tile& tile)
{
    if (!m_pv)
        return false;
    m_pv = false;
    auto& groups = Config::instance().groups();
    const BlockTarget t = m_pvTarget;
    m_pvTarget = {};
    if (commit && t.valid && !tile.widget.isEmpty())
    {
        groups = m_pvBase;
        insertBlock(groups, t, tile, m_pvGeo);
        const QRect dropped(toContent(m_dragPos - m_dragOffset), m_dragSize);
        if (!t.stackWith.isEmpty())
            if (const WidgetSpot sp = Config::instance().findWidget(tile.widget); sp.valid())   // подрастает, если новому тесно
                applyDockCells(tile.widget, Config::instance().layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].cells);
        relayoutAnimated(true, t.stackWith.isEmpty() ? tile.widget : QString(), dropped);
        return true;
    }
    groups = m_pvOrig;
    relayoutAnimated();
    return false;
}
Workspace::Drop Workspace::computeWidgetDrop(const QPoint& view, QSize cells, const Source& src, const QString& id,
                                             const QPoint& grabOffset) const
{
    Drop d;
    d.widget = true;
    if (folderOpen())
        return d;
    const auto& groups = Config::instance().groups();
    const QPoint cp = toContent(view);
    const QPoint anchor = cp - grabOffset;
    // Куда целимся — по середине виджета, а не по курсору: виджет держат за заголовок у левого края,
    // и курсор попадал в соседнюю группу, хотя сам виджет уже справа от неё
    const QPoint probe(anchor.x() + cellsPx(cells.width()) / 2, cp.y());
    const int step = Theme::Cell + Theme::CellGap;
    const QSize mn = minCells(id);
    Tile wt;
    wt.widget = id.isEmpty() ? QStringLiteral("?") : id;
    wt.size = TileSize::Large;

    auto groupOrigin = [&](int g) {
        const GroupGeo& geo = m_geo[g];
        int shiftX = 0;
        if (groups[g].loose && g < m_usedPx.size())
            shiftX = qMax(0, int((geo.body.width() - m_usedPx[g]) * (groups[g].alignH / 2.0)));
        return QPoint(geo.body.x() + shiftX, geo.body.y());
    };
    auto baseOf = [&](int g) {
        QList<Tile> base = groups[g].tiles();
        if (src.g == g && src.child < 0 && src.t >= 0 && src.t < base.size())
            base.removeAt(src.t);
        return base;
    };
    auto toPx = [&](const QPoint& origin, const QRect& c) {
        return QRect(origin.x() + c.x() * step, origin.y() + c.y() * step, cellsPx(c.width()), cellsPx(c.height()));
    };

    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
    {
        const GroupGeo& geo = m_geo[g];
        if (!geo.frame.adjusted(-Theme::GroupGapX / 2, -Theme::GroupGapY / 2, Theme::GroupGapX / 2, Theme::GroupGapY / 2).contains(probe))
            continue;
        const Group& gr = groups[g];
        const int W = packWidthOf(gr);
        if (gr.listMode || W < mn.width())
            return d; // в список и в слишком узкую группу виджет не встаёт
        wt.cells = QSize(qMin(cells.width(), W), cells.height());
        const QList<Tile> base = baseOf(g);
        int rows0 = 0;
        const QList<QRect> p0 = packTiles(base, W, rows0);
        const QPoint origin = groupOrigin(g);

        int bestIdx = -1, bestShift = 0;
        QRect bestPx;
        std::tuple<int, int, qint64, int> bestKey{INT_MAX, INT_MAX, LLONG_MAX, INT_MAX};
        for (int idx = 0; idx <= base.size(); ++idx)
        {
            QList<Tile> l = base;
            l.insert(idx, wt);
            int rows = 0;
            const QList<QRect> p = packTiles(l, W, rows);
            const QRect px = toPx(origin, p[idx]);
            int shifted = 0;
            for (int i = 0; i < base.size(); ++i)
                if (p[i < idx ? i : i + 1] != p0[i])
                    ++shifted;
            const QPoint dv = px.topLeft() - anchor;
            const std::tuple<int, int, qint64, int> key{px.contains(probe) ? 0 : 1, shifted > 0 ? 1 : 0,
                                                        qint64(dv.x()) * dv.x() + qint64(dv.y()) * dv.y(), shifted};
            if (key < bestKey)
            {
                bestKey = key;
                bestIdx = idx;
                bestShift = shifted;
                bestPx = px;
            }
        }
        d.kind = DropKind::Insert;
        d.g = g;
        // Индекс — в списке ДО того, как из него убрали саму плитку (так считает applyTileDrop)
        d.index = (src.g == g && src.child < 0 && bestIdx >= src.t) ? bestIdx + 1 : bestIdx;
        d.shifted = bestShift;
        d.indicator = bestPx;
        d.hint = gr.loose ? TXT("К плиткам")
                 : gr.title().trimmed().isEmpty() ? TXT("В группу")
                                                  : TXT("В группу «%1»").arg(gr.title().trimmed());
        return d;
    }

    // Пустое место колонки: в блок свободных ярлыков этой колонки (в конец — без сдвигов) или в новый
    d.kind = DropKind::NewGroup;
    d.column = columnAt(probe.x());
    const int saved = savedColumnFor(d.column);
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
    {
        if (!groups[g].loose || groups[g].column != saved)
            continue;
        const int W = packWidthOf(groups[g]);
        if (W < mn.width())
            return {};
        wt.cells = QSize(qMin(cells.width(), W), cells.height());
        QList<Tile> l = baseOf(g);
        l.append(wt);
        int rows = 0;
        const QList<QRect> p = packTiles(l, W, rows);
        d.indicator = toPx(groupOrigin(g), p.last());
        d.hint = TXT("К плиткам");
        return d;
    }
    if (mn.width() > Theme::GroupDefaultCells)
        return {};
    int x = leftEdge(), y = 0;
    if (d.column < m_columns.size())
    {
        x = m_columns[d.column].x;
        y = m_columns[d.column].bottom + Theme::GroupGapY;
    }
    else if (!m_columns.isEmpty())
        x = m_columns.last().x + m_columns.last().width + Theme::GroupGapX;
    const int h = cellsPx(cells.height());
    if (d.column >= m_columns.size())
    {
        // Новый столбец справа: встаёт на одну линию с плитками соседнего столбца — верх, центр или низ,
        // смотря что ближе к тому месту, где сейчас виджет (иначе он всегда уезжал в центр)
        int top = 1 << 30, bottom = 0;
        for (int k = 0; k < groups.size() && k < m_geo.size() && k < m_visualCol.size(); ++k)
            if (!groups[k].loose && qAbs(m_visualCol[k] - d.column) == 1)
                for (const QRect& r : m_geo[k].tiles)
                {
                    top = qMin(top, r.top());
                    bottom = qMax(bottom, r.bottom() + 1);
                }
        if (bottom > 0)
        {
            const int free = qMax(0, (bottom - top) - h);
            int best = 1 << 30;
            for (int a = 0; a <= 2; ++a)
            {
                const int ty = top + int(free * (a / 2.0));
                if (qAbs(ty - anchor.y()) < best)
                {
                    best = qAbs(ty - anchor.y());
                    d.alignV = a;
                    y = ty;
                }
            }
        }
        d.indicator = QRect(x, y, cellsPx(qMin(cells.width(), int(Theme::GroupDefaultCells))), h);
        d.hint = d.alignV == 0 ? TXT("Справа · сверху") : d.alignV == 2 ? TXT("Справа · снизу")
                 : d.alignV == 1 ? TXT("Справа · по центру") : TXT("Справа");
        return d;
    }
    d.indicator = QRect(x + Theme::GroupPad, y + 8, cellsPx(qMin(cells.width(), int(Theme::GroupDefaultCells))), h);
    d.hint = TXT("Под группами");
    return d;
}

void Workspace::paintWidgetCard(QPainter& p, const Tile& tile, const QRect& full)
{
    const QRect r = tile.isStack() ? full.adjusted(0, 0, 0, -StackPeek) : full;
    // Карточку рисует меню (во всю плитку), сам виджет стоит внутри, отступив на кромку для ресайза
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (tile.widget == dropTileId())
    {
        // Место, куда встанет перетаскиваемый виджет: пунктир цветом текста
        QColor fill = Theme::TextColor.color();
        fill.setAlpha(40);
        p.setPen(QPen(Theme::TextColor.color(), 1.5, Qt::DashLine));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(r).adjusted(0.75, 0.75, -0.75, -0.75), Theme::TileRadius + 2, Theme::TileRadius + 2);
        p.restore();
        return;
    }
    if (tile.isStack())
    {
        // Снизу выглядывает край карточки, которая лежит под этой
        p.save();
        p.setClipRect(QRect(full.left(), r.bottom() + 1, full.width(), StackPeek));
        Skin::current().paintWidgetTile(p, full.adjusted(12, 0, -12, 0));
        p.restore();
    }
    Skin::current().paintWidgetTile(p, r);
    Skin::paintGlassFace(p, r, std::max(Theme::TileRadius, 6));
    // Кромку под мышью и во время растягивания подсвечиваем: видно, что за неё можно тянуть
    const bool resizing = m_mode == Mode::WidgetResize && tile.widget == m_dragWidget;
    const bool hot = resizing
                     || (m_mode == Mode::Idle && m_hover.kind == Hit::WidgetCorner && isWidgetAt(m_hover.g, m_hover.t)
                         && Config::instance().groups()[m_hover.g].tiles()[m_hover.t].widget == tile.widget);
    if (hot)
    {
        QColor acc = Theme::TextColor.color();
        acc.setAlphaF(resizing ? 0.95f : 0.6f);
        p.setPen(QPen(acc, 2));
        p.setBrush(Qt::NoBrush);
        const qreal rad = std::max(Theme::TileRadius, 6);
        p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), rad, rad);
    }
    if (resizing)
    {
        // Размер в ячейках — над плиткой (внутри её закрывает сам виджет)
        QFont f = Skin::current().font(Skin::Font::Tile);
        f.setBold(true);
        p.setFont(f);
        const QString txt = QStringLiteral("%1 × %2").arg(tile.cells.width()).arg(tile.cells.height());
        const QFontMetrics fm(f);
        const QRect badge(r.right() - fm.horizontalAdvance(txt) - 16, r.top() - fm.height() - 10, fm.horizontalAdvance(txt) + 16, fm.height() + 6);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TextColor.color());
        p.drawRoundedRect(badge, badge.height() / 2.0, badge.height() / 2.0);
        p.setPen(Theme::onFill(Theme::TextColor.color()));
        p.drawText(badge, Qt::AlignCenter, txt);
    }
    if (!m_pvTarget.stackWith.isEmpty() && m_pv && tile.widget == m_pvTarget.stackWith)
    {
        // Виджет держат над серединой этого — ляжет в стопку к нему
        QColor fill = Theme::TextColor.color();
        p.setPen(QPen(fill, 2));
        fill.setAlpha(28);
        p.setBrush(fill);
        const qreal rad = std::max(Theme::TileRadius, 6);
        p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), rad, rad);
    }
    if (tile.isStack())
        paintStackDots(p, tile, full);
    if (!m_flip.id.isEmpty() && m_flip.id == tile.widget)
    {
        paintFlip(p, tile, full);
        p.restore();
        return;
    }
    const auto shot = m_shots.constFind(tile.widget);
    if (shot != m_shots.constEnd() && !shot->isNull())
        p.drawPixmap(r.topLeft() + QPoint(WidgetBand, WidgetBand), *shot);
    else if (!m_docked.value(tile.widget))
    {
        QFont f = Skin::current().font(Skin::Font::Tile);
        p.setFont(f);
        p.setPen(Theme::SubText.color());
        p.drawText(r.adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap, TXT("Виджет недоступен"));
    }
    p.restore();
}

void Workspace::resizeEvent(QResizeEvent*)
{
    relayout(); // адаптивная раскладка: плитки и колонки подстраиваются под новый размер
}

// ---------- геометрия ----------

QRect Workspace::titleRect(int g) const
{
    const QRect h = m_geo[g].header;
    return QRect(h.x() + Theme::GroupPad, h.y(), h.width() - 2 * Theme::GroupPad, h.height());
}

void Workspace::emitHoverInfo()
{
    const auto& groups = Config::instance().groups();
    if (m_hover.kind != Hit::Tile || m_hover.g < 0 || m_hover.g >= groups.size() || m_hover.t >= groups[m_hover.g].tiles().size())
    {
        emit hoverInfo({}, {}, {});
        return;
    }
    const Group& g = groups[m_hover.g];
    const Tile& t = g.tiles()[m_hover.t];
    if (t.isWidget())
    {
        emit hoverInfo({}, {}, {});
        return;
    }
    const QRect r = m_geo[m_hover.g].tiles.value(m_hover.t);
    const int step = Theme::Cell + Theme::CellGap;
    const QString size = QStringLiteral("%1×%2").arg((r.width() + Theme::CellGap) / step).arg((r.height() + Theme::CellGap) / step);
    // Где лежит: для папки — сколько в ней ярлыков, для остального — цель ярлыка или путь.
    QString location;
    if (t.isFolder)
        location = TXT("Папка · %1 шт.").arg(t.children.size());
    else if (Scenes::isScene(t.item)) // служебный адрес не показываем — вместо него программы
    {
        location = Scenes::summary(t.item);
    }
    else
        location = WinShell::locationOf(t.item);
    const bool studio = Skin::current().kind() == Skin::Studio; // «ГРУППА / 01 · 2×2» — только у «Студии»
    emit hoverInfo(Config::displayName(t.item.name),
                   !studio ? (g.loose ? QString() : g.title()) : g.loose ? QStringLiteral("%1 · %2").arg(m_hover.t + 1, 2, 10, QLatin1Char('0')).arg(size)
                           : QStringLiteral("%1 / %2 · %3").arg(g.title()).arg(m_hover.t + 1, 2, 10, QLatin1Char('0')).arg(size),
                   location);
}

QString Workspace::tabLabel(int g, int tab) const
{
    const QString& t = Config::instance().groups()[g].tabs[tab].title;
    return t.isEmpty() ? TXT("Без названия") : t;
}

// Вкладки в заголовке: «пилюли» подряд. Первая начинается чуть левее, чтобы её текст
// стоял на одной линии с заголовками обычных групп.
QRect Workspace::tabRect(int g, int tab) const
{
    const QFontMetrics fm(m_titleFont);
    const QRect tr = titleRect(g);
    int x = tr.x() - 8;
    // Вкладкам не хватает места до «+» — каждой не больше равной доли
    const int n = int(Config::instance().groups()[g].tabs.size());
    const int room = addRect(g).isEmpty() ? tr.width() + 8 : addRect(g).left() - x - 2;
    int total = 4 * (n - 1);
    for (int i = 0; i < n; ++i)
        total += fm.horizontalAdvance(tabLabel(g, i)) + 16;
    const int cap = total > room ? qMax(24, (room - 4 * (n - 1)) / n) : total;
    auto widthOf = [&](int i) { return qMin(cap, fm.horizontalAdvance(tabLabel(g, i)) + 16); };
    for (int i = 0; i < tab; ++i)
        x += widthOf(i) + 4;
    return QRect(x, tr.center().y() - 11, widthOf(tab), 22);
}

QString Workspace::tabText(int g, int tab) const
{
    const QString label = tabLabel(g, tab);
    if (Config::instance().groups()[g].tabs.size() < 2)
        return label;
    const QFontMetrics fm(m_titleFont);
    const int w = tabRect(g, tab).width();
    return fm.horizontalAdvance(label) + 16 > w ? fm.elidedText(label, Qt::ElideRight, w - 8) : label;
}

// Имя группы правят: под полем (оно полупрозрачное) старые названия не рисуются
bool Workspace::titleCovered(int g, int tab) const
{
    return m_titleEdit && m_titleEditG == g
           && (tab == Config::instance().groups()[g].activeTab || m_titleEdit->geometry().intersects(toView(tabRect(g, tab))));
}

QRect Workspace::addRect(int g) const
{
    const auto& groups = Config::instance().groups();
    if (g < 0 || g >= m_geo.size() || g >= groups.size() || groups[g].loose)
        return {};
    // Крестик встаёт правым краем на край плиток, по середине строки названия
    const int cy = Skin::current().titleCenterY(m_geo[g].header);
    return QRect(m_geo[g].body.right() + 1 - 18, cy - AddSize / 2, AddSize, AddSize);
}

void Workspace::paintAdd(QPainter& p, int g)
{
    const QRect r = addRect(g);
    if (r.isEmpty())
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = Theme::TextColor.color();
    QColor plate = text;
    if (m_numbers && m_number.value(g) > 0)
    {
        // Зажат Alt: номер на месте «+» — название не сдвигается
        plate.setAlphaF(0.14f);
        p.setPen(Qt::NoPen);
        p.setBrush(plate);
        p.drawRoundedRect(QRectF(r).adjusted(2, 2, -2, -2), 4, 4);
        QFont f = Skin::current().font(Skin::Font::Meta);
        f.setPixelSize(12);
        f.setWeight(QFont::Bold);
        p.setFont(f);
        p.setPen(text);
        p.drawText(r, Qt::AlignCenter, QString::number(m_number[g]));
        p.restore();
        return;
    }
    const qreal hot = m_addFade.at(g);
    if (hot > 0)
    {
        plate.setAlphaF(float(0.09 * hot));
        p.setPen(Qt::NoPen);
        p.setBrush(plate);
        p.drawRoundedRect(QRectF(r), 5, 5);
    }
    const QPointF c = QRectF(r).center();
    p.setPen(QPen(Skin::mix(Theme::metaText(), text, hot), 1.4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c - QPointF(5, 0), c + QPointF(5, 0));
    p.drawLine(c - QPointF(0, 5), c + QPointF(0, 5));
    p.restore();
}

void Workspace::syncAddButtons()
{
    const auto& groups = Config::instance().groups();
    const int n = int(qMin(groups.size(), m_geo.size()));
    while (m_addButtons.size() < n)
    {
        const int g = int(m_addButtons.size());
        auto* b = new SilentButton(this);
        // В очередь: выбор программ — модальное окно, изнутри вызова доступности его не открывают
        connect(b, &QAbstractButton::clicked, this, [this, g] { pickAppsFor(g); }, Qt::QueuedConnection);
        m_addButtons.append(b);
    }
    for (int g = 0; g < m_addButtons.size(); ++g)
    {
        QAbstractButton* b = m_addButtons[g];
        const QRect r = g < n ? addViewRect(g) : QRect();
        if (g >= n || groups[g].loose)
        {
            b->hide();
            continue;
        }
        b->setGeometry(r);
        b->setAccessibleName(TXT("Добавить программы в группу «%1»").arg(groups[g].title()));
        b->show();
    }
}

void Workspace::showNumbers(bool on)
{
    if (on == m_numbers)
        return;
    m_numbers = on;
    update();
}

QString Workspace::fitKey() const
{
    Config& c = Config::instance();
    return c.layouts().value(c.activeLayout()).name + QLatin1Char('\n') + QString::number(m_reserve);
}

void Workspace::checkFit()
{
    const QList<int> fitFor{window()->width(), window()->height(), Theme::Adaptive, Settings::get().cell, Settings::get().skin};
    if (fitFor == m_fitFor)
        return;
    m_fitFor = fitFor;
    m_fits.clear();
}

bool Workspace::placeAbove(const QRect& full, int rowH)
{
    const auto put = [this](const QRect& r) {
        setGeometry(r);
        relayout();   // скрытому виджету событие размера придёт только при показе
    };
    const auto fits = [this, &put](const QRect& r) {
        put(r);
        return m_content.height() <= r.height();
    };
    m_reserve = rowH;
    checkFit();
    const QRect less = full.adjusted(0, 0, 0, -rowH);
    // Уже решали для этого размера окна: ряд остаётся на месте (или нет), плитки не пересчитываются
    if (const auto held = m_fits.constFind(fitKey()); held != m_fits.cend() && less.height() >= RecentMinArea)
    {
        const bool row = held->row;
        put(row ? less : full);
        return row;
    }
    m_probing = true;
    bool row = false;
    QRect area = full;
    if (less.height() >= RecentMinArea)
    {
        if (fits(less))
        {
            row = true;
            area = less;
        }
        else if (less.height() >= RecentTallArea && !fits(full))
        {
            row = true;
            area = less;
        }
    }
    m_probing = false;
    put(area);
    if (const auto held = m_fits.find(fitKey()); held != m_fits.end())
        held->row = row;
    return row;
}

void Workspace::placeFull(const QRect& full)
{
    m_reserve = 0;
    setGeometry(full);
}

// Цель нажатия вкладки — во всю высоту заголовка (находка 2): рисуется по tabRect, а попадание ловится шире
QRect Workspace::tabHitRect(int g, int tab) const
{
    const QRect r = tabRect(g, tab);
    const QRect h = m_geo[g].header;
    return QRect(r.x() - 2, h.y(), r.width() + 4, qMax(h.height(), int(Theme::Scale::HitMin)));
}

QRect Workspace::gripRect(int g) const
{
    // В группе с виджетом ручки ширины нет: ширину задаёт сам виджет (тянут за его кромку), а линия мешала тянуть вбок
    const auto& groups = Config::instance().groups();
    if (g < groups.size())
        for (const Tab& tab : groups[g].tabs)
            for (const Tile& t : tab.tiles)
                if (t.isWidget())
                    return {};
    const QRect f = m_geo[g].frame;
    const int hdr = m_geo[g].header.height();
    // 16 px на захват; внутрь группы — не дальше её поля, чтобы не накрыть крайнюю плитку
    const int in = std::clamp(padOf(groups.value(g)) - 3, 4, 7);
    return QRect(f.right() - in, f.top() + hdr, 16, f.height() - hdr);
}

int Workspace::columnAt(int contentX) const
{
    for (int c = 0; c < m_columns.size(); ++c)
        if (contentX < m_columns[c].x + m_columns[c].width + Theme::GroupGapX / 2)
            return c;
    return int(m_columns.size()); // правее всех — новая колонка
}

Workspace::HitInfo Workspace::hitTest(const QPoint& view) const
{
    if (folderOpen())
    {
        const QRect panel = folderPanelRect();
        if (!panel.contains(view))
            return {};
        for (int i = 0; i < openFolder().children.size(); ++i)
            if (folderItemRect(i).contains(view))
                return {Hit::FolderItem, m_folderG, i};
        if (view.y() < panel.top() + 40)
            return {Hit::FolderTitle, m_folderG, m_folderT};
        return {Hit::FolderPanel, m_folderG, m_folderT};
    }

    const QPoint cp = toContent(view);
    const auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size(); ++g)
    {
        const GroupGeo& geo = m_geo[g];
        if (gripRect(g).contains(cp))
            return {Hit::Grip, g, -1};
        if (addRect(g).contains(cp))   // у «Студии» чуть выступает за рамку группы
            return {Hit::Add, g, -1};
        if (!geo.frame.contains(cp))
            continue;
        for (int t = 0; t < geo.tiles.size(); ++t)
            if (geo.tiles[t].contains(cp))
            {
                // Уголок плитки-виджета — изменить размер (если виджет отдал событие нам)
                if (isWidgetAt(g, t))
                    if (const int e = widgetEdges(geo.tiles[t], cp))
                        return {Hit::WidgetCorner, g, t, e};
                if (isWidgetAt(g, t))
                    if (const int dot = stackDotAt(groups[g].tiles()[t], geo.tiles[t], cp); dot >= 0)
                        return {Hit::StackDot, g, t, dot};
                return {Hit::Tile, g, t};
            }
        if (groups[g].tabs.size() > 1)
            for (int i = 0; i < groups[g].tabs.size(); ++i)
                if (tabHitRect(g, i).contains(cp))
                    return {Hit::Tab, g, i};
        if (geo.header.contains(cp))
            return {Hit::Header, g, -1};
        return {Hit::Group, g, -1};
    }
    return {};
}

// ---------- папка ----------

bool Workspace::folderOpen() const
{
    return m_folderG >= 0;
}

const Tile& Workspace::openFolder() const
{
    return Config::instance().groups()[m_folderG].tiles()[m_folderT];
}

bool Workspace::closeFolder()
{
    if (!folderOpen())
        return false;
    m_folderG = m_folderT = m_folderFocus = -1;
    m_hover = {};
    startAnimation();
    placeDocked();
    update();
    return true;
}

int Workspace::folderColumns() const
{
    return std::clamp(int(openFolder().children.size()), 1, 5);
}

QRect Workspace::folderPanelRect() const
{
    const int n = int(openFolder().children.size());
    const int cols = folderColumns();
    const int rows = (n + cols - 1) / cols;
    const int pad = 14;
    const int w = cols * mediumPx() + (cols - 1) * Theme::CellGap + 2 * pad;
    const int h = 40 + rows * mediumPx() + (rows - 1) * Theme::CellGap + pad;

    const QRect tile = toView(m_geo[m_folderG].tiles[m_folderT]);
    QRect r(0, 0, w, h);
    r.moveLeft(tile.center().x() - w / 2);
    r.moveTop(tile.bottom() + 8);
    if (r.bottom() > height() - 4)
        r.moveBottom(tile.top() - 8);
    r.moveLeft(std::clamp(r.left(), 4, qMax(4, width() - w - 4)));
    r.moveTop(std::clamp(r.top(), 4, qMax(4, height() - h - 4)));
    return r;
}

QRect Workspace::folderItemRect(int i) const
{
    const QRect panel = folderPanelRect();
    const int cols = folderColumns();
    return QRect(panel.x() + 14 + (i % cols) * (mediumPx() + Theme::CellGap),
                 panel.y() + 40 + (i / cols) * (mediumPx() + Theme::CellGap), mediumPx(), mediumPx());
}

// ---------- рисование ----------

QList<QRect> Workspace::sceneCells(int count, const QRect& r)
{
    if (count <= 0)
        return {};
    if (count == 1)
        return {r};
    const int gap = qMax(1, r.width() / 12), cell = (r.width() - gap) / 2;
    const int shown = qMin(count, 4), rows = shown > 2 ? 2 : 1;
    const int top = r.y() + (r.height() - rows * cell - (rows - 1) * gap) / 2;
    QList<QRect> out;
    for (int i = 0; i < shown; ++i)
    {
        const bool alone = shown == 3 && i == 2; // третий — по центру нижнего ряда
        const int x = alone ? r.x() + (r.width() - cell) / 2 : r.x() + (i % 2) * (cell + gap);
        out << QRect(x, top + (i / 2) * (cell + gap), cell, cell);
    }
    return out;
}

void Workspace::paintIcon(QPainter& p, const Item& item, const QRect& r, qreal zoom, qreal grow, int film)
{
    if (Scenes::isScene(item)) // значков столько, сколько программ (не больше четырёх), без пустых квадратов
    {
        const QList<Item> programs = Scenes::members(item);
        const QList<QRect> cells = sceneCells(int(programs.size()), r);
        for (int i = 0; i < cells.size(); ++i)
            paintIcon(p, programs[i], cells[i], zoom, grow, film);
        return;
    }
    if (film && r.width() == r.height() && IconCache::s_persistExact)
    {
        const int add = qMax(1, qRound(r.width() * grow));
        const qreal k = add * zoom;
        const QRectF to = QRectF(r).adjusted(-k, -k, k, k);
        const bool here = p.device() == this;
        const QRect area = here ? p.transform().mapRect(to).toAlignedRect().adjusted(-1, -1, 1, 1) : QRect();
        const QPixmap shot = m_films.frame(OwnIcons::fileFor(item), qRound(r.width() * devicePixelRatioF()), Settings::get().iconFilmMenu, film == 2, area, !here);
        if (!shot.isNull())
        {
            p.save();
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawPixmap(to, shot, QRectF(shot.rect()));
            p.restore();
            return;
        }
    }
    const QPixmap pm = r.width() == r.height() ? m_icons->getFitted(item, r.width(), devicePixelRatioF())
                                                : m_icons->get(item, r.width(), devicePixelRatioF());
    if (pm.isNull())
        return;
    const qreal op = p.opacity();
    if (isMissing(item))
        p.setOpacity(op * 0.35);
    const auto back = qScopeGuard([&p, op] { p.setOpacity(op); });
    if (zoom > 0)
    {
        // Прибавка чётная: выросший значок стоит на целых точках и рисуется один к одному, без мыла
        const int add = qMax(1, qRound(r.width() * grow));
        const QRect full = r.adjusted(-add, -add, add, add);
        const QPixmap big = r.width() == r.height() ? m_icons->getGrown(item, r.width(), full.width(), devicePixelRatioF()) : QPixmap();
        if (zoom >= 1 && !big.isNull())
        {
            p.drawPixmap(full, big);
            return;
        }
        const QPixmap& from = big.isNull() ? pm : big;
        const qreal k = add * zoom;
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(QRectF(r).adjusted(-k, -k, k, k), from, QRectF(from.rect()));
        p.restore();
        return;
    }
    if (!IconCache::s_persistExact)   // окно тянут — иконка масштабируется, сглаживаем
    {
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(r, pm);
        p.restore();
        return;
    }
    p.drawPixmap(r, pm);
}

bool Workspace::labelVisible(const Group& g, const Tile& t)
{
    if (t.label >= 0)
        return t.label == 1;
    if (g.labels >= 0)
        return g.labels == 1;
    return Theme::ShowLabels;
}

void Workspace::paintTile(QPainter& p, const Tile& tile, const QRect& r, bool withBg, qreal hover, bool pressed,
                          bool showLabel, qreal zoom)
{
    const qreal radius = Theme::TileRadius;

    // Своё изображение: заполняет плитку целиком вместо фона и иконки.
    if (!tile.image.isEmpty())
    {
        const QPixmap img = tileImage(tile.image, r.size());
        if (!img.isNull())
        {
            p.save();
            p.setRenderHint(QPainter::Antialiasing);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(r), radius, radius);
            p.setClipPath(clip);
            p.drawPixmap(r, img);
            if (hover > 0)
                p.fillRect(r, QColor(255, 255, 255, int(28 * hover)));
            if (showLabel && r.height() > Theme::Cell && Theme::Cell >= Theme::LabelMinCell)
            {
                // Подпись поверх картинки — на затемнении снизу, чтобы читалась на любом фото.
                QLinearGradient shade(0, r.bottom() - r.height() * 0.45, 0, r.bottom());
                shade.setColorAt(0, QColor(0, 0, 0, 0));
                shade.setColorAt(1, QColor(0, 0, 0, 150));
                p.fillRect(r, shade);
                const QFont f = Skin::current().font(Skin::Font::Tile);
                const int lh = QFontMetrics(f).height();
                Skin::drawLabel(p, QRect(r.x() + 8, r.bottom() - 7 - 2 * lh, r.width() - 16, 2 * lh), Config::displayName(tile.item.name), f,
                                Qt::white, 2, Qt::AlignLeft | Qt::AlignBottom);
            }
            p.setClipping(false);
            p.setPen(QPen(QColor(255, 255, 255, 26), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
            p.restore();
            return;
        }
    }

    TilePaint t;
    t.showLabel = showLabel;
    t.tile = &tile;
    t.r = r;
    t.clean = withBg;
    t.hover = hover;
    t.pressed = pressed;
    const bool scene = !tile.isFolder && Scenes::isScene(tile.item);
    const Item face = tile.isFolder && !tile.children.isEmpty() ? tile.children.first()
                      : scene                                   ? Scenes::members(tile.item).value(0)
                                                                : tile.item;
    if (Skin::current().kind() == Skin::Bento) // цвет иконки нужен стилю Bento
        t.tint = m_icons->dominantColor(face);

    // Фон плитки из иконки: цвет её подложки или мягкое «размытое» пятно её цветов.
    bool darkLabel = false;
    if (Theme::TileFill > 0 && !scene)   // у сцены значков несколько — фон обычный
    {
        bool plateNeutral = false;
        const IconCache::Backdrop bd = m_icons->backdropNormalized(face, Theme::Light, r.width() > Theme::Cell * 3, &plateNeutral);
        if (bd.plate.isValid())
        {
            const qreal op = Theme::TileFillOpacity / 100.0;
            p.save();
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(r), radius, radius);
            p.setClipPath(clip);
            p.setOpacity(op);
            QColor avg = bd.plate; // цвет под подписью — по нему выбираем светлую или тёмную подпись
            if (Theme::TileFill == 2 && !bd.soft.isNull())
            {
                p.drawImage(r, bd.soft);
                if (bd.softBottom.isValid())
                    avg = bd.softBottom;
            }
            else
            {
                QLinearGradient g(r.topLeft(), r.bottomRight());
                g.setColorAt(0, bd.plate.lighter(108));
                g.setColorAt(1, bd.plate.darker(118));
                p.fillRect(r, g);
            }
            p.restore();
            if (plateNeutral)
            {
                // Чёрные и серые значки: подложка почти как окно — тонкая кромка 5 %, чтобы плитка не тонула
                p.save();
                p.setRenderHint(QPainter::Antialiasing);
                p.setPen(QPen(Theme::Light ? QColor(0, 0, 0, 13) : QColor(255, 255, 255, 13), 1));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
                p.restore();
            }
            // Светлая заливка (белая подложка, как у Asana) — подпись тёмная, чтобы читалась.
            const QColor panel = Theme::PanelBg.color();
            auto lin = [](int c) { const qreal v = c / 255.0; return v <= 0.04045 ? v / 12.92 : qPow((v + 0.055) / 1.055, 2.4); };
            auto lum = [&](const QColor& c) { return 0.2126 * lin(c.red()) + 0.7152 * lin(c.green()) + 0.0722 * lin(c.blue()); };
            const QColor eff = Skin::mix(panel, avg, op);
            // Какая подпись контрастнее на этом фоне — светлая или тёмная.
            const qreal L = lum(eff);
            const qreal contrastLight = (lum(Theme::TextColor.color()) + 0.05) / (L + 0.05);
            const qreal contrastDark = (L + 0.05) / (lum(QColor(26, 28, 34)) + 0.05);
            darkLabel = contrastDark > contrastLight;
        }
    }
    // Мелкие значки папки и сцены стоят тесно: больше 8 % им расти некуда
    const qreal grow = qMin(Settings::get().tileZoomSize, tile.isFolder || scene ? 8 : 100) / 200.0;
    const int film = hover > 0.5 ? 2 : 1;
    t.icon = [this, zoom, grow, film](QPainter& pp, const Item& it, const QRect& ir) { paintIcon(pp, it, ir, zoom, grow, film); };
    p.save();
    if (pressed)
    {
        p.translate(r.center());
        p.scale(1 / skinPressScale(), 1 / skinPressScale());
        p.translate(-r.center());
    }
    if (scene && r.height() > Theme::Cell) // от стиля — подложка и подсветка, внутри — схема экрана
    {
        const TilePaint full = t;
        t.showLabel = false;
        t.icon = [](QPainter&, const Item&, const QRect&) {};
        Skin::current().paintTile(p, t);
        const auto icon = [this](const Item& it, int px) {
            return px >= 20 ? m_icons->getFitted(it, px, devicePixelRatioF()) : m_icons->get(it, px, devicePixelRatioF());
        };
        if (!SceneTile::paint(p, tile.item, r, showLabel && Theme::Cell >= Theme::LabelMinCell, devicePixelRatioF(), icon))
            Skin::current().paintTile(p, full);
    }
    else if (darkLabel)
    {
        const Theme::Rgba saved = Theme::TextColor;
        Theme::TextColor = {26, 28, 34};
        Skin::current().paintTile(p, t);
        Theme::TextColor = saved;
    }
    else
        Skin::current().paintTile(p, t);
    p.restore();
    Skin::paintGlassFace(p, t.r, Theme::TileRadius);   // при «жидком стекле» плитка — тоже стекло
}

// Строка списка — тем же рисованием, что и «Все приложения»
void Workspace::paintRow(QPainter& p, const Tile& tile, const QRect& r, qreal hover, bool pressed)
{
    ListRowPaint row;
    row.r = r;
    Item shown = tile.isFolder && !tile.children.isEmpty() ? tile.children.first() : tile.item;
    shown.name = Config::displayName(tile.item.name);
    row.item = &shown;
    row.hover = hover;
    row.pressed = pressed;
    row.icon = [this](QPainter& pp, const Item& it, const QRect& ir) { paintIcon(pp, it, ir); };
    Skin::current().paintListRow(p, row);
}

// Своё изображение плитки: читаем сразу в нужном размере (большое фото не держим в памяти целиком)
// и обрезаем по центру под пропорции плитки.
QPixmap Workspace::tileImage(const QString& path, const QSize& size)
{
    const qreal dpr = devicePixelRatioF();
    const QSize px(qRound(size.width() * dpr), qRound(size.height() * dpr));
    const QString key = path + QLatin1Char('|') + QString::number(px.width()) + QLatin1Char('x') + QString::number(px.height());
    const auto it = m_images.constFind(key);
    if (it != m_images.constEnd())
        return *it;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize src = reader.size();
    QPixmap pm;
    if (src.isValid() && !src.isEmpty())
    {
        const qreal scale = qMax(qreal(px.width()) / src.width(), qreal(px.height()) / src.height());
        const QSize scaled(qMax(1, qCeil(src.width() * scale)), qMax(1, qCeil(src.height() * scale)));
        reader.setScaledSize(scaled);
        const QImage img = reader.read();
        if (!img.isNull())
        {
            pm = QPixmap::fromImage(img.copy((img.width() - px.width()) / 2, (img.height() - px.height()) / 2, px.width(), px.height()));
            pm.setDevicePixelRatio(dpr);
        }
    }
    if (m_images.size() > 64)
        m_images.clear();
    m_images.insert(key, pm);
    return pm;
}

QString Workspace::tilesLayer()
{
    auto& cfg = Config::instance();
    const auto& layers = cfg.layouts();
    const auto has = [&](int i) {
        if (i < 0 || i >= layers.size() || i == cfg.activeLayout())
            return false;
        for (const Group& g : layers[i].groups)
            for (const Tab& t : g.tabs)
                if (!t.tiles.isEmpty())   // пустые группы — это ещё не плитки
                    return true;
        return false;
    };
    int at = has(cfg.previousLayout()) ? cfg.previousLayout() : -1; // сперва тот, откуда пришли
    for (int i = 0; at < 0 && i < layers.size(); ++i)
        if (has(i))
            at = i;
    return at < 0 ? QString() : layers[at].name.isEmpty() ? QString::number(at + 1) : layers[at].name;
}

void Workspace::paintEvent(QPaintEvent* e)
{
    // Виджет могли перенести к нам во время отрисовки «в память» (Qt тогда выключает перерисовку у всей ветки)
    // и не включить обратно — карточка оставалась пустой. Здесь перерисовка у нас точно включена.
    for (const QPointer<QWidget>& dw : std::as_const(m_docked))
        if (dw && !dw->updatesEnabled())
            dw->setUpdatesEnabled(true);
    static bool first = true;
    if (first)
        WinShell::perfMark("ws_paint");
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto& groups = Config::instance().groups();
    // Окно тянут мышью: ячейка целая и прыгает на 1 px, а с ней на десятки px — дальние плитки. Дотягиваем
    // остаток дробным масштабом, тогда плитки растут непрерывно (точная раскладка — после отпускания).
    if (!IconCache::s_persistExact && m_cellExact > 0 && Theme::Cell > 0 && !groups.isEmpty())
        p.scale(m_cellExact / Theme::Cell, m_cellExact / Theme::Cell);

    QList<QRect> emptyRects;   // что занято подсказкой пустого меню
    if (groups.isEmpty())
    {
        // Пустое меню (например, после мастера «начать с пустого»): значок-пунктир (не кнопка), текст, две настоящие кнопки
        const QPoint mid = rect().center();
        QColor sub = Theme::metaText();
        const QRectF mark(mid.x() - 20, mid.y() - 112, 40, 40);
        QPen dash(sub, 1.2, Qt::CustomDashLine);
        dash.setDashPattern({3, 3});
        p.setPen(dash);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(mark.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        p.setPen(QPen(sub, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(mark.center().x() - 7, mark.center().y()), QPointF(mark.center().x() + 7, mark.center().y()));
        p.drawLine(QPointF(mark.center().x(), mark.center().y() - 7), QPointF(mark.center().x(), mark.center().y() + 7));
        QFont f = Skin::current().font(Skin::Font::GroupTitle);
        f.setPixelSize(16);
        p.setFont(f);
        p.setPen(Theme::TextColor.color());
        QRect drawn;
        const QString kept = tilesLayer(); // пустой слой при плитках на другом: сказать, что они не пропали
        const bool damaged = kept.isEmpty() && Config::instance().damaged();
        p.drawText(QRect(0, mid.y() - 58, width(), 24), Qt::AlignCenter,
                   damaged ? TXT("Файл меню повреждён") : kept.isEmpty() ? TXT("Здесь пока пусто") : TXT("Это новый слой"), &drawn);
        emptyRects << mark.toAlignedRect() << drawn;
        QFont tf = Skin::current().font(Skin::Font::Tile);
        tf.setPixelSize(13);
        p.setFont(tf);
        p.setPen(Theme::SubText.color());
        p.drawText(QRect(mid.x() - 290, mid.y() - 30, 580, 54), Qt::AlignCenter | Qt::TextWordWrap,
                   damaged ? TXT("Плитки можно вернуть из копии")
                   : kept.isEmpty() ? TXT("Перетащите программу или папку из Проводника — появится плитка.\n"
                                        "Правый клик по пустому месту — «Добавить». Начните печатать — поиск.")
                                  : TXT("Ваши плитки никуда не делись — они на слое «%1».\n"
                                        "Перетащите сюда программу из Проводника или выберите из списка.").arg(kept),
                   &drawn);
        emptyRects << drawn << emptyButtonRect() << emptyButtonRect2();
        auto button = [&](const QRect& b, const QString& label, bool primary, bool hot) {
            p.setPen(Qt::NoPen);
            QColor fill = primary ? Theme::controlFill() : Theme::ChipBg.color();
            if (hot)
                fill = primary ? fill.lighter(112) : Theme::TileHover.color();
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(b), 8, 8);
            p.setPen(primary ? Theme::onControl() : Theme::TextColor.color());
            p.drawText(b, Qt::AlignCenter, label);
        };
        QFont bf = Skin::current().font(Skin::Font::ListRow);
        bf.setWeight(QFont::DemiBold);
        p.setFont(bf);
        button(emptyButtonRect(), damaged ? TXT("Открыть копии") : TXT("Выбрать программы…"), true, m_emptyHot == 0);
        button(emptyButtonRect2(), TXT("Все программы"), false, m_emptyHot == 1);
        if (m_emptyFocus >= 0)
            Skin::current().paintFocus(p, m_emptyFocus == 0 ? emptyButtonRect() : emptyButtonRect2());
    }

    p.save();
    p.translate(-m_scrollX, -m_scrollY);
    const bool dragging = (m_mode == Mode::DragTile || m_mode == Mode::DragGroup || m_mode == Mode::TearOff);
    {
        QList<QRect> frames;
        for (const GroupGeo& geo : m_geo)
            frames.append(geo.frame);
        if (groups.isEmpty())
            for (const QRect& r : std::as_const(emptyRects))   // крестики не лезут под значок, текст и кнопки
                frames.append(r.translated(m_scrollX, m_scrollY));
        Skin::current().paintCanvas(p, QRect(m_scrollX, m_scrollY, width(), height()), QPoint(leftEdge(), Theme::GroupHeader),   // крестики — в узлах между плитками
                                    Theme::Cell + Theme::CellGap, frames);
    }

    // Что реально перерисовывается (в координатах содержимого) — остальное пропускаем
    const QRect visible = e->rect().translated(m_scrollX, m_scrollY).adjusted(-20, -20, 20, 20);
    const auto paintOne = [&](int g, int t) {
        if (g >= groups.size() || g >= m_geo.size() || t >= m_geo[g].tiles.size() || t >= groups[g].tiles().size())
            return;
        const Group& gr = groups[g];
        const QRect r = shownTile(g, t);
        if (!r.adjusted(-14, -14, 14, 14).intersects(visible))
            return;
        const bool isDragged = (!m_pv && (m_mode == Mode::DragTile || m_mode == Mode::TearOff) && m_dragSrc.child < 0
                                && m_dragSrc.g == g && m_dragSrc.t == t);
        const bool isGroupDragged = (m_mode == Mode::DragGroup && m_press.g == g);
        if (isDragged && m_gap.isValid())
            return;   // она в руке, место под неё уже раздвинуто
        p.setOpacity(isDragged || isGroupDragged ? 0.3 : 1.0);
        if (gr.tiles()[t].isWidget())
        {
            paintWidgetCard(p, gr.tiles()[t], r);
            p.setOpacity(1.0);
            if (g == m_focusG && t == m_focusT)
                Skin::current().paintFocus(p, r);
            return;
        }
        const bool hover = !dragging && !folderOpen() && m_hover.kind == Hit::Tile && m_hover.g == g && m_hover.t == t;
        const bool pressed = hover && m_mode == Mode::Pressed && m_press == m_hover;
        const bool target = (m_drop.kind == DropKind::IntoFolder && m_drop.g == g && m_drop.index == t);
        const qreal level = target ? 1.0 : m_fade.value(tileKey(g, t), 0.0);
        if (rowTile(gr, gr.tiles()[t]))
            paintRow(p, gr.tiles()[t], r, level, pressed);
        else
        {
            const qreal scale = tileScale(g, t);   // нажатие: сжимается только рисунок
            p.save();
            if (scale != 1.0)
            {
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.translate(QRectF(r).center());
                p.scale(scale, scale);
                p.translate(-QRectF(r).center());
            }
            paintTile(p, gr.tiles()[t], r, gr.clean, level, pressed, labelVisible(gr, gr.tiles()[t]), tileZoom(g, t));
            p.restore();
        }
        p.setOpacity(1.0);
        if (g == m_focusG && t == m_focusT)
            Skin::current().paintFocus(p, r); // выбор с клавиатуры
    };
    for (int g = 0; g < groups.size(); ++g)
    {
        if (g >= m_geo.size()) // раскладка ещё не пересчитана под новые группы (например, после фоновой синхронизации)
            break;
        const Group& gr = groups[g];
        const GroupGeo& geo = m_geo[g];
        if (!geo.frame.adjusted(-16, -16, 16, 16).intersects(visible))
            continue;
        const bool groupHover = (m_hover.g == g && !dragging && !folderOpen() && m_hover.kind != Hit::None
                                 && m_hover.kind != Hit::FolderItem);

        GroupPaint gp;
        gp.group = &gr;
        gp.reserveRight = AddSize;
        gp.tabText = [this, g](int i) { return titleCovered(g, i) ? QString() : tabText(g, i); };
        gp.frame = geo.frame;
        gp.header = geo.header;
        gp.body = geo.body;
        gp.hover = groupHover;
        gp.hoverTab = (m_hover.kind == Hit::Tab && m_hover.g == g) ? m_hover.t : -1;
        gp.tabLit = [this, g](int i) { return m_tabFade.at(tabKey(g, i)); };
        gp.tabRect = [this, g](int i) { return tabRect(g, i); };
        if (Skin::current().kind() == Skin::Bento)
        {
            // Цвета «острова» — два самых заметных цвета иконок группы.
            for (const Tile& t : gr.tiles())
            {
                if (t.isWidget())
                    continue;
                const QColor c = m_icons->dominantColor(t.isFolder && !t.children.isEmpty() ? t.children.first() : t.item);
                if (!c.isValid())
                    continue;
                if (!gp.auto1.isValid())
                    gp.auto1 = c;
                else if (!gp.auto2.isValid() && qAbs(c.hsvHue() - gp.auto1.hsvHue()) > 25)
                    gp.auto2 = c;
            }
        }
        if (!gr.loose)
        {
            Skin::current().paintGroup(p, gp);
            if (!gr.clean)
                Skin::paintGlassFace(p, Skin::current().groupCard(gp), Skin::current().groupCardRadius());
            paintAdd(p, g);
        }
        if ((m_hover.kind == Hit::Grip && m_hover.g == g) || (m_mode == Mode::Resize && m_press.g == g))
        {
            const QRect gr2 = gripRect(g);
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TextColor.color());
            p.drawRoundedRect(QRect(geo.frame.right() - 1, gr2.top() + 6, 3, gr2.height() - 12), 1, 1);
        }

        // Пустая группа или вкладка: что с ней делать
        if (geo.tiles.isEmpty() && !gr.loose && !dragging)
        {
            QFont f = Skin::current().font(Skin::Font::ListRow);
            f.setPixelSize(12);
            p.setFont(f);
            p.setPen(Theme::metaText());
            const QRect hint = geo.body.isValid() && geo.body.height() > 20 ? geo.body : geo.frame.adjusted(8, 30, -8, -8);
            p.drawText(hint, Qt::AlignCenter | Qt::TextWordWrap, TXT("Перетащите сюда программу или нажмите «+»"));
        }

        // Плитки
        for (int t = 0; t < geo.tiles.size(); ++t)
            if (tileKey(g, t) != m_landing)
                paintOne(g, t);
    }
    if (m_landing != ~0ull)   // только что брошенная едет поверх остальных
        paintOne(int(m_landing >> 32), int(m_landing & 0xffffffff));

    // Откреплённая плитка: пунктир на её месте — клик возвращает (находка 4). Гаснет за последние 160 мс отсчёта
    if (m_undo.valid)
    {
        const QRect gr = undoGhostRect().translated(m_scrollX, m_scrollY);
        if (!gr.isEmpty())
        {
            const qreal fade = std::min(1.0, undoLeft() * Workspace::UndoMs / 160.0);
            p.save();
            p.setOpacity(fade);
            p.setRenderHint(QPainter::Antialiasing);
            QPen dash(Theme::metaText(), 1, Qt::CustomDashLine);
            dash.setDashPattern({3, 3});
            p.setPen(dash);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(gr).adjusted(0.5, 0.5, -0.5, -0.5), Theme::TileRadius, Theme::TileRadius);
            // «Вернуть»: дуга со стрелкой
            const QPointF c = QRectF(gr).center();
            const QRectF arc(c.x() - 8, c.y() - 8, 16, 16);
            p.setPen(QPen(Theme::metaText(), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawArc(arc, 110 * 16, -260 * 16);
            const QPointF tip(c.x() + 8 * std::cos(qDegreesToRadians(110.0)), c.y() - 8 * std::sin(qDegreesToRadians(110.0)));
            p.drawLine(tip, tip + QPointF(5, 0));
            p.drawLine(tip, tip + QPointF(0, 5));
            p.restore();
        }
    }

    // Куда упадёт перетаскиваемое
    if (m_drop.kind != DropKind::None && m_drop.widget)
    {
        // Плитка-виджет: пунктирная рамка там, где он встанет
        p.save();
        QColor fill = Theme::TextColor.color();
        fill.setAlpha(36);
        p.setPen(QPen(Theme::TextColor.color(), 1.5, Qt::DashLine));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(m_drop.indicator).adjusted(0.75, 0.75, -0.75, -0.75), Theme::TileRadius + 2, Theme::TileRadius + 2);
        if (!m_drop.hint.isEmpty())
        {
            // Подпись «куда встанет» — плашкой над рамкой (внутри её закрывает сам виджет, который тащат)
            QFont f = m_tileFont;
            f.setBold(true);
            p.setFont(f);
            const QFontMetrics fm(f);
            const int bw = fm.horizontalAdvance(m_drop.hint) + 20, bh = fm.height() + 8;
            QRect badge(m_drop.indicator.left(), m_drop.indicator.top() - bh - 6, bw, bh);
            if (toView(badge).top() < 0)   // сверху не видно — под рамкой
                badge.moveTop(m_drop.indicator.bottom() + 6);
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TextColor.color());
            p.drawRoundedRect(badge, bh / 2.0, bh / 2.0);
            p.setPen(Theme::onFill(Theme::TextColor.color()));
            p.drawText(badge, Qt::AlignCenter, m_drop.hint);
        }
        p.restore();
    }
    else if (m_gap.isValid())
    {
        // Соседи расступились — сюда и встанет
        QColor fill = Theme::TextColor.color();
        fill.setAlpha(20);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(m_gap), Theme::TileRadius, Theme::TileRadius);
    }
    else if (m_drop.kind != DropKind::None)
    {
        switch (m_drop.kind)
        {
        case DropKind::Insert:
        case DropKind::MoveGroup:
        case DropKind::JoinRow:
            Skin::current().paintInsert(p, m_drop.indicator);
            break;
        case DropKind::IntoFolder:
            Skin::current().paintFolderTarget(p, m_drop.indicator);
            break;
        case DropKind::NewGroup:
            Skin::current().paintNewGroup(p, m_drop.indicator);
            break;
        default:
            break;
        }
    }
    p.restore();

    if (const QRect ng = m_newGroup ? newGroupRect() : QRect(); !ng.isEmpty())
    {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        QPen dash(m_newGroup == 2 ? Theme::controlText() : Theme::metaText(), 1, Qt::CustomDashLine);
        dash.setDashPattern({3, 3});
        p.setPen(dash);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(ng).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        p.setFont(font());
        p.setPen(m_newGroup == 2 ? Theme::controlText() : Theme::metaText());
        p.drawText(ng.adjusted(8, 0, -8, 0), Qt::AlignCenter, p.fontMetrics().elidedText(QStringLiteral("+ ") + TXT("Новая группа"), Qt::ElideRight, ng.width() - 16));
        p.restore();
    }

    // Полосы прокрутки
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::ScrollHandle.color());
    for (const int axis : {1, 2})
        if (const QRect r = barHandle(axis); !r.isEmpty())
            p.drawRoundedRect(r, r.width() < r.height() ? r.width() / 2.0 : r.height() / 2.0, r.width() < r.height() ? r.width() / 2.0 : r.height() / 2.0);

    // Полка «Убрать из меню»
    if (const QRect shelf = dropShelf(); !shelf.isEmpty())
    {
        const bool hot = onShelf(m_dragPos);
        p.save();
        p.setPen(QPen(hot ? Theme::controlText() : Theme::PanelBorder.color(), hot ? 1.5 : 1));
        p.setBrush(Theme::FolderBg.color());
        p.drawRoundedRect(QRectF(shelf).adjusted(0.75, 0.75, -0.75, -0.75), 8, 8);
        p.setFont(font());
        p.setPen(hot ? Theme::controlText() : Theme::metaText());
        p.drawText(shelf.adjusted(10, 0, -10, 0), Qt::AlignCenter, p.fontMetrics().elidedText(TXT("Убрать из меню"), Qt::ElideRight, shelf.width() - 20));
        p.restore();
    }

    // Плитка, которую тащим, — под курсором
    if (m_mode == Mode::DragTile)
    {
        p.setOpacity(0.85);
        const Tile dragged = m_pv ? m_pvTile : sourceTile(m_dragSrc);
        if (dragged.isWidget())
            paintWidgetCard(p, dragged, QRect(m_dragPos - m_dragOffset, m_dragSize));
        else if (viewOf(dragged) == ViewRow && m_dragSize.height() < mediumPx())
            paintRow(p, dragged, QRect(m_dragPos - m_dragOffset, m_dragSize), true, false);
        else
            paintTile(p, dragged, QRect(m_dragPos - m_dragOffset, m_dragSize), true, 1.0, false);
        p.setOpacity(1.0);
    }

    if (first)
    {
        first = false;
        WinShell::perfMark("ws_done");
    }
    // Открытая папка поверх всего
    if (folderOpen())
    {
        p.fillRect(rect(), Theme::Overlay.color());
        const QRect panel = folderPanelRect();
        p.setPen(QPen(Theme::PanelBorder.color(), 1));
        p.setBrush(Theme::FolderBg.color());
        p.drawRoundedRect(panel, 10, 10);
        const Tile& f = openFolder();
        p.setFont(m_titleFont);
        p.setPen(Theme::TextColor.color());
        p.drawText(QRect(panel.x() + 14, panel.y(), panel.width() - 28, 40), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(m_titleFont).elidedText(f.item.name, Qt::ElideRight, panel.width() - 28));
        for (int i = 0; i < f.children.size(); ++i)
        {
            const bool hover = m_hover.kind == Hit::FolderItem && m_hover.t == i;
            paintTile(p, Tile{f.children[i], TileSize::Medium, false}, folderItemRect(i), false, hover ? 1.0 : 0.0,
                      hover && m_mode == Mode::Pressed, true, zoomAt(tabKey(FolderKey, i)));
            if (i == m_folderFocus)
                Skin::current().paintFocus(p, folderItemRect(i));
        }
    }
}

// ---------- мышь ----------

void Workspace::pressEmptyButton(int i)
{
    if (i != 0)
        emit allAppsRequested();
    else if (Config::instance().damaged() && tilesLayer().isEmpty())
    {
        if (!WinShell::testRun(QStringLiteral("--settings --open data.restore")))
            WinShell::startSelf({QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("data.restore")});
        emit launched();
    }
    else
        pickAppsToNewGroup();
}

QRect Workspace::emptyButtonRect() const
{
    // Первичная кнопка «Выбрать приложения…» слева, вторичная «Все приложения» справа; вместе — по центру
    return QRect(rect().center().x() - 177, rect().center().y() + 50, 196, 34);
}

QRect Workspace::emptyButtonRect2() const
{
    return QRect(rect().center().x() + 27, rect().center().y() + 50, 150, 34);
}

QRect Workspace::newGroupRect() const
{
    if (m_geo.isEmpty() || folderOpen())
        return {};
    int right = 0, top = INT_MAX;
    for (const GroupGeo& g : m_geo)
    {
        right = qMax(right, toView(g.frame).right());
        top = qMin(top, g.frame.top());
    }
    const QSize s(qMin(200, fontMetrics().horizontalAdvance(QStringLiteral("+ ") + TXT("Новая группа")) + 32), 36);
    const QRect side(QPoint(right + 17, top), s);         // справа от последней колонки
    if (m_scrollY == 0 && side.right() < width() - 12)
        return side;
    int col = -1, low = INT_MAX;                          // места справа нет — под самой короткой колонкой
    for (int g = 0; g < m_geo.size(); ++g)
    {
        int bottom = 0;
        for (const GroupGeo& o : m_geo)
            if (o.frame.left() <= m_geo[g].frame.right() && o.frame.right() >= m_geo[g].frame.left())
                bottom = qMax(bottom, toView(o.frame).bottom());
        if (bottom < low)
            low = bottom, col = g;
    }
    const QRect under(QPoint(toView(m_geo[col].frame).left(), low + 15), s);
    return under.bottom() < height() - 8 && under.left() >= 0 && under.right() < width() - 12 ? under : QRect();
}

// Строка состояния под полкой — тоже полка: плитку естественно тянуть «до самого низа»
bool Workspace::onShelf(const QPoint& pos) const
{
    const QRect r = dropShelf();
    return !r.isEmpty() && r.adjusted(0, 0, 0, 34).contains(pos);
}

QRect Workspace::dropShelf() const
{
    if (m_mode != Mode::DragTile || m_widgetDrag || m_pv || m_dragSrc.child >= 0 || folderOpen())
        return {};
    const int w = qMin(width() - 24, fontMetrics().horizontalAdvance(TXT("Убрать из меню")) + 48);
    return QRect((width() - w) / 2, height() - 40, w, 34);
}

void Workspace::setNewGroupState(int state)
{
    if (state == m_newGroup)
        return;
    m_newGroup = state;
    update();
}

QRect Workspace::barHandle(int axis) const
{
    const int t = m_barDrag == axis || m_barHot == axis ? 6 : 4;
    if (axis == 1 && m_content.height() > height())
    {
        const int h = qMax(30, height() * height() / m_content.height());
        return QRect(width() - t, m_scrollY * (height() - h) / (m_content.height() - height()), t, h);
    }
    if (axis == 2 && m_content.width() > width())
    {
        const int w = qMax(30, width() * width() / m_content.width());
        return QRect(m_scrollX * (width() - w) / (m_content.width() - width()), height() - t, w, t);
    }
    return {};
}

int Workspace::barAt(const QPoint& pos) const
{
    if (const QRect r = barHandle(1); !r.isEmpty() && pos.x() >= width() - 8 && pos.y() >= r.top() && pos.y() <= r.bottom())
        return 1;
    if (const QRect r = barHandle(2); !r.isEmpty() && pos.y() >= height() - 8 && pos.x() >= r.left() && pos.x() <= r.right())
        return 2;
    return 0;
}

void Workspace::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint pos = e->position().toPoint();
    if (m_newGroup && newGroupRect().contains(pos))
    {
        setNewGroupState(0);
        pickAppsToNewGroup();
        return;
    }
    if (const int bar = folderOpen() ? 0 : barAt(pos))
    {
        m_barDrag = bar;
        m_barGrab = bar == 1 ? pos.y() - barHandle(1).top() : pos.x() - barHandle(2).left();
        update();
        return;
    }
    if (Config::instance().groups().isEmpty())
    {
        if (emptyButtonRect().contains(pos))
            return pressEmptyButton(0);
        if (emptyButtonRect2().contains(pos))
            return pressEmptyButton(1);
    }
    if (m_undo.valid && undoGhostRect().contains(pos))
    {
        undoRemove();   // пунктир на месте плитки — это и есть кнопка «вернуть»
        return;
    }
    const HitInfo h = hitTest(pos);

    if (folderOpen())
    {
        if (h.kind == Hit::FolderItem)
        {
            m_mode = Mode::Pressed;
            m_press = h;
            m_pressPos = pos;
            update();
        }
        else if (h.kind == Hit::None)
            closeFolder();
        return;
    }

    switch (h.kind)
    {
    case Hit::StackDot:
        showInStack(Config::instance().groups()[h.g].tiles()[h.t].stack.value(h.edges));
        break;
    case Hit::Grip:
        m_mode = Mode::Resize;
        m_press = h;
        m_frozenCell = Theme::Cell;
        m_frozenVisual = m_visualCol;
        m_frozenReflowed = m_reflowed;
        break;
    case Hit::WidgetCorner:
    {
        // Ресайз плитки-виджета уголком: ячейку держим, пока тянут
        const Tile& tile = Config::instance().groups()[h.g].tiles()[h.t];
        m_mode = Mode::WidgetResize;
        m_press = h;
        m_pressPos = pos;
        m_frozenCell = Theme::Cell;
        m_frozenVisual = m_visualCol;
        m_frozenReflowed = m_reflowed;
        beginWidgetDrag();
        m_dragWidget = tile.widget;
        m_resizeOrig = tile.cells;
        m_resizeGroupW = Config::instance().groups()[h.g].width;
        m_resizeSides = h.edges;
        m_resizeTile = toView(m_geo.value(h.g).tiles.value(h.t));
        break;
    }
    case Hit::Tile:
    case Hit::Header:
    case Hit::Tab:
    case Hit::Add:
        m_mode = Mode::Pressed;
        m_press = h;
        m_pressPos = pos;
        if (h.kind == Hit::Tile && !isWidgetAt(h.g, h.t))   // живые виджеты не жмём
            pressTile(tileKey(h.g, h.t));
        update();
        break;
    case Hit::Group:
        // Пустое место растянутого блока свободных ярлыков: потянули влево/вправо — плитки встают слева, по центру, справа
        if (looseHasSlack(h.g))
        {
            m_mode = Mode::AlignDrag;
            m_press = h;
            setCursor(Qt::SizeHorCursor);
        }
        break;
    default:
        break;
    }
}

bool Workspace::looseHasSlack(int g) const
{
    const auto& groups = Config::instance().groups();
    return g >= 0 && g < groups.size() && groups[g].loose && g < m_usedPx.size() && g < m_geo.size()
           && m_geo[g].body.width() - m_usedPx[g] >= Theme::Cell / 2;
}

void Workspace::mouseMoveEvent(QMouseEvent* e)
{
    // Кнопка уже отпущена, а отпускание до нас не дошло: дальше ничего не тащим, иначе плитка липнет к курсору
    if (m_mode != Mode::Idle && !(e->buttons() & Qt::LeftButton))
    {
        if (m_mode == Mode::Pressed)
        {
            if (m_press.kind == Hit::Tile)
                releaseTile(tileKey(m_press.g, m_press.t));
            m_mode = Mode::Idle;
            update();
        }
        else if (!cancelDrag())
        {
            m_frozenCell = 0;
            m_mode = Mode::Idle;
            setCursor(Qt::ArrowCursor);
            finish();
        }
        placeDocked();
    }
    if (m_barDrag)
    {
        const QPoint mp = e->position().toPoint();
        const QRect r = barHandle(m_barDrag);
        if (m_barDrag == 1 && height() > r.height())
            setScroll(m_scrollX, (mp.y() - m_barGrab) * (m_content.height() - height()) / (height() - r.height()));
        else if (m_barDrag == 2 && width() > r.width())
            setScroll((mp.x() - m_barGrab) * (m_content.width() - width()) / (width() - r.width()), m_scrollY);
        update();
        return;
    }
    if (const int hot = e->buttons() || folderOpen() ? 0 : barAt(e->position().toPoint()); hot != m_barHot)
    {
        m_barHot = hot;
        update();
    }
    if (Config::instance().groups().isEmpty())
    {
        const QPoint mp = e->position().toPoint();
        const int hot = emptyButtonRect().contains(mp) ? 0 : emptyButtonRect2().contains(mp) ? 1 : -1;
        if (hot != m_emptyHot)
        {
            m_emptyHot = hot;
            m_emptyHover = hot >= 0;
            setCursor(hot >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update(emptyButtonRect().united(emptyButtonRect2()).adjusted(-2, -2, 2, 2));
        }
    }
    if (m_undo.valid && m_mode == Mode::Idle && undoGhostRect().contains(e->position().toPoint()))
        setCursor(Qt::PointingHandCursor);
    const QPoint pos = e->position().toPoint();
    if (m_mode == Mode::TearOff)
    {
        // Виджет оторван: пока курсор за рабочей областью — окно меню ведёт его за курсором
        if (!insideMenu(pos))
        {
            emit widgetDragMoved(m_dragWidget, e->globalPosition().toPoint());
            return;
        }
        m_mode = Mode::DragTile; // вернули — снова обычная перестановка
        emit widgetTearOffCancelled(m_dragWidget);
    }
    switch (m_mode)
    {
    case Mode::WidgetResize:
    {
        const int step = Theme::Cell + Theme::CellGap;
        // Тянут за край: размер считаем от противоположного края, каким он был при нажатии.
        // Место плитки в группе задаёт раскладка, поэтому левый/верхний край меняют только размер.
        const QRect r = m_resizeTile;
        QSize want = m_resizeOrig;
        if (m_resizeSides & 4)
            want.setWidth((pos.x() - r.left() + Theme::CellGap + Theme::Cell / 2) / step);
        else if (m_resizeSides & 1)
            want.setWidth((r.right() - pos.x() + Theme::CellGap + Theme::Cell / 2) / step);
        if (m_resizeSides & 8)
            want.setHeight((pos.y() - r.top() + Theme::CellGap + Theme::Cell / 2) / step);
        else if (m_resizeSides & 2)
            want.setHeight((r.bottom() - pos.y() + Theme::CellGap + Theme::Cell / 2) / step);
        if (applyDockCells(m_dragWidget, want))
        {
            relayout();
            update();
        }
        return;
    }
    case Mode::TearOff:
        return;
    case Mode::Resize:
    {
        auto& gr = Config::instance().groups()[m_press.g];
        const QRect frame = m_geo[m_press.g].frame;
        const int cx = toContent(pos).x() - (frame.x() + padOf(gr));
        // Не уже самой широкой плитки-виджета группы (её наименьшей ширины)
        int minW = Theme::GroupMinCells;
        for (const Tab& tab : gr.tabs)
            for (const Tile& t : tab.tiles)
                if (t.isWidget())
                    minW = qMax(minW, minCells(t).width());
        const int cells = std::clamp((cx + Theme::CellGap + Theme::Cell / 2) / (Theme::Cell + Theme::CellGap),
                                     qMin(minW, int(Theme::GroupMaxCells)), int(Theme::GroupMaxCells));
        if (cells != gr.width)
        {
            gr.width = cells;
            gr.widthBeforeWidget = -1;
            relayout();
            update();
        }
        return;
    }
    case Mode::AlignDrag:
    {
        // Куда потянули внутри блока — в левую, среднюю или правую треть: там плитки и встанут
        auto& gr = Config::instance().groups()[m_press.g];
        const QRect body = m_geo[m_press.g].body;
        const qreal f = body.width() > 0 ? qreal(toContent(pos).x() - body.x()) / body.width() : 0.0;
        const int align = f < 1.0 / 3 ? 0 : f < 2.0 / 3 ? 1 : 2;
        if (align != gr.alignH)
        {
            gr.alignH = align;
            relayout();
            update();
        }
        return;
    }
    case Mode::Pressed:
    {
        if ((pos - m_pressPos).manhattanLength() < QApplication::startDragDistance())
            return;
        if (m_press.kind == Hit::Tile)
        {
            m_dragSrc = {m_press.g, m_press.t, -1};
            releaseTile(tileKey(m_press.g, m_press.t));   // в руке — обычного размера
            const QRect r = toView(m_geo[m_press.g].tiles[m_press.t]);
            m_dragOffset = m_pressPos - r.topLeft();
            m_dragSize = r.size();
            m_mode = Mode::DragTile;
            if (isWidgetAt(m_press.g, m_press.t))
            {
                beginWidgetDrag();
                m_dragWidget = Config::instance().groups()[m_press.g].tiles()[m_press.t].widget;
            }
        }
        else if (m_press.kind == Hit::FolderItem)
        {
            // Вытаскиваем элемент из папки: папку закрываем, элемент едет за курсором.
            const QRect r = folderItemRect(m_press.t);
            m_dragSrc = {m_folderG, m_folderT, m_press.t};
            m_dragOffset = m_pressPos - r.topLeft();
            m_dragSize = r.size();
            m_folderG = m_folderT = m_folderFocus = -1;
            m_mode = Mode::DragTile;
        }
        else if (m_press.kind == Hit::Header || m_press.kind == Hit::Tab)
            m_mode = Mode::DragGroup;
        else
            return;
        syncZoom();
        placeDocked(); // начали тащить — виджеты прячутся, рисуются снимки
        [[fallthrough]];
    }
    case Mode::DragTile:
    case Mode::DragGroup:
        if (m_mode == Mode::DragTile && m_widgetDrag && !insideMenu(pos))
        {
            // Вытащили за край рабочей области — отрыв. Config не меняется до отпускания.
            endBlockPreview(false, {});
            m_mode = Mode::TearOff;
            m_drop = {};
            emit widgetTearOff(m_dragWidget, e->globalPosition().toPoint(), m_dragOffset);
            update();
            return;
        }
        m_dragPos = pos;
        if (m_mode == Mode::DragGroup && layerDrop)
            layerDrop(e->globalPosition().toPoint(), true);
        if (m_mode == Mode::DragTile && m_widgetDrag)
        {
            // Виджет внутри меню переставляют — так же отдельным блоком, группы раздвигаются
            beginBlockPreview(m_dragWidget);
            updateBlockPreview(pos, m_pvTile.cells, m_dragOffset);
            m_drop = {};
        }
        else
            m_drop = onShelf(pos) ? Drop{} : (m_mode == Mode::DragTile) ? computeTileDrop(pos, m_dragSrc) : computeGroupDrop(pos, m_press.g);
        updateGap();
        if (m_mode == Mode::DragTile && !m_widgetDrag)
            watchTabHover(pos);
        setCursor(Qt::ClosedHandCursor);
        update();
        return;
    case Mode::Idle:
    {
        const HitInfo h = hitTest(pos);
        setNewGroupState(!Settings::get().newGroupHint || h.kind != Hit::None || folderOpen() || m_geo.isEmpty() ? 0 : newGroupRect().contains(pos) ? 2 : 1);
        if (!(h == m_hover))
        {
            // Перерисовываем только старую и новую группу (рамка/уголки/вкладки), плитки — анимацией по кусочкам
            QRegion dirty;
            for (int g : {m_hover.g, h.g})
                if (g >= 0 && g < m_geo.size())
                    dirty += toView(m_geo[g].frame).adjusted(-16, -16, 16, 16);
            m_hover = h;
            syncTabHover();
            startAnimation();
            emitHoverInfo();
            QToolTip::hideText();
            m_tipTimer.start();
            if (dirty.isEmpty())
                update();
            else
                update(dirty);
        }
        switch (h.kind)
        {
        case Hit::Grip: setCursor(Qt::SizeHorCursor); break;
        case Hit::Group: setCursor(looseHasSlack(h.g) ? Qt::SizeHorCursor : Qt::ArrowCursor); break;
        case Hit::WidgetCorner:
        {
            const int sides = h.edges;
            const bool hor = sides & 5, ver = sides & 10;
            if (hor && ver)
                setCursor((sides == (1 | 2) || sides == (4 | 8)) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
            else
                setCursor(hor ? Qt::SizeHorCursor : Qt::SizeVerCursor);
            break;
        }
        case Hit::Tile:
            setCursor(isWidgetAt(h.g, h.t) ? Qt::ArrowCursor : Qt::PointingHandCursor);
            break;
        case Hit::Tab:
        case Hit::Add:
        case Hit::StackDot:
        case Hit::FolderItem: setCursor(Qt::PointingHandCursor); break;
        default: setCursor(m_newGroup == 2 ? Qt::PointingHandCursor : Qt::ArrowCursor); break;
        }
        return;
    }
    }
}

void Workspace::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (std::exchange(m_barDrag, 0))
    {
        update();
        return;
    }
    const QPoint pos = e->position().toPoint();
    const Mode mode = m_mode;
    m_mode = Mode::Idle;
    setCursor(Qt::ArrowCursor);

    switch (mode)
    {
    case Mode::Resize:
        m_frozenCell = 0; // ширину выбрали — снова адаптивная ячейка
        finish();
        break;
    case Mode::WidgetResize:
    {
        m_frozenCell = 0;
        const QString id = m_dragWidget;
        const QSize orig = m_resizeOrig;
        endWidgetDrag();
        finish();
        const WidgetSpot sp = Config::instance().findWidget(id);
        if (sp.valid())
        {
            const QSize now = Config::instance().layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].cells;
            if (now != orig)
                emit dockResizeRequested(id, now);
        }
        break;
    }
    case Mode::TearOff:
    {
        const QString id = m_dragWidget;
        const QPoint global = e->globalPosition().toPoint();
        const QPoint offset = m_dragOffset;
        endWidgetDrag();
        m_drop = {};
        m_dragSrc = {};
        // Внутри окна меню, но не над рабочей областью (поиск, боковая панель) — отмена; вне меню — открепить на это место
        if ((tearOffToDesk && tearOffToDesk()) || QRect(window()->mapToGlobal(QPoint(0, 0)), window()->size()).contains(global))
        {
            emit widgetTearOffCancelled(id);
            update();
        }
        else
        {
            const WidgetSpot sp = Config::instance().findWidget(id);
            const bool here = sp.valid() && sp.layout == Config::instance().activeLayout();
            const QList<Group> before = Config::instance().groups();
            undockWidget(id, 3, global - offset, !(e->modifiers() & Qt::ControlModifier));   // стопка едет целиком, с Ctrl — один виджет
            if (const WidgetInfo* info = WidgetRegistry::find(id); here && info)
                setUndo(before, TXT("Виджет «%1» перенесён").arg(info->title()), -1, {});
        }
        break;
    }
    case Mode::AlignDrag:
        finish(); // выравнивание выбрали — сохраняем
        break;
    case Mode::Pressed:
    {
        if (m_press.kind == Hit::Tile)
            releaseTile(tileKey(m_press.g, m_press.t));
        const HitInfo h = hitTest(pos);
        if (h == m_press)
        {
            if (h.kind == Hit::Tile)
            {
                const Tile& tile = Config::instance().groups()[h.g].tiles()[h.t];
                if (tile.isWidget())
                {
                    // клик по пустому месту виджета — ничего не запускаем
                }
                else if (tile.isFolder)
                {
                    m_folderG = h.g;
                    m_folderT = h.t;
                    m_folderFocus = -1;
                    m_hover = {};
                    startAnimation();
                }
                else
                    launchItem(tile.item);
            }
            else if (h.kind == Hit::FolderItem)
                launchItem(openFolder().children[h.t]);
            else if (h.kind == Hit::Tab)
            {
                Config::instance().groups()[h.g].activeTab = h.t;
                finish();
            }
            else if (h.kind == Hit::Add)
            {
                m_hover = {};   // под окном выбора курсор уйдёт — подсветка не залипает
                m_addFade.clear();
                pickAppsFor(h.g);
            }
        }
        update();
        break;
    }
    case Mode::DragTile:
    {
        m_dragPos = pos;   // посадка — ровно с точки отпускания
        m_mode = Mode::DragTile; // полка видна только в этом режиме
        const bool shelved = onShelf(pos);
        m_mode = Mode::Idle;
        if (shelved)
        {
            const Source src = m_dragSrc;
            m_drop = {};
            m_dragSrc = {};
            endWidgetDrag();
            relayout();
            removeTile(src.g, src.t); // с подсказкой «Вернуть»
            break;
        }
        const Drop d = m_drop;
        m_drop = {};
        endWidgetDrag();
        if (m_pv)
        {
            const QList<Group> before = m_pvOrig;
            const Tile moved = m_pvTile;
            if (endBlockPreview(true, moved))
            {
                offerMoveUndo(before, moved);
                reveal([id = moved.widget](const Tile& t) { return t.widgetIds().contains(id); }); // размер держится — покажем, куда встал
            }
            m_dragSrc = {};
            break;
        }
        const Tile moving = sourceTile(m_dragSrc);
        QHash<QString, QList<QRect>> was = shownTiles();
        was[tileIdentity(moving)].prepend(QRect(m_dragPos - m_dragOffset, m_dragSize));
        applyTileDrop(d, {moving}, m_dragSrc);
        m_dragSrc = {};
        landTiles(was);
        break;
    }
    case Mode::DragGroup:
    {
        const Drop d = m_drop;
        m_drop = {};
        const int layer = layerDrop ? layerDrop(e->globalPosition().toPoint(), false) : -1;
        if (layer >= 0)
            moveGroupToLayer(m_press.g, layer);   // заголовок группы бросили на вкладку слоя
        else if (!insideMenu(pos) && overTaskbar())
            pinGroupToBar(m_press.g, true); // заголовок группы бросили на панель задач
        else
            applyGroupDrop(d, m_press.g);
        break;
    }
    case Mode::Idle:
        break;
    }
    if (mode == Mode::DragTile || mode == Mode::DragGroup)
    {
        // Плитки переехали: подсветка — под курсором, а не по старому номеру
        m_hover = rect().contains(pos) ? hitTest(pos) : HitInfo{};
        syncTabHover();
        startAnimation();
        emitHoverInfo();
        update();
    }
    placeDocked(); // перетаскивание кончилось или открылась папка — виджеты на место / в снимки
}

void Workspace::mouseDoubleClickEvent(QMouseEvent* e)
{
    const HitInfo h = hitTest(e->position().toPoint());
    if (h.kind == Hit::Tab)
    {
        QString name = Config::instance().groups()[h.g].tabs[h.t].title;
        if (askText(TXT("Вкладка"), TXT("Название вкладки:"), name))
        {
            Config::instance().groups()[h.g].tabs[h.t].title = name;
            finish();
        }
    }
    else if (h.kind == Hit::Header)
    {
        auto& gr = Config::instance().groups()[h.g];
        if (gr.tabs.size() == 1)
        {
            beginTitleEdit(h.g);
            return;
        }
        QString name = gr.title();
        if (askText(TXT("Группа"), TXT("Название группы:"), name))
        {
            Config::instance().groups()[h.g].title() = name;
            finish();
        }
    }
    else if (h.kind == Hit::FolderTitle)
    {
        QString name = openFolder().item.name;
        if (askText(TXT("Папка"), TXT("Название папки:"), name) && folderOpen())
        {
            Config::instance().groups()[m_folderG].tiles()[m_folderT].item.name = name;
            finish();
        }
    }
}

void Workspace::leaveEvent(QEvent*)
{
    m_barHot = 0;
    setNewGroupState(0);
    m_tipTimer.stop();
    if (m_mode == Mode::Idle)
    {
        m_hover = {};
        syncTabHover();
        startAnimation();
        emitHoverInfo(); // строка внизу не помнит плитку, с которой ушли
    }
}

void Workspace::repaintTab(int key)
{
    const int g = key >> 16;
    if (g >= 0 && g < m_geo.size())
        update(toView(m_geo[g].header).adjusted(-16, -8, 16, 8));
}

void Workspace::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    if (m_mode != Mode::Idle)
        return;
    m_hover = {};
    m_fade.clear();
    m_tabFade.clear();
    m_zoom.clear();
    m_addFade.clear();
}

void Workspace::wheelEvent(QWheelEvent* e)
{
    if (stackWheel(e))
        return;
    m_scrolledAt.start();
    const QPoint px = e->pixelDelta();
    const QPoint ang = e->angleDelta();
    int dy = !px.isNull() ? px.y() : ang.y() * (Theme::Cell + Theme::CellGap) / 60;
    int dx = !px.isNull() ? px.x() : ang.x() * (Theme::Cell + Theme::CellGap) / 60;
    // Если по вертикали прокручивать нечего (или зажат Shift) — колесо листает вбок.
    if (e->modifiers() & Qt::ShiftModifier || m_content.height() <= height())
    {
        dx += dy;
        dy = 0;
    }
    Glide x = m_glideX, y = m_glideY;
    x.push(-dx, qMax(0, m_content.width() - width()));    // быстрое вращение складывается, обратное — сразу
    y.push(-dy, qMax(0, m_content.height() - height()));
    if ((m_hover.kind == Hit::Tab || m_hover.kind == Hit::Add) && (x.target != m_glideX.target || y.target != m_glideY.target))
    {
        m_hover = {};   // вкладка уезжает из-под курсора — подсветка не залипает
        syncTabHover();
    }
    scrollAnimated(x.target, y.target);
    e->accept();
}

QString Workspace::tipFor(const HitInfo& h) const
{
    QString tip;
    if (h.kind == Hit::WidgetCorner)
        tip = TXT("Потяните, чтобы изменить размер");
    else if (h.kind == Hit::StackDot)
    {
        const WidgetInfo* info = WidgetRegistry::find(Config::instance().groups()[h.g].tiles()[h.t].stack.value(h.edges));
        tip = info ? info->title() : QString();
    }
    else if (h.kind == Hit::Tile && isWidgetAt(h.g, h.t))
    {
    }
    else if (h.kind == Hit::Tile)
    {
        const Tile& t = Config::instance().groups()[h.g].tiles()[h.t];
        if (!t.isFolder && isMissing(t.item))
            tip = TXT("Программа не найдена. Правый клик — указать, где она теперь");
        else if (t.isFolder)
        {
            QStringList names;
            for (const Item& c : t.children)
                names << Config::displayName(c.name);
            tip = Config::displayName(t.item.name) + QStringLiteral(": ") + names.join(QStringLiteral(", "));
        }
        else if (Scenes::isScene(t.item))
        {
            tip = t.item.name + QStringLiteral(": ") + Scenes::summary(t.item);
        }
        else
        {
            // Только то, чего не видно: полное имя, если подпись скрыта или обрезана. Имя и путь уже есть в нижней строке
            const Settings& s = Settings::get();
            const QRect r = m_geo[h.g].tiles[h.t];
            const QString name = Config::displayName(t.item.name);
            const bool label = labelVisible(Config::instance().groups()[h.g], t) && r.height() > Theme::Cell && Theme::Cell >= Theme::LabelMinCell;
            const bool fits = label && QFontMetrics(Skin::current().font(Skin::Font::Tile)).horizontalAdvance(name) <= r.width() - 20;
            const bool below = s.statusBar && s.statusTip;
            if (!fits && !below)
                tip = name;
        }
    }
    else if (h.kind == Hit::FolderItem)
    {
        const QString name = Config::displayName(openFolder().children[h.t].name);
        if (QFontMetrics(Skin::current().font(Skin::Font::Tile)).horizontalAdvance(name) > folderItemRect(h.t).width() - 20)
            tip = name;
    }
    else if (h.kind == Hit::Tab)
        tip = TXT("Клик — открыть вкладку, двойной клик — переименовать");
    else if (h.kind == Hit::Grip)
        tip = TXT("Потяните, чтобы изменить ширину группы");
    else if (h.kind == Hit::Group && looseHasSlack(h.g))
        tip = TXT("Потяните влево или вправо — плитки встанут слева, по центру или справа");
    else if (h.kind == Hit::Add)
        tip = TXT("Добавить программы в группу");
    else if (h.kind == Hit::Header)
    {
        tip = TXT("Двойной клик — переименовать, перетащите — переместить группу");
        // Номера в покое не видны — подсказываем, как до группы добраться с клавиатуры (находка 11)
        if (const int num = m_number.value(h.g); num > 0 && num <= 9)
            tip += QLatin1Char('\n') + TXT("Группа %1 · Alt+%1 — перейти").arg(num);
    }
    return tip;
}

bool Workspace::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        auto* he = static_cast<QHelpEvent*>(e);
        const QString tip = tipFor(hitTest(he->pos()));
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(he->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(e);
}

// ---------- перетаскивание: куда упадёт ----------

Tile Workspace::sourceTile(const Source& src) const
{
    const auto& groups = Config::instance().groups();
    if (src.g < 0 || src.g >= groups.size() || src.t < 0 || src.t >= groups[src.g].tiles().size())
        return {};
    const Tile& t = groups[src.g].tiles()[src.t];
    if (src.child >= 0)
        return src.child < t.children.size() ? Tile{t.children[src.child], TileSize::Medium, false} : Tile{};
    return t;
}

Workspace::Drop Workspace::computeTileDrop(const QPoint& view, const Source& src) const
{
    Drop d;
    const QPoint cp = toContent(view);
    const auto& groups = Config::instance().groups();
    const bool movingFolder = (src.g >= 0 && src.child < 0 && groups[src.g].tiles()[src.t].isFolder);

    for (int g = 0; g < groups.size(); ++g)
    {
        const GroupGeo& geo = m_geo[g];
        for (int t = 0; t < geo.tiles.size(); ++t)
        {
            const QRect r = geo.tiles[t];
            if (!r.contains(cp))
                continue;
            if (src.child < 0 && src.g == g && src.t == t)
                return {}; // над самой собой — ничего не делаем
            if (listLayout(groups[g]))
            {
                const bool above = cp.y() < r.center().y();
                d.kind = DropKind::Insert;
                d.g = g;
                d.index = above ? t : t + 1;
                d.indicator = QRect(r.left(), above ? r.top() - 3 : r.bottom() + 1, r.width(), 3);
                return d;
            }
            const QRect inner = r.adjusted(r.width() / 4, r.height() / 4, -r.width() / 4, -r.height() / 4);
            // На плитку-виджет «в папку» не бросают — только рядом; в группе-списке, показанной плитками, папки тоже не создаём
            if (inner.contains(cp) && !movingFolder && !groups[g].listMode && !groups[g].tiles()[t].isWidget())
            {
                d.kind = DropKind::IntoFolder;
                d.g = g;
                d.index = t;
                d.indicator = r;
                return d;
            }
            // Строка во всю ширину группы — вставка выше или ниже, иначе слева или справа
            const bool stacked = rowTile(groups[g], groups[g].tiles()[t]) && r.width() >= geo.body.width();
            const bool before = stacked ? cp.y() < r.center().y() : cp.x() < r.center().x();
            d.kind = DropKind::Insert;
            d.g = g;
            d.index = before ? t : t + 1;
            d.indicator = stacked ? QRect(r.left(), before ? r.top() - 3 : r.bottom() + 1, r.width(), 3)
                                  : QRect(before ? r.left() - 3 : r.right() + 1, r.top(), 3, r.height());
            return d;
        }
        if (geo.frame.adjusted(-4, -4, 4, 4).contains(cp))
        {
            d.kind = DropKind::Insert;
            d.g = g;
            d.index = int(groups[g].tiles().size());
            if (geo.tiles.isEmpty())
                d.indicator = QRect(geo.body.left(), geo.body.top(), 3, mediumPx());
            else
            {
                const QRect last = geo.tiles.last();
                const bool stacked = !groups[g].listMode && rowTile(groups[g], groups[g].tiles().last()) && last.width() >= geo.body.width();
                d.indicator = stacked ? QRect(last.left(), last.bottom() + 1, last.width(), 3)
                                      : QRect(last.right() + 1, last.top(), 3, last.height());
            }
            return d;
        }
    }

    // Пустое место — новая группа в этой колонке (или новая колонка справа).
    d.kind = DropKind::NewGroup;
    d.column = columnAt(cp.x());
    int x = 0, y = 0;
    if (d.column < m_columns.size())
    {
        x = m_columns[d.column].x;
        y = m_columns[d.column].bottom + Theme::GroupGapY;
    }
    else if (!m_columns.isEmpty())
        x = m_columns.last().x + m_columns.last().width + Theme::GroupGapX;
    // Свободный ярлык: на пустом месте ляжет сам, рядом с другими свободными ярлыками колонки
    d.indicator = QRect(x, y, mediumPx(), mediumPx());
    return d;
}

Workspace::Drop Workspace::computeGroupDrop(const QPoint& view, int srcGroup) const
{
    Drop d;
    d.kind = DropKind::MoveGroup;
    const QPoint cp = toContent(view);
    const auto& groups = Config::instance().groups();
    d.column = columnAt(cp.x());

    // Правая половина чужой группы — поставить перетаскиваемую справа от неё, в один ряд.
    for (int g = 0; g < groups.size(); ++g)
    {
        if (g == srcGroup)
            continue;
        const QRect f = m_geo[g].frame;
        if (f.adjusted(0, 0, Theme::GroupGapX, 0).contains(cp) && cp.x() > f.center().x())
        {
            d.kind = DropKind::JoinRow;
            d.g = g;
            d.indicator = QRect(f.right() + Theme::GroupGapX / 2 - 1, f.top(), 3, f.height());
            return d;
        }
    }

    if (d.column >= m_columns.size())
    {
        const int x = m_columns.isEmpty() ? leftEdge()
                                          : m_columns.last().x + m_columns.last().width + Theme::GroupGapX / 2;
        d.indicator = QRect(x - 1, 0, 3, qMax(m_content.height(), 100));
        return d;
    }

    const ColumnGeo& col = m_columns[d.column];
    int y = col.bottom + Theme::GroupGapY / 2;
    for (int g = 0; g < groups.size(); ++g)
    {
        // Вставка «над» — только перед началом ряда, ряды не разрываем.
        if (m_visualCol.value(g) != d.column || g == srcGroup || !m_rowStart.value(g, true))
            continue;
        if (cp.y() < m_geo[g].frame.center().y())
        {
            d.index = g;
            y = m_geo[g].frame.top() - Theme::GroupGapY / 2;
            break;
        }
    }
    d.indicator = QRect(col.x, y - 1, qMax(col.width, 60), 3);
    return d;
}

// ---------- перетаскивание: применить ----------

void Workspace::applyTileDrop(const Drop& d, QList<Tile> moving, const Source& src)
{
    auto& groups = Config::instance().groups();
    if (d.kind == DropKind::None || moving.isEmpty())
    {
        update();
        return;
    }

    int tg = d.g;
    int ti = d.index;
    const QList<Group> before = groups;   // для «Вернуть»: объединение в папку и пропавшая группа
    QString undoText;

    // 1. Убираем из старого места
    bool srcGroupMayBeEmpty = false;
    if (src.g >= 0)
    {
        if (src.child >= 0)
            groups[src.g].tiles()[src.t].children.removeAt(src.child);
        else
        {
            groups[src.g].tiles().removeAt(src.t);
            if (d.kind != DropKind::NewGroup && tg == src.g && ti > src.t)
                --ti; // плитка ушла раньше цели — индекс цели сдвинулся
            srcGroupMayBeEmpty = true;
        }
    }

    // 2. Кладём в новое
    switch (d.kind)
    {
    case DropKind::Insert:
        for (const Tile& m : moving)
            groups[tg].tiles().insert(std::clamp(ti++, 0, int(groups[tg].tiles().size())), m);
        break;
    case DropKind::IntoFolder:
    {
        Tile& target = groups[tg].tiles()[ti];
        undoText = TXT("«%1» теперь в папке").arg(Config::displayName(moving.first().item.name));
        if (!target.isFolder)
        {
            Tile folder;
            folder.isFolder = true;
            folder.item.name = TXT("Папка");
            folder.size = target.size;
            folder.children = {target.item};
            target = folder;
        }
        for (const Tile& m : moving)
        {
            if (m.isFolder)
                target.children += m.children;
            else
                target.children.append(m.item);
        }
        break;
    }
    case DropKind::NewGroup:
        // Пустое место — свободный ярлык (см. addLooseTiles)
        if (addLooseTiles(moving, savedColumnFor(d.column)) && d.alignV >= 0)
            groups.last().alignV = d.alignV;   // виджет встаёт по высоте туда, куда его бросили
        break;
    default:
        break;
    }

    // 3. Группа, из которой утащили последнюю плитку, исчезает (как в «Пуске» Windows 10).
    if (srcGroupMayBeEmpty && src.g < groups.size() && groups[src.g].tabs.size() == 1 && groups[src.g].tiles().isEmpty())
    {
        if (!groups[src.g].loose && undoText.isEmpty())
            undoText = TXT("Группа «%1» удалена").arg(groups[src.g].title().isEmpty() ? TXT("Без названия") : groups[src.g].title());
        detachRow(groups, src.g);
        groups.removeAt(src.g);
    }

    finish();
    if (!undoText.isEmpty())
        setUndo(before, undoText, -1, {});
    else if (src.g >= 0)
        offerMoveUndo(before, moving.first());
    if (src.g >= 0 && !moving.first().isFolder)
        reveal([path = moving.first().item.path](const Tile& t) { return t.item.path == path; });
}

void Workspace::offerMoveUndo(const QList<Group>& before, const Tile& moved)
{
    if (Config::stamp(before) == Config::stamp(Config::instance().groups()))
        return; // положили туда же
    const WidgetInfo* info = moved.isWidget() ? WidgetRegistry::find(moved.widget) : nullptr;
    setUndo(before, info ? TXT("Виджет «%1» перенесён").arg(info->title())
                         : TXT("«%1» — на новом месте").arg(Config::displayName(moved.item.name)), -1, {});
}

// Свободные ярлыки ложатся в блок свободных ярлыков этой колонки и сами выстраиваются рядом с остальными;
// нет блока — создаётся новый. Не сохраняет и не перерисовывает — это делает вызывающий (finish()).
bool Workspace::addLooseTiles(const QList<Tile>& tiles, int savedColumn)
{
    auto& groups = Config::instance().groups();
    for (Group& g : groups)
        if (g.loose && g.column == savedColumn
            && std::none_of(g.tiles().cbegin(), g.tiles().cend(), [](const Tile& t) { return t.isWidget(); }))   // блок виджета — только его
        {
            g.tiles() += tiles;
            return false;
        }
    Group ng;
    ng.loose = true;
    ng.clean = true;
    ng.column = savedColumn;
    ng.width = 0; // по размеру ярлыков
    ng.tiles() = tiles;
    groups.append(ng);
    return true;
}

// Под курсором наша панель задач: её окно узнаём по свойству с осью «Пуска»
static bool overTaskbar()
{
    POINT pt;
    if (!Settings::get().taskbarEnabled || !GetCursorPos(&pt))
        return false;
    const HWND h = GetAncestor(WindowFromPoint(pt), GA_ROOT);
    return h && GetPropW(h, TaskbarAxis::PropName) != nullptr;
}

bool Workspace::barPinned(int g) const
{
    const auto& groups = Config::instance().groups();
    return g >= 0 && g < groups.size() && !groups[g].id.isEmpty() && Settings::get().taskbarPins.contains(GroupStack::pinOf(groups[g].id), Qt::CaseInsensitive);
}

// Закрепить группу одной ячейкой в доке: id — в items.json, сама запись — в Settings::taskbarPins
void Workspace::pinGroupToBar(int g, bool pin)
{
    auto& groups = Config::instance().groups();
    if (g < 0 || g >= groups.size() || groups[g].loose)
    {
        update();
        return;
    }
    if (pin && groups[g].id.isEmpty())
        groups[g].id = QUuid::createUuid().toString(QUuid::Id128).left(12);
    const QString entry = GroupStack::pinOf(groups[g].id);
    {
        const QScopedValueRollback guard(m_noRecord, true);   // запись на панели лежит в настройках: одни плитки её не вернут
        finish();
    }
    {
        const FileLock lock;
        Settings& s = Settings::get();
        s.load();
        if (s.loadFailed)
            return;
        s.taskbarPins.removeIf([&entry](const QString& p) { return p.compare(entry, Qt::CaseInsensitive) == 0; });
        if (pin)
            s.taskbarPins.append(entry);
        s.save();
    }
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.TaskbarReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
}

void Workspace::applyGroupDrop(const Drop& d, int srcGroup)
{
    auto& groups = Config::instance().groups();
    if (srcGroup < 0 || srcGroup >= groups.size())
    {
        update();
        return;
    }
    if (d.kind == DropKind::JoinRow && d.g >= 0 && d.g < groups.size() && d.g != srcGroup)
    {
        detachRow(groups, srcGroup);
        Group g = groups.takeAt(srcGroup);
        const int target = d.g > srcGroup ? d.g - 1 : d.g;
        g.column = groups[target].column;
        g.joinPrev = true;
        groups.insert(target + 1, g);
        finish();
        return;
    }
    if (d.kind != DropKind::MoveGroup)
    {
        update();
        return;
    }
    const int savedCol = savedColumnFor(d.column);
    detachRow(groups, srcGroup);
    Group g = groups.takeAt(srcGroup);
    g.column = savedCol;
    g.joinPrev = false;
    int insertAt = int(groups.size());
    if (d.index >= 0)
        insertAt = d.index > srcGroup ? d.index - 1 : d.index;
    groups.insert(insertAt, g);
    finish();
}

// ---------- файлы из Проводника ----------

void Workspace::dragEnterEvent(QDragEnterEvent* e)
{
    if (!e->mimeData()->hasUrls() && !e->mimeData()->hasFormat(itemMime()))
        return;
    closeFolder();
    m_drop = computeTileDrop(e->position().toPoint(), {});
    e->setDropAction(Qt::CopyAction); e->accept(); // всегда копия: на «переместить» (Shift) Проводник удалил бы исходный файл
    update();
}

void Workspace::dragMoveEvent(QDragMoveEvent* e)
{
    m_drop = computeTileDrop(e->position().toPoint(), {});
    e->setDropAction(Qt::CopyAction); e->accept(); // всегда копия: на «переместить» (Shift) Проводник удалил бы исходный файл
    update();
}

void Workspace::dragLeaveEvent(QDragLeaveEvent*)
{
    m_drop = {};
    update();
}

void Workspace::dropEvent(QDropEvent* e)
{
    QList<Tile> tiles;
    if (e->mimeData()->hasFormat(itemMime()))
    {
        // Перетащили из «Всех приложений» / поиска
        const QJsonObject o = QJsonDocument::fromJson(e->mimeData()->data(itemMime())).object();
        tiles.append({Item{o["name"].toString(), o["path"].toString(), o["args"].toString(), o["icon"].toString()},
                      TileSize::Medium, false});
    }
    else
        for (const QUrl& url : e->mimeData()->urls())
        {
            if (url.isLocalFile() && QFileInfo::exists(url.toLocalFile()))
                tiles.append({Config::itemFromPath(url.toLocalFile()), TileSize::Medium, false});
            else if (url.scheme() == QStringLiteral("http") || url.scheme() == QStringLiteral("https"))
                tiles.append({Config::itemFromUrl(url.toString()), TileSize::Medium, false}); // ссылка из адресной строки браузера
        }

    Drop d = computeTileDrop(e->position().toPoint(), {});
    m_drop = {};
    applyTileDrop(d, tiles, {});
    e->setDropAction(Qt::CopyAction); e->accept(); // всегда копия: на «переместить» (Shift) Проводник удалил бы исходный файл
    window()->activateWindow();
}

// ---------- контекстные меню ----------

void Workspace::contextMenuEvent(QContextMenuEvent* e)
{
    if (m_mode != Mode::Idle)
        return;
    const HitInfo h = hitTest(e->pos());
    if (folderOpen())
    {
        if (h.kind == Hit::FolderItem)
            folderItemMenu(h.t, e->globalPos());
        return;
    }
    switch (h.kind)
    {
    case Hit::StackDot:
    case Hit::WidgetCorner:
        showWidgetMenu(Config::instance().groups()[h.g].tiles()[h.t].widget, e->globalPos());
        break;
    case Hit::Tile:
        if (isWidgetAt(h.g, h.t))
            showWidgetMenu(Config::instance().groups()[h.g].tiles()[h.t].widget, e->globalPos());
        else
            tileMenu(h.g, h.t, e->globalPos());
        break;
    case Hit::Tab:
        // ПКМ по вкладке сначала делает её активной — пункты меню относятся к ней.
        Config::instance().groups()[h.g].activeTab = h.t;
        finish();
        groupMenu(h.g, e->globalPos());
        break;
    case Hit::Header:
    case Hit::Grip:
    case Hit::Group:
    case Hit::Add:
        if (Config::instance().groups()[h.g].loose)
            looseMenu(h.g, e->globalPos());
        else
            groupMenu(h.g, e->globalPos());
        break;
    default: emptyMenu(e->pos(), e->globalPos()); break;
    }
}

bool Workspace::askLink(Item& out, const QString& current, const QString& currentName)
{
    // Адрес — из буфера, если там ссылка: обычно её только что скопировали из браузера
    QString url = current;
    if (url.isEmpty())
    {
        const QString clip = QGuiApplication::clipboard()->text().trimmed();
        if (Config::isWebLink(clip) && !clip.contains(QLatin1Char('\n')))
            url = clip;
    }
    QString name = currentName;
    BusyGuard busy(this);
    // Пока набранное не похоже на адрес, название не подставляем
    const auto suggest = [](const QString& u) { return Config::looksLikeAddress(u) ? Config::itemFromUrl(u).name : QString(); };
    if (!Ask::site(this, TXT("Ссылка на сайт"), url, name, suggest))
        return false;
    out = Config::itemFromUrl(url);
    if (!name.isEmpty())
        out.name = name;
    return true;
}

bool Workspace::askText(const QString& title, const QString& label, QString& value)
{
    BusyGuard busy(this);
    return Ask::text(this, title, label, value); // пустое название не сохраняем
}

QAction* Workspace::addCheck(QMenu& menu, const QString& text, bool checked)
{
    QAction* a = menu.addAction(text);
    a->setCheckable(true);
    a->setChecked(checked);
    return a;
}

void Workspace::setAllLabels(bool on)
{
    // Частные выборы групп и плиток сбрасываем, чтобы «у всех» действительно было у всех, — и запоминаем для «Вернуть»
    const QList<LabelOverride> was = Config::instance().resetLabelOverrides();
    Config::instance().save();
    const bool before = writeAllLabels(on);
    offerUndo(on ? TXT("Подписи включены во всех группах") : TXT("Подписи выключены во всех группах"), [this, was, before] {
        Config::instance().restoreLabelOverrides(was);
        Config::instance().save();
        writeAllLabels(before);
    });
}

bool Workspace::writeAllLabels(bool on)
{
    // Общая настройка — в свежем файле настроек (их могло поменять окно настроек)
    auto& s = Settings::get();
    bool was = false;
    {
        const FileLock lock;
        s.load();
        was = s.showLabels;
        s.showLabels = on;
        s.save();
    }
    s.apply();
    relayout();
    update();
    if (HANDLE ev = WinShell::testRun(QStringLiteral("SettingsReload")) ? nullptr   // самопроверка настоящее меню не будит
                                                                       : OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
    return was;
}

void Workspace::setViewMode(bool folders, int mode)
{
    auto& s = Settings::get();
    {
        const FileLock lock;
        s.load();
        (folders ? s.folderView : s.linkView) = mode;
        s.save();
    }
    s.apply();
    m_hover = {};
    m_tabFade.clear();
    m_zoom.clear();
    m_addFade.clear();
    relayout();
    update();
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
}

void Workspace::launchItem(const Item& item, bool admin)
{
    bool notFound = false;
    if (WinShell::launch(item, admin, &notFound))
        emit launched();   // не запустилось — меню остаётся
    else if (notFound)
        showNotFound(item.name);
}

void Workspace::deleteGroup(int g)
{
    auto& groups = Config::instance().groups();
    const QList<Group> before = groups;
    const QString title = groups[g].title().isEmpty() ? TXT("Без названия") : groups[g].title();
    detachRow(groups, g);
    groups.removeAt(g);
    finish();
    setUndo(before, TXT("Группа «%1» удалена").arg(title), -1, {});
}

void Workspace::deleteTab(int g)
{
    auto& groups = Config::instance().groups();
    const QList<Group> before = groups;
    const QString title = groups[g].title();
    const int tab = groups[g].activeTab;
    groups[g].tabs.removeAt(tab);
    groups[g].activeTab = qMax(0, tab - 1);
    finish();
    setUndo(before, TXT("Вкладка «%1» удалена").arg(title), -1, {});
}

void Workspace::showNotFound(const QString& name)
{
    showNotice(TXT("Не нашёл программу «%1»").arg(Config::displayName(name)));
}

bool Workspace::focusValid() const
{
    const auto& groups = Config::instance().groups();
    return m_focusG >= 0 && m_focusG < groups.size() && m_focusT >= 0 && m_focusT < groups[m_focusG].tiles().size();
}

bool Workspace::focusMenu()
{
    if (m_mode != Mode::Idle)
        return false;
    if (folderOpen())
    {
        if (m_folderFocus < 0 || m_folderFocus >= openFolder().children.size())
            return false;
        folderItemMenu(m_folderFocus, mapToGlobal(folderItemRect(m_folderFocus).center()));
        return true;
    }
    if (!focusValid() || m_focusG >= m_geo.size()) // плитка не выбрана — меню пустого места: группа, виджет, вид
    {
        emptyMenu(rect().center(), mapToGlobal(rect().center()));
        return true;
    }
    const Tile tile = Config::instance().groups()[m_focusG].tiles()[m_focusT];
    const QPoint at = mapToGlobal(tileViewRect(m_focusG, m_focusT).center());
    if (tile.isWidget())
        showWidgetMenu(tile.widget, at);
    else
        tileMenu(m_focusG, m_focusT, at);
    return true;
}

bool Workspace::focusRemove()
{
    if (m_mode != Mode::Idle)
        return false;
    if (folderOpen())
    {
        if (m_folderFocus < 0 || m_folderFocus >= openFolder().children.size())
            return false;
        removeFolderChild(m_folderFocus);
        m_folderFocus = -1;
        return true;
    }
    if (!focusValid() || isWidgetAt(m_focusG, m_focusT))
        return false;
    removeTile(m_focusG, m_focusT);
    return true;
}

bool Workspace::focusRename()
{
    if (m_mode != Mode::Idle)
        return false;
    if (folderOpen())
    {
        if (m_folderFocus < 0 || m_folderFocus >= openFolder().children.size())
            return false;
        renameFolderChild(m_folderFocus);
        return true;
    }
    if (!focusValid() || isWidgetAt(m_focusG, m_focusT))
        return false;
    renameTile(m_focusG, m_focusT);
    return true;
}

void Workspace::removeTile(int g, int t)
{
    const Tile tile = Config::instance().groups()[g].tiles()[t];
    if (tile.isFolder && !tile.children.isEmpty())
    {
        BusyGuard busy(this);
        if (!Ask::confirm(this, TXT("Удалить папку"),
                                  TXT("Открепить папку «%1» вместе с содержимым (%2)?").arg(tile.item.name).arg(tile.children.size()), TXT("Удалить"), Ask::Kind::Danger))
            return;
    }
    const QList<Group> before = Config::instance().groups();
    const QRect ghost = m_geo.value(g).tiles.value(t);
    Config::instance().groups()[g].tiles().removeAt(t);
    m_focusG = m_focusT = -1;   // следующий Delete не должен снести соседнюю плитку
    finish();
    setUndo(before, (Scenes::isScene(tile.item) ? TXT("«%1» удалена") : TXT("«%1» откреплена")).arg(Config::displayName(tile.item.name)), g, ghost);
}

void Workspace::renameTile(int g, int t)
{
    QString name = Config::instance().groups()[g].tiles()[t].item.name;
    if (!askText(TXT("Переименовать"), TXT("Название:"), name))
        return;
    Item& item = Config::instance().groups()[g].tiles()[t].item;
    const QScopedValueRollback guard(m_noRecord, Scenes::isScene(item));   // имя сцены записано и в делах: одни плитки его не вернут
    if (Scenes::isScene(item))
        Scenes::renamed(item.name, name);
    item.name = name;
    finish();
}

void Workspace::renameGroup(int g)
{
    QString name = Config::instance().groups()[g].title();
    if (!askText(TXT("Группа"), TXT("Название группы:"), name))
        return;
    Config::instance().groups()[g].title() = name;
    finish();
}

void Workspace::removeFolderChild(int child)
{
    const QList<Group> before = Config::instance().groups();
    Tile& folder = Config::instance().groups()[m_folderG].tiles()[m_folderT];
    const QString name = Config::displayName(folder.children[child].name);
    folder.children.removeAt(child);
    finish();
    setUndo(before, TXT("«%1» откреплена").arg(name), -1, {});
}

void Workspace::renameFolderChild(int child)
{
    const int g = m_folderG, t = m_folderT;
    QString name = openFolder().children[child].name;
    if (!askText(TXT("Переименовать"), TXT("Название:"), name))
        return;
    Config::instance().groups()[g].tiles()[t].children[child].name = name;
    finish();
}

void Workspace::pinItem(const Item& item, int g, int tab)
{
    const QList<Group> before = Config::instance().groups();
    auto& groups = Config::instance().groups();
    const Tile tile{item, TileSize::Medium, false};
    if (g == -3) // «Закрепить в меню» из поиска: первая настоящая группа
    {
        g = groups.isEmpty() ? -1 : -2;
        for (int i = 0; i < groups.size(); ++i)
            if (!groups[i].loose)
            {
                g = i;
                break;
            }
    }
    int lastColumn = -1;
    for (const Group& gr : groups)
        lastColumn = qMax(lastColumn, gr.column);
    const QString name = Config::displayName(item.name);
    QString where;
    if (g >= 0 && g < groups.size())
    {
        Group& gr = groups[g];
        const int i = tab >= 0 && tab < gr.tabs.size() ? tab : gr.activeTab;
        gr.tabs[i].tiles.append(tile);
        where = gr.tabs[i].title.isEmpty() ? TXT("Без названия") : gr.tabs[i].title;
    }
    else if (g == -2)
    {
        int column = lastColumn + 1;
        for (const Group& gr : groups)
            if (gr.loose && std::none_of(gr.tiles().cbegin(), gr.tiles().cend(), [](const Tile& t) { return t.isWidget(); }))
            {
                column = gr.column;
                break;
            }
        addLooseTiles({tile}, column);
    }
    else
    {
        Group ng;
        ng.title() = TXT("Новая группа");
        ng.column = lastColumn + 1;
        ng.tiles() = {tile};
        groups.append(ng);
        where = ng.title();
    }
    finish();
    setUndo(before, where.isEmpty() ? TXT("«%1» — отдельной плиткой").arg(name) : TXT("«%1» — в группе «%2»").arg(name, where), -1, {});
}

void Workspace::changeIcon(const Item& item, bool back)
{
    BusyGuard busy(this);
    const QStringList ids = OwnIcons::idsOf(item);
    if (back)
        OwnIcons::clear(ids);
    else
    {
        const QString f = OwnIcons::pick(this);
        if (f.isEmpty())
            return;
        QGuiApplication::setOverrideCursor(Qt::WaitCursor); // большая гифка разбирается около секунды
        const OwnIcons::Picture img = OwnIcons::read(f);
        QGuiApplication::restoreOverrideCursor();
        if (img.isNull() || !OwnIcons::set(ids, img))
        {
            Ask::tell(this, TXT("Новый значок"), TXT("Не получилось открыть эту картинку. Подойдёт PNG, JPG, ICO или GIF."));
            return;
        }
    }
    update();
    // Панель рисует те же значки — пусть возьмёт новый
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.TaskbarReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
}

void Workspace::tileMenu(int g, int t, const QPoint& globalPos)
{
    BusyGuard busy(this);
    const Tile tile = Config::instance().groups()[g].tiles()[t]; // копия: меню модальное, но на всякий случай

    QMenu menu(this);
    QAction *open = nullptr, *admin = nullptr, *where = nullptr, *ungroup = nullptr, *relocate = nullptr;
    RecentProjects::MenuEntries projects;
    const bool scene = !tile.isFolder && Scenes::isScene(tile.item);
    QAction *update_ = nullptr, *members_ = nullptr;
    if (scene)
    {
        open = menu.addAction(TXT("Открыть"));
        members_ = menu.addAction(TXT("Изменить состав…"));
        update_ = menu.addAction(TXT("Обновить по открытым окнам"));
    }
    else if (!tile.isFolder)
    {
        if (isMissing(tile.item))
        {
            relocate = menu.addAction(TXT("Указать, где теперь…"));
            menu.addSeparator();
        }
        projects = RecentProjects::addToMenu(menu, tile.item);
        open = menu.addAction(TXT("Открыть"));
        if (!Config::isWebLink(tile.item.path))
            admin = menu.addAction(TXT("Запуск от имени администратора"));
        if (!WinShell::fileLocation(tile.item).isEmpty())
            where = menu.addAction(TXT("Открыть расположение файла"));
    }
    else
        open = menu.addAction(TXT("Открыть папку"));
    menu.addSeparator();

    QMenu* sizeMenu = menu.addMenu(TXT("Размер"));
    sizeMenu->setEnabled(!rowTile(Config::instance().groups()[g], tile)); // у строки размера нет
    for (int s = 0; s < 4; ++s)
    {
        static const char* dims[] = {"1×1", "2×2", "4×2", "4×4"};
        QAction* a = sizeMenu->addAction(Lang::tr(QString::fromUtf8(kSizeNames[s])) + QStringLiteral("   ") + QString::fromUtf8(dims[s]));
        a->setCheckable(true);
        a->setChecked(int(tile.size) == s);
        a->setData(s);
    }
    // Вид всех папок или всех ссылок — та же общая настройка, что в окне настроек
    const bool folderKind = isFolderTile(tile);
    QList<QAction*> views;
    if (folderKind || isLinkTile(tile))
    {
        QMenu* viewMenu = menu.addMenu(folderKind ? TXT("Вид всех папок") : TXT("Вид всех ссылок"));
        const int now = folderKind ? Settings::get().folderView : Settings::get().linkView;
        const QStringList names{TXT("Как у группы"), TXT("Строкой"), TXT("Плиткой")};
        for (int k = 0; k < names.size(); ++k)
            views << addCheck(*viewMenu, names[k], now == k);
    }
    const bool labelNow = labelVisible(Config::instance().groups()[g], tile);
    QAction* labelAct = addCheck(menu, TXT("Подпись"), labelNow);
    // Значок — у программы: сменится и у других её плиток, и на панели
    const bool canIcon = !tile.isFolder && !scene;
    QAction* setIcon = canIcon ? menu.addAction(TXT("Сменить значок…")) : nullptr;
    QAction* clearIcon = canIcon && !OwnIcons::fileFor(tile.item).isEmpty() ? menu.addAction(TXT("Вернуть обычный значок")) : nullptr;
    QAction* setImage = menu.addAction(TXT("Своё изображение…"));
    QAction* clearImage = tile.image.isEmpty() ? nullptr : menu.addAction(TXT("Убрать своё изображение"));
    QAction* rename = menu.addAction(tile.isFolder ? TXT("Переименовать папку…") : TXT("Переименовать…"));
    // Группу с клавиатуры иначе не переименовать; у свободных ярлыков названия нет
    const Group& own = Config::instance().groups()[g];
    QAction* renameOwn = own.loose ? nullptr
                                   : menu.addAction(own.tabs.size() > 1 ? TXT("Переименовать вкладку…") : TXT("Переименовать группу…"));
    QAction* editLink = Config::isWebLink(tile.item.path) ? menu.addAction(TXT("Изменить адрес…")) : nullptr;
    if (tile.isFolder)
        ungroup = menu.addAction(TXT("Разгруппировать"));
    menu.addSeparator();
    QAction* remove = menu.addAction(tile.isFolder ? TXT("Удалить папку") : scene ? TXT("Удалить") : TXT("Открепить"));

    QAction* chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (RecentProjects::openChosen(projects, chosen))
    {
        emit launched();
        return;
    }
    if (const int view = int(views.indexOf(chosen)); view >= 0)
    {
        setViewMode(folderKind, view);
        return;
    }

    if (chosen == remove)
        return removeTile(g, t);
    if (chosen == rename)
        return renameTile(g, t);
    if (renameOwn && chosen == renameOwn)
        return renameGroup(g);

    auto& tiles = Config::instance().groups()[g].tiles();
    if (relocate && chosen == relocate)
    {
        const QString file = QFileDialog::getOpenFileName(this, TXT("Указать, где теперь…"), QStringLiteral("C:/Program Files"),
                                                          QStringLiteral("*.exe *.lnk"), nullptr, QFileDialog::DontResolveSymlinks);
        if (file.isEmpty())
            return;
        Item found = Config::itemFromPath(file);
        found.name = tile.item.name; // название и вид плитки остаются
        tiles[t].item = found;
        finish();
        checkMissing();
        return;
    }
    if (chosen == open)
    {
        if (tile.isFolder)
        {
            m_folderG = g;
            m_folderT = t;
            m_folderFocus = -1;
            placeDocked();
            update();
        }
        else
            launchItem(tile.item);
        return;
    }
    if (chosen == admin)
    {
        launchItem(tile.item, true);
        return;
    }
    if (chosen == where)
    {
        WinShell::showInFolder(WinShell::fileLocation(tile.item));
        emit launched();
        return;
    }
    if (members_ && chosen == members_)
    {
        Item now;
        if (!pickScene(tile.item, now))
            return;
        Scenes::moveRun(tile.item.args, now.args);
        tiles[t].item = now;
    }
    else if (chosen == update_)
    {
        QString name = tile.item.name;
        QList<Scenes::Entry> entries;
        if (!Scenes::askScene(this, name, Scenes::fromArgs(tile.item.args), entries))
            return;
        const QString oldArgs = tile.item.args, oldName = tile.item.name;
        Scenes::renamed(oldName, name);
        tiles[t].item = Scenes::makeItem(name, entries);
        Scenes::moveRun(oldArgs, tiles[t].item.args);
    }
    else if (chosen == labelAct)
        tiles[t].label = labelNow ? 0 : 1;
    else if (chosen == editLink)
    {
        Item link;
        if (!askLink(link, tile.item.path, tile.item.name))
            return;
        tiles[t].item = link;
    }
    else if (chosen == setIcon || chosen == clearIcon)
    {
        changeIcon(tile.item, chosen == clearIcon);
        if (tile.image.isEmpty() || chosen == clearIcon || OwnIcons::fileFor(tile.item).isEmpty())
            return;
        tiles[t].image.clear();   // картинка на всю плитку закрыла бы новый значок
    }
    else if (chosen == setImage)
    {
        BusyGuard busy2(this);
        QString filter = TXT("Изображения (*.png *.jpg *.jpeg *.webp *.bmp *.gif)");
        // WebP читается только с отдельным модулем Qt — без него такой файл дал бы пустую плитку
        if (!QImageReader::supportedImageFormats().contains("webp"))
            filter.remove(QStringLiteral(" *.webp"));
        const QString f = QFileDialog::getOpenFileName(this, TXT("Изображение для плитки"), QString(), filter);
        if (f.isEmpty())
            return;
        tiles[t].image = QDir::fromNativeSeparators(f);
    }
    else if (chosen == clearImage)
        tiles[t].image.clear();
    else if (chosen->data().isValid())
        tiles[t].size = TileSize(chosen->data().toInt());
    else if (chosen == ungroup)
        return this->ungroup(g, t);
    finish();
}

// Снимок «до» — раньше ссылки на плитки: иначе правка по ссылке попадает и в снимок, и «Вернуть» ничего не возвращает
void Workspace::ungroup(int g, int t)
{
    const QList<Group> before = Config::instance().groups();
    auto& tiles = Config::instance().groups()[g].tiles();
    const Tile tile = tiles[t];
    tiles.removeAt(t);
    for (int i = 0; i < tile.children.size(); ++i)
        tiles.insert(t + i, Tile{tile.children[i], TileSize::Medium, false});
    finish();
    setUndo(before, TXT("Папка «%1» разобрана").arg(Config::displayName(tile.item.name)), -1, {});
}

void Workspace::takeOut(int child)
{
    const int g = m_folderG, t = m_folderT;
    const QList<Group> before = Config::instance().groups();
    auto& tiles = Config::instance().groups()[g].tiles();
    const Item item = tiles[t].children.takeAt(child);
    tiles.insert(t + 1, Tile{item, TileSize::Medium, false});
    finish();
    setUndo(before, TXT("«%1» — вне папки").arg(Config::displayName(item.name)), -1, {});
}

void Workspace::showWidgetMenu(const QString& id, const QPoint& globalPos)
{
    const WidgetSpot sp = Config::instance().findWidget(id);
    if (!sp.valid() || m_mode != Mode::Idle)
        return;
    BusyGuard busy(this);
    const Group grp = Config::instance().layouts()[sp.layout].groups[sp.group];
    const QSize cur = grp.tabs[sp.tab].tiles[sp.tile].cells;
    const QSize mn = minCells(grp.tabs[sp.tab].tiles[sp.tile]);
    const int maxW = packWidthOf(grp);

    QMenu menu(this);
    if (widgetMenuTop)
        widgetMenuTop(menu, id);
    QMenu* undock = menu.addMenu(TXT("Открепить"));
    QAction* toFree = undock->addAction(TXT("Свободно"));
    QAction* toLeft = undock->addAction(TXT("Слева"));
    QAction* toRight = undock->addAction(TXT("Справа"));
    QAction* toFold = menu.addAction(TXT("Открепить и свернуть")); // среди плиток свернуть нельзя — сначала открепить
    // Свёрнутость от прошлого раза не должна прийти вместе с обычным «Открепить»
    const auto setFolded = [&id](bool on) {
        const FileLock lock;
        auto& s = Settings::get();
        s.load();
        s.editWidget(id).collapsed = on;
        s.save();
    };
    QMenu* sizeMenu = menu.addMenu(TXT("Размер"));
    QHash<QAction*, QSize> sizes;
    for (const QSize s : {QSize(2, 2), QSize(4, 2), QSize(4, 4), QSize(6, 4), QSize(8, 4), QSize(8, 6)})
    {
        // Меньше наименьшего размера виджета или шире группы — нельзя: таких строк нет вовсе
        if (s != cur && (s.width() < mn.width() || s.height() < mn.height() || s.width() > maxW))
            continue;
        QAction* a = sizeMenu->addAction(TXT("%1 × %2 клеток").arg(s.width()).arg(s.height()));
        a->setIcon(sizeIcon(s, devicePixelRatioF()));
        markCurrent(a, s == cur);
        sizes.insert(a, s);
    }
    sizeMenu->menuAction()->setVisible(sizes.size() > 1);   // выбирать не из чего
    addStackMenu(menu, id);
    QAction* desk = DeskLayer::allowed(id) ? menu.addAction(Settings::get().onDesktop(id) ? TXT("Убрать со стола") : TXT("На рабочий стол")) : nullptr;
    menu.addSeparator();
    QAction* settings = menu.addAction(TXT("Настройки виджета…"));
    QAction* hide = menu.addAction(TXT("Убрать виджет"));

    QAction* chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (stackChosen(chosen, id))
        return;
    if (chosen == desk)
        emit deskToggleRequested(id);
    else if (chosen == toFold)
    {
        const bool here = sp.layout == Config::instance().activeLayout();
        const QList<Group> before = Config::instance().groups();
        const int back = Settings::get().widgetCfg(id).back;
        setFolded(true);
        undockWidget(id, back == 1 ? 1 : 2, {}, true); // свёрнутый встаёт у своего края
        const WidgetInfo* info = WidgetRegistry::find(id);
        if (here && info)
            setUndo(before, TXT("Виджет «%1» откреплён и свёрнут").arg(info->title()), -1, {});
    }
    else if (chosen == toFree)
    {
        setFolded(false);
        // Над меню, прямо над своей плиткой; место считаем, пока плитка ещё стоит
        const QWidget* w = widgetFor ? widgetFor(id) : nullptr;
        QPoint at(w ? w->mapToGlobal(QPoint(0, 0)).x() : globalPos.x(), window()->y() - (w ? w->height() : 200) - 12);
        if (const QScreen* sc = screen())
            at.setY(qMax(at.y(), sc->availableGeometry().top() + 12));
        undockWidget(id, 3, at, true);
    }
    else if (chosen == toLeft || chosen == toRight)
    {
        setFolded(false);
        undockWidget(id, chosen == toLeft ? 1 : 2, {}, true);
    }
    else if (chosen == hide)
    {
        const bool here = sp.layout == Config::instance().activeLayout();
        const QList<Group> before = Config::instance().groups();
        undockWidget(id, 0, {});
        const WidgetInfo* info = WidgetRegistry::find(id);
        if (here && info)
        {
            const bool strip = id == QLatin1String("player") && Settings::get().mediaPlayer == 1; // строка плеера вернулась к поиску
            setUndo(before, (strip ? TXT("Виджет «%1» убран, строка в меню осталась") : TXT("Виджет «%1» убран")).arg(info->title()), -1, {});
        }
    }
    else if (chosen == settings)
        WinShell::startSelf({QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("widgets.") + id});
    else if (sizes.contains(chosen))
        setDockCells(id, sizes.value(chosen));
}

void Workspace::looseMenu(int g, const QPoint& globalPos)
{
    BusyGuard busy(this);
    const Group group = Config::instance().groups()[g];
    QMenu menu(this);
    QAction* toGroup = menu.addAction(TXT("Сделать группой"));
    QMenu* addMenu = menu.addMenu(TXT("Добавить"));
    QAction* addApp = addMenu->addAction(TXT("Программу…"));
    QAction* addFolder = addMenu->addAction(TXT("Папку…"));
    QAction* addLink = addMenu->addAction(TXT("Ссылку на сайт…"));
    // Ширину блока можно тянуть мышью за правый край; здесь — готовые варианты. «По размеру ярлыков» — без запаса справа.
    QMenu* widthMenu = menu.addMenu(TXT("Ширина"));
    QAction* autoW = widthMenu->addAction(TXT("По размеру плиток"));
    autoW->setCheckable(true);
    autoW->setChecked(group.width == 0);
    autoW->setData(1);
    widthMenu->addSeparator();
    const QList<QPair<int, QString>> widths{{4, TXT("Узкая")}, {8, TXT("Средняя")}, {12, TXT("Широкая")}, {16, TXT("Очень широкая")}};
    for (const auto& w : widths)
    {
        QAction* a = widthMenu->addAction(w.second);
        a->setCheckable(true);
        a->setChecked(group.width == w.first);
        a->setData(w.first);
    }
    // Где стоят плитки внутри растянутого блока (то же — потянуть мышью по пустому месту блока) и по вертикали между соседями
    QMenu* alignMenu = menu.addMenu(TXT("Выравнивание"));
    const QStringList hNames{TXT("Слева"), TXT("По центру"), TXT("Справа")};
    const QStringList vNames{TXT("Сверху"), TXT("По центру"), TXT("Снизу")};
    alignMenu->addSection(TXT("По горизонтали"));
    for (int k = 0; k < 3; ++k)
    {
        QAction* a = alignMenu->addAction(hNames[k]);
        a->setCheckable(true);
        a->setChecked(group.alignH == k);
        a->setData(100 + k);
    }
    alignMenu->addSection(TXT("По вертикали"));
    for (int k = 0; k < 3; ++k)
    {
        QAction* a = alignMenu->addAction(vNames[k]);
        a->setCheckable(true);
        a->setChecked(group.alignV == k);
        a->setData(200 + k);
    }
    const bool groupLabels = group.labels >= 0 ? group.labels == 1 : Theme::ShowLabels;
    QAction* labels = addCheck(menu, TXT("Подписи плиток"), groupLabels);

    QAction* chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (chosen == addApp)
    {
        pickAppsFor(g);
        return;
    }
    auto& groups = Config::instance().groups();
    if (chosen->data().isValid() && chosen->data().toInt() >= 100)
    {
        const int code = chosen->data().toInt();
        if (code < 200)
            groups[g].alignH = code - 100;
        else
            groups[g].alignV = code - 200;
    }
    else if (chosen == autoW)
    {
        groups[g].width = 0;
        groups[g].widthBeforeWidget = -1;
    }
    else if (chosen == toGroup)
    {
        groups[g].loose = false;
        groups[g].clean = false;
        groups[g].title() = TXT("Новая группа");
    }
    else if (chosen == addFolder)
    {
        BusyGuard busy2(this);
        const QString dir = QFileDialog::getExistingDirectory(this, TXT("Папка для группы"));
        if (dir.isEmpty())
            return;
        groups[g].tiles().append({Config::itemFromPath(dir), TileSize::Medium, false});
    }
    else if (chosen == addLink)
    {
        Item link;
        if (!askLink(link))
            return;
        groups[g].tiles().append({link, TileSize::Medium, false});
    }
    else if (chosen == labels)
    {
        groups[g].labels = groupLabels ? 0 : 1;
        for (Tile& tl : groups[g].tiles())
            tl.label = -1;
    }
    else if (chosen->data().isValid())
    {
        groups[g].width = chosen->data().toInt();
        groups[g].widthBeforeWidget = -1;   // ширину задали руками — её и держим
    }
    finish();
}

void Workspace::groupMenu(int g, const QPoint& globalPos)
{
    BusyGuard busy(this);
    int newGroupAt = -1;
    const Group group = Config::instance().groups()[g];

    QMenu menu(this);
    const bool hasTabs = group.tabs.size() > 1;
    QAction* rename = menu.addAction(hasTabs ? TXT("Переименовать вкладку…") : TXT("Переименовать группу…"));

    // Вся группа разом: программы, файлы и ссылки открытой вкладки; папки, сцены и виджеты — нет
    QList<Item> all;
    for (const Tile& t : group.tiles())
        if (!t.isFolder && !t.isWidget() && !Scenes::isScene(t.item) && !t.item.path.isEmpty())
            all.append(t.item);
    QAction* openAll = all.size() > 1 ? menu.addAction(TXT("Открыть всё: %1").arg(all.size())) : nullptr;

    // Добавить ▸
    QMenu* addMenu = menu.addMenu(TXT("Добавить"));
    QAction* addApp = addMenu->addAction(TXT("Программу…"));
    QAction* addFolder = addMenu->addAction(TXT("Папку…"));
    QAction* addLink = addMenu->addAction(TXT("Ссылку на сайт…"));
    addMenu->addSeparator();
    QAction* addTab = addMenu->addAction(TXT("Вкладку"));
    QAction* add = addMenu->addAction(TXT("Группу ниже"));

    // Вид ▸
    QMenu* viewMenu = menu.addMenu(TXT("Вид"));
    QAction* asTiles = addCheck(*viewMenu, TXT("Плитки"), !group.listMode);
    QAction* asList = addCheck(*viewMenu, TXT("Список"), group.listMode);
    for (const Tab& tab : group.tabs)
        for (const Tile& t : tab.tiles)
            if (t.isWidget())
                asList->setEnabled(false); // группа с виджетом списком не бывает
    viewMenu->addSeparator();
    QAction* filled = addCheck(*viewMenu, TXT("С фоном"), !group.clean);
    QAction* clean = addCheck(*viewMenu, TXT("Без фона"), group.clean);
    QMenu* colorMenu = viewMenu->addMenu(TXT("Цвет фона"));
    const QList<QPair<QColor, QString>> ready{{QColor(0x5B, 0x8D, 0xD6), TXT("Голубой")}, {QColor(0x4F, 0xA3, 0x7A), TXT("Зелёный")},
                                              {QColor(0xC7, 0x6A, 0x92), TXT("Розовый")}, {QColor(0x8A, 0x74, 0xD0), TXT("Фиолетовый")},
                                              {QColor(0xC9, 0xA2, 0x4A), TXT("Жёлтый")}};
    for (const auto& r : ready)
    {
        QAction* a = colorMenu->addAction(r.second);
        a->setIcon(swatchIcon(r.first, devicePixelRatioF()));
        a->setProperty("groupColor", r.first);
        markCurrent(a, group.color.isValid() && group.color.rgb() == r.first.rgb());
    }
    colorMenu->addSeparator();
    QAction* pickColor = colorMenu->addAction(TXT("Другой…"));
    QAction* resetColor = group.color.isValid() ? colorMenu->addAction(TXT("Цвет фона — как в настройках")) : nullptr;
    viewMenu->addSeparator();
    QMenu* widthMenu = viewMenu->addMenu(TXT("Ширина"));
    const QList<QPair<int, QString>> widths{{4, TXT("Узкая")}, {8, TXT("Средняя")}, {12, TXT("Широкая")}, {16, TXT("Очень широкая")}};
    for (const auto& w : widths)
    {
        QAction* a = widthMenu->addAction(w.second);
        a->setCheckable(true);
        a->setChecked(group.width == w.first);
        a->setData(w.first);
    }
    const bool groupLabels = group.labels >= 0 ? group.labels == 1 : Theme::ShowLabels;
    QAction* labels = addCheck(*viewMenu, TXT("Подписи плиток"), groupLabels);
    const bool onBar = barPinned(g);
    QAction* pinBar = Settings::get().taskbarEnabled && !group.loose ? menu.addAction(onBar ? TXT("Открепить от панели") : TXT("Закрепить на панели")) : nullptr;

    // На другой слой
    QMenu* toLayer = nullptr;
    if (const QList<Layout>& layers = Config::instance().layouts(); layers.size() > 1)
    {
        toLayer = menu.addMenu(TXT("Перенести на слой"));
        for (int i = 0; i < layers.size(); ++i)
            if (i != Config::instance().activeLayout())
                toLayer->addAction(Config::displayName(layers[i].name).replace(QLatin1Char('&'), QStringLiteral("&&")))->setProperty("layer", i);
    }

    // Удаление — отдельно, после разделителя
    menu.addSeparator();
    QAction* removeTab = hasTabs ? menu.addAction(TXT("Удалить вкладку «%1»").arg(group.title())) : nullptr;
    QAction* remove = menu.addAction(TXT("Удалить группу"));

    QAction* chosen = menu.exec(globalPos);
    if (!chosen)
        return;

    if (openAll && chosen == openAll)
    {
        QString missing;
        for (const Item& it : std::as_const(all))
            if (bool notFound = false; !WinShell::launch(it, false, &notFound) && notFound && missing.isEmpty())
                missing = it.name;
        if (missing.isEmpty())
            emit launched();
        else
            showNotFound(missing);
        return;
    }
    if (chosen == pinBar)
    {
        pinGroupToBar(g, !onBar);
        return;
    }
    if (chosen == addApp)
    {
        pickAppsFor(g);
        return;
    }
    auto& groups = Config::instance().groups();
    if (chosen == asList)
        groups[g].listMode = true;
    else if (chosen == asTiles)
        groups[g].listMode = false;
    else if (chosen == addFolder)
    {
        BusyGuard busy2(this);
        const QString dir = QFileDialog::getExistingDirectory(this, TXT("Папка для группы"));
        if (dir.isEmpty())
            return;
        groups[g].tiles().append({Config::itemFromPath(dir), TileSize::Medium, false});
    }
    else if (chosen == addLink)
    {
        Item link;
        if (!askLink(link))
            return;
        groups[g].tiles().append({link, TileSize::Medium, false});
    }
    else if (chosen == labels)
    {
        // Только эта группа; частные выборы её плиток сбрасываем — у группы станет одинаково.
        groups[g].labels = groupLabels ? 0 : 1;
        for (Tab& tab : groups[g].tabs)
            for (Tile& tl : tab.tiles)
                tl.label = -1;
    }
    else if (chosen->data().isValid())
    {
        groups[g].width = chosen->data().toInt();
        groups[g].widthBeforeWidget = -1;   // ширину задали руками — её и держим
    }
    else if (chosen == rename)
        return renameGroup(g);
    else if (chosen == addTab)
    {
        groups[g].tabs.append(Tab{TXT("Вкладка %1").arg(group.tabs.size() + 1), {}});
        groups[g].activeTab = int(groups[g].tabs.size()) - 1;
    }
    else if (chosen == removeTab)
    {
        if (!group.tiles().isEmpty())
        {
            BusyGuard busy2(this);
            if (!Ask::confirm(this, TXT("Удалить вкладку"),
                                      TXT("Удалить вкладку «%1» и открепить её плитки (%2)?")
                                          .arg(group.title()).arg(group.tiles().size()), TXT("Удалить"), Ask::Kind::Danger))
                return;
        }
        return deleteTab(g);
    }
    else if (const QColor own = chosen->property("groupColor").value<QColor>(); own.isValid())
    {
        groups[g].color = own;
        groups[g].color.setAlphaF(0.35f);
        groups[g].clean = false;
    }
    else if (chosen == pickColor)
    {
        BusyGuard busy2(this);
        QColor start = group.color.isValid() ? group.color : Theme::GroupBg.color();
        if (!group.color.isValid())
            start.setAlphaF(0.35f);   // у обычного фона 4–6 %: с такой прозрачностью выбранный цвет не виден
        const QColor c = Ask::color(this, TXT("Цвет фона группы"), start, true);
        if (!c.isValid())
            return;
        groups[g].color = c;
        groups[g].clean = false;
    }
    else if (chosen == resetColor)
        groups[g].color = QColor();
    else if (chosen == filled)
        groups[g].clean = false;
    else if (chosen == clean)
        groups[g].clean = true;
    else if (chosen == add)
    {
        Group ng;
        ng.title() = TXT("Новая группа");
        ng.column = group.column;
        groups.insert(g + 1, ng);
        newGroupAt = g + 1;
    }
    else if (toLayer && toLayer->actions().contains(chosen))
        return moveGroupToLayer(g, chosen->property("layer").toInt()); // не data(): по ней ниже узнают ширину
    else if (chosen == remove)
    {
        int count = 0;
        for (const Tab& tab : group.tabs)
            count += int(tab.tiles.size());
        if (count > 0)
        {
            BusyGuard busy2(this);
            if (!Ask::confirm(this, TXT("Удалить группу"),
                                      TXT("Удалить группу «%1» и открепить все её плитки (%2)?")
                                          .arg(group.title()).arg(count), TXT("Удалить"), Ask::Kind::Danger))
                return;
        }
        return deleteGroup(g);
    }
    finish();
    if (newGroupAt >= 0)
        beginTitleEdit(findNewGroup(newGroupAt));   // новая группа — сразу в правке имени
}

// Непрозрачность и размытие меню: видно сразу, запись — когда ползунок остановился
void Workspace::addBackgroundSliders(QMenu& menu)
{
    const auto tuned = [this](bool blur) {
        emit backgroundTuned(blur);
        if (!m_bgSave.isSingleShot())
        {
            m_bgSave.setSingleShot(true);
            connect(&m_bgSave, &QTimer::timeout, this, &Workspace::saveBackground);
        }
        m_bgSave.start(250);
    };
    const Settings& s = Settings::get();
    // «Меню как панель»: плотность у них общая и хранится у панели
    const bool asBar = s.taskbarEnabled && s.taskbarMatch == 1;
    int Settings::*level = asBar ? &Settings::taskbarOpacity : &Settings::opacity;
    PanelMenu::addSliderTo(&menu, TaskbarLook(), TXT("Непрозрачность"), 0, 100, s.*level, [tuned, level](int v) {
        Settings::get().*level = v;
        tuned(false);
    }, [](int v) { return QStringLiteral("%1%").arg(v); });
    if (s.shownEffect() != s.effect) // живые обои: размывает Windows, свою силу ей не задать
        menu.addAction(TXT("Обои движутся — размытие задаёт Windows"))->setEnabled(false);
    else if (s.grabsBackdrop()) // у сплошного фона и стекла Windows своей силы размытия нет
        PanelMenu::addSliderTo(&menu, TaskbarLook(), TXT("Сила размытия"), 4, 120, s.blurRadius, [tuned](int v) {
            Settings::get().blurRadius = v;
            tuned(true);
        }, [](int v) { return QString::number(v); });
}

QStringList Workspace::selfTestBackground()
{
    QStringList bad;
    Settings& s = Settings::get();
    const auto run = [&](int match, Settings::Effect effect, int sliders) {
        s.taskbarEnabled = true;
        s.taskbarMatch = match;
        s.effect = effect;
        s.opacity = 50;
        s.taskbarOpacity = 70;
        s.blurRadius = 40;
        s.save();
        QMenu menu;
        addBackgroundSliders(menu);
        const QString what = QStringLiteral("фон меню, связь %1: ").arg(match);
        if (menu.actions().size() != sliders)
            bad << what + QStringLiteral("ползунков %1 вместо %2").arg(menu.actions().size()).arg(sliders);
        for (QAction* a : menu.actions())
        {
            QWheelEvent up(QPointF(5, 5), QPointF(5, 5), {}, QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(static_cast<QWidgetAction*>(a)->defaultWidget(), &up);
        }
        if (!m_bgSave.isActive())
            bad << what + QStringLiteral("запись не назначена");
        m_bgSave.stop();
        saveBackground();
        s.load();
        if (s.opacity != (match == 1 ? 50 : 51) || s.taskbarOpacity != (match == 1 ? 71 : 70) || s.blurRadius != (sliders > 1 ? 41 : 40))
            bad << what + QStringLiteral("в файле %1/%2/%3").arg(s.opacity).arg(s.taskbarOpacity).arg(s.blurRadius);
    };
    run(0, Settings::Effect::Blur, 2);
    run(1, Settings::Effect::Blur, 2);
    run(2, Settings::Effect::None, 1);
    return bad;
}

void Workspace::saveBackground()
{
    Settings& s = Settings::get();
    const int opacity = s.opacity, barOpacity = s.taskbarOpacity, blur = s.blurRadius;
    {
        const FileLock lock;
        s.load(); // остальное могли сменить в окне настроек
        if (s.opacity != opacity || s.blurRadius != blur)
            s.preset = 0; // вид правили руками — «Свои настройки», как в окне настроек
        s.opacity = opacity;
        s.taskbarOpacity = barOpacity;
        s.blurRadius = blur;
        s.save();
    }
    s.apply();
    for (const wchar_t* name : {L"Local\\StartMenu.App.SettingsReload", L"Local\\StartMenu.App.TaskbarReload"})
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
}

// Только что добавленное видно целиком: низ меню мог его обрезать
void Workspace::reveal(const std::function<bool(const Tile&)>& which)
{
    // После раздвигания: до него и место плитки, и длина прокрутки ещё прежние
    QTimer::singleShot(260, this, [this, which] {
        const auto& groups = Config::instance().groups();
        for (int g = int(qMin(groups.size(), m_geo.size())) - 1; g >= 0; --g)
            for (int t = 0; t < groups[g].tiles().size() && t < m_geo[g].tiles.size(); ++t)
                if (which(groups[g].tiles()[t]))
                    return ensureVisible(m_geo[g].tiles[t]);
    });
}

bool Workspace::roomToTheRight(const QString& id)
{
    auto& groups = Config::instance().groups();
    int g = -1;
    for (int i = 0; i < groups.size(); ++i)
        if (groups[i].loose && groups[i].tiles().size() == 1 && groups[i].tiles().first().widgetIds().contains(id))
            g = i;
    // Делит ряд с соседом — не трогаем: ряд бы рассыпался
    if (g < 0 || groups[g].joinPrev || (g + 1 < groups.size() && groups[g + 1].column == groups[g].column && groups[g + 1].joinPrev))
        return false;
    relayout();
    if (g >= m_geo.size())
        return false;
    const auto whole = [&] { return m_content.height() <= height() && m_content.width() <= width(); };
    const bool fitted = whole();
    const int was = groups[g].column, cell = Theme::Cell;
    int last = 0;
    for (const Group& x : std::as_const(groups))
        last = qMax(last, x.column);
    groups[g].column = last + 1;
    relayout();
    // Не влезал — справа всё должно быть видно без заметного измельчания; влез, ужав плитки, — справа они должны быть крупнее
    const bool fits = !m_reflowed && whole() && Theme::Cell * 100 >= cell * (fitted ? 115 : 85);
    if (!fits)
    {
        groups[g].column = was;
        relayout();
        return false;
    }
    Config::instance().normalize();
    Config::instance().save();
    relayout();
    update();
    return true;
}

bool Workspace::addWidgetAt(const QString& id, const QPoint& view)
{
    if (!widgetAdopt || folderOpen())
        return false;
    const QSize cells = widgetCells ? widgetCells(id) : QSize(4, 4);
    widgetAdopt(id); // сначала настройка, потом плитка: иначе сверка убрала бы плитку как лишнюю
    const bool ok = dockWidget(id, cells, view);
    if (ok)
    {
        roomToTheRight(id);
        if (const WidgetInfo* info = WidgetRegistry::find(id))
            offerUndo(TXT("Виджет «%1» добавлен").arg(info->title()), [this, id] { undockWidget(id, 0, {}); });
    }
    reveal([id](const Tile& t) { return t.widget == id || t.stack.contains(id); });
    emit widgetAdded(id, ok);
    return ok;
}

void Workspace::emptyMenu(const QPoint& view, const QPoint& globalPos)
{
    BusyGuard busy(this);
    QMenu menu(this);
    // Всё, что можно положить в меню, — в одном «Добавить». Ярлык, папка и сайт встают плиткой в место щелчка
    QMenu* addMenu = menu.addMenu(TXT("Добавить"));
    QAction* looseApp = addMenu->addAction(TXT("Программу…"));
    QAction* looseFolder = addMenu->addAction(TXT("Папку…"));
    QAction* looseLink = addMenu->addAction(TXT("Сайт…"));
    addMenu->addSeparator();
    QAction* add = addMenu->addAction(TXT("Группу"));
    QAction* addList = addMenu->addAction(TXT("Группу-список"));
    addMenu->addSeparator();
    // Виджеты, которых сейчас нет в меню: встают туда, где щёлкнули. Убрать — правым кликом по виджету
    QMenu* widgetMenuAdd = addMenu->addMenu(TXT("Виджет"));
    fillWidgetMenu(*widgetMenuAdd, devicePixelRatioF());
    // Строки плотнее, чтобы 15 виджетов с разделами помещались по высоте; значок отодвинут от края
    widgetMenuAdd->setStyleSheet(QStringLiteral("QMenu::item { padding: 4px 22px 4px 32px; } QMenu::icon { left: 10px; }"));
    widgetMenuAdd->menuAction()->setVisible(!widgetMenuAdd->isEmpty());
    // Список длинный: Qt прижал бы его к краю экрана, под нашу панель задач. Поднимаем до низа окна меню
    connect(widgetMenuAdd, &QMenu::aboutToShow, widgetMenuAdd, [this, widgetMenuAdd] {
        QTimer::singleShot(0, widgetMenuAdd, [this, widgetMenuAdd] {
            const int over = widgetMenuAdd->geometry().bottom() - window()->geometry().bottom();
            const int room = widgetMenuAdd->y() - widgetMenuAdd->screen()->geometry().top();
            if (over > 0)
                widgetMenuAdd->move(widgetMenuAdd->x(), widgetMenuAdd->y() - std::min(over, std::max(room, 0)));
        });
    });
    QMenu* sceneMenu = addMenu->addMenu(TXT("Сцену"));
    addMenu->setToolTipsVisible(true);
    sceneMenu->menuAction()->setToolTip(TXT("Открыть несколько программ сразу"));
    QAction* addSceneApps = sceneMenu->addAction(TXT("Из списка программ…"));
    QAction* addScene = sceneMenu->addAction(TXT("Из открытых окон…"));
    QAction* settings = menu.addAction(TXT("Настройки меню…"));
    menu.addSeparator();
    QAction* labels = addCheck(menu, TXT("Подписи во всех группах"), Theme::ShowLabels);
    const bool recentOn = Settings::get().recentRow;
    QAction* recent = addCheck(menu, TXT("Недавнее внизу"), recentOn);
    addBackgroundSliders(menu); // ползунки — в конце, рядом с видом, а не между командами
    QAction* chosen = PanelMenu::execOrShot(menu, globalPos);
    if (m_bgSave.isActive()) // дальше настройки могут перечитать с диска
    {
        m_bgSave.stop();
        saveBackground();
    }
    if (chosen == labels)
    {
        setAllLabels(!Theme::ShowLabels);
        return;
    }
    if (chosen == recent)
    {
        emit recentRowRequested(!recentOn);
        return;
    }
    if (chosen == settings)
    {
        WinShell::startSelf(QStringLiteral("--settings"));
        emit settingsOpened();
        return;
    }
    if (!chosen)
        return;
    if (const QString id = chosen->property("widget").toString(); !id.isEmpty())
    {
        addWidgetAt(id, view);
        return;
    }
    if (chosen == looseApp)
    {
        const int column = savedColumnFor(columnAt(toContent(view).x()));
        const QList<Item> apps = pickApps(TXT("Добавить программы"), menuItems(), TXT("уже в меню"));
        if (!apps.isEmpty())
            addLooseApps(apps, column);
        return;
    }
    if (chosen == addSceneApps)
    {
        const int column = savedColumnFor(columnAt(toContent(view).x()));
        Item item;
        if (!pickScene({}, item))
            return;
        addLooseTiles({Tile{item, TileSize::Medium, false, 1}}, column);
        finish();
        reveal([item](const Tile& t) { return t.item.path == item.path && t.item.args == item.args; });
        return;
    }
    if (chosen == addScene)
    {
        QString name = TXT("Сцена");
        QList<Scenes::Entry> entries;
        if (!Scenes::askScene(this, name, {}, entries))
            return;
        addLooseTiles({Tile{Scenes::makeItem(name, entries), TileSize::Medium, false, 1}}, savedColumnFor(columnAt(toContent(view).x()))); // имя видно всегда: без него сцены не различить
        finish();
        reveal([name](const Tile& t) { return Scenes::isScene(t.item) && t.item.name == name; });
        return;
    }
    if (chosen == looseFolder || chosen == looseLink)
    {
        Tile tile{Item{}, TileSize::Medium, false};
        if (chosen == looseLink)
        {
            if (!askLink(tile.item))
                return;
        }
        else
        {
            BusyGuard busy2(this);
            const QString dir = QFileDialog::getExistingDirectory(this, TXT("Папка для группы"));
            if (dir.isEmpty())
                return;
            tile.item = Config::itemFromPath(dir);
        }
        addLooseTiles({tile}, savedColumnFor(columnAt(toContent(view).x())));
        finish();
        return;
    }
    Group ng;
    ng.title() = TXT("Новая группа");
    if (chosen == addList)
    {
        ng.listMode = true;
        ng.width = 6;
    }
    else if (chosen != add)
        return;
    ng.column = savedColumnFor(columnAt(toContent(view).x()));
    Config::instance().groups().append(ng);
    finish();
    if (chosen == add || chosen == addList)
        beginTitleEdit(findNewGroup(int(Config::instance().groups().size()) - 1));
}

void Workspace::searchAction(const QString& what)
{
    auto& groups = Config::instance().groups();
    int column = 0; // новая колонка справа
    for (const Group& g : std::as_const(groups))
        column = qMax(column, g.column + 1);
    if (what == QLatin1String("group"))
    {
        Group ng;
        ng.title() = TXT("Новая группа");
        ng.column = column;
        groups.append(ng);
        finish();
        beginTitleEdit(findNewGroup(int(groups.size()) - 1));
    }
    else if (what == QLatin1String("site"))
    {
        Item link;
        if (askLink(link))
            pinItem(link, -2);
    }
    else if (what == QLatin1String("scene"))
    {
        BusyGuard busy(this);
        QString name = TXT("Сцена");
        QList<Scenes::Entry> entries;
        if (!Scenes::askScene(this, name, {}, entries))
            return;
        for (const Group& g : std::as_const(groups))
            if (g.loose && std::none_of(g.tiles().cbegin(), g.tiles().cend(), [](const Tile& t) { return t.isWidget(); }))
            {
                column = g.column; // к уже стоящим отдельным ярлыкам
                break;
            }
        addLooseTiles({Tile{Scenes::makeItem(name, entries), TileSize::Medium, false, 1}}, column);
        finish();
        reveal([name](const Tile& t) { return Scenes::isScene(t.item) && t.item.name == name; });
    }
}

void Workspace::folderItemMenu(int child, const QPoint& globalPos)
{
    BusyGuard busy(this);
    const Item item = openFolder().children[child];

    QMenu menu(this);
    const RecentProjects::MenuEntries projects = RecentProjects::addToMenu(menu, item);
    QAction* open = menu.addAction(TXT("Открыть"));
    QAction* admin = menu.addAction(TXT("Запуск от имени администратора"));
    QAction* where = !WinShell::fileLocation(item).isEmpty() ? menu.addAction(TXT("Открыть расположение файла")) : nullptr;
    menu.addSeparator();
    QAction* rename = menu.addAction(TXT("Переименовать…"));
    QAction* setIcon = menu.addAction(TXT("Сменить значок…"));
    QAction* clearIcon = OwnIcons::fileFor(item).isEmpty() ? nullptr : menu.addAction(TXT("Вернуть обычный значок"));
    QAction* takeOut = menu.addAction(TXT("Вынести из папки"));
    QAction* remove = menu.addAction(TXT("Открепить"));

    QAction* chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (RecentProjects::openChosen(projects, chosen))
    {
        emit launched();
        return;
    }
    if (chosen == open)
        return launchItem(item);
    if (chosen == admin)
        return launchItem(item, true);
    if (chosen == where)
    {
        WinShell::showInFolder(WinShell::fileLocation(item));
        emit launched();
        return;
    }

    if (chosen == setIcon || chosen == clearIcon)
        return changeIcon(item, chosen == clearIcon);
    if (chosen == rename)
        return renameFolderChild(child);
    if (chosen == remove)
        return removeFolderChild(child);
    if (chosen == takeOut)
        this->takeOut(child);
}


// Мышь на кромке плитки-виджета: какие края тянуть (0 — не на кромке). Углы ловятся с запасом.
int Workspace::widgetEdges(const QRect& tile, const QPoint& cp)
{
    if (!tile.contains(cp))
        return 0;
    const int band = WidgetBand, corner = WidgetBand * 3;
    const bool nearL = cp.x() < tile.left() + band, nearR = cp.x() > tile.right() - band;
    const bool nearT = cp.y() < tile.top() + band, nearB = cp.y() > tile.bottom() - band;
    int e = (nearL ? 1 : 0) | (nearT ? 2 : 0) | (nearR ? 4 : 0) | (nearB ? 8 : 0);
    if (!e)
        return 0;
    // У угла (в пределах corner) — сразу два края
    if ((e & 5) && !(e & 10))
        e |= cp.y() < tile.top() + corner ? 2 : cp.y() > tile.bottom() - corner ? 8 : 0;
    else if ((e & 10) && !(e & 5))
        e |= cp.x() < tile.left() + corner ? 1 : cp.x() > tile.right() - corner ? 4 : 0;
    return e;
}

bool Workspace::insideMenu(const QPoint& viewPos) const
{
    // Виджет отрывается, только когда курсор ушёл за окно меню: у левого и правого края рабочей области
    // (над боковой панелью, у рамки) он ещё ставится в меню
    const QWidget* win = window();
    return QRect(mapFrom(win, QPoint(0, 0)), win->size()).adjusted(-8, -8, 8, 8).contains(viewPos);
}


// ---------- отмена открепления (находка 4) ----------

qreal Workspace::undoFraction(qint64 elapsedMs, qint64 pausedMs)
{
    return std::clamp(1.0 - double(elapsedMs - pausedMs) / UndoMs, 0.0, 1.0);
}

qreal Workspace::undoLeft() const
{
    if (!m_undo.valid)
        return 0;
    const qint64 paused = m_undo.paused + (m_undoPaused ? m_undoPauseClock.elapsed() : 0);
    return undoFraction(m_undoClock.elapsed(), paused);
}

void Workspace::moveGroupToLayer(int g, int layer)
{
    Config& cfg = Config::instance();
    if (g < 0 || g >= cfg.groups().size() || layer < 0 || layer >= cfg.layouts().size() || layer == cfg.activeLayout())
        return;
    QList<Layout> before = cfg.layouts();
    const Group group = cfg.groups()[g];
    cfg.layouts()[layer].groups.append(group);
    cfg.groups().removeAt(g);
    m_focusG = m_focusT = -1;
    finish();
    setUndo({}, TXT("Группа «%1» — на слое «%2»").arg(group.title(), before[layer].name), -1, {});
    m_undo.layouts = std::move(before);
}

void Workspace::offerLayerUndo(QList<Layout> before, int active, const QString& name)
{
    setUndo({}, TXT("Слой «%1» удалён").arg(name), -1, {});
    m_undo.layouts = std::move(before);
    m_undo.layout = active;
}

void Workspace::remember()
{
    Config& c = Config::instance();
    m_lastStamps.clear();
    for (const Layout& l : std::as_const(c.layouts()))
        m_lastStamps << l.name.toUtf8() + '\n' + Config::stamp(l.groups);
    m_lastLayer = c.activeLayout();
    m_lastGroups = c.groups();
}

void Workspace::keepUndo()
{
    constexpr int Steps = 30;
    if (!m_undo.valid || !m_undo.canUndo)
        return;
    m_past.append(m_undo);
    if (m_past.size() > Steps)
        m_past.removeFirst();
}

void Workspace::nextUndo()
{
    if (m_undo.valid)
        return;
    const QByteArray now = Config::instance().stamp();
    for (int i = int(m_past.size()) - 1; i >= 0; --i)
        if (m_past[i].stamp == now)
        {
            m_undo = m_past[i];
            m_undo.expired = true;   // без сообщения: его уже показывали
            m_undo.g = -1;
            m_past.resize(i);
            emit undoChanged();
            return;
        }
}

void Workspace::noteChange()
{
    dropStaleUndo();
    if (!m_noRecord)
    {
        const QList<QByteArray> was = m_lastStamps;
        const QList<Group> before = m_lastGroups;
        const int layer = m_lastLayer;
        remember();
        // Только правка плиток открытого слоя. Состав виджетов записан и в настройках — такие шаги записывает само действие
        bool same = layer == m_lastLayer && was.size() == m_lastStamps.size();
        for (int i = 0; same && i < was.size(); ++i)
            same = (was[i] == m_lastStamps[i]) != (i == layer);
        const auto widgets = [](const QList<Group>& groups) {
            QSet<QString> ids;
            for (const Group& g : groups)
                for (const Tab& tab : g.tabs)
                    for (const Tile& t : tab.tiles)
                        for (const QString& id : t.widgetIds())
                            ids.insert(id);
            return ids;
        };
        if (same && widgets(before) == widgets(m_lastGroups))
        {
            setUndo(before, {}, -1, {});
            m_undo.silent = true;
            m_undo.expired = true;
            m_undoTick.stop();
            emit undoChanged();
        }
    }
    else
        remember();
    nextUndo();
}

void Workspace::setUndo(QList<Group> before, const QString& text, int g, const QRect& ghost)
{
    // Запись «сама» об этом же действии уступает место настоящей, с сообщением; прежний шаг остаётся для следующего Ctrl+Z
    if (!(m_undo.valid && m_undo.silent && !before.isEmpty() && m_undo.stamp == Config::instance().stamp()))
        keepUndo();
    m_undo.silent = false;
    remember();
    m_undo.valid = true;
    m_undo.canUndo = true;
    m_undo.groups = std::move(before);
    m_undo.layouts.clear();
    m_undo.restore = {};
    m_undo.layout = Config::instance().activeLayout();
    m_undo.g = g;
    m_undo.ghost = ghost;
    m_undo.text = text;
    m_undo.expired = false;
    m_undo.stamp = Config::instance().stamp();
    startToast();
}

void Workspace::offerUndo(const QString& text, std::function<void()> restore)
{
    setUndo({}, text, -1, {});
    m_undo.restore = std::move(restore);
}

void Workspace::showNotice(const QString& text)
{
    keepUndo();   // погаснет сообщение — Ctrl+Z снова работает
    m_undo = {};
    m_undo.valid = true;
    m_undo.text = text;
    startToast();
}

void Workspace::startToast()
{
    m_undo.paused = 0;
    m_undoPaused = false;
    m_undoClock.start();
    m_undoTick.setInterval(Theme::motion() ? 60 : 500);
    m_undoTick.start();
    emit undoChanged();
    update();
}

void Workspace::clearUndo()
{
    if (!m_undo.valid)
        return;
    m_undo = {};
    m_undoPaused = false;
    m_undoTick.stop();
    emit undoChanged();
    update();
}

void Workspace::expireToast()
{
    if (!toastShown())
        return;
    if (!m_undo.canUndo)
    {
        clearUndo();
        return nextUndo();
    }
    m_undo.expired = true;
    m_undoPaused = false;
    m_undoTick.stop();
    emit undoChanged();
    update();
}

void Workspace::dropStaleUndo()
{
    if (m_undo.valid && (!m_undo.canUndo || m_undo.stamp != Config::instance().stamp()))
    {
        keepUndo();
        clearUndo();
    }
}

void Workspace::pauseUndo(bool on)
{
    if (!toastShown() || on == m_undoPaused)
        return;
    if (on)
        m_undoPauseClock.start();
    else
        m_undo.paused += m_undoPauseClock.elapsed();
    m_undoPaused = on;
}

bool Workspace::undoRemove()
{
    if (!undoAvailable())
        return false;
    if (m_undo.stamp != Config::instance().stamp())
    {
        dropStaleUndo();   // плитки поменяли мимо меню: старый снимок стёр бы эту правку
        return false;
    }
    if (m_undo.layouts.isEmpty() && !m_undo.restore && m_undo.layout != Config::instance().activeLayout())
        return false;   // открыт другой слой: вернуть невидимое нельзя, на своём слое — можно
    const QScopedValueRollback guard(m_noRecord, true);   // сама отмена — не новая правка
    if (m_undo.restore)
    {
        const auto restore = std::exchange(m_undo.restore, {});
        clearUndo();
        restore();
        remember();
        nextUndo();
        return true;
    }
    if (!m_undo.layouts.isEmpty())
    {
        auto& cfg = Config::instance();
        const QList<Layout> layouts = m_undo.layouts;
        const int active = qBound(0, m_undo.layout, int(layouts.size()) - 1);
        // Виджеты удалённого слоя возвращаются в меню
        if (widgetAdopt)
            for (const Group& g : layouts[active].groups)
                for (const Tab& tab : g.tabs)
                    for (const Tile& t : tab.tiles)
                        for (const QString& id : t.widgetIds())
                            if (!m_widgetIds.contains(id))
                                widgetAdopt(id);
        cfg.layouts() = layouts;
        cfg.setActiveLayout(active);
        cfg.save();
        clearUndo();
        reload();
        emit layersRestored();
        nextUndo();
        return true;
    }
    const QList<Group> snapshot = m_undo.groups;
    // Виджеты удалённой группы возвращаются в меню: записать это в настройки, пока плиток ещё нет
    if (widgetAdopt)
        for (const Group& g : snapshot)
            for (const Tab& tab : g.tabs)
                for (const Tile& t : tab.tiles)
                    for (const QString& id : t.widgetIds())
                        if (!m_widgetIds.contains(id))
                            widgetAdopt(id);
    Config::instance().groups() = snapshot;
    clearUndo();
    finish();
    // Плитки вернулись на места: строка внизу — о той, что теперь под курсором
    if (m_mode == Mode::Idle)
    {
        const QPoint at = mapFromGlobal(QCursor::pos());
        m_hover = underMouse() && rect().contains(at) ? hitTest(at) : HitInfo{};
        syncTabHover();
        startAnimation();
        emitHoverInfo();
    }
    return true;
}

QRect Workspace::undoGhostRect() const
{
    if (!toastShown() || m_undo.g < 0 || m_undo.g >= m_geo.size() || m_undo.ghost.isNull())
        return {};
    const GroupGeo& geo = m_geo[m_undo.g];
    // Пунктир держится только на свободном месте группы: плотная сетка соседей не сдвигается ради него
    if (!geo.body.adjusted(-1, -1, 1, 1).contains(m_undo.ghost))
        return {};
    for (const QRect& r : geo.tiles)
        if (r.intersects(m_undo.ghost))
            return {};
    return toView(m_undo.ghost);
}

void Workspace::demoUndo()
{
    auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
    {
        if (groups[g].loose || groups[g].tiles().size() < 2)
            continue;
        const QList<Group> before = groups;
        const QRect ghost = m_geo[g].tiles.last();
        const QString name = Config::displayName(groups[g].tiles().last().item.name);
        groups[g].tiles().removeLast();
        relayout();
        setUndo(before, TXT("«%1» откреплена").arg(name), g, ghost);
        return;
    }
}

// ---------- Alt+N: к группе по номеру (находка 11) ----------

void Workspace::focusGroupNumber(int n)
{
    if (folderOpen())
        return;
    const auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
    {
        if (m_number.value(g) != n)
            continue;
        int first = -1;
        for (int t = 0; t < groups[g].tiles().size(); ++t)
            if (!groups[g].tiles()[t].isWidget())
            {
                first = t;
                break;
            }
        m_focusG = g;
        m_focusT = first;
        ensureVisible(first >= 0 ? m_geo[g].tiles[first] : m_geo[g].frame);
        update();
        return;
    }
}

void Workspace::watchTabHover(const QPoint& view)
{
    const HitInfo h = hitTest(view);
    const auto& groups = Config::instance().groups();
    // Вкладки группы, из которой тащат, не переключаем: индекс плитки-источника относится к открытой вкладке
    if (h.kind != Hit::Tab || h.g == m_dragSrc.g || h.g < 0 || h.g >= groups.size() || groups[h.g].activeTab == h.t)
    {
        m_tabTimer.stop();
        m_tabHoverG = m_tabHoverT = -1;
        return;
    }
    if (h.g == m_tabHoverG && h.t == m_tabHoverT && m_tabTimer.isActive())
        return;
    m_tabHoverG = h.g;
    m_tabHoverT = h.t;
    m_tabTimer.start();
}

// ---------- имя группы правят прямо в заголовке ----------

int Workspace::findNewGroup(int hint) const
{
    const auto& groups = Config::instance().groups();
    auto isNew = [&](int g) { return g >= 0 && g < groups.size() && !groups[g].loose && groups[g].tiles().isEmpty()
                                     && groups[g].title() == TXT("Новая группа"); };
    if (isNew(hint))
        return hint;
    for (int g = int(groups.size()) - 1; g >= 0; --g)
        if (isNew(g))
            return g;
    return -1;
}

void Workspace::beginTitleEdit(int g)
{
    endTitleEdit(true);
    const auto& groups = Config::instance().groups();
    if (g < 0 || g >= groups.size() || g >= m_geo.size())
        return;
    ensureVisible(m_geo[g].frame);
    const QRect tr = toView(titleRect(g));
    const QRect hdr = toView(m_geo[g].header);
    const int h = 26;
    const int y = Skin::current().kind() == Skin::Studio ? hdr.bottom() - 3 - h - 2 : hdr.center().y() - h / 2;
    const int w = qMin(qMax(160, tr.width() / 2), tr.width());
    m_titleEdit = new QLineEdit(this);
    m_titleEditG = g;
    QLineEdit* ed = m_titleEdit;
    ed->setFont(m_titleFont);
    ed->setFrame(false);
    ed->setText(groups[g].title());
    const QColor txt = Theme::TextColor.color();
    ed->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 3px; padding: 0 5px;"
                                     " selection-background-color: %4; selection-color: %5; }")
                          .arg(Theme::Light ? QStringLiteral("rgba(255,255,255,200)") : QStringLiteral("rgba(0,0,0,110)"),
                               txt.name(), QColor(txt.red(), txt.green(), txt.blue(), 150).name(QColor::HexArgb),
                               Theme::controlFill().name(), Theme::onControl().name()));
    ed->setGeometry(tr.x(), y, w, h);
    ed->installEventFilter(this);
    connect(ed, &QLineEdit::editingFinished, this, [this] { endTitleEdit(true); });
    ed->show();
    ed->setFocus();
    ed->selectAll();
    m_titleHint = new QLabel(TXT("Enter — готово"), this);
    QFont hf = Skin::current().font(Skin::Font::Meta);
    m_titleHint->setFont(hf);
    m_titleHint->setStyleSheet(QStringLiteral("QLabel { color: %1; background: transparent; }").arg(Theme::metaText().name()));
    m_titleHint->adjustSize();
    m_titleHint->move(tr.x() + w + 10, y + (h - m_titleHint->height()) / 2);
    m_titleHint->show();
    update();
}

void Workspace::endTitleEdit(bool commit)
{
    if (!m_titleEdit)
        return;
    QLineEdit* ed = m_titleEdit;
    const int g = m_titleEditG;
    const QString name = ed->text().trimmed();
    m_titleEdit = nullptr;
    m_titleEditG = -1;
    ed->removeEventFilter(this);
    ed->hide();
    ed->deleteLater();
    if (m_titleHint)
    {
        m_titleHint->hide();
        m_titleHint->deleteLater();
        m_titleHint = nullptr;
    }
    setFocus();
    auto& groups = Config::instance().groups();
    if (commit && !name.isEmpty() && g >= 0 && g < groups.size() && groups[g].title() != name)
    {
        groups[g].title() = name;
        finish();
    }
    else
        update();
}

// ---------- «Выбрать приложения…» в пустом меню ----------

void Workspace::pickAppsToNewGroup()
{
    const QList<Item> apps = pickApps(TXT("Новая группа"), menuItems(), TXT("уже в меню"));
    if (apps.isEmpty())
        return;
    const QList<Group> before = Config::instance().groups();
    Group ng;
    ng.title() = before.isEmpty() ? TXT("Мои программы") : TXT("Новая группа");
    ng.width = 8;
    for (const Item& it : apps)
        ng.tiles().append(Tile{it, TileSize::Medium});
    Config::instance().groups().append(ng);
    finish();
    setUndo(before, TXT("Добавлено в группу «%2»: %1").arg(apps.size()).arg(ng.title()), -1, {});
}

// Все программы, что уже лежат в меню: плитки всех вкладок и содержимое папок
QList<Item> Workspace::menuItems() const
{
    QList<Item> out;
    for (const Group& g : Config::instance().groups())
        for (const Tab& tab : g.tabs)
            for (const Tile& t : tab.tiles)
            {
                if (t.isFolder)
                    out << t.children;
                else if (!t.isWidget())
                    out << t.item;
            }
    return out;
}

bool Workspace::pickScene(const Item& scene, Item& out)
{
    const bool fresh = scene.path.isEmpty();
    const QList<Scenes::Entry> old = fresh ? QList<Scenes::Entry>{} : Scenes::fromArgs(scene.args);
    const QList<Item> was = fresh ? QList<Item>{} : Scenes::members(scene);
    const QList<Item> picked = pickApps(fresh ? TXT("Новая сцена") : TXT("Состав сцены «%1»").arg(scene.name), {}, {}, was,
                                        TXT("Отметьте программы: щелчок по сцене откроет их все разом."));
    if (picked.isEmpty())
        return false;
    // Что было в сцене, остаётся со своими местами окон; остальное — просто открыть
    QList<Item> kept, added;
    for (const Item& it : picked)
    {
        const auto same = std::find_if(was.cbegin(), was.cend(), [&](const Item& w) {
            return w.path.compare(it.path, Qt::CaseInsensitive) == 0 || WinShell::programKey(w) == WinShell::programKey(it);
        });
        if (same == was.cend())
            added << it;
        else
            kept << *same;
    }
    QString name = scene.name;
    if (fresh)
    {
        name = TXT("Сцена");
        if (!askText(TXT("Новая сцена"), TXT("Название"), name))
            return false;
    }
    out = Scenes::makeItem(name, Scenes::compose(old, kept, added));
    return true;
}

QList<Item> Workspace::pickApps(const QString& title, const QList<Item>& present, const QString& presentNote, const QList<Item>& marked, const QString& note)
{
    BusyGuard busy(this);
    QSet<QString> service;
    QList<Item> apps = WinShell::allApps(&service);
    std::sort(apps.begin(), apps.end(), [](const Item& a, const Item& b) { return QString::localeAwareCompare(a.name, b.name) < 0; });
    // Уже есть — та же программа, а не та же строка пути: плитка может вести на exe или ярлык
    QSet<QString> have;
    bool byTarget = false; // одни «shell:AppsFolder» — хватает пути; разбирать цели всех программ незачем
    for (const Item& it : present)
        if (!it.path.isEmpty())
        {
            have << it.path.toLower() << WinShell::programKey(it);
            byTarget = byTarget || !it.path.startsWith(QStringLiteral("shell:AppsFolder"), Qt::CaseInsensitive);
        }
    QList<AppChoice::Entry> entries;
    QList<Item> plain;
    for (const Item& it : std::as_const(apps))
    {
        const bool there = !have.isEmpty() && (have.contains(it.path.toLower()) || (byTarget && have.contains(WinShell::programKey(it))));
        entries.append({it, Config::displayName(it.name), service.contains(it.path), there});
        if (!service.contains(it.path))
            plain << it;
    }
    RecentProjects::refresh();
    // Отмеченное сразу; чего в списке Windows нет (сцена могла запомнить сам файл) — первой строкой, иначе её не убрать
    QList<Item> before;
    QHash<QString, QString> keys;
    for (const Item& m : marked)
    {
        auto it = std::find_if(entries.cbegin(), entries.cend(),
                               [&](const AppChoice::Entry& e) { return e.item.path.compare(m.path, Qt::CaseInsensitive) == 0; });
        if (it == entries.cend())
        {
            if (keys.isEmpty())   // разбор ярлыков небыстрый: один раз на всё окно и только если по пути не нашли
                for (const AppChoice::Entry& e : std::as_const(entries))
                    keys.insert(e.item.path, WinShell::programKey(e.item));
            const QString key = WinShell::programKey(m);
            it = std::find_if(entries.cbegin(), entries.cend(), [&](const AppChoice::Entry& e) { return keys.value(e.item.path) == key; });
        }
        before << (it != entries.cend() ? it->item : m);
        if (it == entries.cend())
            entries.prepend({m, Config::displayName(m.name), false, false});
    }
    AppChoice choice(entries, RecentApps::pick(plain, {}, QDateTime::currentDateTime()));
    for (const Item& m : std::as_const(before))
        for (int i = 0; i < entries.size(); ++i)
            if (entries[i].item.path == m.path && !choice.marked(i))
            {
                choice.toggle(i);
                break;
            }
    const QRect menu = window()->frameGeometry();
    const QRect scr = window()->screen()->availableGeometry();
    AppChooser dlg(this, title, presentNote, choice, [](const Item& it) { return WinShell::loadIcon(it.path, 52); }, scr.size());
    if (!marked.isEmpty())   // правим готовый набор, а не добавляем
        dlg.setAction(TXT("Готово"));
    if (!note.isEmpty())
        dlg.setNote(note);
    // Низ окна — не ниже меню: иначе кнопки уходят под панель
    const int y = qMin(menu.center().y() - dlg.height() / 2, menu.bottom() - dlg.height());
    dlg.move(menu.center().x() - dlg.width() / 2, qMax(scr.top(), y));
    return dlg.exec() == QDialog::Accepted ? dlg.result() : QList<Item>();
}

// ---------- добавить программы в группу («+», «Программу…») ----------

void Workspace::pickAppsFor(int g)
{
    const auto& groups = Config::instance().groups();
    if (g < 0 || g >= groups.size())
        return;
    QList<Item> present;
    for (const Tile& t : groups[g].tiles())
    {
        if (t.isFolder)
            present << t.children;
        else if (!t.isWidget())
            present << t.item;
    }
    const bool loose = groups[g].loose;
    const QString title = groups[g].title().isEmpty() ? TXT("Без названия") : groups[g].title();
    addApps(g, pickApps(loose ? TXT("Добавить программы") : TXT("Добавить в «%1»").arg(title), present,
                        loose ? TXT("уже в меню") : TXT("уже в группе")));
}

void Workspace::addApps(int g, const QList<Item>& apps)
{
    auto& groups = Config::instance().groups();
    if (g < 0 || g >= groups.size() || apps.isEmpty())
        return;
    const QList<Group> before = groups;
    for (const Item& it : apps)
        groups[g].tiles().append(Tile{it, TileSize::Medium});
    const bool loose = groups[g].loose;
    const QString where = groups[g].title().isEmpty() ? TXT("Без названия") : groups[g].title();
    const QString name = Config::displayName(apps.first().name);
    finish();
    const int n = int(apps.size());
    setUndo(before,
            loose ? (n == 1 ? TXT("«%1» — отдельной плиткой").arg(name) : TXT("Добавлено плиток: %1").arg(n))
                  : (n == 1 ? TXT("«%1» — в группе «%2»").arg(name, where) : TXT("Добавлено в группу «%2»: %1").arg(n).arg(where)),
            g, {});
}

void Workspace::addLooseApps(const QList<Item>& apps, int column)
{
    if (apps.isEmpty())
        return;
    const QList<Group> before = Config::instance().groups();
    QList<Tile> tiles;
    for (const Item& it : apps)
        tiles.append(Tile{it, TileSize::Medium});
    addLooseTiles(tiles, column);
    finish();
    setUndo(before,
            apps.size() == 1 ? TXT("«%1» — отдельной плиткой").arg(Config::displayName(apps.first().name))
                             : TXT("Добавлено плиток: %1").arg(apps.size()),
            -1, {});
}
