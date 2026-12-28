#pragma once
#include <QCoreApplication>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>
#include <functional>
#include <utility>

// Системные переключатели для быстрой панели: Wi-Fi и Bluetooth (радиомодули Windows), сети Wi-Fi, яркость, имя сети.
// Всё блокирующее: звать из фонового потока (runAsync). Прав администратора не нужно; чего нельзя без внедрения — здесь нет.
namespace SysControl
{
    struct RadioInfo
    {
        bool present = false;   // такой радиомодуль есть
        bool on = false;
    };

    struct WifiNet
    {
        QString ssid;
        QString profile;        // имя сохранённого профиля; пусто — сеть неизвестна
        int signal = 0;         // 0…100
        bool secure = false;
        bool known = false;     // профиль есть: подключаемся без пароля
        bool connected = false;
    };

    struct Snapshot
    {
        RadioInfo wifi, bt;
        bool radiosKnown = false;   // Radios API ответил
        QString netName;            // имя активной сети («MyWiFi», «Ethernet»); пусто — нет
        bool netWifi = false, netWired = false, internet = false;
        QList<WifiNet> nets;        // доступные сети Wi-Fi (только если просили withNets)
        int brightness = -1;        // 0…100; -1 — регулировать нечем (нет встроенной подсветки)
    };

    Snapshot netInfo();                     // только имя и тип активной сети (быстро, для подсказки кнопки)
    Snapshot query(bool withNets);          // всё сразу; withNets — ещё и список сетей Wi-Fi
    bool setRadio(bool bluetooth, bool on); // включить/выключить Wi-Fi или Bluetooth; false — не вышло
    bool connectWifi(const QString& profile);
    void disconnectWifi();
    void scanWifi();                        // попросить адаптер обновить список (результат — при следующем query)
    int builtinBrightness();                // яркость экрана ноутбука 0…100; -1 — его нет
    bool setBrightness(int pct);            // false — нет подсветки или не вышло
    bool batterySaver();                    // экономия заряда включена прямо сейчас (из GetSystemPowerStatus)

    // Чистые функции (проверяются в --selftest-taskbar)
    // «Режим полёта» считаем включённым, когда радиомодули есть и все выключены
    inline bool airplaneOn(const Snapshot& s)
    {
        const bool any = s.wifi.present || s.bt.present;
        return any && !(s.wifi.present && s.wifi.on) && !(s.bt.present && s.bt.on);
    }
    struct RadioTargets
    {
        bool wifi = false, bt = false;
    };
    // Куда перевести радиомодули при включении (turnOn) или выключении режима полёта; отсутствующие остаются как есть (false)
    inline RadioTargets airplaneTargets(bool turnOn, const Snapshot& s)
    {
        RadioTargets t;
        t.wifi = !turnOn && s.wifi.present;
        t.bt = !turnOn && s.bt.present;
        return t;
    }
    // «Режим полёта» нашей кнопкой: общая память процесса для быстрой панели и острова звука.
    // Показываем включённым, только если его включили мы (иначе выключенные вручную радиомодули выглядели бы как режим полёта)
    bool airplaneShown(const Snapshot& s);
    // Переключить: куда перевести радиомодули. Включение запоминает, что было включено, выключение возвращает это же
    RadioTargets airplaneToggle(const Snapshot& s, bool* turnOn);
    // Подпись под переключателем: «Вкл» / «Выкл» / «Нет» (адаптера нет)
    enum class ToggleText { Unavailable, Off, On };
    inline ToggleText toggleState(const RadioInfo& r) { return !r.present ? ToggleText::Unavailable : (r.on ? ToggleText::On : ToggleText::Off); }
    // Сети для списка: без повторов по имени (остаётся самая сильная), подключённая первой, затем сохранённые, затем по сигналу; не больше limit
    QList<WifiNet> orderNets(QList<WifiNet> nets, int limit);
    // Полосок сигнала 1…4 по качеству 0…100
    inline int signalBars(int quality) { return quality < 1 ? 0 : (quality <= 25 ? 1 : (quality <= 50 ? 2 : (quality <= 75 ? 3 : 4))); }

    // Скорость прямо сейчас у того соединения, через которое идёт интернет (Wi-Fi, кабель или VPN), — по счётчикам Windows, сам ничего не качает
    struct NetRate
    {
        double down = -1, up = -1;  // байт/с; -1 — ещё не измерено или сети нет
        qint64 link = 0;            // скорость самого соединения, бит/с; 0 — неизвестна
        int kind = 0;               // 1 — Wi-Fi, 2 — кабель, 0 — другое
        bool operator==(const NetRate&) const = default;
    };
    class NetMeter
    {
    public:
        NetRate sample();           // звать примерно раз в секунду
    private:
        quint64 m_luid = 0, m_in = 0, m_out = 0;
        qint64 m_at = 0;
        NetRate m_last;
    };
    QString megabits(double bytesPerSec);   // «12,4» — мегабиты в секунду; меньше нуля — прочерк

    // Выполнить work в фоновом потоке, а результат отдать done в потоке ctx (если ctx к тому времени не удалён)
    template <class R>
    void runAsync(QObject* ctx, std::function<R()> work, std::function<void(R)> done)
    {
        QPointer<QObject> guard(ctx);
        QThreadPool::globalInstance()->start([guard, work = std::move(work), done = std::move(done)]() mutable {
            R r = work();
            if (!guard)
                return;
            // Контекст — приложение (оно живёт всегда); жив ли получатель, проверяем уже в потоке окон
            QMetaObject::invokeMethod(QCoreApplication::instance(), [guard, done = std::move(done), r = std::move(r)]() mutable {
                if (guard)
                    done(std::move(r));
            }, Qt::QueuedConnection);
        });
    }
}
