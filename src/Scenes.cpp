#include "Scenes.h"
#include "Lang.h"
#include "Shell.h"
#include "Theme.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <functional>

#include <windows.h>
#include <appmodel.h>
#include <dwmapi.h>
#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shobjidl.h>

namespace Scenes
{
namespace
{
    const QString kPath = QStringLiteral("startmenu-scene:");

    QString programKey(const Entry& e)
    {
        return (e.aumid.isEmpty() ? QDir::fromNativeSeparators(e.exe) : QStringLiteral("app:") + e.aumid).toLower();
    }

    // Сколько общих частей у заголовков («файл - Программа»): при равных названиях — больше всего
    int titleScore(const QString& a, const QString& b)
    {
        if (a.isEmpty() || b.isEmpty())
            return 0;
        if (a.compare(b, Qt::CaseInsensitive) == 0)
            return 100;
        static const QRegularExpression sep(QStringLiteral("\\s+[-—–|]\\s+"));
        const QStringList pa = a.toLower().split(sep), pb = b.toLower().split(sep);
        int n = 0;
        for (const QString& s : pa)
            n += pb.contains(s);
        return n;
    }

    qint64 distance(const Entry& a, const Entry& b)
    {
        qint64 d = qint64(qAbs(a.rect.left() - b.rect.left())) + qAbs(a.rect.top() - b.rect.top())
                   + qAbs(a.rect.right() - b.rect.right()) + qAbs(a.rect.bottom() - b.rect.bottom());
        if (a.monitor.compare(b.monitor, Qt::CaseInsensitive) != 0)
            d += 20000;
        if (a.state != b.state)
            d += 10000;
        return d;
    }

    const char* stateName(State s)
    {
        return s == State::Maximized ? "max" : s == State::Minimized ? "min" : "normal";
    }
}

// ---------- чистые функции ----------

QString toArgs(const QList<Entry>& entries)
{
    QJsonArray windows;
    for (const Entry& e : entries)
    {
        QJsonObject o{{"exe", e.exe},
                      {"monitor", e.monitor},
                      {"rect", QJsonArray{e.rect.x(), e.rect.y(), e.rect.width(), e.rect.height()}},
                      {"work", QJsonArray{e.work.width(), e.work.height()}},
                      {"dpi", e.dpi},
                      {"state", QLatin1String(stateName(e.state))}};
        if (!e.aumid.isEmpty())
            o["aumid"] = e.aumid;
        if (!e.title.isEmpty())
            o["title"] = e.title;
        if (e.restoreMax)
            o["restoreMax"] = true;
        windows.append(o);
    }
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"windows", windows}}).toJson(QJsonDocument::Compact));
}

QList<Entry> fromArgs(const QString& args)
{
    QList<Entry> out;
    for (const auto& v : QJsonDocument::fromJson(args.toUtf8()).object()["windows"].toArray())
    {
        const QJsonObject o = v.toObject();
        Entry e;
        e.exe = o["exe"].toString();
        e.aumid = o["aumid"].toString();
        e.title = o["title"].toString();
        e.monitor = o["monitor"].toString();
        const QJsonArray r = o["rect"].toArray(), w = o["work"].toArray();
        e.rect = QRect(r[0].toInt(), r[1].toInt(), r[2].toInt(), r[3].toInt());
        e.work = QSize(w[0].toInt(), w[1].toInt());
        e.dpi = o["dpi"].toInt(96);
        const QString s = o["state"].toString();
        e.state = s == QLatin1String("max") ? State::Maximized : s == QLatin1String("min") ? State::Minimized : State::Normal;
        e.restoreMax = o["restoreMax"].toBool();
        if (!e.exe.isEmpty() || !e.aumid.isEmpty())
            out.append(e);
    }
    return out;
}

bool sameProgram(const Entry& saved, const Entry& open)
{
    if (!saved.placed())   // из списка программ: известно имя приложения и, если повезло, сам файл
        return (!saved.aumid.isEmpty() && saved.aumid.compare(open.aumid, Qt::CaseInsensitive) == 0)
               || (!saved.exe.isEmpty() && QDir::fromNativeSeparators(saved.exe).compare(QDir::fromNativeSeparators(open.exe), Qt::CaseInsensitive) == 0);
    if (!saved.aumid.isEmpty())
        return saved.aumid.compare(open.aumid, Qt::CaseInsensitive) == 0;
    const QString a = QDir::fromNativeSeparators(saved.exe), b = QDir::fromNativeSeparators(open.exe);
    if (a.compare(b, Qt::CaseInsensitive) == 0)
        return true;
    // Обновившаяся программа (app-1.0.1 → app-1.0.2): старого файла нет — хватает имени. Разные версии Unreal не смешиваются.
    return saved.gone && QFileInfo(a).fileName().compare(QFileInfo(b).fileName(), Qt::CaseInsensitive) == 0;
}

// Как в PowerToys Workspaces: каждый раз берём самую подходящую пару «запись — окно», пока пары есть
QList<int> match(const QList<Entry>& saved, const QList<Window>& open)
{
    QList<int> out(saved.size(), -1);
    QSet<int> used;
    for (;;)
    {
        int bs = -1, bw = -1, bt = -1;
        qint64 bd = 0;
        for (int s = 0; s < saved.size(); ++s)
        {
            if (out[s] >= 0)
                continue;
            for (int w = 0; w < open.size(); ++w)
            {
                if (used.contains(w) || !sameProgram(saved[s], open[w].entry))
                    continue;
                const int t = titleScore(saved[s].title, open[w].entry.title);
                const qint64 d = distance(saved[s], open[w].entry);
                if (bs < 0 || t > bt || (t == bt && d < bd))
                {
                    bs = s;
                    bw = w;
                    bt = t;
                    bd = d;
                }
            }
        }
        if (bs < 0)
            return out;
        out[bs] = bw;
        used.insert(bw);
    }
}

QList<int> toLaunch(const QList<Entry>& saved, const QList<Window>& open)
{
    QList<int> out;
    QSet<QString> seen;
    for (int s = 0; s < saved.size(); ++s)
    {
        const bool running = std::any_of(open.cbegin(), open.cend(), [&](const Window& w) { return sameProgram(saved[s], w.entry); });
        if (running || seen.contains(programKey(saved[s])))
            continue;
        seen.insert(programKey(saved[s]));
        out.append(s);
    }
    return out;
}

Spot place(const Entry& saved, const QList<Monitor>& list)
{
    Spot spot;
    int found = -1, primary = 0;
    for (int i = 0; i < list.size(); ++i)
    {
        if (list[i].name.compare(saved.monitor, Qt::CaseInsensitive) == 0)
            found = i;
        if (list[i].primary)
            primary = i;
    }
    if (list.isEmpty())
        return spot;
    spot.monitor = found >= 0 ? found : primary;
    const Monitor& m = list[spot.monitor];
    if (found >= 0 && m.work.size() == saved.work && m.dpi == saved.dpi)
    {
        spot.rect = saved.rect.translated(m.work.topLeft()); // тот же экран — точно как было
        return spot;
    }
    // Другой экран или масштаб: размер в «логических» пикселях сохраняется, окно целиком внутри рабочей области
    const double k = double(m.dpi) / qMax(1, saved.dpi);
    const int w = std::min(qRound(saved.rect.width() * k), m.work.width());
    const int h = std::min(qRound(saved.rect.height() * k), m.work.height());
    const int x = std::clamp(qRound(saved.rect.x() * k), 0, m.work.width() - w);
    const int y = std::clamp(qRound(saved.rect.y() * k), 0, m.work.height() - h);
    spot.rect = QRect(m.work.x() + x, m.work.y() + y, w, h);
    return spot;
}

int waitSeconds(const QString& exe)
{
    const QString n = QFileInfo(QDir::fromNativeSeparators(exe)).fileName().toLower();
    if (n.startsWith(QLatin1String("unrealeditor")) || n.startsWith(QLatin1String("ue4editor")))
        return 300;
    if (n == QLatin1String("afterfx.exe") || n.startsWith(QLatin1String("adobe premiere")))
        return 180;
    return 60;
}

void trimTitles(QList<Entry>& entries)
{
    QHash<QString, int> count;
    for (const Entry& e : std::as_const(entries))
        ++count[programKey(e)];
    for (Entry& e : entries)
        if (count.value(programKey(e)) < 2)
            e.title.clear();
}

// ---------- плитка ----------

bool isScene(const Item& item) { return item.path == kPath; }

Entry fromItem(const Item& item)
{
    static const QString apps = QStringLiteral("shell:AppsFolder\\");
    Entry e;
    if (!item.path.startsWith(apps, Qt::CaseInsensitive))
    {
        e.exe = item.path;
        return e;
    }
    e.aumid = item.path.mid(apps.size());   // так Windows запустит её вместе с ключами ярлыка
    // Файл нужен, чтобы узнать уже открытое окно. Ярлык с ключами (веб-приложение браузера) — не то же, что сама программа
    const QString key = WinShell::programKey(item), target = key.section(QLatin1Char('|'), 0, 0);
    if (key.section(QLatin1Char('|'), 1).isEmpty() && target.endsWith(QLatin1String(".exe")) && !target.startsWith(QLatin1String("shell:")))
        e.exe = target;
    return e;
}

QList<Entry> compose(const QList<Entry>& old, const QList<Item>& kept, const QList<Item>& added)
{
    QList<Entry> out;
    for (const Entry& e : old)
    {
        const QString path = members(makeItem({}, {e})).value(0).path;
        if (std::any_of(kept.cbegin(), kept.cend(), [&](const Item& it) { return it.path.compare(path, Qt::CaseInsensitive) == 0; }))
            out.append(e);
    }
    for (const Item& it : added)
        out.append(fromItem(it));
    return out;
}

Item makeItem(const QString& name, const QList<Entry>& entries) { return {name, kPath, toArgs(entries), {}}; }

QList<Item> members(const Item& item)
{
    QList<Item> out;
    QSet<QString> seen;
    for (const Entry& e : fromArgs(item.args))
    {
        if (seen.contains(programKey(e)))
            continue;
        seen.insert(programKey(e));
        const QString path = e.aumid.isEmpty() ? QDir::fromNativeSeparators(e.exe) : QStringLiteral("shell:AppsFolder\\") + e.aumid;
        const QString name = e.exe.isEmpty() ? e.aumid : QFileInfo(QDir::fromNativeSeparators(e.exe)).completeBaseName();
        out.append({name, path, {}, {}});
    }
    return out;
}

namespace
{
    QString s_runsFile;
    QString runsPath()
    {
        return s_runsFile.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/scene-runs.json") : s_runsFile;
    }
    QString runKey(const QString& args) { return QString::fromLatin1(QCryptographicHash::hash(args.toUtf8(), QCryptographicHash::Sha1).toHex().left(16)); }

    QJsonObject readRuns()
    {
        QFile f(runsPath());
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }

    // Плитка перерисовывается часто: файл перечитываем, только если он изменился, и смотрим на него не чаще раза в секунду
    const QJsonObject& runs(bool fresh = false)
    {
        static QJsonObject data;
        static QDateTime stamp;
        static QElapsedTimer seen;
        if (fresh || !seen.isValid() || seen.elapsed() > 1000)
        {
            seen.start();
            const QDateTime now = QFileInfo(runsPath()).lastModified();
            if (fresh || now != stamp)
            {
                stamp = now;
                data = readRuns();
            }
        }
        return data;
    }

    void writeRuns(QJsonObject o)
    {
        while (o.size() > 60) // удалённые сцены не копим: уходит самая старая запись
        {
            QString oldest;
            for (auto it = o.constBegin(); it != o.constEnd(); ++it)
                if (oldest.isEmpty() || it.value().toDouble() < o[oldest].toDouble())
                    oldest = it.key();
            o.remove(oldest);
        }
        QDir().mkpath(QFileInfo(runsPath()).absolutePath());
        QSaveFile f(runsPath());
        if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) > 0)
            f.commit();
        runs(true);
    }

    QString description(const QString& exe);

    // Имя из списка приложений Windows: «Калькулятор». Пусто — такой записи нет
    QString appName(const QString& aumid)
    {
        QString out;
        IShellItem* item = nullptr;
        const std::wstring path = (QStringLiteral("shell:AppsFolder\\") + aumid).toStdWString();
        if (!aumid.isEmpty() && SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))))
        {
            PWSTR name = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && name)
                out = QString::fromWCharArray(name).trimmed();
            CoTaskMemFree(name);
            item->Release();
        }
        return out == aumid ? QString() : out;
    }
}

void useRunsFile(const QString& file)
{
    s_runsFile = file;
    runs(true);
}

void noteRun(const QString& args, const QDateTime& at)
{
    QJsonObject o = readRuns();
    o[runKey(args)] = double(at.toSecsSinceEpoch());
    writeRuns(o);
}

void moveRun(const QString& oldArgs, const QString& newArgs)
{
    QJsonObject o = readRuns();
    const QString from = runKey(oldArgs);
    if (oldArgs == newArgs || !o.contains(from))
        return;
    const QJsonValue at = o.value(from); // копия: вставка сдвигает места в объекте
    o.insert(runKey(newArgs), at);
    o.remove(from);
    writeRuns(o);
}

QString whenText(const QDateTime& at, const QDateTime& now)
{
    const QLocale loc = Lang::locale();
    const QString time = loc.toString(at.time(), QLocale::ShortFormat);
    const qint64 days = at.date().daysTo(now.date());
    if (days <= 0)
        return TXT("сегодня, %1").arg(time);
    if (days == 1)
        return TXT("вчера, %1").arg(time);
    return loc.toString(at.date(), at.date().year() == now.date().year() ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy"));
}

QString lastRunText(const Item& item)
{
    const double at = runs()[runKey(item.args)].toDouble();
    return at > 0 ? whenText(QDateTime::fromSecsSinceEpoch(qint64(at)), QDateTime::currentDateTime()) : QString();
}

QString title(const Entry& e)
{
    static QHash<QString, QString> cache;
    const QString key = programKey(e);
    if (const auto it = cache.constFind(key); it != cache.constEnd())
        return *it;
    QString name = appName(e.aumid);
    if (name.isEmpty() && !e.exe.isEmpty())
        name = description(e.exe);
    if (name.isEmpty())
        name = e.exe.isEmpty() ? e.aumid : QFileInfo(QDir::fromNativeSeparators(e.exe)).completeBaseName();
    cache.insert(key, name);
    return name;
}

QString shortTitle(const Entry& e)
{
    const QString full = title(e);
    QString name = full;
    for (const char* maker : {"Adobe ", "Google ", "Microsoft ", "JetBrains ", "Autodesk "})
        if (name.startsWith(QLatin1String(maker)))
            name = name.mid(int(qstrlen(maker)));
    static const QRegularExpression year(QStringLiteral("\\s+20\\d\\d(\\.\\d+)*$"));
    name.remove(year);
    if (name.endsWith(QLatin1String(" Desktop")))
        name.chop(8);
    return name.isEmpty() ? full : name;
}

QString summary(const Item& item)
{
    QStringList names;
    for (const Entry& e : fromArgs(item.args))
    {
        const QString n = e.state == State::Minimized ? QStringLiteral("%1 (%2)").arg(title(e), TXT("свёрнуто")) : title(e);
        if (!names.contains(n))
            names << n;
    }
    QString out = names.join(QStringLiteral(", "));
    if (const QString when = lastRunText(item); !when.isEmpty())
        out += QStringLiteral(" · ") + TXT("Запускали: %1").arg(when);
    return out;
}

namespace
{
    QList<Item> s_testScenes;
    bool s_scenesTest = false;
}

void setTestScenes(const QList<Item>& list, bool on)
{
    s_testScenes = list;
    s_scenesTest = on;
}

QList<Item> all()
{
    if (s_scenesTest)
        return s_testScenes;
    // Своя копия раскладки: у панели и главного процесса Config не загружен или устарел
    Config c;
    c.setFileOverride(Config::instance().filePath());
    if (!QFileInfo::exists(c.filePath()))
        return {};
    c.load();
    QList<Item> out;
    const auto add = [&out](const Item& it) {
        if (isScene(it) && !it.name.isEmpty() && std::none_of(out.cbegin(), out.cend(), [&it](const Item& o) { return o.name == it.name; }))
            out.append(it);
    };
    for (Layout& l : c.layouts())
        for (Group& g : l.groups)
            for (const auto& tab : g.tabs)
                for (const Tile& t : tab.tiles)
                {
                    add(t.item);
                    for (const Item& child : t.children)
                        add(child);
                }
    return out;
}

Item byName(const QString& name)
{
    const QList<Item> list = all();
    for (const Item& it : list)
        if (it.name == name)
            return it;
    return {};
}

Plans::Target target(const Item& scene) { return {kPath, scene.name, {}}; }

void renamed(const QString& oldName, const QString& newName)
{
    if (oldName == newName || newName.isEmpty())
        return;
    const Plans::Data d = Plans::load();
    for (const Plans::Item& it : d.items)
        if (it.target == Plans::Target{kPath, oldName, {}})
            Plans::setTarget(it.id, {kPath, newName, {}});
}

QPixmap mosaic(const Item& scene, int px, qreal dpr, const std::function<QPixmap(const Item&, int)>& icon)
{
    QPixmap out(qRound(px * dpr), qRound(px * dpr));
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QList<Item> programs = members(scene);
    const int gap = qMax(1, px / 12), cell = (px - gap) / 2;
    for (int i = 0; i < 4; ++i)
    {
        const QRect c((i % 2) * (cell + gap), (i / 2) * (cell + gap), cell, cell);
        if (i < programs.size())
        {
            if (const QPixmap pm = icon(programs[i], cell); !pm.isNull())
                p.drawPixmap(c, pm);
            continue;
        }
        QColor empty = Theme::SubText.color();
        empty.setAlpha(55);
        p.setPen(Qt::NoPen);
        p.setBrush(empty);
        p.drawRoundedRect(c, cell * 0.24, cell * 0.24);
    }
    return out;
}

void start(const Item& item)
{
    noteRun(item.args, QDateTime::currentDateTime());
    const QByteArray data = item.args.toUtf8().toBase64();
    if (data.size() < 30000) // предел командной строки Windows
        WinShell::startSelf({QStringLiteral("--run-scene"), QString::fromLatin1(data)});
}

// ---------- Windows ----------

namespace
{
    QRect toRect(const RECT& r) { return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top); }

    bool elevated(HANDLE process)
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(process, TOKEN_QUERY, &token))
            return true; // не открывается — значит, выше нас
        TOKEN_ELEVATION el = {};
        DWORD size = 0;
        const bool ok = GetTokenInformation(token, TokenElevation, &el, sizeof(el), &size);
        CloseHandle(token);
        return ok && el.TokenIsElevated;
    }

    QString windowAumid(HWND h)
    {
        QString out;
        IPropertyStore* store = nullptr;
        if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&store))))
        {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &v)) && v.vt == VT_LPWSTR)
                out = QString::fromWCharArray(v.pwszVal);
            PropVariantClear(&v);
            store->Release();
        }
        return out;
    }

    QString description(const QString& exe)
    {
        const std::wstring path = QDir::toNativeSeparators(exe).toStdWString();
        DWORD dummy = 0;
        const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &dummy);
        if (!size)
            return {};
        QByteArray buf(int(size), 0);
        struct Lang { WORD language, codepage; }* tr = nullptr;
        UINT len = 0;
        if (!GetFileVersionInfoW(path.c_str(), 0, size, buf.data())
            || !VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len) || len < sizeof(Lang))
            return {};
        wchar_t key[64];
        swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->language, tr->codepage);
        wchar_t* value = nullptr;
        if (!VerQueryValueW(buf.data(), key, reinterpret_cast<void**>(&value), &len) || !len)
            return {};
        return QString::fromWCharArray(value).trimmed();
    }

    // Обычное окно программы: не служебное, не заставка (без рамки и заголовка), не скрытое в трей
    bool candidate(HWND h)
    {
        if (!IsWindowVisible(h) || GetAncestor(h, GA_ROOT) != h)
            return false;
        const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE), st = GetWindowLongPtrW(h, GWL_STYLE);
        if (!(ex & WS_EX_APPWINDOW) && ((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) || GetWindow(h, GW_OWNER)))
            return false;
        if ((st & WS_CAPTION) != WS_CAPTION && !(st & WS_THICKFRAME))
            return false;
        DWORD cloaked = 0; // в том числе другой виртуальный стол
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
            return false;
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        for (const wchar_t* skip : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Windows.UI.Core.CoreWindow"})
            if (wcscmp(cls, skip) == 0)
                return false;
        RECT r = {};
        return GetWindowTextLengthW(h) > 0 && (IsIconic(h) || (GetWindowRect(h, &r) && r.right - r.left >= 120 && r.bottom - r.top >= 80));
    }

    bool describe(HWND h, const QList<Monitor>& mons, bool weAreElevated, Window& w)
    {
        if (!candidate(h))
            return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId())
            return false;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process)
            return false;
        wchar_t path[1024] = {};
        DWORD len = 1024;
        if (QueryFullProcessImageNameW(process, 0, path, &len))
            w.entry.exe = QDir::fromNativeSeparators(QString::fromWCharArray(path, int(len)));
        wchar_t id[APPLICATION_USER_MODEL_ID_MAX_LENGTH] = {};
        UINT32 idLen = APPLICATION_USER_MODEL_ID_MAX_LENGTH;
        if (GetApplicationUserModelId(process, &idLen, id) == ERROR_SUCCESS)
            w.entry.aumid = QString::fromWCharArray(id);
        w.admin = !weAreElevated && elevated(process);
        CloseHandle(process);
        const QString file = QFileInfo(w.entry.exe).fileName().toLower();
        if (w.entry.exe.isEmpty() || file == QLatin1String("startmenu.exe"))
            return false;
        wchar_t title[512] = {};
        GetWindowTextW(h, title, 512);
        w.entry.title = QString::fromWCharArray(title);
        if (file == QLatin1String("applicationframehost.exe")) // приложение Store в общей рамке
        {
            w.entry.aumid = windowAumid(h);
            if (w.entry.aumid.isEmpty())
                return false;
            w.entry.exe.clear();
        }
        w.app = w.entry.exe.isEmpty() || !w.entry.aumid.isEmpty() ? w.entry.title : description(w.entry.exe);
        if (w.app.isEmpty())
            w.app = QFileInfo(w.entry.exe).completeBaseName();
        w.hwnd = reinterpret_cast<quintptr>(h);

        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
            return false;
        const QString name = QString::fromWCharArray(mi.szDevice);
        const auto m = std::find_if(mons.cbegin(), mons.cend(), [&](const Monitor& x) { return x.name == name; });
        if (m == mons.cend())
            return false;
        WINDOWPLACEMENT wp = {sizeof(wp)};
        if (!GetWindowPlacement(h, &wp))
            return false;
        w.entry.state = IsIconic(h) ? State::Minimized : IsZoomed(h) ? State::Maximized : State::Normal;
        w.entry.restoreMax = w.entry.state == State::Minimized && (wp.flags & WPF_RESTORETOMAXIMIZED);
        QRect screen;
        RECT r = {};
        if (w.entry.state == State::Normal)
        {
            // Видимая рамка: у прижатых к краю окон (Snap) «нормальное» положение другое
            if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
                GetWindowRect(h, &r);
            screen = toRect(r);
        }
        else // координаты рабочей области → экранные
            screen = toRect(wp.rcNormalPosition).translated(m->work.topLeft() - m->full.topLeft());
        w.entry.monitor = m->name;
        w.entry.rect = screen.translated(-m->work.topLeft());
        w.entry.work = m->work.size();
        w.entry.dpi = m->dpi;
        return true;
    }

    // false — Windows не дала (программа от администратора и т.п.): молча пропускаем
    bool apply(HWND h, const Entry& e, const QList<Monitor>& mons)
    {
        const Spot spot = place(e, mons);
        if (spot.monitor < 0 || spot.rect.isEmpty() || IsHungAppWindow(h))
            return false;
        const Monitor& m = mons[spot.monitor];
        const bool sizable = GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME;
        WINDOWPLACEMENT wp = {sizeof(wp)};
        if (!GetWindowPlacement(h, &wp))
            return false;
        const QRect ws = spot.rect.translated(m.full.topLeft() - m.work.topLeft());
        const QSize was = toRect(wp.rcNormalPosition).size();
        const QSize size = sizable ? ws.size() : was; // окно постоянного размера не растягиваем
        wp.rcNormalPosition = {ws.x(), ws.y(), ws.x() + size.width(), ws.y() + size.height()};
        wp.flags = WPF_ASYNCWINDOWPLACEMENT;
        if (e.state == State::Minimized)
        {
            wp.showCmd = SW_SHOWMINNOACTIVE;
            if (e.restoreMax)
                wp.flags |= WPF_RESTORETOMAXIMIZED;
            return SetWindowPlacement(h, &wp);
        }
        wp.showCmd = SW_SHOWNOACTIVATE;
        if (!SetWindowPlacement(h, &wp))
            return false;
        if (e.state == State::Maximized)
        {
            Sleep(60);
            wp.showCmd = SW_SHOWMAXIMIZED; // второй вызов: окно встаёт по масштабу своего экрана (как в PowerToys)
            return SetWindowPlacement(h, &wp);
        }
        // Невидимые рамки вокруг окна — по факту; дважды: при переезде на экран с другим масштабом окно меняет размер само
        for (int pass = 0; pass < 2; ++pass)
        {
            Sleep(80);
            RECT win = {}, frame = {};
            if (!GetWindowRect(h, &win)
                || FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
                break;
            const QMargins border(std::clamp(int(frame.left - win.left), 0, 32), std::clamp(int(frame.top - win.top), 0, 32),
                                  std::clamp(int(win.right - frame.right), 0, 32), std::clamp(int(win.bottom - frame.bottom), 0, 32));
            const QRect t = spot.rect.marginsAdded(border);
            SetWindowPos(h, nullptr, t.x(), t.y(), t.width(), t.height(),
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS | (sizable ? 0 : SWP_NOSIZE));
        }
        return true;
    }

    // Программа переехала при обновлении (…\app-1.0.1\x.exe): берём самую новую соседнюю папку
    QString resolveExe(const QString& exe)
    {
        const QFileInfo fi(exe);
        if (fi.exists())
            return exe;
        QDir root = fi.dir();
        if (!root.dirName().startsWith(QLatin1String("app-")) || !root.cdUp())
            return {};
        for (const QFileInfo& d : root.entryInfoList({QStringLiteral("app-*")}, QDir::Dirs, QDir::Time))
            if (const QString p = d.absoluteFilePath() + QLatin1Char('/') + fi.fileName(); QFileInfo::exists(p))
                return p;
        return {};
    }

    bool launch(const Entry& e)
    {
        const QString exe = e.aumid.isEmpty() ? resolveExe(e.exe) : QStringLiteral("shell:AppsFolder\\") + e.aumid;
        if (exe.isEmpty())
            return false;
        const std::wstring file = (e.aumid.isEmpty() ? QDir::toNativeSeparators(exe) : exe).toStdWString();
        const std::wstring dir = e.aumid.isEmpty() ? QDir::toNativeSeparators(QFileInfo(exe).absolutePath()).toStdWString() : std::wstring();
        SHELLEXECUTEINFOW si = {sizeof(si)};
        si.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        si.lpFile = file.c_str();
        si.lpDirectory = dir.empty() ? nullptr : dir.c_str();
        si.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&si);
    }
}

QList<Monitor> monitors()
{
    QList<Monitor> out;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR h, HDC, LPRECT, LPARAM lp) -> BOOL {
        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(h, &mi))
        {
            UINT x = 96, y = 96;
            GetDpiForMonitor(h, MDT_EFFECTIVE_DPI, &x, &y);
            reinterpret_cast<QList<Monitor>*>(lp)->append({QString::fromWCharArray(mi.szDevice), toRect(mi.rcMonitor), toRect(mi.rcWork),
                                                          int(x), (mi.dwFlags & MONITORINFOF_PRIMARY) != 0});
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    return out;
}

QList<Window> openWindows()
{
    QList<HWND> all;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        reinterpret_cast<QList<HWND>*>(lp)->append(h);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&all));
    const QList<Monitor> mons = monitors();
    const bool admin = elevated(GetCurrentProcess());
    QList<Window> out;
    for (HWND h : std::as_const(all))
    {
        Window w;
        if (describe(h, mons, admin, w))
            out.append(w);
    }
    return out;
}

bool moveToMonitor(quintptr hwnd, const QString& monitor)
{
    const QList<Monitor> mons = monitors();
    const auto to = std::find_if(mons.cbegin(), mons.cend(), [&](const Monitor& m) { return m.name == monitor; });
    Window w;
    const HWND h = reinterpret_cast<HWND>(hwnd);
    if (to == mons.cend() || !IsWindow(h) || !describe(h, mons, elevated(GetCurrentProcess()), w) || w.admin)
        return false;
    // Отступы от угла рабочей области те же; не помещается — place() подожмёт
    Entry e = w.entry;
    e.monitor = monitor;
    if (e.state == State::Minimized)
        e.state = e.restoreMax ? State::Maximized : State::Normal;
    const bool ok = apply(h, e, mons);
    if (ok)
        SetForegroundWindow(h);
    return ok;
}

void run(const QList<Entry>& source)
{
    QList<Entry> saved = source;
    for (Entry& e : saved)
        e.gone = e.aumid.isEmpty() && !QFileInfo::exists(e.exe);
    const QList<Monitor> mons = monitors();
    struct Slot
    {
        HWND hwnd = nullptr;
        ULONGLONG placed = 0;
        bool done = false;
    };
    QList<Slot> slots_(saved.size());
    QSet<quintptr> claimed;
    const ULONGLONG begin = GetTickCount64();
    bool first = true;
    // Окна сцены — наверх в сохранённом порядке: верхнее поднимаем последним. Ждём каждое окно, иначе порядок
    // решает, какая программа ответит быстрее; зависшие не ждём
    const auto raise = [&] {
        for (int i = int(saved.size()) - 1; i >= 0; --i)
            if (const HWND h = slots_[i].hwnd; h && IsWindow(h) && saved[i].state != State::Minimized)
                for (HWND z : {HWND_TOPMOST, HWND_NOTOPMOST})
                    SetWindowPos(h, z, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (IsHungAppWindow(h) ? SWP_ASYNCWINDOWPOS : 0));
    };
    // Порядок сбился, пока программы запускались и вставали на места?
    const auto shuffled = [&] {
        QList<HWND> want, have;
        for (int i = 0; i < saved.size(); ++i)
            if (slots_[i].hwnd && IsWindowVisible(slots_[i].hwnd) && saved[i].state != State::Minimized)
                want.append(slots_[i].hwnd);
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
            if (want.contains(h))
                have.append(h);
        // Человек уже перешёл в другую программу — не лезем поверх неё
        return want != have && want.contains(GetForegroundWindow());
    };
    for (;;)
    {
        QList<Window> open = openWindows();
        open.removeIf([&](const Window& w) { return claimed.contains(w.hwnd); });

        QList<int> waiting;
        QList<Entry> wanted;
        for (int i = 0; i < saved.size(); ++i)
            if (!slots_[i].done && !slots_[i].hwnd)
            {
                waiting.append(i);
                wanted.append(saved[i]);
            }
        const QList<int> found = match(wanted, open);
        for (int k = 0; k < found.size(); ++k)
        {
            if (found[k] < 0)
                continue;
            const int i = waiting[k];
            const Window& w = open[found[k]];
            claimed.insert(w.hwnd);
            slots_[i].hwnd = reinterpret_cast<HWND>(w.hwnd);
            slots_[i].placed = GetTickCount64();
            if (!saved[i].placed())   // места нет: окно не двигаем, только показываем
            {
                if (IsIconic(slots_[i].hwnd))
                    ShowWindowAsync(slots_[i].hwnd, SW_RESTORE);
                slots_[i].done = true;
                continue;
            }
            if (w.admin || !apply(slots_[i].hwnd, saved[i], mons))
                slots_[i].done = true;
        }

        if (first)
        {
            first = false;
            raise(); // уже открытые — наверх
            const QList<int> missing = toLaunch(saved, openWindows());
            QSet<int> starting;
            for (int i : missing)
                if (launch(saved[i]))
                    starting.insert(i);
            // Ждём только окна запущенных сейчас программ: у уже работающей новые окна сами не появятся
            for (int i = 0; i < saved.size(); ++i)
                if (!slots_[i].hwnd && !saved[i].placed())
                    slots_[i].done = true;   // запущена — двигать нечего
                else if (!slots_[i].hwnd
                    && std::none_of(starting.cbegin(), starting.cend(), [&](int s) { return sameProgram(saved[i], saved[s]); }))
                    slots_[i].done = true;
        }

        const ULONGLONG now = GetTickCount64();
        bool pending = false;
        for (int i = 0; i < saved.size(); ++i)
        {
            Slot& s = slots_[i];
            if (s.done)
                continue;
            bool late = now - begin > ULONGLONG(waitSeconds(saved[i].exe)) * 1000;
            // Первое окно программы давно на месте, а остальных нет — не караулим их до конца срока
            for (int j = 0; j < saved.size() && !late; ++j)
                late = j != i && slots_[j].hwnd && now - slots_[j].placed > 20000 && sameProgram(saved[i], saved[j]);
            if (s.hwnd && !IsWindowVisible(s.hwnd))
            {
                claimed.remove(reinterpret_cast<quintptr>(s.hwnd));
                s.hwnd = nullptr; // окно закрылось (заставка) — ждём настоящее
            }
            else if (s.hwnd && now - s.placed >= 1500)
            {
                apply(s.hwnd, saved[i], mons); // многие программы после показа сами возвращают своё место
                s.done = true;
                continue;
            }
            if (late && !s.hwnd)
                s.done = true;
            else
                pending = true;
        }
        if (!pending)
        {
            if (shuffled())
                raise();
            return;
        }
        Sleep(300);
    }
}

int runFromCommandLine(const QString& base64)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const QByteArray args = QByteArray::fromBase64(base64.toLatin1());
    const QList<Entry> entries = fromArgs(QString::fromUtf8(args));
    // Двойной щелчок по плитке не должен запустить программы дважды
    const std::wstring name = (QStringLiteral("Local\\StartMenu.App.Scene.")
                               + QString::fromLatin1(QCryptographicHash::hash(args, QCryptographicHash::Sha1).toHex()))
                                  .toStdWString();
    const HANDLE mutex = CreateMutexW(nullptr, FALSE, name.c_str());
    if (entries.isEmpty() || GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    run(entries);
    if (SUCCEEDED(com))
        CoUninitialize();
    CloseHandle(mutex);
    return 0;
}
}
