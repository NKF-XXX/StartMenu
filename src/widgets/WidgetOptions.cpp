#include "WidgetOptions.h"
#include "WidgetBase.h"
#include "../Cities.h"
#include "../Lang.h"
#include "../Shell.h"

#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <memory>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
const char* const Stay = "menuStays";

// Щелчок, Enter или пробел по галочке срабатывают сразу, меню остаётся: можно отметить несколько подряд
class StayOpen : public QObject
{
public:
    explicit StayOpen(QMenu* menu)
        : QObject(menu)
        , m_menu(menu)
    {
        menu->installEventFilter(this);
        setObjectName(QStringLiteral("stayOpen"));
    }

    bool eventFilter(QObject* o, QEvent* e) override
    {
        QAction* a = nullptr;
        if (e->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton)
            a = m_menu->actionAt(static_cast<QMouseEvent*>(e)->position().toPoint());
        else if (e->type() == QEvent::KeyPress)
            if (const int k = static_cast<QKeyEvent*>(e)->key(); k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Space)
                a = m_menu->activeAction();
        if (!a || !a->property(Stay).toBool())
            return QObject::eventFilter(o, e);
        if (a->isEnabled())
            a->trigger();
        return true;
    }

private:
    QMenu* m_menu;
};

struct Option
{
    QString text;
    std::function<bool(const Settings&)> on;
    std::function<void(Settings&, bool)> set;
    std::function<bool(const Settings&)> locked;   // последнюю галочку не снять
};

template<int Settings::*Field, int (*Norm)(int)>
Option bit(const QString& text, int b)
{
    return {text, [b](const Settings& s) { return (Norm(s.*Field) & b) != 0; }, [b](Settings& s, bool on) { s.*Field = on ? (s.*Field | b) : (s.*Field & ~b); },
            [b](const Settings& s) { return Norm(s.*Field) == b; }};
}

Option flag(const QString& text, bool Settings::*field)
{
    return {text, [field](const Settings& s) { return s.*field; }, [field](Settings& s, bool on) { s.*field = on; }, {}};
}

QList<Option> optionsOf(const QString& id, bool panel)
{
    if (id == QLatin1String("sysmon"))
    {
        constexpr auto part = &bit<&Settings::sysmonMetrics, &Settings::sysmonMask>;
        QList<Option> out{part(TXT("ЦП"), 1), part(TXT("ОЗУ"), 2), part(TXT("Видеокарта"), 4), part(TXT("Видеопамять"), 16), part(TXT("Диск C"), 8)};
        if (!panel)   // на панели строки сети у «Монитора» нет
            out.append(flag(TXT("Сеть"), &Settings::sysmonNet));
        else
            out.append(flag(TXT("График вместо полоски"), &Settings::taskbarGraphs));
        return out;
    }
    if (id == QLatin1String("netspeed"))
        return {flag(TXT("График под числами"), &Settings::taskbarGraphs)};
    if (id == QLatin1String("claudelimits") || id == QLatin1String("ailimits"))
    {
        constexpr auto part = &bit<&Settings::limitsServices, &Settings::limitsMask>;
        return {part(QStringLiteral("Claude"), 1), part(QStringLiteral("ChatGPT"), 2)};
    }
    if (id == QLatin1String("mixer"))
        return {flag(TXT("Показывать и молчащие программы"), &Settings::mixerShowIdle)};
    if (id == QLatin1String("player"))
    {
        QList<Option> out{flag(TXT("Цвет из обложки"), &Settings::mediaColor), flag(TXT("Волна на ползунке"), &Settings::mediaWave)};
        if (panel)
            out.append(flag(TXT("Текст песни над панелью"), &Settings::taskbarLyrics));
        return out;
    }
    if (id == QLatin1String("clipboard"))
        return {flag(TXT("История буфера обмена"), &Settings::clipboardHistory)};
    if (id == QLatin1String("clock"))
    {
        // Снятый город остаётся в этом меню: передумал — вернул на то же место
        const QStringList all = Settings::get().clockZones;
        QList<Option> out;
        for (const QString& z : all)
            out.append({Cities::title(z), [z](const Settings& s) { return s.clockZones.contains(z); },
                        [z, all](Settings& s, bool on) {
                            QStringList next;
                            for (const QString& c : all)
                                if (c == z ? on : s.clockZones.contains(c))
                                    next.append(c);
                            s.clockZones = next;
                        },
                        {}});
        return out;
    }
    return {};
}
}

bool WidgetOptions::change(const std::function<void(Settings&)>& edit)
{
    if (!Settings::editWidgetOpts(edit))
        return false;
#ifdef _WIN32
    if (qEnvironmentVariableIsEmpty("STARTMENU_SETTINGS_FILE"))
        for (const wchar_t* name : {L"Local\\StartMenu.App.MenuReload", L"Local\\StartMenu.App.HostReload", L"Local\\StartMenu.App.TaskbarReload"})
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
            {
                SetEvent(ev);
                CloseHandle(ev);
            }
#endif
    return true;
}

bool WidgetOptions::add(QMenu& menu, const QString& id, bool panel)
{
    const auto opts = std::make_shared<QList<Option>>(optionsOf(id, panel));
    const auto acts = std::make_shared<QList<QAction*>>();
    const auto sync = [opts, acts] {
        const Settings& s = Settings::get();
        for (int i = 0; i < acts->size(); ++i)
        {
            const Option& o = opts->at(i);
            acts->at(i)->setChecked(o.on(s));
            acts->at(i)->setEnabled(!o.locked || !o.locked(s));
        }
    };
    for (int i = 0; i < opts->size(); ++i)
    {
        QAction* a = menu.addAction(QString(opts->at(i).text).replace(QLatin1Char('&'), QStringLiteral("&&")));
        a->setCheckable(true);
        a->setProperty(Stay, true);
        acts->append(a);
        QObject::connect(a, &QAction::triggered, &menu, [opts, sync, i](bool on) {
            change([&](Settings& s) { opts->at(i).set(s, on); });
            sync();
        });
    }
    sync();
    if (!opts->isEmpty() && !menu.findChild<QObject*>(QStringLiteral("stayOpen"), Qt::FindDirectChildrenOnly))
        new StayOpen(&menu);
    if (id == QLatin1String("clock") && !panel)
        QObject::connect(menu.addAction(TXT("Города…")), &QAction::triggered, &menu,
                         [] { WinShell::startSelf({QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("widgets.clockZones")}); });
    return !opts->isEmpty();
}

void WidgetOptions::addTop(QMenu& menu, WidgetBase* w)
{
    if (!w)
        return;
    w->foldMenu(menu);
    if (!menu.isEmpty() && !optionsOf(w->id(), false).isEmpty())
        menu.addSeparator();
    add(menu, w->id());
    if (!menu.isEmpty())
        menu.addSeparator();
}

QStringList WidgetOptions::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QStringLiteral("параметры виджетов: ") + QString::fromUtf8(what);
    };
    QTemporaryDir tmp;
    const QByteArray envBefore = qgetenv("STARTMENU_SETTINGS_FILE");
    const Settings before = Settings::get();
    qputenv("STARTMENU_SETTINGS_FILE", tmp.filePath(QStringLiteral("settings.json")).toUtf8());
    Settings& s = Settings::get();
    s = Settings();
    s.sysmonMetrics = 1;
    s.save();
    {
        QMenu m;
        check(add(m, QStringLiteral("sysmon")) && m.actions().size() == 6, "у «Монитора» пять метров и сеть");
        const auto a = m.actions();
        check(a[0]->isChecked() && !a[0]->isEnabled() && !a[5]->isChecked(), "последний метр не снять");
        a[2]->trigger();
        a[5]->trigger();
        s.load();
        check(s.sysmonMetrics == 5 && s.sysmonNet && a[0]->isEnabled(), "галочки пишутся в настройки сразу");
        a[0]->trigger();
        s.load();
        check(s.sysmonMetrics == 4 && !a[2]->isEnabled(), "сняли первый — запрет перешёл на оставшийся");
        // Щелчок по галочке меню не закрывает
        m.popup(QPoint(-4000, -4000));
        const QPointF at = m.actionGeometry(a[1]).center();
        QMouseEvent up(QEvent::MouseButtonRelease, at, m.mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&m, &up);
        check(m.isVisible() && a[1]->isChecked(), "меню после галочки остаётся открытым");
        m.close();
    }
    {
        QMenu m;
        check(add(m, QStringLiteral("sysmon"), true) && m.actions().size() == 6, "на панели вместо сети — график");
        QMenu none;
        check(!add(none, QStringLiteral("recent")) && none.isEmpty(), "у виджета без параметров лишних пунктов нет");
    }
    {
        const QStringList zones = s.clockZones;
        QMenu m;
        add(m, QStringLiteral("clock"));
        const auto a = m.actions();
        check(a.size() == zones.size() + 1 && zones.size() == 3, "часы: города и «Города…»");
        a[1]->trigger();
        s.load();
        check(s.clockZones == QStringList({zones[0], zones[2]}), "город снят");
        a[1]->trigger();
        s.load();
        check(s.clockZones == zones, "город вернулся на своё место");
    }
    {
        // Старый файл без sysmonNet: сеть шла вместе со всеми четырьмя метрами
        QFile f(tmp.filePath(QStringLiteral("settings.json")));
        for (const auto& [json, net] : {std::pair("{\"widgetsUnifiedV1\":true,\"sysmonMetrics\":15}", true), std::pair("{\"widgetsUnifiedV1\":true,\"sysmonMetrics\":3}", false),
                                        std::pair("{\"widgetsUnifiedV1\":true,\"sysmonMetrics\":15,\"sysmonNet\":false}", false)})
        {
            if (f.open(QIODevice::WriteOnly))
                f.write(json);
            f.close();
            s = Settings();
            s.load();
            check(s.sysmonNet == net, "сеть из старых настроек");
        }
    }
    if (envBefore.isEmpty())
        qunsetenv("STARTMENU_SETTINGS_FILE");
    else
        qputenv("STARTMENU_SETTINGS_FILE", envBefore);
    Settings::get() = before;
    return bad;
}
