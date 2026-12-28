#include "Commands.h"
#include "Glyphs.h"
#include "Lang.h"
#include "SearchExtras.h"
#include "SearchWords.h"
#include "Settings.h"
#include "Shell.h"
#include "SysControl.h"
#include "WaitLogic.h"
#include "settings/Sections.h"
#include "settings/SettingsSearch.h"
#include "widgets/WidgetRegistry.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QTimer>
#include <memory>
#include <thread>

#include <windows.h>
#include <shellapi.h>
#include <objbase.h>

namespace
{
    Commands::State g_state;
    bool g_test = false;

    struct Cmd
    {
        QString id;       // после «cmd:»
        QString name;
        QString words;    // слова для поиска по-русски, кроме самого названия
    };

    QString plain(QString s)
    {
        return s.toLower().replace(QChar(0x0451), QChar(0x0435)); // ё → е
    }

    QList<Cmd> all()
    {
        const Commands::State& s = g_state;
        QList<Cmd> out;
        const auto add = [&out](const QString& id, const QString& name, const char* words) {
            out.append({id, name, QString::fromUtf8(words)});
        };
        if (s.outputs.size() > 1)
        {
            const QStringList names = Audio::shortNames(s.outputs);
            for (int i = 0; i < s.outputs.size(); ++i)
                if (!s.outputs[i].isDefault)
                {
                    const Audio::Kind kind = Audio::kindOf(s.outputs[i]);
                    add(QStringLiteral("out:") + s.outputs[i].id, TXT("Вывести звук: %1").arg(names.value(i)),
                        kind == Audio::Kind::Headphones ? "звук на наушники headphones sound audio"
                        : kind == Audio::Kind::Screen   ? "звук на монитор телевизор экран sound audio"
                                                        : "звук на колонки динамики speakers sound audio");
                }
        }
        if (s.hasSound)
            add(s.muted ? QStringLiteral("unmute") : QStringLiteral("mute"), s.muted ? TXT("Вернуть звук") : TXT("Убрать звук"),
                s.muted ? "включить громкость unmute sound" : "выключить без звука тишина громкость mute sound");
        if (s.hasMic)
            add(s.micMuted ? QStringLiteral("micon") : QStringLiteral("micoff"), s.micMuted ? TXT("Включить микрофон") : TXT("Выключить микрофон"),
                "mic mute");
        add(QStringLiteral("play"), TXT("Музыка: играть или пауза"), "остановить продолжить трек плеер play pause music");
        add(QStringLiteral("next"), TXT("Следующий трек"), "музыка песня дальше next track music");
        add(QStringLiteral("prev"), TXT("Предыдущий трек"), "музыка песня назад previous track music");
        // Само меню: то же, что правым кликом по пустому месту, и его вид в настройках
        add(QStringLiteral("menu:style"), TXT("Стиль меню"), "оформление вид style menu");
        add(QStringLiteral("menu:theme"), TXT("Тема меню"), "оформление theme menu");
        add(QStringLiteral("menu:group"), TXT("Новая группа"), "добавить создать группу group add new");
        add(QStringLiteral("menu:widget"), TXT("Добавить виджет"), "виджеты widget add");
        add(QStringLiteral("menu:site"), TXT("Добавить сайт"), "ссылка ярлык site link website add");
        add(QStringLiteral("menu:scene"), TXT("Новая сцена"), "добавить создать сцену scene add new");
        add(QStringLiteral("menu:layer"), TXT("Новый слой"), "добавить создать layer add new");
        add(s.light ? QStringLiteral("dark") : QStringLiteral("light"), s.light ? TXT("Тёмная тема Windows") : TXT("Светлая тема Windows"),
            s.light ? "включить темный режим dark theme mode" : "включить светлый режим light theme mode");
        if (s.hasWifi)
            add(s.wifiOn ? QStringLiteral("wifi:0") : QStringLiteral("wifi:1"), s.wifiOn ? TXT("Выключить Wi-Fi") : TXT("Включить Wi-Fi"),
                "вайфай wifi сеть интернет");
        if (s.hasBt)
            add(s.btOn ? QStringLiteral("bt:0") : QStringLiteral("bt:1"), s.btOn ? TXT("Выключить Bluetooth") : TXT("Включить Bluetooth"),
                "блютуз блютус");
        for (const auto& t : s.timers)
            add(QStringLiteral("timerstop:") + t.first, t.second.isEmpty() ? TXT("Остановить таймер") : TXT("Остановить таймер: %1").arg(t.second),
                "стоп убрать отменить stop timer");
        add(QStringLiteral("snip"), TXT("Снимок области экрана"), "скриншот вырезать ножницы screenshot snip");
        add(QStringLiteral("screentext"), TXT("Текст с экрана"), "распознать скопировать ocr text recognize screen");
        add(QStringLiteral("bin"), TXT("Очистить корзину"), "удалить мусор empty recycle bin trash");
        add(QStringLiteral("settings"), TXT("Настройки StartMenu"), "меню пуск параметры settings");
        add(QStringLiteral("lock"), TXT("Заблокировать компьютер"), "блокировка экран lock");
        add(QStringLiteral("sleep"), TXT("Усыпить компьютер"), "сон спящий режим sleep");
        if (s.updatePending)
            add(QStringLiteral("updaterestart"), TXT("Обновить и перезагрузить"), "обновление обновления перезагрузка рестарт апдейт update restart reboot");
        add(QStringLiteral("restart"), TXT("Перезагрузить компьютер"), "перезагрузка рестарт restart reboot");
        add(QStringLiteral("shutdown"), TXT("Выключить компьютер"), "завершение работы выключение питание shutdown power off");
        add(QStringLiteral("signout"), TXT("Выйти из Windows"), "выход сеанс sign out logout");
        return out;
    }

    // Название начинается с этого слова (или с его основы, синонима)
    bool startsName(const QString& name, const SearchWords::Word& w)
    {
        return name.startsWith(w.raw)
               || std::any_of(w.stems.cbegin(), w.stems.cend(), [&name](const QString& s) { return name.startsWith(s); });
    }

    int volumeAsked(const QString& query)
    {
        static const QRegularExpression re(QStringLiteral("^\\s*(\\p{L}+)\\s+(\\d{1,3})\\s*%?\\s*$"));
        const auto m = re.match(plain(query));
        if (!m.hasMatch() || m.captured(2).toInt() > 100)
            return -1;
        const QString w = m.captured(1);
        const QStringList names{QStringLiteral("громкость"), QStringLiteral("звук"), QStringLiteral("volume"), plain(TXT("Громкость"))};
        return w.size() >= 4 && std::any_of(names.cbegin(), names.cend(), [&](const QString& n) { return n.startsWith(w); }) ? m.captured(2).toInt() : -1;
    }

    // Меню сначала прячется, потом действие: иначе оно попадёт в снимок экрана или погаснет вместе с ним.
    // Если процесс меню закрывается раньше — выполняем при выходе.
    void later(std::function<void()> f)
    {
        const auto once = std::make_shared<std::function<void()>>(std::move(f));
        const auto go = [once] {
            if (const auto g = std::exchange(*once, nullptr))
                g();
        };
        QTimer::singleShot(250, qApp, go);
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, go, Qt::SingleShotConnection);
    }

    void pressKey(WORD vk)
    {
        INPUT in[2] = {};
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wVk = in[1].ki.wVk = vk;
        in[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
        in[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
    }

    void setWindowsLight(bool light)
    {
        const DWORD v = light ? 1 : 0;
        for (const wchar_t* name : {L"AppsUseLightTheme", L"SystemUsesLightTheme"})
            RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", name, REG_DWORD, &v, sizeof(v));
        std::thread([] { // зависшие окна не должны держать меню
            SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 200, nullptr);
        }).detach();
    }

    QString idOf(const QString& path) { return path.mid(4); }

    bool dangerous(const QString& id)
    {
        return id == QLatin1String("restart") || id == QLatin1String("updaterestart") || id == QLatin1String("shutdown") || id == QLatin1String("signout");
    }

    QString g_armed;
    QElapsedTimer g_armedAt;

    // Указатель строк окна настроек: собирается один раз, при первом поиске (и заново после смены языка)
    struct Row
    {
        QString id, name, section;
        SettingsSearch::Doc doc;
        QString head;   // название, ключевые слова и свои фразы: без них строку не показываем
    };

    const QList<Row>& rowIndex()
    {
        static QList<Row> list;
        static QString built;
        if (!list.isEmpty() && built == Lang::current())
            return list;
        built = Lang::current();
        list.clear();
        namespace S = SettingsSearch;
        for (const SectionDef& d : allSections())
        {
            if (!d.index)
                continue;
            const SectionIndex index = d.index();
            for (const SettingInfo& i : index.list())
            {
                Row r{i.id, i.scope.isEmpty() ? i.title : i.scope + QStringLiteral(" · ") + i.title, d.title,
                      {S::normalize(i.title), S::normalize(d.title), S::normalize(i.keywords),
                       S::normalize(i.scope + QLatin1Char(' ') + i.desc), S::normalize(S::extraFor(i.id))}, {}};
                r.head = r.doc.title + QLatin1Char(' ') + r.doc.keywords + QLatin1Char(' ') + r.doc.extra;
                list.append(r);
            }
        }
        return list;
    }

    // Окно настроек сразу на этой строке
    void openRow(const QString& row)
    {
        if (!WinShell::testRun(QStringLiteral("--settings --open ") + row))
            WinShell::startSelf({QStringLiteral("--settings"), QStringLiteral("--open"), row});
    }
}

namespace Commands
{
void setStateForTest(const State& s)
{
    g_state = s;
    g_test = true;
}

void refresh(QObject* ctx, const std::function<void()>& radiosReady)
{
    g_armed.clear();
    if (g_test)
        return;
    State& s = g_state;
    s.outputs = Audio::outputs();
    s.hasSound = !s.outputs.isEmpty();
    s.muted = s.hasSound && Audio::muted();
    s.volume = s.hasSound ? qRound(Audio::volume() * 100) : -1;
    s.hasMic = !Audio::micName().isEmpty();
    s.micMuted = s.hasMic && Audio::micMuted();
    s.light = Settings::windowsLight();
    s.updatePending = WinShell::updateRestartPending();
    s.timers.clear();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const TimerFile::Run& r : TimerFile::readAll())
        if (r.on(now) || r.paused())
            s.timers.append({r.key, r.name});
    SysControl::runAsync<SysControl::Snapshot>(ctx, [] { return SysControl::query(false); }, [radiosReady](SysControl::Snapshot n) {
        if (g_test || !n.radiosKnown)
            return;
        const State was = g_state;
        g_state.hasWifi = n.wifi.present;
        g_state.wifiOn = n.wifi.on;
        g_state.hasBt = n.bt.present;
        g_state.btOn = n.bt.on;
        if (radiosReady && (was.hasWifi != g_state.hasWifi || was.wifiOn != g_state.wifiOn || was.hasBt != g_state.hasBt || was.btOn != g_state.btOn))
            radiosReady();
    });
}

Found find(const QString& query)
{
    g_armed.clear();   // запрос поменяли — «второе нажатие» больше не ждём
    Found out;
    if (const int v = volumeAsked(query); v >= 0 && g_state.hasSound)
    {
        out.items.append({TXT("Громкость %1%").arg(v), QStringLiteral("cmd:vol:%1").arg(v), {}, QStringLiteral("cmd:")});
        out.direct = true;
        return out;
    }
    if (query.trimmed().size() < 3)
        return out;
    // Запрос и он же в другой раскладке; латиница по-русски командам не нужна
    QList<SearchWords::Query> asked{SearchWords::parse(query, false)};
    if (const QStringList v = SearchExtras::variants(query); v.size() > 1)
        asked.append(SearchWords::parse(v[1], false));
    constexpr int Limit = 5;
    QList<Item> lead, verbs, rest;
    for (const Cmd& c : all())
    {
        const QString name = SearchWords::normalize(c.name);
        const QString hay = name + QLatin1Char(' ') + SearchWords::normalize(c.words);
        for (const SearchWords::Query& q : std::as_const(asked))
        {
            if (!SearchWords::allStartWords(hay, q))
                continue;
            const SearchWords::Word& first = q.need.first();
            const bool verb = first.raw.size() >= 4 && startsName(name, first);
            out.direct = out.direct || verb || q.need.size() > 1;
            const Item item{c.name, QStringLiteral("cmd:") + c.id, {}, QStringLiteral("cmd:")};
            // «выкл», «выключить» — прежде всего о компьютере: микрофон и радио ниже. Выключение всё равно спросит второй раз
            if (c.id == QLatin1String("shutdown") && (name.startsWith(first.raw) || first.raw.startsWith(QStringLiteral("выкл"))))
                lead.append(item);
            else
                (verb ? verbs : rest).append(item);
            break;
        }
    }
    out.items = (lead + verbs + rest).mid(0, Limit);
    return out;
}

QList<Item> rows(const QString& query, const QList<Item>& commands)
{
    QList<Item> out;
    if (query.trimmed().size() < 4)   // с трёх букв находится слишком многое
        return out;
    QList<SearchWords::Query> asked{SearchWords::parse(query)};
    if (const QStringList v = SearchExtras::variants(query); v.size() > 1)
        asked.append(SearchWords::parse(v[1]));
    // Что уже есть командой
    QStringList taken;
    for (const Item& it : commands)
        if (it.path == QLatin1String("cmd:menu:style"))
            taken << QStringLiteral("appearance.skin");
        else if (it.path == QLatin1String("cmd:menu:theme"))
            taken << QStringLiteral("appearance.theme");
        else if (it.path == QLatin1String("cmd:menu:widget"))
            taken << QStringLiteral("widgets.") + WidgetRegistry::all().first().id;
    QList<QPair<int, const Row*>> hits;
    for (const Row& r : rowIndex())
    {
        if (taken.contains(r.id))
            continue;
        int best = -1;
        for (const SearchWords::Query& q : std::as_const(asked))
        {
            if (q.need.isEmpty())
                continue;
            // Каждое слово — начало слова в названии, фразах или разделе, и хотя бы одно — не только в разделе
            bool all = true, own = false;
            for (const SearchWords::Word& w : q.need)
            {
                const bool head = SearchWords::startsWord(r.head, w);
                own = own || head;
                all = all && (head || SearchWords::startsWord(r.doc.section, w));
            }
            if (all && own)
                best = qMax(best, SettingsSearch::score(q, r.doc));
        }
        if (best >= 0)
            hits.append({best, &r});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& h : hits.mid(0, 3))
        out.append({h.second->name, QStringLiteral("cmd:menu:row:") + h.second->id, {}, QStringLiteral("cmd:")});
    return out;
}

bool isRow(const QString& path)
{
    return path.startsWith(QLatin1String("cmd:menu:row:"));
}

bool is(const QString& path)
{
    return path.startsWith(QLatin1String("cmd:"));
}

bool isMenu(const QString& path)
{
    return path.startsWith(QLatin1String("cmd:menu:"));
}

bool runsInMenu(const QString& path)
{
    const QString id = idOf(path);
    return isMenu(path) && (id == QLatin1String("menu:group") || id == QLatin1String("menu:site")
                            || id == QLatin1String("menu:scene") || id == QLatin1String("menu:layer")
                            || id.startsWith(QLatin1String("menu:hidden")));
}

QString subtitle(const QString& path)
{
    const QString id = idOf(path);
    if (isRow(path))
        for (const Row& r : rowIndex())
            if (r.id == id.mid(9))
                return TXT("Настройки StartMenu") + QStringLiteral(" · ") + r.section;
    if (id.startsWith(QLatin1String("out:")))
        for (int i = 0; i < g_state.outputs.size(); ++i)
            if (g_state.outputs[i].isDefault)
                return TXT("Команда · сейчас: %1").arg(Audio::shortNames(g_state.outputs).value(i));
    if ((id.startsWith(QLatin1String("vol:")) || id == QLatin1String("mute")) && g_state.volume >= 0)
        return TXT("Команда · сейчас: %1").arg(QStringLiteral("%1%").arg(g_state.volume));
    if (dangerous(id))
        return TXT("Команда · сработает со второго нажатия");
    return TXT("Команда");
}

void paintIcon(QPainter& p, const QString& path, const QRectF& box, const QColor& ink, const QColor& background)
{
    using K = Glyphs::Kind;
    const QString id = idOf(path);
    const auto glyph = [&](K k) { Glyphs::draw(p, k, box, ink, background); };
    if (id.startsWith(QLatin1String("out:")) || id.startsWith(QLatin1String("vol:")) || id == QLatin1String("unmute"))
        return glyph(K::Volume);
    if (id == QLatin1String("mute"))
        return glyph(K::VolumeMute);
    if (id == QLatin1String("dark") || id == QLatin1String("sleep"))
        return glyph(K::Moon);
    if (id == QLatin1String("light"))
        return glyph(K::Sun);
    if (id == QLatin1String("settings") || id == QLatin1String("menu:style") || id == QLatin1String("menu:theme") || isRow(path))
        return glyph(K::Settings);
    if (id == QLatin1String("menu:group") || id == QLatin1String("menu:widget"))
        return glyph(K::Tiles);
    if (id == QLatin1String("menu:site"))
        return glyph(K::Globe);
    if (id == QLatin1String("menu:scene"))
        return glyph(K::Window);
    if (id == QLatin1String("menu:layer"))
        return glyph(K::Layers);
    if (id == QLatin1String("play") || id == QLatin1String("next") || id == QLatin1String("prev"))
        return glyph(K::Music);
    if (id.startsWith(QLatin1String("wifi:")))
        return glyph(K::Globe);
    if (id == QLatin1String("restart") || id == QLatin1String("updaterestart") || id == QLatin1String("shutdown") || id == QLatin1String("signout"))
        return glyph(K::Power);

    // Чего нет в Glyphs — теми же линиями
    p.save();
    if (id.startsWith(QLatin1String("menu:hidden"))) // уголок: вправо — свёрнуто, вниз — раскрыто
    {
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(box.center());
        if (id.endsWith(QLatin1String(":open")))
            p.rotate(90);
        p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const qreal h = qMin(box.width(), box.height()) * 0.22;
        p.drawPolyline(QPolygonF({QPointF(-h / 2, -h), QPointF(h / 2, 0), QPointF(-h / 2, h)}));
        p.restore();
        return;
    }
    p.setRenderHint(QPainter::Antialiasing);
    const qreal s = qMin(box.width(), box.height());
    p.translate(box.center().x() - s / 2, box.center().y() - s / 2);
    p.scale(s / 20, s / 20);
    p.setPen(QPen(ink, 1.6 * qMax<qreal>(1.0, 20 / qMax<qreal>(s, 1) * 0.95), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    if (id == QLatin1String("micon") || id == QLatin1String("micoff"))
    {
        p.drawRoundedRect(QRectF(7, 1.5, 6, 10.5), 3, 3);
        p.drawArc(QRectF(4, 5, 12, 11), 180 * 16, 180 * 16);
        p.drawLine(QPointF(10, 16), QPointF(10, 19));
        if (id == QLatin1String("micoff"))
            p.drawLine(QPointF(2.5, 2.5), QPointF(17.5, 17.5));
    }
    else if (id.startsWith(QLatin1String("bt:")))
        p.drawPolyline(QPolygonF{QPointF(5.5, 6), QPointF(14.5, 14), QPointF(10, 18.5), QPointF(10, 1.5), QPointF(14.5, 6), QPointF(5.5, 14)});
    else if (id.startsWith(QLatin1String("timerstop:")))
    {
        p.drawEllipse(QPointF(10, 11.5), 7, 7);
        p.drawLine(QPointF(8, 1.5), QPointF(12, 1.5));
        p.drawLine(QPointF(10, 11.5), QPointF(10, 7.5));
    }
    else if (id == QLatin1String("snip"))
    {
        for (int k = 0; k < 4; ++k) // четыре уголка рамки
        {
            p.save();
            p.translate(10, 10);
            p.rotate(90 * k);
            p.drawPolyline(QPolygonF{QPointF(-8, -3.5), QPointF(-8, -8), QPointF(-3.5, -8)});
            p.restore();
        }
        p.drawEllipse(QPointF(10, 10), 2.6, 2.6);
    }
    else if (id == QLatin1String("screentext"))
    {
        for (int k = 0; k < 4; ++k) // уголки рамки и две строки текста
        {
            p.save();
            p.translate(10, 10);
            p.rotate(90 * k);
            p.drawPolyline(QPolygonF{QPointF(-8, -3.5), QPointF(-8, -8), QPointF(-3.5, -8)});
            p.restore();
        }
        p.drawLine(QPointF(6, 8), QPointF(14, 8));
        p.drawLine(QPointF(6, 12), QPointF(11.5, 12));
    }
    else if (id == QLatin1String("bin"))
    {
        p.drawLine(QPointF(3, 5), QPointF(17, 5));
        p.drawPolyline(QPolygonF{QPointF(7.5, 5), QPointF(7.5, 2), QPointF(12.5, 2), QPointF(12.5, 5)});
        p.drawPolyline(QPolygonF{QPointF(4.8, 5), QPointF(5.8, 18), QPointF(14.2, 18), QPointF(15.2, 5)});
    }
    else // заблокировать — замок
    {
        p.drawRoundedRect(QRectF(3.5, 9, 13, 9.5), 2, 2);
        QPainterPath arc(QPointF(6.2, 9));
        arc.lineTo(6.2, 6);
        arc.arcTo(QRectF(6.2, 2, 7.6, 8), 180, -180);
        arc.lineTo(13.8, 9);
        p.drawPath(arc);
    }
    p.restore();
}

bool confirmed(const QString& path)
{
    if (!is(path) || !dangerous(idOf(path)))
        return true;
    // Не раньше 0,3 с после первого — двойной щелчок не считается; через 6 с спрашиваем заново
    if (g_armed == path && g_armedAt.elapsed() >= 300 && g_armedAt.elapsed() <= 6000)
    {
        g_armed.clear();
        return true;
    }
    if (g_armed != path || g_armedAt.elapsed() > 6000)
    {
        g_armed = path;
        g_armedAt.start();
    }
    return false;
}

QString askText(const QString& path)
{
    const QString id = idOf(path);
    return id == QLatin1String("restart") || id == QLatin1String("updaterestart") ? TXT("Точно перезагрузить? Нажмите ещё раз")
           : id == QLatin1String("shutdown") ? TXT("Точно выключить? Нажмите ещё раз")
                                             : TXT("Точно выйти? Нажмите ещё раз");
}

void run(const QString& path)
{
    using P = WinShell::Power;
    const QString id = idOf(path);
    const QString arg = id.section(QLatin1Char(':'), 1);
    const auto power = [](P a) { later([a] { WinShell::power(a); }); };
    WinShell::log(QStringLiteral("команда из поиска: ") + id.section(QLatin1Char(':'), 0, 0));
    if (id.startsWith(QLatin1String("out:")))
        Audio::setDefault(arg);
    else if (id.startsWith(QLatin1String("vol:")))
    {
        Audio::setVolume(qBound(0, arg.toInt(), 100) / 100.f);
        if (Audio::muted())
            Audio::setMuted(false);
    }
    else if (id == QLatin1String("mute") || id == QLatin1String("unmute"))
        Audio::setMuted(id == QLatin1String("mute"));
    else if (id == QLatin1String("micon") || id == QLatin1String("micoff"))
        Audio::setMicMuted(id == QLatin1String("micoff"));
    else if (id == QLatin1String("play"))
        pressKey(VK_MEDIA_PLAY_PAUSE);
    else if (id == QLatin1String("next"))
        pressKey(VK_MEDIA_NEXT_TRACK);
    else if (id == QLatin1String("prev"))
        pressKey(VK_MEDIA_PREV_TRACK);
    else if (id == QLatin1String("dark") || id == QLatin1String("light"))
        setWindowsLight(id == QLatin1String("light"));
    else if (id.startsWith(QLatin1String("wifi:")) || id.startsWith(QLatin1String("bt:")))
    {
        const bool bt = id.startsWith(QLatin1String("bt:")), on = arg == QLatin1String("1");
        SysControl::runAsync<bool>(qApp, [bt, on] { return SysControl::setRadio(bt, on); }, [](bool) {});
    }
    else if (id.startsWith(QLatin1String("timerstop:")))
        TimerFile::apply(arg, TimerFile::Act::Reset);
    else if (id == QLatin1String("snip"))
        later([] { WinShell::open(QStringLiteral("ms-screenclip:")); });
    else if (id == QLatin1String("screentext"))
        later([] { // меню уже прячется; процесс сам выждет перед снимком
            if (!WinShell::testRun(QStringLiteral("--screen-text")))
                WinShell::startSelf(QStringLiteral("--screen-text"));
        });
    else if (id == QLatin1String("bin"))
        later([] {
            std::thread([] { // Windows сама спросит, точно ли удалить
                const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                SHEmptyRecycleBinW(nullptr, nullptr, 0);
                if (SUCCEEDED(co))
                    CoUninitialize();
            }).detach();
        });
    else if (id == QLatin1String("settings"))
        WinShell::startSelf(QStringLiteral("--settings"));
    else if (id == QLatin1String("menu:style") || id == QLatin1String("menu:theme") || id == QLatin1String("menu:widget"))
    {
        const QString row = id == QLatin1String("menu:style") ? QStringLiteral("appearance.skin")
                            : id == QLatin1String("menu:theme") ? QStringLiteral("appearance.theme")
                                                                : QStringLiteral("widgets.") + WidgetRegistry::all().first().id;
        openRow(row);
    }
    else if (isRow(path))
        openRow(id.mid(9));
    else if (id == QLatin1String("lock"))
        power(P::Lock);
    else if (id == QLatin1String("sleep"))
        power(P::Sleep);
    else if (id == QLatin1String("restart"))
        power(P::Restart);
    else if (id == QLatin1String("updaterestart"))
        power(P::UpdateRestart);
    else if (id == QLatin1String("shutdown"))
        power(P::Shutdown);
    else if (id == QLatin1String("signout"))
        power(P::SignOut);
}
}
