// Раздел «Виджеты»: виджеты рядом с меню (из WidgetRegistry), плеер, монитор системы, буфер обмена.
#include "../SettingsWindow.h"
#include "Sections.h"
#include "../AudioControl.h"
#include "../Lang.h"
#include "../WidgetCatalog.h"
#include "../TaskbarModel.h"
#include "../DeskLayer.h"
#include "../widgets/ClaudeLimitsWidget.h"
#include "../widgets/PlayerWidget.h"
#include "../widgets/WidgetRegistry.h"
#include "CityEditor.h"
#include "Previews.h"
#include "SidebarEditor.h"

#include <QJsonArray>
#include <QHBoxLayout>
#include <QLabel>
#include <QComboBox>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace
{
    QString title() { return TXT("Виджеты"); }

    // Виджет «Плеер» включён: цвет, волна и подсветка работают и в нём (обложка-фон и режим панели — только у панели над меню)
    bool playerWidgetOn(const Settings& s) { return s.widgetCfg(QStringLiteral("player")).mode != 0; }
    // Виджет стоит рядом с меню — плеер меню в это время не показывается (StartWindow::relayout; «среди плиток» не в счёт)
    bool playerWidgetReplaces(const Settings& s) { const int m = s.widgetCfg(QStringLiteral("player")).mode; return m >= 1 && m <= 3; }

    bool widgetOn(const Settings& s, const QString& id)
    {
        if (const WidgetCatalog::Entry* e = WidgetCatalog::byMenuId(id))
            return WidgetCatalog::placement(s, e->uid) != 0;
        return s.widgetCfg(id).mode != 0;
    }

    // Под названием в списке — что виджет показывает, в одну строку (подробности — подсказкой)
    QString shortText(const QString& id)
    {
        if (id == QLatin1String("mixer")) return TXT("Громкость каждой программы отдельно");
        if (id == QLatin1String("sysmon")) return TXT("Загрузка процессора, памяти, видеокарты и диска");
        if (id == QLatin1String("notes")) return TXT("Быстрые заметки и список дел");
        if (id == QLatin1String("clock")) return TXT("Время, календарь и мировые часы");
        if (id == QLatin1String("claudelimits")) return TXT("Сколько лимитов Claude и ChatGPT израсходовано");
        if (id == QLatin1String("clipboard")) return TXT("Недавно скопированное: щелчок возвращает в буфер");
        if (id == QLatin1String("timer")) return TXT("Помодоро, таймер и секундомер");
        if (id == QLatin1String("recent")) return TXT("Недавние файлы и быстрые папки");
        if (id == QLatin1String("mic")) return TXT("Выключатель и уровень микрофона");
        if (id == QLatin1String("player")) return TXT("Обложка и кнопки того, что играет");
        if (id == QLatin1String("shelf")) return TXT("Файлы и папки под рукой: бросьте их сюда");
        if (id == QLatin1String("weather")) return TXT("Погода и прогноз на 5 дней");
        if (id == QLatin1String("today")) return TXT("Сколько времени вы сегодня за компьютером");
        if (id == QLatin1String("energy")) return TXT("Сколько электричества берут процессор и видеокарта");
        if (id == QLatin1String("countdown")) return TXT("Сколько дней осталось до важной даты");
        if (id == QLatin1String("islands")) return TXT("Ваши островки со сценариями карточками в меню");
        return {};
    }

    QString modeId(const WidgetInfo& w) { return QStringLiteral("widgets.") + w.id; }
    QString placeId(const WidgetInfo& w) { return QStringLiteral("widgets.") + w.id + QStringLiteral(".place"); }
    // Единый виджет (меню + панель): «Где показывать» и положение в меню — отдельные строки
    QString menuModeId(const WidgetInfo& w) { return QStringLiteral("widgets.") + w.id + QStringLiteral(".menu"); }
    QString deskId(const WidgetInfo& w) { return QStringLiteral("widgets.") + w.id + QStringLiteral(".desk"); }
    // Копия на рабочем столе: 0 — нет, 1 — строка, 2 — карточка. Место новой выберет меню (DeskLayer), у лежащей оно не меняется
    IntField deskField(const QString& id)
    {
        return {[id](const Settings& s) {
                    for (const DeskItem& i : s.desktopWidgets)
                        if (i.id == id)
                            return i.row ? 1 : 2;
                    return 0;
                },
                [id](Settings& s, int v) {
                    if (v == 0)
                    {
                        s.desktopWidgets.removeIf([&](const DeskItem& i) { return i.id == id; });
                        return;
                    }
                    for (DeskItem& i : s.desktopWidgets)
                        if (i.id == id)
                        {
                            i.row = v == 1;
                            return;
                        }
                    DeskItem item;
                    item.id = id;
                    item.row = v == 1;
                    item.placed = false;
                    s.desktopWidgets.append(item);
                }};
    }
    bool isUnified(const WidgetInfo& w) { return WidgetCatalog::byMenuId(w.id) != nullptr; }

    // Биты «Где показывать» в порядке карточек: 0 — выключен, 1 — в меню, 2 — на панели, 3 — оба места (совпадают с WidgetCatalog::Place)
    IntField placementField(const QString& uid)
    {
        return {[uid](const Settings& s) { return WidgetCatalog::placement(s, uid); },
                [uid](Settings& s, int v) { WidgetCatalog::setPlacement(s, uid, v); }};
    }
    // Выключенный переключателем виджет помнит в файле, где стоял (WidgetCfg::last): сбоку, на панели, в стопке
    void switchWidget(Settings& s, const QString& id, bool on)
    {
        const WidgetCatalog::Entry* e = WidgetCatalog::byMenuId(id);
        if (widgetOn(s, id) == on)
            return;
        if (!on)
        {
            QJsonObject last{{"mode", s.widgetCfg(id).mode}};
            QJsonArray panel;
            for (int i = 0; e && i < s.taskbarItems.size(); ++i)
                if (s.taskbarItems[i].widgetId == e->taskbarKind)
                {
                    QJsonObject o = s.taskbarItems[i].toJson();
                    o["at"] = i;
                    panel.append(o);
                }
            if (!panel.isEmpty())
                last["panel"] = panel;
            if (const WidgetStack* st = s.widgetStack(id))
            {
                last["stack"] = QJsonArray::fromStringList(st->ids);
                last["at"] = int(st->ids.indexOf(id));
                last["top"] = st->top == id;
            }
            s.leaveWidgetStack(id);
            if (e)
                WidgetCatalog::setPlacement(s, e->uid, 0);
            WidgetCfg& c = s.editWidget(id);
            c.mode = 0;
            c.last = last;
            return;
        }
        const QJsonObject last = s.widgetCfg(id).last;
        const QJsonArray panel = last["panel"].toArray();
        const int mode = std::clamp(last["mode"].toInt(0), 0, 4);
        {
            WidgetCfg& c = s.editWidget(id);
            c.last = {};
            c.mode = mode || !panel.isEmpty() ? mode : WidgetCatalog::DefaultMenuMode;
        }
        for (const QJsonValue& v : panel)
        {
            TaskbarItem item = TaskbarItem::fromJson(v.toObject());
            if (!e || item.widgetId != e->taskbarKind)
                continue;
            if (std::any_of(s.taskbarItems.cbegin(), s.taskbarItems.cend(), [&item](const TaskbarItem& t) { return t.instanceId == item.instanceId; }))
                item.instanceId = Taskbar::newInstanceId(s.taskbarItems, item.widgetId);
            s.taskbarItems.insert(std::clamp<qsizetype>(v.toObject()["at"].toInt(), 0, s.taskbarItems.size()), item);
        }
        if (!panel.isEmpty())
        {
            s.taskbarItems = Taskbar::sanitize(s.taskbarItems, true);
            s.taskbarItemsSet = true;
        }
        // Стопка: сосед по ней всё ещё стоит с той же стороны — вернуться к нему
        if (mode < 1 || mode > 3)
            return;
        for (const QJsonValue& v : last["stack"].toArray())
        {
            const QString host = v.toString();
            if (host == id || s.widgetCfg(host).mode != mode)
                continue;
            WidgetCfg c = s.widgetCfg(host);
            c.id = id;
            s.editWidget(id) = c;
            int at = -1;
            for (int i = 0; i < s.widgetStacks.size(); ++i)
                if (s.widgetStacks[i].ids.contains(host))
                    at = i;
            if (at < 0)
            {
                at = int(s.widgetStacks.size());
                s.widgetStacks.append(WidgetStack{{host}, host, mode});
            }
            WidgetStack& st = s.widgetStacks[at];
            st.ids.insert(std::clamp<qsizetype>(last["at"].toInt(), 0, st.ids.size()), id);
            if (last["top"].toBool())
                st.top = id;
            return;
        }
    }

    // Справа в строке виджета: переключатель, правее — где он: в меню, на панели или и там и там.
    // Колонка отвечает только на этот вопрос; сторона меню — строкой «Где рядом с меню» внутри. Виджет, которого нет
    // для панели, вместо списка подписан «В меню». Выключенный помнит место, но менять его нельзя
    void bindWidgetHead(SettingsContext& ctx, SettingRow* row, const QString& id, const IntField& place, bool panel)
    {
        SettingsContext* c = &ctx;
        auto* on = new Toggle;
        QComboBox* where = comboBox({TXT("В меню"), TXT("На панели"), TXT("Меню и панель")});
        on->setAccessibleName(row->title());
        where->setAccessibleName(row->title() + QStringLiteral(": ") + TXT("Где показывать"));
        where->setToolTip(TXT("Где показывать"));
        QWidget* column = where;
        if (!panel)
        {
            auto* only = new QLabel(TXT("В меню"));
            only->setObjectName(QStringLiteral("sub"));
            only->setFont(SetUi::font(SetUi::Font::Body));
            only->setFixedWidth(where->sizeHint().width());
            only->setContentsMargins(SetUi::S12, 0, 0, 0); // по одной линии с текстом в списках
            delete where;
            where = nullptr;
            column = only;
        }
        row->setControl(hbox({on, column}, SetUi::S16), SettingRow::Place::Right);
        // Виджет стоит на панели, а панель выключена — не только сказать, но и довести
        QPushButton* enable = actionButton(TXT("К настройке"));
        enable->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed); // кнопка по тексту, а не во всю строку
        row->addBelow(enable);
        enable->setVisible(false);
        QObject::connect(enable, &QPushButton::clicked, enable, [c] {
            if (auto* win = qobject_cast<SettingsWindow*>(c->window()))
                win->openSetting(QStringLiteral("taskbar.enabled"));
        });
        const auto sync = [on, where, column, id, place, row, enable] {
            const Settings& s = Settings::get();
            const bool hidden = !s.taskbarEnabled && WidgetCatalog::byMenuId(id) && (place.get(s) & 2);
            row->setDescription(hidden ? TXT("Своя панель выключена, виджета на ней не видно. Включите её в разделе «Панель задач».") : shortText(id));
            enable->setVisible(hidden);
            const QSignalBlocker b1(on), b2(where);
            const bool shown = widgetOn(s, id);
            if (shown && !s.widgetCfg(id).last.isEmpty())
                Settings::get().editWidget(id).last = {}; // включили в другом месте — прежнее устарело
            on->setChecked(shown);
            column->setEnabled(shown);
            if (!where)
                return;
            int v = place.get(s);
            if (!shown)
            {
                const QJsonObject last = s.widgetCfg(id).last;
                const int mode = std::clamp(last["mode"].toInt(0), 0, 4);
                v = (mode ? 1 : 0) | (last["panel"].toArray().isEmpty() ? 0 : 2);
                if (v == 0)
                    v = 1;
            }
            where->setCurrentIndex(v - 1);
        };
        sync();
        ctx.onRefresh(column, sync);
        ctx.onChange(column, sync);
        QObject::connect(on, &QAbstractButton::toggled, on, [c, id](bool v) {
            if (c->loading())
                return;
            switchWidget(Settings::get(), id, v);
            c->changed();
        });
        if (where)
            QObject::connect(where, &QComboBox::activated, where, [c, place](int i) {
            if (c->loading() || place.get(Settings::get()) == i + 1)
                return;
            place.set(Settings::get(), i + 1);
            c->changed();
        });
        // Точки «изменено» здесь нет: место видно и так, а щелчок по ней молча убирал островок с панели
    }

    // Положение в меню: 1 слева, 2 справа, 3 свободно, 4 среди плиток -> карточки 0..3 (режим 0 — «выключен» — тут не показывается)
    IntField menuModeField(const QString& menuId)
    {
        return {[menuId](const Settings& s) { const int m = s.widgetCfg(menuId).mode; return m > 0 ? m - 1 : WidgetCatalog::DefaultMenuMode - 1; },
                [menuId](Settings& s, int v) { s.editWidget(menuId).mode = v + 1; }};
    }

    // Один бит общей маски (метры «Монитора», сервисы «Лимитов ИИ») — переключатель; единственный оставшийся не снимается
    Toggle* bindBit(SettingsContext& ctx, SettingRow* row, int Settings::* field, int bit, int all, int (*norm)(int))
    {
        auto* t = new Toggle;
        t->setStateText(false);
        row->setControl(t);
        SettingsContext* c = &ctx;
        auto sync = [t, field, bit, norm] {
            const int m = norm(Settings::get().*field);
            const QSignalBlocker b(t);
            t->setChecked((m & bit) != 0);
            t->setEnabled(m != bit);
        };
        sync();
        ctx.onRefresh(t, sync);
        ctx.onChange(t, sync);
        QObject::connect(t, &QAbstractButton::toggled, t, [c, field, bit, all, norm, sync](bool on) {
            if (c->loading())
                return;
            const int m = norm(Settings::get().*field);
            const int n = on ? (m | bit) : (m & ~bit);
            if ((n & all) == 0)
            {
                sync();
                return;
            }
            Settings::get().*field = n;
            c->changed();
        });
        ctx.trackModified(
            row, [field, bit, norm](const Settings& s, const Settings& d) { return ((norm(s.*field) ^ norm(d.*field)) & bit) != 0; },
            [field, bit, norm](Settings& s, const Settings& d) {
                const int n = (norm(s.*field) & ~bit) | (norm(d.*field) & bit);
                s.*field = n ? n : norm(d.*field);
            });
        return t;
    }

    // Редактор «Микшер: какие приложения показывать»: «Системные звуки» (всегда включены) и известные приложения с галками.
    // Снятая галка — приложение в Settings::mixerHidden.
    class MixerAppsEditor : public QWidget
    {
    public:
        std::function<void()> onEdited;

        // «Скрыто: N из M» — сводка в свёрнутой строке
        QString summary() const { return TXT("Скрыто: %1 из %2").arg(Settings::get().mixerHidden.size()).arg(m_total); }

        MixerAppsEditor()
        {
            auto* root = new QVBoxLayout(this);
            root->setContentsMargins(0, 0, 0, 0);
            root->setSpacing(6);
            m_list = new QVBoxLayout;
            m_list->setContentsMargins(0, 0, 0, 0);
            m_list->setSpacing(2);
            root->addLayout(m_list);

            auto* bar = new QHBoxLayout;
            m_showAll = actionButton(TXT("Показать все"));
            bar->addWidget(m_showAll);
            bar->addStretch(1);
            root->addLayout(bar);
            connect(m_showAll, &QPushButton::clicked, this, [this] {
                Settings::get().mixerHidden.clear();
                reload();
                if (onEdited)
                    onEdited();
            });
            reload();
        }

        // Известные (запомненные) + играющие сейчас + скрытые, которых нет в известных
        void reload()
        {
            struct Entry { QString key, name, exe; };
            QList<Entry> list;
            auto upsert = [&list](const QString& key, const QString& name, const QString& exe) {
                if (key.isEmpty() || key == Audio::systemSoundsKey())
                    return;
                for (Entry& e : list)
                    if (e.key == key)
                    {
                        if (!name.isEmpty())
                            e.name = name;
                        return;
                    }
                list.append({key, name.isEmpty() ? exe : name, exe});
            };
            const Settings& s = Settings::get();
            for (const QString& e : s.mixerKnown)
                upsert(Settings::mixerEntryKey(e), Settings::mixerEntryName(e), Settings::mixerEntryKey(e));
            for (const auto& a : Audio::appSessions(true))
                upsert(Audio::appKey(a.exe), a.name, Audio::appKey(a.exe));
            for (const QString& k : s.mixerHidden)
                upsert(k, {}, k);
            std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
                return QString::localeAwareCompare(a.name, b.name) < 0;
            });

            while (QLayoutItem* it = m_list->takeAt(0))
            {
                if (QWidget* w = it->widget())
                {
                    w->hide();
                    w->deleteLater();
                }
                delete it;
            }
            m_total = int(list.size());
            m_list->addWidget(makeRow(Audio::systemSoundsKey(), TXT("Системные звуки"), {}, true));
            for (const Entry& e : list)
                m_list->addWidget(makeRow(e.key, e.name, e.exe, false));
            if (list.isEmpty())
            {
                auto* hint = new QLabel(TXT("Программы появятся здесь, когда начнут воспроизводить звук"));
                hint->setObjectName(QStringLiteral("sub"));
                hint->setFont(SetUi::font(SetUi::Font::Small));
                hint->setWordWrap(true);
                m_list->addWidget(hint);
            }
            m_showAll->setEnabled(!s.mixerHidden.isEmpty());
        }

    private:
        QWidget* makeRow(const QString& key, const QString& name, const QString& exe, bool fixed)
        {
            auto* row = new QWidget;
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 2, 0, 2);
            h->setSpacing(8);

            auto* t = new Toggle;
            t->setStateText(false);
            t->setChecked(fixed || !Settings::get().mixerHidden.contains(key));
            t->setToolTip(fixed ? TXT("Системные звуки скрыть нельзя") : TXT("Показывать в микшере"));
            t->setEnabled(!fixed);
            t->setAccessibleName(TXT("Показывать в микшере: %1").arg(name));
            h->addWidget(t);

            auto* label = new QLabel(name);
            label->setFont(SetUi::font(SetUi::Font::Body));
            h->addWidget(label, 1);
            if (!fixed && !exe.isEmpty() && exe.compare(name, Qt::CaseInsensitive) != 0)
            {
                auto* sub = new QLabel(exe);
                sub->setObjectName(QStringLiteral("sub"));
                sub->setFont(SetUi::font(SetUi::Font::Small));
                h->addWidget(sub);
            }
            if (!fixed)
                connect(t, &QAbstractButton::toggled, this, [this, key](bool on) {
                    QStringList& hidden = Settings::get().mixerHidden;
                    if (on)
                        hidden.removeAll(key);
                    else if (!hidden.contains(key))
                        hidden.append(key);
                    m_showAll->setEnabled(!hidden.isEmpty());
                    if (onEdited)
                        onEdited();
                });
            return row;
        }

        QVBoxLayout* m_list = nullptr;
        QPushButton* m_showAll = nullptr;
        int m_total = 0;
    };

    SectionIndex index()
    {
        // Строки каждого виджета из реестра: сам виджет, сторона меню и «сбросить положение и размер»
        QList<SettingInfo> list;
        for (const WidgetInfo& w : WidgetRegistry::all())
        {
            list.append({modeId(w), w.title(), w.description(), w.keywords()});
            list.append({menuModeId(w), TXT("Где рядом с меню"),
                             TXT("Слева или справа от меню, в любом месте экрана или среди плиток. Виджет можно перетащить мышью, в том числе от края."),
                             TXT("положение слева справа свободно плитки меню место") + QLatin1Char(' ') + w.title(), w.title()});
            if (DeskLayer::allowed(w.id))
                list.append({deskId(w), TXT("На рабочем столе"),
                             TXT("Копия виджета лежит на столе под окнами. Строка — узкая, как островок панели; карточка — целый виджет."),
                             TXT("рабочий стол обои строка карточка копия") + QLatin1Char(' ') + w.title(), w.title()});
            list.append({placeId(w), TXT("Положение и размер"),
                         TXT("Вернуть виджет на место справа от меню и к исходному размеру. "
                             "Размер меняется, если потянуть виджет за правый нижний угол."),
                         TXT("положение размер сбросить вернуть угол") + QLatin1Char(' ') + w.title(), w.title()});
        }
        const QList<SettingInfo> rest{
            {QStringLiteral("widgets.deskFixed"), TXT("Не двигать виджеты на столе"),
             TXT("Все лежащие на столе виджеты нельзя случайно сдвинуть или растянуть мышью."),
             TXT("рабочий стол закрепить замок двигать")},
            {QStringLiteral("widgets.deskClear"), TXT("Убрать все со стола"),
             TXT("Убирает только копии с рабочего стола. В меню и на панели ничего не меняется."),
             TXT("рабочий стол очистить убрать виджеты")},
            {QStringLiteral("widgets.clockZones"), TXT("Города"),
             TXT("До шести городов под календарём; сколько видно, зависит от размера виджета. Список общий с панелью задач. Искать можно по-русски и латиницей: Пхукет, Dubai."),
             TXT("часы мировое время город пояс clock timezone")},
            {QStringLiteral("widgets.sysmon.cpu"), TXT("ЦП"), TXT("Показывать загрузку процессора."), TXT("монитор процессор цп cpu"), TXT("Монитор")},
            {QStringLiteral("widgets.sysmon.ram"), TXT("ОЗУ"), TXT("Показывать занятую оперативную память."), TXT("монитор память озу ram"), TXT("Монитор")},
            {QStringLiteral("widgets.sysmon.gpu"), TXT("ГП"), TXT("Показывать загрузку видеокарты."), TXT("монитор видеокарта гп gpu"), TXT("Монитор")},
            {QStringLiteral("widgets.sysmon.vram"), TXT("Видеопамять"), TXT("Показывать занятую видеопамять. От 90% — цветом сигнала."),
             TXT("монитор видеопамять vram вп память видеокарты"), TXT("Монитор")},
            {QStringLiteral("widgets.sysmon.disk"), TXT("Диск C"), TXT("Показывать занятое место на диске C."),
             TXT("монитор диск хранилище storage disk"), TXT("Монитор")},
            {QStringLiteral("widgets.sysmon.net"), TXT("Сеть"), TXT("Показывать скорость приёма и отдачи. Только в меню и на рабочем столе."), TXT("монитор сеть интернет скорость"), TXT("Монитор")},
            {QStringLiteral("widgets.claudelimits.claude"), QStringLiteral("Claude"), TXT("Показывать лимиты подписки Claude."),
             TXT("лимиты ии claude anthropic")},
            {QStringLiteral("widgets.claudelimits.chatgpt"), QStringLiteral("ChatGPT"), TXT("Показывать лимиты подписки ChatGPT (Codex)."),
             TXT("лимиты ии chatgpt codex openai")},
            {QStringLiteral("widgets.fold"), TXT("Куда сворачиваются виджеты"),
             TXT("Нажмите на заголовок виджета — он превратится в маленький квадратик со значком и главным числом. Нажмите на квадратик — виджет вернётся на своё место."),
             TXT("свернуть развернуть сворачивание квадратик значок заголовок строка над меню под меню виджет")},
            {QStringLiteral("widgets.snap"), TXT("Прилипание виджетов"),
             TXT("В режиме «Свободно» края виджета прилипают к краям меню и других виджетов (до 8 px), зазор подтягивается к 10 px, "
                 "размер — к размеру соседей; на время перетаскивания рисуются направляющие. Alt при перетаскивании отключает прилипание."),
             TXT("прилипание привязка направляющие выравнивание край зазор свободно")},
            {QStringLiteral("widgets.mixerShowIdle"), TXT("Показывать и молчащие программы"),
             TXT("Микшер показывает не только программы, которые играют звук прямо сейчас, но и открытые, но молчащие (например, After Effects) — "
                 "чтобы убавить им громкость заранее."),
             TXT("микшер звук громкость громче тише молчащие неактивные приложения тихие")},
            {QStringLiteral("widgets.mixerApps"), TXT("Программы в микшере"),
             TXT("Выключите программу, чтобы убрать её из микшера. То же — правым кликом по программе в самом микшере. "
                 "«Системные звуки» скрыть нельзя."),
             TXT("микшер скрыть приложение список звук громкость громче тише системные звуки nvidia broadcast")},
            {QStringLiteral("widgets.playerLook"), TXT("Цвет, волна и подсветка"),
             TXT("Общие для виджета и плеера в меню, лежат на вкладке «Плеер»."), TXT("музыка медиа spotify трек плеер")},
            {QStringLiteral("widgets.mediaPlayer"), TXT("Плеер в меню"),
             TXT("Показывает, что сейчас играет в Windows (Spotify, браузер и т.д.): мини-строка или большая панель над меню."),
             TXT("музыка медиа spotify трек плеер")},
            {QStringLiteral("widgets.mediaArt"), TXT("Обложка в большом плеере"),
             TXT("Показывать обложку маленькой слева или на весь фон панели."), TXT("обложка картинка альбом фон")},
            {QStringLiteral("widgets.mediaArtOpacity"), TXT("Яркость обложки на фоне"),
             TXT("Насколько ярко видна обложка, когда она занимает весь фон панели."), TXT("обложка яркость прозрачность фон")},
            {QStringLiteral("widgets.mediaWave"), TXT("Волна на ползунке"),
             TXT("Полоса времени «дрожит» волной по громкости звука, пока играет музыка."), TXT("волна ползунок анимация")},
            {QStringLiteral("widgets.mediaGlow"), TXT("Подсветка в плеере"),
             TXT("Нижний край плеера светится цветами обложки в такт звуку."), TXT("подсветка свечение ритм музыка")},
            {QStringLiteral("widgets.mediaGlowLevel"), TXT("Сила подсветки в плеере"),
             TXT("Насколько ярко светится сам плеер, в меню и на панели. То же есть в правом клике по плееру."), TXT("подсветка сила яркость плеер ползунок")},
            {QStringLiteral("widgets.playerSpill"), TXT("Подсветка на меню"),
             TXT("Пока играет музыка, на меню мягко падает свет в цветах обложки: сверху от большого плеера, снизу от плеера на панели. Свет следует за плеером, местом и размером меню."),
             TXT("отсвет свет подсветка плеер музыка меню обложка цвет градиент панель остров")},
            {QStringLiteral("widgets.playerSpillLevel"), TXT("Сила подсветки на меню"),
             TXT("Насколько заметен свет от плееров на меню."), TXT("отсвет сила яркость насыщенность плеер меню")},
            {QStringLiteral("widgets.mediaColor"), TXT("Цвет из обложки"),
             TXT("Плеер в меню, плеер на панели и подсветка на меню берут цвета обложки. Если выключить или у трека нет обложки, они нейтральные."),
             TXT("цвет плеер обложка нейтральный отсвет панель")},
            {QStringLiteral("widgets.clipboardHistory"), TXT("История буфера обмена"),
             TXT("Меню запоминает скопированное и показывает его по кнопке слева (точка — есть новое). "
                 "Пароли из менеджеров паролей не сохраняются; данные только на этом компьютере."),
             TXT("копировать вставить clipboard буфер история")},
            {QStringLiteral("widgets.limitsConsent"), TXT("Разрешить чтение данных входа"),
             TXT("Виджет «Лимиты ИИ» (в меню и на панели) читает токен входа из файла программы и узнаёт расход лимитов подписки. "
                 "Пока переключатель выключен, файлы входа не читаются и запросы не отправляются."),
             TXT("лимиты ии claude chatgpt codex gemini токен вход согласие приватность разрешить данные входа сеть")},
            {QStringLiteral("widgets.limitsClear"), TXT("Кэш лимитов"),
             TXT("Последние полученные проценты и время сброса хранятся в файле на этом компьютере. Токены в нём не хранятся."),
             TXT("лимиты кэш очистить удалить claude chatgpt gemini")},
        };
        list.append(rest);
        return SectionIndex(list);
    }

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title());
        SettingsContext* c = &ctx;
        page->addTab(TXT("Мои виджеты"));
        SettingGroup* mine = page->addGroup();

        // ---- Лимиты ИИ: согласие на чтение данных входа — внутри строки виджета ----
        auto addLimitsGroup = [&](SettingGroup* lim, SettingRow* consentRow) {
            Toggle* consent = ctx.bindToggle(consentRow, &Settings::limitsConsent);
            consent->setAccessibleName(TXT("Разрешить чтение данных входа"));
            QObject::connect(consent, &QAbstractButton::toggled, consent, [c](bool on) {
                if (c->loading())
                    return;
                Settings::get().limitsConsentMigrated = false;   // дальше это выбор самого человека
                if (!on)
                    ClaudeLimitsWidget::clearCache();            // выключили — сохранённые проценты тоже убираем
            });
            auto* info = new QLabel(
                TXT("<b>Какие файлы читаются</b> (только когда переключатель включён и сам виджет включён кнопкой на нём):<br>"
                    "Claude — %USERPROFILE%\\.claude\\.credentials.json<br>"
                    "ChatGPT (Codex) — %USERPROFILE%\\.codex\\auth.json")
                + QStringLiteral("<br><br>")
                + TXT("<b>Куда отправляются запросы:</b> api.anthropic.com, chatgpt.com — по одному адресу на сервис, только по HTTPS, без переходов на другие адреса.")
                + QStringLiteral("<br><br>")
                + TXT("<b>Токен</b> нигде не сохраняется и не уходит с компьютера, кроме самого запроса к своему сервису. "
                      "Запрос подписан как StartMenu и номер версии; если сервис такое имя не принимает, запрос один раз повторяется под именем его официальной программы."));
            info->setTextFormat(Qt::RichText);
            info->setWordWrap(true);
            info->setObjectName(QStringLiteral("sub"));
            info->setFont(SetUi::font(SetUi::Font::Small));
            info->setAccessibleName(TXT("Какие файлы читаются и куда отправляются запросы"));
            lim->addWidget(info);
            SettingRow* clearRow = lim->addRow(idx["widgets.limitsClear"]);
            QPushButton* clearBtn = actionButton(TXT("Очистить кэш лимитов"));
            clearRow->setControl(clearBtn);
            QObject::connect(clearBtn, &QPushButton::clicked, clearRow, [clearBtn] {
                ClaudeLimitsWidget::clearCache();
                clearBtn->setText(TXT("Очищено"));
                QPointer<QPushButton> guard(clearBtn);
                QTimer::singleShot(1800, clearBtn, [guard] {
                    if (guard)
                        guard->setText(TXT("Очистить кэш лимитов"));
                });
            });
        };

        // ---- Виджеты рядом с меню (по группе на виджет из реестра). Включённые — сверху; пока окно открыто, порядок не меняется ----
        QList<WidgetInfo> order = WidgetRegistry::all();
        std::stable_partition(order.begin(), order.end(), [](const WidgetInfo& w) { return widgetOn(Settings::get(), w.id); });
        for (const WidgetInfo& w : std::as_const(order))
        {
            const QString id = w.id;
            Collapsible* fold = mine->addFold(idx[modeId(w)]);
            SettingGroup* group = fold->group();
            SettingRow* modeRow = fold->head();
            modeRow->setDescription(shortText(id));
            modeRow->setToolTip(w.description());
            const WidgetCatalog::Entry* unified = WidgetCatalog::byMenuId(id);
            const auto addMenuRow = [&ctx, group, &idx, &w, id] {
                SettingRow* menuRow = group->addRow(idx[menuModeId(w)]);
                ctx.bindCards(menuRow, menuModeField(id),
                              {{TXT("Слева"), nullptr, {}, TXT("У левого края — можно перетащить мышью")},
                               {TXT("Справа"), nullptr, {}, TXT("У правого края — можно перетащить мышью")},
                               {TXT("Свободно"), nullptr, {}, TXT("Перетащите виджет мышью в любое место")},
                               {TXT("Среди плиток"), nullptr, {}, TXT("Виджет встаёт среди плиток; перетащите его мышью внутрь меню или наружу")}});
                ctx.showWhen(menuRow, [id](const Settings& s) { return s.widgetCfg(id).mode != 0; });
            };
            // Разрешение — первым: без него сервисы ниже ничего не показывают
            SettingRow* limitsConsentRow = id == QLatin1String("claudelimits") ? group->addRow(idx["widgets.limitsConsent"]) : nullptr;
            // Виджет включён или убран, стоит на панели или нет — тоже «изменено» (сторона меню — своей строкой ниже)
            const auto standard = [](const Settings& d) {
                Settings x = d;
                if (x.taskbarItems.isEmpty())
                    x.taskbarItems = Taskbar::defaults(); // в чистых настройках состав панели ещё не заполнен
                return x;
            };
            const auto onPanel = [](const Settings& s, const QString& wid) {
                const WidgetCatalog::Entry* e = WidgetCatalog::byMenuId(wid);
                return e && (WidgetCatalog::placement(s, e->uid) & WidgetCatalog::Panel) != 0;
            };
            // Кнопки «По умолчанию» здесь нет: рядом с выключателем её принимают за пометку, а она убирает виджет. Только точка
            modeRow->setProperty("tabReset", true);
            ctx.trackModified(
                modeRow,
                [id, standard, onPanel](const Settings& s, const Settings& d) {
                    const Settings x = standard(d);
                    return widgetOn(s, id) != widgetOn(x, id) || onPanel(s, id) != onPanel(x, id);
                },
                [id, standard](Settings& s, const Settings& d) {
                    const Settings x = standard(d);
                    const WidgetCatalog::Entry* e = WidgetCatalog::byMenuId(id);
                    switchWidget(s, id, widgetOn(x, id));
                    if (e && widgetOn(x, id))
                        WidgetCatalog::setPlacement(s, e->uid, WidgetCatalog::placement(x, e->uid));
                });

            if (unified)
            {
                // Единый виджет: где он — нигде / в меню / на панели / в обоих местах; положение в меню — отдельной строкой ниже
                const QString uid = unified->uid;
                bindWidgetHead(ctx, modeRow, id, placementField(uid), true);
                addMenuRow();
                if (id == QLatin1String("sysmon"))
                {
                    // Показатели — одним рядом кнопок, как у монитора в нижней строке. Бит 32 — «Сеть» (отдельное поле)
                    SettingRow* r = group->addRow(idx["widgets.sysmon.cpu"]);
                    r->setTitle(TXT("Что показывать"));
                    r->setDescription(TXT("Хотя бы один показатель, кроме сети, остаётся. Скорость сети — только в меню и на рабочем столе."));
                    for (const char* k : {"ram", "gpu", "disk", "vram", "net"})
                        r->addAlias(QStringLiteral("widgets.sysmon.") + QLatin1String(k));
                    auto* chips = new MetricChips({TXT("ЦП"), TXT("ОЗУ"), TXT("ГП"), TXT("Диск C"), TXT("ВП"), TXT("Сеть")});
                    r->setControl(chips, SettingRow::Place::Below);
                    auto* speed = actionButton(TXT("Скорость интернета на панели →")); // здесь «Сеть» — только меню и стол
                    speed->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
                    r->addBelow(speed);
                    QObject::connect(speed, &QPushButton::clicked, speed, [c] {
                        if (auto* win = qobject_cast<SettingsWindow*>(c->window()))
                            win->openSetting(QStringLiteral("taskbar.kind.netspeed"));
                    });
                    const auto mask = [](const Settings& s) { return Settings::sysmonMask(s.sysmonMetrics) | (s.sysmonNet ? 32 : 0); };
                    const auto sync = [chips, mask] { chips->setMask(mask(Settings::get())); };
                    sync();
                    ctx.onRefresh(chips, sync);
                    ctx.onChange(chips, sync);
                    chips->onChanged = [c, sync](int m) {
                        if (c->loading())
                            return;
                        if ((m & 31) == 0)
                            return sync();
                        Settings::get().sysmonMetrics = m & 31;
                        Settings::get().sysmonNet = (m & 32) != 0;
                        c->changed();
                    };
                    ctx.trackModified(
                        r, [mask](const Settings& s, const Settings& d) { return mask(s) != mask(d); },
                        [](Settings& s, const Settings& d) {
                            s.sysmonMetrics = d.sysmonMetrics;
                            s.sysmonNet = d.sysmonNet;
                        });
                    ctx.enableWhen(r, [uid](const Settings& s) { return WidgetCatalog::placement(s, uid) != 0; });
                }
                else if (id == QLatin1String("claudelimits"))
                {
                    struct M { const char* key; int bit; };
                    for (const M& m : {M{"claude", 1}, M{"chatgpt", 2}})
                    {
                        SettingRow* r = group->addRow(idx[QStringLiteral("widgets.claudelimits.") + QLatin1String(m.key)]);
                        bindBit(ctx, r, &Settings::limitsServices, m.bit, 3, &Settings::limitsMask);
                        ctx.blockWhen(r, [uid](const Settings& s) {
                            return WidgetCatalog::placement(s, uid) == 0 ? TXT("Сначала включите сам виджет.")
                                   : !s.limitsConsent ? TXT("Сначала разрешите чтение данных входа — выше.") : QString();
                        });
                    }
                }
            }
            else
            {
                const IntField mode{[id](const Settings& s) { return s.widgetCfg(id).mode; },
                                    [id](Settings& s, int v) { s.editWidget(id).mode = v; }};
                bindWidgetHead(ctx, modeRow, id, mode, false);
                addMenuRow();
            }

            if (id == PlayerWidget::widgetId())
            {
                // Вид плеера — на соседней вкладке: он общий с плеером над меню
                auto* look = actionButton(TXT("Открыть"));
                group->addRow(idx["widgets.playerLook"])->setControl(look, SettingRow::Place::Right);
                QObject::connect(look, &QPushButton::clicked, look, [c] {
                    if (auto* win = qobject_cast<SettingsWindow*>(c->window()))
                        win->openSetting(QStringLiteral("widgets.mediaColor"));
                });
            }
            else if (id == QLatin1String("mixer"))
            {
                ctx.bindToggle(group->addRow(idx["widgets.mixerShowIdle"]), &Settings::mixerShowIdle);
                // Список приложений длинный — свёрнут, со сводкой
                Collapsible* apps = group->addFold(idx["widgets.mixerApps"]);
                SettingRow* mixAppsRow = apps->head();
                auto* mixEditor = new MixerAppsEditor;
                apps->group()->addWidget(mixEditor);
                const auto summary = [mixAppsRow, mixEditor] { mixAppsRow->setDescription(mixEditor->summary()); };
                summary();
                mixEditor->onEdited = [c] { c->changed(); };
                ctx.onChange(mixAppsRow, summary);
                ctx.onRefresh(mixEditor, [mixEditor] { mixEditor->reload(); });
                ctx.trackModified(
                    mixAppsRow, [](const Settings& s, const Settings&) { return !s.mixerHidden.isEmpty(); },
                    [](Settings& s, const Settings&) { s.mixerHidden.clear(); });
            }
            else if (id == QLatin1String("clipboard"))
            {
                ctx.bindToggle(group->addRow(idx["widgets.clipboardHistory"]), &Settings::clipboardHistory);
            }
            else if (id == QLatin1String("claudelimits"))
                addLimitsGroup(group, limitsConsentRow);
            else if (id == QLatin1String("clock"))
            {
                SettingRow* zonesRow = group->addRow(idx["widgets.clockZones"]);
                auto* zonesEditor = new CityListEditor;
                zonesRow->setControl(zonesEditor, SettingRow::Place::Below);
                zonesEditor->onEdited = [c] { c->changed(); };
                ctx.onChange(zonesEditor, [zonesEditor] { zonesEditor->reload(); }); // тот же список правят и в «Панели задач»
                ctx.trackModified(
                    zonesRow, [](const Settings& s, const Settings& d) { return s.clockZones != d.clockZones; },
                    [](Settings& s, const Settings& d) { s.clockZones = d.clockZones; });
            }

            if (DeskLayer::allowed(id))
                ctx.bindCards(group->addRow(idx[deskId(w)]), deskField(id), {{TXT("Нет")}, {TXT("Строка")}, {TXT("Карточка")}});

            SettingRow* placeRow = group->addRow(idx[placeId(w)]);
            QPushButton* placeBtn = actionButton(TXT("Сбросить положение и размер"));
            placeRow->setControl(placeBtn);
            QObject::connect(placeBtn, &QPushButton::clicked, placeRow, [c, id] {
                if (c->loading())
                    return;
                WidgetCfg& cfg = Settings::get().editWidget(id);
                cfg.pos = {};       // на место справа от меню
                cfg.size = {0, 0};  // размер — снова по содержимому
                c->changed();
            });
            auto placeDiffers = [id](const Settings& s, const Settings& d) {
                const WidgetCfg &a = s.widgetCfg(id), &b = d.widgetCfg(id);
                return !(a.pos == b.pos) || a.size != b.size;
            };
            // Кнопка доступна, когда виджет включён и его двигали или растягивали
            ctx.blockWhen(placeRow, [id](const Settings& s) {
                const WidgetCfg& cfg = s.widgetCfg(id);
                if (cfg.mode == 0)
                    return TXT("Виджет не стоит рядом с меню.");
                if (cfg.pos.set || cfg.size.width() > 0 || cfg.size.height() > 0)
                    return QString();
                return TXT("Виджет не двигали и не растягивали.");
            });
            placeRow->setProperty("tabReset", true);
            ctx.trackModified(placeRow, placeDiffers, [id](Settings& s, const Settings& d) {
                WidgetCfg& cfg = s.editWidget(id);
                cfg.pos = d.widgetCfg(id).pos;
                cfg.size = d.widgetCfg(id).size;
            });
        }

        // ---- Плеер ----
        page->addTab(TXT("Плеер"));
        SettingGroup* pl = page->addGroup();
        SettingGroup* fx = page->addGroup(TXT("Подсветка и волна"));
        SettingRow* playerRow = pl->addRow(idx["widgets.mediaPlayer"]);
        ctx.bindCards(playerRow, &Settings::mediaPlayer,
                      {{TXT("Не показывать"), new PlayerPreview(0)},
                       {TXT("Компактный"), new PlayerPreview(1), {}, TXT("Мини-строка рядом со строкой поиска")},
                       {TXT("Большой"), new PlayerPreview(2), {}, TXT("Отдельная панель над меню")}});
        const auto replaced = [] { return TXT("Сейчас плеер в меню показывает виджет «Плеер»."); };
        ctx.blockWhen(playerRow, [replaced](const Settings& s) { return playerWidgetReplaces(s) ? replaced() : QString(); },
                      QStringLiteral("widgets.player"));

        SettingRow* colorRow = pl->addRow(idx["widgets.mediaColor"]);
        ctx.bindToggle(colorRow, &Settings::mediaColor);
        ctx.blockWhen(colorRow, [](const Settings& s) {
            return s.mediaPlayer > 0 || playerWidgetOn(s) ? QString() : TXT("Плеер в меню выключен.");
        });

        SettingRow* artRow = pl->addRow(idx["widgets.mediaArt"]);
        ctx.bindCards(artRow, &Settings::mediaArt,
                      {{TXT("Миниатюрой слева"), new PlayerArtPreview(0)}, {TXT("На весь фон панели"), new PlayerArtPreview(1)}});
        const auto bigOnly = [replaced](const Settings& s) {
            if (playerWidgetReplaces(s))
                return replaced();
            return s.mediaPlayer == 2 ? QString() : TXT("Только для большого плеера.");
        };
        ctx.blockWhen(artRow, bigOnly);

        SettingRow* opRow = pl->addRow(idx["widgets.mediaArtOpacity"]);
        SliderRow* op = ctx.bindSlider(opRow, &Settings::mediaArtOpacity, 10, 100, QStringLiteral("%"));
        op->setStep(5);
        ctx.blockWhen(opRow, [bigOnly](const Settings& s) {
            const QString why = bigOnly(s);
            return !why.isEmpty() || s.mediaArt == 1 ? why : TXT("Нужна обложка «На весь фон панели».");
        });

        const auto bigOrWidget = [](const Settings& s) {
            return s.mediaPlayer == 2 || playerWidgetOn(s) ? QString() : TXT("Только для большого плеера и виджета «Плеер».");
        };
        SettingRow* waveRow = fx->addRow(idx["widgets.mediaWave"]);
        ctx.bindToggle(waveRow, &Settings::mediaWave);
        ctx.blockWhen(waveRow, [bigOrWidget](const Settings& s) { return s.noMotion ? TXT("Сейчас включено «Без анимации».") : bigOrWidget(s); });

        // Где светит: в плеере, на меню, на панели — и под каждым своя сила
        SettingRow* glowRow = fx->addRow(idx["widgets.mediaGlow"]);
        ctx.bindToggle(glowRow, &Settings::mediaGlow);
        ctx.blockWhen(glowRow, bigOrWidget);
        SettingRow* glowLevel = fx->addRow(idx["widgets.mediaGlowLevel"]);
        ctx.bindSlider(glowLevel, &Settings::mediaGlowLevel, 10, 100, QStringLiteral("%"))->setStep(5);
        ctx.enableWhen(glowLevel, [bigOrWidget](const Settings& s) { return s.mediaGlow && bigOrWidget(s).isEmpty(); });

        SettingRow* spillRow = fx->addRow(idx["widgets.playerSpill"]);
        ctx.bindToggle(spillRow, &Settings::playerSpill);
        SettingRow* spillLevel = fx->addRow(idx["widgets.playerSpillLevel"]);
        ctx.bindSlider(spillLevel, &Settings::playerSpillLevel, 10, 100, QStringLiteral("%"))->setStep(5);
        ctx.enableWhen(spillLevel, [](const Settings& s) { return s.playerSpill; });

        addPanelPlayerRows(ctx, fx);

        page->addTab(TXT("Стол и сворачивание"));
        // ---- Размещение: общее для всех свободных виджетов ----
        SettingGroup* placing = page->addGroup(TXT("Размещение"));
        ctx.bindCards(placing->addRow(idx["widgets.fold"]), &Settings::widgetFold,
                      {{TXT("Над меню"), new FoldPlacePreview(0), {}, TXT("Ряд квадратиков над меню; само меню стоит на месте")},
                       {TXT("Под меню"), new FoldPlacePreview(1), {}, TXT("Ряд квадратиков под меню; меню приподнимается, пока есть свёрнутые")},
                       {TXT("В нижней строке меню"), new FoldPlacePreview(2), {}, TXT("Маленькие кнопки справа в нижней строке. Если строка выключена, виджеты сворачиваются над меню")},
                       {TXT("На месте, только заголовок"), new FoldPlacePreview(3), {}, TXT("Виджет остаётся рядом с меню, от него видна одна строка")}});
        ctx.bindToggle(placing->addRow(idx["widgets.snap"]), &Settings::snapWidgets);
        page->addHint(TXT("Виджет перетаскивается мышью; щелчок по заголовку сворачивает его (с клавиатуры — F6 и Enter). Дела в календаре: F6, затем стрелка вниз."));

        // ---- Рабочий стол: общее для всех лежащих на нём копий ----
        SettingGroup* desk = page->addGroup(TXT("Рабочий стол"));
        SettingRow* fixedRow = desk->addRow(idx["widgets.deskFixed"]);
        auto* fixed = new Toggle;
        fixedRow->setControl(fixed);
        const auto syncFixed = [fixed] {
            const auto& l = Settings::get().desktopWidgets;
            const QSignalBlocker b(fixed);
            fixed->setChecked(!l.isEmpty() && std::all_of(l.cbegin(), l.cend(), [](const DeskItem& i) { return i.fixed; }));
        };
        syncFixed();
        ctx.onChange(fixed, syncFixed);
        QObject::connect(fixed, &QAbstractButton::toggled, fixedRow, [c](bool on) {
            if (c->loading())
                return;
            for (DeskItem& i : Settings::get().desktopWidgets)
                i.fixed = on;
            c->changed();
        });
        SettingRow* clearDesk = desk->addRow(idx["widgets.deskClear"]);
        QPushButton* clearDeskBtn = actionButton(TXT("Убрать все"));
        clearDesk->setControl(clearDeskBtn);
        QObject::connect(clearDeskBtn, &QPushButton::clicked, clearDesk, [c] {
            if (c->loading())
                return;
            Settings::get().desktopWidgets.clear();
            c->changed();
            c->refreshAll();   // строки «На рабочем столе» у каждого виджета
        });
        for (SettingRow* r : {fixedRow, clearDesk})
            ctx.blockWhen(r, [](const Settings& s) { return s.desktopWidgets.isEmpty() ? TXT("На столе пока нет виджетов.") : QString(); });
        page->addHint(TXT("Копия на столе включается в строке виджета — или унесите виджет подальше от меню."));
        return page;
    }

    // Служебные поля не трогаем. Положение и размер виджетов (заданы мышью) тоже, как в старом окне:
    // их возвращает только кнопка «Сбросить положение и размер»
    void reset(Settings& s, const Settings& d)
    {
        for (const WidgetInfo& w : WidgetRegistry::all())
            s.editWidget(w.id).mode = d.widgetCfg(w.id).mode;
        s.snapWidgets = d.snapWidgets;
        s.widgetFold = d.widgetFold;
        s.mediaPlayer = d.mediaPlayer;
        s.mediaArt = d.mediaArt;
        s.mediaArtOpacity = d.mediaArtOpacity;
        s.mediaWave = d.mediaWave;
        s.mediaGlow = d.mediaGlow;
        s.mediaGlowLevel = d.mediaGlowLevel;
        s.playerSpill = d.playerSpill;
        s.playerSpillLevel = d.playerSpillLevel;
        s.mediaColor = d.mediaColor;
        s.clipboardHistory = d.clipboardHistory;
        s.sysmonMetrics = d.sysmonMetrics;
        s.sysmonNet = d.sysmonNet;
        s.limitsServices = d.limitsServices;
        // города мирового времени — личное, их сброс не трогает
        s.limitsConsent = d.limitsConsent;       // по умолчанию выключено
        s.limitsConsentMigrated = false;
        s.mixerShowIdle = d.mixerShowIdle;
        s.mixerHidden = d.mixerHidden;   // список известных приложений (mixerKnown) — память программы, не настройка
        resetPanelPlayer(s, d);
    }

    SectionIndex fullIndex() { return joined(index(), panelPlayerIndex()); }
}

SectionDef widgetsSection()
{
    return {QStringLiteral("widgets"), title(), SectionIcon::Widgets, &fullIndex, &create, &reset, TXT("На экране")};
}
