// «Всё ли работает»: живые проверки меню, автозапуска, панели и файлов. Ничего не меняет, пока не нажали кнопку.
#include "HealthRows.h"
#include "Components.h"
#include "SettingsContext.h"
#include "../AdminHook.h"
#include "../Backups.h"
#include "../FileSearch.h"
#include "../Lang.h"
#include "../SettingsWindow.h"
#include "../Theme.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QUrl>

#include <qt_windows.h>

namespace
{
    const QString kRun = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
    const QString kApproved = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run");

    // Объект другого нашего процесса; «нет доступа» — тоже есть (помощник работает с правами администратора)
    bool alive(const wchar_t* mutex)
    {
        if (HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, mutex))
        {
            CloseHandle(m);
            return true;
        }
        return GetLastError() == ERROR_ACCESS_DENIED;
    }

    void startMenu() { QProcess::startDetached(QCoreApplication::applicationFilePath(), {}); }

    // Состояние читается по форме, а не по цвету: галочка в круге, прочерк в пустом круге, «!» на залитом (сигнал)
    class StateMark : public QWidget
    {
    public:
        StateMark() { setFixedSize(20, 20); }
        void set(Health::State state)
        {
            m_state = state;
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            const SetUi::Palette& p = SetUi::pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
            const QColor signal = SetUi::ensureContrast(Theme::Signal.color(), p.card, 3.0);
            const bool bad = m_state == Health::State::Bad, good = m_state == Health::State::Good;
            g.setPen(bad ? QPen(Qt::NoPen) : QPen(good ? p.text : p.subText, 1.5));
            g.setBrush(bad ? QBrush(signal) : QBrush(Qt::NoBrush));
            g.drawEllipse(r);
            g.setPen(QPen(bad ? Theme::onFill(signal) : good ? p.text : p.subText, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF c = r.center();
            if (good)
            {
                const QPointF tick[3] = {c + QPointF(-3.5, 0.2), c + QPointF(-1, 2.7), c + QPointF(3.6, -2.6)};
                g.drawPolyline(tick, 3);
            }
            else if (bad)
            {
                g.drawLine(c + QPointF(0, -3.8), c + QPointF(0, 0.8));
                g.drawPoint(c + QPointF(0, 3.8));
            }
            else
                g.drawLine(c + QPointF(-3.2, 0), c + QPointF(3.2, 0));
        }

    private:
        Health::State m_state = Health::State::Off;
    };
}

namespace Health
{
bool startupBlocked(const QByteArray& approved)
{
    return !approved.isEmpty() && (approved[0] & 1); // 02 — включено, 03 — выключено в Диспетчере задач
}

QString runTarget(const QString& command)
{
    const QString s = command.trimmed();
    return s.startsWith(QLatin1Char('"')) ? s.section(QLatin1Char('"'), 1, 1) : s;
}

SectionIndex index()
{
    return {
        {QStringLiteral("about.health.menu"), TXT("Меню «Пуск»"), QString(), TXT("всё ли работает проверка диагностика сломалось не открывается win пуск")},
        {QStringLiteral("about.health.start"), TXT("Запуск вместе с Windows"), QString(), TXT("автозапуск автозагрузка не запускается после перезагрузки")},
        {QStringLiteral("about.health.panel"), TXT("Панель задач"), QString(), TXT("панель пропала не видно проверка")},
        {QStringLiteral("about.health.admin"), TXT("Win в окнах администратора"), QString(), TXT("администратор помощник проверка")},
        {QStringLiteral("about.health.files"), TXT("Поиск файлов"), QString(), TXT("не находит файлы windows search служба проверка")},
        {QStringLiteral("about.health.save"), TXT("Сохранение настроек"), QString(), TXT("не сохраняются настройки сбрасываются файл проверка")},
        {QStringLiteral("about.health.backup"), TXT("Запасная копия меню"), QString(), TXT("резервная копия бэкап проверка")},
    };
}

Report check(const QString& id)
{
    const Settings& s = Settings::get();
    const bool host = alive(L"Local\\StartMenu.App");
    const QString what = id.section(QLatin1Char('.'), 2);
    if (what == QLatin1String("menu"))
    {
        if (!host)
            return {State::Bad, TXT("Меню не запущено, поэтому Win открывает «Пуск» Windows."), TXT("Запустить"), &startMenu};
        if (s.startMenuKind == 1)
            return {State::Off, TXT("Меню запущено, но выбрано родное меню Windows."), TXT("К настройке"), {}, QStringLiteral("keys.startMenuKind")};
        if (!s.winKey && !s.startButton)
            return {State::Off, TXT("Меню запущено, но ни Win, ни кнопка «Пуск» его не открывают."), TXT("К настройке"), {}, QStringLiteral("keys.startMenuKind")};
        return {State::Good, s.winKey && s.startButton ? TXT("Запущено. Его открывают Win и кнопка «Пуск».")
                             : s.winKey                ? TXT("Запущено. Его открывает клавиша Win.")
                                                       : TXT("Запущено. Его открывает кнопка «Пуск».")};
    }
    if (what == QLatin1String("start"))
    {
        if (AdminHook::launchTaskInstalled())
            return {State::Good, TXT("Запускается сразу при входе, без задержки.")};
        const QString cmd = QSettings(kRun, QSettings::NativeFormat).value(QStringLiteral("StartMenu")).toString();
        if (cmd.isEmpty())
            return {State::Off, TXT("После перезагрузки меню само не появится."), TXT("К настройке"), {}, QStringLiteral("keys.autostart")};
        if (!QFileInfo::exists(runTarget(cmd)))
            return {State::Bad, TXT("В автозапуске записан файл, которого больше нет. Выключите и включите автозапуск."), TXT("К настройке"), {}, QStringLiteral("keys.autostart")};
        if (startupBlocked(QSettings(kApproved, QSettings::NativeFormat).value(QStringLiteral("StartMenu")).toByteArray()))
            return {State::Bad, TXT("Автозапуск выключен в самой Windows. Включите StartMenu в списке."), TXT("Открыть список"),
                    [] { QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:startupapps"))); }};
        return {State::Good, TXT("Меню появится само после входа в Windows.")};
    }
    if (what == QLatin1String("panel"))
    {
        if (!s.taskbarEnabled)
            return {State::Off, TXT("Наша панель выключена, работает панель Windows."), TXT("К настройке"), {}, QStringLiteral("taskbar.enabled")};
        if (!alive(L"Local\\StartMenu.App.Taskbar"))
            return host ? Report{State::Bad, TXT("Панель включена, но не запустилась. Выключите её и включите снова."), TXT("К настройке"), {}, QStringLiteral("taskbar.enabled")}
                        : Report{State::Bad, TXT("Панель включена, но меню не запущено."), TXT("Запустить"), &startMenu};
        return {State::Good, TXT("Наша панель запущена.")};
    }
    if (what == QLatin1String("admin"))
    {
        if (!AdminHook::taskInstalled())
            return {State::Off, TXT("Пока впереди программа с правами администратора, Win открывает «Пуск» Windows."), TXT("К настройке"), {}, QStringLiteral("keys.adminHook")};
        if (!alive(AdminHook::kHelperMutex))
            return {State::Bad, TXT("Помощник не запущен."), TXT("Запустить"), [] { AdminHook::startIfInstalled(); }};
        return {State::Good, TXT("Помощник запущен.")};
    }
    if (what == QLatin1String("files"))
    {
        if (!s.fileSearch)
            return {State::Off, TXT("Меню ищет программы и параметры, но не файлы."), TXT("К настройке"), {}, QStringLiteral("window.fileSearch")};
        if (!FileSearch::serviceRunning())
            return {State::Bad, TXT("Служба Windows Search остановлена, файлы не найдутся."), TXT("К настройке"), {}, QStringLiteral("window.fileSearch")};
        return {State::Good, TXT("Служба Windows Search работает.")};
    }
    if (what == QLatin1String("save"))
    {
        QFile f(Settings::filePath()); // открываем на запись, но ничего не пишем
        if (s.loadFailed || (f.exists() && !f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)))
            return {State::Bad, TXT("Файл настроек занят или закрыт для записи: правки не сохранятся. Часто мешает антивирус."), TXT("Открыть папку"),
                    [] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(Settings::filePath()).absolutePath())); }};
        return {State::Good, TXT("Настройки читаются и записываются.")};
    }
    const QList<Backups::Entry> copies = Backups::list();
    if (copies.isEmpty())
        return {State::Off, TXT("Копий ещё нет: первая появится, когда вы измените плитки.")};
    return {State::Good, TXT("Последняя копия: %1").arg(Lang::locale().toString(copies.first().time, QLocale::ShortFormat))};
}

void build(SettingsContext& ctx, SettingsPage* page)
{
    SettingGroup* group = page->addGroup();
    const SectionIndex idx = index();
    SettingsContext* c = &ctx;
    for (const SettingInfo& info : idx.list())
    {
        SettingRow* row = group->addRow(info);
        auto* box = new QWidget;
        auto* h = new QHBoxLayout(box);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(12);
        auto* mark = new StateMark;
        auto* word = new QLabel;
        word->setFont(SetUi::font(SetUi::Font::Small));
        QPushButton* act = actionButton(QString());
        auto* state = new QHBoxLayout;
        state->setSpacing(6);
        state->addWidget(mark);
        state->addWidget(word);
        h->addLayout(state);
        h->addWidget(act);
        row->setControl(box);
        const QString id = info.id;
        const auto show = [row, mark, word, act, id] {
            const Report r = check(id);
            const SetUi::Palette& p = SetUi::pal();
            mark->set(r.state);
            word->setText(r.state == State::Good ? TXT("Работает") : r.state == State::Off ? (id == QLatin1String("about.health.backup") ? TXT("Пока нет") : TXT("Выключено")) : TXT("Нужно внимание"));
            word->setStyleSheet(QStringLiteral("color:%1").arg((r.state == State::Bad ? SetUi::ensureContrast(Theme::Signal.color(), p.card, 4.6) : r.state == State::Good ? p.text : p.subText).name()));
            if (row->description() != r.text)
                row->setDescription(r.text);
            act->setVisible(!r.action.isEmpty());
            act->setText(r.action);
            act->setAccessibleName(r.action + QStringLiteral(": ") + row->title());
        };
        show();
        ctx.onRefresh(row, show);
        ctx.onChange(row, show);
        // Пока вкладка на виду — перепроверяем: после «Запустить» строка сама станет «Работает»
        auto* tick = new QTimer(row);
        QObject::connect(tick, &QTimer::timeout, row, [row, show] {
            if (row->isVisible())
                show();
        });
        tick->start(4000);
        QObject::connect(act, &QPushButton::clicked, row, [c, id, show] {
            const Report r = check(id); // состояние могло смениться
            if (r.run)
                r.run();
            else if (auto* w = qobject_cast<SettingsWindow*>(c->window()); w && !r.link.isEmpty())
                w->openSetting(r.link);
            show();
        });
    }
}
}
