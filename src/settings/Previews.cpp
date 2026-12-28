// Эскизы превью для окна настроек: мини-сцены, нарисованные QPainter цветами текущей темы и акцента.
// Всё векторное (чёткое при любом DPI). Дорогое — «рабочий стол» и его размытая копия — кешируется в QPixmap.
#include "Previews.h"
#include "../Glyphs.h"
#include "../Settings.h"
#include "../Skin.h"
#include "../Theme.h"

#include <QFont>
#include <QGuiApplication>
#include <QHash>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRadialGradient>
#include <QScreen>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace
{
    using Look = PreviewWidget::Look;
    constexpr qreal kPi = 3.14159265358979323846;

    // ---------- Цвета и геометрия ----------

    QColor withAlpha(QColor c, int a)
    {
        c.setAlpha(std::clamp(a, 0, 255));
        return c;
    }

    QColor lerp(const QColor& a, const QColor& b, qreal t)
    {
        auto mix = [t](int x, int y) { return qRound(x + (y - x) * t); };
        return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()), mix(a.alpha(), b.alpha()));
    }

    bool isLight(const QColor& c)
    {
        return c.lightnessF() > 0.6;
    }

    // Цвет подсказок (стрелки, размеры) поверх нейтрального фона
    QColor annotation(const Look& l)
    {
        return l.light ? QColor(0x1B, 0x1D, 0x23) : QColor(0xEC, 0xEE, 0xF2);
    }

    QColor appColor(int i)
    {
        return PreviewWidget::stubColor(i);
    }

    int currentSkin()
    {
        return std::clamp(Settings::get().skin, 0, 4);
    }

    // Прямоугольник заданных пропорций по центру r (с полями margin от размера r)
    QRectF fitRect(const QRectF& r, qreal aspect, qreal margin)
    {
        const QRectF a = r.adjusted(r.width() * margin, r.height() * margin, -r.width() * margin, -r.height() * margin);
        qreal w = a.width();
        qreal h = w / aspect;
        if (h > a.height())
        {
            h = a.height();
            w = h * aspect;
        }
        return QRectF(a.center().x() - w / 2, a.center().y() - h / 2, w, h);
    }

    qreal panelRadius(const Look& l, const QRectF& r)
    {
        return std::min<qreal>(l.radius * r.width() / 240.0, r.height() / 4);
    }

    void wallpaper(QPainter& p, const QRectF& r)
    {
        QLinearGradient g(r.topLeft(), r.bottomRight());
        g.setColorAt(0, Theme::Light ? QColor(0x9F, 0xBE, 0xE8) : QColor(0x24, 0x4A, 0x86));
        g.setColorAt(0.55, Theme::Light ? QColor(0xA9, 0xD6, 0xD0) : QColor(0x2B, 0x72, 0x7C));
        g.setColorAt(1, Theme::Light ? QColor(0xC6, 0xB6, 0xE6) : QColor(0x5A, 0x44, 0x8C));
        p.fillRect(r, g);
    }

    void shadow(QPainter& p, const QRectF& r, qreal rad, qreal spread)
    {
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 16));
        for (int i = 4; i >= 1; --i)
        {
            const qreal d = spread * i / 4.0;
            p.drawRoundedRect(r.adjusted(-d, -d * 0.3, d, d * 1.7), rad + d, rad + d);
        }
        p.restore();
    }

    void drawSmallText(QPainter& p, const QRectF& r, const QString& text, qreal px, const QColor& c, int flags, bool bold = false)
    {
        QFont f = SetUi::font(SetUi::Font::Small);
        f.setPixelSize(std::max(5, qRound(px)));
        f.setBold(bold);
        p.save();
        p.setFont(f);
        p.setPen(c);
        p.drawText(r, flags, text);
        p.restore();
    }

    QString minutesText(int minutes)
    {
        const int m = ((minutes % 1440) + 1440) % 1440;
        return QStringLiteral("%1:%2").arg(m / 60, 2, 10, QLatin1Char('0')).arg(m % 60, 2, 10, QLatin1Char('0'));
    }

    // ---------- Кеш «рабочего стола» и его размытой копии ----------

    // Рабочий стол за окном: обои и яркие фигуры, чтобы стекло и размытие было на чём показать
    void desktopScene(QPainter& p, const QRectF& r)
    {
        wallpaper(p, r);
        p.setPen(Qt::NoPen);
        const qreal w = r.width(), h = r.height();
        auto at = [&](qreal x, qreal y) { return QPointF(r.left() + w * x, r.top() + h * y); };
        p.setBrush(QColor(0xE8, 0xB9, 0x4A, 235));
        p.drawEllipse(at(0.22, 0.62), h * 0.2, h * 0.2);
        p.setBrush(QColor(0xD9, 0x4F, 0x70, 230));
        p.drawRoundedRect(QRectF(at(0.08, 0.16), QSizeF(w * 0.26, h * 0.2)), 5, 5);
        // «окно приложения»
        const QRectF win(at(0.48, 0.2), QSizeF(w * 0.4, h * 0.42));
        p.setBrush(QColor(245, 247, 252, 240));
        p.drawRoundedRect(win, 5, 5);
        p.setBrush(QColor(0x3F, 0x86, 0xE8));
        p.drawRoundedRect(QRectF(win.left(), win.top(), win.width(), win.height() * 0.2), 5, 5);
        p.setBrush(QColor(0x2A, 0x2C, 0x32, 200));
        for (int i = 0; i < 3; ++i)
            p.drawRoundedRect(QRectF(win.left() + win.width() * 0.08, win.top() + win.height() * (0.34 + 0.2 * i), win.width() * (0.8 - 0.18 * i), win.height() * 0.07), 2, 2);
        p.setBrush(QColor(0x2F, 0xA3, 0x6B, 230));
        p.drawEllipse(at(0.82, 0.78), h * 0.13, h * 0.13);
        p.setBrush(QColor(255, 255, 255, 220));
        p.drawRoundedRect(QRectF(at(0.36, 0.82), QSizeF(w * 0.3, h * 0.06)), 2, 2);
    }

    QHash<QString, QPixmap>& pixmapCache()
    {
        static QHash<QString, QPixmap> cache;
        return cache;
    }

    QString cacheKey(const char* kind, const QSizeF& size, qreal dpr, int extra = 0)
    {
        return QStringLiteral("%1|%2|%3|%4|%5").arg(QLatin1String(kind)).arg(qRound(size.width())).arg(qRound(size.height())).arg(qRound(dpr * 100)).arg(extra);
    }

    QPixmap desktopPixmap(const QSizeF& size, qreal dpr)
    {
        auto& cache = pixmapCache();
        const QString key = cacheKey("desk", size, dpr);
        const auto it = cache.constFind(key);
        if (it != cache.constEnd())
            return *it;
        if (cache.size() > 48)
            cache.clear();
        QPixmap pm(qCeil(size.width() * dpr), qCeil(size.height() * dpr));
        pm.setDevicePixelRatio(dpr);
        pm.fill(QColor(0x23, 0x24, 0x29));
        QPainter q(&pm);
        q.setRenderHint(QPainter::Antialiasing);
        desktopScene(q, QRectF(QPointF(0, 0), size));
        q.end();
        cache.insert(key, pm);
        return pm;
    }

    // Размытие «коробкой» по маленькой картинке (ей хватает пары проходов, пикселей мало)
    void boxBlur(QImage& img, int radius)
    {
        if (radius < 1 || img.isNull())
            return;
        const int w = img.width(), h = img.height();
        QImage tmp(img.size(), img.format());
        auto pass = [&](const QImage& in, QImage& out, bool horizontal) {
            const int len = horizontal ? w : h;
            const int lines = horizontal ? h : w;
            for (int line = 0; line < lines; ++line)
            {
                auto get = [&](int i) -> QRgb {
                    i = std::clamp(i, 0, len - 1);
                    return horizontal ? reinterpret_cast<const QRgb*>(in.constScanLine(line))[i]
                                      : reinterpret_cast<const QRgb*>(in.constScanLine(i))[line];
                };
                int sa = 0, sr = 0, sg = 0, sb = 0;
                for (int i = -radius; i <= radius; ++i)
                {
                    const QRgb c = get(i);
                    sa += qAlpha(c);
                    sr += qRed(c);
                    sg += qGreen(c);
                    sb += qBlue(c);
                }
                const int div = radius * 2 + 1;
                for (int i = 0; i < len; ++i)
                {
                    const QRgb v = qRgba(sr / div, sg / div, sb / div, sa / div);
                    if (horizontal)
                        reinterpret_cast<QRgb*>(out.scanLine(line))[i] = v;
                    else
                        reinterpret_cast<QRgb*>(out.scanLine(i))[line] = v;
                    const QRgb add = get(i + radius + 1), sub = get(i - radius);
                    sa += qAlpha(add) - qAlpha(sub);
                    sr += qRed(add) - qRed(sub);
                    sg += qGreen(add) - qGreen(sub);
                    sb += qBlue(add) - qBlue(sub);
                }
            }
        };
        for (int n = 0; n < 2; ++n)
        {
            pass(img, tmp, true);
            pass(tmp, img, false);
        }
    }

    // Размытая копия рабочего стола; sigma — сила в логических пикселях превью
    QPixmap blurredDesktop(const QSizeF& size, qreal dpr, qreal sigma)
    {
        auto& cache = pixmapCache();
        const QString key = cacheKey("blur", size, dpr, qRound(sigma * 4));
        const auto it = cache.constFind(key);
        if (it != cache.constEnd())
            return *it;
        if (cache.size() > 48)
            cache.clear();
        const QImage src = desktopPixmap(size, dpr).toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const qreal radius = sigma * dpr;                     // в пикселях устройства
        const int factor = std::max(1, static_cast<int>(radius / 2.0)); // во сколько раз уменьшаем перед размытием
        QImage small = src;
        if (factor > 1)
            small = src.scaled(std::max(4, src.width() / factor), std::max(4, src.height() / factor), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        boxBlur(small, std::max(1, qRound(radius / factor)));
        QPixmap pm = QPixmap::fromImage(small.scaled(src.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        pm.setDevicePixelRatio(dpr);
        cache.insert(key, pm);
        return pm;
    }

    // ---------- Значки и фигуры ----------

    void drawSun(QPainter& p, const QPointF& c, qreal rad, const QColor& col)
    {
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawEllipse(c, rad * 0.55, rad * 0.55);
        p.setPen(QPen(col, std::max(1.0, rad * 0.14), Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 8; ++i)
        {
            const qreal a = i * kPi / 4;
            const QPointF d(std::cos(a), std::sin(a));
            p.drawLine(c + d * rad * 0.78, c + d * rad);
        }
        p.restore();
    }

    void drawMoon(QPainter& p, const QPointF& c, qreal rad, const QColor& col)
    {
        QPainterPath full, cut;
        full.addEllipse(c, rad * 0.8, rad * 0.8);
        cut.addEllipse(c + QPointF(rad * 0.4, -rad * 0.28), rad * 0.72, rad * 0.72);
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawPath(full.subtracted(cut));
        p.restore();
    }

    // Значок приложения: цветной квадрат с белой фигурой; onFill — на цветной плитке: белый квадрат с цветной фигурой
    void appIcon(QPainter& p, const QRectF& r, int i, bool onFill)
    {
        const QColor c = appColor(i);
        const qreal rad = r.width() * 0.26;
        p.save();
        p.setPen(Qt::NoPen);
        if (onFill)
            p.setBrush(QColor(255, 255, 255, 235));
        else
        {
            QLinearGradient g(r.topLeft(), r.bottomRight());
            g.setColorAt(0, c.lighter(118));
            g.setColorAt(1, c.darker(112));
            p.setBrush(g);
        }
        p.drawRoundedRect(r, rad, rad);
        if (r.width() >= 9)
        {
            const qreal s = r.width() * 0.2;
            const QPointF m = r.center();
            p.setBrush(onFill ? c : QColor(255, 255, 255, 235));
            switch (i % 4)
            {
            case 0:
                p.drawEllipse(m, s, s);
                break;
            case 1:
            {
                QPainterPath t;
                t.moveTo(m.x() - s * 0.7, m.y() - s);
                t.lineTo(m.x() + s, m.y());
                t.lineTo(m.x() - s * 0.7, m.y() + s);
                t.closeSubpath();
                p.drawPath(t);
                break;
            }
            case 2:
                p.drawRoundedRect(QRectF(m.x() - s, m.y() - s * 0.2, s * 0.6, s * 1.2), s * 0.15, s * 0.15);
                p.drawRoundedRect(QRectF(m.x() - s * 0.2, m.y() - s, s * 0.6, s * 2.0), s * 0.15, s * 0.15);
                p.drawRoundedRect(QRectF(m.x() + s * 0.6, m.y() - s * 0.6, s * 0.5, s * 1.6), s * 0.15, s * 0.15);
                break;
            default:
            {
                QPainterPath d;
                d.moveTo(m.x(), m.y() - s * 1.1);
                d.lineTo(m.x() + s * 1.1, m.y());
                d.lineTo(m.x(), m.y() + s * 1.1);
                d.lineTo(m.x() - s * 1.1, m.y());
                d.closeSubpath();
                p.drawPath(d);
                break;
            }
            }
        }
        p.restore();
    }

    // Обложка альбома: градиент, «солнце» и холм
    void drawArt(QPainter& p, const QRectF& r, qreal rad)
    {
        QPainterPath shape;
        shape.addRoundedRect(r, rad, rad);
        QLinearGradient g(r.topLeft(), r.bottomRight());
        g.setColorAt(0, QColor(0xF4, 0x3F, 0x5E));
        g.setColorAt(0.55, QColor(0xA8, 0x55, 0xF7));
        g.setColorAt(1, QColor(0x4B, 0x3A, 0xA8));
        p.save();
        p.setPen(Qt::NoPen);
        p.fillPath(shape, g);
        p.setBrush(QColor(255, 255, 255, 85));
        p.drawEllipse(QPointF(r.left() + r.width() * 0.68, r.top() + r.height() * 0.34), r.width() * 0.2, r.width() * 0.2);
        QPainterPath hill;
        hill.moveTo(r.left(), r.bottom());
        hill.lineTo(r.left(), r.top() + r.height() * 0.78);
        hill.quadTo(r.left() + r.width() * 0.4, r.top() + r.height() * 0.5, r.right(), r.top() + r.height() * 0.82);
        hill.lineTo(r.right(), r.bottom());
        hill.closeSubpath();
        p.fillPath(hill.intersected(shape), QColor(20, 20, 24, 95));
        p.restore();
    }

    // Треугольник «вперёд/назад»; bar — с чёрточкой (пропуск трека)
    void drawTri(QPainter& p, const QPointF& c, qreal s, bool right, const QColor& col, bool bar)
    {
        const qreal d = right ? 1 : -1;
        const qreal shift = bar ? -d * s * 0.12 : 0;
        QPainterPath t;
        t.moveTo(c.x() + shift - d * s * 0.45, c.y() - s * 0.5);
        t.lineTo(c.x() + shift + d * s * 0.45, c.y());
        t.lineTo(c.x() + shift - d * s * 0.45, c.y() + s * 0.5);
        t.closeSubpath();
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawPath(t);
        if (bar)
        {
            const qreal bw = std::max(1.0, s * 0.14);
            p.drawRoundedRect(QRectF(c.x() + d * s * 0.5 - bw / 2, c.y() - s * 0.5, bw, s), bw / 2, bw / 2);
        }
        p.restore();
    }

    // Стрелка с наконечниками на обоих концах (горизонтальная или вертикальная)
    void drawDoubleArrow(QPainter& p, const QPointF& a, const QPointF& b, const QColor& col, qreal width)
    {
        p.save();
        p.setPen(QPen(col, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(a, b);
        const bool horizontal = std::abs(b.x() - a.x()) >= std::abs(b.y() - a.y());
        const qreal s = width * 2.6;
        auto head = [&](const QPointF& tip, qreal dir) {
            if (horizontal)
            {
                p.drawLine(tip, tip + QPointF(dir * s, -s));
                p.drawLine(tip, tip + QPointF(dir * s, s));
            }
            else
            {
                p.drawLine(tip, tip + QPointF(-s, dir * s));
                p.drawLine(tip, tip + QPointF(s, dir * s));
            }
        };
        head(a, 1);
        head(b, -1);
        p.restore();
    }

    // ---------- Плитки и мини-меню ----------

    struct TileOpt
    {
        int style = 0;       // 0 Classic, 1 Studio, 2 Bento, 3 Fluent
        bool label = true;
        int fill = 0;        // 0 нет, 1 цвет иконки, 2 размытая иконка
        int fillAlpha = 85;  // %
        QString caption;     // вместо полоски-подписи — короткий текст («2×2»)
    };

    void drawTile(QPainter& p, const QRectF& r, const Look& l, const TileOpt& o, int i, qreal rad)
    {
        const QColor c = appColor(i);
        const qreal w = r.width(), h = r.height();
        const int fa = std::clamp(o.fillAlpha, 20, 100) * 255 / 100;
        p.save();
        p.setPen(Qt::NoPen);
        if (o.fill == 1)
        {
            p.setBrush(withAlpha(c.darker(120), fa));
            p.drawRoundedRect(r, rad, rad);
        }
        else if (o.fill == 2)
        {
            p.setBrush(withAlpha(c.darker(215), fa));
            p.drawRoundedRect(r, rad, rad);
            QRadialGradient g(QPointF(r.left() + w * 0.38, r.top() + h * 0.36), w * 0.95);
            g.setColorAt(0, withAlpha(c.lighter(112), fa));
            g.setColorAt(1, withAlpha(c.darker(230), 0));
            p.setBrush(g);
            p.drawRoundedRect(r, rad, rad);
        }
        else
        {
            QColor base = l.tile;
            base.setAlpha(std::clamp(base.alpha() * 2, 30, 80)); // чуть плотнее настоящего, иначе на мелком эскизе не видно
            p.setBrush(base);
            p.drawRoundedRect(r, rad, rad);
            QLinearGradient g(r.topLeft(), r.bottomRight());
            g.setColorAt(0, withAlpha(c, o.style == 2 ? 95 : 40));
            g.setColorAt(1, withAlpha(c, o.style == 2 ? 14 : 0));
            p.setBrush(g);
            p.drawRoundedRect(r, rad, rad);
            if (o.style == 3)
            {
                p.setPen(QPen(withAlpha(l.text, 28), 1));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
            }
        }
        p.restore();

        const bool label = o.label && w >= 7;
        const bool left = label && (o.style == 1 || o.style == 2);
        const qreal pad = w * 0.14;
        const qreal s = std::min(w, h) * (label ? 0.4 : 0.52);
        const qreal ix = left ? r.left() + pad : r.center().x() - s / 2;
        const qreal iy = label ? r.top() + h * 0.14 : r.center().y() - s / 2;
        appIcon(p, QRectF(ix, iy, s, s), i, o.fill != 0);
        if (label)
        {
            static const qreal widths[] = {0.62, 0.5, 0.7, 0.46, 0.58, 0.52, 0.66, 0.44};
            if (!o.caption.isEmpty())
            {
                drawSmallText(p, QRectF(r.left() + pad * 0.5, r.bottom() - h * 0.36, w - pad, h * 0.3), o.caption, std::clamp(h * 0.2, 6.5, 11.0),
                              o.fill ? QColor(255, 255, 255, 230) : withAlpha(l.text, 215), (left ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::AlignVCenter, true);
                return;
            }
            const qreal bh = std::max(1.4, h * 0.075);
            const qreal bw = std::min(w - 2 * pad, w * widths[i % 8]);
            const qreal bx = o.style == 3 ? r.center().x() - bw / 2 : r.left() + pad;
            p.save();
            p.setPen(Qt::NoPen);
            p.setBrush(o.fill ? QColor(255, 255, 255, 215) : withAlpha(l.text, 200));
            p.drawRoundedRect(QRectF(bx, r.bottom() - h * 0.2 - bh / 2, bw, bh), bh / 2, bh / 2);
            p.restore();
        }
    }

    // Сетка из cols×rows одинаковых плиток по центру area
    void drawGrid(QPainter& p, const QRectF& area, const Look& l, const TileOpt& o, int cols, int rows, qreal gap, qreal rad, int first = 0)
    {
        const qreal s = std::min((area.width() - gap * (cols - 1)) / cols, (area.height() - gap * (rows - 1)) / rows);
        const qreal gw = cols * s + gap * (cols - 1);
        const qreal gh = rows * s + gap * (rows - 1);
        const qreal x0 = area.center().x() - gw / 2;
        const qreal y0 = area.center().y() - gh / 2;
        for (int row = 0; row < rows; ++row)
            for (int col = 0; col < cols; ++col)
                drawTile(p, QRectF(x0 + col * (s + gap), y0 + row * (s + gap), s, s), l, o, first + row * cols + col, rad);
    }

    // Карточка-окно (меню или его кусок): подложка с тенью и рамкой
    void drawCard(QPainter& p, const QRectF& r, const Look& l, qreal rad, int minAlpha = 240)
    {
        QColor c = l.panel;
        c.setAlpha(std::max(c.alpha(), minAlpha));
        shadow(p, r, rad, 4);
        p.save();
        p.setPen(l.border.alpha() ? QPen(l.border, 1) : QPen(Qt::NoPen));
        p.setBrush(c);
        p.drawRoundedRect(r, rad, rad);
        p.restore();
    }

    // Кусок меню: заголовок группы и сетка плиток
    void drawGroupFragment(QPainter& p, const QRectF& area, const Look& l, const TileOpt& o, int cols, int rows)
    {
        const qreal rad = std::min(l.radius * area.width() / 240.0, area.height() / 5);
        drawCard(p, area, l, rad);
        const qreal pad = area.height() * 0.09;
        const QRectF in = area.adjusted(pad * 1.2, pad, -pad * 1.2, -pad);
        const qreal bh = std::max(2.0, in.height() * 0.06);
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.text, 215));
        p.drawRoundedRect(QRectF(in.left(), in.top(), in.width() * 0.22, bh), bh / 2, bh / 2);
        p.restore();
        const QRectF grid = in.adjusted(0, in.height() * 0.13, 0, 0);
        const qreal gap = grid.width() * 0.03;
        drawGrid(p, grid, l, o, cols, rows, gap, std::min(l.tileRadius * grid.width() / 90.0, grid.width() * 0.05));
    }

    struct MenuOpt
    {
        int style = 0;        // 0 Classic, 1 Studio, 2 Bento, 3 Fluent
        bool labels = true;
        int fill = 0;
        int fillAlpha = 85;
        bool sheet = false;   // один лист под содержимым и линии вместо карточек (Fluent)
        bool panel = true;    // рисовать подложку окна (для стекла рисует вызывающий)
        bool status = true;   // нижняя строка
        bool player = false;  // мини-плеер справа от поиска
        QColor accent;        // не задан — акцент темы
    };

    struct MenuLayout
    {
        QRectF search, area, status;
    };

    // Мини-плеер в строке поиска
    void drawCompactPlayer(QPainter& p, const QRectF& R, const Look& l, const QColor& tintA, const QColor& tintB, bool round)
    {
        const qreal h = R.height();
        const qreal rr = round ? h / 2 : h * 0.28;
        p.save();
        p.setPen(QPen(withAlpha(l.text, 36), 1));
        p.setBrush(withAlpha(l.text, 22));
        p.drawRoundedRect(R, rr, rr);
        const qreal pad = h * 0.12;
        const QRectF art(R.left() + pad, R.top() + pad, h - 2 * pad, h - 2 * pad);
        drawArt(p, art, round ? art.width() / 2 : art.width() * 0.22);
        const qreal tx = art.right() + h * 0.25;
        const qreal bh = std::max(1.2, h * 0.13);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.text, 225));
        p.drawRoundedRect(QRectF(tx, R.top() + h * 0.3, R.width() * 0.26, bh), bh / 2, bh / 2);
        p.setBrush(withAlpha(l.text, 110));
        p.drawRoundedRect(QRectF(tx, R.top() + h * 0.56, R.width() * 0.17, bh * 0.85), bh / 2, bh / 2);
        const qreal cy = R.center().y();
        const qreal pr = h * 0.3;
        const qreal nextX = R.right() - pad - h * 0.3;
        const qreal playX = nextX - h * 0.62;
        const qreal prevX = playX - h * 0.62;
        QLinearGradient g(playX - pr, cy - pr, playX + pr, cy + pr);
        g.setColorAt(0, tintA);
        g.setColorAt(1, tintB);
        p.setBrush(g);
        p.drawEllipse(QPointF(playX, cy), pr, pr);
        drawTri(p, QPointF(playX + pr * 0.06, cy), pr * 0.9, true, isLight(tintA) ? QColor(20, 20, 24) : QColor(255, 255, 255), false);
        drawTri(p, QPointF(prevX, cy), h * 0.3, false, withAlpha(l.text, 200), true);
        drawTri(p, QPointF(nextX, cy), h * 0.3, true, withAlpha(l.text, 200), true);
        p.restore();
    }

    // Мини-меню: боковая панель, поиск, две группы, строка состояния. Стиль меняет вид группы, плиток и поиска.
    MenuLayout drawMenu(QPainter& p, const QRectF& R, const Look& l, const MenuOpt& o)
    {
        const qreal k = R.width() / 240.0;
        const qreal rad = panelRadius(l, R);
        const QColor acc = o.accent.isValid() ? o.accent : l.accent;
        const qreal hair = std::max(0.8, k);
        MenuLayout out;

        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        if (o.panel)
        {
            if (l.panel.alpha() > 220)
                shadow(p, R, rad, 3 * k + 1);
            p.setPen(l.border.alpha() ? QPen(l.border, 1) : QPen(Qt::NoPen));
            p.setBrush(l.panel);
            p.drawRoundedRect(R, rad, rad);
            if (o.sheet)
            {
                // Fluent: один лист под содержимым
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(255, 255, 255, l.light ? 130 : 20));
                p.drawRoundedRect(R.adjusted(18 * k, hair, -hair, -(o.status ? 9 : 1) * k), 4 * k, 4 * k);
            }
            else if (o.style == 3)
            {
                // «Стекло»: слабый блик сверху — «стекло»
                QLinearGradient g(R.topLeft(), QPointF(R.left(), R.top() + R.height() * 0.5));
                g.setColorAt(0, QColor(255, 255, 255, l.light ? 70 : 22));
                g.setColorAt(1, QColor(255, 255, 255, 0));
                p.setPen(Qt::NoPen);
                p.setBrush(g);
                p.drawRoundedRect(R, rad, rad);
            }
        }

        // Боковая панель
        const qreal sw = 18 * k;
        if (o.style == 1)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(l.light ? QColor(0, 0, 0, 14) : QColor(0, 0, 0, 70));
            p.drawRoundedRect(QRectF(R.left() + hair, R.top() + hair, sw, R.height() - 2 * hair), rad * 0.6, rad * 0.6);
        }
        const qreal isz = 6.2 * k;
        for (int i = 0; i < 3; ++i)
        {
            const QPointF c(R.left() + sw / 2, R.top() + (10 + 11 * i) * k);
            QColor ic = i == 0 ? withAlpha(l.text, 235) : withAlpha(l.text, 130);
            if (i == 0)
            {
                const QRectF bg(c.x() - 5 * k, c.y() - 5 * k, 10 * k, 10 * k);
                p.setPen(Qt::NoPen);
                if (o.style == 2)
                {
                    QLinearGradient g(bg.topLeft(), bg.bottomRight());
                    g.setColorAt(0, acc.lighter(115));
                    g.setColorAt(1, lerp(acc, QColor(0x8B, 0x8F, 0x98), 0.5));
                    p.setBrush(g);
                    p.drawRoundedRect(bg, 3 * k, 3 * k);
                    ic = QColor(255, 255, 255);
                }
                else
                {
                    p.setBrush(withAlpha(l.text, o.style == 1 ? 22 : 30));
                    p.drawRoundedRect(bg, 2.5 * k, 2.5 * k);
                    p.setBrush(acc);
                    p.drawRoundedRect(QRectF(R.left() + 0.6 * k, c.y() - 3 * k, 1.3 * k, 6 * k), 0.65 * k, 0.65 * k);
                }
            }
            p.setPen(QPen(ic, hair, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const QRectF b(c.x() - isz / 2, c.y() - isz / 2, isz, isz);
            if (i == 0)
            {
                const qreal q = isz * 0.42;
                for (int j = 0; j < 4; ++j)
                    p.drawRoundedRect(QRectF(b.left() + (j % 2) * (isz - q), b.top() + (j / 2) * (isz - q), q, q), 0.5 * k, 0.5 * k);
            }
            else if (i == 1)
            {
                for (int j = 0; j < 3; ++j)
                {
                    const qreal y = b.top() + isz * (0.1 + 0.4 * j);
                    p.drawLine(QPointF(b.left() + isz * 0.34, y), QPointF(b.right(), y));
                    p.drawPoint(QPointF(b.left() + isz * 0.08, y));
                }
            }
            else
                p.drawRoundedRect(b.adjusted(isz * 0.12, 0, -isz * 0.12, 0), 1.2 * k, 1.2 * k);
        }
        const qreal bottomY = R.bottom() - (o.status ? 14 : 8) * k;
        p.setPen(QPen(withAlpha(l.text, 85), hair));
        p.setBrush(Qt::NoBrush);
        for (int j = 0; j < 3; ++j)
            p.drawEllipse(QPointF(R.left() + sw / 2, bottomY - j * 10 * k), 2.4 * k, 2.4 * k);

        // Поиск
        const qreal rowH = 10 * k;
        const QRectF search(R.left() + sw + 4 * k, R.top() + 6 * k, R.width() * (o.player ? 0.30 : 0.42), rowH);
        out.search = search;
        {
            const qreal sr = o.style == 2 ? rowH / 2 : o.style == 1 ? 1.5 * k : 3.5 * k;
            if (o.style == 1)
            {
                p.setPen(QPen(withAlpha(l.text, 60), hair));
                p.setBrush(Qt::NoBrush);
            }
            else
            {
                p.setPen(Qt::NoPen);
                p.setBrush(withAlpha(l.text, 26));
            }
            p.drawRoundedRect(search, sr, sr);
            const QPointF lc(search.left() + 5.5 * k, search.center().y() - 0.3 * k);
            p.setPen(QPen(withAlpha(l.text, 150), hair, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(lc, 1.8 * k, 1.8 * k);
            p.drawLine(lc + QPointF(1.3 * k, 1.3 * k), lc + QPointF(2.5 * k, 2.5 * k));
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.text, 70));
            p.drawRoundedRect(QRectF(search.left() + 10 * k, search.center().y() - 0.9 * k, search.width() * 0.4, 1.8 * k), 0.9 * k, 0.9 * k);
        }
        if (o.player)
        {
            const QRectF pill(search.right() + 6 * k, search.top(), R.width() * 0.34, rowH);
            const bool art = Settings::get().mediaColor; // как у живого плеера: цвета обложки или нейтральный
            drawCompactPlayer(p, pill, l, art ? QColor(0xF4, 0x3F, 0x5E) : l.text, art ? QColor(0xA8, 0x55, 0xF7) : l.text, o.style == 2 || o.style == 3);
        }

        // Рабочая область: у Studio — крестики сетки
        const qreal ax0 = R.left() + sw + 4 * k, ax1 = R.right() - 5 * k;
        const qreal ay0 = R.top() + 21 * k, ay1 = R.bottom() - (o.status ? 12 : 4) * k;
        out.area = QRectF(ax0, ay0, ax1 - ax0, ay1 - ay0);
        if (o.style == 1)
        {
            p.setPen(QPen(withAlpha(l.text, 30), hair));
            for (qreal x = ax0 + 6 * k; x < ax1; x += 14 * k)
                for (qreal y = ay0 + 14 * k; y < ay1; y += 14 * k)
                {
                    p.drawLine(QPointF(x - 1.1 * k, y), QPointF(x + 1.1 * k, y));
                    p.drawLine(QPointF(x, y - 1.1 * k), QPointF(x, y + 1.1 * k));
                }
        }

        // Две группы
        const qreal gap = 5 * k;
        const qreal gw = (out.area.width() - gap) / 2;
        static const int spec0[][3] = {{0, 0, 1}, {1, 0, 2}, {0, 1, 1}, {1, 1, 1}, {2, 1, 1}};
        static const int spec1[][3] = {{0, 0, 1}, {1, 0, 1}, {2, 0, 1}, {0, 1, 2}, {2, 1, 1}};
        for (int g = 0; g < 2; ++g)
        {
            const QRectF G(ax0 + g * (gw + gap), ay0, gw, out.area.height());
            const bool framed = o.style == 2 || ((o.style == 1 || (o.style == 3 && !o.sheet)) && g == 0);
            if (framed)
            {
                const qreal fr = o.style == 2 ? std::min(l.radius * k * 0.7, 8 * k) : o.style == 1 ? 1 * k : 4 * k;
                p.setPen(QPen(withAlpha(l.text, o.style == 1 ? 50 : 22), hair));
                if (o.style == 1)
                    p.setBrush(Qt::NoBrush);
                else
                {
                    QColor gc = l.group;
                    gc.setAlpha(std::clamp(gc.alpha() * 2, 16, 40));
                    p.setBrush(gc);
                }
                p.drawRoundedRect(G, fr, fr);
            }
            const qreal px = framed ? 3.5 * k : 0.5 * k;
            const qreal ty = G.top() + (framed ? 4.5 : 3.5) * k;
            const qreal bh = 1.9 * k;
            p.setPen(Qt::NoPen);
            if (o.sheet)
                p.fillRect(QRectF(G.left() + px, ty + 3.4 * k, G.width() - 2 * px, hair), withAlpha(l.text, 45));
            if (g == 0)
            {
                qreal x = G.left() + px;
                if (o.style == 1)
                {
                    p.setBrush(withAlpha(l.text, 90));
                    p.drawRect(QRectF(x, ty - bh / 2, 3 * k, bh));
                    x += 4.5 * k;
                }
                p.setBrush(withAlpha(l.text, 215));
                p.drawRoundedRect(QRectF(x, ty - bh / 2, gw * 0.28, bh), bh / 2, bh / 2);
            }
            else
            {
                // Вкладки группы: у каждого стиля свои
                const QRectF t1(G.left() + px, ty - bh / 2, gw * 0.24, bh);
                const QRectF t2(t1.right() + 3 * k, ty - bh / 2, gw * 0.18, bh);
                if (o.style == 0)
                {
                    p.setBrush(withAlpha(l.text, 32));
                    p.drawRoundedRect(t1.adjusted(-2 * k, -2.5 * k, 2 * k, 2.5 * k), 2 * k, 2 * k);
                }
                else if (o.style == 2)
                {
                    p.setBrush(withAlpha(l.text, 38));
                    p.drawRoundedRect(QRectF(t1.left() - 2 * k, ty - 3 * k, t2.right() - t1.left() + 4 * k, 6 * k), 3 * k, 3 * k);
                }
                else
                {
                    p.setBrush(acc);
                    const qreal uw = o.style == 1 ? t1.width() : t1.width() * 0.5;
                    p.drawRoundedRect(QRectF(t1.left(), ty + 3 * k, uw, 0.9 * k), 0.45 * k, 0.45 * k);
                }
                p.setBrush(withAlpha(l.text, 215));
                p.drawRoundedRect(t1, bh / 2, bh / 2);
                p.setBrush(withAlpha(l.text, 110));
                p.drawRoundedRect(t2, bh / 2, bh / 2);
            }

            // Плитки
            const qreal topT = G.top() + (framed ? 9.5 : 8.5) * k;
            const QRectF T(G.left() + px, topT, G.width() - 2 * px, G.bottom() - topT - (framed ? 3.5 : 1) * k);
            const qreal tg = 2.2 * k;
            const qreal cw = (T.width() - 2 * tg) / 3;
            const qreal ch = std::min(cw, (T.height() - tg) / 2);
            const qreal trad = std::min<qreal>(l.tileRadius * k, ch / 3);
            TileOpt to;
            to.style = o.style;
            to.label = o.labels;
            to.fill = o.fill;
            to.fillAlpha = o.fillAlpha;
            const auto& spec = g == 0 ? spec0 : spec1;
            for (int n = 0; n < 5; ++n)
            {
                const int col = spec[n][0], row = spec[n][1], span = spec[n][2];
                const QRectF tr(T.left() + col * (cw + tg), T.top() + row * (ch + tg), span * cw + (span - 1) * tg, ch);
                drawTile(p, tr, l, to, g * 5 + n, trad);
            }
        }

        // Строка состояния
        if (o.status)
        {
            const qreal sy = R.bottom() - 9 * k;
            out.status = QRectF(R.left() + sw, sy, R.width() - sw, 9 * k);
            p.setPen(QPen(withAlpha(l.text, 22), hair));
            p.drawLine(QPointF(R.left() + sw + 3 * k, sy), QPointF(R.right() - 5 * k, sy));
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.text, 75));
            static const qreal widths[] = {14, 17, 14, 16};
            qreal x = R.left() + sw + 5 * k;
            for (qreal wd : widths)
            {
                p.drawRoundedRect(QRectF(x, sy + 3.6 * k, wd * k, 1.8 * k), 0.9 * k, 0.9 * k);
                x += (wd + 6) * k;
            }
            p.setBrush(withAlpha(l.text, 45));
            p.drawRoundedRect(QRectF(R.right() - 14 * k, sy + 3.6 * k, 8 * k, 1.8 * k), 0.9 * k, 0.9 * k);
        }
        p.restore();
        return out;
    }

    MenuOpt skinOpt()
    {
        MenuOpt o;
        o.style = currentSkin();
        return o;
    }

    // ---------- Схема экрана с панелью задач ----------

    // startAt — где стоит кнопка «Пуск» (доля ширины); по умолчанию значки по центру панели
    QRectF screenScene(QPainter& p, const QRectF& r, qreal startAt = -1)
    {
        wallpaper(p, r);
        const qreal tb = std::max(7.0, r.height() * 0.1);
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x10, 0x11, 0x16, 235));
        p.drawRect(QRectF(r.left(), r.bottom() - tb, r.width(), tb));
        const qreal s = tb * 0.46;
        const qreal cy = r.bottom() - tb / 2;
        for (int i = 0; i < 4; ++i)
        {
            const qreal cx = (startAt < 0 ? r.center().x() - 1.5 * s * 1.6 : r.left() + r.width() * startAt) + i * s * 1.6;
            if (i == 0)
            {
                const qreal q = s * 0.46;
                p.setBrush(QColor(0xEC, 0xEE, 0xF2));
                for (int j = 0; j < 4; ++j)
                    p.drawRect(QRectF(cx - s / 2 + (j % 2) * (s - q), cy - s / 2 + (j / 2) * (s - q), q, q));
            }
            else
            {
                p.setBrush(appColor(i + 1));
                p.drawRoundedRect(QRectF(cx - s / 2, cy - s / 2, s, s), s * 0.25, s * 0.25);
            }
        }
        p.restore();
        return QRectF(r.left(), r.top(), r.width(), r.height() - tb);
    }

    // ---------- Мини-плеер: большая панель ----------

    struct PanelOpt
    {
        bool artBg = false;       // обложка на весь фон
        qreal artAlpha = 0.45;
        QColor tintA, tintB;      // цвет кнопки и полосы; не заданы — нейтральный
        bool wave = true;
        bool glow = true;
        qreal phase = 0;
    };

    void drawPlayerPanel(QPainter& p, const QRectF& R, const Look& l, const PanelOpt& o)
    {
        const qreal w = R.width(), h = R.height();
        const qreal rad = std::min(l.radius * w / 240.0 * 1.2, h * 0.22);
        const QColor tA = o.tintA.isValid() ? o.tintA : l.text;
        const QColor tB = o.tintB.isValid() ? o.tintB : tA;
        drawCard(p, R, l, rad, 245);
        QPainterPath shape;
        shape.addRoundedRect(R, rad, rad);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        if (o.artBg)
        {
            const int a = qRound(std::clamp(o.artAlpha, 0.0, 1.0) * 255);
            QLinearGradient g(R.topLeft(), R.bottomRight());
            g.setColorAt(0, QColor(0xF4, 0x3F, 0x5E, a));
            g.setColorAt(0.55, QColor(0xA8, 0x55, 0xF7, a));
            g.setColorAt(1, QColor(0x4B, 0x3A, 0xA8, a));
            p.fillPath(shape, g);
        }
        if (o.glow)
        {
            QLinearGradient g(R.left(), R.bottom() - h * 0.38, R.left(), R.bottom());
            g.setColorAt(0, withAlpha(tA, 0));
            g.setColorAt(1, withAlpha(tA, 85));
            p.fillPath(shape, g);
        }
        const qreal pad = h * 0.1;
        auto bar = [&](qreal x, qreal y, qreal bw, qreal bh, const QColor& c) {
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(x, y, bw, bh), bh / 2, bh / 2);
        };
        qreal ctrlX = 0, ctrlY = 0;
        if (!o.artBg)
        {
            const qreal S = h * 0.44;
            const QRectF art(R.left() + pad * 1.4, R.top() + pad, S, S);
            drawArt(p, art, S * 0.14);
            const qreal tx = art.right() + pad;
            bar(tx, art.top() + S * 0.1, w * 0.26, h * 0.075, withAlpha(l.text, 230));
            bar(tx, art.top() + S * 0.1 + h * 0.13, w * 0.17, h * 0.055, withAlpha(l.text, 120));
            ctrlX = R.left() + w * 0.74;
            ctrlY = art.center().y();
        }
        else
        {
            bar(R.left() + pad * 1.4, R.top() + pad * 1.1, w * 0.26, h * 0.075, withAlpha(l.text, 230));
            bar(R.left() + pad * 1.4, R.top() + pad * 1.1 + h * 0.13, w * 0.17, h * 0.055, withAlpha(l.text, 120));
            ctrlX = R.center().x();
            ctrlY = R.top() + h * 0.42;
        }
        const qreal pr = h * 0.14;
        const qreal cg = w * 0.09;
        drawTri(p, QPointF(ctrlX - cg - pr, ctrlY), h * 0.1, false, withAlpha(l.text, 210), true);
        drawTri(p, QPointF(ctrlX + cg + pr, ctrlY), h * 0.1, true, withAlpha(l.text, 210), true);
        QLinearGradient pg(ctrlX - pr, ctrlY - pr, ctrlX + pr, ctrlY + pr);
        pg.setColorAt(0, tA);
        pg.setColorAt(1, tB);
        p.setPen(Qt::NoPen);
        p.setBrush(pg);
        p.drawEllipse(QPointF(ctrlX, ctrlY), pr, pr);
        p.setBrush(isLight(tA) ? QColor(20, 20, 24) : QColor(255, 255, 255));
        const qreal pw = pr * 0.24, ph = pr * 0.82;
        p.drawRoundedRect(QRectF(ctrlX - pr * 0.4, ctrlY - ph / 2, pw, ph), pw * 0.3, pw * 0.3);
        p.drawRoundedRect(QRectF(ctrlX + pr * 0.16, ctrlY - ph / 2, pw, ph), pw * 0.3, pw * 0.3);

        // Ползунок времени (с волной на пройденной части)
        const qreal sy = R.bottom() - pad * 1.5;
        const qreal sx0 = R.left() + pad * 1.4 + w * 0.075;
        const qreal sx1 = R.right() - pad * 1.4 - w * 0.075;
        bar(R.left() + pad * 1.4, sy - h * 0.02, w * 0.05, h * 0.04, withAlpha(l.text, 120));
        bar(R.right() - pad * 1.4 - w * 0.05, sy - h * 0.02, w * 0.05, h * 0.04, withAlpha(l.text, 120));
        const qreal lw = std::max(1.2, h * 0.028);
        p.setPen(QPen(withAlpha(l.text, 55), lw, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(sx0, sy), QPointF(sx1, sy));
        const qreal px = sx0 + (sx1 - sx0) * 0.45;
        QLinearGradient sg(sx0, sy, px, sy);
        sg.setColorAt(0, tA);
        sg.setColorAt(1, tB);
        p.setPen(QPen(QBrush(sg), lw, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (o.wave)
        {
            QPainterPath wv;
            const qreal amp = h * 0.035, wl = w * 0.06;
            const int steps = std::max(8, qRound(px - sx0));
            for (int i = 0; i <= steps; ++i)
            {
                const qreal x = sx0 + (px - sx0) * i / steps;
                const QPointF pt(x, sy + amp * std::sin((x - sx0) / wl * 2 * kPi + o.phase));
                if (i == 0)
                    wv.moveTo(pt);
                else
                    wv.lineTo(pt);
            }
            p.setBrush(Qt::NoBrush);
            p.drawPath(wv);
        }
        else
            p.drawLine(QPointF(sx0, sy), QPointF(px, sy));
        p.setPen(Qt::NoPen);
        p.setBrush(tB);
        p.drawEllipse(QPointF(px, sy), h * 0.04, h * 0.04);
        p.restore();
    }

    PanelOpt livePanelOpt(const Settings& s)
    {
        PanelOpt po;
        po.artBg = s.mediaArt == 1;
        po.artAlpha = std::clamp(s.mediaArtOpacity, 10, 100) / 100.0;
        po.wave = s.mediaWave;
        po.glow = s.mediaGlow;
        if (s.mediaColor)
        {
            po.tintA = QColor(0xF4, 0x3F, 0x5E);
            po.tintB = QColor(0xA8, 0x55, 0xF7);
        }
        return po;
    }

    // ---------- Меню питания: значки пунктов ----------

    void powerIcon(QPainter& p, int i, const QRectF& b, const QColor& c)
    {
        const qreal s = b.width();
        const QPointF m = b.center();
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(c, std::max(1.0, s * 0.12), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        switch (i)
        {
        case 0: // замок
        {
            p.drawRoundedRect(QRectF(b.left() + s * 0.15, m.y(), s * 0.7, s * 0.46), s * 0.1, s * 0.1);
            const qreal x0 = b.left() + s * 0.28;
            QPainterPath sh;
            sh.moveTo(x0, m.y());
            sh.lineTo(x0, b.top() + s * 0.28);
            sh.arcTo(QRectF(x0, b.top() + s * 0.06, s * 0.44, s * 0.44), 180, -180);
            sh.lineTo(x0 + s * 0.44, m.y());
            p.drawPath(sh);
            break;
        }
        case 1: // выход: «дверь» и стрелка
        {
            QPainterPath d;
            d.moveTo(b.left() + s * 0.5, b.top() + s * 0.12);
            d.lineTo(b.left() + s * 0.12, b.top() + s * 0.12);
            d.lineTo(b.left() + s * 0.12, b.bottom() - s * 0.12);
            d.lineTo(b.left() + s * 0.5, b.bottom() - s * 0.12);
            p.drawPath(d);
            p.drawLine(QPointF(b.left() + s * 0.4, m.y()), QPointF(b.right() - s * 0.08, m.y()));
            p.drawLine(QPointF(b.right() - s * 0.3, m.y() - s * 0.2), QPointF(b.right() - s * 0.08, m.y()));
            p.drawLine(QPointF(b.right() - s * 0.3, m.y() + s * 0.2), QPointF(b.right() - s * 0.08, m.y()));
            break;
        }
        case 2: // сон: полумесяц
            drawMoon(p, m, s * 0.55, c);
            break;
        case 3: // гибернация: стрелка вниз к «лотку»
            p.drawLine(QPointF(m.x(), b.top() + s * 0.08), QPointF(m.x(), b.top() + s * 0.62));
            p.drawLine(QPointF(m.x() - s * 0.2, b.top() + s * 0.42), QPointF(m.x(), b.top() + s * 0.62));
            p.drawLine(QPointF(m.x() + s * 0.2, b.top() + s * 0.42), QPointF(m.x(), b.top() + s * 0.62));
            p.drawLine(QPointF(b.left() + s * 0.12, b.bottom() - s * 0.14), QPointF(b.right() - s * 0.12, b.bottom() - s * 0.14));
            break;
        case 4: // перезагрузка: дуга со стрелкой
        {
            const QRectF a = b.adjusted(s * 0.12, s * 0.12, -s * 0.12, -s * 0.12);
            p.drawArc(a, 60 * 16, 280 * 16);
            const QPointF tip(a.center().x() + a.width() / 2 * std::cos(kPi / 3), a.center().y() - a.height() / 2 * std::sin(kPi / 3));
            p.drawLine(tip, tip + QPointF(-s * 0.24, -s * 0.02));
            p.drawLine(tip, tip + QPointF(s * 0.02, -s * 0.24));
            break;
        }
        default: // выключение
            p.drawArc(b.adjusted(s * 0.1, s * 0.14, -s * 0.1, -s * 0.06), 125 * 16, 290 * 16);
            p.drawLine(QPointF(m.x(), b.top() + s * 0.04), QPointF(m.x(), m.y()));
            break;
        }
        p.restore();
    }

    // ---------- Микшер ----------

    void drawMixerCard(QPainter& p, const QRectF& R, const Look& l, bool dashed)
    {
        const qreal rad = std::min(R.width() * 0.18, 8.0);
        drawCard(p, R, l, rad, 245);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        if (dashed)
        {
            p.setPen(QPen(annotation(l), 1.2, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(R.adjusted(-2, -2, 2, 2), rad + 2, rad + 2);
        }
        const qreal ib = R.width() * 0.42;
        Glyphs::draw(p, Glyphs::Kind::Volume, QRectF(R.center().x() - ib / 2, R.top() + R.height() * 0.05, ib, ib), withAlpha(l.text, 210), l.panel);
        static const qreal levels[] = {0.75, 0.45, 0.6};
        const qreal top = R.top() + R.height() * 0.36, bottom = R.bottom() - R.height() * 0.09;
        const qreal lw = std::max(1.6, R.width() * 0.06);
        for (int i = 0; i < 3; ++i)
        {
            const qreal x = R.left() + R.width() * (0.25 + 0.25 * i);
            const qreal y = bottom - (bottom - top) * levels[i];
            p.setPen(QPen(withAlpha(l.text, 55), lw, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(x, top), QPointF(x, bottom));
            p.setPen(QPen(l.accent, lw, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(x, y), QPointF(x, bottom));
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.text, 240));
            p.drawEllipse(QPointF(x, y), lw * 1.3, lw * 1.3);
        }
        p.restore();
    }
}

// ---------------------------------------------------------------------------------------------
// Внешний вид
// ---------------------------------------------------------------------------------------------

void StylePreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const int st = variant() >= 0 ? std::clamp(variant(), 0, 4) : currentSkin();
    Look l = look();
    MenuOpt o;
    o.style = st;
    // У каждого стиля свои цвета: акцент — из его стандартного набора, у выбранного — как сейчас в меню
    static const QColor accents[] = {QColor(0x4C, 0x8D, 0xFF), QColor(0xFF, 0x5A, 0x1F), QColor(0x6E, 0x7B, 0xFF),
                                     QColor::fromRgb(Settings::FluentAccent), QColor(0x7D, 0xD3, 0xFC)};
    o.accent = st == currentSkin() ? Theme::Accent.color() : accents[st];
    if (!l.light) // свой тёмный текст нынешнего стиля на чужих тёмных фонах пропал бы
    {
        l.text = QColor(0xE7, 0xE8, 0xEB);
        l.subText = QColor(0x9A, 0x9D, 0xA6);
    }
    switch (st)
    {
    case 1: // Studio: графит, острые углы
        if (!l.light)
            l.panel = QColor(0x18, 0x19, 0x1D, 250);
        l.radius = 4;
        l.tileRadius = 1;
        break;
    case 2: // Bento: острова-карточки, крупные скругления
        if (!l.light)
            l.panel = QColor(0x1E, 0x1C, 0x38, 240);
        l.radius = 20;
        l.tileRadius = 12;
        break;
    case 3: // Fluent: стекло
        l.panel = l.light ? QColor(0xF3, 0xF6, 0xFC, 200) : QColor(0x1C, 0x2A, 0x40, 205);
        l.radius = 8;
        l.tileRadius = 4;
        o.sheet = true;
        break;
    case 4: // Стекло: почти прозрачное, крупные скругления (рисуется как Fluent)
        l.panel.setAlpha(l.light ? 90 : 70);
        l.radius = 18;
        l.tileRadius = 10;
        o.style = 3;
        break;
    default: // Classic
        l.radius = 8;
        l.tileRadius = 3;
        break;
    }
    // Крупно, левый верхний угол меню: на целом меню углы, рамки и значки стилей не разглядеть
    if (st == 0)
        l.panel = l.light ? QColor(0xF4, 0xF5, 0xF7) : QColor(0x24, 0x26, 0x2C);
    const qreal w = r.width() * 1.62;
    drawMenu(p, QRectF(r.left() + r.width() * 0.08, r.top() + r.height() * 0.11, w, w / 1.9), l, o);
}

// Каждый набор — каким он будет, а не нынешний вид с поправкой: иначе карточки не отличить
void PresetPreview::paintPreview(QPainter& p, const QRectF& r)
{
    // «Свои настройки» — не ещё один готовый вид, а «соберу сам»: три ползунка вместо меню.
    // Раньше, пока ничего не меняли, картинка совпадала со «Стандартным» точь-в-точь.
    if (variant() == 0)
    {
        const Look l = look();
        p.drawPixmap(r.topLeft(), desktopPixmap(r.size(), devicePixelRatioF()));
        const QRectF m = fitRect(r, 1.9, 0.08);
        QColor panel = l.panel;
        panel.setAlpha(245);
        p.setPen(Qt::NoPen);
        p.setBrush(panel);
        p.drawRoundedRect(m, panelRadius(l, m), panelRadius(l, m));
        const qreal pad = m.width() * 0.16, step = m.height() * 0.24, th = qMax(2.0, m.height() * 0.035), knob = qMax(3.5, m.height() * 0.07);
        const qreal at[3] = {0.7, 0.3, 0.55};
        for (int i = 0; i < 3; ++i)
        {
            const qreal y = m.center().y() + (i - 1) * step, x = m.left() + pad + (m.width() - 2 * pad) * at[i];
            p.setBrush(withAlpha(l.text, 60));
            p.drawRoundedRect(QRectF(m.left() + pad, y - th / 2, m.width() - 2 * pad, th), th / 2, th / 2);
            p.setBrush(l.text);
            p.drawRoundedRect(QRectF(m.left() + pad, y - th / 2, x - m.left() - pad, th), th / 2, th / 2);
            p.drawEllipse(QPointF(x, y), knob, knob);
        }
        return;
    }
    Settings f = Settings::get();
    {
        Settings std;
        std.skin = f.skin;
        Skin::current().preset(std);
        f = std;
    }
    if (variant() == 6)
        f.effect = Settings::Effect::Blur, f.opacity = 35;
    else if (variant() == 9)
        f.effect = f.skin == 4 ? f.effect : Settings::Effect::Blur, f.opacity = 0;
    else if (variant() == 7)
        f.effect = Settings::Effect::None, f.opacity = 100;

    Look l = look();
    if (!l.light)
    {
        l.panel = f.background;
        l.text = f.textColor;
    }
    l.accent = f.accent;
    l.radius = f.radius;
    l.panel.setAlpha(f.opacity * 255 / 100);

    const qreal dpr = devicePixelRatioF();
    p.drawPixmap(r.topLeft(), desktopPixmap(r.size(), dpr));
    const QRectF m = variant() == 5 ? fitRect(r, 2.1, 0.2) : fitRect(r, 1.9, 0.08);
    const qreal rad = panelRadius(l, m);
    QPainterPath shape;
    shape.addRoundedRect(m, rad, rad);
    if (l.panel.alpha() > 220)
        shadow(p, m, rad, 4);
    if (f.effect != Settings::Effect::None)
    {
        p.save();
        p.setClipPath(shape, Qt::IntersectClip);
        p.drawPixmap(r.topLeft(), blurredDesktop(r.size(), dpr, variant() == 6 ? 1.5 : 4.0));
        p.restore();
    }
    p.save();
    p.setPen(l.border.alpha() ? QPen(l.border, 1) : QPen(Qt::NoPen));
    p.setBrush(l.panel);
    p.drawRoundedRect(m, rad, rad);
    p.restore();
    MenuOpt o = skinOpt();
    o.panel = false;
    o.status = false;
    p.save();
    p.setClipPath(shape, Qt::IntersectClip);
    drawMenu(p, variant() == 8 ? QRectF(m.topLeft(), m.size() * 1.6) : m, l, o); // крупный — то же меню ближе
    p.restore();
}

void ThemePreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const int v = variant() >= 0 ? variant() : Settings::get().theme;
    const MenuOpt o = skinOpt();
    const QRectF m = fitRect(r, 1.9, 0.08);
    // Здесь важно «тёмная или светлая», а не прозрачность: подложка почти сплошная
    const auto look = [](bool light) {
        Look l = PreviewWidget::look(light);
        l.panel.setAlpha(std::max(l.panel.alpha(), 238));
        return l;
    };
    switch (v)
    {
    case 1:
        drawMenu(p, m, look(true), o);
        break;
    case 2:
    {
        // Как в Windows: половина тёмная, половина светлая, и значок Windows
        drawMenu(p, m, look(false), o);
        const qreal skew = m.width() * 0.07;
        p.save();
        QPainterPath half;
        half.moveTo(m.center().x() + skew, m.top() - 1);
        half.lineTo(m.right() + 3, m.top() - 1);
        half.lineTo(m.right() + 3, m.bottom() + 1);
        half.lineTo(m.center().x() - skew, m.bottom() + 1);
        half.closeSubpath();
        p.setClipPath(half, Qt::IntersectClip);
        drawMenu(p, m, look(true), o);
        p.restore();
        p.save();
        p.setPen(QPen(QColor(255, 255, 255, 110), 1));
        p.drawLine(QPointF(m.center().x() + skew, m.top()), QPointF(m.center().x() - skew, m.bottom()));
        const qreal bs = m.height() * 0.2;
        const QRectF badge(m.right() - bs * 1.4, m.top() + bs * 0.35, bs, bs);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x14, 0x16, 0x1E, 225));
        p.drawEllipse(badge);
        p.setBrush(QColor(0xEC, 0xEE, 0xF2));
        const qreal q = bs * 0.2, g = bs * 0.05;
        for (int j = 0; j < 4; ++j)
            p.drawRect(QRectF(badge.center().x() - q - g / 2 + (j % 2) * (q + g), badge.center().y() - q - g / 2 + (j / 2) * (q + g), q, q));
        p.restore();
        break;
    }
    case 3:
    {
        // По расписанию: светлая днём (солнце), тёмная вечером (луна)
        drawMenu(p, m, look(false), o);
        const Settings& s = Settings::get();
        const qreal w = m.width() * 0.52, h = m.height() * 0.56;
        const QRectF P(m.center().x() - w / 2, m.center().y() - h / 2, w, h);
        const qreal prad = h * 0.3;
        shadow(p, P, prad, 6);
        p.save();
        QPainterPath shape;
        shape.addRoundedRect(P, prad, prad);
        p.setClipPath(shape, Qt::IntersectClip);
        p.fillRect(QRectF(P.left(), P.top(), w / 2, h), QColor(0xE4, 0xE5, 0xE8));
        p.fillRect(QRectF(P.center().x(), P.top(), w / 2, h), QColor(0x1E, 0x1F, 0x24));
        p.restore();
        const qreal ir = h * 0.21;
        drawSun(p, QPointF(P.left() + w * 0.25, P.top() + h * 0.37), ir, QColor(0x3A, 0x3D, 0x45));
        drawMoon(p, QPointF(P.left() + w * 0.75, P.top() + h * 0.37), ir, QColor(0xE5, 0xE7, 0xEB));
        const qreal px = std::clamp(h * 0.19, 7.0, 12.0);
        drawSmallText(p, QRectF(P.left(), P.top() + h * 0.64, w / 2, h * 0.28), minutesText(s.lightFromMin), px, QColor(0x2A, 0x2C, 0x32), Qt::AlignCenter, true);
        drawSmallText(p, QRectF(P.center().x(), P.top() + h * 0.64, w / 2, h * 0.28), minutesText(s.darkFromMin), px, QColor(0xC7, 0xCC, 0xE0), Qt::AlignCenter, true);
        break;
    }
    default:
        drawMenu(p, m, look(false), o);
        break;
    }
}

void EffectPreview::paintPreview(QPainter& p, const QRectF& r)
{
    const Settings& s = Settings::get();
    const int effect = variant() >= 0 ? std::clamp(variant(), 0, 3) : static_cast<int>(s.effect);
    const Look l = look();
    const qreal dpr = devicePixelRatioF();
    p.drawPixmap(r.topLeft(), desktopPixmap(r.size(), dpr));

    const QRectF m = fitRect(r, 1.8, 0.1);
    const qreal rad = panelRadius(l, m);
    QColor panel = l.panel;
    if (variant() >= 0) // карточка варианта показывает эффект наглядно, а живое превью — как есть по настройкам
        panel.setAlpha(effect == 0 ? 255 : effect == 3 ? (l.light ? 110 : 90) : (l.light ? 150 : 125));
    if (panel.alpha() > 220)
        shadow(p, m, rad, 4);
    if (effect != 0)
    {
        const qreal sigma = effect == 1 ? 2.0 : 2.0 + std::clamp(s.blurRadius, 4, 120) / 120.0 * 14.0;
        QPainterPath shape;
        shape.addRoundedRect(m, rad, rad);
        p.save();
        p.setClipPath(shape, Qt::IntersectClip);
        p.drawPixmap(r.topLeft(), blurredDesktop(r.size(), dpr, sigma));
        p.restore();
    }
    p.save();
    p.setPen(l.border.alpha() ? QPen(l.border, 1) : QPen(Qt::NoPen));
    p.setBrush(panel);
    p.drawRoundedRect(m, rad, rad);
    p.restore();
    if (effect == 3)
    {
        // Жидкое стекло: светлая кромка (ярче сверху) и блик по верху
        QLinearGradient rim(m.topLeft(), m.bottomLeft());
        rim.setColorAt(0, QColor(255, 255, 255, 200));
        rim.setColorAt(0.5, QColor(255, 255, 255, 45));
        rim.setColorAt(1, QColor(255, 255, 255, 100));
        QLinearGradient sheen(m.topLeft(), QPointF(m.left(), m.top() + m.height() * 0.35));
        sheen.setColorAt(0, QColor(255, 255, 255, 45));
        sheen.setColorAt(1, QColor(255, 255, 255, 0));
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(sheen);
        p.drawRoundedRect(m, rad, rad);
        p.setPen(QPen(QBrush(rim), 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(m.adjusted(0.6, 0.6, -0.6, -0.6), rad, rad);
        p.restore();
    }
    MenuOpt o = skinOpt();
    o.panel = false;
    o.status = false;
    drawMenu(p, m, l, o);
}

void CornerPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const qreal u = r.width() / 200.0;
    const qreal rad = std::min<qreal>(l.radius * 2.0 * u, r.height() * 0.4);
    // Угол окна крупно: окно уходит за правый и нижний край превью
    const QRectF m(r.left() + 26 * u, r.top() + 22 * u, r.width() * 1.4, r.height() * 1.4);
    shadow(p, m, rad, 5 * u);
    QColor panel = l.panel;
    panel.setAlpha(std::max(panel.alpha(), 245));
    p.save();
    if (l.border.alpha())
        p.setPen(QPen(withAlpha(l.border, std::min(255, l.border.alpha() * 5)), std::max(1.2, 1.4 * u)));
    else
        p.setPen(Qt::NoPen);
    p.setBrush(panel);
    p.drawRoundedRect(m, rad, rad);
    p.restore();

    // Содержимое окна: значки боковой панели и поиск
    const qreal off = std::max(12 * u, rad * 0.5);
    p.save();
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 3; ++i)
    {
        p.setBrush(i == 0 ? withAlpha(l.accent, 220) : withAlpha(l.text, 45));
        p.drawRoundedRect(QRectF(m.left() + off, m.top() + off + i * 16 * u, 10 * u, 10 * u), 3 * u, 3 * u);
    }
    p.setBrush(withAlpha(l.text, 30));
    p.drawRoundedRect(QRectF(m.left() + off + 22 * u, m.top() + off, r.width() * 0.42, 11 * u), 4 * u, 4 * u);
    p.setBrush(withAlpha(l.group, std::clamp(l.group.alpha() * 2, 16, 40)));
    p.drawRoundedRect(QRectF(m.left() + off + 22 * u, m.top() + off + 20 * u, r.width() * 0.8, r.height()), 6 * u, 6 * u);

    // Радиус на схеме: две пунктирные линии от центра дуги
    if (rad > 2)
    {
        const QColor an = annotation(l);
        p.setPen(QPen(an, std::max(1.0, u), Qt::DashLine));
        const QPointF c(m.left() + rad, m.top() + rad);
        p.drawLine(c, QPointF(m.left(), c.y()));
        p.drawLine(c, QPointF(c.x(), m.top()));
        p.setPen(Qt::NoPen);
        p.setBrush(an);
        p.drawEllipse(c, 1.6 * u, 1.6 * u);
    }
    p.restore();
}

// ---------------------------------------------------------------------------------------------
// Плитки и группы
// ---------------------------------------------------------------------------------------------

void TileSizePreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Settings& s = Settings::get();
    const Look l = look();
    const QRectF P = r.adjusted(r.width() * 0.05, r.height() * 0.07, -r.width() * 0.05, -r.height() * 0.07);
    drawCard(p, P, l, std::min(l.radius * P.width() / 240.0, P.height() / 5));
    const qreal pad = P.width() * 0.05;
    const QRectF in = P.adjusted(pad, pad, -pad, -pad);
    // Слева крупная 4×4, справа широкая 4×2, под ней средняя 2×2 и маленькая 1×1.
    // Чем больше ячейка в настройках, тем крупнее плитки.
    const qreal fit = std::min(in.width() / 8.6, in.height() / 4.5);
    const qreal c = fit * (0.8 + 0.2 * std::clamp((s.cell - 40) / 80.0, 0.0, 1.0));
    const qreal g = c * 0.12;
    const qreal x0 = in.center().x() - 8.6 * c / 2;
    const qreal y0 = in.center().y() - 4.5 * c / 2;
    const qreal rx = x0 + 4.6 * c;
    const qreal rad = std::min(l.tileRadius * c / 10.0, c * 0.4);
    auto cross = [](int a, int b) { return QString::number(a) + QChar(0x00D7) + QString::number(b); };
    TileOpt to;
    to.style = currentSkin();
    to.caption = cross(4, 4);
    drawTile(p, QRectF(x0, in.center().y() - (4 * c - g) / 2, 4 * c - g, 4 * c - g), l, to, 3, rad);
    to.caption = cross(4, 2);
    drawTile(p, QRectF(rx, y0, 4 * c - g, 2 * c - g), l, to, 2, rad);
    to.caption = cross(2, 2);
    const QRectF medium(rx, y0 + 2.5 * c, 2 * c - g, 2 * c - g);
    drawTile(p, medium, l, to, 1, rad);
    to.label = false;
    to.caption.clear();
    const QRectF small(rx + 2.5 * c, medium.top(), c - g, c - g);
    drawTile(p, small, l, to, 0, rad);
    const qreal px = std::clamp(c * 0.42, 6.5, 10.0);
    drawSmallText(p, QRectF(small.center().x() - c * 0.9, small.bottom() + c * 0.12, c * 1.8, px * 1.3), cross(1, 1), px, l.subText, Qt::AlignCenter, true);
    drawSmallText(p, QRectF(small.center().x() - c * 0.9, small.bottom() + c * 0.12 + px * 1.3, c * 1.8, px * 1.3), QString::number(s.cell) + QStringLiteral(" px"), px, l.subText, Qt::AlignCenter);
}

void LabelsPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const bool labels = variant() >= 0 ? variant() == 1 : Settings::get().showLabels;
    TileOpt to;
    to.style = currentSkin();
    to.label = labels;
    drawGroupFragment(p, fitRect(r, 1.5, 0.07), look(), to, 3, 2);
}

void TileFillPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Settings& s = Settings::get();
    TileOpt to;
    to.style = currentSkin();
    to.label = s.showLabels;
    to.fill = variant() >= 0 ? std::clamp(variant(), 0, 2) : std::clamp(s.tileFill, 0, 2);
    to.fillAlpha = s.tileFillOpacity;
    drawGroupFragment(p, fitRect(r, 1.5, 0.07), look(), to, 3, 2);
}

void ViewModePreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const bool link = variant() >= 3;
    const int mode = variant() % 3;
    const QRectF area = fitRect(r, 1.5, 0.07);
    drawCard(p, area, l, std::min(l.radius * area.width() / 240.0, area.height() / 5));
    const qreal pad = area.height() * 0.1;
    const QRectF in = area.adjusted(pad, pad, -pad, -pad);

    // Значок: папка или глобус
    auto icon = [&](const QRectF& b) {
        p.save();
        if (link)
        {
            p.setPen(QPen(QColor(0xB4, 0xB8, 0xC0), std::max(1.0, b.width() * 0.1)));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(b);
            p.drawEllipse(b.adjusted(b.width() * 0.28, 0, -b.width() * 0.28, 0));
            p.drawLine(QPointF(b.left(), b.center().y()), QPointF(b.right(), b.center().y()));
        }
        else
        {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x77, 0x7B, 0x84));
            p.drawRoundedRect(QRectF(b.left(), b.top() + b.height() * 0.08, b.width() * 0.45, b.height() * 0.3), 1.5, 1.5);
            p.setBrush(QColor(0x9B, 0x9F, 0xA8));
            p.drawRoundedRect(QRectF(b.left(), b.top() + b.height() * 0.2, b.width(), b.height() * 0.68), 1.5, 1.5);
        }
        p.restore();
    };
    auto bar = [&](qreal x, qreal cy, qreal w, qreal h) {
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.text, 200));
        p.drawRoundedRect(QRectF(x, cy - h / 2, w, h), h / 2, h / 2);
        p.restore();
    };
    auto rows = [&](const QRectF& b) {
        const qreal h = b.height() / 3;
        const qreal s = std::min(h * 0.7, b.width() * 0.22);
        for (int i = 0; i < 3; ++i)
        {
            const qreal cy = b.top() + h * (i + 0.5);
            icon(QRectF(b.left(), cy - s / 2, s, s));
            bar(b.left() + s * 1.4, cy, std::min(b.width() - s * 1.4, b.width() * (i == 1 ? 0.45 : 0.62)), std::max(1.4, s * 0.22));
        }
    };
    auto tiles = [&](const QRectF& b) {
        const qreal g = b.width() * 0.06;
        const qreal s = std::min((b.width() - g) / 2, (b.height() - g) / 2);
        for (int i = 0; i < 4; ++i)
        {
            const QRectF t(b.center().x() - s - g / 2 + (i % 2) * (s + g), b.center().y() - s - g / 2 + (i / 2) * (s + g), s, s);
            p.save();
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.text, 28));
            p.drawRoundedRect(t, s * 0.12, s * 0.12);
            p.restore();
            icon(QRectF(t.center().x() - s * 0.22, t.top() + s * 0.16, s * 0.44, s * 0.44));
            bar(t.left() + s * 0.2, t.bottom() - s * 0.2, s * 0.6, std::max(1.4, s * 0.08));
        }
    };
    if (mode == 1)
        rows(in.adjusted(in.width() * 0.15, 0, -in.width() * 0.15, 0));
    else if (mode == 2)
        tiles(in);
    else
    {
        // Как у группы: слева обычная группа плитками, справа группа-список
        const qreal half = in.width() / 2;
        tiles(QRectF(in.left(), in.top(), half - pad / 2, in.height()));
        p.save();
        p.setPen(QPen(withAlpha(l.text, 45), 1));
        p.drawLine(QPointF(in.center().x(), in.top()), QPointF(in.center().x(), in.bottom()));
        p.restore();
        rows(QRectF(in.center().x() + pad / 2, in.top(), half - pad / 2, in.height()));
    }
}

void AdaptivePreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const bool adaptive = variant() >= 0 ? variant() == 1 : Settings::get().adaptive;
    const Look l = look();
    const QRectF area = r.adjusted(r.width() * 0.05, r.height() * 0.08, -r.width() * 0.05, -r.height() * 0.2);
    const qreal rad = std::min(l.radius * area.width() / 240.0, area.height() / 5);

    // Широкое окно — пунктиром, узкое — настоящее
    p.save();
    p.setPen(QPen(QColor(255, 255, 255, 95), 1, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(area, rad, rad);
    p.restore();
    const QRectF W(area.center().x() - area.width() * 0.3, area.top(), area.width() * 0.6, area.height());
    drawCard(p, W, l, rad, 245);

    p.save();
    QPainterPath clip;
    clip.addRoundedRect(W, rad, rad);
    p.setClipPath(clip, Qt::IntersectClip);
    const qreal pad = W.width() * 0.06;
    const qreal bh = std::max(2.0, W.height() * 0.045);
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(l.text, 215));
    p.drawRoundedRect(QRectF(W.left() + pad, W.top() + pad, W.width() * 0.2, bh), bh / 2, bh / 2);
    const QRectF in(W.left() + pad, W.top() + pad * 2.6, W.width() - 2 * pad, W.height() - pad * 3.6);
    const qreal g = in.width() * 0.025;
    const qreal small = std::min((in.width() - 3 * g) / 4, (in.height() - g) / 2);
    const qreal t = adaptive ? small : small * 1.42; // без подстройки плитки остаются крупными и не влезают
    const qreal x0 = adaptive ? in.center().x() - (4 * t + 3 * g) / 2 : in.left();
    TileOpt to;
    to.style = currentSkin();
    to.label = Settings::get().showLabels;
    const qreal trad = std::min(l.tileRadius * t / 14.0, t * 0.3);
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 4; ++col)
            drawTile(p, QRectF(x0 + col * (t + g), in.top() + row * (t + g), t, t), l, to, row * 4 + col, trad);
    if (!adaptive)
    {
        // Окно узкое — края плиток обрезаны
        QColor edge = l.panel;
        edge.setAlpha(255);
        QLinearGradient fade(W.right() - pad * 3, 0, W.right(), 0);
        fade.setColorAt(0, withAlpha(edge, 0));
        fade.setColorAt(1, edge);
        p.fillRect(QRectF(W.right() - pad * 3, W.top(), pad * 3 + 1, W.height()), fade);
    }
    p.restore();

    // Ширина окна
    const qreal ay = area.bottom() + r.height() * 0.09;
    drawDoubleArrow(p, QPointF(W.left(), ay), QPointF(W.right(), ay), annotation(l), std::max(1.2, r.width() / 160.0));
}

// ---------------------------------------------------------------------------------------------
// Меню и окно
// ---------------------------------------------------------------------------------------------

void WindowPlacementPreview::paintPreview(QPainter& p, const QRectF& r)
{
    const Settings& s = Settings::get();
    const int pos = variant() >= 0 ? std::clamp(variant(), 0, 2) : static_cast<int>(s.position);
    constexpr qreal kStart = 0.36; // «над кнопкой Пуск»: кнопка стоит заметно левее центра
    const QRectF work = screenScene(p, r, pos == 2 ? kStart : -1);
    const Look l = look();
    const QScreen* screen = QGuiApplication::primaryScreen();
    const QSizeF scr = screen ? QSizeF(screen->geometry().size()) : QSizeF(1920, 1080);
    const qreal sx = r.width() / std::max<qreal>(1, scr.width());
    const qreal sy = r.height() / std::max<qreal>(1, scr.height());
    const qreal gapPx = variant() >= 0 ? 12 : s.bottomGap;
    qreal w = work.width() * 0.34; // карточки варианта — условный узкий размер, чтобы места различались; живое превью — настоящие пропорции
    qreal h = w / 1.5;
    if (variant() < 0)
    {
        w = std::clamp<qreal>(s.width * sx, r.width() * 0.4, work.width() * 0.96);
        h = std::clamp<qreal>(s.height * sy, work.height() * 0.28, work.height() * 0.9);
    }
    const qreal gap = std::max(gapPx * sy, 5.0); // зазор чуть преувеличен, чтобы его было видно
    const qreal startX = work.left() + work.width() * kStart;
    const qreal x = pos == 1 ? work.left() + gap : (pos == 2 ? std::max(work.left() + gap, startX - w / 2) : work.center().x() - w / 2);
    const QRectF M(x, work.bottom() - gap - h, w, h);
    MenuOpt o = skinOpt();
    o.status = false;
    drawMenu(p, M, l, o);
    if (gapPx >= 2)
        drawDoubleArrow(p, QPointF(pos == 2 ? startX : M.center().x(), M.bottom() + 0.5), QPointF(pos == 2 ? startX : M.center().x(), work.bottom()), annotation(l), std::max(1.0, r.width() / 200.0));
}

void AnimationPreview::paintPreview(QPainter& p, const QRectF& r)
{
    const QRectF work = screenScene(p, r);
    const int anim = variant() >= 0 ? std::clamp(variant(), 0, 2) : static_cast<int>(Settings::get().animation);
    const Look l = look();
    const qreal w = work.width() * 0.6, h = work.height() * 0.74, gap = work.height() * 0.05;
    const QRectF M(work.center().x() - w / 2, work.bottom() - gap - h, w, h);
    const qreal rad = panelRadius(l, M);
    const QColor an = annotation(l);
    // При наведении появление проигрывается заново: 1 → 0 → 1
    const qreal s = std::abs(2 * hoverProgress() - 1);
    MenuOpt o = skinOpt();
    o.status = false;

    p.save();
    p.setClipRect(work, Qt::IntersectClip);
    if (anim == 2)
    {
        // След выезда: контуры окна ниже настоящего и стрелка вверх
        p.setPen(QPen(withAlpha(an, 120), 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        for (int i = 2; i >= 1; --i)
            p.drawRoundedRect(M.translated(0, h * 0.2 * i), rad, rad);
        p.setPen(QPen(withAlpha(QColor(255, 255, 255), 220), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QPointF c(M.right() + work.width() * 0.07, M.center().y());
        p.drawLine(c + QPointF(0, 9), c + QPointF(0, -9));
        p.drawLine(c + QPointF(-4.5, -4.5), c + QPointF(0, -9));
        p.drawLine(c + QPointF(4.5, -4.5), c + QPointF(0, -9));
        p.setOpacity(std::min(1.0, 0.25 + s * 1.5));
        drawMenu(p, M.translated(0, (1 - s) * h * 0.7), l, o);
    }
    else if (anim == 1)
    {
        p.setOpacity(s);
        drawMenu(p, M, l, o);
    }
    else
        drawMenu(p, M, l, o);
    p.restore();

    if (anim == 1)
    {
        // Подсказка «проявляется»: три кружка всё плотнее
        const qreal dr = r.height() * 0.032;
        p.save();
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 3; ++i)
        {
            p.setBrush(QColor(255, 255, 255, 60 + 80 * i));
            p.drawEllipse(QPointF(r.right() - r.width() * 0.09 - (2 - i) * dr * 3.0, r.top() + r.height() * 0.12), dr, dr);
        }
        p.restore();
    }
}

void PowerMenuPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const Settings& s = Settings::get();
    const bool items[6] = {s.powerLock, s.powerSignOut, s.powerSleep, s.powerHibernate, s.powerRestart, s.powerShutdown};
    const qreal u = r.width() / 200.0;

    // Кусок боковой панели с кнопкой питания и выпавшее меню рядом
    const QRectF side(r.left() + r.width() * 0.08, r.top() + r.height() * 0.07, r.width() * 0.14, r.height() * 0.86);
    drawCard(p, side, l, 5 * u);
    const qreal ib = side.width() * 0.62;
    const QRectF powerBtn(side.center().x() - ib / 2, side.bottom() - ib * 1.3, ib, ib);
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(l.accent, 70));
    p.drawRoundedRect(powerBtn.adjusted(-2 * u, -2 * u, 2 * u, 2 * u), 4 * u, 4 * u);
    p.restore();
    Glyphs::draw(p, Glyphs::Kind::Power, powerBtn, l.text, l.panel);

    const QRectF M(side.right() + 5 * u, r.top() + r.height() * 0.07, r.width() * 0.58, r.height() * 0.86);
    drawCard(p, M, l, 6 * u);
    const qreal row = M.height() / 6;
    const qreal icon = std::min(row * 0.62, 14.0);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    static const qreal widths[] = {0.5, 0.62, 0.55, 0.58, 0.52, 0.66};
    for (int i = 0; i < 6; ++i)
    {
        const qreal cy = M.top() + row * (i + 0.5);
        const bool on = items[i];
        const QColor col = on ? withAlpha(l.text, 225) : withAlpha(l.text, 60);
        powerIcon(p, i, QRectF(M.left() + 8 * u, cy - icon / 2, icon, icon), col);
        const qreal bh = std::max(2.0, row * 0.2);
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawRoundedRect(QRectF(M.left() + 8 * u + icon + 6 * u, cy - bh / 2, M.width() * widths[i] * 0.62, bh), bh / 2, bh / 2);
        // Отметка справа: пункт включён — галочка, выключен — пустой кружок
        const QPointF mc(M.right() - 10 * u, cy);
        const qreal mr = std::min(row * 0.28, 5.5);
        if (on)
        {
            p.setBrush(l.accent);
            p.drawEllipse(mc, mr, mr);
            p.setPen(QPen(isLight(l.accent) ? QColor(20, 20, 24) : QColor(255, 255, 255), std::max(1.0, mr * 0.28), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(mc + QPointF(-mr * 0.45, 0), mc + QPointF(-mr * 0.1, mr * 0.38));
            p.drawLine(mc + QPointF(-mr * 0.1, mr * 0.38), mc + QPointF(mr * 0.5, -mr * 0.36));
        }
        else
        {
            p.setPen(QPen(withAlpha(l.text, 70), std::max(1.0, u)));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(mc, mr, mr);
        }
    }
    p.restore();
}

// ---------------------------------------------------------------------------------------------
// Виджеты
// ---------------------------------------------------------------------------------------------

// В меню: виджет стоит среди плиток как большая плитка (подсвечен рамкой акцента)
void DockedWidgetPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    MenuOpt o = skinOpt();
    o.status = false;
    o.labels = false;
    const qreal mw = r.width() * 0.6, mh = mw / 1.75;
    const QRectF menu(r.center().x() - mw / 2, r.center().y() - mh / 2, mw, mh);
    drawMenu(p, menu, l, o);
    const QRectF card(menu.right() - mw * 0.36, menu.top() + mh * 0.24, mw * 0.3, mh * 0.5);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(withAlpha(l.accent, 230), std::max(1.2, r.width() / 170.0)));
    p.setBrush(withAlpha(l.panel.lighter(140), 235));
    p.drawRoundedRect(card, l.tileRadius, l.tileRadius);
    // Две строки «содержимого» виджета
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(l.text, 90));
    const qreal lh = card.height() * 0.09;
    p.drawRoundedRect(QRectF(card.left() + card.width() * 0.12, card.top() + card.height() * 0.28, card.width() * 0.6, lh), lh / 2, lh / 2);
    p.setBrush(withAlpha(l.text, 55));
    p.drawRoundedRect(QRectF(card.left() + card.width() * 0.12, card.top() + card.height() * 0.5, card.width() * 0.76, lh), lh / 2, lh / 2);
    p.restore();
}
void FoldPlacePreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const int place = std::clamp(variant() >= 0 ? variant() : Settings::get().widgetFold, 0, 3);
    MenuOpt o = skinOpt();
    o.status = place == 2;
    o.labels = false;
    const qreal mw = r.width() * 0.56, mh = mw / 1.75, cell = r.width() * 0.085, gap = r.width() * 0.022;
    const bool row = place < 2;
    const qreal dy = row ? (cell + gap) / 2 * (place == 0 ? 1 : -1) : 0;
    const QRectF menu(r.center().x() - mw / 2, r.center().y() - mh / 2 + dy, mw, mh);
    drawMenu(p, menu, l, o);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const auto box = [&](const QRectF& b, qreal rad) {
        p.setPen(QPen(withAlpha(l.text, 120), 1));
        p.setBrush(withAlpha(l.panel, 245));
        p.drawRoundedRect(b, rad, rad);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.text, 230));
    };
    if (row)
        for (int i = 0; i < 3; ++i)
        {
            const qreal x = i < 2 ? menu.left() + i * (cell + gap) : menu.right() - cell;
            const QRectF b(x, place == 0 ? menu.top() - gap - cell : menu.bottom() + gap, cell, cell);
            box(b, cell * 0.24);
            p.drawEllipse(QPointF(b.center().x(), b.top() + cell * 0.36), cell * 0.13, cell * 0.13);
            p.drawRoundedRect(QRectF(b.left() + cell * 0.25, b.top() + cell * 0.66, cell * 0.5, cell * 0.12), cell * 0.06, cell * 0.06);
        }
    else if (place == 2)
        for (int i = 0; i < 3; ++i)
        {
            const qreal h = mh * 0.11, w = cell * 1.05;
            const QRectF b(menu.right() - mw * 0.03 - (3 - i) * (w + gap * 0.6), menu.bottom() - h * 1.25, w, h);
            box(b, h * 0.3);
            p.drawEllipse(QPointF(b.left() + w * 0.25, b.center().y()), h * 0.17, h * 0.17);
            p.drawRoundedRect(QRectF(b.left() + w * 0.45, b.center().y() - h * 0.09, w * 0.36, h * 0.18), h * 0.09, h * 0.09);
        }
    else
    {
        // Виджет остаётся в колонке: видна только строка заголовка
        const qreal w = r.width() * 0.15, h = cell * 0.72;
        for (int i = 0; i < 2; ++i)
        {
            const QRectF b(menu.right() + gap, menu.top() + i * (h + gap), w, h);
            box(b, h * 0.24);
            p.drawRoundedRect(QRectF(b.left() + w * 0.14, b.center().y() - h * 0.08, w * 0.42, h * 0.16), h * 0.08, h * 0.08);
            p.setPen(QPen(withAlpha(l.text, 200), std::max(1.0, h * 0.09), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF c(b.right() - w * 0.17, b.center().y());
            p.drawPolyline(QPolygonF{c + QPointF(-h * 0.13, -h * 0.06), c + QPointF(0, h * 0.08), c + QPointF(h * 0.13, -h * 0.06)});
        }
    }
    p.restore();
}

void MixerPlacementPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const int mode = variant() >= 0 ? std::clamp(variant(), 0, 3) : std::clamp(Settings::get().widgetCfg(QStringLiteral("mixer")).mode, 0, 3);
    MenuOpt o = skinOpt();
    o.status = false;
    o.labels = false;
    const qreal mw = r.width() * 0.6, mh = mw / 1.75;
    const qreal cw = r.width() * 0.2, ch = std::min(mh * 1.05, r.height() * 0.8);
    const qreal gap = r.width() * 0.025;
    const qreal my = r.center().y() - mh / 2;

    if (mode == 1 || mode == 2)
    {
        const qreal total = cw + gap + mw;
        const qreal x0 = r.center().x() - total / 2;
        const QRectF menu(mode == 1 ? x0 + cw + gap : x0, my, mw, mh);
        const QRectF card(mode == 1 ? x0 : x0 + mw + gap, r.center().y() - ch / 2, cw, ch);
        drawMenu(p, menu, l, o);
        drawMixerCard(p, card, l, false);
    }
    else
    {
        const QRectF menu(r.center().x() - mw / 2, my, mw, mh);
        drawMenu(p, menu, l, o);
        if (mode == 3)
        {
            // Свободно: микшер поверх меню, его можно перетащить; рядом значок «перемещение»
            const QRectF card(menu.right() - cw * 0.9, menu.bottom() - ch * 0.78, cw, ch);
            drawMixerCard(p, card, l, true);
            const QColor an = annotation(l);
            const QPointF c(card.right() + r.width() * 0.035, card.top() - r.height() * 0.02);
            const qreal a = r.width() * 0.035;
            p.save();
            p.setPen(QPen(an, std::max(1.2, r.width() / 160.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(c + QPointF(-a, 0), c + QPointF(a, 0));
            p.drawLine(c + QPointF(0, -a), c + QPointF(0, a));
            const qreal t = a * 0.4;
            p.drawLine(c + QPointF(-a, 0), c + QPointF(-a + t, -t));
            p.drawLine(c + QPointF(-a, 0), c + QPointF(-a + t, t));
            p.drawLine(c + QPointF(a, 0), c + QPointF(a - t, -t));
            p.drawLine(c + QPointF(a, 0), c + QPointF(a - t, t));
            p.drawLine(c + QPointF(0, -a), c + QPointF(-t, -a + t));
            p.drawLine(c + QPointF(0, -a), c + QPointF(t, -a + t));
            p.drawLine(c + QPointF(0, a), c + QPointF(-t, a - t));
            p.drawLine(c + QPointF(0, a), c + QPointF(t, a - t));
            p.restore();
        }
        else
        {
            // Выключен: перечёркнутый динамик рядом с меню
            const qreal ib = r.width() * 0.13;
            Glyphs::draw(p, Glyphs::Kind::VolumeMute, QRectF(menu.right() + r.width() * 0.03, r.center().y() - ib / 2, ib, ib), QColor(255, 255, 255, 150), Qt::transparent);
        }
    }
}

void PlayerPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Settings& s = Settings::get();
    const Look l = look();
    const int mode = variant() >= 0 ? std::clamp(variant(), 0, 2) : std::clamp(s.mediaPlayer, 0, 2);
    MenuOpt o = skinOpt();
    o.status = false;
    o.player = mode == 1;
    if (mode == 2)
    {
        // Панель над меню
        const QRectF P(r.left() + r.width() * 0.04, r.top() + r.height() * 0.07, r.width() * 0.92, r.height() * 0.5);
        PanelOpt po = livePanelOpt(s);
        po.phase = hoverProgress() * 2 * kPi;
        drawPlayerPanel(p, P, l, po);
        drawMenu(p, QRectF(P.left(), P.bottom() + r.height() * 0.04, P.width(), P.width() / 1.9), l, o);
    }
    else
    {
        // Строка поиска крупно: справа от неё компактный плеер (или пусто, если плеер выключен)
        const qreal w = r.width() * 1.6;
        drawMenu(p, QRectF(r.left() - r.width() * 0.5, r.top() + r.height() * 0.1, w, w / 1.9), l, o);
    }
}

void PlayerArtPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Settings& s = Settings::get();
    PanelOpt po = livePanelOpt(s);
    po.artBg = variant() >= 0 ? variant() == 1 : s.mediaArt == 1;
    po.phase = hoverProgress() * 2 * kPi;
    drawPlayerPanel(p, fitRect(r, 2.3, 0.07), look(), po);
}

void ClipboardPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const qreal u = r.width() / 200.0;
    const QRectF M = r.adjusted(r.width() * 0.06, r.height() * 0.08, -r.width() * 0.06, -r.height() * 0.08);
    const qreal rad = std::min(l.radius * M.width() / 240.0, M.height() / 5);
    drawCard(p, M, l, rad);

    // Боковая панель крупно: плитки (выбрано), список, буфер обмена с точкой «есть новое»
    const qreal sw = M.width() * 0.17;
    const qreal box = sw * 0.62;
    const qreal step = box * 1.45;
    const qreal y0 = M.top() + M.height() * 0.1;
    static const Glyphs::Kind kinds[] = {Glyphs::Kind::Tiles, Glyphs::Kind::List, Glyphs::Kind::Clipboard};
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < 3; ++i)
    {
        const QRectF b(M.left() + sw / 2 - box / 2, y0 + i * step, box, box);
        if (i == 0)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.text, 30));
            p.drawRoundedRect(b.adjusted(-3 * u, -3 * u, 3 * u, 3 * u), 4 * u, 4 * u);
        }
        if (i == 2)
        {
            p.setPen(QPen(l.accent, std::max(1.2, u), Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(b.adjusted(-3 * u, -3 * u, 3 * u, 3 * u), 4 * u, 4 * u);
        }
        Glyphs::draw(p, kinds[i], b, i == 0 ? l.text : withAlpha(l.text, 170), l.panel);
    }
    // Точка у кнопки буфера обмена
    const QRectF clip(M.left() + sw / 2 - box / 2, y0 + 2 * step, box, box);
    const qreal dr = std::max(2.5, box * 0.15);
    p.setPen(QPen(l.panel, std::max(1.0, u)));
    p.setBrush(l.accent);
    p.drawEllipse(QPointF(clip.right() - 1.5 * u, clip.top() + 2.5 * u), dr, dr);

    // История справа: три записи, верхняя — новая
    const QRectF list(M.left() + sw + 8 * u, M.top() + M.height() * 0.1, M.right() - (M.left() + sw + 8 * u) - 10 * u, M.height() * 0.8);
    const qreal rg = list.height() * 0.06;
    const qreal rh = (list.height() - 2 * rg) / 3;
    static const qreal lens[][2] = {{0.7, 0.45}, {0.55, 0.62}, {0.65, 0.35}};
    for (int i = 0; i < 3; ++i)
    {
        const QRectF row(list.left(), list.top() + i * (rh + rg), list.width(), rh);
        p.setPen(i == 0 ? QPen(withAlpha(l.accent, 200), std::max(1.0, u)) : QPen(Qt::NoPen));
        p.setBrush(withAlpha(l.text, i == 0 ? 30 : 20));
        p.drawRoundedRect(row, 4 * u, 4 * u);
        p.setPen(Qt::NoPen);
        const qreal bh = std::max(2.0, rh * 0.14);
        p.setBrush(withAlpha(l.text, 215));
        p.drawRoundedRect(QRectF(row.left() + 7 * u, row.top() + rh * 0.3, row.width() * lens[i][0] * 0.8, bh), bh / 2, bh / 2);
        p.setBrush(withAlpha(l.text, 105));
        p.drawRoundedRect(QRectF(row.left() + 7 * u, row.top() + rh * 0.3 + bh * 1.9, row.width() * lens[i][1] * 0.8, bh * 0.85), bh / 2, bh / 2);
        p.setBrush(withAlpha(l.text, 60));
        p.drawRoundedRect(QRectF(row.right() - 14 * u, row.center().y() - 4 * u, 8 * u, 8 * u), 2 * u, 2 * u);
    }
    p.restore();
}

void SystemMonitorPreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const qreal u = r.width() / 200.0;
    // Нижняя часть окна меню: сверху обрезано, внизу строка с ЦП, ОЗУ, ГП и диском
    const QRectF M(r.left() + 8 * u, r.top() - 10 * u, r.width() - 16 * u, r.height() + 10 * u - 9 * u);
    const qreal rad = std::min(l.radius * 1.3 * u, 14 * u);
    drawCard(p, M, l, rad);
    TileOpt to;
    to.style = currentSkin();
    to.label = false;
    const qreal tw = (M.width() - 24 * u - 3 * 5 * u) / 4;
    for (int i = 0; i < 4; ++i)
        drawTile(p, QRectF(M.left() + 12 * u + i * (tw + 5 * u), r.top() + 6 * u, tw, 28 * u), l, to, i + 1, std::min(l.tileRadius * u, tw / 4));

    const QRectF S(M.left() + 8 * u, M.bottom() - 25 * u, M.width() - 16 * u, 20 * u);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(withAlpha(l.text, 28), 1));
    p.drawLine(QPointF(M.left() + 5 * u, S.top() - 3 * u), QPointF(M.right() - 5 * u, S.top() - 3 * u));
    p.setPen(QPen(withAlpha(l.accent, 150), std::max(1.0, u), Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(S.adjusted(-3 * u, -1 * u, 3 * u, 1 * u), 4 * u, 4 * u);
    p.restore();

    static const char* names[] = {"CPU", "RAM", "GPU", "C:"};
    static const char* values[] = {"6%", "42%", "59%", "78%"};
    static const qreal fills[] = {0.06, 0.42, 0.59, 0.78};
    const qreal cw = S.width() / 4;
    const qreal px = std::max(6.5, 8.5 * u);
    for (int i = 0; i < 4; ++i)
    {
        const QRectF c(S.left() + i * cw, S.top(), cw, S.height());
        const QRectF text(c.left() + 2 * u, c.top() + 1 * u, c.width() - 4 * u, px * 1.3);
        drawSmallText(p, text, QLatin1String(names[i]), px, l.subText, Qt::AlignLeft | Qt::AlignVCenter, true);
        drawSmallText(p, text, QLatin1String(values[i]), px, l.text, Qt::AlignRight | Qt::AlignVCenter);
        const QRectF track(c.left() + 2 * u, c.bottom() - 4 * u, c.width() - 4 * u, 2.4 * u);
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.text, 38));
        p.drawRoundedRect(track, track.height() / 2, track.height() / 2);
        p.setBrush(l.accent);
        p.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * fills[i], track.height()), track.height() / 2, track.height() / 2);
        p.restore();
    }
}
