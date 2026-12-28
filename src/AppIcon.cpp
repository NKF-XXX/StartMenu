#include "AppIcon.h"
#include "Theme.h"

#include <QBuffer>
#include <QFile>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QtEndian>

namespace AppIcon
{
QImage render(int px)
{
    QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);

    // Тот же логотип, что на кнопке «Пуск» нашей панели: четыре голубых квадрата без подложки
    const int gap = qMax(1, qRound(px * 0.075));
    const int cell = (px - 2 * qMax(1, qRound(px * 0.06)) - gap) / 2;   // целые пиксели: на 16–24 края остаются резкими
    const int box = 2 * cell + gap, at = (px - box) / 2;
    QLinearGradient g(at, at, at + box, at + box);
    g.setColorAt(0, QColor(0x6F, 0xD0, 0xFF));
    g.setColorAt(1, QColor(0x1B, 0x7B, 0xE6));
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    const qreal round = px * 0.053;
    for (int i = 0; i < 4; ++i)
        p.drawRoundedRect(QRectF(at + (i % 2) * (cell + gap), at + (i / 2) * (cell + gap), cell, cell), round, round);
    return img;
}

QIcon icon()
{
    QIcon ic;
    for (int s : {16, 20, 24, 32, 40, 48, 64, 128, 256})
        ic.addPixmap(QPixmap::fromImage(render(s)));
    return ic;
}

QIcon iconWithDot()
{
    QIcon ic;
    for (int s : {16, 20, 24, 32, 40, 48, 64, 128, 256})
    {
        QImage img = render(s);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal d = s * 0.38; // диаметр точки
        const QRectF dot(s - d - s * 0.02, s * 0.02, d, d);
        p.setPen(QPen(QColor(20, 20, 22), qMax(1.0, s * 0.05)));
        p.setBrush(Theme::SignalDark.color()); // логотип голубой — точка сигнальная, иначе сольётся
        p.drawEllipse(dot);
        ic.addPixmap(QPixmap::fromImage(img));
    }
    return ic;
}

// Формат .ico: заголовок + оглавление + картинки (PNG внутри .ico Windows понимает с Vista).
bool writeIco(const QString& path)
{
    const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    const int n = int(std::size(sizes));
    QList<QByteArray> pngs;
    for (int s : sizes)
    {
        QByteArray data;
        QBuffer buf(&data);
        buf.open(QIODevice::WriteOnly);
        render(s).save(&buf, "PNG");
        pngs.append(data);
    }
    QByteArray out;
    auto u16 = [&](quint16 v) { out.append(char(v & 0xFF)).append(char(v >> 8)); };
    auto u32 = [&](quint32 v) { u16(quint16(v & 0xFFFF)); u16(quint16(v >> 16)); };
    u16(0); u16(1); u16(quint16(n));
    quint32 offset = 6 + 16 * quint32(n);
    for (int i = 0; i < n; ++i)
    {
        out.append(char(sizes[i] >= 256 ? 0 : sizes[i]));
        out.append(char(sizes[i] >= 256 ? 0 : sizes[i]));
        out.append(char(0)).append(char(0));
        u16(1); u16(32);
        u32(quint32(pngs[i].size()));
        u32(offset);
        offset += quint32(pngs[i].size());
    }
    for (const QByteArray& d : pngs)
        out.append(d);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    return f.write(out) == out.size();
}
}
