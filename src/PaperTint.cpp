#include "PaperTint.h"
#include "Settings.h"

#include <QDateTime>
#include <QFileInfo>
#include <QImageReader>
#include <cmath>
#include <numbers>
#include <optional>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
    // Что сейчас на рабочем столе: путь к картинке (пусто — сплошной цвет) и отметка, по которой видно смену
    struct Paper
    {
        QString path, stamp;
        QColor solid;
    };

    Paper current()
    {
        Paper out;
        out.path = qEnvironmentVariable("STARTMENU_SHOT_PAPER");   // для снимков: другие обои, не трогая настоящие
#ifdef _WIN32
        if (out.path.isEmpty())
        {
            wchar_t buf[MAX_PATH] = {};
            if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, buf, 0))
                out.path = QString::fromWCharArray(buf);
            const COLORREF c = GetSysColor(COLOR_DESKTOP);
            out.solid = QColor(GetRValue(c), GetGValue(c), GetBValue(c));
        }
#endif
        const QFileInfo fi(out.path);
        out.stamp = out.path.isEmpty() ? out.solid.name()
                                       : out.path + QLatin1Char('|') + QString::number(fi.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') + QString::number(fi.size());
        return out;
    }

    std::optional<QString> g_stamp;
    QColor g_seed;
    int g_glare = -1;
    QImage g_img; // уменьшенные обои
    bool g_stretch = false;

    // Берём не среднее, а светлую четверть: текст должен читаться и над ней
    int glareOf(const QImage& img)
    {
        if (img.isNull())
            return -1;
        const QImage s = img.scaled(64, 40, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
        int count[256] = {}, left = 0;
        for (int y = s.height() * 6 / 10; y < s.height(); ++y)
            for (int x = 0; x < s.width(); ++x, ++left)
                ++count[s.constScanLine(y)[x]];
        left /= 4;
        for (int v = 255; v >= 0; --v)
            if ((left -= count[v]) <= 0)
                return v;
        return 0;
    }

    QColor hsl(const QColor& seed, qreal satLow, qreal satHigh, qreal light)
    {
        return QColor::fromHslF(float(qMax(0.0f, seed.hslHueF())), float(satLow + (satHigh - satLow) * seed.hslSaturationF()), float(light));
    }
}

QColor PaperTint::pick(const QImage& img)
{
    if (img.isNull())
        return {};
    const QImage s = img.scaled(96, 96, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    // Оттенок — угол на круге, поэтому складываем стрелки: сочные точки весят больше, серые почти ничего
    constexpr int Bins = 24;
    double bx[Bins] = {}, by[Bins] = {}, bw[Bins] = {};
    for (int y = 0; y < s.height(); ++y)
    {
        const QRgb* line = reinterpret_cast<const QRgb*>(s.constScanLine(y));
        for (int x = 0; x < s.width(); ++x)
        {
            const QColor c(line[x]);
            const double chroma = (std::max({c.red(), c.green(), c.blue()}) - std::min({c.red(), c.green(), c.blue()})) / 255.0;
            if (chroma < 0.04)
                continue;
            const double a = c.hslHueF() * 2 * std::numbers::pi;
            const int b = std::clamp(int(c.hslHueF() * Bins), 0, Bins - 1);
            bx[b] += chroma * std::cos(a);
            by[b] += chroma * std::sin(a);
            bw[b] += chroma;
        }
    }
    // Побеждает самый заметный цвет вместе с соседями, а не среднее: у синего с оранжевым среднее — чужой цвет
    int best = 0;
    double bestW = 0;
    for (int b = 0; b < Bins; ++b)
        if (const double w = bw[(b + Bins - 1) % Bins] + bw[b] + bw[(b + 1) % Bins]; w > bestW)
        {
            bestW = w;
            best = b;
        }
    const double strength = bestW / (s.width() * s.height());
    if (strength < 0.02)
        return {};
    double sx = 0, sy = 0;
    for (int d = -1; d <= 1; ++d)
    {
        sx += bx[(best + d + Bins) % Bins];
        sy += by[(best + d + Bins) % Bins];
    }
    double h = std::atan2(sy, sx) / (2 * std::numbers::pi);
    if (h < 0)
        h += 1;
    // Насыщенность оттенка — насколько цветные сами обои: у тихих обоев и меню тише
    return QColor::fromHslF(float(std::min(h, 0.9999)), float(std::clamp(strength / 0.25, 0.15, 1.0)), 0.5f);
}

QColor PaperTint::seed()
{
    const Paper now = current();
    if (g_stamp == now.stamp)
        return g_seed;
    g_stamp = now.stamp;
    QImage img;
    if (!now.path.isEmpty())
    {
        QImageReader r(now.path);
        r.setDecideFormatFromContent(true);   // у копии обоев Windows нет расширения
        r.setAllocationLimit(512);
        if (const QSize sz = r.size(); sz.isValid())
            r.setScaledSize(sz.scaled(480, 270, Qt::KeepAspectRatioByExpanding).boundedTo(sz));
        img = r.read();
    }
    else if (now.solid.isValid())
    {
        img = QImage(8, 8, QImage::Format_RGB32);
        img.fill(now.solid);
    }
    // Картинку прочитать нельзя (редкий формат) — берём акцент Windows: система подбирает его по обоям
    g_glare = glareOf(img);
    g_img = img.convertToFormat(QImage::Format_RGB32);
#ifdef _WIN32
    wchar_t style[8] = {};
    DWORD n = sizeof(style);
    g_stretch = RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"WallpaperStyle", RRF_RT_REG_SZ, nullptr, style, &n) == ERROR_SUCCESS && wcscmp(style, L"2") == 0;
#endif
    g_seed = img.isNull() ? Settings::windowsAccent() : pick(img);
    return g_seed;
}

int PaperTint::glare()
{
    seed();
    return g_glare;
}

QColor PaperTint::under(const QRect& part, const QRect& screen)
{
    seed();
    if (g_img.isNull() || screen.isEmpty() || part.isEmpty())
        return {};
    double kx = double(g_img.width()) / screen.width(), ky = double(g_img.height()) / screen.height();
    if (!g_stretch)
        kx = ky = std::min(kx, ky); // «Заполнение»: лишнее по краям обрезано поровну
    const double ox = (g_img.width() - screen.width() * kx) / 2, oy = (g_img.height() - screen.height() * ky) / 2;
    const QPoint at = part.topLeft() - screen.topLeft();
    const QRect src = QRect(int(ox + at.x() * kx), int(oy + at.y() * ky), std::max(1, int(part.width() * kx)), std::max(1, int(part.height() * ky))).intersected(g_img.rect());
    if (src.isEmpty())
        return {};
    qint64 rr = 0, gg = 0, bb = 0;
    for (int y = src.top(); y <= src.bottom(); ++y)
    {
        const QRgb* line = reinterpret_cast<const QRgb*>(g_img.constScanLine(y));
        for (int x = src.left(); x <= src.right(); ++x)
        {
            rr += qRed(line[x]);
            gg += qGreen(line[x]);
            bb += qBlue(line[x]);
        }
    }
    const qint64 n = qint64(src.width()) * src.height();
    return QColor(int(rr / n), int(gg / n), int(bb / n));
}

bool PaperTint::changed()
{
    if (!g_stamp || *g_stamp == current().stamp) // ещё не спрашивали — и меняться нечему
        return false;
    g_stamp.reset(); // о смене говорим один раз, картинку перечитает следующий seed()
    return true;
}

QColor PaperTint::panel(const QColor& seed, bool light)
{
    return light ? hsl(seed, 0.20, 0.55, 0.88) : hsl(seed, 0.22, 0.60, 0.165);
}

QColor PaperTint::accent(const QColor& seed, bool light)
{
    return light ? hsl(seed, 0.45, 0.75, 0.29) : hsl(seed, 0.50, 0.80, 0.76);
}
