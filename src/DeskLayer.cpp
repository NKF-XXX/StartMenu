#include "DeskLayer.h"
#include "widgets/WidgetOptions.h"

#include <QApplication>
#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QThreadPool>
#include <algorithm>
#include <memory>
#include <utility>

#include "Config.h"
#include "Lang.h"
#include "MediaPlayer.h"
#include "Shell.h"
#include "StartWindow.h"
#include "Theme.h"
#include "widgets/ClipboardWidget.h"
#include "widgets/MicWidget.h"
#include "widgets/PlayerWidget.h"
#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"

#include <windows.h>
#include <dwmapi.h>
#include <shobjidl.h>

namespace
{
DeskLayer* g_layer = nullptr;
std::function<void()> g_onForeground, g_onPaper;

constexpr UINT ZOnly = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING;

QString keyOf(const QScreen* s)
{
    const auto screens = QGuiApplication::screens();
    QList<DeskLayer::ScreenId> ids;
    for (const QScreen* x : screens)
        ids.append({x->name(), x->serialNumber(), x->geometry().topLeft()});
    return DeskLayer::screenKeys(ids).value(screens.indexOf(s));
}

// Окно, в котором лежат значки стола: с 24H2 это сам Progman, раньше — один из WorkerW
HWND deskHost()
{
    const HWND shell = GetShellWindow();
    if (!shell || FindWindowExW(shell, nullptr, L"SHELLDLL_DefView", nullptr))
        return shell;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"WorkerW", nullptr));)
        if (FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr))
            return w;
    return shell;
}

// Закрывает ли окно то, что под ним: полупрозрачные, фигурные и служебные накладки (оверлеи) не считаем
bool hidesBelow(HWND w)
{
    if (!IsWindowVisible(w) || IsIconic(w))
        return false;
    const LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))
        return false;
    if ((ex & WS_EX_NOREDIRECTIONBITMAP) && (ex & WS_EX_TOPMOST))
        return false;
    if (ex & WS_EX_LAYERED)
    {
        BYTE alpha = 0;
        DWORD flags = 0;
        if (!GetLayeredWindowAttributes(w, nullptr, &alpha, &flags) || (flags & LWA_COLORKEY) || ((flags & LWA_ALPHA) && alpha < 255))
            return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId())
        return false;
    DWORD cloaked = 0;   // приостановленные приложения и другие рабочие столы: окно «видимо», но на экране его нет
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked)
        return false;
    RECT box;
    if (GetWindowRgnBox(w, &box) != ERROR)
        return false;
    wchar_t cls[32] = {};
    GetClassNameW(w, cls, 32);
    return wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0;
}

QRect toRect(const RECT& r)
{
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

// Экран блокировки: наш стол сейчас не показывают
bool sessionLocked()
{
    const HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (d)
        CloseDesktop(d);
    return !d;
}

LRESULT CALLBACK beaconProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_SETTINGCHANGE && wp == SPI_SETDESKWALLPAPER && g_onPaper)
        g_onPaper();
    return DefWindowProcW(w, msg, wp, lp);
}

void CALLBACK foregroundProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
{
    if (g_onForeground)
        g_onForeground();
}

QRect nativeRect(const QScreen* s)
{
    return QRect(s->geometry().topLeft(), (QSizeF(s->geometry().size()) * s->devicePixelRatio()).toSize());
}

// Обои одного монитора в его пикселях. Живые обои (Wallpaper Engine) так не узнать — будет обычная картинка Windows
QImage renderPaper(IDesktopWallpaper* dw, const QRect& mon)
{
    QImage out(mon.size(), QImage::Format_RGB32);
    COLORREF bg = 0;
    dw->GetBackgroundColor(&bg);
    out.fill(QColor(GetRValue(bg), GetGValue(bg), GetBValue(bg)));
    DESKTOP_WALLPAPER_POSITION pos = DWPOS_FILL;
    dw->GetPosition(&pos);
    UINT n = 0;
    dw->GetMonitorDevicePathCount(&n);
    QString file;
    QRect span;
    for (UINT i = 0; i < n; ++i)
    {
        LPWSTR id = nullptr;
        RECT r{};
        if (FAILED(dw->GetMonitorDevicePathAt(i, &id)))
            continue;
        if (SUCCEEDED(dw->GetMonitorRECT(id, &r)) && r.right > r.left)
        {
            span |= QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
            LPWSTR path = nullptr;
            if (QPoint(r.left, r.top) == mon.topLeft() && SUCCEEDED(dw->GetWallpaper(id, &path)) && path)
            {
                file = QString::fromWCharArray(path);
                CoTaskMemFree(path);
            }
        }
        CoTaskMemFree(id);
    }
    if (file.isEmpty())
        return out;
    QImageReader reader(file);
    reader.setDecideFormatFromContent(true);   // у копии обоев Windows расширения нет
    const QSize sz = reader.size();
    if (sz.isEmpty())
        return out;
    const QRectF to = DeskLayer::wallpaperRect(pos, sz, mon, span);
    if (to.width() < sz.width())
        reader.setScaledSize(to.size().toSize().expandedTo(QSize(1, 1)));
    const QImage img = reader.read();
    if (img.isNull())
        return out;
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (pos == DWPOS_TILE)
    {
        for (int y = 0; y < out.height(); y += img.height())   // QPixmap вне главного потока нельзя
            for (int x = 0; x < out.width(); x += img.width())
                p.drawImage(x, y, img);
    }
    else
        p.drawImage(to.translated(-mon.topLeft()), img);
    return out;
}
}

// ---------- чистая логика ----------

bool DeskLayer::allowed(const QString& id)
{
    return id != MicWidget::widgetId() && WidgetRegistry::find(id);
}

QString DeskLayer::widgetForIsland(const QString& id)
{
    static const QHash<QString, QString> twin{
        {QStringLiteral("clock"), QStringLiteral("clock")},   {QStringLiteral("zones"), QStringLiteral("clock")},
        {QStringLiteral("energy"), QStringLiteral("energy")}, {QStringLiteral("player"), QStringLiteral("player")},
        {QStringLiteral("timer"), QStringLiteral("timer")},   {QStringLiteral("notes"), QStringLiteral("notes")},
        {QStringLiteral("sysmon"), QStringLiteral("sysmon")}, {QStringLiteral("ailimits"), QStringLiteral("claudelimits")}};
    return twin.value(id);
}

bool DeskLayer::farFromMenu(const QRect& w, const QList<QRect>& menu)
{
    for (const QRect& m : menu)
    {
        const int dx = std::max(m.left() - w.right(), w.left() - m.right());
        const int dy = std::max(m.top() - w.bottom(), w.top() - m.bottom());
        if (std::max(dx, dy) - 1 <= PullDistance)   // -1: QRect::right() — последний пиксель, а не край
            return false;
    }
    return true;
}

int DeskLayer::screenFor(const DeskItem& item, const QList<ScreenKey>& screens)
{
    for (int i = 0; i < screens.size(); ++i)
        if (screens[i].key == item.screen)
            return i;
    // Стоял на основном, а монитор сменили или Windows назвала его иначе — на нынешний основной, иначе виджет пропал бы навсегда
    if (item.primary || item.screen.isEmpty())
        for (int i = 0; i < screens.size(); ++i)
            if (screens[i].primary)
                return i;
    return -1;
}

QStringList DeskLayer::screenKeys(const QList<ScreenId>& screens)
{
    const auto base = [](const ScreenId& s) { return s.name + QLatin1Char('|') + s.serial; };
    QStringList out;
    for (const ScreenId& s : screens)
    {
        const int before = int(std::count_if(screens.cbegin(), screens.cend(), [&](const ScreenId& o) {
            return base(o) == base(s) && std::pair(o.pos.x(), o.pos.y()) < std::pair(s.pos.x(), s.pos.y());
        }));
        out << (before ? base(s) + QLatin1Char('#') + QString::number(before + 1) : base(s));
    }
    return out;
}

QList<bool> DeskLayer::coveredCards(const QList<ZWindow>& topDown, int cards)
{
    QList<bool> out(cards, false);
    QRegion above;
    for (const ZWindow& w : topDown)
        if (w.card < 0)
            above += w.rect;
        else if (w.card < cards)
            out[w.card] = QRegion(w.rect).subtracted(above).isEmpty();
    return out;
}

QRect DeskLayer::placeOn(const QPoint& offset, const QSize& size, const QRect& screen, const QRect& avail)
{
    QRect r(screen.topLeft() + offset, size.boundedTo(avail.size()));
    r.moveLeft(std::max(avail.left(), std::min(r.left(), avail.right() + 1 - r.width())));
    r.moveTop(std::max(avail.top(), std::min(r.top(), avail.bottom() + 1 - r.height())));
    return r;
}

QPoint DeskLayer::freeSpot(const QRect& avail, const QSize& size, const QList<QRect>& busy)
{
    constexpr int Margin = 24, Gap = 12;
    const QRect area = avail.adjusted(Margin, Margin, -Margin, -Margin);
    const QPoint first(area.right() + 1 - size.width(), area.top());
    for (int right = area.right() + 1; right - size.width() >= area.left();)
    {
        int nextRight = right - size.width() - Gap;
        for (int y = area.top(); y + size.height() <= area.bottom() + 1;)
        {
            const QRect r(QPoint(right - size.width(), y), size);
            const auto hit = std::find_if(busy.cbegin(), busy.cend(), [&](const QRect& b) { return b.adjusted(-Gap + 1, -Gap + 1, Gap - 1, Gap - 1).intersects(r); });
            if (hit == busy.cend())
                return r.topLeft();
            y = hit->bottom() + 1 + Gap;
            nextRight = std::max(nextRight, std::min(hit->left() - Gap, right - 1));
        }
        right = nextRight;
    }
    return first;   // стол занят весь — в угол, человек передвинет
}

QRectF DeskLayer::wallpaperRect(int position, const QSizeF& image, const QRectF& monitor, const QRectF& span)
{
    const QRectF box = position == DWPOS_SPAN ? span : monitor;
    if (position == DWPOS_STRETCH || image.isEmpty())
        return box;
    QSizeF s = image;
    if (position == DWPOS_FILL || position == DWPOS_SPAN)
        s.scale(box.size(), Qt::KeepAspectRatioByExpanding);
    else if (position == DWPOS_FIT)
        s.scale(box.size(), Qt::KeepAspectRatio);
    else if (position == DWPOS_TILE)
        return QRectF(box.topLeft(), s);
    return QRectF(box.center() - QPointF(s.width() / 2, s.height() / 2), s);
}

// ---------- жизнь ----------

DeskLayer::DeskLayer(QObject* parent, Mode mode)
    : QObject(parent), m_offscreen(mode != Mode::Live), m_storeOnly(mode == Mode::StoreOnly)
{
    g_layer = this;
    m_dropPaper.setSingleShot(true);
    m_dropPaper.setInterval(10000);
    connect(&m_dropPaper, &QTimer::timeout, this, [this] { m_paper.clear(); });
    m_tick.setInterval(500);
    connect(&m_tick, &QTimer::timeout, this, &DeskLayer::tick);
    qApp->installEventFilter(this);
    if (m_offscreen)
        return;
    // Монитор подключили, отключили, сменили разрешение или масштаб: Windows шлёт несколько событий подряд — ждём последнего
    m_rescreen.setSingleShot(true);
    m_rescreen.setInterval(500);
    connect(&m_rescreen, &QTimer::timeout, this, [this] {
        m_paper.clear();
        m_started = false;   // это не «только что положили» — поверх окон не показываем
        reload();
    });
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen* s) {
        watchScreen(s);
        m_rescreen.start();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, &m_rescreen, qOverload<>(&QTimer::start));
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, &m_rescreen, qOverload<>(&QTimer::start));
    for (QScreen* s : QGuiApplication::screens())
        watchScreen(s);
    // Закончили печатать в «Заметках» и т.п.: окно было активным и поднялось — вернуть под остальные
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this] { QTimer::singleShot(0, this, &DeskLayer::settleAll); });
}

DeskLayer::~DeskLayer()
{
    g_onForeground = nullptr;
    g_onPaper = nullptr;
    if (m_hook)
        UnhookWinEvent(HWINEVENTHOOK(m_hook));
    if (m_beacon)
        DestroyWindow(HWND(m_beacon));
    for (const Card& c : std::as_const(m_cards))
        delete c.w.data();
    if (g_layer == this)
        g_layer = nullptr;
}

void DeskLayer::watchScreen(QScreen* s)
{
    connect(s, &QScreen::geometryChanged, &m_rescreen, qOverload<>(&QTimer::start));
    connect(s, &QScreen::logicalDotsPerInchChanged, &m_rescreen, qOverload<>(&QTimer::start));
}

WidgetBase* DeskLayer::widget(const QString& id) const
{
    return m_cards.value(id).w;
}

QRect DeskLayer::usable(const QScreen* s) const
{
    return StartWindow::menuArea(s);   // Qt в процессе «наготове» может не знать о месте нашей панели
}

WidgetBase* DeskLayer::ensure(const QString& id)
{
    if (WidgetBase* w = widget(id))
        return w;
    const WidgetInfo* info = WidgetRegistry::find(id);
    if (!info || !allowed(id))
        return nullptr;
    WidgetBase* w = info->create(nullptr);
    if (m_offscreen)
        w->setAttribute(Qt::WA_DontShowOnScreen);
    w->setDesk(true);
    Card c;
    c.w = w;
    if (auto* pw = qobject_cast<PlayerWidget*>(w))
    {
        c.media = new MediaPlayer(pw);
        c.media->setWindowShown(true);
        MediaPlayer* media = c.media;
        connect(media, &MediaPlayer::availabilityChanged, pw, [pw, media] { pw->attach(media); });
        pw->attach(media);
    }
    m_cards.insert(id, c);
    connect(w, &WidgetBase::introStep, this, [w] { w->setWindowOpacity(w->opacityFactor()); });
    connect(w, &WidgetBase::preferredSizeChanged, this, [this, id] {
        QTimer::singleShot(0, this, [this, id] {
            const auto c = m_cards.find(id);
            if (c != m_cards.end() && c->w && c->screen)
                for (const DeskItem& i : std::as_const(Settings::get().desktopWidgets))
                    if (i.id == id)
                        place(i, *c);
        });
    });
    // Записи буфера: вставлять некуда (окно, где был курсор, неизвестно) — просто кладём в буфер
    if (auto* cw = qobject_cast<ClipboardWidget*>(w))
        connect(cw, &ClipboardWidget::pasteRequested, this, [](const ClipboardStore::Entry& entry) { ClipboardStore::putToClipboard(entry); });
    connect(w, &WidgetBase::menuRequested, this, [this](const QString& wid, const QPoint& at) { menuFor(wid, at); });
    connect(w, &FloatingPanel::busyChanged, this, [this, id](bool busy) {
        if (!busy)
            return;
        QList<QRect> others;
        for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
            if (it.key() != id && it->w && it->w->isVisible())
                others << it->w->geometry();
        if (WidgetBase* me = widget(id))
            me->setDeskNeighbours(others);
        requestWallpaper();   // пока тянут, обои подгрузятся — после отпускания фон встанет сразу
    });
    connect(w, &FloatingPanel::dragFinished, this, [this, id] { saveGeometry(id, false); });
    connect(w, &FloatingPanel::resizeFinished, this, [this, id] { saveGeometry(id, true); });
    // Двойной щелчок сверху — строка или карточка
    connect(w, &WidgetBase::foldToggleRequested, this, [this, id] { setRow(id, !widget(id)->isRow()); }, Qt::QueuedConnection);
    // Тянут за угол: ниже середины между строкой и карточкой — строка, выше — карточка; вид меняется прямо под рукой
    w->deskSize = [w](const QSize& want) {
        const bool row = looksRow(want.height(), w->minSize().height());
        w->setRow(row);
        return row ? w->rowSize() : want.expandedTo(w->minSize());
    };
    return w;
}

void DeskLayer::drop(const QString& id)
{
    const Card c = m_cards.take(id);
    if (!c.w)
        return;
    c.w->fadeOutAndHide();
    QTimer::singleShot(400, c.w, &QObject::deleteLater);
}

void DeskLayer::reload()
{
    m_sizes.clear();   // размеры могли поменяться в настройках
    if (m_storeOnly)
        return;
    const QList<DeskItem> items = Settings::get().desktopWidgets;
    const QStringList now = m_cards.keys();
    for (const QString& id : now)
        if (std::none_of(items.cbegin(), items.cend(), [&](const DeskItem& i) { return i.id == id; }))
            drop(id);
    if (!m_offscreen && !items.isEmpty() && !m_beacon)
    {
        WNDCLASSW k{};
        k.lpfnWndProc = beaconProc;
        k.hInstance = GetModuleHandleW(nullptr);
        k.lpszClassName = L"StartMenuDeskBeacon";
        RegisterClassW(&k);
        m_beacon = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, k.lpszClassName, L"", WS_POPUP | WS_DISABLED, 0, 0, 0, 0, nullptr, nullptr, k.hInstance, nullptr);
        SetWindowPos(HWND(m_beacon), HWND_BOTTOM, 0, 0, 0, 0, ZOnly);
        g_onForeground = [this] { onForeground(); };
        g_onPaper = [this] { QTimer::singleShot(700, this, &DeskLayer::requestWallpaper); };   // Windows ещё проявляет новую картинку
        m_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, foregroundProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    }
    if (const auto it = std::find_if(items.cbegin(), items.cend(), [](const DeskItem& i) { return !i.placed; }); it != items.cend() && allowed(it->id))
    {
        // Положили из меню панели или из настроек — подбираем свободное место (запись вызовет reload ещё раз)
        const DeskItem item = *it;
        QScreen* s = QGuiApplication::primaryScreen();
        QList<QRect> busy;
        for (const Card& c : std::as_const(m_cards))
            if (c.w && c.w->isVisible())
                busy << c.w->geometry();
        const QSize set = Settings::get().widgetCfg(item.id).size;
        QSize sz;
        if (!item.row)
            sz = sizeFor(item.id);
        else
        {
            const std::unique_ptr<WidgetBase> probe(WidgetRegistry::find(item.id)->create(nullptr));
            probe->setDesk(true);
            probe->setRow(true);
            sz = probe->rowSize();
        }
        const QPoint at = freeSpot(usable(s), sz, busy) - s->geometry().topLeft();
        edit([&](QList<DeskItem>& l) {
            for (DeskItem& i : l)
                if (i.id == item.id)
                {
                    i.placed = true;
                    i.pos = at;
                    if (!i.row)
                        i.size = set.expandedTo(QSize(0, 0));
                    i.screen = keyOf(s);
                    i.primary = true;
                }
        });
        return;
    }
    const auto screens = QGuiApplication::screens();
    QList<ScreenKey> keys;
    for (const QScreen* s : screens)
        keys.append({keyOf(s), s == QGuiApplication::primaryScreen()});
    for (const DeskItem& item : items)
    {
        WidgetBase* w = ensure(item.id);
        if (!w)
            continue;
        Card& c = m_cards[item.id];
        const int si = screenFor(item, keys);
        c.screen = si < 0 ? nullptr : screens[si];
        if (!c.screen)
        {
            w->hide();
            continue;
        }
        w->settingsReloaded();
        const QRect was = w->isVisible() ? w->geometry() : QRect();
        place(item, c);
        if (m_started && w->pos() != was.topLeft() && !w->isBusy())
            flash(item.id);   // положили или передвинули с панели
    }
    m_started = true;
    if (m_cards.isEmpty() || m_offscreen)
        m_tick.stop();
    else if (!m_tick.isActive())
        m_tick.start();
    if (!m_cards.isEmpty())
        requestWallpaper();
}

void DeskLayer::place(const DeskItem& item, Card& c)
{
    WidgetBase* w = c.w;
    if (w->isBusy())
        return;
    const QRect avail = usable(c.screen);
    w->setRow(item.row);
    QSize sz = w->defaultSize();
    if (item.size.width() > 0)
        sz.setWidth(item.size.width());
    if (item.size.height() > 0)
        sz.setHeight(item.size.height());
    sz = item.row ? w->rowSize() : sz.expandedTo(w->minSize());
    const QRect geo = placeOn(item.pos, sz, c.screen->geometry(), avail);
    c.top = item.top;
    if (const QString css = StartWindow::menuCss(); css != w->styleSheet())
        w->setStyleSheet(css);
    w->setSizeLimits(QSize(64, WidgetBase::RowHeight), avail.size());   // меньше карточки — станет строкой (deskSize)
    w->setPlan(3, geo);
    w->setFreeDrag(!item.fixed);
    w->setResizable(!item.fixed && (item.row || w->resizable()));
    w->setGeometry(geo);
    if (!w->isVisible())
    {
        w->setWindowOpacity(WidgetBase::animationsEnabled() ? 0.0 : 1.0);
        w->show();
        w->setWindowOpacity(w->opacityFactor());
    }
    else
    {
        w->abortFade(false);
        w->applyEffect();
        w->setWindowOpacity(w->opacityFactor());
    }
    if (c.asleep)
        w->setAsleep(true);
    settle(c);
    applyBackdrop(c);
    w->update();
}

// ---------- настройки ----------

bool DeskLayer::write(const std::function<void(QList<DeskItem>&)>& change, bool fromPanel)
{
    {
        const FileLock lock;   // свежий файл: его мог поменять другой процесс
        Settings::get().load();
        if (Settings::get().loadFailed)
            return false;
        change(Settings::get().desktopWidgets);
        Settings::get().save();
    }
    if (qEnvironmentVariableIsEmpty("STARTMENU_SETTINGS_FILE"))
        for (const wchar_t* name : {L"Local\\StartMenu.App.SettingsReload", L"Local\\StartMenu.App.HostReload", L"Local\\StartMenu.App.MenuReload"})
        {
            if (!fromPanel && wcsstr(name, L"MenuReload"))
                continue;   // меню — это мы сами
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
            {
                SetEvent(ev);
                CloseHandle(ev);
            }
        }
    return true;
}

void DeskLayer::edit(const std::function<void(QList<DeskItem>&)>& change)
{
    if (write(change, false))
        reload();
}

bool DeskLayer::isStored(const QString& id)
{
    QFile f(Settings::filePath());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonArray l = QJsonDocument::fromJson(f.readAll()).object()[QStringLiteral("desktopWidgets")].toArray();
    return std::any_of(l.cbegin(), l.cend(), [&](const QJsonValue& v) { return v[QStringLiteral("id")].toString() == id; });
}

void DeskLayer::storeRow(const QString& id, const QPoint* corner)
{
    if (!allowed(id))
        return;
    const QScreen* s = corner ? QGuiApplication::screenAt(*corner + QPoint(20, 20)) : nullptr;
    if (!s)
        s = QGuiApplication::primaryScreen();
    write([&](QList<DeskItem>& l) {
        auto it = std::find_if(l.begin(), l.end(), [&](const DeskItem& i) { return i.id == id; });
        if (it == l.end())
        {
            DeskItem item;
            item.id = id;
            it = l.insert(l.end(), item);
        }
        it->row = true;
        it->placed = corner != nullptr;
        it->screen = keyOf(s);
        it->primary = s == QGuiApplication::primaryScreen();
        if (corner)
            it->pos = *corner - s->geometry().topLeft();
    }, true);
}

void DeskLayer::removeStored(const QString& id)
{
    write([&](QList<DeskItem>& l) { l.removeIf([&](const DeskItem& i) { return i.id == id; }); }, true);
}

void DeskLayer::setRow(const QString& id, bool row)
{
    edit([&](QList<DeskItem>& l) {
        for (DeskItem& i : l)
            if (i.id == id && !i.fixed)
                i.row = row;
    });
}

void DeskLayer::toggle(const QString& id, QScreen* on)
{
    if (!allowed(id))
        return;
    if (Settings::get().onDesktop(id))
    {
        edit([&](QList<DeskItem>& l) { l.removeIf([&](const DeskItem& i) { return i.id == id; }); });
        return;
    }
    if (!on)
        on = QGuiApplication::primaryScreen();
    QList<QRect> busy;
    for (const Card& c : std::as_const(m_cards))
        if (c.w && c.w->isVisible())
            busy << c.w->geometry();
    const QSize sz = sizeFor(id);
    put(id, QRect(freeSpot(usable(on), sz, busy), sz));
}

QSize DeskLayer::sizeFor(const QString& id)
{
    if (const WidgetBase* w = widget(id); w && !w->isRow())
        return w->size();
    if (const auto it = m_sizes.constFind(id); it != m_sizes.cend())
        return *it;
    const std::unique_ptr<WidgetBase> probe(WidgetRegistry::find(id)->create(nullptr));   // размер знает только сам виджет
    probe->setDesk(true);
    QSize sz = probe->defaultSize();
    const QSize set = Settings::get().widgetCfg(id).size;   // у меню растянули — и на столе такой же
    if (set.width() > 0)
        sz.setWidth(set.width());
    if (set.height() > 0)
        sz.setHeight(set.height());
    return m_sizes[id] = sz.expandedTo(probe->minSize());
}

QRect DeskLayer::dropRect(const QString& id, const QPoint& corner, const QPoint& cursor)
{
    if (!allowed(id))
        return {};
    const QScreen* s = QGuiApplication::screenAt(cursor);
    if (!s)
        s = QGuiApplication::primaryScreen();
    return placeOn(corner - s->geometry().topLeft(), sizeFor(id), s->geometry(), usable(s));
}

void DeskLayer::put(const QString& id, const QRect& at)
{
    if (!allowed(id))
        return;
    const QScreen* s = QGuiApplication::screenAt(at.center());
    if (!s)
        s = QGuiApplication::primaryScreen();
    const QSize set = Settings::get().widgetCfg(id).size;
    edit([&](QList<DeskItem>& l) {
        auto it = std::find_if(l.begin(), l.end(), [&](const DeskItem& i) { return i.id == id; });
        if (it == l.end())
        {
            DeskItem item;
            item.id = id;
            item.size = set.expandedTo(QSize(0, 0));
            it = l.insert(l.end(), item);
        }
        it->screen = keyOf(s);
        it->primary = s == QGuiApplication::primaryScreen();
        it->pos = at.topLeft() - s->geometry().topLeft();
        it->row = false;   // из меню вытаскивают карточку
        it->placed = true;
    });
    flash(id);
}

// Положили туда, где стол закрыт окном: пару секунд карточка видна поверх, потом уходит под окна
void DeskLayer::flash(const QString& id)
{
    if (const auto it = m_cards.find(id); it != m_cards.end())
    {
        it->flash = true;
        settle(*it);
        QTimer::singleShot(2000, this, [this, id] {
            if (const auto c = m_cards.find(id); c != m_cards.end())
            {
                c->flash = false;
                settle(*c);
            }
        });
    }
}

void DeskLayer::saveGeometry(const QString& id, bool size)
{
    WidgetBase* w = widget(id);
    if (!w)
        return;
    const QRect geo = w->geometry();
    QScreen* s = QGuiApplication::screenAt(geo.center());
    if (!s)
        s = QGuiApplication::primaryScreen();
    edit([&](QList<DeskItem>& l) {
        for (DeskItem& i : l)
            if (i.id == id)
            {
                i.screen = keyOf(s);
                i.primary = s == QGuiApplication::primaryScreen();
                i.pos = geo.topLeft() - s->geometry().topLeft();
                if (size)
                    i.row = w->isRow();
                if (size && !i.row)   // у строки размер — по содержимому, а карточка помнит свой
                    i.size = geo.size();
            }
    });
}

void DeskLayer::menuFor(const QString& id, const QPoint& global)
{
    WidgetBase* w = widget(id);
    if (!w)
        return;
    DeskItem cur;
    for (const DeskItem& i : std::as_const(Settings::get().desktopWidgets))
        if (i.id == id)
            cur = i;
    QMenu menu(w);
    WidgetOptions::addTop(menu, w);
    QAction* row = menu.addAction(TXT("Строка"));
    QAction* card = menu.addAction(TXT("Карточка"));
    for (QAction* a : {row, card})
    {
        a->setCheckable(true);
        a->setChecked((a == row) == cur.row);
    }
    menu.addSeparator();
    QAction* top = menu.addAction(TXT("Поверх окон"));
    top->setCheckable(true);
    top->setChecked(cur.top);
    QAction* fixed = menu.addAction(TXT("Не двигать"));
    fixed->setCheckable(true);
    fixed->setChecked(cur.fixed);
    QAction* reset = cur.size.isEmpty() || cur.row ? nullptr : menu.addAction(TXT("Обычный размер"));
    menu.addSeparator();
    QAction* settings = menu.addAction(TXT("Настройки виджета…"));
    QAction* remove = menu.addAction(TXT("Убрать со стола"));
    const QPointer<DeskLayer> self(this);
    const QAction* chosen = menu.exec(global);
    if (!self || !chosen)
        return;
    const auto change = [&](const std::function<void(DeskItem&)>& f) {
        edit([&](QList<DeskItem>& l) {
            for (DeskItem& i : l)
                if (i.id == id)
                    f(i);
        });
    };
    if (chosen == row || chosen == card)
        change([&](DeskItem& i) { i.row = chosen == row; });
    else if (chosen == top)
        change([](DeskItem& i) { i.top = !i.top; });
    else if (chosen == fixed)
        change([](DeskItem& i) { i.fixed = !i.fixed; });
    else if (chosen == reset)
        change([](DeskItem& i) { i.size = {}; });
    else if (chosen == settings)
        WinShell::startSelf({QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("widgets.") + id});
    else if (chosen == remove)
        toggle(id, nullptr);
}

// Наши окна не берут фокус, поэтому Windows не сообщила бы меню о клике мимо него: на время меню делаем активным его само
bool DeskLayer::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::Show && !m_offscreen)
        if (auto* menu = qobject_cast<QMenu*>(o); menu && menu->parentWidget())
            if (auto* w = qobject_cast<WidgetBase*>(menu->parentWidget()->window()); w && w->isDesk())
            {
                QPointer<QMenu> m(menu);
                QTimer::singleShot(0, this, [m] {
                    if (m && m->isVisible())
                        SetForegroundWindow(HWND(m->winId()));
                });
                auto* watch = new QTimer(menu);
                connect(watch, &QTimer::timeout, menu, [m, watch] {
                    if (m && m->isVisible() && WinShell::foregroundIsOurs())
                        return;
                    watch->deleteLater();
                    if (m && m->isVisible())
                        m->close();
                });
                watch->start(150);
            }
    return QObject::eventFilter(o, e);
}

// ---------- фон ----------

void DeskLayer::applyBackdrop(Card& c)
{
    if (!c.w || !c.screen || c.w->isBusy())
        return;
    if (!Settings::get().grabsBackdrop())
    {
        c.w->dropBackdrop();
        return;
    }
    const QImage paper = m_paper.value(keyOf(c.screen));
    if (paper.isNull())
        return;
    const QRect sg = c.screen->geometry();
    const qreal dpr = c.screen->devicePixelRatio();
    constexpr int Around = 60;   // запас: размытию и кромке стекла нужны точки за краем
    const QRect want = c.w->geometry().adjusted(-Around, -Around, Around, Around).intersected(sg);
    QImage cut = paper.copy(QRect((QPointF(want.topLeft() - sg.topLeft()) * dpr).toPoint(), (QSizeF(want.size()) * dpr).toSize()));
    cut.setDevicePixelRatio(dpr);
    c.w->setBackdropImage(cut, want.topLeft());
}

void DeskLayer::requestWallpaper()
{
    if (m_offscreen || m_cards.isEmpty() || !Settings::get().grabsBackdrop())
        return;
    if (m_paperBusy)
    {
        m_paperAgain = true;
        return;
    }
    QList<QPair<QString, QRect>> want;
    for (const Card& c : std::as_const(m_cards))
        if (c.screen)
            if (const QPair<QString, QRect> k(keyOf(c.screen), nativeRect(c.screen)); !want.contains(k))
                want.append(k);
    m_paperBusy = true;
    const QPointer<DeskLayer> self(this);
    QThreadPool::globalInstance()->start([self, want] {   // разбор большой картинки — десятки мс, меню ждать не должно
        QHash<QString, QImage> out;
        const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IDesktopWallpaper* dw = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dw))) && dw)
        {
            for (const auto& [key, rect] : want)
                out.insert(key, renderPaper(dw, rect));
            dw->Release();
        }
        if (SUCCEEDED(init))
            CoUninitialize();
        QMetaObject::invokeMethod(qApp, [self, out] {
            if (!self)
                return;
            self->m_paperBusy = false;
            self->m_paper = out;
            self->m_dropPaper.start();
            for (Card& c : self->m_cards)
                self->applyBackdrop(c);
            if (std::exchange(self->m_paperAgain, false))
                self->requestWallpaper();
        }, Qt::QueuedConnection);
    });
}

// ---------- стопка окон Windows ----------

void DeskLayer::settle(Card& c)
{
    if (m_offscreen || !c.w || !c.w->isVisible())
        return;
    const HWND h = HWND(c.w->winId());
    const HWND fg = GetForegroundWindow();
    if (h == fg)
        return;   // в нём печатают
    if (c.top || c.flash)
    {
        // Над игрой или видео на весь экран не висим
        RECT r{};
        wchar_t cls[32] = {};
        GetClassNameW(fg, cls, 32);
        const bool shell = wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0;
        const bool full = !c.flash && !shell && fg && c.screen && GetWindowRect(fg, &r)
                          && WinShell::coversScreen(QRect(r.left, r.top, r.right - r.left, r.bottom - r.top), nativeRect(c.screen));
        const bool isTop = GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST;
        if (full && isTop)
        {
            SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, ZOnly);
            SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, ZOnly);
        }
        else if (!full && !isTop)
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, ZOnly);
        return;
    }
    if (m_raised)
    {
        // Стол поднят над обычными окнами — встаём сразу над ним, но под всем, что «поверх всех» (панель, меню)
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, ZOnly);
        for (HWND w = deskHost(); (w = GetWindow(w, GW_HWNDPREV));)
            if (w != h && (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST) && SetWindowPos(h, w, 0, 0, 0, 0, ZOnly))
                break;
        return;
    }
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, ZOnly);
    SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, ZOnly);
}

void DeskLayer::settleAll()
{
    for (Card& c : m_cards)
        settle(c);
}

void DeskLayer::checkRaised()
{
    const HWND host = deskHost();
    if (!m_beacon || !host)
        return;
    // Стол выше маячка — его подняли. От маячка вверх идти недалеко: он внизу
    bool raised = false;
    for (HWND w = HWND(m_beacon); (w = GetWindow(w, GW_HWNDPREV));)
        if (w == host)
        {
            raised = true;
            break;
        }
    if (raised == m_raised)
        return;
    m_raised = raised;
    settleAll();
}

// О смене активного окна Windows сообщает раньше, чем переставит окна, — смотрим ещё несколько раз
void DeskLayer::onForeground()
{
    checkRaised();
    for (const int ms : {8, 30, 90, 250})
        QTimer::singleShot(ms, this, [this] {
            checkRaised();
            updateSleep(false);
        });
}

void DeskLayer::updateSleep(bool canSleep)
{
    if (m_offscreen || m_cards.isEmpty())
        return;
    struct Walk
    {
        QHash<HWND, int> cards;
        QList<ZWindow> stack;
    } walk;
    QList<Card*> cards;
    for (Card& c : m_cards)
        if (c.w && c.w->isVisible())
        {
            walk.cards.insert(HWND(c.w->winId()), int(cards.size()));
            cards << &c;
        }
    const bool locked = sessionLocked();
    if (!locked)
        EnumWindows([](HWND w, LPARAM lp) -> BOOL {   // сверху вниз
            auto* k = reinterpret_cast<Walk*>(lp);
            const int card = k->cards.value(w, -1);
            RECT r{};
            if (card >= 0)
                GetWindowRect(w, &r);
            else if (!hidesBelow(w) || FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)))   // без тени и невидимых полей
                return TRUE;
            k->stack.append({toRect(r), card});
            return TRUE;
        }, LPARAM(&walk));
    const QList<bool> covered = coveredCards(walk.stack, int(cards.size()));
    for (int i = 0; i < cards.size(); ++i)
    {
        Card& c = *cards[i];
        if (!covered[i] && !locked)
        {
            c.coveredTicks = 0;
            if (std::exchange(c.asleep, false))
                c.w->setAsleep(false);
        }
        else if (canSleep && !c.asleep && ++c.coveredTicks >= 4)   // 2 с подряд: окна часто мелькают
        {
            c.asleep = true;
            c.w->setAsleep(true);
        }
    }
}

void DeskLayer::tick()
{
    checkRaised();
    for (Card& c : m_cards)
        if (c.top)
            settle(c);
    updateSleep(true);
    if (++m_ticks % 60 == 0 && Settings::get().theme == 3 && Settings::get().wantsLight() != Theme::lightTheme())
        emit themeOutdated();
}
