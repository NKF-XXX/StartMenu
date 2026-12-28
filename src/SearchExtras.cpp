#include "SearchExtras.h"
#include "WaitLogic.h"
#include "Settings.h"
#include "Units.h"
#include "Lang.h"
#include "SearchWords.h"
#include "Shell.h"

#include <QDir>
#include <QLocale>
#include <QRegularExpression>
#include <QUrl>
#include <cmath>

namespace
{
    // Маленький разбор выражений: + - * / % ^, скобки, десятичная точка или запятая.
    class Parser
    {
    public:
        explicit Parser(const QString& s) : m_s(s) {}

        bool parse(double& out)
        {
            m_pos = 0;
            m_ok = true;
            out = expr();
            skip();
            return m_ok && m_pos == m_s.size() && std::isfinite(out);
        }

    private:
        void skip()
        {
            while (m_pos < m_s.size() && m_s[m_pos].isSpace())
                ++m_pos;
        }
        bool take(QChar c)
        {
            skip();
            if (m_pos < m_s.size() && m_s[m_pos] == c)
            {
                ++m_pos;
                return true;
            }
            return false;
        }
        double expr()
        {
            double v = term();
            for (;;)
            {
                const bool plus = take('+');
                if (!plus && !take('-'))
                    return v;
                m_percent = false;
                double x = term();
                if (m_percent)          // «2400 + 10%» — десять процентов от набранного
                    x *= v;
                m_percent = false;
                v += plus ? x : -x;
            }
        }
        double term()
        {
            double v = power();
            for (;;)
            {
                if (take('*') || take(QChar(0x00D7))) v *= power(), m_percent = false;
                else if (take('/') || take(':')) v /= power(), m_percent = false;
                else if (take('%')) v = std::fmod(v, power()), m_percent = false;
                else return v;
            }
        }
        // Глубина рекурсии: «------1» или «((((…» длиной в десятки тысяч символов иначе переполняют стек
        struct Depth
        {
            int& d;
            explicit Depth(int& v) : d(v) { ++d; }
            ~Depth() { --d; }
        };
        bool tooDeep()
        {
            if (m_depth <= 200)
                return false;
            m_ok = false;
            m_pos = int(m_s.size()); // дальше не разбираем
            return true;
        }
        double power()
        {
            const Depth guard(m_depth);
            if (tooDeep()) return 0;
            const double base = unary();
            if (take('^'))
                return std::pow(base, power()); // степень — справа налево
            return base;
        }
        double unary()
        {
            const Depth guard(m_depth);
            if (tooDeep()) return 0;
            if (take('-')) return -unary();
            if (take('+')) return unary();
            return primary();
        }
        double primary()
        {
            if (take('('))
            {
                const Depth guard(m_depth);
                if (tooDeep()) return 0;
                const double v = expr();
                if (!take(')'))
                    m_ok = false;
                return v;
            }
            skip();
            const int start = m_pos;
            while (m_pos < m_s.size() && (m_s[m_pos].isDigit() || m_s[m_pos] == '.' || m_s[m_pos] == ','))
                ++m_pos;
            if (start == m_pos)
            {
                m_ok = false;
                return 0;
            }
            bool ok = false;
            const double v = m_s.mid(start, m_pos - start).replace(',', '.').toDouble(&ok);
            if (!ok)
                m_ok = false;
            // «15%» — проценты; «17 % 5» — остаток от деления
            const int back = m_pos;
            if (take('%'))
            {
                skip();
                if (m_pos >= m_s.size() || (!m_s[m_pos].isDigit() && m_s[m_pos] != '('))
                {
                    m_percent = true;
                    return v / 100;
                }
                m_pos = back;
            }
            return v;
        }

        QString m_s;
        int m_pos = 0;
        bool m_ok = true;
        bool m_percent = false; // последнее слагаемое — голые проценты
        int m_depth = 0;
    };

    // Иконка для страниц «Параметров» — иконка самого приложения «Параметры».
    const QString kSettingsIcon =
        QStringLiteral("shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel");

    struct Page
    {
        const char* name;
        const char* uri;
        const char* keywords; // дополнительные слова для поиска
    };

    const Page kPages[] = {
        {"Дисплей", "ms-settings:display", "экран монитор разрешение масштаб яркость"},
        {"Звук", "ms-settings:sound", "громкость динамики микрофон аудио"},
        {"Уведомления", "ms-settings:notifications", "оповещения"},
        {"Питание", "ms-settings:powersleep", "сон батарея энергия"},
        {"Память устройства", "ms-settings:storagesense", "диск хранилище место очистка"},
        {"Bluetooth и устройства", "ms-settings:bluetooth", "блютуз наушники устройства"},
        {"Принтеры и сканеры", "ms-settings:printers", "печать"},
        {"Мышь", "ms-settings:mousetouchpad", "курсор указатель тачпад"},
        {"Сеть и Интернет", "ms-settings:network", "интернет ethernet"},
        {"Wi-Fi", "ms-settings:network-wifi", "вайфай беспроводная сеть"},
        {"VPN", "ms-settings:network-vpn", "впн"},
        {"Фон рабочего стола", "ms-settings:personalization-background", "обои фото картинка персонализация"},
        {"Цвета", "ms-settings:colors", "тёмная тема светлая акцент"},
        {"Темы", "ms-settings:themes", "оформление"},
        {"Ночной свет", "ms-settings:nightlight", "тёплый жёлтый синий экран глаза"},
        {"Экран блокировки", "ms-settings:lockscreen", "блокировка"},
        {"Панель задач", "ms-settings:taskbar", "трей"},
        {"Установленные приложения", "ms-settings:appsfeatures", "удалить программы"},
        {"Приложения по умолчанию", "ms-settings:defaultapps", "браузер открывать"},
        {"Автозагрузка", "ms-settings:startupapps", "автозапуск"},
        {"Учётные записи", "ms-settings:accounts", "аккаунт профиль пользователь"},
        {"Варианты входа", "ms-settings:signinoptions", "пароль пин windows hello"},
        {"Дата и время", "ms-settings:dateandtime", "часы часовой пояс"},
        {"Язык и регион", "ms-settings:regionlanguage", "раскладка клавиатура"},
        {"Игровой режим", "ms-settings:gaming-gamemode", "игры"},
        {"Графика", "ms-settings:display-advancedgraphics", "видеокарта gpu производительность"},
        {"Многозадачность", "ms-settings:multitasking", "окна прикрепление snap"},
        {"Буфер обмена", "ms-settings:clipboard", "копировать"},
        {"Специальные возможности", "ms-settings:easeofaccess", "доступность"},
        {"Конфиденциальность", "ms-settings:privacy", "приватность разрешения"},
        {"Центр обновления Windows", "ms-settings:windowsupdate", "обновления апдейт"},
        {"Безопасность Windows", "ms-settings:windowsdefender", "защитник антивирус"},
        {"О системе", "ms-settings:about", "компьютер характеристики имя"},
        {"Удалённый рабочий стол", "ms-settings:remotedesktop", "rdp"},
    };
}

namespace SearchExtras
{
bool typo(const QString& name, const QString& query)
{
    const QString q = query.trimmed().toLower();
    const int n = int(q.size());
    if (n < 5 || n > 24 || q.contains(QLatin1Char(' ')))
        return false;   // у коротких слов одна ошибка подходит к чему угодно
    const int limit = n >= 6 ? 2 : 1;
    for (const QString& w : name.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts))
    {
        if (w.size() < n - limit || w.at(0) != q.at(0))
            continue;
        // Расстояние до начала слова: слово могли не дописать. Соседние буквы, набранные наоборот, — одна ошибка
        const int m = qMin(int(w.size()), n + limit);
        QList<int> before2, before(m + 1), row(m + 1);
        for (int j = 0; j <= m; ++j)
            before[j] = j;
        for (int i = 1; i <= n; ++i)
        {
            row[0] = i;
            for (int j = 1; j <= m; ++j)
            {
                row[j] = std::min({before[j] + 1, row[j - 1] + 1, before[j - 1] + (q[i - 1] == w[j - 1] ? 0 : 1)});
                if (i > 1 && j > 1 && q[i - 1] == w[j - 2] && q[i - 2] == w[j - 1])
                    row[j] = qMin(row[j], before2[j - 2] + 1);
            }
            before2 = before;
            before = row;
        }
        if (*std::min_element(before.begin(), before.end()) <= limit)
            return true;
    }
    return false;
}

QStringList variants(const QString& query)
{
    const QString q = query.toLower();
    QStringList out{q};
    static const QString ru = QStringLiteral("йцукенгшщзхъфывапролджэячсмитьбю");
    static const QString en = QStringLiteral("qwertyuiop[]asdfghjkl;'zxcvbnm,.");
    // 1. Набрали не в той раскладке
    QString swapped;
    for (const QChar c : q)
    {
        const int i = int(ru.indexOf(c)), j = int(en.indexOf(c));
        swapped += i >= 0 ? en[i] : j >= 0 ? ru[j] : c;
    }
    if (swapped != q)
        out << swapped;
    // 2. Русские буквы латиницей (два варианта для «ф»: f и ph — «фото» → Photo)
    static const char* tr[] = {"a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p",
                               "r", "s", "t", "u", "f", "h", "c", "ch", "sh", "sch", "", "y", "", "e", "yu", "ya"};
    QString lat, latPh;
    bool cyr = false;
    for (const QChar c : q)
    {
        const ushort u = c.unicode();
        if (u >= 0x0430 && u <= 0x044F)
        {
            cyr = true;
            lat += QLatin1String(tr[u - 0x0430]);
            latPh += u == 0x0444 ? QStringLiteral("ph") : QLatin1String(tr[u - 0x0430]);
        }
        else if (u == 0x0451) // ё
        {
            cyr = true;
            lat += QLatin1Char('e');
            latPh += QLatin1Char('e');
        }
        else
        {
            lat += c;
            latPh += c;
        }
    }
    if (cyr)
    {
        out << lat;
        if (latPh != lat)
            out << latPh;
    }
    out.removeDuplicates();
    return out;
}

bool calculate(const QString& expr, double& result)
{
    // Считаем только то, что похоже на выражение: есть цифра и хотя бы один оператор.
    static const QString ops = QStringLiteral("+-*/%^:×()");
    bool digit = false, op = false;
    for (const QChar c : expr)
    {
        digit |= c.isDigit();
        op |= ops.contains(c);
    }
    if (!digit || !op)
        return false;
    static const QRegularExpression bare(QStringLiteral("^\\s*[\\d.,]+\\s*%\\s*$")); // просто «50%» — не пример
    if (bare.match(expr).hasMatch())
        return false;
    // «15% от 2400»: слово между процентом и числом — умножение (на всех языках интерфейса, где порядок такой же)
    static const QRegularExpression of(QStringLiteral("%\\s*(от|від|of|von|de|di|od|z|の|的)\\s*(?=[\\d(])"), QRegularExpression::CaseInsensitiveOption);
    QString s = expr;
    s.replace(of, QStringLiteral("%*"));
    return Parser(s).parse(result);
}

QList<Item> top(const QString& query)
{
    if (const TimerFile::Parsed t = TimerFile::parseText(query, true); t.ms > 0)
    {
        const QString time = TimerFile::left(t.ms);
        return {Item{t.name.isEmpty() ? TXT("Запустить таймер на %1").arg(time) : TXT("Запустить таймер на %1: %2").arg(time, t.name),
                     QStringLiteral("timer:%1:%2").arg(t.ms).arg(t.name), {}, QStringLiteral("timer:")}};
    }
    if (Units::Result u; Units::convert(query, u))
        return {Item{u.line, QStringLiteral("calc:") + u.text, {}, QStringLiteral("calc:")}};
    double v = 0;
    if (!calculate(query, v))
        return {};
    QLocale loc = Lang::locale();
    loc.setNumberOptions(QLocale::OmitGroupSeparator); // «1000000», а не «1 000 000» — вставляется куда угодно
    const QString shown = loc.toString(v, 'g', 12);
    // Enter/клик — скопировать результат (см. WinShell::launch, схема calc:).
    return {Item{QStringLiteral("= ") + shown, QStringLiteral("calc:") + shown, {}, QStringLiteral("calc:")}};
}

QList<Item> settings(const QString& query)
{
    QList<Item> out;
    const SearchWords::Query q = SearchWords::parse(query, false);
    for (const Page& p : kPages)
    {
        const QString ruName = QString::fromUtf8(p.name);
        const QString name = Lang::tr(ruName);
        // Каждое слово запроса — начало слова в названии или ключевых словах: «фон» не должен находить «микроФОН»
        const QString hay = SearchWords::normalize(name + QLatin1Char(' ') + ruName + QLatin1Char(' ') + QString::fromUtf8(p.keywords));
        const bool hit = name.contains(query, Qt::CaseInsensitive) || ruName.contains(query, Qt::CaseInsensitive)
                         || SearchWords::allStartWords(hay, q);
        if (hit)
            out.append({TXT("Параметры: ") + name, QString::fromLatin1(p.uri), {}, kSettingsIcon});
    }
    return out;
}

QList<Item> files(const QString& query)
{
    const QString home = QDir::toNativeSeparators(QDir::homePath());
    const QString files = QStringLiteral("search-ms:query=%1&crumb=location:%2")
                              .arg(QString::fromLatin1(QUrl::toPercentEncoding(query)),
                                   QString::fromLatin1(QUrl::toPercentEncoding(home)));
    return {Item{TXT("Файлы «%1» в Проводнике").arg(query), files, {}, QStringLiteral("C:/Windows/explorer.exe")}};
}

QList<Engine> engines()
{
    return {{"google", "Google", "https://www.google.com/search?q="},
            {"yandex", "Яндекс", "https://yandex.ru/search/?text="},
            {"bing", "Bing", "https://www.bing.com/search?q="},
            {"duckduckgo", "DuckDuckGo", "https://duckduckgo.com/?q="}};
}

bool validEngine(const QString& own)
{
    const QUrl u(QString(own).replace(QStringLiteral("%s"), QStringLiteral("x")), QUrl::StrictMode);
    return own.count(QStringLiteral("%s")) == 1 && u.isValid() && !u.host().isEmpty()
           && (u.scheme() == QLatin1String("https") || u.scheme() == QLatin1String("http"));
}

QString webUrl(const QString& engine, const QString& query)
{
    const QString q = QString::fromLatin1(QUrl::toPercentEncoding(query));
    if (validEngine(engine))
        return QString(engine).replace(QStringLiteral("%s"), q);
    const QList<Engine> all = engines();
    for (const Engine& e : all)
        if (engine == QLatin1String(e.id))
            return QString::fromLatin1(e.url) + q;
    return QString::fromLatin1(all.first().url) + q;
}

QString siteUrl(const QString& typed)
{
    QString s = typed.trimmed();
    if (!s.contains(QStringLiteral("%s")))
    {
        // Подставляем только после имени сайта и только целое слово: «latest» — не наш test
        const qsizetype from = s.indexOf(QLatin1Char('/'), s.indexOf(QStringLiteral("://")) + 3);
        static const QRegularExpression word(QStringLiteral("(?<![A-Za-z0-9])test(?![A-Za-z0-9])"), QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch m = from < 0 ? QRegularExpressionMatch() : word.match(s, from);
        if (m.hasMatch())
            s.replace(m.capturedStart(), m.capturedLength(), QStringLiteral("%s"));
    }
    return validEngine(s) && !s.contains(QLatin1Char(' ')) ? s : QString();
}

QString siteName(const QString& url)
{
    const QString host = QUrl(QString(url).replace(QStringLiteral("%s"), QStringLiteral("x"))).host();
    return host.startsWith(QLatin1String("www.")) ? host.mid(4) : host;
}

QList<Item> site(const QString& query)
{
    const QString s = query.trimmed();
    const qsizetype gap = s.indexOf(QLatin1Char(' '));
    if (gap < 0)
        return {};
    const QString word = s.left(gap).toLower(), rest = s.mid(gap + 1).trimmed();
    if (rest.isEmpty())
        return {};
    // Свои сайты — раньше готовых: одинаковое слово значит то, что выбрал человек
    for (const QString& e : std::as_const(Settings::get().searchSites))
    {
        const QString own = e.section(QLatin1Char(' '), 0, 0), url = e.section(QLatin1Char(' '), 1);
        const bool straight = own == word;
        if (own.isEmpty() || !validEngine(url) || (!straight && (word.size() < 4 || variants(word).value(1) != own)))
            continue;
        const QString what = straight ? rest : variants(rest).value(1, rest);
        return {Item{siteName(url) + QStringLiteral(": ") + what, webUrl(url, what), {}, WinShell::defaultBrowserExe()}};
    }
    const QString lang = Lang::locale().name().section(QLatin1Char('_'), 0, 0);
    struct Site
    {
        const char* words;
        const char* name;
        QString url;
    };
    const Site sites[] = {
        {"ютуб ютюб youtube yt", "YouTube", QStringLiteral("https://www.youtube.com/results?search_query=%s")},
        {"вики википедия wiki wikipedia", "Wikipedia", QStringLiteral("https://%1.wikipedia.org/w/index.php?search=%s").arg(lang)},
        {"карта карты maps map", "Google Maps", QStringLiteral("https://www.google.com/maps/search/%s")},
        {"перевод перевести translate", "Google Translate", QStringLiteral("https://translate.google.com/?sl=auto&tl=%1&text=%s").arg(lang)},
        {"картинки картинка фото images", "Google Images", QStringLiteral("https://www.google.com/search?udm=2&q=%s")}};
    // Набрали не в той раскладке: «нщгегиу сфеы» → «youtube cats». Короткое не узнаём: «yt» по-русски — это «не»
    const QString other = word.size() >= 4 ? variants(word).value(1) : QString();
    for (const Site& x : sites)
    {
        const QStringList words = QString::fromUtf8(x.words).split(QLatin1Char(' '));
        const bool straight = words.contains(word);
        if (!straight && !words.contains(other))
            continue;
        const QString what = straight ? rest : variants(rest).value(1, rest);
        return {Item{QString::fromUtf8(x.name) + QStringLiteral(": ") + what, webUrl(x.url, what), {}, WinShell::defaultBrowserExe()}};
    }
    return {};
}

QList<Item> web(const QString& query)
{
    const QString url = webUrl(Settings::get().searchEngine, query);
    return site(query) + QList<Item>{Item{TXT("«%1» в интернете").arg(query), url, {}, WinShell::defaultBrowserExe()}};
}

QList<Item> tail(const QString& query)
{
    return files(query) + web(query);
}

Arranged arrange(QList<Item> apps, QList<Item> settings, const QList<Item>& calc, const QList<Item>& files,
                 QList<Item> web, QList<Item> projects, const QList<Item>& commands, bool commandsTop, const QList<Item>& docs, const QList<Item>& windows,
                 const QList<Item>& guesses, const QList<Item>& rows)
{
    Arranged out;
    auto add = [&](Kind kind, Kind origin, const QList<Item>& part) {
        if (part.isEmpty())
            return;
        out.sections.append({kind, origin, int(out.items.size()), int(part.size())});
        out.items += part;
    };
    add(Kind::Calc, Kind::Calc, calc);
    // Лучшее совпадение: первое приложение, а если приложений нет — первая страница «Параметров» (калькулятор — уже сам по себе итог)
    const bool named = calc.isEmpty() && apps.isEmpty() && web.size() > 1; // сайт назван первым словом: «ютуб котики» — выше похожих команд
    const bool answer = !calc.isEmpty() || named || (commandsTop && !commands.isEmpty());
    if (named)
        add(Kind::Best, Kind::Web, {web.takeFirst()});
    if (commandsTop)
        add(Kind::Commands, Kind::Commands, commands);
    if (!answer && !apps.isEmpty())
        add(Kind::Best, Kind::Apps, {apps.takeFirst()});
    else if (!answer && windows.isEmpty() && !projects.isEmpty()) // открытое окно важнее: оно и встанет первым
        add(Kind::Best, Kind::Projects, {projects.takeFirst()});
    else if (!answer && windows.isEmpty() && !settings.isEmpty())
        add(Kind::Best, Kind::Settings, {settings.takeFirst()});
    add(Kind::Windows, Kind::Windows, windows);
    add(Kind::Apps, Kind::Apps, apps);
    add(Kind::Projects, Kind::Projects, projects);
    if (!commandsTop)
        add(Kind::Commands, Kind::Commands, commands);
    add(Kind::Rows, Kind::Rows, rows);
    add(Kind::Settings, Kind::Settings, settings);
    add(Kind::Docs, Kind::Docs, docs);
    add(Kind::Guess, Kind::Guess, guesses); // догадка по опечатке — отдельно и ниже всего настоящего
    add(Kind::Files, Kind::Files, files);
    add(Kind::Web, Kind::Web, web);
    return out;
}

Arranged arrangeFiles(const QList<Item>& projects, const QList<Item>& docs, const QList<Item>& files)
{
    Arranged out;
    for (const auto& [kind, part] : {std::pair{Kind::Projects, &projects}, {Kind::Docs, &docs}, {Kind::Files, &files}})
        if (!part->isEmpty())
        {
            out.sections.append({kind, kind, int(out.items.size()), int(part->size())});
            out.items += *part;
        }
    return out;
}

int scopeOf(Kind origin)
{
    switch (origin)
    {
    case Kind::Apps:     return 1;
    case Kind::Settings:
    case Kind::Rows:     return 2;
    case Kind::Projects:
    case Kind::Docs:
    case Kind::Files:    return 3;
    default:             return 0;
    }
}

int scopeOfItem(const Arranged& a, int item)
{
    for (const Section& s : a.sections)
        if (item >= s.first && item < s.first + s.count)
            return scopeOf(s.origin);
    return 0;
}

int foundIn(const Arranged& a, int scope)
{
    int n = 0;
    for (const Section& s : a.sections)
        if (s.kind != Kind::Files && s.kind != Kind::Web && s.kind != Kind::Guess && (scope == 0 || scopeOf(s.origin) == scope))
            n += s.count;
    return n;
}

int found(const Arranged& a)
{
    return foundIn(a, 0);
}

int firstChoice(const Arranged& a)
{
    for (const Section& s : a.sections)
        if (s.kind != Kind::Guess)
            return s.first;
    return 0;
}

int linksStart(const Arranged& a)
{
    for (const Section& s : a.sections)
        if (s.kind == Kind::Files || s.kind == Kind::Web)
            return s.first;
    return -1;
}

int scopeStart(const Arranged& a, int scope)
{
    if (scope <= 0)
        return a.items.isEmpty() ? -1 : 0;
    for (const Section& s : a.sections)
        if (scopeOf(s.origin) == scope)
            return s.first;
    return -1;
}
}
