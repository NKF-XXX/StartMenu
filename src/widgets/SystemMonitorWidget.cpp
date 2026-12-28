#include "SystemMonitorWidget.h"
#include "ClickWatch.h"
#include "../MonitorFlyout.h"
#include "../Lang.h"
#include "../Settings.h"
#include "../Shell.h"
#include "../Skin.h"
#include "../Theme.h"

#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace
{
constexpr int kPad = 12;
constexpr int kCompactRow = 40;   // строка ниже этого — только числа
constexpr int kGraphMax = 260, kGraphSingle = 340;   // выше график не растёт: ниже него цифры
constexpr int kStatLine = 18;

QString speed(double bytesPerSec, bool fraction = true)
{
    const QLocale ru = Lang::locale();
    if (bytesPerSec < 0)
        return QStringLiteral("—");
    if (bytesPerSec >= 1048576.0)
        return TXT("%1 МБ/с").arg(ru.toString(bytesPerSec / 1048576.0, 'f', fraction ? 1 : 0));
    return TXT("%1 КБ/с").arg(ru.toString(bytesPerSec / 1024.0, 'f', 0));
}
}

SystemMonitorWidget::SystemMonitorWidget(QWidget* owner)
    : WidgetBase(owner)
{
    m_mask = Settings::sysmonMask(Settings::get().sysmonMetrics);
    m_net = Settings::get().sysmonNet;
    resize(defaultSize());
    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &SystemMonitorWidget::tick);
    m_click = new ClickWatch(this, [this](QPoint at) {
        if (const int bit = rowAt(at))
            openDetails(bit);
    });
    setMouseTracking(true);
}

int SystemMonitorWidget::rowAt(const QPoint& pos) const
{
    for (const auto& [bit, r] : m_rowRects)
        if (r.contains(pos))
            return bit;
    return 0;
}

void SystemMonitorWidget::mousePressEvent(QMouseEvent* e)
{
    if (rowAt(e->position().toPoint()))
        m_click->press(e);
    WidgetBase::mousePressEvent(e);   // перетаскивание остаётся
}

void SystemMonitorWidget::mouseMoveEvent(QMouseEvent* e)
{
    const bool on = !isFolded() && rowAt(e->position().toPoint());
    const QString tip = on ? TXT("Открыть подробно") : QString();
    if (tip != toolTip())
        setToolTip(tip);
    WidgetBase::mouseMoveEvent(e);
}

void SystemMonitorWidget::openDetails(int bit)
{
    const MonitorFlyout::Page page = bit == 1 ? MonitorFlyout::Cpu : bit == 2 ? MonitorFlyout::Ram : bit == 8 ? MonitorFlyout::Disk
                                   : bit == 32 ? MonitorFlyout::Net : MonitorFlyout::Gpu;
    auto* fly = new MonitorFlyout(lookForSettings(Settings::get()), page);
    const auto at = [](const Series& s, size_t i) { return i < s.size() ? s[i] : 0.0; };
    QList<Sample> past;
    for (size_t i = 0; i < m_cpu.size(); ++i)
        past.append({m_cpu[i], at(m_ram, i), at(m_gpu, i), at(m_vram, i), at(m_disk, i), at(m_down, i), at(m_up, i)});
    fly->seed(past, 1);
    fly->start();
    m_details = fly;
    if (!qobject_cast<Flyout*>(window())) // виджет в окошке над панелью — там свой вид
        fly->setMenuStyle();
    // Рядом с виджетом, со стороны от меню; не помещается — с другой стороны, в меню — над ним
    const QRect me(mapToGlobal(QPoint(0, 0)), size());
    const QScreen* scr = screen();
    const QRect av = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
    if (isDocked() && !isDesk())
        return fly->popup(QRect(me.left(), window()->geometry().top(), me.width(), 1));
    const int need = fly->width() + Flyout::Gap;
    const bool roomL = me.left() - need >= av.left(), roomR = me.right() + need <= av.right();
    const bool left = roomL && (placement() == 1 || !roomR);
    fly->popupAt(QPoint(left ? me.left() - need : me.right() + Flyout::Gap, me.top()));
}

QString SystemMonitorWidget::widgetTitle()
{
    return TXT("Монитор");
}

int SystemMonitorWidget::rowCount() const
{
    int n = 0;
    for (int b = 1; b <= 16; b <<= 1)
        if (m_mask & b)
            ++n;
    return n + (m_net ? 1 : 0);
}

QSize SystemMonitorWidget::defaultSize() const
{
    return QSize(DefaultWidth, TitleH + 24 + rowCount() * 67 + (rowCount() >= 5 ? 1 : 0));   // при пяти строках — высота 360 и заголовок
}

QSize SystemMonitorWidget::minSize() const
{
    return QSize(150, 25 + rowCount() * 21);   // при пяти строках — прежние 150 × 130
}

void SystemMonitorWidget::setMetrics(int mask, bool net)
{
    mask = Settings::sysmonMask(mask);
    if (mask == m_mask && net == m_net)
        return;
    m_mask = mask;
    m_net = net;
    update();
    emit preferredSizeChanged();
}

void SystemMonitorWidget::settingsReloaded()
{
    setMetrics(Settings::get().sysmonMetrics, Settings::get().sysmonNet);
}

void SystemMonitorWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    tick();
    if (!isFolded())
        m_timer->start();
}

void SystemMonitorWidget::hideEvent(QHideEvent* e)
{
    if (m_details)
        m_details->closeAnimated();   // меню ушло — окно вместе с ним
    m_timer->stop();
    WidgetBase::hideEvent(e);
}

void SystemMonitorWidget::fillTest()
{
    m_stats.setFake(87, 24.6, 31.9, 100, 210, 125.4e6, 812e3);
    m_stats.setFakeVram(14.8, 16);
    for (int i = 0; i < kHistory; ++i)
    {
        push(m_cpu, 50 + 45 * std::sin(i / 6.0));
        push(m_ram, 70 + 8 * std::sin(i / 15.0));
        push(m_gpu, i < 30 ? 5 : 100);
        push(m_disk, 55);
        push(m_vram, 92);
        push(m_down, 3e6 * (1 + std::sin(i / 4.0)) / 2);
        push(m_up, 4e5 * (1 + std::cos(i / 5.0)) / 2);
    }
}

void SystemMonitorWidget::foldMenu(QMenu& menu)
{
    connect(menu.addAction(TXT("Диспетчер задач")), &QAction::triggered, this, [] { WinShell::open(QStringLiteral("taskmgr.exe")); });
}

void SystemMonitorWidget::seed(const QList<Sample>& past)
{
    for (const Sample& s : past)
        for (int twice = 0; twice < 2; ++twice)   // панель мерит раз в 2 с, график — раз в секунду
        {
            push(m_cpu, s.cpu);
            push(m_ram, s.ram);
            push(m_gpu, s.gpu);
            push(m_vram, s.vram);
            push(m_disk, s.disk);
        }
}

void SystemMonitorWidget::push(Series& s, double v)
{
    s.push_back(v);
    while (s.size() > kHistory)
        s.pop_front();
}

void SystemMonitorWidget::tick()
{
    m_stats.setWantVram(m_mask & 16);
    m_stats.sample();
    push(m_vram, m_stats.vramTotal() > 0 ? 100.0 * std::max(0.0, m_stats.vramUsed()) / m_stats.vramTotal() : 0);
    // Первый замер процессора пустой: держим прошлое значение, а не провал до нуля
    push(m_cpu, m_stats.cpu() >= 0 ? m_stats.cpu() : m_cpu.empty() ? 0 : m_cpu.back());
    push(m_ram, m_stats.ramTotal() > 0 ? 100.0 * m_stats.ramUsed() / m_stats.ramTotal() : 0);
    push(m_gpu, std::max(0, m_stats.gpu()));
    push(m_disk, m_stats.diskTotal() > 0 ? 100.0 * (1.0 - m_stats.diskFree() / m_stats.diskTotal()) : 0);
    push(m_down, std::max(0.0, m_stats.netDown()));
    push(m_up, std::max(0.0, m_stats.netUp()));
    update();
}

void SystemMonitorWidget::paintContent(QPainter& p)
{
    const QLocale ru = Lang::locale();
    const QRect all = body();
    const QRect area = all.adjusted(kPad, all.top() ? 6 : kPad, -kPad, -kPad);
    const int rows = std::max(1, rowCount());
    // Низкий широкий виджет: метрики колонками рядом, а не подписи и числа по разным краям
    const bool columns = area.height() / rows < kCompactRow && area.width() >= std::max(250, rows * 100);
    const int rowH = columns ? area.height() : area.height() / rows;
    const int cell = columns ? 1 : rows == 1 ? 2 : 0;
    int idx = 0;
    m_rowRects.clear();
    const auto place = [&](int i) {
        if (columns)
        {
            const int cw = (area.width() + 16) / std::max(rows, 3);   // одну-две метрики по всей ширине не растягиваем
            return QRect(area.left() + i * cw, area.top(), cw - 16, rowH);
        }
        return QRect(area.left(), area.top() + i * rowH, area.width(), rowH - 8);
    };
    const auto row = [&](int bit) {
        const QRect r = place(idx++);
        m_rowRects.append({bit, r});
        return r;
    };

    const bool hasGpu = m_stats.gpu() >= 0;
    if (m_mask & 1)
        drawRow(p, row(1), TXT("ЦП"), m_stats.cpu() >= 0 || m_cpu.size() > 1 ? QStringLiteral("%1%").arg(qRound(m_cpu.empty() ? 0 : m_cpu.back())) : QStringLiteral("—"), QString(), m_cpu,
                100, nullptr, 2, {}, cell);
    if (m_mask & 2)
        drawRow(p, row(2), TXT("ОЗУ"), QStringLiteral("%1%").arg(qRound(m_ram.empty() ? 0 : m_ram.back())),
                TXT("%1 / %2 ГБ").arg(ru.toString(m_stats.ramUsed(), 'f', 1), ru.toString(m_stats.ramTotal(), 'f', 0)), m_ram, 100, nullptr,
                RamAlert / 100.0, {}, cell);
    if (m_mask & 4)
        drawRow(p, row(4), TXT("ГП"), hasGpu ? QStringLiteral("%1%").arg(m_stats.gpu()) : QStringLiteral("—"), QString(), m_gpu, 100, nullptr, 2, {}, cell);
    if (m_mask & 16)
    {
        const bool has = m_stats.vramUsed() >= 0;
        drawRow(p, row(16), TXT("ВП"), has ? QStringLiteral("%1%").arg(qRound(m_vram.empty() ? 0 : m_vram.back())) : QStringLiteral("—"),
                has ? TXT("%1 / %2 ГБ").arg(ru.toString(m_stats.vramUsed(), 'f', 1), ru.toString(m_stats.vramTotal(), 'f', 0)) : QString(),
                m_vram, 100, nullptr, 2, {}, cell);
    }
    if (m_mask & 8)
        drawRow(p, row(8), TXT("Диск C"), QStringLiteral("%1%").arg(qRound(m_disk.empty() ? 0 : m_disk.back())),
                TXT("свободно %1 ГБ").arg(qRound(std::max(0.0, m_stats.diskFree()))), m_disk, 100, nullptr, 2, {}, cell);

    if (m_net)
    {
        double top = 100 * 1024;   // шкала сети: не меньше 100 КБ/с
        for (double v : m_down)
            top = std::max(top, v);
        for (double v : m_up)
            top = std::max(top, v);
        const QString down = QStringLiteral("↓ ") + speed(m_stats.netDown()), whole = speed(m_stats.netDown(), false);
        drawRow(p, row(32), TXT("Сеть"), down, QStringLiteral("↑ ") + speed(m_stats.netUp()), m_down, top, &m_up, 2.0,
                {QStringLiteral("↓ ") + whole, QStringLiteral("↓") + whole}, cell);
    }
}

void SystemMonitorWidget::drawRow(QPainter& p, const QRect& r, const QString& label, const QString& value, const QString& detail,
                                  const Series& main, double maxValue, const Series* second, double alertAt, const QStringList& shorter, int cell) const
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const Skin& sk = Skin::current();
    const bool compact = r.height() < kCompactRow || r.width() < (cell == 1 ? 90 : 110);
    const bool tall = cell == 2 && r.height() >= 240;   // одна метрика в большом виджете: крупное число
    // График и число — цветом текста; цвет сигнала — только у памяти, от RamAlert
    const QColor acc = (!main.empty() && main.back() / maxValue >= alertAt) ? Theme::Signal.color() : text;

    QFont small = sk.font(Skin::Font::ListRow);
    small.setPixelSize(tall ? 13 : 11);
    QFont big = sk.font(Skin::Font::ListRow);
    big.setPixelSize(compact ? 14 : std::clamp(r.height() / 2 - 2, 16, tall ? 44 : 26));
    big.setWeight(QFont::DemiBold);
    // Ширина значения считается по самой широкой цифре: раскладка не «пляшет» при смене чисел
    auto stableW = [](const QFont& f, const QString& s)
    {
        const QFontMetrics fm(f);
        int digW = 0;
        for (QChar ch = u'0'; ch <= u'9'; ch = QChar(ch.unicode() + 1))
            digW = std::max(digW, fm.horizontalAdvance(ch));
        int w = 0;
        for (const QChar c : s)
            w += c.isDigit() ? digW : fm.horizontalAdvance(c);
        return w;
    };
    // Крупное значение не должно налезать на подпись: ужимаем его, пока подпись (хотя бы короткая) не поместится рядом
    QString shownValue = value;
    if (!compact)
    {
        const int room = r.width() - foldReserve() - QFontMetrics(small).horizontalAdvance(label) - 12;
        while (big.pixelSize() > 14 && stableW(big, shownValue) > room)
            big.setPixelSize(big.pixelSize() - 1);
        // И на 14 не влезло — значение короче (без дроби), потом мельче: подпись важнее
        for (const QString& s : shorter)
            if (stableW(big, shownValue) > room)
                shownValue = s;
        while (big.pixelSize() > 11 && stableW(big, shownValue) > room)
            big.setPixelSize(big.pixelSize() - 1);
    }

    if (compact && cell == 1)
    {
        // Колонка: подпись над числом; совсем низко — рядом
        const QFontMetrics fm(big), sm(small);
        for (const QString& s : shorter)
            if (stableW(big, shownValue) > r.width())
                shownValue = s;
        p.setFont(small);
        p.setPen(sub);
        int x = r.left(), base = 0;
        if (r.height() >= sm.height() + fm.height())
        {
            const int top = r.top() + (r.height() - sm.height() - fm.height()) / 2;
            p.drawText(QPoint(x, top + sm.ascent()), sm.elidedText(label, Qt::ElideRight, r.width()));
            base = top + sm.height() + fm.ascent();
        }
        else
        {
            base = r.top() + (r.height() + fm.ascent() - fm.descent()) / 2;
            p.drawText(QPoint(x, base), label);
            x += sm.horizontalAdvance(label) + 8;
        }
        p.setFont(big);
        p.setPen(text);
        p.drawText(QPoint(x, base), shownValue);
        return;
    }
    if (compact)
    {
        const int right = r.right() + 1 - foldReserve();   // правее — шеврон
        const int room = right - r.left() - QFontMetrics(small).horizontalAdvance(label) - 8;
        // Подпись обрубком не показываем: сначала укорачиваем значение, потом уменьшаем его; не влезло и так — без подписи
        QString shown = value;
        for (const QString& s : shorter)
            if (stableW(big, shown) > room)
                shown = s;
        while (big.pixelSize() > 11 && stableW(big, shown) > room)
            big.setPixelSize(big.pixelSize() - 1);
        const QFontMetrics fm(big);
        const int baseY = r.top() + (r.height() + fm.ascent() - fm.descent()) / 2;   // общая базовая линия
        if (stableW(big, shown) <= room)
        {
            p.setFont(small);
            p.setPen(sub);
            p.drawText(QPoint(r.left(), baseY), label);
        }
        p.setFont(big);
        p.setPen(text);
        p.drawText(QPoint(right - fm.horizontalAdvance(shown), baseY), shown);
        return;
    }
    const QFontMetrics bigFm(big);

    // Верх строки: подпись слева, крупное значение справа
    const int headH = std::min(r.height() / 2, tall ? 56 : 30);
    // Высота графика ограничена; под ним среднее и максимум за показанное время
    const int graphMax = cell == 2 ? kGraphSingle : kGraphMax;
    int graphH = r.height() - headH - 2;
    const bool stats = main.size() > 1 && r.height() >= 90;
    const bool narrow = r.width() < 190;
    if (stats)
        graphH = std::min(graphH - (tall ? (narrow ? 2 : 1) * 60 + kStatLine : (narrow ? 2 : 1) * kStatLine), graphMax);
    const int statsH = !stats ? 0 : tall ? (narrow ? 2 : 1) * 60 + kStatLine : (narrow ? 2 : 1) * kStatLine;
    const int top = cell == 2 ? r.top() + std::max(0, (r.height() - headH - 2 - graphH - statsH) / 2) : r.top();
    const QRect head(r.left(), top, r.width() - (cell == 1 ? 0 : foldReserve()), headH);   // правее — шеврон
    p.setFont(small);
    p.setPen(sub);
    const QFontMetrics smallFm(small);
    const int valueW = stableW(big, shownValue);
    const int leftW = std::max(0, head.width() - valueW - 12);   // место под подпись слева от значения
    QString caption = detail.isEmpty() ? label : label + QStringLiteral("  ·  ") + detail;
    if (smallFm.horizontalAdvance(caption) > leftW)
        caption = label;   // подробность не помещается — оставляем только название
    const int baseY = head.top() + (head.height() + bigFm.ascent() - bigFm.descent()) / 2;   // подпись и значение на одной базовой линии
    p.drawText(QPoint(head.left(), baseY), smallFm.elidedText(caption, Qt::ElideRight, leftW));
    p.setFont(big);
    p.setPen(text);
    p.drawText(QPoint(head.right() + 1 - bigFm.horizontalAdvance(shownValue), baseY), shownValue);

    // График
    const QRectF g(r.left(), head.bottom() + 3, r.width(), graphH);
    if (g.height() < 6)
        return;
    QColor bg = text;
    bg.setAlphaF(0.06f);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(g, 4, 4);

    const double pad = g.height() >= 90 ? 18 : 1;   // место под подписи шкалы
    auto draw = [&](const Series& s, const QColor& c, bool fill)
    {
        if (s.size() < 2)
            return;
        const double stepX = g.width() / (kHistory - 1);
        const double x0 = g.right() - stepX * (s.size() - 1);
        QPainterPath line;
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double v = std::clamp(s[i] / maxValue, 0.0, 1.0);
            const QPointF pt(x0 + stepX * i, g.bottom() - pad - v * (g.height() - 2 * pad));
            if (i == 0)
                line.moveTo(pt);
            else
                line.lineTo(pt);
        }
        if (fill)
        {
            QPainterPath area = line;
            area.lineTo(g.right(), g.bottom());
            area.lineTo(x0, g.bottom());
            area.closeSubpath();
            QColor f = c;
            f.setAlphaF(0.22f);
            p.setPen(Qt::NoPen);
            p.setBrush(f);
            p.drawPath(area);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line);
    };
    p.save();
    p.setClipRect(g);
    draw(main, acc, true);
    if (second)
        draw(*second, sub, false);
    p.restore();

    const auto show = [&](double v) { return second ? speed(v) : QStringLiteral("%1%").arg(qRound(v)); };
    QFont tiny = small;
    tiny.setPixelSize(11);
    if (g.height() >= 90)
    {
        // Шкала: верх и низ графика
        p.setFont(tiny);
        p.setPen(sub);
        const QRectF in = g.adjusted(6, 3, -6, -3);
        p.drawText(in, Qt::AlignLeft | Qt::AlignTop, second ? speed(maxValue) : QStringLiteral("100%"));
        p.drawText(in, Qt::AlignLeft | Qt::AlignBottom, second ? QStringLiteral("0") : QStringLiteral("0%"));
    }
    if (!stats)
        return;
    double sum = 0, top1 = 0;
    for (double v : main)
    {
        sum += v;
        top1 = std::max(top1, v);
    }
    const double avg = sum / double(main.size());
    const int y = int(g.bottom()) + 4;
    p.setPen(sub);
    if (tall)
    {
        const QString names[2] = {TXT("в среднем"), TXT("максимум")};
        const double values[2] = {avg, top1};
        QFont num = big;
        num.setPixelSize(28);
        const int colW = narrow ? r.width() : r.width() / 2 - 4;   // узко — одно под другим
        while (num.pixelSize() > 14 && std::max(stableW(num, show(avg)), stableW(num, show(top1))) > colW - 4)
            num.setPixelSize(num.pixelSize() - 1);
        for (int i = 0; i < 2; ++i)
        {
            const QRect col(narrow ? r.left() : r.left() + i * r.width() / 2, y + 8 + (narrow ? i * 60 : 0), colW, 60);
            p.setFont(num);
            p.setPen(text);
            p.drawText(col, Qt::AlignLeft | Qt::AlignTop, show(values[i]));
            p.setFont(small);
            p.setPen(sub);
            p.drawText(col.adjusted(0, num.pixelSize() + 10, 0, 0), Qt::AlignLeft | Qt::AlignTop,
                       QFontMetrics(small).elidedText(names[i], Qt::ElideRight, col.width()));
        }
        return;
    }
    p.setFont(tiny);
    QString line = TXT("в среднем %1 · максимум %2").arg(show(avg), show(top1));
    if (narrow && QFontMetrics(tiny).horizontalAdvance(line) > r.width())
    {
        const QString two[2] = {TXT("в среднем") + QLatin1Char(' ') + show(avg), TXT("максимум") + QLatin1Char(' ') + show(top1)};
        for (int i = 0; i < 2; ++i)
            p.drawText(QRect(r.left(), y + i * (kStatLine - 3), r.width(), kStatLine - 3), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(tiny).elidedText(two[i], Qt::ElideRight, r.width()));
        return;
    }
    p.drawText(QRect(r.left(), y, r.width(), kStatLine), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(tiny).elidedText(line, Qt::ElideRight, r.width()));
}

void SystemMonitorWidget::foldChanged(bool folded)
{
    if (folded)
        m_timer->stop();
    else if (isVisible())
    {
        tick();
        m_timer->start();
    }
}

void SystemMonitorWidget::foldTick()
{
    m_stats.setWantVram(m_mask & 16);
    m_stats.sample();   // графики не копим: в строке только два числа
}

QList<QPair<QString, int>> SystemMonitorWidget::foldValues(int limit) const
{
    QList<QPair<QString, int>> out;
    if (m_mask & 1)
        out.append({TXT("ЦП"), m_stats.cpu()});
    if (m_mask & 2)
        out.append({TXT("ОЗУ"), ramPercent()});
    if (m_mask & 4)
        out.append({TXT("ГП"), m_stats.gpu()});
    if (m_mask & 16)
        out.append({TXT("ВП"), m_stats.vramTotal() > 0 && m_stats.vramUsed() >= 0 ? qRound(100.0 * m_stats.vramUsed() / m_stats.vramTotal()) : -1});
    if (m_mask & 8)
        out.append({TXT("Диск C"), m_stats.diskTotal() > 0 ? qRound(100.0 * (1.0 - m_stats.diskFree() / m_stats.diskTotal())) : -1});
    return out.mid(0, limit);
}

QString SystemMonitorWidget::foldSummary() const
{
    QStringList parts;
    for (const auto& [name, v] : foldValues())
        parts << name + QLatin1Char(' ') + (v >= 0 ? QStringLiteral("%1%").arg(v) : QStringLiteral("—"));
    return parts.join(QStringLiteral(" · "));
}

// В квадратике — самый нагруженный. Занятое место диска нагрузкой не считаем: оно всегда велико и заслоняло бы остальное
RowInfo SystemMonitorWidget::rowInfo() const
{
    RowInfo r;
    r.icon = false;
    r.alert = foldAlert();
    for (const auto& [name, v] : foldValues(4))
        r.cols.append({v >= 0 ? QStringLiteral("%1%").arg(v) : QStringLiteral("—"), name});
    if (r.cols.isEmpty())
        return WidgetBase::rowInfo();
    return r;
}

FoldInfo SystemMonitorWidget::foldInfo() const
{
    const QList<QPair<QString, int>> all = foldValues(8);
    FoldInfo i;
    QStringList lines;
    int top = -1;
    for (const auto& [name, v] : all)
    {
        lines << name + QLatin1Char(' ') + (v >= 0 ? QStringLiteral("%1%").arg(v) : QStringLiteral("—"));
        if (name != TXT("Диск C") || all.size() == 1)
            top = std::max(top, v);
    }
    i.alert = foldAlert();
    if (i.alert)
        top = ramPercent();   // цвет сигнала — про память, поэтому и число её
    i.value = top >= 0 ? QStringLiteral("%1%").arg(top) : QStringLiteral("—");
    i.tip = lines.join(QStringLiteral(" · "));
    return i;
}

bool SystemMonitorWidget::foldAlert() const
{
    return (m_mask & 2) && ramPercent() >= RamAlert;
}

int SystemMonitorWidget::ramPercent() const
{
    return m_stats.ramTotal() > 0 ? qRound(100.0 * m_stats.ramUsed() / m_stats.ramTotal()) : -1;
}

void SystemMonitorWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_timer->stop();
    else if (!isFolded())
    {
        tick();
        m_timer->start();
    }
}
