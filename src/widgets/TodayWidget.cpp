#include "TodayWidget.h"
#include "ClickWatch.h"
#include "../GroupStack.h"
#include "../IconCache.h"
#include "../Lang.h"
#include "../Shell.h"
#include "../Skin.h"
#include "../Theme.h"

#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace
{
constexpr int Pad = 14, HeadH = 20, BarH = 10, TimesH = 18, RowH = 28, RowMax = 44, GripReserve = 8;
// Цветных программ в списке, остальные серые
constexpr int Tones = 5;
constexpr int StaleSec = 15 * 60; // дольше нет записи — OpenDayTrace, видимо, не запущен

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}
}

TodayWidget::TodayWidget(QWidget* owner)
    : WidgetBase(owner)
{
    m_timer.setInterval(60000);
    connect(&m_timer, &QTimer::timeout, this, &TodayWidget::reload);
    resize(defaultSize());
    setMouseTracking(true);
    m_click = new ClickWatch(this, [this](QPoint at) {
        if (hot(at))
            open();
    });
}

void TodayWidget::setApp(const QString& path)
{
    m_app = path;
    setToolTip(path.isEmpty() ? QString() : TXT("Открыть OpenDayTrace"));
    if (path.isEmpty())
        unsetCursor();
}

bool TodayWidget::hot(const QPoint& pt) const
{
    return !m_app.isEmpty() && (hasData() ? rect().contains(pt) : m_button.contains(pt));
}

void TodayWidget::open() const
{
    if (!m_test)
        WinShell::open(m_app);
}

void TodayWidget::mousePressEvent(QMouseEvent* e)
{
    m_click->press(e);
    // Кнопка — не место для перетаскивания; в остальном виджет тянут как обычно
    if (!hasData() && hot(e->position().toPoint()))
        e->accept();
    else
        WidgetBase::mousePressEvent(e);
}

void TodayWidget::mouseMoveEvent(QMouseEvent* e)
{
    const bool over = hot(e->position().toPoint());
    if (over)
        setCursor(Qt::PointingHandCursor);
    else
        unsetCursor();
    if (const bool button = over && !hasData(); button != m_hover)
    {
        m_hover = button;
        update();
    }
    WidgetBase::mouseMoveEvent(e);
}

void TodayWidget::leaveEvent(QEvent* e)
{
    m_hover = false;
    unsetCursor();
    update();
    WidgetBase::leaveEvent(e);
}

QString TodayWidget::widgetTitle() { return TXT("Сегодня в цифрах"); }

void TodayWidget::setTestState(int kind)
{
    if (kind == 0 && qEnvironmentVariableIsSet("STARTMENU_DAYS_REAL")) // снимок с настоящим днём, значками и цветами
    {
        m_test = false;
        reload();
        m_test = true;
        return;
    }
    m_test = true;
    setApp(kind != 2 ? QStringLiteral("C:/test/OpenDayTrace.exe") : QString());
    m_installed = kind != 2;
    m_day = kind == 0 || kind == 3 ? DayStats::demo() : DayStats::Day();
    m_prev = kind == 2 ? -1 : 370 * 60;
    m_now = DayStats::demo().begin.addSecs(DayStats::demo().last + (kind == 3 ? 3 * 3600 : 60));
    update();
}

void TodayWidget::reload()
{
    if (m_test)
        return;
    m_now = QDateTime::currentDateTime();
    m_installed = DayStats::installed();
    m_day = m_installed ? DayStats::current(m_now) : DayStats::Day();
    m_prev = m_installed ? DayStats::previousTotal(m_now) : -1;
    setApp(DayStats::appPath());
    update();
}

// Оранжевого тут нет: он в программе только сигнал
QColor TodayWidget::toneOf(int app) const
{
    static const QRgb dark[Tones] = {0x8fb0e8, 0x6fc2b4, 0xb39ddb, 0xa8c686, 0xd79bb5};
    static const QRgb light[Tones] = {0x4c73b8, 0x2e8b7d, 0x7e63b0, 0x668a3c, 0xa85c7d};
    QColor c = Theme::TextColor.color();
    if (app >= 0 && app < Tones)
        return QColor(c.lightnessF() < 0.5f ? light[app] : dark[app]);
    c.setAlpha(app < 0 ? 50 : 110);
    return c;
}

QPixmap TodayWidget::iconFor(const DayStats::App& a, int px)
{
    const QString key = a.path + QLatin1Char('|') + a.name + QLatin1Char('|') + QString::number(px);
    const auto it = m_icons.constFind(key);
    if (it != m_icons.constEnd())
        return *it;
    // Берём самый крупный значок и уменьшаем сами: мелкие в файлах программ часто старые и мутные
    QPixmap pm;
    QString path = a.path;
    if (!path.isEmpty() && !QFileInfo::exists(path)) // программа обновилась и переехала в папку новой версии
        path = WinShell::mediaSourcePath(QFileInfo(path).fileName());
    if (!path.isEmpty())
        pm = GroupStack::itemIcon(Item{{}, path, {}, {}}, 256);
    if (!pm.isNull())
        pm = pm.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (pm.isNull())
        pm = IconCache::letterIcon(a.name, px);
    if (m_icons.size() > 60)
        m_icons.clear();
    m_icons.insert(key, pm);
    return pm;
}

void TodayWidget::paintEmpty(QPainter& p, int top)
{
    const QFont tf = sized(12), bf = sized(13);
    const int w = width() - 2 * Pad, flags = Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap;
    const int btnH = m_app.isEmpty() ? 0 : 28;
    const int room = height() - top - GripReserve - (btnH ? btnH + 8 : 0);
    QString msg = !m_app.isEmpty() ? TXT("Записи ещё нет. Время считает программа OpenDayTrace.")
                  : m_installed    ? TXT("Записи ещё нет. Запустите OpenDayTrace: время считает эта программа.")
                                   : TXT("Время считает программа OpenDayTrace. На этом компьютере её данных нет.");
    // Обрезанную на полстроке фразу не показываем: тесно — короткая
    const auto heightOf = [&](const QString& s) { return QFontMetrics(tf).boundingRect(QRect(0, 0, w, 1000), flags, s).height(); };
    if (heightOf(msg) > room)
        msg = TXT("Записи ещё нет.");
    const int textH = heightOf(msg) <= room ? heightOf(msg) : 0;
    // Текст и кнопка — одним блоком посередине свободного места
    const int block = textH + (btnH && textH ? 8 : 0) + btnH;
    int y = top + std::max(0, (height() - GripReserve - top - block) / 2);
    if (textH)
    {
        p.setFont(tf);
        p.setPen(Theme::SubText.color());
        p.drawText(QRect(Pad, y, w, textH), flags, msg);
        y += textH + 8;
    }
    if (!btnH)
        return;
    const QString label = TXT("Открыть OpenDayTrace");
    const int bw = qMin(w, QFontMetrics(bf).horizontalAdvance(label) + 24);
    m_button = QRect(Pad + (w - bw) / 2, qMin(y, height() - GripReserve - btnH), bw, btnH);
    QColor bg = Theme::controlFill();
    if (m_hover)
        bg = bg.lighter(115);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(m_button, 6, 6);
    p.setPen(Theme::onFill(bg));
    p.setFont(bf);
    p.drawText(m_button, Qt::AlignCenter, p.fontMetrics().elidedText(label, Qt::ElideRight, m_button.width() - 8));
}

void TodayWidget::paintHours(QPainter& p, const QRect& r) const
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const int from = m_day.segs.first().start / 3600, to = (qMax(m_day.segs.first().start + 1, m_day.segs.last().end) - 1) / 3600;
    const int n = to - from + 1;
    if (n < 1)
        return;
    const QFont tf = sized(11);
    p.setFont(tf);
    p.setPen(sub);
    p.drawText(QRect(r.left(), r.top(), r.width(), TimesH), Qt::AlignLeft | Qt::AlignVCenter, TXT("По часам"));
    const QRect bars = r.adjusted(0, TimesH + 4, 0, -TimesH);
    // Колонка часа не шире 40 px: два часа работы не превращаются в два квадрата
    const double step = std::min(40.0, r.width() / double(n));
    p.setPen(Qt::NoPen);
    for (int k = 0; k < n; ++k)
    {
        const int a = (from + k) * 3600;
        int sec = 0;
        for (const DayStats::Seg& s : m_day.segs)
            sec += std::max(0, std::min(s.end, a + 3600) - std::max(s.start, a));
        const double h = std::max(2.0, bars.height() * std::min(1.0, sec / 3600.0));
        QColor c = text;
        c.setAlpha(sec ? 150 : 38);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(r.left() + k * step, bars.bottom() + 1 - h, std::max(2.0, step - 3), h), 2, 2);
    }
    p.setPen(sub);
    const int every = std::max(1, int(std::ceil(28 / step)));
    for (int k = 0; k < n; k += every)
        p.drawText(QRectF(r.left() + k * step, bars.bottom() + 1, step * every, TimesH), Qt::AlignLeft | Qt::AlignVCenter,
                   m_day.begin.addSecs((from + k) * 3600).toString(QStringLiteral("HH")));
}

void TodayWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const int w = width() - 2 * Pad;
    int y = Pad - 2;

    // Заголовок и вчерашний день
    const QFont headFont = sized(13, QFont::DemiBold), smallFont = sized(12);
    const int headW = w - foldReserve();
    const QString head = TXT("Сегодня"), prev = m_prev >= 0 ? TXT("вчера %1").arg(DayStats::duration(m_prev)) : QString();
    p.setFont(headFont);
    p.setPen(text);
    p.drawText(QRect(Pad, y, headW, HeadH), Qt::AlignLeft | Qt::AlignVCenter, head);
    if (QFontMetrics(headFont).horizontalAdvance(head) + 12 + QFontMetrics(smallFont).horizontalAdvance(prev) <= headW)
    {
        p.setFont(smallFont);
        p.setPen(sub);
        p.drawText(QRect(Pad, y, headW, HeadH), Qt::AlignRight | Qt::AlignVCenter, prev);
    }
    y += HeadH;

    m_button = QRect();
    if (!hasData())
    {
        paintEmpty(p, y + 4);
        return;
    }

    // Главное число: в большом виджете крупнее, но не шире места
    const QString total = DayStats::duration(m_day.total);
    int px = std::clamp(std::min(height() / 7, width() / 7), 24, 56);
    while (px > 16 && QFontMetrics(sized(px, QFont::DemiBold)).horizontalAdvance(total) > w)
        --px;
    const int bigH = px + 12;
    p.setFont(sized(px, QFont::DemiBold));
    p.setPen(text);
    p.drawText(QRect(Pad, y, w, bigH), Qt::AlignLeft | Qt::AlignVCenter, total);
    const int bottom = height() - GripReserve;
    // Низкий широкий виджет: самые долгие программы колонками справа от числа
    if (const int left = QFontMetrics(sized(px, QFont::DemiBold)).horizontalAdvance(total) + 24; height() < 170 && w - left >= 200)
    {
        const int n = std::min(int(m_day.apps.size()), (w - left) / 110);
        for (int i = 0; i < n; ++i)
        {
            const int cw = (w - left) / n;
            const QRect col(Pad + left + i * cw, y, cw - 10, bigH);
            p.setPen(Qt::NoPen);
            p.setBrush(toneOf(i));
            p.drawRoundedRect(QRectF(col.left(), col.top() + 5, 3, col.height() - 10), 1.5, 1.5);
            const QRect in = col.adjusted(9, 2, 0, -2);
            p.setFont(sized(13, QFont::DemiBold));
            p.setPen(text);
            p.drawText(in, Qt::AlignLeft | Qt::AlignTop,
                       p.fontMetrics().elidedText(DayStats::duration(m_day.apps[i].sec), Qt::ElideRight, in.width()));
            p.setFont(sized(11));
            p.setPen(sub);
            p.drawText(in, Qt::AlignLeft | Qt::AlignBottom, p.fontMetrics().elidedText(m_day.apps[i].name, Qt::ElideRight, in.width()));
        }
    }
    y += bigH + 2;

    // Полоса дня: от первого до последнего занятия
    if (y + BarH > bottom)
        return;
    const int from = m_day.segs.first().start, to = qMax(from + 60, m_day.segs.last().end);
    p.setPen(Qt::NoPen);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(Pad, y, w, BarH), 3, 3);
    p.save();
    p.setClipPath(clip, Qt::IntersectClip);
    QColor track = text;
    track.setAlpha(18);
    p.fillRect(QRect(Pad, y, w, BarH), track);
    p.setRenderHint(QPainter::Antialiasing, false);
    const int cells = qMax(1, w / 3); // кусочек 3 px: секундные переключения не превращают полосу в штрихкод
    const QList<int> strip = DayStats::strip(m_day, from, to, cells);
    QColor last;
    for (int i = 0; i < cells;)
    {
        int e = i + 1;
        while (e < cells && strip[e] == strip[i])
            ++e;
        const int x0 = i * w / cells, x1 = e * w / cells;
        if (strip[i] != -2)
        {
            QColor c = toneOf(strip[i]);
            if (c == last) // две разные серые программы подряд не сливаются
                c.setAlpha(c.alpha() / 2 + 8);
            p.fillRect(QRect(Pad + x0, y, x1 - x0, BarH), c);
            last = c;
        }
        else
            last = QColor();
        i = e;
    }
    p.restore();
    y += BarH;

    // Время под полосой; запись давно не обновлялась — говорим, до какого часа она есть
    const auto clock = [this](int sec) { return m_day.begin.addSecs(sec).toString(QStringLiteral("HH:mm")); };
    const bool stale = m_day.begin.secsTo(m_now) - m_day.last > StaleSec;
    if (y + TimesH <= bottom)
    {
        const QFont tf = sized(11);
        p.setFont(tf);
        p.setPen(sub);
        const QRect tr(Pad, y + 2, w, TimesH - 2);
        const QString right = stale ? TXT("запись до %1").arg(clock(m_day.last)) : clock(to);
        p.drawText(tr, Qt::AlignRight | Qt::AlignVCenter, right);
        if (QFontMetrics(tf).horizontalAdvance(clock(from) + right) + 12 < w)
            p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, clock(from));
        y += TimesH + 4;
    }

    // Программы: сколько поместится, самые долгие сверху
    const int rows = std::min<int>({static_cast<int>(m_day.apps.size()), qMax(0, (bottom - y) / RowH), 10});
    if (rows <= 0)
        return;
    const int rh = std::clamp((bottom - y) / rows, RowH, RowMax), is = rh >= 38 ? 28 : 20;
    // Под списком остаётся место — туда часы дня
    const int chartH = std::min(150, bottom - y - rows * rh - 14);
    const QFont nameFont = sized(rh >= 38 ? 14 : 13), timeFont = sized(12);
    for (int i = 0; i < rows; ++i, y += rh)
    {
        const DayStats::App& a = m_day.apps[i];
        const QRect row(Pad + 9, y, w - 9, rh);
        // Цвет программы — тот же, что на полосе дня
        p.setPen(Qt::NoPen);
        p.setBrush(toneOf(i));
        p.drawRoundedRect(QRectF(Pad, row.center().y() + 1 - is / 2.0, 3, is), 1.5, 1.5);
        p.drawPixmap(QRectF(row.left(), row.center().y() + 1 - is / 2.0, is, is), iconFor(a, qRound(is * devicePixelRatioF())), QRectF());
        const QString t = DayStats::duration(a.sec);
        const int tw = QFontMetrics(timeFont).horizontalAdvance(t), nx = is + 10;
        p.setFont(timeFont);
        p.setPen(sub);
        p.drawText(row, Qt::AlignRight | Qt::AlignVCenter, t);
        p.setFont(nameFont);
        p.setPen(text);
        p.drawText(row.adjusted(nx, 0, -tw - 10, 0), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(nameFont).elidedText(a.name, Qt::ElideRight, qMax(0, row.width() - nx - tw - 10)));
    }
    if (chartH >= 70)
        paintHours(p, QRect(Pad, bottom - chartH, w, chartH));
}

void TodayWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    reload();
    m_timer.start();
}

void TodayWidget::hideEvent(QHideEvent* e)
{
    m_timer.stop();
    WidgetBase::hideEvent(e);
}

void TodayWidget::tileLiveChanged(bool on)
{
    if (on)
        reload();
}

QString TodayWidget::foldTitle() const { return TXT("Сегодня"); }

QString TodayWidget::foldSummary() const { return m_day.ok ? DayStats::duration(m_day.total) : QStringLiteral("—"); }

FoldInfo TodayWidget::foldInfo() const
{
    FoldInfo i;
    const int m = m_day.total / 60;
    i.value = m_day.ok ? QStringLiteral("%1:%2").arg(m / 60).arg(m % 60, 2, 10, QLatin1Char('0')) : QStringLiteral("—");
    i.tip = foldSummary();
    return i;
}

void TodayWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const { paintBarsIcon(p, r, c); }

void TodayWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_timer.stop();
    else
    {
        reload();
        m_timer.start();
    }
}
