#include "TaskbarModel.h"
#include "Config.h"
#include "Lang.h"
#include "UserIsland.h"

#include <QSet>
#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace Taskbar
{
    const QList<Kind>& kinds()
    {
        static QList<Kind> list;
        static QString lang;
        static int own = -1; // свои островки: список папок поменялся — собрать заново
        if (list.isEmpty() || lang != Lang::current() || own != UserIsland::revision())
        {
            own = UserIsland::revision();
            lang = Lang::current();
            const QString win = TXT("Окна и запуск"), snd = TXT("Звук и музыка"), pc = TXT("Состояние ПК"), clk = TXT("Время"), tools = TXT("Инструменты");
            list = {
                {QStringLiteral("start"), TXT("Пуск"), 1, 1, 1, false, win, false,
                 TXT("Кнопка открытия меню."), TXT("меню кнопка windows")},
                {QStringLiteral("apps"), TXT("Программы и окна"), 1, 1, 1, true, win, false,
                 TXT("Значки закреплённых и открытых программ; щелчок переключает на окно."), TXT("приложения значки закреплённые открытые окна taskbar")},
                {QStringLiteral("search"), TXT("Поиск"), 1, 1, 1, false, win, false, // открывает меню с курсором в поиске
                 TXT("Открывает меню сразу в поиске."), TXT("найти лупа")},
                {QStringLiteral("context"), TXT("Активное окно"), 3, 6, 5, false, win, false, // значок и заголовок; по наведению «Поверх всех» и «Закрыть»
                 TXT("Название текущего окна; можно закрепить поверх или закрыть."), TXT("заголовок текущее окно поверх всех закрыть")},
                {QStringLiteral("lang"), TXT("Язык ввода"), 1, 1, 1, false, pc, false,
                 TXT("Текущая раскладка; щелчок переключает."), TXT("раскладка клавиатура english ru")},
                {QStringLiteral("net"), TXT("Интернет"), 1, 2, 1, false, pc, false, // пошире — со скоростью прямо сейчас
                 TXT("Состояние сети; пошире — ещё и скорость сейчас."), TXT("сеть wifi wi-fi вайфай ethernet подключение скорость мбит")},
                {QStringLiteral("netspeed"), TXT("Скорость интернета"), 1, 1, 1, false, pc, false, // приём и отдача, раз в секунду
                 TXT("Приём и отдача прямо сейчас, всегда на виду."), TXT("скорость интернет трафик мбит загрузка отдача сеть")},
                {QStringLiteral("sound"), TXT("Звук"), 1, 2, 1, false, snd, false,
                 TXT("Громкость; щелчок открывает регулятор и выбор устройства."), TXT("громкость динамики наушники колонки")},
                {QStringLiteral("brightness"), TXT("Яркость"), 1, 1, 1, false, pc, false, // мониторы по DDC/CI (MonitorLight); колесо меняет яркость
                 TXT("Яркость монитора колесом; умеют не все мониторы."), TXT("экран подсветка монитор")},
                {QStringLiteral("battery"), TXT("Батарея"), 1, 2, 2, false, pc, false,
                 TXT("Заряд ноутбука или планшета."), TXT("заряд аккумулятор ноутбук")},
                {QStringLiteral("tray"), TXT("Трей"), 0, 24, 0, false, pc, false, // span — максимум значков на острове, 0 — все (до TaskbarTray::AutoMax); сверх — в меню «Скрытые значки»
                 TXT("Значки фоновых программ."), TXT("значки уведомления область уведомлений фоновые")},
                {QStringLiteral("clock"), TXT("Часы и дата"), 2, 3, 2, false, clk, false,
                 TXT("Время и дата; щелчок открывает календарь."), TXT("календарь время дата")},
                {QStringLiteral("notify"), TXT("Уведомления"), 1, 1, 1, false, clk, false, // счётчик у часов, вынутый в свой элемент
                 TXT("Счётчик отдельно от часов. Выключите — вернётся к часам."), TXT("колокол колокольчик счётчик центр уведомлений")},
                {QStringLiteral("timer"), TXT("Таймер"), 1, 1, 1, false, clk, false, // значок-часы; идущие таймеры встают рядом с ним
                 TXT("Запуск таймера; идущие видны рядом."), TXT("секундомер будильник отсчёт")},
                {QStringLiteral("zones"), TXT("Города"), 1, 1, 1, false, clk, false, // ширина — по числу городов (Settings::taskbarZones)
                 TXT("Часы других городов."), TXT("часовой пояс мир города")},
                {QStringLiteral("notes"), TXT("Заметки"), 1, 6, 4, false, tools, false, // задачи и заметка, общие с виджетом меню
                 TXT("Задачи и заметка, общие с виджетом меню."), TXT("задачи дела список заметка")},
                {QStringLiteral("auto"), TXT("Автообработка файлов"), 1, 1, 1, false, tools, false, // бросили файл — рядом появилась копия в выбранном виде
                 TXT("Бросьте файл — рядом появится преобразованная копия."), TXT("конвертер сжать преобразовать файлы")},
                {QStringLiteral("mic"), TXT("Микрофон"), 1, 2, 1, false, snd, false,
                 TXT("Щелчок выключает и включает микрофон."), TXT("микрофон запись голос выключить")},
                {QStringLiteral("player"), TXT("Плеер"), 2, 10, 4, false, snd, false,
                 TXT("Что сейчас играет, пауза и перемотка. Виден, только пока есть музыка."), TXT("музыка трек песня видео spotify")},
                // span у «Монитора» и «Лимитов ИИ» — ширина одного метра / сервиса; сколько их, задают Settings::sysmonMetrics / limitsServices
                {QStringLiteral("sysmon"), TXT("Монитор"), 1, 3, 1, false, pc, false,
                 TXT("Загрузка процессора, памяти, видеокарты и диска."), TXT("cpu ram gpu процессор память видеокарта диск нагрузка")},
                {QStringLiteral("energy"), TXT("Электричество"), 1, 1, 1, false, pc, false, // ватты и расход за день (EnergyUse)
                 TXT("Сколько ватт тратит ПК и расход за день."), TXT("ватты энергия расход электроэнергия")},
                {QStringLiteral("ailimits"), TXT("Лимиты ИИ"), 3, 5, 4, false, pc, false,
                 TXT("Сколько лимитов Claude и ChatGPT уже израсходовано."), TXT("claude chatgpt лимиты ии подписка")},
                {QStringLiteral("taskview"), TXT("Обзор задач"), 1, 1, 1, false, win, false,
                 TXT("Все открытые окна и столы Windows."), TXT("переключение окон task view")},
                {QStringLiteral("desktops"), TXT("Рабочие столы"), 1, 1, 1, false, win, false, // ширина — по числу столов
                 TXT("Номера столов; щелчок переключает."), TXT("виртуальные столы номера")},
                {QStringLiteral("screentext"), TXT("Текст с экрана"), 1, 1, 1, false, tools, false, // выделить область — текст в буфере (ScreenText)
                 TXT("Выделите область — текст окажется в буфере."), TXT("распознать ocr скриншот копировать текст")},
                {QStringLiteral("desktop"), TXT("Показать рабочий стол"), 1, 1, 1, false, win, false, // узкая кнопка
                 TXT("Свернуть все окна и вернуть."), TXT("свернуть все окна рабочий стол")},
                {QStringLiteral("power"), TXT("Питание"), 1, 1, 1, false, tools, false,
                 TXT("Меню: сон, перезагрузка, выключение."), TXT("выключение перезагрузка сон выход")},
            };
            for (const UserIsland::Def& d : UserIsland::all())
                list.append({UserIsland::kindId(d.id), d.title, 1, 1, 1, false, TXT("Свои островки"), false, d.desc, d.id});
        }
        return list;
    }

    const Kind* kind(const QString& widgetId)
    {
        for (const Kind& k : kinds())
            if (k.id == widgetId)
                return &k;
        return nullptr;
    }

    QString newInstanceId(const QList<TaskbarItem>& items, const QString& widgetId)
    {
        QSet<QString> used;
        for (const TaskbarItem& e : items)
            used.insert(e.instanceId);
        QString id = widgetId;
        for (int n = 2; used.contains(id); ++n)
            id = widgetId + QLatin1Char('#') + QString::number(n);
        return id;
    }

    QList<TaskbarItem> defaults()
    {
        QList<TaskbarItem> out;
        for (const char* id : {"start", "apps", "tray", "lang", "net", "sound", "battery", "clock"})
        {
            const Kind* k = kind(QLatin1String(id));
            out.append({QString::fromLatin1(id), QString::fromLatin1(id), k ? k->defSpan : 1});
        }
        return out;
    }

    // Панель другого монитора без «Пуска» и трея: программы и часы, остальное человек добавит сам
    QList<TaskbarItem> defaults2()
    {
        QList<TaskbarItem> out;
        for (const char* id : {"apps", "clock"})
        {
            const Kind* k = kind(QLatin1String(id));
            out.append({QString::fromLatin1(id), QString::fromLatin1(id), k ? k->defSpan : 1});
        }
        return out;
    }

    int presetCount() { return 3; }

    QString presetTitle(int index)
    {
        switch (index)
        {
        case 0: return TXT("Минимум");
        case 1: return TXT("Обычный");
        case 2: return TXT("Полный");
        default: return {};
        }
    }

    QList<TaskbarItem> preset(int index, bool limits)
    {
        const auto make = [](const char* id, int edge = 0, int span = -1) {
            const Kind* k = kind(QLatin1String(id));
            return TaskbarItem{QString::fromLatin1(id), QString::fromLatin1(id), span >= 0 ? span : (k ? k->defSpan : 1), edge, -1};
        };
        if (index == 0)
            return {make("start"), make("apps"), make("clock")};
        if (index == 2)
        {
            // Слева — обзор задач, плеер и монитор (ЦП, ОЗУ, ГП: presetSysmonMetrics); справа — лимиты ИИ (если есть согласие), трей, система, часы
            // и кнопки питания и рабочего стола
            QList<TaskbarItem> out{make("search"), make("start"), make("apps"), make("taskview", 1), make("player", 1), make("sysmon", 1)};
            if (limits)
                out.append(make("ailimits", 2));
            out << make("tray", 2) << make("lang", 2) << make("net", 2) << make("sound", 2) << make("battery", 2) << make("clock", 2)
                << make("power", 2) << make("desktop", 2);
            return out;
        }
        return defaults();
    }

    int presetSysmonMetrics(int index)
    {
        return index == 2 ? 1 | 2 | 4 : -1;
    }

    int presetOf(const QList<TaskbarItem>& items)
    {
        for (int n = 0; n < presetCount(); ++n)
            for (const bool limits : {true, false})
            {
                const QList<TaskbarItem> p = preset(n, limits);
                if (p.size() != items.size())
                    continue;
                bool same = true;
                for (qsizetype i = 0; i < p.size() && same; ++i)
                    same = p[i].widgetId == items[i].widgetId;
                if (same)
                    return n;
            }
        return -1;
    }

    void applyPreset(int index)
    {
        if (index < 0 || index >= presetCount())
            return;
        {
            FileLock lock;
            Settings& s = Settings::get();
            s.load();
            s.taskbarItems = sanitize(preset(index, s.limitsConsent), true);
            s.taskbarItemsSet = true;
            if (presetSysmonMetrics(index) > 0)
                s.sysmonMetrics = presetSysmonMetrics(index);
            s.save();
        }
        for (const wchar_t* name : {L"Local\\StartMenu.App.HostReload", L"Local\\StartMenu.App.MenuReload", L"Local\\StartMenu.App.TaskbarReload"})
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
            {
                SetEvent(ev);
                CloseHandle(ev);
            }
    }

    QList<int> spanChoices(const Kind& k, int current, bool compact)
    {
        QList<int> out;
        if (k.id == QLatin1String("tray"))
        {
            // «Все» и самые нужные числа; нестандартное сохранённое значение остаётся в списке
            const QList<int> base = compact ? QList<int>{0, 4, 8, 12, 16, 24} : QList<int>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 14, 16, 20, 24};
            out = base;
            if (current >= k.minSpan && current <= k.maxSpan && !out.contains(current))
            {
                out.append(current);
                std::sort(out.begin(), out.end());
            }
            return out;
        }
        for (int s = k.minSpan; s <= k.maxSpan; ++s)
            out.append(s);
        return out;
    }

    void migrateTrayMax(QList<TaskbarItem>& items)
    {
        for (TaskbarItem& e : items)
            if (e.widgetId == QLatin1String("tray") && e.span == 8)
                e.span = 0;
    }

    void migrateFreePositions(QList<TaskbarItem>& items)
    {
        for (TaskbarItem& e : items)
            e.anchor = e.dx = 0;
    }

    QList<TaskbarItem> insertTray(QList<TaskbarItem> items)
    {
        const auto idx = [&items](const char* id) {
            for (int i = 0; i < items.size(); ++i)
                if (items[i].widgetId == QLatin1String(id))
                    return i;
            return -1;
        };
        if (idx("tray") >= 0)
            return items;
        const int clock = idx("clock");
        const Kind* k = kind(QStringLiteral("tray"));
        const TaskbarItem tray{newInstanceId(items, QStringLiteral("tray")), QStringLiteral("tray"), k ? k->defSpan : 0};
        if (clock >= 0)
            items.insert(clock, tray);
        else
            items.append(tray);
        return items;
    }

    int sysmonBit(const QString& id)
    {
        if (id == QLatin1String("cpu"))
            return 1;
        if (id == QLatin1String("ram"))
            return 2;
        if (id == QLatin1String("gpu"))
            return 4;
        if (id == QLatin1String("storage"))
            return 8;
        if (id == QLatin1String("monitor"))
            return 1 | 2; // совсем старый составной вид: ЦП и ОЗУ
        return 0;
    }

    int limitsBit(const QString& id)
    {
        if (id == QLatin1String("claude") || id == QLatin1String("limits"))
            return 1;
        if (id == QLatin1String("chatgpt"))
            return 2;
        return 0;
    }

    QList<TaskbarItem> unifyItems(const QList<TaskbarItem>& items, int* sysMask, int* aiMask)
    {
        int sm = 0, am = 0;
        qsizetype sysAt = -1, aiAt = -1;
        bool sysSpanFromDisk = false; // ширина взята у «Диска» (у него минимум 2) — первый ЦП/ОЗУ/ГП её уточнит
        QList<TaskbarItem> out;
        for (const TaskbarItem& e : items)
        {
            const int sb = sysmonBit(e.widgetId), ab = limitsBit(e.widgetId);
            const bool sys = sb != 0 || e.widgetId == QLatin1String("sysmon");
            const bool ai = ab != 0 || e.widgetId == QLatin1String("ailimits");
            if (!sys && !ai)
            {
                out.append(e);
                continue;
            }
            sm |= sb;
            am |= ab;
            qsizetype& at = sys ? sysAt : aiAt;
            if (at < 0)
            {
                // Единый элемент встаёт на место первого из старых: остров, группа и положение — от него
                at = out.size();
                TaskbarItem t = e;
                if (sys && sb)
                {
                    t.widgetId = QStringLiteral("sysmon"); // instanceId остаётся прежним: уникален и так
                    sysSpanFromDisk = sb == 8;
                    t.span = sb == 8 ? (e.span >= 3 ? 3 : 1) : (sb == 3 ? 1 : std::clamp(e.span, 1, 3));
                }
                else if (ai && ab)
                {
                    t.widgetId = QStringLiteral("ailimits");
                    t.span = (e.span >= 3 && e.span <= 5) ? e.span : 4;
                }
                out.append(t);
            }
            else if (sys && sysSpanFromDisk && sb && sb != 8)
            {
                out[sysAt].span = sb == 3 ? 1 : std::clamp(e.span, 1, 3);
                sysSpanFromDisk = false;
            }
        }
        if (sysMask)
            *sysMask = sm;
        if (aiMask)
            *aiMask = am;
        return out;
    }

    void removeAt(QList<TaskbarItem>& items, int index)
    {
        if (index < 0 || index >= items.size())
            return;
        const TaskbarItem gone = items.takeAt(index);
        if (gone.join == 1 || gone.widgetId == QLatin1String("start") || gone.widgetId == QLatin1String("apps"))
            return; // не первый в острове
        for (int i = index; i < items.size(); ++i)
        {
            TaskbarItem& next = items[i];
            if (next.edge != gone.edge || next.widgetId == QLatin1String("start") || next.widgetId == QLatin1String("apps"))
                continue;
            if (next.join == 1)
            {
                next.join = gone.join;
                next.anchor = gone.anchor;
                next.dx = gone.dx;
                next.anchor2 = gone.anchor2;
                next.dx2 = gone.dx2;
            }
            return;
        }
    }

    QList<TaskbarItem> sanitize(QList<TaskbarItem> items, bool set)
    {
        items = unifyItems(items); // старые виды (cpu, ram, gpu, storage, claude, chatgpt, monitor, limits) — в единые
        QList<TaskbarItem> out;
        QSet<QString> seenWidgets, seenIds;
        for (TaskbarItem e : items)
        {
            const Kind* k = kind(e.widgetId);
            if (!k && UserIsland::exists(e.widgetId) && !seenWidgets.contains(e.widgetId)) // режим выключен: место на панели островок сохраняет
            {
                static const Kind mine;
                k = &mine;
            }
            if (!k || (!k->multi && seenWidgets.contains(e.widgetId))) // неизвестные и дубли выбрасываем (кроме multi)
                continue;
            seenWidgets.insert(e.widgetId);
            e.span = (e.span < k->minSpan || e.span > k->maxSpan) ? k->defSpan : e.span;
            if (e.edge < 0 || e.edge > 2 || e.widgetId == QLatin1String("start") || e.widgetId == QLatin1String("apps"))
                e.edge = 0; // «Пуск» и программы всегда в центральном блоке
            if (e.join < -1 || e.join > 1 || e.widgetId == QLatin1String("start") || e.widgetId == QLatin1String("apps"))
                e.join = -1; // у «Пуска» и программ остров не настраивается
            if (e.anchor < 0 || e.anchor > 5 || e.dx < -20000 || e.dx > 20000)
                e.anchor = e.dx = 0; // положение испорчено — остров встаёт как обычно
            if (e.widgetId == QLatin1String("start") || e.widgetId == QLatin1String("apps"))
                e.anchor = e.dx = 0; // док «Пуск + программы» закреплён по центру экрана: сохранённые положения (от старых проверок) не нужны
            if (e.anchor == 0)
                e.dx = 0;
            if (e.instanceId.isEmpty() || seenIds.contains(e.instanceId))
                e.instanceId = newInstanceId(out, e.widgetId);
            seenIds.insert(e.instanceId);
            out.append(e);
        }
        if (out.isEmpty() && !set)
            return defaults();
        return out;
    }
}
