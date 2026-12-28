#include "FoldSelfTest.h"

#include "AudioControl.h"
#include "Config.h"
#include "FloatingPanel.h"
#include "FoldTiles.h"
#include "Settings.h"
#include "StartWindow.h"
#include "Theme.h"
#include "WidgetSnap.h"
#include "WaitLogic.h"
#include "Workspace.h"
#include "widgets/RecentWidget.h"
#include "widgets/TimerWidget.h"
#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QWheelEvent>
#include <QWindow>
#include <cstdio>
#include <functional>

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

void key(QWidget* w, int code, QEvent::Type type = QEvent::KeyPress)
{
    QKeyEvent e(type, code, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}

const QPoint Grab(60, 15);   // за что берём виджет в заголовке

// Тянем виджет так, чтобы его левый верхний угол оказался в to; release = false — отпустить не даём
void drag(QWidget* w, const QPoint& to, bool release = true)
{
    const QPoint from = w->pos() + Grab, at = to + Grab;
    mouse(w, QEvent::MouseButtonPress, Grab, from, Qt::LeftButton, Qt::LeftButton);
    mouse(w, QEvent::MouseMove, Grab, from + QPoint(40, 40), Qt::NoButton, Qt::LeftButton);
    mouse(w, QEvent::MouseMove, Grab, at, Qt::NoButton, Qt::LeftButton);
    if (release)
        mouse(w, QEvent::MouseButtonRelease, Grab, at, Qt::LeftButton, Qt::NoButton);
}

QJsonObject savedWidget(const QString& file, const QString& id)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object()[QStringLiteral("widgets")].toObject()[id].toObject();
}

void logicChecks()
{
    WidgetCfg c;
    c.mode = 1;
    check(!c.toJson().toObject().contains(QStringLiteral("collapsed")), "развёрнутый: ключ collapsed не пишется");
    c.collapsed = true;
    const WidgetCfg back = WidgetCfg::fromJson(QStringLiteral("clock"), c.toJson());
    check(back.collapsed && back.mode == 1, "collapsed переживает запись и чтение");
    c.placeAt(0, QPoint(-300, 20));
    check(c.mode == 3 && c.back == 3 && c.pos.dx == -300 && c.pos.dy == 20 && c.collapsed, "перенос на свободное место: режим 3 и смещение");
    c.placeAt(2, QPoint(5, 5));
    check(c.mode == 2 && c.back == 2 && c.pos.dx == -300, "перенос к правому краю: режим 2, свободное место помнится");

    const QRect menu(500, 100, 600, 500), left(210, 100, 280, 300), right(1110, 100, 280, 300);
    using WidgetSnap::edgeSide;
    check(edgeSide(left.translated(20, 30), QPoint(250, 140), menu, left, right) == 1, "рядом с левым местом — к левому краю");
    check(edgeSide(right.translated(-40, 90), QPoint(1100, 200), menu, left, right) == 2, "рядом с правым местом — к правому краю");
    check(edgeSide(left.translated(-60, 0), QPoint(200, 120), menu, left, right) == 0, "дальше порога — свободно");
    check(edgeSide(left.translated(20, 30), QPoint(600, 140), menu, left, right) == 0, "курсор над меню — внутрь меню, не к краю");
    check(edgeSide(left, QPoint(250, 120), menu, QRect(), right) == 0, "места у края нет — не прилипает");
}

// Виджет внутри меню: отдал нажатие рабочей области — движение и отпускание тоже её. Иначе перенос зависает
class MouseProbe : public QWidget
{
public:
    int press = 0, moved = 0, released = 0;

protected:
    void mousePressEvent(QMouseEvent*) override { ++press; }
    void mouseMoveEvent(QMouseEvent*) override { ++moved; }
    void mouseReleaseEvent(QMouseEvent*) override { ++released; }
};

void dockedMouseChecks()
{
    for (const WidgetInfo& info : WidgetRegistry::all())
    {
        QWidget owner;
        MouseProbe host;
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(700, 700);
        host.show();
        WidgetBase* w = info.create(&owner);
        w->setDocked(&host);
        w->setGeometry(100, 100, 300, 400);
        w->show();
        QCoreApplication::processEvents();
        int given = 0;
        bool whole = true;
        // Только заголовок: ниже ползунки и кнопки, они меняют настоящий звук
        for (int x = 6; x < 290; x += 12)
        {
            const QPoint at(x, 14), global = w->mapToGlobal(at);
            QPointer<QWidget> on = w->childAt(at) ? w->childAt(at) : w;
            const auto send = [&](QEvent::Type type, QPoint by, Qt::MouseButton b, Qt::MouseButtons bs) {
                if (on)
                    mouse(on, type, on->mapFromGlobal(global + by), global + by, b, bs);
            };
            host.press = host.moved = host.released = 0;
            send(QEvent::MouseButtonPress, {}, Qt::LeftButton, Qt::LeftButton);
            const bool ours = host.press > 0;
            send(QEvent::MouseMove, {0, -400}, Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, {0, -400}, Qt::LeftButton, Qt::NoButton);
            given += ours;
            if (ours)
                whole = whole && host.moved && host.released;
        }
        check(given > 0, qPrintable(QStringLiteral("виджет в меню «%1»: за заголовок можно взять").arg(info.id)));
        check(whole, qPrintable(QStringLiteral("виджет в меню «%1»: движение и отпускание доходят до меню").arg(info.id)));
        w->hide();
        w->setDocked(nullptr);
    }
}

// Окно виджета (и стопку) положили в меню, потом Ctrl+Z: всё на прежних местах
void dockUndoChecks(const QRect& menu)
{
    const QString mon = QStringLiteral("sysmon"), snd = QStringLiteral("mixer");
    Settings& s = Settings::get();
    const Settings keep = s;
    const QList<Layout> tilesKeep = Config::instance().layouts();
    for (const bool stacked : {false, true})
    {
        for (WidgetCfg& c : s.widgets)
            c.mode = 0;
        s.widgetStacks.clear();
        for (const QString& id : {mon, snd})
        {
            WidgetCfg& c = s.editWidget(id);
            c.mode = c.back = 3;
            c.collapsed = false;
            c.pos = WidgetPos{true, id == mon ? -700 : -320, 60};
            c.size = QSize(300, 320);
        }
        s.save();
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.layoutWidgetsForTest(menu);
        w.show();
        if (stacked)
            w.joinWindowStackForTest(mon, snd);
        QCoreApplication::processEvents();
        const WidgetCfg wasSnd = s.widgetCfg(snd), wasMon = s.widgetCfg(mon);
        const QList<WidgetStack> wasStacks = s.widgetStacks;
        const QByteArray wasTiles = Config::instance().stamp();
        const int wasCell = Theme::Cell;
        // Как у мыши: перед посадкой в меню уже показан пунктир «сюда встанет» — в снимок для отмены он попасть не должен
        Workspace* const tiles = w.workspaceForTest();
        const QPoint over = tiles->mapFromGlobal(w.geometry().center());
        tiles->previewWidgetDrop(over, QSize(6, 8), snd, QPoint(20, 10));
        tiles->previewWidgetDrop(over + QPoint(12, 4), QSize(6, 8), snd, QPoint(20, 10));
        check(Config::instance().stamp() != wasTiles, "в меню: пунктир показан");
        check(w.dockAtForTest(snd, w.geometry().center()), "в меню: виджет сел");
        wait(400);
        check(s.widgetCfg(snd).mode == 4 && Config::instance().findWidget(snd).valid(), "в меню: стал плиткой");
        check((s.widgetCfg(mon).mode == 4) == stacked, "в меню: сосед по стопке едет вместе");
        check(w.undoForTest(), "Ctrl+Z после переноса виджета в меню доступен");
        wait(100);
        check(s.widgetCfg(snd) == wasSnd && s.widgetCfg(mon) == wasMon && s.widgetStacks == wasStacks, "Ctrl+Z: место и стопка прежние");
        check(!Config::instance().findWidget(snd).valid() && Config::instance().stamp() == wasTiles, "Ctrl+Z: плитки прежние");
        check(Theme::Cell == wasCell, "Ctrl+Z: размер значков прежний");
        check(w.widgetForTest(snd) && !w.widgetForTest(snd)->isDocked(), "Ctrl+Z: виджет снова отдельным окном");
        // Обратно в меню — и вытащить мышью за край: стопка едет целиком, с Ctrl — один виджет
        for (const bool ctrl : {false, true})
        {
            if (!stacked)
                break;
            check(w.dockAtForTest(snd, w.geometry().center()), "стопка снова в меню");
            wait(400);
            Workspace* ws = w.workspaceForTest();
            const QPoint from = ws->widgetViewRect(snd).center();
            const QPoint out = ws->mapFromGlobal(w.geometry().topLeft() - QPoint(260, 200));
            const auto send = [&](QEvent::Type type, const QPoint& p, Qt::MouseButton b, Qt::MouseButtons bs) {
                QMouseEvent e(type, QPointF(p), QPointF(ws->mapToGlobal(p)), b, bs, ctrl ? Qt::ControlModifier : Qt::NoModifier);
                QCoreApplication::sendEvent(ws, &e);
            };
            const QByteArray inMenu = Config::instance().stamp();
            send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove, from + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseMove, out, Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, out, Qt::LeftButton, Qt::NoButton);
            wait(50);
            const WidgetStack* st = s.widgetStack(snd);
            const int around = s.widgetCfg(snd).mode;
            check(around >= 1 && around <= 3, "вытащили из меню: стал окном");
            check(ctrl || Theme::Cell == wasCell, "вытащили из меню: значки снова прежнего размера");
            check(ctrl ? !st && s.widgetCfg(mon).mode == 4 && Config::instance().findWidget(mon).valid()
                       : st && st->ids.size() == 2 && st->top == snd && !Config::instance().findWidget(mon).valid(),
                  ctrl ? "с Ctrl — один, сосед остался в меню" : "вытащили стопку — вышла целиком");
            check(w.undoForTest(), "Ctrl+Z после вытаскивания доступен");
            wait(100);
            check(s.widgetCfg(snd).mode == 4 && s.widgetCfg(mon).mode == 4 && Config::instance().stamp() == inMenu, "Ctrl+Z: стопка снова в меню");
            // Для второго круга — снова окном
            for (const QString& id : {mon, snd})
                Config::instance().removeWidgetTile(id);
            s.editWidget(snd) = wasSnd;
            s.editWidget(mon) = wasMon;
            s.widgetStacks = wasStacks;
            s.save();
            Config::instance().save();
            for (const QString& id : {mon, snd})
                if (WidgetBase* x = w.widgetForTest(id); x && x->isDocked())
                {
                    x->hide();
                    x->setDocked(nullptr);
                }
            ws->reload();
            w.layoutWidgetsForTest(menu);
        }
    }
    s = keep;
    s.save();
    Config::instance().layouts() = tilesKeep;
    Config::instance().save();
}

// Стопка из отдельных окон: положить один на другой, полистать, перенести, вынуть, убрать
void stackChecks(const QString& settingsFile, const QRect& menu, const QString& shotsDir)
{
    const QString mon = QStringLiteral("sysmon"), snd = QStringLiteral("mixer"), clk = QStringLiteral("clock");
    Settings& s = Settings::get();
    const Settings keep = s;
    for (WidgetCfg& c : s.widgets)
        c.mode = 0;
    const auto put = [&](const QString& id, QPoint at, QSize size) {
        WidgetCfg& c = s.editWidget(id);
        c.mode = c.back = 3;
        c.collapsed = false;
        c.pos = WidgetPos{true, at.x(), at.y()};
        c.size = size;
    };
    // Как у владельца: оба свободно слева от меню, рядом
    put(mon, QPoint(-700, 60), QSize(340, 307));
    put(snd, QPoint(-320, 60), QSize(280, 400));
    s.save();
    {
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.layoutWidgetsForTest(menu);
        WidgetBase* a = w.widgetForTest(mon);
        WidgetBase* b = w.widgetForTest(snd);
        check(a && b && a->isVisible() && b->isVisible(), "стопка окон: два свободных виджета на экране");
        if (!a || !b)
        {
            s = keep;
            s.save();
            return;
        }
        wait(600);
        const QPoint host = b->pos();
        drag(a, host + QPoint(-40, 30), false);
        check(a->windowOpacity() < 0.8, "стопка окон: над другим виджетом видно, куда ляжет");
        key(a, Qt::Key_Escape);
        wait(250);
        check(s.widgetStacks.isEmpty() && b->isVisible(), "стопка окон: Esc ничего не собирает");
        drag(a, host + QPoint(-40, 30));
        wait(500);
        const WidgetStack* st = s.widgetStack(mon);
        check(st && st->ids == QStringList({snd, mon}) && st->top == mon, "стопка окон: монитор лёг на звук");
        check(a->isVisible() && !b->isVisible() && a->pos() == host, "стопка окон: виден один, на месте нижнего");
        check(a->size() == QSize(280, 400).expandedTo(a->minSize()).expandedTo(b->minSize()), "стопка окон: размер нижнего, но не теснее, чем нужно обоим");
        if (!shotsDir.isEmpty())
            a->grab().save(shotsDir + QStringLiteral("/stack-windows-1.png"));
        const QSize size = a->size();
        const auto wheel = [](QWidget* on, int delta) {
            const QPointF at(on->width() / 2.0, 12);
            QWheelEvent e(at, on->mapToGlobal(at), QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(on, &e);
        };
        wheel(a, -120);
        check(b->isVisible() && !a->isVisible() && b->pos() == host && b->size() == size, "стопка окон: колесо показывает следующий на том же месте");
        wait(80);
        if (!shotsDir.isEmpty())
            b->grab().save(shotsDir + QStringLiteral("/stack-windows-2.png"));
        wait(400);
        if (!shotsDir.isEmpty())
            b->grab().save(shotsDir + QStringLiteral("/stack-windows-3.png"));
        for (const QWidget* c : b->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (c->metaObject()->className() == QByteArray("MixerView"))
                check(c->isVisible(), "стопка окон: содержимое после листания на месте");
        // Колесо над «Звуком»: у правого края, на заголовке и над устройствами листает, над ползунком — громкость
        const QSize bs = b->size();
        check(!b->wheelIsOwn(QPoint(bs.width() - 40, 75)) && !b->wheelIsOwn(QPoint(100, 15)) && !b->wheelIsOwn(QPoint(100, bs.height() - 20))
                  && b->wheelIsOwn(QPoint(100, 53)), "стопка окон: где колесо листает, а где меняет громкость");
        for (QWidget* c : b->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (c->metaObject()->className() == QByteArray("MixerView"))
            {
                const QPointF at(c->mapFrom(b, QPoint(bs.width() - 40, 75)));
                QWheelEvent e(at, c->mapToGlobal(at), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(c, &e);
                break;
            }
        check(a->isVisible() && !b->isVisible(), "стопка окон: колесо у правого края «Звука» листает");
        emit a->stackStep(1);
        wait(300);
        emit b->stackPick(1);
        wait(300);
        check(a->isVisible() && !b->isVisible(), "стопка окон: точка открывает свой виджет");
        const QPoint moved = host + QPoint(-60, 90);
        drag(a, moved);
        wait(400);
        emit a->stackStep(1);
        wait(300);
        check(b->isVisible() && b->pos() == moved, "стопка окон: переносится целиком");
    }
    {
        s.load();
        check(s.widgetStacks.size() == 1 && s.widgetStacks[0].top == snd, "стопка окон: пережила перезапуск");
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.layoutWidgetsForTest(menu);
        wait(500);
        WidgetBase* a = w.widgetForTest(mon);
        WidgetBase* b = w.widgetForTest(snd);
        check(b && b->isVisible() && (!a || !a->isVisible()), "стопка окон: после перезапуска виден тот же");
        // Свернули стопку: по квадратику на каждый виджет, нажатие раскрывает на нём
        s.widgetFold = 0;
        s.save();
        w.toggleFold(snd);
        wait(600);
        a = w.widgetForTest(mon);
        const FoldRow* row = w.foldRowForTest();
        check(a && a->isTiled() && b->isTiled() && row && row->tileRect(mon).isValid() && row->tileRect(snd).isValid(), "свёрнутая стопка: видны оба квадратика");
        if (row && !shotsDir.isEmpty())
            const_cast<FoldRow*>(row)->grab().save(shotsDir + QStringLiteral("/stack-tiles.png"));
        w.toggleFold(mon);
        wait(600);
        check(a && a->isVisible() && !a->isTiled() && !b->isVisible() && !b->isTiled() && s.widgetStack(mon) && s.widgetStack(mon)->top == mon,
              "свёрнутая стопка: нажали «Монитор» — раскрылась на нём");
        w.toggleFold(mon);
        wait(600);
        w.toggleFold(snd);
        wait(600);
        emit b->stackStep(1);
        wait(300);
        check(a && a->isVisible() && !b->isVisible() && a->height() == b->height(), "свёрнутая стопка: после раскрытия листается");
        s.widgetFold = 3;
        s.save();
        w.joinWindowStackForTest(clk, snd);
        wait(400);
        check(s.widgetStack(clk) && s.widgetStack(clk)->ids == QStringList({snd, clk, mon}), "стопка окон: добавили выключенный виджет");
        w.leaveWindowStackForTest(clk);
        wait(400);
        WidgetBase* c = w.widgetForTest(clk);
        check(!s.widgetStack(clk) && c && c->isVisible() && s.widgetStack(mon), "стопка окон: вынули — стоит отдельно");
    }
    // Выключили в настройках — вышел; остался один — стопки нет
    s.editWidget(mon).mode = 0;
    s.save();
    s.load();
    check(s.widgetStacks.isEmpty(), "стопка окон: остался один — обычный виджет");
    {
        QFile f(settingsFile);
        s.save();
        check(f.open(QIODevice::ReadOnly) && !f.readAll().contains("widgetStacks"), "стопка окон: лишнего в файле нет");
    }
    s = keep;
    s.save();
    s.apply();
}

void layoutChecks(const QString& settingsFile, const QRect& menu)
{
    const QString top = QStringLiteral("sysmon"), low = QStringLiteral("clock");
    const int gap = FloatingPanel::Gap, fold = WidgetBase::FoldHeight;
    {
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.layoutWidgetsForTest(menu);
        WidgetBase* a = w.widgetForTest(top);
        WidgetBase* b = w.widgetForTest(low);
        check(a && b && a->isVisible() && b->isVisible(), "оба виджета у левого края на месте");
        if (!a || !b)
            return;
        wait(600);
        for (int i = 0; i < 50 && !(a->introOffset().isNull() && b->introOffset().isNull()); ++i)
            wait(100);   // под нагрузкой появление (сдвиг introOffset) кончается позже
        const QRect full = a->geometry(), below = b->geometry();
        check(full.right() + 1 + gap == menu.left() && below.y() == full.bottom() + 1 + gap, "колонка слева от меню");
        if (full.right() + 1 + gap != menu.left() || below.y() != full.bottom() + 1 + gap)
            fprintf(stderr, "  меню x=%d y=%d; верхний %d,%d %dx%d (сдвиг %d,%d); нижний %d,%d %dx%d (сдвиг %d,%d)\n", menu.x(), menu.y(), full.x(), full.y(), full.width(),
                    full.height(), a->introOffset().x(), a->introOffset().y(), below.x(), below.y(), below.width(), below.height(), b->introOffset().x(), b->introOffset().y());

        emit a->foldToggleRequested();
        wait(350);
        check(a->isFolded() && a->height() == fold, "свёрнут до строки заголовка");
        check(b->y() == a->y() + fold + gap, "сосед снизу подтянулся");
        check(savedWidget(settingsFile, top)[QStringLiteral("collapsed")].toBool(), "collapsed записан в settings.json");

        emit a->foldToggleRequested();
        wait(350);
        check(!a->isFolded() && a->geometry() == full, "раскрыт — прежние место и высота");
        check(b->geometry() == below, "сосед вернулся");

        // Щелчок по заголовку и Enter/Space на шевроне
        mouse(a, QEvent::MouseButtonPress, Grab, a->pos() + Grab, Qt::LeftButton, Qt::LeftButton);
        mouse(a, QEvent::MouseButtonRelease, Grab, a->pos() + Grab, Qt::LeftButton, Qt::NoButton);
        wait(350);
        check(a->isFolded(), "щелчок по заголовку сворачивает");
        QAbstractButton* chevron = nullptr;
        for (QAbstractButton* btn : a->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly))
            if (btn->accessibleName() == QStringLiteral("Развернуть"))
                chevron = btn;
        check(chevron && chevron->isVisible() && chevron->width() >= 28 && chevron->height() >= 28,
              "у свёрнутого шеврон виден, цель не меньше 28 px");
        if (chevron)
        {
            key(chevron, Qt::Key_Return);
            wait(350);
            check(!a->isFolded() && a->height() == full.height(), "Enter на шевроне раскрывает");
            key(chevron, Qt::Key_Space);
            key(chevron, Qt::Key_Space, QEvent::KeyRelease);
            wait(350);
            check(a->isFolded(), "Space на шевроне сворачивает");
        }
    }
    {
        // Перезапуск: состояние из файла, раскрытие возвращает прежнюю высоту
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        Settings::get().load();
        w.layoutWidgetsForTest(menu);
        WidgetBase* a = w.widgetForTest(top);
        WidgetBase* b = w.widgetForTest(low);
        check(a && a->isFolded() && a->height() == fold, "после перезапуска остался свёрнутым");
        if (!a || !b)
            return;
        emit a->foldToggleRequested();
        wait(350);
        check(!a->isFolded() && a->height() == a->defaultSize().height(), "после перезапуска высота раскрытого прежняя");

        const QRect home = a->geometry();
        const QPoint away = home.topLeft() + QPoint(-110, 230);

        // Esc посреди переноса: ничего не меняется
        drag(a, away, false);
        check(a->isDragging(), "виджет у края берётся за заголовок");
        key(a, Qt::Key_Escape);
        wait(250);
        check(!a->isDragging() && a->pos() == home.topLeft(), "Esc вернул на место");
        check(savedWidget(settingsFile, top)[QStringLiteral("mode")].toInt() == 1, "после Esc режим прежний");

        // От края — в свободное место
        drag(a, away);
        wait(300);
        QJsonObject o = savedWidget(settingsFile, top);
        check(o[QStringLiteral("mode")].toInt() == 3, "оттащили от края — режим «свободно»");
        check(a->placement() == 3 && a->pos() == away, "стоит там, где отпустили");
        check(b->y() == home.y(), "сосед занял освободившееся место");

        // К правому краю
        drag(a, QPoint(menu.right() + 1 + gap + 20, menu.top() + 30));
        wait(300);
        o = savedWidget(settingsFile, top);
        check(o[QStringLiteral("mode")].toInt() == 2, "поднесли к правому краю — режим «справа»");
        check(a->pos() == QPoint(menu.right() + 1 + gap, menu.top()), "встал вплотную к правому краю");

        // И обратно к левому
        drag(a, home.topLeft() + QPoint(-15, 20));
        wait(300);
        check(savedWidget(settingsFile, top)[QStringLiteral("mode")].toInt() == 1 && a->geometry() == home, "вернули к левому краю");

        // Далеко от меню — на стол: сам виджет остаётся у меню, наружу уходит просьба положить копию
        QRect dropped;
        w.deskRect = [a](const QString&, const QPoint& corner, const QPoint&) { return QRect(corner, a->size()); };
        QObject::connect(&w, &StartWindow::deskDropRequested, &w, [&](const QString& id, const QRect& at) {
            if (id == top)
                dropped = at;
        });
        const QPoint far(menu.right() + 1 + 400, menu.top() + 40);
        drag(a, far, false);
        check(a->windowOpacity() < 0.9, "далеко от меню: виджет полупрозрачный, рамка обещает стол");
        key(a, Qt::Key_Escape);
        wait(250);
        check(!dropped.isValid() && a->geometry() == home, "Esc: на стол ничего не легло");
        drag(a, far);
        wait(400);
        check(dropped.topLeft() == far, "вытащили на стол: копия там, где отпустили");
        check(savedWidget(settingsFile, top)[QStringLiteral("mode")].toInt() == 1 && a->geometry() == home && a->windowOpacity() > 0.95, "вытащили на стол: сам виджет вернулся к меню");
    }
}

// У каждого виджета заголовок берётся мышью, даже когда поверх лежит его содержимое (микшер, поля ввода)
void headerChecks()
{
    Audio::setTestData({{QStringLiteral("a"), QStringLiteral("Динамики"), true}}, {});
    QWidget owner;
    owner.setAttribute(Qt::WA_DontShowOnScreen);
    owner.setGeometry(600, 100, 640, 600);
    for (const WidgetInfo& info : WidgetRegistry::all())
    {
        WidgetBase* w = info.create(&owner);
        w->setAttribute(Qt::WA_DontShowOnScreen);
        const QRect geo(QPoint(300, 100), w->defaultSize());
        w->setPlan(1, geo);
        w->setGeometry(geo);
        w->show();
        if (auto* recent = qobject_cast<RecentWidget*>(w))
            recent->setTestState(0);
        wait(50);
        QStringList ok;
        for (const QPoint& at : {QPoint(60, 6), QPoint(60, 15), QPoint(w->width() / 2, 6)})
        {
            // Через окно, как настоящая мышь: Qt сам находит виджет под курсором и ведёт за ним движения
            const QPoint from = w->pos() + at;
            const auto send = [&](QEvent::Type type, const QPoint& global, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent e(type, QPointF(at), QPointF(at), QPointF(global), button, buttons, Qt::NoModifier);
                QCoreApplication::sendEvent(w->windowHandle(), &e);
            };
            send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove, from + QPoint(40, 40), Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseMove, from + QPoint(60, 50), Qt::NoButton, Qt::LeftButton);
            if (w->isDragging())
                ok << QStringLiteral("%1,%2").arg(at.x()).arg(at.y());
            key(w, Qt::Key_Escape);
            send(QEvent::MouseButtonRelease, from, Qt::LeftButton, Qt::NoButton);
        }
        if (info.id != QLatin1String("claudelimits") && w->foldHeader().isEmpty())
            fprintf(stderr, "no title: %s %dx%d\n", qPrintable(info.id), w->width(), w->height());
        // Нажали и отпустили на заголовке — одно срабатывание
        if (const QRect head = w->foldHeader(); !head.isEmpty())
        {
            int toggles = 0;
            const auto c = QObject::connect(w, &WidgetBase::foldToggleRequested, w, [&toggles] { ++toggles; });
            const QPoint at(40, head.center().y()), from = w->pos() + at;
            for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
            {
                QMouseEvent e(type, QPointF(at), QPointF(at), QPointF(from), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w->windowHandle(), &e);
            }
            QObject::disconnect(c);
            if (toggles != 1)
                fprintf(stderr, "header click: %s %d\n", qPrintable(info.id), toggles);
            check(toggles == 1, "нажатие на заголовок сворачивает один раз");
        }
        if (ok.isEmpty())
            fprintf(stderr, "header: %s\n", qPrintable(info.id));
        check(!ok.isEmpty(), "виджет у края берётся за заголовок");
        w->hide();
    }
}

// ---------- снимки ----------

QImage render(QWidget* w)
{
    QImage img(w->size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    w->render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}

// Лист из колонок; bg — «обои» под стеклом
bool saveSheet(const QString& path, const QList<QList<QImage>>& columns, bool light)
{
    int height = 0, width = 16;
    for (const auto& col : columns)
    {
        int h = 16, cw = 0;
        for (const QImage& img : col)
        {
            h += img.height() + 12;
            cw = std::max(cw, img.width());
        }
        height = std::max(height, h);
        width += cw + 16;
    }
    QImage sheet(width, height, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(light ? QColor(196, 204, 214) : QColor(40, 44, 54));
    QPainter p(&sheet);
    int x = 16;
    for (const auto& col : columns)
    {
        int y = 16, cw = 0;
        for (const QImage& img : col)
        {
            p.drawImage(x, y, img);
            y += img.height() + 12;
            cw = std::max(cw, img.width());
        }
        x += cw + 16;
    }
    p.end();
    return sheet.save(path);
}

void shots(const QString& dir)
{
    QDir().mkpath(dir);
    Audio::setTestData({{QStringLiteral("a"), QStringLiteral("Динамики (Realtek)"), true}}, {});
    const char* skins[] = {"classic", "studio", "bento", "fluent", "glass"};
    for (int skin = 0; skin < 5; ++skin)
        for (const bool light : {false, true})
        {
            Settings& s = Settings::get();
            s = Settings();
            s.skin = skin;
            s.theme = light ? 1 : 0;
            s.effect = Settings::Effect::None;
            s.apply();

            QWidget owner;
            owner.setAttribute(Qt::WA_DontShowOnScreen);
            QList<QList<QImage>> folded(3), open(4);
            int n = 0, m = 0;
            for (const WidgetInfo& info : WidgetRegistry::all())
            {
                WidgetBase* w = info.create(&owner);
                w->setAttribute(Qt::WA_DontShowOnScreen);
                const QSize full = w->defaultSize();
                w->setPlan(3, QRect(QPoint(0, 0), full));
                w->resize(full);
                w->show();
                if (auto* recent = qobject_cast<RecentWidget*>(w))
                    recent->setTestState(0);   // настоящие недавние файлы на снимок не берём
                wait(50);
                w->setFoldFocus(true);   // развёрнутый: шеврон виден, с рамкой фокуса — видно, не накрывает ли он что-то
                wait(200);
                open[m++ % 4] << render(w);
                w->setFoldFocus(false);
                w->setFolded(true, false);
                w->resize(full.width(), WidgetBase::FoldHeight);
                wait(200);
                folded[n++ % 2] << render(w);
                if (info.id == QStringLiteral("timer"))
                {
                    w->setFoldFocus(true);
                    wait(200);
                    folded[2] << render(w);
                }
            }
            SlotHint hint(&owner);
            hint.showAt(QRect(0, 0, 280, 120), QStringLiteral("К левому краю"));
            folded[2] << render(&hint);
            hint.hide();

            const QString tail = QStringLiteral("-%1-%2.png").arg(QLatin1String(skins[skin]), light ? QStringLiteral("light") : QStringLiteral("dark"));
            check(saveSheet(dir + QStringLiteral("/n2-fold") + tail, folded, light), "снимок свёрнутых сохранён");
            check(saveSheet(dir + QStringLiteral("/n2-chevron") + tail, open, light), "снимок развёрнутых сохранён");
        }
}
}

// Панель меняет таймер через файл, открытое меню обязано это подхватить
static void timerFileChecks()
{
    QTemporaryDir dir;
    const QByteArray old = qgetenv("STARTMENU_TIMER_FILE");
    qputenv("STARTMENU_TIMER_FILE", (dir.path() + QStringLiteral("/timer.json")).toUtf8());
    {
        const auto put = [](qint64 left, qint64 total) {
            const QJsonObject t{{QLatin1String("running"), true}, {QLatin1String("endWall"), double(QDateTime::currentMSecsSinceEpoch() + left)}, {QLatin1String("left"), double(left)}, {QLatin1String("total"), double(total)}};
            QSaveFile f(TimerFile::path());
            f.open(QIODevice::WriteOnly);
            f.write(QJsonDocument(QJsonObject{{QLatin1String("mode"), 1}, {QLatin1String("timer"), t}}).toJson());
            return f.commit();
        };
        const auto waitFor = [](const std::function<bool()>& ok) {
            QElapsedTimer t;
            t.start();
            while (!ok() && t.elapsed() < 4000)
            {
                QCoreApplication::processEvents();
                QThread::msleep(10);
            }
            return ok();
        };
        const QString key = QStringLiteral("timer");
        TimerWidget w(nullptr);
        check(w.foldInfo().dim, "таймер: без файла не идёт");
        check(put(300000, 600000) && waitFor([&] { return !w.foldInfo().dim; }), "таймер: меню не увидело запуск");
        check(TimerFile::apply(key, TimerFile::Act::Pause) && waitFor([&] { return w.foldInfo().dim; }), "таймер: меню не увидело паузу с панели");
        check(w.foldInfo().bar > 0.45 && w.foldInfo().bar < 0.55, "таймер: на паузе остаток потерян");
        check(TimerFile::apply(key, TimerFile::Act::Resume) && waitFor([&] { return !w.foldInfo().dim; }), "таймер: меню не увидело продолжение");
        check(TimerFile::apply(key, TimerFile::Act::Reset) && waitFor([&] { return w.foldInfo().dim && w.foldInfo().bar > 0.999; }), "таймер: меню не увидело сброс");
        w.foldMiddle(); // старт в самом меню
        check(TimerFile::read().on(QDateTime::currentMSecsSinceEpoch()), "таймер: запуск в меню не записан");
        w.foldMiddle();
        check(!TimerFile::read().on(QDateTime::currentMSecsSinceEpoch()), "таймер: пауза в меню не записана");
    }
    if (old.isEmpty())
        qunsetenv("STARTMENU_TIMER_FILE");
    else
        qputenv("STARTMENU_TIMER_FILE", old);
}

int runFoldSelfTest(const QString& shotsDir)
{
    QStandardPaths::setTestModeEnabled(true);   // данные виджетов — в тестовой папке Qt
    QTemporaryDir tmp;
    const QString settingsFile = tmp.filePath(QStringLiteral("settings.json"));
    qputenv("STARTMENU_SETTINGS_FILE", settingsFile.toUtf8());
    Config& c = Config::instance();
    c.setFileOverride(tmp.filePath(QStringLiteral("items.json")));
    c.load();

    logicChecks();
    dockedMouseChecks();

    Settings& s = Settings::get();
    s = Settings();
    s.effect = Settings::Effect::None;
    s.snapWidgets = false;
    s.widgetFold = 3;   // эта часть — про «строкой»; квадратики проверяет runFoldTileChecks
    for (WidgetCfg& w : s.widgets)
        w.mode = 0;
    s.editWidget(QStringLiteral("sysmon")).mode = 1;
    s.editWidget(QStringLiteral("clock")).mode = 1;
    s.save();
    s.apply();

    const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
    const QRect menu(area.center().x() - 320, area.top() + 40, 640, std::min(720, area.height() - 80));
    layoutChecks(settingsFile, menu);
    headerChecks();
    stackChecks(settingsFile, menu, shotsDir);
    dockUndoChecks(menu);
    g_fails += runFoldTileChecks(settingsFile);
    timerFileChecks();

    if (!shotsDir.isEmpty())
        shots(shotsDir);

    if (g_fails == 0)
        printf("selftest-fold: OK\n");
    fflush(stdout);
    fflush(stderr);
    return g_fails ? 1 : 0;
}
