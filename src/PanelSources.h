#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtMath>

// Источники данных новых элементов панели: виртуальные рабочие столы, кто слушает микрофон и камеру, температура из кэша погоды.
// Только документированное и чтение реестра; разбор вынесен в чистые функции — они проверяются в --selftest-taskbar.

namespace Desktops
{
    constexpr int MaxShown = 10; // больше ячеек остров не рисует
    struct Info
    {
        int count = 1;      // Windows не пишет список, пока стол один
        int current = 0;
        QList<bool> busy;   // на столе есть окна
        bool operator==(const Info& o) const { return count == o.count && current == o.current && busy == o.busy; }
    };
    QList<QByteArray> parseIds(const QByteArray& raw);                       // VirtualDesktopIDs — GUID подряд по 16 байт
    Info make(const QByteArray& ids, const QByteArray& current);             // без окон
    int hops(int from, int to, int count);                                   // сколько раз жать стрелку: > 0 — вправо, < 0 — влево, 0 — некуда
    int wheelTarget(int current, int count, int steps);                      // колесо: вверх — предыдущий стол, по кругу не ходит
    Info read();                                                             // блокирующее: реестр и IVirtualDesktopManager — звать из фонового потока
    void press(int hops);                                                    // Ctrl+Win+стрелка hops раз
    void createNew();                                                        // Ctrl+Win+D
}

namespace Privacy
{
    struct Use
    {
        QStringList mic, cam; // пути exe тех, кто сейчас слушает / смотрит
        bool any() const { return !mic.isEmpty() || !cam.isEmpty(); }
        bool operator==(const Use& o) const { return mic == o.mic && cam == o.cam; }
    };
    QString pathOfKey(const QString& key);                                   // «C:#Dir#App.exe» → «C:\Dir\App.exe»
    // Запись «сейчас использует»: конец не записан, а процесс запущен раньше начала. Программа упала или обновилась — запись остаётся
    // открытой навсегда, поэтому одной отметки LastUsedTimeStop == 0 мало. procStart = 0 — такого процесса нет
    bool active(quint64 start, quint64 stop, quint64 procStart);
    Use read();                                                              // блокирующее: реестр и список процессов
}

namespace WeatherCache
{
    constexpr qint64 FreshSecs = 3 * 3600;
    // «−4°» из файла виджета погоды; пусто — виджет не настроен, данных нет или они старше FreshSecs
    QString temperature(const QJsonObject& file, qint64 nowSecs);
    QString read();
}

// Меню «Пуск» и панель — разные процессы. Панель пишет, где стоит «Пуск», свойством своего окна (доля ширины экрана в миллионных + 1)
namespace TaskbarAxis
{
    inline constexpr wchar_t PropName[] = L"StartMenu.StartAxis";
    constexpr int Unit = 1000000;
    inline int encode(qreal centerX, qreal width) { return width > 0 ? qBound(0, qRound(centerX / width * Unit), Unit) + 1 : 0; }
    // Левый край меню шириной w в области [left, left + areaW): на оси «Пуска», не ближе margin к краям; prop <= 0 — по центру области
    inline int menuLeft(int left, int areaW, int w, int prop, int margin)
    {
        const int center = left + areaW / 2 - w / 2;
        if (prop <= 0)
            return center;
        const int x = left + qRound(static_cast<qreal>(prop - 1) / Unit * areaW) - w / 2;
        return qBound(left + margin, x, qMax(left + margin, left + areaW - w - margin));
    }
}
