// Проверки и выдуманные данные «Сцен»: настоящие окна и файлы пользователя не трогаются
#include "Ask.h"
#include "SceneTile.h"
#include "Scenes.h"
#include "Config.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMouseEvent>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QTemporaryDir>
#include <cstdio>

namespace Scenes
{
namespace
{
    Entry entry(const char* exe, const char* title, QRect rect, const char* monitor = "\\\\.\\DISPLAY1")
    {
        Entry e;
        e.exe = QString::fromLatin1(exe);
        e.title = QString::fromUtf8(title);
        e.rect = rect;
        e.monitor = QString::fromLatin1(monitor);
        e.work = QSize(3440, 1392);
        return e;
    }
    Window window(const Entry& e)
    {
        Window w;
        w.entry = e;
        return w;
    }
}

QList<Window> demoWindows()
{
    const auto make = [](const char* app, const char* title, const char* icon) {
        Window w;
        w.app = QString::fromUtf8(app);
        w.entry.title = QString::fromUtf8(title);
        w.entry.exe = QStringLiteral("demo:") + QLatin1String(icon);
        return w;
    };
    QList<Window> out{make("Редактор", "Проект «Маяк» - Редактор", "code"), make("Дизайн", "Обложка — Дизайн", "design"),
                      make("Браузер", "Справка - Браузер", "browser"), make("Музыка", "Музыка", "music"),
                      make("Диспетчер", "Диспетчер", "files")};
    out.last().admin = true;
    const QRect at[] = {QRect(930, 0, 1590, 1392), QRect(0, 0, 930, 1392), QRect(2520, 0, 920, 696), QRect(2520, 696, 920, 696), QRect(900, 300, 900, 600)};
    for (int i = 0; i < out.size(); ++i)
    {
        out[i].entry.rect = at[i];
        out[i].entry.work = QSize(3440, 1392);
        out[i].entry.monitor = QStringLiteral("demo");
    }
    return out;
}

Item demoScene()
{
    QList<Entry> list;
    for (const Window& w : demoWindows().mid(0, 3))
        list.append(w.entry);
    return makeItem(QStringLiteral("Утро"), list);
}

int selfTest()
{
    int fails = 0;
    const auto check = [&fails](bool ok, const char* what) {
        if (!ok)
        {
            ++fails;
            fprintf(stderr, "FAIL: %s\n", what);
        }
    };

    // плитка: видимый кусок, разные тона у похожих соседей, цвет разноцветного значка
    {
        using namespace SceneTile;
        const QRectF back(0, 0, 100, 60);
        check(visiblePart(back, {}) == back && visiblePart(back, {QRectF(60, 0, 40, 60)}) == QRectF(0, 0, 60, 60), "плитка: видимый кусок окна");
        check(visiblePart(back, {QRectF(-5, -5, 200, 200)}).isEmpty(), "плитка: закрытое окно не рисуется");
        const Tone blue{0.5, 0.15, 265, false}, red{0.5, 0.2, 25, false};
        for (const bool light : {false, true})
        {
            const QList<Tone> f = fills({QRectF(0, 0, 50, 60), QRectF(50, 0, 40, 60), QRectF(90, 0, 30, 60)}, {blue, blue, red}, light);
            check(std::abs(f[0].l - f[1].l) >= 0.06 && f[2].l == f[0].l, "плитка: одинаковые соседи различаются, чужой цвет не трогаем");
        }
        QImage icon(32, 32, QImage::Format_ARGB32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                icon.setPixelColor(x, y, std::hypot(x - 15.5, y - 15.5) < 8 ? QColor(40, 110, 235) : y < 12 ? QColor(220, 50, 40) : x < 16 ? QColor(40, 160, 80) : QColor(250, 200, 30));
        const Tone t = toneOf(icon);
        check(!t.neutral && t.h > 240 && t.h < 280, "плитка: у разноцветного значка решает середина");
        icon.fill(Qt::black);
        check(toneOf(icon).neutral, "плитка: чёрный значок — нейтральный");
        const QColor back2 = toColor({0.627955, 0.257683, 29.2339, false});
        check(back2.red() > 252 && back2.green() < 4 && back2.blue() < 4, "плитка: OKLCH в RGB");
    }
    // время запуска: пишется, переезжает при «Обновить», у другой сцены его нет
    {
        QTemporaryDir dir;
        useRunsFile(dir.filePath(QStringLiteral("w/runs.json")));
        const QDateTime now = QDateTime::currentDateTime();
        const Item one{QStringLiteral("a"), {}, QStringLiteral("one"), {}}, two{QStringLiteral("b"), {}, QStringLiteral("two"), {}};
        check(lastRunText(one).isEmpty(), "запуск: ещё не запускали");
        noteRun(one.args, now);
        check(!lastRunText(one).isEmpty() && lastRunText(two).isEmpty(), "запуск: записан только у своей сцены");
        moveRun(one.args, two.args);
        check(lastRunText(one).isEmpty() && !lastRunText(two).isEmpty(), "запуск: переехал при обновлении сцены");
        const QDateTime noon(QDate(2026, 12, 25), QTime(0, 5));
        check(whenText(noon.addSecs(-600), noon) != whenText(noon, noon) && whenText(noon.addDays(-5), noon) != whenText(noon.addDays(-400), noon), "запуск: сегодня, вчера, дата");
        useRunsFile({});
    }

    // сохранение и чтение
    Entry a = entry("C:/Apps/one.exe", "Окно один", QRect(10, 20, 800, 600));
    a.state = State::Maximized;
    Entry b = entry("C:/Apps/two.exe", "", QRect(-7, 0, 500, 400));
    b.aumid = QStringLiteral("Vendor.App_abc!App");
    b.state = State::Minimized;
    b.restoreMax = true;
    b.dpi = 144;
    const QList<Entry> back = fromArgs(toArgs({a, b}));
    check(back.size() == 2 && back[0].exe == a.exe && back[0].title == a.title && back[0].rect == a.rect && back[0].work == a.work
              && back[0].state == a.state && back[0].monitor == a.monitor,
          "json: первая запись");
    check(back.size() == 2 && back[1].aumid == b.aumid && back[1].rect == b.rect && back[1].dpi == 144 && back[1].restoreMax
              && back[1].state == State::Minimized,
          "json: вторая запись");
    check(fromArgs(QStringLiteral("мусор")).isEmpty() && fromArgs({}).isEmpty(), "json: мусор не читается");

    QList<Entry> titles{a, a, b};
    titles[2].title = QStringLiteral("личное");
    trimTitles(titles);
    check(!titles[0].title.isEmpty() && titles[2].title.isEmpty(), "title: нужен только при нескольких окнах программы");

    // items.json: плитка переживает запись и чтение; «старая версия» знает только name/path/args
    QTemporaryDir dir;
    Config& c = Config::instance();
    c.setFileOverride(dir.filePath(QStringLiteral("items.json")));
    c.layouts() = {Layout{QStringLiteral("Тест"), {}}};
    c.setActiveLayout(0);
    Group g;
    g.tiles().append({makeItem(QStringLiteral("Утро"), {a, b}), TileSize::Medium});
    c.groups().append(g);
    c.save();
    c.load();
    check(!c.groups().isEmpty() && c.groups()[0].tiles().size() == 1 && isScene(c.groups()[0].tiles()[0].item)
              && fromArgs(c.groups()[0].tiles()[0].item.args).size() == 2,
          "items.json: сцена сохраняется");
    check(members(c.groups()[0].tiles()[0].item).size() == 2, "members: две программы");
    check(members(makeItem({}, {a, a})).size() == 1, "members: без повторов");

    // старый файл плиток без сцен
    QFile f(dir.filePath(QStringLiteral("old.json")));
    if (f.open(QIODevice::WriteOnly))
    {
        f.write(R"({"groups":[{"title":"A","tiles":[{"name":"x","path":"C:/x.exe","args":"-k"}]}]})");
        f.close();
    }
    c.setFileOverride(f.fileName());
    c.load();
    check(!c.groups().isEmpty() && c.groups()[0].tiles().size() == 1 && !isScene(c.groups()[0].tiles()[0].item)
              && c.groups()[0].tiles()[0].item.args == QStringLiteral("-k"),
          "items.json: старый файл без сцен");

    // сопоставление: одно окно
    check(match({a}, {window(a)}) == QList<int>{0}, "match: одно окно");
    Entry upper = a;
    upper.exe = QStringLiteral("c:\\apps\\ONE.EXE");
    check(match({upper}, {window(a)}) == QList<int>{0}, "match: регистр и слэши");

    // несколько окон одной программы: по заголовку, затем по месту
    Entry left = entry("C:/Apps/one.exe", "Отчёт - Редактор", QRect(0, 0, 800, 600));
    Entry right = entry("C:/Apps/one.exe", "Смета - Редактор", QRect(1700, 0, 800, 600));
    Entry openRight = left, openLeft = right;
    openRight.rect = right.rect;
    openLeft.rect = left.rect;
    check(match({left, right}, {window(openLeft), window(openRight)}) == QList<int>({1, 0}), "match: по заголовку");
    Entry n1 = left, n2 = right;
    n1.title.clear();
    n2.title.clear();
    check(match({n1, n2}, {window(n2), window(n1)}) == QList<int>({1, 0}), "match: по ближайшему месту");
    check(match({left, right}, {window(left)}) == QList<int>({0, -1}), "match: окон меньше, чем записей");

    // программа без окна
    const Entry other = entry("C:/Apps/other.exe", "", QRect(0, 0, 100, 100));
    check(match({a, other}, {window(a)}) == QList<int>({0, -1}), "match: программа без окна");
    check(toLaunch({a, other, other}, {window(a)}) == QList<int>{1}, "launch: только без окон, один раз");
    {
        // Собранная из списка программ: места нет, окно узнаём по файлу, при смене состава прежние места целы
        Entry listed = fromItem({QStringLiteral("A"), a.exe, {}, {}});
        check(!listed.placed() && sameProgram(listed, a) && toLaunch({listed}, {window(a)}).isEmpty() && toLaunch({listed}, {}) == QList<int>{0},
              "список: открытую не запускаем, закрытую запускаем");
        const QList<Entry> saved = fromArgs(toArgs({listed}));
        check(saved.size() == 1 && !saved[0].placed() && saved[0].exe == a.exe, "список: сохранение и чтение");
        const QList<Entry> now = compose({a, other}, {members(makeItem({}, {a})).value(0)}, {Item{QStringLiteral("N"), QStringLiteral("C:/n/n.exe"), {}, {}}});
        check(now.size() == 2 && now[0].rect == a.rect && now[0].work == a.work && !now[1].placed(), "список: состав изменён, места прежние");
    }
    check(toLaunch({left, right}, {window(left)}).isEmpty(), "launch: открытую второй раз не запускаем");

    // обновившаяся программа
    Entry moved = entry("C:/App/app-1.0.1/x.exe", "", QRect(0, 0, 100, 100));
    Entry now = moved;
    now.exe = QStringLiteral("C:/App/app-1.0.2/x.exe");
    check(!sameProgram(moved, now), "program: разные пути — разные программы");
    moved.gone = true;
    check(sameProgram(moved, now), "program: старого файла нет — по имени");

    // место
    const Monitor main{QStringLiteral("\\\\.\\DISPLAY1"), QRect(0, 0, 3440, 1440), QRect(0, 0, 3440, 1392), 96, true};
    const Monitor second{QStringLiteral("\\\\.\\DISPLAY2"), QRect(3440, 0, 1920, 1080), QRect(3440, 0, 1920, 1032), 144, false};
    Entry p = entry("C:/Apps/one.exe", "", QRect(100, 50, 800, 600));
    check(place(p, {main, second}).rect == QRect(100, 50, 800, 600), "place: тот же экран");
    p.rect = QRect(-40, 0, 900, 700);
    check(place(p, {main, second}).rect == QRect(-40, 0, 900, 700), "place: тот же экран — как было, даже за краем");
    p.monitor = second.name;
    p.work = second.work.size();
    p.dpi = 144;
    p.rect = QRect(150, 300, 960, 600);
    check(place(p, {main, second}).rect == QRect(3590, 300, 960, 600), "place: второй экран");
    Spot s = place(p, {main});
    check(s.monitor == 0 && s.rect == QRect(100, 200, 640, 400), "place: экран пропал — основной, размер по масштабу");
    p = entry("C:/Apps/one.exe", "", QRect(2600, 900, 840, 492));
    Monitor small = main;
    small.full = QRect(0, 0, 1920, 1080);
    small.work = QRect(0, 0, 1920, 1032);
    s = place(p, {small});
    check(small.work.contains(s.rect) && s.rect.size() == QSize(840, 492), "place: меньше экран — внутри рабочей области");
    p.rect = QRect(0, 0, 3440, 1392);
    Monitor big = small;
    big.dpi = 144;
    s = place(p, {big});
    check(s.rect == big.work, "place: не больше рабочей области при другом DPI");
    check(place(p, {}).monitor < 0, "place: экранов нет");

    check(waitSeconds(QStringLiteral("C:/x/UnrealEditor.exe")) > waitSeconds(QStringLiteral("C:/x/one.exe"))
              && waitSeconds(QStringLiteral("C:/x/one.exe")) == 60,
          "wait: Unreal ждём дольше");

    // диалог: клик и по галочке, и по остальной строке переключает ровно один раз
    {
        Ask::Window dlg(nullptr, QString());
        dlg.setAttribute(Qt::WA_DontShowOnScreen);
        buildDialog(dlg, QStringLiteral("Сцена"), demoWindows(), {});
        dlg.show();
        QApplication::processEvents();
        auto* list = dlg.findChild<QListWidget*>(QStringLiteral("sceneWindows"));
        const auto click = [list](const QPoint& pos) {
            for (const QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
            {
                QMouseEvent e(t, pos, list->viewport()->mapToGlobal(pos), Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(list->viewport(), &e);
            }
        };
        const QRect row = list->visualItemRect(list->item(0));
        QStyleOptionViewItem opt;
        opt.initFrom(list);
        opt.rect = row;
        opt.features = QStyleOptionViewItem::HasCheckIndicator;
        const QRect box = list->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &opt, list);
        const Qt::CheckState was = list->item(0)->checkState();
        click(box.center());
        check(list->item(0)->checkState() != was, "dialog: клик по галочке");
        QApplication::processEvents();
        click(QPoint(row.left() + 150, row.center().y()));
        check(list->item(0)->checkState() == was, "dialog: клик по строке");
    }

    // «Обновить сцену»: закрытая сейчас программа остаётся в сцене
    {
        const QList<Window> open = demoWindows();
        const QList<Entry> preset = {open[0].entry, entry("C:/Apps/closed.exe", "", QRect(10, 20, 300, 200))};
        Ask::Window dlg(nullptr, QString());
        buildDialog(dlg, QStringLiteral("Сцена"), open, preset);
        const QList<Entry> got = chosen(dlg, open, preset);
        check(got.size() == 2 && got.last().exe == preset.last().exe && got.last().rect == preset.last().rect, "dialog: закрытая программа потерялась");
    }

    if (!fails)
        fprintf(stderr, "selftest-scenes: OK\n");
    return fails ? 1 : 0;
}
}
