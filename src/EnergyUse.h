#pragma once
#include <QDateTime>
#include <QMap>
#include <QString>
#include <QStringList>
#include <array>

// Электричество: сколько ватт берут процессор и видеокарта и сколько набежало за день.
// Процессор — счётчик Windows «Energy Meter», видеокарта — NVML (пока только NVIDIA). Чего нет, то -1.
// День лежит в widgets/energy.json. Счётчики железа копятся сами, поэтому писать могут и меню, и панель: каждый
// прибавляет разницу с прошлым показанием, под замком.
namespace Energy
{
    struct Reading
    {
        QDateTime now;
        double awake = 0;               // секунд работы без сна с включения
        double rawCpu = -1, rawGpu = -1; // накоплено железом, Вт·ч
        double cpuW = -1, gpuW = -1;     // сейчас, Вт
    };

    struct Past                              // прожитый день целиком
    {
        double cpu = 0, gpu = 0, onSec = 0;  // Вт·ч, Вт·ч, секунды работы
    };

    struct Day
    {
        QDate date;
        std::array<double, 24> cpu{}, gpu{}; // Вт·ч по часам
        double prev = -1;                    // итог вчера; -1 — вчера не считали
        int since = -1;                      // первый день: с какой секунды считаем; -1 — с полуночи
        double onSec = 0;                    // сколько компьютер работал
        bool hasCpu = false, hasGpu = false; // что на этом компьютере измеряется
        // последнее показание
        qint64 at = 0;
        double awake = 0, rawCpu = -1, rawGpu = -1;
        QMap<QDate, Past> done;              // закончившиеся дни, ещё не записанные в историю

        double total() const;
        bool any() const { return hasCpu || hasGpu; }
        double whole() const;                // прикидка на весь компьютер, Вт·ч; -1 — прикидывать не из чего
    };

    void advance(Day& d, const Reading& r);  // прибавить то, что набежало после прошлого показания

    Reading read();                          // свежие показания; первые мгновения (пока подключаемся) — -1
    bool ready();                            // подключение закончено (удачно или нет)
    void setRemote(bool on);                 // датчики — в отдельном процессе, пока показания спрашивают: библиотека NVIDIA (20 МБ) из памяти не уходит
    int feed();                              // сам этот процесс (--energy-feed): строка показаний раз в секунду, до закрытия трубы
    bool desktop();                          // нет батареи: прикидка годится только для настольного компьютера
    Day record(const Reading& r);            // записать не чаще раза в 50 с и вернуть день
    QMap<QDate, Past> history();             // все прожитые дни (widgets/energy-days.json), без сегодняшнего
    double wholeWatts(double cpuW, double gpuW); // прикидка на весь компьютер; -1 — не из чего

    QString watts(double w);                 // «45 Вт»
    QString amount(double wh);               // «85 Вт·ч», «1,16 кВт·ч»
    QString tip(const Reading& r, const Day& d); // подсказка островка и виджета
    Day demo();
    QStringList selfTest();
}
