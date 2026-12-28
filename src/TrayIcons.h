#pragma once
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QStringList>

#include "TrayHost.h"

// Приложения области уведомлений (трея) Windows 11. Родная панель у нас скрыта, UI Automation её не видит,
// поэтому читаем только реестр HKCU\Control Panel\NotifyIconSettings (на чтение) и список процессов.
struct TrayApp
{
    QString exe;          // путь запущенного exe (known folder из реестра раскрыт)
    QString tooltip;      // InitialTooltip; может быть пуст
    QPixmap icon;         // снимок значка из реестра или значок exe
    int promoted = -1;    // IsPromoted: 1 — закреплён на панели трея, 0 — скрыт, -1 — значения нет
    QString aumid;        // у приложений Store: AUMID запущенного процесса, иначе пусто
    quint32 pid = 0;      // процесс, по которому нашли «запущено»; 0 — путь не удалось сверить
    bool running = true;  // false — запись реестра без запущенного процесса (только для окна настроек, includeStopped)
    bool ours = false;    // это StartMenu.exe: клик открывает наше меню, а меню значка — наше
    bool native = false;  // источник: true — TrayHost (клики уходят самому приложению), false — реестр (клик открывает/запускает)
    quintptr hwnd = 0;    // native: окно и uID значка
    quint32 uid = 0;

    QString name() const; // подсказка или имя exe без расширения
    QString key() const;  // нормализованный путь (нижний регистр, «/») — по нему схлопываются дубли
    bool operator==(const TrayApp& o) const
    {
        return key() == o.key() && tooltip == o.tooltip && icon.cacheKey() == o.icon.cacheKey() && hwnd == o.hwnd && uid == o.uid && native == o.native;
    }
};

// Запущенные приложения трея, которые стоит показать: дубли по пути схлопнуты, explorer, наши и системные исключены,
// скрытые в Windows (IsPromoted = 0) не показываются. Без IsPromoted значок виден, только если у записи есть подсказка
// (или showAll). iconPx — размер значка в физических пикселях. Вызывать из GUI-потока (QPixmap).
// includeStopped — добавить и не запущенные сейчас (running = false), которые иначе подошли бы: для списка в окне настроек.
// Наш StartMenu.exe показывается (один, даже если в реестре несколько путей).
QList<TrayApp> readTrayApps(int iconPx = 18, bool showAll = false, bool includeStopped = false);

// То же из TrayHost (живые значки с hwnd/uID и настоящей иконкой): те же правила показа (IsPromoted из реестра по пути exe,
// системные и explorer исключены, наш — один), плюс значки, которые приложение спрятало (NIS_HIDDEN), не показываются.
// Отдельный значок у каждой пары hwnd+uID; порядок — закреплённые первыми, дальше — в порядке регистрации.
QList<TrayApp> readNativeTrayApps(int iconPx = 18, bool showAll = false);

// Объединение источников: родные значки (native = true) плюс значки реестра (native = false) тех exe, от которых приёмник
// ничего не получил. exe, у которого есть хоть один значок в приёмнике (даже спрятанный приложением), из реестра не добавляется.
// Порядок: закреплённые первыми; внутри группы — родные, затем реестровые (в порядке запуска). Чистая функция (для --selftest-taskbar).
QList<TrayApp> mergeTrayApps(const QList<TrayApp>& native, const QList<TrayApp>& registry, const QSet<QString>& hostExeKeys);

// readNativeTrayApps + readTrayApps через mergeTrayApps.
QList<TrayApp> readMergedTrayApps(int iconPx = 18, bool showAll = false);

// Свёрнутые значки (hidden — Settings::taskbarTrayHidden): переставляет их в конец списка, порядок остальных не меняется.
// Возвращает, сколько значков свёрнуто.
int foldTrayApps(QList<TrayApp>& apps, const QStringList& hidden);

// Скрытые полностью значки (gone — Settings::taskbarTrayGone): убирает их из списка совсем. Возвращает, сколько убрано.
// Применяется до свёртки, поэтому «скрыть полностью» сильнее «свёрнут»; убранные кладёт в removed (если он задан).
int dropGoneTrayApps(QList<TrayApp>& apps, const QStringList& gone, QList<TrayApp>* removed = nullptr);

// Построчный отчёт по каждой записи реестра (для --tray-list): статус «запущено», IsPromoted, почему показано или скрыто.
QStringList trayReport(bool showAll);

// Правый клик по значку: что делать. Чистая функция (для --selftest-taskbar).
//   Native — родной значок: клик уходит приложению; OurMenu — наше меню (Shift, наш значок);
//   ProbeWait — значок из реестра, приёмник работает, рассылку можно повторить: рассылаем, ждём родной значок того же exe, потом клик ему;
//   ProbeNow — то же без рассылки (недавно уже была): только проверить, не появился ли родной значок;
//   Unavailable — родного меню не будет (приёмника нет): наше меню с пометкой «Меню приложения недоступно».
enum class TrayRightClick { Native, OurMenu, ProbeWait, ProbeNow, Unavailable };
// known — для значка есть известные действия (TrayActions): ждать родной значок не стоит, только быстрая проверка (ProbeNow).
TrayRightClick chooseTrayRightClick(const TrayApp& a, bool shift, bool hostRunning, bool broadcastAllowed, bool known = false);

// Системный exe (значки Windows не показываем): путь внутри папки Windows, кроме драйверов из DriverStore. Ключи — как TrayApp::key(),
// winDirKey с «/» на конце. Чистая функция.
bool isSystemTrayExe(const QString& exeKey, const QString& winDirKey);
// Python, Java, Node… запускают чужие скрипты: работающий exe не значит, что жив значок из записи Windows
bool isScriptHost(const QString& exeKey);

// Запись реестра NotifyIconSettings для поиска устаревших: ключ exe, подсказка, UID, время записи.
struct TrayRecordInfo
{
    QString exeKey;
    QString tip;
    int uid = -1;
    quint64 written = 0;
};
// Значок переехал в другой exe — одинаковые непустая подсказка и UID у разных exe: устаревшие записи (старше) -> индекс самой свежей.
// Чистая функция.
QHash<int, int> supersededTrayRecords(const QList<TrayRecordInfo>& recs);

// Родной значок того же exe (ключ как у TrayApp::key()) среди значков приёмника: не спрятанный и с сообщением обратного вызова. nullptr — нет.
const TrayHostIcon* findHostIconByExe(const QList<TrayHostIcon>& icons, const QString& exeKey);
