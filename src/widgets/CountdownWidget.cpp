#include "CountdownWidget.h"
#include "ClickWatch.h"
#include "../Lang.h"
#include "../Settings.h"
#include "../Skin.h"
#include "../Theme.h"

#include <QFileInfo>
#include <QPainter>
#include <algorithm>

namespace
{
constexpr int Pad = 14, RowH = 26, GripReserve = 8, FarDays = 3 * 366;

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}
}

CountdownWidget::CountdownWidget(QWidget* owner)
    : WidgetBase(owner)
{
    m_timer.setInterval(5000); // дела пишет панель, другой процесс: сверяем время файла
    connect(&m_timer, &QTimer::timeout, this, &CountdownWidget::reload);
    resize(defaultSize());
    m_click = new ClickWatch(this, [this](QPoint at) {
        for (const auto& [rect, id] : std::as_const(m_rows))
            if (rect.contains(at))
            {
                pick(id);
                return;
            }
    });
}

QString CountdownWidget::widgetTitle() { return TXT("Сколько осталось"); }

QString CountdownWidget::daysWord(int n)
{
    const int k = Lang::pluralIndex(n);
    return k == 0 ? TXT("день") : k == 1 ? TXT("дня") : TXT("дней");
}

QString CountdownWidget::daysText(int n)
{
    return n <= 0 ? TXT("сегодня") : n == 1 ? TXT("завтра") : QStringLiteral("%1 %2").arg(n).arg(daysWord(n));
}

QList<CountdownWidget::Goal> CountdownWidget::goals(const Plans::Data& d, const QDate& today)
{
    QList<Goal> out;
    for (const Plans::Item& it : d.items)
    {
        const bool once = it.repeat == Plans::Repeat::None;
        if (!it.day.isValid() || (once && (it.done || it.day < today))
            || it.repeat == Plans::Repeat::Daily || it.repeat == Plans::Repeat::Workdays || it.repeat == Plans::Repeat::Weekly)
            continue;
        QDate day = std::max(it.day, today);
        // У повтора — ближайший ещё не отмеченный раз
        for (int i = 0; !once && i < FarDays && (!Plans::occurs(it, day) || it.doneDays.contains(day)); ++i)
            day = day.addDays(1);
        const int days = int(today.daysTo(day));
        if (days <= FarDays)
            out.append({it.id, it.text, day, days});
    }
    std::stable_sort(out.begin(), out.end(), [](const Goal& a, const Goal& b) { return a.day < b.day; });
    return out;
}

void CountdownWidget::order()
{
    m_goals = goals(m_plans, m_today);
    const QString& main = Settings::get().countdownMain;
    const auto it = std::find_if(m_goals.begin(), m_goals.end(), [&](const Goal& g) { return g.id == main; });
    if (it != m_goals.end())
        std::rotate(m_goals.begin(), it, it + 1);
    update();
}

void CountdownWidget::reload()
{
    if (m_demo)
        return;
    const QDate today = QDate::currentDate();
    const QDateTime at = QFileInfo(Plans::path()).lastModified();
    if (at == m_at && today == m_today)
        return;
    if (at != m_at)
        m_plans = at.isValid() ? Plans::load() : Plans::Data();
    m_at = at;
    m_today = today;
    order();
}

void CountdownWidget::settingsReloaded() { order(); }

void CountdownWidget::setDemo(const Plans::Data& d, const QDate& today)
{
    m_demo = true;
    m_plans = d;
    m_today = today;
    order();
}

void CountdownWidget::pick(const QString& id)
{
    Settings::get().countdownMain = id;
    if (!m_demo)
        Settings::get().save();
    order();
}

void CountdownWidget::mousePressEvent(QMouseEvent* e)
{
    m_click->press(e);
    WidgetBase::mousePressEvent(e);
}

void CountdownWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing);
    m_rows.clear();
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QRect area = body().adjusted(Pad, titleH() ? 2 : Pad - 4, -Pad, -GripReserve);
    if (m_goals.isEmpty())
    {
        const int flags = Qt::AlignCenter | Qt::TextWordWrap;
        QString msg = TXT("Запишите дело на нужный день в календаре у часов — здесь появится, сколько дней осталось.");
        p.setFont(sized(12));
        if (p.fontMetrics().boundingRect(QRect(0, 0, area.width(), 1000), flags, msg).height() > area.height())
            msg = TXT("Нет дел");
        p.setPen(sub);
        p.drawText(area, flags, msg);
        return;
    }

    // Главное дело: крупное число, рядом слово, ниже название и день
    const Goal& g = m_goals.first();
    const QString big = g.days > 1 ? QString::number(g.days) : daysText(g.days), word = g.days > 1 ? daysWord(g.days) : QString();
    const int px = std::clamp(std::min(area.height() / 3, area.width() / 5), 22, 56);
    int bp = px;
    while (bp > 14 && QFontMetrics(sized(bp, QFont::DemiBold)).horizontalAdvance(big) > area.width())
        --bp;
    const QFont bf = sized(bp, QFont::DemiBold);
    int y = area.top();
    const int bigH = QFontMetrics(bf).ascent() + 4;
    p.setFont(bf);
    p.setPen(text);
    p.drawText(QPointF(area.left(), y + bigH - 4), big);
    const int bw = p.fontMetrics().horizontalAdvance(big);
    p.setFont(sized(14));
    p.setPen(sub);
    p.drawText(QPointF(area.left() + bw + 7, y + bigH - 4), word);
    y += bigH + 2;
    const QString date = Lang::locale().toString(g.day, QStringLiteral("d MMMM"));
    p.setFont(sized(12));
    const int dw = p.fontMetrics().horizontalAdvance(date);
    const bool showDate = g.days > 0 && dw + 90 < area.width();
    if (showDate)
        p.drawText(QRect(area.left(), y, area.width(), 22), Qt::AlignRight | Qt::AlignVCenter, date);
    p.setFont(sized(13));
    p.setPen(text);
    const int nw = area.width() - (showDate ? dw + 10 : 0);
    p.drawText(QRect(area.left(), y, nw, 22), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(g.text, Qt::ElideRight, nw));
    y += 22 + 6;

    // Остальные — строками; щелчок делает дело главным
    const int n = std::min<int>(int(m_goals.size()) - 1, (area.bottom() + 1 - y) / RowH);
    if (n <= 0)
        return;
    QColor line = text;
    line.setAlpha(24);
    p.fillRect(QRect(area.left(), y - 2, area.width(), 1), line);
    for (int i = 1; i <= n; ++i, y += RowH)
    {
        const Goal& o = m_goals[i];
        const QRect r(area.left(), y, area.width(), RowH);
        const QString left = daysText(o.days);
        p.setFont(sized(12));
        p.setPen(sub);
        p.drawText(r, Qt::AlignRight | Qt::AlignVCenter, left);
        const int room = r.width() - p.fontMetrics().horizontalAdvance(left) - 10;
        p.setFont(sized(13));
        p.setPen(text);
        p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(o.text, Qt::ElideRight, room));
        m_rows.append({r, o.id});
    }
}

QString CountdownWidget::foldSummary() const { return m_goals.isEmpty() ? QStringLiteral("—") : daysText(m_goals.first().days); }

FoldInfo CountdownWidget::foldInfo() const
{
    FoldInfo i;
    i.value = m_goals.isEmpty() ? QStringLiteral("—") : QString::number(m_goals.first().days);
    i.tip = m_goals.isEmpty() ? widgetTitle() : m_goals.first().text + QStringLiteral(" · ") + foldSummary();
    return i;
}

void CountdownWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    reload();
    m_timer.start();
}

void CountdownWidget::hideEvent(QHideEvent* e)
{
    m_timer.stop();
    WidgetBase::hideEvent(e);
}

void CountdownWidget::tileLiveChanged(bool on)
{
    if (on)
        reload();
}

void CountdownWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_timer.stop();
    else
    {
        reload();
        m_timer.start();
    }
}

QStringList CountdownWidget::selfTest()
{
    QStringList fails;
    const auto check = [&](bool ok, const char* what) { if (!ok) fails << QStringLiteral("отсчёт: ") + QString::fromUtf8(what); };
    const QDate today(2026, 12, 25);
    const auto item = [](const char* id, const QDate& day, Plans::Repeat r = Plans::Repeat::None) {
        Plans::Item it;
        it.id = it.text = QString::fromUtf8(id);
        it.day = day;
        it.repeat = r;
        return it;
    };
    Plans::Data d;
    d.items = {item("ny", {2027, 1, 1}), item("due", {2026, 12, 28}), item("past", {2026, 12, 24}), item("day", today, Plans::Repeat::Daily),
               item("week", today, Plans::Repeat::Weekly), item("birth", {2020, 12, 25}, Plans::Repeat::Yearly), item("done", {2026, 12, 26})};
    d.items.last().done = true;
    QList<Goal> g = goals(d, today);
    check(g.size() == 3 && g[0].id == QLatin1String("birth") && g[0].days == 0 && g[1].id == QLatin1String("due") && g[1].days == 3
              && g[2].days == 7, "ближайшие по порядку, без прошедших, сделанных и частых повторов");
    d.items[5].doneDays = {today};
    g = goals(d, today);
    check(g.size() == 3 && g.last().id == QLatin1String("birth") && g.last().day == QDate(2027, 12, 25), "отмеченный день рождения — уже следующий год");
    check(daysText(0) == TXT("сегодня") && daysText(1) == TXT("завтра") && daysText(3).startsWith(QLatin1String("3 ")), "подписи");
    return fails;
}
