#include "FlyoutQuick.h"
#include "ScreenDim.h"
#include "AudioControl.h"
#include "Glyphs.h"
#include "Lang.h"
#include "MixerView.h"
#include "PanelEvents.h"
#include "Shell.h"
#include "Theme.h"

#include <QDateTime>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>
#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
    constexpr int W = MixerView::Width;   // ширина содержимого: ровно под микшер
    constexpr int TileH = 56;
    constexpr int TileGap = 8;
    constexpr int SliderH = 36;
    constexpr int RowH = 40;
    constexpr int BlockGap = 16;    // между блоками
    constexpr int HeadH = 32;       // заголовок секции
    constexpr int MaxNets = 5;
    constexpr int Pad = 12;         // поля содержимого: значки, цифры и ссылки держат одну линию слева и справа
    constexpr int TextX = 46;       // колонка текста и начало дорожек (FlyoutSlider::trackRect)

    QColor withAlpha(QColor c, qreal a)
    {
        c.setAlphaF(std::clamp(a, 0.0, 1.0));
        return c;
    }
}

QuickFlyout::QuickFlyout(const TaskbarLook& look, Section section, const Demo* demo)
    : Flyout(look, QStringLiteral("quick"))
    , m_live(demo == nullptr)
{
    m_hlAnim.setDuration(900);
    m_hlAnim.setStartValue(1.0);
    m_hlAnim.setEndValue(0.0);
    m_hlAnim.setEasingCurve(QEasingCurve::InQuad);
    connect(&m_hlAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_hlA = v.toReal();
        update();
    });
    if (demo)
    {
        m_snap = demo->snap;
        m_lights = demo->lights;
        m_dim = demo->dim;
        m_have = true;
        m_volume = demo->volume;
        m_muted = demo->muted;
        m_devs = {{QStringLiteral("d1"), demo->device, true}};
        m_hasBattery = demo->hasBattery;
        m_battery = demo->battery;
        m_charging = demo->charging;
        m_saver = demo->saver;
        m_plugged = demo->plugged;
        m_leftMin = demo->leftMin;
        m_rate = demo->rate;
    }
    else
    {
        refreshLocal();
        m_lights = MonitorLight::get()->screens();
        m_dim = ScreenDim::get()->level();
        connect(ScreenDim::get(), &ScreenDim::changed, this, &QuickFlyout::syncDim);
        connect(MonitorLight::get(), &MonitorLight::changed, this, &QuickFlyout::syncLights);
    }
    build();
    m_section = Section::None;
    setSection(section);
    updateTiles();
    rebuildWifi();
    rebuildDevices();
    relayout();
}

void QuickFlyout::put(QWidget* w, const QRect& inner)
{
    w->setGeometry(inner.translated(innerOrigin()));
}

void QuickFlyout::build()
{
    m_tWifi = new FlyoutTile(this, FIcon::Wifi);
    m_tWifi->setTitle(QStringLiteral("Wi-Fi"));
    m_tWifi->setChevron(FIcon::ChevronDown, true);
    connect(m_tWifi, &FlyoutTile::clicked, this, [this] { toggleRadio(false); });
    connect(m_tWifi, &FlyoutTile::chevronClicked, this, [this] { setWifiOpen(!m_wifiOpen); });

    m_tBt = new FlyoutTile(this, FIcon::Bluetooth);
    m_tBt->setTitle(QStringLiteral("Bluetooth"));
    m_tBt->setChevron(FIcon::ChevronRight, true);
    connect(m_tBt, &FlyoutTile::clicked, this, [this] { toggleRadio(true); });
    connect(m_tBt, &FlyoutTile::chevronClicked, this, [this] { openSettings(QStringLiteral("ms-settings:bluetooth")); });

    m_tAir = new FlyoutTile(this, FIcon::Airplane);
    m_tAir->setTitle(TXT("Режим полёта"));
    connect(m_tAir, &FlyoutTile::clicked, this, &QuickFlyout::toggleAirplane);

    // Экономию заряда и «Не беспокоить» Windows без своего приложения-сервиса не переключает: плитки открывают нужные параметры
    m_tSaver = new FlyoutTile(this, FIcon::BatterySaver);
    m_tSaver->setTitle(TXT("Экономия заряда"));
    m_tSaver->setLink(true); // включить и выключить можно только в параметрах Windows
    connect(m_tSaver, &FlyoutTile::clicked, this, [this] { openSettings(QStringLiteral("ms-settings:batterysaver")); });

    m_tNotif = new FlyoutTile(this, FIcon::Bell);
    m_tNotif->setTitle(TXT("Уведомления"));
    m_tNotif->setSubtitle(TXT("Фокус и «не беспокоить»"));
    m_tNotif->setLink(true);
    connect(m_tNotif, &FlyoutTile::clicked, this, [this] { openSettings(QStringLiteral("ms-settings:notifications")); });

    m_lRefresh = new FlyoutLink(this, TXT("Обновить"), Qt::AlignRight);
    connect(m_lRefresh, &FlyoutLink::clicked, this, [this] {
        if (!m_live)
            return;
        SysControl::runAsync<int>(this, [] { SysControl::scanWifi(); return 0; }, [this](int) { QTimer::singleShot(1800, this, [this] { refreshNet(); }); });
        refreshNet();
    });

    m_sBright = new FlyoutSlider(this, true);
    m_sBright->setDraw([](QPainter& p, const QRectF& box, const QColor& c) { Glyphs::draw(p, Glyphs::Kind::Sun, box, c, Theme::PanelBg.color()); });
    m_sBright->setVisible(false);
    connect(m_sBright, &FlyoutSlider::valueChanged, this, [this](int v) {
        setLight(QString(), v);
    });
    m_lScreens = new FlyoutLink(this, QString());
    m_lScreens->setVisible(false);
    connect(m_lScreens, &FlyoutLink::clicked, this, [this] {
        m_lightsOpen = !m_lightsOpen;
        rebuildLights();
        relayout();
    });

    // Затемнение ниже нуля монитора; строка под ползунком объясняет его, а пока темно — выключает
    m_dimRow = m_dim > 0;
    m_sDim = new FlyoutSlider(this, true);
    m_sDim->setDraw([](QPainter& p, const QRectF& box, const QColor& c) { Glyphs::draw(p, Glyphs::Kind::Moon, box, c, Theme::PanelBg.color()); });
    m_sDim->setVisible(false);
    connect(m_sDim, &FlyoutSlider::valueChanged, this, [this](int v) {
        m_dim = v;
        if (m_live)
            ScreenDim::get()->set(v);
        syncDim();
    });
    m_lDim = new FlyoutLink(this, QString());
    m_lDim->setVisible(false);
    connect(m_lDim, &FlyoutLink::clicked, this, [this] {
        if (m_live)
            ScreenDim::get()->set(0);
    });
    syncDim();

    m_sVol = new FlyoutSlider(this);
    m_sVol->setDraw([this](QPainter& p, const QRectF& box, const QColor& c) {
        Glyphs::draw(p, m_muted || m_volume == 0 ? Glyphs::Kind::VolumeMute : Glyphs::Kind::Volume, box, c, Theme::PanelBg.color());
    });
    connect(m_sVol, &FlyoutSlider::valueChanged, this, [this](int v) {
        m_volume = v;
        if (!m_live)
            return;
        Audio::setVolume(v / 100.0f);
        if (m_muted && v > 0)
        {
            Audio::setMuted(false);
            m_muted = false;
            m_sVol->setMutedLook(false);
        }
        m_sVol->update();
    });
    connect(m_sVol, &FlyoutSlider::iconClicked, this, [this] {
        m_muted = !m_muted;
        if (m_live)
            Audio::setMuted(m_muted);
        m_sVol->setMutedLook(m_muted);
        m_sVol->update();
    });

    m_lDevice = new FlyoutLink(this, QString());
    connect(m_lDevice, &FlyoutLink::clicked, this, [this] {
        m_devicesOpen = !m_devicesOpen;
        rebuildDevices();
        relayout();
    });
    m_lMixer = new FlyoutLink(this, TXT("Микшер"), Qt::AlignRight);
    connect(m_lMixer, &FlyoutLink::clicked, this, [this] { setMixerOpen(true); });
    m_lCollapse = new FlyoutLink(this, TXT("Свернуть микшер"));
    connect(m_lCollapse, &FlyoutLink::clicked, this, [this] { setMixerOpen(false); });
    m_lCollapse->setVisible(false);

    // Одна ссылка вместо трёх: куда ведёт — зависит от раскрытого блока
    m_lAll = new FlyoutLink(this, TXT("Все параметры"), Qt::AlignRight);
    connect(m_lAll, &FlyoutLink::clicked, this, [this] {
        const char* uri = m_mixerOpen || m_section == Section::Sound ? "ms-settings:sound"
                          : m_section == Section::Light                ? "ms-settings:display"
                          : m_wifiOpen                                 ? "ms-settings:network"
                          : m_hasBattery                               ? "ms-settings:powersleep"
                                                                       : "ms-settings:network";
        openSettings(QString::fromLatin1(uri));
    });

    m_netTimer.setInterval(4000);
    connect(&m_netTimer, &QTimer::timeout, this, &QuickFlyout::refreshNet);
    m_localTimer.setInterval(1000);
    connect(&m_localTimer, &QTimer::timeout, this, &QuickFlyout::refreshLocal);
    if (m_live)
        Audio::watchVolume(this, [this](float v, bool muted) { // ролик клавиатуры: ползунок едет сразу, а не раз в секунду
            if (closing() || m_sVol->dragging())
                return;
            m_volume = qRound(v * 100);
            m_muted = muted;
            m_sVol->setMutedLook(m_muted);
            m_sVol->setValue(m_volume);
        });
}

void QuickFlyout::start()
{
    if (!m_live)
        return;
    refreshNet();
    MonitorLight::get()->refresh(); // один раз на открытие: монитор отвечает медленно, по таймеру его не дёргаем
    m_netTimer.start();
    m_localTimer.start();
    m_rate = m_meter.sample();
    QTimer::singleShot(400, this, &QuickFlyout::refreshLocal); // скорость — разница двух замеров: первую не ждём секунду
    QTimer::singleShot(600, this, [this] {
        if (!closing())
            m_hlAnim.start();
    });
}

void QuickFlyout::setSection(Section s)
{
    if (s == m_section)
        return;
    m_section = s;
    // Что раскрыто, решает кнопка, по которой нажали: сеть — список сетей, звук — микшер, батарея — только строка питания
    m_wifiOpen = s == Section::Net;
    if (s != Section::Sound && m_mixerOpen)
        setMixerOpen(false);
    else if (s == Section::Sound && !m_mixerOpen)
        setMixerOpen(true);
    m_hlAnim.stop();
    m_hlA = 1;
    if (isVisible())
    {
        rebuildWifi();
        relayout();
        refreshNet();
        m_hlAnim.start();
    }
    else
    {
        m_hlAnim.setCurrentTime(0);
    }
}

void QuickFlyout::openSettings(const QString& uri)
{
    if (m_live)
        WinShell::open(uri);
    closeAnimated();
}

void QuickFlyout::setWifiOpen(bool on)
{
    m_wifiOpen = on;
    rebuildWifi();
    relayout();
    if (on && m_live)
    {
        SysControl::runAsync<int>(this, [] { SysControl::scanWifi(); return 0; }, [](int) {});
        refreshNet();
    }
}

void QuickFlyout::setMixerOpen(bool on)
{
    m_mixerOpen = on;
    if (on && m_devicesOpen)
    {
        m_devicesOpen = false;
        rebuildDevices();
    }
    if (on && !m_mixer)
    {
        m_mixer = new MixerView(this);
        m_mixer->setFlyout(this);
        m_mixer->show();
        connect(m_mixer, &MixerView::sizeChanged, this, [this] { relayout(); });
        connect(m_mixer, &MixerView::closeRequested, this, &Flyout::closeAnimated);
    }
    else if (!on && m_mixer)
    {
        m_mixer->hide();
        m_mixer->deleteLater();
        m_mixer = nullptr;
    }
    relayout();
}

// ---------- данные ----------

void QuickFlyout::refreshLocal()
{
    if (!m_live)
        return;
    bool changed = false;
    if (m_section == Section::Net)
        if (const SysControl::NetRate r = m_meter.sample(); r != m_rate)
        {
            m_rate = r;
            update(m_rSpeed.translated(innerOrigin()));
        }
    const int vol = qRound(Audio::volume() * 100);
    const bool mute = Audio::muted();
    if ((!m_sVol || !m_sVol->dragging()) && (vol != m_volume || mute != m_muted))
    {
        m_volume = vol;
        m_muted = mute;
        changed = true;
    }
    QList<Dev> devs;
    for (const Audio::Device& d : Audio::outputs())
        devs.append({d.id, d.name, d.isDefault});
    const auto same = [](const QList<Dev>& a, const QList<Dev>& b) {
        if (a.size() != b.size())
            return false;
        for (int i = 0; i < a.size(); ++i)
            if (a[i].id != b[i].id || a[i].def != b[i].def || a[i].name != b[i].name)
                return false;
        return true;
    };
    if (!same(devs, m_devs))
    {
        m_devs = devs;
        changed = true;
    }
    SYSTEM_POWER_STATUS ps = {};
    if (GetSystemPowerStatus(&ps))
    {
        const BatteryState::Info b = BatteryState::read(ps.ACLineStatus, ps.BatteryFlag, ps.BatteryLifePercent, ps.BatteryLifeTime);
        const bool saver = (ps.SystemStatusFlag & 1) != 0;
        if (b.has != m_hasBattery || b.pct != m_battery || b.charging != m_charging || saver != m_saver || b.plugged != m_plugged || b.leftMin != m_leftMin)
        {
            m_hasBattery = b.has;
            m_battery = b.pct;
            m_charging = b.charging;
            m_plugged = b.plugged;
            m_leftMin = b.leftMin;
            m_saver = saver;
            changed = true;
        }
    }
    if (changed && m_tWifi)
    {
        updateTiles();
        rebuildDevices();
        relayout();
    }
}

void QuickFlyout::refreshNet()
{
    if (!m_live || closing())
        return;
    const bool nets = m_wifiOpen;
    SysControl::runAsync<SysControl::Snapshot>(this, [nets] { return SysControl::query(nets); }, [this](SysControl::Snapshot s) { applySnapshot(s); });
}

void QuickFlyout::applySnapshot(const SysControl::Snapshot& s)
{
    SysControl::Snapshot n = s;
    if (QDateTime::currentMSecsSinceEpoch() < m_holdUntil)
    {
        n.wifi = m_snap.wifi;      // только что переключили: Windows применяет не мгновенно, не откатываем показанное
        n.bt = m_snap.bt;
    }
    if (m_live && !m_sBright->dragging())
        MonitorLight::get()->noteBuiltin(n.brightness); // клавиши яркости ноутбука
    m_snap = n;
    m_have = true;
    updateTiles();
    rebuildWifi();
    relayout();
}

void QuickFlyout::setLight(const QString& key, int pct)
{
    if (m_live)
    {
        MonitorLight::get()->set(key, pct); // вернётся в syncLights
        return;
    }
    for (MonitorLight::Screen& l : m_lights)
        if (key.isEmpty() || l.key == key)
            l.pct = pct;
}

void QuickFlyout::syncLights()
{
    if (closing())
        return;
    const QList<MonitorLight::Screen> next = MonitorLight::get()->screens();
    const bool same = std::equal(next.cbegin(), next.cend(), m_lights.cbegin(), m_lights.cend(),
                                 [](const auto& a, const auto& b) { return a.key == b.key && a.name == b.name; });
    m_lights = next;
    if (!same)
    {
        rebuildLights();
        relayout();
        return;
    }
    if (!m_sBright->dragging())
        m_sBright->setValue(MonitorLight::average(m_lights));
    for (qsizetype i = 0; i < m_lightRows.size() && i < m_lights.size(); ++i)
        if (!m_lightRows[i].slider->dragging())
            m_lightRows[i].slider->setValue(m_lights[i].pct);
}

void QuickFlyout::syncDim()
{
    if (closing())
        return;
    if (m_live)
        m_dim = ScreenDim::get()->level();
    if (!m_sDim->dragging())
        m_sDim->setValue(m_dim);
    m_lDim->setEnabled(m_dim > 0);
    m_lDim->setText(m_dim == 0                                      ? TXT("Темнее, чем умеет монитор")
                    : !m_live || ScreenDim::get()->hasHotkey() ? TXT("Выключить затемнение") + QStringLiteral("  ·  Ctrl + Alt + Home")
                                                                    : TXT("Выключить затемнение"));
}

void QuickFlyout::rebuildLights()
{
    for (const LightRow& r : std::as_const(m_lightRows))
        for (QWidget* w : {static_cast<QWidget*>(r.name), static_cast<QWidget*>(r.slider)})
        {
            w->hide();
            w->deleteLater();
        }
    m_lightRows.clear();
    if (m_lights.size() < 2)
        m_lightsOpen = false;
    if (!m_lightsOpen)
        return;
    int n = 0;
    for (const MonitorLight::Screen& l : std::as_const(m_lights))
    {
        ++n;
        LightRow r;
        r.key = l.key;
        r.name = new FlyoutLink(this, l.key == QLatin1String(MonitorLight::Builtin) ? TXT("Экран ноутбука")
                                      : l.name.isEmpty()                            ? TXT("Экран %1").arg(n)
                                                                                    : l.name);
        r.name->setEnabled(false);
        r.slider = new FlyoutSlider(this, true);
        r.slider->setValue(l.pct);
        connect(r.slider, &FlyoutSlider::valueChanged, this, [this, key = l.key](int v) { setLight(key, v); });
        r.name->show();
        r.slider->show();
        m_lightRows.append(r);
    }
}

void QuickFlyout::toggleRadio(bool bluetooth)
{
    if (m_live && !m_have)
        return; // состояние ещё не пришло: переключать нечего
    SysControl::RadioInfo& r = bluetooth ? m_snap.bt : m_snap.wifi;
    if (m_have && !r.present)
    {
        openSettings(bluetooth ? QStringLiteral("ms-settings:bluetooth") : QStringLiteral("ms-settings:network-wifi"));
        return;
    }
    const bool want = !r.on;
    r.on = want;
    if (!bluetooth && !want)
        m_snap.nets.clear();
    m_holdUntil = QDateTime::currentMSecsSinceEpoch() + 2000;
    updateTiles();
    rebuildWifi();
    relayout();
    if (!m_live)
        return;
    SysControl::runAsync<bool>(this, [bluetooth, want] { return SysControl::setRadio(bluetooth, want); }, [this, bluetooth](bool ok) {
        if (!ok)
        {
            m_holdUntil = 0;
            openSettings(bluetooth ? QStringLiteral("ms-settings:bluetooth") : QStringLiteral("ms-settings:network-wifi"));
            return;
        }
        QTimer::singleShot(900, this, [this] { refreshNet(); });
    });
}

void QuickFlyout::toggleAirplane()
{
    if (m_live && !m_have)
        return;
    bool turnOn = false;
    const SysControl::RadioTargets t = SysControl::airplaneToggle(m_snap, &turnOn);
    const bool hadWifi = m_snap.wifi.present, hadBt = m_snap.bt.present;
    if (!hadWifi && !hadBt)
    {
        openSettings(QStringLiteral("ms-settings:network-airplanemode"));
        return;
    }
    if (hadWifi)
        m_snap.wifi.on = t.wifi;
    if (hadBt)
        m_snap.bt.on = t.bt;
    if (turnOn)
        m_snap.nets.clear();
    m_holdUntil = QDateTime::currentMSecsSinceEpoch() + 2500;
    updateTiles();
    rebuildWifi();
    relayout();
    if (!m_live)
        return;
    SysControl::runAsync<bool>(this, [t, hadWifi, hadBt] {
        bool ok = true;
        if (hadWifi)
            ok = SysControl::setRadio(false, t.wifi) && ok;
        if (hadBt)
            ok = SysControl::setRadio(true, t.bt) && ok;
        return ok;
    }, [this](bool ok) {
        if (!ok)
        {
            m_holdUntil = 0;
            openSettings(QStringLiteral("ms-settings:network-airplanemode"));
            return;
        }
        QTimer::singleShot(1000, this, [this] { refreshNet(); });
    });
}

// ---------- представление ----------

void QuickFlyout::updateTiles()
{
    const QString dots = QStringLiteral("…");
    const auto onOff = [](const SysControl::RadioInfo& r) {
        switch (SysControl::toggleState(r))
        {
        case SysControl::ToggleText::Unavailable: return TXT("Нет адаптера");
        case SysControl::ToggleText::On: return TXT("Вкл");
        default: return TXT("Выкл");
        }
    };
    m_tWifi->setOn(m_snap.wifi.present && m_snap.wifi.on);
    m_tWifi->setDim(m_have && !m_snap.wifi.present);
    if (!m_have)
        m_tWifi->setSubtitle(dots);
    else if (m_snap.wifi.present && m_snap.wifi.on)
        m_tWifi->setSubtitle(m_snap.netWifi && !m_snap.netName.isEmpty() ? m_snap.netName : TXT("Не подключено"));
    else
        m_tWifi->setSubtitle(onOff(m_snap.wifi));
    m_tWifi->setIcon(m_snap.wifi.present && !m_snap.wifi.on ? FIcon::WifiOff : FIcon::Wifi);
    m_tWifi->setChevron(m_wifiOpen ? FIcon::ChevronUp : FIcon::ChevronDown, true);

    m_tBt->setOn(m_snap.bt.present && m_snap.bt.on);
    m_tBt->setDim(m_have && !m_snap.bt.present);
    m_tBt->setSubtitle(m_have ? onOff(m_snap.bt) : dots);

    const bool air = SysControl::airplaneShown(m_snap);
    m_tAir->setOn(air);
    m_tAir->setDim(m_have && !m_snap.wifi.present && !m_snap.bt.present);
    m_tAir->setSubtitle(m_have ? (air ? TXT("Вкл") : TXT("Выкл")) : dots);

    m_tSaver->setSubtitle(m_saver ? TXT("Включена") : TXT("Параметры")); // без заливки и «Выкл»: это не переключатель
}

void QuickFlyout::rebuildWifi()
{
    // Список меняем только когда он правда изменился: иначе строки мигали бы при каждом опросе
    QString sig = QString::number(m_wifiOpen) + QString::number(m_snap.wifi.present) + QString::number(m_snap.wifi.on) + QString::number(m_have)
                  + QString::number(m_snap.netWired) + m_snap.netName;
    const QList<SysControl::WifiNet> nets = m_snap.wifi.on ? SysControl::orderNets(m_snap.nets, MaxNets) : QList<SysControl::WifiNet>();
    for (const SysControl::WifiNet& n : nets)
        sig += QStringLiteral("|%1/%2/%3/%4/%5").arg(n.ssid).arg(n.signal / 10).arg(n.connected).arg(n.known).arg(n.secure);
    if (sig == m_wifiSig)
        return;
    m_wifiSig = sig;
    for (FlyoutRow* r : std::as_const(m_wifiRows))
    {
        r->hide();
        r->deleteLater();
    }
    m_wifiRows.clear();
    if (m_wiredRow)
    {
        m_wiredRow->hide();
        m_wiredRow->deleteLater();
        m_wiredRow = nullptr;
    }
    m_wifiMsg.clear();
    if (!m_wifiOpen)
        return;
    if (m_snap.netWired && !m_snap.netName.isEmpty())
    {
        m_wiredRow = new FlyoutRow(this);
        m_wiredRow->setIcon(FIcon::Ethernet);
        m_wiredRow->setText(m_snap.netName, TXT("Проводная сеть") + (m_snap.internet ? QString() : QStringLiteral(" · ") + TXT("без доступа к интернету")));
        m_wiredRow->setAccent(true);
        connect(m_wiredRow, &FlyoutRow::clicked, this, [this] { openSettings(QStringLiteral("ms-settings:network")); });
        m_wiredRow->show();
    }
    if (!m_have)
        m_wifiMsg = TXT("Поиск сетей…");
    else if (!m_snap.wifi.present)
        m_wifiMsg = TXT("Адаптер Wi-Fi не найден");
    else if (!m_snap.wifi.on)
        m_wifiMsg = TXT("Wi-Fi выключен");
    else if (nets.isEmpty())
        m_wifiMsg = m_snap.nets.isEmpty() ? TXT("Поиск сетей…") : TXT("Сети не найдены");
    for (const SysControl::WifiNet& n : nets)
    {
        auto* row = new FlyoutRow(this);
        row->setIcon(FIcon::Wifi, SysControl::signalBars(n.signal));
        const QString state = n.connected ? TXT("Подключено") : (n.known ? TXT("Сохранена") : (n.secure ? TXT("Защищена") : TXT("Открытая сеть")));
        row->setText(n.ssid, state);
        row->setAccent(n.connected);
        if (n.secure && !n.known && !n.connected)
            row->setTrailing(FIcon::Lock, true);
        connect(row, &FlyoutRow::clicked, this, [this, n, row] {
            if (n.known && !n.connected && m_live)
            {
                row->setText(n.ssid, TXT("Подключение…"));
                SysControl::runAsync<bool>(this, [p = n.profile] { return SysControl::connectWifi(p); }, [this](bool ok) {
                    if (!ok)
                        openSettings(QStringLiteral("ms-settings:network-wifi"));
                    else
                        QTimer::singleShot(2500, this, [this] { refreshNet(); });
                });
                return;
            }
            // Подключённая — её свойства; неизвестная — пароль вводит сама Windows
            openSettings(QStringLiteral("ms-settings:network-wifi"));
        });
        row->show();
        m_wifiRows.append(row);
    }
}

void QuickFlyout::rebuildDevices()
{
    for (FlyoutRow* r : std::as_const(m_devRows))
    {
        r->hide();
        r->deleteLater();
    }
    m_devRows.clear();
    if (!m_devicesOpen)
        return;
    for (const Dev& d : std::as_const(m_devs))
    {
        auto* row = new FlyoutRow(this);
        row->setText(d.name);
        row->setAccent(d.def);
        row->setTrailing(FIcon::Check, d.def);
        const QString id = d.id;
        connect(row, &FlyoutRow::clicked, this, [this, id] {
            if (m_live)
                Audio::setDefault(id);
            m_devicesOpen = false;
            refreshLocal();
            rebuildDevices();
            relayout();
        });
        row->show();
        m_devRows.append(row);
    }
}

// Яркость: общий ползунок; экранов несколько — под ним ссылка, открывающая ползунок каждого. Возвращает низ блока
int QuickFlyout::layoutLights(int y)
{
    const bool light = !m_lights.isEmpty();
    m_sBright->setVisible(light);
    m_lScreens->setVisible(m_lights.size() > 1);
    m_rLight = QRect();
    if (light)
    {
        const int top = y;
        if (!m_sBright->dragging())
            m_sBright->setValue(MonitorLight::average(m_lights));
        put(m_sBright, QRect(0, y, W, SliderH));
        y += SliderH;
        if (m_lights.size() > 1)
        {
            m_lScreens->setText(m_lightsOpen ? TXT("Свернуть") : TXT("Каждый экран отдельно") + QStringLiteral("  ▾"));
            put(m_lScreens, QRect(TextX, y, W - TextX - Pad, 24));
            y += 24;
            for (const LightRow& r : std::as_const(m_lightRows))
            {
                put(r.name, QRect(TextX, y + 4, W - TextX - Pad, 24));
                put(r.slider, QRect(0, y + 24, W, SliderH));
                y += 24 + SliderH;
            }
        }
        m_rLight = QRect(0, top, W, y - top);
    }
    // В общей панели — только если темно или монитор сам яркость не меняет
    const bool dim = m_section == Section::Light || m_dimRow || !light;
    m_sDim->setVisible(dim);
    m_lDim->setVisible(dim);
    if (dim)
    {
        if (light)
            y += TileGap;
        put(m_sDim, QRect(0, y, W, SliderH));
        put(m_lDim, QRect(TextX, y + SliderH, W - TextX - Pad, 24));
        y += SliderH + 24;
    }
    return y;
}

void QuickFlyout::relayout()
{
    if (!m_tWifi)
        return;
    int y = 0;
    // Кнопка «Яркость» — только яркость: сеть, звук и плитки у неё ни к чему
    const bool only = m_section == Section::Light;
    for (QWidget* w : {static_cast<QWidget*>(m_tWifi), static_cast<QWidget*>(m_tBt), static_cast<QWidget*>(m_tAir), static_cast<QWidget*>(m_tNotif),
                       static_cast<QWidget*>(m_lAll)})
        w->setVisible(!only);
    m_rSpeed = QRect();
    if (only)
    {
        for (QWidget* w : {static_cast<QWidget*>(m_tSaver), static_cast<QWidget*>(m_lRefresh), static_cast<QWidget*>(m_sVol), static_cast<QWidget*>(m_lDevice),
                           static_cast<QWidget*>(m_lMixer), static_cast<QWidget*>(m_lCollapse), static_cast<QWidget*>(m_wiredRow)})
            if (w)
                w->hide();
        for (FlyoutRow* r : m_wifiRows + m_devRows)
            r->hide();
        m_rWifi = m_rVol = m_rBat = QRect();
        m_ySepWifi = m_ySepFoot = -1;
        y = layoutLights(m_lights.isEmpty() ? SliderH : 0);   // пусто — сверху место для «Монитор не отвечает»
        m_innerH = y;
        setInnerSize(QSize(W, y));
        update();
        return;
    }
    // Плитки: по две в ряд, последняя нечётная — на всю ширину
    QList<FlyoutTile*> tiles{m_tWifi, m_tBt, m_tAir};
    if (m_hasBattery)
        tiles.append(m_tSaver);
    tiles.append(m_tNotif);
    m_tSaver->setVisible(m_hasBattery);
    const int half = (W - TileGap) / 2;
    for (int i = 0; i < tiles.size(); ++i)
    {
        const int row = i / 2, col = i % 2;
        const bool full = i == tiles.size() - 1 && tiles.size() % 2 == 1;
        put(tiles[i], QRect(full ? 0 : col * (half + TileGap), y + row * (TileH + TileGap), full ? W : half, TileH));
        if (tiles[i] == m_tWifi)
            m_rWifiTile = QRect(0, y + row * (TileH + TileGap), half, TileH);
    }
    const int rows = (static_cast<int>(tiles.size()) + 1) / 2;
    y += rows * TileH + (rows - 1) * TileGap;

    // Список сетей Wi-Fi: секция без рамки — заголовок и строки
    const bool showWifi = m_wifiOpen;
    m_lRefresh->setVisible(showWifi && m_snap.wifi.on);
    for (FlyoutRow* r : std::as_const(m_wifiRows))
        r->setVisible(showWifi);
    if (m_wiredRow)
        m_wiredRow->setVisible(showWifi);
    m_rWifi = QRect();
    m_ySepWifi = -1;
    y += BlockGap;
    if (m_section == Section::Net)
    {
        m_rSpeed = QRect(0, y, W, 50);
        y += m_rSpeed.height() + BlockGap / 2;
    }
    if (showWifi)
    {
        const int top = y;
        int h = HeadH;
        if (m_wiredRow)
        {
            put(m_wiredRow, QRect(0, top + h, W, RowH));
            h += RowH;
        }
        if (m_wifiRows.isEmpty())
        {
            m_wifiMsgY = top + h;
            h += 44;
        }
        for (FlyoutRow* r : std::as_const(m_wifiRows))
        {
            put(r, QRect(0, top + h, W, RowH));
            h += RowH;
        }
        put(m_lRefresh, QRect(W - 84 - 12, top + (HeadH - 24) / 2, 84, 24));
        m_rWifi = QRect(0, top, W, h);
        y += h + BlockGap / 2;
        m_ySepWifi = y;
        y += BlockGap / 2;
    }

    const bool light = !m_lights.isEmpty();
    y = layoutLights(y);

    // Громкость: ползунок с устройством или микшер целиком
    if (m_mixerOpen && light)
        y += TileGap;   // подложка раскрытого звука не касается яркости
    const int volTop = y;
    m_sVol->setValue(m_volume);
    m_sVol->setMutedLook(m_muted);
    m_sVol->setVisible(!m_mixerOpen);
    m_lDevice->setVisible(!m_mixerOpen);
    m_lMixer->setVisible(!m_mixerOpen);
    m_lCollapse->setVisible(m_mixerOpen);
    if (m_mixerOpen && m_mixer)
    {
        const QScreen* scr = QGuiApplication::screenAt(pos() + QPoint(width() / 2, height() / 2));
        const int avail = scr ? scr->availableGeometry().height() : 900;
        const int maxH = std::clamp(avail - y - 210 - (m_hasBattery ? 40 : 0), 150, 380);
        m_mixer->setMaxHeight(maxH);
        m_mixer->move(innerOrigin() + QPoint(0, y));
        m_mixer->show();
        y += m_mixer->height();
        put(m_lCollapse, QRect(Pad, y - 4, W - 2 * Pad, 24));
        y += 28;
    }
    else
    {
        put(m_sVol, QRect(0, y, W, SliderH));
        y += SliderH;
        QString name = m_devs.isEmpty() ? TXT("Нет устройства вывода") : m_devs.first().name;
        for (const Dev& d : std::as_const(m_devs))
            if (d.def)
                name = d.name;
        m_lDevice->setText(name + (m_devs.size() > 1 ? QStringLiteral("  ▾") : QString()));
        m_lDevice->setEnabled(m_devs.size() > 1);
        put(m_lDevice, QRect(TextX, y, W - TextX - Pad - 88, 24));
        put(m_lMixer, QRect(W - Pad - 76, y, 76, 24));
        y += 24;
        for (FlyoutRow* r : std::as_const(m_devRows))
        {
            put(r, QRect(0, y, W, RowH - 4));
            r->setVisible(true);
            y += RowH - 4;
        }
    }
    m_rVol = QRect(0, volTop, W, y - volTop);

    // Подвал: батарея слева, «Все параметры» справа, одна линия
    y += BlockGap / 2;
    m_ySepFoot = y;
    y += BlockGap / 2;
    m_rBat = QRect();
    const int footH = 28;
    if (m_hasBattery)
        m_rBat = QRect(0, y, W, footH);
    put(m_lAll, QRect(W - Pad - m_lAll->idealWidth(), y + (footH - 24) / 2, m_lAll->idealWidth(), 24));
    y += footH;

    m_innerH = y;
    setInnerSize(QSize(W, y));
    update();
}

void QuickFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.translate(innerOrigin());
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const qreal rad = itemRadius();

    // Раскрытый звук отделён подложкой, а не рамкой
    if (m_mixerOpen)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, 0.055));
        p.drawRoundedRect(QRectF(m_rVol), rad, rad);
    }

    // Секция сетей без рамки: заголовок 12 px, строки — прямо на фоне острова
    const QColor hair = withAlpha(text, 0.08);
    if (!m_rWifi.isNull())
    {
        p.setFont(textFont(12, true));
        p.setPen(sub);
        p.drawText(QRect(m_rWifi.left() + 12, m_rWifi.top(), 200, HeadH), Qt::AlignLeft | Qt::AlignVCenter, TXT("Сети Wi-Fi"));
        if (!m_wifiMsg.isEmpty())
        {
            p.setFont(textFont(12));
            p.setPen(sub);
            p.drawText(QRect(m_rWifi.left() + 10, m_wifiMsgY, m_rWifi.width() - 20, 44), Qt::AlignCenter, m_wifiMsg);
        }
    }
    if (m_ySepFoot >= 0)
        p.fillRect(QRectF(0, m_ySepFoot - 0.5, W, 1), hair);
    if (m_section == Section::Light && m_lights.isEmpty())
    {
        p.setFont(textFont(12));
        p.setPen(sub);
        p.drawText(QRect(Pad, 0, W - 2 * Pad, SliderH), Qt::AlignCenter | Qt::TextWordWrap, TXT("Монитор не отвечает на команды яркости"));
    }
    if (!m_rSpeed.isNull()) // скорость прямо сейчас: слева приём, справа отдача, ниже — чем подключены
    {
        const QFont big = numFont(18, true), small = textFont(12);
        const auto one = [&](int x, bool up, double v) {
            const QPointF c(x + 6, m_rSpeed.top() + 14);
            const int d = up ? -1 : 1;
            p.setPen(QPen(sub, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(c - QPointF(0, 6), c + QPointF(0, 6));
            p.drawPolyline(QPolygonF{c + QPointF(-4, 2 * d), c + QPointF(0, 6 * d), c + QPointF(4, 2 * d)});
            const QString t = SysControl::megabits(v);
            p.setFont(big);
            p.setPen(text);
            p.drawText(QRect(x + 20, m_rSpeed.top(), 90, 28), Qt::AlignLeft | Qt::AlignVCenter, t);
            const int w = QFontMetrics(big).horizontalAdvance(t);
            p.setFont(small);
            p.setPen(sub);
            p.drawText(QRect(x + 26 + w, m_rSpeed.top() + 2, 70, 28), Qt::AlignLeft | Qt::AlignVCenter, TXT("Мбит/с"));
        };
        one(12, false, m_rate.down);
        one(W / 2 + 12, true, m_rate.up);
        QString how = m_rate.kind == 1 ? QStringLiteral("Wi-Fi") : m_rate.kind == 2 ? TXT("Кабель") : TXT("Скорость сейчас");
        if (m_rate.link > 0)
            how += QStringLiteral(" · ") + (m_rate.link >= 1000000000 ? TXT("линия до %1 Гбит/с").arg(Lang::locale().toString(m_rate.link / 1e9, 'g', 3))
                                                                     : TXT("линия до %1 Мбит/с").arg(m_rate.link / 1000000));
        p.setPen(sub);
        p.drawText(QRect(12, m_rSpeed.top() + 28, W - 24, 20), Qt::AlignLeft | Qt::AlignVCenter, how);
    }
    if (m_ySepWifi >= 0)
        p.fillRect(QRectF(0, m_ySepWifi - 0.5, W, 1), hair);

    // Батарея
    if (!m_rBat.isNull())
    {
        // Одна строка: процент ярко, состояние тише
        const QString pct = QString::number(m_battery) + QStringLiteral("%");
        const QFont pf = numFont(13, true), sf = textFont(12);
        p.setFont(pf);
        p.setPen(text);
        p.drawText(m_rBat.adjusted(Pad, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, pct);
        const QString st = QStringLiteral("·  ") + BatteryState::line({true, m_battery, m_charging, m_plugged, m_leftMin}, m_saver);
        const int sx = Pad + QFontMetrics(pf).horizontalAdvance(pct) + 6;
        const int sw = W - Pad - m_lAll->width() - 12 - sx;
        p.setFont(sf);
        p.setPen(sub);
        p.drawText(QRect(sx, m_rBat.top(), sw, m_rBat.height()), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(sf).elidedText(st, Qt::ElideRight, sw));
    }

    // Подсветка секции, по которой нажали: тонкая нейтральная рамка, затухает
    if (m_hlA > 0.01 && m_section != Section::None && m_section != Section::Light && !(m_section == Section::Sound && m_mixerOpen))
    {
        QRect hl;
        if (m_section == Section::Net)
            hl = !m_rWifi.isNull() ? m_rWifi : m_rWifiTile;
        else if (m_section == Section::Sound)
            hl = m_rVol;
        else
            hl = m_rBat;
        if (!hl.isNull())
        {
            p.setPen(QPen(withAlpha(text, 0.22 * m_hlA), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(hl).adjusted(0, -2, 0, 2), rad, rad);
        }
    }
}
