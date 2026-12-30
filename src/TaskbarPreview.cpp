#include "TaskbarPreview.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include "Lang.h"
#include "Settings.h"
#include "Skin.h"
#include "Flyout.h"
#include "TaskbarWindow.h"
#include "Theme.h"

#include <QCursor>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTimer>
#include <QToolTip>
#include <QVariantAnimation>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

#include <windows.h>
#include <dwmapi.h>

namespace
{
    constexpr int CardW = 220;
    constexpr int TitleH = 24;
    constexpr int ThumbH = 124;
    constexpr int CardH = TitleH + ThumbH;
    constexpr int Pad = 8;
    constexpr int Cols = 5;
    constexpr int MaxCards = 10;
    constexpr int CloseS = 16;
    constexpr int IconS = 16;
    constexpr int LeaveMs = 250;

    int plateRadius() { return qBound(10, Theme::Radius, 18); }
    HWND toHwnd(quintptr h) { return reinterpret_cast<HWND>(h); }
}

TaskbarPreview::TaskbarPreview(QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAcceptDrops(true);
    m_dragClock.start();
    m_dragTimer = new QTimer(this);
    m_dragTimer->setSingleShot(true);
    m_dragTimer->setInterval(PanelDrag::HoldMs);
    connect(m_dragTimer, &QTimer::timeout, this, [this] {
        const int i = m_dragHold.key().toInt();
        if (isVisible() && !m_dragHold.key().isEmpty() && i >= 0 && i < m_cards.size())
            emit dragHeld(m_cards[i].e.hwnd);
    });
    setAttribute(Qt::WA_AlwaysShowToolTips); // подсказка у крестика, хотя окно никогда не активно
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);

    m_watch = new QTimer(this);
    m_watch->setInterval(100);
    connect(m_watch, &QTimer::timeout, this, &TaskbarPreview::onWatch);

    m_fade = new QVariantAnimation(this);
    m_fade->setDuration(TaskbarAnim::PreviewInMs);
    m_fade->setStartValue(0.0);
    m_fade->setEndValue(1.0);
    connect(m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_curT = v.toReal();
        const qreal e = TaskbarAnim::easeOutCubic(m_curT);
        setWindowOpacity(e);
        m_alpha = qBound(0, qRound(e * 255), 255);
        // проявление: выезд вверх на 6 px; исчезновение: короткий сдвиг вниз на 3 px
        move(m_basePos.x(), m_basePos.y() + qRound(TaskbarAnim::previewShift(!m_closing, m_curT)));
        applyAllThumbs(true); // миниатюры DWM не подчиняются windowOpacity — проявляем их сами
    });
    connect(m_fade, &QVariantAnimation::finished, this, [this] {
        if (m_closing)
        {
            m_closing = false;
            hide();
        }
    });

    m_morph = new QVariantAnimation(this);
    m_morph->setDuration(270); // 90 мс гаснет закрытая карточка, затем 180 мс съезжают соседи и сжимается окно
    m_morph->setStartValue(0.0);
    m_morph->setEndValue(1.0);
    connect(m_morph, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { morphStep(v.toReal()); });
    connect(m_morph, &QVariantAnimation::finished, this, [this] { finishMorph(); });

    m_peekTimer = new QTimer(this);
    m_peekTimer->setSingleShot(true);
    connect(m_peekTimer, &QTimer::timeout, this, [this] { peekNow(m_peekWant); });

    applyWindowStyle();
}

TaskbarPreview::~TaskbarPreview()
{
    peekNow(0);
    unregisterThumbs();
}

void TaskbarPreview::applyWindowStyle()
{
    const HWND h = reinterpret_cast<HWND>(winId());
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    const LONG_PTR want = ex | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (want != ex)
        SetWindowLongPtrW(h, GWL_EXSTYLE, want);
    const BOOL keep = TRUE; // пока показываем чужое окно, сами остаёмся на месте
    DwmSetWindowAttribute(h, DWMWA_EXCLUDED_FROM_PEEK, &keep, sizeof(keep));
}

QImage TaskbarPreview::snapshot()
{
    TaskbarPreview w;
    for (const QString& t : {QStringLiteral("Документ"), QStringLiteral("Проект с длинным названием окна"), QStringLiteral("Заметки")})
    {
        QPixmap icon(32, 32);
        icon.fill(QColor(70, 130, 230));
        Card c;
        c.e = {0, t, icon};
        c.useIcon = true;
        w.m_cards.append(c);
    }
    w.layoutCards();
    w.setFixedSize(w.m_size);
    w.m_hover = 1;
    QImage img(w.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    w.render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}

bool TaskbarPreview::containsCursor() const
{
    return isVisible() && frameGeometry().contains(QCursor::pos());
}

void TaskbarPreview::layoutCards()
{
    const int n = int(m_cards.size());
    const int cols = qMin(n, Cols);
    const int rows = (n + Cols - 1) / Cols;
    for (int i = 0; i < n; ++i)
        cardGeom(m_cards[i], QRect(Pad + (i % Cols) * (CardW + Pad), Pad + (i / Cols) * (CardH + Pad), CardW, CardH));
    m_size = QSize(Pad + cols * (CardW + Pad), Pad + rows * (CardH + Pad));
}

void TaskbarPreview::cardGeom(Card& c, const QRect& r)
{
    c.rect = r;
    c.close = QRect(r.left() + CardW - Pad - CloseS, r.top() + (TitleH - CloseS) / 2, CloseS, CloseS);
    c.thumb = QRect(r.left() + Pad, r.top() + TitleH, CardW - 2 * Pad, ThumbH - Pad);
}

void TaskbarPreview::removeWindow(quintptr hwnd)
{
    int i = -1;
    for (int k = 0; k < m_cards.size() && i < 0; ++k)
        if (m_cards[k].e.hwnd == hwnd)
            i = k;
    if (m_peekOn == hwnd || m_peekWant == hwnd)
    {
        m_peekTimer->stop();
        m_peekWant = 0;
        peekNow(0);
    }
    if (i < 0 || m_closing || !isVisible())
        return;
    if (m_cards.size() == 1)
    {
        hideNow(); // последняя карточка: превью гаснет целиком
        return;
    }
    finishMorph();
    if (m_fade->state() == QAbstractAnimation::Running) // ещё проявлялось: сразу в конечное
    {
        m_fade->stop();
        m_curT = 1;
        m_alpha = 255;
        setWindowOpacity(1.0);
        move(m_basePos);
    }
    m_hover = -1;
    m_hoverClose = false;
    m_pressCard = -1;
    QToolTip::hideText();
    m_morphFrom.clear();
    for (int k = 0; k < m_cards.size(); ++k)
        if (k != i)
            m_morphFrom.append(m_cards[k].rect);
    Card gone = m_cards.takeAt(i);
    m_morphFromSize = m_size;
    m_morphFromPos = m_basePos;
    layoutCards();
    m_morphTo.clear();
    for (const Card& c : std::as_const(m_cards))
        m_morphTo.append(c.rect);
    if (!animated())
    {
        if (gone.dwm)
            DwmUnregisterThumbnail(static_cast<HTHUMBNAIL>(gone.dwm));
        finishMorph();
        return;
    }
    m_gone.append(gone);
    m_goneOrigin.append(m_basePos);
    m_morph->stop();
    m_morph->start();
}

void TaskbarPreview::morphStep(qreal t)
{
    // Последовательно: сначала карточка растворяется при прежнем размере окна, потом окно сжимается — оно не срезает карточку
    constexpr qreal Split = 90.0 / 270.0;
    const qreal e = TaskbarAnim::easeOutCubic(TaskbarAnim::clamp01((t - Split) / (1 - Split)));
    const QSize sz(qRound(TaskbarAnim::lerp(m_morphFromSize.width(), m_size.width(), e)), qRound(TaskbarAnim::lerp(m_morphFromSize.height(), m_size.height(), e)));
    const QPoint to = placeFor(m_anchor, m_size);
    const QPoint pos(qRound(TaskbarAnim::lerp(m_morphFromPos.x(), to.x(), e)), qRound(TaskbarAnim::lerp(m_morphFromPos.y(), to.y(), e)));
    for (int k = 0; k < m_cards.size() && k < m_morphFrom.size() && k < m_morphTo.size(); ++k)
        cardGeom(m_cards[k], TaskbarAnim::lerpRect(QRectF(m_morphFrom[k]), QRectF(m_morphTo[k]), e).toRect());
    // Уходящая гаснет до того, как съезжают соседи, и стоит на своём месте экрана
    for (int g = 0; g < m_gone.size(); ++g)
    {
        Card& c = m_gone[g];
        c.fade = 1 - TaskbarAnim::clamp01(t / Split);
        const QPoint sh = m_goneOrigin[g] - pos;
        cardGeom(c, QRect(c.rect.topLeft() + sh, c.rect.size()));
        m_goneOrigin[g] = pos;
    }
    m_basePos = pos;
    setFixedSize(sz);
    setGeometry(QRect(pos, sz));
    for (Card& c : m_gone)
        applyThumb(c, true);
    applyAllThumbs(true);
    update();
}

void TaskbarPreview::finishMorph()
{
    if (m_morph && m_morph->state() == QAbstractAnimation::Running)
        m_morph->stop();
    for (Card& c : m_gone)
        if (c.dwm)
        {
            DwmUnregisterThumbnail(static_cast<HTHUMBNAIL>(c.dwm));
            c.dwm = nullptr;
        }
    m_gone.clear();
    m_goneOrigin.clear();
    if (m_morphTo.isEmpty())
        return;
    for (int k = 0; k < m_cards.size() && k < m_morphTo.size(); ++k)
        cardGeom(m_cards[k], m_morphTo[k]);
    m_morphFrom.clear();
    m_morphTo.clear();
    if (!isVisible() || m_cards.isEmpty())
        return;
    const QPoint pos = placeFor(m_anchor, m_size);
    m_basePos = pos;
    setFixedSize(m_size);
    setGeometry(QRect(pos, m_size));
    applyAllThumbs(true);
    update();
}

QPoint TaskbarPreview::placeFor(const QRect& anchor, const QSize& size) const
{
    int x = anchor.center().x() - size.width() / 2;
    int y = anchor.top() - 8 - size.height();
    const bool down = Settings::get().panelTop();
    if (down)
        y = anchor.bottom() + 1 + 8;
    const QScreen* s = QGuiApplication::screenAt(anchor.center());
    if (!s)
        s = QGuiApplication::primaryScreen();
    if (s && Settings::get().panelSide())
        return Flyout::asidePos(anchor, size, s->availableGeometry(), 8);
    if (s)
    {
        const QRect g = s->geometry();
        const QRect a = s->availableGeometry();
        x = qMax(g.left() + 4, qMin(x, g.right() + 1 - size.width() - 4));
        if (!down)
            y = qMax(qMax(a.top(), g.top()) + 4, y); // не помещается по высоте — прижимаем к верху экрана
    }
    return QPoint(x, y);
}

bool TaskbarPreview::animated() const
{
    return !Settings::get().noMotion && Theme::motion();
}

void TaskbarPreview::showFor(const QList<Entry>& windows, const QRect& anchorGlobal)
{
    finishMorph(); // карточка ещё уезжала — сразу в конечное
    m_anchor = anchorGlobal;
    if (m_closing) // курсор вернулся, пока превью гасло: оставляем его на месте
    {
        m_closing = false;
        m_fade->stop();
        m_curT = 1;
        setWindowOpacity(1.0);
        m_alpha = 255;
        move(m_basePos);
    }
    QList<Entry> list;
    for (const Entry& e : windows)
    {
        if (e.hwnd == 0 || !IsWindow(toHwnd(e.hwnd)))
            continue; // окно уже закрылось, а список панели ещё не обновился
        list.append(e);
        if (int(list.size()) >= MaxCards)
            break;
    }
    if (list.isEmpty())
    {
        hideNow();
        return;
    }

    const bool wasVisible = isVisible();
    bool same = wasVisible && list.size() == m_cards.size();
    for (qsizetype i = 0; same && i < list.size(); ++i)
        same = list[i].hwnd == m_cards[i].e.hwnd;

    if (same)
    {
        // Тот же набор окон: обновляем только заголовки и значки
        bool changed = false;
        for (qsizetype i = 0; i < list.size(); ++i)
        {
            Card& c = m_cards[i];
            if (c.e.title != list[i].title || c.e.icon.cacheKey() != list[i].icon.cacheKey())
                changed = true;
            c.e = list[i];
        }
        if (changed)
            update();
    }
    else
    {
        unregisterThumbs();
        m_cards.clear();
        m_dragHold.clear();
        for (const Entry& e : list)
        {
            Card c;
            c.e = e;
            m_cards.append(c);
        }
        m_hover = -1;
        m_hoverClose = false;
        m_pressCard = -1;
        layoutCards();
    }

    const QPoint pos = placeFor(anchorGlobal, m_size);
    if (!same || pos != m_basePos || size() != m_size)
    {
        setFixedSize(m_size);
        setGeometry(QRect(pos, m_size));
    }
    m_basePos = pos;
    m_leftSent = false;
    m_outSince.invalidate();

    if (!wasVisible)
    {
        m_entered = false;
        const bool animate = animated();
        m_alpha = animate ? 0 : 255;
        m_curT = animate ? 0 : 1;
        setWindowOpacity(animate ? 0.0 : 1.0);
        if (animate)
            move(m_basePos + Settings::get().panelOut() * TaskbarAnim::PreviewShiftPx);
        m_glass = {};
        if (const QScreen* scr = QGuiApplication::screenAt(anchorGlobal.center()); scr && lookForSettings(Settings::get()).glass)
        {
            // Сразу во всю ширину: между кнопками превью ездит, не прячась, и снять экран без него уже нельзя
            const QRect sg = scr->geometry();
            m_glass.grab(Settings::get().panelSide() ? QRect(pos.x(), sg.y(), m_size.width(), sg.height()) : QRect(sg.x(), pos.y(), sg.width(), m_size.height()), 60);
        }
        m_pane.grab(QRect(pos, m_size)); // снимок всего экрана: превью ездит между кнопками, не прячась
        MenuPane::blur(this);
        show();
        registerThumbs();
        if (animate)
        {
            m_fade->stop();
            m_fade->setStartValue(0.0);
            m_fade->setEndValue(1.0);
            m_fade->setDuration(TaskbarAnim::PreviewInMs);
            m_fade->start();
        }
        m_watch->start();
    }
    else if (!same)
    {
        registerThumbs();
        update();
    }
}

void TaskbarPreview::hideNow()
{
    if (m_closing)
        return;
    m_peekTimer->stop();
    m_peekWant = 0;
    peekNow(0);
    if (!isVisible() || !animated())
    {
        m_fade->stop();
        hide(); // остальное делает hideEvent
        return;
    }
    // Быстрое исчезновение (Theme::Scale::PopOutMs): прозрачность и небольшой сдвиг вниз, потом hide()
    m_closing = true;
    m_fade->stop();
    m_fade->setStartValue(m_curT);
    m_fade->setEndValue(0.0);
    m_fade->setDuration(qMax(1, qRound(TaskbarAnim::PreviewOutMs * m_curT)));
    m_fade->start();
}

void TaskbarPreview::showEvent(QShowEvent* e)
{
    applyWindowStyle();
    QWidget::showEvent(e);
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void TaskbarPreview::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    m_peekTimer->stop();
    m_peekWant = 0;
    peekNow(0);
    finishMorph();
    m_closing = false;
    m_fade->stop();
    m_curT = 1;
    m_watch->stop();
    unregisterThumbs();
    m_cards.clear();
    m_hover = -1;
    m_pressCard = -1;
    setWindowOpacity(1.0);
    m_alpha = 255;
    QToolTip::hideText();
}

void TaskbarPreview::moveEvent(QMoveEvent* e)
{
    QWidget::moveEvent(e);
    applyAllThumbs(true); // экран мог смениться — другой масштаб
}

void TaskbarPreview::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    applyAllThumbs(true);
}

void TaskbarPreview::registerThumbs()
{
    const HWND dst = reinterpret_cast<HWND>(winId());
    for (Card& c : m_cards)
    {
        if (c.dwm)
            continue;
        HTHUMBNAIL t = nullptr;
        if (SUCCEEDED(DwmRegisterThumbnail(dst, toHwnd(c.e.hwnd), &t)) && t)
            c.dwm = t;
        else
            c.useIcon = true;
    }
    applyAllThumbs(true);
}

void TaskbarPreview::unregisterThumbs()
{
    for (Card& c : m_cards)
    {
        if (c.dwm)
        {
            DwmUnregisterThumbnail(static_cast<HTHUMBNAIL>(c.dwm));
            c.dwm = nullptr;
        }
        c.src = QSize();
    }
}

// Снимок свёрнутого окна: DWM для него кадра не даёт, пробуем PrintWindow(PW_RENDERFULLCONTENT)
// Кэш последних удачных снимков: свёрнутое окно показываем кадром, снятым, пока оно было развёрнуто
static QHash<quintptr, QPixmap>& snapCache()
{
    static QHash<quintptr, QPixmap> c;
    return c;
}

// Кадры хранятся и на диске: после перезапуска панели свёрнутое окно показать больше нечем
// Кадры живут только в памяти: на них бывает переписка и банк. Прежние версии писали их на диск — папку убираем
static void dropOldSnaps()
{
    static const bool once = [] {
        QDir(QString::fromLocal8Bit(qgetenv("LOCALAPPDATA")) + QStringLiteral("/StartMenu/cache/winsnap")).removeRecursively();
        return true;
    }();
    Q_UNUSED(once);
}

static void storeSnap(quintptr hwnd, const QImage& shot)
{
    QHash<quintptr, QPixmap>& cache = snapCache();
    if (cache.size() >= 40) // окон, которых уже нет, не держим
        cache.removeIf([](const auto& it) { return !IsWindow(reinterpret_cast<HWND>(it.key())); });
    cache.insert(hwnd, QPixmap::fromImage(shot));
}

// Готовые кадры из фонового потока ждут здесь; забирает их поток окна
struct SnapInbox
{
    std::mutex mutex;
    QList<std::pair<quintptr, QImage>> ready;
    std::atomic<bool> busy{false};
};
static SnapInbox& snapInbox()
{
    static auto* box = new SnapInbox; // не удаляем: поток может пережить выход из программы
    return *box;
}

static void takeSnaps()
{
    QList<std::pair<quintptr, QImage>> ready;
    {
        const std::lock_guard lock(snapInbox().mutex);
        ready.swap(snapInbox().ready);
    }
    for (const auto& [hwnd, img] : std::as_const(ready))
        storeSnap(hwnd, img);
}

static QPixmap loadSnap(quintptr hwnd)
{
    takeSnaps();
    return snapCache().value(hwnd);
}

static QImage grabWindow(HWND src)
{
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(src, &wp))
        return {};
    RECT rc = wp.rcNormalPosition;
    if (!IsIconic(src))
        GetWindowRect(src, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w < 40 || h < 40 || w > 8000 || h > 8000)
        return {};
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = SelectObject(dc, bmp);
    PatBlt(dc, 0, 0, w, h, BLACKNESS);
    const BOOL ok = PrintWindow(src, dc, 0x2); // PW_RENDERFULLCONTENT
    SelectObject(dc, old);
    QImage out;
    if (ok && !IsIconic(src)) // свернули, пока снимали, — кадр негодный
    {
        const QImage img = QImage::fromHBITMAP(bmp);
        // Чёрный кадр = окно ничего не отдало
        int total = 0, lit = 0;
        for (int y = 0; y < img.height(); y += qMax(1, img.height() / 24))
            for (int x = 0; x < img.width(); x += qMax(1, img.width() / 24))
            {
                ++total;
                if ((img.pixel(x, y) & 0xFFFFFF) > 0x0A0A0A)
                    ++lit;
            }
        if (total > 0 && lit * 100 / total >= 8)
            out = img.scaledToWidth(qMin(img.width(), 640), Qt::SmoothTransformation);
    }
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return out;
}

void TaskbarPreview::remember(quintptr hwnd, int everyMs)
{
    static QHash<quintptr, qint64> last;
    dropOldSnaps();
    const HWND src = toHwnd(hwnd);
    if (!src || !IsWindow(src) || !IsWindowVisible(src) || IsIconic(src) || IsHungAppWindow(src)) // зависшее окно подвесило бы и панель
        return;
    takeSnaps();
    const qint64 now = GetTickCount64();
    if (now - last.value(hwnd, 0) < everyMs)
        return;
    // Снимок ждёт чужое окно по 50–250 мс: в потоке панели на это время замирал бы текст песни
    if (snapInbox().busy.exchange(true))
        return; // занят прошлым — спросят ещё раз
    last.insert(hwnd, now);
    std::thread([hwnd, src] {
        const QImage img = grabWindow(src);
        SnapInbox& box = snapInbox();
        if (!img.isNull())
        {
            const std::lock_guard lock(box.mutex);
            box.ready.append({hwnd, img});
        }
        box.busy = false;
    }).detach();
}

void TaskbarPreview::applyThumb(Card& c, bool force)
{
    if (!c.dwm)
        return;
    const HWND src = toHwnd(c.e.hwnd);
    const HTHUMBNAIL t = static_cast<HTHUMBNAIL>(c.dwm);

    SIZE sz{};
    const bool ok = IsWindow(src) && SUCCEEDED(DwmQueryThumbnailSourceSize(t, &sz)) && sz.cx > 0 && sz.cy > 0;
    const bool useIcon = !ok; // свёрнутые тоже пробуем через DWM
    if (qEnvironmentVariableIsSet("SM_PREVIEW_LOG"))
        qWarning("preview hwnd=%llu iconic=%d ok=%d size=%ldx%ld", (unsigned long long)c.e.hwnd, int(IsIconic(src)), int(ok), sz.cx, sz.cy);
    const QSize srcSize = ok ? QSize(sz.cx, sz.cy) : QSize();
    if (!force && srcSize == c.src && useIcon == c.useIcon)
        return;
    if (useIcon != c.useIcon)
        update();
    c.src = srcSize;
    c.useIcon = useIcon;
    if (!c.snapTried && IsWindow(src))
    {
        c.snapTried = true;
        if (!IsIconic(src)) // окно видно — запоминаем кадр на случай, если его потом свернут
            remember(c.e.hwnd, 0);
        else
            c.snap = loadSnap(c.e.hwnd);
        update();
    }

    DWM_THUMBNAIL_PROPERTIES p{};
    p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
    p.opacity = static_cast<BYTE>(qBound(0, qRound(m_alpha * c.fade), 255));
    p.fVisible = useIcon ? FALSE : TRUE;
    p.fSourceClientAreaOnly = FALSE;

    // Область миниатюры в физических px клиента окна; исходное окно вписываем с сохранением пропорций
    const qreal dpr = devicePixelRatioF();
    const int ax = qRound(c.thumb.left() * dpr);
    const int ay = qRound(c.thumb.top() * dpr);
    const int aw = qMax(1, qRound(c.thumb.width() * dpr));
    const int ah = qMax(1, qRound(c.thumb.height() * dpr));
    int w = aw, h = ah;
    if (ok)
    {
        const double k = qMin(double(aw) / sz.cx, double(ah) / sz.cy);
        w = qMax(1, qRound(sz.cx * k));
        h = qMax(1, qRound(sz.cy * k));
    }
    const int x = ax + (aw - w) / 2;
    const int y = ay + (ah - h) / 2;
    p.rcDestination = RECT{x, y, x + w, y + h};
    DwmUpdateThumbnailProperties(t, &p);
}

void TaskbarPreview::applyAllThumbs(bool force)
{
    for (Card& c : m_cards)
        applyThumb(c, force);
}

void TaskbarPreview::onWatch()
{
    applyAllThumbs(false); // окно могли свернуть или растянуть
    // Окно закрылось (крестиком карточки или иначе): карточка уходит сразу, не дожидаясь ухода мыши
    for (const Card& c : std::as_const(m_cards))
        if (!IsWindow(toHwnd(c.e.hwnd)) || !IsWindowVisible(toHwnd(c.e.hwnd)))
        {
            removeWindow(c.e.hwnd);
            break;
        }

    if (containsCursor())
    {
        m_entered = true;
        m_leftSent = false;
        m_outSince.invalidate();
        return;
    }
    if (!m_entered || m_leftSent)
        return;
    if (!m_outSince.isValid())
        m_outSince.start();
    else if (m_outSince.elapsed() >= LeaveMs)
    {
        m_leftSent = true;
        emit leftPreview();
    }
}

int TaskbarPreview::cardAt(const QPoint& p) const
{
    for (int i = 0; i < m_cards.size(); ++i)
        if (m_cards[i].rect.contains(p))
            return i;
    return -1;
}

// Показ окна «как будто выбрали», по наведению на миниатюру: сами окна не трогаем, рисует DWM — тот же вызов у родной панели
// (dwmapi, № 113; им же пользуются другие замены панели). Нет такого вызова — просто ничего не происходит
void TaskbarPreview::peekNow(quintptr hwnd)
{
    if (hwnd == m_peekOn)
        return;
    using Fn = HRESULT(WINAPI*)(UINT on, HWND target, HWND caller, UINT kind, void* reserved);
    static const Fn fn = [] {
        const HMODULE m = GetModuleHandleW(L"dwmapi.dll");
        return m ? reinterpret_cast<Fn>(GetProcAddress(m, MAKEINTRESOURCEA(113))) : nullptr;
    }();
    if (!fn)
        return;
    constexpr UINT KindWindow = 3;
    const HWND me = internalWinId() ? reinterpret_cast<HWND>(internalWinId()) : nullptr;
    if (hwnd)
        fn(1, toHwnd(hwnd), me, KindWindow, nullptr);
    else
        fn(0, toHwnd(m_peekOn), me, KindWindow, nullptr);
    m_peekOn = hwnd;
}

void TaskbarPreview::peekAt(int card)
{
    constexpr int FirstMs = 150, NextMs = 30, BackMs = 120; // щель между карточками окно не гасит
    quintptr want = card >= 0 && card < m_cards.size() ? m_cards[card].e.hwnd : 0;
    if (want && (m_closing || !IsWindow(toHwnd(want)) || !containsCursor()))
        want = 0;
    if (want == m_peekWant && (m_peekTimer->isActive() || want == m_peekOn))
        return;
    m_peekWant = want;
    m_peekTimer->start(!want ? BackMs : m_peekOn ? NextMs : FirstMs);
}

void TaskbarPreview::setHover(int card, bool onClose)
{
    if (card == m_hover && onClose == m_hoverClose)
        return;
    m_hover = card;
    m_hoverClose = onClose;
    if (card >= 0)
        setCursor(Qt::PointingHandCursor);
    else
        unsetCursor();
    update();
}

// Перетаскивание над превью: сюда не бросают (курсор это показывает), но удержание над миниатюрой поднимает окно
void TaskbarPreview::dragOver(const QPoint& p)
{
    const int i = cardAt(p);
    setHover(i, false);
    if (!m_dragHold.set(i >= 0 ? QString::number(i) : QString(), m_dragClock.elapsed()))
        return;
    i >= 0 ? m_dragTimer->start() : m_dragTimer->stop();
}

void TaskbarPreview::dragEnd()
{
    m_dragTimer->stop();
    m_dragHold.clear();
    setHover(-1, false);
}

void TaskbarPreview::dragEnterEvent(QDragEnterEvent* e)
{
    dragOver(e->position().toPoint());
    e->setDropAction(Qt::IgnoreAction);
    e->accept();
}

void TaskbarPreview::dragMoveEvent(QDragMoveEvent* e)
{
    dragOver(e->position().toPoint());
    e->setDropAction(Qt::IgnoreAction);
    e->accept();
}

void TaskbarPreview::dragLeaveEvent(QDragLeaveEvent* e)
{
    dragEnd();
    e->accept();
}

void TaskbarPreview::dropEvent(QDropEvent* e)
{
    dragEnd();
    e->setDropAction(Qt::IgnoreAction);
    e->accept();
}

void TaskbarPreview::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint p = e->position().toPoint();
    const int i = cardAt(p);
    setHover(i, i >= 0 && m_cards[i].close.contains(p));
    peekAt(i);
    QWidget::mouseMoveEvent(e);
}

void TaskbarPreview::leaveEvent(QEvent* e)
{
    setHover(-1, false);
    peekAt(-1);
    QWidget::leaveEvent(e);
}

void TaskbarPreview::mousePressEvent(QMouseEvent* e)
{
    const QPoint p = e->position().toPoint();
    const int i = cardAt(p);
    m_pressCard = i;
    m_pressClose = i >= 0 && m_cards[i].close.contains(p);
    e->accept();
}

void TaskbarPreview::mouseReleaseEvent(QMouseEvent* e)
{
    const QPoint p = e->position().toPoint();
    const int i = cardAt(p);
    const int pressed = m_pressCard;
    const bool pressedClose = m_pressClose;
    m_pressCard = -1;
    e->accept();
    if (i < 0 || i != pressed)
        return;

    const quintptr h = m_cards[i].e.hwnd;
    if (e->button() == Qt::MiddleButton)
        emit closeRequested(h);
    else if (e->button() == Qt::LeftButton)
    {
        if (pressedClose && m_cards[i].close.contains(p))
            emit closeRequested(h);
        else if (!pressedClose)
        {
            emit windowChosen(h);   // сперва окно настоящим образом вперёд, потом снимаем показ — без мигания
            m_peekTimer->stop();
            m_peekWant = 0;
            peekNow(0);
        }
    }
}

bool TaskbarPreview::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        const auto* he = static_cast<QHelpEvent*>(e);
        const int i = cardAt(he->pos());
        if (i >= 0 && m_cards[i].close.contains(he->pos()))
            QToolTip::showText(he->globalPos(), TXT("Закрыть окно"), this, m_cards[i].close);
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

void TaskbarPreview::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const MenuPane::BrightText bright(true);
    const qreal rad = plateRadius();
    if (const QImage& face = m_glass.face(QRect(m_basePos, size()), rad); lookForSettings(Settings::get()).glass && !face.isNull())
    {
        p.setPen(Qt::NoPen);
        GlassPane::paint(p, QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), rad, face);
    }
    else
        m_pane.paint(p, rect(), QRect(m_basePos, size()));

    QFont f = font();
    f.setPixelSize(12);
    p.setFont(f);
    const QFontMetrics fm(f);

    // Уходящие карточки: гаснут под остальными (миниатюру DWM гасим через Card::fade)
    for (const Card& c : std::as_const(m_gone))
    {
        if (c.fade <= 0.01)
            continue;
        p.save();
        p.setOpacity(c.fade);
        if (!c.e.icon.isNull())
            p.drawPixmap(QRect(c.rect.left() + Pad, c.rect.top() + (TitleH - IconS) / 2, IconS, IconS), c.e.icon);
        const int tx = c.rect.left() + Pad + IconS + 6, tw = c.close.left() - 4 - tx;
        p.setPen(Theme::TextColor.color());
        p.drawText(QRect(tx, c.rect.top(), tw, TitleH), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(c.e.title, Qt::ElideRight, tw));
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TileBg.color());
        p.drawRoundedRect(c.thumb, 4, 4);
        p.restore();
    }
    for (int i = 0; i < m_cards.size(); ++i)
    {
        const Card& c = m_cards[i];
        const bool hot = i == m_hover;

        if (hot)
        {
            p.setPen(Qt::NoPen); // без цветной обводки: только мягкая подложка
            p.setBrush(Theme::TileHover.color());
            p.drawRoundedRect(QRectF(c.rect), 8, 8);
        }

        // Заголовок: значок, название, крестик
        const int ty = c.rect.top();
        if (!c.e.icon.isNull())
            p.drawPixmap(QRect(c.rect.left() + Pad, ty + (TitleH - IconS) / 2, IconS, IconS), c.e.icon);
        const int tx = c.rect.left() + Pad + IconS + 6;
        const int tw = c.close.left() - 4 - tx;
        p.setPen(Theme::TextColor.color());
        p.drawText(QRect(tx, ty, tw, TitleH), Qt::AlignLeft | Qt::AlignVCenter,
                   fm.elidedText(c.e.title, Qt::ElideRight, tw));

        if (hot)
        {
            const bool onClose = m_hoverClose;
            if (onClose)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(232, 17, 35));
                p.drawRoundedRect(c.close, 4, 4);
            }
            p.setPen(QPen(onClose ? QColor(255, 255, 255) : Theme::SubText.color(), 1.4, Qt::SolidLine, Qt::RoundCap));
            const QPointF m = QRectF(c.close).center();
            p.drawLine(QPointF(m.x() - 3.5, m.y() - 3.5), QPointF(m.x() + 3.5, m.y() + 3.5));
            p.drawLine(QPointF(m.x() - 3.5, m.y() + 3.5), QPointF(m.x() + 3.5, m.y() - 3.5));
        }

        // Подложка под миниатюрой (сама миниатюра рисуется DWM поверх)
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TileBg.color());
        p.drawRoundedRect(c.thumb, 4, 4);

        if (c.useIcon && !c.snap.isNull())
        {
            const QPixmap sc = c.snap.scaled((c.thumb.size() * devicePixelRatioF()), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QRectF tr(QPointF(0, 0), QSizeF(sc.size()) / devicePixelRatioF());
            tr.moveCenter(QRectF(c.thumb).center());
            p.drawPixmap(tr.topLeft(), sc);
        }
        else if (c.useIcon && !c.e.icon.isNull())
        {
            const QRect ir(0, 0, 32, 32);
            p.drawPixmap(ir.translated(c.thumb.center() - ir.center()), c.e.icon);
        }
    }
}
