cmake_minimum_required(VERSION 3.21)
project(StartMenu VERSION 2.0.1 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets ZlibPrivate)

add_executable(StartMenu WIN32
    src/main.cpp
    src/Lang.h          src/Lang.cpp           # язык интерфейса
    src/Cities.h        src/Cities.cpp         # словарь городов для мирового времени
    src/NotesStore.h    src/NotesStore.cpp     # заметки: общие чтение и запись для меню и панели
    src/PlanStore.h     src/PlanStore.cpp      # дела календаря: заметки на день и напоминания
    src/PlanOpen.h      src/PlanOpen.cpp       # что открывает дело календаря: ссылка, файл, программа
    src/PlanPlate.h     src/PlanPlate.cpp      # плашка поверх окон: дело что-то открыло или вот-вот откроет
    src/NotesFlyout.h   src/NotesFlyout.cpp    # окошко заметок над островком
    src/WidgetFlyout.h  src/WidgetFlyout.cpp   # окошко с виджетом над островком
    src/TaskbarExtras.cpp                      # островки «Время в городах» и «Заметки»
    src/settings/CityEditor.h src/settings/DragRow.h src/settings/CityEditor.cpp src/settings/IslandEditor.h src/settings/IslandEditor.cpp src/settings/DragRow.cpp # список городов с поиском
    i18n/i18n.qrc       # переводы (встраиваются в exe)
    res/res.qrc         # картинки интерфейса (галочка чекбокса)
    src/Theme.h
    src/PaperTint.h     src/PaperTint.cpp      # оттенок обоев для стиля Fluent
    src/AppIcon.h       src/AppIcon.cpp
    src/BudsBattery.h   src/BudsBattery.cpp    # заряд наушников realme/OPPO/OnePlus у них самих
    src/app.rc          # иконка и сведения о версии exe
    src/Config.h        src/Config.cpp
    src/Scenes.h        src/Scenes.cpp         # «Сцены»: плитка с местами окон
    src/ScenesSelfTest.cpp src/SceneDialog.cpp
    src/RecentFiles.h   src/RecentFiles.cpp    # последние файлы программы в меню её значка
    src/Units.h         src/Units.cpp          # перевод единиц в поиске
    src/OpenWindows.h   src/OpenWindows.cpp    # открытые окна в поиске
    src/SceneTile.h     src/SceneTile.cpp      # вид плитки сцены: схема экрана
    src/Settings.h      src/Settings.cpp
    src/SettingsWindow.h src/SettingsWindow.cpp
    src/Ask.h           src/Ask.cpp         src/AskColor.cpp
    # окно настроек: общие компоненты (правит только этап 1) и разделы (по файлу на агента)
    src/settings/SettingsUi.h       src/settings/SettingsUi.cpp
    src/settings/Components.h       src/settings/Components.cpp
    src/settings/SettingsContext.h  src/settings/SettingsContext.cpp
    src/settings/SettingsSearch.h   src/settings/SettingsSearch.cpp  # поиск обычными словами
    src/settings/Previews.h         src/settings/PreviewWidget.cpp src/settings/Previews.cpp
    src/settings/Sections.h         src/settings/Sections.cpp
    src/settings/SectionAppearance.cpp
    src/settings/SectionTiles.cpp
    src/settings/SectionMotion.cpp
    src/settings/SectionWindow.cpp
    src/settings/SidebarEditor.h    src/settings/SidebarEditor.cpp   # редактор боковой панели и нижней строки
    src/settings/SectionWidgets.cpp
    src/settings/SectionTaskbar.cpp
    src/settings/SettingsSelfTest.cpp
    src/settings/SectionKeys.cpp
    src/settings/SectionData.cpp
    src/settings/SectionAbout.cpp
    src/settings/HealthRows.h       src/settings/HealthRows.cpp      # «Всё ли работает»
    src/settings/SiteEditor.h       src/settings/SiteEditor.cpp      # свои сайты для поиска
    src/KeyHook.h       src/KeyHook.cpp
    src/PlayerSpill.h   src/PlayerSpill.cpp src/StartWindowSpill.cpp src/StartWindowStack.cpp # отсвет плееров на меню
    src/WindowReveal.h  src/WindowReveal.cpp   # после клика по значку: окно правда видно?
    src/PanelKeys.h     src/PanelKeys.cpp      # Win+цифры: перехват сообщает панели
    src/Shell.h         src/Shell.cpp
    src/IconCache.h     src/IconCache.cpp
    src/Glyphs.h        src/Glyphs.cpp
    src/Workspace.h     src/Workspace.cpp src/WorkspaceStack.cpp # стопка виджетов
    src/AppList.h       src/AppList.cpp
    src/Sidebar.h       src/Sidebar.cpp
    src/SidebarLayout.h src/SidebarLayout.cpp # порядок, видимость и свои кнопки боковой панели
    src/SearchExtras.h  src/SearchExtras.cpp
    src/IconFilm.h src/IconFilm.cpp  # живые значки из гифок
    src/OwnIcons.h src/OwnIcons.cpp  # «Сменить значок…»: свои значки программ в меню и на панели
    src/RecentQueries.h src/RecentQueries.cpp  # недавние запросы под пустым полем поиска
    src/SearchWords.h   src/SearchWords.cpp    # разбор слов запроса: общий для меню и настроек
    src/FileSearch.h    src/FileSearch.cpp     # файлы по имени в поиске: индекс Windows Search, только чтение
    src/Commands.h      src/Commands.cpp      # команды в поиске: звук, тема, питание
    src/SearchDetails.h src/SearchDetails.cpp  # правая часть поиска: действия и недавние проекты
    src/SearchSelfTest.h src/SearchSelfTest.cpp # проверки поиска и выдуманные проекты для снимков
    src/MenuSelfTest.h src/MenuSelfTest.cpp     # проверки правок меню (клавиатура, «Вернуть», кнопки окон)
    src/RecentProjects.h src/RecentProjects.cpp # недавние проекты Unreal Engine и After Effects (только чтение)
    src/RecentRow.h     src/RecentRow.cpp     # ряд «Недавнее» внизу меню
    src/PinSync.h       src/PinSync.cpp
    src/Skin.h          src/Skin.cpp src/SkinStyles.cpp
    src/StartWindow.h   src/StartWindow.cpp
    src/MenuPane.h      src/MenuPane.cpp     # фон меню для окошек, меню и превью панели
    src/GlassPane.h     src/GlassPane.cpp    # «Стекло» для окон панели и меню
    src/LiquidGlass.h   src/LiquidGlass.cpp
    src/MediaSession.h  src/MediaSession.cpp   # что играет в Windows (C++/WinRT)
    src/MediaPlayer.h   src/MediaPlayer.cpp
    src/PlayerWindow.h  src/PlayerWindow.cpp   # панель большого плеера над меню
    src/PlayBox.h       src/PlayBox.cpp        # песочница для проверки без мыши (--play)
    src/Welcome.h       src/Welcome.cpp        # мастер первого запуска
    src/WelcomeApply.h  src/WelcomeApply.cpp   # применение выбора мастера
    src/ClipboardStore.h src/ClipboardStore.cpp # история буфера обмена (пишет трей)
    src/ClipboardView.h src/ClipboardView.cpp
    src/AudioControl.h  src/AudioControl.cpp   # громкость и устройство вывода
    src/AppAudio.h      src/AppAudio.cpp       # громкость программы по её кнопке в доке: связь со звуковыми сессиями
    src/MixerView.h     src/MixerView.cpp     # микшер громкости (общий для попапа и панели)
    src/WidgetSnap.h    src/WidgetSnap.cpp     # прилипание и направляющие при перетаскивании виджетов
    src/FloatingPanel.h src/FloatingPanel.cpp # основа виджетов-панелей рядом с меню (перетаскивание, растягивание, смещение)
    # виджеты рядом с меню: основа, список и по паре файлов на виджет
    src/widgets/WidgetBase.h     src/widgets/WidgetBase.cpp
    src/widgets/WidgetRegistry.h src/widgets/WidgetRegistry.cpp
    src/widgets/MixerWidget.h    src/widgets/MixerWidget.cpp    # микшер громкости
    src/widgets/SystemMonitorWidget.h src/widgets/SystemMonitorWidget.cpp # системный монитор
    src/widgets/NotesWidget.h    src/widgets/NotesWidget.cpp    # заметки и задачи
    src/widgets/ClockWidget.h    src/widgets/ClockWidget.cpp    # часы и календарь
    src/widgets/ClaudeLimitsWidget.h src/widgets/ClaudeLimitsWidget.cpp # лимиты Claude
    src/widgets/AiLimitsWidget.h src/widgets/AiLimitsWidget.cpp # «Лимиты ИИ»: контейнер разделов по сервисам
    src/widgets/ClipboardWidget.h src/widgets/ClipboardWidget.cpp # буфер обмена
    src/widgets/TimerWidget.h src/widgets/TimerWidget.cpp # таймер
    src/widgets/RecentWidget.h src/widgets/RecentWidget.cpp # недавние
    src/widgets/MicWidget.h src/widgets/MicWidget.cpp # микрофон
    src/widgets/PlayerWidget.h src/widgets/PlayerWidget.cpp # плеер
    src/widgets/ShelfWidget.h src/widgets/ShelfWidget.cpp # полка
    src/widgets/WeatherWidget.h src/widgets/WeatherWidget.cpp # погода
    src/widgets/TodayWidget.h src/widgets/TodayWidget.cpp src/DayStats.h src/DayStats.cpp # «Сегодня в цифрах» из OpenDayTrace
    src/LiveRim.h src/LiveRim.cpp # изгиб края «Жидкого стекла» на живых обоях
    src/IslandLink.h src/IslandLink.cpp src/widgets/IslandsWidget.h src/widgets/IslandsWidget.cpp # свои островки в меню
    src/widgets/CountdownWidget.h src/widgets/CountdownWidget.cpp # «Сколько осталось»: дни до дел календаря
    src/widgets/EnergyWidget.h src/widgets/EnergyWidget.cpp src/EnergyUse.h src/EnergyUse.cpp # «Электричество»: ватты и расход за день
    src/SoundPopup.h    src/SoundPopup.cpp
    src/SystemStats.h   src/SystemStats.cpp    # ЦП / ОЗУ / ГП / диск
    src/Demo.h          src/Demo.cpp           # --render --demo: выдуманные данные для снимков
    src/WidgetShots.h   src/WidgetShots.cpp    # --render-widgets <папка>: листы-снимки всех виджетов (для проверки вида)
    src/Backups.h       src/Backups.cpp        # резервные копии меню
    src/Updater.h       src/Updater.cpp        # проверка обновлений на GitHub
    src/WhatsNew.h      src/WhatsNew.cpp       # карточка «Что нового» после обновления
    src/FrameClock.h    src/FrameClock.cpp     # такт анимаций по кадрам монитора
    src/Glide.h                                # плавная прокрутка меню
    src/HoverFade.h                            # плавная подсветка наведения и нажатие
    src/StartWindowGhost.h src/StartWindowGhost.cpp  # уход меню: гаснущий снимок
    src/StartWindowLayer.h src/StartWindowLayer.cpp  # смена слоя: переход со сдвигом
    src/MenuMotionSelfTest.h src/MenuMotionSelfTest.cpp   # проверки движений меню (--selftest-menu)
    src/FoldTiles.h     src/FoldTiles.cpp      # свёрнутые виджеты: ряд квадратиков и полёт
    src/StartWindowFold.cpp                    # StartWindow: сворачивание виджетов
    src/FoldTileSelfTest.cpp
    src/DeskLayer.h     src/DeskLayer.cpp      # виджеты на рабочем столе
    src/DeskSelfTest.cpp                       # --selftest-desk
    src/FoldSelfTest.h  src/FoldSelfTest.cpp   # --selftest-fold: сворачивание и перетаскивание виджетов
    src/AdminHook.h     src/AdminHook.cpp      # перехват Win в окнах администратора (помощник)
    # панель задач
    src/TaskbarModel.h  src/TaskbarModel.cpp
    src/WidgetCatalog.h src/WidgetCatalog.cpp   # единые виджеты: в меню, на панели или в обоих местах
    src/TrayIcons.h     src/TrayIcons.cpp       # значки области уведомлений (реестр NotifyIconSettings + процессы)
    src/TrayHost.h      src/TrayHost.cpp        # свой приёмник Shell_NotifyIcon (окно Shell_TrayWnd, как у RetroBar)
    src/TaskList.h      src/TaskList.cpp        # прогресс и бейджи программ (ITaskbarList3) через то же окно
    src/Notifications.h src/Notifications.cpp   # число уведомлений Windows для часов
    src/TrayActions.h   src/TrayActions.cpp     # значки трея без родного отклика: известные действия, левый клик, --tray-diag
    src/NativeTaskbar.h src/NativeTaskbar.cpp
    src/PanelScreen.h   src/PanelScreen.cpp     # панель на других мониторах
    src/TaskbarWindow.h src/TaskbarWindow.cpp
    src/TaskbarLookKinds.h src/TaskbarLookKinds.cpp
    src/TaskbarGlass.h src/TaskbarGlass.cpp
    src/PanelSources.h  src/PanelSources.cpp    # рабочие столы, точка приватности, температура из кэша погоды
    src/ClaudeHookJson.h
    src/ClaudeHooks.h   src/ClaudeHooks.cpp     # «Claude ждёт ответа»: хуки Claude Code и состояния сессий
    src/ClaudeList.h    src/ClaudeList.cpp      # список сессий над значком Claude
    src/RenderWatch.h   src/RenderWatch.cpp     # сторож рендера: процессы и журналы программ
    src/PanelEvents.h   src/PanelEvents.cpp     # временный остров (снимок, «Скопировано»), «Фокус», остров активного окна: логика
    src/PanelShelf.h    src/PanelShelf.cpp      # полка файлов (общий shelf.json) и удержание при перетаскивании
    src/WaitLogic.h     src/WaitLogic.cpp       # загрузки, список «Ждёт вас», файл таймера: логика
    src/WaitFlyout.h    src/WaitFlyout.cpp      # список «Ждёт вас» над островом
    src/TimeDial.h      src/TimeDial.cpp        # циферблат: таймер и время дела
    src/DropWindow.h    src/DropWindow.cpp      # капля поверх экрана: из окошка в панель или в другое окошко
    src/TimerFlyout.h   src/TimerFlyout.cpp     # окошко таймеров над островком-часами
    src/WorkLogic.h     src/WorkLogic.cpp       # палитра, действия с файлами полки, «Вернуться к делу»: логика
    src/MediaWork.h     src/MediaWork.cpp       # звук и видео средствами Windows (Media Foundation)
    src/FileWorkHost.h  src/FileWorkHost.cpp    # ход работы с файлами, окошко из Проводника
    src/WorkFlyouts.h   src/WorkFlyouts.cpp     # окошки палитры и полки
    src/PanelText.h
    src/TaskbarWork.cpp                         # панель: палитра и «Вернуться к делу»
    src/TaskbarContext.cpp src/CalendarFeed.h src/CalendarFeed.cpp # панель: острова под программу, «Следующая встреча»
    src/TaskbarCapsule.cpp                      # панель: капсула событий и карточка над панелью
    src/TaskbarPlan.cpp                         # панель: напоминания из календаря
    src/TaskbarWait.cpp                         # панель: «Ждёт вас», остров загрузки, живая кромка
    src/UserIsland.h  src/UserIsland.cpp  src/UserIslandSamples.cpp  src/TaskbarMine.cpp # свои островки со сценариями
    src/TaskbarAuto.cpp                         # панель: «Автообработка файлов»
    src/PanelRoll.h     src/PanelRoll.cpp       # панель: перекат цифр громкости и таймеров
    src/TaskbarShelf.cpp                        # полка на панели и перетаскивание файлов над панелью
    src/PanelHide.h     src/TaskbarHide.cpp     # панель: автоскрытие
    src/WindowGuard.h   src/WindowGuard.cpp   src/TaskbarGuard.cpp # панель и меню не сворачиваются чужими программами, зависшие перезапускаются
    src/TaskbarSide.h                            # панель столбиком: перевод координат
    src/TaskbarOrder.h  src/TaskbarRow.cpp      # панель: перестановка значков мышью и закрепление броском
    src/GroupStack.h    src/GroupStack.cpp      # группа меню на панели: чтение items.json, значок 2×2
    src/FlyoutGroup.h   src/FlyoutGroup.cpp     # поповер стопки группы
    src/PanelMenu.h     src/PanelMenu.cpp      # контекстные меню панели: поверх всех окон, стиль панели, анимации
    src/TaskbarPicker.h src/TaskbarPicker.cpp   # окно-каталог элементов панели
    src/AppChooser.h    src/AppChooser.cpp      # окно «Добавить программы»
    src/RecentApps.h    src/RecentApps.cpp      # «недавние» программы для окон выбора
    src/TaskbarPreview.h src/TaskbarPreview.cpp  # превью окон над кнопкой программы
    src/SysControl.h    src/SysControl.cpp      # Wi-Fi, Bluetooth, яркость, имя сети для быстрой панели
    src/MonitorLight.h  src/MonitorLight.cpp    # яркость мониторов: внешние по DDC/CI, ноутбук через Windows
    src/Lyrics.h        src/Lyrics.cpp          # текст песни: своя папка, кэш, lrclib.net
    src/LyricsPane.h    src/LyricsPane.cpp      # панелька с текстом песни над островком музыки
    src/TaskbarLyrics.cpp                       # панель: когда и где показывать текст песни
    src/ScreenDim.h     src/ScreenDim.cpp       # сильное затемнение: чёрное окно поверх экранов
    src/Flyout.h        src/Flyout.cpp          # всплывающая панель над островом панели задач и её элементы
    src/FlyoutQuick.h   src/FlyoutQuick.cpp     # «быстрые настройки»: сеть, Bluetooth, звук, батарея
    src/FlyoutCalendar.h src/FlyoutCalendar.cpp # календарь по клику на часы
    src/FlyoutDay.h src/FlyoutDay.cpp           # окошко дня рядом с календарём
    src/FlyoutWeather.h src/FlyoutWeather.cpp   # подробная погода рядом с календарём
    src/widgets/WidgetOptions.h src/widgets/WidgetOptions.cpp # главные параметры виджета в правом клике
    src/MonitorFlyout.h src/MonitorFlyout.cpp   # подробный «Монитор»: обзор за минуту и кто занял процессор
    src/EnergyFlyout.h  src/EnergyFlyout.cpp    # «Электричество: отчёт»: день, месяц, год
    src/ScreenText.h    src/ScreenText.cpp      # «Текст с экрана»: выделить прямоугольник и распознать
    src/ProcStats.h     src/ProcStats.cpp       # какие программы занимают процессор, память и видеокарту
)

# без этого смена app.ico не попадает в exe: сборка следит только за app.rc
set_source_files_properties(src/app.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico")
target_link_libraries(StartMenu PRIVATE Qt6::Widgets Qt6::ZlibPrivate) # zlib уже внутри Qt6Core: ZIP на полке
if(WIN32)
    target_link_libraries(StartMenu PRIVATE user32 shell32 crypt32 winhttp ole32 oleaut32 uuid advapi32 psapi PowrProf dwmapi version shlwapi windowsapp pdh dxgi urlmon iphlpapi wlanapi wbemuuid shcore propsys
                          mfplat mfreadwrite mfuuid mf dxva2 delayimp)
    # Кодеры нужны редко: библиотеки грузятся при первом использовании, а не вместе с меню
    target_link_options(StartMenu PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /DELAYLOAD:mf.dll /DELAYLOAD:dxva2.dll)
    target_compile_definitions(StartMenu PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX APP_VERSION="${PROJECT_VERSION}")
endif()
if(MSVC)
    # Исходники в UTF-8 без BOM: без /utf-8 кириллица в строках превратится в кракозябры.
    target_compile_options(StartMenu PRIVATE /utf-8 /W4 /permissive-)
endif()

# Помощник хуков Claude Code: крошечный exe без Qt и без библиотек C++ рядом — его запускают на каждое событие
add_executable(StartMenuHook WIN32 hook/StartMenuHook.cpp src/ClaudeHookJson.h)
set_target_properties(StartMenuHook PROPERTIES AUTOMOC OFF AUTORCC OFF MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_link_libraries(StartMenuHook PRIVATE shell32 ole32)
target_compile_definitions(StartMenuHook PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(StartMenuHook PRIVATE /utf-8 /W4 /permissive-)
endif()
add_dependencies(StartMenu StartMenuHook)
