#include "MixerView.h"
#include "Lang.h"
#include "AppAudio.h"
#include "PanelMenu.h"
#include "Flyout.h"
#include "TaskbarWindow.h"
#include "Settings.h"
#include "Glyphs.h"
#include "Skin.h"
#include "SysControl.h"
#include "Theme.h"

#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QToolTip>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace
{
    constexpr int kAppRow = 36;      // высота строки приложения (минимум, не сжимается)
    constexpr int kMaxApps = 40;
    constexpr int kPad = 12;         // поля слева и справа
    constexpr int kIcon = 24;
    constexpr int kIconGap = 10;     // иконка -> имя
    constexpr int kColGap = 10;      // имя -> ползунок
    constexpr int kPctGap = 8;       // ползунок -> процент
    constexpr int kPctW = 34;
    constexpr int kNameMin = 112;    // минимальная колонка имени приложения
    constexpr int kNarrow = 320;     // уже — процент у приложений прячется
    constexpr int kThumb = 6;        // запас под кружок ползунка по краям
    constexpr int kSbW = 4;          // тонкий ползунок прокрутки
    constexpr int kSbZone = 12;
    constexpr int kPopupMaxH = 520;  // предел высоты всплывающего окна
    constexpr int kTop = 34;       // заголовок «Звук»
    constexpr int kHeroH = 76;     // крупное число общей громкости в высоком виджете
    constexpr int kSliderRow = 40;
    constexpr int kDevRow = 32;
    constexpr int kBackW = 13;       // стрелка «вернуть» после имени устройства

    QFont smallFont()
    {
        QFont f = Skin::current().font(Skin::Font::ListRow);
        f.setPixelSize(11);
        return f;
    }
    // Стрелка назад: влево и крючком вниз
    void paintBack(QPainter& p, const QRectF& r, const QColor& c)
    {
        QPainterPath a;
        const qreal x = r.left(), y = r.top() + r.height() * 0.3, w = r.width(), h = r.height();
        a.moveTo(x + w * 0.32, y - h * 0.27);
        a.lineTo(x, y);
        a.lineTo(x + w * 0.32, y + h * 0.27);
        a.moveTo(x, y);
        a.lineTo(x + w * 0.62, y);
        a.arcTo(QRectF(x + w * 0.62 - h * 0.31, y, h * 0.62, h * 0.62), 90, -180);
        a.lineTo(x + w * 0.35, y + h * 0.62);
        p.setPen(QPen(c, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(a);
    }

    qreal toward(qreal v, qreal target, qreal dtMs, qreal ms = 120)
    {
        const qreal d = dtMs / ms;
        return target > v ? std::min(target, v + d) : std::max(target, v - d);
    }
    qreal easeOut(qreal v)
    {
        v = std::clamp(v, 0.0, 1.0);
        return 1 - (1 - v) * (1 - v);
    }
    QColor mixCol(const QColor& a, const QColor& b, qreal t)
    {
        const auto m = [t](int x, int y) { return std::clamp(qRound(x + (y - x) * t), 0, 255); };
        return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()), m(a.alpha(), b.alpha()));
    }
    // Подложка строки: наведение и нажатие плавно
    QColor plateFor(qreal hot, qreal press)
    {
        QColor c = Theme::TileHover.color();
        c.setAlphaF(c.alphaF() * easeOut(hot));
        if (press > 0)
            c = mixCol(c, Theme::TilePressed.color(), easeOut(press));
        return c;
    }
}

MixerView::MixerView(QWidget* parent, bool fitted)
    : QWidget(parent), m_fitted(fitted)
{
    setMouseTracking(true);
    m_anim.setInterval(15);
    connect(&m_anim, &QTimer::timeout, this, &MixerView::tickAnim);
    reload();
    m_refresh.setInterval(1200);
    connect(&m_refresh, &QTimer::timeout, this, &MixerView::refreshTick);
    if (!Audio::isTestData())
        Audio::watchVolume(this, [this](float v, bool muted) { // громкость сменили снаружи: ползунок едет сразу
            if (!isVisible() || m_dragging || (qFuzzyCompare(v + 1, m_volume + 1) && muted == m_muted))
                return;
            m_volume = v;
            m_muted = muted;
            m_animClock.restart();
            m_anim.start();
            update();
        });
}

void MixerView::setMaxHeight(int h)
{
    if (m_maxHeight == h)
        return;
    m_maxHeight = h;
    reload();
}

void MixerView::setMovable(bool on)
{
    m_movable = on;
    setCursor(on ? Qt::SizeAllCursor : Qt::ArrowCursor);
}

int MixerView::topPad() const { return (m_fly ? 4 : kTop) + m_heroH; }

// Высота по содержимому: заголовок и общий ползунок, затем приложения и (если устройств больше одного) выбор вывода.
int MixerView::contentHeight(int apps, int devices) const
{
    const int devs = devices > 1 ? devices : 0; // одно устройство — выбирать нечего
    return (m_fly ? 4 : kTop) + kSliderRow + (apps ? 26 + apps * kAppRow : 0) + (devs ? 26 + devs * kDevRow : 0) + kPad;
}

MixerView::Cols MixerView::cols() const
{
    Cols c{};
    const int right = width() - kPad;
    c.pctW = width() < kNarrow ? 0 : kPctW;
    c.pctX = right - c.pctW;
    const int sliderRight = c.pctX - (c.pctW && !m_fly ? kPctGap : 0);   // в быстрых настройках дорожки кончаются там же, где у яркости
    c.iconX = kPad;
    c.nameX = kPad + kIcon + kIconGap;
    const int avail = qMax(0, sliderRight - c.nameX - kColGap);
    // Имя не уже kNameMin (иначе «Системные звуки» обрезается), остальное — ползунку
    c.nameW = qMin(avail, qMax(kNameMin, avail * 44 / 100));
    c.sliderW = avail - c.nameW;
    c.sliderX = sliderRight - c.sliderW;
    return c;
}

int MixerView::minimumHeight()
{
    return kTop + kSliderRow + kPad;
}

void MixerView::relayout()
{
    // В большом виджете лишняя высота уходит в строки (приложения до 76, устройства до 60), а не в пустоту снизу
    m_rowH = kAppRow;
    m_devH = kDevRow;
    m_heroH = 0;
    if (const int extra = height() - m_natural; m_fitted && extra > 0)
    {
        const int devRows = m_devices.size() > 1 ? int(m_devices.size()) : 0, all = int(m_allApps.size()) + devRows;
        if (all > 0)
        {
            // Общей громкости — крупное число, строки растут умеренно: список не разъезжается
            m_heroH = !m_fly && extra >= kHeroH + 40 ? kHeroH : 0;
            m_rowH = qMin(68, kAppRow + (extra - m_heroH) / all);
            m_devH = qMin(48, kDevRow + (extra - m_heroH) / all);
        }
    }
    // Строки не сжимаются: не хватает места — список прокручивается, а если нет места даже на одну строку — прячется
    const int devs = m_devices.size() > 1 ? int(m_devices.size()) : 0;
    const int avail = height() - kPad - (devs ? 26 + devs * m_devH : 0) - (appsTop() + 26);
    const int total = int(m_allApps.size()) * m_rowH;
    if (!m_allApps.isEmpty() && avail >= m_rowH)
    {
        m_apps = m_allApps;
        m_listH = qMin(avail, total);
    }
    else
    {
        m_apps.clear();
        m_listH = 0;
    }
    m_scroll = qBound(0, m_scroll, scrollMax());
    if (m_appHover >= m_apps.size())
        m_appHover = -1;
    if (m_dragApp >= m_apps.size())
        m_dragApp = -1;
    syncAnimSizes();
}

// Векторы анимации по числу приложений и устройств; при смене состава приложений заливка не «едет», а встаёт сразу
void MixerView::syncAnimSizes()
{
    QStringList keys;
    for (const auto& a : std::as_const(m_apps))
        keys << a.exe;
    if (keys != m_appKeys)
    {
        m_appKeys = keys;
        m_appShown.assign(m_apps.size(), 0);
        for (int i = 0; i < m_apps.size(); ++i)
            m_appShown[i] = m_apps[i].volume;
        m_appKnob.assign(m_apps.size(), 0);
        m_appHot.assign(m_apps.size(), 0);
    }
    if (m_devHot.size() != size_t(m_devices.size()))
    {
        m_devHot.assign(m_devices.size(), 0);
        m_devPress.assign(m_devices.size(), 0);
        m_devSel.assign(m_devices.size(), 0);
        for (int i = 0; i < m_devices.size(); ++i)
            m_devSel[i] = m_devices[i].isDefault ? 1 : 0;
    }
    kickAnim();
}

void MixerView::kickAnim()
{
    if (!Theme::motion() || !isVisible())
    {
        tickAnim();   // без анимаций (или окно скрыто): сразу целевые значения
        return;
    }
    if (!m_anim.isActive())
    {
        m_animClock.restart();
        m_anim.start();
    }
}

void MixerView::tickAnim()
{
    const bool mo = Theme::motion() && isVisible();
    const qreal dt = mo ? std::clamp<qreal>(m_animClock.restart(), 1, 50) : 1e6;
    bool busy = false;
    const auto step = [&](qreal& v, qreal target, qreal ms = 120) {
        v = toward(v, target, dt, ms);
        busy = busy || v != target;
    };
    step(m_knobMain, m_dragging ? 1 : (m_sliderHot ? 0.5 : 0));
    step(m_muteHot, m_hover == -2 ? 1 : 0);
    step(m_mutePress, m_pressDev == -2 ? 1 : 0, m_pressDev == -2 ? 70 : 160);
    const qreal target = m_volume;
    m_volShown = toward(m_volShown, target, dt, 120);
    busy = busy || m_volShown != target;
    const int na = std::min(int(m_apps.size()), int(m_appShown.size()));
    for (int i = 0; i < na; ++i)
    {
        step(m_appKnob[i], i == m_dragApp ? 1 : (i == m_appSliderHot ? 0.5 : 0));
        step(m_appHot[i], i == m_appHover ? 1 : 0);
        step(m_appShown[i], m_apps[i].volume);
    }
    const int nd = std::min(int(m_devices.size()), int(m_devHot.size()));
    for (int i = 0; i < nd; ++i)
    {
        step(m_devHot[i], i == m_hover ? 1 : 0);
        step(m_devPress[i], i == m_pressDev ? 1 : 0, i == m_pressDev ? 70 : 160);
        step(m_devSel[i], m_devices[i].isDefault ? 1 : 0, 150);
    }
    update();
    if (!busy)
        m_anim.stop();
}

int MixerView::scrollMax() const { return qMax(0, int(m_apps.size()) * m_rowH - m_listH); }
QRect MixerView::listRect() const { return QRect(0, appsTop() + 26, width(), m_listH); }
bool MixerView::inList(const QPoint& p) const { return !m_apps.isEmpty() && listRect().contains(p); }
bool MixerView::wheelMatters(const QPoint& p) const { return inList(p) || QRect(0, topPad(), width(), kSliderRow).contains(p); }
QRect MixerView::sbZone() const { return scrollMax() > 0 ? QRect(width() - kSbZone, listRect().top(), kSbZone, m_listH) : QRect(); }

void MixerView::setScroll(int v)
{
    v = qBound(0, v, scrollMax());
    if (v != m_scroll)
    {
        m_scroll = v;
        update();
    }
}

QRect MixerView::sbThumbRect() const
{
    const int total = int(m_apps.size()) * m_rowH;
    if (scrollMax() <= 0)
        return QRect();
    const int th = qMax(24, m_listH * m_listH / total);
    const int y = listRect().top() + (m_listH - th) * m_scroll / scrollMax();
    return QRect(width() - kSbW - 3, y, kSbW, th);
}

int MixerView::heightWithin(int limit) const
{
    return qMin(contentHeight(int(m_allApps.size()), int(m_devices.size())), limit);
}

void MixerView::storeApp(int i)
{
    if (i >= 0 && i < m_apps.size() && i < m_allApps.size())
        m_allApps[i] = m_apps[i];
}

void MixerView::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    relayout();
    update();
}

void MixerView::reload()
{
    applyState(Audio::outputs(), Audio::volume(), Audio::muted(), true);
}

void MixerView::refreshTick()
{
    if (m_dragging || m_dragApp >= 0 || m_sbDrag)
        return; // не перестраиваем, пока тянут ползунок
    applyState(Audio::outputs(), Audio::volume(), Audio::muted(), false);
}

void MixerView::pollCharge()
{
    Audio::Device d;
    for (const Audio::Device& x : Audio::outputs())
        if (x.isDefault && x.bluetooth)
            d = x;
    if (d.id.isEmpty() || (d.id == m_chargeFor && m_chargeAt.isValid() && m_chargeAt.elapsed() < 120000))
        return;
    m_chargeFor = d.id;
    m_chargeAt.restart();
    SysControl::runAsync<int>(this, [c = d.container] { return Audio::batteryPercent(c); }, [this, id = d.id](int pct) {
        if (pct == Audio::lastCharge(id).pct)
            return;
        Audio::rememberCharge(id, pct);
        update();
    });
}

QList<Audio::AppSession> MixerView::collectApps()
{
    if (!Audio::isTestData())
        Settings::reloadMixer();   // скрытых могли поменять в другом процессе (окно настроек, панель задач)
    const Settings& st = Settings::get();
    const QList<Audio::AppSession> all = Audio::appSessions(st.mixerShowIdle);
    const QString sysKey = Audio::systemSoundsKey();

    // Новые приложения запоминаем (даже скрытые): в настройках их можно выбрать, когда они не запущены
    QStringList fresh;
    for (const auto& a : all)
    {
        if (Audio::isTestData())
            break;
        const QString key = Audio::appKey(a.exe);
        const bool known = std::any_of(st.mixerKnown.cbegin(), st.mixerKnown.cend(),
                                       [&](const QString& e) { return Settings::mixerEntryKey(e) == key; });
        if (key != sysKey && !key.isEmpty() && !known)
            fresh << QStringLiteral("%1|%2").arg(QFileInfo(a.exe).fileName(), a.name);
    }
    if (!fresh.isEmpty())
    {
        auto add = [&fresh](Settings& s) {
            for (const QString& e : std::as_const(fresh))
            {
                const QString key = Settings::mixerEntryKey(e);
                const bool has = std::any_of(s.mixerKnown.cbegin(), s.mixerKnown.cend(),
                                             [&](const QString& x) { return Settings::mixerEntryKey(x) == key; });
                if (!has)
                    s.mixerKnown.append(e);
            }
            while (s.mixerKnown.size() > Settings::MixerKnownMax)
                s.mixerKnown.removeFirst();
        };
        if (!Settings::editMixer(add))
            add(Settings::get());   // файл не записался — хотя бы в памяти, чтобы не пытаться каждый тик
    }

    QList<Audio::AppSession> out;
    for (const auto& a : all)
    {
        const QString key = Audio::appKey(a.exe);
        if (key != sysKey && st.mixerHidden.contains(key))
            continue;
        out.append(a);
    }
    // Системные звуки, затем играющие, затем молчащие; внутри группы — по алфавиту
    auto rank = [&](const Audio::AppSession& a) { return a.exe == sysKey ? 0 : a.active ? 1 : 2; };
    std::stable_sort(out.begin(), out.end(), [&](const Audio::AppSession& a, const Audio::AppSession& b) {
        if (rank(a) != rank(b))
            return rank(a) < rank(b);
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    return out.mid(0, kMaxApps);
}

void MixerView::hideApp(const QString& key)
{
    auto add = [&key](Settings& s) {
        if (!s.mixerHidden.contains(key))
            s.mixerHidden.append(key);
    };
    if (!Settings::editMixer(add))
        add(Settings::get());
    reload();
}

void MixerView::applyState(const QList<Audio::Device>& devices, float volume, bool muted, bool force)
{
    const auto apps = collectApps();
    m_loadedAt.restart();
    pollCharge();
    if (!force)
    {
        bool same = qFuzzyCompare(volume + 1, m_volume + 1) && muted == m_muted && devices.size() == m_devices.size()
                    && apps.size() == m_allApps.size();
        for (int i = 0; same && i < devices.size(); ++i)
            same = devices[i].id == m_devices[i].id && devices[i].isDefault == m_devices[i].isDefault;
        for (int i = 0; same && i < apps.size(); ++i)
            same = apps[i].exe == m_allApps[i].exe && qFuzzyCompare(apps[i].volume + 1, m_allApps[i].volume + 1)
                   && apps[i].muted == m_allApps[i].muted && apps[i].active == m_allApps[i].active && apps[i].name == m_allApps[i].name
                   && apps[i].device == m_allApps[i].device && apps[i].deviceName == m_allApps[i].deviceName && apps[i].pids == m_allApps[i].pids;
        if (same)
            return;
    }
    m_devices = devices;
    m_volume = volume;
    m_muted = muted;
    m_allApps = apps;
    if (m_hover >= m_devices.size())
        m_hover = -1;
    const int naturalBefore = m_natural;
    m_natural = contentHeight(int(m_allApps.size()), int(m_devices.size()));
    if (m_fitted)
    {
        relayout();
        // Размер задаёт хозяин — сообщаем только, что изменилась высота по содержимому
        if (m_natural != naturalBefore)
            emit sizeChanged();
    }
    else
    {
        const int cap = m_maxHeight > 0 ? m_maxHeight : kPopupMaxH;
        const QSize target(Width, qMax(contentHeight(0, 0), qMin(m_natural, cap)));
        const bool changed = size() != target;
        if (changed)
            setFixedSize(target);
        relayout();
        if (changed)
            emit sizeChanged();
    }
    update();
}

int MixerView::appsTop() const { return topPad() + kSliderRow; }
// В высоком виджете «Вывод» прижат к низу: сверху список, под ним второстепенное
int MixerView::devicesTop() const
{
    const int flow = appsTop() + (m_apps.isEmpty() ? 0 : 26 + m_listH);
    if (!m_fitted || m_devices.size() < 2)
        return flow;
    return qMax(flow, height() - kPad - 26 - int(m_devices.size()) * m_devH);
}
QRect MixerView::appRowRect(int i) const { return QRect(6, appsTop() + 26 + i * m_rowH - m_scroll, width() - 12, m_rowH); }
QRect MixerView::appIconRect(int i) const { return QRect(cols().iconX, appRowRect(i).center().y() + 1 - kIcon / 2, kIcon, kIcon); }
QRect MixerView::appSliderRect(int i) const
{
    const Cols c = cols();
    return QRect(c.sliderX + kThumb, appRowRect(i).center().y() - 7, qMax(1, c.sliderW - 2 * kThumb), 16);
}

QRect MixerView::returnRect(int i) const
{
    if (i < 0 || i >= m_apps.size() || m_apps[i].device.isEmpty())
        return {};
    const Cols c = cols();
    const int w = qMin(c.nameW, QFontMetrics(smallFont()).horizontalAdvance(m_apps[i].deviceName) + 6 + kBackW);
    return QRect(c.nameX, appRowRect(i).center().y() + 2, w, 15);
}

int MixerView::returnAt(const QPoint& p) const
{
    if (inList(p))
        for (int i = 0; i < m_apps.size(); ++i)
            if (const QRect r = returnRect(i); r.isValid() && r.adjusted(-4, -1, 6, 3).contains(p))
                return i;
    return -1;
}

void MixerView::moveApp(int i, const QString& device)
{
    if (i < 0 || i >= m_apps.size() || !Audio::setAppOutput(m_apps[i], device))
        return;
    m_apps[i].device.clear();
    m_apps[i].deviceName.clear();
    const QStringList names = Audio::shortNames(m_devices);
    for (int k = 0; k < m_devices.size(); ++k)
        if (m_devices[k].id == device && !m_devices[k].isDefault)
        {
            m_apps[i].device = device;
            m_apps[i].deviceName = names.value(k);
        }
    storeApp(i);
    m_returnHot = -1;
    if (m_refresh.isActive())
        m_refresh.start(); // звук переезжает долю секунды: опрос чуть позже, чтобы строка не мигнула
    update();
}

QPixmap MixerView::iconFor(const QString& exe)
{
    auto it = m_icons.find(exe);
    if (it != m_icons.end())
        return it.value();
    static QFileIconProvider provider;
    const qreal dpr = devicePixelRatioF();
    QPixmap pm = provider.icon(QFileInfo(exe)).pixmap(QSize(kIcon, kIcon) * dpr);
    // Система может отдать значок крупнее (32 px) — без этого он налезает на имя приложения
    const QSize want = (QSize(kIcon, kIcon) * dpr).boundedTo(QSize(4096, 4096));
    if (pm.size() != want)
        pm = pm.scaled(want, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    pm.setDevicePixelRatio(dpr);
    m_icons.insert(exe, pm);
    return pm;
}

void MixerView::showEvent(QShowEvent* e)
{
    // Панель могла долго быть спрятана — данные устарели
    if (!m_loadedAt.isValid() || m_loadedAt.elapsed() > 500)
        reload();
    m_refresh.start();
    QWidget::showEvent(e);
}

void MixerView::setPaused(bool on)
{
    if (on)
        m_refresh.stop();
    else if (isVisible())
    {
        reload();
        m_refresh.start();
    }
}

void MixerView::hideEvent(QHideEvent* e)
{
    m_refresh.stop();
    m_dragging = false;
    m_dragApp = -1;
    m_sbDrag = false;
    QWidget::hideEvent(e);
}

void MixerView::leaveEvent(QEvent* e)
{
    m_returnHot = -1;
    if (!m_dragging && m_dragApp < 0 && !m_sbDrag && (m_hover != -1 || m_appHover != -1 || m_listHover || m_sliderHot || m_appSliderHot != -1 || m_pressDev != -1))
    {
        m_hover = -1;
        m_appHover = -1;
        m_listHover = false;
        m_sliderHot = false;
        m_appSliderHot = -1;
        m_pressDev = -1;
        kickAnim();
        setCursor(m_movable ? Qt::SizeAllCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::leaveEvent(e);
}

QRect MixerView::muteRect() const { return QRect(m_fly ? 9 : kPad - 4, topPad() + (kSliderRow - 30) / 2, 30, 30); }
QRect MixerView::sliderRect() const
{
    // после кнопки «без звука»; в панели звука — те же поля, что у ползунка яркости (FlyoutSlider::trackRect)
    const int x = m_fly ? 46 : kPad + 32 + kThumb + 4;
    const int right = m_fly ? width() - kPad - 40 : width() - kPad - kPctW - kPctGap - kThumb - 2;
    return QRect(x, topPad() + kSliderRow / 2 - 8, qMax(1, right - x), 16);
}
QRect MixerView::deviceRect(int i) const { return QRect(6, devicesTop() + 26 + i * m_devH, width() - 12, m_devH - 2); }

void MixerView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QColor fillCol = Theme::controlFill(), sig = Theme::Signal.color();
    QColor ring = Theme::PanelBg.color();   // зазор вокруг бегунка отделяет его от заливки трека
    ring.setAlpha(255);
    const Skin& sk = Skin::current();
    QFont f = sk.font(Skin::Font::ListRow);
    if (m_rowH >= 50)
        f.setPixelSize(f.pixelSize() + 1);
    // Заголовки секций и числа — один набор: 12 px, у чисел одинаковая ширина цифр
    QFont hdrFont = f;
    hdrFont.setPixelSize(12);
    hdrFont.setWeight(QFont::DemiBold);
    QFont numFont = f;
    numFont.setPixelSize(12);
    numFont.setFeature(QFont::Tag("tnum"), 1);
    if (m_fly)
        numFont = m_fly->numFont(12, false);
    // Заголовок как у остальных виджетов
    QFont titleFont = sk.font(Skin::Font::ListRow);
    titleFont.setPixelSize(13);
    titleFont.setWeight(QFont::DemiBold);
    p.setFont(titleFont);
    p.setPen(text);
    if (!m_fly)
        p.drawText(QRect(kPad, 0, width() - 2 * kPad, kTop), Qt::AlignLeft | Qt::AlignVCenter, TXT("Звук"));
    if (m_heroH)
    {
        QFont big = titleFont;
        big.setPixelSize(52);
        big.setFeature(QFont::Tag("tnum"), 1);
        p.setFont(big);
        p.setPen(m_muted ? sub : text);
        p.drawText(QRect(kPad, kTop - 4, width() - 2 * kPad, m_heroH), Qt::AlignLeft | Qt::AlignVCenter,
                   QString::number(qRound(m_volume * 100)));
    }

    // «Без звука» и громкость
    const QRect mr = muteRect();
    if (m_muteHot > 0 || m_mutePress > 0)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(plateFor(m_muteHot, m_mutePress));
        p.drawRoundedRect(QRectF(mr), 6, 6);
    }
    Glyphs::draw(p, m_muted ? Glyphs::Kind::VolumeMute : Glyphs::Kind::Volume, QRectF(mr).adjusted(5, 5, -5, -5), m_muted ? sig : text,
                 Theme::PanelBg.color());
    const QRect sr = sliderRect();
    const qreal cy = sr.center().y() + 0.5;
    const qreal x = sr.left() + sr.width() * m_volShown;
    if (m_fly)
        Flyout::paintSlider(p, m_fly->look(), sr.left(), sr.width(), cy, m_volShown, 3.5 * m_knobMain, m_muted ? sig : fillCol, m_muted);
    else
    {
        QColor track = text;
        track.setAlphaF(0.18f);
        p.setPen(QPen(track, 4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(sr.left(), cy), QPointF(sr.right(), cy));
        p.setPen(QPen(m_muted ? sig : fillCol, 4, Qt::SolidLine, Qt::RoundCap));
        if (x > sr.left() + 1)
            p.drawLine(QPointF(sr.left(), cy), QPointF(x, cy));
        p.setPen(QPen(ring, 1.5));
        p.setBrush(m_muted ? sub : text);
        const qreal kr = 7 + 2 * m_knobMain;   // наведение +1, перетаскивание +2
        p.drawEllipse(QPointF(x, cy), kr, kr);
    }
    p.setFont(numFont);
    p.setPen(sub);
    if (m_heroH)
        p.setPen(Qt::NoPen);   // число уже крупно сверху
    const QRect pctR = m_fly ? QRect(width() - kPad - 38, sr.top() - 4, 38, sr.height() + 8) : QRect(width() - kPad - kPctW, sr.top() - 4, kPctW, sr.height() + 8);
    p.drawText(pctR, Qt::AlignRight | Qt::AlignVCenter, QString::number(qRound(m_volume * 100)));

    QColor line = text;
    line.setAlphaF(0.08f);
    if (!m_apps.isEmpty())
    {
        if (!m_fly)
            p.fillRect(QRect(kPad, appsTop() + 6, width() - 2 * kPad, 1), line);
        p.setFont(hdrFont);
        p.setPen(sub);
        p.drawText(QRect(kPad, appsTop() + 8, width() - 2 * kPad, 18), Qt::AlignLeft | Qt::AlignVCenter, TXT("Программы"));
        const QFontMetrics afm(f);
        const Cols cl = cols();
        const QRect lr = listRect();
        p.save();
        p.setClipRect(lr);
        const int first = qMax(0, m_scroll / m_rowH);
        const int last = qMin(int(m_apps.size()) - 1, (m_scroll + m_listH) / m_rowH);
        for (int i = first; i <= last; ++i)
        {
            const auto& a = m_apps[i];
            const bool sys = a.exe == Audio::systemSoundsKey();
            const qreal rowOp = (a.active || sys) ? 1.0 : 0.6;   // молчащие приложения чуть приглушены
            const QRect rr = appRowRect(i);
            const qreal ahot = i < int(m_appHot.size()) ? m_appHot[i] : 0;
            if (ahot > 0)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(plateFor(ahot, 0));
                p.drawRoundedRect(QRectF(rr), 6, 6);
            }
            const QRect ir = appIconRect(i);
            p.setOpacity(rowOp * (a.muted ? 0.4 : 1.0));
            if (sys)
                Glyphs::draw(p, Glyphs::Kind::Volume, QRectF(ir).adjusted(2, 2, -2, -2), text, Theme::PanelBg.color());
            else
                p.drawPixmap(ir.topLeft(), iconFor(a.exe));
            p.setOpacity(rowOp);
            if (a.muted)
            {
                p.setPen(QPen(sub, 1.6));
                p.drawLine(ir.bottomLeft() + QPoint(2, -2), ir.topRight() + QPoint(-2, 2));
            }
            p.setFont(f);
            p.setPen(a.muted ? sub : text);
            const QRect nr(cl.nameX, rr.top(), cl.nameW, rr.height());
            const QRect back = returnRect(i);
            p.drawText(back.isValid() ? QRect(nr.left(), back.top() - 19, nr.width(), 18) : nr, Qt::AlignLeft | Qt::AlignVCenter,
                       afm.elidedText(a.name, Qt::ElideRight, nr.width()));
            if (back.isValid())
            {
                const QColor bc = i == m_returnHot ? text : sub;
                p.setFont(smallFont());
                p.setPen(bc);
                p.drawText(back.adjusted(0, 0, -kBackW - 4, 0), Qt::AlignLeft | Qt::AlignVCenter,
                           QFontMetrics(smallFont()).elidedText(a.deviceName, Qt::ElideRight, back.width() - kBackW - 4));
                paintBack(p, QRectF(back.right() - kBackW + 2, back.top() + 3, kBackW - 2, 10), bc);
            }
            const QRect ar = appSliderRect(i);
            const qreal ay = ar.center().y() + 0.5;
            const qreal ax = ar.left() + ar.width() * (i < int(m_appShown.size()) ? m_appShown[i] : a.volume);
            const qreal knobK = i < int(m_appKnob.size()) ? m_appKnob[i] : 0;
            if (m_fly)
                Flyout::paintSlider(p, m_fly->look(), ar.left(), ar.width(), ay, (ax - ar.left()) / qMax(1, ar.width()), 3.5 * knobK,
                                    a.muted ? sub : fillCol, a.muted);
            else
            {
                QColor atrack = text;
                atrack.setAlphaF(0.18f);
                p.setPen(QPen(atrack, 4, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(QPointF(ar.left(), ay), QPointF(ar.right(), ay));
                p.setPen(QPen(a.muted ? sub : fillCol, 4, Qt::SolidLine, Qt::RoundCap));
                if (ax > ar.left() + 1)
                    p.drawLine(QPointF(ar.left(), ay), QPointF(ax, ay));
                p.setPen(QPen(ring, 1.5));
                p.setBrush(a.muted ? sub : text);
                const qreal r = 7 + 2 * knobK;
                p.drawEllipse(QPointF(ax, ay), r, r);
            }
            if (cl.pctW)
            {
                p.setFont(numFont);
                p.setPen(sub);
                p.drawText(QRect(cl.pctX, rr.top(), cl.pctW, rr.height()), Qt::AlignRight | Qt::AlignVCenter,
                           QString::number(qRound(a.volume * 100)));
            }
            p.setOpacity(1.0);
        }
        p.restore();
        if (scrollMax() > 0)
        {
            // Ползунок прокрутки виден всегда (бледный), чтобы было ясно, что список длиннее окна
            QColor sbc = text;
            sbc.setAlphaF(m_sbDrag ? 0.55f : m_listHover ? 0.35f : 0.16f);
            p.setPen(Qt::NoPen);
            p.setBrush(sbc);
            p.drawRoundedRect(QRectF(sbThumbRect()), kSbW / 2.0, kSbW / 2.0);
        }
    }
    // малая высота: не влезает и первая строка — не оставляем черту и заголовок без списка
    if (m_devices.size() < 2 || deviceRect(0).bottom() >= height())
        return;
    if (!m_fly)
        p.fillRect(QRect(kPad, devicesTop() + 6, width() - 2 * kPad, 1), line);
    p.setFont(hdrFont);
    p.setPen(sub);
    p.drawText(QRect(kPad, devicesTop() + 8, width() - 2 * kPad, 18), Qt::AlignLeft | Qt::AlignVCenter, TXT("Вывод"));
    const QFontMetrics fm(f);
    // Заряд — только у прибора, в который сейчас идёт звук: у отключённых он старый. Возвращает занятую ширину
    const auto drawCharge = [&](int i, int right, const QRect& r) {
        const int pct = m_devices[i].isDefault && m_devices[i].bluetooth ? Audio::lastCharge(m_devices[i].id).pct : -1;
        if (pct < 0)
            return 0;
        const QString t = QString::number(pct) + QLatin1Char('%');
        const int w = fm.horizontalAdvance(t);
        p.setFont(f);
        p.setPen(pct <= 15 ? Theme::Signal.color() : sub);
        p.drawText(QRect(right - w, r.top(), w + 1, r.height()), Qt::AlignLeft | Qt::AlignVCenter, t);
        return w + 8;
    };
    for (int i = 0; i < m_devices.size(); ++i)
    {
        const QRect r = deviceRect(i);
        const qreal dhot = i < int(m_devHot.size()) ? m_devHot[i] : 0, dpress = i < int(m_devPress.size()) ? m_devPress[i] : 0;
        const qreal dsel = easeOut(i < int(m_devSel.size()) ? m_devSel[i] : (m_devices[i].isDefault ? 1 : 0));
        if (dhot > 0 || dpress > 0)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(plateFor(dhot, dpress));
            p.drawRoundedRect(QRectF(r), 6, 6);
        }
        if (m_fly)
        {
            // В быстрых настройках: название от левого края, у выбранного галочка справа
            const int right = width() - kPad;
            if (dsel > 0)
            {
                p.setOpacity(dsel);
                drawFlyoutIcon(p, FIcon::Check, QRectF(right - 16, r.center().y() - 7.5, 16, 16), text);
                p.setOpacity(1);
            }
            const int cw = drawCharge(i, right - 24, r);
            p.setFont(f);
            p.setPen(text); // невыбранное устройство доступно: обычный цвет, выбранное отмечает галочка
            const QRect nr(kPad, r.top(), right - 24 - kPad - cw, r.height());
            p.drawText(nr, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(m_devices[i].name, Qt::ElideRight, nr.width()));
            continue;
        }
        // Кружок-переключатель: у выбранного — точка, плавно вырастает
        const QPointF c(kPad + kIcon / 2, r.center().y() + 0.5);   // по центру колонки значков приложений
        p.setPen(QPen(mixCol(sub, Theme::controlText(), dsel), 1.4));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 6, 6);
        if (dsel > 0)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::controlText());
            p.drawEllipse(c, 3 * dsel, 3 * dsel);
        }
        const int cw = drawCharge(i, width() - kPad, r);
        p.setFont(f);
        p.setPen(text); // выбор показывает кружок
        const QRect tr(kPad + kIcon + kIconGap, r.top(), width() - kPad - (kPad + kIcon + kIconGap) - cw, r.height());   // общая колонка текста
        p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(m_devices[i].name, Qt::ElideRight, tr.width()));
    }
}

void MixerView::setFromX(int x)
{
    const QRect sr = sliderRect();
    m_volume = qBound(0.0f, float(x - sr.left()) / float(qMax(1, sr.width())), 1.0f);
    Audio::setVolume(m_volume);
    if (m_muted && m_volume > 0)
    {
        m_muted = false;
        Audio::setMuted(false);
    }
    kickAnim();
    update();
}

void MixerView::setAppFromX(int i, int x)
{
    if (i < 0 || i >= m_apps.size())
        return;
    const QRect ar = appSliderRect(i);
    auto& a = m_apps[i];
    a.volume = qBound(0.0f, float(x - ar.left()) / float(qMax(1, ar.width())), 1.0f);
    Audio::setAppVolume(a.exe, a.volume);
    if (a.muted && a.volume > 0)
    {
        a.muted = false;
        Audio::setAppMuted(a.exe, false);
    }
    storeApp(i);
    kickAnim();
    update();
}

bool MixerView::sliderHover(const QPoint& pos) const
{
    return sliderRect().adjusted(-8, -10, 8, 10).contains(pos);
}

bool MixerView::onControl(const QPoint& pos) const
{
    if (muteRect().contains(pos) || sliderRect().adjusted(-8, -10, 8, 10).contains(pos))
        return true;
    if (sbZone().contains(pos) || returnAt(pos) >= 0)
        return true;
    if (inList(pos))
        for (int i = 0; i < m_apps.size(); ++i)
            if (appSliderRect(i).adjusted(-8, -10, 8, 10).contains(pos) || appIconRect(i).adjusted(-4, -4, 4, 4).contains(pos))
                return true;
    for (int i = 0; m_devices.size() > 1 && i < m_devices.size(); ++i)
        if (deviceRect(i).contains(pos) && !m_devices[i].isDefault)
            return true;
    return false;
}

void MixerView::mousePressEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    // Пустое место (заголовок, поля) — не наше: событие уходит окну-хозяину, он может его потянуть
    m_ownPress = e->button() == Qt::LeftButton && onControl(pos);
    if (!m_ownPress)
    {
        e->ignore();
        return;
    }
    if (sliderHover(pos))
    {
        m_dragging = true;
        setFromX(pos.x());
        return;
    }
    if (muteRect().contains(pos))
        m_pressDev = -2;
    for (int i = 0; m_devices.size() > 1 && i < m_devices.size(); ++i)
        if (deviceRect(i).contains(pos) && !m_devices[i].isDefault)
            m_pressDev = i;
    if (m_pressDev != -1)
        kickAnim();
    if (sbZone().contains(pos))
    {
        const QRect th = sbThumbRect();
        m_sbDrag = true;
        m_sbGrab = th.contains(pos) ? pos.y() - th.top() : th.height() / 2;
        mouseMoveEvent(e);
        return;
    }
    if (inList(pos))
        for (int i = 0; i < m_apps.size(); ++i)
            if (appSliderRect(i).adjusted(-8, -10, 8, 10).contains(pos))
            {
                m_dragApp = i;
                setAppFromX(i, pos.x());
                return;
            }
}

void MixerView::mouseMoveEvent(QMouseEvent* e)
{
    // Не только у отдельного окна (m_movable): внутри меню нажатие уходит рабочей области, и без отпускания перенос зависал
    if (!m_ownPress && (e->buttons() & Qt::LeftButton))
    {
        e->ignore();   // нажали на пустом месте — движения тоже отдаём хозяину, иначе его не потянуть
        return;
    }
    const QPoint pos = e->position().toPoint();
    if (m_dragging)
    {
        setFromX(pos.x());
        m_volShown = m_volume;   // при перетаскивании заливка идёт за курсором без отставания
        return;
    }
    if (m_sbDrag)
    {
        const int th = sbThumbRect().height();
        const int range = qMax(1, m_listH - th);
        setScroll(qRound(double(pos.y() - m_sbGrab - listRect().top()) / range * scrollMax()));
        return;
    }
    if (m_dragApp >= 0)
    {
        setAppFromX(m_dragApp, pos.x());
        if (m_dragApp < int(m_appShown.size()))
            m_appShown[m_dragApp] = m_apps[m_dragApp].volume;
        return;
    }
    const bool lh = inList(pos);
    if (lh != m_listHover)
    {
        m_listHover = lh;
        update();
    }
    int ah = -1;
    if (lh)
        for (int i = 0; i < m_apps.size(); ++i)
            if (appRowRect(i).contains(pos))
                ah = i;
    int ash = -1;
    if (lh)
        for (int i = 0; i < m_apps.size(); ++i)
            if (appSliderRect(i).adjusted(-8, -10, 8, 10).contains(pos))
                ash = i;
    if (const int back = returnAt(pos); back != m_returnHot)
    {
        m_returnHot = back;
        update();
    }
    const bool sh = sliderHover(pos);
    if (ah != m_appHover || ash != m_appSliderHot || sh != m_sliderHot)
    {
        m_appHover = ah;
        m_appSliderHot = ash;
        m_sliderHot = sh;
        kickAnim();
        update();
    }
    int h = muteRect().contains(pos) ? -2 : -1;
    for (int i = 0; m_devices.size() > 1 && i < m_devices.size(); ++i)
        if (deviceRect(i).contains(pos))
            h = i;
    if (h != m_hover)
    {
        m_hover = h;
        kickAnim();
        update();
    }
    const Qt::CursorShape shape = onControl(pos) ? Qt::PointingHandCursor : (m_movable ? Qt::SizeAllCursor : Qt::ArrowCursor);
    if (cursor().shape() != shape)
        setCursor(shape);
}

bool MixerView::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        const auto* he = static_cast<QHelpEvent*>(e);
        const QPoint pos = he->pos();
        QString tip;
        if (inList(pos))
        {
            if (returnAt(pos) >= 0)
            {
                const QStringList names = Audio::shortNames(m_devices);
                for (int k = 0; k < m_devices.size(); ++k)
                    if (m_devices[k].isDefault)
                        tip = TXT("Вернуть звук на «%1»").arg(names.value(k));
            }
            const Cols cl = cols();
            const QFontMetrics fm(Skin::current().font(Skin::Font::ListRow));
            for (int i = 0; i < m_apps.size() && tip.isEmpty(); ++i)
            {
                const QRect nr(cl.nameX, appRowRect(i).top(), cl.nameW, m_rowH);
                if (nr.contains(pos) && fm.horizontalAdvance(m_apps[i].name) > nr.width())
                    tip = m_apps[i].name;
            }
        }
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(he->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(e);
}

void MixerView::contextMenuEvent(QContextMenuEvent* e)
{
    const QPoint pos = e->pos();
    for (int i = 0; inList(pos) && i < m_apps.size(); ++i)
        if (appRowRect(i).contains(pos))
        {
            if (m_apps[i].exe == Audio::systemSoundsKey())
                break;   // «Системные звуки» скрыть нельзя — отдаём событие хозяину (его меню)
            QMenu menu(this);
            if (m_devices.size() > 1 && AppAudio::routingAvailable())
            {
                QMenu* out = menu.addMenu(TXT("Куда выводить звук"));
                const QStringList names = Audio::shortNames(m_devices);
                const QString exe = m_apps[i].exe, now = m_apps[i].device;
                const auto add = [&](QString text, const QString& id, bool on) {
                    QAction* act = out->addAction(text.replace(QLatin1Char('&'), QLatin1String("&&")));
                    act->setCheckable(true);
                    act->setChecked(on);
                    connect(act, &QAction::triggered, this, [this, exe, id] {
                        for (int k = 0; k < m_apps.size(); ++k) // пока меню открыто, список мог измениться
                            if (m_apps[k].exe == exe)
                                return moveApp(k, id);
                    });
                };
                add(TXT("Как в Windows"), {}, now.isEmpty());
                out->addSeparator();
                for (int k = 0; k < m_devices.size(); ++k)
                    add(Audio::silent(m_devices[k].id) ? names.value(k) + QStringLiteral(" — ") + TXT("звук выключен") : names.value(k), m_devices[k].id, m_devices[k].id == now);
                if (const Audio::DeviceLevel lv = Audio::deviceLevel(now); !now.isEmpty() && lv.pct >= 0)
                    PanelMenu::addSliderTo(&menu, m_fly ? m_fly->look() : TaskbarLook(), m_apps[i].deviceName, 0, 100, lv.muted ? 0 : lv.pct,
                                           [now](int v) { Audio::setDeviceVolume(now, v); }, [](int v) { return QString::number(v) + QLatin1Char('%'); });
                menu.addSeparator();
            }
            QAction* hide = menu.addAction(TXT("Скрыть эту программу"));
            const QString key = Audio::appKey(m_apps[i].exe);
            if (menu.exec(e->globalPos()) == hide)
                hideApp(key);
            e->accept();
            return;
        }
    e->ignore();
}

void MixerView::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (!m_ownPress)
    {
        e->ignore();   // конец перетаскивания панели
        return;
    }
    if (m_dragging || m_dragApp >= 0 || m_sbDrag)
    {
        m_dragging = false;
        m_dragApp = -1;
        m_sbDrag = false;
        kickAnim();
        update();
        return;
    }
    m_pressDev = -1;   // отпускание: подложка плавно возвращается
    kickAnim();
    const QPoint pos = e->position().toPoint();
    if (const int back = returnAt(pos); back >= 0)
    {
        moveApp(back, {});
        return;
    }
    for (int i = 0; inList(pos) && i < m_apps.size(); ++i)
        if (appIconRect(i).adjusted(-4, -4, 4, 4).contains(pos))
        {
            m_apps[i].muted = !m_apps[i].muted;
            Audio::setAppMuted(m_apps[i].exe, m_apps[i].muted);
            storeApp(i);
            update();
            return;
        }
    if (muteRect().contains(pos))
    {
        m_muted = !m_muted;
        Audio::setMuted(m_muted);
        update();
        return;
    }
    for (int i = 0; m_devices.size() > 1 && i < m_devices.size(); ++i)
        if (deviceRect(i).contains(pos) && !m_devices[i].isDefault)
        {
            Audio::setDefault(m_devices[i].id);
            reload(); // громкость у нового устройства своя
            return;
        }
}

void MixerView::wheelEvent(QWheelEvent* e)
{
    const QPoint wp = e->position().toPoint();
    if (inList(wp))
    {
        // Над списком колесо прокручивает; громкость приложения меняется только когда прокручивать нечего
        if (scrollMax() > 0)
        {
            const int step = e->pixelDelta().y() ? -e->pixelDelta().y() : -e->angleDelta().y() * m_rowH / 120;
            setScroll(m_scroll + step);
            e->accept();
            return;
        }
    }
    for (int i = 0; inList(wp) && i < m_apps.size(); ++i)
        if (appRowRect(i).contains(wp))
        {
            auto& a = m_apps[i];
            a.volume = qBound(0.0f, a.volume + (e->angleDelta().y() > 0 ? 0.02f : -0.02f), 1.0f);
            Audio::setAppVolume(a.exe, a.volume);
            storeApp(i);
            update();
            return;
        }
    m_volume = qBound(0.0f, m_volume + (e->angleDelta().y() > 0 ? 0.02f : -0.02f), 1.0f);
    Audio::setVolume(m_volume);
    update();
}

void MixerView::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape)
        emit closeRequested();
    else if (e->key() == Qt::Key_Right || e->key() == Qt::Key_Up)
    {
        m_volume = qMin(1.0f, m_volume + 0.02f);
        Audio::setVolume(m_volume);
        update();
    }
    else if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Down)
    {
        m_volume = qMax(0.0f, m_volume - 0.02f);
        Audio::setVolume(m_volume);
        update();
    }
}
