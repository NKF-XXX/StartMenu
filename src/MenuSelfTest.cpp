#include "MenuSelfTest.h"

#include "Shell.h"
#include <QImage>
#include <QPainter>
#include <QAbstractButton>
#include <QCoreApplication>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QTemporaryDir>

#include "Ask.h"
#include "Config.h"
#include "IconCache.h"
#include "Lang.h"
#include "MenuMotionSelfTest.h"
#include "RecentProjects.h"
#include "RecentRow.h"
#include "Settings.h"
#include "Skin.h"
#include "StartWindow.h"
#include "Theme.h"
#include "Updater.h"
#include "Workspace.h"
#include "widgets/WidgetRegistry.h"

void runStdButtonsSelfTest(const std::function<void(bool, const char*)>& check)
{
    const QString was = Lang::current();
    const char* cases[][3] = {{"ru", "Да", "Отмена"}, {"de", "Ja", "Abbrechen"}, {"en", "Yes", "Cancel"}};
    for (const auto& c : cases)
    {
        Lang::load(QString::fromLatin1(c[0]));
        const QDialogButtonBox box(QDialogButtonBox::Yes | QDialogButtonBox::Cancel);
        check(box.button(QDialogButtonBox::Yes)->text() == QString::fromUtf8(c[1])
                  && box.button(QDialogButtonBox::Cancel)->text() == QString::fromUtf8(c[2]),
              "lang: кнопки системных окон переведены");
    }
    Lang::load(was);
    runMenuMotionSelfTest(check);   // отсюда: эту функцию зовёт --selftest-menu
}

namespace
{
    // Окошки и меню самопроверки не должны мелькать на настоящем экране
    class OffScreen : public QObject
    {
    public:
        OffScreen() { qApp->installEventFilter(this); }
        bool eventFilter(QObject* o, QEvent* e) override
        {
            if (e->type() == QEvent::Polish)
                if (auto* w = qobject_cast<QWidget*>(o); w && w->isWindow())
                    w->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    };

    // Когда откроется окошко или меню (exec), отдать его act и закрыть
    void onPopup(const std::function<void(QWidget*)>& act)
    {
        QTimer::singleShot(50, qApp, [act] {
            for (QWidget* w : QApplication::topLevelWidgets())
                if (w->isVisible() && (qobject_cast<QMenu*>(w) || qobject_cast<QDialog*>(w)))
                {
                    act(w);
                    if (w->isVisible())
                        w->close();
                    return;
                }
        });
    }
}

// Клавиатура в папке, Delete, «Вернуть» после удалений и объединения, закрепление, «Не нашёл программу»
void runMenuFixSelfTest(const std::function<void(bool, const char*)>& check)
{
    QTemporaryDir tmp;
    Config& c = Config::instance();
    c.setFileOverride(tmp.filePath(QStringLiteral("items.json")));
    c.load();
    IconCache icons;
    { // правый клик → «Добавить ▸ Виджет»: каждый виджет, которого нет в меню, ровно один раз и со значком
        QMenu menu;
        Workspace::fillWidgetMenu(menu, 1.0);
        QStringList got;
        bool iconed = true;
        for (const QAction* a : menu.actions())
            if (const QString id = a->property("widget").toString(); !id.isEmpty())
            {
                got << id;
                iconed = iconed && !a->icon().isNull();
            }
        int off = 0;
        bool once = true;
        for (const WidgetInfo& info : WidgetRegistry::all())
            if (Settings::get().widgetCfg(info.id).mode == 0)
            {
                ++off;
                once = once && got.count(info.id) == 1;
            }
        check(once && iconed && got.size() == off, "меню «Добавить»: виджеты по разделам, каждый один раз и со значком");
    }
    Workspace w(&icons);
    int launched = 0;
    QObject::connect(&w, &Workspace::launched, [&] { ++launched; });
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.resize(1100, 560);
    w.show();
    { // пустое меню: Tab доходит до обеих кнопок подсказки, Enter нажимает
        const QList<Group> was = c.groups();
        c.groups().clear();
        w.reload();
        int all = 0;
        const auto link = QObject::connect(&w, &Workspace::allAppsRequested, [&] { ++all; });
        check(!w.activateFocus() && w.stepFocus(1) && w.stepFocus(1) && w.activateFocus() && all == 1,
              "пустое меню: второй Tab — «Все программы», Enter нажимает");
        check(!w.stepFocus(1) && !w.activateFocus() && w.stepFocus(-1) && w.activateFocus() && all == 2,
              "пустое меню: дальше Tab уходит к слоям, Shift+Tab возвращается с конца");
        QObject::disconnect(link);
        w.dropFocus();
        { // items.json испорчен, копии нет: пустой экран говорит об этом и ведёт к копиям
            QTemporaryDir broken;
            const QString file = broken.filePath(QStringLiteral("items.json"));
            const auto put = [&file](const char* text) {
                QFile f(file);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    f.write(text);
            };
            put("{\"version\": 3, \"layo");
            c.setFileOverride(file);
            c.load();
            check(c.damaged() && c.groups().isEmpty(), "повреждённый файл: замечен");
            c.save();
            c.load();
            check(c.damaged(), "повреждённый файл: сообщение переживает сохранение и перезапуск");
            w.reload();
            const int before = launched;
            w.stepFocus(1);
            check(w.activateFocus() && launched == before + 1, "повреждённый файл: первая кнопка открывает копии");
            put("{\"version\": 3, \"layouts\": [{\"name\": \"A\", \"groups\": [{\"tabs\": [{\"title\": \"g\", "
                "\"tiles\": [{\"name\": \"n\", \"path\": \"C:/a.exe\"}]}]}]}]}");
            c.load();
            check(!c.damaged() && !QFile::exists(file + QStringLiteral(".damaged")), "повреждённый файл: плитки вернулись — пометка убрана");
            put("");
            QFile::remove(file + QStringLiteral(".bak"));
            c.load();
            check(c.damaged(), "повреждённый файл: пустой файл без копии — тоже");
            c.setFileOverride(tmp.filePath(QStringLiteral("items.json")));
            c.load();
        }
        c.groups() = was;
        w.reload();
    }
    auto send = [&](QEvent::Type type, QPoint p, Qt::MouseButton btn, Qt::MouseButtons bs) {
        QMouseEvent ev(type, QPointF(p), QPointF(w.mapToGlobal(p)), btn, bs, Qt::NoModifier);
        QCoreApplication::sendEvent(&w, &ev);
    };
    auto drag = [&](QPoint from, QPoint to) {
        send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseMove, from + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        QCoreApplication::processEvents();
    };
    // Таких файлов нет: запуск в проверке ничего не открывает
    auto mk = [](const QString& n) {
        Tile t;
        t.item = Item{n, QStringLiteral("C:/selftest/") + n + QStringLiteral(".exe"), {}, {}};
        return t;
    };
    auto indexOf = [&](int g, const QString& name) {
        const auto& ts = c.groups()[g].tiles();
        for (int t = 0; t < ts.size(); ++t)
            if (ts[t].item.name == name)
                return t;
        return -1;
    };
    auto names = [&] {
        QStringList out;
        for (const Group& g : c.groups())
            for (const Tile& t : g.tiles())
                out << t.item.name;
        return out.join(QLatin1Char(','));
    };
    auto mkGroup = [&](const QString& title, const QStringList& names, int column) {
        Group g;
        g.title() = title;
        g.width = 8;
        g.column = column;
        for (const QString& n : names)
            g.tiles().append(mk(n));
        return g;
    };
    auto reset = [&](const QList<Group>& groups) {
        c.groups() = groups;
        c.normalize();
        w.resize(1100, 560);
        w.reload();
    };
    Tile folder = mk(QStringLiteral("dir"));
    folder.isFolder = true;
    folder.item.path.clear();
    for (const char* n : {"f0", "f1", "f2"})
        folder.children << mk(QString::fromLatin1(n)).item;
    Group one = mkGroup(QStringLiteral("One"), {QStringLiteral("p0"), QStringLiteral("p1")}, 0);
    one.tiles().prepend(folder);
    const Group two = mkGroup(QStringLiteral("Two"), {QStringLiteral("q0")}, 1);
    reset({one, two});

    // Enter открывает папку, стрелки ходят внутри, Enter запускает (файла нет — сообщение, а не запуск)
    const int launchedBefore = launched;
    w.moveFocus(0, 1);
    check(!WinShell::isUninstaller(QStringLiteral("Удаленный рабочий стол Chrome")) && WinShell::isUninstaller(QStringLiteral("Удалить Foo"))
              && WinShell::isUninstaller(QStringLiteral("Foo Uninstall")) && WinShell::isUninstaller(QStringLiteral("Деинсталлировать Foo")),
          "список программ: удаление отличается от «Удаленного»");
    check(w.activateFocus() && !w.toastShown(), "папка: Enter открывает");
    w.moveFocus(1, 0);
    check(w.activateFocus() && launched == launchedBefore && w.toastText().contains(QStringLiteral("f1")) && !w.undoAvailable(),
          "папка: стрелка и Enter доходят до ярлыка; нет файла — «Не нашёл программу», меню не закрывается");
    check(w.focusRemove() && c.groups()[0].tiles()[0].children.size() == 2 && w.undoAvailable(), "папка: Delete убирает ярлык");
    check(w.undoRemove() && c.groups()[0].tiles()[0].children.size() == 3, "папка: ярлык вернулся");
    w.closeFolder();

    // Delete на плитке: одна, следующий без выбора ничего не сносит
    reset({one, two});
    w.moveFocus(0, 1);
    w.moveFocus(1, 0);
    check(w.focusRemove() && c.groups()[0].tiles().size() == 2 && !w.focusRemove(), "Delete: одна плитка на один выбор");
    // Закрепили после открепления — «Вернуть» не стирает новое
    w.pinItem(mk(QStringLiteral("new")).item, 1);
    check(w.undoAvailable() && indexOf(1, QStringLiteral("new")) >= 0 && w.toastText().contains(QStringLiteral("Two")), "закрепить: названа группа, есть «Вернуть»");
    check(w.undoRemove() && indexOf(1, QStringLiteral("new")) < 0 && c.groups()[0].tiles().size() == 2 && w.undoRemove() && c.groups()[0].tiles().size() == 3
              && !w.undoAvailable(), "Ctrl+Z подряд: сначала закрепление, потом открепление");
    // Несколько шагов разного рода, среди них записанные сами; правка мимо меню цепочку обрывает, а не стирается
    {
        reset({one, two});
        const QByteArray start = c.stamp();
        w.ungroup(0, 0);
        check(c.groups()[0].tiles().size() == 5 && w.undoRemove() && c.stamp() == start && c.groups()[0].tiles()[0].isFolder, "папка: разобрали и вернули");
        w.moveFocus(0, 1);
        w.activateFocus();
        w.takeOut(1);
        check(c.groups()[0].tiles()[0].children.size() == 2 && w.undoRemove() && c.stamp() == start, "папка: вынесли и вернули");
        w.closeFolder();
        c.groups()[1].title() = QStringLiteral("Renamed");
        w.commitForTest();
        check(w.undoAvailable() && !w.toastShown(), "переименование: шаг записан сам, без сообщения");
        w.ungroup(0, 0);
        c.groups()[0].width = 12;
        w.commitForTest();
        check(w.undoRemove() && c.groups()[0].width == 8 && w.undoRemove() && c.groups()[0].tiles()[0].isFolder
                  && w.undoRemove() && c.stamp() == start && !w.undoRemove(), "Ctrl+Z три раза: ширина, папка, название");
        w.ungroup(0, 0);
        w.showNotice(QStringLiteral("n"));
        w.expireToast();
        check(w.undoAvailable() && w.undoRemove() && c.stamp() == start, "сообщение без кнопки не съедает отмену");
        w.ungroup(0, 0);
        c.groups()[1].title() = QStringLiteral("elsewhere");
        w.reload();
        check(!w.undoAvailable() && !w.undoRemove() && c.groups()[0].tiles().size() == 5, "правка мимо меню: прежний шаг не применяется");
        reset({one, two});
        w.forgetUndo();
    }
    w.pinItem(mk(QStringLiteral("new")).item, 1);
    w.pinItem(mk(QStringLiteral("lone")).item, -2);
    check(c.groups().size() == 3 && c.groups().last().loose, "закрепить: отдельным ярлыком");
    reset({c.groups().last(), two});
    w.pinItem(mk(QStringLiteral("first")).item, -3);
    check(indexOf(1, QStringLiteral("first")) >= 0, "закрепить из поиска: в группу, а не в свободный блок");

    // Бросили плитку на середину другой — папка; «Вернуть» возвращает обе
    reset({mkGroup(QStringLiteral("One"), {QStringLiteral("p0"), QStringLiteral("p1")}, 0), two});
    const QString plain = names();
    drag(w.tileViewRect(0, 0).center(), w.tileViewRect(0, 1).center());
    check(c.groups()[0].tiles().size() == 1 && c.groups()[0].tiles()[0].isFolder && w.undoAvailable(), "папка: объединение");
    check(w.undoRemove() && names() == plain, "папка: объединение отменено");
    // Утащили последнюю плитку — группа пропала и возвращается
    drag(w.tileViewRect(1, 0).center(), QPoint(w.tileViewRect(0, 1).right() - 2, w.tileViewRect(0, 1).center().y()));
    check(c.groups().size() == 1 && w.undoAvailable() && w.toastText().contains(QStringLiteral("Two")), "перенос последней: группа убрана");
    check(w.undoRemove() && c.groups().size() == 2 && c.groups()[1].title() == QLatin1String("Two"), "перенос последней: группа вернулась");

    // Вкладка и группа: удалить и вернуть; виджет группы возвращается в меню
    QHash<QString, QWidget*> live;
    QStringList adopted;
    w.widgetFor = [&](const QString& id) -> QWidget* {
        if (!live.contains(id))
            live.insert(id, new QWidget(&w));
        return live.value(id);
    };
    w.widgetAdopt = [&](const QString& id) { adopted << id; };
    Group withWidget = mkGroup(QStringLiteral("W"), {QStringLiteral("w0")}, 0);
    Tile clock;
    clock.widget = QStringLiteral("clock");
    clock.cells = QSize(4, 4);
    withWidget.tiles().append(clock);
    withWidget.tabs.append(Tab{QStringLiteral("Second"), {mk(QStringLiteral("s0"))}});
    reset({withWidget, two});
    c.groups()[0].activeTab = 1;
    w.deleteTab(0);
    check(c.groups()[0].tabs.size() == 1 && w.undoRemove() && c.groups()[0].tabs.size() == 2, "вкладка: удалена и вернулась");
    c.groups()[0].activeTab = 0;   // виджет — на первой вкладке
    w.reload();
    w.deleteGroup(0);
    check(c.groups().size() == 1 && !c.findWidget(QStringLiteral("clock")).valid() && live.value(QStringLiteral("clock"))->isHidden(),
          "группа: удалена вместе с виджетом");
    adopted.clear();
    check(w.undoRemove() && c.groups().size() == 2 && c.findWidget(QStringLiteral("clock")).valid()
              && adopted == QStringList{QStringLiteral("clock")} && !w.widgetViewRect(QStringLiteral("clock")).isEmpty(),
          "группа: вернулась, виджет на месте");
    {
        {
            QImage framed(256, 256, QImage::Format_ARGB32_Premultiplied), solid;
            framed.fill(Qt::transparent);
            solid = framed.copy();
            QPainter fp(&framed);
            fp.setPen(QColor(200, 200, 200, 90));
            fp.drawRect(1, 1, 253, 253);
            fp.fillRect(104, 104, 48, 48, Qt::red);
            fp.end();
            QPainter sp(&solid);
            sp.fillRect(8, 8, 240, 240, Qt::red);
            sp.end();
            check(WinShell::framedIcon(framed) && !WinShell::framedIcon(solid) && !WinShell::framedIcon(QImage()), "мелкий значок в рамке узнаётся");
        }
        // Пропавшая программа: файла нет или ярлык ведёт в никуда; вынутый диск и адреса — не в счёт
        QTemporaryDir tmp;
        const QString exe = tmp.filePath(QStringLiteral("a.exe")), lnk = tmp.filePath(QStringLiteral("a.lnk"));
        QFile f(exe);
        const bool made = f.open(QIODevice::WriteOnly);
        f.close();
        QFile::link(exe, lnk);
        const bool alive = !Workspace::fileGone(exe) && !Workspace::fileGone(lnk);
        QFile::remove(exe);
        check(made && alive && Workspace::fileGone(exe) && Workspace::fileGone(lnk) && !Workspace::fileGone(QStringLiteral("https://a.ru/x"))
                  && !Workspace::fileGone(QStringLiteral("shell:AppsFolder\\x")), "пропавшая программа: файл и ярлык");
        w.setMissingForTest({exe.toLower()});
        check(w.missingForTest(Item{QStringLiteral("A"), exe, {}, {}}) && !w.missingForTest(Item{QStringLiteral("B"), lnk, {}, {}}), "пропавшая программа: отмечена только она");
        w.setMissingForTest({});
    }
    {
        c.layouts().append(Layout{QStringLiteral("Spare"), {two}});
        const QList<Layout> before = c.layouts();
        const int active = c.activeLayout();
        c.layouts().removeAt(active);
        c.setActiveLayout(0);
        w.reload();
        w.offerLayerUndo(before, active, before[active].name);
        adopted.clear();
        check(w.undoRemove() && c.layouts().size() == before.size() && c.activeLayout() == active
                  && c.findWidget(QStringLiteral("clock")).valid() && adopted == QStringList{QStringLiteral("clock")},
              "слой: удалённый вернулся вместе с виджетом");
        c.layouts().removeLast();
    }
    { // плитка сцены: значков столько, сколько программ, все внутри квадрата значка и не налезают
        const QRect box(10, 20, 48, 48);
        bool ok = true;
        for (int n = 0; n <= 7; ++n)
        {
            const QList<QRect> cells = Workspace::sceneCells(n, box);
            ok = ok && cells.size() == qMin(n, 4);
            for (int i = 0; i < cells.size(); ++i)
            {
                ok = ok && box.contains(cells[i]);
                for (int j = 0; j < i; ++j)
                    ok = ok && !cells[i].intersects(cells[j]);
            }
        }
        check(ok && Workspace::sceneCells(1, box) == QList<QRect>{box}, "сцена: значков по числу программ, без пустых клеток");
    }
    { // сайт одним окном: название идёт за адресом, пока его не вписали сами
        const auto suggest = [](const QString& u) { return Config::itemFromUrl(u).name; };
        const auto dlg = Ask::makeSite(&w, QStringLiteral("t"), {}, {}, suggest);
        auto* address = dlg->findChild<QLineEdit*>(QStringLiteral("askValue"));
        auto* name = dlg->findChild<QLineEdit*>(QStringLiteral("askName"));
        const QList<QPushButton*> buttons = dlg->findChildren<QPushButton*>();
        check(address && name && buttons.size() == 2 && !buttons[0]->isEnabled(), "сайт: два поля в одном окне, без адреса не сохранить");
        address->setText(QStringLiteral("youtube.com"));
        check(name->text() == QStringLiteral("YouTube") && buttons[0]->isEnabled(), "сайт: название подставлено из адреса");
        name->selectAll();
        name->insert(QStringLiteral("Mine"));
        emit name->textEdited(name->text());
        address->setText(QStringLiteral("github.com"));
        check(name->text() == QStringLiteral("Mine"), "сайт: своё название не затирается");
        const auto kept = Ask::makeSite(&w, QStringLiteral("t"), QStringLiteral("https://github.com"), QStringLiteral("Work"), suggest);
        check(kept->findChild<QLineEdit*>(QStringLiteral("askName"))->text() == QStringLiteral("Work"), "сайт: правка адреса хранит название плитки");
        bool good = true, bad = false;
        for (const char* u : {"youtube.com", "www.ya.ru/maps?x=1#top", "https://github.com/a/b", "пример.рф", "https://сайт.рф/путь",
                              "localhost", "localhost:3000/app", "192.168.0.1", "192.168.0.1:8080/x", "http://router", " youtube.com ",
                              "user@host.example.org:21", "[::1]:80"})
            good = good && Config::looksLikeAddress(QString::fromUtf8(u));
        for (const char* u : {"", "!!! мусор <>", ".....", "привет", "you tube.com", "youtube", "!!!.<>", "https://", "a.", ".com", "3.14"})
            bad = bad || Config::looksLikeAddress(QString::fromUtf8(u));
        check(good, "сайт: настоящие адреса принимаются");
        check(!bad, "сайт: мусор не сохранить");
        address->setText(QStringLiteral("!!! мусор <>"));
        check(!buttons[0]->isEnabled(), "сайт: «Сохранить» недоступна, пока адрес не похож на адрес");
        check(Config::itemFromUrl(QStringLiteral("192.168.0.1")).name == QStringLiteral("192.168.0.1")
                  && !Config::itemFromUrl(QStringLiteral("http://%%")).name.isEmpty(), "сайт: без названия подписан адресом");
    }
    { // пустой слой называет слой с плитками; если плиток нет нигде — обычный пустой экран
        const QList<Layout> before = c.layouts();
        const int active = c.activeLayout();
        c.layouts() = {{QStringLiteral("A"), {two}}, {QStringLiteral("B"), {two}}};
        c.setActiveLayout(0);
        c.setActiveLayout(1);
        c.setActiveLayout(0);
        c.layouts().append({QStringLiteral("C"), {}});
        c.setActiveLayout(1);
        c.setActiveLayout(2);
        check(Workspace::tilesLayer() == QStringLiteral("B"), "пустой слой: назван тот, откуда пришли");
        c.layouts()[1].groups.clear();
        check(Workspace::tilesLayer() == QStringLiteral("A"), "пустой слой: иначе первый с плитками");
        c.layouts()[0].groups.clear();
        check(Workspace::tilesLayer().isEmpty(), "пустой слой: плиток нигде нет — обычная подсказка");
        c.layouts()[0].groups = {Group{}};
        check(Workspace::tilesLayer().isEmpty(), "пустой слой: пустые группы — не плитки");
        c.layouts() = before;
        c.setActiveLayout(active);
    }
    { // виджет отдельным блоком — на одной линии с карточкой соседней группы
        const int skin = Skin::current().kind();
        Group alone;
        alone.loose = true;
        alone.column = 1;
        Tile only;
        only.widget = QStringLiteral("clock");
        only.cells = QSize(4, 4);
        alone.tiles().append(only);
        const Group apps = mkGroup(QStringLiteral("Apps"), {QStringLiteral("a0"), QStringLiteral("a1")}, 0);
        Skin::select(Skin::Classic);
        reset({apps, alone});
        check(w.tileViewRect(1, 0).top() == w.tileViewRect(0, 0).top() - Theme::GroupHeader, "виджет рядом с группой: общий верх");
        Skin::select(Skin::Studio);
        reset({apps, alone});
        check(w.tileViewRect(1, 0).top() == w.tileViewRect(0, 0).top() - Theme::GroupHeader + 6, "виджет рядом с группой в «Студии»: по верху карточки");
        Skin::select(skin);
    }
    w.widgetFor = nullptr;
    w.widgetAdopt = nullptr;
    qDeleteAll(live);
}

namespace
{
    Group panelGroup(const QString& title, int column, int tiles)
    {
        Group g;
        g.title() = title;
        g.width = 6;
        g.column = column;
        for (int i = 0; i < tiles; ++i)
            g.tiles().append(Tile{Item{title + QString::number(i), QStringLiteral("C:/selftest/") + title + QString::number(i) + QStringLiteral(".exe"), {}, {}},
                                  TileSize::Medium});
        return g;
    }

    // Номера читаются рядами: выше — меньше, в одном ряду левее — меньше
    bool readingOrder(const Workspace& w)
    {
        for (int a = 0; a < w.groupCount(); ++a)
            for (int b = 0; b < w.groupCount(); ++b)
            {
                const QRect ra = w.groupViewRect(a), rb = w.groupViewRect(b);
                const bool sameRow = qAbs(ra.top() - rb.top()) < Theme::GroupHeader / 2;
                if (a != b && (sameRow ? ra.left() < rb.left() : ra.top() < rb.top()) && w.groupNumber(a) >= w.groupNumber(b))
                    return false;
            }
        return true;
    }
}

void runMenuPanelSelfTest(const std::function<void(bool, const char*)>& check)
{
    QTemporaryDir tmp;
    const QByteArray settingsWas = qgetenv("STARTMENU_SETTINGS_FILE");
    qputenv("STARTMENU_SETTINGS_FILE", tmp.filePath(QStringLiteral("settings.json")).toUtf8());
    const Settings keep = Settings::get();
    const bool motionWas = Theme::MotionOn;
    const QString langWas = Lang::current();
    Theme::MotionOn = false;
    RecentRow::blockReading();        // настоящие недавние файлы проверка не читает
    RecentProjects::setFake({});

    // «Недавнее» выключено по умолчанию — и у тех, у кого в файле настроек такого поля ещё нет
    {
        QFile f(Settings::filePath());
        if (f.open(QIODevice::WriteOnly))
            f.write("{\"width\": 1400}");
        f.close();
        Settings::get() = Settings();
        Settings::get().load();
        check(!Settings().recentRow && !Settings::get().recentRow, "недавнее: по умолчанию выключено");
        Settings::get().recentRow = true;
        Settings::get().save();
        Settings::get() = Settings();
        Settings::get().load();
        check(Settings::get().recentRow, "недавнее: настройка переживает запись");
    }
    Settings::get() = Settings();
    Settings::get().effect = Settings::Effect::None;
    Settings::get().lastSeenVersion = Updater::currentVersion();
    Settings::get().checkUpdates = false;
    Settings::get().systemMonitor = false;
    Settings::get().mediaPlayer = 0;
    Settings::get().apply();

    Config& c = Config::instance();
    c.setFileOverride(tmp.filePath(QStringLiteral("items.json")));
    c.load();
    Group tabs = panelGroup(QStringLiteral("B"), 1, 2);
    tabs.tabs.append(Tab{QStringLiteral("Second"), {}});
    tabs.activeTab = 1;
    const QList<Group> groups{panelGroup(QStringLiteral("A"), 0, 3), tabs, panelGroup(QStringLiteral("C"), 2, 3),
                              panelGroup(QStringLiteral("D"), 0, 3)};
    c.groups() = groups;
    c.normalize();
    {
        IconCache icons;
        Workspace w(&icons);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1300, 600);
        w.show();
        w.reload();
        check(w.groupNumber(0) == 1 && w.groupNumber(1) == 2 && w.groupNumber(2) == 3 && w.groupNumber(3) == 4,
              "номера: сначала верхний ряд слева направо, потом следующий");
        w.focusGroupNumber(2);
        check(c.groups()[1].tiles().isEmpty() && !w.focusRemove(), "номера: Alt+2 ведёт в пустую вкладку второй группы");
        w.focusGroupNumber(3);
        check(w.focusRemove() && c.groups()[2].tiles().size() == 2, "номера: Alt+3 ведёт в третью");
        w.undoRemove();
        { // «Переименовать группу…» в меню плитки: с клавиатуры иначе группу не переименовать
            const OffScreen off;
            w.focusGroupNumber(3);
            bool offered = false;
            onPopup([&offered](QWidget* popup) {
                auto* menu = qobject_cast<QMenu*>(popup);
                for (QAction* a : menu ? menu->actions() : QList<QAction*>())
                    if (a->text() == TXT("Переименовать группу…"))
                    {
                        offered = true;
                        onPopup([](QWidget* dlg) {
                            if (auto* field = dlg->findChild<QLineEdit*>(QStringLiteral("askValue")))
                            {
                                field->setText(QStringLiteral("Монтаж"));
                                static_cast<QDialog*>(dlg)->accept();
                            }
                        });
                        menu->setActiveAction(a);
                        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                        QCoreApplication::sendEvent(menu, &enter);
                    }
            });
            w.focusMenu();
            check(offered && c.groups()[2].title() == QStringLiteral("Монтаж"), "меню плитки: переименовывает группу");
        }
        w.resize(420, 700);
        check(readingOrder(w), "номера: в узком меню — тоже по видимому порядку");
        w.resize(1300, 600);

        const QRect add = w.addViewRect(1);
        check(add.width() >= 24 && add.height() >= 24 && add.top() >= w.groupViewRect(1).top() - 2
                  && !add.intersects(w.tileViewRect(0, 0)), "«+»: цель не меньше 24×24, в заголовке");
        w.addApps(1, {Item{QStringLiteral("new"), QStringLiteral("C:/selftest/new.exe"), {}, {}}});
        check(c.groups()[1].tiles().size() == 1 && c.groups()[1].tabs[0].tiles.size() == 2 && w.undoAvailable(),
              "«+»: программа легла в открытую вкладку");
        check(w.undoRemove() && c.groups()[1].tiles().isEmpty(), "«+»: добавление отменяется «Вернуть»");
    }

    // Перенос — «Вернуть» и Ctrl+Z, точно на прежнее место; «Подписи во всех группах» — тоже с «Вернуть»
    c.groups() = groups;
    c.normalize();
    {
        IconCache icons;
        Workspace w(&icons);
        QWidget widgetBody(&w);
        w.widgetFor = [&widgetBody](const QString&) { return &widgetBody; };
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1300, 600);
        w.show();
        w.reload();
        auto send = [&w](QEvent::Type type, QPoint p, Qt::MouseButton btn, Qt::MouseButtons bs) {
            QMouseEvent ev(type, QPointF(p), QPointF(w.mapToGlobal(p)), btn, bs, Qt::NoModifier);
            QCoreApplication::sendEvent(&w, &ev);
        };
        auto drag = [&send](QPoint from, QPoint to) {
            send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove, from + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
            QCoreApplication::processEvents();
        };
        const auto moveFirst = [&w, &drag] {
            const QRect to = w.tileViewRect(2, 2);
            drag(w.tileViewRect(0, 0).center(), QPoint(to.right() - 2, to.center().y()));
        };
        const QByteArray start = c.stamp();
        moveFirst();
        check(c.stamp() != start && w.toastShown() && w.undoAvailable() && w.toastText().contains(QStringLiteral("A0")), "перенос: есть «Вернуть»");
        w.expireToast();
        check(!w.toastShown() && w.undoAvailable(), "перенос: сообщение погасло, Ctrl+Z остаётся");
        c.groups()[1].activeTab = 0;
        w.reload();   // сходили в поиск и обратно, открыли соседнюю вкладку
        check(w.undoAvailable() && w.undoRemove() && c.stamp() == start, "перенос: точно на прежнее место");
        moveFirst();
        w.pinItem(Item{QStringLiteral("late"), QStringLiteral("C:/selftest/late.exe"), {}, {}}, 0);
        w.expireToast();
        check(w.undoRemove() && w.undoRemove() && c.stamp() == start, "перенос: после закрепления Ctrl+Z возвращает и его, и перенос");
        moveFirst();
        c.groups()[0].title() = QStringLiteral("elsewhere");
        check(!w.undoRemove() && c.groups()[0].title() == QLatin1String("elsewhere"), "перенос: правку мимо меню «Вернуть» не стирает");
        moveFirst();
        w.forgetUndo();
        check(!w.undoAvailable(), "перенос: меню закрыли — отмены нет");

        Tile clock;
        clock.widget = QStringLiteral("clock");
        clock.cells = QSize(4, 4);
        c.groups() = groups;
        c.groups()[0].tiles().append(clock);
        c.normalize();
        w.reload();
        const QByteArray withClock = c.stamp();
        drag(w.tileViewRect(0, 3).center(), QPoint(w.groupViewRect(2).center().x(), w.groupViewRect(2).bottom() + 60));
        check(c.stamp() != withClock && w.undoAvailable(), "перенос виджета: есть «Вернуть»");
        check(w.undoRemove() && c.stamp() == withClock, "перенос виджета: точно на прежнее место");

        c.groups() = groups;
        c.groups()[0].labels = 0;
        c.groups()[2].tiles()[0].label = 1;
        c.normalize();
        w.reload();
        const QByteArray labelled = c.stamp();
        const Settings look = Settings::get();
        Settings::get().save();   // переключатель перечитывает временный файл
        const bool shown = look.showLabels;
        w.setAllLabelsForTest(!shown);
        check(c.groups()[0].labels == -1 && c.groups()[2].tiles()[0].label == -1 && Settings::get().showLabels != shown && w.undoAvailable(),
              "подписи во всех группах: есть «Вернуть»");
        check(w.undoRemove() && c.stamp() == labelled && Settings::get().showLabels == shown, "подписи во всех группах: личный выбор вернулся");
        Settings::get() = look;
        Settings::get().save();
        Settings::get().apply();
        // Размер клетки держится: перенос его не меняет, меняют окно и новое, не влезшее по ширине
        {
            c.groups() = groups;
            c.normalize();
            w.refit();
            w.reload();
            const int cell = Theme::Cell;
            w.resize(900, 420);
            check(Theme::Cell < cell, "размер значков: окно тянут — подгонка заново");
            w.resize(1300, 600);
            check(Theme::Cell == cell, "размер значков: окно вернули — клетка прежняя");
            c.groups().append(panelGroup(QStringLiteral("D"), 0, 16));
            c.groups().append(panelGroup(QStringLiteral("E"), 3, 16));
            c.normalize();
            w.reload();
            const int added = Theme::Cell;
            check(added < cell, "размер значков: новое не влезло по ширине — подгонка, а не прокрутка вбок");
            moveFirst();
            check(Theme::Cell == added, "размер значков: перенос клетку не меняет");
        }

        // Переименование группы: старое название не просвечивает из-под поля
        const QPoint head(w.groupViewRect(0).left() + 20, w.groupViewRect(0).top() + Theme::GroupHeader / 2);
        send(QEvent::MouseButtonDblClick, head, Qt::LeftButton, Qt::LeftButton);
        auto* field = w.findChild<QLineEdit*>();
        check(field && w.titleCoveredForTest(0) && !w.titleCoveredForTest(2), "переименование: заголовок под полем не рисуется");
        if (field)
        {
            QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QCoreApplication::sendEvent(field, &esc);
        }
        check(!w.titleCoveredForTest(0), "переименование: закончили — заголовок на месте");
        w.widgetFor = nullptr;
    }

    c.groups() = groups;
    for (int i = 0; i < 4; ++i)
        c.layouts().append({QStringLiteral("Очень длинный слой %1").arg(i), {}});
    c.normalize();
    {
        StartWindow w(true);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.setAppsForTest({Item{QStringLiteral("App"), QStringLiteral("C:/selftest/app.exe"), {}, {}}});
        w.setFixedSize(1400, 620);
        w.show();
        QCoreApplication::processEvents();
        auto* tiles = w.findChild<Workspace*>();

        QKeyEvent down(QEvent::KeyPress, Qt::Key_Alt, Qt::AltModifier);
        QCoreApplication::sendEvent(&w, &down);
        check(tiles->numbersShown(), "Alt: номера видны, пока зажат");
        QKeyEvent up(QEvent::KeyRelease, Qt::Key_Alt, Qt::NoModifier);
        QCoreApplication::sendEvent(&w, &up);
        check(!tiles->numbersShown(), "Alt: отпустили — убраны");
        QCoreApplication::sendEvent(&w, &down);
        QEvent away(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&w, &away);
        check(!tiles->numbersShown(), "Alt: фокус ушёл — убраны");

        auto* apps = qobject_cast<QAbstractButton*>(w.allAppsForTest());
        for (const char* lang : {"ru", "de"})
        {
            Lang::load(QString::fromLatin1(lang));
            for (const int width : {1400, 1100, 900, 760, 620})
            {
                w.setFixedSize(width, 620);
                QCoreApplication::processEvents();
                bool clear = true;
                for (const QRect& r : w.layerRectsForTest())
                    clear = clear && (apps->isHidden() || !r.intersects(apps->geometry()));
                check(clear && (apps->isHidden() || (w.rect().contains(apps->geometry()) && apps->width() >= 24)),
                      "«Все приложения»: не наезжает на слои и не выходит за окно");
            }
        }
        Lang::load(langWas);
        w.setFixedSize(1400, 620);
        QCoreApplication::processEvents();
        check(!apps->isHidden() && apps->toolTip().isEmpty(), "«Все приложения»: в широком меню — словами");
        apps->click();
        check(tiles->isHidden() && !apps->isHidden() && apps->accessibleName() == TXT("Плитки"), "«Все приложения»: открывает список");
        apps->click();
        check(!tiles->isHidden() && apps->accessibleName() == TXT("Все программы"), "«Плитки»: возвращает");
        w.setQuery(QStringLiteral("a"));
        check(apps->isHidden(), "поиск: кнопки нет");
        QKeyEvent erase(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
        QCoreApplication::sendEvent(&w, &erase);
        check(!apps->isHidden(), "поиск стёрли: кнопка вернулась");

        check(!w.recentRowForTest(), "недавнее выключено: ряда нет, ничего не читается");
        const int fullHeight = tiles->height();
        Settings::get().recentRow = true;
        Settings::get().save();
        w.reloadSettings();
        w.setFixedSize(1400, 620);
        QCoreApplication::processEvents();
        RecentRow* row = w.recentRowForTest();
        check(row && row->isHidden() && tiles->height() == fullHeight, "недавнее: пока не прочитано — ряда нет");
        if (row)
        {
            row->setFake({});
            check(!row->isHidden() && tiles->geometry().bottom() < row->geometry().top(), "недавнее: пустая история — ряд со строкой «появится»");
        }
        if (row)
        {
            row->setFake(RecentRow::demoItems());
            check(!row->isHidden() && row->shownCount() == 5 && tiles->geometry().bottom() < row->geometry().top()
                      && tiles->height() <= fullHeight - RecentRow::Height && w.rect().contains(row->geometry()),
                  "недавнее: ряд под группами, не поверх них");
            w.setFixedSize(1400, 360);
            QCoreApplication::processEvents();
            check(row->isHidden() && tiles->geometry().bottom() > 360 - 60, "недавнее: низкое меню ряд прячет");
            w.setFixedSize(1400, 620);
            apps->click();
            check(row->isHidden(), "недавнее: во «Всех приложениях» ряда нет");
            apps->click();
            check(!row->isHidden(), "недавнее: на плитках снова виден");
            Settings::get().recentRow = false;
            Settings::get().save();
            w.reloadSettings();
            check(row->isHidden(), "недавнее: выключили — ряд убран");
        }

        // Десять слоёв: лишние — в «…», номера не съезжают
        const QList<Layout> layersWas = c.layouts();
        const int activeWas = c.activeLayout();
        c.layouts() = {};
        for (int i = 0; i < 10; ++i)
            c.layouts().append({QStringLiteral("Очень длинный слой %1").arg(i), {}});
        c.setActiveLayout(0);
        for (const int width : {1400, 900, 600})
        {
            w.setFixedSize(width, 620);
            for (const int active : {0, 7})
            {
                w.switchLayerForTest(active);
                w.reloadSettings();
                QCoreApplication::processEvents();
                QList<QRect> rects = w.layerRectsForTest();
                const QRect add = rects.takeLast(), more = w.layerMoreForTest();
                QList<QRect> seen = QList<QRect>{more, add, apps->geometry()};
                bool numbers = rects.size() == 10;
                for (int i = 0; i < rects.size(); ++i)
                    if (!rects[i].isNull())
                    {
                        numbers = numbers && w.layerAtForTest(rects[i].center()) == i;
                        seen << rects[i];
                    }
                bool apart = true;
                for (int i = 0; i < seen.size(); ++i)
                    for (int j = i + 1; j < seen.size(); ++j)
                        apart = apart && (seen[i].isNull() || seen[j].isNull() || !seen[i].intersects(seen[j]));
                for (const QRect& r : std::as_const(seen))
                    apart = apart && (r.isNull() || w.rect().contains(r));
                QMenu menu;
                w.fillLayersMenuForTest(menu);
                int items = 0;
                for (const QAction* a : menu.actions())
                    items += !a->isSeparator();
                const QByteArray at = QByteArray::number(width) + ", слой " + QByteArray::number(active);
                check(numbers && !rects.value(active).isNull(), ("слои: открытый на виду, номера вкладок на месте, " + at).constData());
                check(apart && !apps->isHidden() && !more.isNull() && w.layerAtForTest(more.center()) == -3,
                      ("слои: ничего не налезает, «Все программы» и «…» на месте, " + at).constData());
                check(items == (add.isNull() ? 11 : 10) && menu.actions().value(active)->isChecked(),
                      ("слои: в списке все, открытый отмечен, «+ Слой» не пропал, " + at).constData());
            }
        }
        // Короткие слои по одному: в обычном меню «Все программы» не сжимается до значка ни при каком числе вкладок
        w.setFixedSize(1400, 620);
        const QList<Layout> longOnes = c.layouts();
        c.layouts() = {{QStringLiteral("Слой"), {}}, {QStringLiteral("Слой 2"), {}}};
        c.setActiveLayout(0);
        bool labelled = true;
        for (int n = 2; n < 16; ++n)
        {
            w.switchLayerForTest(1 - c.activeLayout());   // смена слоя заново читает плитки
            w.reloadSettings();
            QCoreApplication::processEvents();
            labelled = labelled && !apps->isHidden() && apps->width() > 60;
            c.layouts().append({QStringLiteral("Слой %1").arg(n + 1), {}});
        }
        check(labelled, "слои: надпись «Все программы» видна при любом числе слоёв");
        c.layouts() = longOnes;
        w.switchLayerForTest(2);
        w.reloadSettings();
        QKeyEvent nine(QEvent::KeyPress, Qt::Key_9, Qt::ControlModifier);
        QCoreApplication::sendEvent(&w, &nine);
        check(c.activeLayout() == 8 && !w.layerRectsForTest().value(8).isNull(), "слои: Ctrl+9 открывает спрятанный слой и показывает вкладку");
        // Двойной щелчок по вкладке — переименовать слой
        {
            const OffScreen off;
            w.switchLayerForTest(0);
            QCoreApplication::processEvents();
            bool asked = false;
            onPopup([&asked](QWidget* dlg) {
                if (auto* field = dlg->findChild<QLineEdit*>(QStringLiteral("askValue")))
                {
                    asked = true;
                    field->setText(QStringLiteral("Монтаж"));
                    static_cast<QDialog*>(dlg)->accept();
                }
            });
            const QPoint tab = w.layerRectsForTest().value(0).center();
            QMouseEvent twice(QEvent::MouseButtonDblClick, QPointF(tab), QPointF(w.mapToGlobal(tab)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&w, &twice);
            check(asked && c.layouts()[0].name == QStringLiteral("Монтаж"), "слои: двойной щелчок переименовывает слой");
        }
        c.layouts() = layersWas;
        c.setActiveLayout(activeWas);
        w.hide();
    }

    Lang::load(langWas);
    Settings::get() = keep;
    Settings::get().apply();
    Theme::MotionOn = motionWas;
    c.groups().clear();
    if (settingsWas.isEmpty())
        qunsetenv("STARTMENU_SETTINGS_FILE");
    else
        qputenv("STARTMENU_SETTINGS_FILE", settingsWas);
}
