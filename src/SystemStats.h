#pragma once
#include <QString>

// Тихий монитор системы для нижней строки меню: загрузка ЦП и видеокарты, занятая память, свободное место на диске C,
// а если попросили — занятая видеопамять.
// Замеры раз в секунду, только пока меню на экране.
#include <atomic>
#include <thread>

class SystemStats
{
public:
    // «pid_1_luid_…_eng_0_engtype_3D» → часть про сам движок видеокарты: по ней складываются доли программ
    static const wchar_t* gpuEngine(const wchar_t* instance);
    SystemStats();
    ~SystemStats();
    void sample();            // снять новые значения (между двумя вызовами должно пройти время)
    // «ЦП 12% · ОЗУ 18,2 / 31,9 ГБ · ГП 34% · ВП 8,1 / 16 ГБ · C: 210 ГБ свободно». metrics — что показать: биты 1 ЦП, 2 ОЗУ, 4 ГП,
    // 8 диск, 16 видеопамять
    QString line(int metrics = 15) const;
    // Видеопамять считаем, только пока её показывают (до sample())
    void setWantVram(bool on) { m_wantVram = on; }
    double vramUsed() const { return m_vramUsed; }   // ГБ, -1 — нет данных
    double vramTotal() const { return m_vramTotal; } // ГБ
    // Отдельные числа (-1 / 0 — пока нет данных); для виджета «Системный монитор»
    int cpu() const { return m_cpu; }
    int gpu() const { return m_gpu; }
    double ramUsed() const { return m_ramUsed; }     // ГБ
    double ramTotal() const { return m_ramTotal; }   // ГБ
    double diskFree() const { return m_diskFree; }   // ГБ
    double diskTotal() const { return m_diskTotal; } // ГБ
    double netDown() const { return m_netDown; }     // байт/с, -1 — нет данных
    double netUp() const { return m_netUp; }
    // Демо-режим для снимков: постоянные выдуманные значения вместо настоящих
    void setFake(int cpu, double ramUsed, double ramTotal, int gpu, double diskFree, double netDown = -1, double netUp = -1);
    void setFakeVram(double used, double total) { m_vramUsed = used; m_vramTotal = total; }

private:
    void initGpu();
    void sampleNet();
    void sampleVram();
    unsigned long long m_idle = 0, m_total = 0;
    int m_cpu = -1, m_gpu = -1;
    double m_ramUsed = 0, m_ramTotal = 0, m_diskFree = -1, m_diskTotal = 0;
    double m_netDown = -1, m_netUp = -1;
    unsigned long long m_netIn = 0, m_netOut = 0;
    long long m_netTick = 0;   // мс на момент прошлого замера сети
    void* m_query = nullptr;  // PDH (счётчики Windows) для видеокарты
    void* m_gpuCounter = nullptr;
    std::thread m_init;              // подключение счётчика занимает ~130 мс — делаем его в фоне
    std::atomic<bool> m_gpuReady{false};
    bool m_fake = false;
    bool m_wantVram = false;
    double m_vramUsed = -1, m_vramTotal = 0;
    void* m_vramCounter = nullptr;
    wchar_t m_vramAdapter[48] = {};   // «luid_0x…_0x…» видеокарты с самой большой памятью
};
