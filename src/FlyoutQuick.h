#pragma once
#include <QList>
#include <QTimer>

#include "Flyout.h"
#include "MonitorLight.h"
#include "SysControl.h"

class MixerView;

// «Быстрые настройки» (как Win+A): плитки Wi-Fi, Bluetooth, режим полёта, экономия заряда, уведомления; список сетей Wi-Fi;
// яркость; громкость с выбором устройства и микшером; батарея. Одна панель на кнопки «Интернет», «Звук» и «Батарея».
class QuickFlyout : public Flyout
{
    Q_OBJECT
public:
    enum class Section { None, Net, Sound, Battery, Light };

    // Выдуманные данные для снимков (--render-flyout): без опроса системы
    struct Demo
    {
        SysControl::Snapshot snap;
        QList<MonitorLight::Screen> lights;
        int volume = 42;
        bool muted = false;
        QString device;
        bool hasBattery = true;
        int battery = 76;
        bool charging = false;
        bool saver = false;
        bool plugged = false;
        int leftMin = -1;
        SysControl::NetRate rate;
        int dim = 0;
    };

    QuickFlyout(const TaskbarLook& look, Section section, const Demo* demo = nullptr);
    void setSection(Section s);        // раскрыть и подсветить секцию, к которой относится кнопка
    Section section() const { return m_section; }
    void start();                      // живая панель: опрос Wi-Fi/Bluetooth раз в 4 с и громкости раз в секунду
    int innerHeight() const { return m_innerH; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    void build();
    void relayout();
    int layoutLights(int y);
    void updateTiles();
    void rebuildWifi();
    void rebuildDevices();
    void refreshNet();
    void refreshLocal();
    void applySnapshot(const SysControl::Snapshot& s);
    void toggleRadio(bool bluetooth);
    void toggleAirplane();
    void setWifiOpen(bool on);
    void setMixerOpen(bool on);
    void syncLights();                 // пришла яркость экранов: значения на месте, при смене набора — раскладка заново
    void rebuildLights();
    void syncDim();
    void setLight(const QString& key, int pct);   // пустой key — все экраны
    void openSettings(const QString& uri);   // ms-settings: и закрыть панель
    void put(QWidget* w, const QRect& inner);

    bool m_live = true;
    Section m_section = Section::None;
    SysControl::Snapshot m_snap;
    bool m_have = false;
    qint64 m_holdUntil = 0;
    bool m_wifiOpen = false, m_mixerOpen = false, m_devicesOpen = false;
    int m_innerH = 0;

    // Звук и батарея (читаются в потоке окна: дёшево)
    int m_volume = 0;
    bool m_muted = false;
    struct Dev { QString id, name; bool def = false; };
    QList<Dev> m_devs;
    bool m_hasBattery = false, m_charging = false, m_saver = false, m_plugged = false;
    int m_leftMin = -1;
    int m_battery = 0;
    QList<MonitorLight::Screen> m_lights;
    int m_dim = 0;                                // сильное затемнение, 0…100
    bool m_dimRow = false;                        // ползунок затемнения виден (решаем при открытии)
    bool m_lightsOpen = false;                    // экраны по отдельности

    FlyoutTile *m_tWifi = nullptr, *m_tBt = nullptr, *m_tAir = nullptr, *m_tSaver = nullptr, *m_tNotif = nullptr;
    FlyoutSlider *m_sBright = nullptr, *m_sDim = nullptr, *m_sVol = nullptr;
    FlyoutLink *m_lDevice = nullptr, *m_lMixer = nullptr, *m_lCollapse = nullptr, *m_lRefresh = nullptr, *m_lScreens = nullptr, *m_lDim = nullptr;
    struct LightRow { QString key; FlyoutLink* name = nullptr; FlyoutSlider* slider = nullptr; };
    QList<LightRow> m_lightRows;
    FlyoutLink* m_lAll = nullptr;   // единая ссылка подвала «Все параметры»
    QList<FlyoutRow*> m_wifiRows, m_devRows;
    FlyoutRow* m_wiredRow = nullptr;
    MixerView* m_mixer = nullptr;
    QTimer m_netTimer, m_localTimer;

    // Прямоугольники секций (в координатах содержимого) — для фона и подсветки
    SysControl::NetMeter m_meter;
    SysControl::NetRate m_rate;
    QRect m_rSpeed;
    QRect m_rWifiTile, m_rWifi, m_rVol, m_rBat, m_rLight;
    int m_ySepWifi = -1, m_ySepFoot = 0;   // y линий-разделителей блоков
    int m_wifiMsgY = 0;
    QString m_wifiMsg, m_wifiSig;
    qreal m_hlA = 1;
    QVariantAnimation m_hlAnim;
};
