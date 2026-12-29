// --selftest-settings: согласие на лимиты ИИ (без согласия — ни чтения файла входа, ни сети), миграция старых настроек,
// индексы разделов окна настроек. В сеть не ходит, настоящие settings.json и кэш не трогает.
#include "Sections.h"
#include "../WelcomeApply.h"
#include "../Welcome.h"
#include "../Lang.h"
#include "../SettingsWindow.h"
#include "../Ask.h"
#include "../Backups.h"
#include "../Config.h"
#include "HealthRows.h"
#include "SiteEditor.h"
#include <QEnterEvent>
#include <QEventLoop>
#include <QTimer>
#include <utility>
#include "../Theme.h"
#include "SettingsUi.h"
#include <QDialog>
#include <QPushButton>
#include "../SearchExtras.h"
#include "../WidgetCatalog.h"
#include "../TaskbarModel.h"
#include "../widgets/AiLimitsWidget.h"
#include "../widgets/ClaudeLimitsWidget.h"
#include "../widgets/SystemMonitorWidget.h"
#include "../widgets/WidgetRegistry.h"

#include "CityEditor.h"
#include "Components.h"
#include "DragRow.h"
#include "Previews.h"
#include "../SidebarLayout.h"
#include <QComboBox>
#include <memory>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QFile>
#include <QLabel>
#include <QScrollArea>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QSet>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QLockFile>
#include <QTemporaryDir>
#include <QWidget>
#include <cstdio>

namespace
{
    QJsonObject obj(const char* json)
    {
        return QJsonDocument::fromJson(QByteArray(json)).object();
    }
}

// Ловит виджеты, которые показались отдельным окном: кнопка без родителя на миг всплывает посреди экрана со значком программы
class StrayWindows : public QObject
{
public:
    QStringList seen;
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::Show && o->isWidgetType())
            if (auto* w = static_cast<QWidget*>(o); w->isWindow() && !w->testAttribute(Qt::WA_DontShowOnScreen))
                seen << QString::fromLatin1(w->metaObject()->className());
        return false;
    }
};

int runSettingsSelfTest(int argc, char* argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("StartMenu"));
    QStandardPaths::setTestModeEnabled(true);   // кэш виджетов — в тестовой папке Qt, не в настоящей
    Lang::load(QStringLiteral("en"));
    int fails = 0;
    auto check = [&fails](bool ok, const char* what) {
        if (!ok)
        {
            ++fails;
            fprintf(stderr, "FAIL: %s\n", what);
        }
    };

    // Подсветка кнопок: проступает плавно и так же уходит
    {
        SetUi::installHoverGlow();
        QPushButton b(QStringLiteral("x"));
        b.setStyleSheet(QStringLiteral("QPushButton { background: #808080; border: none; }"));
        b.setAttribute(Qt::WA_DontShowOnScreen);
        b.resize(120, 32);
        b.show();
        const bool motion = std::exchange(Theme::MotionOn, true);
        const auto shade = [&b] { return b.grab().toImage().pixelColor(12, 16).lightness(); };
        const auto wait = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const int rest = shade();
        QEnterEvent in(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
        QApplication::sendEvent(&b, &in);
        const int first = shade();
        wait(320);
        const int lit = shade();
        QEvent out(QEvent::Leave);
        QApplication::sendEvent(&b, &out);
        wait(320);
        check(std::abs(first - rest) <= 4 && std::abs(lit - rest) >= 8 && shade() == rest, "кнопки настроек: подсветка плавная и гаснет");
        Theme::MotionOn = motion;
    }

    // Чистая функция: без согласия нельзя ничего, с согласием — только включённому виджету
    check(!allowLimitsAccess(false) && !allowLimitsAccess(false, true) && !allowLimitsAccess(false, false), "allowLimitsAccess: без согласия нельзя");
    check(allowLimitsAccess(true) && allowLimitsAccess(true, true) && !allowLimitsAccess(true, false), "allowLimitsAccess: с согласием — только включённому виджету");

    // Признаки «виджетами лимитов уже пользовались»
    check(!Settings::limitsUsedBefore(obj("{}"), false), "limitsUsedBefore: пустые настройки — нет");
    check(Settings::limitsUsedBefore(obj("{}"), true), "limitsUsedBefore: есть кэш — да");
    check(Settings::limitsUsedBefore(obj(R"({"taskbarItems":[{"id":"a","w":"claude"}]})"), false), "limitsUsedBefore: claude на панели — да");
    check(Settings::limitsUsedBefore(obj(R"({"taskbarItems":[{"id":"a","w":"chatgpt"}]})"), false), "limitsUsedBefore: chatgpt на панели — да");
    check(!Settings::limitsUsedBefore(obj(R"({"taskbarItems":[{"id":"a","w":"clock"}]})"), false), "limitsUsedBefore: другие элементы — нет");
    check(Settings::limitsUsedBefore(obj(R"({"widgets":{"claudelimits":{"mode":2}}})"), false), "limitsUsedBefore: виджет в меню — да");
    check(!Settings::limitsUsedBefore(obj(R"({"widgets":{"claudelimits":{"mode":0},"mixer":{"mode":1}}})"), false), "limitsUsedBefore: выключенный и чужой виджеты — нет");

    // Загрузка: ключа нет — один раз по признакам; ключ есть — как записан; сохранение пишет ключ
    QTemporaryDir tmp;
    check(tmp.isValid(), "временная папка");
    const QString file = QDir::toNativeSeparators(tmp.filePath(QStringLiteral("settings.json")));
    qputenv("STARTMENU_SETTINGS_FILE", file.toUtf8());
    const auto writeRaw = [&file](const QByteArray& json) {
        QFile f(file);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(json);
    };
    {
        Settings s;
        writeRaw(R"({"taskbarItems":[{"id":"c","w":"claude","span":1}],"theme":1})");
        s.load();
        check(s.limitsConsent && s.limitsConsentMigrated, "миграция: claude на панели -> согласие выставлено и помечено");
        s.save();
        Settings t;
        t.load();
        check(t.limitsConsent && t.limitsConsentMigrated, "миграция: после сохранения ключ записан и читается как есть");
        t.limitsConsent = false;
        t.limitsConsentMigrated = false;
        t.save();
        Settings u;
        u.load();
        check(!u.limitsConsent && !u.limitsConsentMigrated, "согласие, снятое человеком, повторно не выставляется");
    }
    {
        Settings s;
        writeRaw(R"({"theme":1})");
        s.load();
        check(!s.limitsConsent && !s.limitsConsentMigrated, "миграция: виджетов нет -> согласия нет");
        writeRaw(R"({"limitsConsent":false,"widgets":{"claudelimits":{"mode":2}}})");
        s.load();
        check(!s.limitsConsent, "ключ в файле сильнее признаков использования");
        QFile::remove(file + QStringLiteral(".bak"));
        writeRaw(QByteArray());
        s.load();
        check(!s.limitsConsent, "пустой файл (первый запуск) -> согласия нет");
    }

    // Виджет без согласия: включён флагом, лежит кэш, опрос запущен — но файл входа не читается и в сеть никто не идёт
    {
        writeRaw(R"({"limitsConsent":false})");
        Settings::get().load();
        check(!Settings::get().limitsConsent, "виджет: согласие в Settings выключено");
        // Тестовая папка Qt одна на все копии программы: проверки из соседних копий ждут друг друга
        QLockFile turn(QDir::tempPath() + QStringLiteral("/StartMenu-selftest-limits.lock"));
        check(turn.tryLock(30000), "кэш лимитов: дождались очереди");
        const QString data = Settings::limitsDataPath(QStringLiteral("claudelimits"));
        QDir().mkpath(QFileInfo(data).absolutePath());
        {
            QFile f(data);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(R"({"enabled":true,"cache":{"savedAt":1,"limits":[{"key":"five_hour","pct":50,"resetsAt":0}]}})");
        }
        const int before = ClaudeLimitsWidget::accessCount();
        {
            QWidget host;
            ClaudeLimitsWidget w(&host, 0);
            w.setBackgroundPolling(true);
            w.show();
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 400)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            check(ClaudeLimitsWidget::accessCount() == before, "виджет без согласия: ни чтения файла входа, ни запроса в сеть");
        }
        check(ClaudeLimitsWidget::diagnose(0).contains(QStringLiteral("нет согласия")), "--limits-check без согласия: запроса нет");
        check(ClaudeLimitsWidget::accessCount() == before, "--limits-check без согласия: счётчик не вырос");
        ClaudeLimitsWidget::clearCache();
        QFile f(data);
        const bool opened = f.open(QIODevice::ReadOnly);
        const QJsonObject o = opened ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        check(opened && !o.contains(QStringLiteral("cache")) && o.value(QStringLiteral("enabled")).toBool(), "clearCache: кэш убран, флаг «включён» остался");
        f.close();
        QFile::remove(data);
    }

    // «Лимиты ИИ»: по разделу на сервис (Claude, ChatGPT) друг под другом; без согласия — ни файла входа, ни сети
    {
        writeRaw(R"({"limitsConsent":false,"limitsServices":3,"sysmonMetrics":1})");
        Settings::get().load();
        const int before = ClaudeLimitsWidget::accessCount();
        QWidget host;
        AiLimitsWidget w(&host);
        check(w.sectionCount() == 2 && w.section(0) && w.section(1) && !w.section(2), "лимиты ИИ: два сервиса — два раздела");
        const QSize two = w.defaultSize();
        w.setServices(1);
        check(w.sectionCount() == 1 && !w.section(1) && w.defaultSize().height() < two.height(), "лимиты ИИ: один сервис — один раздел, ниже");
        w.setServices(0);
        check(w.sectionCount() == 1 && w.section(0), "лимиты ИИ: пустая маска — Claude по умолчанию");
        w.show();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 300)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        check(ClaudeLimitsWidget::accessCount() == before, "лимиты ИИ без согласия: ни чтения файла входа, ни запроса в сеть");
        w.settingsReloaded();   // limitsServices = 3 из файла
        check(w.sectionCount() == 2, "лимиты ИИ: смена сервисов в настройках подхватывается");
        w.hide();
        SystemMonitorWidget mon(&host);
        const int one = mon.defaultSize().height();
        mon.setMetrics(15, true);
        check(mon.defaultSize().height() == 360 + WidgetBase::TitleH && one < 120 + WidgetBase::TitleH && mon.minSize().height() == 130, "монитор: высота по числу метров (пять строк — 260×360 и заголовок)");
        mon.settingsReloaded();
        check(mon.defaultSize().height() == one, "монитор: метры берутся из sysmonMetrics");
    }

    // «Часы»: свои города — чужие значения отбрасываются, пустой список сохраняется
    {
        const QStringList def = Settings().clockZones;
        const auto from = [&def](const char* json) { return Settings::clockZonesFrom(QJsonDocument::fromJson(json).object().value(QStringLiteral("z")), def); };
        check(def.size() == 3 && from("{}") == def && from(R"({"z":"Europe/Paris"})") == def, "часы: нет поля или чужой тип — города по умолчанию");
        check(from(R"({"z":[]})").isEmpty() && from(R"({"z":["Nowhere/City",5]})") == def, "часы: пустой список — выбор человека, мусор — нет");
        check(from(R"({"z":["Europe/Paris","Europe/Paris","x",null,"Asia/Dubai","Europe/Moscow","Europe/Berlin","Asia/Tokyo","Asia/Seoul","Asia/Bangkok"]})")
                  == QStringList({QStringLiteral("Europe/Paris"), QStringLiteral("Asia/Dubai"), QStringLiteral("Europe/Moscow"), QStringLiteral("Europe/Berlin"),
                                  QStringLiteral("Asia/Tokyo"), QStringLiteral("Asia/Seoul")}),
              "часы: без повторов и чужого, не больше шести");
        for (const QStringList& zones : {QStringList(), QStringList{QStringLiteral("Asia/Dubai")}})
        {
            writeRaw("{}");
            Settings::get().load();
            Settings::get().clockZones = zones;
            Settings::get().save();
            Settings::get().clockZones = def;
            Settings::get().load();
            check(Settings::get().clockZones == zones, "часы: города переживают запись и чтение");
        }
        {
            // «Сохранить всё»: личное в файл не попадает, а при загрузке своё личное остаётся
            const QJsonObject items{{"layouts", QJsonArray{1}}}, mine{{"skin", 1}, {"calendarLink", "мой"}, {"limitsConsent", true}};
            const QJsonObject file = Backups::pack(items, mine), inside = file["settings"].toObject();
            check(file.contains("layouts") && inside["skin"].toInt() == 1 && !inside.contains("calendarLink") && !inside.contains("limitsConsent"), "сохранить всё: без личного");
            const QJsonObject merged = Backups::mergeSettings(mine, {{"skin", 3}, {"calendarLink", "чужой"}, {"avatarPath", "C:/чужой.png"}});
            check(merged["skin"].toInt() == 3 && merged["calendarLink"].toString() == QStringLiteral("мой") && !merged.contains("avatarPath"), "загрузить всё: своё личное остаётся");
        }
        // «Время в городах» на панели: по умолчанию пусто, своё название переживает запись, битое отбрасывается
        check(!Settings().taskbarCities && Settings().panelZones().isEmpty(), "панель: сама города не показывает");
        const auto read = [&](const char* json) { writeRaw(json); Settings::get().load(); return Settings::get().clockZones; };
        const QStringList both{QStringLiteral("Asia/Bangkok|Phuket"), QStringLiteral("Europe/Moscow")};
        check(read(R"({"taskbarZones":["Asia/Bangkok|Phuket","junk",{"id":1},"Europe/Moscow"]})") == both && Settings::get().panelZones() == both,
              "города: список панели стал общим, стандартные не добавились");
        Settings::get().save();
        Settings::get().clockZones.clear();
        Settings::get().load();
        check(Settings::get().clockZones == both && Settings::get().taskbarCities, "города: общий список переживает запись и чтение");
        check(read(R"({"taskbarZones":["Asia/Bangkok|Phuket"],"clockZones":["Asia/Bangkok","Asia/Dubai"]})") == QStringList({QStringLiteral("Asia/Bangkok|Phuket"), QStringLiteral("Asia/Dubai")}),
              "города: свои города виджета добавлены к списку панели без повторов");
        check(read(R"({"taskbarZones":"Europe/Moscow"})") == def && Settings::get().panelZones().isEmpty(), "города: на панели не было — и не появились");
        check(read(R"({"taskbarCities":false,"clockZones":["Asia/Dubai"],"taskbarZones":["Asia/Tokyo","Asia/Seoul","Asia/Bangkok"]})").size() == 1 && Settings::get().panelZones().isEmpty(), "города: перенос только один раз");
        // «Без анимации»: старое «меню без анимации» гасило всё — так и осталось; иначе части независимы
        read(R"({"animation":0})");
        check(Settings::get().noMotion, "движение: прежнее «без анимации» стало общим");
        read(R"({"animation":0,"noMotion":false})");
        check(!Settings::get().noMotion && Settings::get().animation == Settings::Animation::None, "движение: меню без анимации, остальное живое");
        read("{}");
        check(!Settings::get().noMotion && !Settings().noMotion, "движение: по умолчанию включено");
    }

    // Снимки заглушки без согласия (по просьбе: SM_LIMITS_SHOT=<папка>)
    if (const QString shotDir = qEnvironmentVariable("SM_LIMITS_SHOT"); !shotDir.isEmpty())
    {
        QDir().mkpath(shotDir);
        QWidget host;
        for (int k = 0; k < 3; ++k)
        {
            auto* w = new ClaudeLimitsWidget(&host, k);
            w->setTestConsent(false);
            w->resize(w->defaultSize());
            w->grab().save(shotDir + QStringLiteral("/limits-noconsent-%1.png").arg(k));
            delete w;
        }
    }

    // Разделы: id строк уникальны, панель задач живёт в своём разделе
    {
        const QList<SectionDef> secs = allSections();
        QSet<QString> ids, secIds;
        bool dup = false, taskbarOk = true;
        int taskbarRows = 0;
        for (const SectionDef& d : secs)
        {
            check(!secIds.contains(d.id), "разделы: id раздела уникален");
            secIds.insert(d.id);
            const SectionIndex index = d.index();   // не временный объект в range-for: ссылка на список иначе повиснет
            for (const SettingInfo& i : index.list())
            {
                dup = dup || ids.contains(i.id);
                ids.insert(i.id);
                if (i.id.startsWith(QStringLiteral("taskbar.")))
                {
                    ++taskbarRows;
                    const QString home = i.id.startsWith(QStringLiteral("taskbar.ambient")) ? QStringLiteral("widgets")
                                         : i.id == QLatin1String("taskbar.hoverFx") ? QStringLiteral("motion") : QStringLiteral("taskbar");
                    taskbarOk = taskbarOk && d.id == home;
                }
            }
        }
        check(!dup, "индексы: id строк не повторяются между разделами");
        check(secs.size() == 8 && taskbarRows >= 40 && taskbarOk, "панель задач: строки панели в своём разделе, подсветка плеера — в «Виджетах», игра — в «Панели задач»");
        // Полный перечень до переделки окна: ни одна настройка не потерялась
        check(ids.size() == 250, qPrintable(QStringLiteral("индекс: строк %1").arg(ids.size())));
        check(ids.contains(QStringLiteral("widgets.limitsConsent")) && ids.contains(QStringLiteral("widgets.limitsClear")), "лимиты ИИ: строки согласия и очистки кэша в индексе");
        check(ids.contains(QStringLiteral("widgets.sysmon.cpu")) && ids.contains(QStringLiteral("widgets.claudelimits.chatgpt")) && ids.contains(QStringLiteral("widgets.claudelimits.menu"))
                  && !ids.contains(QStringLiteral("widgets.codexlimits")),
              "виджеты: единые «Монитор» и «Лимиты ИИ» — метры, сервисы и положение в меню в индексе, отдельной карточки ChatGPT нет");
        check(ids.contains(QStringLiteral("keys.startMenuKind")) && !ids.contains(QStringLiteral("keys.winKey")), "клавиши: «как открывать меню» — одна строка");
    }

    // Окно тянут вширь: раскладка верна сразу, до первой перерисовки. Иначе строки и кнопки прыгают — окно мелькает
    {
        writeRaw(R"({"limitsConsent":false,"opacity":37,"recentProjects":false,"animations":false})");
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1100, 720);
        w.show();
        const auto places = [](SettingsPage* pg) {
            QHash<const QWidget*, QRect> out;
            for (const QWidget* x : pg->findChildren<QWidget*>())
                if (x->isVisibleTo(pg))
                    out.insert(x, QRect(x->mapTo(pg, QPoint(0, 0)), x->size()));
            return out;
        };
        int steps = 0, jumps = 0;
        qint64 worst = 0, sum = 0;
        for (int s = 0; s < w.sectionCount(); ++s)
        {
            w.showSection(s, false);
            SettingsPage* pg = w.sectionPage(s);
            for (int k = 0; k < qMax(1, pg->tabCount()); ++k)
            {
                if (pg->tabCount())
                    pg->setTab(k);
                for (int n = 0; n < 20; ++n)
                    QCoreApplication::processEvents();
                for (const int width : {1100, 1040, 985, 930, 880, 835, 820, 860, 905, 960, 1010, 1075})
                {
                    QElapsedTimer t;
                    t.start();
                    w.resize(width, 720);
                    const qint64 us = t.nsecsElapsed() / 1000;
                    worst = qMax(worst, us);
                    sum += us;
                    const auto at = places(pg);
                    for (int n = 0; n < 16; ++n)
                        QCoreApplication::processEvents();
                    const auto then = places(pg);
                    ++steps;
                    if (at == then)
                        continue;
                    ++jumps;
                    if (jumps <= 6)
                        for (auto it = then.begin(); it != then.end(); ++it)
                            if (at.value(it.key()) != it.value())
                            {
                                const QRect a = at.value(it.key()), b = it.value();
                                fprintf(stderr, "прыгает: раздел %d, вкладка %d, ширина %d: %s '%s' %d,%d %dx%d -> %d,%d %dx%d\n", s, k, width, it.key()->metaObject()->className(),
                                        qPrintable(it.key()->accessibleName()), a.x(), a.y(), a.width(), a.height(), b.x(), b.y(), b.width(), b.height());
                                break;
                            }
                }
            }
        }
        fprintf(stderr, "растягивание настроек: шагов %d, с прыжком %d, шаг в среднем %.1f мс, худший %.1f мс\n", steps, jumps, sum / 1000.0 / qMax(1, steps), worst / 1000.0);
        check(jumps == 0, "окно тянут вширь: строки не прыгают");
    }

    // Окно настроек: Tab идёт «поиск → разделы → контролы страницы → нижние кнопки» на каждой странице; у контролов есть имена для диктора
    {
        writeRaw(R"({"limitsConsent":false})");
        StrayWindows stray;
        app.installEventFilter(&stray);
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);   // раскладка и фокус есть, на экране ничего не появляется
        w.resize(1000, 720);
        w.show();
        QCoreApplication::processEvents();
        int unnamed = 0;
        for (int s = 0; s < w.sectionCount(); ++s)
        {
            w.showSection(s, false);
            QCoreApplication::processEvents();
            {
                // Каждая строка индекса есть на странице, и к ней можно перейти
                SettingsPage* pg = w.sectionPage(s);
                QHash<QString, SettingRow*> rows;
                for (SettingRow* r : pg->findChildren<SettingRow*>())
                {
                    rows.insert(r->id(), r);
                    for (const QString& a : r->aliases())
                        rows.insert(a, r);
                }
                const QList<SectionDef> secs = allSections();
                const SectionIndex index = secs[s].index();
                for (const SettingInfo& i : index.list())
                {
                    SettingRow* r = rows.value(i.id);
                    check(r, qPrintable(QStringLiteral("страница: нет строки ") + i.id));
                    if (!r || r->isHidden())
                        continue;
                    pg->scrollToWidget(r, false);
                    check(r->isVisibleTo(pg) || !r->isEnabled(), qPrintable(QStringLiteral("поиск не раскрывает ") + i.id));
                }
                // Узкое окно: содержимое вкладки не шире видимого места
                w.resize(820, 500);
                for (int k = 0; k < qMax(1, pg->tabCount()); ++k)
                {
                    if (pg->tabCount())
                        pg->setTab(k);
                    for (int n = 0; n < 20; ++n)
                        QCoreApplication::processEvents();
                    QScrollArea* sc = pg->scrollArea();
                    // Раскрытые строки не сплющены: тексту хватает высоты
                    for (SettingRow* r : pg->findChildren<SettingRow*>())
                        for (QLabel* l : r->findChildren<QLabel*>())
                            if (l->isVisibleTo(pg) && l->wordWrap() && l->height() < l->heightForWidth(l->width()) - 2)
                            {
                                fprintf(stderr, "сплющена %s: %d из %d; строка %dx%d, мин %d, нужно %d\n", qPrintable(r->id()), l->height(), l->heightForWidth(l->width()),
                                        r->width(), r->height(), r->minimumHeight(), r->heightForWidth(r->width()));
                                check(false, "раскрытые строки: не хватает высоты");
                            }
                    if (sc->widget()->width() > sc->viewport()->width())
                    {
                        fprintf(stderr, "раздел %d, вкладка %d: %d шире %d\n", s, k, sc->widget()->width(), sc->viewport()->width());
                        for (QWidget* x : sc->widget()->findChildren<QWidget*>())
                            if (x->isVisibleTo(sc) && x->minimumSizeHint().width() > sc->viewport()->width() - 60)
                                fprintf(stderr, "   %s '%s' %d\n", x->metaObject()->className(), qPrintable(x->accessibleName()), x->minimumSizeHint().width());
                        check(false, "узкое окно: содержимое шире страницы");
                    }
                }
                w.resize(1000, 720);
                if (pg->tabCount())
                    pg->setTab(0);
                int lit = 0;
                for (const QAbstractButton* b : w.findChildren<QAbstractButton*>())
                    lit += b->accessibleDescription() == TXT("Раздел настроек") && b->isChecked();
                check(lit == 1, qPrintable(QStringLiteral("слева выбран один раздел, а не %1").arg(lit)));
            }
            // Класс места: 0 — левая панель, 1 — страница, 2 — нижняя полоса с кнопками
            QStackedWidget* stack = w.findChild<QStackedWidget*>();
            const auto zone = [&w, stack](QWidget* x) {
                if (stack && stack->isAncestorOf(x))
                    return 1;
                return x->mapTo(&w, QPoint(0, 0)).x() < 220 ? 0 : 2;
            };
            QList<int> zones;
            QWidget* first = w.focusWidget();
            Q_UNUSED(first)
            QWidget* start = w.findChild<QLineEdit*>();
            for (QWidget* x = start ? start->nextInFocusChain() : nullptr; x && x != start; x = x->nextInFocusChain())
            {
                if (!x->isVisibleTo(&w) || !x->isEnabled() || !(x->focusPolicy() & Qt::TabFocus) || x->window() != &w)
                    continue;
                if (qobject_cast<QLineEdit*>(x->parentWidget()) || qobject_cast<QAbstractSpinBox*>(x->parentWidget()) || x->objectName() == QStringLiteral("qt_scrollarea_hcontainer")
                    || x->objectName() == QStringLiteral("qt_scrollarea_vcontainer"))
                    continue;   // служебные части полей и прокрутки
                zones.append(zone(x));
                if (qEnvironmentVariableIsSet("SM_TAB_DUMP") && s == qEnvironmentVariableIntValue("SM_TAB_DUMP"))
                    fprintf(stderr, "sec%d zone%d %s '%s' name='%s'\n", s, zone(x), x->metaObject()->className(), qPrintable(x->objectName()), qPrintable(x->accessibleName()));
                if (zone(x) == 1 && x->accessibleName().isEmpty() && !qobject_cast<QAbstractButton*>(x) && !qobject_cast<QAbstractScrollArea*>(x))
                {
                    ++unnamed;
                    fprintf(stderr, "без имени: раздел %d, %s\n", s, x->metaObject()->className());
                }
            }
            bool monotonic = !zones.isEmpty();
            for (int i = 1; i < zones.size(); ++i)
                monotonic = monotonic && zones[i] >= zones[i - 1];
            if (!monotonic)
                for (int i = 1; i < zones.size(); ++i)
                    if (zones[i] < zones[i - 1])
                        fprintf(stderr, "Tab: раздел %d, место %d из %d: %d после %d\n", s, i, int(zones.size()), zones[i], zones[i - 1]);
            check(monotonic, "Tab: порядок «разделы → страница → нижние кнопки» нарушен");
            check(zones.contains(0) && zones.contains(2), "Tab: доступны и разделы, и нижние кнопки");
        }
        w.reloadFromDisk();   // так окно узнаёт о каждом переносе виджета в меню
        QCoreApplication::processEvents();
        app.removeEventFilter(&stray);
        for (const QString& s : std::as_const(stray.seen))
            fprintf(stderr, "лишнее окно: %s\n", qPrintable(s));
        check(stray.seen.isEmpty(), "настройки: при перечитывании не мелькают отдельные окошки");
        check(unnamed == 0, "доступность: у контролов страниц (кроме кнопок с текстом) есть accessibleName");
    }

    // После сброса новая правка убирает «Отменить сброс»: иначе откат стёр бы и её
    {
        writeRaw("{}");
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.applyReset([](Settings& s, const Settings& d) { s.width = d.width; });
        check(!w.m_undoBtn->isHidden() && w.m_before != nullptr, "сброс: есть «Отменить сброс»");
        Settings::get().width += 10;
        w.m_ctx->changed();
        check(w.m_undoBtn->isHidden() && w.m_before == nullptr, "сброс: после новой правки «Отменить сброс» убрана");

        // Отмена сброса раздела видна только в этом разделе, отмена сброса всего — везде
        w.showSection(1, false);
        w.applyReset([](Settings& s, const Settings& d) { s.width = d.width; });
        check(!w.m_undoBtn->isHidden(), "сброс всего: отмена видна");
        w.showSection(0, false);
        check(!w.m_undoBtn->isHidden(), "сброс всего: отмена видна в любом разделе");
        w.m_undoSection = 0;
        w.showSection(1, false);
        check(w.m_undoBtn->isHidden() && w.m_before != nullptr, "сброс раздела: в чужом разделе отмены не видно");
        w.showSection(0, false);
        check(!w.m_undoBtn->isHidden(), "сброс раздела: вернулись — отмена на месте");
        w.m_search->setText(QStringLiteral("a"));
        check(w.m_undoBtn->isHidden(), "сброс раздела: в поиске отмены не видно");
        w.m_search->clear();
        w.dropUndo();

        // Кнопка у вкладки слева: всё простое в ней — к умолчаниям, соседние вкладки целы, отмена возвращает
        {
            Settings::get().taskbarEnabled = true;
            const Settings usual;
            Settings::get().opacity = 37;
            Settings::get().theme = usual.theme == 1 ? 0 : 1;
            Settings::get().fontPx = 19;
            w.showSection(0, false);
            w.m_ctx->refreshAll();
            QCoreApplication::processEvents();
            SettingsPage* pg = w.sectionPage(0);
            const auto tabOf = [&pg](const char* id) {
                for (int k = 0; k < pg->tabCount(); ++k)
                    for (const SettingRow* r : pg->resettable(k))
                        if (r->matches(QLatin1String(id)))
                            return k;
                return -1;
            };
            const int look = tabOf("appearance.opacity"), theme = tabOf("appearance.theme"), tiles = tabOf("tiles.fontPx");
            check(look >= 0 && theme >= 0 && tiles >= 0 && look != theme && look != tiles, "сброс вкладки: изменённые строки найдены");
            if (look >= 0 && theme >= 0)
            {
                const int wasTheme = Settings::get().theme;
                w.resetTab(0, look);
                check(Settings::get().opacity == w.m_ctx->defaults().opacity, "сброс вкладки: её настройки вернулись");
                check(Settings::get().theme == wasTheme && Settings::get().fontPx == 19, "сброс вкладки: соседние вкладки не тронуты");
                check(pg->resettable(look).isEmpty(), "сброс вкладки: возвращать больше нечего");
                check(w.m_before && !w.m_undoBtn->isHidden(), "сброс вкладки: есть отмена");
                w.undoReset();
                check(Settings::get().opacity == 37 && Settings::get().theme == wasTheme && Settings::get().fontPx == 19, "сброс вкладки: отмена вернула всё");
            }
            w.dropUndo();

            // Состав панели: кнопка у «Наполнения» есть, отмена возвращает свой порядок
            Settings& st = Settings::get();
            QList<TaskbarItem> own = Taskbar::defaults();
            own.move(0, own.size() - 1);
            own = Taskbar::sanitize(own, true);
            st.taskbarItems = own;
            st.taskbarItemsSet = true;
            int bar = 0;
            while (bar < w.m_sections.size() && w.m_sections[bar].id != QLatin1String("taskbar"))
                ++bar;
            w.showSection(bar, false);
            w.m_ctx->refreshAll();
            QCoreApplication::processEvents();
            pg = w.sectionPage(bar);
            const int fill = tabOf("taskbar.items");
            check(fill >= 0, "сброс вкладки: состав панели можно вернуть");
            if (fill >= 0)
            {
                w.resetTab(bar, fill);
                check(!st.taskbarItemsSet && st.taskbarItems == Taskbar::defaults(), "сброс вкладки: состав панели обычный");
                w.undoReset();
                check(st.taskbarItemsSet && st.taskbarItems == own, "сброс вкладки: отмена вернула свой состав панели");
            }
            w.dropUndo();
            st.taskbarItems = Taskbar::defaults();
            st.taskbarItemsSet = false;
        }

        // Личное переживает сброс разделов
        Settings& s = Settings::get();
        SideCustom mine;
        mine.id = QStringLiteral("1");
        mine.name = QStringLiteral("x");
        mine.path = QStringLiteral("https://example.org");
        s.sideCustom = {mine};
        QList<SideEntry> layout = SidebarLayout::defaults();
        for (int i = 0; i < layout.size(); ++i)
            if (layout[i].id == SidebarLayout::customId(mine))
                layout.move(i, 0);
        s.sideLayout = layout;
        s.calendarLink = QStringLiteral("secret");
        s.clockZones = {QStringLiteral("Asia/Dubai")};
        s.taskbarCities = true;
        s.taskbarAppItems.insert(QStringLiteral("a.exe"), 1);
        Settings::editTray([](Settings& st) { st.taskbarTrayHidden = {QStringLiteral("a.exe")}; st.taskbarTrayGone = {QStringLiteral("b.exe")}; }, false);
        const Settings def = w.m_ctx->defaults();
        for (const SectionDef& d : w.m_sections)
            if (d.reset)
                d.reset(s, def);
        check(s.sideCustom.size() == 1 && !s.sideLayout.isEmpty() && s.sideLayout.first().id == SidebarLayout::customId(mine), "сброс: своя кнопка на месте");
        check(s.calendarLink == QStringLiteral("secret") && s.clockZones.size() == 1 && s.taskbarCities && s.taskbarAppItems.size() == 1,
              "сброс: календарь, города и острова программ остаются");
        check(s.taskbarTrayHidden.size() == 1 && s.taskbarTrayGone.size() == 1, "сброс: скрытые значки трея остаются");
    }

    // Поиск с первого запроса не показывает строки, скрытые условием
    {
        writeRaw("{}");
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        const SectionIndex index = appearanceSection().index();
        const QString hidden = index["appearance.lightFromMin"].title, shown = index["appearance.theme"].title;
        const auto found = [&w](const QString& title) {
            w.m_search->setText(title);
            for (QAbstractButton* b : w.m_results->findChildren<QAbstractButton*>())
                if (b->text() == title)
                    return true;
            return false;
        };
        check(!found(hidden), "поиск: скрытая условием строка не попадает в первый же запрос");
        check(found(shown), "поиск: видимая строка находится");
        const QStringList typed = SearchExtras::variants(shown); // [1] — то же слово в чужой раскладке
        w.m_search->setText(typed.value(1));
        bool swapped = false;
        for (QAbstractButton* b : w.m_results->findChildren<QAbstractButton*>())
            swapped = swapped || b->text() == shown;
        check(swapped, "поиск: набранное в другой раскладке находится");
    }

    // Набор («Стандартный», «Прозрачный»…) тему не задаёт — смена темы не делает из него «Свои настройки»
    {
        writeRaw("{}");
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        check(Settings::get().preset == 1, "тема и набор: начинаем со «Стандартного»");
        Settings::get().theme = 1;
        w.m_ctx->changed();
        check(Settings::get().preset == 1, "тема и набор: смена темы набор не сбивает");
        Settings::get().radius += 2;
        w.m_ctx->changed();
        check(Settings::get().preset == 0, "тема и набор: правка вида — «Свои настройки»");

        // Набор «Чистый»: фона и названий нет; следующий набор возвращает и то и другое
        const auto row = [&w](const char* id) {
            for (int i = 0; i < w.sectionCount(); ++i)
                for (SettingRow* r : w.sectionPage(i)->findChildren<SettingRow*>())
                    if (r->id() == QLatin1String(id))
                        return r;
            return static_cast<SettingRow*>(nullptr);
        };
        const auto said = [](SettingRow* r) {
            const auto* l = r ? r->findChild<QLabel*>(QStringLiteral("rowDesc")) : nullptr;
            return l ? l->text() : QString();
        };
        for (int i = 0; i < w.sectionCount(); ++i)
            w.showSection(i, false);
        SettingRow* presetRow = row("appearance.preset");
        auto* cards = presetRow ? qobject_cast<CardPicker*>(presetRow->control()) : nullptr;
        check(cards, "наборы: карточки есть");
        if (cards)
        {
            const QString before = said(presetRow);
            emit cards->activated(3);
            const Settings& s = Settings::get();
            check(s.opacity == 0 && !s.showLabels && s.effect == Settings::Effect::Blur && s.preset == 9, "наборы: «Чистый» — фона нет, размытие, без названий");
            check(said(presetRow) != before && said(presetRow).contains(TXT("Сейчас «Чистый»: фона нет, у плиток только значки.")), "подписи: «Сейчас …» следит за выбором");
            emit cards->activated(1);
            check(s.opacity > 0 && s.showLabels && s.preset == 1, "наборы: «Стандартный» после «Чистого» возвращает фон и названия");
        }
        // «Вернуть как было» и отмена
        Settings::get().taskbarEnabled = true;
        w.m_ctx->changed();
        w.giveBack();
        check(Settings::get().startMenuKind == 1 && !Settings::get().taskbarEnabled, "«Вернуть как было»: меню и панель Windows");
        w.undoReset();
        check(Settings::get().startMenuKind == 0 && Settings::get().taskbarEnabled, "«Вернуть как было»: отмена возвращает StartMenu и панель");
    }

    // Общий выбор подписей заменяет свои у групп и плиток, но их можно вернуть (items.json — во временной папке)
    {
        writeRaw("{}");
        Settings::get().load();
        Config& cfg = Config::instance();
        cfg.setFileOverride(tmp.filePath(QStringLiteral("items.json")));
        cfg.load();
        Group g;
        g.labels = 1;
        Tile a, b;
        a.item = {QStringLiteral("A"), QStringLiteral("c:/a.exe"), {}, {}};
        a.label = 1;
        b.item = {QStringLiteral("B"), QStringLiteral("c:/b.exe"), {}, {}};
        g.tabs.first().tiles = {a, b};
        cfg.groups() = {g};
        cfg.save();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.openSetting(QStringLiteral("tiles.showLabels"));
        SettingRow* row = nullptr;
        for (SettingRow* r : w.sectionPage(0)->findChildren<SettingRow*>())
            if (r->id() == QLatin1String("tiles.showLabels"))
                row = r;
        const auto cards = row ? row->control()->findChildren<QAbstractButton*>() : QList<QAbstractButton*>();
        check(cards.size() == 2, "подписи: две карточки");
        if (cards.size() == 2)
        {
            cards[1]->click(); // «Без подписей»
            cfg.load();
            check(!Settings::get().showLabels && cfg.groups().first().labels == -1 && cfg.groups().first().tiles().first().label == -1,
                  "подписи: общий выбор действует на все плитки");
            auto* back = row->findChild<QPushButton*>(QStringLiteral("labelsBack"));
            check(back && !back->parentWidget()->isHidden(), "подписи: заменённые свои можно вернуть");
            cards[0]->click(); // обратно: своих уже нет, запас не теряется
            check(back && !back->parentWidget()->isHidden(), "подписи: обратный щелчок запас не стирает");
            if (back)
                back->click();
            cfg.load();
            check(cfg.groups().first().labels == 1 && cfg.groups().first().tiles().first().label == 1 && cfg.groups().first().tiles().last().label == -1,
                  "подписи: свои настройки групп и плиток возвращены");
            check(back && back->parentWidget()->isHidden(), "подписи: после возврата строка убрана");
            cfg.groups().first().labels = 0; // своё совпадает с будущим общим — всё равно не стирать молча
            cfg.save();
            cards[1]->click();
            check(back && !back->parentWidget()->isHidden(), "подписи: совпавшие свои тоже можно вернуть");
        }
        cfg.setFileOverride(QString());
    }

    // Поиск обычными словами: запросы из отчётов критиков (аудит, круг 1) — первым или среди первых то, что искали
    {
        writeRaw("{}");
        Settings::get().load();
        Lang::load(QStringLiteral("ru"));
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        const auto ids = [&w](const QString& q) {
            w.m_search->setText(q);
            QStringList out;
            for (QAbstractButton* b : w.m_results->findChildren<QAbstractButton*>())
                if (const QString id = b->property("rowId").toString(); !id.isEmpty())
                    out << id;
            return out;
        };
        const auto top = [&](const char16_t* q, const char* id, int places) {
            const QStringList got = ids(QString::fromUtf16(q));
            check(got.mid(0, places).contains(QLatin1String(id)),
                  qPrintable(QStringLiteral("поиск «%1»: ждали %2, первыми %3").arg(QString::fromUtf16(q), QLatin1String(id), got.mid(0, 4).join(QLatin1Char(' ')))));
        };
        top(u"горячая клавиша", "keys.startMenuKind", 1);
        top(u"сменить клавишу", "keys.startMenuKind", 1);
        top(u"другой компьютер", "data.exportAll", 2);
        top(u"другой пк", "data.exportAll", 2);
        top(u"перенести на другой компьютер", "data.exportAll", 2);
        top(u"отключить анимацию", "appearance.noMotion", 1);
        top(u"убрать анимацию", "appearance.noMotion", 1);
        top(u"увеличение значка", "motion.tileZoom", 2);
        top(u"анимации", "appearance.noMotion", 6);
        top(u"уведомление", "taskbar.notify", 3);
        top(u"уведомления", "taskbar.notify", 3);
        top(u"нижняя панель", "taskbar.enabled", 1);
        top(u"выключить панель", "taskbar.enabled", 1);
        top(u"отключить панель", "taskbar.enabled", 1);
        top(u"удалить панель", "taskbar.enabled", 1);
        top(u"выключить панель задач", "taskbar.enabled", 1);
        top(u"другой город", "widgets.clockZones", 3);
        top(u"часы другого города", "widgets.clockZones", 2);
        top(u"english", "about.language", 1);
        top(u"английский", "about.language", 1);
        top(u"язык", "about.language", 1);
        top(u"убрать виджет", "widgets.clock", 16);
        {
            // Включённый виджет — первым, и в строке сказано, как убрать
            Settings::get().editWidget(QStringLiteral("weather")).mode = 2;
            top(u"убрать виджет", "widgets.weather", 12);
            bool said = false;
            for (QAbstractButton* b : w.m_results->findChildren<QAbstractButton*>())
                if (b->property("rowId").toString() == QLatin1String("widgets.weather"))
                    said = b->accessibleDescription().contains(QStringLiteral("правый щелчок по виджету"));
            check(said, "поиск «убрать виджет»: в строке виджета сказано, как его убрать");
            Settings::get().editWidget(QStringLiteral("weather")).mode = 0;
        }
        top(u"убрать прозрачность", "appearance.opacity", 6);
        top(u"размер плиток", "tiles.cell", 3);
        top(u"сбросить всё", "data.resetAll", 1);
        top(u"скорость интернета", "taskbar.kind.netspeed", 1);
        top(u"активное окно", "taskbar.kind.context", 1);
        top(u"обзор задач", "taskbar.kind.taskview", 1);
        top(u"рабочие столы", "taskbar.kind.desktops", 1);
        top(u"текст с экрана", "taskbar.kind.screentext", 1);
        top(u"язык ввода", "taskbar.kind.lang", 1);
        // Каждый элемент панели находится по своему названию, а щелчок доводит до его переключателя
        for (const Taskbar::Kind& k : Taskbar::kinds())
        {
            const QString id = QStringLiteral("taskbar.kind.") + k.id;
            check(ids(k.title).mid(0, 6).contains(id), qPrintable(QStringLiteral("поиск: нет элемента панели ") + k.id));
        }
        for (const char* k : {"netspeed", "clock"}) // выключенный (список раскрывается) и включённый
        {
            w.openSetting(QStringLiteral("taskbar.kind.") + QLatin1String(k));
            QCoreApplication::processEvents();
            QElapsedTimer wait;
            wait.start();
            const auto flashed = [&w, k] {
                for (QWidget* f : w.m_stack->currentWidget()->findChildren<QWidget*>(QStringLiteral("elementFlash")))
                    for (Toggle* t : f->parentWidget()->findChildren<Toggle*>(Qt::FindDirectChildrenOnly))
                        if (t->accessibleName().contains(Taskbar::kind(QLatin1String(k))->title))
                            return true;
                return false;
            };
            while (wait.elapsed() < 1000 && !flashed())
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            check(flashed(), qPrintable(QStringLiteral("поиск: щелчок не показал элемент панели ") + QLatin1String(k)));
        }
        for (const char16_t* q : {u"включить звук", u"светлая тема", u"громкость колесом", u"gfytkm", u"уведомленя"})
            check(!ids(QString::fromUtf16(q)).isEmpty(), qPrintable(QStringLiteral("поиск «%1»: пусто").arg(QString::fromUtf16(q))));
        check(ids(QStringLiteral("qzxqzx")).isEmpty(), "поиск: чепуха ничего не находит");
        // На другом языке прежние слова находятся, и свои синонимы тоже
        Lang::load(QStringLiteral("en"));
        SettingsWindow en;
        en.setAttribute(Qt::WA_DontShowOnScreen);
        for (const char* q : {"language", "turn off taskbar", "hotkey", "animation", "notification", "another computer"})
        {
            en.m_search->setText(QLatin1String(q));
            bool any = false;
            for (QAbstractButton* b : en.m_results->findChildren<QAbstractButton*>())
                any = any || !b->property("rowId").toString().isEmpty();
            check(any, qPrintable(QStringLiteral("поиск по-английски «%1»: пусто").arg(QLatin1String(q))));
        }
    }

    // Отбор «Изменённые»: в чистом профиле пусто, после правки — ровно тронутое
    {
        writeRaw("{}");
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        const auto changed = [&w] {
            w.m_search->clear();
            w.m_changedBtn->click();
            QStringList out;
            for (QAbstractButton* b : w.m_results->findChildren<QAbstractButton*>())
                if (const QString id = b->property("rowId").toString(); !id.isEmpty())
                    out << id;
            return out;
        };
        const QStringList clean = changed();
        check(clean.isEmpty(), qPrintable(QStringLiteral("изменённые: в чистом профиле есть ") + clean.join(QLatin1Char(' '))));
        check(w.m_stack->currentWidget() == w.m_results, "изменённые: кнопка открывает список");
        w.m_changedBtn->click();
        check(w.m_search->text().isEmpty() && w.m_stack->currentWidget() != w.m_results, "изменённые: второе нажатие возвращает в раздел");
        Settings::get().theme = 1;
        Settings::get().closeOnLaunch = !Settings::get().closeOnLaunch;
        Settings::get().editWidget(QStringLiteral("weather")).mode = 2;
        w.m_ctx->changed();
        const QStringList now = changed();
        check(now.contains(QStringLiteral("appearance.theme")) && now.contains(QStringLiteral("window.closeOnLaunch")) && now.contains(QStringLiteral("widgets.weather"))
                  && !now.contains(QStringLiteral("widgets.weather.menu")) && now.size() == 3,
              qPrintable(QStringLiteral("изменённые: список ") + now.join(QLatin1Char(' '))));
        for (const QString& q : {QStringLiteral("changed"), QStringLiteral("changed settings"), QStringLiteral("restore setting")})
        {
            w.m_search->setText(q);
            check(w.m_results->findChildren<QAbstractButton*>().size() >= 3, qPrintable(QStringLiteral("изменённые по слову ") + q));
        }
    }

    // Esc и Ctrl+W: сначала поиск, потом поле, потом окно; ссылка без Enter не пропадает молча
    {
        writeRaw(R"({"noMotion":true,"taskbarEnabled":true})");
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        // Настоящее закрытие здесь не нужно (спрятанное «за экраном» окно роняет самопроверку): просьбы только считаем
        struct Asked : QObject
        {
            int count = 0;
            bool eventFilter(QObject*, QEvent* e) override
            {
                if (e->type() != QEvent::Close)
                    return false;
                ++count;
                e->ignore();
                return true;
            }
        } asked;
        w.installEventFilter(&asked);
        const auto esc = [&w] {
            QKeyEvent k(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QApplication::sendEvent(w.focusWidget() ? w.focusWidget() : &w, &k);
            QCoreApplication::processEvents();
        };
        w.m_search->setFocus();
        w.m_search->setText(QStringLiteral("zzz"));
        esc();
        check(asked.count == 0 && w.m_search->text().isEmpty(), "Esc: сначала очищает поиск");
        w.openSetting(QStringLiteral("taskbar.meeting"));
        auto* link = w.findChild<QLineEdit*>(QStringLiteral("calendarLink"));
        check(link != nullptr, "Esc: есть поле ссылки на календарь");
        if (link)
        {
            link->setFocus();
            link->setText(QStringLiteral("https://example.test/a.ics"));
            check(w.focusWidget() == link, "Esc: поле ссылки берёт фокус");
            esc();
            check(asked.count == 0 && w.focusWidget() != link, "Esc: в поле — только выйти из него");
            esc();
            check(asked.count == 1, "Esc: вне поля — закрыть окно");
            QCloseEvent first;
            w.closeEvent(&first);
            check(!first.isAccepted(), "закрытие: о неподключённой ссылке сначала предупреждает");
            QCloseEvent second;
            w.closeEvent(&second);
            check(second.isAccepted(), "закрытие: во второй раз окно закрывается");
        }
    }

    // Поиск с клавиатуры: ↑↓ выбирают строку, Enter ставит фокус на её элемент
    {
        writeRaw(R"({"noMotion":true})");
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        w.m_search->setFocus();
        w.m_search->setText(QStringLiteral("animation"));
        QCoreApplication::processEvents();
        const auto key = [&w](int code) {
            QKeyEvent k(QEvent::KeyPress, code, Qt::NoModifier);
            QApplication::sendEvent(w.m_search, &k);
            QCoreApplication::processEvents();
        };
        const auto picked = [&w] {
            QString id;
            for (QAbstractButton* b : w.resultItems())
                if (b->property("picked").toBool())
                    id += b->property("rowId").toString();
            return id;
        };
        check(w.resultItems().size() >= 2 && picked().isEmpty(), "поиск стрелками: сначала ничего не выбрано");
        key(Qt::Key_Down);
        const QString first = picked();
        key(Qt::Key_Down);
        const QString second = picked();
        check(!first.isEmpty() && !second.isEmpty() && first != second, "поиск стрелками: ↓ ходит по строкам");
        key(Qt::Key_Up);
        check(picked() == first && w.focusWidget() == w.m_search, "поиск стрелками: ↑ назад, набор остаётся в поле");
        key(Qt::Key_Return);
        for (int i = 0; i < 20; ++i)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QWidget* f = w.focusWidget();
        bool inRow = false;
        for (QWidget* x = f; x; x = x->parentWidget())
            if (auto* r = qobject_cast<SettingRow*>(x))
                inRow = r->matches(first);
        check(f && f != w.m_search && inRow, qPrintable(QStringLiteral("поиск стрелками: Enter ставит фокус на строку ") + first));
    }

    // Мастер: картинка меню показывает отмеченные программы, а не пример
    {
        PreviewApps none, one{{Item{QStringLiteral("Zed"), QStringLiteral("demo:zed"), {}, {}}}, {}, false}, pins{{}, {}, true};
        const auto draw = [](const PreviewApps* own) { return WelcomeWindow::renderPreview(1, false, true, 0, 1.0, true, true, own); };
        const QImage sample = draw(nullptr), empty = draw(&none);
        check(empty != sample && draw(&one) != empty && draw(&pins) != empty, "мастер: пример, пустое меню, отмеченное и закреплённое различаются");
    }

    // Порядок строк: мышью и с клавиатуры, Esc возвращает; стрелок-кнопок нет
    {
        writeRaw(R"({"noMotion":true})"); // без анимации бросок срабатывает сразу
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        for (const QString& id : {QStringLiteral("taskbar.items"), QStringLiteral("window.sidebar")})
        {
            w.openSetting(id);
            const auto rows = [&w] {
                QList<DragRow*> out;
                for (QWidget* x : w.m_stack->currentWidget()->findChildren<QWidget*>())
                    if (auto* r = dynamic_cast<DragRow*>(x); r && r->isVisible())
                        out << r;
                std::sort(out.begin(), out.end(), [](DragRow* a, DragRow* b) { return a->y() < b->y(); });
                return out;
            };
            const auto names = [&rows] {
                QStringList out;
                for (DragRow* r : rows())
                    out << r->accessibleName();
                return out;
            };
            const auto mouse = [](QWidget* r, QEvent::Type type, const QPoint& global) {
                const bool move = type == QEvent::MouseMove;
                QMouseEvent e(type, r->mapFromGlobal(global), global, move ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(r, &e);
            };
            const auto pull = [&](int from, int to, bool esc) {
                const QList<DragRow*> all = rows();
                DragRow* r = all[from];
                const QPoint a = r->mapToGlobal(QPoint(8, r->height() / 2)), b = all[to]->mapToGlobal(QPoint(8, all[to]->height() / 2));
                mouse(r, QEvent::MouseButtonPress, a);
                for (int i = 1; i <= 8; ++i)
                    mouse(r, QEvent::MouseMove, a + (b - a) * i / 8);
                if (esc)
                {
                    QKeyEvent k(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                    QApplication::sendEvent(r, &k);
                }
                mouse(r, QEvent::MouseButtonRelease, b);
            };
            const QStringList was = names();
            const auto moved = [&was](int from, int to) { QStringList l = was; l.move(from, to); return l; };
            check(was.size() >= 5, qPrintable(id + QStringLiteral(": строки можно тянуть")));
            if (was.size() < 5)
                continue;
            pull(1, 3, true);
            check(names() == was, qPrintable(id + QStringLiteral(": Esc отменяет перенос")));
            pull(1, 3, false);
            check(names() == moved(1, 3), qPrintable(id + QStringLiteral(": строка перенесена вниз")));
            pull(3, 1, false);
            check(names() == was, qPrintable(id + QStringLiteral(": и обратно")));
            QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
            QApplication::sendEvent(rows()[0], &down);
            check(names() == moved(0, 1), qPrintable(id + QStringLiteral(": клавишей вниз")));
        }
    }

    // Список городов один: виден и правится в обоих местах
    {
        writeRaw("{}");
        Settings::get().load();
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        const auto editor = [&w](const QString& id) {
            w.openSetting(id);
            CityListEditor* e = nullptr;
            for (SettingRow* r : w.m_stack->currentWidget()->findChildren<SettingRow*>())
                if (r->id() == id)
                    for (QObject* o : r->findChildren<QObject*>())
                        if (auto* c = dynamic_cast<CityListEditor*>(o))
                            e = c;
            return e;
        };
        CityListEditor *inWidget = editor(QStringLiteral("widgets.clockZones")), *onPanel = editor(QStringLiteral("taskbar.zones"));
        const auto rows = [](CityListEditor* e) {
            int n = 0;
            for (QLineEdit* f : e->findChildren<QLineEdit*>())
                n += f->toolTip() == TXT("Название можно изменить") && !f->parentWidget()->isHidden();
            return n;
        };
        check(inWidget && onPanel && rows(inWidget) == 3 && rows(onPanel) == 3, "города: один список в двух местах");
        Settings::get().clockZones.removeLast();
        w.m_ctx->changed();
        check(inWidget && onPanel && rows(inWidget) == 2 && rows(onPanel) == 2, "города: убрали в одном месте — пропал и в другом");
        w.openSetting(QStringLiteral("taskbar.clockWeather"));
        check(w.m_stack->currentWidget()->findChild<QPushButton*>(QStringLiteral("weatherCity")), "погода в часах: пока виджет выключен — кнопка к нему");
    }

    // Вопросы: опасное действие по Enter не выполняется, пустое название не принимается
    {
        const auto danger = Ask::make(nullptr, QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("Удалить"), Ask::Kind::Danger);
        const auto normal = Ask::make(nullptr, QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("Удалить"), Ask::Kind::Normal);
        const auto def = [](QDialog& d) {
            for (QPushButton* b : d.findChildren<QPushButton*>())
                if (b->isDefault())
                    return b->text();
            return QString();
        };
        check(def(*danger) == TXT("Отмена") && def(*normal) == QStringLiteral("Удалить"), "вопрос: кнопка по умолчанию");
        const QString empty;
        const auto name = Ask::make(nullptr, QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("ОК"), Ask::Kind::Normal, &empty);
        check(name->findChild<QPushButton*>(QStringLiteral("primary")) && !name->findChild<QPushButton*>(QStringLiteral("primary"))->isEnabled(), "вопрос: пустое название не принимается");
        // Код цвета: с решёткой и без, недописанный не принимается
        const auto pick = Ask::makeColor(nullptr, QStringLiteral("a"), QColor(QStringLiteral("#336699")), false);
        auto* code = pick->findChild<QLineEdit*>(QStringLiteral("colorCode"));
        auto* done = pick->findChild<QPushButton*>(QStringLiteral("primary"));
        check(code->text() == QStringLiteral("#336699") && done->isEnabled(), "цвет: показан не тот код");
        emit code->textEdited(QStringLiteral("#33"));
        check(!done->isEnabled(), "цвет: недописанный код принимается");
        emit code->textEdited(QStringLiteral("ff5a1f"));
        check(done->isEnabled(), "цвет: код без решётки не принимается");
    }

    // Чистый профиль — «Стандартный» набор, а не «Свои настройки»; место выключенного виджета переживает перезапуск
    {
        writeRaw("{}");
        Settings::get().load();
        check(Settings::get().preset == 1, "чистый профиль: выбран стандартный набор");
        WidgetCfg off;
        off.id = QStringLiteral("notes");
        off.last = {{"mode", 3}, {"at", 1}};
        check(WidgetCfg::fromJson(off.id, off.toJson()) == off, "виджет: прежнее место сохраняется в файл");
    }

    check(Health::startupBlocked(QByteArray::fromHex("0300000000")) && !Health::startupBlocked(QByteArray::fromHex("0200000000")) && !Health::startupBlocked({})
              && Health::runTarget(QStringLiteral("\"C:\\a b\\x.exe\" --k")) == QLatin1String("C:\\a b\\x.exe"), "проверка: автозапуск разобран");

    // Испорченный или пустой файл: настройки берутся из запасной копии, и копия при сохранении не затирается
    for (const char* bad : {"{\"width\": 9", ""})
    {
        writeRaw(R"({"width":901})");
        QFile::remove(file + QStringLiteral(".bak"));
        QFile::copy(file, file + QStringLiteral(".bak"));
        writeRaw(bad);
        Settings s;
        s.load();
        check(!s.loadFailed && s.width == 901, "испорченный файл: взяты настройки из копии");
        s.save();
        check(readJsonFile(file + QStringLiteral(".bak"))["width"].toInt() == 901, "испорченный файл: копия цела");
        check(readJsonFile(file)["width"].toInt() == 901, "испорченный файл: после сохранения снова хороший");
        QFile::remove(file + QStringLiteral(".bak"));
        writeRaw(bad);
        s.load();
        check(!s.loadFailed, "испорченный файл без копии: сохранять можно");
    }

    // Островок убрали с панели выбором места и вернули — стоит там же и той же ширины
    {
        writeRaw(R"({"taskbarItemsSet":true,"taskbarItems":[{"id":"start","w":"start"},{"id":"claude","w":"ailimits","span":3,"edge":2,"join":1},{"id":"clock","w":"clock","span":3,"edge":2}]})");
        Settings& s = Settings::get();
        s.load();
        const auto items = s.taskbarItems;
        const QString uid = WidgetCatalog::byMenuId(QStringLiteral("claudelimits"))->uid;
        WidgetCatalog::setPlacement(s, uid, 1);
        check(s.taskbarItems.size() == items.size() - 1, "островок убран");
        s.save();
        s.load();
        WidgetCatalog::setPlacement(s, uid, 2);
        check(s.taskbarItems == items, "островок вернулся на прежнее место");
    }

    // Виджет: выключили и включили — он на прежнем месте, и на панели тоже
    {
        writeRaw(R"({"widgets":{"sysmon":{"mode":3},"mixer":{"mode":1},"notes":{"mode":1}},"widgetStacks":[{"ids":["notes","mixer"],"top":"mixer","mode":1}]})");
        Settings::get().load();
        WidgetCatalog::setPlacement(Settings::get(), WidgetCatalog::byMenuId(QStringLiteral("sysmon"))->uid, 3);
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        for (int s = 0; s < w.sectionCount(); ++s)
            w.showSection(s, false); // разделы строятся при открытии
        const auto items = Settings::get().taskbarItems;
        for (const char* id : {"sysmon", "mixer"})
        {
            const QString key = QString::fromLatin1(id);
            Toggle* t = nullptr;
            for (SettingRow* r : w.findChildren<SettingRow*>())
                if (r->id() == QStringLiteral("widgets.") + key && r->control())
                    t = r->control()->findChild<Toggle*>();
            check(t && t->isChecked(), "виджет: в строке есть включённый переключатель");
            if (!t)
                continue;
            const int mode = Settings::get().widgetCfg(key).mode;
            t->click();
            check(Settings::get().widgetCfg(key).mode == 0, "виджет: переключатель выключает");
            Settings::get().save(); // как после закрытия окна: место должно вернуться из файла
            Settings::get().load();
            t->click();
            check(Settings::get().widgetCfg(key).mode == mode, "виджет: после включения место прежнее");
        }
        check(Settings::get().taskbarItems == items, "виджет: на панели вернулся на то же место");
        const auto& stacks = Settings::get().widgetStacks;
        check(stacks.size() == 1 && stacks[0].ids == QStringList{"notes", "mixer"} && stacks[0].top == QLatin1String("mixer"), "виджет: вернулся в свою стопку");
    }

    // Свои сайты через поля: добавить, заменить то же слово, плохой адрес не проходит
    {
        Settings::get().searchSites.clear();
        SiteEditor ed;
        int edits = 0;
        ed.onEdited = [&] { ++edits; };
        ed.reload();
        const auto put = [&ed](const char* word, const char* url) {
            const auto f = ed.findChildren<QLineEdit*>();
            f[0]->setText(QString::fromUtf8(word));
            f[1]->setText(QString::fromUtf8(url));
            emit f[1]->returnPressed();
        };
        put("гит", "https://github.com/search?q=test");
        put("гит", "https://gitlab.com/search?search=test");
        put("два слова", "https://a.com/?q=test");
        put("пусто", "https://a.com/");
        const QStringList& s = Settings::get().searchSites;
        check(edits == 2 && s.size() == 1 && s[0] == QStringLiteral("гит https://gitlab.com/search?search=%s"), "свои сайты: добавление через поля");
        Settings::get().searchSites.clear();
    }

    // Списки одного размера, значки в эскизах различимы по цвету
    {
        const std::unique_ptr<QComboBox> box(comboBox({QStringLiteral("Studio"), QStringLiteral("Fluent")}));
        check(box->sizeHint() == QSize(176, 32), "списки: размер 176×32");
        bool vivid = true;
        for (int i = 0; i < 8; ++i)
            vivid = vivid && PreviewWidget::stubColor(i).hslSaturation() > 90 && PreviewWidget::stubColor(i) != PreviewWidget::stubColor(i + 1);
        check(vivid, "эскизы: значки-заглушки цветные и разные");
    }

    // Мастер первого запуска: применение выбора
    {
        using namespace Wizard;
        qputenv("STARTMENU_SETTINGS_FILE", file.toUtf8());
        const auto bytes = [&file] {
            QFile f(file);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        QFile::remove(file);
        QFile::remove(file + QStringLiteral(".bak"));
        Settings s;
        s.load();
        Choice was = current(s, false, false);
        check(was.widgets.isEmpty() && !was.taskbar && was.winKey, "мастер: по умолчанию «Только меню», виджеты и панель выключены");
        was.widgets = QStringList{"clock", "player"};   // отмечены на шаге виджетов
        apply(s, was, was, false);
        check(s.widgetCfg("clock").mode == 2 && s.widgetCfg("player").mode == 2 && s.widgetCfg("mixer").mode == 0
                  && !s.clipboardHistory && !s.taskbarEnabled && s.winKey,
              "мастер: первый проход");
        for (const Set set : {MenuOnly, MenuAndPanel})
        {
            Settings n;
            Choice c = was;
            applySet(c, set);
            apply(n, was, c, false);
            int on = 0;
            for (const QString& id : widgetIds())
                on += n.widgetCfg(id).mode != 0;
            check(on == 2 && n.taskbarEnabled == (set == MenuAndPanel) && !n.clipboardHistory, "мастер: карточка меняет только панель, виджеты целы");
        }

        {
            // Картинка мастера: места по правилам меню
            const auto sides = [](const QList<Spot>& l) {
                QString out;
                for (const Spot& p : l)
                    out += p.id + QString::number(p.side) + QLatin1Char(' ');
                return out.trimmed();
            };
            const QStringList two{"clock", "player"};
            check(menuWidth(two, 1400, 1920) == 1300 && menuWidth({}, 1400, 1920) == 1400 && menuWidth(two, 1400, 2560) == 1400
                      && menuWidth(two, 1400, 1366) == 1400, "мастер: меню уступает место виджетам, но не уже 1000");
            check(sides(place(two, QSize(1300, 520), 1920)) == QLatin1String("clock2 player2"), "мастер: часы и плеер справа");
            check(sides(place(two, QSize(1400, 520), 1920)) == QLatin1String("clock0 player0"), "мастер: узкий экран — квадратики");
            check(sides(place({"clock", "notes", "timer", "clipboard"}, QSize(1300, 520), 1920)) == QLatin1String("notes2 clock2 clipboard1 timer0"),
                  "мастер: лишний сворачивается");
            // Рядом с меню все виджеты по умолчанию одной ширины — и на картинке мастера, и на самом деле
            for (const Wizard::Spot& spot : place(widgetIds(), QSize(1000, 900), 2560))
                check(!spot.side || spot.rect.width() == WidgetBase::DefaultWidth, "мастер: у колонки одна ширина");
            for (const WidgetInfo& info : WidgetRegistry::all())
            {
                const std::unique_ptr<WidgetBase> one(info.create(nullptr));
                check(one->defaultSize().width() == WidgetBase::DefaultWidth, qPrintable(QStringLiteral("ширина по умолчанию: ") + info.id));
            }
        }

        // Повторный проход без изменений
        s.theme = 1;
        s.tileFill = 2;
        s.clipboardHistory = true;
        s.editWidget("notes").mode = 4;
        s.editWidget("mic").mode = 1;
        s.startMenuKind = 1;
        s.save();
        const QByteArray before = bytes();
        {
            Settings g;
            g.taskbarEnabled = true;
            g.showLabels = false;
            check(!givenBack(g), "мастер: «Вернуть как было» — есть что возвращать");
            giveBack(g);
            check(givenBack(g) && g.startMenuKind == 1 && !g.taskbarEnabled && !g.showLabels && g.winKey, "мастер: «Вернуть как было» — меню и панель Windows, вид не тронут");
        }
        const Choice again = current(s, true, true);
        check(again.widgets.contains("notes") && again.widgets.contains("clipboard") && again.widgets.contains("clock")
                  && !again.winKey && !again.windowsPins && again.autostart,
              "мастер повторно: показывает текущий выбор");
        apply(s, again, again, true);
        s.save();
        check(!before.isEmpty() && bytes() == before, "мастер повторно: без изменений ничего не меняет");
        Choice c = again;
        c.widgets.removeAll("notes");
        c.widgets << "weather";
        apply(s, again, c, true);
        check(s.widgetCfg("notes").mode == 0 && s.widgetCfg("weather").mode == 2 && s.widgetCfg("mic").mode == 1
                  && s.tileFill == 2 && s.theme == 1 && s.startMenuKind == 1 && s.clipboardHistory,
              "мастер повторно: пишет только изменённое");
        check(!s.taskbarItemsSet, "мастер: нетронутый состав панели не записывается как свой");
        {
            const auto ids = [](const Settings& x) {
                QStringList out;
                for (const TaskbarItem& it : x.taskbarItems)
                    out << it.widgetId;
                return out;
            };
            Settings n;
            const Choice from = current(n, false, false);
            Choice to = from;
            to.panel.removeAll("lang");
            to.panel << "player";
            apply(n, from, to, false);
            check(ids(n) == QStringList{"start", "apps", "player", "tray", "net", "sound", "battery", "clock"} && n.taskbarItemsSet,
                  "мастер: островки добавляются перед треем и убираются");
            const Choice back = current(n, false, true);
            check(back.panel.contains("player") && !back.panel.contains("lang"), "мастер повторно: видит состав панели");
            n.taskbarItems.append({"power", "power", 1});
            to = back;
            to.panel.removeAll("tray");
            to.panel << "timer";
            apply(n, back, to, true);
            check(ids(n) == QStringList{"start", "apps", "player", "net", "sound", "battery", "clock", "power", "timer"},
                  "мастер повторно: чужие элементы и порядок целы");
        }

        {
            Settings h;
            h.setAppHidden("C:/A.exe", "A", true);
            h.setAppHidden("c:/a.exe", "A", true);
            check(h.hiddenApps.size() == 1 && h.appHidden("C:/a.EXE") && !h.appHidden("C:/b.exe"), "скрытые программы: без повторов и регистра");
            h.save();
            Settings r;
            r.load();
            check(r.appHidden("C:/A.exe"), "скрытые программы: переживают запись");
            r.setAppHidden("C:/A.exe", {}, false);
            check(r.hiddenApps.isEmpty(), "скрытые программы: возвращаются");
        }

        // «Избранное» не двоится
        QList<Layout> layouts{Layout{}};
        const Item a{"A", "C:/a.exe", {}, {}}, b2{"B", "C:/b.exe", {}, {}};
        check(addFavorites(layouts, 0, {a}, "Favorites") == 1, "мастер: «Избранное» создаётся");
        check(addFavorites(layouts, 0, {Item{"A", "c:\\A.exe", {}, {}}, b2}, "Избранное") == 1 && layouts[0].groups.size() == 1
                  && layouts[0].groups[0].tiles().size() == 2,
              "мастер: новое дописывается в ту же группу без повторов");
        check(addFavorites(layouts, 0, {Item{"a", "shell:AppsFolder\\A_123!App", {}, {}}}, "Favorites") == 0, "мастер: та же программа с другим адресом не двоится");
        check(addFavorites(layouts, 0, {a, b2}, "Favorites") == 0 && layouts[0].groups.size() == 1, "мастер: повтор ничего не добавляет");
    }

    // Вид и понятность окна: один способ вернуть строку, причина с кнопкой там, где щёлкнули, игры — в «Панели задач»
    {
        writeRaw("{}");
        Settings::get().load();
        const Settings usual = Settings::get();
        Settings::get().taskbarEnabled = false;
        Settings::get().recentProjects = !usual.recentProjects;
        Settings::get().save(); // окно перечитывает файл
        StrayWindows stray;
        app.installEventFilter(&stray);
        SettingsWindow w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1000, 720);
        w.show();
        const auto wait = [] {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 400)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        };
        const auto row = [&w](const char* id) -> SettingRow* {
            for (SettingRow* r : w.findChildren<SettingRow*>())
                if (r->matches(QLatin1String(id)))
                    return r;
            return nullptr;
        };
        const auto gate = [&w]() -> QWidget* {
            for (QWidget* g : w.findChildren<QWidget*>())
                if (g->property("gateNote").toBool() && !g->isHidden())
                    return g;
            return nullptr;
        };
        const auto back = [](SettingRow* r) -> QAbstractButton* {
            for (QAbstractButton* b : r->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly))
                if (!b->isHidden() && b->accessibleName() == TXT("Вернуть значение по умолчанию") + QStringLiteral(": ") + r->title())
                    return b;
            return nullptr;
        };
        w.openSetting(QStringLiteral("taskbar.appVolume"));
        wait();
        SettingRow* volume = row("taskbar.appVolume");
        check(volume && !volume->isEnabled() && gate(), "выключенная панель: у строки из поиска есть причина и кнопка");
        SettingRow* recent = row("window.recentProjects");
        check(recent && recent->isEnabled() && back(recent), "изменённая строка: есть «По умолчанию»");
        if (recent && back(recent))
        {
            back(recent)->click();
            wait();
            check(Settings::get().recentProjects == usual.recentProjects && !back(recent), "«По умолчанию» возвращает значение и пропадает");
        }
        check(row("taskbar.enabled") && !back(row("taskbar.enabled")), "главный выключатель панели: сброса в один щелчок нет");
        check(row("taskbar.gameBar") && row("taskbar.gameItems"), "панель в играх — в «Панели задач»");
        if (gate())
        {
            if (QAbstractButton* on = gate()->findChild<QAbstractButton*>())
                on->click();
            wait();
            check(Settings::get().taskbarEnabled && !gate() && volume && volume->isEnabled(), "«Включить» включает панель и убирает причину");
        }
    }

    qunsetenv("STARTMENU_SETTINGS_FILE");
    if (fails == 0)
        fprintf(stderr, "selftest-settings: OK\n");
    return fails == 0 ? 0 : 1;
}
