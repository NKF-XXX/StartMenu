#include <QAction>
#include <functional>
#include <mutex>
#include "Lang.h"
#include "Ask.h"
#include <QDialog>
#include <QClipboard>
#include <QAbstractButton>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QElapsedTimer>
#include <QAbstractItemView>
#include <QCompleter>
#include <QKeyEvent>
#include <QLabel>
#include <QEventLoop>
#include <QPixmapCache>
#include <QScreen>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QStyleHints>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QTemporaryDir>
#include <QThread>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThreadPool>
#include <QTabWidget>
#include <QUrl>
#include <QWinEventNotifier>

#include "AppIcon.h"
#include "AppAudio.h"
#include "AudioControl.h"
#include "ClipboardStore.h"
#include "Config.h"
#include "Scenes.h"
#include "UserIsland.h"
#include "settings/IslandEditor.h"
#include "Demo.h"
#include "DeskLayer.h"
#include "WidgetShots.h"
#include "PlanStore.h"
#include "PlanOpen.h"
#include "PinSync.h"
#include "FileWorkHost.h"
#include "FrameClock.h"
#include "KeyHook.h"
#include "Lang.h"
#include "PaperTint.h"
#include "Settings.h"
#include "Skin.h"
#include "SettingsWindow.h"
#include "Shell.h"
#include "SidebarLayout.h"
#include "FoldSelfTest.h"
#include "RecentProjects.h"
#include "MenuSelfTest.h"
#include "RecentQueries.h"
#include "RecentRow.h"
#include "SearchDetails.h"
#include "SearchSelfTest.h"
#include "StartWindow.h"
#include "IconCache.h"
#include "Workspace.h"
#include "AppList.h"
#include "LiquidGlass.h"
#include "widgets/ClipboardWidget.h"
#include "widgets/MicWidget.h"
#include "widgets/NotesWidget.h"
#include "widgets/RecentWidget.h"
#include "widgets/ShelfWidget.h"
#include "widgets/ClaudeLimitsWidget.h"
#include "widgets/WeatherWidget.h"
#include "widgets/ClockWidget.h"
#include "widgets/CountdownWidget.h"
#include "widgets/IslandsWidget.h"
#include "IslandLink.h"
#include "LiveRim.h"
#include "widgets/TimerWidget.h"
#include "Theme.h"
#include "WhatsNew.h"
#include "WindowGuard.h"
#include "SearchExtras.h"
#include "FileSearch.h"
#include "AdminHook.h"
#include "NativeTaskbar.h"
#include "PanelScreen.h"
#include <QPointer>
#include <map>
#include <memory>
#include "PlayBox.h"
#include "Flyout.h"
#include "FlyoutCalendar.h"
#include "FlyoutDay.h"
#include "FlyoutWeather.h"
#include "Lyrics.h"
#include "LyricsPane.h"
#include "FlyoutGroup.h"
#include "PanelEvents.h"
#include "ClaudeHooks.h"
#include "ClaudeList.h"
#include "TaskbarPreview.h"
#include "RenderWatch.h"
#include "FlyoutQuick.h"
#include "MonitorFlyout.h"
#include "RecentFiles.h"
#include "EnergyFlyout.h"
#include "ScreenText.h"
#include "widgets/WidgetOptions.h"
#include "PanelMenu.h"
#include "MonitorLight.h"
#include "ScreenDim.h"
#include "SysControl.h"
#include "TaskbarModel.h"
#include "WidgetCatalog.h"
#include "PlayerSpill.h"
#include "TaskbarPicker.h"
#include "AppChooser.h"
#include "TaskbarWindow.h"
#include "CalendarFeed.h"
#include "DayStats.h"
#include "EnergyUse.h"
#include "TrayIcons.h"
#include "TrayHost.h"
#include "TaskList.h"
#include "Notifications.h"
#include <exception>
#include <thread>
#include "TrayActions.h"
#include "Welcome.h"
#include "MediaSession.h"
#include "Workspace.h"
#include "IconCache.h"
#include "Updater.h"
#include "settings/CityEditor.h"
#include "settings/SettingsUi.h"

#include <windows.h>
#include <dbghelp.h>
#include <mmsystem.h>
#include <objbase.h>
#pragma comment(lib, "winmm.lib")
#include <shellapi.h>
#include <malloc.h>

// Два режима одного exe:
//   StartMenu.exe         — процесс трея: только хук Win и иконка в трее, живёт всегда, весит ~4 МБ;
//   StartMenu.exe --menu  — процесс окна меню: запускается по Win и завершается при закрытии;
//   StartMenu.exe --settings — окно настроек (тоже отдельный процесс);
//   StartMenu.exe --taskbar — процесс своей панели задач (внизу экрана): запускается и сторожится треем,
//                             пока панель включена в настройках; родная панель Windows на это время автоскрывается.
namespace
{
    // Только для проверки вида (--side-demo): в памяти меняем боковую панель и нижнюю строку; файлы настроек не трогаются.
    void applySideDemo(Settings& s)
    {
        s.sideCustom = {
            {QStringLiteral("1"), QStringLiteral("Блокнот"), QString(), QString(), QString(), QStringLiteral("C:/Windows/notepad.exe"), QString()},
            {QStringLiteral("2"), QStringLiteral("GitHub"), QStringLiteral("Мой репозиторий"), QStringLiteral("star"), QString(),
             QStringLiteral("https://github.com"), QString()},
            {QStringLiteral("3"), QStringLiteral("Проекты"), QString(), QStringLiteral("bolt"), QString(), QStringLiteral("C:/Projects"), QString()},
        };
        s.sideLayout = {{SidebarLayout::IdTiles}, {SidebarLayout::IdApps}, {SidebarLayout::IdSound}, {QStringLiteral("c:2")},
                        {SidebarLayout::IdSpacer}, {QStringLiteral("c:1")}, {QStringLiteral("c:3")}, {SidebarLayout::IdTheme, false},
                        {SidebarLayout::IdSettings}, {SidebarLayout::IdRun, false}, {SidebarLayout::IdPower}};
        s.statusClock = true;
        s.monitorMetrics = 1 | 2 | 4;
    }
}

namespace
{
    const char* kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    const wchar_t* kHostMutex = L"Local\\StartMenu.App";
    const wchar_t* kMenuMutex = L"Local\\StartMenu.App.Menu";
    const wchar_t* kCloseEvent = L"Local\\StartMenu.App.Close";
    const wchar_t* kMenuReloadEvent = L"Local\\StartMenu.App.MenuReload";
    const wchar_t* kHostReloadEvent = L"Local\\StartMenu.App.HostReload";
    const wchar_t* kSettingsMutex = L"Local\\StartMenu.App.Settings";
    const wchar_t* kShowEvent = L"Local\\StartMenu.App.Show";
    const wchar_t* kClipboardEvent = L"Local\\StartMenu.App.Clipboard"; // трей записал новое в историю буфера
    const wchar_t* kQuitEvent = L"Local\\StartMenu.App.Quit";           // меню «наготове» — завершиться совсем
    const wchar_t* kItemsEvent = L"Local\\StartMenu.App.Items";         // плитки изменили снаружи (Проводник, настройки)
    const wchar_t* kTapAckEvent = L"Local\\StartMenu.App.TapAck";      // меню «наготове» подтверждает трею: сигнал «показать» принят

    const wchar_t* kTaskbarMutex = L"Local\\StartMenu.App.Taskbar";
    const wchar_t* kTaskbarReloadEvent = L"Local\\StartMenu.App.TaskbarReload"; // настройки панели изменились
    const wchar_t* kTaskbarQuitEvent = L"Local\\StartMenu.App.TaskbarQuit";     // панели пора завершиться (manual-reset)
    const wchar_t* kTaskbarStartEvent = L"Local\\StartMenu.App.TaskbarStart";   // нажали «Пуск» на панели

    const wchar_t* kAppExitEvent = L"Local\\StartMenu.App.Exit";                // «Выйти» в меню значка на нашей панели — завершить всё

    void setupApp(QApplication& app)
    {
        app.setApplicationName("StartMenu");
        QApplication::setStyle(QStringLiteral("Fusion"));
        app.setWindowIcon(AppIcon::icon()); // своя иконка у всех окон (настройки, диалоги)
        WindowGuard::install();
    }

    // Кто нас запустил: --host <номер процесса>
    quint32 hostArg()
    {
        const QStringList args = QCoreApplication::arguments();
        const int i = int(args.indexOf(QStringLiteral("--host")));
        return i > 0 && i + 1 < args.size() ? args[i + 1].toUInt() : 0;
    }

    // ---------- процесс окна меню ----------

    int runMenu(int argc, char* argv[])
    {
        CreateMutexW(nullptr, TRUE, kMenuMutex);
        if (GetLastError() == ERROR_ALREADY_EXISTS)
            return 0;

        WinShell::perfMark("start");
        QApplication app(argc, argv);
        setupApp(app);
        const FrameClock frames; // меню и виджеты движутся в такт монитору
        WinShell::perfMark("qapp");
        Settings::get().load();
        Lang::load(Settings::get().language);
        WinShell::perfMark("settings");
        Config::instance().load();
        WinShell::perfMark("items");
        WinShell::perfMark("config");

        const bool standbyMode = app.arguments().contains(QStringLiteral("--standby"));
        Energy::setRemote(true);
        auto* window = new StartWindow(app.arguments().contains(QStringLiteral("--preview")), standbyMode);
        WinShell::perfMark("window");
        QObject::connect(window, &QObject::destroyed, &app, &QCoreApplication::quit);
        // Виджеты на рабочем столе живут в этом же процессе — только в постоянном меню: обычное закрывается вместе с окном
        const auto desk = std::make_unique<DeskLayer>(nullptr, standbyMode ? DeskLayer::Mode::Live : DeskLayer::Mode::StoreOnly);
        QObject::connect(window, &StartWindow::settingsApplied, desk.get(), &DeskLayer::reload);
        QObject::connect(window, &StartWindow::deskToggleRequested, desk.get(), [&desk, window](const QString& id) { desk->toggle(id, window->screen()); });
        QObject::connect(window, &StartWindow::deskDropRequested, desk.get(), &DeskLayer::put);
        window->deskRect = [&desk](const QString& id, const QPoint& corner, const QPoint& cursor) { return desk->dropRect(id, corner, cursor); };
        if (standbyMode)
        {
            QObject::connect(desk.get(), &DeskLayer::themeOutdated, window, &StartWindow::reloadSettings);
            QTimer::singleShot(600, desk.get(), &DeskLayer::reload);   // сначала меню готово к показу
        }

        // Процесс трея просит закрыться (повторное нажатие Win) через именованное событие,
        // окно настроек — перечитать настройки. CreateEvent откроет событие, если оно уже есть.
        HANDLE closeEvent = CreateEventW(nullptr, FALSE, FALSE, kCloseEvent);
        HANDLE reloadEvent = CreateEventW(nullptr, FALSE, FALSE, kMenuReloadEvent);
        QWinEventNotifier closeNotifier(closeEvent);
        QWinEventNotifier reloadNotifier(reloadEvent);
        QObject::connect(&closeNotifier, &QWinEventNotifier::activated, window, &StartWindow::closeFromHost);
        QObject::connect(&reloadNotifier, &QWinEventNotifier::activated, window, &StartWindow::reloadSettings);
        HANDLE clipEvent = CreateEventW(nullptr, FALSE, FALSE, kClipboardEvent);
        QWinEventNotifier clipNotifier(clipEvent);
        QObject::connect(&clipNotifier, &QWinEventNotifier::activated, window, &StartWindow::clipboardChanged);
        // Трей просит завершиться совсем (выключили «наготове», выход из трея)
        HANDLE quitEvent = CreateEventW(nullptr, TRUE, FALSE, kQuitEvent);
        ResetEvent(quitEvent);
        QWinEventNotifier quitNotifier(quitEvent);
        QObject::connect(&quitNotifier, &QWinEventNotifier::activated, &app, &QCoreApplication::quit);
        // Плитки поменяли снаружи (закрепили из Проводника, сбросили подписи в настройках) — перечитать
        HANDLE itemsEvent = CreateEventW(nullptr, FALSE, FALSE, kItemsEvent);
        QWinEventNotifier itemsNotifier(itemsEvent);
        QObject::connect(&itemsNotifier, &QWinEventNotifier::activated, window, &StartWindow::itemsChangedOutside);

        // Режим «наготове»: подготовиться и ждать сигнала «показать» от трея.
        const bool standby = standbyMode;
        HANDLE showEvent = CreateEventW(nullptr, FALSE, FALSE, kShowEvent);
        QWinEventNotifier showNotifier(showEvent);
        auto afterShown = [window] {
            // Закреплённое через Windows и список приложений — уже после первого кадра, чтобы не задерживать меню.
            QTimer::singleShot(30, window, [window] {
                if (PinSync::syncFromWindows())
                {
                    Config::instance().save();
                    window->reloadTiles();
                }
                PinSync::syncStartLayoutAsync(window, [window] { window->reloadTiles(); });
                window->prefetchApps();
            });
        };
        QObject::connect(&showNotifier, &QWinEventNotifier::activated, window, [window, afterShown] {
            // Подтверждаем трею, что сигнал принят (показали или намеренно не показали): иначе его хук через 1,5 с откроет родной «Пуск»
            if (HANDLE ack = OpenEventW(EVENT_MODIFY_STATE, FALSE, kTapAckEvent))
            {
                SetEvent(ack);
                CloseHandle(ack);
            }
            const bool wasVisible = window->isVisible();
            window->showFromStandby();
            if (!wasVisible)
                afterShown();
        });
        if (standby)
        {
            window->prepareHidden();
            WindowGuard::watchHost(hostArg());
            if (Settings::get().reserveMemory)
            {
                // Всё нужное для показа уже в памяти — запрещаем Windows её выгружать.
                const bool ok = WinShell::lockWorkingSet(24);
                WinShell::log(ok ? QStringLiteral("меню наготове, память закреплена")
                                 : TXT("меню наготове, закрепить память не удалось"));
            }
        }
        else
        {
            window->openRequested();
            afterShown();
        }
        WinShell::perfMark("shown");
        const QStringList args = app.arguments();
        const int qi = int(args.indexOf(QStringLiteral("--query")));
        if (qi >= 0 && qi + 1 < args.size())
            window->setQuery(args[qi + 1]);
        const int rc = app.exec();
        CloseHandle(quitEvent);
        CloseHandle(itemsEvent);
        CloseHandle(closeEvent);
        CloseHandle(reloadEvent);
        CloseHandle(showEvent);
        return rc;
    }

    // ---------- окно настроек ----------

    // Окно настроек уже открыто, а просят показать строку: её имя передаём файлом, событие будит открытое окно
    QString settingsOpenFile()
    {
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/StartMenu/settings-open.txt");
    }
    constexpr const wchar_t* kSettingsOpenEvent = L"Local\\StartMenu.App.SettingsOpen";

    // «Текст с экрана»: выделить область и распознать (команда в поиске и кнопка панели)
    int runScreenText(int argc, char* argv[])
    {
        CreateMutexW(nullptr, TRUE, L"Local\\StartMenu.App.ScreenText");
        if (GetLastError() == ERROR_ALREADY_EXISTS)
            return 0;
        QApplication app(argc, argv);
        setupApp(app);
        Settings::get().load();
        Lang::load(Settings::get().language);
        return ScreenText::run();
    }

    int runSettings(int argc, char* argv[])
    {
        Settings::ownWindow = true;
        CreateMutexW(nullptr, TRUE, kSettingsMutex);
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            QByteArray row;
            for (int i = 1; i + 1 < argc; ++i)
                if (qstrcmp(argv[i], "--open") == 0)
                    row = argv[i + 1]; // имена строк — латиница
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, kSettingsOpenEvent))
            {
                QFile f(settingsOpenFile());
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    f.write(row);
                f.close();
                AllowSetForegroundWindow(ASFW_ANY); // новый процесс запущен щелчком — отдаём право выйти вперёд
                SetEvent(ev);
                CloseHandle(ev);
            }
            return 0;
        }
        QApplication app(argc, argv);
        setupApp(app);
        Settings::get().load();
        Lang::load(Settings::get().language);
        HANDLE reloadEvent = CreateEventW(nullptr, FALSE, FALSE, L"Local\\StartMenu.App.SettingsReload");
        HANDLE openEvent = CreateEventW(nullptr, FALSE, FALSE, kSettingsOpenEvent);
        // --open <строка> — сразу показать эту настройку (правый клик по виджету → «Настройки виджета…»)
        QString openRow;
        if (const int oi = int(app.arguments().indexOf(QStringLiteral("--open"))); oi >= 0 && oi + 1 < app.arguments().size())
            openRow = app.arguments()[oi + 1];
        // Окно создаётся заново при смене языка (все подписи строятся при создании)
        std::function<void(const QPoint*)> open = [&](const QPoint* pos) {
            auto* w = new SettingsWindow;
            w->setAttribute(Qt::WA_DeleteOnClose);
            auto* notifier = new QWinEventNotifier(reloadEvent, w);
            QObject::connect(notifier, &QWinEventNotifier::activated, w, &SettingsWindow::reloadFromDisk);
            QObject::connect(w, &SettingsWindow::languageChanged, w, [w, &open] {
                const QPoint p = w->pos();
                QTimer::singleShot(0, [p, &open] { open(&p); });
                w->hide();
                w->deleteLater();
            });
            auto* opener = new QWinEventNotifier(openEvent, w);
            QObject::connect(opener, &QWinEventNotifier::activated, w, [w] {
                QFile f(settingsOpenFile());
                const QString row = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.read(200)) : QString();
                f.close();
                f.remove();
                if (w->isMinimized())
                    w->showNormal();
                WinShell::forceForeground(w);
                if (!row.isEmpty())
                    w->openSetting(row);
            });
            if (pos)
                w->move(*pos);
            w->show();
            WinShell::forceForeground(w);
            if (!openRow.isEmpty())
            {
                w->openSetting(openRow);
                openRow.clear();
            }
        };
        open(nullptr);
        return app.exec();
    }

    // ---------- процесс панели задач ----------

    // STARTMENU_PERF_EVENTS=файл: раз в 30 с — на что ушло время главного потока панели (кому и какие события)
    class PerfApp final : public QApplication
    {
    public:
        PerfApp(int& argc, char** argv) : QApplication(argc, argv), m_file(QString::fromLocal8Bit(qgetenv("STARTMENU_PERF_EVENTS"))) { m_span.start(); }
        bool notify(QObject* o, QEvent* e) override
        {
            if (m_file.isEmpty())
                return QApplication::notify(o, e);
            const auto* t = qobject_cast<QTimer*>(o);
            const QString key = QStringLiteral("%1 %2 %3").arg(QString::fromLatin1(o->metaObject()->className())).arg(int(e->type())).arg(t ? t->interval() : 0);
            QElapsedTimer one;
            one.start();
            const bool r = QApplication::notify(o, e);
            if (one.elapsed() >= 12) // задержка дольше кадра: видна глазом
                if (QFile f(m_file); f.open(QIODevice::Append))
                    f.write(QStringLiteral("долго %1 мс  %2\n").arg(one.elapsed()).arg(key).toUtf8());
            auto& [n, ns] = m_sum[key];
            ++n;
            ns += one.nsecsElapsed(); // вложенные события входят и во внешнее
            if (m_span.elapsed() > 30000)
            {
                QList<std::pair<qint64, QString>> rows;
                for (auto it = m_sum.cbegin(); it != m_sum.cend(); ++it)
                    rows.append({it->second, QStringLiteral("%1 мс  %2 раз  %3").arg(it->second / 1e6, 0, 'f', 1).arg(it->first).arg(it.key())});
                std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                if (QFile f(m_file); f.open(QIODevice::Append))
                {
                    f.write("--- 30 с\n");
                    for (const auto& row : rows.first(qMin<qsizetype>(rows.size(), 20)))
                        f.write(row.second.toUtf8() + '\n');
                }
                m_sum.clear();
                m_span.restart();
            }
            return r;
        }

    private:
        QString m_file;
        QElapsedTimer m_span;
        QHash<QString, std::pair<int, qint64>> m_sum;
    };

    // Панель другого монитора: родной панелью, треем и общими службами занимается основная
    int runSecondTaskbar(int argc, char* argv[], const QString& device)
    {
        CreateMutexW(nullptr, TRUE, (std::wstring(kTaskbarMutex) + L"." + QString(device).remove(QLatin1Char('\\')).toStdWString()).c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS)
            return 0;
        PerfApp app(argc, argv);
        app.setQuitOnLastWindowClosed(false);
        setupApp(app);
        const FrameClock frames; // текст песни и островки движутся в такт монитору
        Settings::panelProcess = Settings::secondPanel = true;
        PanelScreen::setDevice(device);
        Settings::liveWallpaper = WinShell::wallpaperMoves();
        Settings::get().load();
        Lang::load(Settings::get().language);
        const auto wanted = [] { return Settings::get().taskbarEnabled && Settings::get().taskbarScreens != 0; };
        if (!wanted() || PanelScreen::monitor() == 0)
            return 0;
        TaskbarWindow window;
        window.show();
        HANDLE startEvent = CreateEventW(nullptr, FALSE, FALSE, kTaskbarStartEvent);
        QObject::connect(&window, &TaskbarWindow::startRequested, &app, [startEvent] {
            AllowSetForegroundWindow(ASFW_ANY);
            if (startEvent)
                SetEvent(startEvent);
        });
        window.onTold = [&app, &window, wanted](int what) {
            if (what == PanelScreen::Reload)
            {
                const bool wasLight = Theme::Light;
                const QImage before = window.lookShot();
                Settings::get().load();
                Lang::load(Settings::get().language);
                if (wanted())
                {
                    window.reloadSettings();
                    window.fadeLook(before, wasLight);
                    return;
                }
            }
            app.quit();
        };
        HANDLE quitEvent = CreateEventW(nullptr, TRUE, FALSE, kTaskbarQuitEvent); // «Выйти»: закрываются все панели сразу
        QWinEventNotifier quitNotifier(quitEvent);
        QObject::connect(&quitNotifier, &QWinEventNotifier::activated, &app, &QCoreApplication::quit);
        const int rc = app.exec();
        CloseHandle(quitEvent);
        CloseHandle(startEvent);
        return rc;
    }

    int runTaskbar(int argc, char* argv[])
    {
        QString device;
        for (int i = 1; i + 1 < argc; ++i)
            if (qstrcmp(argv[i], "--screen") == 0)
                device = QString::fromLocal8Bit(argv[i + 1]);
        if (!device.isEmpty())
            return runSecondTaskbar(argc, argv, device);
        CreateMutexW(nullptr, TRUE, kTaskbarMutex);
        if (GetLastError() == ERROR_ALREADY_EXISTS)
            return 0;
        PerfApp app(argc, argv);
        app.setQuitOnLastWindowClosed(false); // сама панель «последним окном» не считается: закрытое окно выбора файла завершало её
        setupApp(app);
        const FrameClock frames; // текст песни и островки движутся в такт монитору
        Settings::panelProcess = true; // до load(): у панели может быть своя тема (taskbarTheme)
        Settings::liveWallpaper = WinShell::wallpaperMoves(); // до первого кадра: иначе цвет значков подбирается по неподвижной картинке Windows
        Settings::get().load();
        Lang::load(Settings::get().language);
        if (!Settings::get().taskbarEnabled)
            return 0;
        if (Settings::get().taskbarHideNative)
            NativeTaskbar::hide();
        // Родная панель возвращается при любом выходе (метка-файл подстрахует, если процесс упадёт)
        QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { NativeTaskbar::restore(); });

        TaskbarWindow window;
        window.show();
        WindowGuard::watchHost(hostArg());

        HANDLE startEvent = CreateEventW(nullptr, FALSE, FALSE, kTaskbarStartEvent);
        QObject::connect(&window, &TaskbarWindow::startRequested, &app, [startEvent] {
            // Щелчок получила панель, а меню живёт в другом процессе: право выйти вперёд отдаёт она, иначе над
            // программами из Store (Калькулятор) меню оставалось без фокуса и буквы уходили в них
            AllowSetForegroundWindow(ASFW_ANY);
            if (startEvent)
                SetEvent(startEvent);
        });
        HANDLE reloadEvent = CreateEventW(nullptr, FALSE, FALSE, kTaskbarReloadEvent);
        QWinEventNotifier reloadNotifier(reloadEvent);
        QObject::connect(&reloadNotifier, &QWinEventNotifier::activated, &app, [&app, &window] {
            const bool wasLight = Theme::Light;
            const QImage lookBefore = window.lookShot(); // кадр до load(): он применяет тему
            Settings::get().load();
            Lang::load(Settings::get().language);
            if (!Settings::get().taskbarEnabled)
            {
                app.quit();
                return;
            }
            if (Settings::get().taskbarHideNative)
                NativeTaskbar::hide();
            else
                NativeTaskbar::restore();
            window.reloadSettings();
            window.fadeLook(lookBefore, wasLight);
            PanelScreen::tell(PanelScreen::Reload); // событие одно на всех — панелям других мониторов передаём сами
        });
        HANDLE quitEvent = CreateEventW(nullptr, TRUE, FALSE, kTaskbarQuitEvent);
        ResetEvent(quitEvent);
        QWinEventNotifier quitNotifier(quitEvent);
        QObject::connect(&quitNotifier, &QWinEventNotifier::activated, &app, &QCoreApplication::quit);

        // Пока родная панель спрятана — не даём Explorer показать её заново (и выезжать при наведении внизу)
        QTimer keepHidden;
        QObject::connect(&keepHidden, &QTimer::timeout, &app, [] {
            NativeTaskbar::setOurMonitors(QList<quintptr>{PanelScreen::monitor()} + PanelScreen::shown()); // родная прячется там, где наша уже видна
            NativeTaskbar::watch(Settings::get().taskbarHideNative);
            if (Settings::get().taskbarHideNative)
                NativeTaskbar::keepHidden();
        });
        keepHidden.start(250);
        NativeTaskbar::watch(Settings::get().taskbarHideNative);

    QTimer::singleShot(5000, qApp, [] { RecentProjects::refresh(); RecentFiles::refresh(); }); // к первому меню значка список уже готов
        const int rc = app.exec();
        NativeTaskbar::watch(false);
        NativeTaskbar::restore();
        CloseHandle(quitEvent);
        CloseHandle(reloadEvent);
        CloseHandle(startEvent);
        return rc;
    }

    // ---------- процесс трея ----------


    bool g_hostReserved = false;

    // Трей с резервом: его страницы (включая код перехвата клавиш) не выгружаются — Win не тормозит при нехватке ОЗУ.
    void reserveHostMemory(bool on)
    {
        if (on && !g_hostReserved)
            g_hostReserved = WinShell::lockWorkingSet(4);
        else if (!on && g_hostReserved)
        {
            SetProcessWorkingSetSizeEx(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1), QUOTA_LIMITS_HARDWS_MIN_DISABLE);
            g_hostReserved = false;
        }
    }

    void trimMemory()
    {
        if (g_hostReserved)
            return; // память закреплена — не выгружаем
        QPixmapCache::clear();
        _heapmin();
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }

    quint64 fileTimeTicks(const FILETIME& f)
    {
        return (quint64(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    }

    class MenuProcess
    {
    public:
        MenuProcess()
        {
            m_closeEvent = CreateEventW(nullptr, FALSE, FALSE, kCloseEvent);
            m_showEvent = CreateEventW(nullptr, FALSE, FALSE, kShowEvent);
            m_quitEvent = CreateEventW(nullptr, TRUE, FALSE, kQuitEvent);
        }
        std::function<void()> onGaveUp; // меню «наготове» падает снова и снова — сообщить пользователю
        ~MenuProcess()
        {
            if (m_quitEvent)
            {
                SetEvent(m_quitEvent); // трей закрывается — меню «наготове» тоже
                CloseHandle(m_quitEvent);
            }
            delete m_exitNotifier;
            if (m_process)
                CloseHandle(m_process);
            if (m_closeEvent)
                CloseHandle(m_closeEvent);
            if (m_showEvent)
                CloseHandle(m_showEvent);
        }

        // Режим «наготове»: процесс меню запущен заранее и ждёт сигнала «показать».
        void setStandby(bool on)
        {
            m_standbyEnabled = on;
            if (on)
                m_failures = 0;
            if (on && !running())
                QTimer::singleShot(300, [this] { spawn(true); });
            else if (!on && running() && m_isStandby)
                SetEvent(m_quitEvent); // выключили — заранее запущенное меню не нужно
        }

        void toggle()
        {
            if (running() && m_isStandby)
            {
                // Меню «наготове» живёт постоянно: событие «показать» само открывает или прячет его.
                // Разрешаем ему стать активным окном (иначе Windows может не отдать ему фокус).
                // Подтверждение для хука пришлёт само меню (kTapAckEvent): если оно зависло — хук откроет родной «Пуск».
                AllowSetForegroundWindow(GetProcessId(m_process));
                SetEvent(m_showEvent);
                return;
            }
            if (running())
            {
                // Просили закрыться больше 2 с назад, а процесс всё жив — завис. Снимаем и открываем заново.
                if (m_closeAsked.isValid() && m_closeAsked.elapsed() > 2000)
                {
                    TerminateProcess(m_process, 1);
                    WaitForSingleObject(m_process, 500);
                }
                else
                {
                    SetEvent(m_closeEvent);
                    m_closeAsked.start();
                    KeyHook::instance().acknowledgeTap();
                    return;
                }
            }
            else if (menuOpenElsewhere())
            {
                // Меню открыто не нами (предпросмотр из окна настроек) — Win его закрывает.
                SetEvent(m_closeEvent);
                KeyHook::instance().acknowledgeTap();
                return;
            }
            else if (msSinceExit() < 300)
            {
                // Клик по трею сначала уводит фокус (меню закрывается), потом приходит щелчок — не открываем заново.
                KeyHook::instance().acknowledgeTap(); // намеренно проигнорировали — откат на родной «Пуск» не нужен
                return;
            }
            spawn(false);
            if (running())
                KeyHook::instance().acknowledgeTap(); // меню запускается (пусть и медленно) — откатывать не нужно
        }

        void spawn(bool standby)
        {
            if (running())
                return;
            delete m_exitNotifier;
            m_exitNotifier = nullptr;
            if (m_process)
            {
                CloseHandle(m_process);
                m_process = nullptr;
            }
            m_closeAsked.invalidate();
            ResetEvent(m_closeEvent);
            ResetEvent(m_showEvent);
            ResetEvent(m_quitEvent);
            m_shown = !standby;
            m_isStandby = standby;

            const std::wstring exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
            std::wstring cmd = L"\"" + exe + (standby ? L"\" --menu --standby --host " + std::to_wstring(GetCurrentProcessId()) : L"\" --menu");
            STARTUPINFOW si = {};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_FORCEOFFFEEDBACK; // без «крутящегося» курсора: у меню наготове окна нет
            PROCESS_INFORMATION pi = {};
            if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
            {
                CloseHandle(pi.hThread);
                m_process = pi.hProcess;
                // Меню закрылось — один раз отдаём системе память трея (раньше это делал таймер раз в минуту,
                // но выталкивать код хука из памяти по таймеру опасно: при нехватке ОЗУ ввод начинает тормозить).
                m_exitNotifier = new QWinEventNotifier(m_process);
                QObject::connect(m_exitNotifier, &QWinEventNotifier::activated, [this] {
                    m_exitNotifier->setEnabled(false);
                    QTimer::singleShot(500, trimMemory);
                    // Упало вскоре после запуска? Тогда перезапускаем с паузой, а после трёх раз подряд — сдаёмся,
                    // иначе сломанное меню перезапускалось бы каждую секунду.
                    DWORD code = 0;
                    GetExitCodeProcess(m_process, &code);
                    FILETIME created, exited, kernel, user;
                    qint64 lived = LLONG_MAX;
                    if (GetProcessTimes(m_process, &created, &exited, &kernel, &user))
                        lived = qint64((fileTimeTicks(exited) - fileTimeTicks(created)) / 10000);
                    m_failures = (code != 0 && lived < 5000) ? m_failures + 1 : 0;
                    if (code != 0 && lived < 5000 && !m_isStandby)
                        KeyHook::instance().menuStartFailed(); // меню, запущенное нажатием, упало: Win не должна «глохнуть»
                    if (m_failures >= 3 || (code != 0 && m_crashes.tick(qint64(GetTickCount64()))))
                    {
                        WinShell::log(QStringLiteral("меню наготове падает при запуске — перезапуск остановлен"));
                        m_standbyEnabled = false;
                        if (onGaveUp)
                            onGaveUp();
                        return;
                    }
                    if (m_standbyEnabled)
                        QTimer::singleShot(300 << m_failures, [this] { spawn(true); });
                });
            }
        }

        // Раз в 3 с: завис, а не упал — выхода процесса не будет, поэтому снимаем сами, дальше как после падения
        void checkHung()
        {
            if (!m_hang.tick(running() && WindowGuard::processHung(GetProcessId(m_process)), qint64(GetTickCount64())))
                return;
            m_hang = {};
            WinShell::log(QStringLiteral("меню не отвечает — перезапускаю"));
            TerminateProcess(m_process, 1);
        }

        void closeMenu()
        {
            if (running())
                SetEvent(m_closeEvent);
        }

    private:
        bool running() const { return m_process && WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT; }

        static bool menuOpenElsewhere()
        {
            // Процесс меню держит именованный мьютекс; если он есть — меню уже открыто.
            HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kMenuMutex);
            if (!m)
                return false;
            CloseHandle(m);
            return true;
        }

        qint64 msSinceExit() const
        {
            FILETIME created, exited, kernel, user, now;
            if (!m_process || !GetProcessTimes(m_process, &created, &exited, &kernel, &user))
                return LLONG_MAX;
            GetSystemTimeAsFileTime(&now);
            return qint64((fileTimeTicks(now) - fileTimeTicks(exited)) / 10000);
        }

        HANDLE m_process = nullptr;
        HANDLE m_quitEvent = nullptr;
        bool m_isStandby = false;
        int m_failures = 0;
        WindowGuard::HangCount m_hang;
        WindowGuard::CrashCount m_crashes;
        HANDLE m_closeEvent = nullptr;
        QWinEventNotifier* m_exitNotifier = nullptr;
        QElapsedTimer m_closeAsked;
        HANDLE m_showEvent = nullptr;
        bool m_shown = true;           // меню на экране (а не ждёт наготове)
        bool m_standbyEnabled = false;
    };

    bool mutexTaken(const wchar_t* name)
    {
        const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, name);
        if (m)
            CloseHandle(m);
        return m != nullptr;
    }

    // Надсмотрщик за процессом панели задач (--taskbar): запускает, останавливает, перезапускает после падения.
    class TaskbarProcess
    {
    public:
        explicit TaskbarProcess(const QString& screen = {}) : m_screen(screen) { m_quitEvent = CreateEventW(nullptr, TRUE, FALSE, kTaskbarQuitEvent); }
        ~TaskbarProcess()
        {
            delete m_exitNotifier;
            if (m_process)
                CloseHandle(m_process);
            if (m_quitEvent)
                CloseHandle(m_quitEvent);
        }
        std::function<void()> onGaveUp; // панель падает при запуске снова и снова

        // Привести процесс в соответствие с настройкой «панель включена»
        void apply()
        {
            if (Settings::get().taskbarEnabled && (m_screen.isEmpty() || Settings::get().taskbarScreens != 0))
            {
                if (!m_wanted) // человек включил заново — даём новые попытки
                {
                    m_failures = 0;
                    m_crashes = {};
                }
                m_wanted = true;
                if (!running())
                    spawn();
            }
            else
            {
                m_wanted = false;
                if (running())
                {
                    askQuit();
                    QTimer::singleShot(1500, m_alive.get(), [this] {
                        if (!m_wanted && running())
                        {
                            TerminateProcess(m_process, 1);
                            WaitForSingleObject(m_process, 500);
                        }
                    });
                }
            }
        }

        // Раз в 3 с: завис, а не упал — выхода процесса не будет, поэтому снимаем сами, дальше как после падения
        void checkHung()
        {
            if (!m_hang.tick(running() && WindowGuard::processHung(GetProcessId(m_process)), qint64(GetTickCount64())))
                return;
            m_hang = {};
            WinShell::log(QStringLiteral("панель не отвечает — перезапускаю"));
            TerminateProcess(m_process, 1);
        }

        // Выход трея: просим панель закрыться, ждём чуть-чуть, родную панель возвращаем в любом случае
        void shutdown()
        {
            m_wanted = false;
            if (running())
            {
                askQuit();
                if (WaitForSingleObject(m_process, 1500) == WAIT_TIMEOUT)
                    TerminateProcess(m_process, 1);
            }
            if (m_screen.isEmpty())
                NativeTaskbar::restore();
        }

    private:
        // Событие выхода закрывает все панели; одну панель другого монитора просим её же сообщением
        void askQuit()
        {
            if (m_screen.isEmpty())
                SetEvent(m_quitEvent);
            else
                PanelScreen::tell(PanelScreen::Quit, GetProcessId(m_process));
        }

        bool running() const { return m_process && WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT; }

        void spawn()
        {
            if (running())
                return;
            delete m_exitNotifier;
            m_exitNotifier = nullptr;
            if (m_process)
            {
                CloseHandle(m_process);
                m_process = nullptr;
            }
            if (m_screen.isEmpty())
                ResetEvent(m_quitEvent);
            const std::wstring exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
            std::wstring cmd = L"\"" + exe + L"\" --taskbar";
            if (m_screen.isEmpty()) // за главным следит одна панель и меню «наготове»
                cmd += L" --host " + std::to_wstring(GetCurrentProcessId());
            else
                cmd += L" --screen \"" + m_screen.toStdWString() + L"\"";
            STARTUPINFOW si = {};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi = {};
            if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
                return;
            CloseHandle(pi.hThread);
            m_process = pi.hProcess;
            m_exitNotifier = new QWinEventNotifier(m_process);
            QObject::connect(m_exitNotifier, &QWinEventNotifier::activated, [this] {
                m_exitNotifier->setEnabled(false);
                // Родная панель возвращается, даже если наша упала (на других мониторах это делает основная).
                // Работает другая наша панель (эта лишняя и сразу вышла) — родную не трогаем: она заняла бы место над нашей
                if (m_screen.isEmpty() && !mutexTaken(kTaskbarMutex))
                    NativeTaskbar::restore();
                DWORD code = 0;
                GetExitCodeProcess(m_process, &code);
                FILETIME created, exited, kernel, user;
                qint64 lived = LLONG_MAX;
                if (GetProcessTimes(m_process, &created, &exited, &kernel, &user))
                    lived = qint64((fileTimeTicks(exited) - fileTimeTicks(created)) / 10000);
                m_failures = (code != 0 && lived < 5000) ? m_failures + 1 : 0;
                if (!m_wanted)
                    return;
                if (m_failures >= 3 || (code != 0 && m_crashes.tick(qint64(GetTickCount64()))))
                {
                    WinShell::log(QStringLiteral("панель задач падает при запуске — перезапуск остановлен"));
                    m_wanted = false;
                    if (onGaveUp)
                        onGaveUp();
                    return;
                }
                if (code != 0) // штатный выход без нашей просьбы (например, выключили в другом месте) не перезапускаем
                    QTimer::singleShot(1000, m_alive.get(), [this] {
                        if (m_wanted && !running())
                            spawn();
                    });
                else
                    m_wanted = false;
            });
        }

        QString m_screen;                                      // пусто — основная панель
        std::unique_ptr<QObject> m_alive = std::make_unique<QObject>(); // отложенные вызовы не переживут надсмотрщика
        HANDLE m_process = nullptr;
        HANDLE m_quitEvent = nullptr;
        QWinEventNotifier* m_exitNotifier = nullptr;
        bool m_wanted = false;
        int m_failures = 0;
        WindowGuard::HangCount m_hang;
        WindowGuard::CrashCount m_crashes;
    };

    // Панели других мониторов: по процессу на монитор. Отключили монитор — процесс закрывается, вернули — запускается снова
    class MorePanels
    {
    public:
        void apply()
        {
            const QStringList now = PanelScreen::extra();
            for (auto it = m_panels.begin(); it != m_panels.end();)
                if (!now.contains(it->first))
                {
                    it->second->shutdown();
                    it = m_panels.erase(it);
                }
                else
                    ++it;
            if (Settings::get().taskbarEnabled && Settings::get().taskbarScreens != 0)
                for (const QString& name : now)
                    if (!m_panels.contains(name))
                        m_panels.emplace(name, std::make_unique<TaskbarProcess>(name));
            for (auto& [name, panel] : m_panels)
                panel->apply();
        }
        void checkHung()
        {
            for (auto& [name, panel] : m_panels)
                panel->checkHung();
        }
        void shutdown()
        {
            for (auto& [name, panel] : m_panels)
                panel->shutdown();
            m_panels.clear();
        }

    private:
        std::map<QString, std::unique_ptr<TaskbarProcess>> m_panels;
    };

    // Только что вошли в Windows: рабочий стол работает меньше двух минут. Автозапуск и «Быстрый запуск» тогда стартуют нас дважды —
    // это не щелчок по ярлыку, меню само открываться не должно
    bool justSignedIn()
    {
        DWORD pid = 0;
        if (const HWND shell = GetShellWindow())
            GetWindowThreadProcessId(shell, &pid);
        const HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
        if (!p)
            return true;
        FILETIME made{}, a{}, b{}, c{}, now{};
        const bool ok = GetProcessTimes(p, &made, &a, &b, &c);
        CloseHandle(p);
        GetSystemTimeAsFileTime(&now);
        const auto num = [](const FILETIME& t) { return static_cast<quint64>(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
        return !ok || num(now) - num(made) < 120ull * 10000000ull;
    }

    // Прошлый трей упал или его сняли, а меню и панель остались жить. Новые рядом с ними не запустятся (один экземпляр),
    // а присмотреть за чужими нельзя — просим их закрыться и запускаем свои.
    void closeLeftovers()
    {
        const std::pair<const wchar_t*, const wchar_t*> left[] = {{kMenuMutex, kQuitEvent}, {kTaskbarMutex, kTaskbarQuitEvent}};
        QList<HANDLE> events;
        for (const auto& [mutex, quit] : left)
            if (mutexTaken(mutex))
                if (const HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, quit))
                {
                    SetEvent(ev);
                    events.append(ev);
                }
        if (events.isEmpty())
            return;
        int waited = 0;
        while ((mutexTaken(kMenuMutex) || mutexTaken(kTaskbarMutex)) && waited < 4000)
        {
            Sleep(50);
            waited += 50;
        }
        for (const HANDLE ev : events)
            CloseHandle(ev);
        WinShell::log(QStringLiteral("меню и панель от прошлого запуска закрыты за %1 мс, меню осталось=%2, панель осталась=%3")
                          .arg(waited).arg(int(mutexTaken(kMenuMutex))).arg(int(mutexTaken(kTaskbarMutex))));
    }

    int runHost(int argc, char* argv[])
    {
        // Один экземпляр. Мьютекс освобождается системой при выходе, даже после падения.
        CreateMutexW(nullptr, TRUE, kHostMutex);
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            // Щёлкнули по ярлыку, а программа уже работает — открываем меню, как по кнопке «Пуск»
            if (argc == 1 && !justSignedIn())
                if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, kTaskbarStartEvent))
                {
                    AllowSetForegroundWindow(ASFW_ANY); // щелчок получили мы — право выйти вперёд отдаём меню
                    SetEvent(ev);
                    CloseHandle(ev);
                }
            return 0;
        }

        QApplication app(argc, argv);
        setupApp(app);
        app.setQuitOnLastWindowClosed(false);
        closeLeftovers(); // до MenuProcess и TaskbarProcess: они сбрасывают события выхода

        // --nohook: без перехвата Win (для отладки), --show: сразу открыть меню.
        const QStringList args = app.arguments();
        MenuProcess menu;
        auto toggle = [&menu] { menu.toggle(); };
        // Win и «Пуск» на панели: наше меню или родное — по настройке «Какое меню «Пуск» использовать»
        auto startAction = [&menu] {
            if (Settings::get().startMenuKind == 1)
                KeyHook::instance().openNativeStartMenu();
            else
                menu.toggle();
        };
        TaskbarProcess taskbar;
        MorePanels morePanels;
        auto applyTaskbar = [&taskbar, &morePanels] {
            taskbar.apply();
            morePanels.apply();
        };
        // После сна мониторы «мигают» по нескольку раз: ждём, пока успокоятся
        QTimer screensTimer;
        screensTimer.setSingleShot(true);
        screensTimer.setInterval(1500);
        QObject::connect(&screensTimer, &QTimer::timeout, &app, [&morePanels] { morePanels.apply(); });
        // Настроек ещё нет — это первый запуск после установки: показываем мастер.
        const bool firstRun = !QFileInfo::exists(Settings::filePath());
        Settings::get().load();
        Lang::load(Settings::get().language);
        // Пункт в Проводнике указывает на exe — после переезда программы в новую папку обновляем путь
        if (PinSync::explorerVerbInstalled())
            PinSync::setExplorerVerb(true);
        if (PinSync::fileVerbInstalled())
            PinSync::setFileVerb(true);
        if (firstRun && !args.contains(QStringLiteral("--nohook")))
            QTimer::singleShot(800, [] { WinShell::startSelf(QStringLiteral("--welcome")); });

        QSystemTrayIcon tray(AppIcon::icon());
        tray.setToolTip("StartMenu");
        QMenu trayMenu;
        // Пауза: Win и кнопка «Пуск» снова открывают меню Windows (до повторного нажатия или перезапуска)
        bool paused = false;
        std::function<void()> reapplyHook;
        // Меню трея собирается заново при смене языка
        auto buildTrayMenu = [&] {
            trayMenu.clear();
            trayMenu.addAction(TXT("Открыть меню"), &app, toggle);
            trayMenu.addAction(TXT("Настройки…"), &app, [] { WinShell::startSelf(QStringLiteral("--settings")); });
            if (const auto upd = Updater::available())
                trayMenu.addAction(TXT("Обновить до версии %1").arg(upd->version), &app, [info = *upd] { Updater::install(info); });

            auto* pause = trayMenu.addAction(TXT("Приостановить (Win откроет меню Windows)"));
            pause->setCheckable(true);
            pause->setChecked(paused);
            QObject::connect(pause, &QAction::toggled, &app, [&](bool on) {
                paused = on;
                tray.setToolTip(on ? TXT("StartMenu — приостановлен") : QStringLiteral("StartMenu"));
                if (reapplyHook)
                    reapplyHook();
            });

            auto* autostart = trayMenu.addAction(TXT("Запускать с Windows"));
            autostart->setCheckable(true);
            autostart->setChecked(QSettings(kRunKey, QSettings::NativeFormat).contains("StartMenu"));
            QObject::connect(autostart, &QAction::toggled, [](bool on) {
                QSettings reg(kRunKey, QSettings::NativeFormat);
                if (on)
                    reg.setValue("StartMenu", QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
                else
                    reg.remove("StartMenu");
            });

            trayMenu.addAction(TXT("Открыть папку с настройками"), [] {
                const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
                QDir().mkpath(dir);
                QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
            });
            trayMenu.addAction(TXT("Отзыв, ошибка или идея…"), &app,
                               [] { QDesktopServices::openUrl(QUrl(Updater::feedbackUrl())); });
            trayMenu.addSeparator();
            trayMenu.addAction(TXT("Выход"), &app, &QApplication::quit);
        };
        buildTrayMenu();
        tray.setContextMenu(&trayMenu);
        QObject::connect(&tray, &QSystemTrayIcon::activated, &app, [&](QSystemTrayIcon::ActivationReason r) {
            if (r == QSystemTrayIcon::Trigger)
                toggle();
        });
        tray.show();

        // Клавиша Win и кнопка «Пуск» шлют один сигнал; если Win в настройках выключена — игнорируем её здесь.
        QObject::connect(&KeyHook::instance(), &KeyHook::winTapped, &app, startAction);
        const bool noHook = args.contains(QStringLiteral("--nohook"));
        // Помощник с правами администратора (см. AdminHook.h): шлёт нажатия через событие, раз в 2 с — «я жив»
        HANDLE helperTap = CreateEventW(nullptr, FALSE, FALSE, AdminHook::kTapEvent);
        HANDLE hookActive = CreateEventW(nullptr, TRUE, FALSE, AdminHook::kActiveEvent);
        HANDLE helperPing = CreateEventW(nullptr, FALSE, FALSE, AdminHook::kPingEvent);
        QWinEventNotifier helperTapNotifier(helperTap);
        QObject::connect(&helperTapNotifier, &QWinEventNotifier::activated, &app, startAction);
        // Меню «наготове» подтверждает, что приняло сигнал «показать» — передаём подтверждение хуку
        HANDLE tapAck = CreateEventW(nullptr, FALSE, FALSE, kTapAckEvent);
        QWinEventNotifier tapAckNotifier(tapAck);
        QObject::connect(&tapAckNotifier, &QWinEventNotifier::activated, &app, [] { KeyHook::instance().acknowledgeTap(); });
        bool helperAlive = false;
        // После обновления или перезапуска помощник мог уйти — если он включён в настройках, зовём снова (не сразу)
        QTimer::singleShot(4000, &app, [] { std::thread([] { AdminHook::startIfInstalled(); }).detach(); });
        int helperMisses = 2; // при старте помощника считаем, что его нет, пока он не отзовётся
        auto applyHook = [&tray, &menu, &paused, noHook, hookActive, &helperAlive] {
            menu.setStandby(Settings::get().wantsStandby());
            reserveHostMemory(Settings::get().reserveMemory);
            const auto& s = Settings::get();
            const bool ours = s.startMenuKind == 0; // родное меню выбрано — Win и «Пуск» не перехватываем
            const bool want = !(noHook || paused || !ours || (!s.winKey && !s.startButton));
            if (want)
                SetEvent(hookActive);
            else
                ResetEvent(hookActive);
            // Помощник работает — Win и «Пуск» ловит он (он видит и окна администратора), наш перехват их пропускает
            KeyHook::instance().setStartButtonEnabled(s.startButton && !helperAlive);
            KeyHook::instance().setWinKeyEnabled(s.winKey && !helperAlive);
            if (!want)
                KeyHook::instance().uninstall();
            else if (!KeyHook::instance().installed() && !KeyHook::instance().install())
                tray.showMessage("StartMenu", TXT("Не удалось перехватить клавишу Win. Меню открывается кликом по иконке в трее."));
        };
        // Аварийный выход Ctrl+Alt+Shift+R: перехват уже снят потоком хука, здесь — остановить помощника и закрыться
        // (как «Выход» в трее): родной «Пуск» работает сразу.
        QObject::connect(&KeyHook::instance(), &KeyHook::emergencyExit, &app, [hookActive, &app] {
            ResetEvent(hookActive);
            app.quit();
        });
        KeyHook::instance().enableEmergencyHotkey();
        applyHook();
        reapplyHook = applyHook;

        // Обновления: проверка не чаще раза в сутки (сама следит по времени последней проверки)
        QTimer updateTimer;
        // Новая версия: точка на значке трея и строка в его меню. Всплывающих уведомлений нет — чтобы не отвлекать.
        // Автообновление (если включено): когда вышла новая версия, не чаще раза в ~сутки и не во время игры —
        // скачиваем и ставим молча. Проверка новых версий идёт каждые 30 минут, а ставится не чаще раза в сутки.
        auto autoInstall = [] {
            const Settings& s = Settings::get();
            if (!s.checkUpdates || !s.autoUpdate)
                return;
            const auto info = Updater::visible();
            if (!info)
                return;
            const qint64 now = QDateTime::currentSecsSinceEpoch();
            if (now - s.lastAutoUpdate < 20 * 3600 || !Updater::userIsFree())
                return;
            {
                // Копия трея в памяти могла устареть (меню и настройки пишут файл сами): читаем свежий файл
                // под замком и меняем только своё поле, иначе откатили бы раскладку виджетов и боковой панели.
                const FileLock lock;
                Settings& fresh = Settings::get();
                fresh.load();
                if (now - fresh.lastAutoUpdate < 20 * 3600)
                    return;
                fresh.lastAutoUpdate = now;
                fresh.save();
            }
            Updater::install(*info, {}, true);
        };
        auto refreshUpdateBadge = [&tray, &buildTrayMenu, autoInstall] {
            const bool has = Updater::visible().has_value();
            tray.setIcon(has ? AppIcon::iconWithDot() : AppIcon::icon());
            buildTrayMenu();
            autoInstall();
        };
        auto checkUpdates = [&refreshUpdateBadge] {
            if (Settings::get().checkUpdates)
                Updater::check(false, [&refreshUpdateBadge](bool) { refreshUpdateBadge(); });
        };
        QObject::connect(&updateTimer, &QTimer::timeout, &app, checkUpdates);
        updateTimer.start(30 * 60 * 1000); // раз в 30 минут спрашиваем; сама проверка пропускается, если недавно была
        QTimer::singleShot(60 * 1000, &app, checkUpdates);
        QTimer::singleShot(1000, &app, refreshUpdateBadge); // ответ предыдущей проверки уже сохранён на диске

        // Сторожок: Windows может молча снять хук, если система подвисла, — проверяем раз в 3 с.
        QTimer watchdog;
        menu.onGaveUp = [&tray] {
            tray.showMessage(QStringLiteral("StartMenu"), TXT("Меню «наготове» не запускается — оно будет открываться обычным способом."),
                             QSystemTrayIcon::Warning, 8000);
        };
        taskbar.onGaveUp = [&tray] {
            tray.showMessage(QStringLiteral("StartMenu"), TXT("Панель задач не запускается — включена родная панель Windows."),
                             QSystemTrayIcon::Warning, 8000);
        };
        // Напоминания календаря показывает своя панель. Она выключена — уведомлением Windows, один раз на каждое
        QTimer planTimer;
        Plans::Due planLast; // у последнего уведомления есть что открыть — откроется по щелчку
        QObject::connect(&tray, &QSystemTrayIcon::messageClicked, &app, [&planLast] {
            if (!planLast.target.empty())
                PlanOpen::open(planLast.target, planLast.text);
            planLast = {};
        });
        QObject::connect(&planTimer, &QTimer::timeout, &app, [&tray, &planLast] {
            if (Settings::get().taskbarEnabled || !QFileInfo::exists(Plans::path()))
                return;
            const QDateTime now = QDateTime::currentDateTime();
            for (const Plans::Due& d : Plans::takeDue(now))
            {
                QString when = d.at.date() == now.date() ? d.at.toString(QStringLiteral("H:mm")) : Lang::locale().toString(d.at, QStringLiteral("d MMMM, H:mm"));
                if (!d.target.empty())
                    when += QStringLiteral(" · ") + TXT("Нажмите, чтобы открыть %1").arg(PlanOpen::title(d.target));
                planLast = d;
                tray.showMessage(d.text, when,
                                 QSystemTrayIcon::Information, 10000);
                if (d.of != 1)
                    Plans::quiet(d);
            }
        });
        planTimer.start(5000);
        // Метка осталась после падения, а панель выключена — вернуть родную панель
        if (!Settings::get().taskbarEnabled && NativeTaskbar::markerExists())
            NativeTaskbar::restore();
        QTimer::singleShot(1500, &app, applyTaskbar);
        // Нажали «Пуск» на нашей панели — то же, что Win
        HANDLE taskbarStart = CreateEventW(nullptr, FALSE, FALSE, kTaskbarStartEvent);
        QWinEventNotifier taskbarStartNotifier(taskbarStart);
        QObject::connect(&taskbarStartNotifier, &QWinEventNotifier::activated, &app, startAction);
        // Раз в 3 с: жив ли перехват; если запущен Start11 — держим наш перехват первым и один раз предупреждаем.
        bool warnedOther = false;
        QString otherRunning = KeyHook::otherStartMenu();
        int watchdogTicks = 0;
        QObject::connect(&watchdog, &QTimer::timeout, &app, [&tray, &warnedOther, &otherRunning, &watchdogTicks, helperPing,
                                                             &helperAlive, &helperMisses, &reapplyHook, &menu, &taskbar, &morePanels] {
            menu.checkHung();
            taskbar.checkHung();
            morePanels.checkHung();
            // Помощник пингует раз в 2 с, мы смотрим раз в 3 с: два пропуска подряд — помощника нет
            const bool pinged = WaitForSingleObject(helperPing, 0) == WAIT_OBJECT_0;
            helperMisses = pinged ? 0 : helperMisses + 1;
            const bool alive = helperMisses < 2;
            if (alive != helperAlive)
            {
                helperAlive = alive;
                WinShell::log(alive ? QStringLiteral("помощник (права администратора) работает — Win ловит он")
                                    : QStringLiteral("помощника нет — Win ловит основная программа"));
                if (reapplyHook)
                    reapplyHook();
            }
            if (KeyHook::instance().installed())
                KeyHook::instance().checkAlive();
            if (++watchdogTicks % 10 == 0) // список процессов — раз в 30 с (≈3,5 мс), а не каждые 3 с
                otherRunning = KeyHook::otherStartMenu();
            if (!otherRunning.isEmpty())
            {
                KeyHook::instance().reinstallOnTop();
                if (!warnedOther)
                {
                    warnedOther = true;
                    tray.showMessage(QStringLiteral("StartMenu"),
                                     TXT("Запущена программа %1: она тоже меняет «Пуск» или панель, и они мешают друг другу. Закройте её и уберите из автозагрузки.").arg(otherRunning),
                                     QSystemTrayIcon::Warning, 10000);
                }
            }
        });
        watchdog.start(3000);

        // Окно настроек сообщает об изменениях — перечитываем (нужен только флаг «Win открывает меню»).
        // История буфера обмена: после копирования ждём 150 мс (программы кладут данные в несколько приёмов) и записываем.
        HANDLE clipEvent = CreateEventW(nullptr, FALSE, FALSE, kClipboardEvent);
        QTimer clipDebounce;
        clipDebounce.setSingleShot(true);
        clipDebounce.setInterval(150);
        QThreadPool clipPool; // один фоновый поток: записи сохраняются по очереди
        clipPool.setMaxThreadCount(1);
        QObject::connect(&clipDebounce, &QTimer::timeout, &app, [clipEvent, &clipPool] {
            if (!Settings::get().clipboardHistory)
                return;
            ClipboardStore::Raw raw = ClipboardStore::readRaw();
            if (!raw.valid)
                return;
            clipPool.start([raw, clipEvent] {
                if (ClipboardStore::process(raw))
                    SetEvent(clipEvent); // открытое меню зажжёт точку на кнопке
            });
        });
        QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, &clipDebounce, [&clipDebounce] { clipDebounce.start(); });

        HANDLE hostReload = CreateEventW(nullptr, FALSE, FALSE, kHostReloadEvent);
        QWinEventNotifier reloadNotifier(hostReload);
        QObject::connect(&reloadNotifier, &QWinEventNotifier::activated, &app, [applyHook, applyTaskbar, &buildTrayMenu] {
            const QString langBefore = Lang::current();
            Settings::get().load();
            Lang::load(Settings::get().language);
            if (Lang::current() != langBefore)
                buildTrayMenu();
            applyHook();
            applyTaskbar();
        });

        if (args.contains(QStringLiteral("--show")))
            QTimer::singleShot(0, &app, toggle);
        QTimer::singleShot(2000, &app, trimMemory);

        // Поменялись мониторы/разрешение/масштаб — кнопка «Пуск» могла переехать, ищем заново.
        auto relocate = [timer = QPointer<QTimer>(&screensTimer)] { // экраны закрываются позже таймера
            KeyHook::instance().requestRelocate();
            if (timer)
                timer->start();
        };
        auto watchScreen = [relocate](QScreen* s) { QObject::connect(s, &QScreen::geometryChanged, relocate); };
        for (QScreen* s : QGuiApplication::screens())
            watchScreen(s);
        QObject::connect(&app, &QGuiApplication::screenAdded, &app, [relocate, watchScreen](QScreen* s) {
            watchScreen(s);
            relocate();
        });
        QObject::connect(&app, &QGuiApplication::screenRemoved, &app, relocate);
        QObject::connect(&app, &QGuiApplication::primaryScreenChanged, &app, relocate);

        HANDLE appExit = CreateEventW(nullptr, FALSE, FALSE, kAppExitEvent);
        ResetEvent(appExit);
        QWinEventNotifier appExitNotifier(appExit);
        QObject::connect(&appExitNotifier, &QWinEventNotifier::activated, &app, &QCoreApplication::quit);

        const int rc = app.exec();
        appExitNotifier.setEnabled(false);
        CloseHandle(appExit);
        KeyHook::instance().uninstall();
        menu.closeMenu();
        morePanels.shutdown();
        taskbar.shutdown();
        CloseHandle(taskbarStart);
        CloseHandle(hostReload);
        CloseHandle(tapAck);
        return rc;
    }
}

// Аргумент командной строки в Юникоде. argv[] — в кодировке ANSI: «日本» превращается в «??»
// и файлы с такими именами не закрепить из Проводника. Берём настоящую строку у Windows.
static QString wideArg(int index)
{
    static const QStringList args = [] {
        QStringList out;
        int n = 0;
        if (LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n))
        {
            for (int k = 0; k < n; ++k)
                out.append(QString::fromWCharArray(w[k]));
            LocalFree(w);
        }
        return out;
    }();
    return index >= 0 && index < args.size() ? args[index] : QString();
}

// Программа упала: рядом с журналом остаётся маленький файл с местом сбоя (стеки, без содержимого памяти). Сам никуда не уходит
static LONG WINAPI writeCrash(EXCEPTION_POINTERS* ep)
{
    static LONG once = 0;
    wchar_t dir[MAX_PATH] = {}, file[MAX_PATH + 64] = {};
    if (InterlockedExchange(&once, 1) || !GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH))
        return EXCEPTION_CONTINUE_SEARCH;
    lstrcatW(dir, L"\\StartMenu\\crash");
    CreateDirectoryW(dir, nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wsprintfW(file, L"%s\\%04d-%02d-%02d_%02d-%02d-%02d_%lu.dmp", dir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId());
    using Write = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    const HMODULE lib = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto write = lib ? reinterpret_cast<Write>(reinterpret_cast<void*>(GetProcAddress(lib, "MiniDumpWriteDump"))) : nullptr;
    const HANDLE f = write ? CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) : INVALID_HANDLE_VALUE;
    if (f != INVALID_HANDLE_VALUE)
    {
        MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), ep, FALSE};
        write(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, &info, nullptr, nullptr);
        CloseHandle(f);
    }
    return EXCEPTION_CONTINUE_SEARCH; // дальше — обычный порядок Windows
}

// Оставляем пять последних
static void installCrashLog()
{
    SetUnhandledExceptionFilter(writeCrash);
    // Непойманное исключение C++ фильтр обходит: место сбоя не записалось бы
    std::set_terminate([] { RaiseException(0xC0000602u, EXCEPTION_NONCONTINUABLE, 0, nullptr); });
    QDir dir(qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/StartMenu/crash"));
    const QStringList old = dir.entryList({QStringLiteral("*.dmp")}, QDir::Files, QDir::Name);
    for (int i = 0; i + 5 < old.size(); ++i)
        dir.remove(old[i]);
}

// Снимки настроек и мастера: --light | --dark — тема только в памяти, файл настроек не меняется
static void applyShotTheme(const QStringList& args)
{
    const bool light = args.contains(QStringLiteral("--light"));
    if (!light && !args.contains(QStringLiteral("--dark")))
        return;
    qputenv("STARTMENU_SHOT_KEEP", "1"); // окно настроек не перечитывает файл
    Settings::get().theme = light ? 1 : 0;
    Settings::get().apply();
}

// --size ШxВ — размер окна для снимка (например, как на экране ноутбука)
static QSize shotSize(const QStringList& args, QSize def)
{
    const int at = int(args.indexOf(QStringLiteral("--size")));
    const QStringList wh = at >= 0 && at + 1 < args.size() ? args[at + 1].split(QLatin1Char('x')) : QStringList();
    return wh.size() == 2 ? QSize(wh[0].toInt(), wh[1].toInt()) : def;
}

int main(int argc, char* argv[])
{
    installCrashLog();
    if (argc > 1 && qstrcmp(argv[1], "--crash-test") == 0) // проверка записи о сбое
        *static_cast<volatile int*>(nullptr) = 1;
    // Снимки и самопроверки настоящие файлы владельца не ищут (индекс проверяет только --selftest-files --live)
    for (int i = 1; i < argc; ++i)
        if (qstrncmp(argv[i], "--render", 8) == 0 || qstrncmp(argv[i], "--selftest-", 11) == 0)
            FileSearch::setSource(nullptr);
    for (int i = 1; i < argc; ++i)
    {
        if (qstrcmp(argv[i], "--menu") == 0)
            return runMenu(argc, argv);
        if (qstrcmp(argv[i], "--play") == 0 && i + 1 < argc)
        {
            QCoreApplication app(argc, argv);
            QStringList rest = app.arguments().mid(i + 2);
            return PlayBox::host(app.arguments().value(i + 1), rest);
        }
        if (qstrcmp(argv[i], "--play-inner") == 0)
            return PlayBox::inner(argc, argv);
        if (qstrcmp(argv[i], "--hook-helper") == 0)
            return AdminHook::runHelper(argc, argv);
        if (qstrcmp(argv[i], "--settings") == 0)
            return runSettings(argc, argv);
        if (qstrcmp(argv[i], "--screen-text") == 0)
            return runScreenText(argc, argv);
        if (qstrcmp(argv[i], "--render-ask") == 0 && i + 1 < argc)
        {
            // Служебное: вид вопросов. --render-ask <папка> [--light] [--skin N]
            QApplication app(argc, argv);
            setupApp(app);
            Settings& s = Settings::get();
            s = Settings();
            const int sk = int(app.arguments().indexOf(QStringLiteral("--skin")));
            s.skin = sk > 0 && sk + 1 < app.arguments().size() ? app.arguments()[sk + 1].toInt() : 1;
            Skin::select(s.skin);
            Skin::current().preset(s);
            s.theme = app.arguments().contains(QStringLiteral("--light")) ? 1 : 0;
            s.apply();
            Lang::load(QStringLiteral("ru"));
            const QString dir = wideArg(i + 1), name = QStringLiteral("Работа");
            QDir().mkpath(dir);
            const auto shot = [&dir](std::unique_ptr<QDialog> d, const char* file) {
                d->setAttribute(Qt::WA_DontShowOnScreen);
                d->show();
                QCoreApplication::processEvents();
                d->grab().save(dir + QLatin1Char('/') + QLatin1String(file));
            };
            shot(Ask::make(nullptr, TXT("Удалить группу"), TXT("Удалить группу «%1» и открепить все её плитки (%2)?").arg(name).arg(12), TXT("Удалить"), Ask::Kind::Danger), "ask-danger.png");
            shot(Ask::make(nullptr, TXT("Слой"), TXT("Название:"), TXT("Сохранить"), Ask::Kind::Normal, &name), "ask-text.png");
            shot(Ask::make(nullptr, TXT("Резервные копии меню"), TXT("Всё загружено."), {}, Ask::Kind::Normal), "ask-tell.png");
            shot(Ask::makeColor(nullptr, TXT("Цвет фона группы"), QColor(255, 90, 31, 200), true), "ask-color.png");
            return 0;
        }
        if (qstrcmp(argv[i], "--render-screentext") == 0 && i + 1 < argc)
        {
            // Служебное: вид «Текста с экрана» на выдуманном фоне. --render-screentext файл.png [--light]
            QApplication app(argc, argv);
            setupApp(app);
            Settings& s = Settings::get();
            s = Settings();
            s.theme = app.arguments().contains(QStringLiteral("--light")) ? 1 : 0;
            Skin::select(s.skin);
            Skin::current().preset(s);
            s.apply();
            Lang::load(QStringLiteral("ru"));
            return ScreenText::shot(wideArg(i + 1)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--taskbar") == 0)
            return runTaskbar(argc, argv);
        if (qstrcmp(argv[i], "--probe-tray") == 0 || qstrcmp(argv[i], "--native-demo") == 0)
        {
            // Служебное: можно ли встроить живой родной трей (см. NativeTaskbar::probe); снимки — в design/shots
            QApplication app(argc, argv);
            const bool live = qstrcmp(argv[i], "--native-demo") == 0;
            const QString dir = i + 1 < argc ? QString::fromLocal8Bit(argv[i + 1]) : QDir::currentPath() + QStringLiteral("/design/shots");
            return NativeTaskbar::probe(live, dir);
        }
        if (qstrcmp(argv[i], "--restore-taskbar") == 0)
        {
            // Удаление программы: вернуть родную панель, если нашу закрыли силой. Наша работает — не трогаем. Без окон
            QCoreApplication app(argc, argv);
            app.setApplicationName(QStringLiteral("StartMenu"));
            if (HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kTaskbarMutex))
            {
                CloseHandle(m);
                return 1;
            }
            NativeTaskbar::restore();
            return 0;
        }
        if (qstrcmp(argv[i], "--claude-disconnect") == 0)
        {
            // Удаление программы: убрать наши хуки из настроек Claude Code. Без окон
            QCoreApplication app(argc, argv);
            return ClaudeHooks::apply(false).ok ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--panel-look") == 0)
        {
            // --panel-look N: вид панели (0 острова, 1 полоса, 2 полоса с чёрточками, 3 одна плашка, 4 по ситуации). Работающая панель
            // переключается сразу. Без числа — печатает нынешний. Без окон; остальные настройки не меняются (файл под замком)
            QCoreApplication app(argc, argv);
            app.setApplicationName("StartMenu");
            bool num = false;
            const int n = i + 1 < argc ? QString::fromLocal8Bit(argv[i + 1]).toInt(&num) : -1;
            Settings& s = Settings::get();
            {
                const FileLock lock;
                s.load();
                if (s.loadFailed || (i + 1 < argc && (!num || n < 0 || n >= PanelKind::Count)))
                    return 1;
                if (num && n != s.taskbarLook)
                {
                    s.taskbarLook = n;
                    s.save();
                }
            }
            printf("%d\n", s.taskbarLook);
            if (num && qEnvironmentVariableIsEmpty("STARTMENU_SETTINGS_FILE"))
                for (const wchar_t* name : {L"Local\\StartMenu.App.SettingsReload", kTaskbarReloadEvent})
                    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
                    {
                        SetEvent(ev);
                        CloseHandle(ev);
                    }
            return 0;
        }
        if (qstrcmp(argv[i], "--audio-level") == 0)
        {
            // Служебное: 5 с печатает в stdout устройства вывода по умолчанию и пики устройств и сессий. Без окон и настроек
            Audio::dumpLevels(stdout);
            return 0;
        }
        if (qstrcmp(argv[i], "--selftest-taskbar") == 0)
        {
            // Служебное: модель панели задач без окна. Код 0 — всё в порядке.
            QApplication app(argc, argv);
            setupApp(app);
            Lang::load(QStringLiteral("en"));
            int fails = 0;
            auto check = [&fails](bool ok, const char* what) { if (!ok) { ++fails; fprintf(stderr, "FAIL: %s\n", what); } };
            const auto def = Taskbar::defaults();
            check(def.size() == 8, "defaults: 8 элементов");
            check(std::any_of(def.cbegin(), def.cend(), [](const TaskbarItem& e) { return e.widgetId == QLatin1String("tray"); }), "defaults: есть tray");
            check(Taskbar::sanitize({}, false) == def, "пустой без set -> умолчание");
            check(Taskbar::sanitize({}, true).isEmpty(), "пустой с set -> пусто");
            check(Taskbar::sanitize({{QStringLiteral("a"), QStringLiteral("bogus"), 1}}, true).isEmpty(), "неизвестный выброшен");
            const auto dup = Taskbar::sanitize({{QStringLiteral("a"), QStringLiteral("lang"), 1}, {QStringLiteral("b"), QStringLiteral("lang"), 1}}, true);
            check(dup.size() == 1, "дубль выброшен");
            const Taskbar::Kind* clock = Taskbar::kind(QStringLiteral("clock"));
            const auto sp = Taskbar::sanitize({{QStringLiteral("c"), QStringLiteral("clock"), 99}}, true);
            check(clock && sp.size() == 1 && sp[0].span == clock->defSpan, "неверный span -> defSpan");
            const auto ids = Taskbar::sanitize({{QString(), QStringLiteral("net"), 1}}, true);
            check(ids.size() == 1 && !ids[0].instanceId.isEmpty(), "пустой instanceId получает id");
            // Слияние островов (join) и группа (edge)
            const auto jn = Taskbar::sanitize({{QStringLiteral("l1"), QStringLiteral("lang"), 1, 0, 1},
                                               {QStringLiteral("n1"), QStringLiteral("net"), 1, 0, 0},
                                               {QStringLiteral("s1"), QStringLiteral("sound"), 1, 0, 7},
                                               {QStringLiteral("c1"), QStringLiteral("clock"), 2, 0, -5},
                                               {QStringLiteral("st"), QStringLiteral("start"), 1, 2, 1},
                                               {QStringLiteral("ap"), QStringLiteral("apps"), 1, 1, 0}}, true);
            check(jn.size() == 6, "join: элементы сохранены");
            check(jn.size() == 6 && jn[0].join == 1 && jn[1].join == 0, "join: 0 и 1 допустимы");
            check(jn.size() == 6 && jn[2].join == -1 && jn[3].join == -1, "join: вне -1..1 -> -1");
            check(jn.size() == 6 && jn[4].join == -1 && jn[5].join == -1, "join: у start и apps всегда -1");
            check(jn.size() == 6 && jn[4].edge == 0 && jn[5].edge == 0, "edge: у start и apps всегда 0");
            const auto ed = Taskbar::sanitize({{QStringLiteral("l1"), QStringLiteral("lang"), 1, 9, -1}, {QStringLiteral("n1"), QStringLiteral("net"), 1, -1, -1},
                                               {QStringLiteral("s1"), QStringLiteral("sound"), 1, 2, -1}}, true);
            check(ed.size() == 3 && ed[0].edge == 0 && ed[1].edge == 0 && ed[2].edge == 2, "edge: вне 0..2 -> 0, 2 остаётся");
            const auto pl = Taskbar::sanitize({{QStringLiteral("p"), QStringLiteral("player"), 2}}, true);
            check(pl.size() == 1 && pl[0].span == 2, "player: span 2 допустим");
            const auto pl1 = Taskbar::sanitize({{QStringLiteral("p"), QStringLiteral("player"), 1}}, true);
            const auto pl11 = Taskbar::sanitize({{QStringLiteral("p"), QStringLiteral("player"), 11}}, true);
            const auto pl10 = Taskbar::sanitize({{QStringLiteral("p"), QStringLiteral("player"), 10}}, true);
            check(pl1.size() == 1 && pl1[0].span == 4 && pl11.size() == 1 && pl11[0].span == 4, "player: вне 2..10 -> 4");
            check(pl10.size() == 1 && pl10[0].span == 10, "player: span 10 допустим");
            check(Taskbar::sanitize({{QStringLiteral("t"), QStringLiteral("tray"), 1}, {QStringLiteral("l"), QStringLiteral("lang"), 1}}, true).size() == 2,
                  "tray: вид известен, элемент сохраняется");
            check(Taskbar::kind(QStringLiteral("tray")) && Taskbar::kind(QStringLiteral("tray"))->defSpan == 0, "tray: вид есть, по умолчанию без ограничения (0 — все)");
            {
                const auto t12 = Taskbar::sanitize({{QStringLiteral("t"), QStringLiteral("tray"), 12}}, true);
                const auto t24 = Taskbar::sanitize({{QStringLiteral("t"), QStringLiteral("tray"), 24}}, true);
                const auto t25 = Taskbar::sanitize({{QStringLiteral("t"), QStringLiteral("tray"), 25}}, true);
                const auto tm1 = Taskbar::sanitize({{QStringLiteral("t"), QStringLiteral("tray"), -1}}, true);
                const auto t0 = Taskbar::sanitize({{QStringLiteral("t"), QStringLiteral("tray"), 0}}, true);
                check(t12.size() == 1 && t12[0].span == 12 && t24.size() == 1 && t24[0].span == 24 && t25.size() == 1 && t25[0].span == 0
                          && tm1.size() == 1 && tm1[0].span == 0 && t0.size() == 1 && t0[0].span == 0,
                      "tray: span 0 (все) и 1..24, иначе 0");
                const auto two = Taskbar::sanitize({{QStringLiteral("a"), QStringLiteral("tray"), 4}, {QStringLiteral("b"), QStringLiteral("tray"), 4}}, true);
                check(two.size() == 1, "tray: один на панель");
                // Миграция: список владельца без трея -> трей один раз, перед часами; ничего не теряется
                const QStringList owner{"player", "start", "apps", "net", "lang", "sound", "battery", "mic", "ailimits", "clock"};
                QList<TaskbarItem> old;
                for (const QString& w : owner)
                    old.append({w, w, Taskbar::kind(w)->defSpan});
                const auto mig = Taskbar::sanitize(Taskbar::insertTray(old), true);
                check(mig.size() == old.size() + 1, "tray: миграция добавила ровно один элемент");
                int ti = -1, ci = -1;
                for (int k = 0; k < mig.size(); ++k)
                {
                    if (mig[k].widgetId == QLatin1String("tray"))
                        ti = k;
                    if (mig[k].widgetId == QLatin1String("clock"))
                        ci = k;
                }
                check(ti >= 0 && ci == ti + 1, "tray: вставлен прямо перед часами");
                bool kept = true;
                for (int k = 0, j = 0; k < mig.size(); ++k)
                    if (k != ti)
                        kept = kept && j < old.size() && mig[k].widgetId == old[j++].widgetId;
                check(kept, "tray: миграция не меняет порядок остальных");
                check(Taskbar::insertTray(mig) == mig, "tray: повторная вставка ничего не меняет");
                const auto noClock = Taskbar::insertTray({{QStringLiteral("s"), QStringLiteral("start"), 1}});
                check(noClock.size() == 2 && noClock.last().widgetId == QLatin1String("tray"), "tray: без часов — в конец");
                check(Taskbar::sanitize(Taskbar::insertTray({}), true).size() == 1, "tray: в пустой список вставляется");
            }
            const auto cl = Taskbar::sanitize({{QStringLiteral("c"), QStringLiteral("claude"), 2}}, true);
            check(cl.size() == 1 && cl[0].span == 4 && cl[0].widgetId == QLatin1String("ailimits"), "claude -> ailimits, span 2 -> 4 по умолчанию");
            check(Taskbar::defaults()[3].join == -1, "defaults: join = -1");
            // Вид панели под стиль меню: lookFor() для всех стилей и обеих тем
            {
                for (const int style : {-1, 0, 1, 2, 3, 4, 5, 6})
                    for (const bool dark : {true, false})
                    {
                        const TaskbarLook k = lookFor(style, dark);
                        const bool ok = k.style >= 1 && k.style <= 5 && k.radius > 0 && k.radius <= 22 && k.borderW > 0 && k.borderK > 0
                                        && k.fillK > 0 && k.fillK <= 1 && k.dense >= 0 && k.dense <= 1 && k.shineK >= 0 && k.shineA >= 0 && k.shineA <= 255
                                        && k.shineH > 0 && k.shineH <= 1 && k.shadowA >= 0 && k.shadowA <= 255 && k.plateRadius > 0 && k.plateK > 0
                                        && k.indH > 0 && k.indRun > 0 && k.indAct >= k.indRun && k.sepHalf > 0 && k.sepAlpha > 0 && k.sepAlpha <= 255
                                        && k.barRound >= 0 && k.barRound <= 0.5 && k.coverRadius > 0 && k.iconRadius > 0 && k.glowK >= 0 && k.glowK <= 1
                                        && k.tweenMs > 0 && k.tweenPlayerMs > 0 && k.tweenDragMs > 0 && k.easing >= 0 && k.easing <= 2
                                        && k.hoverUpMs > 0 && k.hoverDownMs > 0 && k.pressUpMs > 0 && k.pressDownMs > 0
                                        && k.hoverScale >= 1 && k.hoverScale <= 1.2 && k.pressScale >= 0.85 && k.pressScale <= 1
                                        && k.numWeight >= 100 && k.numWeight <= 900 && (k.style == 1 || !k.numFamilies.isEmpty());
                        check(ok, "look: параметры в допустимых пределах");
                        check(style >= 1 && style <= 5 ? k.style == style : k.style == 1, "look: стиль вне 1..5 -> Классический");
                    }
                check(lookFor(2, true).radius < lookFor(3, true).radius && lookFor(2, true).numFamilies != lookFor(4, true).numFamilies, "look: Studio строже Bento, шрифты разные");
                for (const int style : {1, 2, 3, 4})
                {
                    const TaskbarLook k = lookFor(style, true);
                    check(k.pressScale <= 0.95 && k.pressUpMs <= 80 && k.pressDownMs >= 100 && k.pressDownMs <= 200, "look: отклик нажатия у каждого стиля (сжатие, 70 мс вниз, до 200 мс назад)");
                }
                check(lookFor(3, true).shineA == 0 && lookFor(4, true).platePill && lookFor(2, true).indicator == 1, "look: приметы стилей");
                check(lookFor(1, true).shineA == 16 && lookFor(1, false).shineA == 70 && lookFor(1, true).radius >= 10, "look: Классический как раньше");
                Settings st;
                const int want[5] = {1, 2, 3, 4, 5};
                bool map = true;
                for (int sk = 0; sk < 5; ++sk)
                {
                    st.skin = sk;
                    st.taskbarStyle = 0;
                    map = map && st.taskbarStyleEff() == want[sk];
                }
                st.taskbarStyle = 3;
                st.skin = 1;
                check(map && st.taskbarStyleEff() == 3, "look: 0 берёт скин меню, 1..4 — своё");
                st.taskbarStyle = 2;
                st.effect = Settings::Effect::None;
                const TaskbarLook none = lookForSettings(st);
                st.effect = Settings::Effect::Acrylic;
                const TaskbarLook acr = lookForSettings(st);
                st.effect = Settings::Effect::Liquid;
                const TaskbarLook liq = lookForSettings(st);
                st.taskbarStyle = 1;
                st.effect = Settings::Effect::Blur;
                const TaskbarLook blur = lookForSettings(st);
                check(none.dense > 0 && acr.dense == 0 && liq.dense == 0 && liq.fillK < acr.fillK && blur.fillK < 1 && blur.shineK > 1, "look: эффект фона меняет заливку и блик");
            }
            // Интерполятор анимаций панели
            {
                using namespace TaskbarAnim;
                check(easeOutCubic(0) == 0 && easeOutCubic(1) == 1 && easeOutCubic(2) == 1 && easeOutCubic(-1) == 0, "anim: easeOutCubic края и зажим");
                check(easeOutCubic(0.5) > 0.5 && easeOutCubic(0.3) < easeOutCubic(0.6), "anim: easeOutCubic быстрый старт, монотонен");
                check(progress(0, 180) == 0 && progress(90, 180) == 0.5 && progress(500, 180) == 1 && progress(10, 0) == 1, "anim: progress");
                const QRectF a(0, 0, 100, 40), b(100, 10, 0, 40);
                check(lerpRect(a, b, 0) == a && lerpRect(a, b, 1) == b, "anim: lerpRect концы");
                const QRectF mid = lerpRect(a, b, 0.5);
                check(qFuzzyCompare(mid.x() + 1, 50.0 + 1) && qFuzzyCompare(mid.width(), 50.0) && qFuzzyCompare(mid.y() + 1, 5.0 + 1), "anim: lerpRect середина");
                check(fade(1, 0, 0) == 1 && fade(1, 0, 0.625) == 0 && fade(1, 0, 1) == 0 && fade(0, 1, 0.5) == 0.5, "anim: fade (гаснет быстрее)");
                check(bell(0, 70) == 1 && bell(70, 70) == 0 && bell(100, 70) == 0 && bell(35, 70) > 0.45 && bell(35, 70) < 0.55, "anim: bell колокол");
                check(bell(10, 70) > bell(40, 70), "anim: bell убывает");
                check(approach(0, 1, 60, 120, 160) == 0.5 && approach(1, 0, 80, 120, 160) == 0.5 && approach(0.9, 1, 60, 120, 160) == 1 && approach(0.1, 0, 80, 120, 160) == 0,
                      "anim: approach шаги и упор в цель");
                check(pressK(0.94, 0) == 1 && qFuzzyCompare(pressK(0.94, 1), 0.94) && qFuzzyCompare(pressK(0.94, 2), 0.94) && qFuzzyCompare(pressK(0.92, 0.5), 0.96),
                      "anim: pressK сжатие при нажатии");
                check(flashStep(1, 90) == 0.5 && flashStep(0.1, 100) == 0 && flashStep(0, 16) == 0, "anim: flashStep спад вспышки за 180 мс");
                {
                    const QColor none = flashOver(QColor(10, 20, 30, 40), Qt::white, 0);
                    const QColor onClear = flashOver(QColor(0, 0, 0, 0), Qt::white, 1);
                    const QColor onPlate = flashOver(QColor(255, 255, 255, 30), Qt::white, 1);
                    check(none == QColor(10, 20, 30, 40) && onClear.alpha() == qRound(FlashAlpha * 255) && onClear.red() == 255 && onPlate.alpha() > 30
                              && flashOver(QColor(0, 0, 0, 100), Qt::white, 1).red() > 0,
                          "anim: flashOver подложка ярче на 0.08");
                }
                check(liftScale(0) == 1 && qFuzzyCompare(liftScale(1), 1.025) && qFuzzyCompare(liftScale(7), 1.025) && liftScale(0.5) > 1 && liftScale(0.5) < liftScale(1),
                      "anim: liftScale подъём острова в руке");
                {
                    // подъём: за 120 мс вверх до 1, за 160 мс вниз до 0, без перелёта
                    qreal lf = 0;
                    for (int n = 0; n < 8; ++n)
                        lf = approach(lf, 1, 16, LiftUpMs, LiftDownMs);
                    const bool up = lf >= 1;
                    for (int n = 0; n < 11; ++n)
                        lf = approach(lf, 0, 16, LiftUpMs, LiftDownMs);
                    check(up && lf == 0, "anim: подъём острова 120 мс, посадка 160 мс");
                }
                check(indicatorLen(6, 16, 0) == 6 && indicatorLen(6, 16, 1) == 16 && indicatorLen(6, 16, 0.5) == 11 && indicatorLen(6, 16, 3) == 16, "anim: indicatorLen переход индикатора");
                {
                    bool okTray = true;
                    for (int n = 1; n <= 24; ++n)
                        for (int j = 0; j < n; ++j)
                            okTray = okTray && trayReveal(0, j, n) == 0 && qFuzzyCompare(trayReveal(1, j, n), 1.0) && trayReveal(0.5, j, n) >= 0 && trayReveal(0.5, j, n) <= 1;
                    check(okTray && trayReveal(0.4, 0, 6) > trayReveal(0.4, 5, 6) && trayReveal(0.6, 2, 6) >= trayReveal(0.5, 2, 6),
                          "anim: trayReveal значки трея проявляются по очереди");
                }
                check(qFuzzyCompare(previewShift(true, 0), 6.0) && previewShift(true, 1) == 0 && qFuzzyCompare(previewShift(false, 0), 3.0) && PreviewOutMs < PreviewInMs && PreviewInMs <= 160,
                      "anim: превью окон — сдвиг 6 px, закрытие быстрее");
                {
                    const bool savedPc = Theme::PanelColor;
                    Theme::PanelColor = false;
                    const bool mono = Theme::controlFill().red() == Theme::TextColor.r && Theme::controlFill().alpha() > 200 && Theme::controlText() == Theme::TextColor.color();
                    Theme::PanelColor = true;
                    const bool colored = Theme::controlFill() == Theme::Accent.color() && Theme::onControl() == Theme::onFill(Theme::Accent.color());
                    Theme::PanelColor = savedPc;
                    check(mono && colored, "theme: controlFill — белый/серый в монохроме, акцент в режиме «цвет»");
                    {
                        // Сигнал не зависит от стиля и акцента, только от темы
                        Settings sg;
                        bool own = true;
                        for (const bool light : {false, true})
                            for (const QColor& ac : {QColor(76, 141, 255), QColor(160, 90, 255)})
                            {
                                sg.theme = light ? 1 : 0;
                                sg.accent = ac;
                                sg.apply();
                                own = own && Theme::Signal.color() == (light ? QColor(0xC2, 0x41, 0x0C) : QColor(0xFF, 0x5A, 0x1F));
                            }
                        Settings::get().apply();
                        check(own, "theme: цвет сигнала свой, от акцента не зависит");
                    }
                    Settings tmp;
                    check(tmp.panelAccent == 0, "theme: panelAccent по умолчанию 0 (монохром)");
                    // taskbarTheme переопределяет тему только в процессе панели
                    const bool wasPanel = Settings::panelProcess;
                    Settings t;
                    bool ok = t.taskbarTheme == -1;
                    t.theme = 0;
                    t.taskbarTheme = 1;
                    Settings::panelProcess = false;
                    ok = ok && !t.wantsLight() && t.themeEff() == 0; // меню своё значение игнорирует
                    Settings::panelProcess = true;
                    ok = ok && t.wantsLight() && t.themeEff() == 1;  // панель берёт своё
                    t.taskbarTheme = -1;
                    ok = ok && !t.wantsLight();                      // -1: как у меню
                    t.theme = 1;
                    ok = ok && t.wantsLight();
                    t.taskbarTheme = 0;
                    ok = ok && !t.wantsLight();                      // меню светлое, панель тёмная
                    Settings::panelProcess = false;
                    ok = ok && t.wantsLight();
                    Settings::panelProcess = wasPanel;
                    check(ok, "theme: taskbarTheme (−1 как меню, 0/1/2 своя) действует только в процессе панели");
                }
                qreal x = 0, v = 0;
                for (int n = 0; n < 120; ++n)
                    spring(x, v, 1, 0.016);
                check(qAbs(x - 1) < 0.01 && qAbs(v) < 0.05, "anim: spring сходится к цели");
                check(ease(0, 0.5) == easeOutCubic(0.5) && ease(2, 0.5) == 0.5 && qAbs(ease(1, 0)) < 1e-9 && qAbs(ease(1, 1) - 1) < 1e-9 && ease(1, 0.7) > 1, "anim: ease по видам (OutBack перелетает 1)");
                check(fade(0, 1, 1.2) == 1, "anim: fade не выше 1 при перелёте");
                check(jumpLift(0, 6) == 0 && jumpLift(1, 6) == 0 && jumpLift(0.29, 6) > 5.9 && jumpLift(0.8, 6) > 0 && jumpLift(0.8, 6) < 3, "anim: jumpLift дуги");
                {
                    // «Дыхание» полосы от плеера
                    bool inRange = true;
                    for (int t = 0; t <= 20000; t += 37)
                        inRange = inRange && ambBreath(t) >= 0 && ambBreath(t) <= 1;
                    check(inRange && qAbs(ambBreath(0)) < 1e-9 && qAbs(ambBreath(AmbPeriodMs / 2) - 1) < 1e-9 && qAbs(ambBreath(AmbPeriodMs * 3) - ambBreath(0)) < 1e-9
                              && AmbPeriodMs >= 4000 && AmbPeriodMs <= 6000,
                          "ambient: дыхание 0…1 с периодом 4–6 с");
                    qreal lo = 1, hi = 0;
                    for (int bi = 0; bi <= 10; ++bi)
                        for (int li = 0; li <= 10; ++li)
                        {
                            const qreal av = ambAlpha(1, false, bi / 10.0, li / 10.0, 1);
                            lo = qMin(lo, av);
                            hi = qMax(hi, av);
                        }
                    check(hi <= 0.30 + 1e-9 && lo >= hi * 0.75 && ambAlpha(1, false, 2, 2, 1) <= hi + 1e-9, "ambient: альфа не выше 0.30, дыхание и уровень меняют её не больше чем на 25 %");
                    // 40 % (по умолчанию) — заметно: не меньше 0.15 в тёмной и 0.10 в светлой теме
                    check(ambAlpha(0.4, false, 1, 1, 1) < ambAlpha(1, false, 1, 1, 1) && ambMax(0.4, false) >= 0.15 && ambMax(0.4, true) >= 0.10
                              && ambAlpha(1, true, 1, 1, 1) < ambAlpha(1, false, 1, 1, 1) && ambAlpha(1, false, 1, 1, 0) == 0 && ambAlpha(0, false, 1, 1, 1) == 0,
                          "ambient: насыщенность, светлая тема тише, без проявления — ноль");
                    qreal lv = 0;
                    lv = ambLevel(lv, 1, 33);
                    const bool soft = lv > 0 && lv < 0.1;
                    qreal a30 = 0, a10 = 0;
                    for (int n = 0; n < 30; ++n)
                        a30 = ambLevel(a30, 1, 33);
                    for (int n = 0; n < 10; ++n)
                        a10 = ambLevel(a10, 1, 99);
                    for (int n = 0; n < 90; ++n)
                        lv = ambLevel(lv, 1, 33);
                    check(soft && qAbs(a30 - a10) < 1e-6 && lv > 0.99 && ambLevel(0.5, 7, 0) == 0.5, "ambient: уровень сглажен, без рывков, не зависит от частоты кадров");
                    bool mono = true;
                    for (int k = 1; k <= 20; ++k)
                        mono = mono && ambFalloff(k / 20.0) <= ambFalloff((k - 1) / 20.0);
                    check(mono && ambFalloff(0) == 1 && ambFalloff(1) == 0 && ambFalloff(3) == 0 && qAbs(ambFalloff(0.5) - 0.5) < 1e-9 && AmbReach == 1.0,
                          "ambient: спад по горизонтали до ширины острова");
                    QColor c(255, 0, 0);
                    for (int n = 0; n < 15; ++n)
                        c = ambColor(c, QColor(0, 0, 255), 33);
                    check(c.red() < 30 && c.blue() > 225 && ambColor(QColor(), Qt::green, 33) == QColor(Qt::green) && ambColor(QColor(255, 0, 0), QColor(0, 0, 255), 33).red() > 200,
                          "ambient: цвета при смене трека переходят плавно, ~500 мс");
                    qreal vis = 0;
                    int frames = 0;
                    while (vis < 1 && frames < 100)
                    {
                        vis = approach(vis, 1, AmbFrameMs, AmbFadeMs, AmbFadeMs);
                        ++frames;
                    }
                    check(frames * AmbFrameMs >= 560 && frames * AmbFrameMs <= 650 && AmbFrameMs >= 50, "ambient: проявление и угасание ~600 мс, не чаще 20 кадров в секунду");
                }
                {
                    // Раскрытие острова звука
                    using namespace TaskbarSound;
                    check(extraW(0) == 0 && extraW(6) == Lead + 6 * BtnPx + 5 * BtnGap + ChevW - TailW && closedW(44) == 56 && BtnPx == 32, "sound: ширина раскрытой части");
                    check(mask(0) == AllMask && mask(5) == 5 && buttons(0).size() == Count && buttons(5) == QList<int>({Wifi, Airplane}) && buttons(1 << Output) == QList<int>({Output}),
                          "sound: кнопки по маске, хотя бы одна, порядок постоянный");
                    const int base = 44, n = 3;
                    const int cw = closedW(base);
                    const QRectF open(100, 2, cw + extraW(n), 40), closed(100, 2, cw, 40);
                    check(openFrac(cw, base, n) == 0 && openFrac(cw + extraW(n), base, n) == 1 && qAbs(openFrac(cw + extraW(n) / 2.0, base, n) - 0.5) < 1e-9 && openFrac(cw + 999, base, n) == 1,
                          "sound: доля раскрытия по ширине ячейки");
                    check(partAt(closed, base, n, false, QPointF(120, 22)) == 0 && partAt(closed, base, n, false, QPointF(143, 22)) == PartChevron && partAt(closed, base, n, false, QPointF(131, 22)) == 0
                              && partAt(open, base, n, true, btnRect(open, base, 0).center()) == PartBtn0 && partAt(open, base, n, true, btnRect(open, base, 2).center()) == PartBtn0 + 2
                              && partAt(open, base, n, true, QPointF(open.right() - 2, 22)) == PartChevron && partAt(open, base, n, true, QPointF(btnRect(open, base, 1).center().x(), 2.5)) == PartVoid
                              && partAt(open, base, n, true, QPointF(120, 22)) == 0,
                          "sound: значок, кнопки, шеврон и пустое место");
                    check(chevRect(closed).width() >= 24 && chevRect(closed).contains(chevPlate(closed)) && chevPlate(closed).width() == 16 && chevRect(closed).left() >= closed.left() + base / 2.0 + 10,
                          "sound: цель шеврона не меньше 24 px и не заходит на значок");
                    check(btnRect(open, base, n - 1).right() == chevRect(open).left() && btnRect(open, base, 0).left() == open.left() + base + Lead,
                          "sound: кнопки между значком и шевроном");
                    AutoCollapse ac;
                    ac.hover(false, 1000);
                    const bool notYet = !ac.due(5999) && ac.remaining(3000) == 3000;
                    const bool due = ac.due(6000);
                    ac.hover(true, 5000);
                    const bool reset = !ac.due(9000);
                    ac.hover(false, 9000);
                    ac.hover(false, 12000); // курсор всё ещё не над островом: часы не перезапускаются
                    check(notYet && due && reset && ac.due(14000) && !ac.due(13999), "sound: автосворачивание через 5 с без мыши, наведение сбрасывает");
                }
                {
                    // Рабочие столы, точка приватности, температура, ось «Пуска»
                    const QByteArray g1(16, 'a'), g2(16, 'b'), g3(16, 'c');
                    check(Desktops::parseIds(g1 + g2 + QByteArray(7, 'x')) == QList<QByteArray>({g1, g2}) && Desktops::parseIds({}).isEmpty(), "desks: список — GUID по 16 байт, хвост отброшен");
                    const Desktops::Info d = Desktops::make(g1 + g2 + g3, g2), one = Desktops::make({}, {}), lost = Desktops::make(g1 + g2, g3);
                    check(d.count == 3 && d.current == 1 && d.busy.size() == 3 && one.count == 1 && one.current == 0 && lost.current == 0, "desks: число и текущий; списка нет — стол один");
                    check(Desktops::hops(1, 3, 4) == 2 && Desktops::hops(3, 0, 4) == -3 && Desktops::hops(1, 1, 4) == 0 && Desktops::hops(0, 4, 4) == 0 && Desktops::hops(-1, 0, 4) == 0,
                          "desks: сколько раз жать стрелку, несуществующий стол — ничего");
                    check(Desktops::wheelTarget(1, 3, 1) == 0 && Desktops::wheelTarget(0, 3, 1) == 0 && Desktops::wheelTarget(1, 3, -5) == 2, "desks: колесо не выходит за крайние столы");
                    const Desktops::Info live = Desktops::read(); // на этой машине, только чтение
                    const Privacy::Use use = Privacy::read();
                    check(live.count >= 1 && live.current >= 0 && live.current < live.count && live.busy.size() == live.count, "desks: чтение с этой машины");
                    printf("live: desks %d/%d, mic %s, cam %s\n", live.current + 1, live.count, qPrintable(use.mic.join(QLatin1Char(';'))), qPrintable(use.cam.join(QLatin1Char(';'))));
                    const Taskbar::Kind* dk = Taskbar::kind(QStringLiteral("desktops"));
                    bool inPreset = false;
                    for (int n = 0; n < Taskbar::presetCount(); ++n)
                        for (const TaskbarItem& it : Taskbar::preset(n))
                            inPreset = inPreset || it.widgetId == QLatin1String("desktops");
                    check(dk && !dk->multi && !inPreset, "desks: вид есть в каталоге, в готовые наборы не входит");
                    check(Privacy::pathOfKey(QStringLiteral("C:#Dir#App 1.exe")) == QStringLiteral("C:\\Dir\\App 1.exe"), "privacy: путь из имени ключа");
                    check(Privacy::active(200, 0, 100) && !Privacy::active(200, 250, 100) && !Privacy::active(0, 0, 100) && !Privacy::active(200, 0, 0) && !Privacy::active(200, 0, 300),
                          "privacy: брошенная запись (программы нет или она перезапущена) точку не зажигает");
                    const auto wf = [](bool on, double t, double at) {
                        return QJsonObject{{QStringLiteral("enabled"), on}, {QStringLiteral("cache"), QJsonObject{{QStringLiteral("temp"), t}, {QStringLiteral("savedAt"), at}}}};
                    };
                    const qint64 now = 1700000000;
                    {
                        const auto cs = [now](bool on, double lat, qint64 at) {
                            return WeatherWidget::cacheStale(QJsonObject{{"enabled", on}, {"lat", lat}, {"lon", 30.0}, {"cache", QJsonObject{{"savedAt", double(at)}}}}, now);
                        };
                        check(cs(true, 60, now - 1801) && !cs(true, 60, now - 60) && !cs(false, 60, 0) && !cs(true, 1000, 0) && !WeatherWidget::cacheStale({}, now),
                              "погода в часах: обновление раз в полчаса, без города или при выключенной — никогда");
                    }
                    check(WeatherCache::temperature(wf(true, -4.4, now - 60), now) == QStringLiteral("\u22124\u00B0") && WeatherCache::temperature(wf(true, 12.6, now - 60), now) == QStringLiteral("13\u00B0")
                              && WeatherCache::temperature(wf(true, -0.3, now), now) == QStringLiteral("0\u00B0"),
                          "weather: температура из кэша");
                    check(WeatherCache::temperature(wf(false, 5, now), now).isEmpty() && WeatherCache::temperature(wf(true, 5, now - WeatherCache::FreshSecs - 1), now).isEmpty()
                              && WeatherCache::temperature({}, now).isEmpty(),
                          "weather: виджет не настроен или данные старые — пусто");
                    using namespace TaskbarAxis;
                    check(menuLeft(0, 3440, 1448, 0, 12) == 3440 / 2 - 724 && qAbs(menuLeft(0, 3440, 1448, encode(1560, 3440), 12) + 724 - 1560) <= 1, "axis: меню по центру экрана без панели и на оси «Пуска» с ней");
                    check(menuLeft(0, 1600, 1200, encode(40, 1600), 12) == 12 && menuLeft(100, 1600, 1200, encode(1590, 1600), 12) == 100 + 1600 - 1200 - 12, "axis: меню не выходит за края экрана");
                    const Settings ds;
                    check(ds.taskbarShotIsland && !ds.taskbarCopyIsland && ds.taskbarColorIsland && ds.taskbarFocusMin == 50, "настройки: острова снимка и цвета включены, «Скопировано» выключено, фокус 50 мин");
                    check(ds.taskbarPrivacyDot && !ds.taskbarClockWeather && ds.taskbarTrayColor == 1 && !ds.taskbarSoundHintSeen, "настройки: точка включена, температура выключена, трей — цвета программ");
                }
                // Появление и уход острова: без перелёта, монотонно, 200…260 мс
                {
                    bool mono = true, noOver = true;
                    qreal po = 0, pi = 0;
                    for (int k = 0; k <= 100; ++k)
                    {
                        const qreal t = k / 100.0, eo = easeIsland(false, t), ei = easeIsland(true, t);
                        mono = mono && eo >= po - 1e-12 && ei >= pi - 1e-12;
                        noOver = noOver && eo <= 1 + 1e-12 && ei <= 1 + 1e-12 && eo >= 0 && ei >= 0;
                        po = eo;
                        pi = ei;
                    }
                    check(mono && noOver && easeIsland(false, 0) == 0 && easeIsland(true, 0) == 0 && easeIsland(false, 1) == 1 && easeIsland(true, 1) == 1, "anim: easeIsland монотонна, без перелёта");
                    check(easeIsland(true, 0.5) == 0.5 && easeInOutCubic(0.25) < 0.25 && easeIsland(false, 0.25) > 0.25, "anim: уход — ease-in-out, появление — ease-out");
                    check(islandMs(150) == 200 && islandMs(220) == 220 && islandMs(300) == 260 && islandMs(260) == 260, "anim: длительность острова 200…260 мс");
                    // Дебаунс ухода плеера: появление сразу, уход — только после непрерывного отсутствия
                    PresenceGate g;
                    check(g.update(true, 0, 2000) && g.shown && !g.update(true, 100, 2000), "gate: появление сразу");
                    check(!g.update(false, 1000, 2000) && g.shown && !g.update(false, 2500, 2000) && g.shown, "gate: отсутствие < задержки — остров остаётся");
                    check(!g.update(true, 2600, 2000) && g.absentSince < 0 && !g.update(false, 3000, 2000) && !g.update(false, 4900, 2000) && g.shown, "gate: дребезг сбрасывает отсчёт");
                    check(g.update(false, 5000, 2000) && !g.shown && !g.update(false, 9000, 2000) && g.update(true, 9100, 2000) && g.shown, "gate: уход после задержки, возвращение сразу");
                    check(g.remainingMs(0, 2000) == 2000, "gate: без отсчёта осталось вся задержка");
                    // Кроссфейд цвета и шаги прогресса смены трека
                    const QColor c0(200, 40, 40), c1(40, 40, 200);
                    check(lerpColor(c0, c1, 0) == c0 && lerpColor(c0, c1, 1) == c1 && lerpColor(c0, c1, -1) == c0 && lerpColor(c0, c1, 2) == c1, "anim: lerpColor концы и зажим");
                    const QColor cm = lerpColor(c0, c1, 0.5);
                    check(qAbs(cm.red() - 120) <= 1 && qAbs(cm.blue() - 120) <= 1, "anim: lerpColor середина");
                    qreal tr = 0;
                    int steps = 0;
                    bool mono2 = true;
                    while (tr < 1 && steps < 100)
                    {
                        const qreal n = approach(tr, 1, 16, 220, 220);
                        mono2 = mono2 && n > tr;
                        tr = n;
                        ++steps;
                    }
                    check(mono2 && tr == 1 && steps >= 13 && steps <= 15, "anim: кроссфейд трека за ~220 мс по кадрам 16 мс");
                    // Позиция трека: идёт по часам, не прыгает при новом опросе, на паузе стоит, перемотка принимается сразу
                    check(shownPos(10000, 200000, true, 0, 0) == 10000 && shownPos(10000, 200000, true, 1500, 0) == 11500 && shownPos(10000, 200000, false, 5000, 0) == 10000,
                          "pos: идёт по часам, на паузе стоит");
                    check(shownPos(199000, 200000, true, 5000, 0) == 200000 && shownPos(0, 200000, true, 0, -500) == 0, "pos: не выходит за 0 и длину трека");
                    const qreal corr = posCorrection(30000, 29700); // показывали 30,0 с, плеер сообщил 29,7 с
                    check(shownPos(29700, 200000, true, 0, corr) == 30000, "pos: сразу после опроса показано то же, что было (нет скачка)");
                    check(qAbs(shownPos(29700, 200000, true, 3000, corr) - 32700) <= 1 && shownPos(29700, 200000, true, 400, corr) > 30100 && shownPos(29700, 200000, true, 400, corr) < 30100 + 100,
                          "pos: поправка гаснет, дальше едет ровно");
                    check(posCorrection(30000, 20000) == 0 && posCorrection(20000, 30000) == 0 && posCorrection(30000, 30000) == 0, "pos: перемотка — без плавной поправки");
                    // Плавный span: проходит одну ячейку за 110 мс
                    qreal se = 3;
                    int sst = 0;
                    while (se != 5 && sst < 100)
                    {
                        se = approach(se, 5, 16, 110, 110);
                        ++sst;
                    }
                    check(se == 5 && sst >= 13 && sst <= 15, "anim: показываемый span доходит за ~110 мс на ячейку");
                }
            }
            {
                using namespace ClipEvent;
                Formats img, txt, both, files, secret, none;
                img.any = img.image = true;
                txt.any = txt.text = true;
                both.any = both.image = both.text = true;
                files.any = files.files = files.text = true;
                secret = txt;
                secret.excluded = true;
                check(classify(img, {}) == Kind::Shot && classify(img, QStringLiteral("C:\\Windows\\SnippingTool.exe")) == Kind::Shot, "буфер: PrintScreen и «Ножницы» — снимок экрана");
                check(classify(img, QStringLiteral("C:\\Apps\\chrome.exe")) == Kind::Image && classify(img, QStringLiteral("?")) == Kind::Image, "буфер: картинка из программы — не снимок");
                check(classify(both, {}) == Kind::Text && classify(txt, {}) == Kind::Text && classify(files, {}) == Kind::Files, "буфер: текст и файлы");
                check(classify(secret, {}) == Kind::None && classify(none, {}) == Kind::None, "буфер: запись менеджера паролей и пустой буфер не показываются");
                check(allowed(false, false, 0) && allowed(true, true, 1) && !allowed(true, true, 0) && !allowed(true, false, 1), "буфер: метка «не в историю» и нечитаемая метка — запрет");

                {
                    // Файл снимка: просмотр — временный, перетащенный и принятый — навсегда
                    QTemporaryDir td;
                    const QString dir = td.path() + QStringLiteral("/a"), name = QStringLiteral("Снимок.png");
                    const QByteArray png("png");
                    ShotFiles sf;
                    const QString p1 = writeShot(png, name, dir), p2 = writeShot(png + png, name, dir), p3 = writeShot(png, name, dir);
                    check(QFileInfo(p1).fileName() == name && QFileInfo(p2).fileName() == QStringLiteral("Снимок (2).png") && QFileInfo(p1).size() == 3 && QFileInfo(p2).size() == 6
                              && QFileInfo(p3).fileName() == QStringLiteral("Снимок (3).png"),
                          "снимок: занятое имя не затирается");
                    sf.addTemp(p1);
                    sf.addTemp(p2);
                    sf.keep(p1); // потащили, программа приняла
                    sf.expire(p1);
                    sf.expire(p2);
                    check(QFileInfo::exists(p1) && !QFileInfo::exists(p2) && !sf.isTemp(p2), "снимок: через 10 минут неиспользованный удалён, перетащенный остался");
                    sf.addTemp(p3); // первую попытку программа отвергла, вторую приняла
                    sf.keep(p3);
                    const QString p4 = writeShot(png, name, dir);
                    sf.addTemp(p4);
                    sf.clear();
                    check(QFileInfo::exists(p1) && QFileInfo::exists(p3) && !QFileInfo::exists(p4), "снимок: при выходе удаляются только временные");
                    check(keepDir().endsWith(QStringLiteral("/StartMenu")) && QDir(keepDir()) != QDir(shotDir()) && !QDir::cleanPath(keepDir()).startsWith(QDir::cleanPath(shotDir())),
                          "снимок: папка перетащенных не попадает под уборку временных");
                    check(writeShot({}, name, dir).isEmpty() && writeShot(png, name, {}).isEmpty(), "снимок: пустая картинка или нет папки — файла нет");
                }
                {
                    using namespace TaskList;
                    const auto val = [](qint64 done, qint64 total) { return static_cast<quint32>(done >= total ? ProgressFull : (done ? 1 + done * 0xFFFC / total : 0)); }; // как в explorerframe
                    bool exact = true;
                    for (int k = 0; k <= 100; ++k)
                        exact = exact && percent(val(k, 100)) == k;
                    check(exact && percent(0xFFFFFFFF) == 100 && percent(1) == 0, "прогресс: проценты 0…100 совпадают с тем, что задала программа");
                    Button b;
                    setValue(b, 0);
                    check(b.empty(), "прогресс: ноль без состояния ничего не включает");
                    setValue(b, val(30, 100));
                    check(b.prog == Prog::Normal, "прогресс: значение без состояния включает обычный прогресс");
                    setState(b, 8);
                    check(b.prog == Prog::Paused && percent(b.value) == 30, "прогресс: пауза сохраняет значение");
                    setState(b, 4);
                    check(b.prog == Prog::Error, "прогресс: ошибка");
                    setState(b, 1);
                    check(b.prog == Prog::Busy, "прогресс: неопределённый");
                    setValue(b, val(10, 100));
                    check(b.prog == Prog::Normal, "прогресс: число выводит из неопределённого");
                    setState(b, 0);
                    check(b.empty() && b.value == 0, "прогресс: сброс");
                    const auto mk = [&val](Prog pr, int pct) { Button x; x.prog = pr; x.value = val(pct, 100); return x; };
                    check(pick({mk(Prog::Normal, 80), mk(Prog::None, 0), mk(Prog::Paused, 35), mk(Prog::Busy, 0)}) == Progress{Prog::Paused, 35}, "прогресс: у группы — окно с наименьшим");
                    check(pick({mk(Prog::Busy, 0), mk(Prog::None, 0)}) == Progress{Prog::Busy, 0} && pick({}) == Progress{} && pick({mk(Prog::Normal, 40), mk(Prog::Error, 40)}).prog == Prog::Error,
                          "прогресс: неопределённый — если других нет; при равенстве важнее ошибка");
                    Button b1, b2;
                    b1.badge = b2.badge = QImage(4, 4, QImage::Format_ARGB32);
                    b1.badgeSerial = 5;
                    b2.badgeSerial = 9;
                    check(badgeOf({b1, b2, Button{}}).badgeSerial == 9 && badgeOf({Button{}}).badge.isNull(), "бейдж: у группы — самый новый");
                    check(sharedParam(OverlayText) && sharedParam(ThumbAdd) && !sharedParam(Overlay) && !sharedParam(ProgressValue) && !sharedParam(50), "сообщения: где в lParam разделяемая память");
                    for (const QString& e : TaskList::selfTest())
                        check(false, qPrintable(QStringLiteral("приёмник: ") + e));
                    check(Notifications::label(7) == QLatin1String("7") && Notifications::label(99) == QLatin1String("99") && Notifications::label(100) == QLatin1String("99+"), "уведомления: подпись числа");
                    const Settings d;
                    check(d.taskbarProgress && d.taskbarBadges && d.taskbarNotify, "настройки: прогресс, бейджи и счётчик включены");
                    check(d.taskbarAppVolume, "настройки: громкость колесом включена");
                    check(d.taskbarRender && !d.taskbarRenderSleep && d.taskbarGameBar == 0 && d.taskbarGameItems == 1, "настройки: сторож включён, сон после рендера выключен");
                    for (const QString& e : ClaudeHooks::selfTest(QCoreApplication::applicationDirPath() + QStringLiteral("/StartMenuHook.exe")))
                        check(false, qPrintable(QStringLiteral("Claude: ") + e));
                    check(d.taskbarWait && d.taskbarDownloads && d.taskbarEdge, "настройки: «Ждёт вас», загрузка и кромка включены");
                    check(d.taskbarAttention == 0, "настройки: напоминание привлекает внимание «Заметно»");
                    check(d.taskbarPalette && d.taskbarReturn, "настройки: палитра и «Вернуться к делу» включены");
                    check(d.taskbarAppIslands && d.taskbarAppItems.isEmpty() && d.calendarLink.isEmpty(), "настройки: острова программ включены и никому не заданы, календаря нет");
                    {
                        using V = std::vector<Media::Source>;
                        const Media::Source spot{L"Spotify.exe", true, false, true}, spotPaused{L"Spotify.exe", false, false, true}, chrome{L"Chrome", true, false, false},
                            tg{L"Telegram.TelegramDesktop", true, true, false}, ql{L"21090PaddyXu.QuickLook_egxr34yet59cg!App", true, true, false};
                        check(Media::pickSource(V{tg, spot}) == 1 && Media::pickSource(V{ql, spotPaused}) == 1, "плеер: голосовое или просмотр файла вытеснили музыку");
                        check(Media::pickSource(V{tg, spotPaused, chrome}) == 2, "плеер: играющая музыка важнее той, что на паузе");
                        check(Media::pickSource(V{{L"Chrome", true, true, false}, spot}) == 0, "плеер: между музыкой и браузером выбирает Windows");
                        check(Media::pickSource(V{ql}) == 0 && Media::pickSource(V{}) == -1, "плеер: другого звука нет — показываем то, что играет");
                        Media::Source qlPaused = ql;
                        qlPaused.playing = false;
                        check(Media::isJump(30000, 0) && Media::isJump(5000, 90000) && !Media::isJump(30000, 29700), "плеер: перемотку и «сначала» замечаем сразу");
                        check(Media::pickSource(V{qlPaused}) == -1, "плеер: QuickLook закрыт или на паузе — не показываем");
                        qlPaused.mine = qlPaused.fresh = true;
                        check(Media::pickSource(V{qlPaused}) == 0 && Media::pickSource(V{qlPaused, spotPaused}) == 1, "плеер: только что поставили на паузу — ещё виден, музыка важнее");
                    }
                    for (const QString& e : Lyrics::selfTest() + LyricsPane::selfTest() + CalendarFeed::selfTest() + DayStats::selfTest() + Energy::selfTest() + ProcStats::selfTest() + EnergyFlyout::selfTest() + ScreenText::selfTest() + RecentFiles::selfTest() + MonitorFlyout::selfTest(lookForSettings(Settings::get())))
                        check(false, qPrintable(e));
                    for (const QString& e : WorkLogic::selfTest())
                        check(false, qPrintable(e));
                    for (const QString& e : PanelWait::selfTest())
                        check(false, qPrintable(e));
                    for (const QString& e : RenderWatch::selfTest())
                        check(false, qPrintable(QStringLiteral("сторож рендера: ") + e));
                    std::thread([] { printf("live: notifications access %d, count %d\n", static_cast<int>(Notifications::access()), Notifications::count()); }).join(); // только число
                }

                using PanelOverlay::Span;
                const QList<Span> row{{8, 200}, {800, 300}, {1400, 100}, {1508, 200}, {1716, 196}}; // слева, док, «Система», «Лимиты», часы; экран 1920
                QList<int> lefts;
                int left = 0;
                check(PanelOverlay::insert(row, 1, 2, 180, 8, 1912, 8, lefts, left) && lefts[1] == 800 && lefts[0] == 8 && left == lefts[2] + 108 && lefts[3] == left + 188
                          && lefts[4] == lefts[3] + 208 && lefts[4] + 196 == 1912,
                      "остров на время: справа от «Системы», соседи раздвинулись, край экрана и док на месте");
                check(PanelOverlay::insert(row, 1, 0, 180, 8, 1912, 8, lefts, left) && left == 216 && lefts[2] == 1400, "остров на время: «Система» слева от дока — правая сторона не двигается");
                check(PanelOverlay::insert(row, 1, -1, 180, 8, 1912, 8, lefts, left) && left == 1108 && lefts[2] == 1400, "остров на время: без «Системы» — сразу за доком");
                lefts = {7};
                check(!PanelOverlay::insert(row, 1, 2, 600, 8, 1912, 8, lefts, left) && lefts == QList<int>{7}, "остров на время: не помещается — раскладка не меняется");

                check(FocusMode::left(1867000) == QLatin1String("31:07") && FocusMode::left(3000000) == QLatin1String("50:00") && FocusMode::left(1) == QLatin1String("0:01")
                          && FocusMode::left(-5) == QLatin1String("0:00") && FocusMode::left(5399500) == QLatin1String("90:00"),
                      "фокус: оставшееся время");
                check(FocusMode::minutes(25) == 25 && FocusMode::minutes(7) == 50 && qFuzzyCompare(FocusMode::part(1500000, 50), 0.5) && FocusMode::part(1, 0) == 0, "фокус: срок и доля");

                const auto split = [](const char* t, const char* app) {
                    const WinTitle::Parts p = WinTitle::split(QString::fromUtf8(t), QString::fromUtf8(app));
                    return p.doc + QLatin1Char('|') + p.app;
                };
                check(split("Проект.aep — After Effects", "Adobe After Effects") == QStringLiteral("Проект.aep|After Effects"), "окно: программа в конце заголовка");
                check(split("Почта - Входящие - Google Chrome", "Google Chrome") == QStringLiteral("Почта - Входящие|Google Chrome"), "окно: дефисы внутри документа остаются");
                check(split("Adobe After Effects 2026 - C:\\Work\\Ролик.aep *", "Adobe After Effects 2026") == QStringLiteral("Ролик.aep *|Adobe After Effects 2026"),
                      "окно: программа в начале, путь — до имени файла");
                check(split("Параметры", "Параметры") == QStringLiteral("Параметры|") && split("", "App") == QStringLiteral("App|") && split("Безымянный", "") == QStringLiteral("Безымянный|"),
                      "окно: заголовок без разделителя");

                const QJsonObject root = QJsonDocument::fromJson(R"({"layouts":[{"groups":[
                    {"id":"b","column":1,"title":"Графика","tiles":[{"name":"A","path":"a.exe"},{"widget":"clock"},{"name":"F","folder":true,"items":[{"name":"X","path":"x.exe"}]}]},
                    {"id":"l","loose":true,"column":0,"title":"","tiles":[]},
                    {"id":"a","column":0,"activeTab":1,"tabs":[{"title":"Т1","tiles":[{"name":"B","path":"b.exe"}]},{"title":"Т2","tiles":[{"name":"C","path":"c.exe"}]}]},
                    {"column":1,"title":"Без id","tiles":[]}]}]})").object();
                const auto st = GroupStack::parse(root);
                check(st.size() == 2 && st.value(QStringLiteral("a")).number == 1 && st.value(QStringLiteral("b")).number == 2, "стопка: номера по колонкам, свободные ярлыки и группы без id пропущены");
                check(st.value(QStringLiteral("b")).total() == 2 && st.value(QStringLiteral("b")).firstIcons(4).size() == 2 && st.value(QStringLiteral("b")).firstIcons(4).last().path == QLatin1String("x.exe"),
                      "стопка: виджеты не считаются, папка — первым своим значком");
                check(st.value(QStringLiteral("a")).title() == QStringLiteral("Т2") && st.value(QStringLiteral("a")).firstIcons(4).first().path == QLatin1String("c.exe"), "стопка: сначала активная вкладка");
                check(GroupStack::isPin(GroupStack::pinOf(QStringLiteral("a"))) && GroupStack::idOf(QStringLiteral("group:a")) == QLatin1String("a") && !GroupStack::isPin(QStringLiteral("C:\\group.exe")),
                      "стопка: запись в закреплённых");
                check(GroupFlyout::columnsFor(1) == 3 && GroupFlyout::columnsFor(8) == 4 && GroupFlyout::columnsFor(15) == 5 && GroupFlyout::columnsFor(40) == 6, "стопка: колонки поповера");
            }
            {
                // «Трей»: свёрнутые значки — фильтр по taskbarTrayHidden, кнопки острова (шеврон), настройки
                const auto mk = [](const char* exe) {
                    TrayApp a;
                    a.exe = QString::fromLatin1(exe);
                    a.tooltip = QFileInfo(a.exe).completeBaseName();
                    return a;
                };
                const QList<TrayApp> apps{mk("C:\\Apps\\A.exe"), mk("C:\\Apps\\B.exe"), mk("C:\\Apps\\C.exe"), mk("C:\\Apps\\D.exe")};
                QList<TrayApp> same = apps;
                check(foldTrayApps(same, {}) == 0 && same == apps, "tray: пустой список свёрнутых ничего не меняет");
                {
                    // Объединение источников: приёмник (native) + реестр без дублей по exe
                    const auto nat = [&mk](const char* exe, quintptr hwnd, quint32 uid, int promoted) {
                        TrayApp a = mk(exe);
                        a.native = true;
                        a.hwnd = hwnd;
                        a.uid = uid;
                        a.promoted = promoted;
                        return a;
                    };
                    const auto reg = [&mk](const char* exe, int promoted) {
                        TrayApp a = mk(exe);
                        a.promoted = promoted;
                        return a;
                    };
                    const QList<TrayApp> n{nat("C:\\Apps\\A.exe", 1, 1, -1), nat("C:\\Apps\\A.exe", 1, 2, -1), nat("C:\\Apps\\B.exe", 2, 1, -1)};
                    const QList<TrayApp> r{reg("C:\\Apps\\a.exe", -1), reg("C:\\Apps\\C.exe", -1), reg("C:\\Apps\\H.exe", -1), reg("C:\\Apps\\P.exe", 1)};
                    const QList<TrayApp> m = mergeTrayApps(n, r, {QStringLiteral("c:/apps/h.exe")});
                    // P закреплён — первым; дальше A, A, B (родные), потом C (реестр); дубль A и спрятанный приложением H не добавлены
                    check(m.size() == 5 && m[0].tooltip == QLatin1String("P") && !m[0].native && m[1].native && m[2].native && m[3].native && m[3].tooltip == QLatin1String("B")
                              && m[4].tooltip == QLatin1String("C") && !m[4].native && m[4].hwnd == 0,
                          "tray: объединение — родные, затем реестровые, закреплённые первыми");
                    int dupA = 0;
                    for (const TrayApp& a : m)
                        dupA += a.key() == QLatin1String("c:/apps/a.exe");
                    check(dupA == 2, "tray: объединение — реестровый дубль exe с родными значками не добавляется");
                    // Приёмник получил родную регистрацию C: значок переходит с реестра на родной, без дубля
                    QList<TrayApp> n2 = n;
                    n2.append(nat("C:\\Apps\\C.exe", 3, 1, -1));
                    const QList<TrayApp> m2 = mergeTrayApps(n2, r, {});
                    int cCount = 0;
                    bool cNative = false;
                    for (const TrayApp& a : m2)
                        if (a.key() == QLatin1String("c:/apps/c.exe"))
                        {
                            ++cCount;
                            cNative = a.native;
                        }
                    check(cCount == 1 && cNative, "tray: объединение — реестр -> родной без дубля");
                    check(m != m2 && mergeTrayApps(n, r, {QStringLiteral("c:/apps/h.exe")}) == m && mergeTrayApps({}, r, {}).size() == 4 && mergeTrayApps(n, {}, {}) == n,
                          "tray: объединение детерминировано; пустой приёмник — весь реестр; пустой реестр — только родные");
                    // Свёртка и маршрутизация по источнику: признак native переживает свёртку
                    QList<TrayApp> mf = m;
                    const int nfold = foldTrayApps(mf, {QStringLiteral("c:/apps/a.exe"), QStringLiteral("c:/apps/c.exe")});
                    check(nfold == 3 && mf.size() == 5 && mf[0].tooltip == QLatin1String("P") && mf[1].tooltip == QLatin1String("B") && mf[1].native && mf[4].tooltip == QLatin1String("C") && !mf[4].native,
                          "tray: свёртка действует на объединённый список, источник значка сохраняется");
                    check(!m[0].native && m[0].hwnd == 0 && m[1].hwnd != 0 && m[1].uid != 0, "tray: маршрутизация — у реестрового нет hwnd/uid, у родного есть");
                }
                QList<TrayApp> f = apps;
                const int nf = foldTrayApps(f, {QStringLiteral("c:/apps/b.exe"), QStringLiteral("c:/apps/d.exe"), QStringLiteral("c:/apps/zzz.exe")});
                check(nf == 2 && f.size() == 4 && f[0].tooltip == QLatin1String("A") && f[1].tooltip == QLatin1String("C") && f[2].tooltip == QLatin1String("B") && f[3].tooltip == QLatin1String("D"),
                      "tray: свёрнутые — в конце, порядок остальных сохранён");
                QList<TrayApp> allHid = apps;
                check(foldTrayApps(allHid, {QStringLiteral("c:/apps/a.exe"), QStringLiteral("c:/apps/b.exe"), QStringLiteral("c:/apps/c.exe"), QStringLiteral("c:/apps/d.exe")}) == 4
                          && allHid == apps,
                      "tray: свёрнуты все — порядок прежний");
                {
                    // «Скрыть полностью»: значок уходит из списка совсем, сильнее «свёрнут»; порядок остальных сохранён
                    QList<TrayApp> g = apps;
                    QList<TrayApp> removed;
                    const int ng = dropGoneTrayApps(g, {QStringLiteral("c:/apps/b.exe"), QStringLiteral("c:/apps/zzz.exe")}, &removed);
                    check(ng == 1 && g.size() == 3 && g[0].tooltip == QLatin1String("A") && g[1].tooltip == QLatin1String("C") && g[2].tooltip == QLatin1String("D")
                              && removed.size() == 1 && removed[0].tooltip == QLatin1String("B"),
                          "tray: скрытый полностью убран из списка, порядок остальных прежний, он отдан в removed");
                    QList<TrayApp> same2 = apps;
                    check(dropGoneTrayApps(same2, {}) == 0 && same2 == apps, "tray: пустой список «скрытых полностью» ничего не меняет");
                    // Приоритет Gone > Hidden: B одновременно в обоих списках — на острове и за шевроном его нет
                    QList<TrayApp> both = apps;
                    dropGoneTrayApps(both, {QStringLiteral("c:/apps/b.exe")});
                    const int nfoldBoth = foldTrayApps(both, {QStringLiteral("c:/apps/b.exe"), QStringLiteral("c:/apps/d.exe")});
                    bool hasB = false;
                    for (const TrayApp& a : both)
                        hasB = hasB || a.tooltip == QLatin1String("B");
                    check(!hasB && both.size() == 3 && nfoldBoth == 1 && both.last().tooltip == QLatin1String("D"), "tray: Gone сильнее «свёрнут» — в списке (острове и «за шевроном») значка нет");
                    // «Скрытые значки» (сверх максимума) строятся из State::tray — Gone в нём уже нет
                    const auto sl = TaskbarTray::plan(static_cast<int>(both.size()), nfoldBoth, 2, false);
                    bool bInSlots = false;
                    for (const TaskbarTray::Slot& s2 : sl)
                        bInSlots = bInSlots || (s2.app >= 0 && both[s2.app].tooltip == QLatin1String("B"));
                    check(!bInSlots && sl.size() == 3, "tray: скрытый полностью не попал ни в кнопки острова, ни в «Скрытые значки»");
                    // Скрыты все — список пуст, остров не нужен
                    QList<TrayApp> none = apps;
                    check(dropGoneTrayApps(none, {QStringLiteral("c:/apps/a.exe"), QStringLiteral("c:/apps/b.exe"), QStringLiteral("c:/apps/c.exe"), QStringLiteral("c:/apps/d.exe")}) == 4 && none.isEmpty(),
                          "tray: скрыты все — список пуст");
                }
                using namespace TaskbarTray;
                const auto s0 = plan(5, 2, 8, false);
                const auto s1 = plan(5, 2, 8, true);
                check(s0.size() == 4 && s0[0].app == 0 && s0[2].app == 2 && s0[3].app == -1, "tray: свёрнутый остров — видимые значки и шеврон в конце");
                check(s1.size() == 6 && s1[3].app == -1 && s1[4].app == 3 && s1[5].app == 4, "tray: раскрытый остров — свёрнутые справа от шеврона");
                check(width(s0) == 3 * Cell + 3 * Gap + ChevW + 2 * Pad && width(s1) == width(s0) + 2 * (Cell + Gap), "tray: ширина острова");
                // Шеврон: только если есть свёрнутые значки или остров раскрыт
                const auto chevrons = [](const QList<Slot>& l) {
                    int n = 0;
                    for (const Slot& sl : l)
                        n += sl.app < 0;
                    return n;
                };
                check(chevrons(plan(3, 0, 8, false)) == 0 && plan(3, 0, 8, false).size() == 3, "tray: нет свёрнутых — шеврона нет, одни значки");
                check(chevrons(plan(3, 1, 8, false)) == 1 && plan(3, 1, 8, false).size() == 3 && plan(3, 1, 8, false).last().app == -1, "tray: есть свёрнутый — шеврон в конце видимых");
                check(chevrons(plan(3, 3, 8, false)) == 1 && plan(3, 3, 8, false).size() == 1, "tray: свёрнуты все — один шеврон");
                check(chevrons(s1) == 1 && chevrons(plan(3, 0, 8, true)) == 1, "tray: раскрытый остров — шеврон есть (чтобы свернуть обратно)");
                check(chevrons(plan(0, 0, 8, false)) == 0 && plan(0, 0, 8, false).isEmpty() && width(plan(0, 0, 8, false)) == 0, "tray: пустой остров — ни кнопок, ни ширины");
                check(width(plan(3, 0, 8, false)) == 3 * Cell + 2 * Gap + 2 * Pad, "tray: без шеврона ширина без пустого места справа");
                check(width(plan(3, 1, 8, false)) == 2 * (Cell + Gap) + ChevW + 2 * Pad && width(plan(3, 1, 8, false)) < width(plan(3, 0, 8, false)) + ChevW + Gap,
                      "tray: ширина со свёрнутым значком — два значка и шеврон");
                check(plan(10, 0, 3, false).size() == 3 && plan(10, 5, 3, true).size() == 1 + 3 + 3, "tray: span ограничивает и видимые, и раскрытые");
                const QRectF cell(100, 2, width(s1), 40);
                check(partAt(cell, s1, QPointF(100 + Cell / 2.0 + Pad, 22)) == 1 && partAt(cell, s1, QPointF(100 + s1[3].x + 4, 22)) == 4 && partAt(cell, s1, QPointF(100 + s1[5].x + 4, 22)) == 6,
                      "tray: partAt находит значок, шеврон и свёрнутый значок");
                check(ChevW + 2 * ChevHit >= 24 && Cell >= 24 && partAt(cell, s1, QPointF(100 + s1[3].x - 3, 22)) == 4 && partAt(cell, s1, QPointF(100 + s1[3].x + ChevW + 3, 22)) == 4
                          && partAt(cell, s1, QPointF(100 + s1[2].x + Cell - 1, 22)) == 3,
                      "tray: цель шеврона 24 px, соседние значки не задеты");
                check(partAt(cell, s1, QPointF(98, 22)) == 0 && partAt(cell, s1, QPointF(100 + Pad - 0.5, 22)) == 0 && partAt(cell, s1, QPointF(cell.right() + 1, 22)) == 0,
                      "tray: поля острова слева и справа — пустое место (меню острова)");
                check(partAt(cell, s1, QPointF(100 + s1[0].x + Cell + Gap / 2.0, 22)) == 0 && partAt(cell, s1, QPointF(100 + s1[1].x - 0.5, 22)) == 0
                          && partAt(cell, s1, QPointF(100 + s1[1].x, 22)) == 2,
                      "tray: зазор между значками — пустое место (меню острова), сам значок — своя кнопка");
                check(partAt(cell, s1, QPointF(100 + s1[0].x + Cell / 2.0, 22 - Cell / 2.0 - 1)) == 0 && partAt(cell, s1, QPointF(100 + s1[0].x + Cell / 2.0, 22 + Cell / 2.0 + 1)) == 0,
                      "tray: верх и низ острова вне кнопки — меню острова");
                check(Gap >= 4 && Pad >= 3, "tray: зазоры и поля достаточно широкие для правого клика");
                // Настройки: свёрнутые пишутся только если есть; пути нормализуются; «запомненные» не больше 64
                Settings tst;
                QJsonObject o0;
                tst.writeTray(o0);
                check(o0.isEmpty(), "tray: по умолчанию ключей в файле нет");
                tst.taskbarTrayHidden = {QStringLiteral("c:/apps/b.exe")};
                QJsonObject o1;
                tst.writeTray(o1);
                check(o1.contains(QStringLiteral("taskbarTrayHidden")) && !o1.contains(QStringLiteral("taskbarTrayKnown")), "tray: пишется только непустое");
                check(!o1.contains(QStringLiteral("taskbarTrayGone")) && Settings().taskbarTrayGone.isEmpty(), "tray: пустой список «скрыть полностью» в файл не пишется");
                tst.taskbarTrayGone = {QStringLiteral("c:/apps/c.exe")};
                QJsonObject o2;
                tst.writeTray(o2);
                check(o2.contains(QStringLiteral("taskbarTrayGone")) && o2[QStringLiteral("taskbarTrayGone")].toArray().size() == 1, "tray: непустой «скрыть полностью» пишется");
                {
                    // Состояние значка: ключ живёт ровно в одном списке
                    Settings ts;
                    const QString k = QStringLiteral("c:/apps/a.exe");
                    check(ts.trayState(k) == Settings::TrayState::Shown, "tray: по умолчанию значок показан");
                    ts.setTrayState(k, Settings::TrayState::Folded);
                    check(ts.trayState(k) == Settings::TrayState::Folded && ts.taskbarTrayHidden == QStringList{k} && ts.taskbarTrayGone.isEmpty(), "tray: состояние «свёрнут»");
                    ts.setTrayState(k, Settings::TrayState::Gone);
                    check(ts.trayState(k) == Settings::TrayState::Gone && ts.taskbarTrayHidden.isEmpty() && ts.taskbarTrayGone == QStringList{k}, "tray: «скрыт полностью» переносит ключ из свёрнутых");
                    ts.taskbarTrayHidden = {k};
                    check(ts.trayState(k) == Settings::TrayState::Gone, "tray: приоритет Gone над Hidden, если ключ в обоих списках");
                    ts.setTrayState(k, Settings::TrayState::Shown);
                    check(ts.trayState(k) == Settings::TrayState::Shown && ts.taskbarTrayHidden.isEmpty() && ts.taskbarTrayGone.isEmpty(), "tray: «показан» убирает ключ из обоих списков");
                    {
                        // Программа обновилась и переехала: новая наследует выбор, прежние пути уходят. Чужих и отключённых дисков не трогаем
                        Settings tt;
                        const QString o1 = QStringLiteral("c:/program files/windowsapps/app_1.0.0.0_x64__pub/app.exe"), o2 = QStringLiteral("c:/program files/windowsapps/app_2.0.0.0_x64__pub/app.exe"),
                                      n = QStringLiteral("c:/program files/windowsapps/app_3.0.0.0_x64__pub/app.exe"), dead = QStringLiteral("c:/old/tool.exe"), off = QStringLiteral("x:/games/tool.exe"),
                                      idle = QStringLiteral("c:/apps/idle.exe"), d1 = QStringLiteral("c:/u/discord/app-1.0.1/discord.exe");
                        tt.taskbarTrayKnown = {o1 + QStringLiteral("|App"), o2 + QStringLiteral("|App"), dead + QStringLiteral("|Tool"), off + QStringLiteral("|Off"), idle + QStringLiteral("|Idle"), d1 + QStringLiteral("|Discord")};
                        tt.taskbarTrayHidden = {o1, dead, off, idle};
                        tt.taskbarTrayGone = {o2, d1};
                        const auto gone = [&](const QString& p) { return p == o1 || p == o2 || p == dead || p == d1; };
                        tt.taskbarTrayKnown.append(n + QStringLiteral("|App"));
                        tt.tidyTray({n}, gone);
                        check(tt.trayState(n) == Settings::TrayState::Gone, "tray: обновлённая программа наследует последний выбор");
                        check(tt.trayState(o1) == Settings::TrayState::Shown && tt.trayState(o2) == Settings::TrayState::Shown && tt.taskbarTrayKnown.size() == 5, "tray: прежние версии ушли из списков");
                        check(tt.trayState(dead) == Settings::TrayState::Folded, "tray: на ходу чужое не чистим");
                        tt.setTrayState(n, Settings::TrayState::Shown);
                        tt.tidyTray({}, gone);
                        check(tt.taskbarTrayHidden == QStringList({off, idle}) && tt.trayState(n) == Settings::TrayState::Shown, "tray: удалённая программа ушла, не запущенная и с отключённого диска остались");
                        const QString d2 = QStringLiteral("c:/u/discord/app-2.0/discord.exe"), fresh = QStringLiteral("c:/apps/fresh.exe");
                        check(tt.trayStrangers({fresh, idle, n, d2}) == QStringList({fresh}), "tray: новой считается только та, которой не было ни в какой версии");
                        check(TrayFlyout::columnsFor(0) == 1 && TrayFlyout::columnsFor(2) == 2 && TrayFlyout::columnsFor(8) == 4 && TrayFlyout::columnsFor(24) == 5, "tray: столбцы окошка");
                        {
                            // Меню значка открывается после обработки мыши: внутри неё плитка могла исчезнуть, и Qt падал
                            TrayApp one;
                            one.exe = QStringLiteral("C:/apps/one.exe");
                            TrayFlyout box(TaskbarLook{}, {{one, {}}});
                            int got = 0;
                            QObject::connect(&box, &TrayFlyout::picked, &box, [&](const TrayApp&, Qt::MouseButton b, const QRect&) {
                                got += b == Qt::RightButton;
                                box.setFaces({}); // программа закрылась, пока открыто меню
                                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                            });
                            QPointer<QWidget> tile;
                            for (QWidget* w : box.findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
                                if (w->toolTip() == one.name())
                                    tile = w;
                            check(tile, "tray: плитка окошка на месте");
                            if (tile)
                            {
                                const QPointF c = QRectF(tile->rect()).center();
                                QMouseEvent press(QEvent::MouseButtonPress, c, c, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
                                QMouseEvent release(QEvent::MouseButtonRelease, c, c, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
                                QCoreApplication::sendEvent(tile, &press);
                                QCoreApplication::sendEvent(tile, &release);
                                check(got == 0 && tile, "tray: во время обработки мыши плитка цела");
                                QCoreApplication::sendPostedEvents(&box);
                                check(got == 1 && !tile, "tray: щелчок по исчезающему значку дошёл один раз");
                            }
                        }
                        {
                            // Светлая тема без фона: над тёмным текст белый, над светлым и на плотном фоне — тёмный
                            const Settings keep = Settings::get();
                            Settings s;
                            s.theme = 1;
                            s.effect = Settings::Effect::Blur;
                            s.taskbarMatch = 0;
                            const auto pale = [&s](int opacity, const QColor& under) {
                                s.opacity = opacity;
                                Settings::underMenu = under;
                                s.apply();
                                const bool white = Theme::relLuminance(Theme::TextColor.color()) > 0.5;
                                return Theme::PaleInk && white && Theme::lightTheme();
                            };
                            check(pale(0, QColor(170, 60, 45)) && !pale(0, QColor(200, 210, 220)) && !pale(60, QColor(170, 60, 45)) && !pale(0, QColor()),
                                  "меню: в светлой теме цвет текста по тому, что под ним");
                            s.theme = 0;
                            pale(0, QColor(210, 220, 230));
                            check(Theme::DeepInk && !Theme::lightTheme() && Theme::relLuminance(Theme::TextColor.color()) < 0.1, "меню: в тёмной теме над светлым текст тёмный");
                            pale(80, QColor(210, 220, 230));
                            check(!Theme::DeepInk && !Theme::Light, "меню: на плотном тёмном фоне текст белый");
                            const QColor bgWas = s.background, txtWas = s.textColor; // светлый набор цветов в тёмной теме
                            s.background = QColor(243, 244, 247);
                            s.textColor = QColor(28, 30, 36);
                            pale(20, QColor(20, 20, 22));
                            check(Theme::PaleInk && !Theme::lightTheme() && Theme::relLuminance(Theme::TextColor.color()) > 0.5, "меню: светлый набор над тёмным — текст белый");
                            s.background = bgWas;
                            s.textColor = txtWas;
                            s.theme = 1;
                            pale(0, QColor(200, 210, 220));
                            const double thin = Theme::lightPlate();
                            pale(100, QColor(200, 210, 220));
                            check(thin < 0.4 && Theme::lightPlate() > 0.99, "меню: белая заливка плиток тает вместе с фоном");
                            Settings::underMenu = QColor();
                            keep.apply();
                        }
                        check(Theme::relLuminance(Theme::coverColor(QColor(0, 0, 255))) >= 0.17 && Theme::coverColor(QColor(255, 90, 40)).lightness() < 175,
                              "плеер: цвет синей обложки должен быть виден на тёмном");
                        {
                            FlyoutGuest g; // меню Steam рисует другой процесс (8), значок — у 7
                            const bool idle = g.front_(100, 8, 0);
                            g.start(7, 1000);
                            const bool menu = g.front_(100, 8, 1200) && g.owns(7) && g.owns(8) && !g.owns(9);
                            const bool same = g.front_(100, 8, 9000), late = g.front_(200, 8, 9000);
                            g.start(7, 1000);
                            g.chosen();
                            check(!idle && menu && same && !late && !g.front_(200, 7, 1100), "tray: окошко ждёт меню программы и закрывается, когда та открыла окно");
                        }
                        check(tt.trayState(d1) == Settings::TrayState::Gone, "tray: обновление ещё не запускалось — выбор цел");
                        check(Settings::trayFamily(d1) == Settings::trayFamily(QStringLiteral("c:/u/discord/app-2.0/discord.exe")) && Settings::trayFamily(idle).isEmpty(), "tray: одна программа под разными версиями");
                    }
                }
                QJsonObject raw;
                raw[QStringLiteral("taskbarTrayGone")] = QJsonArray{QStringLiteral("C:\\Apps\\G.exe"), QStringLiteral("c:/apps/g.exe"), QString(), QStringLiteral("D:\\X\\..\\Y.EXE")};
                raw[QStringLiteral("taskbarTrayHidden")] = QJsonArray{QStringLiteral("C:\\Apps\\B.exe"), QStringLiteral("c:/apps/b.exe"), QString()};
                QJsonArray known;
                for (int k = 0; k < 70; ++k)
                    known.append(QStringLiteral("C:\\Apps\\App%1.exe|App %1").arg(k));
                raw[QStringLiteral("taskbarTrayKnown")] = known;
                Settings rd;
                rd.readTray(raw);
                check(rd.taskbarTrayHidden == QStringList{QStringLiteral("c:/apps/b.exe")}, "tray: путь нормализуется, дубли и пустые выброшены");
                check(rd.taskbarTrayGone == QStringList({QStringLiteral("c:/apps/g.exe"), QStringLiteral("d:/y.exe")}), "tray: «скрытые полностью» — путь нормализуется, дубли и пустые выброшены");
                check(rd.taskbarTrayKnown.size() == Settings::TrayKnownMax && rd.taskbarTrayKnown[0] == QLatin1String("c:/apps/app0.exe|App 0"), "tray: «запомненных» не больше 64, ключ нормализован");
                check(Settings::trayEntryKey(QStringLiteral("C:\\X\\Y.exe|Имя")) == QLatin1String("c:/x/y.exe") && Settings::trayEntryName(QStringLiteral("a|Имя")) == QStringLiteral("Имя"), "tray: ключ и имя записи");
                check(Taskbar::defaults().size() == 8 && Settings().taskbarTrayHidden.isEmpty(), "tray: умолчания не затронуты");
                // Максимум значков: умолчание — все (span 0, потолок AutoMax); число ограничивает; сверх — в «Скрытые значки»
                check(plan(14, 0, 0, false).size() == 14 && plan(14, 0, 0, false)[13].app == 13 && plan(14, 0, 0, false).last().app == 13, "tray: span 0 — на острове все 14 значков, шеврона нет");
                check(plan(30, 0, 0, false).size() == TaskbarTray::AutoMax && plan(30, 1, 0, false).size() == TaskbarTray::AutoMax + 1 && plan(14, 3, 0, true).size() == 11 + 1 + 3, "tray: span 0 — не больше AutoMax; раскрытые свёрнутые тоже");
                check(plan(14, 0, 8, false).size() == 8 && width(plan(14, 0, 0, false)) == 14 * (Cell + Gap) - Gap + 2 * Pad && width(plan(14, 1, 0, false)) == 13 * (Cell + Gap) + ChevW + 2 * Pad,
                      "tray: число в span по-прежнему ограничивает; ширина острова с 14 значками");
                const Taskbar::Kind* tk = Taskbar::kind(QStringLiteral("tray"));
                const QList<int> ch = tk ? Taskbar::spanChoices(*tk, 7) : QList<int>();
                check(!ch.isEmpty() && ch.first() == 0 && ch.contains(24) && ch.contains(7) && std::is_sorted(ch.cbegin(), ch.cend()), "tray: варианты максимума — «Все», числа, текущее нестандартное");
                check(tk && Taskbar::spanChoices(*tk, 0, true).first() == 0 && Taskbar::spanChoices(*Taskbar::kind(QStringLiteral("clock")), 2) == QList<int>({2, 3}), "tray: короткий список для каталога; у других видов min..max");
                // Миграция: сохранённое «8» (прежнее умолчание) становится «все» один раз
                QList<TaskbarItem> mi{{QStringLiteral("t"), QStringLiteral("tray"), 8}, {QStringLiteral("p"), QStringLiteral("player"), 8}};
                Taskbar::migrateTrayMax(mi);
                QList<TaskbarItem> mj{{QStringLiteral("t"), QStringLiteral("tray"), 6}};
                Taskbar::migrateTrayMax(mj);
                check(mi[0].span == 0 && mi[1].span == 8 && mj[0].span == 6, "tray: миграция меняет только «8» у трея");
            }
            {
                // Файл настроек во временной папке (STARTMENU_SETTINGS_FILE): настоящий settings.json не трогаем
                QTemporaryDir tmp;
                check(tmp.isValid(), "tray: временная папка");
                const QString file = QDir::toNativeSeparators(tmp.filePath(QStringLiteral("settings.json")));
                qputenv("STARTMENU_SETTINGS_FILE", file.toUtf8());
                const auto writeRaw = [&file](const QByteArray& json) {
                    QFile f(file);
                    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                        f.write(json);
                };
                const QStringList fourteen = [] {
                    QStringList l;
                    for (int k = 0; k < 14; ++k)
                        l << QStringLiteral("c:/apps/app%1.exe").arg(k);
                    return l;
                }();
                // Причина «свёрнутые заполняются сами»: save() переписывал файл целиком, в том числе списки трея из памяти.
                // Процесс со старой копией (окно настроек, меню «наготове») возвращал в файл уже сброшенные 14 значков.
                Settings& g = Settings::get();
                g.load();
                g.save();
                check(Settings::editTray([&fourteen](Settings& st) {
                          st.taskbarTrayHidden = fourteen;
                          st.taskbarTrayGone = {QStringLiteral("c:/apps/gone1.exe"), QStringLiteral("c:/apps/gone2.exe")};
                          for (const QString& k : fourteen)
                              st.taskbarTrayKnown << k + QStringLiteral("|App");
                      }, false), "tray: editTray записал списки");
                Settings stale; // «другой процесс»: прочитал файл, пока списки были полными
                stale.load();
                check(stale.taskbarTrayHidden.size() == 14 && stale.taskbarTrayKnown.size() == 14, "tray: копия прочитала 14 свёрнутых и 14 запомненных");
                check(stale.taskbarTrayGone.size() == 2, "tray: копия прочитала 2 скрытых полностью");
                writeRaw("{\"taskbarMode\": 1}"); // сброс списков руками (скрипт): без сигнала процессам
                stale.taskbarMode = 2;
                stale.save(); // устаревшая копия сохраняет что-то своё
                Settings fresh;
                fresh.load();
                {
                    writeRaw("{\"taskbarAttention\": 2}");
                    Settings read;
                    read.load();
                    const bool loaded = read.taskbarAttention == 2;
                    read.taskbarAttention = 1;
                    read.save();
                    Settings again;
                    again.load();
                    check(loaded && again.taskbarAttention == 1, "настройки: «Привлекать внимание» пишется и читается");
                    writeRaw("{\"taskbarAttention\": 9}");
                    again.load();
                    check(again.taskbarAttention == 2, "настройки: «Привлекать внимание» вне 0…2 — к границе");
                }
                check(fresh.taskbarTrayHidden.isEmpty() && fresh.taskbarTrayKnown.isEmpty() && fresh.taskbarTrayGone.isEmpty(),
                      "tray: save() устаревшей копии не возвращает сброшенные списки (было: все 14 снова свёрнуты; то же для «скрыть полностью»)");
                check(fresh.taskbarMode == 2, "tray: остальные поля save() по-прежнему пишет");
                // Обратное: свёрнутое, пока у другого процесса копия пустая, не теряется его save()
                Settings::editTray([](Settings& st) { st.taskbarTrayHidden = {QStringLiteral("c:/apps/app3.exe")}; }, false);
                Settings empty;
                empty.load();
                Settings::editTray([](Settings& st) { st.taskbarTrayHidden << QStringLiteral("c:/apps/app5.exe"); st.taskbarTrayGone << QStringLiteral("c:/apps/gone9.exe"); }, false);
                empty.taskbarCalWeeks = true;
                empty.save();
                fresh.load();
                check(fresh.taskbarTrayGone == QStringList{QStringLiteral("c:/apps/gone9.exe")}, "tray: save() не стирает «скрытое полностью», добавленное другим процессом");
                check(fresh.taskbarTrayHidden == QStringList({QStringLiteral("c:/apps/app3.exe"), QStringLiteral("c:/apps/app5.exe")}) && fresh.taskbarCalWeeks,
                      "tray: save() не стирает свёрнутое, добавленное другим процессом");
                {
                    // Gone сильнее Hidden и при записи: ключ из обоих списков остаётся только в Gone; editTray(Gone-ключ) снимает его со свёрнутых
                    Settings::editTray([](Settings& st) { st.taskbarTrayGone << QStringLiteral("c:/apps/app5.exe"); }, false);
                    fresh.load();
                    check(fresh.taskbarTrayGone.contains(QStringLiteral("c:/apps/app5.exe")) && !fresh.taskbarTrayHidden.contains(QStringLiteral("c:/apps/app5.exe"))
                              && fresh.taskbarTrayHidden == QStringList{QStringLiteral("c:/apps/app3.exe")},
                          "tray: editTray убирает скрытый полностью ключ из свёрнутых");
                    Settings::editTray([](Settings& st) { st.taskbarTrayGone.clear(); }, false);
                    fresh.load();
                    check(fresh.taskbarTrayGone.isEmpty(), "tray: возврат из «скрытых полностью» записан");
                    Settings::editTray([](Settings& st) { st.taskbarTrayGone << QStringLiteral("c:/apps/gone9.exe"); }, false); // обратно, для проверок ниже
                }
                // Файл правят снаружи: процесс подхватывает списки (reloadTray), не затирает их своей копией
                QThread::msleep(40);
                writeRaw("{\"taskbarTrayHidden\": [\"C:\\\\Apps\\\\B.exe\"], \"taskbarTrayGone\": [\"C:\\\\Apps\\\\G.exe\"]}");
                Settings::reloadTray();
                check(Settings::get().taskbarTrayHidden == QStringList({QStringLiteral("c:/apps/b.exe")}) && Settings::get().taskbarTrayGone == QStringList({QStringLiteral("c:/apps/g.exe")}),
                      "tray: reloadTray читает списки из изменённого файла");
                Settings::get().save();
                fresh.load();
                check(fresh.taskbarTrayHidden == QStringList({QStringLiteral("c:/apps/b.exe")}) && fresh.taskbarTrayGone == QStringList({QStringLiteral("c:/apps/g.exe")}),
                      "tray: save() после reloadTray оставляет списки как в файле");
                {
                    const Settings keep = Settings::get();
                    TaskbarWindow bw(true);
                    for (const QString& e : bw.selfTestBackground())
                        check(false, qPrintable(e));
                    for (const QString& e : bw.selfTestExtras()) // здесь же: settings.json временный
                        check(false, qPrintable(e));
                    for (const QString& e : bw.selfTestIsles())
                        check(false, qPrintable(e));
                    for (const QString& e : bw.selfTestRow()) // перестановка значков и закрепление броском
                        check(false, qPrintable(e));
                    for (const QString& e : bw.selfTestFit())
                        check(false, qPrintable(e));
                    for (const QString& e : bw.selfTestUndo())
                        check(false, qPrintable(e));
                    {
                        IconCache icons;
                        Workspace ws(&icons);
                        for (const QString& e : ws.selfTestBackground())
                            check(false, qPrintable(e));
                    }
                    for (const QString& e : PlayerSpill::selfTest())
                        check(false, qPrintable(e));
                    for (const QString& e : TaskbarPicker::selfTest(&bw))
                        check(false, qPrintable(e));
                    Settings::get() = keep;
                    Settings::get().apply();
                }
                // Миграция максимума: файл со старым «до 8» — один раз «все»; с флагом — число сохраняется
                writeRaw("{\"taskbarItems\": [{\"id\": \"tray\", \"w\": \"tray\", \"span\": 8}, {\"id\": \"clock\", \"w\": \"clock\", \"span\": 2}]}");
                Settings mig;
                mig.load();
                const auto trayOf = [](const Settings& s) {
                    for (const TaskbarItem& it : s.taskbarItems)
                        if (it.widgetId == QLatin1String("tray"))
                            return it.span;
                    return -1;
                };
                check(trayOf(mig) == 0 && mig.taskbarTrayMaxV2, "tray: сохранённое 8 один раз стало «все»");
                mig.save();
                Settings again;
                again.load();
                check(trayOf(again) == 0 && again.taskbarTrayMaxV2, "tray: флаг записан, значение прежнее");
                writeRaw("{\"taskbarTrayMaxV2\": true, \"taskbarItems\": [{\"id\": \"tray\", \"w\": \"tray\", \"span\": 8}]}");
                Settings manual;
                manual.load();
                check(trayOf(manual) == 8, "tray: после миграции выбранное вручную 8 сохраняется");
                {
                    // Свободные положения островов: старый список без положений, запись и чтение, испорченные значения
                    writeRaw("{\"taskbarItems\": [{\"id\": \"clock\", \"w\": \"clock\", \"span\": 2, \"edge\": 2}, {\"id\": \"lang\", \"w\": \"lang\"}]}");
                    Settings old;
                    old.load();
                    check(old.taskbarItems.size() >= 2 && std::all_of(old.taskbarItems.cbegin(), old.taskbarItems.cend(), [](const TaskbarItem& e) { return e.anchor == 0 && e.dx == 0; }),
                          "положения: в старом списке без dx/anc положений нет");
                    writeRaw("{\"taskbarFreeV2\": true, \"taskbarItems\": [{\"id\": \"clock\", \"w\": \"clock\", \"span\": 2, \"edge\": 2, \"dx\": -120, \"anc\": 3}, {\"id\": \"lang\", \"w\": \"lang\", \"dx\": 5, \"anc\": 9}]}");
                    Settings fp;
                    fp.load();
                    const auto itemOf = [](const Settings& st, const char* id) {
                        for (const TaskbarItem& e : st.taskbarItems)
                            if (e.instanceId == QLatin1String(id))
                                return e;
                        return TaskbarItem{};
                    };
                    check(itemOf(fp, "clock").anchor == 3 && itemOf(fp, "clock").dx == -120, "положения: dx и anc читаются из файла");
                    check(itemOf(fp, "lang").anchor == 0 && itemOf(fp, "lang").dx == 0, "положения: испорченный anc сбрасывается");
                    fp.save();
                    Settings fp2;
                    fp2.load();
                    check(itemOf(fp2, "clock").anchor == 3 && itemOf(fp2, "clock").dx == -120 && itemOf(fp2, "lang").anchor == 0, "положения: запись и чтение сохраняют якорь и смещение");
                    check(Taskbar::sanitize(fp2.taskbarItems, true) == fp2.taskbarItems, "положения: sanitize не трогает правильные положения");
                    // Новые якоря у дока (4 — левый край дока, 5 — правый) пишутся и читаются; старый файл без флага один раз очищается
                    writeRaw("{\"taskbarFreeV2\": true, \"taskbarItems\": [{\"id\": \"clock\", \"w\": \"clock\", \"span\": 2, \"edge\": 2, \"dx\": 8, \"anc\": 4}, {\"id\": \"lang\", \"w\": \"lang\", \"dx\": 8, \"anc\": 5}]}");
                    Settings dk;
                    dk.load();
                    check(itemOf(dk, "clock").anchor == 4 && itemOf(dk, "clock").dx == 8 && itemOf(dk, "lang").anchor == 5 && dk.taskbarFreeV2, "положения: якоря у дока читаются");
                    dk.save();
                    Settings dk2;
                    dk2.load();
                    check(itemOf(dk2, "clock").anchor == 4 && itemOf(dk2, "lang").anchor == 5 && dk2.taskbarFreeV2, "положения: якоря у дока пишутся и флаг сохраняется");
                    writeRaw("{\"taskbarItems\": [{\"id\": \"clock\", \"w\": \"clock\", \"span\": 2, \"edge\": 2, \"dx\": -120, \"anc\": 3}, {\"id\": \"lang\", \"w\": \"lang\", \"dx\": 221, \"anc\": 2}]}");
                    Settings mg;
                    mg.load();
                    check(mg.taskbarFreeV2 && itemOf(mg, "clock").anchor == 0 && itemOf(mg, "clock").dx == 0 && itemOf(mg, "lang").anchor == 0 && itemOf(mg, "lang").dx == 0,
                          "положения: файл без флага — прежние якоря один раз очищены");
                    check(itemOf(mg, "clock").span == 2 && itemOf(mg, "clock").edge == 2, "положения: очистка не трогает ширину и группу");
                    mg.save();
                    writeRaw("{\"taskbarFreeV2\": true, \"taskbarItems\": [{\"id\": \"clock\", \"w\": \"clock\", \"span\": 2, \"edge\": 2, \"dx\": -120, \"anc\": 3}]}");
                    Settings after;
                    after.load();
                    check(itemOf(after, "clock").anchor == 3, "положения: с флагом новые якоря сохраняются (очистка — один раз)");
                }
                {
                    // Единые виджеты: миграция cpu/ram/gpu -> sysmon, claude/chatgpt -> ailimits, codexlimits -> claudelimits; копия файла до неё
                    const QString backup = QFileInfo(file).absolutePath() + QStringLiteral("/settings.before-widgets.json");
                    QFile::remove(backup);
                    const QByteArray raw = R"({"taskbarItems":[{"id":"cpu","w":"cpu","span":1,"edge":1,"dx":40,"anc":1},{"id":"lang","w":"lang","span":1,"edge":2},)"
                                           R"({"id":"ram","w":"ram","span":1,"edge":1},{"id":"gpu","w":"gpu","span":1,"edge":1},)"
                                           R"({"id":"claude","w":"claude","span":5,"edge":2,"join":0},{"id":"chatgpt","w":"chatgpt","span":4,"edge":2},{"id":"clock","w":"clock","span":2,"edge":2}],)"
                                           R"("taskbarFreeV2":true,"taskbarTrayAdded":true,"limitsConsent":false,"widgets":{"codexlimits":{"mode":2,"w":300},"geminilimits":{"mode":1}}})";
                    writeRaw(raw);
                    const auto widsOf = [](const Settings& st) {
                        QStringList l;
                        for (const TaskbarItem& e : st.taskbarItems)
                            l << e.widgetId;
                        return l;
                    };
                    Settings u;
                    u.load();
                    const QStringList want{QStringLiteral("sysmon"), QStringLiteral("lang"), QStringLiteral("ailimits"), QStringLiteral("clock")};
                    check(widsOf(u) == want, "виджеты: cpu+ram+gpu -> один sysmon на месте первого, claude+chatgpt -> один ailimits");
                    check(u.taskbarItems.size() == 4 && u.taskbarItems[0].edge == 1 && u.taskbarItems[0].anchor == 1 && u.taskbarItems[0].dx == 40 && u.taskbarItems[0].span == 1,
                          "виджеты: sysmon берёт группу, положение и ширину первого метра");
                    check(u.taskbarItems.size() == 4 && u.taskbarItems[2].span == 5 && u.taskbarItems[2].join == 0 && u.taskbarItems[2].edge == 2, "виджеты: ailimits — ширина и остров от claude");
                    check(u.sysmonMetrics == 7 && u.limitsServices == 3, "виджеты: маски по составу (ЦП+ОЗУ+ГП = 7, Claude+ChatGPT = 3)");
                    const WidgetCfg& clw = u.widgetCfg(QStringLiteral("claudelimits"));
                    check(clw.mode == 2 && clw.size.width() == 300 && u.widgetCfg(QStringLiteral("codexlimits")).id.isEmpty() && u.widgetCfg(QStringLiteral("geminilimits")).id.isEmpty(),
                          "виджеты: включённый только codexlimits -> claudelimits с его местом и размером; codex и gemini убраны");
                    check(!u.limitsConsent && u.widgetsUnifiedV1, "виджеты: согласие не выдаётся само, флаг миграции стоит");
                    check(!QFile::exists(backup), "виджеты: чтение файла копию не делает (и файл не трогает)");
                    Settings u2; // повторная загрузка того же файла (до записи) — тот же итог
                    u2.load();
                    check(widsOf(u2) == want && u2.sysmonMetrics == 7 && u2.limitsServices == 3 && u2.widgetCfg(QStringLiteral("claudelimits")).mode == 2, "виджеты: повторная загрузка даёт то же");
                    u.save();
                    {
                        QFile b(backup);
                        check(b.open(QIODevice::ReadOnly) && b.readAll() == raw, "виджеты: первая запись сделала копию settings.before-widgets.json — файл до миграции");
                    }
                    Settings u3;
                    u3.load();
                    check(widsOf(u3) == want && u3.sysmonMetrics == 7 && u3.limitsServices == 3 && u3.widgetsUnifiedV1, "виджеты: после записи — то же, флаг в файле");
                    check(Taskbar::unifyItems(u3.taskbarItems) == u3.taskbarItems && Taskbar::sanitize(u3.taskbarItems, true) == u3.taskbarItems, "виджеты: повтор миграции ничего не меняет");
                    writeRaw(R"({"taskbarItems":[{"id":"c","w":"cpu"}]})"); // старый файл снова (например, после отката версии)
                    Settings u4;
                    u4.load();
                    u4.save();
                    QFile b2(backup);
                    check(b2.open(QIODevice::ReadOnly) && b2.readAll() == raw, "виджеты: копия до миграции не перезаписывается");
                    // Флаг уже стоит: маска не пересчитывается, старый вид из импорта всё равно становится sysmon
                    writeRaw(R"({"taskbarTrayAdded":true,"widgetsUnifiedV1":true,"sysmonMetrics":8,"limitsServices":2,"taskbarItems":[{"id":"c","w":"cpu"},{"id":"s","w":"storage","span":3}]})");
                    Settings u5;
                    u5.load();
                    check(widsOf(u5) == QStringList{QStringLiteral("sysmon")} && u5.taskbarItems[0].span == 1 && u5.sysmonMetrics == 8 && u5.limitsServices == 2, "виджеты: с флагом маски из файла, cpu+storage -> один sysmon");
                    check(Taskbar::unifyItems({{QStringLiteral("s"), QStringLiteral("storage"), 3}})[0].span == 3, "виджеты: только «Диск» шириной 3 -> sysmon шириной 3");
                    // «Диск» (span 3) и старый monitor -> sysmon, маска 11; согласие, данное раньше, остаётся
                    writeRaw(R"({"taskbarTrayAdded":true,"limitsConsent":true,"taskbarItems":[{"id":"s","w":"storage","span":3},{"id":"m","w":"monitor"}],"widgets":{"claudelimits":{"mode":1},"codexlimits":{"mode":3}}})");
                    Settings u6;
                    u6.load();
                    check(u6.taskbarItems.size() == 1 && u6.taskbarItems[0].span == 1 && u6.sysmonMetrics == (8 | 1 | 2), "виджеты: диск и старый monitor -> sysmon (ширина по ЦП/ОЗУ), маска 11");
                    check(u6.limitsConsent && u6.widgetCfg(QStringLiteral("claudelimits")).mode == 1 && u6.limitsServices == 3, "виджеты: оба лимита в меню -> claudelimits остаётся своим, сервисы 3, согласие на месте");
                    // Меню без панели: «Монитор» в меню показывал все строки — маска 15; ничего нет — по умолчанию
                    writeRaw(R"({"widgets":{"sysmon":{"mode":2}}})");
                    Settings u7;
                    u7.load();
                    check(u7.sysmonMetrics == 15 && u7.limitsServices == 1, "виджеты: монитор только в меню -> 15, лимиты по умолчанию 1");
                    check(Settings::limitsUsedBefore(QJsonDocument::fromJson(R"({"taskbarItems":[{"id":"a","w":"ailimits"}]})").object(), false), "limitsUsedBefore: ailimits на панели — да");
                    // Каталог: где стоит и как переставить
                    Settings cs;
                    cs.taskbarItems = Taskbar::sanitize(Taskbar::defaults(), true);
                    cs.taskbarItemsSet = true;
                    check(WidgetCatalog::all().size() == 5 && WidgetCatalog::byKind(QStringLiteral("sysmon")) && WidgetCatalog::byMenuId(QStringLiteral("claudelimits"))
                              && WidgetCatalog::byMenuId(QStringLiteral("claudelimits"))->uid == QLatin1String("ailimits"), "каталог: 5 единых виджета, поиск по виду и id меню");
                    check(WidgetCatalog::placement(cs, QStringLiteral("monitor")) == 0, "каталог: монитора нет нигде");
                    WidgetCatalog::setPlacement(cs, QStringLiteral("monitor"), WidgetCatalog::Menu | WidgetCatalog::Panel);
                    check(WidgetCatalog::placement(cs, QStringLiteral("monitor")) == 3 && cs.widgetCfg(QStringLiteral("sysmon")).mode == WidgetCatalog::DefaultMenuMode,
                          "каталог: в оба места — режим меню по умолчанию и элемент на панели");
                    WidgetCatalog::setPlacement(cs, QStringLiteral("mic"), WidgetCatalog::Panel);
                    int micAt = -1, clockAt = -1;
                    for (int k = 0; k < cs.taskbarItems.size(); ++k)
                    {
                        if (cs.taskbarItems[k].widgetId == QLatin1String("mic"))
                            micAt = k;
                        if (cs.taskbarItems[k].widgetId == QLatin1String("clock"))
                            clockAt = k;
                    }
                    check(micAt >= 0 && clockAt == micAt + 1, "каталог: микрофон встаёт перед часами");
                    WidgetCatalog::setPlacement(cs, QStringLiteral("monitor"), WidgetCatalog::Menu);
                    check(WidgetCatalog::placement(cs, QStringLiteral("monitor")) == WidgetCatalog::Menu, "каталог: убрать с панели, оставить в меню");
                    WidgetCatalog::setPlacement(cs, QStringLiteral("monitor"), 0);
                    check(WidgetCatalog::placement(cs, QStringLiteral("monitor")) == 0 && !WidgetCatalog::setPlacement(cs, QStringLiteral("nope"), 1), "каталог: выключить везде; неизвестный uid — false");
                    // Плитки меню: codexlimits -> claudelimits; при наличии claudelimits лишняя убирается
                    Config& cfg = Config::instance();
                    const QString items = QFileInfo(file).absolutePath() + QStringLiteral("/items.json");
                    cfg.setFileOverride(items);
                    cfg.load();
                    cfg.insertWidgetDefault(QStringLiteral("codexlimits"), QSize(4, 2));
                    cfg.save();
                    cfg.load();
                    check(cfg.findWidget(QStringLiteral("claudelimits")).valid() && !cfg.findWidget(QStringLiteral("codexlimits")).valid(), "плитки: codexlimits -> claudelimits");
                    cfg.insertWidgetDefault(QStringLiteral("codexlimits"), QSize(4, 2));
                    cfg.save();
                    cfg.load();
                    int n = 0;
                    for (const Layout& l : cfg.layouts())
                        for (const Group& grp : l.groups)
                            for (const Tab& tb : grp.tabs)
                                for (const Tile& tl : tb.tiles)
                                    n += tl.widget == QLatin1String("claudelimits") || tl.widget == QLatin1String("codexlimits") ? 1 : 0;
                    check(n == 1, "плитки: дубль лимитов убран");
                    check(QFile::exists(QFileInfo(file).absolutePath() + QStringLiteral("/items.before-widgets.json")), "плитки: запись после переименования сделала копию items.before-widgets.json");
                    cfg.setFileOverride(QString());
                }
                qunsetenv("STARTMENU_SETTINGS_FILE");
            }
            {
                // Новые кнопки панели, профили, выбор родных панелей для скрытия, выбор пути правого клика по значку
                for (const char* id : {"taskview", "desktop", "power"})
                {
                    const Taskbar::Kind* k = Taskbar::kind(QLatin1String(id));
                    check(k && k->minSpan == 1 && k->maxSpan == 1 && !k->multi, "кнопки: вид есть, размер фиксирован");
                    check(!std::any_of(def.cbegin(), def.cend(), [id](const TaskbarItem& e) { return e.widgetId == QLatin1String(id); }), "кнопки: не входят в умолчание");
                    const auto one = Taskbar::sanitize({{QStringLiteral("x"), QLatin1String(id), 3}}, true);
                    check(one.size() == 1 && one[0].span == 1, "кнопки: сохраняются в списке, лишняя ширина исправляется");
                    const auto twice = Taskbar::sanitize({{QStringLiteral("x"), QLatin1String(id), 1}, {QStringLiteral("y"), QLatin1String(id), 1}}, true);
                    check(twice.size() == 1, "кнопки: повторная копия убирается");
                }
                check(Taskbar::presetCount() == 3, "профили: три");
                check(Taskbar::preset(1) == def && Taskbar::presetOf(def) == 1, "профили: «Обычный» — это defaults()");
                const auto minimal = Taskbar::preset(0), full = Taskbar::preset(2);
                check(minimal.size() == 3 && minimal[0].widgetId == QLatin1String("start") && minimal[1].widgetId == QLatin1String("apps") && minimal[2].widgetId == QLatin1String("clock"),
                      "профили: «Минимум» — Пуск, программы, часы");
                const auto has = [](const QList<TaskbarItem>& l, const char* id) {
                    return std::any_of(l.cbegin(), l.cend(), [id](const TaskbarItem& e) { return e.widgetId == QLatin1String(id); });
                };
                check(has(full, "player") && has(full, "sysmon") && has(full, "tray") && has(full, "ailimits") && has(full, "taskview") && has(full, "desktop") && has(full, "power"),
                      "профили: «Полный» — плеер, метрики, трей, лимиты и все три кнопки");
                check(has(full, "search") && !has(def, "search") && !has(minimal, "search"), "профили: «Поиск» только в «Полном»");
                bool stable = true;
                for (int n = 0; n < Taskbar::presetCount(); ++n)
                    stable = stable && Taskbar::sanitize(Taskbar::preset(n), true) == Taskbar::preset(n) && Taskbar::presetOf(Taskbar::preset(n)) == n && !Taskbar::presetTitle(n).isEmpty();
                check(stable, "профили: sanitize ничего не меняет, presetOf узнаёт каждый, названия есть");
                check(Taskbar::presetOf({}) == -1 && Taskbar::presetOf({{QStringLiteral("c"), QStringLiteral("clock"), 2}}) == -1 && Taskbar::preset(7) == def, "профили: свой набор — -1, вне диапазона — умолчание");
                {
                    QTemporaryDir tmp;
                    qputenv("STARTMENU_SETTINGS_FILE", QDir::toNativeSeparators(tmp.filePath(QStringLiteral("settings.json"))).toUtf8());
                    Taskbar::applyPreset(0);
                    Settings back;
                    back.load();
                    check(back.taskbarItemsSet && Taskbar::presetOf(back.taskbarItems) == 0, "профили: applyPreset пишет набор в файл настроек");
                    Taskbar::applyPreset(2);
                    back.load();
                    check(Taskbar::presetOf(back.taskbarItems) == 2, "профили: applyPreset(2) заменяет прежний набор");
                    qunsetenv("STARTMENU_SETTINGS_FILE");
                }
                // Родные панели: основная прячется всегда, вторичная — только на мониторе с нашей панелью
                const QList<quintptr> mons = {10, 20, 30};
                check(NativeTaskbar::panelsToHide(mons, {10}) == QList<int>{0}, "мониторы: наша панель на основном — вторичные остаются");
                check(NativeTaskbar::panelsToHide(mons, {10, 30}) == (QList<int>{0, 2}), "мониторы: наша панель на 1-м и 3-м — прячем основную и 3-ю");
                check(NativeTaskbar::panelsToHide(mons, {}) == QList<int>{0}, "мониторы: список наших пуст — только основная");
                check(NativeTaskbar::panelsToHide({}, {10}).isEmpty() && NativeTaskbar::panelsToHide({10}, {99}) == QList<int>{0}, "мониторы: пустой список панелей; основная — безусловно");
                // Чьи окна показывает панель
                check(PanelScreen::showsWindow(0, true, false, false) && PanelScreen::showsWindow(0, false, false, false), "мониторы: «все везде» — окна видны на обеих панелях");
                check(PanelScreen::showsWindow(1, false, false, false) && !PanelScreen::showsWindow(1, true, false, false) && PanelScreen::showsWindow(1, true, true, false), "мониторы: основная показывает все, вторая — только свои");
                check(!PanelScreen::showsWindow(2, false, false, false) && PanelScreen::showsWindow(2, false, true, false), "мониторы: «только свои» действует и на основной");
                check(PanelScreen::showsWindow(2, false, false, true) && !PanelScreen::showsWindow(2, true, false, true), "мониторы: окно с отключённого монитора достаётся основной панели");
                {
                    // Состав второй панели живёт отдельно и не портит основной
                    QTemporaryDir tmp;
                    qputenv("STARTMENU_SETTINGS_FILE", QDir::toNativeSeparators(tmp.filePath(QStringLiteral("settings.json"))).toUtf8());
                    Settings a;
                    a.load();
                    a.taskbarEnabled = true;
                    a.taskbarScreens = 3;
                    a.taskbarItems = Taskbar::sanitize(Taskbar::preset(0, false), true);
                    a.taskbarItemsSet = true;
                    a.save();
                    const auto mainItems = a.taskbarItems;
                    Settings::secondPanel = true;
                    Settings b;
                    b.load();
                    check(b.taskbarItems == Taskbar::defaults2() && b.taskbarItems2 == mainItems, "второй монитор: свой состав, без «Пуска»");
                    b.taskbarItems.removeLast();
                    b.taskbarItemsSet = true;
                    b.save();
                    const auto own = b.taskbarItems;
                    Settings::secondPanel = false;
                    Settings c;
                    c.load();
                    check(c.taskbarItems == mainItems && c.taskbarItems2 == own && c.taskbarItems2Set, "второй монитор: правка своего состава не трогает основной");
                    c.taskbarSide = 2;
                    c.save();
                    c.taskbarSide = 0;
                    c.load();
                    c.taskbarSide = 0;
                    c.save();
                    Settings::secondPanel = true;
                    b.load();
                    check(b.taskbarItems.size() == own.size() && b.taskbarItems.first().widgetId == own.first().widgetId, "второй монитор: состав пережил смену стороны");
                    b.taskbarScreens = 1;
                    b.save();
                    b.load();
                    check(b.taskbarItems.size() == mainItems.size(), "второй монитор: повтор берёт основной состав");
                    Settings::secondPanel = false;
                    qunsetenv("STARTMENU_SETTINGS_FILE");
                }
                // Правый клик по значку
                TrayApp nat, reg, ours;
                nat.native = true;
                ours.ours = true;
                using RC = TrayRightClick;
                check(chooseTrayRightClick(nat, false, true, true) == RC::Native, "правый клик: родной значок — клик приложению");
                check(chooseTrayRightClick(nat, true, true, true) == RC::OurMenu, "правый клик: Shift — наше меню");
                check(chooseTrayRightClick(ours, false, true, true) == RC::OurMenu && chooseTrayRightClick(ours, false, false, false) == RC::OurMenu, "правый клик: наш значок — наше меню");
                check(chooseTrayRightClick(reg, false, true, true) == RC::ProbeWait, "правый клик: значок реестра — рассылка и ожидание родного");
                check(chooseTrayRightClick(reg, false, true, false) == RC::ProbeNow, "правый клик: рассылка была недавно — только проверка");
                check(chooseTrayRightClick(reg, false, false, true) == RC::Unavailable, "правый клик: приёмника нет — наше меню с пометкой");
                check(chooseTrayRightClick(reg, true, true, true) == RC::OurMenu, "правый клик: Shift и у значка реестра — наше меню без пометки");
                for (const QString& e : TrayHost::memorySelfTest())
                    check(false, qPrintable(e));
                TrayHostIcon hi, hid, nocb;
                hi.hwnd = 5;
                hi.callback = 0x401;
                hi.exe = QStringLiteral("C:\\Apps\\Curse.exe");
                hid = hi;
                hid.hidden = true;
                nocb = hi;
                nocb.callback = 0;
                const QString key = QStringLiteral("c:/apps/curse.exe");
                check(findHostIconByExe({hi}, key) != nullptr, "правый клик: родной значок того же exe находится");
                check(findHostIconByExe({hid}, key) == nullptr && findHostIconByExe({nocb}, key) == nullptr && findHostIconByExe({hi}, QString()) == nullptr
                          && findHostIconByExe({hi}, QStringLiteral("c:/apps/other.exe")) == nullptr,
                      "правый клик: спрятанный, без обратного вызова, чужой exe и пустой ключ не подходят");
                check(chooseTrayRightClick(reg, false, true, true, true) == RC::ProbeNow && chooseTrayRightClick(nat, false, true, true, true) == RC::Native,
                      "правый клик: известное приложение (NVIDIA) — без рассылки и ожидания; родной значок — по-прежнему приложению");
                // Значки, до которых родным путём не достучаться (TrayActions)
                {
                    using namespace TrayActions;
                    const QString pf = QStringLiteral("C:\\Program Files");
                    const QString nvApp = QStringLiteral("shell:AppsFolder\\com.nvidia.nvapp");
                    const QString nvExe = pf + QStringLiteral("\\NVIDIA Corporation\\NVIDIA App\\CEF\\NVIDIA App.exe");
                    const auto all = [](const QString&) { return true; };
                    const auto none = [](const QString&) { return false; };
                    const auto onlyExe = [&nvExe](const QString& t) { return t == nvExe; };
                    const QList<Action> nv = knownActionsFor(QStringLiteral("nvcontainer.exe"), pf, all);
                    check(nv.size() == 1 && nv.first().target == nvApp && knownActionsFor(QStringLiteral("nvdisplay.container.exe"), pf, all).size() == 1,
                          "трей: значок «Настройки NVIDIA» (nvcontainer и NVDisplay.Container) — NVIDIA App");
                    check(knownActionsFor(QStringLiteral("nvcontainer.exe"), pf, onlyExe).value(0).target == nvExe, "трей: нет записи в AppsFolder — NVIDIA App по пути exe");
                    check(knownActionsFor(QStringLiteral("nvcontainer.exe"), pf, none).isEmpty() && knownActionsFor(QStringLiteral("discord.exe"), pf, all).isEmpty(),
                          "трей: не установлено или незнакомое приложение — действий нет");
                    check(knownActionsFor(QStringLiteral("gcc.exe"), pf, all).value(0).target == pf + QStringLiteral("\\GIGABYTE\\Control Center\\LaunchGCC.exe")
                              && knownActionsFor(QStringLiteral("radeonsoftware.exe"), pf, all).value(0).target == QStringLiteral("shell:AppsFolder\\CNEventWindowClass"),
                          "трей: GIGABYTE Control Center и AMD Software — как ярлыки в «Пуске»");
                    check(chooseTrayLeftClick(true, true, true) == LeftClick::Window && chooseTrayLeftClick(false, true, true) == LeftClick::Known,
                          "трей ЛКМ: окно приложения вперёд; иначе известное действие");
                    check(chooseTrayLeftClick(false, false, true) == LeftClick::Menu && chooseTrayLeftClick(false, false, false) == LeftClick::Launch,
                          "трей ЛКМ: фоновый процесс без окна — меню значка, а не повторный запуск; обычное приложение — запуск");
                    check(isAppWindow(WS_OVERLAPPEDWINDOW, 0, true, false, false) && isAppWindow(WS_POPUP, 0, false, false, true),
                          "трей ЛКМ: скрытое главное окно и видимое окно — окна приложения");
                    check(!isAppWindow(WS_CLIPSIBLINGS | WS_CAPTION, WS_EX_WINDOWEDGE, true, false, false) && !isAppWindow(WS_POPUP | WS_CLIPSIBLINGS, 0, true, false, false)
                              && !isAppWindow(WS_OVERLAPPEDWINDOW, WS_EX_TOOLWINDOW, true, false, true) && !isAppWindow(WS_OVERLAPPEDWINDOW, 0, true, true, false),
                          "трей ЛКМ: окна-слушатели nvcontainer, инструментальные и скрытые с владельцем — не окна приложения");
                    check(integrityName(0x2000) == QLatin1String("medium") && integrityName(0x3000) == QLatin1String("high") && integrityName(0x4000) == QLatin1String("system")
                              && integrityName(0x1000) == QLatin1String("low"),
                          "трей: имена уровней целостности");
                    check(uipiBlocks(0x2000, 0x3000) && uipiBlocks(0x2000, 0x4000) && !uipiBlocks(0x2000, 0x2000) && !uipiBlocks(0x3000, 0x2000),
                          "трей: UIPI режет только сообщения процессу выше нашего уровня");
                    const QList<QPair<QString, QString>> dev = {{QStringLiteral("C:"), QStringLiteral("\\Device\\HarddiskVolume3")},
                                                                {QStringLiteral("D:"), QStringLiteral("\\Device\\HarddiskVolume30")}};
                    check(ntToDosPath(QStringLiteral("\\Device\\HarddiskVolume3\\Windows\\a.exe"), dev) == QLatin1String("C:\\Windows\\a.exe")
                              && ntToDosPath(QStringLiteral("\\Device\\HarddiskVolume30\\x.exe"), dev) == QLatin1String("D:\\x.exe")
                              && ntToDosPath(QStringLiteral("\\Device\\Mup\\srv\\x.exe"), dev).isEmpty(),
                          "трей: путь NT -> путь с буквой диска (Volume3 не путается с Volume30)");
                    const QString win = QStringLiteral("c:/windows/");
                    check(isScriptHost(QStringLiteral("c:/python314/python.exe")) && isScriptHost(QStringLiteral("c:/x/javaw.exe")) && !isScriptHost(QStringLiteral("c:/x/telegram.exe")),
                          "трей: запись Windows о скрипте не даёт мёртвого значка");
                    check(isSystemTrayExe(QStringLiteral("c:/windows/system32/securityhealthsystray.exe"), win)
                              && !isSystemTrayExe(QStringLiteral("c:/windows/system32/driverstore/filerepository/nv_dispi.inf_amd64_x/display.nvcontainer/nvdisplay.container.exe"), win)
                              && !isSystemTrayExe(QStringLiteral("c:/program files/app/a.exe"), win),
                          "трей: значки Windows скрыты, драйверы из DriverStore (NVIDIA) — нет");
                    const QList<TrayRecordInfo> recs = {{QStringLiteral("c:/program files/nvidia corporation/nvcontainer/nvcontainer.exe"), QStringLiteral("Настройки NVIDIA"), 1051, 100},
                                                        {QStringLiteral("c:/windows/system32/driverstore/x/nvdisplay.container.exe"), QStringLiteral("Настройки NVIDIA"), 1051, 200},
                                                        {QStringLiteral("c:/apps/a.exe"), QString(), 1, 50},
                                                        {QStringLiteral("c:/apps/b.exe"), QString(), 1, 60},
                                                        {QStringLiteral("c:/apps/c.exe"), QStringLiteral("Настройки NVIDIA"), 7, 10}};
                    const QHash<int, int> sup = supersededTrayRecords(recs);
                    check(sup.size() == 1 && sup.value(0, -1) == 1, "трей: старая запись значка NVIDIA (nvcontainer) уступает свежей (NVDisplay.Container); без подсказки и с другим UID — не трогаем");
                }
            }
            {
                // Календарь панели: смещение первого дня, число недель, високосный февраль, сдвиг месяцев
                using namespace FlyoutCal;
                const QDate feb24(2024, 2, 1); // четверг, 29 дней
                check(feb24.daysInMonth() == 29, "calendar: февраль 2024 високосный, 29 дней");
                check(firstOffset(feb24, 1) == 3 && firstOffset(feb24, 7) == 4, "calendar: 1 фев 2024 — смещение 3 (с понедельника) и 4 (с воскресенья)");
                check(weekRows(feb24, 1) == 5 && weekRows(feb24, 7) == 5, "calendar: февраль 2024 занимает 5 недель");
                check(gridStart(feb24, 1) == QDate(2024, 1, 29), "calendar: сетка февраля 2024 начинается с 29 января");
                const QDate feb26(2026, 2, 1); // воскресенье, 28 дней
                check(firstOffset(feb26, 1) == 6 && firstOffset(feb26, 7) == 0, "calendar: 1 фев 2026 (вс) — смещение 6 и 0");
                check(weekRows(feb26, 1) == 5 && weekRows(feb26, 7) == 4, "calendar: февраль 2026: 5 недель с понедельника, 4 с воскресенья");
                check(weekRows(QDate(2027, 2, 1), 1) == 4 && firstOffset(QDate(2027, 2, 1), 1) == 0, "calendar: февраль 2027 (пн, 28 дней) — ровно 4 недели");
                check(weekRows(QDate(2023, 7, 1), 1) == 6, "calendar: июль 2023 (сб, 31 день) — 6 недель");
                check(monthStart(QDate(2024, 1, 31), 1) == QDate(2024, 2, 1) && monthStart(QDate(2026, 12, 15), 1) == QDate(2027, 1, 1)
                          && monthStart(QDate(2026, 1, 20), -2) == QDate(2025, 11, 1) && monthStart(QDate(2026, 5, 9), 0) == QDate(2026, 5, 1),
                      "calendar: monthStart сдвигает на месяцы и переходит через год");
                bool fits = true;
                for (int y = 2020; y <= 2032; ++y)
                    for (int mo = 1; mo <= 12; ++mo)
                        for (int fd = 1; fd <= 7; ++fd)
                        {
                            const QDate f(y, mo, 1);
                            const int off = firstOffset(f, fd), rows = weekRows(f, fd);
                            fits = fits && off >= 0 && off <= 6 && rows >= 4 && rows <= 6 && off + f.daysInMonth() <= 42 && gridStart(f, fd).dayOfWeek() == fd;
                        }
                check(fits, "calendar: для любого месяца 2020…2032 и первого дня недели смещение 0…6, 4…6 недель, сетка начинается с первого дня недели");
            }
            {
                // Яркость мониторов: пересчёт, общий уровень, промолчавший монитор
                using ML = MonitorLight;
                check(ML::toPct(50, 100) == 50 && ML::toPct(255, 255) == 100 && ML::toPct(300, 255) == 100 && ML::toPct(5, 0) == -1, "яркость: значение монитора в проценты");
                bool round = true;
                for (const quint32 max : {100u, 255u, 1000u})
                    for (int k = 0; k <= 100; ++k)
                        round = round && ML::toPct(ML::toRaw(k, max), max) == k;
                check(round && ML::toRaw(150, 100) == 100 && ML::toRaw(-5, 100) == 0, "яркость: туда и обратно без потерь, за края не выходит");
                const QList<ML::Screen> was{{QStringLiteral("a"), QString(), 60}, {QStringLiteral("b"), QString(), 30}};
                check(ML::average(was) == 45 && ML::average({}) == -1, "яркость: общий уровень");
                const auto now = ML::merge(was, {{QStringLiteral("a"), QString(), -1}, {QStringLiteral("c"), QString(), -1}, {QStringLiteral("d"), QString(), 80}});
                check(now.size() == 2 && now[0].pct == 60 && now[1].key == QLatin1String("d"), "яркость: спящий монитор помним, немой не показываем, отключённый убираем");
                using SD = ScreenDim;
                check(SD::alphaOf(0) == 0 && SD::alphaOf(100) == 230 && SD::alphaOf(500) == 230 && SD::alphaOf(-3) == 0, "затемнение: не темнее 90 %");
                int rest = 0;
                check(SD::wheel(0, 40, -5, true, &rest) == 0 && rest == -5, "затемнение: пока монитор не на нуле, меняется монитор");
                check(SD::wheel(0, 0, -5, false, &rest) == 0 && rest == 0, "затемнение: с разгона в темноту не проваливаемся");
                check(SD::wheel(0, 0, -5, true, &rest) == 5 && rest == 0 && SD::wheel(0, 0, 5, true, &rest) == 0 && rest == 5, "затемнение: ниже нуля — темнее, выше — монитор");
                check(SD::wheel(3, 0, 5, true, &rest) == 0 && rest == 0 && SD::wheel(98, 0, -5, true, &rest) == 100, "затемнение: колесо вверх сначала снимает его");
            }
            {
                // Быстрая панель: состояние переключателей, режим полёта, список сетей
                using namespace SysControl;
                Snapshot a;
                a.wifi = {true, true};
                a.bt = {true, false};
                check(!airplaneOn(a), "quick: Wi-Fi включён — режим полёта выключен");
                a.wifi.on = false;
                check(airplaneOn(a), "quick: все радиомодули выключены — режим полёта включён");
                check(!airplaneOn(Snapshot{}), "quick: радиомодулей нет — режима полёта нет");
                Snapshot onlyBt;
                onlyBt.bt = {true, false};
                check(airplaneOn(onlyBt), "quick: есть только Bluetooth и он выключен — режим полёта включён");
                const RadioTargets off = airplaneTargets(true, a), on = airplaneTargets(false, a);
                check(!off.wifi && !off.bt, "quick: включить режим полёта = всё выключить");
                check(on.wifi && on.bt, "quick: выключить режим полёта = всё включить");
                check(!airplaneTargets(false, onlyBt).wifi && airplaneTargets(false, onlyBt).bt, "quick: отсутствующий радиомодуль не трогаем");
                {
                    // Общая память режима полёта (быстрая панель и остров звука): возвращаем то, что было включено
                    Snapshot w;
                    w.wifi = {true, true};
                    w.bt = {true, false};
                    bool turnOn = false;
                    const RadioTargets t1 = airplaneToggle(w, &turnOn);
                    const bool firstOn = turnOn && !t1.wifi && !t1.bt;
                    w.wifi.on = false;
                    const bool shown = airplaneShown(w);
                    const RadioTargets t2 = airplaneToggle(w, &turnOn);
                    w.wifi.on = true;
                    check(firstOn && shown && !turnOn && t2.wifi && !t2.bt && !airplaneShown(w), "quick: режим полёта нашей кнопкой возвращает прежние радиомодули");
                }
                check(toggleState(RadioInfo{false, true}) == ToggleText::Unavailable && toggleState(RadioInfo{true, true}) == ToggleText::On
                          && toggleState(RadioInfo{true, false}) == ToggleText::Off, "quick: подпись переключателя — Нет / Вкл / Выкл");
                check(signalBars(0) == 0 && signalBars(1) == 1 && signalBars(25) == 1 && signalBars(26) == 2 && signalBars(75) == 3 && signalBars(100) == 4, "quick: полоски сигнала");
                QList<WifiNet> nets;
                nets.append({QStringLiteral("Cafe"), QString(), 80, false, false, false});
                nets.append({QStringLiteral("Home"), QStringLiteral("Home"), 40, true, true, false});
                nets.append({QStringLiteral("Home"), QStringLiteral("Home"), 70, true, true, true}); // тот же SSID на другом диапазоне
                nets.append({QString(), QString(), 90, false, false, false});                      // скрытая сеть без имени
                nets.append({QStringLiteral("Work"), QStringLiteral("Work"), 90, true, true, false});
                const QList<WifiNet> ord = orderNets(nets, -1);
                check(ord.size() == 3 && ord[0].ssid == QLatin1String("Home") && ord[0].connected && ord[0].signal == 70, "quick: сети — повторы склеены, подключённая первой");
                check(ord.size() == 3 && ord[1].ssid == QLatin1String("Work") && ord[2].ssid == QLatin1String("Cafe"), "quick: после подключённой — сохранённые, затем по сигналу");
                check(orderNets(nets, 2).size() == 2, "quick: лимит списка сетей");
            }
            {
                // Значок трея исчез или появился: соседи съезжают вместе с краем острова, ушедший гаснет на месте, новый проявляется на своём
                using TaskbarTray::Pt;
                const QList<Pt> abc{{QStringLiteral("a"), 3}, {QStringLiteral("b"), 37}, {QStringLiteral("c"), 71}};
                const QList<Pt> ac{{QStringLiteral("a"), 3}, {QStringLiteral("c"), 37}};
                const auto gone = TaskbarTray::morph(abc, ac, true);
                check(gone.size() == 3 && gone[0].from == 3 && gone[0].to == 3 && gone[1].key == QLatin1String("c") && gone[1].from == 71 && gone[1].to == 37
                          && !gone[1].dead && gone[2].key == QLatin1String("b") && gone[2].dead && gone[2].from == 37 && gone[2].to == 37 && gone[2].a1 == 0,
                      "tray-morph: значок ушёл — правый сосед съезжает на его место, ушедший гаснет на месте");
                const auto came = TaskbarTray::morph(ac, abc, true);
                check(came.size() == 3 && came[1].key == QLatin1String("b") && came[1].a0 == 0 && came[1].from == 37 && came[2].from == 37 && came[2].to == 71,
                      "tray-morph: значок пришёл — проявляется на своём месте, сосед уезжает вправо");
                const auto still = TaskbarTray::morph(abc, ac, false);
                check(still.size() == 2 && still[1].from == 37 && still[1].a0 == 1, "tray-morph: без анимации — сразу в конечное, без призраков");
                const auto first = TaskbarTray::morph({}, ac, true);
                check(first.size() == 2 && first[0].a0 == 1 && first[1].from == first[1].to, "tray-morph: остров только появился — значки не мигают отдельно");
                const auto mid = TaskbarTray::morph({{QStringLiteral("a"), 3, 1}, {QStringLiteral("b"), 20, 0.4}}, ac, true);
                check(mid.size() == 3 && mid[2].key == QLatin1String("b") && mid[2].a0 == 0.4 && mid[2].dead, "tray-morph: пересчёт посреди ухода продолжает с текущей прозрачности");
            }
            {
                // Острова вплотную держатся за соседа, когда ширины меняются (TaskbarFree::follow)
                const auto mv = [](int oL, int oW, int nL, int nW, bool f) {
                    TaskbarFree::Move m;
                    m.oldL = oL;
                    m.oldW = oW;
                    m.newL = nL;
                    m.newW = nW;
                    m.follow = f;
                    return m;
                };
                // Док [900, 1100); «система» справа вплотную сузилась на 40; «Лимиты» и «Трей» вплотную по цепочке; часы — не вплотную
                const QList<int> t1 = TaskbarFree::follow({mv(900, 200, 900, 200, false), mv(1108, 200, 1108, 160, true), mv(1316, 150, 1316, 150, true),
                                                           mv(1474, 100, 1474, 100, true), mv(1700, 80, 1700, 80, true)}, 1000, 8);
                check(t1 == QList<int>({INT_MIN, INT_MIN, 1276, 1434, INT_MIN}), "follow: цепочка справа от дока едет за сузившимся соседом, дальний остров стоит");
                const QList<int> t2 = TaskbarFree::follow({mv(900, 200, 900, 200, false), mv(1108, 200, 1108, 200, true), mv(1316, 150, 1346, 120, true)}, 1000, 8);
                check(t2.value(2) == 1316, "follow: остров, сузившийся с левого края (якорь справа), остаётся вплотную к соседу");
                const QList<int> t3 = TaskbarFree::follow({mv(900, 200, 900, 200, false), mv(692, 200, 732, 160, true), mv(534, 150, 534, 150, true)}, 1000, 8);
                check(t3.value(1) == INT_MIN && t3.value(2) == 574, "follow: слева от дока — за правым соседом");
                const QList<int> t4 = TaskbarFree::follow({mv(900, 200, 900, 200, false), mv(1108, 200, 1108, 160, true), mv(1316, 150, 1316, 150, false),
                                                           mv(1500, 100, 1500, 100, true)}, 1000, 8);
                check(t4.value(2) == INT_MIN && t4.value(3) == INT_MIN, "follow: естественный остров и остров не вплотную не трогаем");
                const QList<int> t5 = TaskbarFree::follow({mv(900, 200, 900, 200, false), mv(0, -1, 1108, 100, false), mv(1108, 200, 1216, 200, true)}, 1000, 8);
                check(t5.value(2) == INT_MIN, "follow: между соседями встал новый остров — на него не наезжаем");
                const QList<int> t6 = TaskbarFree::follow({mv(900, 200, 900, 200, false), mv(1108, 200, 1108, 260, true), mv(1316, 150, 1376, 150, true)}, 1000, 8);
                check(t6.value(2) == INT_MIN, "follow: сосед вырос и уже подвинул остров вплотную — правок нет");
            }
            {
                // Раскладка режимов панели (0 края, 1 вместе по центру, 2 подложка)
                Settings::get().taskbarLook = 0; // прежние проверки считают в базовой метрике; виды 1…4 — в selfTestKinds
                TaskbarWindow lw(true);
                for (const QString& m : lw.selfTestKinds())
                {
                    ++fails;
                    fprintf(stderr, "FAIL: kinds: %s\n", m.toLocal8Bit().constData());
                }
                for (const QString& m : lw.selfTestLayout())
                {
                    ++fails;
                    fprintf(stderr, "FAIL: layout: %s\n", m.toLocal8Bit().constData());
                }
                // Анимация плеера: уход и появление во всех видах и режимах
                for (const QString& m : lw.selfTestPlayerAnim())
                {
                    ++fails;
                    fprintf(stderr, "FAIL: player-anim: %s\n", m.toLocal8Bit().constData());
                }
                // То же «как вживую»: окно закрылось, сессия пропала, опросы посреди движения (виртуальные часы)
                for (const QString& m : lw.selfTestTasks())
                    check(false, qPrintable(m));
                for (const QString& m : lw.selfTestPlayerLive())
                {
                    ++fails;
                    fprintf(stderr, "FAIL: player-live: %s\n", m.toLocal8Bit().constData());
                }
            }
            {
                // Всплывающие панели: заливка плотная при любом эффекте фона, подложки секций видны (4 вида × 2 темы × 4 эффекта)
                bool dense = true, plates = true;
                for (int style = 1; style <= 4; ++style)
                    for (const bool light : {false, true})
                        for (int effect = 0; effect <= 3; ++effect)
                        {
                            Settings& fs = Settings::get();
                            fs = Settings();
                            fs.theme = light ? 1 : 0;
                            fs.taskbarStyle = style;
                            fs.skin = std::min(fs.taskbarStyleEff() - 1, 3);
                            Skin::select(fs.skin);
                            Skin::current().preset(fs);
                            fs.preset = 1;
                            fs.effect = static_cast<Settings::Effect>(effect);
                            fs.apply();
                            const int a = Flyout::fillColor(lookForSettings(fs)).alpha();
                            if (a < (light ? Flyout::MinFillLight : Flyout::MinFillDark))
                            {
                                dense = false;
                                fprintf(stderr, "  заливка панели: вид %d, %s, эффект %d: alpha %d\n", style, light ? "светлая" : "тёмная", effect, a);
                            }
                            if (Flyout::groupFill().alpha() < 10)
                                plates = false;
                        }
                check(dense, "flyout: заливка не прозрачнее 235 (тёмная) / 240 (светлая) при любом эффекте");
                check(plates, "flyout: подложка секции заметна при любом эффекте");
            }
            {
                // Подсветка в ритм: тихий звук (пики 0.03…0.04, как при громкости Windows 10 %) даёт полный размах
                Audio::BeatGain g;
                qreal lo = 1, hi = 0;
                for (int t = 0; t < 4000; t += 60)
                {
                    const qreal v = g.feed((t / 60) % 4 == 0 ? 0.04 : 0.012, t);
                    if (t > 500)
                    {
                        lo = std::min(lo, v);
                        hi = std::max(hi, v);
                    }
                }
                check(hi > 0.95 && lo < 0.45, "beat: тихий звук — вспышки на полный размах");
                Audio::BeatGain q;
                check(q.feed(0.005, 0) < 0.3, "beat: тишина не усиливается до вспышек");
                Audio::BeatGain d;
                d.feed(0.8, 0);
                check(d.feed(0.2, 60) < 0.3 && d.feed(0.2, 20000) > 0.95, "beat: максимум спадает со временем");
            }
            fprintf(stderr, fails ? "taskbar: FAIL (%d)\n" : "taskbar: OK\n", fails);
            return fails ? 1 : 0;
        }
        if (qstrcmp(argv[i], "--tray-diag") == 0)
        {
            // Служебное: окна, права и сессии процессов значков трея. --tray-diag имя.exe [имя2.exe …] [--probe]
            // --probe — отправить окнам TaskbarCreated (приложение перерегистрирует значок там, где FindWindow(Shell_TrayWnd))
            QCoreApplication app(argc, argv);
            QStringList names;
            bool probe = false;
            for (int j = i + 1; j < argc; ++j)
            {
                if (qstrcmp(argv[j], "--probe") == 0)
                    probe = true;
                else if (argv[j][0] != '-')
                    names << wideArg(j);
            }
            const QByteArray text = TrayActions::diag(names, probe).join(QLatin1Char('\n')).toUtf8() + '\n';
            fwrite(text.constData(), 1, static_cast<size_t>(text.size()), stdout);
            return 0;
        }
        if (qstrcmp(argv[i], "--tray-list") == 0)
        {
            // Служебное: значки трея из реестра HKCU\Control Panel\NotifyIconSettings (только чтение). --tray-list [файл] [--all]
            QApplication app(argc, argv);
            setupApp(app);
            const bool all = app.arguments().contains(QStringLiteral("--all"));
            QElapsedTimer t;
            t.start();
            const QList<TrayApp> apps = readTrayApps(18, all);
            const double first = t.nsecsElapsed() / 1e6;
            QList<double> runs; // повторные вызовы: медиана ближе к тому, что видит панель раз в 4 с
            for (int k = 0; k < 40; ++k)
            {
                t.restart();
                readTrayApps(18, all);
                runs.append(t.nsecsElapsed() / 1e6);
            }
            std::sort(runs.begin(), runs.end());
            const double second = runs[runs.size() / 2], fastest = runs.first();
            QStringList lines = trayReport(all);
            lines.prepend(QStringLiteral("# readTrayApps: %1 мс (первый вызов), %2 мс (медиана из 40 повторных, лучший %3 мс); на панели %4 значков").arg(first, 0, 'f', 1).arg(second, 0, 'f', 1).arg(fastest, 0, 'f', 1).arg(apps.size()));
            for (const TrayApp& a : apps)
                lines << QStringLiteral("# порядок: %1 [%2] icon=%3x%4 promoted=%5").arg(a.name(), QFileInfo(a.exe).fileName()).arg(a.icon.width()).arg(a.icon.height()).arg(a.promoted);
            const QByteArray text = lines.join(QLatin1Char('\n')).toUtf8() + '\n';
            if (i + 1 < argc && argv[i + 1][0] != '-')
            {
                QFile f(wideArg(i + 1));
                if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    return 1;
                f.write(text);
            }
            else
                fwrite(text.constData(), 1, static_cast<size_t>(text.size()), stdout);
            return 0;
        }
        if (qstrcmp(argv[i], "--trayhost-list") == 0)
        {
            // Служебное: свой Shell_TrayWnd (TrayHost) на ~5 с — какие значки прислали приложения, потом всё освобождается.
            // --trayhost-list [мс=5000]. Explorer продолжает получать всё пересылкой.
            QApplication app(argc, argv);
            setupApp(app);
            const int ms = (i + 1 < argc && argv[i + 1][0] != '-') ? qBound(1000, atoi(argv[i + 1]), 30000) : 5000;
            QStringList lines;
            QElapsedTimer t;
            t.start();
            if (!TrayHost::start())
            {
                lines << QStringLiteral("TrayHost: не запустился (подробности в menu.log)");
                fprintf(stdout, "%s\n", lines.join(QLatin1Char('\n')).toUtf8().constData());
                return 1;
            }
            lines << QStringLiteral("# start: %1 мс").arg(t.elapsed());
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
            const QList<TrayHostIcon> icons = TrayHost::icons();
            lines << TrayHost::stats();
            lines << QStringLiteral("# значков: %1 (через %2 мс)").arg(icons.size()).arg(ms);
            for (const TrayHostIcon& ic : icons)
                lines << QStringLiteral("%1 | hwnd=0x%2 uid=%3 cb=0x%4 ver=%5 hidden=%6 icon=%7x%8 guid=%9 | tip=\"%10\"")
                             .arg(ic.exe.isEmpty() ? QStringLiteral("?") : QFileInfo(ic.exe).fileName())
                             .arg(ic.hwnd, 0, 16)
                             .arg(ic.uid)
                             .arg(ic.callback, 0, 16)
                             .arg(ic.version)
                             .arg(int(ic.hidden))
                             .arg(ic.icon.width())
                             .arg(ic.icon.height())
                             .arg(ic.guid.isNull() ? QStringLiteral("-") : ic.guid.toString())
                             .arg(QString(ic.tip).replace(QLatin1Char('\n'), QStringLiteral(" / ")).left(60));
            // --right имя.exe: правый клик по значку этой программы (проверка восстановленных значков)
            if (const qsizetype k = app.arguments().indexOf(QStringLiteral("--right")); k > 0 && k + 1 < app.arguments().size())
                for (const TrayHostIcon& ic : icons)
                    if (QFileInfo(ic.exe).fileName().compare(app.arguments().at(k + 1), Qt::CaseInsensitive) == 0)
                        lines << QStringLiteral("# правый клик %1: %2").arg(app.arguments().at(k + 1)).arg(int(TrayHost::click(ic.hwnd, ic.uid, TrayHost::Button::Right, false, {})));
            const QList<TrayApp> shown = readNativeTrayApps(18, true);
            lines << QStringLiteral("# на острове (showAll): %1").arg(shown.size());
            for (const TrayApp& a : shown)
                lines << QStringLiteral("#   %1 [%2] promoted=%3").arg(a.name().section(QLatin1Char('\n'), 0, 0), QFileInfo(a.exe).fileName()).arg(a.promoted);
            t.restart();
            TrayHost::stop();
            lines << QStringLiteral("# stop: %1 мс; после: FindWindow(Shell_TrayWnd)=0x%2, explorer=0x%3")
                         .arg(t.elapsed())
                         .arg(reinterpret_cast<quintptr>(FindWindowW(L"Shell_TrayWnd", nullptr)), 0, 16)
                         .arg(TrayHost::explorerTrayWnd(), 0, 16);
            const QByteArray text = lines.join(QLatin1Char('\n')).toUtf8() + '\n';
            fwrite(text.constData(), 1, static_cast<size_t>(text.size()), stdout);
            return 0;
        }
        if ((qstrcmp(argv[i], "--render-picker") == 0 || qstrcmp(argv[i], "--render-apps") == 0) && i + 1 < argc)
        {
            // Служебное: снимки окон на выдуманных данных. Общие ключи: [--light] [--lang de] [--size ШxВ — экран, снизу панель 48 px] [--find слово]
            // --render-picker файл.png [--pick id] [--on-panel] [--remove id] [--no-consent] [--absent]   окно «Элементы панели»
            // --render-apps файл.png [--marks N] [--service] [--hover]                                  окно «Добавить программы»
            QApplication app(argc, argv);
            setupApp(app);
            const QStringList a = app.arguments();
            const auto value = [&a](const char* key) {
                const int at = int(a.indexOf(QLatin1String(key)));
                return at >= 0 && at + 1 < a.size() ? a[at + 1] : QString();
            };
            const bool apps = qstrcmp(argv[i], "--render-apps") == 0;
            QTemporaryDir tmp; // «убрать» для снимка пишет настройки — только во временный файл
            qputenv("STARTMENU_SETTINGS_FILE", QDir::toNativeSeparators(tmp.filePath(QStringLiteral("settings.json"))).toUtf8());
            Demo::enable();
            QGuiApplication::styleHints()->setColorScheme(a.contains(QStringLiteral("--light")) ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark);
            Settings& s = Settings::get();
            s = Settings();
            s.theme = a.contains(QStringLiteral("--light")) ? 1 : 0;
            s.sysmonMetrics = 23;
            s.taskbarItems = Taskbar::preset(1);
            s.taskbarItemsSet = true;
            s.limitsConsent = !a.contains(QStringLiteral("--no-consent"));
            s.save();
            s.apply();
            Lang::load(value("--lang").isEmpty() ? QStringLiteral("ru") : value("--lang"));
            const QSize screen = shotSize(a, QSize(1920, 1080));
            const QSize room(screen.width(), screen.height() - 48);
            const auto save = [&](QDialog& dlg) {
                QApplication::processEvents();
                return dlg.grab().save(wideArg(i + 1)) ? 0 : 1;
            };
            if (apps)
            {
                const auto entry = [](const char* name, bool service = false, bool present = false) {
                    const QString n = QString::fromUtf8(name);
                    return AppChoice::Entry{Item{n, QStringLiteral("demo:") + n, {}, {}}, n, service, present};
                };
                const QList<AppChoice::Entry> list{
                    entry("7-Zip File Manager"), entry("7-Zip Help", true), entry("Adobe After Effects 2026"), entry("Adobe Media Encoder 2026"),
                    entry("AMD Software: Adrenalin Edition"), entry("Antigravity"), entry("Blender 5.0"), entry("Discord"), entry("Figma"),
                    entry("Telegram Desktop"), entry("Uninstall Demo Game", true), entry("Unreal Engine 5.7", false, true),
                    entry("Visual Studio Code"), entry("WinRAR")};
                AppChoice choice(list, {list[11].item, list[9].item, list[2].item});
                AppChooser dlg(nullptr, TXT("Добавить в «%1»").arg(QStringLiteral("Workflow")), TXT("уже в группе"), choice, {}, room);
                const int marks = value("--marks").isEmpty() ? 3 : value("--marks").toInt();
                const int order[] = {9, 6, 7, 3, 4, 5, 8, 12, 13, 0};
                for (int k = 0; k < qMin(marks, 10); ++k)
                    dlg.toggle(order[k]);
                dlg.setAttribute(Qt::WA_DontShowOnScreen);
                dlg.show();
                QApplication::processEvents();
                if (a.contains(QStringLiteral("--service")) || a.contains(QStringLiteral("--hover"))) // как клавиатурой: дойти до строки
                {
                    auto* rows = dlg.findChild<QListWidget*>();
                    if (a.contains(QStringLiteral("--service")))
                        for (int k = 0; k < rows->count(); ++k)
                            if (rows->item(k)->text().contains(QLatin1String("(2)")))
                            {
                                rows->setCurrentRow(k);
                                QKeyEvent press(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
                                QCoreApplication::sendEvent(rows, &press);
                                break;
                            }
                    if (a.contains(QStringLiteral("--hover")))
                    {
                        rows->setCurrentRow(3);
                        rows->setFocus(Qt::TabFocusReason);
                    }
                }
                if (!value("--find").isEmpty())
                    dlg.setQuery(value("--find"));
                return save(dlg);
            }
            TaskbarWindow bar(true);
            if (a.contains(QStringLiteral("--absent"))) // железа нет, музыка не играет, трей пуст
                bar.setTestPresence({false, false, false, false, false});
            bar.reloadSettings(); // состав панели у снимка свой
            TaskbarPicker dlg(&bar, nullptr, room);
            bar.bindPicker(&dlg);
            dlg.setAttribute(Qt::WA_DontShowOnScreen);
            dlg.show();
            if (a.contains(QStringLiteral("--on-panel")))
                dlg.setFilter(true);
            if (!value("--remove").isEmpty())
                dlg.toggle(value("--remove"));
            if (!value("--pick").isEmpty())
                dlg.select(value("--pick"));
            if (!value("--find").isEmpty())
                dlg.setQuery(value("--find"));
            return save(dlg);
        }
        if (qstrcmp(argv[i], "--render-taskbar") == 0 && i + 1 < argc)
        {
            // Служебное: нарисовать панель задач в PNG. --render-taskbar файл.png [ширина=1600] [--light|--dark] [--demo] [--all] [--hoverfx N --hoverat X]
            // [--style N] [--skin N] [--preset] [--effect N] [--mode N] [--tray-expanded] [--tray-folded N] [--tray-count N] [--groups N] [--profile 0|1|2]
            // [--drag-app N:X — значок программы N (с 0) в руке, курсор в точке X] [--drop-app X — над рядом держат ярлык]
            int styleArg = -1; // «--style» съедает сам Qt (это его параметр), поэтому читаем argv до QApplication
            for (int j = 1; j + 1 < argc; ++j)
                if (qstrcmp(argv[j], "--style") == 0 || qstrcmp(argv[j], "--tbstyle") == 0)
                    styleArg = atoi(argv[j + 1]);
            int modeArg = -1;
            for (int j = 1; j + 1 < argc; ++j)
                if (qstrcmp(argv[j], "--mode") == 0 || qstrcmp(argv[j], "--tbmode") == 0)
                    modeArg = atoi(argv[j + 1]);
            QApplication app(argc, argv);
            setupApp(app);
            const QStringList a = app.arguments();
            Settings& s = Settings::get();
            if (a.contains(QStringLiteral("--demo")))
            {
                Demo::enable();
                s = Settings(); // настройки по умолчанию, а не сохранённые пользователем
                s.apply();
            }
            else
                s.load();
            if (a.contains(QStringLiteral("--all"))) // все виды элементов (в том числе мини-виджеты) в порядке Taskbar::kinds()
            {
                s.taskbarItems.clear();
                for (const Taskbar::Kind& k : Taskbar::kinds())
                    s.taskbarItems.append({k.id, k.id, k.defSpan});
                s.taskbarItemsSet = true;
            }
            if (const int pi = static_cast<int>(a.indexOf(QStringLiteral("--profile"))); pi >= 0 && pi + 1 < a.size()) // профиль панели: 0 Минимум, 1 Обычный, 2 Полный
            {
                s.taskbarItems = Taskbar::preset(a[pi + 1].toInt());
                s.taskbarItemsSet = true;
                if (Taskbar::presetSysmonMetrics(a[pi + 1].toInt()) > 0)
                    s.sysmonMetrics = Taskbar::presetSysmonMetrics(a[pi + 1].toInt());
            }
            // --sysmon N / --limits N: маски «Монитора» (1 ЦП, 2 ОЗУ, 4 ГП, 8 диск) и «Лимитов ИИ» (1 Claude, 2 ChatGPT)
            if (const int sm = static_cast<int>(a.indexOf(QStringLiteral("--sysmon"))); sm >= 0 && sm + 1 < a.size())
                s.sysmonMetrics = Settings::sysmonMask(a[sm + 1].toInt());
            s.taskbarGraphs = !a.contains(QStringLiteral("--nographs"));
            if (const int lm = static_cast<int>(a.indexOf(QStringLiteral("--limits"))); lm >= 0 && lm + 1 < a.size())
                s.limitsServices = Settings::limitsMask(a[lm + 1].toInt());
            if (a.contains(QStringLiteral("--edges"))) // как у владельца: плеер слева, система и лимиты у правого края (группы edge 1 и 2)
            {
                if (!a.contains(QStringLiteral("--all")))
                {
                    s.taskbarItems.clear();
                    for (const char* id : {"start", "apps", "player", "ailimits", "tray", "lang", "net", "sound", "battery", "clock"})
                        s.taskbarItems.append({QString::fromLatin1(id), QString::fromLatin1(id), Taskbar::kind(QLatin1String(id))->defSpan});
                    s.taskbarItemsSet = true;
                }
                for (TaskbarItem& it : s.taskbarItems)
                {
                    const QString& w = it.widgetId;
                    if (w == QLatin1String("player") || w == QLatin1String("mic") || w == QLatin1String("sysmon"))
                        it.edge = 1;
                    else if (w == QLatin1String("ailimits") || w == QLatin1String("tray") || w == QLatin1String("lang") || w == QLatin1String("net")
                             || w == QLatin1String("sound") || w == QLatin1String("battery") || w == QLatin1String("clock"))
                        it.edge = 2;
                }
            }
            if (a.contains(QStringLiteral("--context"))) // добавить остров «Активное окно» слева
            {
                s.taskbarItems = Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet);
                s.taskbarItems.append({QStringLiteral("context"), QStringLiteral("context"), Taskbar::kind(QStringLiteral("context"))->defSpan, 1, 0});
                s.taskbarItemsSet = true;
            }
            if (const int fp = static_cast<int>(a.indexOf(QStringLiteral("--freepos"))); fp >= 0 && fp + 1 < a.size())
            {
                // --freepos "id:dx[@L|C|R|DL|DR],…": свободное положение острова, чей первый элемент — id (якорь по умолчанию L: dx от левого края;
                // C — смещение от «строго по центру»; R — dx <= 0 до правого края; DL / DR — расстояние до левого / правого края дока)
                for (const QString& part : a[fp + 1].split(QLatin1Char(','), Qt::SkipEmptyParts))
                {
                    const QString id = part.section(QLatin1Char(':'), 0, 0);
                    const QString rest = part.section(QLatin1Char(':'), 1);
                    const QString anc = rest.section(QLatin1Char('@'), 1, 1).toUpper();
                    for (TaskbarItem& it : s.taskbarItems)
                        if (it.instanceId == id)
                        {
                            it.dx = rest.section(QLatin1Char('@'), 0, 0).toInt();
                            it.anchor = anc == QLatin1String("R") ? 3 : (anc == QLatin1String("C") ? 2 : (anc == QLatin1String("DL") ? 4 : (anc == QLatin1String("DR") ? 5 : 1)));
                        }
                }
                s.taskbarItemsSet = true;
            }
            if (a.contains(QStringLiteral("--art-color")))
                s.mediaColor = true; // цвета плеера и подсветки из обложки (как у владельца)
            else if (a.contains(QStringLiteral("--no-art-color")))
                s.mediaColor = false;
            if (a.contains(QStringLiteral("--light")))
                s.theme = 1;
            else if (a.contains(QStringLiteral("--dark")))
                s.theme = 0;
            // --style N (0 — как у меню, 1…4), --skin N (стиль меню 0…4), --preset (цвета и фон — из пресета стиля меню,
            // как у человека с этим стилем), --effect N (0 Нет, 1 Акрил, 2 Размытие, 3 Жидкое стекло)
            const auto argAfter = [&a](const char* name, int def) {
                const int at = static_cast<int>(a.indexOf(QString::fromLatin1(name)));
                return at >= 0 && at + 1 < a.size() ? a[at + 1].toInt() : def;
            };
            s.skin = std::clamp(argAfter("--skin", s.skin), 0, 4);
            s.taskbarStyle = std::clamp(styleArg >= 0 ? styleArg : argAfter("--tbstyle", s.taskbarStyle), 0, 4);
            if (modeArg >= 0)
                s.taskbarMode = std::clamp(modeArg, 0, 2); // 0 края, 1 вместе по центру, 2 сплошная подложка
            if (a.contains(QStringLiteral("--opacity")))
                s.taskbarMatch = 2;
            s.taskbarOpacity = std::clamp(argAfter("--opacity", s.taskbarOpacity), 0, 100);
            s.taskbarSide = a.contains(QStringLiteral("--top")) ? 1 : a.contains(QStringLiteral("--left")) ? 2 : a.contains(QStringLiteral("--right")) ? 3 : s.taskbarSide;
            s.alignItems(s.taskbarSide >= 2);
            if (s.taskbarSide >= 2)
                s.taskbarEnabled = true; // панель у верхнего края
            s.taskbarLook = std::clamp(argAfter("--look", s.taskbarLook), 0, PanelKind::Count - 1); // вид панели (PanelKind::Kind)
            if (a.contains(QStringLiteral("--preset")))
            {
                s.skin = std::min(s.taskbarStyleEff() - 1, 4);
                Skin::select(s.skin);
                Skin::current().preset(s);
                s.preset = 1;
            }
            s.effect = static_cast<Settings::Effect>(std::clamp(argAfter("--effect", static_cast<int>(s.effect)), 0, 3));
            s.panelAccent = std::clamp(argAfter("--panelaccent", s.panelAccent), 0, 1); // 0 монохром, 1 цвет акцента
            if (const int ac = static_cast<int>(a.indexOf(QStringLiteral("--accent"))); ac >= 0 && ac + 1 < a.size())
                s.accent = QColor(a[ac + 1]); // --accent #rrggbb: проверка, что акцент владельца не просачивается в панель
            s.apply(); // тема из флага --light/--dark доходит до Theme
            Lang::load(s.language);
            const int width = (i + 2 < argc && argv[i + 2][0] != '-') ? std::clamp(atoi(argv[i + 2]), 200, 8000) : 1600;
            // --hoverfx N (0 — подсветка, 1 — как в macOS, 2 — прыжок) и --hoverat X: курсор над доком в точке X
            const int fxAt = static_cast<int>(a.indexOf(QStringLiteral("--hoverfx")));
            if (fxAt >= 0 && fxAt + 1 < a.size())
                s.taskbarHoverFx = std::clamp(a[fxAt + 1].toInt(), 0, 2);
            const int hvAt = static_cast<int>(a.indexOf(QStringLiteral("--hoverat")));
            TaskbarWindow w(true);
            w.setPreviewTrayExpanded(a.contains(QStringLiteral("--tray-expanded"))); // свёрнутые значки трея раскрыты
            if (const int tf = static_cast<int>(a.indexOf(QStringLiteral("--tray-folded"))); tf >= 0 && tf + 1 < a.size())
                w.setPreviewTrayFolded(a[tf + 1].toInt()); // сколько демо-значков свёрнуто (0 — шеврон приглушён)
            if (const int pg = static_cast<int>(a.indexOf(QStringLiteral("--groups"))); pg >= 0 && pg + 1 < a.size())
                w.setPreviewGroups(a[pg + 1].toInt()); // сколько программ в доке (по умолчанию все пять)
            if (const int tc = static_cast<int>(a.indexOf(QStringLiteral("--tray-count"))); tc >= 0 && tc + 1 < a.size())
                w.setPreviewTrayCount(a[tc + 1].toInt()); // сколько всего демо-значков (по умолчанию 8)
            if (a.contains(QStringLiteral("--real"))) // без --demo: настоящие программы и трей; --fill N — добить док до N программ
                w.setPreviewReal(argAfter("--fill", 0));
            if (hvAt >= 0 && hvAt + 1 < a.size())
                w.setPreviewHover(a[hvAt + 1].toInt());
            if (const int da = static_cast<int>(a.indexOf(QStringLiteral("--drag-app"))); da >= 0 && da + 1 < a.size())
                w.setPreviewAppDrag(a[da + 1].section(QLatin1Char(':'), 0, 0).toInt(), a[da + 1].section(QLatin1Char(':'), 1, 1).toInt());
            w.setPreviewDropGap(argAfter("--drop-app", -1));
            w.setPreviewInk(argAfter("--ink", 0) / 100.0); // островки залиты, как под курсором: 100 — полностью
            w.setPreviewPress(a.contains(QStringLiteral("--press"))); // с --hoverat: кнопка под курсором нажата
            // --expand-sound: остров звука раскрыт (быстрые кнопки); --mic-muted — микрофон на нём выключен
            if (a.contains(QStringLiteral("--expand-sound")))
                w.setPreviewSoundOpen(true, a.contains(QStringLiteral("--mic-muted")));
            // --sound-devs N[:M]: N устройств вывода и M микрофонов в раскрытом острове
            if (const int sd = static_cast<int>(a.indexOf(QStringLiteral("--sound-devs"))); sd >= 0 && sd + 1 < a.size())
                w.setPreviewSoundDevs(a[sd + 1].section(QLatin1Char(':'), 0, 0).toInt(), qBound(0, a[sd + 1].section(QLatin1Char(':'), 1, 1).toInt(), 4));
            // --privacy: точка приватности; --temp "−4°": температура в часах; --desks N[:текущий с 1]: сколько рабочих столов; --limval N: проценты «5ч»
            w.setPreviewPrivacy(a.contains(QStringLiteral("--privacy")));
            // --windows 1,2,3: сколько окон у демо-программ; --appvol "1:62,3:mute": уровень громкости под значком и метка «без звука»
            if (const int wn = static_cast<int>(a.indexOf(QStringLiteral("--windows"))); wn >= 0 && wn + 1 < a.size())
            {
                QList<int> counts;
                for (const QString& n : a[wn + 1].split(QLatin1Char(',')))
                    counts << qBound(0, n.toInt(), 20);
                w.setPreviewWindows(counts);
            }
            if (a.contains(QStringLiteral("--power")) || a.contains(QStringLiteral("--wifi"))) // --power 1…4: батарея; --wifi 0…4: уровень сигнала
                w.setPreviewPower(argAfter("--power", 0), argAfter("--wifi", -1));
            if (const int av = static_cast<int>(a.indexOf(QStringLiteral("--appvol"))); av >= 0 && av + 1 < a.size())
                w.setPreviewVolume(a[av + 1]);
            if (a.contains(QStringLiteral("--numbers"))) // Win зажата: номера программ
                w.setPreviewNumbers();
            // --tasks: прогресс и бейджи на демо-программах; --notify N: счётчик уведомлений у часов
            w.setPreviewTasks(a.contains(QStringLiteral("--tasks")));
            if (const int nt = static_cast<int>(a.indexOf(QStringLiteral("--notify"))); nt >= 0 && nt + 1 < a.size())
                w.setPreviewNotify(a[nt + 1].toInt());
            w.setPreviewClockNear(a.contains(QStringLiteral("--clock-near"))); // часы придвинуты к правой группе
            if (const int tp = static_cast<int>(a.indexOf(QStringLiteral("--temp"))); tp >= 0 && tp + 1 < a.size())
                w.setPreviewTemp(a[tp + 1]);
            if (const int ds = static_cast<int>(a.indexOf(QStringLiteral("--desks"))); ds >= 0 && ds + 1 < a.size())
                w.setPreviewDesks(a[ds + 1].section(QLatin1Char(':'), 0, 0).toInt(), qMax(1, a[ds + 1].section(QLatin1Char(':'), 1, 1).toInt()) - 1);
            if (const int lv = static_cast<int>(a.indexOf(QStringLiteral("--limval"))); lv >= 0 && lv + 1 < a.size())
                w.setPreviewLimit(a[lv + 1].toInt());
            // --event shot|copy|color|phones: временный остров; --focus СЕК: «Фокус», осталось столько секунд из 50 минут; --stack: стопка группы меню в доке
            if (const int ev = static_cast<int>(a.indexOf(QStringLiteral("--event"))); ev >= 0 && ev + 1 < a.size())
                w.setPreviewEvent(a[ev + 1] == QLatin1String("copy") ? 2 : a[ev + 1] == QLatin1String("color") ? 3 : a[ev + 1] == QLatin1String("phones") ? 4 : a[ev + 1] == QLatin1String("lowphones") ? 5 : a[ev + 1] == QLatin1String("caps") ? 6 : a[ev + 1] == QLatin1String("volume") ? 7 : a[ev + 1] == QLatin1String("music") ? 8 : a[ev + 1] == QLatin1String("timer") ? 9 : 1);
            if (a.contains(QStringLiteral("--phones"))) // --phones 0…100: заряд наушников у значка звука
                w.setPreviewPhones(argAfter("--phones", -1));
            // --load 1|2: загрузка идёт или готова; --wait N: «Ждёт вас»; --wait-list файл.png: его список; --edge 1…5: живая кромка рендера, таймера, таймера на паузе, двух и трёх таймеров; 6, 7, 8 — таймер закончился: заливка, пульс, прыжок
            if (const int k = argAfter("--load", 0); k > 0)
                w.setPreviewLoad(k);
            if (const int k = argAfter("--wait", 0); k > 0)
                w.setPreviewWait(k);
            // --palette N, --return: островки; --palette-list файл.png и --shelf-list файл.png: их окошки (в полке --shelf-files N, --shelf-panel 1|2 — формат или сжатие, --shelf-sel N — какой файл выбран, --shelf-progress 0…1000)
            if (const int k = argAfter("--palette", 0); k > 0)
                w.setPreviewPalette(k);
            if (a.contains(QStringLiteral("--return")))
                w.setPreviewReturn(true);
            // --app-islands МАСКА (1 видеопамять, 2 проект, 4 микрофон, 8 вывод); --meet 1|2: встреча со ссылкой или без
            if (const int k = argAfter("--app-islands", 0); k > 0)
                w.setPreviewCtx(k);
            if (const int k = argAfter("--meet", 0); k > 0)
                w.setPreviewMeet(k);
            // --plan N — напоминание у часов: 1 — обычное, 2 — длинный текст, 3 — «1 из 3», 4 — без времени; --plan-lit — пик мигания и пульса точки
            if (const int k = argAfter("--plan", 0); k > 0 || a.contains(QStringLiteral("--plan-lit")))
                w.setPreviewPlan(k, a.contains(QStringLiteral("--plan-lit")));
            if (const int pl = static_cast<int>(a.indexOf(QStringLiteral("--palette-list"))); pl >= 0 && pl + 1 < a.size())
            {
                w.renderToImage(200);
                w.paletteShot(1).save(a[pl + 1]);
            }
            if (const int sl = static_cast<int>(a.indexOf(QStringLiteral("--shelf-list"))); sl >= 0 && sl + 1 < a.size())
            {
                w.renderToImage(200);
                w.shelfShot(argAfter("--shelf-files", 5), argAfter("--shelf-panel", 0), argAfter("--shelf-sel", 0), argAfter("--shelf-progress", -1)).save(a[sl + 1]);
            }
            if (const int k = argAfter("--edge", 0); k > 0)
                w.setPreviewEdge(k);
            if (const int wl = static_cast<int>(a.indexOf(QStringLiteral("--wait-list"))); wl >= 0 && wl + 1 < a.size())
            {
                w.renderToImage(200); // оформление под выбранный вид
                w.waitListShot(0).save(a[wl + 1]);
            }
            // --zones "пояс|название,пояс": островок «Время в городах» с этими городами; --notes N: островок «Заметки» шириной N (задачи выдуманные)
            const auto addIsle = [&s](const char* id, int span) {
                s.taskbarItems = Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet);
                const auto clock = std::find_if(s.taskbarItems.begin(), s.taskbarItems.end(), [](const TaskbarItem& it) { return it.widgetId == QLatin1String("clock"); });
                TaskbarItem isle{QLatin1String(id), QLatin1String(id), span, 2, -1};
                if (clock != s.taskbarItems.end())
                {
                    isle.edge = clock->edge;
                    s.taskbarItems.insert(clock, isle);
                }
                else
                    s.taskbarItems.append(isle);
                s.taskbarItemsSet = true;
            };
            if (const int z = static_cast<int>(a.indexOf(QStringLiteral("--zones"))); z >= 0 && z + 1 < a.size())
            {
                s.clockZones = a[z + 1].split(QLatin1Char(','), Qt::SkipEmptyParts);
                s.taskbarCities = true;
                if (!a.contains(QStringLiteral("--in-clock"))) // города в самих часах
                    addIsle("zones", 1);
            }
            if (a.contains(QStringLiteral("--energy"))) // островок «Электричество» с выдуманными числами
                addIsle("energy", 1);
            if (const int k = argAfter("--notes", 0); k > 0)
                addIsle("notes", k);
            // --notes-list файл.png [--note] [--undo]: окошко заметок
            if (const int nl = static_cast<int>(a.indexOf(QStringLiteral("--notes-list"))); nl >= 0 && nl + 1 < a.size())
            {
                w.renderToImage(200);
                w.notesListShot(a.contains(QStringLiteral("--note")) ? 1 : 0, a.contains(QStringLiteral("--undo"))).save(a[nl + 1]);
            }
            // --timer-list файл.png [--custom]: окошко таймеров
            if (const int tl = static_cast<int>(a.indexOf(QStringLiteral("--timer-list"))); tl >= 0 && tl + 1 < a.size())
            {
                w.renderToImage(200);
                w.timerListShot(a.contains(QStringLiteral("--custom")), a.contains(QStringLiteral("--tune"))).save(a[tl + 1]);
            }
            if (a.contains(QStringLiteral("--timer-item"))) // свой островок таймера слева от часов
            {
                s.taskbarItems = Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet);
                s.taskbarItems.append({QStringLiteral("timer"), QStringLiteral("timer"), 1, 2, 0});
                s.taskbarItemsSet = true;
            }
            // --auto 0…3: островок «Автообработка» — ждёт, файл над ним, работает, готово
            if (a.contains(QStringLiteral("--islands"))) // свои островки, выдуманные
            {
                s.taskbarItems = Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet);
                for (const QString& f : UserIsland::demo())
                    s.taskbarItems.append({UserIsland::kindId(f), UserIsland::kindId(f), 1, 2, 0});
                s.taskbarItemsSet = true;
            }
            if (const int k = static_cast<int>(a.indexOf(QStringLiteral("--auto"))); k >= 0 && k + 1 < a.size())
            {
                s.taskbarItems = Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet);
                s.taskbarItems.append({QStringLiteral("auto"), QStringLiteral("auto"), 1, 2, 0});
                s.taskbarItemsSet = true;
                w.setPreviewAuto(a[k + 1].toInt());
            }
            // --shelf N: остров «Полка»; 0 — «Положить сюда», N — столько выдуманных файлов
            if (const int sh = static_cast<int>(a.indexOf(QStringLiteral("--shelf"))); sh >= 0 && sh + 1 < a.size())
                w.setPreviewShelf(a[sh + 1].toInt());
            if (const int fo = static_cast<int>(a.indexOf(QStringLiteral("--focus"))); fo >= 0 && fo + 1 < a.size())
                w.setPreviewFocus(a[fo + 1].toInt(), 50);
            // --claude 1|2: Claude ждёт или работает; --claude-list файл.png: список его сессий; --render-watch 1|2|3: рендер идёт, готов, отсчёт; --game: панель поверх игры
            if (const int cl = static_cast<int>(a.indexOf(QStringLiteral("--claude"))); cl >= 0 && cl + 1 < a.size())
                w.setPreviewClaude(a[cl + 1].toInt());
            if (const int ls = static_cast<int>(a.indexOf(QStringLiteral("--claude-list"))); ls >= 0 && ls + 1 < a.size())
            {
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                w.renderToImage(200); // оформление под выбранный вид
                TaskbarLook lk = w.look();
                lk.menuStyle = true; // как у живой панели
                ClaudeList(lk, TaskbarWindow::demoClaude(1, now)).snapshot(0, now).save(a[ls + 1]);
            }
            if (const int pv = static_cast<int>(a.indexOf(QStringLiteral("--preview"))); pv >= 0 && pv + 1 < a.size()) // превью трёх выдуманных окон
                TaskbarPreview::snapshot().save(a[pv + 1]);
            if (const int rw = static_cast<int>(a.indexOf(QStringLiteral("--render-watch"))); rw >= 0 && rw + 1 < a.size())
                w.setPreviewRender(a[rw + 1].toInt());
            w.setPreviewGame(a.contains(QStringLiteral("--game")));
            if (a.contains(QStringLiteral("--morph")))
                w.setPreviewMorph(argAfter("--morph", 50) / 100.0); // середина перехода плашка → полоса, %
            w.setPreviewMaximized(a.contains(QStringLiteral("--maximized"))); // --look 4 при развёрнутом окне
            if (a.contains(QStringLiteral("--context-hover")))
                w.setPreviewContextHover(2);
            if (a.contains(QStringLiteral("--stack")))
                w.setPreviewStack();
            // --ambient N: «дыхание» полосы от плеера с насыщенностью N %
            if (const int am = static_cast<int>(a.indexOf(QStringLiteral("--ambient"))); am >= 0 && am + 1 < a.size())
            {
                s.taskbarAmbient = true;
                s.taskbarAmbientLevel = std::clamp(a[am + 1].toInt(), 10, 100);
            }
            if (const int dg = static_cast<int>(a.indexOf(QStringLiteral("--drag"))); dg >= 0 && dg + 1 < a.size())
            {
                // --drag "id:левый_край[:id_для_объединения]": остров «в руке» (подъём, подсветка), по желанию — подсветка слияния
                const QString spec = a[dg + 1];
                w.setPreviewDrag(spec.section(QLatin1Char(':'), 0, 0), spec.section(QLatin1Char(':'), 1, 1).toInt(), spec.section(QLatin1Char(':'), 2, 2), spec.section(QLatin1Char(':'), 3, 3));
            }
            if (const int an = static_cast<int>(a.indexOf(QStringLiteral("--anim"))); an >= 0 && an + 1 < a.size())
            {
                // --anim player-hide|player-show|track-change|playpause|event-show|event-hide|focus-on|focus-off: контактный лист кадров t = 0, 25, 50, 75, 100 % (кадры друг под другом)
                const QImage sheet = w.renderAnimSheet(a[an + 1], width);
                return !sheet.isNull() && sheet.save(wideArg(i + 1)) ? 0 : 1;
            }
            const QImage img = w.renderToImage(width);
            return img.save(wideArg(i + 1)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--selftest-menu") == 0)
        {
            // Служебное: раскладка меню у краёв экрана и порядок окон (TOPMOST). Код 0 — всё в порядке.
            QApplication app(argc, argv);
            setupApp(app);
            int fails = 0;
            auto check = [&fails](bool ok, const char* what) { if (!ok) { ++fails; fprintf(stderr, "FAIL: %s\n", what); } };
            constexpr int S = PanelMenu::Shadow;
            const QRect area(0, 0, 1920, 1030); // экран 1920×1080 без панели 50 px
            const QSize sz(232 + 2 * S, 300 + 2 * S); // видимая часть 232×300
            const auto vis = [&](const QPoint& p) { return QRect(p + QPoint(S, S), sz - QSize(2 * S, 2 * S)); };
            // корневое меню
            QPoint r = PanelMenu::placeRoot(area, QPoint(500, 1030), sz);
            check(vis(r).left() == 500 && vis(r).bottom() < 1030, "root: над панелью, x по щелчку");
            r = PanelMenu::placeRoot(area, QPoint(1910, 1030), sz);
            check(vis(r).right() == 1919 && vis(r).bottom() < 1030, "root: у правого края сдвинуто влево");
            r = PanelMenu::placeRoot(area, QPoint(-40, 1030), sz);
            check(vis(r).left() == 0, "root: у левого края");
            r = PanelMenu::placeRoot(area, QPoint(500, 1030), QSize(232 + 2 * S, 1200));
            check(vis(r).top() == 0, "root: выше экрана — прижато к верху");
            // подменю
            const QRect parent(100, 600, 232, 300);
            const QRect item(104, 700, 224, 30);
            const QSize ssz(200 + 2 * S, 120 + 2 * S);
            PanelMenu::Sub s1 = PanelMenu::placeSub(area, parent, item, ssz);
            check(!s1.left && vis(s1.pos).left() > parent.right(), "sub: справа от родителя");
            check(vis(s1.pos).top() == item.top() - 4, "sub: первый пункт вровень");
            const QRect parentR(1680, 600, 232, 300);
            const QRect itemR(1684, 700, 224, 30);
            PanelMenu::Sub s2 = PanelMenu::placeSub(area, parentR, itemR, ssz);
            const QRect v2(s2.pos + QPoint(S, S), ssz - QSize(2 * S, 2 * S));
            check(s2.left && v2.right() < parentR.left() && v2.left() >= 0, "sub: у правого края откинулось влево");
            const QRect parentB(100, 700, 232, 320);
            const QRect itemB(104, 980, 224, 30);
            PanelMenu::Sub s3 = PanelMenu::placeSub(area, parentB, itemB, QSize(200 + 2 * S, 300 + 2 * S));
            const QRect v3(s3.pos + QPoint(S, S), QSize(200, 300));
            check(s3.up && v3.bottom() <= area.bottom() && v3.top() >= 0, "sub: у нижнего края сдвинуто вверх, выше панели");
            check(v3.bottom() == itemB.bottom() + 4, "sub: низ подменю вровень с низом пункта");
            PanelMenu::Sub s4 = PanelMenu::placeSub(area, QRect(1700, 980, 220, 40), QRect(1704, 984, 212, 30), QSize(200 + 2 * S, 300 + 2 * S));
            const QRect v4(s4.pos + QPoint(S, S), QSize(200, 300));
            check(s4.left && s4.up && area.contains(v4), "sub: правый нижний угол — влево и вверх, внутри области");
            PanelMenu::Sub s5 = PanelMenu::placeSub(QRect(0, 0, 150, 1030), QRect(0, 600, 120, 200), QRect(4, 700, 112, 30), QSize(200 + 2 * S, 120 + 2 * S));
            check(QRect(s5.pos + QPoint(S, S), QSize(200, 120)).left() >= 0, "sub: узкий экран — не за левый край");
            // Порядок окон (невидимые окна, opacity 0, без активации). Причина бага: панель — TOPMOST и при каждом ABM_SETPOS /
            // SetWindowPos(HWND_TOPMOST) встаёт НАД своими же меню (владелец не удерживает «детей» сверху внутри TOPMOST-группы).
            {
                QWidget panel(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
                panel.setAttribute(Qt::WA_ShowWithoutActivating);
                panel.setGeometry(100, 900, 800, 60);
                panel.setWindowOpacity(0);
                panel.show();
                const HWND hp = reinterpret_cast<HWND>(panel.winId());
                const auto above = [](HWND a, HWND b) {
                    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT))
                    {
                        if (w == a)
                            return true;
                        if (w == b)
                            return false;
                    }
                    return false;
                };
                const auto probe = [&](QMenu* m, const char* name, bool fixed) {
                    m->setAttribute(Qt::WA_ShowWithoutActivating);
                    m->addAction(QStringLiteral("x"));
                    m->setWindowOpacity(0);
                    m->popup(QPoint(120, 800));
                    QCoreApplication::processEvents();
                    const HWND hm = reinterpret_cast<HWND>(m->winId());
                    const bool top = (GetWindowLongPtrW(hm, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
                    const bool a1 = above(hm, hp);
                    SetWindowPos(hp, HWND_TOPMOST, 100, 900, 800, 60, SWP_NOACTIVATE); // как placeAppBar
                    const bool a2 = above(hm, hp);
                    if (fixed)
                        PanelMenu::raiseOpen();
                    const bool a3 = above(hm, hp);
                    fprintf(stderr, "%s: TOPMOST=%d, над панелью: сразу=%d, после её SetWindowPos=%d, после raiseOpen=%d\n", name, top, a1, a2, a3);
                    m->close();
                    if (fixed)
                        check(a1 && !a2 && a3, "PanelMenu: после поднятия панели меню возвращается наверх");
                    else
                        check(a1 && !a2, "эксперимент: QMenu после поднятия панели оказывается под ней (причина бага)");
                };
                QMenu plain(&panel);
                probe(&plain, "QMenu    ", false);
                PanelMenu mine(lookFor(1, true), &panel);
                mine.prepareSnapshot(nullptr);
                probe(&mine, "PanelMenu", true);
            }
            // Подгонка значков по оптической площади (чистая логика)
            {
                QImage img(100, 100, QImage::Format_ARGB32);
                img.fill(Qt::transparent);
                for (int y = 30; y < 50; ++y)
                    for (int x = 20; x < 60; ++x)
                        img.setPixel(x, y, qRgba(200, 40, 40, 255));
                qreal dens = 0;
                const QRect ink = IconCache::inkBounds(img, 48, &dens);
                check(ink == QRect(20, 30, 40, 20), "icon: рамка видимой части без прозрачных полей");
                check(dens > 0.99, "icon: плотность сплошной фигуры ≈ 1");
                QImage blank(64, 64, QImage::Format_ARGB32);
                blank.fill(Qt::transparent);
                check(IconCache::inkBounds(blank).isEmpty(), "icon: полностью прозрачный значок — пустая рамка");
                const QRectF sq = IconCache::fitRect(QSize(100, 100), 1.0, 40);
                check(qAbs(sq.width() - 36) < 0.01 && qAbs(sq.height() - 36) < 0.01 && qAbs(sq.x() - 2) < 0.01, "icon: квадрат в ячейке 40 → 36, по центру");
                const QRectF circle = IconCache::fitRect(QSize(100, 100), 0.785, 40);
                check(circle.width() > 39.9 && circle.width() <= 40.0, "icon: круг в ячейке 40 → 40 (равная площадь, но не больше ячейки)");
                const QRectF wide = IconCache::fitRect(QSize(200, 100), 1.0, 40);
                check(wide.width() <= 40.0 && qAbs(wide.width() / wide.height() - 2.0) < 0.01, "icon: широкий — не больше ячейки, пропорции сохранены");
                const QRectF big = IconCache::fitRect(QSize(100, 100), 1.0, 80);
                check(qAbs(big.width() - 72) < 0.01, "icon: размер пропорционален ячейке (80 → 72)");
                const QRectF tiny = IconCache::fitRect(QSize(10, 10), 0.3, 40);
                check(tiny.width() <= 40.0 && tiny.width() > 36.0, "icon: редкий глиф не раздувается больше ячейки");
                Demo::enable();
                IconCache cache;
                const Item demoItem{QStringLiteral("x"), QStringLiteral("demo:mail"), {}, QStringLiteral("demo:mail")};
                const QPixmap fit = cache.getFitted(demoItem, 48, 1.0);
                check(fit.width() == 48 && fit.height() == 48, "icon: подогнанный значок — квадрат ячейки");
                const QImage fi = fit.toImage();
                check(qAlpha(fi.pixel(1, 1)) == 0 && qAlpha(fi.pixel(24, 24)) > 0, "icon: у полнокадрового значка появились поля");
                check(cache.getFitted(demoItem, 48, 1.0).cacheKey() == fit.cacheKey(), "icon: результат кэшируется");
            }
            // Поиск секциями и области Ctrl+1…4 (чистая логика)
            {
                const auto mk = [](const char* n) { return Item{QString::fromLatin1(n), QString::fromLatin1(n), {}, {}}; };
                const QList<Item> none;
                auto a = SearchExtras::arrange({mk("A"), mk("B"), mk("C")}, {mk("S1"), mk("S2")}, none, {mk("F")}, {mk("W")});
                using K = SearchExtras::Kind;
                check(a.sections.size() == 5 && a.sections[0].kind == K::Best && a.sections[0].origin == K::Apps
                          && a.sections[1].kind == K::Apps && a.sections[2].kind == K::Settings
                          && a.sections[3].kind == K::Files && a.sections[4].kind == K::Web, "search: порядок секций");
                check(a.items.size() == 7 && a.items[0].name == QLatin1String("A") && a.sections[1].first == 1 && a.sections[1].count == 2
                          && a.sections[2].first == 3 && a.sections[4].first == 6, "search: лучшее — первое приложение, остальные по секциям");
                check(SearchExtras::scopeStart(a, 0) == 0 && SearchExtras::scopeStart(a, 1) == 0 && SearchExtras::scopeStart(a, 2) == 3
                          && SearchExtras::scopeStart(a, 3) == 5, "search: Ctrl+1…4 — первый элемент области");
                check(SearchExtras::scopeOfItem(a, 0) == 1 && SearchExtras::scopeOfItem(a, 4) == 2 && SearchExtras::scopeOfItem(a, 5) == 3
                          && SearchExtras::scopeOfItem(a, 6) == 0, "search: область элемента");
                auto c = SearchExtras::arrange({mk("A")}, {}, {mk("= 4")}, {mk("F")}, {mk("W")});
                check(c.sections.size() == 4 && c.sections[0].kind == K::Calc && c.sections[1].kind == K::Apps
                          && c.items[0].name == QLatin1String("= 4"), "search: калькулятор — отдельная секция сверху, без «лучшего»");
                auto s = SearchExtras::arrange({}, {mk("S1")}, none, {mk("F")}, {mk("W")});
                check(s.sections[0].kind == K::Best && s.sections[0].origin == K::Settings && SearchExtras::scopeStart(s, 1) == -1
                          && SearchExtras::scopeStart(s, 2) == 0, "search: нет приложений — лучшее из «Параметров», область «Приложения» пуста");
                auto e = SearchExtras::arrange({}, {}, none, none, none);
                check(e.items.isEmpty() && SearchExtras::scopeStart(e, 0) == -1, "search: пусто — областей нет");
                auto f = SearchExtras::arrange({}, {}, none, {mk("F")}, {mk("W")});
                check(f.sections.size() == 2 && f.sections[0].kind == K::Files, "search: без совпадений — только «Файлы» и «Интернет»");
            }
            runStdButtonsSelfTest([&check](bool ok, const char* what) { check(ok, what); });
            runMenuPanelSelfTest([&check](bool ok, const char* what) { check(ok, what); });
            runSearchSelfTest([&check](bool ok, const char* what) { check(ok, what); });
            // UX-правки меню (чистая логика): имена плиток, подложки, отмена, ось «Пуска», контраст мелкого текста
            {
                check(Config::displayName(QStringLiteral("MyPlayer.exe")) == QLatin1String("MyPlayer")
                          && Config::displayName(QStringLiteral("Figma.LNK")) == QLatin1String("Figma")
                          && Config::displayName(QStringLiteral("Steam — ярлык")) == QLatin1String("Steam")
                          && Config::displayName(QStringLiteral("node.js")) == QLatin1String("node.js")
                          && Config::displayName(QStringLiteral(".exe")) == QLatin1String(".exe"), "name: без .exe/.lnk и «— ярлык»");
                bool sameL = true, neutralBlack = true;
                for (const bool light : {false, true})
                    for (const QColor& c : {QColor(20, 20, 20), QColor(250, 250, 250), QColor(30, 200, 90), QColor(88, 101, 242), QColor(255, 90, 31)})
                    {
                        const QColor n = IconCache::normalizePlate(c, light, false);
                        sameL = sameL && qAbs(n.lightnessF() - (light ? 0.89 : 0.15)) < 0.01;
                    }
                neutralBlack = IconCache::isNeutralTone(IconCache::normalizePlate(QColor(10, 10, 10), false, false))
                               && !IconCache::isNeutralTone(IconCache::normalizePlate(QColor(30, 200, 90), false, false));
                check(sameL, "plate: одна светлота подложек (15 % тёмная, 89 % светлая)");
                check(neutralBlack, "plate: чёрный значок — нейтраль, цветной — свой тон");
                check(IconCache::normalizePlate(QColor(30, 200, 90), false, true).hslSaturationF()
                          < IconCache::normalizePlate(QColor(30, 200, 90), false, false).hslSaturationF() * 0.7, "plate: широкая плитка тише");
                check(Workspace::undoFraction(0, 0) == 1.0 && Workspace::undoFraction(Workspace::UndoMs, 0) == 0.0
                          && qAbs(Workspace::undoFraction(Workspace::UndoMs, Workspace::UndoMs / 2) - 0.5) < 0.001, "undo: 6 с, пауза не тратит время");
                const QRect menu(400, 500, 1000, 520);
                check(StartWindow::growOffset(menu, 24) == QPoint(0, 24) && StartWindow::growOffset(menu, 0).x() == 0 && StartWindow::growOffset(menu, 0).y() > 0, "open: меню поднимается снизу, без сдвига вбок");
                check(Theme::GroupHeader >= Theme::Scale::HitMin, "hit: вкладки групп не ниже 28");
                const bool wasLight = Theme::Light;
                for (const bool light : {false, true})
                {
                    Theme::Light = light;
                    check(SetUi::contrast(Theme::metaText(), Theme::Surface::window()) >= 4.5, "text: мелкий текст ≥ 4,5:1 к окну");
                }
                Theme::Light = wasLight;
                // Fluent: оттенок обоев — самый заметный цвет, у серых обоев его нет, мелкий текст читается на любом оттенке
                {
                    QImage im(90, 90, QImage::Format_RGB32);
                    im.fill(QColor(30, 90, 170));
                    for (int y = 0; y < 30; ++y)
                        for (int x = 0; x < 90; ++x)
                            im.setPixelColor(x, y, QColor(230, 140, 40));
                    const QColor s = PaperTint::pick(im);
                    check(s.isValid() && qAbs(s.hslHue() - 214) < 12, "paper: синие обои с рыжим краем дают синий");
                    im.fill(QColor(120, 122, 121));
                    check(!PaperTint::pick(im).isValid() && !PaperTint::pick(QImage()).isValid(), "paper: серые обои оттенка не дают");
                    bool readable = true;
                    Theme::OnAcrylic = true;
                    for (const bool light : {false, true})
                        for (int h = 0; h < 360; h += 15)
                        {
                            Theme::Light = light;
                            const Theme::Rgba keep = Theme::TextColor;
                            Theme::TextColor = Theme::Rgba::from(light ? QColor(0x1B, 0x1D, 0x23) : QColor(0xF5, 0xF6, 0xFA), 255);
                            const QColor bg = PaperTint::panel(QColor::fromHsl(h, 255, 128), light);
                            readable = readable && SetUi::contrast(Theme::metaText(), bg) >= 6.0 && SetUi::contrast(PaperTint::accent(QColor::fromHsl(h, 255, 128), light), bg) >= 3.0;
                            Theme::TextColor = keep;
                        }
                    Theme::OnAcrylic = Settings::get().skin == 3;
                    Theme::Light = wasLight;
                    check(readable, "paper: текст и акцент читаются на любом оттенке");
                    bool menus = true;   // меню правого клика: фон и текст из одной темы
                    for (int sk = 0; sk < 5; ++sk)
                        for (int th = 0; th < 2; ++th)
                        {
                            Settings t;
                            t.skin = sk;
                            t.theme = th;
                            t.apply();
                            menus = menus && SetUi::contrast(Theme::TextColor.color(), Theme::Rgba::from(Theme::MenuBg.color(), 255).color()) >= 7.0;
                        }
                    Settings::get().apply();
                    check(menus, "меню правого клика читается во всех стилях и темах");
                }
            }
            // Логика виджетов: выбор лимита, осадки и старый кэш, города, ввод времени
            for (const QString& e : ClaudeLimitsWidget::selfTest() + WeatherWidget::selfTest() + ClockWidget::selfTest() + CountdownWidget::selfTest() + IslandsWidget::selfTest() + IslandLink::selfTest() + LiveRim::selfTest() + PanelMenu::selfTest() + TimerWidget::selfTest() + DayStats::selfTest()
                                    + ClipboardWidget::selfTest() + WidgetOptions::selfTest() + RecentWidget::selfTest() + ShelfWidget::selfTest() + NotesWidget::selfTest()
                                    + MicWidget::selfTest() + Plans::selfTest() + PlanOpen::selfTest() + AppChooser::selfTest())
                check(false, qPrintable(e));
            if (fails == 0)
                fprintf(stderr, "selftest-menu: OK\n");
            return fails == 0 ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--render-menu") == 0 && i + 2 < argc)
        {
            // Служебное: снимок меню поверх макета панели. --render-menu app|app1|app-uwp|app-closed|start|island|tray|trayisland|trayicon|trayicon-na|power|player|empty файл.png [--light] [--style N] [--busy] [--noopen] [--sub N] [--all]
            int styleArg = 1;
            for (int j = 1; j + 1 < argc; ++j)
                if (qstrcmp(argv[j], "--style") == 0 || qstrcmp(argv[j], "--tbstyle") == 0)
                    styleArg = atoi(argv[j + 1]);
            QApplication app(argc, argv);
            setupApp(app);
            const QStringList a = app.arguments();
            Settings& s = Settings::get();
            Demo::enable();
            s = Settings();
            s.theme = a.contains(QStringLiteral("--light")) ? 1 : 0;
            s.taskbarStyle = std::clamp(styleArg, 1, 4);
            s.skin = std::min(s.taskbarStyleEff() - 1, 3);
            Skin::select(s.skin);
            Skin::current().preset(s);
            s.preset = 1;
            s.apply();
            Lang::load(QStringLiteral("ru"));
            if (a.contains(QStringLiteral("--all"))) // все виды элементов, в том числе кнопки (power, desktop, taskview)
            {
                s.taskbarItems.clear();
                for (const Taskbar::Kind& k : Taskbar::kinds())
                    s.taskbarItems.append({k.id, k.id, k.defSpan});
                s.taskbarItemsSet = true;
            }
            TaskbarWindow tw(true);
            constexpr int W = 1000, Bar = 50, H = 760;
            const QImage bar = tw.renderToImage(W);
            TaskbarLook look = tw.look();
            look.menuStyle = a.contains(QStringLiteral("--pane")); // фон меню «Пуск», как у живой панели
            const QString kind = QString::fromLocal8Bit(argv[i + 1]);
            PanelMenu m(look);
            int ax = 40;
            if (!tw.fillPreviewMenu(m, kind, W, &ax))
            {
                fprintf(stderr, "нет такого элемента на панели: %s\n", argv[i + 1]);
                return 2;
            }
            QImage out(W, H, QImage::Format_ARGB32_Premultiplied);
            out.fill(Theme::Light ? QColor(214, 220, 231) : QColor(28, 31, 40));
            QPainter p(&out);
            if (a.contains(QStringLiteral("--busy")))
            {
                const QColor bands[] = {QColor(230, 40, 40), QColor(250, 220, 40), QColor(30, 90, 230), QColor(20, 20, 20), QColor(250, 250, 250)};
                for (int x = 0, k = 0; x < W; x += 36, ++k)
                    p.fillRect(QRect(x, 0, 36, H), bands[k % 5]);
                QFont bf(QStringLiteral("Segoe UI"));
                bf.setPixelSize(30);
                bf.setBold(true);
                p.setFont(bf);
                p.setPen(Qt::white);
                for (int y = 20; y < H; y += 44)
                    p.drawText(40, y + 30, QStringLiteral("TEXT BEHIND THE MENU 0123456789 ABC"));
            }
            p.drawImage(0, H - Bar, bar);
            // Меню — там же, где его поставит панель: над верхней кромкой, не заходя на неё
            const QRect keepOut(0, H - Bar, W, Bar);
            QRect areaAll(0, 0, W, H);
            QRect area = areaAll;
            area.setBottom(keepOut.top() - 1);
            QAction* subAct = nullptr;
            if (!a.contains(QStringLiteral("--noopen")))
            {
                const int subAt = static_cast<int>(a.indexOf(QStringLiteral("--sub"))); // --sub N: какое по счёту подменю показать (с 0)
                int want = subAt >= 0 && subAt + 1 < a.size() ? a[subAt + 1].toInt() : 0, n = 0;
                for (QAction* act : m.actions())
                    if (act->menu() && n++ == want)
                        subAct = act;
            }
            m.prepareSnapshot(subAct);
            const QPoint rootPos = PanelMenu::placeRoot(area, QPoint(ax, keepOut.top()), m.size());
            p.drawPixmap(rootPos, m.grab());
            if (subAct)
            {
                auto* sub = qobject_cast<PanelMenu*>(subAct->menu());
                sub->prepareSnapshot(nullptr);
                const QRect itemRect = m.actionGeometry(subAct).translated(rootPos);
                const int edge = look.menuStyle ? 0 : PanelMenu::Shadow;
                const QRect parentVis(rootPos + QPoint(edge, edge), m.size() - QSize(2 * edge, 2 * edge));
                const PanelMenu::Sub pos = PanelMenu::placeSub(area, parentVis, itemRect, sub->size(), edge);
                p.drawPixmap(pos.pos, sub->grab());
            }
            p.end();
            return out.save(wideArg(i + 2)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--render-plate") == 0 && i + 1 < argc)
        {
            // Служебное: плашка дела календаря во всех видах, без окна на экране. --render-plate файл.png [--light]
            QApplication app(argc, argv);
            setupApp(app);
            Settings& s = Settings::get();
            Demo::enable();
            s = Settings();
            s.theme = app.arguments().contains(QStringLiteral("--light")) ? 1 : 0;
            s.apply();
            Lang::load(QStringLiteral("ru"));
            TaskbarWindow tw(true);
            tw.renderToImage(200); // оформление панели: от него шрифты
            return tw.planPlateShot().save(wideArg(i + 1)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--selftest-dim") == 0)
        {
            QApplication app(argc, argv);
            return ScreenDim::get()->selfTest();
        }
        if (qstrcmp(argv[i], "--render-lyrics") == 0 && i + 1 < argc)
        {
            // Служебное: текст песни по кадрам, столбиком, на цветном фоне. --render-lyrics файл.png [--light] [--line]
            QApplication app(argc, argv);
            setupApp(app);
            const QStringList a = app.arguments();
            Settings& s = Settings::get();
            Demo::enable();
            s = Settings();
            Lang::load(s.language);
            s.theme = a.contains(QStringLiteral("--light")) ? 1 : 0;
            s.apply();
            const bool en = Lang::current() == QLatin1String("en");
            const int zoom = std::max(1, qEnvironmentVariableIntValue("SM_SHOT_DPR"));
            const QList<Lyrics::Line> song = Lyrics::parse(en ? QStringLiteral("[00:06.00]<00:06.00>City <00:06.60>lights <00:07.30>are <00:07.60>fading<00:08.50>\n[00:10.00]And nobody asks us where we stayed until the morning\n[00:15.00]\n[00:20.00]Only silence beating") : QStringLiteral("[00:06.00]<00:06.00>Город <00:06.60>гаснет <00:07.30>за <00:07.60>стеклом<00:08.50>\n[00:10.00]И никто не спросит, где мы были до утра и сколько лет\n[00:15.00]\n[00:20.00]Это бьётся тишина"), 40000);
            const QList<QPair<int, int>> shots{{0, 120}, {0, 1500}, {5900, 200}, {5900, 1400}, {9400, 700}, {9400, 2600}, {14500, 1500}, {21000, 1200}}; // с какого места песни и сколько прожить
            QImage sheet(QSize(560, int(shots.size()) * 110) * zoom, QImage::Format_ARGB32_Premultiplied);
            sheet.setDevicePixelRatio(zoom);
            sheet.fill(qEnvironmentVariableIsSet("SM_SHOT_CLEAR") ? QColor(Qt::transparent) : s.theme == 1 ? QColor(0xB8, 0xC8, 0xD4) : QColor(0x2E, 0x4C, 0x5E));
            QPainter p(&sheet);
            for (int k = 0; k < shots.size(); ++k)
            {
                LyricsPane pane(nullptr);
                pane.setTextFont(QFont(QStringLiteral("Segoe UI")));
                pane.setTrack(QStringLiteral("Midnight Static"), QStringLiteral("Paper Rivers"), true);
                pane.setLines(song);
                LyricsPane::Now now;
                now.open = now.playing = true;
                now.pos = shots[k].first;
                now.music = QRect(400, 1000, 260, 44);
                now.bar = QRect(0, 1000, 1920, 50);
                now.wholeLine = a.contains(QStringLiteral("--line"));
                const QImage img = pane.shot(now, shots[k].second, zoom);
                p.drawImage(280 - img.width() / zoom / 2, k * 110 + 100 - img.height() / zoom, img);
            }
            p.end();
            return sheet.save(QString::fromLocal8Bit(argv[i + 1])) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--render-flyout") == 0 && i + 2 < argc)
        {
            // Служебное: снимок всплывающей панели с выдуманными данными поверх макета панели задач.
            // --render-flyout net|sound|battery|calendar|group|more|undo|monitor|energy файл.png [--light|--dark] [--style N] [--effect N] [--weeks] [--busy]
            // calendar: [--meet] [--plans] — выдуманные встречи и дела; [--day N] — рядом окошко дня N декабря, в нём:
            //   [--type "текст"] [--time Ч:мм] [--link адрес] [--telegram] [--app] [--picker] [--notime] [--edit] (правка первого дела дня); [--room N] — высота над панелью
            // battery: [--power 1|2|3]
            int styleArg = 1; // «--style» съедает сам Qt, поэтому читаем argv до QApplication
            for (int j = 1; j + 1 < argc; ++j)
                if (qstrcmp(argv[j], "--style") == 0 || qstrcmp(argv[j], "--tbstyle") == 0)
                    styleArg = atoi(argv[j + 1]);
            QApplication app(argc, argv);
            setupApp(app);
            const QStringList a = app.arguments();
            Settings& s = Settings::get();
            Demo::enable();
            s = Settings();
            s.theme = a.contains(QStringLiteral("--light")) ? 1 : 0;
            s.taskbarStyle = std::clamp(styleArg, 1, 4);
            s.skin = std::min(s.taskbarStyleEff() - 1, 3);
            Skin::select(s.skin);
            Skin::current().preset(s);
            s.preset = 1;
            if (const int ef = static_cast<int>(a.indexOf(QStringLiteral("--effect"))); ef >= 0 && ef + 1 < a.size())
                s.effect = static_cast<Settings::Effect>(std::clamp(a[ef + 1].toInt(), 0, 3)); // 0 Нет, 1 Акрил, 2 Размытие, 3 Жидкое стекло
            if (const int pa = static_cast<int>(a.indexOf(QStringLiteral("--panelaccent"))); pa >= 0 && pa + 1 < a.size())
                s.panelAccent = std::clamp(a[pa + 1].toInt(), 0, 1); // 0 монохром, 1 цвет акцента
            if (const int ac = static_cast<int>(a.indexOf(QStringLiteral("--accent"))); ac >= 0 && ac + 1 < a.size())
                s.accent = QColor(a[ac + 1]); // --accent #rrggbb: проверка, что акцент владельца не просачивается в панель
            s.apply();
            Lang::load(QStringLiteral("ru"));
            TaskbarWindow tw(true);
            const TaskbarLook look = tw.look();
            const QString kind = QString::fromLocal8Bit(argv[i + 1]);
            if (kind == QLatin1String("undo")) // плашка «Вернуть» над панелью
                return tw.undoShot(1000).save(wideArg(i + 2)) ? 0 : 1;
            std::unique_ptr<Flyout> fl;
            if (kind == QLatin1String("group")) // стопка группы меню
            {
                fl = std::make_unique<GroupFlyout>(look, GroupStack::demo());
                for (int n = 0; n < 20; ++n)
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20); // значки догружаются по одному
            }
            else if (kind == QLatin1String("tray")) // спрятанные значки трея: --count N
            {
                const int ci = static_cast<int>(a.indexOf(QStringLiteral("--count")));
                fl = std::make_unique<TrayFlyout>(look, tw.demoTrayFaces(ci >= 0 && ci + 1 < a.size() ? a[ci + 1].toInt() : 6));
            }
            else if (kind == QLatin1String("more")) // «+N»: спрятанные программы
                fl = std::make_unique<AppsFlyout>(look, tw.demoFaces(9));
            else if (kind == QLatin1String("monitor")) // --page 0…5 (обзор, ЦП, память, видео, диск, сеть) [--calm] [--lang код]
            {
                if (const int li = static_cast<int>(a.indexOf(QStringLiteral("--lang"))); li >= 0 && li + 1 < a.size())
                    Lang::load(a[li + 1]);
                const int pi = static_cast<int>(a.indexOf(QStringLiteral("--page")));
                auto* mon = new MonitorFlyout(look, MonitorFlyout::Page(pi >= 0 && pi + 1 < a.size() ? std::clamp(a[pi + 1].toInt(), 0, 5) : 0));
                mon->fillDemo(!a.contains(QStringLiteral("--calm")));
                fl.reset(mon);
            }
            else if (kind == QLatin1String("energy")) // --page 0…2 (день, месяц, год) [--empty] [--lang код]
            {
                if (const int li = static_cast<int>(a.indexOf(QStringLiteral("--lang"))); li >= 0 && li + 1 < a.size())
                    Lang::load(a[li + 1]);
                const int pi = static_cast<int>(a.indexOf(QStringLiteral("--page")));
                auto* en = new EnergyFlyout(look, EnergyFlyout::Page(pi >= 0 && pi + 1 < a.size() ? std::clamp(a[pi + 1].toInt(), 0, 2) : 0));
                en->fillDemo(a.contains(QStringLiteral("--empty")));
                fl.reset(en);
            }
            else if (kind == QLatin1String("calendar"))
            {
                const QDateTime now(QDate(2026, 12, 15), QTime(14, 37, 52));
                QList<CalendarFeed::Meeting> meet;
                const auto add = [&meet](int day, int h, int m, const char* title, bool call) {
                    const QDateTime from(QDate(2026, 12, day), QTime(h, m));
                    meet.append({QString::number(meet.size()), QString::fromUtf8(title), from, from.addSecs(1800),
                                 call ? QUrl(QStringLiteral("https://meet.google.com/abc-defg-hij")) : QUrl()});
                };
                add(9, 12, 0, "Приёмка", false);
                add(15, 10, 0, "Планёрка", true);
                add(15, 15, 30, "Созвон по ролику с заказчиком и монтажёром", true);
                add(15, 17, 0, "Разбор рендеров", false);
                for (int k = 0; k < 7; ++k)
                    add(18, 10 + k, 15, k % 2 ? "Обсудить макет" : "Созвон", k % 3 == 0);
                add(22, 11, 0, "Итоги года", false);
                Plans::Data plans; // --plans: выдуманные дела
                const auto plan = [&plans](int day, const char* at, const char* title, Plans::Repeat repeat = Plans::Repeat::None, bool done = false) {
                    Plans::Item it;
                    it.id = QString::number(plans.items.size());
                    it.text = QString::fromUtf8(title);
                    it.day = QDate(2026, 12, day);
                    it.time = QTime::fromString(QLatin1String(at), QStringLiteral("H:mm"));
                    it.repeat = repeat;
                    if (done) // у повтора отмечают день, а не само дело
                        repeat == Plans::Repeat::None ? void(it.done = true) : it.doneDays.append(it.day);
                    plans.items.append(it);
                };
                if (a.contains(QStringLiteral("--plans")))
                {
                    plan(9, "12:00", "Сдать отчёт");
                    plan(11, "", "Купить подарки");
                    plan(15, "17:00", "Отправить черновик");
                    plan(15, "", "Забрать посылку");
                    plan(15, "9:00", "Полить цветы", Plans::Repeat::Weekly, true);
                    plan(18, "12:00", "Сдать отчёт", Plans::Repeat::Weekly);
                    plan(22, "11:00", "Позвонить в сервис");
                    plan(22, "19:00", "Забрать заказ");
                    plan(24, "", "Упаковать подарки");
                    plan(31, "10:00", "Поздравить команду");
                    plan(31, "18:00", "Накрыть на стол");
                    plan(31, "21:00", "Позвонить родителям");
                }
                auto* cal = new CalendarFlyout(look, a.contains(QStringLiteral("--weeks")), &now, [&] {
                    WeatherWidget::Cached c; // --weather код [--night]: выдуманный прогноз
                    const int wi = static_cast<int>(a.indexOf(QStringLiteral("--weather")));
                    c.ok = wi >= 0 && wi + 1 < a.size();
                    c.at = now.toSecsSinceEpoch();
                    c.w.temp = 28;
                    c.w.feels = 31;
                    c.w.code = c.ok ? a[wi + 1].toInt() : 0;
                    c.w.day = !a.contains(QStringLiteral("--night"));
                    const int codes[] = {82, 3, 0, 61, 95};
                    for (int n = 0; n < 5; ++n)
                        c.w.days << WeatherWidget::Day{now.date().addDays(n).toString(Qt::ISODate), codes[n], 33.0 - n, 25.0 - n};
                    if (a.contains(QStringLiteral("--week"))) // --week: неделя по часам, для подробной погоды
                        for (int n = 0; n < 7; ++n)
                        {
                            const int wk[] = {82, 3, 0, 61, 95, 71, 2};
                            const bool cold = a.contains(QStringLiteral("--cold"));
                            const double mx = cold ? 2.0 - n * 3 : 33.0 - n % 5, mn = mx - 8;
                            WeatherWidget::FullDay f{{now.date().addDays(n).toString(Qt::ISODate), wk[n], mx, mn, wk[n] >= 51 ? 90 : 5}, 366, 1056, cold ? 1.0 : 9.0, 0, {}};
                            for (int h = 0; h < 24; ++h)
                            {
                                const double warm = std::max(0.0, std::sin((h - 5) / 20.0 * 3.14159)), wet = wk[n] >= 51 && h >= 16 && h < 21 ? 3.2 - std::abs(h - 18) : 0;
                                f.mm += wet;
                                f.hours << WeatherWidget::Hour{h, mn + (mx - mn) * warm, mn + (mx - mn) * warm + (cold ? -4 : 2), wet > 0 ? wk[n] : 3, wet > 0 ? 80 : 5, wet, 8 + 12 * warm, 135 + 5 * h,
                                                               90 - qRound(25 * warm), f.uv * warm};
                            }
                            c.w.week << f;
                        }
                    return c;
                }(), a.contains(QStringLiteral("--meet")) ? &meet : nullptr,
                    a.contains(QStringLiteral("--city")) ? QStringList{QStringLiteral("Europe/Moscow"), QStringLiteral("Asia/Yekaterinburg|Chelyabinsk")} : QStringList(), &plans,
                    a.indexOf(QStringLiteral("--room")) >= 0 ? a.value(a.indexOf(QStringLiteral("--room")) + 1).toInt() : 0);
                fl.reset(cal);
                const auto value = [&a](const char* key) {
                    const int k = static_cast<int>(a.indexOf(QLatin1String(key)));
                    return k >= 0 && k + 1 < a.size() ? a[k + 1] : QString();
                };
                if (const int d = value("--wx").toInt(); d > 0) // --wx 15 [--hour 18]: подробная погода этого числа
                {
                    cal->openWeather(QDate(2026, 12, d));
                    if (WeatherFlyout* wx = cal->weatherWindow(); wx && a.contains(QStringLiteral("--hour")))
                    {
                        wx->setHour(value("--hour").toInt());
                        wx->freezeRain(value("--rain").toInt()); // [--rain мс]: капли в этот миг
                    }
                }
                if (const int d = value("--day").toInt(); d > 0)
                {
                    QList<Item> apps;
                    for (const char* name : {"After Effects", "Asana", "Discord", "Google Chrome", "Spotify", "Telegram", "Unreal Editor"})
                        apps << Item{QLatin1String(name), QStringLiteral("demo:") + QLatin1String(name), {}, {}};
                    DayFlyout::setTestApps(apps, {apps[5], apps[0], apps[3]});
                    cal->openDay(QDate(2026, 12, d));
                    DayFlyout* day = cal->dayWindow();
                    if (a.contains(QStringLiteral("--edit")))
                        for (const Plans::Item& it : std::as_const(plans.items))
                            if (it.day.day() == d && it.time.isValid())
                            {
                                day->startEdit(it.id);
                                break;
                            }
                    if (const QString text = value("--type"); !text.isEmpty())
                        day->type(text);
                    if (const QString at = value("--time"); !at.isEmpty())
                        day->setTime(QTime::fromString(at, QStringLiteral("H:mm")));
                    if (const QString link = value("--link"); !link.isEmpty())
                        day->paste(link);
                    if (a.contains(QStringLiteral("--app")))
                        day->chooseApp(apps[0]);
                    if (a.contains(QStringLiteral("--telegram")))
                    {
                        day->chooseApp(apps[5]);
                        day->setWhat(QStringLiteral("@sasha_montage"));
                    }
                    if (a.contains(QStringLiteral("--notime")))
                        day->setNoTime(true);
                    if (a.contains(QStringLiteral("--picker")))
                        day->openPicker();
                }
            }
            else
            {
                Audio::setTestData({{QStringLiteral("d1"), QStringLiteral("Динамики (Realtek Audio)"), true}, {QStringLiteral("d2"), QStringLiteral("Наушники (USB)"), false}},
                                   {{QStringLiteral("C:/Program Files/Spotify/Spotify.exe"), QStringLiteral("Spotify"), 0.7f, false, true},
                                    {QStringLiteral("C:/Program Files/Google/Chrome/chrome.exe"), QStringLiteral("Chrome"), 0.4f, false, true},
                                    {Audio::systemSoundsKey(), QStringLiteral("Системные звуки"), 1.0f, false, true}});
                QuickFlyout::Demo d;
                d.snap.wifi = {true, true};
                d.snap.bt = {true, true};
                d.snap.radiosKnown = true;
                d.snap.netName = QStringLiteral("Studio-5G");
                d.snap.netWifi = true;
                d.snap.internet = true;
                d.lights = {{QStringLiteral("a"), QStringLiteral("LG ULTRAWIDE"), 70}};
                d.dim = a.contains(QStringLiteral("--dim")) ? 35 : 0;
                if (a.contains(QStringLiteral("--screens"))) // два экрана
                    d.lights.append({QStringLiteral("b"), QStringLiteral("DELL U2723QE"), 40});
                d.snap.nets = {{QStringLiteral("Studio-5G"), QStringLiteral("Studio-5G"), 82, true, true, true},
                               {QStringLiteral("Kitchen"), QStringLiteral("Kitchen"), 55, true, true, false},
                               {QStringLiteral("Neighbors_2.4"), QString(), 40, true, false, false},
                               {QStringLiteral("Guest"), QString(), 30, false, false, false},
                               {QStringLiteral("AndroidAP"), QString(), 22, true, false, false}};
                d.rate = {5.4e6, 0.31e6, 866000000, 1};
                d.device = QStringLiteral("Динамики (Realtek Audio)");
                if (const int pw = static_cast<int>(a.indexOf(QStringLiteral("--power"))); pw >= 0 && pw + 1 < a.size())
                {
                    const int k = a[pw + 1].toInt(); // 1 — от батареи, 2 — заряжается, 3 — от сети
                    d.charging = k == 2;
                    d.plugged = k == 2 || k == 3;
                    d.leftMin = k == 1 ? 160 : -1;
                }
                if (kind == QLatin1String("hint")) // подсказка первого раза у острова звука
                {
                    fl = std::make_unique<HintFlyout>(look, TXT("Быстрые переключатели"), tw.soundHintText(), TXT("Больше не показывать"), TXT("Понятно"));
                }
                else
                {
                const QuickFlyout::Section sec = kind == QLatin1String("sound") ? QuickFlyout::Section::Sound : (kind == QLatin1String("battery") ? QuickFlyout::Section::Battery : (kind == QLatin1String("light") ? QuickFlyout::Section::Light : QuickFlyout::Section::Net));
                fl = std::make_unique<QuickFlyout>(look, sec, &d);
                }
            }
            const QPixmap pm = fl->grab();
            constexpr int W = 1000, Bar = 50, Top = 24;
            const QImage bar = tw.renderToImage(W);
            // Окошко дня стоит слева от календаря, нижние края на одной линии
            const auto* cal = qobject_cast<CalendarFlyout*>(fl.get());
            Flyout* side = cal ? cal->companion() : nullptr;
            const QPixmap spm = side ? side->grab() : QPixmap();
            const int main = static_cast<int>(pm.height() / pm.devicePixelRatio());
            const int tall = std::max(main, side ? static_cast<int>(spm.height() / spm.devicePixelRatio()) : 0);
            const int H = Top + tall - Flyout::Shadow + Flyout::Gap + Bar;
            QImage out(W, H, QImage::Format_ARGB32_Premultiplied);
            out.fill(Theme::Light ? QColor(214, 220, 231) : QColor(28, 31, 40));
            QPainter p(&out);
            if (a.contains(QStringLiteral("--busy")))
            {
                // Пёстрые полосы и крупный текст за панелью: сразу видно, просвечивает ли она
                const QColor bands[] = {QColor(230, 40, 40), QColor(250, 220, 40), QColor(30, 90, 230), QColor(20, 20, 20), QColor(250, 250, 250)};
                for (int x = 0, k = 0; x < W; x += 36, ++k)
                    p.fillRect(QRect(x, 0, 36, H), bands[k % 5]);
                QFont bf(QStringLiteral("Segoe UI"));
                bf.setPixelSize(30);
                bf.setBold(true);
                p.setFont(bf);
                p.setPen(Qt::white);
                for (int y = 20; y < H; y += 44)
                    p.drawText(40, y + 30, QStringLiteral("TEXT BEHIND THE PANEL 0123456789 ABC"));
                p.setPen(Qt::black);
                for (int y = 42; y < H; y += 44)
                    p.drawText(120, y + 30, QStringLiteral("window text window text window"));
            }
            {
                // Плотность заливки панели: до правки и после (для проверки)
                const QColor pb = Theme::PanelBg.color();
                qreal ra = pb.alphaF() * look.fillK;
                ra += (1 - ra) * look.dense;
                fprintf(stderr, "flyout fill alpha: raw=%d final=%d\n", qRound(std::clamp(ra, 0.0, 1.0) * 255), Flyout::fillColor(look).alpha());
            }
            p.drawImage(0, H - Bar, bar);
            const int fx = W - static_cast<int>(pm.width() / pm.devicePixelRatio()) - 60;
            p.drawPixmap(fx, Top - Flyout::Shadow + tall - main, pm);
            if (side)
                p.drawPixmap(fx + Flyout::Shadow - Flyout::Side - (static_cast<int>(spm.width() / spm.devicePixelRatio()) - Flyout::Shadow),
                             Top - Flyout::Shadow + tall - static_cast<int>(spm.height() / spm.devicePixelRatio()), spm);
            p.end();
            return out.save(wideArg(i + 2)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--write-ico") == 0 && i + 1 < argc)
        {
            // Служебное: сохранить иконку программы в .ico (она встраивается в exe через app.rc).
            QGuiApplication app(argc, argv);
            return AppIcon::writeIco(wideArg(i + 1)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--apply-skin") == 0 && i + 1 < argc)
        {
            // Служебное: StartMenu.exe --apply-skin 0..3 — включить стиль с его стандартными цветами.
            QGuiApplication app(argc, argv);
            app.setApplicationName("StartMenu");
            Settings& s = Settings::get();
            s.load();
            s.skin = std::clamp(atoi(argv[i + 1]), 0, 3);
            Skin::select(s.skin);
            Skin::current().preset(s);
            s.preset = 1;
            s.save();
            return 0;
        }
        if (qstrcmp(argv[i], "--selftest-dockdata") == 0)
        {
            // Служебное: данные плиток-виджетов (без экрана). Работает с копиями во временной папке. Код 0 — всё в порядке.
            QApplication app(argc, argv);
            setupApp(app);
            int fails = 0;
            auto check = [&fails](bool ok, const char* what) { if (!ok) { ++fails; fprintf(stderr, "FAIL: %s\n", what); } };
            QTemporaryDir tmp;
            check(tmp.isValid(), "temp dir");
            Config& c = Config::instance();

            // 1. Старый файл без виджетов: load -> save даёт те же байты
            const QString real = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/items.json");
            const QString copy = tmp.filePath(QStringLiteral("items.json"));
            if (QFile::exists(real))
            {
                QFile::copy(real, copy);
                QFile f1(copy);
                f1.open(QIODevice::ReadOnly);
                const QByteArray before = f1.readAll();
                f1.close();
                c.setFileOverride(copy);
                c.load();
                c.save();
                QFile f2(copy);
                f2.open(QIODevice::ReadOnly);
                check(f2.readAll() == before, "items.json без виджетов не байт-в-байт");
                f2.close();
            }

            // 2. Вставка, round-trip, findWidget/remove
            const QString file = tmp.filePath(QStringLiteral("w.json"));
            c.setFileOverride(file);
            c.load();
            c.insertWidgetDefault(QStringLiteral("notes"), QSize(4, 4));
            c.insertWidgetDefault(QStringLiteral("weather"), QSize(40, 1)); // зажмётся до 16x2
            WidgetSpot sp = c.findWidget(QStringLiteral("weather"));
            check(sp.valid(), "findWidget после вставки");
            const Tile& wt = c.layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile];
            check(wt.cells == QSize(16, 2), "cells зажаты до 16x2");
            c.save();
            c.load();
            sp = c.findWidget(QStringLiteral("notes"));
            check(sp.valid(), "виджет пережил save/load");
            check(sp.valid() && c.layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].cells == QSize(4, 4), "cells round-trip");
            check(!c.findWidget(QStringLiteral("nope")).valid(), "findWidget неизвестного");

            // 3. Дубли по слоям: остаётся первый; неизвестный id не удаляется; виджет не в папке; listMode выкл
            Tile dup;
            dup.widget = QStringLiteral("notes");
            dup.cells = QSize(3, 3);
            c.layouts().append(Layout{QStringLiteral("L2"), {}});
            Group g2;
            g2.listMode = true;
            g2.tiles().append(dup);
            Tile unk;
            unk.widget = QStringLiteral("unknown-xyz");
            unk.cells = QSize(1, 99);
            unk.isFolder = true;
            unk.children = {Item{QStringLiteral("a"), QStringLiteral("a"), {}, {}}, Item{QStringLiteral("b"), QStringLiteral("b"), {}, {}}};
            g2.tiles().append(unk);
            c.layouts()[1].groups.append(g2);
            c.normalize();
            int notesCount = 0;
            for (const Layout& l : c.layouts())
                for (const Group& g : l.groups)
                    for (const Tab& tb : g.tabs)
                        for (const Tile& t : tb.tiles)
                            if (t.widget == QLatin1String("notes"))
                                ++notesCount;
            check(notesCount == 1, "дубль id удалён, остался один");
            check(c.layouts()[0].groups.size() >= 1 && c.findWidget(QStringLiteral("notes")).layout == 0, "остался первый");
            const WidgetSpot us = c.findWidget(QStringLiteral("unknown-xyz"));
            check(us.valid(), "неизвестный id не удалён");
            if (us.valid())
            {
                const Group& g = c.layouts()[us.layout].groups[us.group];
                const Tile& t = g.tabs[us.tab].tiles[us.tile];
                check(!t.isFolder && t.children.isEmpty(), "виджет не папка");
                check(t.cells == QSize(2, 8), "cells зажаты 2..16 x 2..8");
                check(!g.listMode, "listMode выключен");
            }
            check(c.removeWidgetTile(QStringLiteral("notes")), "removeWidgetTile");
            check(!c.findWidget(QStringLiteral("notes")).valid() && !c.removeWidgetTile(QStringLiteral("notes")), "после remove не найден");

            // 4. Settings: mode 0..4, back 1..3
            WidgetCfg wc = WidgetCfg::fromJson(QStringLiteral("x"), QJsonObject{{"mode", 9}, {"back", 7}});
            check(wc.mode == 4 && wc.back == 3, "clamp mode/back");
            wc = WidgetCfg::fromJson(QStringLiteral("x"), QJsonObject{{"mode", 4}, {"back", 2}});
            const WidgetCfg wc2 = WidgetCfg::fromJson(QStringLiteral("x"), wc.toJson());
            check(wc2.mode == 4 && wc2.back == 2, "mode/back round-trip");
            check(WidgetCfg::fromJson(QStringLiteral("x"), QJsonObject{{"mode", 1}}).back == 3, "старый файл: back = 3");

            fprintf(stderr, fails ? "dockdata: FAIL (%d)\n" : "dockdata: OK\n", fails);
            return fails ? 1 : 0;
        }
        if (qstrcmp(argv[i], "--selftest-review") == 0 && i + 1 < argc)
        {
            // Служебное (временно): проверка находок ревью на КОПИЯХ файлов в отдельной папке.
            QApplication app(argc, argv);
            setupApp(app);
            const QString dir = app.arguments()[i + 1];
            QDir().mkpath(dir);
            QFile out(dir + QStringLiteral("/review.txt"));
            out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Unbuffered);
            auto log = [&out](const QString& s) { out.write((s + QStringLiteral("\n")).toUtf8()); out.flush(); };
            auto groupCount = [] { int n = 0; for (const auto& l : Config::instance().layouts()) n += int(l.groups.size()); return n; };

            // 1. Потеря данных: файл на миг не открылся → загрузились пустые → save() затирает файл и .bak
            const QString real = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/items.json");
            const QString copy = dir + QStringLiteral("/items.json");
            QFile::remove(copy);
            QFile::remove(copy + QStringLiteral(".bak"));
            QFile::copy(real, copy);
            Config& c = Config::instance();
            c.setFileOverride(copy);
            c.load();
            log(QStringLiteral("[1] групп в копии: %1, размер %2 байт").arg(groupCount()).arg(QFileInfo(copy).size()));
            HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(copy.utf16()), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            c.load();
            log(QStringLiteral("[1] файл занят другим процессом → загружено групп: %1").arg(groupCount()));
            CloseHandle(h);
            c.save();
            log(QStringLiteral("[1] после 1-го save(): items.json %1 байт, .bak %2 байт").arg(QFileInfo(copy).size()).arg(QFileInfo(copy + QStringLiteral(".bak")).size()));
            c.save();
            log(QStringLiteral("[1] после 2-го save(): items.json %1 байт, .bak %2 байт").arg(QFileInfo(copy).size()).arg(QFileInfo(copy + QStringLiteral(".bak")).size()));

            // 2. Юникод в аргументах: третий аргумент — путь с «日本 é»
            log(QStringLiteral("[2] аргумент как его видит --pin: %1").arg(wideArg(i + 2)));

            // 3. Калькулятор: глубокая рекурсия (последним — может уронить процесс)
            for (int n : {100, 1000, 5000, 20000, 32767})
            {
                log(QStringLiteral("[3] считаю %1 минусов…").arg(n));
                double r = 0;
                SearchExtras::calculate(QString(n, QLatin1Char('-')) + QStringLiteral("1"), r);
                log(QStringLiteral("[3] %1 минусов — без падения").arg(n));
            }
            log(QStringLiteral("[done]"));
            return 0;
        }
        if (qstrcmp(argv[i], "--selftest-loose") == 0 && i + 2 < argc)
        {
            // Служебное: проверка свободных ярлыков без экрана. Читает раскладку из файла (копии), «мышью» тащит плитки
            // из группы на пустое место и пишет итог в текстовый файл. --selftest-loose <items.json> <отчёт.txt>
            QApplication app(argc, argv);
            setupApp(app);
            Settings::get().load();
            Lang::load(QStringLiteral("en"));
            Config::instance().setFileOverride(wideArg(i + 1));
            Config::instance().load();
            IconCache icons;
            Workspace w(&icons);
            w.resize(1100, 500);
            w.show();
            QCoreApplication::processEvents();
            QStringList log;
            auto summary = [&](const QString& what) {
                log << what;
                const auto& groups = Config::instance().groups();
                for (int g = 0; g < groups.size(); ++g)
                {
                    QStringList names;
                    for (const Tile& t : groups[g].tiles())
                        names << t.item.name;
                    log << QStringLiteral("  [%1] %2 col=%3 loose=%4 tiles=%5").arg(g).arg(groups[g].loose ? QStringLiteral("(loose)") : groups[g].title())
                               .arg(groups[g].column).arg(groups[g].loose).arg(names.join(QStringLiteral(",")));
                }
            };
            auto drag = [&](int g, int t, QPoint to) {
                const QPoint from = w.tileViewRect(g, t).center();
                auto send = [&](QEvent::Type type, QPoint p, Qt::MouseButton b, Qt::MouseButtons bs) {
                    QMouseEvent ev(type, QPointF(p), QPointF(w.mapToGlobal(p)), b, bs, Qt::NoModifier);
                    QCoreApplication::sendEvent(&w, &ev);
                };
                send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
                send(QEvent::MouseMove, from + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
                QCoreApplication::processEvents();
            };
            summary(QStringLiteral("start"));
            drag(0, 0, QPoint(950, 440));            // из группы — на пустое место справа (новая колонка)
            summary(QStringLiteral("group tile -> empty space, new column"));
            drag(1, 0, QPoint(300, 460));            // свободный ярлык — на пустое место под колонкой 0
            summary(QStringLiteral("loose tile -> empty space under column 0"));
            const auto& gs = Config::instance().groups();
            drag(int(gs.size()) - 1, 0, QPoint(950, 460)); // из последнего блока на пустое место справа
            summary(QStringLiteral("last block tile -> empty space right"));
            QFile out(wideArg(i + 2));
            if (out.open(QIODevice::WriteOnly | QIODevice::Text))
                out.write(log.join(QLatin1Char('\n')).toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--selftest-dock") == 0)
        {
            // Служебное: плитки-виджеты в Workspace без экрана, на временной раскладке. Код 0 — всё в порядке.
            QApplication app(argc, argv);
            setupApp(app);
            Lang::load(QStringLiteral("en"));
            Settings::get() = Settings();
            Settings::get().apply();
            int fails = 0;
            auto check = [&fails](bool ok, const char* what) { if (!ok) { ++fails; fprintf(stderr, "FAIL: %s\n", what); } };
            // До своей рабочей области: у проверок меню своя, две сразу на одних плитках не живут
            runMenuFixSelfTest([&check](bool ok, const char* what) { check(ok, what); });
            QTemporaryDir tmp;
            Config& c = Config::instance();
            c.setFileOverride(tmp.filePath(QStringLiteral("items.json")));
            c.load();
            auto mk = [](const QString& n, TileSize s) {
                Tile t;
                t.item = Item{n, QStringLiteral("C:/selftest/") + n + QStringLiteral(".exe"), {}, {}};
                t.size = s;
                return t;
            };
            Group a;
            a.title() = QStringLiteral("A");
            a.width = 8;
            for (int k = 0; k < 8; ++k)
                a.tiles().append(mk(QStringLiteral("a%1").arg(k), k == 3 ? TileSize::Wide : TileSize::Medium));
            Group b;
            b.title() = QStringLiteral("B");
            b.width = 8;
            b.column = 1;
            b.tiles() = {mk(QStringLiteral("b0"), TileSize::Large), mk(QStringLiteral("b1"), TileSize::Medium),
                         mk(QStringLiteral("b2"), TileSize::Medium)}; // справа под b1/b2 — дыра 4×2
            c.groups() = {a, b};
            c.normalize();
            c.save();
            QList<Group> replay = c.groups();

            IconCache icons;
            Workspace w(&icons);
            int launched = 0, undockMode = -1;
            QObject::connect(&w, &Workspace::launched, [&] { ++launched; });
            QObject::connect(&w, &Workspace::widgetUndock, [&](const QString&, int mode, const QPoint&) { undockMode = mode; });
            w.setAttribute(Qt::WA_DontShowOnScreen);
            w.resize(1100, 560);
            w.show();
            w.reload();
            QCoreApplication::processEvents();
            {
                // Ползунок правого клика сохраняет настройки: подогнанный размер значков обязан остаться
                const int cell = Theme::Cell, icon = Theme::IconMedium;
                check(cell != Settings::get().cell, "ячейка: раскладка подогнала размер под окно");
                Settings::get().apply();
                check(Theme::Cell == cell && Theme::IconMedium == icon, "ячейка: сохранение настроек не сжимает значки");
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
            auto indexOf = [&](int g, const QString& name) {
                const auto& ts = c.groups()[g].tiles();
                for (int t = 0; t < ts.size(); ++t)
                    if (!ts[t].isWidget() && ts[t].item.name == name)
                        return t;
                return -1;
            };
            // Перестановка мышью: X — перед Y (за левый край Y, чтобы не попасть «в папку»)
            int gA = 0;   // где сейчас группа A (виджет встаёт отдельным блоком и может сдвинуть её номер)
            auto moveBefore = [&](const QString& x, const QString& y) {
                const QRect from = w.tileViewRect(gA, indexOf(gA, x)), to = w.tileViewRect(gA, indexOf(gA, y));
                drag(from.center(), QPoint(to.left() + 3, to.center().y()));
                QList<Tile>& rt = replay[0].tiles();
                int xi = -1;
                for (int k = 0; k < rt.size(); ++k)
                    if (rt[k].item.name == x)
                        xi = k;
                const Tile moved = rt.takeAt(xi);
                for (int k = 0; k < rt.size(); ++k)
                    if (rt[k].item.name == y)
                    {
                        rt.insert(k, moved);
                        break;
                    }
            };
            auto layoutOf = [&] {
                QList<QRect> out;
                for (int g = 0; g < c.groups().size(); ++g)
                {
                    out << w.groupViewRect(g);
                    for (int t = 0; t < c.groups()[g].tiles().size(); ++t)
                        out << w.tileViewRect(g, t);
                }
                return out;
            };
            auto names = [&] {
                QStringList out;
                for (const Group& g : c.groups())
                    for (const Tile& t : g.tiles())
                        out << (t.isWidget() ? QStringLiteral("[") + t.widget + QStringLiteral("]") : t.item.name);
                return out.join(QLatin1Char(','));
            };

            // 1. Прикрепить 4×4 в группу A
            check(w.dockWidget(QStringLiteral("notes"), QSize(4, 4), w.tileViewRect(0, 1).center()), "dockWidget в группу");
            const WidgetSpot sp = c.findWidget(QStringLiteral("notes"));
            check(sp.valid() && c.groups()[sp.group].loose && c.groups()[sp.group].tiles().size() == 1, "виджет — отдельный блок, не в группе");
            for (int g = 0; g < c.groups().size(); ++g)
                if (indexOf(g, QStringLiteral("a0")) >= 0)
                    gA = g;
            check(!w.widgetViewRect(QStringLiteral("notes")).isEmpty(), "у виджета есть место на экране");
            // Клик без движения по виджету ничего не запускает
            const QPoint wc = w.widgetViewRect(QStringLiteral("notes")).center();
            send(QEvent::MouseButtonPress, wc, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, wc, Qt::LeftButton, Qt::NoButton);
            check(launched == 0, "клик по виджету не запускает");

            // 2. Переставить две плитки при виджете
            moveBefore(QStringLiteral("a0"), QStringLiteral("a5"));
            moveBefore(QStringLiteral("a6"), QStringLiteral("a2"));
            fprintf(stderr, "with widget: %s\n", qPrintable(names()));

            // 3. Отрыв и отмена (Escape) — Config не меняется
            {
                const QString before = names();
                const QPoint p = w.widgetViewRect(QStringLiteral("notes")).center();
                send(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
                send(QEvent::MouseMove, p + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseMove, QPoint(-300, -300), Qt::NoButton, Qt::LeftButton);
                check(w.cancelDrag(), "cancelDrag при отрыве");
                send(QEvent::MouseButtonRelease, QPoint(-300, -300), Qt::LeftButton, Qt::NoButton);
                check(names() == before && c.findWidget(QStringLiteral("notes")).valid(), "отмена отрыва не меняет раскладку");
            }
            // 4. Открепить отрывом: вытащить за край и отпустить вне меню
            {
                const QPoint p = w.widgetViewRect(QStringLiteral("notes")).center();
                send(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
                send(QEvent::MouseMove, p + QPoint(30, 0), Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseMove, QPoint(-300, -300), Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseButtonRelease, QPoint(-300, -300), Qt::LeftButton, Qt::NoButton);
                QCoreApplication::processEvents();
            }
            check(!c.findWidget(QStringLiteral("notes")).valid() && undockMode == 3, "откреплён отрывом (mode 3)");

            // 5. Раскладка = «без виджета с теми же перестановками»
            w.reload();
            const QString namesA = names();
            const QList<QRect> layoutA = layoutOf();
            c.groups() = replay;
            c.normalize();
            w.reload();
            check(namesA == names(), "порядок плиток как без виджета");
            check(layoutA == layoutOf(), "раскладка как без виджета");
            fprintf(stderr, "after undock: %s\n", qPrintable(namesA));
            {
                // «Добавить виджет»: сперва настройка, потом плитка; второй раз тот же виджет не двоится
                QStringList log;
                w.widgetAdopt = [&](const QString& id) { log << (c.findWidget(id).valid() ? QStringLiteral("поздно") : id); };
                const auto conn = QObject::connect(&w, &Workspace::widgetAdded, [&](const QString& id, bool ok) { log << (ok ? QStringLiteral("+") : QStringLiteral("-")) + id; });
                const QPoint at(w.width() / 2, w.height() - 30);
                const bool ok = w.addWidgetAt(QStringLiteral("notes"), at);
                check(ok && c.findWidget(QStringLiteral("notes")).valid() && log == QStringList({QStringLiteral("notes"), QStringLiteral("+notes")}), "добавить виджет: встал плиткой");
                w.addWidgetAt(QStringLiteral("notes"), at);
                int n = 0;
                for (const Group& g : c.groups())
                    for (const Tile& t : g.tiles())
                        n += t.widget == QLatin1String("notes");
                check(n == 1, "добавить виджет: не двоится");
                w.widgetAdopt = {};
                QObject::disconnect(conn);
                c.removeWidgetTile(QStringLiteral("notes"));
                c.groups() = replay;
                c.normalize();
                w.reload();
            }

            // 6. Дыра в группе B: виджет 4×2 встаёт в неё без сдвигов
            const QRect b1 = w.tileViewRect(1, 1);
            const QPoint hole(b1.left() + 5, b1.bottom() + 15);
            Workspace::WidgetDropInfo di = w.widgetDropAt(hole, QSize(4, 2), QStringLiteral("weather"));
            check(di.valid && !di.newGroup && di.group == 1 && di.shifted == 0 && di.target.contains(hole), "дыра — 0 сдвинутых");
            di = w.widgetDropAt(w.tileViewRect(1, 0).topLeft() + QPoint(10, 10), QSize(4, 2), QStringLiteral("weather"));
            check(di.valid && di.shifted > 0, "поверх плитки — со сдвигом");
            // 7. Пустое место колонки — блок свободных, без сдвигов
            const QPoint empty(w.groupViewRect(0).center().x(), w.groupViewRect(0).bottom() + 40);
            di = w.widgetDropAt(empty, QSize(4, 4), QStringLiteral("clock"));
            check(di.valid && di.newGroup && di.shifted == 0, "NewGroup — 0 сдвинутых");
            check(w.dockWidget(QStringLiteral("clock"), QSize(4, 4), empty), "dockWidget на пустое место");
            const WidgetSpot cs = c.findWidget(QStringLiteral("clock"));
            check(cs.valid() && c.groups()[cs.group].loose, "виджет в блоке свободных ярлыков");
            // 8. Размер: группа растёт вслед за виджетом, но не шире 16 ячеек и не выше 8
            w.setDockCells(QStringLiteral("clock"), QSize(20, 20));
            const WidgetSpot cs2 = c.findWidget(QStringLiteral("clock"));
            check(cs2.valid() && c.groups()[cs2.group].tiles()[cs2.tile].cells == QSize(16, 8)
                  && c.groups()[cs2.group].width == 16, "setDockCells в пределах (группа выросла)");
            // 10. Живой показ: над меню появляется отдельный блок-заготовка, отмена возвращает раскладку
            {
                const int before = int(c.groups().size());
                const QString namesBefore = names();
                w.previewWidgetDrop(QPoint(w.width() - 10, 40), QSize(4, 4), QStringLiteral("timer"));
                check(int(c.groups().size()) == before + 1 && names().contains(QStringLiteral("[drop:preview]")), "показ: блок-заготовка");
                w.previewWidgetDrop(QPoint(w.groupViewRect(0).left() + 4, w.groupViewRect(0).top() + 10), QSize(4, 4), QStringLiteral("timer"));
                check(int(c.groups().size()) == before + 1, "показ: заготовка одна, переехала");
                w.clearWidgetDropPreview();
                check(int(c.groups().size()) == before && names() == namesBefore, "показ отменён — раскладка прежняя");
            }
            // 9. Виджет ушёл — группа возвращает ширину, что была до него
            {
                const int gi = cs2.group;
                const int before = c.groups()[gi].widthBeforeWidget;
                Tile keep;
                keep.item = Config::itemFromPath(QDir::homePath());
                c.groups()[gi].tiles().append(keep);   // чтобы группа не исчезла
                c.removeWidgetTile(QStringLiteral("clock"));
                check(before >= 0 && c.groups()[gi].width == before && c.groups()[gi].widthBeforeWidget == -1,
                      "после ухода виджета ширина группы прежняя");
            }

            // 12. Стопка: собрать, полистать колесом и точкой, перенести целиком, вынуть, положить мышью
            {
                const QList<Group> keepGroups = c.groups();
                const auto tileOf = [&](const char* id) {
                    const WidgetSpot s = c.findWidget(QString::fromLatin1(id));
                    return s.valid() ? c.layouts()[s.layout].groups[s.group].tabs[s.tab].tiles[s.tile] : Tile{};
                };
                const auto ids = [&](const char* id) { return tileOf(id).widgetIds().join(QLatin1Char(',')); };
                QHash<QString, QWidget*> live;
                w.widgetFor = [&](const QString& id) -> QWidget* {
                    if (!live.contains(id))
                        live.insert(id, new QWidget(&w));
                    return live.value(id);
                };
                QStringList adopted;
                w.widgetAdopt = [&](const QString& id) { adopted << id; };
                w.widgetCells = [](const QString&) { return QSize(4, 4); };
                w.minCellsFor = [](const QString& id) { return id == QLatin1String("mixer") ? QSize(6, 5) : QSize(2, 2); };
                c.insertWidgetDefault(QStringLiteral("weather"), QSize(4, 4));
                w.refit();
                w.reload();
                const QRect single = live.value(QStringLiteral("weather"))->geometry();
                check(w.addToStack(QStringLiteral("clock"), QStringLiteral("weather")) && ids("weather") == QLatin1String("weather,clock")
                          && tileOf("weather").widget == QLatin1String("clock") && adopted == QStringList{QStringLiteral("clock")},
                      "стопка: второй виджет лёг сверху и записан как «в меню»");
                check(live.value(QStringLiteral("clock"))->isVisible() && !live.value(QStringLiteral("weather"))->isVisible(), "стопка: виден один");
                check(live.value(QStringLiteral("clock"))->width() < single.width(), "стопка: справа место под точки");
                w.addToStack(QStringLiteral("mixer"), QStringLiteral("clock"));
                check(tileOf("mixer").cells == QSize(6, 5), "стопка: подросла под самый большой виджет");
                w.setDockCells(QStringLiteral("mixer"), QSize(3, 3));
                check(tileOf("mixer").cells == QSize(6, 5), "стопка: меньше наибольшего из минимумов не сжать");
                c.save();
                c.load();
                w.reload();
                check(ids("mixer") == QLatin1String("weather,clock,mixer") && tileOf("weather").widget == QLatin1String("mixer"), "стопка: пережила запись");

                const auto wheel = [&](int delta) {
                    const QPoint at = w.widgetViewRect(tileOf("weather").widget).center();
                    QWheelEvent ev(QPointF(at), QPointF(w.mapToGlobal(at)), QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(&w, &ev);
                };
                wheel(-120);
                check(tileOf("weather").widget == QLatin1String("weather") && live.value(QStringLiteral("weather"))->isVisible()
                          && !live.value(QStringLiteral("mixer"))->isVisible(), "стопка: колесо вниз — следующий, после последнего первый");
                wheel(60);
                check(tileOf("weather").widget == QLatin1String("weather"), "стопка: полщелчка не листают");
                wheel(60);
                check(tileOf("weather").widget == QLatin1String("mixer"), "стопка: колесо вверх — предыдущий");
                {
                    const QRect r = w.widgetViewRect(QStringLiteral("mixer"));
                    // Верхняя точка: чёрточка последнего внизу, над ней две точки
                    const QPoint dot(r.right() - 10, r.top() + (r.height() - 6 - 30) / 2 + 2);
                    send(QEvent::MouseButtonPress, dot, Qt::LeftButton, Qt::LeftButton);
                    send(QEvent::MouseButtonRelease, dot, Qt::LeftButton, Qt::NoButton);
                    check(tileOf("mixer").widget == QLatin1String("weather"), "стопка: щелчок по точке открывает её виджет");
                }
                // Перенос мышью за край плитки: стопка едет целиком
                {
                    const QRect r = w.widgetViewRect(QStringLiteral("weather"));
                    drag(QPoint(r.center().x(), r.top() + 7), QPoint(w.groupViewRect(0).left() + 4, w.groupViewRect(0).top() + 10));
                    check(ids("weather") == QLatin1String("weather,clock,mixer"), "стопка: переезжает целиком");
                }
                check(w.takeFromStack(QStringLiteral("clock")) && ids("clock") == QLatin1String("clock") && ids("mixer") == QLatin1String("weather,mixer"),
                      "стопка: вынули — отдельная плитка");
                {
                    const QRect r = w.widgetViewRect(QStringLiteral("clock")), host = w.widgetViewRect(QStringLiteral("weather"));
                    drag(QPoint(r.center().x(), r.top() + 7), host.center());
                    check(ids("weather") == QLatin1String("weather,mixer,clock") && tileOf("weather").widget == QLatin1String("clock"),
                          "стопка: бросили на середину виджета — лёг к нему");
                }
                c.removeWidgetTile(QStringLiteral("clock"));
                c.removeWidgetTile(QStringLiteral("mixer"));
                check(!tileOf("weather").isStack() && ids("weather") == QLatin1String("weather"), "стопка: остался один — обычный виджет");
                c.save();
                {
                    QFile f(c.filePath());
                    f.open(QIODevice::ReadOnly);
                    check(!f.readAll().contains("\"stack\""), "стопка: у одиночного виджета в файле лишнего нет");
                }
                w.widgetFor = nullptr;
                w.widgetAdopt = nullptr;
                w.widgetCells = nullptr;
                w.minCellsFor = nullptr;
                c.groups() = keepGroups;
                w.reload();
                qDeleteAll(live);
            }

            // 11. Вид папок и ссылок: строкой в обычной группе, плиткой в группе-списке; сохранённый размер не меняется
            {
                Settings& s = Settings::get();
                const QString d1 = tmp.filePath(QStringLiteral("d1")), d2 = tmp.filePath(QStringLiteral("d2"));
                QDir().mkpath(d1);
                QDir().mkpath(d2);
                auto item = [](const QString& n, const QString& path, TileSize size) {
                    Tile t;
                    t.item = Item{n, path, {}, {}};
                    t.size = size;
                    return t;
                };
                const Tile f1 = item(QStringLiteral("d1"), d1, TileSize::Large), f2 = item(QStringLiteral("d2"), d2, TileSize::Medium);
                const Tile link = item(QStringLiteral("site"), QStringLiteral("https://example.com"), TileSize::Wide);
                const Tile app1 = mk(QStringLiteral("app"), TileSize::Medium);
                Group plain;
                plain.width = 8;
                plain.tiles() = {f1, f2, link, app1};
                Group list;
                list.width = 6;
                list.column = 1;
                list.listMode = true;
                list.tiles() = {f1, f2};
                Group narrow;
                narrow.width = 2;
                narrow.column = 2;
                narrow.tiles() = {f1, link};
                c.groups() = {plain, list, narrow};
                c.normalize();
                w.resize(1400, 700);
                auto px = [](int n) { return n * Theme::Cell + (n - 1) * Theme::CellGap; };
                auto line = [] { return qMin(Theme::Cell, qMax(int(Theme::Scale::HitMin), Theme::ListRow) + 6 - Theme::CellGap); };   // строка списка ниже ячейки
                auto size = [&](int g, int t) { return w.tileViewRect(g, t).size(); };
                w.reload();
                const QList<QRect> asGroup = layoutOf();
                check(size(0, 0) == QSize(px(4), px(4)) && size(1, 0) == QSize(px(6), line()), "как у группы: плитка и строка списка");
                QThread::msleep(300); // «как у группы» не ждёт ответа о папках — даём фоновой проверке закончить

                s.folderView = 1;
                s.linkView = 1;
                w.reload();
                check(size(0, 0) == QSize(px(4), px(1)) && size(0, 1) == QSize(px(4), px(1)) && size(0, 2) == QSize(px(4), px(1)),
                      "строкой в обычной группе: 4x1");
                check(size(0, 3) == QSize(px(2), px(2)), "программа остаётся плиткой");
                check(size(2, 0) == QSize(px(2), px(1)) && size(2, 1) == QSize(px(2), px(1)), "узкая группа: строка во всю ширину");
                check(w.groupViewRect(2).height() == Theme::GroupHeader + px(2) + Theme::GroupPad, "высота группы из двух строк");
                check(c.groups()[0].tiles()[0].size == TileSize::Large && c.groups()[0].tiles()[2].size == TileSize::Wide,
                      "строкой: сохранённый размер не изменился");
                // Клавиатура проходит по строкам, перетаскивание ставит строку выше другой
                w.moveFocus(0, 1);
                w.moveFocus(0, 1);
                {
                    const QRect from = w.tileViewRect(2, 1), to = w.tileViewRect(2, 0);
                    drag(from.center(), QPoint(to.center().x(), to.top() + 3));
                    check(c.groups()[2].tiles()[0].item.name == QStringLiteral("site") && c.groups()[2].tiles().size() == 2,
                          "перетаскивание строки выше строки");
                }

                s.folderView = 2;
                s.linkView = 0;
                w.reload();
                check(size(1, 0) == QSize(px(4), px(4)) && size(1, 1) == QSize(px(2), px(2)), "плиткой: список из одних папок — плитками");
                c.groups()[1].tiles().append(app1);
                w.reload();
                check(size(1, 0) == QSize(px(6), line()) && size(1, 2) == QSize(px(6), line()), "смешанная группа-список остаётся списком");
                c.groups()[1].tiles().removeLast();

                s.folderView = 0;
                c.groups()[2] = narrow;
                w.reload();
                check(layoutOf() == asGroup, "вернули настройку — раскладка прежняя");
            }

            fprintf(stderr, fails ? "dock: FAIL (%d)\n" : "dock: OK\n", fails);
            return fails ? 1 : 0;
        }
        if (qstrcmp(argv[i], "--selftest-align") == 0 && i + 2 < argc)
        {
            // Служебное: проверка блока свободных ярлыков мышью без экрана — ширина за правый край и выравнивание
            // потягиванием по пустому месту. --selftest-align <items.json> <отчёт.txt>
            QApplication app(argc, argv);
            setupApp(app);
            Settings::get().load();
            Lang::load(QStringLiteral("en"));
            Config::instance().setFileOverride(wideArg(i + 1));
            Config::instance().load();
            IconCache icons;
            Workspace w(&icons);
            w.resize(1100, 500);
            w.show();
            QCoreApplication::processEvents();
            QStringList log;
            int looseG = -1;
            const auto& gs = Config::instance().groups();
            for (int g = 0; g < gs.size(); ++g)
                if (gs[g].loose)
                    looseG = g;
            auto state = [&](const QString& what) {
                const Group& g = Config::instance().groups()[looseG];
                const QRect t0 = w.tileViewRect(looseG, 0), fr = w.groupViewRect(looseG);
                log << QStringLiteral("%1: width=%2 alignH=%3  frame x=%4..%5  first tile x=%6").arg(what).arg(g.width).arg(g.alignH)
                           .arg(fr.left()).arg(fr.right()).arg(t0.left());
            };
            auto send = [&](QEvent::Type type, QPoint p, Qt::MouseButton b, Qt::MouseButtons bs) {
                QMouseEvent ev(type, QPointF(p), QPointF(w.mapToGlobal(p)), b, bs, Qt::NoModifier);
                QCoreApplication::sendEvent(&w, &ev);
            };
            auto drag = [&](QPoint from, QPoint to) {
                send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
                send(QEvent::MouseMove, from + QPoint(6, 0), Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
                QCoreApplication::processEvents();
            };
            if (looseG >= 0)
            {
                state(QStringLiteral("start"));
                // 1. Потянуть правый край блока вправо — блок растягивается
                QRect fr = w.groupViewRect(looseG);
                drag(QPoint(fr.right() - 1, fr.center().y()), QPoint(fr.right() + 200, fr.center().y()));
                state(QStringLiteral("after dragging the right edge +200px"));
                // 2. Потянуть по пустому месту блока в правую треть — плитки встают справа
                fr = w.groupViewRect(looseG);
                const int y = w.tileViewRect(looseG, 0).center().y();
                drag(QPoint(fr.right() - 40, y), QPoint(fr.right() - 40, y));
                state(QStringLiteral("press+release in the right third (empty area)"));
                // 3. И обратно — в левую треть
                fr = w.groupViewRect(looseG);
                drag(QPoint(fr.left() + 25, y), QPoint(fr.left() + 25, y));
                state(QStringLiteral("press+release in the left third (empty area)"));
                // 4. В середину
                fr = w.groupViewRect(looseG);
                drag(QPoint(fr.right() - 40, y), QPoint(fr.center().x(), y)); // нажали на пустом, довели до середины
                state(QStringLiteral("press in the empty right area, drag to the middle"));
            }
            QFile out(wideArg(i + 2));
            if (out.open(QIODevice::WriteOnly | QIODevice::Text))
                out.write(log.join(QLatin1Char('\n')).toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--energy-feed") == 0)
        {
            QCoreApplication app(argc, argv);
            return Energy::feed();
        }
        if (qstrcmp(argv[i], "--energy-record") == 0)
        {
            // Записать расход за день и выйти: зовёт панель раз в 5 минут, когда островка «Электричество» нет
            QCoreApplication app(argc, argv);
            app.setApplicationName("StartMenu");
            QElapsedTimer t;
            t.start();
            while (!Energy::ready() && t.elapsed() < 10000)
                Sleep(10);
            if (Energy::ready())
                Energy::record(Energy::read());
            return 0;
        }
        if (qstrcmp(argv[i], "--energy-info") == 0 && i + 1 < argc)
        {
            // Служебное: что отвечают датчики мощности; файл дня не трогает. --energy-info <файл-результат>
            QCoreApplication app(argc, argv);
            QString s;
            QElapsedTimer t;
            t.start();
            Energy::read();
            while (!Energy::ready() && t.elapsed() < 10000)
                Sleep(10);
            s += QStringLiteral("подключение %1 мс, настольный=%2\n").arg(t.elapsed()).arg(Energy::desktop());
            for (int k = 0; k < 6; ++k)
            {
                t.restart();
                const Energy::Reading r = Energy::read();
                s += QStringLiteral("ЦП %1 Вт, ГП %2 Вт, накоплено %3 и %4 Вт·ч, без сна %5 с, замер %6 мкс\n").arg(r.cpuW).arg(r.gpuW).arg(r.rawCpu, 0, 'f', 4).arg(r.rawGpu, 0, 'f', 4).arg(r.awake).arg(t.nsecsElapsed() / 1000);
                Sleep(2000);
            }
            QFile out(wideArg(i + 1));
            if (out.open(QIODevice::WriteOnly | QIODevice::Text))
                out.write(s.toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--outer-info") == 0 && i + 1 < argc)
        {
            // Служебное: внешние данные — день из OpenDayTrace и календарь. --outer-info <файл-результат> [ссылка iCal]
            QCoreApplication app(argc, argv);
            const QDateTime now = QDateTime::currentDateTime();
            const DayStats::Day d = DayStats::current(now);
            QString s = QStringLiteral("день: ok=%1 всего=%2 программ=%3 запись до %4 с, вчера=%5\n").arg(d.ok).arg(DayStats::duration(d.total)).arg(d.apps.size()).arg(d.last).arg(DayStats::previousTotal(now));
            if (i + 2 < argc)
            {
                const CalendarFeed::Result r = CalendarFeed::fetch(wideArg(i + 2), now, now.addDays(7));
                s += QStringLiteral("календарь: ошибка=%1 встреч за неделю=%2\n").arg(static_cast<int>(r.error)).arg(r.meetings.size());
            }
            QFile out(wideArg(i + 1));
            if (out.open(QIODevice::WriteOnly | QIODevice::Text))
                out.write(s.toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--output-info") == 0 && i + 1 < argc)
        {
            // Служебное: своё устройство вывода у программы. Проверяем на себе, беззвучным потоком, и возвращаем как было. --output-info <файл-результат>
            QCoreApplication app(argc, argv);
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            QStringList out;
            const quint32 pid = GetCurrentProcessId();
            const auto where = [&] {
                const QList<Audio::AppRoute> r = Audio::routesOf(pid);
                QStringList s;
                for (const Audio::AppRoute& a : r)
                    s << a.device + (a.active ? QStringLiteral(" (играет)") : QString());
                return s.join(QStringLiteral(", "));
            };
            const QList<Audio::Device> devs = Audio::outputs();
            WAVEFORMATEX wf = {WAVE_FORMAT_PCM, 2, 48000, 48000 * 4, 4, 16, 0};
            HWAVEOUT wave = nullptr;
            QByteArray silence(48000 * 4 * 20, '\0');
            WAVEHDR hdr = {};
            hdr.lpData = silence.data();
            hdr.dwBufferLength = static_cast<DWORD>(silence.size());
            const auto stop = [&] {
                if (!wave)
                    return;
                waveOutReset(wave);
                waveOutUnprepareHeader(wave, &hdr, sizeof hdr);
                waveOutClose(wave);
                wave = nullptr;
            };
            const auto play = [&] {
                stop();
                hdr.dwFlags = 0;
                if (waveOutOpen(&wave, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR && waveOutPrepareHeader(wave, &hdr, sizeof hdr) == MMSYSERR_NOERROR)
                    waveOutWrite(wave, &hdr, sizeof hdr);
            };
            play();
            QThread::msleep(2000);
            out << QStringLiteral("доступно=%1 выбор=[%2] звук: %3").arg(AppAudio::routingAvailable()).arg(AppAudio::processOutput(pid), where());
            for (const Audio::Device& d : devs)
                if (!d.isDefault)
                {
                    const bool ok = AppAudio::setProcessOutput(pid, d.id);
                    QThread::msleep(1500);
                    out << QStringLiteral("на %1: принято=%2 записано=%3 звук: %4").arg(d.name).arg(ok).arg(AppAudio::processOutput(pid).compare(d.id, Qt::CaseInsensitive) == 0).arg(where());
                    QThread::msleep(3500);
                    out << QStringLiteral("  через 5 с: ") + where();
                    play();
                    QThread::msleep(1500);
                    out << QStringLiteral("  новый звук: ") + where();
                    break;
                }
            const bool back = AppAudio::setProcessOutput(pid, {});
            QThread::msleep(1500);
            out << QStringLiteral("как в системе: принято=%1 выбор=[%2] звук: %3").arg(back).arg(AppAudio::processOutput(pid), where());
            stop();
            QFile f(wideArg(i + 1));
            if (f.open(QIODevice::WriteOnly | QIODevice::Text))
                f.write(out.join(QLatin1Char('\n')).toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--city-search") == 0 && i + 2 < argc)
        {
            // Служебное: поиск городов через интернет тем же полем, что в настройках. --city-search <файл-результат> <город,город…> [язык меню]
            QApplication app(argc, argv);
            Lang::load(i + 3 < argc ? wideArg(i + 3) : Settings::get().language);
            QFile out(wideArg(i + 1));
            if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
                return 1;
            CityListEditor ed;
            ed.setAttribute(Qt::WA_DontShowOnScreen);
            ed.show();
            const auto* done = ed.findChild<QCompleter*>();
            done->popup()->setAttribute(Qt::WA_DontShowOnScreen);
            auto* field = ed.findChildren<QLineEdit*>().last(); // поле поиска: свои QLineEdit есть и у строк
            for (QLineEdit* f : ed.findChildren<QLineEdit*>())
                if (f->completer())
                    field = f;
            for (const QString& city : wideArg(i + 2).split(QLatin1Char(',')))
            {
                field->selectAll();
                for (const QChar ch : city)
                {
                    QKeyEvent key(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
                    QApplication::sendEvent(field, &key);
                }
                QEventLoop wait;
                QTimer::singleShot(4000, &wait, &QEventLoop::quit);
                wait.exec();
                out.write((QStringLiteral("== %1: ").arg(field->text())).toUtf8());
                for (const QLabel* l : ed.findChildren<QLabel*>())
                    if (l->wordWrap())
                        out.write(l->text().toUtf8() + '\n');
                for (int r = 0; r < done->model()->rowCount(); ++r)
                    out.write((done->model()->index(r, 0).data().toString() + QStringLiteral("  →  ") + done->model()->index(r, 0).data(Qt::UserRole).toString() + QLatin1Char('\n')).toUtf8());
            }
            return 0;
        }
        if (qstrcmp(argv[i], "--render-info") == 0 && i + 2 < argc)
        {
            // Служебное: что видит сторож рендера. --render-info <файл-результат> <секунд>
            QCoreApplication app(argc, argv);
            QFile out(wideArg(i + 1));
            if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
                return 1;
            RenderWatch::Monitor mon;
            for (const qint64 end = QDateTime::currentMSecsSinceEpoch() + 1000LL * atoi(argv[i + 2]); QDateTime::currentMSecsSinceEpoch() < end; QThread::msleep(2000))
            {
                QElapsedTimer t;
                t.start();
                const RenderWatch::Snap s = mon.poll({});
                QString l = QTime::currentTime().toString() + QStringLiteral(" опрос %1 мс").arg(t.elapsed());
                for (const RenderWatch::Job& j : s.running)
                    l += QStringLiteral(" | идёт %1 с: %2 %3").arg((QDateTime::currentMSecsSinceEpoch() - j.start) / 1000).arg(j.key, j.output);
                for (const RenderWatch::Finish& f : s.finished)
                    l += QStringLiteral(" | конец %1: %2 за %3 с").arg(static_cast<int>(f.end)).arg(f.job.output).arg((f.at - f.job.start) / 1000);
                out.write((l + QLatin1Char('\n')).toUtf8());
                out.flush();
            }
            return 0;
        }
        if (qstrcmp(argv[i], "--media-info") == 0 && i + 1 < argc)
        {
            // Служебное: что сейчас играет в Windows (источник, трек, есть ли обложка). --media-info <файл-результат>
            QCoreApplication app(argc, argv);
            std::mutex mu;
            Media::State last;
            Media::Watcher w([&](const Media::State& s) {
                std::lock_guard<std::mutex> lock(mu);
                last = s;
            });
            QThread::msleep(3500);
            std::lock_guard<std::mutex> lock(mu);
            QFile out(wideArg(i + 1));
            if (out.open(QIODevice::WriteOnly | QIODevice::Text))
                out.write(QStringLiteral("present=%1 app=%2 title=%3 artist=%4 art_bytes=%5")
                              .arg(last.present).arg(QString::fromStdWString(last.app), QString::fromStdWString(last.title),
                                                     QString::fromStdWString(last.artist)).arg(last.art.size()).toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--whatsnew-shot") == 0 && i + 1 < argc)
        {
            // Служебное: снимок карточки «Что нового» на тёмном градиенте (стекло в снимке не видно).
            QApplication app(argc, argv);
            setupApp(app);
            Settings::get().load();
            Lang::load(Settings::get().language);
            WhatsNewCard card(nullptr);
            QList<WhatsNew::Note> notes = WhatsNew::plain(WhatsNew::bulletsFor(QStringLiteral("1.0.5")));
            if (QFile md(i + 2 < argc ? wideArg(i + 2) : QString()); i + 2 < argc && md.open(QIODevice::ReadOnly)) // описание выпуска: как оно ляжет в карточку
                notes = WhatsNew::parse(QString::fromUtf8(md.readAll()), Lang::current() == QLatin1String("ru"));
            card.setContent(Updater::currentVersion(), QDate::currentDate(), notes);
            QImage img(card.width() + 60, card.height() + 60, QImage::Format_ARGB32_Premultiplied);
            QLinearGradient gr(0, 0, img.width(), img.height());
            gr.setColorAt(0, QColor(20, 40, 140));
            gr.setColorAt(1, QColor(10, 14, 40));
            QPainter p(&img);
            p.fillRect(img.rect(), gr);
            card.render(&p, QPoint(30, 30));
            p.end();
            img.save(wideArg(i + 1));
            return 0;
        }
        if (qstrcmp(argv[i], "--file-location") == 0 && i + 2 < argc)
        {
            // Служебное: где лежит файл у пункта меню. --file-location <путь пункта> <файл-результат>
            QApplication app(argc, argv); // с графическим приложением инициализируется COM, как в самом меню
            Item it;
            it.path = wideArg(i + 1);
            QFile out(wideArg(i + 2));
            if (out.open(QIODevice::WriteOnly | QIODevice::Text))
                out.write(WinShell::fileLocation(it).toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--check-updates") == 0)
        {
            // Служебное: сразу спросить GitHub о новой версии (код выхода 0 — ответ получен)
            QCoreApplication app(argc, argv);
            app.setApplicationName("StartMenu");
            if (const int bi = int(app.arguments().indexOf(QStringLiteral("--bench"))); bi >= 0 && bi + 1 < app.arguments().size())
            {
                // Замер: сколько стоит вызов проверки, когда ещё «не пора» (так бывает при каждом открытии меню)
                Updater::check(true, {});
                QThread::msleep(4000); // дать первой проверке записать время
                QElapsedTimer tm;
                tm.start();
                for (int k = 0; k < 100000; ++k)
                    Updater::check(false, {});
                QFile out(app.arguments()[bi + 1]);
                if (out.open(QIODevice::WriteOnly | QIODevice::Text))
                    out.write(QStringLiteral("100000 calls, %1 ms total, %2 us per call").arg(tm.elapsed()).arg(tm.nsecsElapsed() / 100000.0 / 1000.0, 0, 'f', 3).toUtf8());
                return 0;
            }
            // --soft — как делает меню само: с ограничением «не чаще раза в 2 часа»
            const bool soft = app.arguments().contains(QStringLiteral("--soft"));
            Updater::check(!soft, [](bool ok) { QCoreApplication::exit(ok ? 0 : 1); });
            return app.exec();
        }
        if (qstrcmp(argv[i], "--selftest-settings") == 0)
            return runSettingsSelfTest(argc, argv);
        if (qstrcmp(argv[i], "--selftest-files") == 0)
        {
            // Служебное: поиск файлов. Без ключей — проверки на выдуманных файлах;
            // --live запрос… — настоящий индекс, печатает ТОЛЬКО числа и время, без имён
            QApplication app(argc, argv);
            setupApp(app);
            const int li = int(app.arguments().indexOf(QStringLiteral("--live")));
            if (li >= 0)
                return measureFileIndex(app.arguments().mid(li + 1));
            if (app.arguments().contains(QStringLiteral("--drives"))) // добавить в индекс все диски (то же делает настройка)
            {
                const int n = FileSearch::indexAllDrives();
                fprintf(stderr, "drives %d, left %d\n", n, FileSearch::itemsLeft());
                return n < 0 ? 1 : 0;
            }
            int fails = 0;
            runFileSearchSelfTest([&fails](bool ok, const char* what) {
                if (!ok)
                {
                    ++fails;
                    fprintf(stderr, "FAIL: %s\n", what);
                }
            });
            if (!fails)
                fprintf(stderr, "selftest-files: OK\n");
            return fails ? 1 : 0;
        }
        if (qstrcmp(argv[i], "--recent-list") == 0 && i + 1 < argc)
        {
            // Служебное: какие недавние проекты видит программа (только чтение). --recent-list отчёт.txt
            QGuiApplication app(argc, argv);
            QFile out(wideArg(i + 1));
            if (!out.open(QIODevice::WriteOnly))
                return 1;
            for (const RecentProjects::Project& p : RecentProjects::scan(RecentProjects::systemSources()))
                out.write(QStringLiteral("%1 | %2 | %3 | %4 | %5\n")
                              .arg(p.app == RecentProjects::App::Unreal ? QStringLiteral("UE ") + p.engine : QStringLiteral("AE"), p.name,
                                   p.opened.toString(QStringLiteral("dd.MM.yyyy HH:mm")), p.preview.isNull() ? QStringLiteral("-") : QStringLiteral("миниатюра"), p.path)
                              .toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--selftest-desk") == 0)
        {
            // Служебное: виджеты на рабочем столе на временных файлах, без окон на экране; [папка] — ещё и снимок
            QApplication app(argc, argv);
            setupApp(app);
            return runDeskSelfTest(i + 1 < argc ? wideArg(i + 1) : QString());
        }
        if (qstrcmp(argv[i], "--selftest-fold") == 0)
        {
            // Служебное: сворачивание и перетаскивание виджетов на временных файлах; [папка] — ещё и снимки
            QApplication app(argc, argv);
            setupApp(app);
            const FrameClock frames;
            return runFoldSelfTest(i + 1 < argc ? wideArg(i + 1) : QString());
        }
        if (qstrcmp(argv[i], "--settings-shots") == 0 && i + 1 < argc)
        {
            // Служебное: снимки всех вкладок окна настроек в PNG без показа. [--lang <код>] — на этом языке.
            QApplication app(argc, argv);
            if (app.arguments().contains(QStringLiteral("--widgets-demo")))
            {
                // Только для снимков: тестовая папка данных (файлы владельца не трогаются), единые виджеты расставлены по местам
                QStandardPaths::setTestModeEnabled(true);
                Settings& d = Settings::get();
                d = Settings();
                d.limitsConsent = true;
                d.sysmonMetrics = 5;
                d.limitsServices = 3;
                WidgetCatalog::setPlacement(d, QStringLiteral("monitor"), 3);
                WidgetCatalog::setPlacement(d, QStringLiteral("ailimits"), 1);
                WidgetCatalog::setPlacement(d, QStringLiteral("player"), 2);
                d.save();
            }
            setupApp(app);
            Settings::get().load();
            if (app.arguments().contains(QStringLiteral("--side-demo")))
            {
                applySideDemo(Settings::get()); // только в памяти: как выглядит редактор с правками
                Settings::get().apply();
            }
            const int li = int(app.arguments().indexOf(QStringLiteral("--lang")));
            Lang::load(li >= 0 && li + 1 < app.arguments().size() ? app.arguments()[li + 1] : Settings::get().language);
            const QString dir = wideArg(i + 1);
            QDir().mkpath(dir);
            applyShotTheme(app.arguments());
            SettingsWindow w;
            w.resize(shotSize(app.arguments(), QSize(1000, qMax(720, qEnvironmentVariableIntValue("SM_SHOT_H")))));
            w.setAttribute(Qt::WA_DontShowOnScreen); // показанное окно раскладывает раскрытые группы как настоящее
            w.show();
            if (app.arguments().contains(QStringLiteral("--mixer-demo")))
            {
                // После создания окна (оно перечитывает файл). Только в памяти: выдуманные приложения микшера и список скрытых — как выглядит группа в «Виджетах»
                Settings& s = Settings::get();
                s.mixerKnown = {QStringLiteral("AfterFX.exe|Adobe After Effects"), QStringLiteral("chrome.exe|Google Chrome"),
                                QStringLiteral("NVIDIA Broadcast.exe|NVIDIA Broadcast"), QStringLiteral("claude.exe|Claude"),
                                QStringLiteral("UnrealEditor.exe|Unreal Editor"), QStringLiteral("Spotify.exe|Spotify")};
                s.mixerHidden = {QStringLiteral("nvidia broadcast.exe"), QStringLiteral("claude.exe"), QStringLiteral("unrealeditor.exe")};
                Audio::AppSession a, b;
                a.exe = QStringLiteral("C:/Apps/Spotify.exe");
                a.name = QStringLiteral("Spotify");
                b.exe = QStringLiteral("C:/Apps/chrome.exe");
                b.name = QStringLiteral("Google Chrome");
                b.active = false;
                Audio::setTestData({}, {a, b});
            }
            for (int t = 0; t < w.sectionCount(); ++t)
            {
                w.showSection(t, false);
                QCoreApplication::processEvents();
                QThread::msleep(230); // список вкладок слева раскрывается
                for (int n = 0; n < 5; ++n)
                    QCoreApplication::processEvents();
                SettingsPage* pg = w.sectionPage(t);
                if (app.arguments().contains(QStringLiteral("--open"))) // раскрыть все группы
                {
                    for (Collapsible* c : pg->findChildren<Collapsible*>())
                        c->setExpanded(true, false);
                    for (int n = 0; n < 20; ++n)
                        QCoreApplication::processEvents();
                }
                if (app.arguments().contains(QStringLiteral("--hover-tabs"))) // курсор над вкладками слева: вместо точки кнопка сброса
                {
                    for (QAbstractButton* b : w.findChildren<QAbstractButton*>())
                        if (b->findChild<ResetButton*>(QString(), Qt::FindDirectChildrenOnly) && b->isVisible())
                        {
                            QEnterEvent in(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
                            QCoreApplication::sendEvent(b, &in);
                        }
                    QElapsedTimer hover;
                    hover.start();
                    while (hover.elapsed() < 250)
                        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
                }
                w.grab().save(dir + QStringLiteral("/settings-tab%1.png").arg(t + 1));
                for (int k = 1; k < pg->tabCount(); ++k)
                {
                    pg->setTab(k);
                    QCoreApplication::processEvents();
                    w.grab().save(dir + QStringLiteral("/settings-tab%1-%2.png").arg(t + 1).arg(k + 1));
                }
            }
            return 0;
        }
        if (qstrcmp(argv[i], "--welcome") == 0)
        {
            // Мастер первого запуска: стиль, приложения, подсказки. --welcome-shots <папка> — снимки страниц без показа.
            QApplication app(argc, argv);
            setupApp(app);
            Settings::get().load();
            {
                // --lang <код> — мастер на этом языке (для снимков; настройки не меняются)
                const int li = int(app.arguments().indexOf(QStringLiteral("--lang")));
                Lang::load(li >= 0 && li + 1 < app.arguments().size() ? app.arguments()[li + 1] : Settings::get().language);
            }
            if (app.arguments().contains(QStringLiteral("--demo")))
                Demo::enable(); // нейтральный список приложений для снимков
            const int si = int(app.arguments().indexOf(QStringLiteral("--welcome-shots")));
            if (si >= 0)
                applyShotTheme(app.arguments());
            // Мастер уже открыт — второй не нужен, поднимаем первый
            CreateMutexW(nullptr, FALSE, L"Local\\StartMenu.App.Welcome");
            if (si < 0 && GetLastError() == ERROR_ALREADY_EXISTS)
            {
                if (HWND old = FindWindowW(nullptr, reinterpret_cast<const wchar_t*>(TXT("Добро пожаловать в StartMenu").utf16())))
                {
                    ShowWindow(old, SW_RESTORE);
                    SetForegroundWindow(old);
                }
                return 0;
            }
            auto* w = new WelcomeWindow;
            if (si >= 0 && si + 1 < app.arguments().size())
            {
                w->saveShots(app.arguments()[si + 1], shotSize(app.arguments(), QSize(1040, 700)));
                return 0;
            }
            // На маленьком экране окно не больше рабочей области
            w->resize(QSize(1040, 700).boundedTo(app.primaryScreen()->availableSize() - QSize(16, 48)));
            w->show();
            return app.exec();
        }
        if (qstrcmp(argv[i], "--render-widgets") == 0 && i + 1 < argc)
        {
            // Служебное: листы-снимки всех виджетов рядом с меню в папку (см. WidgetShots.h). Настройки и данные не трогаются.
            QApplication app(argc, argv);
            setupApp(app);
            return WidgetShots::run(app, wideArg(i + 1));
        }
        if (qstrcmp(argv[i], "--limits-check") == 0 && i + 1 < argc)
        {
            // Служебное: --limits-check отчёт.txt [0|1|2] — один запрос лимитов, итог в файл (без токена)
            QFile out(QString::fromLocal8Bit(argv[i + 1]));
            if (!out.open(QIODevice::WriteOnly))
                return 1;
            out.write(ClaudeLimitsWidget::diagnose(i + 2 < argc ? atoi(argv[i + 2]) : 0).toUtf8());
            return 0;
        }
        if (qstrcmp(argv[i], "--live-rim-test") == 0 && i + 1 < argc)
        {
            // Служебное: настоящее окно «Жидкого стекла» с живой кромкой на 4 секунды, снимок экрана в файл и нагрузка. Настройки не пишутся
            QApplication app(argc, argv);
            setupApp(app);
            Settings& st = Settings::get();
            st.effect = Settings::Effect::Liquid;
            st.opacity = 0;
            Settings::liveWallpaper = true;
            st.apply();
            struct Pane : QWidget
            {
                int frames = 0;
                void paintEvent(QPaintEvent*) override
                {
                    ++frames;
                    QPainter p(this);
                    p.setRenderHint(QPainter::Antialiasing);
                    Skin::current().paintPanel(p, rect(), {}, int(Settings::Effect::Acrylic));
                }
            } w;
            w.setWindowFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint);
            w.setAttribute(Qt::WA_TranslucentBackground);
            w.setAttribute(Qt::WA_ShowWithoutActivating);
            const QRect g = app.primaryScreen()->availableGeometry();
            w.setGeometry(g.center().x() - 430, g.center().y() - 380, 860, 760);
            WinShell::setAcrylic(&w, true, Theme::Rgba::from(Theme::PanelBg.color(), 1).color());
            WinShell::setCornerRadius(&w, Theme::Radius);
            LiveRim::watch(&w);
            w.show();
            const auto cpu = [] {
                FILETIME a, b, k, u;
                GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
                const auto ms = [](FILETIME t) { return double((quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e4; };
                return ms(k) + ms(u);
            };
            double from = 0;
            QElapsedTimer t;
            QTimer::singleShot(1000, &w, [&] { from = cpu(); w.frames = 0; t.start(); });
            QTimer::singleShot(4000, &w, [&] {
                fprintf(stderr, "кадров в секунду %.1f, процессор %.1f %% одного ядра\n", w.frames * 1000.0 / t.elapsed(), (cpu() - from) * 100 / t.elapsed());
                app.primaryScreen()->grabWindow(0, w.x() - 60, w.y() - 60, w.width() + 120, w.height() + 120).save(wideArg(i + 1));
                app.quit();
            });
            return app.exec();
        }
        if (qstrcmp(argv[i], "--liquid-test") == 0 && i + 2 < argc)
        {
            // Служебное: жидкое стекло на картинке. --liquid-test вход.png выход.png [сила 0..100] [размытие px] [--light]
            QGuiApplication app(argc, argv);
            const QImage sharp(QString::fromLocal8Bit(argv[i + 1]));
            const int strength = i + 3 < argc ? QString::fromLocal8Bit(argv[i + 3]).toInt() : 60;
            const int blur = i + 4 < argc ? QString::fromLocal8Bit(argv[i + 4]).toInt() : 40;
            bool light = false;
            for (int j = 1; j < argc; ++j)
                light = light || qstrcmp(argv[j], "--light") == 0;
            const QImage frost = frostedGlass(sharp, blur);
            // Окно — картинка без полей: поля нужны кромке (фон за краем окна)
            const QRect inner = sharp.rect().adjusted(LiquidGlassMargin, LiquidGlassMargin, -LiquidGlassMargin, -LiquidGlassMargin);
            return liquidGlass(frost, sharp, inner, 22, 1.0, light, strength / 100.f).save(QString::fromLocal8Bit(argv[i + 2])) ? 0 : 1;
        }        if (qstrcmp(argv[i], "--render") == 0 && i + 1 < argc)
        {
            // Служебное: нарисовать меню в PNG, не показывая его. --render файл.png [стиль 0..4]
            // Файлы настроек не меняются — стиль подменяется только в памяти.
            // --demo — снимки для страницы проекта: выдуманные плитки, буфер, плеер и цифры, стиль из пресета.
            QApplication app(argc, argv);
            setupApp(app);
            const bool demo = app.arguments().contains(QStringLiteral("--demo"));
            Settings& s = Settings::get();
            if (demo)
            {
                Demo::enable();
                s = Settings(); // настройки по умолчанию, а не сохранённые пользователем
                s.skin = (i + 2 < argc && argv[i + 2][0] != '-') ? std::clamp(atoi(argv[i + 2]), 0, 4) : s.skin;
                Skin::select(s.skin);
                Skin::current().preset(s);
                s.preset = 1;
                s.systemMonitor = true;
                s.clipboardHistory = true;
                // Плеер — только если попросили (--large-player / --compact-player)
                s.mediaPlayer = app.arguments().contains(QStringLiteral("--compact-player")) ? 1 : 0;
                s.apply();
            }
            else
                s.load();
            {
                // --lang <код> — нарисовать на этом языке (настройки не меняются)
                const int li = int(app.arguments().indexOf(QStringLiteral("--lang")));
                Lang::load(li >= 0 && li + 1 < app.arguments().size() ? app.arguments()[li + 1] : s.language);
            }
            if (!demo && i + 2 < argc && argv[i + 2][0] != '-')
            {
                // --default-style — цвета стиля из его пресета, а не сохранённые пользователем
                if (app.arguments().contains(QStringLiteral("--default-style")))
                {
                    s.skin = std::clamp(atoi(argv[i + 2]), 0, 4);
                    Skin::select(s.skin);
                    Skin::current().preset(s);
                    s.preset = 1;
                }
                else if (!s.restoreStyle(std::clamp(atoi(argv[i + 2]), 0, 4)))
                {
                    Skin::select(s.skin);
                    Skin::current().preset(s);
                }
                s.apply();
            }
            if (app.arguments().contains(QStringLiteral("--large-player")))
                s.mediaPlayer = 2;
            if (app.arguments().contains(QStringLiteral("--art-bg")))
                s.mediaArt = 1;
            if (app.arguments().contains(QStringLiteral("--art-color")))
                s.mediaColor = true;
            else if (app.arguments().contains(QStringLiteral("--no-art-color")))
                s.mediaColor = false;
            if (app.arguments().contains(QStringLiteral("--demo-glow")))
                qputenv("STARTMENU_DEMO_GLOW", "1"); // для снимка: подсветка и волна «на пике»
            {
                // --labels / --no-labels — подписи плиток; --size ШxВ — размер окна (только в памяти)
                if (app.arguments().contains(QStringLiteral("--no-labels")))
                    s.showLabels = false;
                else if (app.arguments().contains(QStringLiteral("--labels")))
                    s.showLabels = true;
                // --tile-fill N — заливка плиток: 0 нет, 1 цвет иконки, 2 размытая иконка (только в памяти)
                const int ti = int(app.arguments().indexOf(QStringLiteral("--tile-fill")));
                if (ti >= 0 && ti + 1 < app.arguments().size())
                    s.tileFill = std::clamp(app.arguments()[ti + 1].toInt(), 0, 2);
                // --light / --dark — тема (только в памяти)
                if (app.arguments().contains(QStringLiteral("--light")))
                    s.theme = 1;
                else if (app.arguments().contains(QStringLiteral("--dark")))
                    s.theme = 0;
                // --opacity N — непрозрачность фона, % (только в памяти, для проверки)
                const int oi = int(app.arguments().indexOf(QStringLiteral("--opacity")));
                if (oi >= 0 && oi + 1 < app.arguments().size())
                    s.opacity = std::clamp(app.arguments()[oi + 1].toInt(), 0, 100);
                // --under #rrggbb — какой цвет под меню (обычно снимается с экрана при открытии)
                if (const int ui = int(app.arguments().indexOf(QStringLiteral("--under"))); ui >= 0 && ui + 1 < app.arguments().size())
                    Settings::underMenu = QColor(app.arguments()[ui + 1]);
                const int zi = int(app.arguments().indexOf(QStringLiteral("--size")));
                if (zi >= 0 && zi + 1 < app.arguments().size())
                {
                    const QStringList wh = app.arguments()[zi + 1].split(QLatin1Char('x'));
                    if (wh.size() == 2)
                    {
                        s.width = wh[0].toInt();
                        s.height = wh[1].toInt();
                    }
                }
                // Проверка боковой панели и нижней строки (только в памяти)
                const QStringList a = app.arguments();
                if (a.contains(QStringLiteral("--side-demo")))
                    applySideDemo(s);
                if (a.contains(QStringLiteral("--hints")))
                    s.showHints = true;
                if (a.contains(QStringLiteral("--status-off")))
                    s.statusBar = false;
                if (a.contains(QStringLiteral("--status-clock")))
                    s.statusClock = true;
                if (a.contains(QStringLiteral("--status-no-version")))
                    s.statusVersion = false;
                if (a.contains(QStringLiteral("--status-no-tip")))
                    s.statusTip = false;
                if (a.contains(QStringLiteral("--status-no-monitor")))
                    s.systemMonitor = false;
                if (const int mi = int(a.indexOf(QStringLiteral("--status-metrics"))); mi >= 0 && mi + 1 < a.size())
                    s.monitorMetrics = a[mi + 1].toInt();
                s.apply();
            }
            if (demo)
                Demo::fillConfig();
            else
            {
                // --items <файл> — раскладка из копии items.json (например, с нейтральными названиями групп)
                const int ii = int(app.arguments().indexOf(QStringLiteral("--items")));
                if (ii >= 0 && ii + 1 < app.arguments().size())
                    Config::instance().setFileOverride(app.arguments()[ii + 1]);
                Config::instance().load();
            }
            if (const int ri = int(app.arguments().indexOf(QStringLiteral("--scene-runs"))); ri >= 0 && ri + 1 < app.arguments().size())
                Scenes::useRunsFile(app.arguments()[ri + 1]); // время запуска сцен для снимка
            if (demo && app.arguments().contains(QStringLiteral("--scene-demo")) && !Config::instance().groups().isEmpty())
                Config::instance().groups()[0].tiles().insert(1, {Scenes::demoScene(), TileSize::Medium}); // только в памяти
            if (app.arguments().contains(QStringLiteral("--side-demo")))
            {
                // Две папки быстрого доступа (только в памяти)
                Config::instance().sidebar() = {Config::itemFromPath(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)),
                                                Config::itemFromPath(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))};
            }
            if (app.arguments().contains(QStringLiteral("--empty")))
                Config::instance().groups().clear(); // только в памяти: проверить вид пустого меню
            if (app.arguments().contains(QStringLiteral("--demo-features")) && !Config::instance().groups().isEmpty())
            {
                // Только в памяти: группа-список со ссылками и второй слой — посмотреть, как выглядит
                auto& groups = Config::instance().groups();
                Group links;
                links.title() = TXT("Ссылки");
                links.listMode = true;
                links.width = 6;
                links.column = groups.last().column;
                for (const char* u : {"https://www.youtube.com", "https://github.com", "https://www.figma.com"})
                    links.tiles().append({Config::itemFromUrl(QString::fromLatin1(u)), TileSize::Medium, false});
                links.tiles().append({Config::itemFromPath(QDir::homePath() + QStringLiteral("/Downloads")), TileSize::Medium, false});
                groups.append(links);
                Config::instance().layouts().append({TXT("Игры"), {}});
            }
            if (const int si = int(app.arguments().indexOf(QStringLiteral("--stack-demo"))); si >= 0 && si + 1 < app.arguments().size())
            {
                // --stack-demo weather,timer,sysmon — стопка этих виджетов, виден первый (только в памяти)
                const QStringList ids = app.arguments()[si + 1].split(QLatin1Char(','));
                for (const QString& id : ids)
                    s.editWidget(id).mode = 4;
                Config& c = Config::instance();
                c.insertWidgetDefault(ids.first(), QSize(6, 5));
                const WidgetSpot sp = c.findWidget(ids.first());
                c.layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].setWidgetIds(ids);
            }
            // Настоящие недавние файлы в снимки не попадают ни при каких настройках
            RecentRow::blockReading();
            const bool recentDemo = app.arguments().contains(QStringLiteral("--recent-demo"));
            if (recentDemo)
                s.recentRow = true;
            StartWindow w(true);
            if (recentDemo)
                w.recentRowForTest()->setFake(RecentRow::demoItems());   // выдуманные файлы
            w.prepareHidden();
            w.prepareRender(app.arguments().contains(QStringLiteral("--clipboard-view")));
            if (demo)
                useDemoProjects(&w);   // снимки поиска: выдуманные программы и проекты, личные не читаются
            {
                // --query <текст> — снимок результатов поиска
                const int qi = int(app.arguments().indexOf(QStringLiteral("--query")));
                if (qi >= 0 && qi + 1 < app.arguments().size())
                    w.setQuery(app.arguments()[qi + 1]);
            }
            // --queries-demo — недавние запросы под полем поиска (выдуманные), --bar — в узкой строке поиска
            if (app.arguments().contains(QStringLiteral("--queries-demo")))
            {
                static QTemporaryDir tmp;
                RecentQueries::setTestPath(tmp.filePath(QStringLiteral("q.json")));
                for (const char* q : {"12*7", "параметры звука", "отчёт за ноябрь", "музыка", "браузер"})
                    RecentQueries::add(QString::fromUtf8(q));
                if (app.arguments().contains(QStringLiteral("--bar")))
                    w.barForTest();
                w.queriesForTest()->key(Qt::Key_Down);
            }
            {
                // --select N — выбрать N-й результат; --details N — фокус в правой части и N шагов «вниз»
                const QStringList a = app.arguments();
                if (const int si = int(a.indexOf(QStringLiteral("--select"))); si >= 0 && si + 1 < a.size())
                    w.listForTest()->selectItem(a[si + 1].toInt());
                if (const int di = int(a.indexOf(QStringLiteral("--details"))); di >= 0 && di + 1 < a.size() && w.detailsForTest()->enter())
                    for (int k = 0; k < a[di + 1].toInt(); ++k)
                        w.detailsForTest()->key(Qt::Key_Down);
            }
            QEventLoop wait; // иконки грузятся в фоне — даём им время
            QTimer::singleShot(1500, &wait, &QEventLoop::quit);
            wait.exec();
            {
                // --scope N — вкладка поиска; --pick N — выбрать строку, когда файлы уже пришли
                const QStringList a = app.arguments();
                if (const int si = int(a.indexOf(QStringLiteral("--scope"))); si >= 0 && si + 1 < a.size())
                    w.jumpScopeForTest(a[si + 1].toInt());
                if (const int pi = int(a.indexOf(QStringLiteral("--pick"))); pi >= 0 && pi + 1 < a.size())
                    w.listForTest()->selectItem(a[pi + 1].toInt());
            }
            if (app.arguments().contains(QStringLiteral("--undo-demo")))
                w.demoUndo();   // открепление только в памяти: тост «Вернуть» и пунктир
            if (app.arguments().contains(QStringLiteral("--alt-demo")))
                w.findChild<Workspace*>()->showNumbers(true);   // как с зажатым Alt
            if (app.arguments().contains(QStringLiteral("--all-apps")))
                qobject_cast<QAbstractButton*>(w.allAppsForTest())->click();
            // --menu-of Workspace|MediaPlayer — его меню правого клика в файл из STARTMENU_SHOT_MENU (меню не показывается)
            if (const int mi = int(app.arguments().indexOf(QStringLiteral("--menu-of"))); mi >= 0 && mi + 1 < app.arguments().size() && qEnvironmentVariableIsSet("STARTMENU_SHOT_MENU"))
                for (QWidget* c : QApplication::allWidgets())
                    if (app.arguments()[mi + 1] == QLatin1String(c->metaObject()->className()))
                    {
                        QContextMenuEvent ce(QContextMenuEvent::Mouse, QPoint(c->width() - 3, c->height() - 3), QPoint());
                        QApplication::sendEvent(c, &ce);
                    }
            const QImage shot = w.renderWithPlayer();
            if (app.arguments().contains(QStringLiteral("--transparent")))
                return shot.save(wideArg(i + 1)) ? 0 : 1; // с прозрачностью: стекло и просвет между плеером и меню
            QImage out(shot.size(), QImage::Format_ARGB32_Premultiplied);
            out.setDevicePixelRatio(shot.devicePixelRatio()); // QT_SCALE_FACTOR=1.5 — вид на 150 %
            out.fill(QColor(32, 34, 40)); // вместо рабочего стола под окном
            QPainter p(&out);
            p.drawImage(0, 0, shot);
            p.end();
            return out.save(wideArg(i + 1)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--timer") == 0 && i + 1 < argc)
        {
            // --timer минуты [название]: таймер на панели
            QCoreApplication app(argc, argv);
            app.setApplicationName("StartMenu");
            const QStringList args = app.arguments();
            return TimerFile::runCommand(args.mid(args.indexOf(QStringLiteral("--timer")) + 1));
        }
        if (qstrcmp(argv[i], "--run-scene") == 0 && i + 1 < argc)
        {
            // Открыть «сцену»: запустить недостающие программы и расставить окна (плитка меню)
            QCoreApplication app(argc, argv);
            return Scenes::runFromCommandLine(QString::fromLatin1(argv[i + 1]));
        }
        if (qstrcmp(argv[i], "--render-islands") == 0 && i + 1 < argc)
        {
            // Служебное: список своих островков из настроек и окно разрешения. --render-islands <папка> [--light] [--lang код]
            QApplication app(argc, argv);
            setupApp(app);
            const QStringList args = app.arguments();
            const int li = int(args.indexOf(QStringLiteral("--lang")));
            if (li >= 0 && li + 1 < args.size())
                Lang::load(args[li + 1]);
            Settings::get() = Settings();
            Settings::get().theme = args.contains(QStringLiteral("--light")) ? 1 : 0;
            Settings::get().apply();
            SetUi::updatePalette();
            const QStringList names = UserIsland::demo();
            for (int k = 0; k < 4; ++k)
                Settings::get().taskbarItems.append({UserIsland::kindId(names[k]), UserIsland::kindId(names[k]), 1, 2, 0});
            IslandEditor list;
            list.setStyleSheet(SetUi::styleSheet() + QStringLiteral("IslandEditor { background: %1; }").arg(SetUi::pal().card.name()));
            QPalette pal = list.palette();
            pal.setColor(QPalette::Window, SetUi::pal().card);
            list.setPalette(pal);
            list.setAutoFillBackground(true);
            list.resize(620, list.sizeHint().height());
            list.grab().save(wideArg(i + 1) + QStringLiteral("/list.png"));
            const auto dlg = IslandEditor::askDialog(nullptr, names.last());
            dlg->adjustSize();
            dlg->grab().save(wideArg(i + 1) + QStringLiteral("/ask.png"));
            return 0;
        }
        if (qstrcmp(argv[i], "--selftest-islands") == 0)
        {
            QApplication app(argc, argv);
            setupApp(app);
            return UserIsland::selfTest();
        }
        if (qstrcmp(argv[i], "--selftest-scenes") == 0)
        {
            QApplication app(argc, argv);
            setupApp(app);
            return Scenes::selfTest();
        }
        if (qstrcmp(argv[i], "--render-scene-dialog") == 0 && i + 1 < argc)
        {
            // Служебное: снимок диалога сцены на выдуманных окнах. --render-scene-dialog файл.png [--light]
            QApplication app(argc, argv);
            setupApp(app);
            Demo::enable();
            QGuiApplication::styleHints()->setColorScheme(app.arguments().contains(QStringLiteral("--light")) ? Qt::ColorScheme::Light
                                                                                                             : Qt::ColorScheme::Dark);
            Settings::get() = Settings();
            Settings::get().theme = app.arguments().contains(QStringLiteral("--light")) ? 1 : 0;
            Settings::get().apply();
            Ask::Window dlg(nullptr, TXT("Сцена из открытых окон"));
            Scenes::buildDialog(dlg, TXT("Сцена"), Scenes::demoWindows(), {});
            const auto* list = dlg.findChild<QListWidget*>(QStringLiteral("sceneWindows"));
            const QList<Scenes::Window> demo = Scenes::demoWindows();
            for (int k = 0; k < list->count(); ++k)
                list->item(k)->setIcon(QIcon(QPixmap::fromImage(Demo::icon(demo[k].entry.exe, 48))));
            return dlg.grab().save(wideArg(i + 1)) ? 0 : 1;
        }
        if (qstrcmp(argv[i], "--explorer-verb") == 0 && i + 1 < argc)
        {
            // StartMenu.exe --explorer-verb on|off — пункт «Закрепить в StartMenu» в Проводнике.
            QCoreApplication app(argc, argv);
            PinSync::setExplorerVerb(qstrcmp(argv[i + 1], "on") == 0);
            return 0;
        }
        if (qstrcmp(argv[i], "--file-verb") == 0 && i + 1 < argc)
        {
            // --file-verb on|off — пункт «Работа с файлом» в Проводнике
            QCoreApplication app(argc, argv);
            app.setApplicationName("StartMenu");
            Settings::get().load();
            Lang::load(Settings::get().language);
            PinSync::setFileVerb(qstrcmp(argv[i + 1], "on") == 0);
            return 0;
        }
        if (qstrcmp(argv[i], "--file-work") == 0 && i + 1 < argc)
            return FileWorkHost::runCommand(argc, argv, wideArg(i + 1));
        if (qstrcmp(argv[i], "--pin") == 0 && i + 1 < argc)
        {
            // Пункт «Закрепить в меню «Пуск»» из контекстного меню Проводника.
            QCoreApplication app(argc, argv);
            app.setApplicationName("StartMenu");
            Settings::get().load();
            Lang::load(Settings::get().language); // стандартные названия групп — на языке интерфейса
            bool pinned = false;
            {
                const FileLock lock; // прочитать-добавить-записать одним куском
                Config::instance().load();
                pinned = PinSync::pinPath(wideArg(i + 1));
                if (pinned)
                    Config::instance().save();
            }
            if (pinned)
            {
                if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, kItemsEvent))
                {
                    SetEvent(ev); // меню «наготове» перечитает плитки, а не затрёт их своей копией
                    CloseHandle(ev);
                }
            }
            return 0;
        }
        if (qstrcmp(argv[i], "--export-icons") == 0 && i + 1 < argc)
        {
            // Служебный режим: выгрузить иконки всех плиток в PNG 128 px (для макетов дизайна).
            QApplication app(argc, argv);
            setupApp(app);
            Config::instance().load();
            const QString dir = wideArg(i + 1);
            QDir().mkpath(dir);
            for (const Group& g : Config::instance().groups())
                for (const Tab& tab : g.tabs)
                    for (const Tile& t : tab.tiles)
                        for (const Item& it : t.isFolder ? t.children : QList<Item>{t.item})
                        {
                            const QPixmap pm = WinShell::loadIcon(it.path, 128);
                            QString name = it.name;
                            name.replace(QRegularExpression(QStringLiteral("[^\\w\\-. ]")), QStringLiteral("_"));
                            if (!pm.isNull())
                                pm.save(dir + QLatin1Char('/') + name + QStringLiteral(".png"), "PNG");
                        }
            return 0;
        }
    }
    return runHost(argc, argv);
}
