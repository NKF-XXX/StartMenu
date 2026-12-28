// Свои островки: три образца, инструкция и самопроверка
#include "UserIsland.h"

#include "Lang.h"
#include "Settings.h"
#include "TaskbarModel.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QPainter>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <functional>

namespace UserIsland
{
namespace
{
bool russian() { return Lang::current() == QLatin1String("ru"); }

bool save(const QString& path, const QString& text, bool bom)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write((bom ? QByteArray("\xEF\xBB\xBF") : QByteArray()) + QString(text).replace(QLatin1Char('\n'), QLatin1String("\r\n")).toUtf8()) > 0;
}

QString json(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson()); }

const char* const FocusScript = R"PS(# {c1}
# {c2}
$minutes = 25
$left = $minutes * 60
$going = $false

function Show {
    $time = '{0:00}:{1:00}' -f [math]::Floor($left / 60), ($left % 60)
    if ($going) { $state = '{work}'; $icon = 'pause' } else { $state = '{wait}'; $icon = 'play' }
    $bar = -1
    if ($left -lt $minutes * 60) { $bar = 100 - 100 * $left / ($minutes * 60) }
    Say @{ text = $time; sub = $state; icon = $icon; bar = $bar }
}

while ($true) {
    $e = Next-Event
    switch ($e.event) {
        'click' { $going = -not $going }
        'wheel' {
            # {c3}
            if (-not $going) {
                $minutes = [math]::Min(120, [math]::Max(5, $minutes + 5 * $e.delta))
                $left = $minutes * 60
            }
        }
        'timer' {
            if (-not $going) { continue }
            $left--
            if ($left -le 0) {
                $going = $false
                $left = $minutes * 60
                Say @{ note = '{done}' }
            }
        }
    }
    Show
}
)PS";

const char* const TimeScript = R"PS(# {c1}
# {c2}
$file = Join-Path $env:ISLAND_DIR 'data\today.json'
New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
$day = (Get-Date).ToString('yyyy-MM-dd')
$spent = @{}
if (Test-Path $file) {
    $old = Get-Content $file -Raw | ConvertFrom-Json
    if ($old.day -eq $day) { $old.spent.PSObject.Properties | ForEach-Object { $spent[$_.Name] = [int]$_.Value } }
}
$app = ''
$since = Get-Date

function Pretty($sec) {
    $m = [math]::Floor($sec / 60)
    if ($m -ge 60) { '{h}' -f [math]::Floor($m / 60), ($m % 60) } else { '{m}' -f $m }
}

while ($true) {
    $e = Next-Event
    $now = Get-Date
    # {c3}
    if ($app) { $spent[$app] = [int]$spent[$app] + [int][math]::Min(60, ($now - $since).TotalSeconds) }
    $since = $now
    if ($now.ToString('yyyy-MM-dd') -ne $day) { $day = $now.ToString('yyyy-MM-dd'); $spent = @{} }

    switch ($e.event) {
        'window' { $app = $e.exe -replace '\.exe$', '' }
        'timer'  { @{ day = $day; spent = $spent } | ConvertTo-Json | Set-Content $file -Encoding UTF8 }
        'click'  {
            $top = $spent.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 8
            Say @{ menu = @($top | ForEach-Object { @{ text = "$($_.Key) - $(Pretty $_.Value)" } }) }
        }
    }
    if ($app) { Say @{ text = (Pretty $spent[$app]); sub = $app } }
}
)PS";

QString fill(const char* text, const QList<std::pair<QString, QString>>& with)
{
    QString s = QString::fromUtf8(text);
    for (const auto& [key, value] : with)
        s.replace(QLatin1Char('{') + key + QLatin1Char('}'), QString(value).replace(QLatin1Char('\''), QLatin1String("''")));
    return s;
}

const char* const GuideRu = R"TXT(СВОИ ОСТРОВКИ

Островок — это папка рядом с этим файлом. В папке лежит island.json и, если нужно, сценарий.
Поправили файл и сохранили — островок обновился сам, перезапускать ничего не надо.
Можно отдать этот текст ИИ и попросить: «сделай мне островок, который…».

1. БЕЗ ПРОГРАММИРОВАНИЯ
Хватит одного island.json:

{
  "title": "Работа",
  "icon": "bolt",
  "text": "Работа",
  "tip": "Открывает всё для работы",
  "on": {
    "click": [
      { "open": "blender.exe" },
      { "waitWindow": "Blender", "timeout": 60 },
      { "open": "https://example.com" }
    ],
    "right": [ { "close": "blender.exe" } ],
    "drop":  [ { "open": "notepad.exe", "args": "{file}" } ]
  }
}

Что можно написать в island.json:
  title    название в списках
  about    пояснение
  icon     значок: имя из списка ниже, эмодзи или картинка из папки («logo.png»)
  text     первая строка, sub — вторая, tip — подсказка
  width    ширина в точках, от 44 до 320; без неё — по тексту
  on       что делать при событии
  run      сценарий: "main.ps1", "main.py", "main.js", "tool.exe" или ["python", "main.py", "параметр"]
  events   какие ещё события присылать сценарию: ["hover", "drop", "window"]
  every    присылать событие timer раз в столько секунд
  answer   считать сценарий зависшим, если он молчит дольше стольких секунд после нажатия

Значки: {icons}

2. СОБЫТИЯ
  start    островок появился
  click    нажали            double   нажали дважды
  right    правая кнопка (меню панели тогда — Shift и правая кнопка)
  wheel    колесо, delta: 1 или -1
  hover    навели            leave    увели мышь
  drop     бросили файлы, files: список путей
  timer    прошло every секунд
  menu     выбрали пункт своего списка, id и text
  window   сменилось активное окно, exe и title
  track    сменилась музыка, title, artist, playing (нужен «Плеер» на панели)
Сценарий сам получает start, click, wheel, timer и menu. Остальное просите в events.

3. ДЕЙСТВИЯ
  { "text": "12:40", "sub": "осталось", "icon": "timer", "tip": "…" }   сменить вид
  { "bar": 40 }                          полоска от 0 до 100; -1 — убрать
  { "open": "что", "args": "параметры" } открыть программу, файл, папку или сайт
  { "close": "notepad.exe" }             закрыть окно по программе или части заголовка
  { "menu": [ { "text": "Пункт", "id": "a" }, { "text": "-" }, { "text": "Ещё", "do": [ … ] } ] }
  { "note": "Готово" }                   отправить напоминание в «Ждёт вас»
  { "log": "текст" }                     записать в журнал
  { "wait": 2 }                          подождать секунды (в списке действий)
  { "waitWindow": "Blender", "timeout": 30 }   подождать окно (в списке действий)
  { "do": [ … ] }                        список действий от сценария

4. СЦЕНАРИЙ
Это отдельная программа на любом языке. Каждое событие приходит строкой JSON на вход,
каждое действие вы печатаете строкой JSON. После печати нужен flush.

PowerShell (Next-Event и Say уже готовы):

$n = 0
while ($true) {
    $e = Next-Event
    if ($e.event -eq 'click') { $n++ }
    Say @{ text = "$n" }
}

Python:

import sys, json
n = 0
for line in sys.stdin:
    e = json.loads(line)
    if e["event"] == "click":
        n += 1
    print(json.dumps({"text": str(n)}), flush=True)

Свои файлы сценарий пусть хранит в подпапке data: за ней панель не следит.
Программы открывайте через open: то, что сценарий запустил сам, закроется вместе с ним.

5. ЕСЛИ СЛОМАЛОСЬ
На островке появится оранжевая точка, в подсказке — причина. Нажатие запускает его снова.
Всё, что сценарий напечатал не в JSON, и все ошибки лежат в журнале: Настройки, Панель задач, Свои островки.

6. ЧУЖИЕ ОСТРОВКИ
Положите папку сюда. Она не запустится, пока вы не посмотрите, что внутри, и не разрешите.
Изменится хоть один файл — вопрос появится снова. Сценарий может делать на компьютере всё то же, что и вы.
)TXT";

const char* const GuideEn = R"TXT(YOUR OWN ISLANDS

An island is a folder next to this file. It holds island.json and, if you need one, a script.
Edit a file and save it: the island updates by itself, nothing to restart.
You can give this text to an AI and ask: "make me an island that…".

1. WITHOUT PROGRAMMING
A single island.json is enough:

{
  "title": "Work",
  "icon": "bolt",
  "text": "Work",
  "tip": "Opens everything for work",
  "on": {
    "click": [
      { "open": "blender.exe" },
      { "waitWindow": "Blender", "timeout": 60 },
      { "open": "https://example.com" }
    ],
    "right": [ { "close": "blender.exe" } ],
    "drop":  [ { "open": "notepad.exe", "args": "{file}" } ]
  }
}

What island.json can contain:
  title    name in lists
  about    description
  icon     a name from the list below, an emoji, or a picture from the folder ("logo.png")
  text     first line, sub: second line, tip: tooltip
  width    width in points, 44 to 320; fits the text if omitted
  on       what to do on an event
  run      script: "main.ps1", "main.py", "main.js", "tool.exe" or ["python", "main.py", "argument"]
  events   extra events to send to the script: ["hover", "drop", "window"]
  every    send a timer event every so many seconds
  answer   treat the script as frozen if it stays silent longer than this many seconds after a click

Icons: {icons}

2. EVENTS
  start    the island appeared
  click    clicked           double   double-clicked
  right    right button (the taskbar menu is then Shift + right button)
  wheel    mouse wheel, delta: 1 or -1
  hover    pointer entered   leave    pointer left
  drop     files dropped, files: list of paths
  timer    every seconds have passed
  menu     an item of your own list was chosen, id and text
  window   the active window changed, exe and title
  track    the music changed, title, artist, playing (needs the Player on the taskbar)
A script always gets start, click, wheel, timer and menu. Ask for the rest in events.

3. ACTIONS
  { "text": "12:40", "sub": "left", "icon": "timer", "tip": "…" }   change the look
  { "bar": 40 }                          bar from 0 to 100; -1 hides it
  { "open": "what", "args": "arguments" } open a program, file, folder or site
  { "close": "notepad.exe" }             close a window by program or part of its title
  { "menu": [ { "text": "Item", "id": "a" }, { "text": "-" }, { "text": "More", "do": [ … ] } ] }
  { "note": "Done" }                     send a reminder to the waiting list
  { "log": "text" }                      write to the log
  { "wait": 2 }                          wait for seconds (in a list of actions)
  { "waitWindow": "Blender", "timeout": 30 }   wait for a window (in a list of actions)
  { "do": [ … ] }                        a list of actions from the script

4. SCRIPT
It is a separate program in any language. Each event arrives as a line of JSON on standard input,
each action is a line of JSON you print. Flush after printing.

PowerShell (Next-Event and Say are built in):

$n = 0
while ($true) {
    $e = Next-Event
    if ($e.event -eq 'click') { $n++ }
    Say @{ text = "$n" }
}

Python:

import sys, json
n = 0
for line in sys.stdin:
    e = json.loads(line)
    if e["event"] == "click":
        n += 1
    print(json.dumps({"text": str(n)}), flush=True)

Keep the script's own files in a data subfolder: the taskbar does not watch it.
Open programs with open: whatever the script starts itself is closed together with it.

5. IF IT BREAKS
An orange dot appears on the island and the tooltip gives the reason. A click starts it again.
Errors and everything printed that is not JSON go to the log: Settings, Taskbar, Your own islands.

6. ISLANDS FROM OTHERS
Put the folder here. It will not run until you have looked inside and allowed it.
If any file changes, you will be asked again. A script can do anything on this computer that you can.
)TXT";
}

int sampleCount() { return 3; }

QString sampleTitle(int i)
{
    return i == 0 ? TXT("Быстрое") : i == 1 ? TXT("Фокус") : i == 2 ? TXT("Время за программой") : QString();
}

QString sampleDesc(int i)
{
    return i == 0   ? TXT("Список своих программ, папок и сайтов. Без программирования")
           : i == 1 ? TXT("Таймер работы: нажатие, колесо и полоска. PowerShell")
           : i == 2 ? TXT("Сколько вы сегодня в каждой программе. PowerShell")
                    : QString();
}

QString create(int sample)
{
    if (sample < 0 || sample >= sampleCount() || onDisk().size() >= 24)
        return {};
    QString name = sampleTitle(sample);
    for (const QChar c : QStringLiteral("\\/:*?\"<>|."))
        name.remove(c);
    const QString base = name;
    for (int n = 2; QFileInfo::exists(root() + QLatin1Char('/') + name); ++n)
        name = base + QLatin1Char(' ') + QString::number(n);
    const QString dir = root() + QLatin1Char('/') + name;
    if (!QDir().mkpath(dir))
        return {};
    QJsonObject o{{"title", name}, {"about", sampleDesc(sample)}};
    QString script;
    const bool ru = russian();
    if (sample == 0)
    {
        o["icon"] = "home";
        o["text"] = name;
        const auto item = [](const QString& text, const QString& open) { return QJsonObject{{"text", text}, {"do", QJsonArray{QJsonObject{{"open", open}}}}}; };
        const QJsonArray menu{item(TXT("Блокнот"), QStringLiteral("notepad.exe")), item(TXT("Загрузки"), QStringLiteral("%USERPROFILE%\\Downloads")), QJsonObject{{"text", "-"}},
                              item(QStringLiteral("Google"), QStringLiteral("https://www.google.com"))};
        o["on"] = QJsonObject{{"click", QJsonArray{QJsonObject{{"menu", menu}}}}};
    }
    else if (sample == 1)
    {
        o["icon"] = "play";
        o["text"] = "25:00";
        o["sub"] = TXT("фокус");
        o["tip"] = TXT("Нажатие — старт и пауза, колесо — минуты");
        o["run"] = "main.ps1";
        o["every"] = 1;
        o["answer"] = 15;
        script = fill(FocusScript, {{QStringLiteral("c1"), ru ? QStringLiteral("Таймер работы. Правьте смело: сохранили файл — островок перезапустился.") : QStringLiteral("Focus timer. Edit freely: save the file and the island restarts.")},
                                    {QStringLiteral("c2"), ru ? QStringLiteral("Next-Event ждёт следующее событие, Say отправляет действие на панель.") : QStringLiteral("Next-Event waits for the next event, Say sends an action to the taskbar.")},
                                    {QStringLiteral("c3"), ru ? QStringLiteral("Колесо меняет время, пока таймер стоит") : QStringLiteral("The wheel changes the time while the timer is stopped")},
                                    {QStringLiteral("work"), TXT("идёт")}, {QStringLiteral("wait"), TXT("фокус")}, {QStringLiteral("done"), TXT("Пора отдохнуть")}});
    }
    else
    {
        o["icon"] = "screen";
        o["text"] = TXT("%1 мин").arg(0);
        o["tip"] = TXT("Нажмите — список за сегодня");
        o["run"] = "main.ps1";
        o["events"] = QJsonArray{"window"};
        o["every"] = 30;
        script = fill(TimeScript, {{QStringLiteral("c1"), ru ? QStringLiteral("Сколько времени сегодня провели в каждой программе. Всё хранится только здесь, в data\\today.json.") : QStringLiteral("Time spent in each program today. Everything stays here, in data\\today.json.")},
                                   {QStringLiteral("c2"), ru ? QStringLiteral("Событие window приходит, когда сменилось активное окно, timer — раз в 30 секунд.") : QStringLiteral("window arrives when the active window changes, timer every 30 seconds.")},
                                   {QStringLiteral("c3"), ru ? QStringLiteral("Не больше минуты за раз: компьютер мог спать") : QStringLiteral("No more than a minute at a time: the computer may have been asleep")},
                                   {QStringLiteral("h"), TXT("%1 ч %2 мин").arg(QStringLiteral("{0}"), QStringLiteral("{1}"))}, {QStringLiteral("m"), TXT("%1 мин").arg(QStringLiteral("{0}"))}});
    }
    if (!save(dir + QStringLiteral("/island.json"), json(o), false) || (!script.isEmpty() && !save(dir + QStringLiteral("/main.ps1"), script, true)))
        return {};
    makeOwn(name);
    guide();
    return name;
}

QString guide()
{
    const QString path = root() + QLatin1Char('/') + (russian() ? QStringLiteral("ИНСТРУКЦИЯ.txt") : QStringLiteral("GUIDE.txt"));
    QDir().mkpath(root());
    save(path, QString::fromUtf8(russian() ? GuideRu : GuideEn).replace(QLatin1String("{icons}"), iconNames().join(QLatin1String(", "))), true);
    return path;
}

QStringList demo()
{
    static QTemporaryDir tmp, side;
    setRoots(tmp.path(), side.path());
    setEnabled(true);
    QStringList out{create(0), create(1), create(2)};
    const auto alien = [](const QString& name, const QString& icon, const QString& script) {
        QDir().mkpath(tmp.path() + QLatin1Char('/') + name);
        save(tmp.path() + QLatin1Char('/') + name + QStringLiteral("/island.json"), json({{"title", name}, {"icon", icon}, {"text", name}, {"run", "main.ps1"}, {"every", 600}}), false);
        save(tmp.path() + QLatin1Char('/') + name + QStringLiteral("/main.ps1"), script, true);
        return name;
    };
    out << alien(TXT("Курс"), QStringLiteral("chart"), QStringLiteral("Say @{ text = 'x' }\n"))
        << alien(TXT("Погода"), QStringLiteral("globe"),
                 QStringLiteral("while ($true) {\n    $e = Next-Event\n    if ($e.event -eq 'timer') {\n        $w = Invoke-RestMethod 'https://example.com/weather'\n        Say @{ text = \"$($w.temp)\"; sub = $w.city }\n    }\n}\n"));
    makeOwn(out[3]);
    rescan();
    setDemoView(out[1], {{}, QStringLiteral("17:42"), TXT("идёт"), QStringLiteral("pause"), {}, 30, 0, false, false});
    setDemoView(out[2], {{}, TXT("%1 ч %2 мин").arg(1).arg(12), QStringLiteral("AfterFX"), QStringLiteral("screen"), {}, -1, 0, false, false});
    setDemoView(out[3], {{}, TXT("Курс"), {}, QStringLiteral("chart"), {}, -1, 0, true, false});
    setDemoView(out[4], {{}, TXT("Погода"), TXT("нужно разрешение"), QStringLiteral("code"), {}, -1, 0, false, true});
    return out;
}

// ---------- самопроверка ----------

int selfTest()
{
    int bad = 0;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
        {
            ++bad;
            fprintf(stderr, "FAIL islands: %s\n", what);
        }
    };
    QTemporaryDir tmp, side;
    setRoots(tmp.path(), side.path());
    const auto put = [&tmp](const QString& name, const QString& file, const QString& text) {
        QDir().mkpath(tmp.path() + QLatin1Char('/') + name);
        return save(tmp.path() + QLatin1Char('/') + name + QLatin1Char('/') + file, text, false);
    };
    const auto until = [](const std::function<bool()>& ok, int ms) {
        QElapsedTimer t;
        t.start();
        while (!ok() && t.elapsed() < ms)
        {
            QEventLoop l;
            QTimer::singleShot(20, &l, &QEventLoop::quit);
            l.exec();
        }
        return ok();
    };

    // Режим выключен — видов нет, но место на панели не теряется
    setEnabled(false);
    const int plain = int(Taskbar::kinds().size());
    const QString first = create(0);
    check(!first.isEmpty() && all().isEmpty() && int(Taskbar::kinds().size()) == plain, "выключенный режим показывает островки");
    const QList<TaskbarItem> placed{{QStringLiteral("clock"), QStringLiteral("clock"), 2}, {kindId(first), kindId(first), 1}, {kindId(QStringLiteral("нет такого")), kindId(QStringLiteral("нет такого")), 1}};
    check(Taskbar::sanitize(placed, true).size() == 2, "место островка при выключенном режиме");
    setEnabled(true);
    const Taskbar::Kind* k = Taskbar::kind(kindId(first));
    check(k && k->title == sampleTitle(0) && int(Taskbar::kinds().size()) == plain + 1, "вид появился");
    check(!exists(QStringLiteral("my:..")) && !exists(QStringLiteral("my:a/b")) && !exists(QStringLiteral("my:")), "имя папки не путь");

    // Образцы читаются и считаются своими; второй с тем же именем не затирает первый
    const QString focus = create(1), time = create(2), again = create(0);
    check(!focus.isEmpty() && !time.isEmpty() && again != first && !again.isEmpty(), "образцы");
    rescan();
    for (const Def& d : all())
        check(d.error.isEmpty() && trust(d.id) == Trust::Own, "образец читается и свой");
    check(QFileInfo(guide()).size() > 2000, "инструкция");
    for (const QString& n : iconNames())
    {
        QImage img(24, 24, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        check(drawIcon(p, QRectF(4, 4, 16, 16), n, {}, Qt::white), "значок");
        p.end();
        bool ink = false;
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 24; ++x)
                ink = ink || qAlpha(img.pixel(x, y)) > 40;
        check(ink, "значок пустой");
    }

    // Ошибка в файле называет строку
    put(QStringLiteral("битый"), QStringLiteral("island.json"), QStringLiteral("{\n \"title\": \"a\",\n \"text\" 5\n}"));
    check(read(tmp.path() + QStringLiteral("/битый")).error.contains(QLatin1Char('3')), "строка ошибки в island.json");

    // Чужой: спросить; разрешили — работает; изменился файл — спросить снова; data не считается
    put(QStringLiteral("чужой"), QStringLiteral("island.json"), QStringLiteral("{\"text\":\"до\",\"run\":\"main.ps1\",\"on\":{\"start\":[{\"sub\":\"сам\"}]}}"));
    put(QStringLiteral("чужой"), QStringLiteral("main.ps1"),
        QStringLiteral("$n=0\nwhile($true){$e=Next-Event\n if($e.event -eq 'click'){$n++; Say @{text=\"привет $n\";bar=50}}\n if($e.event -eq 'wheel'){throw 'сломалось'}\n if($e.event -eq 'menu'){Say @{do=@(@{wait=0.05},@{text=\"$($e.id)\"})}}}"));
    const QString alien = QStringLiteral("чужой");
    rescan();
    check(trust(alien) == Trust::Ask && contents(alien).contains(QStringLiteral("сломалось")), "чужой под вопросом");
    Host* h = Host::get();
    h->sync({alien});
    View v;
    check(h->view(alien, &v) && v.ask && !h->alive(alien) && !h->wants(alien, QStringLiteral("click")), "чужой не запускается без разрешения");
    allow(alien, QStringLiteral("не то"));
    check(trust(alien) == Trust::Ask, "разрешение только на то, что видели");
    allow(alien, fingerprint(alien));
    h->refresh();
    check(h->view(alien, &v) && !v.ask && h->alive(alien), "разрешённый запущен");
    h->click(alien);
    check(until([&] { return h->view(alien, &v) && v.text == QStringLiteral("привет 1") && v.bar == 50; }, 15000), "ответ сценария на нажатие");
    check(v.sub == QStringLiteral("сам"), "действия из island.json вместе со сценарием");
    h->choose(alien, {{"id", "пункт"}});
    check(until([&] { return h->view(alien, &v) && v.text == QStringLiteral("пункт"); }, 8000), "свой список и цепочка с ожиданием");
    h->send(alien, QStringLiteral("wheel"), {{"delta", 1}});
    check(until([&] { return h->view(alien, &v) && v.fault && v.tip.contains(QStringLiteral("сломалось")); }, 8000), "ошибка сценария видна на островке");
    check(until([&] { return h->alive(alien); }, 6000), "упавший поднимается сам");
    QDir().mkpath(tmp.path() + QStringLiteral("/чужой/data"));
    put(QStringLiteral("чужой/data"), QStringLiteral("a.json"), QStringLiteral("{}"));
    check(trust(alien) == Trust::Allowed, "data не меняет разрешения");
    put(alien, QStringLiteral("ещё.txt"), QStringLiteral("x"));
    check(until([&] { return h->view(alien, &v) && v.ask && !h->alive(alien); }, 8000), "изменился файл — остановлен и спрашивает снова");

    // Чужая папка под именем своей: метки нет — не своя
    QFile::remove(tmp.path() + QLatin1Char('/') + first + QStringLiteral("/.own"));
    check(trust(first) == Trust::Ask, "папка с именем своей без метки");

    // Без программы: список по нажатию, поток действий по порядку
    put(again, QStringLiteral("island.json"), QStringLiteral("{\"text\":\"а\",\"on\":{\"click\":[{\"text\":\"б\"},{\"wait\":0.1},{\"text\":\"в\",\"bar\":10}],\"right\":{\"menu\":[{\"text\":\"п\"}]}}}"));
    h->refresh();
    h->sync({again});
    int menus = 0;
    const auto con = QObject::connect(h, &Host::menu, h, [&menus](const QString&, const QJsonArray& a) { menus += int(a.size()); });
    h->click(again);
    check(h->view(again, &v) && v.text == QStringLiteral("б") && v.bar < 0, "первое действие сразу");
    check(until([&] { return h->view(again, &v) && v.text == QStringLiteral("в") && v.bar == 10; }, 3000), "после ожидания — следующее");
    h->send(again, QStringLiteral("right"));
    check(menus == 1 && h->wants(again, QStringLiteral("right")) && !h->wants(again, QStringLiteral("wheel")), "список и нужные события");
    QObject::disconnect(con);

    // Поток сообщений и зависание
    put(QStringLiteral("шум"), QStringLiteral("island.json"), QStringLiteral("{\"run\":\"main.ps1\",\"answer\":1}"));
    put(QStringLiteral("шум"), QStringLiteral("main.ps1"), QStringLiteral("$e=Next-Event\n$e=Next-Event\nif($e.event -eq 'click'){while($true){[Console]::Out.WriteLine('{\"text\":\"1\"}')}}\nStart-Sleep 100"));
    allow(QStringLiteral("шум"), fingerprint(QStringLiteral("шум")));
    h->refresh();
    h->sync({QStringLiteral("шум")});
    h->click(QStringLiteral("шум"));
    check(until([&] { return h->view(QStringLiteral("шум"), &v) && v.fault && !h->alive(QStringLiteral("шум")); }, 15000), "поток сообщений остановлен");
    h->restart(QStringLiteral("шум"));
    h->send(QStringLiteral("шум"), QStringLiteral("wheel"), {{"delta", 1}});
    check(until([&] { return h->view(QStringLiteral("шум"), &v) && v.fault && v.tip == TXT("Не отвечает"); }, 15000), "молчащий остановлен");

    // Настоящий образец отвечает на колесо; убрали с панели — процесса нет
    h->sync({focus});
    h->send(focus, QStringLiteral("wheel"), {{"delta", 1}});
    check(until([&] { return h->view(focus, &v) && v.text == QStringLiteral("30:00"); }, 15000), "образец «Фокус» и колесо");
    h->click(focus);
    check(until([&] { return h->view(focus, &v) && v.icon == QStringLiteral("pause") && v.bar >= 0; }, 8000), "образец «Фокус» идёт");
    h->sync({time});
    check(!h->alive(focus) && h->alive(time), "убранный остановлен");
    h->broadcast(QStringLiteral("window"), {{"exe", "Blender.exe"}, {"title", "x"}});
    check(until([&] { return h->view(time, &v) && v.sub == QStringLiteral("Blender"); }, 15000), "образец «Время за программой»");
    h->sync({});
    check(!h->alive(time), "всё остановлено");
    delete h;
    setEnabled(false);
    setRoots({}, {});
    fprintf(stderr, bad ? "selftest-islands: ОШИБОК %d\n" : "selftest-islands: OK\n", bad);
    return bad ? 1 : 0;
}
}
