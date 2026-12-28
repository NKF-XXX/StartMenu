#pragma once
#include <QColor>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// День из OpenDayTrace: только чтение %LOCALAPPDATA%\OpenDayTrace\days\ГГГГ-ММ-ДД.json. Сама программа для этого не нужна запущенной.
namespace DayStats
{
    struct App
    {
        QString name, path;
        int sec = 0;
        QString key;              // под этим ключом OpenDayTrace хранит цвет программы
    };
    struct Seg                    // отрезок за компьютером; секунды от начала суток
    {
        int start = 0, end = 0;
        int app = -1;             // индекс в Day::apps; -1 — без программы
    };
    struct Day
    {
        bool ok = false;          // файл прочитан
        QDateTime begin;          // начало суток (у OpenDayTrace — 04:00)
        QList<App> apps;          // по убыванию времени
        QList<Seg> segs;          // по порядку, без времени «отошёл»
        int total = 0;            // секунд за компьютером
        int last = 0;             // до какой секунды есть запись (вместе с «отошёл»)
    };

    QString daysDir();                                   // STARTMENU_DAYS_DIR подменяет папку
    bool installed(const QString& dir = daysDir());      // папка с днями есть
    // Где стоит сама программа: автозапуск, запись об установке, обычные папки установки, запущенный процесс; пусто — не нашли
    QString appPath();
    // Путь к программе из строки запуска («"X:\…\OpenDayTrace.exe" --autostart»); пусто — это не она или не локальный диск
    QString appFromCommand(const QString& command);
    Day parse(const QByteArray& json);
    Day current(const QDateTime& now, const QString& dir = daysDir());   // сутки, в которые попадает now
    int previousTotal(const QDateTime& now, const QString& dir = daysDir()); // секунд за прошлые сутки; -1 — записи нет
    // Кто занимал каждый из n равных кусочков от from до to: место программы в списке, -1 — прочее, -2 — пусто
    QList<int> strip(const Day& d, int from, int to, int n);
    // Цвета программ, которые OpenDayTrace посчитал по их значкам (appcolors.json рядом с папкой дней): ключ → оттенок, а не готовый цвет
    struct Tint { double l = -1, c = 0, h = 0; bool gray = false; };
    QHash<QString, Tint> tints(const QByteArray& json);
    QHash<QString, Tint> loadTints(const QString& dir = daysDir());
    QColor tintColor(const Tint& t, bool light);         // та же формула, что в OpenDayTrace (OKLCH); серые видны на любой теме
    QString duration(int sec);                           // «5 ч 24 мин», «26 мин»
    Day demo();
    QStringList selfTest();
}
