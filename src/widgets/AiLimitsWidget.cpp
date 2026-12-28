#include "AiLimitsWidget.h"
#include "ClaudeLimitsWidget.h"
#include "../Lang.h"
#include "../Settings.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <algorithm>

namespace
{
constexpr int kPad = 12;
constexpr int kGap = 12;   // между разделами
}

AiLimitsWidget::AiLimitsWidget(QWidget* owner)
    : WidgetBase(owner)
{
    setMouseTracking(true);
    apply(Settings::limitsMask(Settings::get().limitsServices));
    resize(defaultSize());
}

QString AiLimitsWidget::widgetTitle()
{
    return TXT("Лимиты ИИ");
}

void AiLimitsWidget::settingsReloaded()
{
    apply(Settings::limitsMask(Settings::get().limitsServices));
}

void AiLimitsWidget::setServices(int mask)
{
    apply(Settings::limitsMask(mask));
}

ClaudeLimitsWidget* AiLimitsWidget::section(int kind) const
{
    for (const Section& s : m_sections)
        if (s.kind == kind)
            return s.w;
    return nullptr;
}

// Состав разделов: по биту на сервис; новые создаются, лишние убираются; порядок — Claude, ChatGPT
void AiLimitsWidget::apply(int mask)
{
    if (mask == m_mask && !m_sections.isEmpty())
        return;
    m_mask = mask;
    QList<Section> next;
    for (int kind = 0; kind < 2; ++kind)
    {
        if (!(mask & (1 << kind)))
            continue;
        Section s{kind, section(kind)};
        if (!s.w)
        {
            s.w = new ClaudeLimitsWidget(this, kind);
            connect(s.w, &ClaudeLimitsWidget::contentChanged, this, qOverload<>(&QWidget::update));
            connect(s.w, &WidgetBase::preferredSizeChanged, this, &WidgetBase::preferredSizeChanged);
            connect(s.w, &FloatingPanel::busyChanged, this, &FloatingPanel::busyChanged);
            if (isVisible() || isTiled())
                s.w->setActive(true);
        }
        next.append(s);
    }
    for (const Section& s : std::as_const(m_sections))
        if (s.w && !std::any_of(next.cbegin(), next.cend(), [&s](const Section& n) { return n.kind == s.kind; }))
        {
            s.w->setActive(false);
            s.w->deleteLater();
        }
    m_sections = next;
    if (m_pressed >= m_sections.size())
        m_pressed = -1;
    update();
    emit preferredSizeChanged();
}

QSize AiLimitsWidget::defaultSize() const
{
    int w = 0, h = 2 * kPad;
    for (const Section& s : m_sections)
    {
        if (!s.w)
            continue;
        w = std::max(w, s.w->defaultSize().width());
        h += s.w->sectionHeight();
    }
    h += kGap * std::max(0, int(m_sections.size()) - 1);
    return QSize(std::max(w, 200), h);
}

QSize AiLimitsWidget::minSize() const
{
    int w = 0, h = 2 * kPad;
    for (const Section& s : m_sections)
    {
        if (!s.w)
            continue;
        w = std::max(w, s.w->minSize().width());
        h += s.w->sectionMinHeight();
    }
    h += kGap * std::max(0, int(m_sections.size()) - 1);
    return QSize(std::max(w, 200), h);
}

// Высота делится по нужде разделов: хватает места — каждому своя; не хватает — от минимума пропорционально запасу
QList<QRect> AiLimitsWidget::layoutRects() const
{
    const QRect area = rect().adjusted(kPad, kPad, -kPad, -kPad);
    const int n = int(m_sections.size());
    QList<int> pref, mn;
    int sumPref = 0, sumMin = 0;
    for (const Section& s : m_sections)
    {
        pref.append(s.w ? s.w->sectionHeight() : 0);
        mn.append(s.w ? std::min(s.w->sectionMinHeight(), pref.last()) : 0);
        sumPref += pref.last();
        sumMin += mn.last();
    }
    const int avail = area.height() - kGap * std::max(0, n - 1);
    // Лишняя высота большого виджета — разделам с данными (карточке «Включить» расти незачем)
    int growing = 0;
    for (int i = 0; i < n; ++i)
        growing += m_sections[i].w && m_sections[i].w->sectionGrows() ? pref[i] : 0;
    QList<QRect> out;
    int y = area.top();
    for (int i = 0; i < n; ++i)
    {
        int h = pref[i];
        if (avail > sumPref && growing > 0 && m_sections[i].w && m_sections[i].w->sectionGrows())
            h += (avail - sumPref) * pref[i] / growing;
        else if (avail > sumPref && growing == 0 && sumPref > 0)
            h += (avail - sumPref) * pref[i] / sumPref;   // одни карточки — делят высоту и стоят посередине
        if (avail < sumPref)
        {
            const int span = sumPref - sumMin;
            h = avail <= sumMin || span <= 0 ? mn[i] : mn[i] + (pref[i] - mn[i]) * (avail - sumMin) / span;
        }
        out.append(QRect(area.left(), y, area.width(), h));
        y += h + kGap;
    }
    return out;
}

int AiLimitsWidget::sectionAt(const QPoint& pt) const
{
    const QList<QRect> rs = layoutRects();
    for (int i = 0; i < rs.size(); ++i)
        if (rs[i].adjusted(0, -kGap / 2, 0, kGap / 2).contains(pt))
            return i;
    return -1;
}

void AiLimitsWidget::paintContent(QPainter& p)
{
    p.setClipRect(rect());
    const QList<QRect> rs = layoutRects();
    for (int i = 0; i < rs.size(); ++i)
        if (m_sections[i].w)
            m_sections[i].w->paintSection(p, rs[i]);
}

void AiLimitsWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
        for (int i = 0; i < m_sections.size(); ++i)
            if (m_sections[i].w && m_sections[i].w->sectionPress(e->pos()))
            {
                m_pressed = i;
                e->accept();
                return;
            }
    WidgetBase::mousePressEvent(e);   // пустое место — перетаскивание
}

void AiLimitsWidget::mouseMoveEvent(QMouseEvent* e)
{
    bool over = false;
    for (const Section& s : std::as_const(m_sections))
        if (s.w && s.w->sectionHover(e->pos()))
            over = true;
    if (over)
        setCursor(Qt::PointingHandCursor);
    else
        unsetCursor();
    WidgetBase::mouseMoveEvent(e);
}

void AiLimitsWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_pressed >= 0)
    {
        const int i = m_pressed;
        m_pressed = -1;
        e->accept();
        if (e->button() == Qt::LeftButton && i < m_sections.size() && m_sections[i].w)
            m_sections[i].w->sectionRelease(e->pos());
        return;
    }
    WidgetBase::mouseReleaseEvent(e);
}

void AiLimitsWidget::leaveEvent(QEvent* e)
{
    for (const Section& s : std::as_const(m_sections))
        if (s.w)
            s.w->sectionLeave();
    unsetCursor();
    WidgetBase::leaveEvent(e);
}

void AiLimitsWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    setSectionsActive(true);
}

void AiLimitsWidget::setSectionsActive(bool on)
{
    for (const Section& s : std::as_const(m_sections))
        if (s.w)
            s.w->setActive(on);
}

// Окно спрятано, а квадратик показывает проценты — опрос сервисов продолжается
void AiLimitsWidget::tileLiveChanged(bool on)
{
    if (on || !isVisible())
        setSectionsActive(on);
}

void AiLimitsWidget::hideEvent(QHideEvent* e)
{
    setSectionsActive(false);
    WidgetBase::hideEvent(e);
}

// Подсказка — у раздела под курсором (у каждого сервиса свои проценты и время сброса)
bool AiLimitsWidget::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        const auto* he = static_cast<QHelpEvent*>(e);
        const int i = sectionAt(he->pos());
        const QString tip = i >= 0 && m_sections[i].w ? m_sections[i].w->toolTip() : QString();
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(he->globalPos(), tip, this);
        return true;
    }
    return WidgetBase::event(e);
}

QString AiLimitsWidget::foldTitle() const
{
    return TXT("Лимиты ИИ");
}

QString AiLimitsWidget::foldSummary() const
{
    QList<std::pair<double, QString>> found;
    for (const Section& s : m_sections)
    {
        double pct = 0;
        if (s.w)
            if (const QString v = s.w->foldValue(&pct); !v.isEmpty())
                found.append({pct, v});
    }
    // Строка может не поместиться целиком — первым идёт тот сервис, где расход больше
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    QStringList parts;
    for (const auto& f : found)
        parts << f.second;
    return parts.join(QStringLiteral(" · "));
}

RowInfo AiLimitsWidget::rowInfo() const
{
    RowInfo r = WidgetBase::rowInfo();
    QList<RowInfo::Col> cols;
    for (const Section& s : m_sections)
        if (s.w && cols.size() < 4)
            cols += s.w->rowCols(m_sections.size() > 1);
    if (!cols.isEmpty())
        r.cols = cols;
    return r;
}

FoldInfo AiLimitsWidget::foldInfo() const
{
    FoldInfo i;
    double top = -1;
    for (const Section& s : m_sections)
    {
        double pct = 0;
        if (s.w && !s.w->foldValue(&pct).isEmpty())
            top = std::max(top, pct);
    }
    i.value = top >= 0 ? QStringLiteral("%1%").arg(qRound(top)) : QString();
    i.alert = top >= 80;
    i.tip = foldSummary();
    return i;
}

bool AiLimitsWidget::foldAlert() const
{
    for (const Section& s : m_sections)
    {
        double pct = 0;
        if (s.w && !s.w->foldValue(&pct).isEmpty() && pct >= 80)
            return true;
    }
    return false;
}

void AiLimitsWidget::asleepChanged(bool asleep) { setSectionsActive(!asleep); }
