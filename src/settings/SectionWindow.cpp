// Раздел «Меню»: размер и место меню, анимация, поведение, меню питания, поиск (браузер для ссылок),
// «Дополнительно» — «наготове» и закрепление памяти.
#include "Sections.h"
#include "../RecentQueries.h"
#include "SiteEditor.h"
#include "../Ask.h"
#include "../Lang.h"
#include "../Config.h"
#include "../FileSearch.h"
#include "../SearchExtras.h"
#include "../Shell.h"
#include "../SidebarLayout.h"
#include "../SettingsWindow.h"
#include "Previews.h"
#include "SidebarEditor.h"

#include <QComboBox>
#include <QMenu>
#include <QPushButton>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>
#include <QPointer>
#include <QSignalBlocker>

#include <thread>

namespace
{
    // «Искать файлы»: включено, когда включена и настройка, и служба Windows. Выключение службу не трогает —
    // ею могут пользоваться Проводник и почта
    void addFileSearch(SettingsContext& ctx, SettingRow* row, const QString& about)
    {
        auto* t = new Toggle;
        const auto on = [] { return Settings::get().fileSearch && FileSearch::serviceRunning(); };
        t->setChecked(on());
        row->setControl(t);
        ctx.onRefresh(t, [t, on] {
            if (!t->isEnabled())
                return; // ждём ответа на запрос прав
            const QSignalBlocker b(t);
            t->setChecked(on());
        });
        const QPointer<SettingRow> r(row);
        const auto status = [r, about](int left) {
            if (r)
                r->setDescription(left > 0 ? about + QLatin1Char('\n') + TXT("Windows ещё собирает список, осталось: %1").arg(Lang::locale().toString(left)) : about);
        };
        // Служба отвечает не сразу — спрашиваем в фоне
        const auto ask = [row, status](bool enable, std::function<void(bool)> done) {
            const QPointer<SettingRow> alive(row);
            std::thread([alive, status, enable, done = std::move(done)] {
                bool ok = FileSearch::serviceRunning();
                if (enable && !ok)
                    ok = FileSearch::enableService();
                if (enable && ok)
                    FileSearch::indexAllDrives();
                const int left = ok ? FileSearch::itemsLeft() : -1;
                if (QCoreApplication* app = QCoreApplication::instance())
                    QMetaObject::invokeMethod(app, [alive, status, done, ok, left] {
                        if (!alive)
                            return;
                        status(left);
                        if (done)
                            done(ok);
                    }, Qt::QueuedConnection);
            }).detach();
        };
        if (on())
            ask(false, {});
        SettingsContext* c = &ctx;
        QObject::connect(t, &QAbstractButton::toggled, t, [c, t, r, ask, about](bool want) {
            if (!want)
            {
                Settings::get().fileSearch = false;
                if (r)
                    r->setDescription(about);
                c->changed();
                return;
            }
            t->setEnabled(false);
            ask(true, [c, t, r, about](bool ok) {
                t->setEnabled(true);
                if (ok)
                    Settings::get().fileSearch = true;
                else if (r)
                    r->setDescription(about + QLatin1Char('\n') + TXT("Службу Windows Search включить не удалось: нужно разрешение администратора."));
                const QSignalBlocker b(t);
                t->setChecked(ok);
                c->changed();
            });
        });
    }

    QString title() { return TXT("Меню"); }

    // Порядок по умолчанию, но свои кнопки — на тех же местах: это личное, сброс их не трогает
    QList<SideEntry> layoutKeepingCustom(const Settings& s)
    {
        if (s.sideCustom.isEmpty())
            return {};
        QList<SideEntry> out = SidebarLayout::defaults();
        out.removeIf([](const SideEntry& e) { return SidebarLayout::isCustom(e.id); });
        const QList<SideEntry> now = SidebarLayout::resolve(s.sideLayout);
        for (int i = 0; i < now.size(); ++i)
            if (SidebarLayout::isCustom(now[i].id))
                out.insert(qMin<qsizetype>(i, out.size()), now[i]);
        return out == SidebarLayout::defaults() ? QList<SideEntry>() : out;
    }

    SectionIndex index()
    {
        return {
            {QStringLiteral("window.width"), TXT("Ширина меню"), TXT("Ширина окна меню в пикселях. Её можно менять и мышью, потянув за край меню."),
             TXT("размер ширина окно width")},
            {QStringLiteral("window.height"), TXT("Высота меню"), TXT("Высота окна меню в пикселях."), TXT("размер высота окно height")},
            {QStringLiteral("window.position"), TXT("Где появляется меню"),
             TXT("Ровно по центру экрана, у левого края или над кнопкой «Пуск» на нашей панели."), TXT("положение центр слева позиция")},
            {QStringLiteral("window.bottomGap"), TXT("Отступ от панели задач"), TXT("Зазор между нижним краем меню и панелью задач."),
             TXT("зазор отступ низ панель")},
            {QStringLiteral("window.closeOnLaunch"), TXT("Закрывать меню после запуска"),
             TXT("Запустили программу — меню само закрывается."), TXT("закрытие запуск поведение")},
            {QStringLiteral("window.newGroupHint"), TXT("Кнопка «Новая группа» под курсором"),
             TXT("Появляется, когда мышь на пустом месте меню. Без неё группу создаёт правый клик по пустому месту."),
             TXT("новая группа плюс пустое место наведение подсказка кнопка")},
            {QStringLiteral("window.recentRow"), TXT("Ряд недавнего в меню"),
             TXT("До пяти последних файлов и папок над нижней строкой: из «Недавних» Windows и проектов Unreal Engine и After Effects. "
                 "Если меню низкое, ряд не показывается."),
             TXT("недавнее недавние файлы папки ряд внизу меню последние recent")},
            {QStringLiteral("window.hiddenApps"), TXT("Скрытые программы"),
             TXT("Чего нет во «Всех программах». Скрыть: правый клик по программе в этом списке. Поиск находит и скрытые."),
             TXT("скрыть спрятать убрать программу приложение список вернуть все приложения")},
            {QStringLiteral("window.showHints"), TXT("Подсказки клавиш"),
             TXT("Подсказки горячих клавиш в нижней строке меню."), TXT("горячие клавиши подсказки")},
            {QStringLiteral("window.sidebar"), TXT("Кнопки боковой панели"),
             TXT("Порядок и показ кнопок слева, свои кнопки для программ, папок и сайтов. Кнопки «Параметры» и «Питание» скрыть нельзя."),
             TXT("боковая панель сайдбар кнопки порядок скрыть значок своя кнопка ссылка папка программа")},
            {QStringLiteral("window.statusBar"), TXT("Нижняя строка"),
             TXT("Узкая полоса внизу меню. Если её выключить, место достанется плиткам."),
             TXT("нижняя строка статус полоса низ подсказка")},
            {QStringLiteral("window.statusTip"), TXT("Подсказка о плитке"),
             TXT("Название и путь плитки, на которую наведён курсор."), TXT("подсказка плитка название путь курсор")},
            {QStringLiteral("window.systemMonitor"), TXT("Монитор в нижней строке"),
             TXT("Нагрузка процессора, память, видеокарта и диск. Пока курсор на плитке, на этом месте показывается подсказка о ней."),
             TXT("процессор память видеокарта диск нагрузка цп озу гп монитор")},
            {QStringLiteral("window.monitorMetrics"), TXT("Что показывать в мониторе"),
             TXT("Отметьте нужные: процессор, память, видеокарта, свободное место на диске C, видеопамять (ВП)."), TXT("метрики цп озу гп диск процессор память видеопамять vram вп")},
            {QStringLiteral("window.statusClock"), TXT("Часы и дата"),
             TXT("Время и дата справа в нижней строке (формат — как в вашем языке)."), TXT("часы время дата календарь")},
            {QStringLiteral("window.statusVersion"), TXT("Номер версии и обновление"),
             TXT("Номер версии справа и пульсирующий кружок, когда вышла новая. Если скрыть, о новой версии напомнит точка на кнопке «Параметры»."),
             TXT("версия обновление кружок update")},
            // Без пояснений: что это пункты меню кнопки питания, говорят название группы и картинка над ними
            {QStringLiteral("window.powerLock"), TXT("Блокировка"), QString(), TXT("питание блокировка lock")},
            {QStringLiteral("window.powerSignOut"), TXT("Выход из системы"), QString(), TXT("питание выход учётная запись sign out")},
            {QStringLiteral("window.powerSleep"), TXT("Спящий режим"), QString(), TXT("питание сон sleep")},
            {QStringLiteral("window.powerHibernate"), TXT("Гибернация"), QString(), TXT("питание hibernate")},
            {QStringLiteral("window.powerRestart"), TXT("Перезагрузка"), QString(), TXT("питание перезапуск restart")},
            {QStringLiteral("window.powerShutdown"), TXT("Завершение работы"), QString(),
             TXT("питание выключение shutdown") + QLatin1Char(' ') + TXT("выключить компьютер")},
            {QStringLiteral("window.fileSearch"), TXT("Искать файлы на компьютере"),
             TXT("Файлы и папки со всех дисков, по имени, прямо в поиске меню. Включает службу Windows Search: понадобится разрешение администратора. "
                 "Первое время Windows собирает список файлов и нагружает диск."),
             TXT("поиск файлы папки диски служба индекс windows search найти")},
            {QStringLiteral("window.recentQueries"), TXT("Недавние запросы"),
             TXT("Щёлкните по пустому полю поиска — под ним последние шесть запросов. Хранятся только на этом компьютере. Выключите — список сотрётся."),
             TXT("история поиска последние запросы очистить стереть приватность")},
            {QStringLiteral("window.linkBrowser"), TXT("Браузер для ссылок"),
             TXT("Каким браузером открывать плитки-ссылки на сайты и результаты поиска в интернете. По умолчанию — браузер Windows."),
             TXT("браузер сайт ссылка поиск интернет chrome edge firefox")},
            {QStringLiteral("window.searchEngine"), TXT("Поисковик"),
             TXT("Где искать, если выбрать в поиске меню «… в интернете»."), TXT("поисковик поиск интернет google гугл яндекс yandex bing duckduckgo")},
            {QStringLiteral("window.searchSites"), TXT("Поиск сразу на сайте"),
             TXT("Начните поиск со слова — и он откроется на нужном сайте: «ютуб котики», «вики Рим», «карты Казань», «перевод apple». Здесь можно добавить свои."),
             TXT("сайт свой слово сокращение ютуб википедия github поиск интернет")},
            {QStringLiteral("window.standby"), TXT("Держать меню наготове"),
             TXT("Меню заранее запущено в фоне и открывается мгновенно. Занимает ≈10 МБ памяти. Включается само, если включено закрепление в памяти."),
             TXT("быстро мгновенно фон память standby")},
            {QStringLiteral("window.reserveMemory"), TXT("Закрепить меню в памяти"),
             TXT("Windows не выгружает память меню на диск, поэтому оно открывается мгновенно, даже когда память занята тяжёлыми программами. "
                 "Занимает ≈100 МБ, требует «наготове» и включает его."),
             TXT("память резерв рендер быстро")},
        };
    }

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title());
        SettingsContext* c = &ctx;
        {
            const FileLock lock;
            Config::instance().load(); // папки боковой панели нужны списку кнопок (окно настроек — отдельный процесс)
        }

        page->addTab(TXT("Окно"));
        SettingGroup* place = page->addGroup(TXT("Размер и место"));
        Collapsible* advWindow = page->addAdvanced();
        page->addTab(TXT("Кнопки и строка"));
        SettingGroup* side = page->addGroup();     // без заголовка: первая строка называет группу сама
        SettingGroup* status = page->addGroup();
        Collapsible* power = page->addFold(TXT("Меню кнопки питания"));
        Collapsible* advStatus = page->addAdvanced();
        page->addTab(TXT("Поведение"));
        SettingGroup* beh = page->addGroup();
        SettingGroup* recent = page->addGroup(TXT("Недавнее"));
        SettingGroup* search = page->addGroup(TXT("Поиск"));

        // ---- Размер и место ----
        ctx.bindSlider(place->addRow(idx["window.width"]), &Settings::width, 600, 4000, QStringLiteral(" px"))->setEditable(true);
        ctx.bindSlider(place->addRow(idx["window.height"]), &Settings::height, 300, 2000, QStringLiteral(" px"))->setEditable(true);
        SettingRow* pos = place->addRow(idx["window.position"]);
        ctx.describeNow(pos, [](const Settings& s) {
            return s.position == Settings::Position::Center ? TXT("Сейчас по центру экрана.") : s.position == Settings::Position::Left ? TXT("Сейчас у левого края.")
                                                                                             : TXT("Сейчас над кнопкой «Пуск».");
        });
        ctx.bindCards(pos, &Settings::position,
                      {{TXT("По центру"), new WindowPlacementPreview(0)}, {TXT("Слева"), new WindowPlacementPreview(1)},
                       {TXT("Над кнопкой «Пуск»"), new WindowPlacementPreview(2)}});
        ctx.bindSlider(advWindow->addRow(idx["window.bottomGap"]), &Settings::bottomGap, 0, 200, QStringLiteral(" px"))->setEditable(true);

        // ---- Поведение ----
        ctx.bindToggle(beh->addRow(idx["window.closeOnLaunch"]), &Settings::closeOnLaunch);
        ctx.bindToggle(beh->addRow(idx["window.newGroupHint"]), &Settings::newGroupHint);
        ctx.bindToggle(recent->addRow(idx["window.recentRow"]), &Settings::recentRow);
        auto* hidden = actionButton(QString());
        beh->addRow(idx["window.hiddenApps"])->setControl(hidden, SettingRow::Place::Right);
        const auto fillHidden = [hidden] {
            const int n = int(Settings::get().hiddenApps.size());
            hidden->setText(n ? TXT("Вернуть… (%1)").arg(n) : TXT("Скрытых нет"));
            hidden->setEnabled(n > 0);
        };
        fillHidden();
        ctx.onRefresh(hidden, fillHidden);
        QObject::connect(hidden, &QPushButton::clicked, hidden, [c, hidden, fillHidden] {
            QMenu menu(hidden);
            for (const QString& e : std::as_const(Settings::get().hiddenApps))
                menu.addAction(e.section(QLatin1Char('\n'), 1).replace(QLatin1Char('&'), QStringLiteral("&&")))->setData(e);
            menu.addSeparator();
            QAction* all = menu.addAction(TXT("Вернуть все"));
            QAction* chosen = menu.exec(hidden->mapToGlobal(QPoint(0, hidden->height() + 2)));
            if (!chosen)
                return;
            if (chosen == all)
                Settings::get().hiddenApps.clear();
            else
                Settings::get().hiddenApps.removeAll(chosen->data().toString());
            fillHidden();
            c->changed();
        });

        // ---- Боковая панель ----
        SettingRow* sideRow = side->addRow(idx["window.sidebar"]);
        auto* editor = new SidebarEditor;
        sideRow->setControl(editor, SettingRow::Place::Below);
        // Кнопка «Буфер обмена» прячется из-за настройки в другом разделе — дорога к ней рядом со списком
        QPushButton* clip = actionButton(TXT("Буфер обмена в «Виджетах» →"));
        clip->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        sideRow->addBelow(clip);
        ctx.showWhen(clip, [](const Settings& s) {
            for (const SideEntry& e : SidebarLayout::resolve(s.sideLayout))
                if (e.id == SidebarLayout::IdClipboard)
                    return e.visible && (!SidebarLayout::widgetAllows(e.id) || !s.clipboardHistory);
            return false;
        });
        QObject::connect(clip, &QPushButton::clicked, clip, [c] {
            if (auto* win = qobject_cast<SettingsWindow*>(c->window()))
                win->openSetting(SidebarLayout::widgetAllows(SidebarLayout::IdClipboard) ? QStringLiteral("widgets.clipboardHistory") : QStringLiteral("widgets.clipboard"));
        });
        editor->onEdited = [c] { c->changed(); };
        ctx.onRefresh(editor, [editor] {
            {
                const FileLock lock;
                Config::instance().load(); // папку могли добавить на панель прямо в меню
            }
            editor->reload();
        });
        sideRow->setProperty("tabReset", true);
        ctx.trackModified(
            sideRow, [](const Settings& s, const Settings&) { return SidebarLayout::resolve(s.sideLayout) != SidebarLayout::resolve(layoutKeepingCustom(s)); },
            [](Settings& s, const Settings&) { s.sideLayout = layoutKeepingCustom(s); });

        // ---- Нижняя строка ----
        SettingRow* barRow = status->addRow(idx["window.statusBar"]);
        ctx.bindToggle(barRow, &Settings::statusBar);
        const auto barOn = [](const Settings& st) { return st.statusBar; };
        SettingRow* tipRow = status->addRow(idx["window.statusTip"]);
        ctx.bindToggle(tipRow, &Settings::statusTip);
        ctx.enableWhen(tipRow, barOn);
        SettingRow* monRow = status->addRow(idx["window.systemMonitor"]);
        ctx.bindToggle(monRow, &Settings::systemMonitor);
        ctx.enableWhen(monRow, barOn);
        SettingRow* metricsRow = status->addRow(idx["window.monitorMetrics"]);
        auto* chips = new MetricChips;
        metricsRow->setControl(chips, SettingRow::Place::Auto);
        chips->setMask(Settings::get().monitorMetrics);
        ctx.onRefresh(chips, [chips] { chips->setMask(Settings::get().monitorMetrics); });
        chips->onChanged = [c](int mask) {
            if (c->loading())
                return;
            Settings::get().monitorMetrics = mask;
            c->changed();
        };
        ctx.trackModified(
            metricsRow, [](const Settings& s, const Settings& d) { return s.monitorMetrics != d.monitorMetrics; },
            [](Settings& s, const Settings& d) { s.monitorMetrics = d.monitorMetrics; });
        ctx.enableWhen(metricsRow, [](const Settings& st) { return st.statusBar && st.systemMonitor; });
        SettingRow* clockRow = status->addRow(idx["window.statusClock"]);
        ctx.bindToggle(clockRow, &Settings::statusClock);
        ctx.enableWhen(clockRow, barOn);
        SettingRow* hintRow = status->addRow(idx["window.showHints"]); // подсказки живут только в нижней строке
        ctx.bindToggle(hintRow, &Settings::showHints);
        ctx.enableWhen(hintRow, barOn);
        SettingRow* verRow = advStatus->addRow(idx["window.statusVersion"]);
        ctx.bindToggle(verRow, &Settings::statusVersion);
        ctx.enableWhen(verRow, barOn);

        // ---- Меню кнопки питания ----
        auto* powerLook = new PowerMenuPreview(-1); // картинка общая для всех шести пунктов — над ними
        powerLook->setMaximumWidth(256);            // компактная, как эскизы под строками
        power->group()->addWidget(powerLook);
        ctx.bindToggle(power->addRow(idx["window.powerLock"]), &Settings::powerLock);
        ctx.bindToggle(power->addRow(idx["window.powerSignOut"]), &Settings::powerSignOut);
        ctx.bindToggle(power->addRow(idx["window.powerSleep"]), &Settings::powerSleep);
        SettingRow* hib = power->addRow(idx["window.powerHibernate"]);
        ctx.bindToggle(hib, &Settings::powerHibernate);
        if (!WinShell::hibernateAvailable())
        {
            ctx.enableWhen(hib, [](const Settings&) { return false; });
            hib->setDescription(TXT("Гибернация выключена в Windows."));
        }
        ctx.bindToggle(power->addRow(idx["window.powerRestart"]), &Settings::powerRestart);
        ctx.bindToggle(power->addRow(idx["window.powerShutdown"]), &Settings::powerShutdown);

        // ---- Поиск ----
        addFileSearch(ctx, search->addRow(idx["window.fileSearch"]), idx["window.fileSearch"].desc);
        Toggle* queries = ctx.bindToggle(search->addRow(idx["window.recentQueries"]), &Settings::recentQueries);
        QObject::connect(queries, &QAbstractButton::toggled, queries, [](bool on) {
            if (!on)
                RecentQueries::clear();
        });
        SettingRow* br = search->addRow(idx["window.linkBrowser"]);
        QComboBox* browser = comboBox();
        browser->setMinimumWidth(220);
        br->setControl(browser);
        auto fill = [browser] {
            const QSignalBlocker b(browser);
            browser->clear();
            browser->addItem(TXT("Браузер по умолчанию"), QString());
            for (const auto& it : WinShell::installedBrowsers())
                browser->addItem(it.first, it.second);
            const QString cur = Settings::get().linkBrowser;
            if (!cur.isEmpty() && browser->findData(cur) < 0)
                browser->addItem(QFileInfo(cur).completeBaseName(), cur);
            browser->addItem(TXT("Другой…"), QStringLiteral("?"));
            browser->setCurrentIndex(qMax(0, browser->findData(cur)));
        };
        fill();
        ctx.onRefresh(browser, fill);
        QObject::connect(browser, &QComboBox::activated, browser, [c, browser, fill](int i) {
            QString exe = browser->itemData(i).toString();
            if (exe == QStringLiteral("?"))
            {
                exe = QFileDialog::getOpenFileName(c->window(), TXT("Браузер"), QStringLiteral("C:/Program Files"),
                                                   QStringLiteral("*.exe"));
                if (exe.isEmpty())
                {
                    fill();
                    return;
                }
            }
            Settings::get().linkBrowser = exe.isEmpty() ? QString() : QDir::toNativeSeparators(exe);
            fill();
            c->changed();
        });
        ctx.trackModified(
            br, [](const Settings& s, const Settings& d) { return s.linkBrowser != d.linkBrowser; },
            [](Settings& s, const Settings& d) { s.linkBrowser = d.linkBrowser; });

        SettingRow* er = search->addRow(idx["window.searchEngine"]);
        QComboBox* engine = comboBox();
        engine->setMinimumWidth(220);
        er->setControl(engine);
        auto fillEngine = [engine] {
            const QSignalBlocker b(engine);
            engine->clear();
            for (const SearchExtras::Engine& e : SearchExtras::engines())
                engine->addItem(QLatin1String(e.id) == QLatin1String("yandex") ? TXT("Яндекс") : QString::fromUtf8(e.name), QString::fromLatin1(e.id));
            const QString cur = Settings::get().searchEngine;
            if (SearchExtras::validEngine(cur))
                engine->addItem(QUrl(QString(cur).remove(QStringLiteral("%s"))).host(), cur);
            engine->addItem(TXT("Свой адрес…"), QStringLiteral("?"));
            engine->setCurrentIndex(qMax(0, engine->findData(cur)));
        };
        fillEngine();
        ctx.onRefresh(engine, fillEngine);
        QObject::connect(engine, &QComboBox::activated, engine, [c, engine, fillEngine](int i) {
            QString id = engine->itemData(i).toString();
            if (id == QStringLiteral("?"))
            {
                const QString was = Settings::get().searchEngine;
                id = SearchExtras::validEngine(was) ? was : QStringLiteral("https://");
                const bool ok = Ask::text(c->window(), TXT("Поисковик"), TXT("Адрес поиска, вместо запроса напишите %s:"), id);
                if (const QString made = SearchExtras::siteUrl(id); ok && !made.isEmpty())
                    id = made;   // как у своих сайтов: слово test тоже понимаем
                if (!ok || !SearchExtras::validEngine(id))
                {
                    if (ok)
                        Ask::tell(c->window(), TXT("Поисковик"), TXT("Адрес должен начинаться с https:// и содержать %s на месте запроса."));
                    fillEngine();
                    return;
                }
            }
            Settings::get().searchEngine = id;
            fillEngine();
            c->changed();
        });
        ctx.trackModified(
            er, [](const Settings& s, const Settings& d) { return s.searchEngine != d.searchEngine; },
            [](Settings& s, const Settings& d) { s.searchEngine = d.searchEngine; });

        SettingRow* sitesRow = search->addRow(idx["window.searchSites"]);
        auto* sites = new SiteEditor;
        sitesRow->setControl(sites, SettingRow::Place::Below);
        sites->onEdited = [c] { c->changed(); };
        ctx.onRefresh(sites, [sites] { sites->reload(); }); // список личный: сброс раздела его не трогает

        // ---- Дополнительно ----
        Collapsible* adv = page->addAdvanced();
        SettingRow* standbyRow = adv->addRow(idx["window.standby"]);
        Toggle* standby = ctx.bindToggle(standbyRow, &Settings::standby);
        // Закрепление памяти включает «наготове»: показываем это честно — переключатель стоит и не снимается
        auto syncStandby = [standby] {
            const QSignalBlocker b(standby);
            standby->setChecked(Settings::get().reserveMemory || Settings::get().standby);
        };
        syncStandby();
        ctx.onChange(standby, syncStandby);
        ctx.blockWhen(standbyRow, [](const Settings& s) {
            return s.reserveMemory ? TXT("Включено вместе с «Закрепить меню в памяти».") : QString();
        });
        ctx.bindToggle(adv->addRow(idx["window.reserveMemory"]), &Settings::reserveMemory);
        return page;
    }

    void reset(Settings& s, const Settings& d)
    {
        s.width = d.width;
        s.height = d.height;
        s.position = d.position;
        s.bottomGap = d.bottomGap;
        s.recentRow = d.recentRow;
        s.recentQueries = d.recentQueries;
        s.newGroupHint = d.newGroupHint;
        s.fileSearch = d.fileSearch;
        s.searchEngine = d.searchEngine;
        s.closeOnLaunch = d.closeOnLaunch;
        s.showHints = d.showHints;
        {
            const FileLock lock;
            Config::instance().load(); // без папок боковой панели порядок кнопок не посчитать
        }
        s.sideLayout = layoutKeepingCustom(s); // свои кнопки остаются
        s.statusBar = d.statusBar;
        s.statusTip = d.statusTip;
        s.systemMonitor = d.systemMonitor;
        s.monitorMetrics = d.monitorMetrics;
        s.statusClock = d.statusClock;
        s.statusVersion = d.statusVersion;
        s.powerLock = d.powerLock;
        s.powerSignOut = d.powerSignOut;
        s.powerSleep = d.powerSleep;
        s.powerHibernate = d.powerHibernate;
        s.powerRestart = d.powerRestart;
        s.powerShutdown = d.powerShutdown;
        s.linkBrowser = d.linkBrowser;
        s.standby = d.standby;
        s.reserveMemory = d.reserveMemory;
    }
}

SectionDef windowSection()
{
    return {QStringLiteral("window"), title(), SectionIcon::Window, &index, &create, &reset};
}
