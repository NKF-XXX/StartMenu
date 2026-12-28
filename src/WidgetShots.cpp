#include "WidgetShots.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <algorithm>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFontMetrics>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextStream>
#include <QDate>
#include <QTime>
#include <cmath>
#include <functional>
#include <memory>
#include <QEventLoop>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTimer>
#include <QWindow>

#include "AudioControl.h"
#include "Demo.h"
#include "Lang.h"
#include "MediaPlayer.h"
#include "Settings.h"
#include "Config.h"
#include "FoldTiles.h"
#include "StartWindow.h"
#include "Skin.h"
#include "Theme.h"
#include "widgets/AiLimitsWidget.h"
#include "widgets/ClaudeLimitsWidget.h"
#include "widgets/ClipboardWidget.h"
#include "widgets/ClockWidget.h"
#include "widgets/MicWidget.h"
#include "widgets/RecentWidget.h"
#include "widgets/TimerWidget.h"
#include "widgets/MixerWidget.h"
#include "widgets/PlayerWidget.h"
#include "widgets/NotesWidget.h"
#include "widgets/ShelfWidget.h"
#include "widgets/WeatherWidget.h"
#include "widgets/TodayWidget.h"
#include "widgets/EnergyWidget.h"
#include "widgets/CountdownWidget.h"
#include "widgets/IslandsWidget.h"
#include "UserIsland.h"
#include "widgets/SystemMonitorWidget.h"

namespace
{
// Один кадр листа: подпись, как создать виджет и какого он размера
struct Shot
{
    QString caption;
    std::function<WidgetBase*(QWidget*)> make;
    QSize size;   // 0 — взять размер «по умолчанию»
};

const int kMenuH = 520;   // высота меню по умолчанию: выше неё виджет в меню не бывает

QSize clampMin(QSize s, const QSize& min)
{
    return s.expandedTo(min);
}

// Рисуем кадры подряд в ряды (перенос по ширине листа) на фоне «рабочего стола»
bool saveSheet(const QString& path, const QList<Shot>& shots, QWidget* owner, bool light)
{
    struct Done
    {
        QString caption;
        QImage img;
        QSize logical;
    };
    QList<Done> done;
    for (const Shot& s : shots)
    {
        std::unique_ptr<WidgetBase> w(s.make(owner));
        QSize sz = s.size.isEmpty() ? w->defaultSize() : s.size;
        if (s.size.isEmpty() && sz.height() > kMenuH)
            sz.setHeight(std::clamp(w->fittedHeight(kMenuH), 1, kMenuH));
        sz = clampMin(sz, w->minSize());
        w->resize(sz);
        const QPixmap pm = w->grab();
        QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const QSize logical = w->size();   // раскладка могла не дать сжаться до заказанного
        QString cap = s.caption + QStringLiteral("  %1x%2").arg(logical.width()).arg(logical.height());
        if (logical != sz)
            cap += QStringLiteral("  (запрошено %1x%2)").arg(sz.width()).arg(sz.height());
        done.append({cap, img, logical});
    }

    const int sheetW = 1800, gap = 24, capH = 18, margin = 16;
    // Первая проходка — раскладка
    struct Place { int x, y; };
    QList<Place> places;
    int x = margin, y = margin, rowH = 0, maxX = 0;
    for (const Done& d : done)
    {
        if (x + d.logical.width() > sheetW - margin && x > margin)
        {
            x = margin;
            y += rowH + gap;
            rowH = 0;
        }
        places.append({x, y});
        x += d.logical.width() + gap;
        rowH = std::max(rowH, d.logical.height() + capH);
        maxX = std::max(maxX, x);
    }
    const int sheetH = y + rowH + margin;

    QImage sheet(std::max(maxX, 200), std::max(sheetH, 100), QImage::Format_ARGB32_Premultiplied);
    sheet.fill(light ? QColor(150, 156, 168) : QColor(34, 36, 42));
    QPainter p(&sheet);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    QFont f = p.font();
    f.setPixelSize(11);
    p.setFont(f);
    for (int i = 0; i < done.size(); ++i)
    {
        const Done& d = done[i];
        p.setPen(light ? QColor(20, 20, 24) : QColor(200, 204, 214));
        p.drawText(QRect(places[i].x, places[i].y, 900, capH), Qt::AlignLeft | Qt::AlignVCenter, d.caption);
        p.drawImage(QRect(QPoint(places[i].x, places[i].y + capH), d.logical), d.img);
    }
    p.end();
    return sheet.save(path);
}

// ---- подставные данные микшера ----

QList<Audio::AppSession> fakeApps(int n)
{
    static const char* names[] = {
        "Chrome", "Discord", "Spotify", "Microsoft Edge WebView2 Runtime Helper", "Adobe After Effects 2025 Render Engine",
        "UnrealEditor", "Telegram Desktop", "Яндекс Музыка", "Очень длинное название программы без пробелов Pneumonoultramicroscopic",
        "OBS", "Zoom", "VLC media player", "Steam Client WebHelper", "DaVinci Resolve", "Notepad", "Calculator"};
    static const char* exes[] = {"C:/Windows/explorer.exe", "C:/Windows/notepad.exe", "C:/Windows/System32/cmd.exe",
                                 "C:/Windows/System32/mspaint.exe", "C:/NoSuch/app.exe"};
    QList<Audio::AppSession> out;
    {
        Audio::AppSession sys;   // «Системные звуки» есть всегда
        sys.exe = Audio::systemSoundsKey();
        sys.name = QStringLiteral("Системные звуки");
        sys.volume = 0.7f;
        sys.active = false;
        out.append(sys);
    }
    for (int i = 0; i < n; ++i)
    {
        Audio::AppSession s;
        s.active = i % 3 != 2;   // каждое третье приложение молчит
        s.name = QString::fromUtf8(names[i % int(std::size(names))]);
        if (i >= int(std::size(names)))
            s.name += QStringLiteral(" %1").arg(i / int(std::size(names)) + 1);
        s.exe = QString::fromUtf8(exes[i % int(std::size(exes))]);
        s.volume = (i % 7 == 0) ? 1.0f : (i % 5 == 0) ? 0.0f : 0.15f + 0.1f * (i % 8);
        s.muted = i % 6 == 3;
        s.device = i == 0 ? QStringLiteral("c") : i == 4 ? QStringLiteral("b") : QString(); // две программы — на своих устройствах
        out.append(s);
    }
    return out;
}

QList<Audio::Device> fakeDevices()
{
    return {{"a", QStringLiteral("Динамики (Realtek High Definition Audio)"), true},
            {"b", QStringLiteral("Наушники Sennheiser HD 800 S через USB Audio Device с очень длинным названием"), false},
            {"c", QStringLiteral("NVIDIA High Definition Audio"), false}};
}

// ---- наборы кадров по виджетам ----

QList<Shot> mixerShots(int apps)
{
    auto make = [apps](QWidget* o) -> WidgetBase* {
        Audio::setTestData(fakeDevices(), fakeApps(apps));
        return new MixerWidget(o);
    };
    return {{QStringLiteral("мин"), make, QSize(1, 1)},
            {QStringLiteral("по умолч. (ограничено меню 520)"), make, {}},
            {QStringLiteral("большой"), make, QSize(480, 760)},
            {QStringLiteral("узкий высокий"), make, QSize(1, 900)},
            {QStringLiteral("широкий низкий"), make, QSize(620, 1)}};
}

QList<Shot> mixerNoDevShots(int apps)
{
    auto make = [apps](QWidget* o) -> WidgetBase* {
        Audio::setTestData({fakeDevices().first()}, fakeApps(apps));   // одно устройство: блок «Вывод» скрыт
        return new MixerWidget(o);
    };
    return {{QStringLiteral("1 устройство, мин"), make, QSize(1, 1)},
            {QStringLiteral("1 устройство, по умолч."), make, {}},
            {QStringLiteral("1 устройство, узкий высокий"), make, QSize(1, 700)}};
}

template <class W>
QList<Shot> plainShots(QSize bigSize, QSize tallSize, QSize wideSize, std::function<void(W*)> prep = nullptr, const QString& tag = {})
{
    auto make = [prep](QWidget* o) -> WidgetBase* {
        auto* w = new W(o);
        if (prep)
            prep(w);
        return w;
    };
    const QString t = tag.isEmpty() ? QString() : tag + QStringLiteral(": ");
    return {{t + QStringLiteral("мин"), make, QSize(1, 1)},
            {t + QStringLiteral("по умолч."), make, {}},
            {t + QStringLiteral("большой"), make, bigSize},
            {t + QStringLiteral("узкий высокий"), make, tallSize},
            {t + QStringLiteral("широкий низкий"), make, wideSize}};
}

QList<Shot> clockShots()
{
    // Города читаются при рисовании: каждый кадр ставит свой список, обычные — вернуть умолчания
    auto zones = [](const QStringList& list) {
        return [list](QWidget* o) -> WidgetBase* {
            Settings::get().clockZones = list;
            return new ClockWidget(o);
        };
    };
    // Выдуманные дела: настоящий файл владельца на снимок не попадает
    const auto make = [list = Settings().clockZones](QWidget* o) -> WidgetBase* {
        Settings::get().clockZones = list;
        auto* w = new ClockWidget(o);
        const QDate today = QDate::currentDate();
        Plans::Data d;
        const auto add = [&d](const char* text, const QDate& day, const QTime& time, bool done = false) {
            Plans::Item i;
            i.id = QString::number(d.items.size());
            i.text = QString::fromUtf8(text);
            i.day = day;
            i.time = time;
            i.done = done;
            d.items.append(i);
        };
        add("Забрать заказ", today, QTime(9, 30), true);
        add("Созвон с командой", today, QTime(15, 30));
        add("Упаковать подарки", today, {});
        add("Отчёт", today.addDays(-3), QTime(12, 0));
        add("Тренировка", today.addDays(3), QTime(19, 0));
        w->setDemoPlans(d);
        return w;
    };
    return {{QStringLiteral("мин 200x100"), make, QSize(1, 1)},
            {QStringLiteral("компакт 280x140"), make, QSize(280, 140)},
            {QStringLiteral("компакт 280x220"), make, QSize(280, 220)},
            {QStringLiteral("компакт 280x300 (почти полный)"), make, QSize(280, 300)},
            {QStringLiteral("по умолч."), make, {}},
            {QStringLiteral("с мировым временем 280x430"), make, QSize(280, 430)},
            {QStringLiteral("высокий 280x380"), make, QSize(280, 380)},
            {QStringLiteral("свои города 300x470"), zones({QStringLiteral("Asia/Dubai"), QStringLiteral("America/Argentina/Buenos_Aires"), QStringLiteral("Asia/Kolkata"),
                                                          QStringLiteral("Pacific/Auckland")}), QSize(300, 470)},
            {QStringLiteral("без городов 280x470"), zones({}), QSize(280, 470)},
            {QStringLiteral("низкий широкий 520x140"), make, QSize(520, 140)},
            {QStringLiteral("большой 460x560"), make, QSize(460, 560)},
            {QStringLiteral("узкий высокий"), make, QSize(1, 600)},
            {QStringLiteral("широкий низкий"), make, QSize(620, 1)}};
}

QList<ClaudeLimitsWidget::Limit> fakeLimits(int n)
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QList<ClaudeLimitsWidget::Limit> all = {{"five_hour", 96, now + 95 * 60},
                                            {"seven_day", 100, now + 3 * 86400 + 5 * 3600},
                                            {"seven_day_opus", 72, now + 86400},
                                            {"seven_day_sonnet", 8, 0}};
    return all.mid(0, n);
}

QList<Shot> limitsShots(const QString& tag, bool enabled, int limits, ClaudeLimitsWidget::Err err, qint64 okAgo, int services = 1)
{
    auto make = [=](QWidget* o) -> WidgetBase* {
        auto* w = new AiLimitsWidget(o);
        w->setServices(services);
        for (int kind = 0; kind < 2; ++kind)
            if (ClaudeLimitsWidget* s = w->section(kind))
                s->setTestState(enabled, fakeLimits(kind == 0 ? limits : std::max(0, limits - 2)), err,
                                okAgo >= 0 ? QDateTime::currentSecsSinceEpoch() - okAgo : 0);
        return w;
    };
    return {{tag + QStringLiteral(": мин"), make, QSize(1, 1)},
            {tag + QStringLiteral(": по умолч."), make, {}},
            {tag + QStringLiteral(": большой"), make, QSize(420, 420)},
            {tag + QStringLiteral(": узкий высокий"), make, QSize(1, 420)},
            {tag + QStringLiteral(": широкий низкий"), make, QSize(520, 1)}};
}

void writeNotesFile()
{
    // Путь тестовый (QStandardPaths::setTestModeEnabled) — настоящие заметки пользователя не трогаем
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/notes.json");
    QDir().mkpath(QFileInfo(path).absolutePath());
    QString note;
    for (int i = 1; i <= 30; ++i)
        note += QStringLiteral("Строка %1: длинный текст заметки, который должен переноситься по словам и не вылезать за край поля ввода.\n").arg(i);
    note += QStringLiteral("Безпробельнаясовсемдлиннаястрокабезразрывовкоторуюнекудапереносить_ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\n");
    QJsonArray tasks;
    for (int i = 1; i <= 25; ++i)
    {
        QString t = QStringLiteral("Задача %1").arg(i);
        if (i % 4 == 0)
            t += QStringLiteral(": очень длинное описание задачи, которое явно не помещается в одну строку списка виджета");
        if (i == 6)
            t = QStringLiteral("БезПробеловОченьДлиннаяЗадачаБезРазрывовКотораяНеПомещаетсяВШирину_0123456789_ABCDEFGHIJ");
        tasks.append(QJsonObject{{"text", t}, {"done", i % 3 == 0}});
    }
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(QJsonObject{{"note", note}, {"tasks", tasks}}).toJson());
}
QList<ClipboardStore::Entry> fakeClipboard()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<ClipboardStore::Entry> out;
    auto text = [&](const QString& t, qint64 agoMin, bool pin = false) {
        ClipboardStore::Entry e;
        e.text = t;
        e.time = now - agoMin * 60000;
        e.pinned = pin;
        out.append(e);
    };
    text(QStringLiteral("https://example.com/очень/длинная/ссылка/для/проверки/переноса/строки?utm_source=test&id=1234567890"), 1);
    text(QStringLiteral("Короткий текст"), 5, true);
    text(QStringLiteral("Несколько строк\nвторая строка заметки\nтретья строка, которая заметно длиннее остальных и не помещается"), 20);
    ClipboardStore::Entry img;
    img.type = ClipboardStore::Type::Image;
    img.image = QStringLiteral("none.png");
    img.size = QSize(1920, 1080);
    img.time = now - 45 * 60000;
    out.append(img);
    ClipboardStore::Entry files;
    files.type = ClipboardStore::Type::Files;
    files.files = {QStringLiteral("C:/Projects/Отчёт.docx"), QStringLiteral("C:/Projects/Таблица.xlsx"), QStringLiteral("C:/Projects/Картинка.png")};
    files.time = now - 3 * 3600000;
    out.append(files);
    text(QStringLiteral("БезПробеловОченьДлиннаяСтрокаБезРазрывовКотораяНеПомещаетсяВШирину_0123456789_ABCDEFGHIJ"), 300);
    for (int i = 0; i < 6; ++i)
        text(QStringLiteral("Запись %1").arg(i + 7), 400 + i * 60);
    return out;
}

QList<Audio::AppSession> fakeMicApps(int n)
{
    const char* names[] = {"Discord", "OBS Studio", "Zoom Workplace с очень длинным названием процесса", "Telegram Desktop", "Chrome", "Teams", "Skype"};
    QList<Audio::AppSession> out;
    for (int i = 0; i < n; ++i)
    {
        Audio::AppSession a;
        a.name = QString::fromUtf8(names[i % int(std::size(names))]);
        out.append(a);
    }
    return out;
}

QList<Shot> clipboardShots(const QString& tag, bool enabled, int count)
{
    auto make = [=](QWidget* o) -> WidgetBase* {
        Settings::get().clipboardHistory = enabled;
        auto* w = new ClipboardWidget(o);
        w->setTestItems(enabled ? fakeClipboard().mid(0, count) : QList<ClipboardStore::Entry>{});
        return w;
    };
    return {{tag + QStringLiteral(": мин"), make, QSize(1, 1)},
            {tag + QStringLiteral(": по умолч."), make, {}},
            {tag + QStringLiteral(": большой"), make, QSize(420, 560)},
            {tag + QStringLiteral(": узкий высокий"), make, QSize(1, 560)},
            {tag + QStringLiteral(": широкий низкий"), make, QSize(520, 1)}};
}

// Полка и погода читают свой json — пишем его в тестовую папку (сеть не нужна: кэш «свежий»)
void writeShelfFile(bool filled)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/shelf.json");
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!filled)
    {
        QFile::remove(path);
        return;
    }
    QJsonArray items;
    for (const char* p : {"C:/Windows/notepad.exe", "C:/Windows", "C:/Windows/System32/cmd.exe", "C:/Windows/System32/drivers/etc/hosts",
                          "C:/Projects/Очень длинное имя файла которое не помещается в строку полки.docx", "C:/Windows/explorer.exe",
                          "C:/NoSuch/Пропавший файл.txt", "C:/Windows/System32/mspaint.exe", "C:/Windows/Fonts", "C:/Windows/regedit.exe"})
        items.append(QString::fromUtf8(p));
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(QJsonObject{{"items", items}}).toJson());
}

void writeWeatherFile(bool enabled, bool full)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/weather.json");
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!enabled)
    {
        QFile::remove(path);
        return;
    }
    const int codes[] = {1, 61, 3, 71, 95};
    const double mx[] = {18.4, 12.0, -1.5, -4.0, 22.7};
    QJsonArray days, hours;
    for (int i = 0; i < (full ? 5 : 3); ++i)
        days.append(QJsonObject{{"date", QDate::currentDate().addDays(i).toString(Qt::ISODate)}, {"code", codes[i]},
                                {"mx", mx[i]}, {"mn", mx[i] - 7.5}});
    const int pops[] = {0, 20, 70, 100, 45};
    QJsonArray hourPop, hourCode;
    for (int i = 0; i < days.size(); ++i)
    {
        QJsonObject d = days.at(i).toObject();
        d.insert("pop", pops[i]);
        days.replace(i, d);
    }
    for (int i = 0; i < 24; ++i)
    {
        hours.append(14.0 + 5.0 * std::sin(i / 24.0 * 6.28318) - (i > 14 ? 2 : 0));
        hourPop.append(i >= 3 && i < 7 ? 70 : 10);
        hourCode.append(i >= 3 && i < 7 ? 61 : 2);
    }
    const QJsonObject cache{{"savedAt", double(QDateTime::currentSecsSinceEpoch())}, {"temp", 17.3}, {"feels", 15.1}, {"wind", 12.4},
                            {"hum", 64}, {"code", 2}, {"hourStart", QTime::currentTime().hour()}, {"days", days}, {"hours", hours},
                            {"hourPop", hourPop}, {"hourCode", hourCode}};
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(QJsonObject{{"enabled", true},
                                          {"city", QStringLiteral("Санкт-Петербург, Ленинградская область")},
                                          {"lat", 59.94}, {"lon", 30.31}, {"cache", cache}}).toJson());
}

QList<Shot> shelfShots(const QString& tag, bool filled)
{
    auto make = [filled](QWidget* o) -> WidgetBase* {
        writeShelfFile(filled);
        return new ShelfWidget(o);
    };
    return {{tag + QStringLiteral(": мин"), make, QSize(1, 1)},
            {tag + QStringLiteral(": по умолч."), make, {}},
            {tag + QStringLiteral(": большой"), make, QSize(460, 560)},
            {tag + QStringLiteral(": узкий высокий"), make, QSize(1, 560)},
            {tag + QStringLiteral(": широкий низкий"), make, QSize(520, 1)}};
}

QList<Shot> weatherShots(const QString& tag, bool enabled, bool full)
{
    auto make = [enabled, full](QWidget* o) -> WidgetBase* {
        writeWeatherFile(enabled, full);
        return new WeatherWidget(o);
    };
    return {{tag + QStringLiteral(": мин"), make, QSize(1, 1)},
            {tag + QStringLiteral(": по умолч."), make, {}},
            {tag + QStringLiteral(": большой"), make, QSize(460, 560)},
            {tag + QStringLiteral(": узкий высокий"), make, QSize(1, 560)},
            {tag + QStringLiteral(": широкий низкий"), make, QSize(520, 1)}};
}

// Плеер-виджет: демо-трек (настоящий плеер пользователя в кадр не попадает) или «ничего не играет»
QList<Shot> playerShots()
{
    auto make = [](bool media) {
        return [media](QWidget* o) -> WidgetBase* {
            auto* w = new PlayerWidget(o);
            if (media)
            {
                Demo::enable();
                w->attach(new MediaPlayer(w));
            }
            return w;
        };
    };
    return {{QStringLiteral("по умолч."), make(true), {}},
            {QStringLiteral("мин"), make(true), QSize(1, 1)},
            {QStringLiteral("строка 400x90"), make(true), QSize(400, 90)},
            {QStringLiteral("узкая карточка 300x170"), make(true), QSize(300, 170)},
            {QStringLiteral("карточка 300x240"), make(true), QSize(300, 240)},
            {QStringLiteral("большая 440x520"), make(true), QSize(440, 520)},
            {QStringLiteral("широкая 560x300"), make(true), QSize(560, 300)},
            {QStringLiteral("ничего не играет"), make(false), {}}};
}

// ---------- свёрнутые виджеты: --only fold ----------

void pause(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// Всё, что меню держит на экране, одной картинкой: меню, виджеты, ряд, карточки полёта
QImage scene(StartWindow& w, const QRect& view, const QRect& bar)
{
    const qreal d = w.devicePixelRatioF();
    QImage img(view.size() * d, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(d);
    QPainter p(&img);
    QLinearGradient g(0, 0, view.width(), view.height());
    g.setColorAt(0, Theme::Light ? QColor(178, 190, 206) : QColor(46, 54, 70));
    g.setColorAt(1, Theme::Light ? QColor(214, 206, 196) : QColor(24, 26, 34));
    p.fillRect(QRect(QPoint(), view.size()), g);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::Light ? QColor(255, 255, 255, 70) : QColor(255, 255, 255, 14));
    for (int i = 0; i < 5; ++i)
        p.drawEllipse(QPointF(view.width() * (0.1 + 0.2 * i), view.height() * (i % 2 ? 0.3 : 0.7)), 120, 120);
    const auto put = [&](QWidget* x) {
        QImage one(x->size() * d, QImage::Format_ARGB32_Premultiplied);
        one.setDevicePixelRatio(d);
        one.fill(Qt::transparent);
        x->render(&one, QPoint(), QRegion(), QWidget::DrawChildren);
        p.drawImage(x->geometry().topLeft() - view.topLeft(), one);
    };
    put(&w);
    for (WidgetBase* x : w.findChildren<WidgetBase*>(Qt::FindDirectChildrenOnly))
        if (x->isVisible() && !x->isVeiled() && x->isWindow())
            put(x);
    for (FoldRow* x : w.findChildren<FoldRow*>(Qt::FindDirectChildrenOnly))
        if (x->isVisible() && x->isWindow())
            put(x);
    for (FoldFlight* x : w.findChildren<FoldFlight*>(Qt::FindDirectChildrenOnly))
        if (x->isVisible())
            put(x);
    if (!bar.isNull())   // панель задач
    {
        QColor c = Theme::PanelBg.color();
        c.setAlpha(255);
        p.fillRect(bar.translated(-view.topLeft()), c);
    }
    return img;
}

struct FoldScene
{
    int place = 0, skin = 1;
    bool light = false;
    QSize menu{980, 471};
    QStringList left, right, folded, free;
    bool monitor = true, undo = false, bar = true;
};

const QRect kArea(0, 0, 1920, 1032);

std::unique_ptr<StartWindow> makeScene(const FoldScene& f)
{
    Settings& s = Settings::get();
    s = Settings();
    s.skin = f.skin;
    Skin::select(s.skin);
    Skin::current().preset(s);
    s.preset = 1;
    s.theme = f.light ? 1 : 0;
    s.effect = Settings::Effect::None;
    s.systemMonitor = f.monitor;
    s.clipboardHistory = true;
    s.mediaPlayer = 0;
    s.statusBar = f.bar;
    s.widgetFold = f.place;
    s.animationMs = 140;
    for (const char* id : {"mixer", "sysmon", "notes", "clock", "claudelimits", "clipboard", "timer", "recent", "mic", "player", "shelf", "weather", "today", "energy"})
        s.editWidget(QLatin1String(id)).mode = 0;
    for (const QString& id : f.left)
        s.editWidget(id).mode = 1;
    for (const QString& id : f.right)
        s.editWidget(id).mode = 2;
    for (const QString& id : f.free)
    {
        s.editWidget(id).mode = 3;
        s.editWidget(id).pos = WidgetPos{true, 40, -230};
    }
    for (const QString& id : f.folded)
        s.editWidget(id).collapsed = true;
    s.save();
    s.apply();
    auto w = std::make_unique<StartWindow>(true);
    w->setAttribute(Qt::WA_DontShowOnScreen);
    w->prepareRender(false);
    StartWindow::s_testArea = kArea;
    w->layoutWidgetsForTest(QRect(kArea.center().x() - f.menu.width() / 2, kArea.bottom() + 1 - 12 - f.menu.height(), f.menu.width(), f.menu.height()));
    const auto as = [&](const char* id) { return w->widgetForTest(QLatin1String(id)); };
    if (auto* x = qobject_cast<TimerWidget*>(as("timer")))
        x->setTestState(0);
    if (auto* x = qobject_cast<RecentWidget*>(as("recent")))
        x->setTestState(0);
    if (auto* x = qobject_cast<MicWidget*>(as("mic")))
        x->setTestState(QStringLiteral("USB Microphone"), 0.8f, false, 0.4f, {});
    if (auto* x = qobject_cast<ClipboardWidget*>(as("clipboard")))
        x->setTestItems(fakeClipboard());
    if (auto* x = qobject_cast<SystemMonitorWidget*>(as("sysmon")))
        x->fillTest();
    if (auto* x = qobject_cast<PlayerWidget*>(as("player")))
        x->attach(new MediaPlayer(x));
    if (auto* x = qobject_cast<AiLimitsWidget*>(as("claudelimits")))
    {
        x->setServices(1);
        x->section(0)->setTestState(true, {{"five_hour", 41, QDateTime::currentSecsSinceEpoch() + 95 * 60}, {"seven_day", 63, QDateTime::currentSecsSinceEpoch() + 3 * 86400}},
                                    ClaudeLimitsWidget::Err::None, QDateTime::currentSecsSinceEpoch() - 60);
    }
    if (f.undo)
        w->demoUndo();
    pause(700);
    if (FoldRow* row = w->foldRowForTest())
        for (FoldTile* t : row->findChildren<FoldTile*>())
            t->refresh(true);   // меню не показано — опрос ряда внутри него стоит
    return w;
}

void hover(QWidget* w, const QPoint& at, bool down)
{
    QEvent enter(QEvent::Enter);
    QCoreApplication::sendEvent(w, &enter);
    const QPoint global = w->pos() + at;
    QMouseEvent m(QEvent::MouseMove, QPointF(at), QPointF(at), QPointF(global), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w->windowHandle(), &m);
    if (!down)
        return;
    QMouseEvent b(QEvent::MouseButtonPress, QPointF(at), QPointF(at), QPointF(global), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w->windowHandle(), &b);
}

int foldShots(const QString& dir)
{
    QTemporaryDir tmp;
    qputenv("STARTMENU_SETTINGS_FILE", tmp.filePath(QStringLiteral("settings.json")).toUtf8());
    Demo::enable();
    Config::instance().setFileOverride(tmp.filePath(QStringLiteral("items.json")));
    Demo::fillConfig();
    writeShelfFile(true);
    writeWeatherFile(true, true);
    Audio::setTestData(fakeDevices(), fakeApps(3));
    const QString scale = qEnvironmentVariable("QT_SCALE_FACTOR");
    const QString tail = scale.isEmpty() ? QString() : QStringLiteral("-x") + scale;
    int fails = 0;
    const auto save = [&](const QImage& img, const QString& name) { fails += !img.save(dir + QStringLiteral("/wq-") + name + tail + QStringLiteral(".png")); };
    const QStringList left{QStringLiteral("mixer"), QStringLiteral("notes"), QStringLiteral("clock"), QStringLiteral("clipboard"), QStringLiteral("mic")};
    const QStringList right{QStringLiteral("sysmon"), QStringLiteral("claudelimits"), QStringLiteral("timer"), QStringLiteral("player"), QStringLiteral("weather")};
    const QStringList folded{QStringLiteral("mixer"), QStringLiteral("clock"), QStringLiteral("clipboard"), QStringLiteral("mic"),
                             QStringLiteral("sysmon"), QStringLiteral("timer"), QStringLiteral("player"), QStringLiteral("weather")};
    const QStringList everything = left + right + QStringList{QStringLiteral("recent"), QStringLiteral("shelf")};
    const QRect view(150, 430, 1620, 650), bar(0, 1032, 1920, 48);

    for (const bool light : {false, true})
    {
        const QString theme = light ? QStringLiteral("light") : QStringLiteral("dark");
        const char* places[] = {"nad", "pod", "stroka", "zagolovok"};
        for (int place = 0; place < 4; ++place)
        {
            FoldScene f;
            f.place = place;
            f.light = light;
            f.left = left;
            f.right = right;
            f.folded = folded;
            const auto w = makeScene(f);
            save(scene(*w, view, bar), QStringLiteral("%1-%2").arg(QLatin1String(places[place]), theme));
        }
        if (!scale.isEmpty())
            continue;
        for (int skin = 0; skin < 5; ++skin)   // стили: все 12 квадратиков, ряд над меню
        {
            FoldScene f;
            f.light = light;
            f.skin = skin;
            f.left = everything.mid(0, 7);
            f.right = everything.mid(7);
            f.folded = everything;
            const auto w = makeScene(f);
            w->setFoldFocus(QStringLiteral("notes"));
            save(scene(*w, QRect(440, 470, 1040, 150), {}), QStringLiteral("stil%1-%2").arg(skin).arg(theme));
        }
        {
            // Заголовок: покой, мышь на виджете, мышь на заголовке, нажат
            FoldScene f;
            f.light = light;
            f.left = {QStringLiteral("mixer"), QStringLiteral("clipboard")};
            f.right = {QStringLiteral("claudelimits"), QStringLiteral("weather")};
            f.menu = QSize(700, 780);
            QList<QImage> frames;
            for (int state = 0; state < 4; ++state)
            {
                f.place = state == 2 ? 1 : 0;
                const auto w = makeScene(f);
                for (const QString& id : QStringList{QStringLiteral("claudelimits"), QStringLiteral("weather"), QStringLiteral("clipboard"), QStringLiteral("mixer")})
                    if (WidgetBase* x = w->widgetForTest(id); x && state > 0)
                        hover(x, state == 1 ? QPoint(100, x->height() - 20) : QPoint(60, 20), state == 3);
                pause(200);
                frames << scene(*w, QRect(250, 230, 370, 520), {}) << scene(*w, QRect(1305, 230, 300, 520), {});
            }
            const qreal d = frames[0].devicePixelRatio();
            QImage sheet(qRound((4 * 670 + 30) * d), qRound(520 * d), QImage::Format_ARGB32_Premultiplied);
            sheet.setDevicePixelRatio(d);
            sheet.fill(light ? Qt::white : Qt::black);
            QPainter p(&sheet);
            for (int i = 0; i < 8; ++i)
                p.drawImage(QPoint((i / 2) * 680 + (i % 2 ? 370 : 0), 0), frames[i]);
            p.end();
            save(sheet, QStringLiteral("golova-%1").arg(theme));
        }
        for (int place = 0; place < 3; ++place)   // раскадровка: свернуть, раскрыть, передумать
        {
            FoldScene f;
            f.light = light;
            f.place = place;
            f.left = {QStringLiteral("mixer"), QStringLiteral("notes"), QStringLiteral("clock")};
            f.folded = {QStringLiteral("clock")};
            f.menu = QSize(980, 760);
            const auto w = makeScene(f);
            const QString id = QStringLiteral("mixer");
            const QRect cut = place == 2 ? QRect(120, 200, 1330, 832) : QRect(120, 170, 640, 862);
            const QSize cell(place == 2 ? 640 : 320, place == 2 ? 400 : 431);
            QList<QImage> frames;
            for (const bool folding : {true, false})
            {
                w->toggleFold(id);
                FoldFlight* fl = w->flightForTest(id);
                for (int k = 0; k < 6 && fl; ++k)
                {
                    fl->setTimeForTest(fl->durationForTest() * k / 5 - (k == 5));
                    if (k == 3)
                        pause(300);   // соседи и меню доехали
                    frames << scene(*w, cut, {});
                }
                if (fl)
                    fl->resumeForTest();
                pause(400);
                Q_UNUSED(folding);
            }
            const int per = place == 2 ? 3 : 6;
            QImage sheet(per * (cell.width() + 10), int(frames.size() + per - 1) / per * (cell.height() + 10), QImage::Format_ARGB32_Premultiplied);
            sheet.fill(light ? Qt::white : Qt::black);
            QPainter p(&sheet);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            for (int i = 0; i < frames.size(); ++i)
                p.drawImage(QRect(QPoint((i % per) * (cell.width() + 10), (i / per) * (cell.height() + 10)), cell), frames[i]);
            p.end();
            save(sheet, QStringLiteral("polet-%1-%2").arg(QLatin1String(places[place]), theme));
        }
        {
            // Узкое меню, 12 свёрнутых и тост «Вернуть»; свободный виджет над меню; подсказка
            FoldScene f;
            f.light = light;
            f.menu = QSize(640, 471);
            f.left = everything.mid(0, 7);
            f.right = everything.mid(7);
            f.folded = everything;
            const QRect cut(620, 300, 680, 740);
            QImage sheet(5 * 690, 740, QImage::Format_ARGB32_Premultiplied);
            sheet.fill(light ? Qt::white : Qt::black);
            QPainter p(&sheet);
            for (int i = 0; i < 5; ++i)
            {
                f.place = i < 2 ? i : i == 4 ? 0 : 2;
                f.undo = i == 3;
                f.free = i == 4 ? QStringList{QStringLiteral("notes")} : QStringList();
                f.folded = everything;
                if (i == 4)
                {
                    f.left.removeAll(QStringLiteral("notes"));
                    f.folded.removeAll(QStringLiteral("notes"));
                    f.folded = f.folded.mid(0, 4);
                }
                const auto w = makeScene(f);
                p.drawImage(i * 690, 0, scene(*w, cut, {}));
                if (i == 0)
                    if (const WidgetBase* m = w->widgetForTest(QStringLiteral("mixer")))
                        p.drawImage(20, 20, FoldTip::renderForTest(w.get(), m->foldTitle() + QStringLiteral(" · ") + m->foldInfo().tip, m->foldHint()));
            }
            p.end();
            save(sheet, QStringLiteral("tesno-%1").arg(theme));
        }
    }
    StartWindow::s_testArea = {};
    return fails ? 1 : 0;
}
}   // namespace

namespace WidgetShots
{
int run(QApplication& app, const QString& dir)
{
    Q_UNUSED(app);
    QStandardPaths::setTestModeEnabled(true);   // файлы виджетов (заметки, кэш лимитов) — не настоящие
    const QStringList args = QCoreApplication::arguments();
    const int li = int(args.indexOf(QStringLiteral("--lang")));
    Lang::load(li >= 0 && li + 1 < args.size() ? args[li + 1] : QStringLiteral("ru"));
    const int oi = int(args.indexOf(QStringLiteral("--only")));   // --only mixer,clock — только эти виджеты
    const QStringList only = oi >= 0 && oi + 1 < args.size() ? args[oi + 1].split(QLatin1Char(',')) : QStringList{};
    auto want = [&](const char* id) { return only.isEmpty() || only.contains(QLatin1String(id)); };

    QDir().mkpath(dir);
    writeNotesFile();
    if (only.contains(QStringLiteral("fold")))
        return foldShots(dir);
    QWidget owner;
    int fails = 0;
    auto save = [&](const QString& name, const QList<Shot>& shots, bool light) {
        const QString path = dir + QLatin1Char('/') + name + (light ? QStringLiteral("-light") : QStringLiteral("-dark")) + QStringLiteral(".png");
        if (!saveSheet(path, shots, &owner, light))
        {
            ++fails;
            QTextStream(stderr) << "не удалось сохранить " << path << "\n";
        }
    };

    for (const bool light : {false, true})
    {
        Settings& s = Settings::get();
        s = Settings();
        s.theme = light ? 1 : 0;
        s.skin = qBound(0, qEnvironmentVariableIntValue("STARTMENU_SHOT_SKIN"), 4);   // снимки в другом стиле, 2 — Bento
        Skin::select(s.skin);
        if (s.skin > 0)
            Skin::current().preset(s);
        const QColor shotAccent(qEnvironmentVariable("STARTMENU_SHOT_ACCENT"));   // например #FF5722 — проверка цвета на заливке
        if (shotAccent.isValid())
        {
            s.accent = shotAccent;
            s.systemAccent = false;
        }
        s.apply();

        if (want("mixer"))
        {
            for (int n : {0, 3, 12, 35})
                save(QStringLiteral("mixer-%1").arg(n), mixerShots(n), light);
            save(QStringLiteral("mixer-1dev"), mixerNoDevShots(12), light);
            Settings::get().mixerShowIdle = false;   // «только играющие»: молчащих в списке нет
            save(QStringLiteral("mixer-active-only"), mixerNoDevShots(12), light);
            Settings::get().mixerShowIdle = true;
        }
        if (want("sysmon"))
        {
            QList<Shot> shots = plainShots<SystemMonitorWidget>(QSize(520, 620), QSize(1, 640), QSize(640, 1),
                                                                [](SystemMonitorWidget* w) { w->setMetrics(15, true); w->fillTest(); });
            // Выбранные метры (Settings::sysmonMetrics): только ЦП, ЦП + ГП
            for (int mask : {1, 5, 19})
                shots += plainShots<SystemMonitorWidget>(QSize(520, 620), QSize(1, 640), QSize(640, 1),
                                                         [mask](SystemMonitorWidget* w) { w->setMetrics(mask); w->fillTest(); },
                                                         QStringLiteral("метры %1").arg(mask));
            save(QStringLiteral("sysmon"), shots, light);
        }
        if (want("clock"))
            save(QStringLiteral("clock"), clockShots(), light);
        if (want("notes"))
        {
            QList<Shot> shots = plainShots<NotesWidget>(QSize(480, 560), QSize(1, 640), QSize(600, 1),
                                                        [](NotesWidget* w) { w->showPage(0); }, QStringLiteral("заметка"));
            shots += plainShots<NotesWidget>(QSize(480, 560), QSize(1, 640), QSize(600, 1),
                                             [](NotesWidget* w) { w->showPage(1); }, QStringLiteral("дела"));
            auto state = [](bool edit) {
                return [edit](QWidget* o) -> WidgetBase* {
                    writeNotesFile();
                    auto* w = new NotesWidget(o);
                    w->showPage(1);
                    if (edit)
                    {
                        w->resize(w->defaultSize());
                        w->grab();   // раскладка списка нужна до правки
                        w->startTaskEdit(1);
                    }
                    else if (auto* b = w->findChild<QPushButton*>())
                        b->click();   // «Убрать ✓» → «Вернуть»; файл тестовый
                    return w;
                };
            };
            shots += {{QStringLiteral("после «Убрать ✓»: мин"), state(false), QSize(1, 1)},
                      {QStringLiteral("после «Убрать ✓»: по умолч."), state(false), {}},
                      {QStringLiteral("правка задачи"), state(true), {}}};
            save(QStringLiteral("notes"), shots, light);
            writeNotesFile();   // кадры «Убрать ✓» его меняли
        }
        if (want("claudelimits"))
        {
            using E = ClaudeLimitsWidget::Err;
            QList<Shot> shots = limitsShots(QStringLiteral("выключено"), false, 0, E::None, -1);
            shots += limitsShots(QStringLiteral("данные"), true, 4, E::None, 60);
            shots += limitsShots(QStringLiteral("2 лимита"), true, 2, E::None, 60);
            shots += limitsShots(QStringLiteral("устарело"), true, 4, E::Net, 3 * 3600);
            shots += limitsShots(QStringLiteral("ошибка"), true, 0, E::Expired, -1);
            shots += limitsShots(QStringLiteral("загрузка"), true, 0, E::None, -1);
            // Два сервиса (Claude + ChatGPT) друг под другом
            shots += limitsShots(QStringLiteral("2 сервиса: данные"), true, 4, E::None, 60, 3);
            shots += limitsShots(QStringLiteral("2 сервиса: выключено"), false, 0, E::None, -1, 3);
            shots += limitsShots(QStringLiteral("2 сервиса: ошибка"), true, 0, E::Expired, -1, 3);
            save(QStringLiteral("claudelimits"), shots, light);
        }
        if (want("clipboard"))
        {
            QList<Shot> shots = clipboardShots(QStringLiteral("записи"), true, 12);
            shots += clipboardShots(QStringLiteral("пусто"), true, 0);
            shots += clipboardShots(QStringLiteral("выключено"), false, 0);
            save(QStringLiteral("clipboard"), shots, light);
        }
        if (want("timer"))
        {
            QList<Shot> shots;
            for (int mode = 0; mode < 3; ++mode)
                shots += plainShots<TimerWidget>(QSize(460, 560), QSize(1, 560), QSize(560, 1),
                                                 [mode](TimerWidget* w) { w->setTestState(mode); },
                                                 mode == 0 ? QStringLiteral("помодоро") : mode == 1 ? QStringLiteral("таймер") : QStringLiteral("секундомер"));
            for (const bool bad : {false, true})
                shots += plainShots<TimerWidget>(QSize(460, 560), QSize(1, 560), QSize(560, 1),
                                                 [bad](TimerWidget* w) {
                                                     w->setTestState(1);
                                                     w->setTestInput(bad ? QStringLiteral("абв") : QStringLiteral("21:40"), bad);
                                                 },
                                                 bad ? QStringLiteral("ввод не понят") : QStringLiteral("ввод"));
            save(QStringLiteral("timer"), shots, light);
        }
        if (want("recent"))
        {
            QList<Shot> shots = plainShots<RecentWidget>(QSize(460, 560), QSize(1, 560), QSize(560, 1),
                                                         [](RecentWidget* w) { w->setTestState(0); }, QStringLiteral("недавние"));
            shots += plainShots<RecentWidget>(QSize(460, 560), QSize(1, 560), QSize(560, 1),
                                              [](RecentWidget* w) { w->setTestState(1); }, QStringLiteral("папки"));
            save(QStringLiteral("recent"), shots, light);
        }
        if (want("mic"))
        {
            auto mk = [](const QString& name, float vol, bool muted, float level, int apps) {
                return [=](QWidget* o) -> WidgetBase* {
                    auto* w = new MicWidget(o);
                    w->setTestState(name, vol, muted, level, fakeMicApps(apps));
                    return w;
                };
            };
            const QString dev = QStringLiteral("Микрофон (Realtek High Definition Audio) и очень длинное название устройства");
            QList<Shot> shots = {{QStringLiteral("включён, 3 прилож."), mk(dev, 0.7f, false, 0.55f, 3), {}},
                                 {QStringLiteral("выключен"), mk(dev, 0.7f, true, 0.0f, 1), {}},
                                 {QStringLiteral("никто не пишет"), mk(QStringLiteral("USB Microphone"), 1.0f, false, 0.1f, 0), {}},
                                 {QStringLiteral("7 прилож."), mk(dev, 0.3f, false, 0.9f, 7), {}},
                                 {QStringLiteral("нет микрофона"), mk(QString(), 0, false, 0, 0), {}},
                                 {QStringLiteral("мин"), mk(dev, 0.7f, false, 0.4f, 3), QSize(1, 1)},
                                 {QStringLiteral("большой"), mk(dev, 0.7f, false, 0.4f, 3), QSize(480, 500)}};
            auto devs = [](int n, bool muted, int apps) {
                return [=](QWidget* o) -> WidgetBase* {
                    const QList<Audio::Device> all{{"m1", QStringLiteral("Микрофон (USB Audio Device) с очень длинным названием устройства"), true},
                                                   {"m2", QStringLiteral("Микрофон (Webcam C920)"), false},
                                                   {"m3", QStringLiteral("Набор микрофонов (Realtek)"), false}};
                    auto* w = new MicWidget(o);
                    w->setTestState(all.first().name, 0.7f, muted, muted ? 0.0f : 0.4f, fakeMicApps(apps), all.mid(0, n));
                    return w;
                };
            };
            shots += {{QStringLiteral("2 микрофона, по умолч."), devs(2, false, 1), {}},
                      {QStringLiteral("3 микрофона, мин"), devs(3, false, 1), QSize(1, 1)},
                      {QStringLiteral("3 микрофона, мин, выключен"), devs(3, true, 0), QSize(1, 1)},
                      {QStringLiteral("3 микрофона, большой"), devs(3, false, 3), QSize(480, 560)}};
            save(QStringLiteral("mic"), shots, light);
        }
        if (want("shelf"))
        {
            QList<Shot> shots = shelfShots(QStringLiteral("файлы"), true);
            shots += shelfShots(QStringLiteral("пусто"), false);
            save(QStringLiteral("shelf"), shots, light);
        }
        if (want("weather"))
        {
            QList<Shot> shots = weatherShots(QStringLiteral("выключено"), false, false);
            shots += weatherShots(QStringLiteral("прогноз 5 дней"), true, true);
            shots += weatherShots(QStringLiteral("прогноз 3 дня"), true, false);
            save(QStringLiteral("weather"), shots, light);
        }
        if (want("today"))
        {
            QList<Shot> shots;
            for (int kind = 0; kind < 4; ++kind)
                shots += plainShots<TodayWidget>(QSize(460, 520), QSize(1, 520), QSize(560, 1), [kind](TodayWidget* w) { w->setTestState(kind); },
                                                 kind == 0 ? QStringLiteral("день") : kind == 1 ? QStringLiteral("записи нет") : kind == 2 ? QStringLiteral("не стоит") : QStringLiteral("старая запись"));
            save(QStringLiteral("today"), shots, light);
        }
        if (want("energy"))
        {
            QList<Shot> shots;
            for (int kind = 0; kind < 4; ++kind)
                shots += plainShots<EnergyWidget>(QSize(460, 420), QSize(1, 420), QSize(560, 1), [kind](EnergyWidget* w) { w->setTestState(kind); },
                                                  kind == 0 ? QStringLiteral("день") : kind == 1 ? QStringLiteral("первый день") : kind == 2 ? QStringLiteral("только ЦП") : QStringLiteral("нет датчиков"));
            save(QStringLiteral("energy"), shots, light);
        }
        if (want("islands"))
        {
            static const QStringList names = UserIsland::demo();
            QList<Shot> shots;
            for (const int n : {5, 1, 0})
                shots += plainShots<IslandsWidget>(QSize(420, 380), QSize(1, 380), QSize(520, 1), [n](IslandsWidget* w) { w->setDemo(names.first(n)); },
                                                   n == 5 ? QStringLiteral("пять") : n == 1 ? QStringLiteral("один") : QStringLiteral("пусто"));
            save(QStringLiteral("islands"), shots, light);
        }
        if (want("countdown"))
        {
            QList<Shot> shots;
            for (int kind = 0; kind < 3; ++kind)
                shots += plainShots<CountdownWidget>(QSize(420, 380), QSize(1, 380), QSize(520, 1), [kind](CountdownWidget* w) {
                    const QDate today(2026, 12, 25);
                    Plans::Data d;
                    const auto add = [&](const char* text, int days) {
                        Plans::Item it;
                        it.id = it.text = QString::fromUtf8(text);
                        it.day = today.addDays(days);
                        d.items << it;
                    };
                    if (kind == 0)
                    {
                        add("Сдать ролик для выставки", 3);
                        add("Отпуск", 41);
                        add("День рождения Ани", 12);
                        add("Продлить домен", 180);
                    }
                    else if (kind == 1)
                        add("Созвон с заказчиком", 1);
                    w->setDemo(d, today);
                }, kind == 0 ? QStringLiteral("дела") : kind == 1 ? QStringLiteral("завтра") : QStringLiteral("пусто"));
            save(QStringLiteral("countdown"), shots, light);
        }
        // Включает демо-режим (дальше в этом запуске буфер обмена тоже демо) — только по явному --only player
        if (only.contains(QStringLiteral("player")))
            save(QStringLiteral("player"), playerShots(), light);
    }
    return fails ? 1 : 0;
}
}
