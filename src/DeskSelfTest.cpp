#include "DeskLayer.h"
#include "WidgetFlyout.h"

#include <QApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QStyleHints>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cstdio>

#include "Config.h"
#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"

namespace
{
int g_fails = 0;

void check(bool ok, const char* what)
{
    if (!ok)
    {
        ++g_fails;
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

void mouse(QWidget* w, QEvent::Type type, const QPoint& local, const QPoint& global, Qt::MouseButton button, Qt::MouseButtons buttons)
{
    QMouseEvent e(type, QPointF(local), QPointF(global), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}

void drag(QWidget* w, const QPoint& to)
{
    const QPoint grab(60, 15), from = w->pos() + grab, at = to + grab;
    mouse(w, QEvent::MouseButtonPress, grab, from, Qt::LeftButton, Qt::LeftButton);
    mouse(w, QEvent::MouseMove, grab, from + QPoint(40, 40), Qt::NoButton, Qt::LeftButton);
    mouse(w, QEvent::MouseMove, grab, at, Qt::NoButton, Qt::LeftButton);
    mouse(w, QEvent::MouseButtonRelease, grab, at, Qt::LeftButton, Qt::NoButton);
}

QJsonObject root(const QString& file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

QJsonObject saved(const QString& file, const QString& id)
{
    for (const QJsonValue& v : root(file)[QStringLiteral("desktopWidgets")].toArray())
        if (v[QStringLiteral("id")].toString() == id)
            return v.toObject();
    return {};
}

void logicChecks()
{
    DeskItem i;
    i.id = QStringLiteral("clock");
    i.screen = QStringLiteral("A|1");
    i.pos = {30, 40};
    i.size = {300, 200};
    i.top = i.fixed = true;
    i.primary = false;
    check(DeskItem::fromJson(i.toJson()) == i, "запись: туда и обратно без потерь");

    using S = DeskLayer::ScreenKey;
    const QList<S> two{{QStringLiteral("B|2"), true}, {QStringLiteral("A|1"), false}};
    check(DeskLayer::screenFor(i, two) == 1, "монитор: находит свой, а не основной");
    check(DeskLayer::screenFor(i, {S{QStringLiteral("B|2"), true}}) == -1, "монитор: второй отключён — виджет спрятан");
    i.primary = true;
    check(DeskLayer::screenFor(i, {S{QStringLiteral("C|3"), true}}) == 0, "монитор: основной заменили — виджет на новом основном");

    using Id = DeskLayer::ScreenId;
    const QStringList keys = DeskLayer::screenKeys({Id{QStringLiteral("M"), {}, {1920, 0}}, Id{QStringLiteral("M"), {}, {0, 0}}, Id{QStringLiteral("N"), QStringLiteral("7"), {3840, 0}}});
    check(keys == QStringList{QStringLiteral("M|#2"), QStringLiteral("M|"), QStringLiteral("N|7")}, "мониторы: два одинаковых различаются, ключ единственного прежний");

    using Z = DeskLayer::ZWindow;
    const QRect a(100, 100, 300, 200), b(900, 100, 300, 200);
    check(DeskLayer::coveredCards({Z{{0, 0, 1000, 800}}, Z{a, 0}, Z{b, 1}}, 2) == QList<bool>({true, false}), "сон: закрыта целиком — спит, виден край — нет");
    check(DeskLayer::coveredCards({Z{{0, 0, 250, 800}}, Z{{250, 0, 400, 800}}, Z{a, 0}}, 1) == QList<bool>({true}), "сон: закрыта двумя окнами вместе");
    check(DeskLayer::coveredCards({Z{a, 0}, Z{{0, 0, 1000, 800}}}, 1) == QList<bool>({false}), "сон: окно ниже карточки её не закрывает");

    const QRect scr(1920, 0, 1920, 1080), avail(1920, 0, 1920, 1030);
    check(DeskLayer::placeOn({100, 50}, {300, 200}, scr, avail) == QRect(2020, 50, 300, 200), "место: от угла своего монитора");
    check(avail.contains(DeskLayer::placeOn({5000, 5000}, {300, 200}, scr, avail)) && avail.contains(DeskLayer::placeOn({-900, -900}, {300, 200}, scr, avail)),
          "место: за край монитора не уходит");
    check(avail.contains(DeskLayer::placeOn({0, 0}, {3000, 3000}, scr, avail)), "место: больше монитора — ужимается");

    QList<QRect> busy;
    bool clean = true;
    for (int k = 0; k < 12; ++k)
    {
        const QSize sz(260 + (k % 3) * 40, 180 + (k % 4) * 60);
        const QRect r(DeskLayer::freeSpot(avail, sz, busy), sz);
        clean = clean && avail.contains(r);
        for (const QRect& b : busy)
            clean = clean && !b.intersects(r);
        busy << r;
    }
    check(clean, "свободное место: 12 виджетов не перекрылись и на экране");
    check(DeskLayer::freeSpot(avail, {300, 200}, {}) == QPoint(avail.right() + 1 - 24 - 300, 24), "свободное место: первый — в правом верхнем углу");
    check(avail.contains(QRect(DeskLayer::freeSpot(avail, {300, 200}, {avail}), QSize(300, 200))), "свободное место: стол занят — всё равно на экране");

    const QRect menu(1000, 600, 900, 500), column(690, 600, 300, 400);
    check(!DeskLayer::farFromMenu(QRect(700, 620, 280, 300), {menu}) && !DeskLayer::farFromMenu(QRect(560, 620, 280, 300), {menu}), "вытаскивание: рядом с меню — не стол");
    check(DeskLayer::farFromMenu(QRect(550, 620, 280, 300), {menu}) && DeskLayer::farFromMenu(QRect(1200, 100, 280, 300), {menu}), "вытаскивание: далеко вбок или вверх — стол");
    check(!DeskLayer::farFromMenu(QRect(400, 620, 280, 300), {menu, column}), "вытаскивание: рядом с колонкой виджетов — не стол");

    check(DeskLayer::looksRow(48, 300) && DeskLayer::looksRow(170, 300) && !DeskLayer::looksRow(180, 300) && !DeskLayer::looksRow(62, 40), "тянут за угол: строка до середины, дальше карточка");
    i.placed = false;
    i.row = true;
    check(!i.toJson().toObject().contains(QStringLiteral("x")) && !DeskItem::fromJson(i.toJson()).placed && DeskItem::fromJson(i.toJson()).row, "запись: место ещё не выбрано, вид — строка");
    for (const char* isl : {"clock", "zones", "energy", "player", "timer", "notes", "sysmon", "ailimits"})
        check(DeskLayer::allowed(DeskLayer::widgetForIsland(QLatin1String(isl))), isl);
    check(DeskLayer::widgetForIsland(QStringLiteral("tray")).isEmpty() && DeskLayer::widgetForIsland(QStringLiteral("mic")).isEmpty(), "трей и микрофон с панели не вытащить");

    const QRectF mon(0, 0, 3440, 1440);
    check(DeskLayer::wallpaperRect(4, {3840, 2400}, mon, mon).contains(mon), "обои: «заполнение» закрывает экран");
    check(mon.contains(DeskLayer::wallpaperRect(3, {3840, 2400}, mon, mon)), "обои: «по размеру» не вылезает");
    check(DeskLayer::wallpaperRect(2, {100, 100}, mon, mon) == mon, "обои: «растянуть» — ровно экран");
    check(DeskLayer::wallpaperRect(0, {1000, 400}, mon, mon) == QRectF(1220, 520, 1000, 400), "обои: «по центру» — в своём размере");
}
}

int runDeskSelfTest(const QString& shotsDir)
{
    QStandardPaths::setTestModeEnabled(true);
    qputenv("STARTMENU_NO_MEDIA", "1");
    QTemporaryDir tmp;
    const QString file = tmp.filePath(QStringLiteral("settings.json"));
    qputenv("STARTMENU_SETTINGS_FILE", file.toUtf8());
    Config::instance().setFileOverride(tmp.filePath(QStringLiteral("items.json")));

    logicChecks();

    Settings& s = Settings::get();
    s = Settings();
    s.effect = Settings::Effect::None;
    s.snapWidgets = false;
    s.save();
    s.apply();
    check(!root(file).contains(QStringLiteral("desktopWidgets")), "файл: пустой стол лишнего не пишет");
    check(!DeskLayer::allowed(QStringLiteral("mic")) && !DeskLayer::allowed(QStringLiteral("nope")), "микрофон и неизвестные — нельзя");

    const QString id = QStringLiteral("clock");
    const QPoint origin = QGuiApplication::primaryScreen()->geometry().topLeft();
    {
        DeskLayer desk(nullptr, DeskLayer::Mode::Offscreen);
        desk.toggle(id, nullptr);
        WidgetBase* w = desk.widget(id);
        check(w && w->isVisible() && s.onDesktop(id) && s.wantsStandby(), "положить: виджет есть и записан");
        if (!w)
            return 1;
        check(s.widgetCfg(id).mode == 0, "положить: место у меню не тронуто");
        check(w->styleSheet().contains(QStringLiteral("QMenu")), "меню карточки оформлено как остальные");

        const QRect at = desk.dropRect(id, origin + QPoint(120, 90), origin + QPoint(130, 100));
        check(at.topLeft() == origin + QPoint(120, 90) && at.size() == w->size(), "вытащить: рамка размером с карточку");
        desk.put(id, at);
        check(s.desktopWidgets.size() == 1 && w->geometry() == at, "вытащить ещё раз: та же карточка переехала, второй нет");
        check(!desk.dropRect(QStringLiteral("mic"), origin, origin).isValid(), "вытащить микрофон нельзя");

        drag(w, origin + QPoint(400, 300));
        QJsonObject o = saved(file, id);
        check(w->pos() == origin + QPoint(400, 300) && o[QStringLiteral("x")].toInt() == 400 && o[QStringLiteral("y")].toInt() == 300, "перетащили: место записано");
        check(!o.contains(QStringLiteral("w")), "перетащили: размер остался «по содержимому»");

        s.desktopWidgets[0].fixed = true;
        s.save();
        desk.reload();
        drag(w, origin + QPoint(700, 500));
        check(w->pos() == origin + QPoint(400, 300), "«не двигать»: стоит на месте");
        s.desktopWidgets[0].fixed = false;
        s.desktopWidgets[0].size = {360, 400};
        s.save();
        desk.reload();
        check(w->size() == QSize(360, 400), "свой размер применился");

        // Спит: ни одной перерисовки; перечитанные настройки не будят; проснулся — часы снова идут
        {
            struct Paints : QObject
            {
                int n = 0;
                bool eventFilter(QObject*, QEvent* e) override
                {
                    n += e->type() == QEvent::Paint;
                    return false;
                }
            } paints;
            wait(700);   // доиграть появление
            w->setAsleep(true);
            w->setAsleep(true);
            wait(100);
            w->installEventFilter(&paints);
            wait(2300);
            check(paints.n == 0, "сон: закрытая карточка не перерисовывается");
            w->setAsleep(false);
            wait(2300);
            check(paints.n >= 2 && !w->isAsleep(), "сон: открыли — часы идут");
            w->removeEventFilter(&paints);
        }

        // Окошко над островком: тот же виджет, с заголовком и своими данными
        for (const char* what : {"energy", "sysmon"})
        {
            WidgetFlyout fly{TaskbarLook{}, QString::fromLatin1(what)};
            WidgetBase* in = fly.widget();
            check(in && in->isDocked() && in->titleFits() && in->geometry() == fly.islandRect() && in->size() == in->defaultSize(), what);
            if (in && !in->hasOwnTitle())
                check(in->titleH() == WidgetBase::TitleH, "в окошке у виджета есть заголовок");
        }

        // Строка и обратно: ширина по содержимому, размер карточки помнится
        s.desktopWidgets[0].row = true;
        s.save();
        desk.reload();
        check(w->isRow() && w->height() == WidgetBase::RowHeight && w->width() == w->rowSize().width() && w->pos() == origin + QPoint(400, 300), "строка: высота как у островка, место то же");
        const QPoint corner(w->width() - 3, w->height() - 3), from = w->mapToGlobal(corner);
        mouse(w, QEvent::MouseButtonPress, corner, from, Qt::LeftButton, Qt::LeftButton);
        mouse(w, QEvent::MouseMove, corner, from + QPoint(250, 350), Qt::NoButton, Qt::LeftButton);
        check(!w->isRow(), "потянули строку за угол — под рукой уже карточка");
        mouse(w, QEvent::MouseButtonRelease, corner, from + QPoint(250, 350), Qt::LeftButton, Qt::NoButton);
        check(!saved(file, id).contains(QStringLiteral("row")) && w->height() == saved(file, id)[QStringLiteral("h")].toInt(), "отпустили — карточка записана");
        const QPoint c2(w->width() - 3, w->height() - 3), f2 = w->mapToGlobal(c2);
        mouse(w, QEvent::MouseButtonPress, c2, f2, Qt::LeftButton, Qt::LeftButton);
        mouse(w, QEvent::MouseMove, c2, f2 - QPoint(100, w->height() - 60), Qt::NoButton, Qt::LeftButton);
        mouse(w, QEvent::MouseButtonRelease, c2, f2 - QPoint(100, w->height() - 60), Qt::LeftButton, Qt::NoButton);
        check(w->isRow() && saved(file, id)[QStringLiteral("row")].toBool() && w->height() == WidgetBase::RowHeight, "сжали карточку — снова строка");
        s.desktopWidgets[0].row = false;
        s.desktopWidgets[0].size = {360, 400};
        s.save();
        desk.reload();
        check(!w->isRow() && w->size() == QSize(360, 400), "обратно в карточку: прежний размер");

        const auto click = [&](const QPoint& at, bool twice) {
            for (int i = 0; i < (twice ? 2 : 1); ++i)
            {
                QWidget* under = w->childAt(at);   // строку рисует и слушает накладка
                if (!under)
                    under = w;
                const QPoint g = w->mapToGlobal(at);
                mouse(under, i ? QEvent::MouseButtonDblClick : QEvent::MouseButtonPress, at, g, Qt::LeftButton, Qt::LeftButton);
                mouse(under, QEvent::MouseButtonRelease, at, g, Qt::LeftButton, Qt::NoButton);
                wait(30);
            }
        };
        click(QPoint(60, 18), true);
        wait(50);
        check(w->isRow() && saved(file, id)[QStringLiteral("row")].toBool(), "щелчок по заголовку, даже двойной, — строка");
        wait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        click(QPoint(60, 36), false);
        wait(50);
        check(!w->isRow() && w->size() == QSize(360, 400), "щелчок по строке — прежняя карточка");

        // С панели: другой процесс только пишет, меню перечитывает
        const QPoint spot = origin + QPoint(500, 200);
        DeskLayer::storeRow(id, &spot);
        desk.reload();
        check(DeskLayer::isStored(id) && s.desktopWidgets.size() == 1 && w->isRow() && w->pos() == spot, "с панели: строка там, где отпустили");
        DeskLayer::storeRow(QStringLiteral("energy"), nullptr);
        desk.reload();
        const WidgetBase* e2 = desk.widget(QStringLiteral("energy"));
        check(e2 && e2->isVisible() && e2->isRow() && !e2->geometry().intersects(w->geometry()) && saved(file, QStringLiteral("energy")).contains(QStringLiteral("x")), "из меню панели: место выбрано и записано");
        DeskLayer::removeStored(QStringLiteral("energy"));
        desk.reload();
        // Из настроек: карточкой, место выбирает меню
        DeskItem fresh;
        fresh.id = QStringLiteral("sysmon");
        fresh.placed = false;
        s.desktopWidgets.append(fresh);
        s.save();
        desk.reload();
        const WidgetBase* m2 = desk.widget(fresh.id);
        check(m2 && m2->isVisible() && !m2->isRow() && m2->size() == m2->defaultSize() && !m2->geometry().intersects(w->geometry()), "из настроек: карточка на свободном месте");
        DeskLayer::removeStored(fresh.id);
        desk.reload();
        check(!DeskLayer::isStored(QStringLiteral("energy")) && !desk.widget(QStringLiteral("energy")), "убрать из меню панели");
        s.desktopWidgets[0].row = false;
        s.desktopWidgets[0].pos = {400, 300};
        s.save();
        desk.reload();

        s.desktopWidgets[0].screen = QStringLiteral("нет такого");
        s.desktopWidgets[0].primary = false;
        s.save();
        desk.reload();
        check(!w->isVisible() && s.onDesktop(id), "монитор отключён: спрятан, запись цела");
        s.desktopWidgets[0].primary = true;
        s.save();
        desk.reload();
        check(w->isVisible() && w->pos() == origin + QPoint(400, 300), "монитор вернулся: на прежнем месте");
    }
    {
        DeskLayer desk(nullptr, DeskLayer::Mode::Offscreen);   // «перезапуск»
        s.load();
        desk.reload();
        const WidgetBase* w = desk.widget(id);
        check(w && w->pos() == origin + QPoint(400, 300) && w->size() == QSize(360, 400), "перезапуск: место и размер прежние");
        desk.toggle(id, nullptr);
        wait(600);
        check(!desk.widget(id) && !s.onDesktop(id) && !root(file).contains(QStringLiteral("desktopWidgets")), "убрать: нет ни виджета, ни записи");

        // Каждый виджет живёт без окна меню: создаётся, рисуется, убирается
        QList<QPixmap> shots;
        for (const WidgetInfo& i : WidgetRegistry::all())
            if (DeskLayer::allowed(i.id))
                desk.toggle(i.id, nullptr);
        wait(500);
        bool all = true;
        for (const WidgetInfo& i : WidgetRegistry::all())
            if (DeskLayer::allowed(i.id))
            {
                WidgetBase* x = desk.widget(i.id);
                all = all && x && x->isVisible();
                if (x)
                    shots << x->grab();
            }
        for (DeskItem& i : s.desktopWidgets)
            i.row = true;
        s.save();
        desk.reload();
        wait(300);
        for (const DeskItem& i : std::as_const(s.desktopWidgets))
        {
            WidgetBase* x = desk.widget(i.id);
            check(x && x->isRow() && x->height() == WidgetBase::RowHeight && x->width() >= 64, "каждый виджет показывается строкой");
            if (x)
                shots << x->grab();
        }
        check(all, "все виджеты ложатся на стол");
        if (!shotsDir.isEmpty())
        {
            QImage sheet(1800, 1400, QImage::Format_RGB32);
            sheet.fill(QColor(70, 90, 110));
            QPainter p(&sheet);
            int x = 16, y = 16, h = 0;
            for (const QPixmap& pm : std::as_const(shots))
            {
                const QSize z = pm.deviceIndependentSize().toSize();
                if (x + z.width() > 1784)
                {
                    x = 16;
                    y += h + 16;
                    h = 0;
                }
                p.drawPixmap(x, y, pm);
                x += z.width() + 16;
                h = std::max(h, z.height());
            }
            p.end();
            sheet.save(shotsDir + QStringLiteral("/desk.png"));
        }
        for (const WidgetInfo& i : WidgetRegistry::all())
            if (s.onDesktop(i.id))
                desk.toggle(i.id, nullptr);
        wait(600);
        check(s.desktopWidgets.isEmpty(), "все виджеты убираются");
    }
    if (g_fails == 0)
        printf("selftest-desk: OK\n");
    fflush(stdout);
    fflush(stderr);
    return g_fails ? 1 : 0;
}
