#include "Cities.h"
#include "Lang.h"

#include <QHash>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>
#include <algorithm>

namespace Cities
{
    const QList<City>& all()
    {
        // Первый город пояса — его подпись по умолчанию
        static const QList<City> list{
            {"Москва", "Moscow", "Europe/Moscow"}, {"Санкт-Петербург", "Saint Petersburg", "Europe/Moscow"},
            {"Казань", "Kazan", "Europe/Moscow"}, {"Нижний Новгород", "Nizhny Novgorod", "Europe/Moscow"},
            {"Краснодар", "Krasnodar", "Europe/Moscow"}, {"Сочи", "Sochi", "Europe/Moscow"},
            {"Калининград", "Kaliningrad", "Europe/Kaliningrad"}, {"Самара", "Samara", "Europe/Samara"},
            {"Екатеринбург", "Yekaterinburg", "Asia/Yekaterinburg"}, {"Челябинск", "Chelyabinsk", "Asia/Yekaterinburg"},
            {"Уфа", "Ufa", "Asia/Yekaterinburg"}, {"Пермь", "Perm", "Asia/Yekaterinburg"}, {"Тюмень", "Tyumen", "Asia/Yekaterinburg"},
            {"Омск", "Omsk", "Asia/Omsk"}, {"Новосибирск", "Novosibirsk", "Asia/Novosibirsk"}, {"Томск", "Tomsk", "Asia/Tomsk"},
            {"Красноярск", "Krasnoyarsk", "Asia/Krasnoyarsk"}, {"Иркутск", "Irkutsk", "Asia/Irkutsk"},
            {"Якутск", "Yakutsk", "Asia/Yakutsk"}, {"Благовещенск", "Blagoveshchensk", "Asia/Yakutsk"}, {"Владивосток", "Vladivostok", "Asia/Vladivostok"},
            {"Магадан", "Magadan", "Asia/Magadan"}, {"Петропавловск-Камчатский", "Petropavlovsk-Kamchatsky", "Asia/Kamchatka"},
            {"Минск", "Minsk", "Europe/Minsk"}, {"Киев", "Kyiv", "Europe/Kyiv"}, {"Кишинёв", "Chisinau", "Europe/Chisinau"},
            {"Тбилиси", "Tbilisi", "Asia/Tbilisi"}, {"Батуми", "Batumi", "Asia/Tbilisi"}, {"Ереван", "Yerevan", "Asia/Yerevan"},
            {"Баку", "Baku", "Asia/Baku"}, {"Алматы", "Almaty", "Asia/Almaty"}, {"Астана", "Astana", "Asia/Almaty"},
            {"Ташкент", "Tashkent", "Asia/Tashkent"}, {"Бишкек", "Bishkek", "Asia/Bishkek"}, {"Душанбе", "Dushanbe", "Asia/Dushanbe"},
            {"Лондон", "London", "Europe/London"}, {"Дублин", "Dublin", "Europe/Dublin"}, {"Лиссабон", "Lisbon", "Europe/Lisbon"},
            {"Мадрид", "Madrid", "Europe/Madrid"}, {"Барселона", "Barcelona", "Europe/Madrid"}, {"Париж", "Paris", "Europe/Paris"},
            {"Брюссель", "Brussels", "Europe/Brussels"}, {"Амстердам", "Amsterdam", "Europe/Amsterdam"},
            {"Берлин", "Berlin", "Europe/Berlin"}, {"Мюнхен", "Munich", "Europe/Berlin"}, {"Цюрих", "Zurich", "Europe/Zurich"},
            {"Вена", "Vienna", "Europe/Vienna"}, {"Прага", "Prague", "Europe/Prague"}, {"Варшава", "Warsaw", "Europe/Warsaw"},
            {"Будапешт", "Budapest", "Europe/Budapest"}, {"Рим", "Rome", "Europe/Rome"}, {"Милан", "Milan", "Europe/Rome"},
            {"Белград", "Belgrade", "Europe/Belgrade"}, {"Тиват", "Tivat", "Europe/Podgorica"}, {"Афины", "Athens", "Europe/Athens"},
            {"София", "Sofia", "Europe/Sofia"}, {"Бухарест", "Bucharest", "Europe/Bucharest"}, {"Стокгольм", "Stockholm", "Europe/Stockholm"},
            {"Осло", "Oslo", "Europe/Oslo"}, {"Копенгаген", "Copenhagen", "Europe/Copenhagen"}, {"Хельсинки", "Helsinki", "Europe/Helsinki"},
            {"Таллин", "Tallinn", "Europe/Tallinn"}, {"Рига", "Riga", "Europe/Riga"}, {"Вильнюс", "Vilnius", "Europe/Vilnius"},
            {"Стамбул", "Istanbul", "Europe/Istanbul"}, {"Анталья", "Antalya", "Europe/Istanbul"}, {"Лимасол", "Limassol", "Asia/Nicosia"},
            {"Тель-Авив", "Tel Aviv", "Asia/Jerusalem"}, {"Дубай", "Dubai", "Asia/Dubai"}, {"Абу-Даби", "Abu Dhabi", "Asia/Dubai"},
            {"Доха", "Doha", "Asia/Qatar"}, {"Эр-Рияд", "Riyadh", "Asia/Riyadh"}, {"Каир", "Cairo", "Africa/Cairo"},
            {"Касабланка", "Casablanca", "Africa/Casablanca"}, {"Найроби", "Nairobi", "Africa/Nairobi"},
            {"Кейптаун", "Cape Town", "Africa/Johannesburg"},
            {"Дели", "Delhi", "Asia/Kolkata"}, {"Мумбаи", "Mumbai", "Asia/Kolkata"}, {"Гоа", "Goa", "Asia/Kolkata"},
            {"Катманду", "Kathmandu", "Asia/Kathmandu"}, {"Коломбо", "Colombo", "Asia/Colombo"}, {"Мальдивы", "Maldives", "Indian/Maldives"},
            {"Бангкок", "Bangkok", "Asia/Bangkok"}, {"Пхукет", "Phuket", "Asia/Bangkok"}, {"Паттайя", "Pattaya", "Asia/Bangkok"},
            {"Самуи", "Koh Samui", "Asia/Bangkok"}, {"Ханой", "Hanoi", "Asia/Bangkok"}, {"Нячанг", "Nha Trang", "Asia/Bangkok"},
            {"Куала-Лумпур", "Kuala Lumpur", "Asia/Kuala_Lumpur"}, {"Сингапур", "Singapore", "Asia/Singapore"},
            {"Бали", "Bali", "Asia/Makassar"}, {"Джакарта", "Jakarta", "Asia/Jakarta"}, {"Манила", "Manila", "Asia/Manila"},
            {"Гонконг", "Hong Kong", "Asia/Hong_Kong"}, {"Пекин", "Beijing", "Asia/Shanghai"}, {"Шанхай", "Shanghai", "Asia/Shanghai"},
            {"Тайбэй", "Taipei", "Asia/Taipei"}, {"Сеул", "Seoul", "Asia/Seoul"}, {"Токио", "Tokyo", "Asia/Tokyo"},
            {"Сидней", "Sydney", "Australia/Sydney"}, {"Мельбурн", "Melbourne", "Australia/Melbourne"},
            {"Окленд", "Auckland", "Pacific/Auckland"},
            {"Нью-Йорк", "New York", "America/New_York"}, {"Вашингтон", "Washington", "America/New_York"},
            {"Майами", "Miami", "America/New_York"}, {"Торонто", "Toronto", "America/Toronto"}, {"Чикаго", "Chicago", "America/Chicago"},
            {"Денвер", "Denver", "America/Denver"}, {"Лос-Анджелес", "Los Angeles", "America/Los_Angeles"},
            {"Сан-Франциско", "San Francisco", "America/Los_Angeles"}, {"Сиэтл", "Seattle", "America/Los_Angeles"},
            {"Ванкувер", "Vancouver", "America/Vancouver"}, {"Гонолулу", "Honolulu", "Pacific/Honolulu"},
            {"Мехико", "Mexico City", "America/Mexico_City"}, {"Канкун", "Cancun", "America/Cancun"}, {"Гавана", "Havana", "America/Havana"},
            {"Богота", "Bogota", "America/Bogota"}, {"Лима", "Lima", "America/Lima"},
            {"Буэнос-Айрес", "Buenos Aires", "America/Argentina/Buenos_Aires"},
            {"Сан-Паулу", "Sao Paulo", "America/Sao_Paulo"}, {"Рио-де-Жанейро", "Rio de Janeiro", "America/Sao_Paulo"},
        };
        return list;
    }

    namespace
    {
        bool cyrillic() { return Lang::current().startsWith(QLatin1String("ru")) || Lang::current().startsWith(QLatin1String("uk")); }
        // Китайское и японское названия крупных городов; через «|» — другие написания, показывается первое.
        // Без них 东京 нашёлся бы только через интернет, а там это деревня в Китае
        struct EastAsian
        {
            const char* zh;
            const char* ja;
        };
        const EastAsian* eastAsian(const City& c)
        {
            static const QHash<QByteArray, EastAsian> names{
                {"Moscow", {"莫斯科", "モスクワ"}},
                {"Saint Petersburg", {"圣彼得堡|聖彼得堡", "サンクトペテルブルク"}},
                {"Kazan", {"喀山", "カザン"}},
                {"Sochi", {"索契", "ソチ"}},
                {"Yekaterinburg", {"叶卡捷琳堡", "エカテリンブルク"}},
                {"Novosibirsk", {"新西伯利亚", "ノヴォシビルスク"}},
                {"Irkutsk", {"伊尔库茨克", "イルクーツク"}},
                {"Blagoveshchensk", {"布拉戈维申斯克|海兰泡", "ブラゴヴェシチェンスク"}},
                {"Vladivostok", {"符拉迪沃斯托克|海参崴", "ウラジオストク"}},
                {"Minsk", {"明斯克", "ミンスク"}},
                {"Kyiv", {"基辅", "キーウ|キエフ"}},
                {"Tbilisi", {"第比利斯", "トビリシ"}},
                {"Yerevan", {"埃里温", "エレバン"}},
                {"Baku", {"巴库", "バクー"}},
                {"Almaty", {"阿拉木图", "アルマトイ"}},
                {"Astana", {"阿斯塔纳", "アスタナ"}},
                {"Tashkent", {"塔什干", "タシュケント"}},
                {"London", {"伦敦|倫敦", "ロンドン"}},
                {"Dublin", {"都柏林", "ダブリン"}},
                {"Lisbon", {"里斯本", "リスボン"}},
                {"Madrid", {"马德里|馬德里", "マドリード"}},
                {"Barcelona", {"巴塞罗那|巴塞隆納", "バルセロナ"}},
                {"Paris", {"巴黎", "パリ"}},
                {"Brussels", {"布鲁塞尔", "ブリュッセル"}},
                {"Amsterdam", {"阿姆斯特丹", "アムステルダム"}},
                {"Berlin", {"柏林", "ベルリン"}},
                {"Munich", {"慕尼黑", "ミュンヘン"}},
                {"Zurich", {"苏黎世|蘇黎世", "チューリッヒ"}},
                {"Vienna", {"维也纳|維也納", "ウィーン"}},
                {"Prague", {"布拉格", "プラハ"}},
                {"Warsaw", {"华沙|華沙", "ワルシャワ"}},
                {"Budapest", {"布达佩斯", "ブダペスト"}},
                {"Rome", {"罗马|羅馬", "ローマ"}},
                {"Milan", {"米兰|米蘭", "ミラノ"}},
                {"Belgrade", {"贝尔格莱德", "ベオグラード"}},
                {"Athens", {"雅典", "アテネ"}},
                {"Sofia", {"索非亚", "ソフィア"}},
                {"Bucharest", {"布加勒斯特", "ブカレスト"}},
                {"Stockholm", {"斯德哥尔摩", "ストックホルム"}},
                {"Oslo", {"奥斯陆", "オスロ"}},
                {"Copenhagen", {"哥本哈根", "コペンハーゲン"}},
                {"Helsinki", {"赫尔辛基", "ヘルシンキ"}},
                {"Tallinn", {"塔林", "タリン"}},
                {"Riga", {"里加", "リガ"}},
                {"Vilnius", {"维尔纽斯", "ヴィリニュス"}},
                {"Istanbul", {"伊斯坦布尔|伊斯坦堡", "イスタンブール"}},
                {"Antalya", {"安塔利亚", "アンタルヤ"}},
                {"Tel Aviv", {"特拉维夫", "テルアビブ"}},
                {"Dubai", {"迪拜|杜拜", "ドバイ"}},
                {"Abu Dhabi", {"阿布扎比", "アブダビ"}},
                {"Doha", {"多哈", "ドーハ"}},
                {"Riyadh", {"利雅得", "リヤド"}},
                {"Cairo", {"开罗|開羅", "カイロ"}},
                {"Casablanca", {"卡萨布兰卡", "カサブランカ"}},
                {"Nairobi", {"内罗毕", "ナイロビ"}},
                {"Cape Town", {"开普敦|開普敦", "ケープタウン"}},
                {"Delhi", {"德里", "デリー"}},
                {"Mumbai", {"孟买|孟買", "ムンバイ"}},
                {"Goa", {"果阿", "ゴア"}},
                {"Kathmandu", {"加德满都", "カトマンズ"}},
                {"Colombo", {"科伦坡", "コロンボ"}},
                {"Maldives", {"马尔代夫", "モルディブ"}},
                {"Bangkok", {"曼谷", "バンコク"}},
                {"Phuket", {"普吉岛|普吉|普吉島", "プーケット"}},
                {"Pattaya", {"芭提雅|帕塔亚", "パタヤ"}},
                {"Koh Samui", {"苏梅岛", "サムイ島"}},
                {"Hanoi", {"河内|河內", "ハノイ"}},
                {"Nha Trang", {"芽庄", "ニャチャン"}},
                {"Kuala Lumpur", {"吉隆坡", "クアラルンプール"}},
                {"Singapore", {"新加坡", "シンガポール"}},
                {"Bali", {"巴厘岛|峇里島", "バリ島"}},
                {"Jakarta", {"雅加达|雅加達", "ジャカルタ"}},
                {"Manila", {"马尼拉|馬尼拉", "マニラ"}},
                {"Hong Kong", {"香港", "香港"}},
                {"Beijing", {"北京", "北京"}},
                {"Shanghai", {"上海", "上海"}},
                {"Taipei", {"台北|臺北", "台北"}},
                {"Seoul", {"首尔|首爾", "ソウル"}},
                {"Tokyo", {"东京", "東京|東京都"}},
                {"Sydney", {"悉尼|雪梨", "シドニー"}},
                {"Melbourne", {"墨尔本|墨爾本", "メルボルン"}},
                {"Auckland", {"奥克兰|奧克蘭", "オークランド"}},
                {"New York", {"纽约|紐約", "ニューヨーク"}},
                {"Washington", {"华盛顿|華盛頓", "ワシントン"}},
                {"Miami", {"迈阿密|邁阿密", "マイアミ"}},
                {"Toronto", {"多伦多|多倫多", "トロント"}},
                {"Chicago", {"芝加哥", "シカゴ"}},
                {"Denver", {"丹佛", "デンバー"}},
                {"Los Angeles", {"洛杉矶|洛杉磯", "ロサンゼルス"}},
                {"San Francisco", {"旧金山|舊金山", "サンフランシスコ"}},
                {"Seattle", {"西雅图|西雅圖", "シアトル"}},
                {"Vancouver", {"温哥华|溫哥華", "バンクーバー"}},
                {"Honolulu", {"檀香山|火奴鲁鲁", "ホノルル"}},
                {"Mexico City", {"墨西哥城", "メキシコシティ"}},
                {"Cancun", {"坎昆", "カンクン"}},
                {"Havana", {"哈瓦那", "ハバナ"}},
                {"Bogota", {"波哥大", "ボゴタ"}},
                {"Lima", {"利马", "リマ"}},
                {"Buenos Aires", {"布宜诺斯艾利斯", "ブエノスアイレス"}},
                {"Sao Paulo", {"圣保罗", "サンパウロ"}},
                {"Rio de Janeiro", {"里约热内卢", "リオデジャネイロ"}},
            };
            const auto it = names.constFind(QByteArray::fromRawData(c.en, qstrlen(c.en)));
            return it == names.cend() ? nullptr : &*it;
        }
        QString localName(const City& c)
        {
            const bool zh = Lang::current().startsWith(QLatin1String("zh")), ja = Lang::current().startsWith(QLatin1String("ja"));
            if (zh || ja)
                if (const EastAsian* e = eastAsian(c))
                    return QString::fromUtf8(zh ? e->zh : e->ja).section(QLatin1Char('|'), 0, 0);
            return QString::fromUtf8(cyrillic() ? c.ru : c.en);
        }
        QStringList allNames(const City& c)
        {
            QStringList out{QString::fromUtf8(c.ru), QString::fromUtf8(c.en)};
            if (const EastAsian* e = eastAsian(c))
                out << QString::fromUtf8(e->zh).split(QLatin1Char('|')) << QString::fromUtf8(e->ja).split(QLatin1Char('|'));
            return out;
        }
        QString lastPart(const QString& zone) { return zone.section(QLatin1Char('/'), -1).replace(QLatin1Char('_'), QLatin1Char(' ')); }
        QString fold(QString s)
        {
            s = s.toLower();
            s.replace(QChar(0x0451), QChar(0x0435)); // ё → е
            s.replace(QLatin1Char('-'), QLatin1Char(' '));
            s.replace(QLatin1Char('_'), QLatin1Char(' '));
            return s.simplified();
        }
        // Однофамильцы (Москва в Айдахо, 普吉 в Тибете) — не город словаря: время должно совпадать
        const City* byName(const QString& name, const QString& zone)
        {
            static const QHash<QString, const City*> index = [] {
                QHash<QString, const City*> h;
                for (const City& c : all())
                    for (const QString& n : allNames(c))
                        if (const QString key = fold(n); !h.contains(key))
                            h.insert(key, &c);
                return h;
            }();
            const City* c = index.value(fold(name));
            if (!c || zone == QLatin1String(c->zone))
                return c;
            const QDateTime now = QDateTime::currentDateTimeUtc();
            return QTimeZone(zone.toUtf8()).offsetFromUtc(now) == QTimeZone(QByteArray(c->zone)).offsetFromUtc(now) ? c : nullptr;
        }
        QString zoneTitle(const QString& zone)
        {
            const QByteArray z = zone.toLatin1();
            for (const City& c : all())
                if (z == c.zone)
                    return localName(c);
            return lastPart(zone);
        }
        // 0 — с начала названия (или слова в нём), 1 — внутри, -1 — не найдено
        int rank(const QString& q, const QString& text)
        {
            if (q.isEmpty() || text.startsWith(q) || text.contains(QLatin1Char(' ') + q))
                return 0;
            return text.contains(q) ? 1 : -1;
        }
    }

    QString zoneOf(const QString& entry) { return entry.section(QLatin1Char('|'), 0, 0); }
    QString customOf(const QString& entry) { return entry.section(QLatin1Char('|'), 1).simplified().left(NameMax); }

    QString title(const QString& entry)
    {
        const QString custom = customOf(entry);
        if (custom.isEmpty())
            return zoneTitle(zoneOf(entry));
        const City* c = byName(custom, zoneOf(entry));
        return c ? localName(*c) : custom;
    }

    QString make(const QString& zone, const QString& name)
    {
        QString n = QString(name).remove(QLatin1Char('|')).simplified().left(NameMax);
        if (const City* c = byName(n, zone)) // в файл — латиницей: язык меню могут сменить
            n = QString::fromUtf8(c->en);
        if (n.isEmpty() || title(zone + QLatin1Char('|') + n) == zoneTitle(zone))
            return zone;
        return zone + QLatin1Char('|') + n;
    }

    QStringList fromList(const QStringList& raw, const QStringList& fallback)
    {
        QStringList out;
        QSet<QString> seen;
        for (const QString& e : raw)
        {
            const QString zone = zoneOf(e);
            if (out.size() >= Max || zone.isEmpty() || zone.size() > 64 || !QTimeZone::isTimeZoneIdAvailable(zone.toUtf8()))
                continue;
            const QString custom = customOf(e);
            const QString entry = custom.isEmpty() ? zone : zone + QLatin1Char('|') + custom;
            const QString key = zone + QLatin1Char('|') + title(entry);
            if (seen.contains(key))
                continue;
            seen.insert(key);
            out.append(entry);
        }
        return out.isEmpty() && !raw.isEmpty() ? fallback : out;
    }

    QString utcText(const QString& zone, const QDateTime& at)
    {
        const int min = QTimeZone(zone.toUtf8()).offsetFromUtc(at) / 60;
        QString utc = QStringLiteral("UTC%1%2").arg(min < 0 ? QStringLiteral("−") : QStringLiteral("+")).arg(qAbs(min) / 60);
        if (min % 60)
            utc += QStringLiteral(":%1").arg(qAbs(min) % 60, 2, 10, QLatin1Char('0'));
        return utc;
    }

    QList<Hit> search(const QString& query)
    {
        const QString q = fold(query);
        struct Found
        {
            int rank;
            QString sort;
            Hit hit;
        };
        QList<Found> found;
        QSet<QByteArray> known;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        for (const City& c : all())
        {
            const QString zone = QString::fromLatin1(c.zone);
            if (!QTimeZone::isTimeZoneIdAvailable(c.zone))
                continue;
            known.insert(c.zone);
            const QString en = QString::fromUtf8(c.en);
            int r = -1;
            for (const QString& name : allNames(c))
                if (const int k = rank(q, fold(name)); k >= 0 && (r < 0 || k < r))
                    r = k;
            if (r < 0 && fold(zone).contains(q))
                r = 2;
            if (r < 0)
                continue;
            const QString name = localName(c);
            const QString label = (name != en ? name + QStringLiteral(" (") + en + QLatin1Char(')') : name) + QStringLiteral(" · ") + utcText(zone, now);
            found.append({r, name, {make(zone, en), label}});
        }
        for (const QByteArray& raw : QTimeZone::availableTimeZoneIds())
        {
            if (!raw.contains('/') || raw.startsWith("Etc/") || known.contains(raw))
                continue;
            const QString zone = QString::fromLatin1(raw);
            const int r = rank(q, fold(lastPart(zone)));
            if (r < 0 && !fold(zone).contains(q))
                continue;
            // остальные пояса — после городов словаря
            found.append({3 + (r < 0 ? 2 : r), lastPart(zone), {zone, lastPart(zone) + QStringLiteral(" (") + zone.section(QLatin1Char('/'), 0, -2) + QStringLiteral(") · ") + utcText(zone, now)}});
        }
        std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
            return a.rank != b.rank ? a.rank < b.rank : QString::localeAwareCompare(a.sort, b.sort) < 0;
        });
        QList<Hit> out;
        QSet<QString> labels;
        for (const Found& f : std::as_const(found))
            if (!labels.contains(f.hit.label)) // старое и новое имя одного пояса
            {
                labels.insert(f.hit.label);
                out.append(f.hit);
            }
        return out;
    }

    GeoPlan geoPlan(const QString& query, const QString& menuLang)
    {
        const QString q = query.simplified().left(64);
        bool han = false, kana = false;
        QString lang; // язык по письменности; пусто — латиница
        for (const QChar ch : q)
            switch (ch.script())
            {
            case QChar::Script_Han: han = true; break;
            case QChar::Script_Hiragana:
            case QChar::Script_Katakana: kana = true; break;
            case QChar::Script_Hangul: lang = QStringLiteral("ko"); break;
            case QChar::Script_Cyrillic: lang = QStringLiteral("ru"); break;
            case QChar::Script_Arabic: lang = QStringLiteral("ar"); break;
            case QChar::Script_Hebrew: lang = QStringLiteral("he"); break;
            case QChar::Script_Greek: lang = QStringLiteral("el"); break;
            case QChar::Script_Thai: lang = QStringLiteral("th"); break;
            case QChar::Script_Devanagari: lang = QStringLiteral("hi"); break;
            default: break;
            }
        GeoPlan out;
        if (q.size() < (han ? 1 : 2))
            return out;
        const QString ja = QStringLiteral("ja"), zh = QStringLiteral("zh");
        if (han && !kana)
        {
            // Города Японии записаны с «市»: 大阪 не находится, 大阪市 — находится
            const bool full = QStringLiteral("市都府県县縣省区區").contains(q.back());
            const QString city = full ? q : q + QChar(0x5E02);
            out.all = true;
            for (const QString& l : menuLang == ja ? QStringList{ja, zh} : QStringList{zh, ja})
            {
                out.queries.append({l == ja ? city : q, l});
                if (!full)
                    out.queries.append({l == ja ? q : city, l});
            }
            return out;
        }
        if (kana)
            lang = ja;
        if (lang.isEmpty())
            out.queries = {{q, menuLang}, {q, QStringLiteral("en")}};
        else if (lang == QLatin1String("ru"))
            out.queries = menuLang == QLatin1String("uk") ? QList<GeoQuery>{{q, menuLang}, {q, lang}} : QList<GeoQuery>{{q, lang}, {q, QStringLiteral("uk")}};
        else
            out.queries = {{q, lang}};
        if (lang == QLatin1String("ko")) // 서울 → 서울특별시, 부산 → 부산광역시
        {
            out.all = true;
            out.queries.prepend({q + QStringLiteral("광역시"), lang});
            out.queries.prepend({q + QStringLiteral("특별시"), lang});
        }
        if (out.queries.size() == 2 && out.queries[0].lang == out.queries[1].lang)
            out.queries.removeLast();
        return out;
    }

    QList<Hit> fromGeo(const QByteArray& json)
    {
        QList<Hit> out;
        QSet<QString> seen;
        const QJsonArray results = QJsonDocument::fromJson(json).object().value(QLatin1String("results")).toArray();
        for (const QJsonValue& v : results)
        {
            const QJsonObject o = v.toObject();
            const auto text = [&o](const char* key) { return o.value(QLatin1String(key)).toString().simplified().left(64); };
            const QString name = text("name");
            QString zone = text("timezone");
            if (zone == QLatin1String("Europe/Kyiv") && !QTimeZone::isTimeZoneIdAvailable("Europe/Kyiv")) // новое имя есть не во всех базах
                zone = QStringLiteral("Europe/Kiev");
            if (name.isEmpty() || zone.isEmpty() || !QTimeZone::isTimeZoneIdAvailable(zone.toUtf8()))
                continue;
            const QString entry = make(zone, name);
            if (seen.contains(entry))
                continue;
            seen.insert(entry);
            QStringList where;
            for (const QString& part : {text("admin1"), text("country")})
                if (!part.isEmpty() && part != name && !where.contains(part))
                    where << part;
            out.append({entry, name + (where.isEmpty() ? QString() : QStringLiteral(" (") + where.join(QStringLiteral(", ")) + QLatin1Char(')')) + QStringLiteral(" · ") + utcText(zone)});
        }
        return out;
    }

    QString diffText(const QString& entry, const QDateTime& now)
{
    const QDateTime there = now.toTimeZone(QTimeZone(zoneOf(entry).toLatin1()));
    const int min = (there.offsetFromUtc() - now.offsetFromUtc()) / 60;
    if (min == 0)
        return TXT("время как у вас");
    QStringList span;
    if (qAbs(min) >= 60)
        span << TXT("%1 ч").arg(qAbs(min) / 60);
    if (min % 60)
        span << TXT("%1 мин").arg(qAbs(min) % 60);
    return (min > 0 ? TXT("на %1 больше") : TXT("на %1 меньше")).arg(span.join(QLatin1Char(' ')));
}

QStringList selfTest()
    {
        QStringList bad;
        const auto check = [&bad](bool ok, const QString& what) {
            if (!ok)
                bad << QStringLiteral("города: ") + what;
        };
        for (const City& c : all())
            check(QTimeZone::isTimeZoneIdAvailable(c.zone), QStringLiteral("нет пояса ") + QLatin1String(c.zone));
        const auto first = [](const char* q) {
            const QList<Hit> h = search(QString::fromUtf8(q));
            return h.isEmpty() ? QString() : h.first().entry;
        };
        const QString phuket = QStringLiteral("Asia/Bangkok|Phuket");
        check(first("Пхукет") == phuket, QStringLiteral("«Пхукет»: ") + first("Пхукет"));
        check(first("phuket") == phuket, QStringLiteral("«phuket»"));
        check(first("пхук") == phuket, QStringLiteral("по началу слова"));
        check(first("москва") == QLatin1String("Europe/Moscow"), QStringLiteral("«москва»: ") + first("москва"));
        check(first("MOSCOW") == QLatin1String("Europe/Moscow"), QStringLiteral("регистр"));
        check(first("бангкок") == QLatin1String("Asia/Bangkok"), QStringLiteral("«бангкок»: город пояса — без названия"));
        check(first("нью йорк") == QLatin1String("America/New_York"), QStringLiteral("дефис в названии"));
        check(first("кишинев") == QLatin1String("Europe/Chisinau"), QStringLiteral("ё и е"));
        check(first("东京") == QLatin1String("Asia/Tokyo") && first("東京") == QLatin1String("Asia/Tokyo") && first("モスクワ") == QLatin1String("Europe/Moscow")
                  && first("普吉") == phuket && make(QStringLiteral("Asia/Bangkok"), QStringLiteral("プーケット")) == phuket,
              QStringLiteral("по-китайски и по-японски: ") + first("东京"));
        check(make(QStringLiteral("Asia/Shanghai"), QStringLiteral("普吉")) == QStringLiteral("Asia/Shanghai|普吉") && title(QStringLiteral("Asia/Shanghai|普吉")) == QStringLiteral("普吉")
                  && title(QStringLiteral("Asia/Ho_Chi_Minh|Nha Trang")) == title(QStringLiteral("Asia/Bangkok|Nha Trang")),
              QStringLiteral("однофамильцы"));
        check(search(QStringLiteral("zzzzqq")).isEmpty(), QStringLiteral("мусор ничего не находит"));
        check(!search(QString()).isEmpty() && search(QStringLiteral("Ushuaia")).size() >= 1, QStringLiteral("пояса вне словаря"));
        check(title(phuket) == (cyrillic() ? QStringLiteral("Пхукет") : QStringLiteral("Phuket")), QStringLiteral("подпись Пхукета: ") + title(phuket));
        check(title(QStringLiteral("Asia/Bangkok|Дача")) == QStringLiteral("Дача"), QStringLiteral("своё название"));
        check(title(QStringLiteral("America/Argentina/Ushuaia")) == QStringLiteral("Ushuaia"), QStringLiteral("подпись вне словаря"));
        check(make(QStringLiteral("Europe/Moscow"), QStringLiteral("Москва")) == QLatin1String("Europe/Moscow")
                  && make(QStringLiteral("Asia/Bangkok"), QStringLiteral(" Пхукет ")) == phuket
                  && make(QStringLiteral("Asia/Bangkok"), QStringLiteral("a|b")) == QLatin1String("Asia/Bangkok|ab"),
              QStringLiteral("запись из названия"));
        const auto plan = [](const char* q, const char* lang) {
            QStringList l;
            for (const GeoQuery& g : geoPlan(QString::fromUtf8(q), QLatin1String(lang)).queries)
                l << g.lang + QLatin1Char(':') + g.name;
            return l.join(QLatin1Char(' '));
        };
        check(plan("大阪", "ja") == QStringLiteral("ja:大阪市 ja:大阪 zh:大阪 zh:大阪市") && plan("莫斯科", "zh").startsWith(QStringLiteral("zh:莫斯科 "))
                  && plan("東京都", "ja") == QStringLiteral("ja:東京都 zh:東京都"),
              QStringLiteral("запрос иероглифами: ") + plan("大阪", "ja"));
        check(plan("モスクワ", "ru") == QStringLiteral("ja:モスクワ") && plan("Москва", "zh") == QStringLiteral("ru:Москва uk:Москва")
                  && plan("Львів", "uk") == QStringLiteral("uk:Львів ru:Львів") && plan("München", "de") == QStringLiteral("de:München en:München")
                  && plan("Paris", "en") == QLatin1String("en:Paris") && plan("P", "en").isEmpty(),
              QStringLiteral("запрос на другом языке"));
        const QList<Hit> geo = fromGeo(QByteArrayLiteral(R"({"results":[
            {"name":"Челябинск","admin1":"Челябинская Область","country":"Россия","timezone":"Asia/Yekaterinburg"},
            {"name":"Заречный","admin1":"Свердловская Область","country":"Россия","timezone":"Asia/Yekaterinburg"},
            {"name":"Заречный","country":"Россия","timezone":"Asia/Yekaterinburg"},
            {"name":"Киев","timezone":"Europe/Kyiv"},{"name":"Чужой","timezone":"Mars/Base"},{"name":"","timezone":"Asia/Tokyo"},{"timezone":5}]})"));
        check(geo.size() == 3 && geo.value(0).entry == QLatin1String("Asia/Yekaterinburg|Chelyabinsk") && geo.value(1).entry == QStringLiteral("Asia/Yekaterinburg|Заречный")
                  && geo.value(1).label == QStringLiteral("Заречный (Свердловская Область, Россия) · UTC+5"),
              QStringLiteral("города из интернета: %1, ").arg(geo.size()) + geo.value(1).label);
        check(fromGeo("{}").isEmpty() && fromGeo("<html>").isEmpty(), QStringLiteral("пустой и чужой ответ"));
        const QStringList fb{QStringLiteral("Europe/London")};
        check(fromList({phuket, QStringLiteral("мусор"), QString(), QStringLiteral("Asia/Bangkok"), phuket, QStringLiteral("Europe/Moscow")}, fb)
                  == QStringList({phuket, QStringLiteral("Asia/Bangkok"), QStringLiteral("Europe/Moscow")}),
              QStringLiteral("чужое и повторы отброшены"));
        check(fromList({QStringLiteral("junk")}, fb) == fb && fromList({}, fb).isEmpty(), QStringLiteral("мусор → умолчание, пустой список — выбор"));
        check(fromList({QStringLiteral("Europe/Moscow"), QStringLiteral("Europe/London"), QStringLiteral("Asia/Tokyo"), QStringLiteral("Asia/Dubai"), QStringLiteral("Asia/Tbilisi"), QStringLiteral("Asia/Seoul"), QStringLiteral("Asia/Bangkok")}, {}).size() == Max,
              QStringLiteral("не больше шести"));
        return bad;
    }
}
