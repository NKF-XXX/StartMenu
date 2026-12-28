#include "SearchWords.h"
#include "Lang.h"

namespace SearchWords
{
    namespace
    {
        bool cyrillic(const QString& w)
        {
            for (const QChar c : w)
                if (c.unicode() >= 0x0400 && c.unicode() <= 0x04FF)
                    return true;
            return false;
        }

        // Слова с одним смыслом: набрали любое — подходит каждое
        // «Удалить» = «убрать» только в настройках: в меню это слово не должно предлагать выключение компьютера
        QList<QStringList> synonyms(bool settings)
        {
            return {words(TXT("выключить отключить убрать выключение отключение")) + (settings ? words(TXT("удалить удаление")) : QStringList()),
                    words(TXT("компьютер пк комп")),
                    words(TXT("перенести перенос")),
                    words(TXT("изменить сменить поменять")),
                    words(TXT("значок иконка")),
                    words(TXT("программа приложение")),
                    words(TXT("язык английский")) + QStringList{QStringLiteral("english"), QStringLiteral("language")}};
        }
    }

    // Основа слова: окончание отрезано, чтобы «уведомление» нашло «уведомления», а «анимацию» — «анимация».
    // Это не морфология: лишнего хвоста достаточно, основа ищется с начала слова
    QString stem(const QString& w)
    {
        if (cyrillic(w))
        {
            static const char16_t* const ends[] = {
                u"иями", u"ями", u"ами", u"ого", u"его", u"ому", u"ему", u"ыми", u"ими",
                u"ие", u"ия", u"ий", u"ию", u"ии", u"ах", u"ях", u"ов", u"ев", u"ей", u"ой", u"ый", u"ая", u"яя", u"ое", u"ее",
                u"ые", u"ую", u"юю", u"ам", u"ям", u"ом", u"ем", u"ым", u"им", u"ть",
                u"а", u"я", u"о", u"е", u"ы", u"и", u"у", u"ю", u"ь", u"й"};
            if (w.size() >= 4)
                for (const char16_t* e : ends)
                {
                    const QString end = QString::fromUtf16(e);
                    if (w.endsWith(end) && w.size() - end.size() >= 3)
                        return w.chopped(end.size());
                }
            return w;
        }
        if (w.size() >= 6 && (w.endsWith(QLatin1String("en")) || w.endsWith(QLatin1String("es"))))
            return w.chopped(2);
        if (w.size() >= 5 && (w.endsWith(QLatin1Char('s')) || w.endsWith(QLatin1Char('e'))))
            return w.chopped(1);
        return w;
    }

    QStringList words(const QString& s) { return normalize(s).split(QLatin1Char(' '), Qt::SkipEmptyParts); }

    QString normalize(QString s)
    {
        s = s.toLower();
        for (QChar& c : s)
        {
            if (c.unicode() == 0x0451) // ё → е
                c = QChar(0x0435);
            else if (QStringView(u"«»\"“”„?!,;:()…").contains(c) || c.isSpace())
                c = QLatin1Char(' ');
        }
        return s.simplified();
    }

    Query parse(const QString& text, bool actionsOptional)
    {
        const QStringList typed = words(text);
        const QStringList filler = words(TXT("где как что мне мой моя мои на в во с со из для по и или у к от о свой своя все не это хочу надо нужно"));
        const QStringList actions = actionsOptional
            ? words(TXT("выключить отключить убрать включить сделать поменять сменить изменить настроить добавить поставить показать показывать скрыть спрятать открыть")) + words(TXT("удалить удаление"))
            : QStringList();
        const QList<QStringList> groups = synonyms(actionsOptional);
        const auto make = [&groups](const QString& t) {
            Word w{t, {stem(t)}};
            for (const QStringList& g : groups)
                for (const QString& member : g)
                    if (stem(member) == w.stems.first())
                    {
                        for (const QString& other : g)
                            if (!w.stems.contains(stem(other)))
                                w.stems << stem(other);
                        break;
                    }
            return w;
        };

        QStringList kept;
        for (const QString& t : typed)
            if (!filler.contains(t))
                kept << t;
        if (kept.isEmpty())
            kept = typed;

        Query q;
        for (const QString& t : std::as_const(kept))
        {
            const Word w = make(t);
            bool action = false;
            for (const QString& a : actions)
                action = action || stem(a) == w.stems.first();
            (action ? q.optional : q.need) << w;
        }
        if (q.need.isEmpty())
            q.need.swap(q.optional); // спросили одно действие — ищем его
        return q;
    }

    bool atWordStart(const QString& hay, const QString& s)
    {
        for (qsizetype i = hay.indexOf(s); i >= 0; i = hay.indexOf(s, i + 1))
            if (i == 0 || !hay.at(i - 1).isLetterOrNumber())
                return true;
        return false;
    }

    bool startsWord(const QString& hay, const Word& w)
    {
        if (atWordStart(hay, w.raw))
            return true;
        for (const QString& s : w.stems)
            if (atWordStart(hay, s))
                return true;
        return false;
    }

    bool allStartWords(const QString& hay, const Query& q)
    {
        for (const Word& w : q.need)
            if (!startsWord(hay, w))
                return false;
        return !q.need.isEmpty();
    }
}
