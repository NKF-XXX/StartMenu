#pragma once
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>

// Кто сейчас занимает процессор, память и видеокарту. Только чтение, без прав администратора.
// Работает, пока жив Sampler (то есть пока открыто окно «Монитор»).
namespace ProcStats
{
    enum class Metric { Cpu, Ram, Gpu };
    struct App
    {
        QString name;      // «After Effects», «Google Chrome»
        QString exe;       // полный путь или имя файла, если путь недоступен
        double cpu = 0;    // % всего процессора, 0…100
        double ram = 0;    // % всей оперативной памяти, 0…100
        double ramGb = 0;
        double gpu = 0;    // % видеокарты (самый занятый её движок), 0…100
    };
    struct Snap
    {
        QList<App> apps;   // процессы одной программы сложены вместе
        double ghz = -1;   // текущая частота; -1 — неизвестна
        bool ready = false;// процессор считается по разнице двух замеров: до второго — false
    };
    struct Top { QList<App> apps; double rest = 0; }; // rest — «Всё остальное», не меньше 0
    // Первые limit программ по метру, по убыванию; незаметные (меньше 0,05 %) не берём. total — загрузка всего метра, %
    Top top(const Snap& s, Metric m, double total, int limit = 3);
    double value(const App& a, Metric m);

    QString cpuName();     // «Ryzen 9 9950X», «Core i7-13700K»: без AMD/Intel, (R), (TM), «16-Core Processor», «CPU @ …»
    QString gpuName();     // видеокарта с самой большой своей памятью, как в SystemStats::sampleVram: «GeForce RTX 4080 SUPER» (без NVIDIA/AMD/Intel, (TM))
    QString shortCpu(QString raw);   // чистая функция для проверок
    QString shortGpu(QString raw);

    // Опрос в своём потоке раз в секунду (второй замер через 300 мс после первого). Окно не подтормаживает никогда.
    class Sampler : public QObject
    {
        Q_OBJECT
    public:
        explicit Sampler(QObject* parent = nullptr);
        ~Sampler() override;      // останавливает поток и ждёт его; не дольше ~100 мс сверх идущего замера
        void start();
        const Snap& snap() const; // звать из потока окна
    signals:
        void changed();           // приходит в поток окна
    private:
        struct Impl;
        std::unique_ptr<Impl> d;
    };

    QStringList selfTest();       // список провалов, пусто — всё хорошо
}
