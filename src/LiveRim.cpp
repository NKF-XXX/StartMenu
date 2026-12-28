#include "LiveRim.h"
#include "LiquidGlass.h"
#include "Settings.h"
#include "Shell.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHash>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#define NOMINMAX
#include <windows.h>
#include <magnification.h>
#undef near
#undef far

namespace
{
constexpr int FrameMs = 33, FrameBatteryMs = 80;

// ---------- снимок экрана без своих окон ----------

struct Mag
{
    decltype(&MagInitialize) init = nullptr;
    decltype(&MagUninitialize) done = nullptr;
    decltype(&MagSetWindowSource) source = nullptr;
    decltype(&MagSetWindowFilterList) filter = nullptr;
    BOOL(WINAPI* callback)(HWND, MagImageScalingCallback) = nullptr;
    HMODULE lib = nullptr;
    HWND host = nullptr, view = nullptr;
    QSize size;
    QList<HWND> skip;

    bool open()
    {
        lib = LoadLibraryExW(L"Magnification.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!lib)
            return false;
        const auto get = [this](auto& fn, const char* name) { fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(reinterpret_cast<void*>(GetProcAddress(lib, name))); return fn != nullptr; };
        if (!get(init, "MagInitialize") || !get(done, "MagUninitialize") || !get(source, "MagSetWindowSource") || !get(filter, "MagSetWindowFilterList")
            || !get(callback, "MagSetImageScalingCallback") || !init())
            return false;
        WNDCLASSW c{};
        c.lpfnWndProc = DefWindowProcW;
        c.hInstance = GetModuleHandleW(nullptr);
        c.lpszClassName = L"StartMenu.RimHost";
        RegisterClassW(&c);
        host = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, c.lpszClassName, L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, c.hInstance, nullptr);
        view = host ? CreateWindowW(WC_MAGNIFIERW, L"", WS_CHILD | WS_VISIBLE, 0, 0, 64, 64, host, nullptr, c.hInstance, nullptr) : nullptr;
        return view && callback(view, &Mag::got);
    }

    void close()
    {
        if (host)
            DestroyWindow(host);
        if (done)
            done();
        host = view = nullptr;
        if (lib)
            FreeLibrary(lib);
        lib = nullptr;
    }

    static inline QImage* s_to = nullptr; // приходит внутри source(), в этом же потоке
    static BOOL CALLBACK got(HWND, void* data, MAGIMAGEHEADER h, void*, MAGIMAGEHEADER, RECT, RECT, HRGN)
    {
        if (!s_to || !data || h.width == 0 || h.height == 0 || h.stride < h.width * 4 || h.offset + size_t(h.stride) * h.height > h.cbSize + size_t(h.offset))
            return TRUE;
        if (s_to->size() != QSize(int(h.width), int(h.height)))
            *s_to = QImage(int(h.width), int(h.height), QImage::Format_RGB32);
        for (UINT y = 0; y < h.height; ++y)
            std::memcpy(s_to->scanLine(int(y)), static_cast<const uchar*>(data) + h.offset + size_t(y) * h.stride, size_t(h.width) * 4);
        return TRUE;
    }

    bool grab(const QRect& r, QImage* to)
    {
        QList<HWND> own{host};
        EnumWindows([](HWND w, LPARAM lp) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            auto* l = reinterpret_cast<QList<HWND>*>(lp);
            if (pid == GetCurrentProcessId() && IsWindowVisible(w) && !l->contains(w))
                l->append(w);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&own));
        if (own != skip)
        {
            if (!filter(view, MW_FILTERMODE_EXCLUDE, int(own.size()), own.data()))
                return false;
            skip = own;
        }
        if (size != r.size())
        {
            size = r.size();
            SetWindowPos(host, nullptr, 0, 0, size.width(), size.height(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
            SetWindowPos(view, nullptr, 0, 0, size.width(), size.height(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
        }
        s_to = to;
        const BOOL ok = source(view, RECT{r.left(), r.top(), r.right() + 1, r.bottom() + 1});
        s_to = nullptr;
        return ok && !to->isNull();
    }
};

// ---------- поток ----------

struct Job
{
    quintptr hwnd = 0;
    qreal dpr = 1;
    float strength = 0.7f;
    bool operator==(const Job&) const = default;
};

struct Shared
{
    std::mutex mx;
    std::condition_variable wake;
    QList<Job> jobs;
    bool quit = false;
};

class Rim : public QObject
{
public:
    static Rim* get()
    {
        static QPointer<Rim> r = new Rim(QCoreApplication::instance());
        return r;
    }

    explicit Rim(QObject* parent) : QObject(parent)
    {
        m_idle.setSingleShot(true);
        m_idle.setInterval(20000); // меню закрыто надолго — поток и его память не держим
        connect(&m_idle, &QTimer::timeout, this, &Rim::stop);
    }
    ~Rim() override { stop(); }

    void add(QWidget* w)
    {
        if (!m_windows.contains(w))
        {
            m_windows.append(w);
            w->installEventFilter(this);
            connect(w, &QObject::destroyed, this, [this, w] {
                m_windows.removeAll(w);
                m_faces.remove(w);
                sync();
            });
        }
        sync();
    }

    void paint(QPainter& p, const QRect& rect)
    {
        auto* w = dynamic_cast<QWidget*>(p.device());
        const auto it = m_faces.constFind(w);
        if (it == m_faces.cend() || it->isNull() || !LiveRim::wanted())
            return;
        // Размер окна только что сменился: до нового кадра (≤ 33 мс) кромки нет, растягивать старую нельзя
        if (it->size() == (QSizeF(rect.size()) * it->devicePixelRatio()).toSize())
            p.drawImage(rect.topLeft(), *it);
    }

    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::Show || e->type() == QEvent::Hide)
        {
            if (e->type() == QEvent::Hide)
                m_faces.remove(static_cast<QWidget*>(o));
            QMetaObject::invokeMethod(this, &Rim::sync, Qt::QueuedConnection);
        }
        return false;
    }

    void sync()
    {
        QList<Job> now;
        if (LiveRim::wanted())
            for (QWidget* w : std::as_const(m_windows))
                if (w->isWindow() && w->isVisible() && !w->testAttribute(Qt::WA_DontShowOnScreen))
                    now.append({quintptr(w->winId()), w->devicePixelRatioF(), Settings::get().glassStrength / 100.f});
        if (now.isEmpty())
        {
            if (!m_faces.isEmpty())
            {
                m_faces.clear();
                for (QWidget* w : std::as_const(m_windows))
                    w->update();
            }
            if (m_thread.joinable() && !m_idle.isActive())
                m_idle.start();
        }
        else
            m_idle.stop();
        {
            std::lock_guard lock(m_shared.mx);
            if (m_shared.jobs == now)
                return;
            m_shared.jobs = now;
        }
        if (!now.isEmpty() && !m_thread.joinable() && !m_broken)
        {
            m_shared.quit = false;
            m_thread = std::thread([this] { run(); });
        }
        m_shared.wake.notify_all();
    }

private:
    void stop()
    {
        if (!m_thread.joinable())
            return;
        {
            std::lock_guard lock(m_shared.mx);
            m_shared.quit = true;
        }
        m_shared.wake.notify_all();
        m_thread.join();
    }

    void put(quintptr hwnd, const QImage& face)
    {
        for (QWidget* w : std::as_const(m_windows))
            if (w->internalWinId() == hwnd && w->isVisible())
            {
                m_faces.insert(w, face);
                const int b = int(std::ceil(13 + 12 * Settings::get().glassStrength / 70.0)); // не шире кромки: середину окна не перерисовываем
                w->update(QRegion(w->rect()).subtracted(w->rect().adjusted(b, b, -b, -b)));
            }
    }

    void run()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Mag mag;
        if (!mag.open())
        {
            mag.close();
            QMetaObject::invokeMethod(this, [this] {
                m_broken = true;
                WinShell::log(QStringLiteral("живая кромка стекла: система не даёт картинку экрана — без изгиба"));
            }, Qt::QueuedConnection);
            return;
        }
        struct Piece
        {
            Job job;
            LiveRim::Map map;
            QPoint origin;
            QSize size;
        };
        QHash<quintptr, Piece> pieces;
        QImage shot, last;
        for (;;)
        {
            QList<Job> jobs;
            {
                std::unique_lock lock(m_shared.mx);
                if (m_shared.jobs.isEmpty())
                {
                    pieces.clear();
                    shot = last = {};
                    m_shared.wake.wait(lock, [this] { return m_shared.quit || !m_shared.jobs.isEmpty(); });
                }
                if (m_shared.quit)
                    break;
                jobs = m_shared.jobs;
            }
            const ULONGLONG t0 = GetTickCount64();
            QHash<quintptr, QRect> where;
            QRect all;
            for (const Job& j : std::as_const(jobs))
            {
                RECT r = {};
                if (!GetWindowRect(reinterpret_cast<HWND>(j.hwnd), &r) || r.right - r.left < 40 || r.bottom - r.top < 40)
                    continue;
                const QRect g(r.left, r.top, r.right - r.left, r.bottom - r.top);
                where.insert(j.hwnd, g);
                const int m = qRound(LiquidGlassMargin * j.dpr);
                all |= g.adjusted(-m, -m, m, m);
            }
            all &= QRect(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
            if (!all.isEmpty() && mag.grab(all, &shot))
            {
                bool moved = false;
                for (const Job& j : std::as_const(jobs))
                    if (const QRect g = where.value(j.hwnd); !g.isEmpty())
                    {
                        Piece& p = pieces[j.hwnd];
                        const QPoint origin = g.topLeft() - all.topLeft();
                        if (p.size != g.size() || p.origin != origin || !(p.job == j))
                        {
                            p = {j, LiveRim::makeMap(g.size(), origin, j.dpr, j.strength), origin, g.size()};
                            moved = true;
                        }
                    }
                // Обои стоят или на паузе: считать и перерисовывать нечего
                if (moved || last.size() != shot.size() || std::memcmp(last.constBits(), shot.constBits(), size_t(shot.sizeInBytes())) != 0)
                {
                    for (const Job& j : std::as_const(jobs))
                        if (const auto p = pieces.constFind(j.hwnd); p != pieces.cend() && where.contains(j.hwnd))
                        {
                            QImage face = LiveRim::bend(shot, p->map);
                            face.setDevicePixelRatio(j.dpr);
                            QMetaObject::invokeMethod(this, [this, hwnd = j.hwnd, face] { put(hwnd, face); }, Qt::QueuedConnection);
                        }
                    std::swap(last, shot);
                }
            }
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&msg);
            SYSTEM_POWER_STATUS power = {};
            const bool battery = GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
            const int spent = int(GetTickCount64() - t0);
            const int left = std::max((battery ? FrameBatteryMs : FrameMs) - spent, spent * 2); // слабый компьютер: реже, но не больше трети ядра
            std::unique_lock lock(m_shared.mx);
            m_shared.wake.wait_for(lock, std::chrono::milliseconds(std::max(left, 4)), [this] { return m_shared.quit; });
        }
        mag.close();
    }

    QList<QWidget*> m_windows;
    QHash<QWidget*, QImage> m_faces;
    Shared m_shared;
    std::thread m_thread;
    QTimer m_idle;
    bool m_broken = false;
};
}

namespace LiveRim
{
bool wanted() { return Settings::liveWallpaper && Settings::get().effect == Settings::Effect::Liquid && Settings::get().glassStrength > 0; }

void watch(QWidget* window) { Rim::get()->add(window); }

void paint(QPainter& p, const QRect& rect)
{
    if (wanted())
        Rim::get()->paint(p, rect);
}

// Та же линза, что в LiquidGlass.cpp, но сдвиг для каждой точки посчитан заранее: кадр — только чтение по таблице
Map makeMap(const QSize& size, const QPoint& origin, qreal dpr, float strength)
{
    Map out;
    out.size = size;
    const int w = size.width(), h = size.height();
    const float k = float(dpr), st = std::clamp(strength, 0.f, 1.f) / 0.7f, hx = w * 0.5f, hy = h * 0.5f;
    const float bezel = std::max(2.f, std::min((12.f + 12.f * st) * k, std::min(hx, hy) * 0.6f)), round = 0.67f * bezel;
    const float dome = bezel * 0.67f * std::min(st, 1.2f), base = bezel * 0.33f * std::min(st, 1.2f);
    constexpr float wave[3] = {0.62f, 0.54f, 0.455f}; // красный, зелёный, синий, мкм
    const int band = std::min(int(std::ceil(bezel)) + 1, std::min(w, h) / 2);
    out.px.reserve(qsizetype(2) * band * (w + h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            if (y >= band && y < h - band && x == band)
                x = w - band; // середина строки
            const float px = x + 0.5f - hx, py = y + 0.5f - hy, dx = hx - std::abs(px), dy = hy - std::abs(py);
            const float blend = std::max(round - std::abs(dx - dy), 0.f) / round;
            const float depth = std::min(dx, dy) - blend * blend * round * 0.25f, e = 1 - std::clamp(depth / bezel, 0.f, 1.f);
            if (e <= 0)
                continue;
            const float near = 1 - blend * 0.5f, far = blend * 0.5f;
            float nx = (px < 0 ? -1.f : 1.f) * (dx < dy ? near : far), ny = (py < 0 ? -1.f : 1.f) * (dx < dy ? far : near);
            const float len = std::sqrt(nx * nx + ny * ny);
            nx /= len;
            ny /= len;
            const float t = std::max(0.012f, 1 - e), q = 1 - t, q4 = q * q * q * q;
            const float height = std::pow(1 - q4, 0.25f), tilt = std::atan(q * q * q * std::pow(1 - q4, -0.75f) * dome / bezel);
            Map::Px m;
            m.at = y * w + x;
            for (int j = 0; j < 3; ++j)
            {
                const float n = 1.5f + 0.12f * (1 / (wave[j] * wave[j]) - 3.306f) / 3.61f;
                const float off = (base + dome * height) * std::tan(tilt - std::asin(std::sin(tilt) / n));
                m.x[j] = origin.x() + x - nx * off;
                m.y[j] = origin.y() + y - ny * off;
            }
            m.clear = 0.8f * std::clamp((e - 0.15f) / 0.5f, 0.f, 1.f);
            const float a = std::clamp(e / 0.35f, 0.f, 1.f);
            m.alpha = quint8(255 * a * a * (3 - 2 * a) + 0.5f); // к середине переходит в размытие Windows
            out.px.append(m);
        }
    return out;
}

QImage bend(const QImage& src, const Map& map)
{
    if (src.isNull() || map.size.isEmpty())
        return {};
    QImage out(map.size, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    // Размытый фон: уменьшенная картинка, между точками — плавно. Среднее по 16 точкам клетки 8×8 — вчетверо дешевле полного
    constexpr int Low = 8;
    QImage low(std::max(2, src.width() / Low), std::max(2, src.height() / Low), QImage::Format_RGB32);
    for (int y = 0; y < low.height(); ++y)
    {
        auto* row = reinterpret_cast<QRgb*>(low.scanLine(y));
        for (int x = 0; x < low.width(); ++x)
        {
            quint32 rb = 0, g = 0;
            for (int j = 1; j < Low; j += 2)
            {
                const auto* from = reinterpret_cast<const QRgb*>(src.constScanLine(std::min(y * Low + j, src.height() - 1)));
                for (int i = 1; i < Low; i += 2)
                {
                    const QRgb c = from[std::min(x * Low + i, src.width() - 1)];
                    rb += c & 0xff00ff;
                    g += (c >> 8) & 0xff;
                }
            }
            row[x] = 0xff000000 | ((rb >> 4) & 0xff00ff) | ((g >> 4) << 8);
        }
    }
    const auto read = [](const QImage& img, float x, float y, int shift) {
        const int w = img.width(), h = img.height();
        x = std::clamp(x, 0.f, w - 1.001f);
        y = std::clamp(y, 0.f, h - 1.001f);
        const int x0 = int(x), y0 = int(y);
        const float fx = x - float(x0), fy = y - float(y0);
        const auto* a = reinterpret_cast<const QRgb*>(img.constBits() + qsizetype(y0) * img.bytesPerLine()) + x0;
        const auto* b = reinterpret_cast<const QRgb*>(reinterpret_cast<const uchar*>(a) + img.bytesPerLine());
        const auto c = [shift](QRgb v) { return float((v >> shift) & 0xff); };
        return (c(a[0]) + (c(a[1]) - c(a[0])) * fx) * (1 - fy) + (c(b[0]) + (c(b[1]) - c(b[0])) * fx) * fy;
    };
    const float kx = float(low.width()) / src.width(), ky = float(low.height()) / src.height();
    auto* to = reinterpret_cast<QRgb*>(out.bits());
    for (const Map::Px& m : map.px)
    {
        int c[3];
        for (int j = 0; j < 3; ++j)
        {
            const int shift = 16 - 8 * j;
            float v = m.clear < 1 ? read(low, (m.x[j] + 0.5f) * kx - 0.5f, (m.y[j] + 0.5f) * ky - 0.5f, shift) : 0;
            if (m.clear > 0)
                v += (read(src, m.x[j], m.y[j], shift) - v) * m.clear;
            c[j] = int(v) * m.alpha / 255;
        }
        to[m.at] = qRgba(c[0], c[1], c[2], m.alpha);
    }
    return out;
}

QStringList selfTest()
{
    QStringList fails;
    const auto check = [&fails](bool ok, const char* what) { if (!ok) fails << QStringLiteral("живая кромка: ") + QString::fromUtf8(what); };
    // Под окном синее, а в 10–25 px от левого края красная полоса: линза подтягивает её к самому краю
    QImage src(400, 300, QImage::Format_RGB32);
    src.fill(QColor(0, 0, 200));
    {
        QPainter p(&src);
        p.fillRect(70, 0, 16, 300, QColor(200, 0, 0));
    }
    const Map m = makeMap(QSize(280, 180), QPoint(60, 60), 1, 1.f);
    const QImage face = bend(src, m);
    check(face.size() == QSize(280, 180) && qAlpha(face.pixel(140, 90)) == 0, "середина прозрачна");
    const QRgb left = face.pixel(1, 90), right = face.pixel(278, 90);
    check(qAlpha(left) == 255 && qRed(left) > 120 && qRed(right) < 40 && qBlue(right) > 150, "край гнёт то, что под ним");
    check(qAlpha(face.pixel(26, 90)) < 255, "к середине край сходит на нет");
    bool inside = true;
    for (const Map::Px& p : m.px)
        inside = inside && p.at >= 0 && p.at < 280 * 180;
    check(inside && m.px.size() < 280 * 180 / 2, "считаем только полосу у края");
    check(!bend(src, makeMap(QSize(30, 30), QPoint(0, 0), 1.5, 1.f)).isNull(), "крошечное окно");
    return fails;
}
}
