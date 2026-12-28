// --selftest-fold, вторая часть: квадратики свёрнутых виджетов — раскладка, полёт, двойной щелчок, вытеснение, сохранение.
#include "FoldSelfTest.h"

#include "AudioControl.h"
#include "Config.h"
#include "FloatingPanel.h"
#include "FoldTiles.h"
#include "Settings.h"
#include "StartWindow.h"
#include "Theme.h"
#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"
#include "Workspace.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QWindow>
#include <cstdio>

namespace
{
int g_fails = 0;

void check(bool ok, const QString& what)
{
    if (!ok)
    {
        ++g_fails;
        fprintf(stderr, "FAIL: %s\n", qPrintable(what));
    }
}

void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// Нажатие через окно, как настоящая мышь
void press(QWidget* w, const QPoint& local, const QPoint& move = {}, Qt::MouseButton button = Qt::LeftButton)
{
    const QPoint global = w->mapToGlobal(local);
    const auto send = [&](QEvent::Type type, const QPoint& d, Qt::MouseButton b, Qt::MouseButtons bs) {
        const QPoint in = w->window()->mapFromGlobal(global + d);
        QMouseEvent e(type, QPointF(in), QPointF(in), QPointF(global + d), b, bs, Qt::NoModifier);
        if (QWindow* win = w->window()->windowHandle())
            QCoreApplication::sendEvent(win, &e);
    };
    send(QEvent::MouseButtonPress, {}, button, button);
    if (!move.isNull())
        send(QEvent::MouseMove, move, Qt::NoButton, button);
    send(QEvent::MouseButtonRelease, move, button, Qt::NoButton);
}

QJsonObject saved(const QString& file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

bool savedFolded(const QString& file, const QString& id)
{
    return saved(file)[QStringLiteral("widgets")].toObject()[id].toObject()[QStringLiteral("collapsed")].toBool();
}

// Чистая раскладка: 1920 и 3440, низкое и высокое меню, 1 и 12 свёрнутых, над и под, панель плеера и свободный виджет
void placementChecks()
{
    using namespace FoldLayout;
    check(rowsFor(0, 0, 640) == 0 && rowsFor(1, 0, 640) == 1 && rowsFor(12, 0, 640) == 2 && rowsFor(6, 6, 1448) == 1, QStringLiteral("число рядов"));
    int cases = 0;
    for (const QRect& area : {QRect(0, 0, 1920, 1032), QRect(0, 0, 3440, 1392), QRect(-1920, 40, 1920, 1000)})
        for (const int wide : {600, 1448})
            for (const bool high : {false, true})
                for (const bool below : {false, true})
                    for (const QPoint& n : {QPoint(1, 0), QPoint(0, 1), QPoint(12, 0), QPoint(6, 6), QPoint(11, 1)})
                        for (const int obstacle : {0, 1, 2})
                        {
                            constexpr int margin = 12;
                            const int full = area.height() - 2 * margin;
                            const int h = high ? full : 471;
                            const QRect base(area.x() + (area.width() - wide) / 2, area.y() + area.height() - margin - h, wide, h);
                            const int rows = rowsFor(n.x(), n.y(), wide);
                            const QRect menu = menuWithRow(base, area, rows, below, margin);
                            QList<QRect> busy;
                            if (obstacle == 1 && !below)   // панель плеера, если помещается вместе с рядом
                            {
                                const QRect player(menu.x(), menu.y() - 10 - 150, wide, 150);
                                if (player.y() - reserve(rows) >= area.y() + 4)
                                    busy << player;
                            }
                            if (obstacle == 2)   // свободный виджет у левого угла
                                busy << (below ? QRect(menu.x() - 40, menu.y() + menu.height() + 4, 150, 40) : QRect(menu.x() - 40, menu.y() - 120, 300, 110));
                            const Cells c = place(menu, area, below, n.x(), n.y(), busy);
                            const QString name = QStringLiteral("%1x%2 меню %3x%4 %5 %6+%7 помеха %8")
                                                     .arg(area.width()).arg(area.height()).arg(wide).arg(h)
                                                     .arg(below ? QStringLiteral("под") : QStringLiteral("над")).arg(n.x()).arg(n.y()).arg(obstacle);
                            ++cases;
                            check(menu.x() == base.x() && menu.width() == base.width(), name + QStringLiteral(": меню сдвинулось вбок"));
                            check(area.adjusted(0, margin, 0, 0).contains(menu), name + QStringLiteral(": меню за краем"));
                            check(below || high || menu == base, name + QStringLiteral(": «над» двигает меню"));
                            check(!below || menu.y() + menu.height() == base.y() + base.height() - rows * 56, name + QStringLiteral(": подъём не на высоту ряда"));
                            check(c.left.size() == n.x() && c.right.size() == n.y(), name + QStringLiteral(": число квадратиков"));
                            const QList<QRect> all = c.left + c.right;
                            for (int i = 0; i < all.size(); ++i)
                            {
                                check(area.contains(all[i]), name + QStringLiteral(": квадратик за рабочей областью"));
                                check(!all[i].intersects(menu), name + QStringLiteral(": квадратик на меню"));
                                // Помеха во всю ширину экрана не бывает: у узкого меню с 12 свёрнутыми обойти её может быть негде
                                if (obstacle == 1 || (obstacle == 2 && all.size() == 1))
                                    for (const QRect& b : busy)
                                        check(!all[i].intersects(b), name + QStringLiteral(": квадратик на занятом месте"));
                                for (int k = i + 1; k < all.size(); ++k)
                                    check(!all[i].intersects(all[k]), name + QStringLiteral(": квадратики друг на друге"));
                            }
                        }
    check(cases == 360, QStringLiteral("перебор раскладок"));

    // Нижняя строка: справа налево, лишнее — в «⋯», левее предела ничего
    for (const int n : {1, 3, 12})
    {
        const Chips c = chips(n, 324, 520, 572);
        check(c.more.isNull() == (n <= 3), QStringLiteral("«⋯» только когда не поместились: %1").arg(n));
        const int right = c.more.isNull() ? c.cells.last().x() + c.cells.last().width() : c.more.x() + c.more.width();
        check(right == 520 && (c.cells.isEmpty() ? c.more.x() : c.cells.first().x()) >= 324, QStringLiteral("кнопки в своих пределах: %1").arg(n));
        for (const QRect& r : c.cells)
            check(r.height() >= 28, QStringLiteral("цель кнопки не ниже 28 px"));
    }
    check(chips(5, 500, 520, 0).cells.isEmpty() && chips(5, 500, 520, 0).more.isValid(), QStringLiteral("совсем нет места — одна «⋯»"));
}

struct Setup
{
    QStringList left, right;
    int place = 0;
    QStringList folded;
};

void apply(const Setup& u)
{
    Settings& s = Settings::get();
    s = Settings();
    s.effect = Settings::Effect::None;
    s.mediaPlayer = 0;
    s.widgetFold = u.place;
    for (const WidgetInfo& info : WidgetRegistry::all())
        s.editWidget(info.id).mode = 0;
    for (const QString& id : u.left)
        s.editWidget(id).mode = 1;
    for (const QString& id : u.right)
        s.editWidget(id).mode = 2;
    for (const QString& id : u.folded)
        s.editWidget(id).collapsed = true;
    s.save();
    s.apply();
}

const QString Mixer = QStringLiteral("mixer"), Monitor = QStringLiteral("sysmon"), Clock = QStringLiteral("clock"), Notes = QStringLiteral("notes");

void flightChecks(const QString& file, const QRect& menu, int place)
{
    const QString at = QStringLiteral("место %1: ").arg(place);
    const bool below = place == FoldLayout::Below, status = place == FoldLayout::Status;
    apply({{Mixer, Clock}, {}, place, {}});
    const QRect first = menu;
    QRect tile;
    {
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.layoutWidgetsForTest(menu);
        WidgetBase* a = w.widgetForTest(Mixer);
        WidgetBase* b = w.widgetForTest(Clock);
        wait(500);
        const QRect home = a->geometry(), low = b->geometry();
        const QPoint header(60, 17), global = a->mapToGlobal(header);

        press(a, header, QPoint(4, 3));   // дрогнула рука: меньше 10 px — всё ещё нажатие
        FoldFlight* f = w.flightForTest(Mixer);
        check(f && f->flying() && f->folding(), at + QStringLiteral("нажатие на заголовок запускает полёт"));
        check(b->geometry() == low || status || !b->isVisible(), at + QStringLiteral("сосед едет, а не прыгает: %1 вместо %2").arg(b->y()).arg(low.y()));
        check(!a->isVisible() && a->isTiled(), at + QStringLiteral("окно виджета спрятано"));
        check(savedFolded(file, Mixer), at + QStringLiteral("свёрнутость записана"));
        if (!f)
            return;
        // Второй щелчок двойного клика: на месте заголовка теперь подъехавший сосед
        press(f, f->mapFromGlobal(global));
        check(f->folding() && f->flying(), at + QStringLiteral("второй щелчок не развернул карточку"));
        w.toggleFold(Clock, global);
        check(!savedFolded(file, Clock) && !b->isTiled(), at + QStringLiteral("второй щелчок не свернул соседа"));
        wait(120);
        const QRectF mid = f->current();
        check(mid.width() < home.width() && mid.width() > 48, at + QStringLiteral("на полпути размер между виджетом и квадратиком"));

        // Передумали: разворот с того же места
        w.toggleFold(Mixer);
        check(f->flying() && !f->folding() && std::abs(f->current().width() - mid.width()) < 40, at + QStringLiteral("прерывание — с того же места"));
        wait(450);
        check(a->isVisible() && !a->isVeiled() && a->geometry() == home && b->geometry() == low, at + QStringLiteral("раскрытый на прежнем месте, сосед тоже"));
        check(!savedFolded(file, Mixer) && w.geometry() == first, at + QStringLiteral("меню на прежнем месте"));

        w.toggleFold(Mixer);
        wait(450);
        FoldRow* row = w.foldRowForTest();
        tile = row ? row->tileRect(Mixer) : QRect();
        check(row && row->tile(Mixer) && !row->tile(Mixer)->isHidden(), at + QStringLiteral("квадратик на месте"));
        check(b->geometry().topLeft() == QPoint(low.x(), w.geometry().y()), at + QStringLiteral("сосед подтянулся"));
        check(w.geometry().x() == first.x(), at + QStringLiteral("меню осталось по центру"));
        if (below)
            check(w.geometry() == first.translated(0, -56) && tile.topLeft() == QPoint(first.x(), first.bottom() + 1 - 48), at + QStringLiteral("меню поднялось на ряд"));
        else if (status)
            check(w.geometry() == first && first.contains(tile), at + QStringLiteral("кнопка внутри нижней строки"));
        else
            check(w.geometry() == first && tile.topLeft() == QPoint(first.x(), first.y() - 56), at + QStringLiteral("меню стоит, квадратик над углом"));

        // Клавиатура: по кругу попадаем на квадратик, Enter раскрывает, выбор едет вместе с виджетом
        w.setFoldFocus({});
        for (int i = 0; i < 4 && w.foldFocus() != Mixer; ++i)
            w.cycleFoldFocus(1);
        check(w.foldFocus() == Mixer, at + QStringLiteral("F6 доходит до квадратика"));
        const QString name = row && row->tile(Mixer) ? row->tile(Mixer)->accessibleName() : QString();
        check(name.startsWith(QStringLiteral("Звук")) && name.endsWith(QStringLiteral("свёрнут")), at + QStringLiteral("имя для чтеца экрана: ") + name);
        check(row && row->tile(Mixer)->wheel(1), at + QStringLiteral("колесо меняет громкость"));

        // Нажатие на квадратик раскрывает; закрыли меню посреди полёта — всё убрано
        if (row)
            press(row->tile(Mixer), QPoint(20, 14));
        f = w.flightForTest(Mixer);
        check(f && f->flying() && !f->folding() && a->isVeiled(), at + QStringLiteral("нажатие на квадратик — полёт обратно"));
        wait(60);
        w.hideForTest();
        wait(250);
        check(!w.flightForTest(Mixer) && !a->isVisible() && !a->isVeiled() && (!row || row->isHidden()), at + QStringLiteral("закрытие меню посреди полёта"));
        w.layoutWidgetsForTest(menu);
        wait(500);
        check(a->isVisible() && a->geometry() == home && w.geometry() == first, at + QStringLiteral("повторное открытие: виджет на месте"));

        // Тянут за заголовок — это перенос, а не нажатие
        press(a, header, QPoint(60, 40));
        check(!savedFolded(file, Mixer) && !a->isTiled(), at + QStringLiteral("перетаскивание не сворачивает"));
        Settings::get().editWidget(Mixer).mode = 1;
        Settings::get().save();
        w.toggleFold(Mixer);
        wait(400);
    }
    {
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        Settings::get().load();
        w.layoutWidgetsForTest(menu);
        wait(60);
        const FoldRow* row = w.foldRowForTest();
        check(!w.widgetForTest(Mixer)->isVisible() && !w.flightForTest(Mixer) && row && row->tileRect(Mixer) == tile,
              at + QStringLiteral("после перезапуска квадратик там же, без полёта"));
    }
}

// Все виджеты свёрнуты: всё на экране; нижняя строка — лишнее в «⋯», а без строки — над меню
void crowdChecks(const QRect& area)
{
    QStringList all, left, right;
    for (const WidgetInfo& info : WidgetRegistry::all())
    {
        (all.size() % 3 == 2 ? right : left) << info.id;
        all << info.id;
    }
    for (const int width : {600, 1448})
        for (const int height : {471, area.height() - 24})
            for (const int place : {0, 1, 2})
                for (const bool bar : {true, false})
                {
                    apply({left, right, place, all});
                    Settings::get().statusBar = bar;
                    const QRect menu(area.x() + (area.width() - width) / 2, area.y() + area.height() - 12 - height, width, height);
                    StartWindow w(true);
                    w.setAttribute(Qt::WA_DontShowOnScreen);
                    w.layoutWidgetsForTest(menu);
                    wait(20);
                    const QString name = QStringLiteral("%5 свёрнутых, %1x%2, место %3, строка %4: ").arg(width).arg(height).arg(place).arg(bar).arg(all.size());
                    const FoldRow* row = w.foldRowForTest();
                    const QList<QRect> tiles = row ? row->tileRects() : QList<QRect>();
                    const bool inBar = place == 2 && bar;
                    check(area.contains(w.geometry()), name + QStringLiteral("меню на экране"));
                    check(inBar ? tiles.size() <= all.size() && !tiles.isEmpty() : tiles.size() == all.size(), name + QStringLiteral("все показаны"));
                    if (inBar && width == 600)
                        check(row->tile(QString()), name + QStringLiteral("лишние под «⋯»"));
                    for (const QRect& r : tiles)
                        check(inBar ? w.geometry().contains(r) : area.contains(r) && !r.intersects(w.geometry()), name + QStringLiteral("квадратик не там"));
                }
}

// Места в колонке нет: в квадратик уходит раскрытый раньше всех, а файл настроек об этом не знает
void evictionChecks(const QString& file, const QRect& area)
{
    apply({{Mixer, Monitor, Notes, Clock}, {}, 0, {}});
    // Справа экран кончается сразу за меню — вторая сторона не поможет
    StartWindow::s_testArea = QRect(area.x(), area.y(), area.width() / 2 + 330, area.height());
    const QRect menu(area.x() + area.width() / 2 - 320, area.y() + area.height() - 12 - 471, 640, 471);
    StartWindow w(true);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.layoutWidgetsForTest(menu);
    wait(50);
    const auto tiled = [&] {
        QStringList out;
        for (const QString& id : {Mixer, Monitor, Notes, Clock})
            if (w.widgetForTest(id)->isTiled())
                out << id;
        return out;
    };
    const QStringList before = tiled();
    check(!before.isEmpty() && before.contains(Clock) && !before.contains(Mixer), QStringLiteral("кому не хватило места — квадратиком: ") + before.join(QLatin1Char(',')));
    check(!savedFolded(file, Clock), QStringLiteral("вытеснение в настройки не пишется"));
    w.toggleFold(Clock);
    wait(450);
    check(!w.widgetForTest(Clock)->isTiled() && w.widgetForTest(Clock)->isVisible(), QStringLiteral("нажали на вытесненный — он раскрылся"));
    check(!tiled().isEmpty(), QStringLiteral("место уступил другой: ") + tiled().join(QLatin1Char(',')));
    check(!savedFolded(file, Clock) && !savedFolded(file, Mixer), QStringLiteral("и это не пишется"));

    // 1920 и широкое меню: сбоку не помещается — раскрытый ложится поверх края меню, в пределах экрана
    apply({{Mixer}, {}, 0, {}});
    const QRect narrow(area.x(), area.y(), std::min(1920, area.width()), area.height());
    StartWindow::s_testArea = narrow;
    const QRect wideMenu(narrow.x() + (narrow.width() - (narrow.width() - 400)) / 2, narrow.y() + narrow.height() - 12 - 471, narrow.width() - 400, 471);
    StartWindow n(true);
    n.setAttribute(Qt::WA_DontShowOnScreen);
    n.layoutWidgetsForTest(wideMenu);
    WidgetBase* m = n.widgetForTest(Mixer);
    check(m->isTiled(), QStringLiteral("сбоку не помещается — квадратик"));
    n.toggleFold(Mixer);
    wait(450);
    check(m->isVisible() && narrow.contains(m->geometry()) && m->geometry().intersects(wideMenu), QStringLiteral("раскрыт поверх края меню"));
    n.toggleFold(Mixer);
    wait(450);
    check(m->isTiled(), QStringLiteral("и обратно в квадратик"));
    StartWindow::s_testArea = {};
}

// Тему и место свёрнутых сменили посреди полёта; заодно цена кадра карточки
void changeChecks(const QRect& menu)
{
    apply({{Mixer, Clock}, {}, 0, {}});
    StartWindow w(true);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.layoutWidgetsForTest(menu);
    wait(300);
    w.toggleFold(Mixer);
    wait(60);
    Settings::get().theme = 1;
    Settings::get().save();
    w.reloadSettings();
    wait(500);
    const FoldRow* row = w.foldRowForTest();
    check(w.widgetForTest(Mixer)->isTiled() && row && row->tile(Mixer) && !row->tile(Mixer)->isHidden() && !w.widgetForTest(Mixer)->isVisible(),
          QStringLiteral("тему сменили посреди полёта — квадратик на месте"));
    const QPoint side = row ? row->tileRect(Mixer).topLeft() : QPoint();
    Settings::get().widgetFold = 1;
    Settings::get().save();
    w.reloadSettings();
    w.layoutWidgetsForTest(menu);
    wait(500);
    row = w.foldRowForTest();
    check(row && row->tileRect(Mixer).y() > side.y() && row->tileRect(Mixer).y() > w.geometry().bottom(), QStringLiteral("место сменили — ряд переехал под меню"));
    Settings::get().widgetFold = 3;
    Settings::get().save();
    w.reloadSettings();
    w.layoutWidgetsForTest(menu);
    wait(500);
    check(w.widgetForTest(Mixer)->isVisible() && w.widgetForTest(Mixer)->isFolded() && w.geometry() == menu, QStringLiteral("«только заголовок» — виджет вернулся строкой, меню на месте"));

    WidgetBase* m = w.widgetForTest(Clock);
    const QSize big(370, 380);
    QPixmap content(big);
    content.fill(Qt::transparent);
    QImage back(big, QImage::Format_ARGB32_Premultiplied);
    back.fill(QColor(60, 80, 110));
    for (const int effect : {0, 2, 3})
    {
        Settings::get().effect = Settings::Effect(effect);
        FoldFlight f(&w, Clock, m, false);
        f.setAttribute(Qt::WA_DontShowOnScreen);
        f.setContent(content, back);
        f.fly(QRect(QPoint(100, 100), big), QRect(500, 40, 48, 48), true, 140);
        f.setTimeForTest(20);
        QImage out(f.size(), QImage::Format_ARGB32_Premultiplied);
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 100; ++i)
        {
            out.fill(Qt::transparent);
            f.render(&out);
        }
        fprintf(stderr, "flight frame, effect %d: %.2f ms\n", effect, t.nsecsElapsed() / 1e8);
    }
    Settings::get().effect = Settings::Effect::None;
}

// Свёрнутая стопка: карточка начинается ровно с картинки виджета и кончается картинкой квадратика, без скачка и вспышки
void stackFlightChecks(const QRect& menu, const QString& shotsDir)
{
    apply({{Mixer, Monitor}, {}, 0, {}});
    Settings::get().effect = Settings::Effect::Blur;
    Settings::get().widgetStacks.clear();
    Settings::get().joinWidgetStack(Monitor, Mixer, QSize(280, 471));
    Settings::get().save();
    Config::instance().insertWidgetDefault(Clock, QSize(4, 4));
    Config::instance().save();
    StartWindow w(true);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.layoutWidgetsForTest(menu);
    wait(700);
    const QString top = Settings::get().widgetStack(Mixer)->top, low = top == Mixer ? Monitor : Mixer;
    WidgetBase* a = w.widgetForTest(top);
    const auto card = [](const FoldFlight* f, const QRect& r) {
        QImage img(r.size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.translate(-r.topLeft());
        if (f)
            f->paintCard(p);
        return img;
    };
    const auto differ = [](const QImage& x0, const QImage& y0) {
        const QImage x = x0.convertToFormat(QImage::Format_ARGB32_Premultiplied), y = y0.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (x.size() != y.size())
            return 999.0;
        double sum = 0;
        for (int j = 0; j < x.height(); ++j)
            for (int i = 0; i < x.width(); ++i)
                sum += std::abs(qGray(x.pixel(i, j)) - qGray(y.pixel(i, j)));
        return sum / (x.width() * x.height());
    };
    const auto grab = [](QWidget* t) {
        QImage img(t->size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        t->render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
        return img;
    };
    const QRect home = a->geometry();
    const QImage live = grab(a);
    w.toggleFold(top);
    FoldFlight* f = w.flightForTest(top);
    FoldFlight* g = w.flightForTest(low);
    const QImage first = card(f, home);
    fprintf(stderr, "stack: start diff %.2f\n", differ(live, first));
    check(differ(live, first) < 1, QStringLiteral("стопка сворачивается: карточка начинается с картинки виджета"));
    check(f && g && f->flying() && g->flying() && f->current() == g->current(), QStringLiteral("стопка сворачивается: летят оба, с одного места"));
    if (!shotsDir.isEmpty())
    {
        live.save(shotsDir + QStringLiteral("/fly-live.png"));
        first.save(shotsDir + QStringLiteral("/fly-first.png"));
    }
    if (f && !shotsDir.isEmpty())
    {
        // Раскадровка: оба квадратика и карточка в одних координатах
        const QRect all = home.united(f->target()).united(g ? g->target() : QRect()).adjusted(-10, -10, 60, 10);
        for (int i = 0; i < 8; ++i)
        {
            const int ms = f->durationForTest() * i / 7;
            f->setTimeForTest(std::min(ms, f->durationForTest() - 1));
            if (g)
                g->setTimeForTest(std::min(ms, g->durationForTest() - 1));
            QImage img(all.size(), QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(70, 90, 80));
            QPainter p(&img);
            p.translate(-all.topLeft());
            if (g)
            {
                p.save();
                p.setOpacity(g->shown());
                p.drawImage(all.topLeft(), card(g, all));
                p.restore();
            }
            f->paintCard(p);
            if (const FoldRow* row = w.foldRowForTest())
                for (const QString& id : {top, low})
                    if (FoldTile* t = row->tile(id); t && !t->isHidden())
                        p.drawImage(row->tileRect(id).topLeft(), grab(t));
            p.end();
            img.save(shotsDir + QStringLiteral("/fly-%1.png").arg(i));
        }
    }
    const QRect to = f ? f->target() : QRect();
    QImage last;
    if (shotsDir.isEmpty())
        wait(150);
    if (f && f->flying())   // последний кадр карточки — ровно перед посадкой
    {
        f->setTimeForTest(f->durationForTest() - 1);
        last = card(f, to);
        f->resumeForTest();
        if (g)
            g->resumeForTest();
    }
    wait(250);
    FoldTile* t = w.foldRowForTest() ? w.foldRowForTest()->tile(top) : nullptr;
    wait(1);
    const double end = t ? differ(last, grab(t)) : 999;
    fprintf(stderr, "stack: end diff %.2f\n", end);
    check(end < 3, QStringLiteral("стопка сворачивается: карточка у места уже выглядит квадратиком, без вспышки"));
    check(w.foldRowForTest() && w.foldRowForTest()->tile(low) && w.foldRowForTest()->tile(low)->isVisibleTo(w.foldRowForTest()), QStringLiteral("стопка сворачивается: второй квадратик на месте"));
    if (t && !shotsDir.isEmpty())
    {
        last.save(shotsDir + QStringLiteral("/fly-last.png"));
        grab(t).save(shotsDir + QStringLiteral("/fly-tile.png"));
    }
    {
        QElapsedTimer cost;
        cost.start();
        const_cast<FoldRow*>(w.foldRowForTest())->prepareBackdrop(QRect(menu.x(), menu.y() - 56, 1448, 48));
        fprintf(stderr, "stack: row backdrop %.1f ms\n", cost.nsecsElapsed() / 1e6);
    }
    wait(300);
    // Раскрывают на втором: оба летят в одно место, наверху — он; передумали на полпути — разворот без скачка
    w.toggleFold(low);
    f = w.flightForTest(low);
    g = w.flightForTest(top);
    check(f && g && f->flying() && g->flying() && !f->folding() && !g->folding() && f->target() == home && g->target() == home,
          QStringLiteral("стопка раскрывается: оба квадратика летят к одному месту"));
    wait(120);
    const QRectF mid = f ? f->current() : QRectF();
    w.toggleFold(low);
    check(f && g && f->folding() && g->folding() && std::abs(f->current().width() - mid.width()) < 40, QStringLiteral("стопка: разворот с того же места"));
    wait(500);
    check(w.foldRowForTest()->tile(top) && w.foldRowForTest()->tile(low) && !w.flightForTest(top) && !w.flightForTest(low), QStringLiteral("стопка: после разворота оба квадратика"));
    w.toggleFold(low);
    wait(600);
    check(w.widgetForTest(low)->isVisible() && !w.widgetForTest(low)->isVeiled() && w.widgetForTest(low)->geometry() == home && !a->isVisible() && !w.flightForTest(top),
          QStringLiteral("стопка раскрылась на втором, карточек не осталось"));
    // Окно ряда спрятано уже пустым: иначе при следующем сворачивании старые квадратики мелькнут до полёта
    const FoldRow* gone = w.foldRowForTest();
    check(gone && gone->isHidden() && gone->tile(top) && gone->tile(top)->isHidden() && gone->tile(low) && gone->tile(low)->isHidden(),
          QStringLiteral("ряд спрятан стёртым"));
    w.toggleFold(low);
    check(gone && gone->isVisible() && gone->tile(top)->isHidden() && gone->tile(low)->isHidden(), QStringLiteral("пока карточки летят, квадратиков нет"));
    wait(600);
    check(gone && !gone->tile(top)->isHidden() && !gone->tile(low)->isHidden(), QStringLiteral("после посадки квадратики на месте"));
    Settings::get().widgetStacks.clear();
    Settings::get().effect = Settings::Effect::None;
    Settings::get().save();
}

// Без анимации: ни полёта, ни карточки, но второй щелчок всё равно никуда не попадает
// Виджет среди плиток: «Открепить и свернуть» в его меню, «Вернуть» — на место
void dockedFoldChecks(const QString& file, const QRect& menu)
{
    apply({{}, {}, 0, {}});
    Settings::get().editWidget(Clock).mode = 4;
    Settings::get().editWidget(Clock).back = 1;
    Settings::get().save();
    Config::instance().insertWidgetDefault(Clock, QSize(4, 4));
    Config::instance().save();
    StartWindow w(true);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.layoutWidgetsForTest(menu);
    wait(300);
    auto* ws = w.findChild<Workspace*>();
    check(ws && Config::instance().findWidget(Clock).valid(), QStringLiteral("среди плиток: часы встали плиткой"));
    if (!ws)
        return;
    const auto hook = ws->widgetMenuTop;
    bool found = false;
    ws->widgetMenuTop = [&w, &found](QMenu& m, const QString&) {
        m.setAttribute(Qt::WA_DontShowOnScreen);
        QTimer::singleShot(0, &w, [&m, &found] {
            for (QAction* a : m.actions())
                if (a->text() == QStringLiteral("Открепить и свернуть"))
                {
                    found = true;
                    m.setActiveAction(a);
                    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QCoreApplication::sendEvent(&m, &enter);
                    return;
                }
            m.close();
        });
    };
    ws->showWidgetMenu(Clock, menu.center());
    ws->widgetMenuTop = hook;
    wait(400);
    check(found, QStringLiteral("среди плиток: в меню есть «Открепить и свернуть»"));
    check(!Config::instance().findWidget(Clock).valid() && savedFolded(file, Clock) && Settings::get().widgetCfg(Clock).mode == 1,
          QStringLiteral("среди плиток: откреплён к своему краю и свёрнут"));
    check(ws->undoRemove() && Config::instance().findWidget(Clock).valid() && Settings::get().widgetCfg(Clock).mode == 4,
          QStringLiteral("среди плиток: «Вернуть» ставит плитку на место"));
    // Стопка: точки листают по всей полосе справа, виджет в неё не заезжает
    Settings::get().editWidget(Notes).mode = 4;
    Settings::get().save();
    ws->addToStack(Notes, Clock);
    wait(400);
    const auto shown = [] {
        Config& c = Config::instance();
        const WidgetSpot sp = c.findWidget(Clock);
        return sp.valid() ? c.layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].widget : QString();
    };
    const QString was = shown();
    const QRect tile = ws->widgetViewRect(was);
    const WidgetBase* in = w.widgetForTest(was);
    check(in && tile.right() - in->geometry().right() >= 24, QStringLiteral("стопка: полоса точек не уже 24 px"));
    for (int y = tile.top() + 20; y < tile.bottom() - 20 && shown() == was; y += 5)
    {
        const QPointF at(tile.right() - 21, y), global = ws->mapToGlobal(at);
        QMouseEvent down(QEvent::MouseButtonPress, at, at, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, at, at, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(ws, &down);
        QCoreApplication::sendEvent(ws, &up);
    }
    check(shown() != was, QStringLiteral("стопка: щелчок в 21 px от края листает"));
    Config::instance().removeWidgetTile(Clock);
    Config::instance().removeWidgetTile(Notes);
    Config::instance().save();
}

void stillChecks(const QRect& menu)
{
    apply({{Mixer, Clock}, {}, 0, {}});
    Settings::get().noMotion = true;
    Settings::get().save();
    Settings::get().apply();
    StartWindow w(true);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.layoutWidgetsForTest(menu);
    wait(50);
    WidgetBase* a = w.widgetForTest(Mixer);
    const QPoint global = a->mapToGlobal(QPoint(60, 17));
    press(a, QPoint(60, 17));
    const FoldFlight* f = w.flightForTest(Mixer);
    check(a->isTiled() && w.foldRowForTest()->tile(Mixer)->isVisible(), QStringLiteral("без движения: квадратик сразу"));
    check(f && !f->flying() && f->geometry().contains(global), QStringLiteral("без движения: точка нажатия под защитой"));
    wait(700);
    check(!w.flightForTest(Mixer), QStringLiteral("без движения: защита убрана"));
}
}

int runFoldTileChecks(const QString& settingsFile)
{
    Audio::setTestData({{QStringLiteral("a"), QStringLiteral("Динамики"), true}}, {});
    placementChecks();
    const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
    StartWindow::s_testArea = area;
    const QRect menu(area.center().x() - 320, area.top() + area.height() - 12 - 640, 640, 640);
    for (const int place : {0, 1, 2})
        flightChecks(settingsFile, menu, place);
    crowdChecks(area);
    evictionChecks(settingsFile, area);
    StartWindow::s_testArea = area;
    changeChecks(menu);
    stackFlightChecks(menu, qEnvironmentVariable("FLY_SHOTS"));
    dockedFoldChecks(settingsFile, menu);
    stillChecks(menu);
    StartWindow::s_testArea = {};
    return g_fails;
}
