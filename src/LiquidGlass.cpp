#include "LiquidGlass.h"
#include "Theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>
#include <vector>

// Одно выпуклое стекло на всё окно. Кромка преломляет фон по закону Снеллиуса (профиль — «сквиркл»), показатель
// преломления чуть зависит от длины волны (Коши), отражение у края — по Френелю, а его цвет даёт тонкая плёнка
// (сумма Эйри), как у мыльного пузыря. Все расчёты — в линейном свете.
namespace
{
    constexpr float Pi = 3.14159265f;

    struct Rgb
    {
        float r = 0, g = 0, b = 0;
    };

    inline Rgb operator+(const Rgb& a, const Rgb& b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
    inline Rgb operator*(const Rgb& a, const Rgb& b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }
    inline Rgb operator*(const Rgb& a, float k) { return {a.r * k, a.g * k, a.b * k}; }
    inline Rgb mix(const Rgb& a, const Rgb& b, float t) { return a * (1.f - t) + b * t; }
    inline float luma(const Rgb& c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }
    inline float unit(float v) { return std::clamp(v, 0.f, 1.f); }

    const std::array<float, 256>& linearTable()
    {
        static const std::array<float, 256> t = [] {
            std::array<float, 256> a{};
            for (int i = 0; i < 256; ++i)
            {
                const float c = i / 255.f;
                a[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
            }
            return a;
        }();
        return t;
    }

    inline Rgb toLinear(QRgb c)
    {
        const auto& t = linearTable();
        return {t[qRed(c)], t[qGreen(c)], t[qBlue(c)]};
    }

    inline int toByte(float v)
    {
        static const std::array<uchar, 4097> t = [] {
            std::array<uchar, 4097> a{};
            for (int i = 0; i <= 4096; ++i)
            {
                const float c = i / 4096.f;
                a[i] = uchar((c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f) * 255.f + 0.5f);
            }
            return a;
        }();
        return t[int(unit(v) * 4096.f + 0.5f)];
    }

    Rgb sample(const QImage& img, float x, float y)
    {
        const int w = img.width(), h = img.height();
        x = std::clamp(x, 0.f, float(w - 1));
        y = std::clamp(y, 0.f, float(h - 1));
        const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        const auto* r0 = reinterpret_cast<const QRgb*>(img.constScanLine(y0));
        const auto* r1 = reinterpret_cast<const QRgb*>(img.constScanLine(y1));
        const float fx = x - float(x0);
        return mix(mix(toLinear(r0[x0]), toLinear(r0[x1]), fx), mix(toLinear(r1[x0]), toLinear(r1[x1]), fx), y - float(y0));
    }

    // Вклад длины волны (нм) в линейный sRGB: приближение кривых CIE XYZ (Wyman 2013)
    Rgb waveRgb(float l)
    {
        auto g = [l](float m, float a, float b) {
            const float s = (l - m) * (l < m ? a : b);
            return std::exp(-0.5f * s * s);
        };
        const float x = 0.362f * g(442.f, 0.0624f, 0.0374f) + 1.056f * g(599.8f, 0.0264f, 0.0323f) - 0.065f * g(501.1f, 0.049f, 0.0382f);
        const float y = 0.821f * g(568.8f, 0.0213f, 0.0247f) + 0.286f * g(530.9f, 0.0613f, 0.0322f);
        const float z = 1.217f * g(437.f, 0.0845f, 0.0278f) + 0.681f * g(459.f, 0.0385f, 0.0725f);
        return {3.2406f * x - 1.5372f * y - 0.4986f * z, -0.9689f * x + 1.8758f * y + 0.0415f * z, 0.0557f * x - 0.204f * y + 1.057f * z};
    }

    template <int N>
    struct Spectrum
    {
        std::array<float, N> nm{};
        std::array<Rgb, N> weight{};   // в сумме по каналу 1: белое остаётся белым

        Spectrum(float from, float to)
        {
            Rgb sum;
            for (int i = 0; i < N; ++i)
            {
                nm[i] = from + (to - from) * i / (N - 1);
                weight[i] = waveRgb(nm[i]);
                sum = sum + weight[i];
            }
            for (Rgb& w : weight)
                w = {w.r / sum.r, w.g / sum.g, w.b / sum.b};
        }
    };

    constexpr float GlassN = 1.5f;

    // Оттенок отражения мыльной плёнки (показатель 1,38) на стекле, яркость 1; по толщине FilmMin…FilmMax нм
    constexpr float FilmMin = 200.f, FilmMax = 640.f;
    constexpr int FilmSteps = 128;

    const std::array<Rgb, FilmSteps>& filmTable()
    {
        static const std::array<Rgb, FilmSteps> t = [] {
            const Spectrum<41> sp(390.f, 710.f);
            const float n = 1.38f, c1 = 0.8f;   // луч, пришедший к кромке чуть сбоку
            const float s1 = std::sqrt(1 - c1 * c1);
            const float c2 = std::sqrt(1 - s1 * s1 / (n * n)), c3 = std::sqrt(1 - s1 * s1 / (GlassN * GlassN));
            const float a[2] = {(c1 - n * c2) / (c1 + n * c2), (n * c1 - c2) / (n * c1 + c2)};
            const float b[2] = {(n * c2 - GlassN * c3) / (n * c2 + GlassN * c3), (GlassN * c2 - n * c3) / (GlassN * c2 + n * c3)};
            std::array<Rgb, FilmSteps> out{};
            for (int i = 0; i < FilmSteps; ++i)
            {
                const float d = FilmMin + (FilmMax - FilmMin) * i / (FilmSteps - 1);
                Rgb sum;
                for (size_t k = 0; k < sp.nm.size(); ++k)
                {
                    const float c = std::cos(4 * Pi * n * d * c2 / sp.nm[k]);
                    float refl = 0;
                    for (int pol = 0; pol < 2; ++pol)
                    {
                        const float ab = a[pol] * b[pol];
                        refl += 0.5f * (a[pol] * a[pol] + b[pol] * b[pol] + 2 * ab * c) / (1 + ab * ab + 2 * ab * c);
                    }
                    sum = sum + sp.weight[k] * refl;
                }
                out[i] = sum * (1.f / std::max(luma(sum), 1e-4f));
            }
            return out;
        }();
        return t;
    }

    Rgb filmHue(float nm, float saturation)
    {
        const float f = std::clamp((nm - FilmMin) / (FilmMax - FilmMin), 0.f, 1.f) * (FilmSteps - 1);
        const int i = std::min(int(f), FilmSteps - 2);
        const Rgb h = mix(filmTable()[i], filmTable()[i + 1], f - float(i));
        return {std::max(0.f, 1 + (h.r - 1) * saturation), std::max(0.f, 1 + (h.g - 1) * saturation), std::max(0.f, 1 + (h.b - 1) * saturation)};
    }

    float fresnel(float c)
    {
        const float t = std::sqrt(1 - (1 - c * c) / (GlassN * GlassN));
        const float s = (c - GlassN * t) / (c + GlassN * t), p = (GlassN * c - t) / (GlassN * c + t);
        return 0.5f * (s * s + p * p);
    }

    // Расстояние до края скруглённого прямоугольника (центр в 0, полуразмеры hx/hy, скругление r): < 0 внутри
    inline float roundedBox(float px, float py, float hx, float hy, float r)
    {
        const float qx = std::abs(px) - (hx - r), qy = std::abs(py) - (hy - r);
        const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
        return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
    }

    // Плавный шум 0..1 (значения в узлах сетки, между ними — сглаживание)
    float noise(float x, float y)
    {
        const float fx = std::floor(x), fy = std::floor(y);
        const int ix = int(fx), iy = int(fy);
        const auto node = [](int a, int b) {
            quint32 h = quint32(a) * 374761393u + quint32(b) * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            return float((h ^ (h >> 16)) & 0xffff) / 65535.f;
        };
        float u = x - fx, v = y - fy;
        u = u * u * (3 - 2 * u);
        v = v * v * (3 - 2 * v);
        const float a = node(ix, iy), b = node(ix + 1, iy), c = node(ix, iy + 1), d = node(ix + 1, iy + 1);
        return (a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v;
    }

    inline float step(float a, float b, float v)
    {
        v = unit((v - a) / (b - a));
        return v * v * (3 - 2 * v);
    }

    // Мыльная плёнка в точке: mask — чёрно-белая маска (0 — плёнки нет, 1 — вся), nm — толщина, от неё цвет.
    // x, y — в логических px: рисунок не растягивается вместе с окном
    struct Film
    {
        float mask, nm;
    };

    Film filmAt(float x, float y)
    {
        x = x / 150.f + 31.7f;
        y = y / 150.f + 17.3f;
        // Искривляем координаты шумом: пятна вытягиваются в потёки, как у настоящей плёнки
        const float wx = noise(x * 0.8f + 5.1f, y * 0.8f + 1.3f) - 0.5f, wy = noise(x * 0.8f + 9.7f, y * 0.8f + 6.2f) - 0.5f;
        const float u = x + 2.2f * wx, v = y + 2.2f * wy;
        const float m = 0.60f * noise(u, v) + 0.27f * noise(u * 2.3f + 3.f, v * 2.3f) + 0.13f * noise(u * 5.1f, v * 5.1f + 7.f);
        const float t = 0.72f * noise(u * 1.3f + 20.f, v * 1.3f + 11.f) + 0.28f * noise(u * 3.1f + 2.f, v * 3.1f + 40.f);
        return {step(0.44f, 0.68f, m), 215.f + 420.f * t};
    }

    // Большую картинку считаем полосами на нескольких ядрах: окно не должно ждать стекло
    template <class Rows>
    void inBands(int w, int h, const Rows& rows)
    {
        const int parts = w * h < 60000 ? 1 : std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 6);
        std::vector<std::thread> pool;
        for (int i = 1; i < parts; ++i)
            pool.emplace_back([&rows, h, i, parts] { rows(h * i / parts, h * (i + 1) / parts); });
        rows(0, h / parts);
        for (std::thread& t : pool)
            t.join();
    }

    // Доля вуали в линейном свете по яркости места
    inline float veilShare(float lum, bool light)
    {
        if (Theme::OnGlass)
            return 0;   // стиль «Стекло»: фон виден как есть (решение владельца 25.12)
        const float need = light ? (0.42f - lum) / std::max(1 - lum, 1e-3f) : 1 - 0.10f / std::max(lum, 1e-3f);
        return std::clamp(std::max(0.22f, need), 0.f, 0.9f);
    }

    // Яркость фона под окном крупными клетками, сильно сглаженная: по ней вуаль темнеет или светлеет плавно
    class LumaMap
    {
    public:
        LumaMap(const QImage& img, const QRect& inner, int cell) : m_cell(cell)
        {
            m_w = inner.width() / cell + 2;
            m_h = inner.height() / cell + 2;
            m_v.resize(size_t(m_w) * m_h);
            for (int y = 0; y < m_h; ++y)
            {
                const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(std::clamp(inner.top() + y * cell, 0, img.height() - 1)));
                for (int x = 0; x < m_w; ++x)
                    m_v[size_t(y) * m_w + x] = luma(toLinear(row[std::clamp(inner.left() + x * cell, 0, img.width() - 1)]));
            }
            for (int pass = 0; pass < 3; ++pass)
            {
                blur(m_w, m_h, 1, m_w);
                blur(m_h, m_w, m_w, 1);
            }
        }

        float at(int px, int py) const
        {
            const float fx = float(px) / m_cell, fy = float(py) / m_cell;
            const int x = std::min(int(fx), m_w - 2), y = std::min(int(fy), m_h - 2);
            const float* a = &m_v[size_t(y) * m_w + x];
            const float* b = a + m_w;
            const float u = fx - float(x), v = fy - float(y);
            return (a[0] + (a[1] - a[0]) * u) * (1 - v) + (b[0] + (b[1] - b[0]) * u) * v;
        }

    private:
        void blur(int len, int lines, int step, int lineStep)
        {
            constexpr int R = 3;
            std::vector<float> tmp(len);
            for (int l = 0; l < lines; ++l)
            {
                float* p = m_v.data() + size_t(l) * lineStep;
                for (int i = 0; i < len; ++i)
                    tmp[i] = p[size_t(i) * step];
                for (int i = 0; i < len; ++i)
                {
                    float s = 0;
                    for (int k = -R; k <= R; ++k)
                        s += tmp[std::clamp(i + k, 0, len - 1)];
                    p[size_t(i) * step] = s / (2 * R + 1);
                }
            }
        }

        int m_cell, m_w, m_h;
        std::vector<float> m_v;
    };
}

QImage liquidGlass(const QImage& frostIn, const QImage& sharpIn, const QRect& innerIn, qreal radius, qreal dpr, bool light,
                   float strength, float film, bool filmAll)
{
    if (frostIn.isNull())
        return frostIn;
    const QImage frost = frostIn.convertToFormat(QImage::Format_RGB32);
    QImage sharp;
    if (!sharpIn.isNull() && sharpIn.size() == frost.size())
        sharp = sharpIn.convertToFormat(QImage::Format_RGB32);
    const QRect inner = innerIn.isValid() ? innerIn : frost.rect();
    const int w = inner.width(), h = inner.height();
    if (w <= 0 || h <= 0)
        return {};
    QImage out(w, h, QImage::Format_RGB32);

    const float k = float(dpr);
    const float st = std::clamp(strength, 0.f, 1.f) / 0.7f;   // 1 — сила из пресета стиля «Стекло»
    const float hx = w * 0.5f, hy = h * 0.5f;
    const float R = std::min({float(radius) * k, hx, hy});
    const float bezel = std::max(2.f, std::min((12.f + 12.f * st) * k, std::min(hx, hy) * 0.6f));   // ширина выпуклой кромки
    const float dome = bezel * 0.67f * std::min(st, 1.2f), base = bezel * 0.33f * std::min(st, 1.2f);
    film = std::clamp(film, 0.f, 2.f);
    const float tone = std::min(1.f, film);   // при нуле кромка бесцветная

    // Сдвиг фона зависит только от глубины и длины волны — считаем таблицей
    constexpr int Waves = 7, Depths = 256;
    static const Spectrum<Waves> spectrum(415.f, 675.f);
    std::array<std::array<float, Waves>, Depths> shift{};
    std::array<float, Depths> facing{};   // косинус наклона поверхности
    for (int i = 0; i < Depths; ++i)
    {
        const float t = std::max(0.012f, float(i) / (Depths - 1)), q = 1 - t, q4 = q * q * q * q;
        const float height = std::pow(1 - q4, 0.25f);
        const float tilt = std::atan(q * q * q * std::pow(1 - q4, -0.75f) * dome / bezel);
        facing[i] = std::cos(tilt);
        for (int j = 0; j < Waves; ++j)
        {
            const float l = spectrum.nm[j] / 1000.f;
            const float n = GlassN + 0.12f * (1 / (l * l) - 3.306f) / 3.61f;
            shift[i][j] = (base + dome * height) * std::tan(tilt - std::asin(std::sin(tilt) / n));
        }
    }

    const LumaMap map(frost, inner, std::max(4, qRound(12 * k)));
    const Rgb veil = light ? Rgb{1, 1, 1} : toLinear(qRgb(13, 16, 22));
    const Rgb white{1, 1, 1};
    const float reach = std::min(46.f * k, std::min(hx, hy) * 0.8f);   // докуда плёнка доходит от края
    const float round = 0.67f * bezel;   // насколько плавно кромка поворачивает в углу

    uchar* const bits = out.bits();   // до потоков: здесь картинка отделяется от копий
    const qsizetype stride = out.bytesPerLine();
    auto paintRows = [&](int from, int to) {
        for (int y = from; y < to; ++y)
        {
            auto* dst = reinterpret_cast<QRgb*>(bits + y * stride);
            const float py = y + 0.5f - hy;
            const int sy = inner.top() + y;
            const auto* srcRow = reinterpret_cast<const QRgb*>(frost.constScanLine(std::clamp(sy, 0, frost.height() - 1)));
            const float dy = hy - std::abs(py);
            for (int x = 0; x < w; ++x)
            {
                const float px = x + 0.5f - hx;
                const int sx = inner.left() + x;
                const float dx = hx - std::abs(px);
                const float lum = map.at(x, y);

                // Глубина от края; в углу две кромки сливаются без излома
                const float blend = std::max(round - std::abs(dx - dy), 0.f) / round;
                const float depth = std::min(dx, dy) - blend * blend * round * 0.25f;
                const float e = 1 - unit(depth / bezel);   // у края 1, вглубь 0

                Rgb c;
                float nx = 0, ny = 0;
                int di = Depths - 1;
                if (e > 0)
                {
                    const float near = 1 - blend * 0.5f, far = blend * 0.5f;
                    nx = (px < 0 ? -1.f : 1.f) * (dx < dy ? near : far);
                    ny = (py < 0 ? -1.f : 1.f) * (dx < dy ? far : near);
                    const float len = std::sqrt(nx * nx + ny * ny);
                    nx /= len;
                    ny /= len;
                    di = int((1 - e) * (Depths - 1));
                    const float clear = sharp.isNull() ? 0.f : 0.7f * unit((e - 0.3f) / 0.5f);   // у края стекло чище
                    for (int j = 0; j < Waves; ++j)
                    {
                        const float off = shift[di][j];
                        Rgb s = sample(frost, sx - nx * off, sy - ny * off);
                        if (clear > 0)
                            s = mix(s, sample(sharp, sx - nx * off, sy - ny * off), clear);
                        c = c + s * spectrum.weight[j];
                    }
                }
                else
                    c = toLinear(srcRow[std::clamp(sx, 0, frost.width() - 1)]);

                const float L = luma(c);
                c = {std::max(0.f, L + (c.r - L) * 1.15f), std::max(0.f, L + (c.g - L) * 1.15f), std::max(0.f, L + (c.b - L) * 1.15f)};
                // Вуаль — ровно столько, чтобы подпись читалась (не хуже 4,5:1) и над белым окном
                c = mix(c, veil, veilShare(lum, light));

                // Кромка плёнки рваная: где маска белая, плёнка заходит вглубь, где чёрная — остаётся чистое стекло
                const bool filmHere = film > 0 && (filmAll || depth < reach);
                const Film soap = filmHere ? filmAt(x / k, y / k) : Film{0, FilmMin};
                if (filmAll && film > 0)
                {
                    // Меняем только цвет, яркость остаётся прежней (на чёрном чуть приподнята) — подписи читаются так же
                    const float bright = std::max(luma(c), 0.03f);
                    c = mix(c, filmHue(soap.nm, 1.7f) * bright, std::min(0.75f, 0.6f * film) * soap.mask);
                }

                if (e > 0)
                {
                    const float lit = unit(-(0.57f * nx + 0.82f * ny)), back = unit(0.57f * nx + 0.82f * ny);
                    const float env = std::clamp(0.16f + 0.9f * lum, 0.f, 0.65f) + 0.5f * lit * lit + 0.2f * back * back;
                    const float refl = std::min(1.f, fresnel(facing[di]) * std::min(1.f, e * 2));
                    c = c * (1 - refl) + white * (refl * env);
                    // Тонкая линия по самому краю: ярче сверху слева, того же цвета плёнки
                    const float d = roundedBox(px, py, hx, hy, R);
                    const float line = unit(1 - std::abs(d / k + 0.8f) / 0.9f) * (0.12f + 0.5f * std::pow(lit, 1.5f) + 0.25f * back * back) * std::min(1.f, 0.4f + 0.6f * st);
                    if (line > 0)
                        c = mix(c, mix(white, filmHue(soap.nm, 1.55f), 0.7f * tone * soap.mask), line);
                }
                if (filmHere && soap.mask > 0)
                {
                    const float f = 1 - unit(depth / (reach * (0.25f + 0.75f * soap.mask)));
                    const float a = std::min(0.8f, 0.78f * film * f * f * soap.mask);
                    c = c * (1 - a) + filmHue(soap.nm, 1.5f) * (a * std::clamp(0.14f + 0.85f * lum, 0.f, 0.7f));
                }
                dst[x] = qRgb(toByte(c.r), toByte(c.g), toByte(c.b));
            }
        }
    };
    inBands(w, h, paintRows);
    out.setDevicePixelRatio(frostIn.devicePixelRatio());
    return out;
}

QImage glassCoat(const QSize& size, qreal radius, qreal dpr, float strength, float film, bool filmAll, bool topOnly)
{
    const int w = size.width(), h = size.height();
    if (w <= 0 || h <= 0)
        return {};
    QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
    const float k = float(dpr);
    const float st = std::clamp(strength, 0.f, 1.f) / 0.7f;
    const float hx = w * 0.5f, hy = h * 0.5f;
    const float R = std::min({float(radius) * k, hx, hy});
    // На низкой полосе кромка уже, чем у окна: под значками и цифрами должно оставаться ровное стекло
    const float bezel = std::max(2.f, std::min((12.f + 12.f * st) * k, std::min(hx, hy) * 0.6f));
    const float round = 0.67f * bezel;
    film = std::clamp(film, 0.f, 2.f);
    const float tone = std::min(1.f, film);
    const Rgb white{1, 1, 1};
    const float reach = std::min(46.f * k, topOnly ? h * 0.55f : std::min(hx, hy) * 0.8f);
    uchar* const bits = out.bits();
    const qsizetype stride = out.bytesPerLine();
    inBands(w, h, [&](int from, int to) {
        for (int y = from; y < to; ++y)
        {
            auto* dst = reinterpret_cast<QRgb*>(bits + y * stride);
            const float py = y + 0.5f - hy, dy = hy - std::abs(py);
            for (int x = 0; x < w; ++x)
            {
                const float px = x + 0.5f - hx;
                const float dx = topOnly && R < 1 ? 1e6f : hx - std::abs(px);   // полоса во всю ширину: боков нет
                const float d = roundedBox(px, py, hx, hy, R);
                const float cover = unit(0.5f - d);   // сглаженный край самой формы
                if (cover <= 0)
                {
                    dst[x] = 0;
                    continue;
                }
                Rgb c;         // накопленный цвет, уже умноженный на прозрачность
                float a = 0;
                auto over = [&c, &a](const Rgb& col, float alpha) {
                    c = c * (1 - alpha) + col * alpha;
                    a = a * (1 - alpha) + alpha;
                };
                auto shown = [](const Rgb& v) {   // линейный свет → то, что складывает QPainter
                    return Rgb{toByte(v.r) / 255.f, toByte(v.g) / 255.f, toByte(v.b) / 255.f};
                };
                const float blend = std::max(round - std::abs(dx - dy), 0.f) / round;
                const float depth = std::min(dx, dy) - blend * blend * round * 0.25f;
                const float e = 1 - unit(depth / bezel);
                // На панели плёнка идёт только от верхнего края
                const float from0 = topOnly ? y + 0.5f : depth;
                const bool filmHere = film > 0 && (filmAll || from0 < reach);
                const Film soap = filmHere ? filmAt(x / k, y / k) : Film{0, FilmMin};
                if (filmAll && soap.mask > 0)
                    over(shown(filmHue(soap.nm, 1.7f) * 0.10f), std::min(0.6f, 0.42f * film) * soap.mask);
                if (filmHere && soap.mask > 0)
                {
                    const float f = 1 - unit(from0 / (reach * (0.25f + 0.75f * soap.mask)));
                    over(shown(filmHue(soap.nm, 1.5f) * 0.38f), std::min(0.75f, 0.72f * film * f * f * soap.mask));
                }
                if (e > 0)
                {
                    const float near = 1 - blend * 0.5f, far = blend * 0.5f;
                    float nx = (px < 0 ? -1.f : 1.f) * (dx < dy ? near : far), ny = (py < 0 ? -1.f : 1.f) * (dx < dy ? far : near);
                    const float len = std::sqrt(nx * nx + ny * ny);
                    nx /= len;
                    ny /= len;
                    const float rim = topOnly ? unit(-ny * 1.6f - 0.4f) : 1.f;   // к бокам блик сходит на нет
                    const float lit = unit(-(0.57f * nx + 0.82f * ny)), back = unit(0.57f * nx + 0.82f * ny);
                    const float env = 0.34f + 0.4f * lit * lit + 0.16f * back * back;
                    over(shown(white * env), 0.10f * std::min(1.f, 0.3f + 0.7f * st) * e * e * rim);
                    const float line = unit(1 - std::abs(d / k + 0.8f) / 0.9f) * (0.12f + 0.5f * std::pow(lit, 1.5f) + 0.25f * back * back) * std::min(1.f, 0.4f + 0.6f * st);
                    if (line > 0 && !(topOnly && R < 1 && ny > 0))   // у островов сбоку и снизу остаётся тонкая бесцветная грань
                        over(shown(mix(white, filmHue(soap.nm, 1.55f), 0.7f * tone * rim * soap.mask)), line * (0.35f + 0.65f * rim));
                }
                const auto byte = [cover](float v) { return int(std::clamp(v * cover, 0.f, 1.f) * 255.f + 0.5f); };
                const int al = byte(a);
                dst[x] = qRgba(std::min(al, byte(c.r)), std::min(al, byte(c.g)), std::min(al, byte(c.b)), al);
            }
        }
    });
    return out;
}
