#include "SettingsSearch.h"
#include "../Lang.h"
#include "../SearchExtras.h"
#include "../widgets/WidgetRegistry.h"

using SearchWords::atWordStart;
using SearchWords::stem;
using SearchWords::words;

namespace SettingsSearch
{
    namespace
    {
        bool in(const QString& hay, const Word& w)
        {
            if (hay.contains(w.raw))
                return true;
            for (const QString& s : w.stems)
                if (atWordStart(hay, s))
                    return true;
            return false;
        }

        bool starts(const QString& hay, const Word& w)
        {
            if (hay.startsWith(w.raw))
                return true;
            for (const QString& s : w.stems)
                if (hay.startsWith(s))
                    return true;
            return false;
        }
    }

    int score(const Query& q, const Doc& d)
    {
        int total = 0;
        for (const Word& w : q.need)
        {
            const int at = starts(d.title, w) ? 4
                           : in(d.title, w) || starts(d.section, w) ? 3
                           : in(d.keywords, w) || in(d.section, w) || in(d.extra, w) ? 2
                           : in(d.text, w) ? 1 : 0;
            if (at == 0)
                return -1;
            total += at + (d.title.contains(w.raw) ? 1 : 0); // набранная форма — чуть выше, чем та же основа
        }
        for (const Word& w : q.optional)
            total += in(d.title, w) || in(d.keywords, w) || in(d.extra, w) ? 2 : in(d.text, w) || in(d.section, w) ? 1 : 0;
        // Всё набранное — из фраз именно этой строки: о ней и спрашивают
        if (!d.extra.isEmpty() && !q.need.isEmpty())
        {
            bool phrase = true;
            for (const Word& w : q.need + q.optional)
                phrase = phrase && in(d.extra, w);
            if (phrase)
                total += 10;
        }
        return total;
    }

    int closeness(const Query& q, const Doc& d)
    {
        int n = 0;
        for (const Word& w : q.need)
            if (in(d.title, w) || in(d.keywords, w) || in(d.extra, w) || in(d.text, w) || SearchExtras::typo(d.title, w.raw))
                n += in(d.title, w) || SearchExtras::typo(d.title, w.raw) ? 3 : 2;
        return n;
    }

    QString extraFor(const QString& id)
    {
        if (id == QLatin1String("taskbar.enabled"))
            return TXT("выключить отключить убрать включить своя панель задач нижняя панель внизу экрана");
        if (id == QLatin1String("keys.startMenuKind"))
            return TXT("горячая клавиша сочетание сменить клавишу открыть меню win");
        if (id == QLatin1String("data.exportAll") || id == QLatin1String("data.import"))
            return TXT("другой компьютер пк перенести перенос настроек на новый компьютер");
        if (id == QLatin1String("widgets.clockZones") || id == QLatin1String("taskbar.zones"))
            return TXT("часы другой город добавить город мировое время");
        if (id == QLatin1String("window.animation"))
            return TXT("появление меню анимация открытия");
        if (id == QLatin1String("about.language"))
            return TXT("английский русский сменить язык") + QStringLiteral(" english language");
        for (const WidgetInfo& w : WidgetRegistry::all())
            if (id == QStringLiteral("widgets.") + w.id)
                return TXT("добавить убрать виджет виджеты") + (w.id == QLatin1String("weather") ? QLatin1Char(' ') + TXT("другой город прогноз погоды") : QString());
        return {};
    }

    bool asksChanged(const QString& text)
    {
        const QStringList typed = words(text);
        if (typed.isEmpty())
            return false;
        const QString line = typed.join(QLatin1Char(' '));
        if (line == normalize(TXT("изменено")) || line == normalize(TXT("Изменённые настройки")))
            return true;
        const QStringList changed = words(TXT("изменено измененные изменения изменил менял отличается вернуть"));
        const QStringList neutral = words(TXT("настройка настройки что я все"));
        const auto has = [](const QStringList& list, const QString& t) {
            for (const QString& w : list)
                if (stem(w) == stem(t))
                    return true;
            return false;
        };
        bool any = false;
        for (const QString& t : typed)
        {
            if (has(changed, t))
                any = true;
            else if (!has(neutral, t))
                return false;
        }
        return any;
    }
}
