#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

class QObject;

// Громкость и устройство вывода звука (то же, что в значке динамика Windows).
namespace Audio
{
    struct Device
    {
        QString id, name;
        bool isDefault = false;
        int form = -1;                // EndpointFormFactor Windows; -1 — неизвестен
        QString container;            // контейнер Windows: общий у всех частей одного прибора
        int testPct = 50;             // громкость выдуманного устройства в самопроверках
        bool bluetooth = false;
    };
    enum class Kind { Speaker, Headphones, Screen };
    Kind kindOf(const Device& d);     // по имени (Bluetooth-наушники часто называют себя колонками), потом по типу из Windows
    // «Наушники (realme Buds)» → «realme Buds», «Динамики (Realtek(R) Audio)» → «Динамики», «LG TV (NVIDIA High Definition Audio)» → «LG TV»
    QString shortName(const QString& name);
    QStringList shortNames(const QList<Device>& devs); // одинаковые короткие имена остаются полными

    QList<Device> outputs();          // включённые устройства вывода
    QList<Device> inputs();           // включённые микрофоны
    // Устройство подключили, отключили или сменили по умолчанию: f вызывается в потоке окна (пачка событий — один раз)
    void watchDevices(QObject* ctx, const std::function<void()>& f);
    // Громкость или «без звука» у вывода по умолчанию изменил кто угодно (клавиатура, другая программа, мы сами): сразу, без опроса.
    // f вызывается в потоке окна; пока окно занято, приходит только последнее значение
    void watchVolume(QObject* ctx, const std::function<void(float volume, bool muted)>& f);
    int batteryPercent(const QString& container); // заряд Bluetooth-прибора, -1 — не сообщает; блокирующее
    // Последний известный заряд прибора вывода: пишет панель из своего фонового опроса, читать можно из любого потока
    struct Charge { int pct = -1; qint64 at = 0; };      // at — когда узнали, мс с 1970 года; pct -1 — неизвестен
    void rememberCharge(const QString& deviceId, int pct); // pct < 0 — забыть
    Charge lastCharge(const QString& deviceId);
    bool setDefault(const QString& id); // сделать устройством по умолчанию (для всех ролей)
    float volume();                   // 0…1, у устройства по умолчанию
    void setVolume(float v);
    bool muted();
    void setMuted(bool on);
    struct DeviceLevel { int pct = -1; bool muted = false; }; // -1 — устройства нет
    DeviceLevel deviceLevel(const QString& id);
    void setDeviceVolume(const QString& id, int pct); // громкость любого устройства, не только по умолчанию; больше нуля — включает звук
    bool silent(const QString& id);   // устройство заглушено или его громкость 0: программа играет, но не слышно
    void wake(const QString& id);     // включить звук заглушённого устройства; нулевую громкость поднять до 40 %

    // Микшер: приложения с звуковой сессией на устройстве вывода по умолчанию.
    // Сессии одного exe (например, несколько процессов Chrome) склеены в одну строку.
    struct AppSession
    {
        QString exe;      // полный путь к exe — по нему же задаём громкость; у системных звуков — systemSoundsKey()
        QString name;
        float volume = 1;
        bool muted = false;
        bool active = true;   // играет прямо сейчас (иначе сессия открыта, но молчит)
        QString device;       // программу увели на своё устройство вывода; пусто — играет, где вся Windows
        QString deviceName;   // короткое имя этого устройства
        QList<quint32> pids;  // процессы этой строки
    };
    QString systemSoundsKey();            // «system-sounds» — ключ строки «Системные звуки» (в exe и в списке скрытых)
    QString appKey(const QString& exe);   // ключ для списка скрытых: имя exe в нижнем регистре или systemSoundsKey()
    // Играющие приложения + «Системные звуки» (есть всегда); includeIdle — ещё и открытые, но молчащие
    QList<AppSession> appSessions(bool includeIdle = false);
    // Только для снимков (--render-widgets): подменяет списки устройств и приложений выдуманными
    void setTestData(const QList<Device>& devices, const QList<AppSession>& apps, const QList<Device>& mics = {});
    void clearTestData();
    bool isTestData();
    void setAppVolume(const QString& exe, float v);
    void setAppMuted(const QString& exe, bool on);
    bool setAppOutput(const AppSession& app, const QString& device); // своё устройство программе; пусто — вернуть «как в Windows»

    struct AppRoute { QString device; bool active = false; };
    QList<AppRoute> routesOf(quint32 pid); // на каких устройствах у процесса есть звук (служебная проверка)

    // Микрофон: устройство записи по умолчанию (eCapture/eConsole)
    QString micName();                // пусто — микрофона нет
    QString programName(const QString& exe); // понятное имя программы по пути exe (как в микшере)
    float micVolume();                // 0…1
    void setMicVolume(float v);
    bool micMuted();
    void setMicMuted(bool on);
    float micPeak();                  // текущий пик уровня 0…1
    void micMeterStart();             // открыть поток записи, чтобы уровень был живым (пока виден виджет)
    void micMeterStop();
    QList<AppSession> micSessions();  // приложения, которые сейчас пишут с микрофона

    // Уровень того, что звучит сейчас (подсветка плеера в ритм): максимум пиков всех включённых устройств вывода
    // и играющих сессий. Устройство по умолчанию одно ненадёжно: плеер может играть на другое, а счётчик старого
    // устройства после переключения молча отдаёт 0. Список счётчиков пересобирается раз в 2 с. Только поток GUI
    class PlaybackMeter
    {
    public:
        ~PlaybackMeter();
        float peak();          // 0…1; -1 — устройств вывода нет
        void reset();          // отпустить счётчики (подсветка выключена)
    private:
        QList<void*> m_meters; // IAudioMeterInformation*
        qint64 m_builtAt = 0;
    };
    // Автоусиление подсветки в ритм: пик делится на недавний максимум (он спадает за ~4 с), поэтому тихая музыка
    // и низкая громкость дают тот же размах вспышек, что и громкая. Чистая логика — проверяется в --selftest-taskbar
    struct BeatGain
    {
        qreal ref = 0;     // недавний максимум пика
        qint64 last = -1;  // время прошлого шага, мс
        qreal feed(qreal peak, qint64 nowMs)
        {
            const qreal dt = last < 0 ? 0 : std::max<qreal>(0, qreal(nowMs - last));
            last = nowMs;
            ref = std::max({peak, ref * std::exp(-dt / 4000.0), qreal(0.02)}); // ниже 0.02 — тишина, не усиливаем
            return std::clamp<qreal>(peak / ref, 0, 1);
        }
    };
    // Служебное --audio-level: totalMs мс печатает устройства по умолчанию, пики устройств и сессий
    void dumpLevels(FILE* out, int totalMs = 5000, int stepMs = 250);
}
