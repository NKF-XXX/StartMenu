#include "MonitorFlyout.h"
#include "StartWindow.h"

#include "Lang.h"
#include "Shell.h"
#include "Theme.h"

#include <QCoreApplication>
#include <QScreen>
#include <QGuiApplication>
#include <QDateTime>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

#include <windows.h>

namespace
{
constexpr double HotOn = 90, HotOff = 85;   // «перегружен»: включается и гаснет на разных порогах, иначе цвет мигает
constexpr double KB = 1024, MB = 1048576, GB = 1073741824;

QString speed(double v)
{
    const QLocale l = Lang::locale();
    return v >= MB ? TXT("%1 МБ/с").arg(l.toString(v / MB, 'f', v >= 100 * MB ? 0 : 1)) : TXT("%1 КБ/с").arg(l.toString(std::max(0.0, v) / KB, 'f', 0));
}

QString amount(double bytes)
{
    const QLocale l = Lang::locale();
    return bytes >= GB ? TXT("%1 ГБ").arg(l.toString(bytes / GB, 'f', 1)) : TXT("%1 МБ").arg(l.toString(bytes / MB, 'f', bytes >= 100 * MB ? 0 : 1));
}

QString percent(double v)
{
    return QStringLiteral("%1%").arg(qRound(v));
}

QColor alpha(QColor c, double a)
{
    c.setAlphaF(float(std::clamp(a, 0.0, 1.0)));
    return c;
}

QColor themed(const QColor& c)   // на светлом фоне те же тона темнее, иначе линия теряется
{
    return Theme::Light ? c.darker(135) : c;
}

QString metricName(int page)
{
    switch (page)
    {
    case MonitorFlyout::Cpu: return TXT("Процессор");
    case MonitorFlyout::Ram: return TXT("Память");
    case MonitorFlyout::Gpu: return TXT("Видеокарта");
    case MonitorFlyout::Disk: return TXT("Диск C");
    case MonitorFlyout::Net: return TXT("Сеть");
    default: return TXT("Обзор");
    }
}

QString shortName(int page)
{
    switch (page)
    {
    case MonitorFlyout::Cpu: return TXT("ЦП");
    case MonitorFlyout::Gpu: return TXT("Видео");
    case MonitorFlyout::Disk: return TXT("Диск");
    default: return metricName(page);
    }
}

// Цвета программ в полосе и списке; первая при перегрузке — цветом сигнала
std::pair<QColor, QColor> shareTone(int i, bool hot, bool rest)
{
    static const std::pair<QColor, QColor> tones[] = {{QColor(0x8a, 0x80, 0xff), QColor(0x6c, 0x66, 0xd8)},
                                                      {QColor(0x3f, 0xb6, 0xe0), QColor(0x31, 0x8f, 0xb2)},
                                                      {QColor(0x2f, 0xd0, 0xac), QColor(0x25, 0xa4, 0x87)}};
    if (rest)
        return {alpha(Theme::TextColor.color(), 0.34), alpha(Theme::TextColor.color(), 0.24)};
    if (hot && i == 0)
        return {QColor(0xff, 0x4a, 0x1f), QColor(0xff, 0x8a, 0x34)};
    return tones[std::clamp(hot ? i - 1 : i, 0, 2)];
}
}

MonitorFlyout::MonitorFlyout(const TaskbarLook& look, Page page)
    : Flyout(look, QStringLiteral("monitor"))
    , m_page(page)
{
    setInnerSize(QSize(W - 2 * Pad, H - 2 * Pad));   // поля у окна свои
    m_stats.setWantVram(true);
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &MonitorFlyout::tick);
    m_turn.setDuration(Theme::Scale::PopInMs);
    m_turn.setStartValue(0.0);
    m_turn.setEndValue(1.0);
    m_turn.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_turn, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_turnT = v.toReal();
        update();
    });
}

MonitorFlyout::Page MonitorFlyout::pageOf(const QString& part)
{
    if (part == QLatin1String("cpu"))
        return Cpu;
    if (part == QLatin1String("ram"))
        return Ram;
    if (part == QLatin1String("gpu") || part == QLatin1String("vram"))
        return Gpu;
    if (part == QLatin1String("storage"))
        return Disk;
    return part == QLatin1String("net") ? Net : Overview;
}

void MonitorFlyout::push(Page p, double v)
{
    m_hist[p].push_back(v);
    while (m_hist[p].size() > History)
        m_hist[p].pop_front();
}

void MonitorFlyout::seed(const QList<SystemMonitorWidget::Sample>& past, int secondsPerSample)
{
    for (const auto& s : past)
        for (int k = 0; k < secondsPerSample; ++k)
        {
            push(Cpu, s.cpu);
            push(Ram, s.ram);
            push(Gpu, s.gpu);
            push(Disk, s.disk);
            push(Net, s.down);
            m_up.push_back(s.up);
            while (m_up.size() > History)
                m_up.pop_front();
        }
    for (int p = Cpu; p <= Gpu; ++p)
        m_hot[p] = calm(Page(p)) >= HotOn;
}

void MonitorFlyout::start()
{
    if (m_demo || m_sampler)
        return;
    m_cpuName = ProcStats::cpuName();
    m_gpuName = ProcStats::gpuName();
    readDrives();
    m_stats.sample();
    m_sampler = new ProcStats::Sampler(this);
    connect(m_sampler, &ProcStats::Sampler::changed, this, &MonitorFlyout::takeApps);
    m_sampler->start();
    QTimer::singleShot(350, this, &MonitorFlyout::tick);   // процессор считается по разнице двух замеров
    m_timer.start();
}

void MonitorFlyout::tick()
{
    if (closing())
        return;
    m_stats.sample();
    // Пока счётчик не подключился, держим прошлое значение, а не провал до нуля
    push(Cpu, m_stats.cpu() >= 0 ? std::clamp(m_stats.cpu(), 0, 100) : now(Cpu));
    push(Ram, m_stats.ramTotal() > 0 ? 100 * m_stats.ramUsed() / m_stats.ramTotal() : now(Ram));
    push(Gpu, m_stats.gpu() >= 0 ? m_stats.gpu() : now(Gpu));
    push(Disk, m_stats.diskTotal() > 0 ? 100 * (1 - m_stats.diskFree() / m_stats.diskTotal()) : now(Disk));
    push(Net, m_stats.netDown() >= 0 ? m_stats.netDown() : now(Net));
    m_up.push_back(m_stats.netUp() >= 0 ? m_stats.netUp() : m_up.empty() ? 0 : m_up.back());
    while (m_up.size() > History)
        m_up.pop_front();
    updateHot();
    update();
}

double MonitorFlyout::calm(Page p) const
{
    const Series& s = m_hist[p];
    const size_t n = std::min<size_t>(5, s.size());
    double sum = 0;
    for (size_t i = s.size() - n; i < s.size(); ++i)
        sum += s[i];
    return n ? sum / double(n) : 0;
}

void MonitorFlyout::updateHot()
{
    for (int p = Cpu; p <= Gpu; ++p)
        m_hot[p] = calm(Page(p)) >= (m_hot[p] ? HotOff : HotOn);
    m_hot[Disk] = now(Disk) >= HotOn;
}

// Доли программ сглаживаем: иначе строки каждую секунду меняются местами
void MonitorFlyout::takeApps()
{
    ProcStats::Snap fresh = m_sampler->snap();
    if (m_apps.ready && fresh.ready)
    {
        QHash<QString, const ProcStats::App*> was;
        for (const auto& a : std::as_const(m_apps.apps))
            was.insert(a.name, &a);
        for (auto& a : fresh.apps)
            if (const auto* o = was.value(a.name))
            {
                a.cpu = o->cpu * 0.6 + a.cpu * 0.4;
                a.gpu = o->gpu * 0.6 + a.gpu * 0.4;
            }
    }
    m_apps = std::move(fresh);
    update();
}

void MonitorFlyout::readDrives()
{
    m_drives.clear();
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i)
    {
        const wchar_t root[] = {wchar_t(L'A' + i), L':', L'\\', 0};
        ULARGE_INTEGER avail, total;
        if ((mask & (1u << i)) && GetDriveTypeW(root) == DRIVE_FIXED && GetDiskFreeSpaceExW(root, &avail, &total, nullptr) && total.QuadPart > 0)
            m_drives.append({QString(QChar(u'A' + i)), double(avail.QuadPart), double(total.QuadPart)});
    }
}

void MonitorFlyout::setPage(Page p)
{
    if (p == m_page)
        return;
    m_page = p;
    if (p == Disk && !m_demo)
        readDrives();
    if (Theme::motion() && isVisible())
    {
        m_turn.stop();
        m_turnT = 0;
        m_turn.start();
    }
    update();
}

ProcStats::Metric MonitorFlyout::metricOf(Page p)
{
    return p == Ram ? ProcStats::Metric::Ram : p == Gpu ? ProcStats::Metric::Gpu : ProcStats::Metric::Cpu;
}

ProcStats::Top MonitorFlyout::topOf(Page p) const
{
    return ProcStats::top(m_apps, metricOf(p), now(p));
}

QString MonitorFlyout::headline(Page p, double v, const QString& who, double share)
{
    const bool known = !who.isEmpty() && share >= 15;   // меньше — виноватого нет, занято понемногу всеми
    switch (p)
    {
    case Cpu:
        if (v >= HotOff)
            return known ? TXT("Тормозит\nиз-за %1").arg(who) : TXT("Процессор занят\nпочти весь");
        if (v >= 40)
            return known ? TXT("Больше всех занимает\n%1").arg(who) : TXT("Процессор занят\nнаполовину");
        return TXT("Всё спокойно,\nкомпьютер не занят");
    case Ram:
        if (v >= HotOff)
            return known ? TXT("Память кончается\nиз-за %1").arg(who) : TXT("Память почти\nкончилась");
        return v >= 70 ? TXT("Памяти пока\nхватает") : TXT("Памяти\nдостаточно");
    case Gpu:
        if (v >= 40 && known)
            return v >= HotOff ? TXT("Видеокарту занимает\n%1").arg(who) : TXT("Больше всех занимает\n%1").arg(who);
        return v >= 40 ? TXT("Видеокарта\nработает") : TXT("Видеокарта\nпочти свободна");
    case Disk:
        return v >= HotOn ? TXT("Место на диске C\nзаканчивается") : TXT("Места на диске C\nхватает");
    case Net:
        return v >= MB ? TXT("Идёт\nпередача данных") : TXT("Сеть почти\nне занята");
    default:
        return {};
    }
}

// ---- места ----

QRectF MonitorFlyout::railCell(int page) const
{
    const QRectF r(islandRect());
    const double h = r.height() / int(PageCount);
    return QRectF(r.left(), r.top() + page * h, Rail, h);
}

QRectF MonitorFlyout::content() const
{
    return QRectF(islandRect()).adjusted(Rail + Margin, 0, -Margin, 0);
}

QRectF MonitorFlyout::button() const
{
    const QRectF c = content();
    return QRectF(c.left(), c.bottom() - Margin - ButtonH + 2, c.width(), ButtonH);
}

QRectF MonitorFlyout::overviewRow(int page) const
{
    const QRectF c = content();
    const double top = c.top() + 46, bottom = button().top() - 28, h = (bottom - top) / (PageCount - 1);
    return QRectF(c.left(), top + (page - 1) * h, c.width(), h);
}

int MonitorFlyout::hitAt(const QPoint& pos) const
{
    for (int i = 0; i < PageCount; ++i)
        if (railCell(i).contains(pos))
            return i;
    if (button().contains(pos))
        return HitButton;
    if (m_page == Overview)
        for (int i = 1; i < PageCount; ++i)
            if (overviewRow(i).contains(pos))
                return HitRow + i;
    return HitNone;
}

void MonitorFlyout::mouseMoveEvent(QMouseEvent* e)
{
    if (dragMove(e))
    {
        m_down = m_hover = HitNone;
        return;
    }
    const int h = hitAt(e->position().toPoint());
    if (h != m_hover)
    {
        m_hover = h;
        setCursor(h == HitNone ? Qt::ArrowCursor : Qt::PointingHandCursor);
        update();
    }
}

void MonitorFlyout::leaveEvent(QEvent* e)
{
    m_hover = HitNone;
    update();
    Flyout::leaveEvent(e);
}

void MonitorFlyout::mousePressEvent(QMouseEvent* e)
{
    dragPress(e);
    m_down = e->button() == Qt::LeftButton ? hitAt(e->position().toPoint()) : HitNone;
    update();
}

void MonitorFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    const int was = std::exchange(m_down, HitNone);
    if (dragRelease())
        return update();
    update();
    if (was == HitNone || e->button() != Qt::LeftButton || hitAt(e->position().toPoint()) != was)
        return;
    if (was == HitButton)
    {
        WinShell::open(QStringLiteral("taskmgr.exe"));
        closeAnimated();
        return;
    }
    setPage(Page(was >= HitRow ? was - HitRow : was));
    m_hover = hitAt(e->position().toPoint());
}

// ---- рисование ----

QFont MonitorFlyout::num(int px) const
{
    QFont f = textFont(px, true);
    f.setFeature(QFont::Tag("tnum"), 1);
    return f;
}

std::pair<QColor, QColor> MonitorFlyout::tone(Page p) const
{
    static const std::pair<QColor, QColor> tones[PageCount] = {{},
                                                               {QColor(0x7b, 0x74, 0xff), QColor(0x3f, 0xb6, 0xe0)},
                                                               {QColor(0xb0, 0x70, 0xf0), QColor(0x6a, 0x7c, 0xf5)},
                                                               {QColor(0x2f, 0xd0, 0xac), QColor(0x3f, 0x8f, 0xe0)},
                                                               {QColor(0x8f, 0x9a, 0xc6), QColor(0x59, 0x64, 0x8f)},
                                                               {QColor(0x46, 0xc8, 0xda), QColor(0x7a, 0xd9, 0xa4)}};
    if (hot(p))
        return {QColor(0xff, 0x8a, 0x34), QColor(0xff, 0x4a, 0x1f)};
    return tones[p];
}

QString MonitorFlyout::valueText(Page p) const
{
    return p == Net ? speed(now(Net)) : percent(now(p));
}

double MonitorFlyout::netTop() const
{
    double top = 100 * KB;   // шкала сети не меньше 100 КБ/с
    for (double v : m_hist[Net])
        top = std::max(top, v);
    for (double v : m_up)
        top = std::max(top, v);
    return top * 1.15;
}

void MonitorFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(islandRect()).adjusted(1, 1, -1, -1), look().radius, look().radius);
    p.setClipPath(clip);
    paintRail(p);
    p.save();
    p.setOpacity(m_turnT);
    p.translate(0, (1 - m_turnT) * Theme::Scale::PopInShift);
    if (m_page == Overview)
        paintOverview(p);
    else
        paintPage(p);
    p.restore();
    paintButton(p);
}

void MonitorFlyout::paintRail(QPainter& p)
{
    const QRectF r(islandRect());
    p.fillRect(QRectF(r.left(), r.top(), Rail, r.height()), Theme::Light ? QColor(0, 0, 0, 12) : QColor(0, 0, 0, 56));
    p.fillRect(QRectF(r.left() + Rail - 1, r.top(), 1, r.height()), alpha(Theme::TextColor.color(), 0.08));
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    for (int i = 0; i < PageCount; ++i)
    {
        const QRectF c = railCell(i);
        const bool on = i == m_page;
        if (on || m_hover == i)
            p.fillRect(c.adjusted(0, 0, -1, 0), alpha(text, on ? 0.09 : m_down == i ? 0.08 : 0.045));
        if (on)
            p.fillRect(QRectF(c.left() + 1, c.top(), 3, c.height()), Theme::controlFill());
        const double cy = c.center().y();
        if (i == Overview)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(text);
            for (int k = 0; k < 4; ++k)
                p.drawRoundedRect(QRectF(c.center().x() - 12.5 + (k % 2) * 14, cy - 27 + (k / 2) * 14, 11, 11), 2, 2);
        }
        else if (m_page != Overview) // на «Обзоре» числа уже у графиков: в колонке только названия
        {
            const QString v = valueText(Page(i));
            QFont f = num(19);
            while (f.pixelSize() > 10 && QFontMetrics(f).horizontalAdvance(v) > Rail - 16)
                f.setPixelSize(f.pixelSize() - 1);
            p.setFont(f);
            p.setPen(hot(Page(i)) ? Theme::Signal.color() : text);
            p.drawText(QRectF(c.left(), cy - 26, Rail, 26), Qt::AlignCenter, v);
        }
        const bool bare = i != Overview && m_page == Overview;
        p.setFont(textFont(12));
        p.setPen(bare && hot(Page(i)) ? Theme::Signal.color() : on ? text : sub);
        p.drawText(QRectF(c.left() + 4, bare ? cy - 9 : cy + 4, Rail - 8, 18), Qt::AlignCenter, QFontMetrics(p.font()).elidedText(shortName(i), Qt::ElideRight, Rail - 8));
    }
}

// График за минуту: заливка сверху вниз, линия слева направо одним градиентом
void MonitorFlyout::paintChart(QPainter& p, const QRectF& r, Page page, bool dot, double strength)
{
    const Series& s = m_hist[page];
    if (s.size() < 2)
        return;
    const double top = page == Net ? netTop() : 100, right = r.right() - (dot ? 8 : 0), step = (right - r.left()) / (History - 1);
    const auto points = [&](const Series& v) {
        QPolygonF out;
        for (size_t i = 0; i < v.size(); ++i)
            out << QPointF(right - step * double(v.size() - 1 - i), r.bottom() - 3 - std::clamp(v[i] / top, 0.0, 1.0) * (r.height() - 9));
        return out;
    };
    const QPolygonF pts = points(s);
    QPainterPath line;
    line.addPolygon(pts);
    QPainterPath area = line;
    area.lineTo(pts.last().x(), r.bottom());
    area.lineTo(pts.first().x(), r.bottom());
    area.closeSubpath();
    const auto [a, b] = tone(page);
    QLinearGradient fill(0, r.top(), 0, r.bottom());
    fill.setColorAt(0, alpha(a, strength));
    fill.setColorAt(1, alpha(b, 0.05));
    p.fillPath(area, fill);
    QLinearGradient ink(r.left(), 0, r.right(), 0);
    ink.setColorAt(0, themed(b));
    ink.setColorAt(1, themed(a));
    p.setBrush(Qt::NoBrush);
    if (page == Net && m_up.size() > 1)
    {
        QPainterPath up;
        up.addPolygon(points(m_up));
        p.setPen(QPen(alpha(Theme::TextColor.color(), 0.4), 1.2));
        p.drawPath(up);
    }
    p.setPen(QPen(ink, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(line);
    if (dot)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::controlFill());
        p.drawEllipse(pts.last(), 4.5, 4.5);
    }
}

void MonitorFlyout::paintOverview(QPainter& p)
{
    const QRectF c = content();
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    p.setFont(textFont(15, true));
    p.setPen(text);
    p.drawText(QRectF(c.left(), c.top() + 14, c.width(), 24), Qt::AlignLeft | Qt::AlignVCenter, TXT("Одна минута вместе"));

    // Когда начался рендер — тонкая черта через все графики; подписи поверх неё не режем
    const double age = m_renderAt > 0 ? (QDateTime::currentMSecsSinceEpoch() - m_renderAt) / 1000.0 : -1;
    const bool mark = age >= 0 && age < History - 2;
    const double markX = c.right() - 8 - age * (c.width() - 8) / (History - 1);

    const QLocale l = Lang::locale();
    for (int i = 1; i < PageCount; ++i)
    {
        const Page pg = Page(i);
        const QRectF r = overviewRow(i);
        if (m_hover == HitRow + i)
            p.fillRect(r.adjusted(-Margin + 1, 1, Margin, 0), alpha(text, m_down == m_hover ? 0.07 : 0.04));
        p.fillRect(QRectF(r.left(), r.top(), r.width(), 1), alpha(text, 0.08));
        const QString v = valueText(pg);
        const QFont vf = num(20);
        const double vw = QFontMetricsF(vf).horizontalAdvance(v);
        p.setFont(vf);
        p.setPen(hot(pg) ? Theme::Signal.color() : text);
        p.drawText(QRectF(r.right() - vw - 1, r.top() + 6, vw + 2, 24), Qt::AlignRight | Qt::AlignVCenter, v);

        QString who;
        if (pg == Disk)
            who = TXT("свободно %1 ГБ").arg(l.toString(std::max(0.0, m_stats.diskFree()), 'f', 0));
        else if (pg == Net)
            who = TXT("отдача %1").arg(speed(m_up.empty() ? 0 : m_up.back()));
        else if (const auto top = topOf(pg); !top.apps.isEmpty() && ProcStats::value(top.apps[0], metricOf(pg)) >= 1)
        {
            who = top.apps[0].name;
            if (pg == Ram && top.apps.size() > 1)
                who += QStringLiteral(", ") + top.apps[1].name;
        }
        const QFont nf = textFont(14, true), wf = textFont(12);
        const QString name = metricName(i);
        const double nw = QFontMetricsF(nf).horizontalAdvance(name);
        p.setFont(nf);
        p.setPen(text);
        p.drawText(QRectF(r.left(), r.top() + 6, nw + 4, 24), Qt::AlignLeft | Qt::AlignVCenter, name);
        if (!who.isEmpty())
        {
            const QFontMetricsF wm(wf);
            const QString t = wm.elidedText(QStringLiteral(" · ") + who, Qt::ElideRight, r.width() - nw - vw - 16);
            p.setFont(wf);
            p.setPen(sub);
            p.drawText(QRectF(r.left() + nw + 2, r.top() + 7, wm.horizontalAdvance(t) + 4, 24), Qt::AlignLeft | Qt::AlignVCenter, t);
        }
        const QRectF g = r.adjusted(0, 34, 0, -5);
        paintChart(p, g, pg, true, 0.62);
        if (mark)
            p.fillRect(QRectF(markX, g.top(), 1, g.height()), alpha(text, 0.4));
    }
    // Подписи времени
    const QRectF t(c.left(), button().top() - 25, c.width(), 18);
    p.setFont(textFont(12));
    p.setPen(sub);
    p.drawText(t, Qt::AlignLeft | Qt::AlignVCenter, TXT("минуту назад"));
    p.setPen(text);
    p.drawText(t, Qt::AlignRight | Qt::AlignVCenter, TXT("сейчас"));
    if (mark)
    {
        const QFontMetricsF fm(p.font());
        const QString s = TXT("начался рендер");
        const double w = fm.horizontalAdvance(s), left = t.left() + fm.horizontalAdvance(TXT("минуту назад")) + 10,
                     right = t.right() - fm.horizontalAdvance(TXT("сейчас")) - 10 - w;
        if (left <= right)
            p.drawText(QRectF(std::clamp(markX - w / 2, left, right), t.top(), w + 2, t.height()), Qt::AlignLeft | Qt::AlignVCenter, s);
    }
}

void MonitorFlyout::paintPage(QPainter& p)
{
    const QRectF c = content(), isl(islandRect());
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    const QLocale l = Lang::locale();
    const double y0 = c.top();

    p.setFont(textFont(12, true));
    p.setPen(sub);
    p.drawText(QRectF(c.left(), y0 + 16, c.width(), 18), Qt::AlignLeft | Qt::AlignVCenter, metricName(m_page));

    // Фраза
    ProcStats::Top top;
    if (m_page <= Gpu)
        top = topOf(m_page);
    const QStringList lines = headline(m_page, m_page == Net ? std::max(calm(Net), m_up.empty() ? 0.0 : m_up.back()) : hot(m_page) ? 100 : calm(m_page),
                                       top.apps.isEmpty() ? QString() : top.apps[0].name,
                                       top.apps.isEmpty() ? 0 : ProcStats::value(top.apps[0], metricOf(m_page))).split(u'\n');
    p.setPen(text);
    for (int i = 0; i < lines.size(); ++i)
    {
        QFont f = textFont(25, true);
        while (f.pixelSize() > 17 && QFontMetrics(f).horizontalAdvance(lines[i]) > c.width())
            f.setPixelSize(f.pixelSize() - 1);
        p.setFont(f);
        p.drawText(QRectF(c.left() - 1, y0 + 36 + i * 32, c.width() + 2, 32), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(f).elidedText(lines[i], Qt::ElideRight, int(c.width())));
    }

    // Справа от числа: частота, занятая память, свободное место, отдача
    QString side, note;
    if (m_page == Cpu)
    {
        side = m_apps.ghz > 0 ? TXT("%1 ГГц").arg(l.toString(m_apps.ghz, 'f', 1)) : QString();
        note = m_cpuName;
    }
    else if (m_page == Ram)
    {
        side = TXT("%1 ГБ").arg(l.toString(m_stats.ramUsed(), 'f', 1));
        note = TXT("занято из %1 ГБ").arg(l.toString(m_stats.ramTotal(), 'f', 0));
    }
    else if (m_page == Gpu)
    {
        if (m_stats.vramUsed() >= 0 && m_stats.vramTotal() > 0)
            side = TXT("%1 / %2 ГБ").arg(l.toString(m_stats.vramUsed(), 'f', 1), l.toString(m_stats.vramTotal(), 'f', 0));
        note = m_gpuName;
    }
    else if (m_page == Disk)
    {
        side = TXT("%1 ГБ").arg(l.toString(std::max(0.0, m_stats.diskFree()), 'f', 0));
        note = TXT("свободно");
    }
    else
    {
        side = speed(m_up.empty() ? 0 : m_up.back());
        note = TXT("отдача");
    }

    // Крупное число: единицы вдвое мельче
    QString big = valueText(m_page), unit = QStringLiteral("%");
    if (m_page == Net)
    {
        const qsizetype sp = big.indexOf(u' ');
        unit = sp > 0 ? big.mid(sp) : QString();
        big = sp > 0 ? big.left(sp) : big;
    }
    else
        big.chop(1);
    const QFont sf = num(22), of = textFont(12);
    const double sideW = std::min(std::max(QFontMetricsF(sf).horizontalAdvance(side), QFontMetricsF(of).horizontalAdvance(note)) + 2, c.width() * 0.56);
    QFont bf = num(76), uf = num(36);
    const auto bigW = [&] { return QFontMetricsF(bf).horizontalAdvance(big) + QFontMetricsF(uf).horizontalAdvance(unit) + 2; };
    while (bf.pixelSize() > 30 && bigW() > c.width() - sideW - 12)
    {
        bf.setPixelSize(bf.pixelSize() - 2);
        uf.setPixelSize(std::max(14, bf.pixelSize() * 36 / 76));
    }
    const double base = y0 + 174;   // общая базовая линия
    p.setPen(hot(m_page) ? Theme::Signal.color() : text);
    p.setFont(bf);
    p.drawText(QPointF(c.left() - 3, base), big);
    const double bw = QFontMetricsF(bf).horizontalAdvance(big);
    p.setFont(uf);
    p.drawText(QPointF(c.left() - 1 + bw, base), unit);
    p.setPen(text);
    p.setFont(sf);
    p.drawText(QRectF(c.right() - sideW, base - 47, sideW, 28), Qt::AlignRight | Qt::AlignVCenter, side);
    p.setPen(sub);
    p.setFont(of);
    p.drawText(QRectF(c.right() - sideW, base - 17, sideW, 18), Qt::AlignRight | Qt::AlignVCenter, QFontMetrics(of).elidedText(note, Qt::ElideRight, int(sideW)));

    if (m_page == Disk)
        return paintDrives(p, base + 28);

    // График во всю ширину
    const QRectF g(isl.left() + Rail, base + 8, isl.width() - Rail, 150);
    paintChart(p, g, m_page, true, 0.75);
    const QRectF t(c.left(), g.bottom() + 4, c.width(), 18);
    p.setFont(textFont(12));
    p.setPen(sub);
    p.drawText(t, Qt::AlignLeft | Qt::AlignVCenter, TXT("минуту назад"));
    p.setPen(text);
    p.drawText(t, Qt::AlignRight | Qt::AlignVCenter, TXT("сейчас"));
    if (m_page == Net)
        paintNet(p, t.bottom() + 12);
    else
        paintShares(p, t.bottom() + 12);
}

// Полоса долей и под ней программы: чей это процент
void MonitorFlyout::paintShares(QPainter& p, double y)
{
    const QRectF c = content();
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    const QRectF bar(c.left(), y, c.width(), 16);
    QPainterPath round;
    round.addRoundedRect(bar, 3, 3);
    p.fillPath(round, alpha(text, 0.07));
    if (!m_apps.ready)
    {
        p.setFont(textFont(13));
        p.setPen(sub);
        p.drawText(QRectF(c.left(), bar.bottom() + 12, c.width(), 24), Qt::AlignLeft | Qt::AlignVCenter, TXT("Смотрю, кто работает…"));
        return;
    }
    const ProcStats::Top top = topOf(m_page);
    struct Row { QString name; double v; bool rest; };
    QList<Row> rows;
    for (const auto& a : top.apps)
        rows.append({a.name, ProcStats::value(a, metricOf(m_page)), false});
    rows.append({rows.isEmpty() ? TXT("Программы почти не заняты") : TXT("Всё остальное"), top.rest, true});

    p.save();
    p.setClipPath(round, Qt::IntersectClip);
    double x = bar.left();
    for (int i = 0; i < rows.size(); ++i)
    {
        const double w = std::max(rows[i].v > 0 ? 3.0 : 0.0, bar.width() * rows[i].v / 100);
        if (w <= 0)
            continue;
        const auto [a, b] = shareTone(i, hot(m_page), rows[i].rest);
        QLinearGradient g(x, 0, x + w, 0);
        g.setColorAt(0, a);
        g.setColorAt(1, b);
        p.fillRect(QRectF(x, bar.top(), w, bar.height()), g);
        x += w + 2;
    }
    p.restore();

    const double rowH = std::min(45.0, (button().top() - 8 - bar.bottom() - 4) / 4);
    double ry = bar.bottom() + 4;
    for (int i = 0; i < rows.size(); ++i, ry += rowH)
    {
        const auto [a, b] = shareTone(i, hot(m_page), rows[i].rest);
        QLinearGradient g(c.left(), 0, c.left() + 12, 0);
        g.setColorAt(0, a);
        g.setColorAt(1, b);
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawRoundedRect(QRectF(c.left(), ry + rowH / 2 - 6, 12, 12), 3, 3);
        const QString v = rows[i].v > 0 && rows[i].v < 0.5 ? QStringLiteral("<1%") : percent(rows[i].v);
        p.setFont(num(20));
        p.setPen(text);
        p.drawText(QRectF(c.right() - 80, ry, 80, rowH), Qt::AlignRight | Qt::AlignVCenter, v);
        const QFont f = textFont(15, !rows[i].rest);
        p.setFont(f);
        p.setPen(rows[i].rest ? sub : text);
        p.drawText(QRectF(c.left() + 24, ry, c.width() - 24 - 70, rowH), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(f).elidedText(rows[i].name, Qt::ElideRight, int(c.width() - 24 - 70)));
        if (i + 1 < rows.size())
            p.fillRect(QRectF(c.left(), ry + rowH - 1, c.width(), 1), alpha(text, 0.07));
    }
}

void MonitorFlyout::paintDrives(QPainter& p, double y)
{
    const QRectF c = content();
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    const int n = std::min<int>(6, int(m_drives.size()));
    if (!n)
        return;
    const QLocale l = Lang::locale();
    const double rowH = std::min(88.0, (button().top() - 10 - y) / n);
    for (int i = 0; i < n; ++i, y += rowH)
    {
        const Drive& d = m_drives[i];
        const double used = 1 - d.free / d.total;
        const bool full = used * 100 >= HotOn;
        p.setFont(textFont(15, true));
        p.setPen(text);
        p.drawText(QRectF(c.left(), y, c.width(), 24), Qt::AlignLeft | Qt::AlignVCenter, TXT("Диск %1").arg(d.letter));
        p.setPen(full ? Theme::Signal.color() : text);
        p.setFont(num(18));
        p.drawText(QRectF(c.left(), y, c.width(), 24), Qt::AlignRight | Qt::AlignVCenter, percent(100 * used));
        const double barH = rowH >= 70 ? 14 : 8;
        const QRectF bar(c.left(), y + 27, c.width(), barH);
        QPainterPath round;
        round.addRoundedRect(bar, 3, 3);
        p.fillPath(round, alpha(text, 0.07));
        p.save();
        p.setClipPath(round, Qt::IntersectClip);
        QLinearGradient g(bar.left(), 0, bar.left() + bar.width() * used, 0);
        g.setColorAt(0, full ? QColor(0xff, 0x4a, 0x1f) : QColor(0x6c, 0x66, 0xd8));
        g.setColorAt(1, full ? QColor(0xff, 0x8a, 0x34) : QColor(0x3f, 0xb6, 0xe0));
        p.fillRect(QRectF(bar.left(), bar.top(), bar.width() * used, bar.height()), g);
        p.restore();
        if (rowH >= 60)
        {
            p.setFont(textFont(12));
            p.setPen(sub);
            p.drawText(QRectF(c.left(), bar.bottom() + 3, c.width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
                       TXT("свободно %1 из %2 ГБ").arg(l.toString(d.free / GB, 'f', 0), l.toString(d.total / GB, 'f', 0)));
        }
    }
}

void MonitorFlyout::paintNet(QPainter& p, double y)
{
    const QRectF c = content();
    const QColor text = Theme::TextColor.color(), sub = Theme::metaText();
    double in = 0, out = 0, fastIn = 0, fastOut = 0;
    for (double v : m_hist[Net])
        in += v, fastIn = std::max(fastIn, v);
    for (double v : m_up)
        out += v, fastOut = std::max(fastOut, v);
    const std::pair<QString, QString> rows[] = {{TXT("Принято за минуту"), amount(in)},
                                                {TXT("Отдано за минуту"), amount(out)},
                                                {TXT("Самый быстрый приём"), speed(fastIn)},
                                                {TXT("Самая быстрая отдача"), speed(fastOut)}};
    const double rowH = std::min(48.0, (button().top() - 8 - y) / 4);
    for (int i = 0; i < 4; ++i, y += rowH)
    {
        p.setFont(num(17));
        p.setPen(text);
        p.drawText(QRectF(c.left(), y, c.width(), rowH), Qt::AlignRight | Qt::AlignVCenter, rows[i].second);
        const int w = int(c.width()) - QFontMetrics(p.font()).horizontalAdvance(rows[i].second) - 12;
        const QFont f = textFont(14);
        p.setFont(f);
        p.setPen(sub);
        p.drawText(QRectF(c.left(), y, w, rowH), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(rows[i].first, Qt::ElideRight, w));
        if (i < 3)
            p.fillRect(QRectF(c.left(), y + rowH - 1, c.width(), 1), alpha(text, 0.07));
    }
}

void MonitorFlyout::paintButton(QPainter& p)
{
    const QRectF b = button();
    p.setPen(Qt::NoPen);
    p.setBrush(plateColor(m_hover == HitButton ? 1 : 0, m_down == HitButton ? 1 : 0));
    p.drawRoundedRect(b, rowRadius(), rowRadius());
    p.setFont(textFont(14, true));
    p.setPen(Theme::TextColor.color());
    p.drawText(b, Qt::AlignCenter, TXT("Диспетчер задач"));
}

// ---- снимки и самопроверка ----

void MonitorFlyout::fillDemo(bool busy)
{
    m_demo = true;
    for (Series& s : m_hist)
        s.clear();
    m_up.clear();
    const auto step = [](double a, double b, double at, double t) { return a + (b - a) / (1 + std::exp(-(t - at) * 22)); };
    for (int i = 0; i < History; ++i)
    {
        const double t = i / double(History - 1), n = std::sin(i * 1.7) * 2 + std::sin(i * 0.53) * 3;
        push(Cpu, std::clamp((busy ? step(22, 93, 0.38, t) : 15) + n, 0.0, 100.0));
        push(Ram, std::clamp((busy ? step(60, 90, 0.34, t) : 46) + n * 0.4, 0.0, 100.0));
        push(Gpu, std::clamp((busy ? step(20, 72, 0.45, t) : 9) + n, 0.0, 100.0));
        push(Disk, 55);
        push(Net, busy ? (2 + std::sin(t * 14)) * MB : (60 + 20 * std::sin(t * 9)) * KB);
        m_up.push_back(busy ? 180 * KB * (1 + 0.3 * std::sin(t * 20)) : 12 * KB);
    }
    m_hist[Cpu].back() = busy ? 96 : 14;
    m_hist[Ram].back() = busy ? 91 : 46;
    m_hist[Gpu].back() = busy ? 74 : 9;
    m_stats.setFake(busy ? 96 : 14, busy ? 29.1 : 14.7, 32, busy ? 74 : 9, 420, 2.1 * MB, 180 * KB);
    m_stats.setFakeVram(busy ? 11.8 : 2.4, 16);
    const auto app = [](const char* name, double cpu, double ram, double gpu) {
        ProcStats::App a;
        a.name = a.exe = QString::fromUtf8(name);
        a.cpu = cpu;
        a.ram = ram;
        a.gpu = gpu;
        return a;
    };
    m_apps = {};
    m_apps.ready = true;
    m_apps.ghz = busy ? 5.1 : 3.6;
    m_apps.apps = busy ? QList<ProcStats::App>{app("Blender", 61, 38, 66), app("After Effects", 22, 27, 4), app("Google Chrome", 8, 9, 2)}
                       : QList<ProcStats::App>{app("Google Chrome", 6, 11, 4), app("Telegram", 2, 3, 1), app("Discord", 2, 4, 1)};
    m_cpuName = QStringLiteral("Ryzen 7 7700X");
    m_gpuName = QStringLiteral("GeForce RTX 4070");
    m_drives = {{QStringLiteral("C"), 420 * GB, 931 * GB}, {QStringLiteral("D"), 1210 * GB, 1863 * GB}, {QStringLiteral("E"), 74 * GB, 1863 * GB}};
    m_renderAt = busy ? QDateTime::currentMSecsSinceEpoch() - 37000 : 0;
    updateHot();
    m_hot[Cpu] = m_hot[Ram] = busy;
}

QStringList MonitorFlyout::selfTest(const TaskbarLook& look)
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("монитор: ") + QString::fromUtf8(what);
    };
    MonitorFlyout f(look, Overview);
    f.fillDemo(true);
    const auto click = [&f](const QPointF& at) {
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
        {
            QMouseEvent e(type, at, f.mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&f, &e);
        }
    };
    click(f.overviewRow(Gpu).center());
    check(f.page() == Gpu, "щелчок по дорожке обзора открывает её метр");
    for (int p = 0; p < PageCount; ++p)
    {
        click(f.railCell(p).center());
        check(f.page() == p, "колонка слева переключает страницы");
        check(!f.grab().isNull(), "страница рисуется");
        check(p == Overview || f.hitAt(f.content().center().toPoint()) == HitNone, "внутри метра лишних кнопок нет");
        check(f.hitAt(f.button().center().toPoint()) == HitButton, "«Диспетчер задач» есть на каждой странице");
    }
    check(pageOf(QStringLiteral("cpu")) == Cpu && pageOf(QStringLiteral("vram")) == Gpu && pageOf(QStringLiteral("storage")) == Disk && pageOf({}) == Overview,
          "части островка ведут на свои страницы");
    const QString who = QStringLiteral("Blender");
    check(headline(Cpu, 96, who, 61).contains(who) && !headline(Cpu, 96, who, 5).contains(who), "виноватого называем, только если он правда занял много");
    check(!headline(Cpu, 14, who, 61).contains(who), "в покое никого не виним");
    for (int p = Cpu; p < PageCount; ++p)
        for (double v : {0.0, 50.0, 100.0})
            check(headline(Page(p), v, who, 50).count(u'\n') == 1, "фраза всегда в две строки");
    // Цвет сигнала не мигает у порога
    MonitorFlyout h(look, Cpu);
    for (int i = 0; i < 10; ++i)
        h.push(Cpu, 92);
    h.updateHot();
    const bool on = h.hot(Cpu);
    for (int i = 0; i < 5; ++i)
        h.push(Cpu, 87);
    h.updateHot();
    const bool still = h.hot(Cpu);
    for (int i = 0; i < 5; ++i)
        h.push(Cpu, 60);
    h.updateHot();
    check(on && still && !h.hot(Cpu), "перегрузка: включается с 90, гаснет ниже 85");
    // Начало от панели: 30 замеров по 2 с = минута
    MonitorFlyout s(look, Overview);
    s.seed(QList<SystemMonitorWidget::Sample>(30, SystemMonitorWidget::Sample{40, 50, 60, 0, 55, 1000, 10}), 2);
    check(s.m_hist[Cpu].size() == History && s.m_hist[Net].back() == 1000 && s.m_up.size() == History, "график открывается уже заполненным");
    // Открыто из меню: фон меню, поля нет, несут мышью — щелчок при этом не срабатывает
    {
        MonitorFlyout m(look, Cpu);
        const QSize was = m.islandRect().size();
        m.setMenuStyle();
        check(m.size() == was && m.islandRect() == m.rect(), "стиль меню: окно без полей");
        m.moveTo(QPoint(100, 100));
        const QPoint from = m.pos();
        const QPointF at = m.railCell(Ram).center();
        const auto send = [&](QEvent::Type t, const QPointF& by, Qt::MouseButtons held) {
            QMouseEvent e(t, at, QPointF(from) + at + by, t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, Qt::NoModifier);
            t == QEvent::MouseMove ? m.mouseMoveEvent(&e) : t == QEvent::MouseButtonPress ? m.mousePressEvent(&e) : m.mouseReleaseEvent(&e);
        };
        send(QEvent::MouseButtonPress, {}, Qt::LeftButton);
        send(QEvent::MouseMove, {40, 30}, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, {40, 30}, Qt::NoButton);
        check(m.pos() == from + QPoint(40, 30) && m.page() == Cpu, "окошко несут мышью");
        send(QEvent::MouseButtonPress, {}, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, {}, Qt::NoButton);
        check(m.page() == Ram, "щелчок без движения работает");
        m.moveTo(QPoint(100, 100000));
        const QScreen* scr = QGuiApplication::screenAt(m.geometry().center());
        check(scr && m.geometry().bottom() <= StartWindow::menuArea(scr).bottom(), "окошко не заходит за панель");
    }
    // Пустое окно (замеров ещё нет) не падает
    MonitorFlyout e(look, Cpu);
    for (int p = 0; p < PageCount; ++p)
    {
        e.setPage(Page(p));
        check(!e.grab().isNull(), "пустая страница рисуется");
    }
    return bad;
}
