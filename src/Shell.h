#pragma once
#include <QList>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QWidget>

#include "Config.h"

// Всё, что касается Windows Shell: запуск, иконки, список приложений, фокус окна.
namespace WinShell
{
    // notFound: не показывать окно Windows, если файла нет, а сообщить об этом вызывающему (меню само скажет «Не нашёл программу»).
    // false — запуска не было (файла нет или отказались в окне администратора): меню не закрывать.
    bool launch(const Item& item, bool asAdmin = false, bool* notFound = nullptr);
    // Самопроверка или снимок: щёлкает по виджетам сама, открывать из неё чужие программы нельзя. true — открывать не надо
    bool testRun(const QString& target);
    void open(const QString& target);              // ms-settings:, папка, URL
    void showInFolder(const QString& path);
    void openRunDialog();
    // Питание
    enum class Power { Lock, SignOut, Sleep, Hibernate, Restart, Shutdown, UpdateRestart };
    void power(Power action);
    bool hibernateAvailable();                     // гибернация включена в Windows
    bool updateRestartPending();                   // Windows скачала обновление и ждёт перезагрузки
    bool isLocalFile(const QString& path);         // false для shell:AppsFolder\... и несуществующих путей
    QString mediaSourcePath(const QString& appId); // источник звука (SourceAppUserModelId) → путь, из которого грузится значок; пусто — не нашли
    QString fileLocation(const Item& item);        // настоящий файл или папка программы (для «Открыть расположение файла»); пусто — не найти

    QPixmap loadIcon(const QString& path, int px); // пустой QPixmap, если не вышло
    bool framedIcon(const QImage& img);            // крупного значка нет: оболочка положила мелкий в середину тонкой рамки
    // Всё из shell:AppsFolder, включая приложения Store; деинсталляторы не входят. С service — входят тоже,
    // а пути всех служебных записей (справки, сайты, отладчики, деинсталляторы) складываются в service
    QList<Item> allApps(QSet<QString>* service = nullptr);
    bool isServiceEntry(const QString& name, const QString& id); // id — из shell:AppsFolder
    QString programKey(const Item& item);          // одна и та же программа — один ключ, как бы на неё ни ссылались
    QString userPicturePath();
    QList<QPair<QString, QString>> installedBrowsers(); // название и путь к exe (из реестра Windows)
    QString defaultBrowserExe();                   // exe браузера по умолчанию (для иконки)

    // Матовое стекло средствами Windows (живое размытие того, что под окном). tint — цвет и прозрачность подложки.
    void setAcrylic(QWidget* window, bool enabled, const QColor& tint, bool clear = false);
    QColor screenMean(const QRect& px); // средний цвет куска экрана (физические точки)
    // Ползунок фона ведут в одной нашей программе — окна других меняются тут же, не через файл
    inline constexpr const wchar_t* LiveMenu = L"StartMenu.Live.Menu";
    inline constexpr const wchar_t* LiveSettings = L"StartMenu.Live.Settings";
    unsigned liveMessage();
    void markLive(QWidget* window, const wchar_t* prop);
    int postLive(const wchar_t* prop, unsigned value); // скольким видимым окнам ушло
    bool wallpaperMoves(); // на рабочем столе — окно чужой программы (живые обои), а не картинка Windows
    void setRoundCorners(QWidget* window, bool round);
    bool isUninstaller(const QString& name); // «Удалить …», «Uninstall …» — в списке программ не нужны
    void setCornerRadius(QWidget* window, int px); // Windows 11: 0 — острые, ≤6 — малые, иначе — обычные
    void setDarkTitleBar(QWidget* window);
    QString locationOf(const Item& item);          // куда ведёт плитка: цель ярлыка, путь программы и т.п.
    bool coversScreen(const QRect& win, const QRect& screen); // окно не меньше экрана (игра без рамки бывает на пиксель-другой больше)
    bool raiseTaskbar(const QRect& onScreen);     // над игрой на весь экран: показать панель задач (true — это была игра)
    void keepTaskbarAbove(const QRect& onScreen); // держать панель задач поверх игры, пока открыто меню
    void dismissForeground();                     // нажать Esc в активном окне (закрыть родной «Пуск»/поиск)
    bool lowerTaskbar(const QRect& onScreen);     // меню закрыто и снова активна игра на весь экран — убрать панель под неё
    void startSelf(const QString& arg);
    void startSelf(const QStringList& args);            // запустить StartMenu.exe с ключом (--settings, --menu …)

    // Замер скорости открытия (только если задана переменная STARTMENU_PERF=<файл>):
    // perfMark("этап") запоминает мс от запуска процесса, perfFlush дописывает строку в файл.
    void perfMark(const char* stage);
    void perfFlush(const QString& extra = {});

    // Журнал открытий/закрытий меню: %LOCALAPPDATA%/StartMenu/menu.log (последние ~64 КБ).
    void log(const QString& line);
    QString describeWindow(quintptr hwnd);      // «программа.exe · класс окна» — для журнала
    bool isPassiveWindow(quintptr hwnd);        // оверлей/всплывашка, которые не должны закрывать меню
    bool mouseButtonDown();                     // пользователь сейчас кликает (значит, это его выбор)
    // Панель → меню: «открываем под файл, который несут». Меню забирает метку один раз при показе
    void markDropOpen();
    bool takeDropOpen();
    bool switchKeysDown();                      // зажаты Alt или Win — пользователь сам переключает окна (Alt+Tab)

    // Жёсткий минимум рабочего набора: Windows не выгружает нашу память на диск даже при нехватке ОЗУ.
    // headroomMb — запас сверх уже занятого. Права администратора не нужны.
    bool lockWorkingSet(int headroomMb);

    void forceForeground(QWidget* window);
    quintptr foregroundWindow();
    bool foregroundIsOurs();
    void watchClicks(quintptr hwnd, bool on);   // сообщать окну о нажатиях мыши, даже если фокус не у него (Raw Input)
    bool isClickElsewhere(void* msg);           // это WM_INPUT с нажатием кнопки мыши мимо окон StartMenu (меню, панель, настройки)
}
