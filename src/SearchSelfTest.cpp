#include "SearchSelfTest.h"
#include "AppList.h"
#include "FileSearch.h"
#include "IconCache.h"
#include "RecentProjects.h"
#include "RecentQueries.h"
#include "OwnIcons.h"
#include "WhatsNew.h"
#include "SearchDetails.h"
#include "Commands.h"
#include "Lang.h"
#include "SearchExtras.h"
#include "OpenWindows.h"
#include "Units.h"
#include "Settings.h"
#include "Skin.h"
#include "StartWindow.h"
#include "SystemStats.h"
#include "Theme.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QMenu>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <cstdio>

#include <objbase.h>

namespace
{
    using RecentProjects::App;
    using RecentProjects::Project;

    Project fake(App app, const QString& path, const QString& name, int daysAgo, const QString& engine = {})
    {
        Project p;
        p.app = app;
        p.path = path;
        p.name = name;
        p.opened = QDateTime::currentDateTime().addDays(-daysAgo);
        p.engine = engine;
        return p;
    }

    Commands::State demoCommands()
    {
        Commands::State s;
        s.outputs = {{QStringLiteral("spk"), QStringLiteral("Динамики (Realtek(R) Audio)"), true}, {QStringLiteral("hp"), QStringLiteral("Наушники (Demo Buds)")}};
        s.hasSound = s.hasMic = s.hasWifi = s.wifiOn = s.hasBt = true;
        s.volume = 40;
        return s;
    }

    bool write(const QString& path, const QByteArray& data)
    {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    }

    FileSearch::Hit fakeFile(const QString& folder, const QString& name, int daysAgo, qint64 size = 48 * 1024, bool dir = false)
    {
        FileSearch::Hit h;
        h.name = name;
        h.path = folder + QLatin1Char('\\') + name;
        h.modified = QDateTime(QDate(2026, 12, 20), QTime(14, 30)).addDays(-daysAgo);
        h.size = dir ? -1 : size;
        h.dir = dir;
        return h;
    }

    // Подменённый источник: выдуманные файлы; можно задержать первый ответ или «сломать службу»
    class FakeSource final : public FileSearch::Source
    {
    public:
        explicit FakeSource(QList<FileSearch::Hit> list) : files(std::move(list)) {}
        bool find(const QString& query, int limit, const std::function<bool()>&, QList<FileSearch::Hit>& out) override
        {
            const int call = ++calls;
            if (call == 1 && slowFirst > 0)
                QThread::msleep(slowFirst);
            out = FileSearch::arranged(files, query, limit);
            return !broken;
        }
        void close() override { ++closed; }

        QList<FileSearch::Hit> files;
        std::atomic<int> calls{0}, closed{0};
        int slowFirst = 0;
        bool broken = false;
    };

    QList<FileSearch::Hit> demoFiles()
    {
        const QString docs = QStringLiteral("C:\\Users\\Demo\\Documents");
        const QString work = docs + QStringLiteral("\\Studio\\Заказы\\Ролик для выставки\\Материалы\\Звук и музыка");
        const QString pics = QStringLiteral("C:\\Users\\Demo\\Pictures\\Референсы");
        QList<FileSearch::Hit> list{
            fakeFile(docs, QStringLiteral("Adobe export settings.xml"), 1, 12 * 1024),
            fakeFile(docs + QStringLiteral("\\Studio"), QStringLiteral("Ad_storyboard_v3.pdf"), 0, 2400 * 1024),
            fakeFile(docs, QStringLiteral("Ads"), 6, -1, true),
            fakeFile(work, QStringLiteral("Promo music ad cut, final mix for the exhibition stand v12.wav"), 2, 84ll << 20),
            fakeFile(pics, QStringLiteral("Shading_test_04.mp4"), 3, 310ll << 20),
            fakeFile(pics, QStringLiteral("Roadmap.png"), 9, 640 * 1024),
            fakeFile(docs, QStringLiteral("Смета проекта.xlsx"), 4, 38 * 1024),
            fakeFile(docs, QStringLiteral("Проект Север.docx"), 2, 96 * 1024),
            fakeFile(pics, QStringLiteral("Проектный разрез.jpg"), 12, 1800 * 1024),
        };
        for (int n = 1; n <= 34; ++n)
            list.append(fakeFile(docs + QStringLiteral("\\Renders"), QStringLiteral("Render_ad_%1.png").arg(n, 2, 10, QLatin1Char('0')), 10 + n, (900 + n * 17) * 1024));
        return list;
    }

    bool waitFor(const std::function<bool()>& done, int ms)
    {
        QElapsedTimer t;
        t.start();
        while (!done() && t.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 10);
        return done();
    }

    // Пиксели «цвета акцента»: в поиске его быть не должно
    int accentPixels(const QImage& img)
    {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
            {
                const QColor c = img.pixelColor(x, y);
                n += c.red() > c.green() + 60 && c.blue() > c.green() + 60; // пробный акцент — пурпурный
            }
        return n;
    }
}

void useDemoProjects(StartWindow* window)
{
    OpenWindows::setForTest({}); // настоящие окна владельца в снимки и проверки не попадают
    QList<Project> list{
        fake(App::AfterEffects, QStringLiteral("X:/Work/Promo/Promo_v12.aep"), QStringLiteral("Promo_v12.aep"), 0),
        fake(App::Unreal, QStringLiteral("X:/Work/Scene_01/Scene_01.uproject"), QStringLiteral("Scene_01"), 0, QStringLiteral("5.7")),
        fake(App::AfterEffects, QStringLiteral("X:/Work/Loop/Loop_final.aep"), QStringLiteral("Loop_final.aep"), 1),
        fake(App::Unreal, QStringLiteral("X:/Work/Demo_Level/Demo_Level.uproject"), QStringLiteral("Demo_Level"), 1, QStringLiteral("5.7")),
        fake(App::AfterEffects, QStringLiteral("X:/Work/Titles/Titles.aep"), QStringLiteral("Titles.aep"), 4),
        fake(App::Unreal, QStringLiteral("X:/Work/Test_Project/Test_Project.uproject"), QStringLiteral("Test_Project"), 4, QStringLiteral("5.7")),
    };
    for (Project& p : list)
        if (p.app == App::Unreal)
        {
            p.preview = QImage(320, 180, QImage::Format_RGB32);
            QPainter q(&p.preview);
            QLinearGradient g(0, 0, 320, 180);
            g.setColorAt(0, QColor(0x5E, 0x62, 0x6B));
            g.setColorAt(1, QColor(0x1E, 0x1F, 0x24));
            q.fillRect(p.preview.rect(), g);
            q.setPen(Qt::NoPen);
            q.setBrush(QColor(0xB4, 0xB8, 0xC0));
            q.drawEllipse(QPoint(90 + 40 * int(p.name.size() % 4), 70), 26, 26);
            q.setBrush(QColor(0x14, 0x15, 0x18));
            q.drawRect(0, 130, 320, 50);
        }
    RecentProjects::setFake(list);
    if (!window)
        return;
    FileSearch::setSource(std::make_shared<FakeSource>(demoFiles()));
    Commands::setStateForTest(demoCommands());
    auto app = [](const char* name, const char* icon) {
        return Item{QString::fromLatin1(name), QStringLiteral("demo-app:") + QLatin1String(name), {}, QStringLiteral("demo:") + QLatin1String(icon)};
    };
    window->setAppsForTest({app("Adobe After Effects 2026", "video"), app("Adobe Media Encoder 2026", "music"),
                            app("AMD Software: Adrenalin Edition", "games"), app("Install Additional Tools for Node.js", "code"),
                            app("Unreal Editor 5.7", "design")});
}

void runFileSearchSelfTest(const std::function<void(bool, const char*)>& check)
{
    using FileSearch::Part;
    // Экранирование: текст пользователя остаётся текстом
    {
        const auto is = [](const char* q, double want) { double v = 0; return SearchExtras::calculate(QString::fromUtf8(q), v) && qAbs(v - want) < 1e-9; };
        double none = 0;
        check(is("15% от 2400", 360) && is("15%of 2400", 360) && is("2400*15%", 360) && is("2400+10%", 2640) && is("2400 - 10%", 2160) && is("100+50*10%", 105)
                  && is("17 % 5", 2) && is("17%5", 2) && is("(12+3)*2", 30) && !SearchExtras::calculate(QStringLiteral("50%"), none), "калькулятор: проценты");
        const auto typo = [](const char* n, const char* q) { return SearchExtras::typo(QString::fromUtf8(n), QString::fromUtf8(q)); };
        check(typo("Браузер", "браузр") && typo("Дизайн", "дизиан") && typo("Adobe Photoshop", "photshop") && !typo("Почта", "пост")
                  && !typo("Браузер", "бр") && !typo("Календарь", "музыка"), "поиск: опечатки");
    }
    check(FileSearch::likeEscape(QStringLiteral("a%b_c[d]e'f*g?")) == QStringLiteral("a[%]b[_]c[[]d]e''f[*]g[?]"), "файлы: знаки LIKE и кавычка экранированы");
    {
        const QString evil = QStringLiteral("x' OR 1=1 --%1");
        const QString q = FileSearch::sql(evil, Part::Contains, 30);
        check(q.contains(QStringLiteral("System.FileName LIKE '%x'' OR 1=1 --[%]1%'")) && q.startsWith(QStringLiteral("SELECT TOP 30 "))
                  && q.count(QLatin1Char('\'')) % 2 == 0, "файлы: кавычка и %1 в запросе не меняют SQL");
        const QString w = FileSearch::sql(QStringLiteral("[1"), Part::Words, 5);
        check(w.contains(QStringLiteral("LIKE '% [[]1%'")) && w.contains(QStringLiteral("LIKE '%[_][[]1%'")), "файлы: начало слова тоже экранировано");
        check(FileSearch::searchable(QStringLiteral("and or not")) && FileSearch::searchable(QStringLiteral("a_%[")), "файлы: слова-операторы и %_[ — обычный текст");
        check(!FileSearch::searchable(QStringLiteral("a")) && !FileSearch::searchable(QStringLiteral(" a ")) && !FileSearch::searchable(QStringLiteral("ab\"c"))
                  && !FileSearch::searchable(QStringLiteral("a*b")) && !FileSearch::searchable(QStringLiteral("C:\\x")), "файлы: короче двух знаков и с невозможными для имени — не ищем");
    }
    // Порядок: начало имени → начало слова → внутри; внутри — свежие выше
    {
        const QString d = QStringLiteral("X:\\d");
        const QList<FileSearch::Hit> in{fakeFile(d, QStringLiteral("xxrep.txt"), 0), fakeFile(d, QStringLiteral("old_report.txt"), 9),
                                        fakeFile(d, QStringLiteral("Report old.txt"), 8), fakeFile(d, QStringLiteral("new report.txt"), 1),
                                        fakeFile(d, QStringLiteral("REPORT new.txt"), 2), fakeFile(d, QStringLiteral("REPORT new.txt"), 2),
                                        fakeFile(d, QStringLiteral("other.txt"), 0)};
        QStringList names;
        for (const FileSearch::Hit& h : FileSearch::arranged(in, QStringLiteral("rep"), 30))
            names << h.name;
        check(names == QStringList({QStringLiteral("REPORT new.txt"), QStringLiteral("Report old.txt"), QStringLiteral("new report.txt"),
                                    QStringLiteral("old_report.txt"), QStringLiteral("xxrep.txt")}), "файлы: порядок по месту совпадения и дате, без повторов");
        check(FileSearch::arranged(in, QStringLiteral("rep"), 2).size() == 2, "файлы: не больше заданного числа");
    }
    check(FileSearch::excluded(QStringLiteral("C:\\Users\\a\\AppData\\x.txt"), 0) && FileSearch::excluded(QStringLiteral("D:\\$Recycle.Bin\\x.txt"), 0)
              && FileSearch::excluded(QStringLiteral("C:\\a\\Steam.lnk"), 0) && FileSearch::excluded(QStringLiteral("C:\\a\\x.txt"), 0x2)
              && FileSearch::excluded(QStringLiteral("C:\\a\\x.txt"), 0x4) && FileSearch::excluded(QStringLiteral("C:\\a\\~$x.docx"), 0)
              && FileSearch::excluded(QDir::toNativeSeparators(QDir::tempPath()) + QStringLiteral("\\x.txt"), 0)
              && !FileSearch::excluded(QStringLiteral("C:\\a\\Temp\\x.txt"), 0) && !FileSearch::excluded(QStringLiteral("C:\\a\\folder"), 0x10),
          "файлы: ярлыки, скрытые, системные, AppData, временные и корзина не показываются");
    check(FileSearch::pathFromUrl(QStringLiteral("file:C:/a b/#1.txt")) == QStringLiteral("C:\\a b\\#1.txt")
              && FileSearch::pathFromUrl(QStringLiteral("file://srv/share/x")) == QStringLiteral("\\\\srv\\share\\x")
              && FileSearch::pathFromUrl(QStringLiteral("mapi://x/y")).isEmpty(), "файлы: путь из адреса, письма отброшены");

    RecentProjects::setFake({});   // настоящие проекты не мешают счёту
    const auto keep = FileSearch::currentSource();
    // Устаревший ответ отбрасывается
    {
        auto source = std::make_shared<FakeSource>(demoFiles());
        source->slowFirst = 400;
        FileSearch::setSource(source);
        FileSearch::Searcher s(source);
        QStringList answers;
        QObject::connect(&s, &FileSearch::Searcher::found, &s, [&answers](const QString& q, const QList<FileSearch::Hit>&) { answers << q; });
        s.request(QStringLiteral("ad"));
        waitFor([&] { return source->calls > 0; }, 2000);
        s.request(QStringLiteral("road"));
        waitFor([&] { return !answers.isEmpty(); }, 3000);
        waitFor([] { return false; }, 200);
        check(source->calls == 2 && answers == QStringList{QStringLiteral("road")}, "файлы: ответ на прошлый запрос выброшен");
        s.request(QStringLiteral("r"));
        check(!s.pending() && source->calls == 2, "файлы: один знак не ищется");
        s.release();
        check(waitFor([&] { return source->closed > 0; }, 2000), "файлы: меню спрятано — соединение закрыто");
    }

    // В меню: файлы приходят позже и не сдвигают программы и параметры; выбор не перескакивает
    {
        auto source = std::make_shared<FakeSource>(demoFiles());
        FileSearch::setSource(source);
        const auto app = [](const char* n) { return Item{QString::fromLatin1(n), QStringLiteral("demo-app:") + QLatin1String(n), {}, QStringLiteral("demo:video")}; };
        StartWindow w(true);
        w.setAppsForTest({app("Ad One"), app("Ad Two"), app("Ad Three")});
        w.setQuery(QStringLiteral("ad"));
        const QList<Item> before = w.foundForTest().items;
        check(w.filesPendingForTest() && before.size() >= 5, "файлы: программы на экране сразу, файлы ещё ищутся");
        AppList* list = w.listForTest();
        list->selectItem(2);
        const auto docsAt = [&w] {
            for (const SearchExtras::Section& s : w.foundForTest().sections)
                if (s.kind == SearchExtras::Kind::Docs)
                    return s;
            return SearchExtras::Section{SearchExtras::Kind::Docs, SearchExtras::Kind::Docs, -1, 0};
        };
        check(waitFor([&] { return docsAt().count > 0; }, 3000), "файлы: раздел появился");
        const SearchExtras::Section docs = docsAt();
        const QList<Item> after = w.foundForTest().items;
        bool still = docs.first >= 3 && docs.count == FileSearch::kInAll;
        for (int i = 0; i < docs.first; ++i)
            still = still && after.value(i).path == before.value(i).path;
        check(still, "файлы: пять строк после приложений и параметров, всё выше на месте");
        check(list->selectedItem() == 2 && after.value(2).path == before.value(2).path && w.foundForTest().sections.value(0).kind == SearchExtras::Kind::Best,
              "файлы: выбранная строка и «Лучшее совпадение» не перескочили");
        check(w.scopeLabelForTest(3).endsWith(QString::number(FileSearch::kInFiles)), "файлы: на вкладке счётчик");
        w.jumpScopeForTest(3);
        const SearchExtras::Arranged files = w.foundForTest();
        check(docsAt().count == FileSearch::kInFiles && files.items.last().path.startsWith(QStringLiteral("search-ms:"))
                  && list->selectedItem() == 0 && SearchExtras::foundIn(files, 1) == 0, "файлы: вкладка «Файлы» — до 30 и «в Проводнике» последней");
        SearchDetails* d = w.detailsForTest();
        list->selectItem(docsAt().first);
        check(d->actions() == QList<SearchDetails::Action>({SearchDetails::Action::Open, SearchDetails::Action::Folder, SearchDetails::Action::CopyPath}),
              "файлы: справа «Открыть», «Показать в Проводнике», «Копировать путь»");
        w.jumpScopeForTest(0);
        check(docsAt().count == FileSearch::kInAll && list->selectedItem() == 0, "файлы: «Все» — снова пять");
    }

    // Служба выключена или ошибка: раздела нет, строка «в Проводнике» есть, повтор не чаще раза в минуту
    {
        auto source = std::make_shared<FakeSource>(demoFiles());
        source->broken = true;
        FileSearch::setSource(source);
        StartWindow w(true);
        w.setAppsForTest({});
        w.setQuery(QStringLiteral("road"));
        waitFor([&] { return !w.filesPendingForTest(); }, 3000);
        w.setQuery(QStringLiteral("render"));
        waitFor([&] { return !w.filesPendingForTest(); }, 3000);
        bool docs = false, link = false;
        for (const SearchExtras::Section& s : w.foundForTest().sections)
        {
            docs = docs || s.kind == SearchExtras::Kind::Docs;
            link = link || s.kind == SearchExtras::Kind::Files;
        }
        check(!docs && link && source->calls == 1, "файлы: без службы — только «в Проводнике», повтор не сразу");
    }
    FileSearch::setSource(keep);
}

int measureFileIndex(const QStringList& queries)
{
    // Только числа: ни имён, ни путей владельца
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool apartment = com == RPC_E_CHANGED_MODE; // Qt уже включил COM по-своему — тоже годится
    {
        const auto source = FileSearch::indexSource();
        int n = 0;
        for (const QString& q : queries)
        {
            ++n;
            if (!FileSearch::searchable(q))
            {
                fprintf(stderr, "запрос %d: не ищется (короткий или знаки, которых нет в именах)\n", n);
                continue;
            }
            for (int pass = 1; pass <= 2; ++pass)
            {
                QElapsedTimer t;
                t.start();
                QList<FileSearch::Hit> hits;
                const bool ok = source->find(q, FileSearch::kInFiles, [] { return false; }, hits);
                const qint64 ms = t.elapsed();
                int onDisk = 0, dated = 0, dirs = 0, sized = 0;
                for (const FileSearch::Hit& h : std::as_const(hits))
                {
                    onDisk += QFileInfo::exists(h.path);
                    dated += h.modified.isValid();
                    dirs += h.dir;
                    sized += h.size >= 0;
                }
                fprintf(stderr, "запрос %d, заход %d: %s, результатов %d, %lld мс; есть на диске %d, с датой %d, с размером %d, папок %d, лишних строк индекса %d\n",
                        n, pass, ok ? "ok" : "ОШИБКА", int(hits.size()), static_cast<long long>(ms), onDisk, dated, sized, dirs, source->unmatched());
            }
        }
        source->close();
    }
    if (SUCCEEDED(com) && !apartment)
        CoUninitialize();
    return 0;
}

// Недавние запросы: файл, показ под пустым полем, выбор, крестик, «Очистить», узкая строка
static void runRecentQueriesSelfTest(const std::function<void(bool, const char*)>& check)
{
    QTemporaryDir tmp;
    RecentQueries::setTestPath(tmp.filePath(QStringLiteral("q.json")));
    const auto click = [](QueryList* q, const QPoint& at) {
        for (const QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
        {
            QMouseEvent e(t, QPointF(at), QPointF(q->mapToGlobal(at)), Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(q, &e);
        }
    };
    const auto press = [](StartWindow& w, int key) {
        QKeyEvent e(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&w, &e);
    };
    {
        StartWindow w(true);
        w.setAppsForTest({});
        w.setFixedSize(1400, 620);
        check(w.queriesForTest()->isHidden(), "запросы: пока пусто — списка нет");
    }
    for (int i = 0; i < 8; ++i)
        RecentQueries::add(QStringLiteral("q%1").arg(i));
    RecentQueries::add(QStringLiteral("  Q5 "));
    RecentQueries::add(QStringLiteral("   "));
    check(RecentQueries::load() == QStringList({"Q5", "q7", "q6", "q4", "q3", "q2"}), "запросы: новые сверху, без повторов и пустых, не больше шести");
    {
        StartWindow w(true);
        w.setAppsForTest({});
        w.setFixedSize(1400, 620);
        QueryList* q = w.queriesForTest();
        check(!q->isHidden() && q->count() == 6 && w.rect().contains(q->geometry()), "запросы: список под полем, целиком в меню");
        click(q, q->crossRect(1).center());
        check(RecentQueries::load() == QStringList({"Q5", "q6", "q4", "q3", "q2"}) && !q->isHidden(), "запросы: крестик убирает одну строку");
        press(w, Qt::Key_Down);
        press(w, Qt::Key_Down);
        press(w, Qt::Key_Delete);
        check(q->count() == 4 && q->selected() == 1, "запросы: Delete убирает выбранную");
        press(w, Qt::Key_Return);
        check(q->isHidden() && !w.listForTest()->isHidden(), "запросы: Enter ищет выбранное, список уходит");
        w.rememberQueryForTest();
        check(RecentQueries::load().value(0) == QLatin1String("q4"), "запросы: открыли находку — запрос снова первый");
        press(w, Qt::Key_Backspace);
        press(w, Qt::Key_Backspace);
        check(!w.queriesForTest()->isHidden(), "запросы: текст стёрли — список вернулся");
        press(w, Qt::Key_Escape);
        check(q->isHidden(), "запросы: Esc прячет список");
        w.rememberQueryForTest();
        check(RecentQueries::load().size() == 4, "запросы: без поиска ничего не запоминается");
        w.queriesForTest();
        click(q, q->clearRect().center());
        check(RecentQueries::load().isEmpty() && q->isHidden(), "запросы: «Очистить» убирает всё");
    }
    RecentQueries::add(QStringLiteral("one"));
    RecentQueries::add(QStringLiteral("two"));
    {
        StartWindow w(true);
        w.setAppsForTest({});
        w.barForTest();
        QueryList* q = w.queriesForTest();
        const int two = w.height();
        check(!q->isHidden() && w.rect().contains(q->geometry()), "запросы: в узкой строке список помещается целиком");
        click(q, q->crossRect(0).center());
        const int one = w.height();
        click(q, q->rowRect(0).center() - QPoint(40, 0));
        check(one < two && q->isHidden() && !w.listForTest()->isHidden(), "запросы: узкая строка — рост по числу строк, щелчок ищет");
    }
    // Выключено в настройках: не показываем и не запоминаем
    {
        Settings::get().recentQueries = false;
        StartWindow w(true);
        w.setAppsForTest({});
        w.setFixedSize(1400, 620);
        const QStringList before = RecentQueries::load();
        QueryList* q = w.queriesForTest();
        w.setQuery(QStringLiteral("three"));
        w.rememberQueryForTest();
        check((!q || q->isHidden()) && RecentQueries::load() == before, "запросы: выключены — списка нет, новое не пишется");
        Settings::get().recentQueries = true;
    }
    RecentQueries::setTestPath({});
}

void runSearchSelfTest(const std::function<void(bool, const char*)>& check)
{
    runRecentQueriesSelfTest(check);
    runOwnIconsSelfTest(check);
    runWhatsNewSelfTest(check);
    runFileSearchSelfTest(check);
    const auto mk = [](const char* n) { return Item{QString::fromLatin1(n), QString::fromLatin1(n), {}, {}}; };
    using K = SearchExtras::Kind;

    // Счёт: программы, проекты и параметры — да; ссылки «искать в…» — нет
    const auto a = SearchExtras::arrange({mk("A"), mk("B")}, {mk("S")}, {}, {mk("F")}, {mk("W")}, {mk("P")});
    check(SearchExtras::found(a) == 4 && SearchExtras::foundIn(a, 1) == 2 && SearchExtras::foundIn(a, 2) == 1
              && SearchExtras::foundIn(a, 3) == 1, "поиск: счёт без ссылок, по областям отдельно");
    check(SearchExtras::linksStart(a) == 4 && SearchExtras::scopeStart(a, 3) == 2 && a.sections[2].kind == K::Projects,
          "поиск: проекты — своей секцией, область «Файлы» начинается с них");
    const auto none = SearchExtras::arrange({}, {}, {}, {mk("F")}, {mk("W")});
    check(SearchExtras::found(none) == 0 && SearchExtras::linksStart(none) == 0, "поиск: ничего не найдено — счёт 0, ссылки остаются");

    // Открытые окна: сразу после лучшей программы; программ нет — первыми, вместо «лучшего» проекта
    {
        const auto w = SearchExtras::arrange({mk("A"), mk("B")}, {mk("S")}, {}, {mk("F")}, {mk("W")}, {mk("P")}, {}, false, {}, {mk("O")});
        check(w.sections[0].kind == K::Best && w.sections[1].kind == K::Windows && w.sections[2].kind == K::Apps && SearchExtras::found(w) == 5, "окна: после лучшей программы");
        const auto only = SearchExtras::arrange({}, {mk("S")}, {}, {mk("F")}, {mk("W")}, {mk("P")}, {}, false, {}, {mk("O")});
        check(only.sections[0].kind == K::Windows && only.items[0].name == QLatin1String("O"), "окна: программ нет — окно первое");
        const auto named = SearchExtras::arrange({}, {}, {}, {}, {mk("YT"), mk("W")}, {}, {mk("C")}, true);
        check(named.items.value(0).name == QLatin1String("YT") && named.items.value(1).name == QLatin1String("C"), "сайт по слову: выше похожей команды");
        OpenWindows::setForTest({{1, QStringLiteral("План ролика.txt — Блокнот"), QStringLiteral("Блокнот"), {}, false},
                                 {2, QStringLiteral("Старый план"), QStringLiteral("Paint"), {}, true}});
        const QList<Item> f = OpenWindows::find({QStringLiteral("план")});
        check(f.size() == 2 && f[0].path == QLatin1String("win:1") && OpenWindows::find({QStringLiteral("п")}).isEmpty()
                  && OpenWindows::find({QStringLiteral("paint")}).size() == 1 && OpenWindows::is(f[0].path), "окна: по названию и по программе, от двух букв");
        OpenWindows::setForTest({});
    }
    for (const QString& e : Units::selfTest())
        check(false, qPrintable(e));
    {
        const auto url = [](const char* q) { return SearchExtras::site(QString::fromUtf8(q)).value(0).path; };
        check(url("Ютуб котики и я").startsWith(QLatin1String("https://www.youtube.com/results?search_query=%D0%BA")) && url("yt a&b").endsWith(QLatin1String("=a%26b"))
                  && url("вики Рим").contains(QLatin1String("wikipedia.org/")) && url("ютуб").isEmpty() && url("карты ").isEmpty() && url("фотошоп 2").isEmpty()
                  && url("нщгегиу сфеы").endsWith(QLatin1String("=cats")) && url("dbrb rjn").endsWith(QLatin1String("%D0%BA%D0%BE%D1%82")) && url("не работает").isEmpty(),
              "сайт по первому слову");
        const QStringList keep = Settings::get().searchSites;
        Settings::get().searchSites = {QStringLiteral("гитхаб https://github.com/search?q=%s"), QStringLiteral("вики https://my.wiki/?s=%s")};
        check(url("Гитхаб a b") == QLatin1String("https://github.com/search?q=a%20b") && url("вики Рим").startsWith(QLatin1String("https://my.wiki/")) && url("гитхаб").isEmpty()
                  && url("ubn[f, qt").startsWith(QLatin1String("https://github.com/")) && url("yt a").contains(QLatin1String("youtube.com")), "свои сайты: раньше готовых, и в чужой раскладке");
        Settings::get().searchSites = keep;
        check(SearchExtras::siteUrl(QStringLiteral(" https://test.com/latest?q=Test&x=1 ")) == QLatin1String("https://test.com/latest?q=%s&x=1")
                  && SearchExtras::siteUrl(QStringLiteral("https://a.com/?q=%s")) == QLatin1String("https://a.com/?q=%s") && SearchExtras::siteUrl(QStringLiteral("https://test.com/")).isEmpty()
                  && SearchExtras::siteUrl(QStringLiteral("javascript:test")).isEmpty() && SearchExtras::siteName(QStringLiteral("https://www.a.com/?q=%s")) == QLatin1String("a.com"), "свои сайты: адрес со словом test");
    }
    check(SearchExtras::webUrl(QStringLiteral("yandex"), QStringLiteral("a b&c")) == QLatin1String("https://yandex.ru/search/?text=a%20b%26c")
              && SearchExtras::webUrl(QStringLiteral("https://x.org/?q=%s&l=ru"), QStringLiteral("й")) == QLatin1String("https://x.org/?q=%D0%B9&l=ru")
              && SearchExtras::webUrl(QStringLiteral("file:///c:/%s"), QStringLiteral("a")).startsWith(QLatin1String("https://www.google.com/"))
              && !SearchExtras::validEngine(QStringLiteral("https://x.org/")), "поисковик: готовые, свой адрес и негодный");

    // Команды: что находится, что стоит первым и что просит второго нажатия
    {
        Commands::setStateForTest(demoCommands());
        const auto first = [](const char* q) { return Commands::find(QString::fromUtf8(q)).items.value(0).path; };
        const auto has = [](const char* q, const char* path) {
            for (const Item& it : Commands::find(QString::fromUtf8(q)).items)
                if (it.path == QLatin1String(path))
                    return true;
            return false;
        };
        check(first("звук науш") == QLatin1String("cmd:out:hp"), "команды: «звук науш» — вывод на наушники");
        check(first("pder yfei") == QLatin1String("cmd:out:hp"), "команды: то же в чужой раскладке");
        check(first("громкость 30") == QLatin1String("cmd:vol:30") && first("звук 5%") == QLatin1String("cmd:vol:5") && first("громкость 130").isEmpty(),
              "команды: громкость числом, больше 100 нельзя");
        check(has("темная", "cmd:light") == false && has("светлая", "cmd:light"), "команды: тема — только та, что не включена");
        check(has("выключить wi-fi", "cmd:wifi:0") && has("включить блютуз", "cmd:bt:1"), "команды: Wi-Fi и Bluetooth");
        check(Commands::find(QStringLiteral("зв")).items.isEmpty() && Commands::find(QStringLiteral("звук")).items.size() >= 2, "команды: с трёх букв");
        check(!Commands::find(QStringLiteral("блок")).direct && Commands::find(QStringLiteral("забл")).direct
                  && Commands::find(QStringLiteral("звук науш")).direct && !Commands::find(QStringLiteral("звук")).direct,
              "команды: «блок» не отбирает Enter у Блокнота, «забл» — просьба");
        const auto weak = SearchExtras::arrange({mk("A"), mk("B")}, {mk("S")}, {}, {mk("F")}, {mk("W")}, {}, {mk("C")}, false);
        check(weak.sections[0].kind == K::Best && weak.items[2].name == QLatin1String("C") && SearchExtras::found(weak) == 4, "команды: после программ, в счёт входят");
        const auto top = SearchExtras::arrange({mk("A")}, {mk("S")}, {}, {mk("F")}, {mk("W")}, {}, {mk("C")}, true);
        check(top.sections[0].kind == K::Commands && top.sections[1].kind == K::Apps && SearchExtras::scopeStart(top, 1) == 1, "команды: просьба — первой строкой");
        check(!has("обновить и перезагрузить", "cmd:updaterestart"), "команды: обновления нет — «Обновить и перезагрузить» не предлагаем");
        Commands::State pending = demoCommands();
        pending.updatePending = true;
        Commands::setStateForTest(pending);
        check(has("обновить", "cmd:updaterestart") && has("перезагрузить", "cmd:updaterestart") && has("перезагрузить", "cmd:restart")
                  && !Commands::confirmed(QStringLiteral("cmd:updaterestart")),
              "команды: обновление ждёт — пункт есть, со второго нажатия");
        Commands::setStateForTest(demoCommands());
        const QString off = QStringLiteral("cmd:shutdown");
        check(Commands::confirmed(QStringLiteral("cmd:mute")) && !Commands::confirmed(off) && !Commands::confirmed(off), "команды: выключение — не с двойного щелчка");
        QThread::msleep(320);
        check(!Commands::confirmed(QStringLiteral("cmd:restart")) && !Commands::confirmed(off), "команды: второе нажатие — по той же строке");
        QThread::msleep(320);
        check(Commands::confirmed(off) && !Commands::confirmed(off), "команды: второе нажатие выполняет, дальше снова вопрос");
        Commands::find(QStringLiteral("выключить"));
        QThread::msleep(320);
        check(!Commands::confirmed(off), "команды: запрос поменяли — спрашивает заново");
    }

    // «Выключить»: первым — компьютер (и всё равно со второго нажатия), микрофон и радио ниже. Команды самого меню
    {
        Commands::State all = demoCommands();
        all.btOn = true;
        Commands::setStateForTest(all);
        const auto paths = [](const char* q) {
            QStringList out;
            for (const Item& it : Commands::find(QString::fromUtf8(q)).items)
                out << it.path;
            return out;
        };
        for (const char* q : {"выкл", "выключить", "выключить компьютер", "Выключи", "как выключить компьютер"})
        {
            const QStringList found = paths(q);
            check(found.value(0) == QLatin1String("cmd:shutdown") && Commands::find(QString::fromUtf8(q)).direct && !Commands::confirmed(found.value(0)),
                  "команды: «выключить» — сначала компьютер, Enter только спрашивает");
        }
        const QStringList off = paths("выключить");
        check(off.indexOf(QStringLiteral("cmd:micoff")) > 0 && off.indexOf(QStringLiteral("cmd:wifi:0")) > 0 && off.indexOf(QStringLiteral("cmd:bt:0")) > 0,
              "команды: микрофон, Wi-Fi и Bluetooth — ниже выключения компьютера");
        check(paths("выключить микрофон").value(0) == QLatin1String("cmd:micoff") && paths("отключить микрофон").value(0) == QLatin1String("cmd:micoff")
                  && !paths("выключить микрофон").contains(QStringLiteral("cmd:shutdown")), "команды: все слова обязательны, синонимы понимаются");
        const struct { const char* q; const char* path; } menu[] = {
            {"стиль", "cmd:menu:style"}, {"тема меню", "cmd:menu:theme"}, {"тема", "cmd:menu:theme"}, {"сайт", "cmd:menu:site"},
            {"добавить сайт", "cmd:menu:site"}, {"сцена", "cmd:menu:scene"}, {"сцен", "cmd:menu:scene"}, {"группа", "cmd:menu:group"},
            {"новую группу", "cmd:menu:group"}, {"виджет", "cmd:menu:widget"}, {"виджеты", "cmd:menu:widget"}, {"слой", "cmd:menu:layer"}};
        for (const auto& m : menu)
            check(paths(m.q).contains(QLatin1String(m.path)), qPrintable(QStringLiteral("команды меню: ") + QString::fromUtf8(m.q)));
        check(paths("светлая тема").value(0) == QLatin1String("cmd:light"), "команды: «светлая тема» — по-прежнему тема Windows");
        check(Commands::runsInMenu(QStringLiteral("cmd:menu:group")) && !Commands::runsInMenu(QStringLiteral("cmd:menu:style"))
                  && !Commands::runsInMenu(QStringLiteral("cmd:shutdown")) && Commands::isMenu(QStringLiteral("cmd:menu:style")),
              "команды меню: что выполняется в самом меню");
    }
    // Параметры Windows: каждое слово запроса, с окончаниями и синонимами
    {
        const auto has = [](const char* q, const char* uri) {
            for (const Item& it : SearchExtras::settings(QString::fromUtf8(q)))
                if (it.path == QLatin1String(uri))
                    return true;
            return false;
        };
        check(has("удалить программу", "ms-settings:appsfeatures") && has("удалить программы", "ms-settings:appsfeatures")
                  && has("удалить приложение", "ms-settings:appsfeatures") && has("удалить", "ms-settings:appsfeatures"), "параметры: «удалить программу»");
        check(has("как поменять обои", "ms-settings:personalization-background") == false && has("обои", "ms-settings:personalization-background")
                  && !has("фон", "ms-settings:sound") && !has("удалить принтер", "ms-settings:appsfeatures"), "параметры: лишнего не находит");
    }
    // Настройки самой программы: строки окна настроек в поиске меню
    {
        const auto rows = [](const char* q) {
            const QString query = QString::fromUtf8(q);
            QStringList out;
            for (const Item& it : Commands::rows(query, Commands::find(query).items))
                out << it.path.mid(int(qstrlen("cmd:menu:row:")));
            return out;
        };
        // Смена языка сбрасывает указатель: так замер честный, «с нуля»
        const QString lang = Lang::current();
        Lang::load(QStringLiteral("en"));
        rows("labels");
        Lang::load(lang);
        QElapsedTimer t;
        t.start();
        const QStringList labels = rows("подписи");
        const qint64 first = t.nsecsElapsed();
        t.restart();
        for (int i = 0; i < 20; ++i)
            rows("подписи");
        const qint64 next = t.nsecsElapsed() / 20;
        std::fprintf(stderr, "поиск настроек: первый раз %.2f мс, дальше %.2f мс\n", first / 1e6, next / 1e6);
        check(first < 100e6 && next < 10e6, "настройки в поиске: указатель не тормозит");
        check(labels.contains(QStringLiteral("tiles.showLabels")) && rows("прозрачность").size() == 3 && !rows("анимац").isEmpty()
                  && rows("вид панели").value(0) == QLatin1String("taskbar.look"), "настройки в поиске: подписи, прозрачность, анимация, вид панели");
        check(rows("steam").isEmpty() && rows("про").isEmpty(), "настройки в поиске: лишнего не находит");
        check(!rows("стиль").contains(QStringLiteral("appearance.skin")) && !rows("тема").contains(QStringLiteral("appearance.theme")),
              "настройки в поиске: найденное командой не повторяется");
        const auto a = SearchExtras::arrange({mk("A")}, {}, {}, {}, {}, {}, {mk("C")}, false, {}, {}, {}, {mk("R")});
        check(a.sections.size() == 3 && a.sections[1].kind == K::Commands && a.sections[2].kind == K::Rows && SearchExtras::found(a) == 3
                  && SearchExtras::foundIn(a, 2) == 1, "настройки в поиске: после программ и команд");
        const QString path = QStringLiteral("cmd:menu:row:taskbar.look");
        check(Commands::isMenu(path) && !Commands::runsInMenu(path) && Commands::confirmed(path)
                  && Commands::subtitle(path).startsWith(QStringLiteral("Настройки StartMenu · ")), "настройки в поиске: открывает окно настроек");
    }
    // Догадка по опечатке: свой раздел, не «Лучшее совпадение», Enter её не запускает
    {
        const auto g = SearchExtras::arrange({}, {}, {}, {mk("F")}, {mk("W")}, {}, {}, false, {}, {}, {mk("G")});
        check(g.sections.size() == 3 && g.sections[0].kind == K::Guess && SearchExtras::found(g) == 0 && SearchExtras::foundIn(g, 1) == 0
                  && SearchExtras::firstChoice(g) == 1 && SearchExtras::scopeStart(g, 1) == -1, "догадка: не результат и не выбрана");
        const auto keep = FileSearch::currentSource();
        FileSearch::setSource(std::make_shared<FakeSource>(QList<FileSearch::Hit>{}));
        RecentProjects::setFake({});
        OpenWindows::setForTest({});
        Commands::setStateForTest(demoCommands());
        StartWindow w(true);
        const auto app = [](const char* n) { return Item{QString::fromUtf8(n), QStringLiteral("demo-app:") + QString::fromUtf8(n), {}, QStringLiteral("demo:video")}; };
        w.setAppsForTest({app("Браузер"), app("Видео"), app("Adobe After Effects 2026")});
        const auto kinds = [&w] {
            QList<K> out;
            for (const SearchExtras::Section& s : w.foundForTest().sections)
                out << s.kind;
            return out;
        };
        w.setQuery(QStringLiteral("браузр"));
        const int chosen = w.listForTest()->selectedItem();
        check(kinds().contains(K::Guess) && !kinds().contains(K::Best) && w.foundForTest().items.value(chosen).name != QStringLiteral("Браузер"),
              "догадка: «Возможно, вы искали», под Enter не она");
        waitFor([&] { return !w.filesPendingForTest(); }, 3000);
        check(w.foundForTest().items.value(w.listForTest()->selectedItem()).name != QStringLiteral("Браузер"), "догадка: и после ответа о файлах");
        check(w.scopeLabelForTest(1).endsWith(QLatin1Char('0')) && w.scopeLabelForTest(2).endsWith(QLatin1Char('0')), "вкладки: пустая область пишет «0»");
        w.setQuery(QStringLiteral("виджет"));
        check(!kinds().contains(K::Guess) && !kinds().contains(K::Best) && w.foundForTest().items.value(0).path == QLatin1String("cmd:menu:widget"),
              "догадка: слова самого меню не угадываем");
        w.setQuery(QStringLiteral("прозрачность"));
        waitFor([&] { return !w.filesPendingForTest(); }, 3000);
        check(kinds().value(0) == K::Rows && Commands::isRow(w.foundForTest().items.value(w.listForTest()->selectedItem()).path)
                  && w.detailsForTest()->actions() == QList<SearchDetails::Action>({SearchDetails::Action::Open}),
              "настройки в поиске: под Enter, справа только «Открыть»");
        w.setQuery(QStringLiteral("after 2026"));
        check(kinds().value(0) == K::Best && w.foundForTest().items.value(0).name.contains(QStringLiteral("After Effects")), "программы: несколько слов названия");
        FileSearch::setSource(keep);
    }
    {
        const bool was = Theme::Light;
        for (const bool l : {false, true})
        {
            Theme::Light = l;
            const double a = Theme::relLuminance(Theme::dimText()), b = Theme::relLuminance(Theme::Surface::window());
            check((qMax(a, b) + 0.05) / (qMin(a, b) + 0.05) >= 3.0, "вкладки: выключенная читается, 3:1");
        }
        Theme::Light = was;
    }

    // Оранжевого (акцента) в поле и в строках результатов нет ни в одном стиле
    {
        const int was = Skin::current().kind();
        const Theme::Rgba accent = Theme::Accent;
        const bool light = Theme::Light;
        Theme::Accent = {255, 0, 255};
        for (int kind = 0; kind <= 4; ++kind)
            for (const bool l : {false, true})
            {
                Skin::select(kind);
                Theme::Light = l;
                QImage img(460, 130, QImage::Format_ARGB32_Premultiplied);
                img.fill(l ? Qt::white : Qt::black);
                QPainter p(&img);
                Skin::s_searchSelected = true;
                Skin::current().paintSearchField(p, QRect(10, 6, 420, 36), QStringLiteral("ad"), true, true);
                Skin::s_searchSelected = false;
                const Item item = mk("Adobe After Effects");
                ListRowPaint row;
                row.r = QRect(10, 48, 420, 56);
                row.item = &item;
                row.highlight = {QStringLiteral("ad")};
                row.selected = row.large = true;
                row.icon = [](QPainter&, const Item&, const QRect&) {};
                Skin::current().paintListRow(p, row);
                row.large = false;
                row.r = QRect(10, 106, 420, 22);
                Skin::current().paintListRow(p, row);
                p.end();
                check(accentPixels(img) == 0, "поиск: в поле и строках нет цвета акцента");
            }
        Theme::Accent = accent;
        Theme::Light = light;
        Skin::select(was);
    }

    // Недавние проекты: разбор настроек на временных файлах
    {
        QTemporaryDir tmp;
        const QString root = tmp.path();
        const QString u1 = root + QStringLiteral("/p/Scene/Scene.uproject"), u2 = root + QStringLiteral("/p/Old/Old.uproject");
        const QString ae = root + QStringLiteral("/p/Мой ролик.aep");
        write(u1, "{}");
        write(u2, "{}");
        write(ae, "x");
        write(root + QStringLiteral("/p/Scene/Saved/AutoScreenshot.png"), "не картинка");
        write(root + QStringLiteral("/ue/5.7/Saved/Config/WindowsEditor/EditorSettings.ini"),
              QStringLiteral("[x]\r\nRecentlyOpenedProjectFiles=(ProjectName=\"%1\",LastOpenTime=2026.01.02-10.00.00)\r\n"
                             "RecentlyOpenedProjectFiles=(ProjectName=\"%2\",LastOpenTime=2026.03.04-10.00.00)\r\n"
                             "RecentlyOpenedProjectFiles=(ProjectName=\"%3/нет.uproject\",LastOpenTime=2026.05.01-10.00.00)\r\n")
                  .arg(u2, u1, root)
                  .toUtf8());
        // Значение разорвано на две строки, кириллица — байтами в шестнадцатеричном виде вне кавычек
        const QByteArray prefix = (root + QStringLiteral("/p/")).toUtf8();
        const QByteArray cyr = QStringLiteral("Мой ролик").toUtf8().toHex().toUpper();
        write(root + QStringLiteral("/ae/26.5/Adobe After Effects 26.5 Prefs.txt"),
              "[\"Most Recently Used (MRU) Search v2\"]\r\n\t\"MRU Project Path ID # 0, File Path\" = \"" + prefix + "\"\\\r\n\t\t" + cyr
                  + "\".aep\"\r\n\t\"MRU Project Path ID # 0, Last Opened\" = \"20260201T120000\"\r\n");
        const QList<Project> found = RecentProjects::scan({root + QStringLiteral("/ue"), root + QStringLiteral("/ae"), {}});
        check(found.size() == 3, "проекты: только существующие файлы, из Unreal и After Effects");
        check(found.size() == 3 && found[0].name == QStringLiteral("Scene") && found[1].name == QStringLiteral("Мой ролик.aep")
                  && found[2].name == QStringLiteral("Old"), "проекты: новые первыми, путь After Effects разобран");
        check(found.size() == 3 && found[0].engine == QLatin1String("5.7") && !found[0].thumbnail.isEmpty()
                  && found[0].opened.toUTC().time() == QTime(10, 0), "проекты: версия, миниатюра и время (UTC)");
        const QList<Project> empty = RecentProjects::scan({root + QStringLiteral("/нет"), root + QStringLiteral("/нет"), {}});
        check(empty.isEmpty(), "проекты: нет настроек — пустой список");
    }
    check(RecentProjects::appOf(QStringLiteral("C:\\A\\AfterFX.exe")) == App::AfterEffects
              && RecentProjects::appOf(QStringLiteral("C:/UE_5.7/Engine/Binaries/Win64/UnrealEditor.exe")) == App::Unreal
              && RecentProjects::appOf(QStringLiteral("Adobe After Effects 2026")) == App::AfterEffects
              && RecentProjects::appOf(QStringLiteral("C:/x/Adobe Media Encoder.exe")) == App::None,
          "проекты: программа по exe и по названию");
    useDemoProjects(nullptr);
    check(RecentProjects::forProgram(QStringLiteral("AfterFX.exe"), 2).size() == 2
              && RecentProjects::forProgram(QStringLiteral("C:/UE_5.7/x/UnrealEditor.exe")).size() == 3
              && RecentProjects::forProgram(QStringLiteral("C:/UE_5.3/x/UnrealEditor.exe")).isEmpty()
              && RecentProjects::forProgram(QStringLiteral("notepad.exe")).isEmpty(), "проекты: forProgram — число и версия движка");

    // Правая часть: кнопки по типу выбранного и ход с клавиатуры
    {
        IconCache icons;
        SearchDetails d(&icons);
        d.resize(640, 460);
        using A = SearchDetails::Action;
        d.setItem(mk("Adobe After Effects 2026"), SearchDetails::Type::App);
        check(d.actions() == QList<A>({A::Open, A::Pin, A::Admin}) && d.projectCount() == 3, "справа: программа — действия и три проекта");
        check(!d.key(Qt::Key_Down) && d.enter() && d.focusIndex() == 0, "справа: фокус только после →");
        d.key(Qt::Key_Right);
        check(d.focusIndex() == 1, "справа: → по кнопкам");
        d.key(Qt::Key_Down);
        d.key(Qt::Key_Down);
        check(d.focusIndex() == 4, "справа: ↓ из кнопок в проекты и по ним");
        d.key(Qt::Key_Up);
        d.key(Qt::Key_Up);
        check(d.focusIndex() == 0, "справа: ↑ возвращает к кнопкам");
        d.key(Qt::Key_Left);
        check(!d.hasKeys(), "справа: ← с первой кнопки — к списку");
        d.enter();
        d.key(Qt::Key_Escape);
        check(!d.hasKeys(), "справа: Esc — к списку");
        d.enter();
        d.key(Qt::Key_Right);
        d.key(Qt::Key_Return);
        check(d.focusIndex() == 0, "справа: после «Закрепить» выбор на «Открыть», а не на «От администратора»");
        d.setItem(mk("Параметры"), SearchDetails::Type::Setting);
        check(d.actions() == QList<A>({A::Open}) && d.projectCount() == 0, "справа: у параметров — только «Открыть»");
    }

    {
        RecentProjects::Project pr;
        pr.app = RecentProjects::App::AfterEffects;
        pr.name = QStringLiteral("A & B.aep");
        pr.path = QStringLiteral("X:/A & B.aep");
        RecentProjects::setFake({pr});
        QMenu ae, other, off;
        const bool on = RecentProjects::addToMenu(ae, Item{QStringLiteral("AE"), QStringLiteral("C:/x/Adobe After Effects 2026.lnk"), {}, {}}).size() == 1 && ae.actions().size() == 3;
        const bool clean = RecentProjects::addToMenu(other, Item{QStringLiteral("Chrome"), QStringLiteral("C:/x/chrome.exe"), {}, {}}).isEmpty() && other.isEmpty();
        Settings::get().recentProjects = false;
        const bool hidden = RecentProjects::addToMenu(off, Item{QStringLiteral("Adobe After Effects 2026"), {}, {}, {}}).isEmpty() && off.isEmpty() && RecentProjects::all().isEmpty();
        Settings::get().recentProjects = true;
        check(on && clean && hidden, "недавние проекты: в меню AE есть, у других программ нет, выключатель убирает");
        RecentProjects::setFake({});
    }
    // Видеопамять: бит 16, может быть выбрана и одна; строка монитора
    check(Settings::sysmonMask(16) == 16 && Settings::sysmonMask(17) == 17 && Settings::sysmonMask(0) == 3, "видеопамять: маска виджета");
    {
        SystemStats st;
        st.setFake(1, 2, 3, 4, 5);
        st.setFakeVram(8.1, 16);
        check(st.line(16).contains(QStringLiteral("8,1 / 16")) && !st.line(15).contains(QStringLiteral("8,1")),
              "видеопамять: в строке только когда включена");
    }
}
