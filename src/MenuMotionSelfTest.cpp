#include "MenuMotionSelfTest.h"

#include <QApplication>
#include <QCoreApplication>
#include <QEnterEvent>
#include <QEventLoop>
#include <QMouseEvent>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QWheelEvent>

#include "AppList.h"
#include "ClipboardView.h"
#include "Config.h"
#include "Demo.h"
#include "FrameClock.h"
#include "Glide.h"
#include "HoverFade.h"
#include "IconCache.h"
#include "MediaPlayer.h"
#include "MediaSession.h"
#include "Settings.h"
#include "StartWindow.h"
#include "StartWindowGhost.h"
#include "Updater.h"
#include "Theme.h"
#include "Workspace.h"

namespace
{
    void wait(int ms)
    {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    }

    // Ждём, пока движение кончится (не дольше 2 с)
    void settle(const std::function<bool()>& moving)
    {
        for (int i = 0; i < 100 && moving(); ++i)
            wait(20);
    }

    void wheel(QWidget* w, int delta)
    {
        const QPointF at(w->width() / 2.0, w->height() / 2.0);
        QWheelEvent e(at, w->mapToGlobal(at), QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(w, &e);
    }

    void mouse(QWidget* w, QEvent::Type type, QPoint p, Qt::MouseButton button, Qt::MouseButtons buttons)
    {
        QMouseEvent e(type, QPointF(p), QPointF(w->mapToGlobal(p)), button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &e);
    }

    Item fakeItem(const QString& name)
    {
        return Item{name, QStringLiteral("C:/selftest/") + name + QStringLiteral(".exe"), {}, {}};
    }

    void scrollChecks(const std::function<void(bool, const char*)>& check)
    {
        // Доезд зависит от прошедшего времени, а не от числа кадров
        Glide one, two;
        one.target = two.target = 1000;
        one.step(150);
        two.step(75);
        two.step(75);
        check(qAbs(one.pos - two.pos) < 0.001 && one.pos > 800 && one.pos < 900, "прокрутка: доезд по времени, а не по тикам");

        IconCache icons;
        AppList list(&icons);
        list.setAttribute(Qt::WA_DontShowOnScreen);
        list.resize(320, 200);
        list.setSingleColumn(true);
        list.show();
        QList<Item> items;
        for (int i = 0; i < 60; ++i)
            items << fakeItem(QStringLiteral("app%1").arg(i));
        list.setItems(items, false, QString());

        wheel(&list, -120);
        const int one1 = list.scrollTarget();
        check(one1 > 0 && list.gliding() && list.scrollPos() < one1, "прокрутка списка: колесо даёт доезд, а не прыжок");
        wheel(&list, -120);
        check(list.scrollTarget() == 2 * one1, "прокрутка списка: быстрое вращение складывается");
        for (int i = 0; i < 200 && list.scrollPos() == 0; ++i)   // первый кадр может и запоздать
            wait(5);
        const int mid = list.scrollPos();
        wheel(&list, 120);
        check(mid > 0 && list.scrollTarget() <= qMax(0, mid - one1 + 2), "прокрутка списка: обратное направление — сразу");
        settle([&] { return list.gliding(); });
        check(!list.gliding() && list.scrollPos() == list.scrollTarget(), "прокрутка списка: доехали точно, такт остановлен");

        for (int i = 0; i < 30; ++i)
            list.moveSelection(0, 1);
        settle([&] { return list.gliding(); });
        check(list.selectedItem() == 30 && list.scrollPos() == list.scrollTarget() && list.scrollPos() > 0, "прокрутка списка: клавиши — точно");

        Theme::MotionOn = false;
        const int before = list.scrollPos();
        wheel(&list, -120);
        check(!list.gliding() && list.scrollPos() == before + one1, "прокрутка списка: без анимаций — сразу");
        Theme::MotionOn = true;

        // Буфер обмена (демо-записи): доезд до начала строки
        Demo::enable();
        ClipboardView clip;
        clip.setAttribute(Qt::WA_DontShowOnScreen);
        clip.resize(600, 170);
        clip.show();
        clip.reload();
        wheel(&clip, -120);
        const int row = clip.scrollTarget();
        check(row > 0 && clip.gliding() && clip.scrollPos() < row, "прокрутка буфера: доезд до строки");
        settle([&] { return clip.gliding(); });
        check(!clip.gliding() && clip.scrollPos() == row, "прокрутка буфера: встала на начало строки");
        wheel(&clip, 120);
        settle([&] { return clip.gliding(); });
        check(clip.scrollPos() == 0, "прокрутка буфера: назад на строку");
        clip.moveSelection(100);
        check(!clip.gliding() && clip.scrollPos() > 0 && clip.scrollPos() == clip.scrollTarget(), "прокрутка буфера: клавиши — точно и сразу");

        // Плитки
        Config& c = Config::instance();
        Group g;
        g.title() = QStringLiteral("Long");
        g.width = 4;
        for (int i = 0; i < 60; ++i)
        {
            Tile t;
            t.item = fakeItem(QStringLiteral("t%1").arg(i));
            g.tiles().append(t);
        }
        c.groups() = {g};
        c.normalize();
        Workspace w(&icons);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(420, 260);
        w.show();
        w.reload();
        wheel(&w, -120);
        const int step = w.scrollTarget().y();
        check(step > 0 && w.gliding() && w.scrollPos().y() < step, "прокрутка плиток: доезд");
        for (int i = 0; i < 200 && w.scrollPos().y() == 0; ++i)
            wait(5);
        const int y = w.scrollPos().y();
        wheel(&w, 120);
        check(y > 0 && w.scrollTarget().y() <= qMax(0, y - step + 2), "прокрутка плиток: обратное направление — сразу");
        settle([&] { return w.gliding(); });
        check(!w.gliding() && w.scrollPos() == w.scrollTarget(), "прокрутка плиток: доехали, такт остановлен");
    }

    void tileChecks(const std::function<void(bool, const char*)>& check)
    {
        Config& c = Config::instance();
        Group g;
        g.title() = QStringLiteral("One");
        g.width = 8;
        for (const char* n : {"a", "b", "c", "d", "e", "f"})
        {
            Tile t;
            t.item = fakeItem(QString::fromLatin1(n));
            g.tiles().append(t);
        }
        c.groups() = {g};
        c.normalize();
        IconCache icons;
        Workspace w(&icons);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(700, 500);
        w.show();
        w.reload();
        const auto names = [&] {
            QString s;
            for (const Tile& t : c.groups()[0].tiles())
                s += t.item.name;
            return s;
        };
        const QRect first = w.tileViewRect(0, 0), third = w.tileViewRect(0, 2);

        // Нажатие: плитка сжимается до 0,94, раскладка та же; отпустили мимо — назад
        mouse(&w, QEvent::MouseButtonPress, first.center(), Qt::LeftButton, Qt::LeftButton);
        settle([&] { return w.tileScale(0, 0) > 0.9401; });
        check(qAbs(w.tileScale(0, 0) - 0.94) < 0.001 && w.tileViewRect(0, 0) == first, "плитка: нажатие сжимает только рисунок");
        mouse(&w, QEvent::MouseButtonRelease, QPoint(690, 490), Qt::LeftButton, Qt::NoButton);
        settle([&] { return w.tileScale(0, 0) < 1.0; });
        check(w.tileScale(0, 0) == 1.0, "плитка: отпустили — вернулась без перелёта");

        // Наведение: значок подрос, плитка на месте; курсор ушёл на соседа — прежний вернулся
        const bool zoomWas = Settings::get().tileHoverZoom;
        Settings::get().tileHoverZoom = true;
        mouse(&w, QEvent::MouseMove, first.center(), Qt::NoButton, Qt::NoButton);
        check(w.tileZoom(0, 0) < 1.0, "значок под курсором: растёт плавно, а не скачком");
        settle([&] { return w.tileZoom(0, 0) < 1.0; });
        check(w.tileZoom(0, 0) == 1.0 && w.tileViewRect(0, 0) == first && w.tileScale(0, 0) == 1.0, "значок под курсором: подрос, плитка на месте");
        mouse(&w, QEvent::MouseMove, third.center(), Qt::NoButton, Qt::NoButton);
        settle([&] { return w.tileZoom(0, 0) > 0.0 || w.tileZoom(0, 2) < 1.0; });
        check(w.tileZoom(0, 0) == 0.0 && w.tileZoom(0, 2) == 1.0, "значок под курсором: прежний вернулся, новый подрос");
        Settings::get().tileHoverZoom = false;
        mouse(&w, QEvent::MouseMove, first.center(), Qt::NoButton, Qt::NoButton);
        settle([&] { return w.tileZoom(0, 2) > 0.0; });
        check(w.tileZoom(0, 0) == 0.0 && w.tileZoom(0, 2) == 0.0, "значок под курсором: выключено — не растёт");
        Settings::get().tileHoverZoom = zoomWas;

        // Перенос: соседи расступаются, раскладка и порядок не тронуты; посадка — с точки отпускания
        const QPoint over(third.right() - 3, third.center().y());
        mouse(&w, QEvent::MouseButtonPress, first.center(), Qt::LeftButton, Qt::LeftButton);
        mouse(&w, QEvent::MouseMove, first.center() + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
        mouse(&w, QEvent::MouseMove, over, Qt::NoButton, Qt::LeftButton);
        check(w.dropGapRect() == third && names() == QLatin1String("abcdef"), "перенос: место раздвинуто, порядок ещё прежний");
        const QRect start = w.tileShownRect(0, 1);
        settle([&] { return w.tileShownRect(0, 1) != first; });
        check(start != first && w.tileShownRect(0, 1) == first && w.tileViewRect(0, 1) != first, "перенос: соседи переезжают плавно");
        const QPoint drop = over + QPoint(9, 7);
        mouse(&w, QEvent::MouseMove, drop, Qt::NoButton, Qt::LeftButton);
        QString under;
        const auto info = QObject::connect(&w, &Workspace::hoverInfo, &w, [&under](const QString& name) { under = name; });
        mouse(&w, QEvent::MouseButtonRelease, drop, Qt::LeftButton, Qt::NoButton);
        QObject::disconnect(info);
        QString real;
        for (int t = 0; t < c.groups()[0].tiles().size(); ++t)
            if (w.tileViewRect(0, t).contains(drop))
                real = c.groups()[0].tiles()[t].item.name;
        check(under == real, "перенос: подсвечена плитка под курсором");
        check(names() == QLatin1String("bcadef"), "перенос: порядок сменился сразу");
        const QPoint shown = w.tileShownRect(0, 2).topLeft(), want = drop - (first.center() - first.topLeft());
        check((shown - want).manhattanLength() <= 4 && w.tileShownRect(0, 0) == w.tileViewRect(0, 0),
              "перенос: посадка с точки отпускания, расступившиеся не прыгают");
        settle([&] { return w.tileShownRect(0, 2) != w.tileViewRect(0, 2); });
        check(w.tileShownRect(0, 2) == w.tileViewRect(0, 2) && !w.dropGapRect().isValid(), "перенос: доехала на место");

        // Без анимаций — результат сразу
        Theme::MotionOn = false;
        mouse(&w, QEvent::MouseButtonPress, first.center(), Qt::LeftButton, Qt::LeftButton);
        check(qAbs(w.tileScale(0, 0) - 0.94) < 0.001, "плитка без анимаций: сжата сразу");
        mouse(&w, QEvent::MouseMove, first.center() + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
        mouse(&w, QEvent::MouseMove, over, Qt::NoButton, Qt::LeftButton);
        check(w.tileShownRect(0, 1) == first && w.tileScale(0, 0) == 1.0, "перенос без анимаций: соседи на новых местах сразу");
        under = QStringLiteral("?");
        const auto info2 = QObject::connect(&w, &Workspace::hoverInfo, &w, [&under](const QString& name) { under = name; });
        mouse(&w, QEvent::MouseButtonRelease, over, Qt::LeftButton, Qt::NoButton);
        QObject::disconnect(info2);
        check(under == c.groups()[0].tiles()[2].item.name, "перенос: подсвечена брошенная плитка");
        check(w.tileShownRect(0, 2) == w.tileViewRect(0, 2), "перенос без анимаций: брошенная на месте сразу");
        Theme::MotionOn = true;
    }

    void hoverChecks(const std::function<void(bool, const char*)>& check)
    {
        const auto near = [](qreal a, qreal b) { return qAbs(a - b) < 0.02; };
        QObject owner;
        int painted = 0;
        HoverFade fade(&owner, [&painted](int) { ++painted; });
        fade.set(1);
        fade.step(50);
        check(near(fade.at(1), 0.5), "наведение: загорается по прошедшему времени");
        fade.step(50);
        check(near(fade.at(1), 1.0) && !fade.step(16), "наведение: загорелось, такт больше не нужен");
        fade.set(2);
        fade.step(80);
        check(near(fade.at(1), 0.5) && near(fade.at(2), 0.8), "наведение: прошлый догасает, пока новый загорается");
        fade.step(80);
        check(fade.at(1) == 0 && near(fade.at(2), 1.0), "наведение: погасло");
        painted = 0;
        fade.step(16);
        check(painted == 0, "наведение: в покое ничего не перерисовывается");
        fade.clear();
        check(fade.at(2) == 0 && !fade.moving(), "наведение: сброс — сразу ноль");

        HoverFade press(&owner, [](int) {}, HoverFade::PressInMs, HoverFade::PressOutMs, true);
        press.set(0);
        press.set(HoverFade::None);
        press.step(HoverFade::PressInMs);
        check(near(press.at(0), 1.0) && near(HoverFade::pressScale(press.at(0)), 0.94), "нажатие: быстрый клик всё равно сжимает до 0,94");
        press.step(HoverFade::PressOutMs);
        check(press.at(0) == 0, "нажатие: кнопка вернулась");

        Theme::MotionOn = false;
        fade.set(3);
        check(fade.at(3) == 1 && !fade.moving(), "наведение без анимаций: сразу");
        fade.set(HoverFade::None);
        check(fade.at(3) == 0, "наведение без анимаций: погасло сразу");
        Theme::MotionOn = true;

        // Список прокрутили колесом — подсветка у строки под курсором, после скрытия — нигде
        IconCache icons;
        AppList list(&icons);
        list.setAttribute(Qt::WA_DontShowOnScreen);
        list.resize(320, 200);
        list.setSingleColumn(true);
        list.show();
        QList<Item> items;
        for (int i = 0; i < 40; ++i)
            items << fakeItem(QStringLiteral("app%1").arg(i));
        list.setItems(items, false, QString());
        const QPointF mid(list.width() / 2.0, list.height() / 2.0);
        Theme::MotionOn = false;
        mouse(&list, QEvent::MouseMove, mid.toPoint(), Qt::NoButton, Qt::NoButton);
        int was = -1;
        for (int i = 0; i < 40; ++i)
            if (list.litForTest(i) > 0)
                was = i;
        wheel(&list, -120);
        int now = -1, lit = 0;
        for (int i = 0; i < 40; ++i)
            if (list.litForTest(i) > 0)
            {
                now = i;
                ++lit;
            }
        check(was >= 0 && lit == 1 && now > was, "список: после колеса светится только строка под курсором");
        list.hide();
        check(now >= 0 && list.litForTest(now) == 0, "список: после скрытия подсветки нет");
        Theme::MotionOn = true;

        // Смена трека на большом плеере: плавно, а без анимаций и у компактного — сразу
        MediaPlayer player(nullptr);
        player.setAttribute(Qt::WA_DontShowOnScreen);
        player.resize(700, 128);
        player.setPanel(true);
        player.show();
        const auto track = [](const wchar_t* title) {
            Media::State s;
            s.present = true;
            s.playing = true;
            s.title = title;
            s.app = L"Demo";
            return s;
        };
        player.applyForTest(track(L"One"));
        settle([&] { return player.trackFade() < 1; });
        player.applyForTest(track(L"Two"));
        check(player.trackFade() < 1, "плеер: смена трека идёт переходом");
        player.applyForTest(track(L"Three"));
        check(player.trackFade() < 1, "плеер: быстрая смена — один переход заново");
        settle([&] { return player.trackFade() < 1; });
        check(player.trackFade() == 1, "плеер: переход кончился");
        Theme::MotionOn = false;
        player.applyForTest(track(L"Four"));
        check(player.trackFade() == 1, "плеер без анимаций: сразу");
        Theme::MotionOn = true;

        // Цвет обложки на светлом фоне — не меньше 3:1
        const double bg = Theme::relLuminance(QColor(240, 240, 242));
        const QColor pale(0xFF, 0x8F, 0xB0), dark = Theme::readableOn(pale, bg);
        check((bg + 0.05) / (Theme::relLuminance(dark) + 0.05) >= 3.0 && qAbs(dark.hslHue() - pale.hslHue()) <= 2,
              "светлая тема: бледный цвет затемнён до 3:1, тон тот же");
        check(Theme::readableOn(pale, 0.05) == Theme::TextColor.color(), "светлая тема: на тёмном пёстром фоне — цвет текста");
    }

    struct HideCounter : QObject
    {
        int hidden = 0;
        bool eventFilter(QObject*, QEvent* e) override
        {
            hidden += e->type() == QEvent::Hide;
            return false;
        }
    };

    void leaveChecks(const std::function<void(bool, const char*)>& check)
    {
        // Окно «наготове» на временных настройках и без экрана: popup() здесь не зовём — он забирает фокус
        StartWindow w(false, true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(640, 480);
        HideCounter hides;
        w.installEventFilter(&hides);
        const auto ghost = [] {
            for (QWidget* top : QApplication::topLevelWidgets())
                if (auto* g = dynamic_cast<MenuGhost*>(top))
                    return g;
            return static_cast<MenuGhost*>(nullptr);
        };
        w.show();
        w.close();
        MenuGhost* g = ghost();
        check(!w.isVisible() && hides.hidden == 1, "уход меню: окно спрятано сразу, один раз");
        check(g && g->fading() && g->testAttribute(Qt::WA_ShowWithoutActivating) && g->windowFlags().testFlag(Qt::WindowTransparentForInput)
                  && g->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus), "уход меню: гаснет снимок без фокуса и мыши");
        if (!g)
            return;
        check(w.ghostOpacity(w.homeGeometry()) > 0.5 && w.ghostOpacity(QRect(1, 2, 3, 4)) == 0, "уход меню: открыть снова — с текущей прозрачности");
        for (int i = 0; i < 200 && g->fading() && g->windowOpacity() > 0.9; ++i)
            wait(5);
        check(!g->fading() || (g->windowOpacity() < 0.95 && g->sunk() >= 0 && g->sunk() <= MenuGhost::Sink), "уход меню: гаснет и опускается");
        settle([&] { return g->fading(); });
        check(!g->fading() && w.ghostOpacity(w.homeGeometry()) == 0 && hides.hidden == 1, "уход меню: снимок убран, повторных скрытий нет");

        Theme::MotionOn = false;
        w.show();
        w.close();
        check(!w.isVisible() && !g->fading(), "уход меню без анимаций: сразу");
        Theme::MotionOn = true;

        // Смена слоя: слой меняется сразу, переход только показывает; новая смена обрывает прошлую
        Config& c = Config::instance();
        c.layouts() = {{QStringLiteral("A"), {}}, {QStringLiteral("B"), {}}, {QStringLiteral("C"), {}}};
        c.setActiveLayout(0);
        w.show();
        QCoreApplication::processEvents();
        w.switchLayerForTest(1);
        check(c.activeLayout() == 1 && w.layerFading(), "слой: сменился сразу, переход идёт");
        wait(40);
        w.switchLayerForTest(2);
        w.switchLayerForTest(0);
        check(c.activeLayout() == 0 && w.layerFading(), "слой: быстрые нажатия — новая смена вместо прошлой");
        settle([&] { return w.layerFading(); });

        // «+ Слой»: загорается и от «курсор вошёл», гаснет, когда курсор ушёл на плитки или из меню
        const QPoint add = w.layerAddForTest();
        const auto enter = [&] {
            QEnterEvent e{QPointF(add), QPointF(add), QPointF(w.mapToGlobal(add))};
            QCoreApplication::sendEvent(&w, &e);
        };
        enter();
        check(w.layerAddHot(), "«+ Слой»: курсор вошёл — подсвечен");
        auto* tiles = w.findChild<Workspace*>();
        mouse(tiles, QEvent::MouseMove, tiles->rect().center(), Qt::NoButton, Qt::NoButton);
        check(!w.layerAddHot(), "«+ Слой»: ушёл на плитки — погас");
        mouse(&w, QEvent::MouseMove, add, Qt::NoButton, Qt::NoButton);
        check(w.layerAddHot(), "«+ Слой»: движение — подсвечен");
        const QPoint mid = tiles->rect().center();
        QEnterEvent into{QPointF(mid), QPointF(mid), QPointF(tiles->mapToGlobal(mid))};
        QCoreApplication::sendEvent(tiles, &into);
        check(!w.layerAddHot(), "«+ Слой»: вошёл на плитки без движения — погас");
        enter();
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&w, &leave);
        check(!w.layerAddHot(), "«+ Слой»: ушёл из меню — погас");
        const auto* area = w.findChild<Workspace*>();
        check(!w.layerFading() && area && !area->graphicsEffect(), "слой: после перехода эффекта не остаётся");
        w.switchLayerForTest(1);
        w.close();
        check(!w.layerFading() && area && !area->graphicsEffect(), "слой: меню закрыли — переход снят");
        Theme::MotionOn = false;
        w.show();
        w.switchLayerForTest(2);
        check(c.activeLayout() == 2 && !w.layerFading(), "слой без анимаций: сразу");
        w.close();
        Theme::MotionOn = true;
    }
}

void runMenuMotionSelfTest(const std::function<void(bool, const char*)>& check)
{
    const FrameClock frames;   // как в самом меню: такт по кадрам монитора
    QTemporaryDir tmp;
    const bool testWas = QStandardPaths::isTestModeEnabled();
    QStandardPaths::setTestModeEnabled(true);   // кэш значков и журнал — в тестовой папке Qt, не в настоящей
    Config& c = Config::instance();
    c.setFileOverride(tmp.filePath(QStringLiteral("items.json")));
    c.load();
    const bool motionWas = Theme::MotionOn;
    Theme::MotionOn = true;

    scrollChecks(check);
    tileChecks(check);

    // Окно меню пишет настройки — только во временный файл
    const QByteArray settingsWas = qgetenv("STARTMENU_SETTINGS_FILE");
    qputenv("STARTMENU_SETTINGS_FILE", tmp.filePath(QStringLiteral("settings.json")).toUtf8());
    const Settings keep = Settings::get();
    Settings::get() = Settings();
    Settings::get().effect = Settings::Effect::None;
    Settings::get().lastSeenVersion = Updater::currentVersion();
    Settings::get().checkUpdates = false;
    Settings::get().systemMonitor = false;
    c.groups().clear();
    Settings::get().mediaPlayer = 2;
    hoverChecks(check);
    Settings::get().mediaPlayer = 0;
    leaveChecks(check);
    Settings::get() = keep;
    if (settingsWas.isEmpty())
        qunsetenv("STARTMENU_SETTINGS_FILE");
    else
        qputenv("STARTMENU_SETTINGS_FILE", settingsWas);
    QStandardPaths::setTestModeEnabled(testWas);

    Theme::MotionOn = motionWas;
    c.groups().clear();
}
