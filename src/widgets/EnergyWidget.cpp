#include "EnergyWidget.h"
#include "ClickWatch.h"
#include "../EnergyFlyout.h"
#include "../Glyphs.h"
#include "../Lang.h"
#include "../Shell.h"
#include "../Skin.h"
#include "../Theme.h"

#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>

namespace
{
constexpr int Pad = 14, HeadH = 20, AxisH = 16, LegendH = 20, HintH = 18, BarsMin = 24, GripReserve = 8;

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}
}

EnergyWidget::EnergyWidget(QWidget* owner)
    : WidgetBase(owner)
{
    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, &EnergyWidget::tick);
    resize(defaultSize());
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    m_click = new ClickWatch(this, [this](QPoint) { openReport(); });
}

void EnergyWidget::openReport() { EnergyFlyout::openFor(this, placement(), isDocked() && !isDesk()); }

void EnergyWidget::mousePressEvent(QMouseEvent* e)
{
    if (!m_test)
        m_click->press(e);
    WidgetBase::mousePressEvent(e);   // перетаскивание остаётся
}

QString EnergyWidget::widgetTitle() { return TXT("Электричество"); }

void EnergyWidget::setTestState(int kind)
{
    m_test = m_ready = true;
    m_whole = kind < 2;
    m_day = kind < 3 ? Energy::demo() : Energy::Day();
    m_now = Energy::Reading();
    if (kind < 3)
        m_now.cpuW = 32;
    if (kind < 2)
        m_now.gpuW = 13;
    if (kind == 1)
    {
        m_day.since = 12 * 3600 + 40 * 60;
        m_day.prev = -1;
    }
    if (kind == 2)
    {
        m_day.hasGpu = false;
        m_day.gpu = {};
    }
    update();
}

void EnergyWidget::tick()
{
    if (m_test)
        return;
    m_now = Energy::read();
    const bool ready = Energy::ready();
    // День перечитываем раз в минуту и сразу, как подключились датчики
    if (ready && (!m_ready || !m_day.at || m_now.now.toMSecsSinceEpoch() - m_day.at >= 60000 || m_day.date != m_now.now.date()))
        m_day = Energy::record(m_now);
    m_ready = ready;
    m_whole = Energy::desktop();
    m_timer.setInterval(ready ? 2000 : 200);
    update();
}

void EnergyWidget::foldMenu(QMenu& menu)
{
    connect(menu.addAction(TXT("Отчёт…")), &QAction::triggered, this, &EnergyWidget::openReport);
    connect(menu.addAction(TXT("Диспетчер задач")), &QAction::triggered, this, [] { WinShell::open(QStringLiteral("taskmgr.exe")); });
}

void EnergyWidget::mouseMoveEvent(QMouseEvent* e)
{
    // Над столбиком — его час, в остальных местах — общая сводка
    const QPoint at = e->position().toPoint();
    QString t;
    if (m_bars.contains(at))
    {
        const int h = std::clamp((at.x() - m_bars.left()) * 24 / m_bars.width(), 0, 23);
        t = QStringLiteral("%1:00–%2:00 · ").arg(h, 2, 10, QLatin1Char('0')).arg(h + 1, 2, 10, QLatin1Char('0')) + Energy::amount(m_day.cpu[h] + m_day.gpu[h]);
    }
    else
        t = Energy::tip(m_now, m_day);
    if (t != toolTip())
        setToolTip(t);
    WidgetBase::mouseMoveEvent(e);
}

void EnergyWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    QColor second = text, empty = text;
    second.setAlpha(115);
    empty.setAlpha(38);
    const int w = width() - 2 * Pad, bottom = height() - GripReserve;
    int y = Pad - 2;
    m_bars = QRect();
    const QFont headFont = sized(13, QFont::DemiBold), smallFont = sized(12), tiny = sized(11);
    const QFontMetrics sm(smallFont), tm(tiny);

    // Заголовок и мощность сейчас
    const int headW = w - foldReserve();
    const QString head = widgetTitle();
    p.setFont(headFont);
    p.setPen(text);
    p.drawText(QRect(Pad, y, headW, HeadH), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(headFont).elidedText(head, Qt::ElideRight, headW));
    const bool none = !m_day.any() && m_now.cpuW < 0 && m_now.gpuW < 0;
    if (!none)
    {
        const QString val = Energy::watts(std::max(0.0, m_now.cpuW) + std::max(0.0, m_now.gpuW));
        const int room = headW - QFontMetrics(headFont).horizontalAdvance(head) - 12;
        QString now = TXT("сейчас %1").arg(val);
        if (sm.horizontalAdvance(now) > room)
            now = val;
        if (sm.horizontalAdvance(now) <= room)
        {
            p.setFont(smallFont);
            p.setPen(sub);
            p.drawText(QRect(Pad, y, headW, HeadH), Qt::AlignRight | Qt::AlignVCenter, now);
        }
    }
    y += HeadH;
    if (none)
    {
        p.setFont(smallFont);
        p.setPen(sub);
        if (m_ready)
            p.drawText(QRect(Pad, y, w, bottom - y), Qt::AlignCenter | Qt::TextWordWrap, TXT("На этом компьютере нет датчиков мощности"));
        return;
    }

    // Низкий широкий виджет: число и подписи слева, столбики по часам справа
    const bool side = w >= 420 && height() < 170;
    const int lw = side ? 220 : w;

    // Главное число
    const QString total = Energy::amount(m_day.total());
    int px = std::clamp(std::min(height() / 6, width() / 7), 24, 56);
    while (px > 16 && QFontMetrics(sized(px, QFont::DemiBold)).horizontalAdvance(total) > lw)
        --px;
    const QFont big = sized(px, QFont::DemiBold);
    const QRect bigRect(Pad, y, lw, px + 12);
    p.setFont(big);
    p.setPen(text);
    p.drawText(bigRect, Qt::AlignLeft | Qt::AlignVCenter, total);
    // Первый день считаем не с полуночи — говорим об этом; иначе рядом итог вчера
    const QString note = m_day.since >= 0 ? TXT("с %1").arg(QTime(0, 0).addSecs(m_day.since).toString(QStringLiteral("HH:mm")))
                         : m_day.prev >= 0 ? TXT("вчера %1").arg(Energy::amount(m_day.prev))
                                           : QString();
    if (!note.isEmpty() && QFontMetrics(big).horizontalAdvance(total) + sm.horizontalAdvance(note) + 12 <= lw)
    {
        p.setFont(smallFont);
        p.setPen(sub);
        p.drawText(bigRect, Qt::AlignRight | Qt::AlignVCenter, note);
    }
    y += px + 14;

    // Снизу вверх: подсказка про весь компьютер, что измерено, часы. Столбикам — остальное
    int low = bottom;
    if (const double whole = m_whole ? m_day.whole() : -1; whole >= 0 && low - HintH >= y)
    {
        low -= HintH;
        p.setFont(tiny);
        p.setPen(sub);
        p.drawText(QRect(Pad, low, lw, HintH), Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(TXT("весь компьютер ≈ %1").arg(Energy::amount(whole)), Qt::ElideRight, lw));
    }
    if (low - LegendH >= y)
    {
        low -= LegendH;
        struct Part { QString name, value; QColor color; };
        QList<Part> parts;
        if (m_day.hasCpu)
            parts.append({TXT("Процессор"), m_now.cpuW >= 0 ? Energy::watts(m_now.cpuW) : QString(), text});
        if (m_day.hasGpu)
            parts.append({TXT("Видеокарта"), m_now.gpuW >= 0 ? Energy::watts(m_now.gpuW) : QString(), second});
        const auto widthOf = [&](bool values) {
            int s = 0;
            for (const Part& q : parts)
                s += 14 + sm.horizontalAdvance(q.name + (values && !q.value.isEmpty() ? QLatin1Char(' ') + q.value : QString())) + 12;
            return s - 12;
        };
        const bool values = widthOf(true) <= lw;
        const int colW = parts.isEmpty() ? lw : lw / static_cast<int>(parts.size());
        for (int i = 0; i < parts.size(); ++i)
        {
            const Part& q = parts[i];
            const QString s = q.name + (values && !q.value.isEmpty() ? QLatin1Char(' ') + q.value : QString());
            const int own = 14 + sm.horizontalAdvance(s);
            // Вторая подпись — у правого края
            const int x = i == 0 ? Pad : Pad + lw - std::min(own, colW);
            p.setPen(Qt::NoPen);
            p.setBrush(q.color);
            p.drawRoundedRect(QRectF(x, low + (LegendH - 8) / 2.0, 8, 8), 2, 2);
            p.setFont(smallFont);
            p.setPen(sub);
            p.drawText(QRect(x + 14, low, w, LegendH), Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(s, Qt::ElideRight, std::min(own, values ? own : colW) - 14 + 1));
        }
    }
    const int bx = side ? Pad + lw + 16 : Pad, bwAll = Pad + w - bx;
    if (side)
    {
        y = Pad + HeadH + 2;
        low = bottom;
    }
    if (low - AxisH - BarsMin < y)
        return;
    low -= AxisH;
    p.setFont(tiny);
    p.setPen(sub);
    for (int k = 0; k <= 4; ++k)
    {
        const QString s = QStringLiteral("%1").arg(k * 6, 2, 10, QLatin1Char('0'));
        const int tw = tm.horizontalAdvance(s);
        p.drawText(QRect(std::clamp(bx + bwAll * k / 4 - tw / 2, bx, bx + bwAll - tw), low, tw + 2, AxisH), Qt::AlignLeft | Qt::AlignVCenter, s);
    }

    m_bars = QRect(bx, y, bwAll, low - y);
    double top = 60; // шкала не меньше 60 Вт·ч: тихий день не выглядит бурным
    for (int h = 0; h < 24; ++h)
        top = std::max(top, m_day.cpu[h] + m_day.gpu[h]);
    const double step = bwAll / 24.0, room = m_bars.height() - 4;
    p.setPen(Qt::NoPen);
    for (int h = 0; h < 24; ++h)
    {
        const double x = bx + h * step, bw = std::max(2.0, step - 3), c = m_day.cpu[h] * room / top, g = m_day.gpu[h] * room / top;
        if (c + g < 0.5)
        {
            p.setBrush(empty);
            p.drawRoundedRect(QRectF(x, low - 2, bw, 2), 1, 1);
            continue;
        }
        const double ch = c > 0 ? std::max(1.0, c) : 0;
        p.setBrush(text);
        p.drawRoundedRect(QRectF(x, low - ch, bw, ch), 1.5, 1.5);
        if (g >= 0.5)
        {
            p.setBrush(second);
            p.drawRoundedRect(QRectF(x, low - ch - (ch > 0 ? 1 : 0) - g, bw, g), 1.5, 1.5);
        }
    }
}

void EnergyWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    tick();
    if (!m_test)
        m_timer.start();
}

void EnergyWidget::hideEvent(QHideEvent* e)
{
    m_timer.stop();
    WidgetBase::hideEvent(e);
}

void EnergyWidget::tileLiveChanged(bool on)
{
    if (on)
        tick();
}

QString EnergyWidget::foldSummary() const { return Energy::amount(m_day.any() ? m_day.total() : -1); }

RowInfo EnergyWidget::rowInfo() const
{
    const FoldInfo f = foldInfo();
    RowInfo r;
    r.cols = {{f.value, f.tip}};   // ватты сейчас, под ними расход за день
    return r;
}

FoldInfo EnergyWidget::foldInfo() const
{
    FoldInfo i;
    const bool on = m_now.cpuW >= 0 || m_now.gpuW >= 0;
    i.value = on ? Energy::watts(std::max(0.0, m_now.cpuW) + std::max(0.0, m_now.gpuW)) : QStringLiteral("—");
    i.tip = foldSummary();
    return i;
}

void EnergyWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const { Glyphs::draw(p, Glyphs::Kind::Bolt, r, c, Theme::PanelBg.color()); }

void EnergyWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_timer.stop();
    else if (!m_test)
    {
        tick();
        m_timer.start();
    }
}
