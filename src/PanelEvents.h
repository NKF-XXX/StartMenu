#pragma once
#include "AudioControl.h"
#include "RenderWatch.h"
#include "WaitLogic.h"

#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QSet>
#include <QString>

// Временный остров («Снимок экрана», «Скопировано»), режим «Фокус» и остров активного окна: логика без окна, чтобы проверять в --selftest-taskbar.

namespace ClipEvent
{
    enum class Kind { None, Shot, Text, Image, Files, Other };
    // Что лежит в буфере: только наличие форматов, без содержимого
    struct Formats
    {
        bool excluded = false;   // владелец просил не следить (менеджеры паролей)
        bool text = false, html = false, image = false, files = false, any = false;
    };
    bool isShotTool(const QString& exe);                        // «Ножницы», PrintScreen (владельца нет), ShareX и т. п.
    Kind classify(const Formats& f, const QString& ownerExe);   // ownerExe — путь или имя; пусто — владельца нет
    // Разрешено ли читать при метке CanIncludeInClipboardHistory: present — метка есть, opened — её удалось прочитать
    bool allowed(bool present, bool opened, quint32 value);

    struct Snap
    {
        Kind kind = Kind::None;
        QByteArray png, bmp;     // только у снимка экрана: байты PNG или CF_DIB (BMP)
        QColor color;            // скопирован только «#RRGGBB»; любой другой текст не хранится
    };
    constexpr int ColorBytes = 64;                              // текст длиннее (32 знака UTF-16) из буфера не читается
    QColor colorOf(const QByteArray& utf16);                    // весь текст — «#RRGGBB» (пробелы по краям не в счёт), иначе invalid
    QString unrealColor(const QColor& c);                       // «(R=…,G=…,B=…,A=…)», линейные значения FLinearColor
    // Прочитать буфер: открывает его на миг и сразу закрывает. Не открылся или запись помечена — Kind::None
    Snap read(quintptr window, bool wantShot, bool wantCopy, bool wantColor);

    struct Decoded { QImage thumb; QByteArray png; };
    Decoded decode(const Snap& s, const QSize& thumb);          // блокирующее: звать из фонового потока

    QString shotDir();                                          // %LOCALAPPDATA%\StartMenu\shots
    QString keepDir();                                          // «Изображения\StartMenu»: сюда кладём снимок, который потащили в программу
    QString writeShot(const QByteArray& png, const QString& name, const QString& dir = shotDir()); // занятое имя — «… (2).png»; пусто — не вышло
    void cleanShots(int olderSec);                              // 0 — удалить все

    // Какие из записанных снимков — временные. Перетащенный и принятый файл не временный никогда: программы (After Effects) ссылаются на путь
    class ShotFiles
    {
    public:
        void addTemp(const QString& path) { m_temp.insert(path); }
        void keep(const QString& path) { m_temp.remove(path); }
        bool isTemp(const QString& path) const { return m_temp.contains(path); }
        void expire(const QString& path);                       // удалить, если до сих пор временный
        void clear();                                           // выход: удалить все временные
    private:
        QSet<QString> m_temp;
    };
}

// Подключение наушников: что появилось с прошлого раза
class HeadphoneWatch
{
public:
    static constexpr qint64 QuietMs = 10000;   // одно устройство не чаще
    // Первый вызов только запоминает. Пустой id — показывать нечего
    Audio::Device update(const QList<Audio::Device>& outputs, qint64 nowMs);
private:
    QSet<QString> m_present;
    QHash<QString, qint64> m_shown;
    bool m_primed = false;
};

// Наушники разряжаются: предупредить один раз за разряд, снова — только если заряд поднимался выше Rearm
class LowPhonesWatch
{
public:
    static constexpr int Low = 15, Rearm = 25;
    bool due(const QString& device, int pct)
    {
        if (pct > Rearm)
            m_told.remove(device);
        return pct >= 0 && pct <= Low && !m_told.contains(device);
    }
    void told(const QString& device) { m_told.insert(device); } // предупреждение действительно показали
private:
    QSet<QString> m_told;
};

namespace PanelOverlay
{
    struct Span { int l = 0, w = 0; };
    // Вставить временный остров шириной w справа от острова sys. dock неподвижен, острова той же стороны раздвигаются, края экрана — lo и hi.
    // sys < 0 — после дока (без дока — после самого правого). false — не помещается, out не меняется
    bool insert(const QList<Span>& in, int dock, int sys, int w, int lo, int hi, int gap, QList<int>& lefts, int& left);
}

// Батарея по SYSTEM_POWER_STATUS: чистый разбор, чтобы проверять в --selftest-taskbar
namespace BatteryState
{
    struct Info
    {
        bool has = false;
        int pct = 0;
        bool charging = false;   // только когда Windows говорит «заряжается»: в розетке заряд может и стоять
        bool plugged = false;    // питание от сети
        int leftMin = -1;        // сколько примерно осталось от батареи, кратно 5; -1 — неизвестно
    };
    Info read(quint8 acLine, quint8 flag, quint8 percent, quint32 lifeSec);
    Info now();
    QString timeText(int minutes);                  // «2 ч 40 мин»
    QString tipTail(const Info& b);                 // хвост подсказки значка: «заряжается», «от сети», «осталось примерно …»; пусто — добавить нечего
    QString line(const Info& b, bool saver);        // строка быстрых настроек после процентов
}

// Качество Wi-Fi 0…100 по RSSI: -100…-50 дБм, как wlanSignalQuality
inline int rssiQuality(long dbm) { return static_cast<int>(qBound(0L, 2 * (dbm + 100), 100L)); }

// «Убрать» у идущих островов: тот же файл со следующим опросом не возвращается
namespace PanelHide
{
    bool sameRender(const RenderWatch::Job& a, const RenderWatch::Job& b);
    // Убрать из опроса скрытые рендеры; true — какой-то из них ещё идёт (тогда усыплять компьютер нельзя)
    bool renders(RenderWatch::Snap& s, const QList<RenderWatch::Job>& hidden);
    void downloads(Downloads::Scan& s, const QSet<quint64>& hidden);
}

namespace FocusMode
{
    constexpr int PeekMs = 5000;
    int minutes(int v);                      // 25, 50 или 90; остальное — 50
    QString left(qint64 ms);                 // «31:07», «89:59»; округление вверх: сразу после старта «50:00»
    qreal part(qint64 ms, int minutes);      // сколько осталось, 0…1
}

// Панель, когда меню открыли поверх игры или фильма на весь экран
namespace GameBar
{
    constexpr int LostMs = 1200;             // меню забирает фокус, и Windows уже успевает сообщить, что полного экрана нет
    // sinceLost — сколько мс назад полный экран закончился; < 0 — его не было
    inline bool latch(bool fullscreen, qint64 sinceLost) { return fullscreen || (sinceLost >= 0 && sinceLost < LostMs); }
    // Держать ли панель под всеми окнами. bar: 0 — вместе с меню, 1 — не показывать
    inline bool below(bool fullscreen, bool menuOpen, bool latched, int bar) { return latched && bar == 1 ? true : fullscreen && !menuOpen; }
    inline bool keeps(const QString& widgetId) { return widgetId == QLatin1String("sound") || widgetId == QLatin1String("player") || widgetId == QLatin1String("clock"); }
}

namespace WinTitle
{
    struct Parts { QString doc, app; };
    // «Проект.aep — After Effects» → документ и программа; программа в начале заголовка тоже распознаётся
    Parts split(const QString& title, const QString& app);
}
