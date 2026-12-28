#pragma once
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <algorithm>

// Яркость мониторов: внешние — по DDC/CI (команда монитору по видеокабелю, VCP 0x10), экран ноутбука — через Windows (SysControl).
// Обмен медленный (≈60 мс на чтение), поэтому всё идёт в фоновом потоке. Сами по таймеру монитор не опрашиваем: читаем, когда
// открыли панель, навели на значок или сменились экраны — так не мешаем другим программам яркости (Twinkle Tray и т. п.).
class MonitorLight : public QObject
{
    Q_OBJECT
public:
    struct Screen
    {
        QString key;            // постоянный путь монитора в Windows; у экрана ноутбука — Builtin
        QString name;           // «LG ULTRAWIDE»; пусто — Windows имени не знает
        int pct = -1;           // 0…100; -1 — подключён, но не ответил
        bool operator==(const Screen&) const = default;
    };
    static constexpr char Builtin[] = "builtin";

    static MonitorLight* get();
    const QList<Screen>& screens() const { return m_screens; }   // только те, чью яркость можно менять
    int level() const { return average(m_screens); }             // общий уровень; -1 — менять нечего или ещё не прочитали
    void refresh(int maxAgeMs = 0);                              // перечитать, если прочитанное старше maxAgeMs
    void set(const QString& key, int pct);                       // пустой key — все экраны сразу
    void shift(int add);                                         // все экраны на add %, разница между ними остаётся
    void noteBuiltin(int pct);                                   // яркость ноутбука пришла другим путём (клавиши)

    // Чистые функции (проверяются в --selftest-taskbar)
    static int toPct(quint32 raw, quint32 max) { return max == 0 ? -1 : static_cast<int>((std::min(raw, max) * 100ull + max / 2) / max); }
    static quint32 toRaw(int pct, quint32 max) { return static_cast<quint32>((std::clamp(pct, 0, 100) * static_cast<quint64>(max) + 50) / 100); }
    static int average(const QList<Screen>& s);
    // Новое чтение поверх прежнего: промолчавший, но подключённый монитор остаётся с прежним значением, никогда не отвечавший — не показывается
    static QList<Screen> merge(const QList<Screen>& old, const QList<Screen>& fresh);

signals:
    void changed();

private:
    MonitorLight() = default;
    void pump();
    QList<Screen> m_screens;
    QMap<QString, int> m_pending;   // что ещё не отправлено; новое значение заменяет старое
    bool m_writing = false, m_reading = false, m_again = false, m_failed = false;
    quint64 m_edits = 0;            // чтение, начатое до правки, устарело
    qint64 m_readAt = -1;
};
