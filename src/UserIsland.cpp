#include "UserIsland.h"

#include "Lang.h"
#include "Settings.h"
#include "Shell.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QImageReader>
#include <QJsonDocument>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUuid>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <memory>
#include <vector>
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

namespace UserIsland
{
namespace
{
constexpr int MaxIslands = 24, MaxFiles = 200, MaxLine = 64 * 1024, TextMax = 80, TipMax = 300;
constexpr qint64 MaxBytes = 20ll * 1024 * 1024, LogMax = 200 * 1024;

bool g_on = false, g_read = false;
int g_rev = 0;
QString g_root, g_local;
QList<Def> g_list;
Host* g_host = nullptr;
QHash<QString, View> g_demo, g_mirror;

QString local() { return g_local.isEmpty() ? qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/StartMenu/islands") : g_local; }
QString trustFile() { return local() + QStringLiteral("/trust.json"); }
QString statusFile() { return local() + QStringLiteral("/status.json"); }
QString dirOf(const QString& folder) { return root() + QLatin1Char('/') + folder; }

// Имя папки, а не путь: «..\\что-то» из чужих настроек сюда не проходит
bool goodName(const QString& n)
{
    static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|]"));
    return !n.isEmpty() && n.size() <= 80 && !n.startsWith(QLatin1Char('.')) && !n.startsWith(QLatin1Char('_')) && !n.contains(bad);
}

QByteArray readFile(const QString& path, qint64 max)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > max)
        return {};
    return f.readAll();
}

QJsonObject readObject(const QString& path) { return QJsonDocument::fromJson(readFile(path, 4 * 1024 * 1024)).object(); }

bool writeObject(const QString& path, const QJsonObject& o)
{
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) >= 0 && f.commit();
}

QString clean(const QJsonValue& v, int max)
{
    QString s = v.isDouble() ? QString::number(v.toDouble()) : v.toString();
    for (QChar& c : s)
        if (c.unicode() < 32 && !(max == TipMax && c == QLatin1Char('\n')))
            c = QLatin1Char(' ');
    return s.left(max);
}

const char* const CodeExt[] = {"ps1", "psm1", "py", "js", "mjs", "cjs", "exe", "dll", "cmd", "bat", "rb", "lua"};
bool isCode(const QString& name)
{
    const QString ext = QFileInfo(name).suffix().toLower();
    return std::any_of(std::begin(CodeExt), std::end(CodeExt), [&ext](const char* e) { return ext == QLatin1String(e); });
}

// Правка island.json или кода перезапускает островок; файлы, которые сценарий пишет сам, — нет
QString codeSign(const QString& dir)
{
    QCryptographicHash h(QCryptographicHash::Sha256);
    for (const QFileInfo& f : QDir(dir).entryInfoList(QDir::Files | QDir::Hidden, QDir::Name))
        if (f.fileName() == QLatin1String("island.json") || isCode(f.fileName()))
        {
            h.addData(f.fileName().toUtf8());
            if (f.size() < 1024 * 1024)
                h.addData(readFile(f.filePath(), 1024 * 1024));
            else
                h.addData(QByteArray::number(f.size()) + QByteArray::number(f.lastModified().toMSecsSinceEpoch()));
        }
    return QString::fromLatin1(h.result().toHex());
}

// Программа сценария и её параметры. Пусто — запускать нечем, why — почему
QStringList commandFor(const Def& d, QString* why)
{
    const auto no = [why](const QString& t) {
        if (why)
            *why = t;
        return QStringList();
    };
    if (d.run.isEmpty())
        return {};
    QStringList rest = d.run.mid(1);
    const QString first = QDir::fromNativeSeparators(d.run.first());
    const QString inside = d.dir + QLatin1Char('/') + first;
    const QString ext = QFileInfo(first).suffix().toLower();
    const bool own = !first.contains(QLatin1String("..")) && QDir::isRelativePath(first) && QFileInfo(inside).isFile();
    const auto find = [](const QStringList& names) {
        for (const QString& n : names)
            if (const QString p = QStandardPaths::findExecutable(n); !p.isEmpty() && !p.contains(QLatin1String("WindowsApps"), Qt::CaseInsensitive)) // там заглушки, зовущие в магазин
                return p;
        return QString();
    };
    if (!own)
    {
        if (isCode(first) && ext != QLatin1String("exe"))
            return no(TXT("Нет файла %1").arg(first));
        const QString prog = QDir::isAbsolutePath(first) ? (QFileInfo(first).isFile() ? first : QString()) : first.contains(QLatin1Char('/')) ? QString() : find({first});
        return prog.isEmpty() ? no(TXT("Не найдена программа %1").arg(first)) : QStringList{prog} + rest;
    }
    if (ext == QLatin1String("ps1"))
    {
        // Файл читаем как UTF-8 (Блокнот пишет без метки, и русские буквы иначе портятся). Say и Next-Event — готовые помощники
        const QString ps = qEnvironmentVariable("SystemRoot") + QStringLiteral("/System32/WindowsPowerShell/v1.0/powershell.exe");
        const QString boot = QStringLiteral("$u=New-Object Text.UTF8Encoding $false;[Console]::InputEncoding=$u;[Console]::OutputEncoding=$u;$OutputEncoding=$u;"
                                            "$ProgressPreference='SilentlyContinue';"
                                            "function Say($o){[Console]::Out.WriteLine((ConvertTo-Json $o -Compress -Depth 8));[Console]::Out.Flush()};"
                                            "function Next-Event{$l=[Console]::In.ReadLine();if($null -eq $l){exit 0};ConvertFrom-Json $l};"
                                            "try{. ([scriptblock]::Create([IO.File]::ReadAllText($env:ISLAND_SCRIPT,$u)))}"
                                            "catch{[Console]::Error.WriteLine(('{0}: {1}' -f $_.InvocationInfo.ScriptLineNumber,$_.Exception.Message));exit 1}");
        return QStringList{ps, QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-OutputFormat"), QStringLiteral("Text"),
                           QStringLiteral("-Command"), boot};
    }
    QString prog;
    if (ext == QLatin1String("py"))
        prog = find({QStringLiteral("py"), QStringLiteral("python"), QStringLiteral("python3")});
    else if (ext == QLatin1String("js") || ext == QLatin1String("mjs") || ext == QLatin1String("cjs"))
        prog = find({QStringLiteral("node")});
    else if (ext == QLatin1String("exe"))
        return QStringList{inside} + rest;
    else
        return no(TXT("Такой сценарий не запустить: %1").arg(first));
    if (prog.isEmpty())
        return no(ext == QLatin1String("py") ? TXT("Не найден Python") : TXT("Не найден Node.js"));
    return QStringList{prog, QDir::toNativeSeparators(inside)} + rest;
}

void logTo(const QString& folder, const QString& text)
{
    const QString path = logFile(folder);
    QDir().mkpath(QFileInfo(path).path());
    if (QFileInfo(path).size() > LogMax)
    {
        const QByteArray tail = readFile(path, LogMax * 4).right(LogMax / 2);
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(tail);
    }
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append))
        f.write((QDateTime::currentDateTime().toString(QStringLiteral("dd.MM HH:mm:ss  ")) + text.left(2000) + QStringLiteral("\r\n")).toUtf8());
}

bool elevated()
{
    HANDLE t = nullptr;
    TOKEN_ELEVATION_TYPE type = TokenElevationTypeDefault;
    DWORD n = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t))
    {
        GetTokenInformation(t, TokenElevationType, &type, sizeof(type), &n);
        CloseHandle(t);
    }
    return type == TokenElevationTypeFull;
}

// ---------- окна ----------

QString exeOf(HWND w)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    QString out;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
    {
        wchar_t buf[1024];
        DWORD n = 1024;
        if (QueryFullProcessImageNameW(p, 0, buf, &n))
            out = QFileInfo(QString::fromWCharArray(buf, int(n))).fileName();
        CloseHandle(p);
    }
    return out;
}

QString titleOf(HWND w)
{
    wchar_t buf[512];
    return QString::fromWCharArray(buf, GetWindowTextW(w, buf, 512)); // чужому окну не шлёт сообщений: висящее не задержит
}

bool isAppWindow(HWND w)
{
    if (!IsWindowVisible(w) || GetWindow(w, GW_OWNER) || GetWindowTextLengthW(w) == 0)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    wchar_t cls[64] = {};
    GetClassNameW(w, cls, 64);
    const QString c = QString::fromWCharArray(cls);
    return pid != GetCurrentProcessId() && c != QLatin1String("Progman") && c != QLatin1String("WorkerW") && !c.startsWith(QLatin1String("Shell_"));
}

// «notepad.exe» — по программе, иначе — часть заголовка. Верхнее из подходящих
HWND findWindow(const QString& what)
{
    if (what.trimmed().isEmpty())
        return nullptr;
    const bool byExe = what.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive);
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT))
        if (isAppWindow(w) && (byExe ? exeOf(w).compare(what, Qt::CaseInsensitive) == 0 : titleOf(w).contains(what, Qt::CaseInsensitive)))
            return w;
    return nullptr;
}

void openTarget(const QString& target, const QString& args, const QString& dir)
{
    if (WinShell::testRun(target))
        return;
    // В стороне: сетевая папка или заснувший диск не должны держать панель
    QThreadPool::globalInstance()->start([target, args, dir] {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        SHELLEXECUTEINFOW si{};
        si.cbSize = sizeof(si);
        si.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        const std::wstring f = target.toStdWString(), a = args.toStdWString(), d = dir.toStdWString();
        si.lpFile = f.c_str();
        si.lpParameters = a.empty() ? nullptr : a.c_str();
        si.lpDirectory = d.c_str();
        si.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&si);
        if (com)
            CoUninitialize();
    });
}

QString expand(const QString& s)
{
    const std::wstring in = s.toStdWString();
    wchar_t buf[4096];
    const DWORD n = ExpandEnvironmentStringsW(in.c_str(), buf, 4096);
    return n > 0 && n <= 4096 ? QString::fromWCharArray(buf, int(n) - 1) : s;
}

const QHash<QString, char16_t>& glyphs()
{
    static const QHash<QString, char16_t> map{
        {"home", 0xE80F}, {"play", 0xE768}, {"pause", 0xE769}, {"stop", 0xE71A}, {"star", 0xE734}, {"heart", 0xEB51}, {"bolt", 0xE945}, {"timer", 0xE916},
        {"clock", 0xE823}, {"bell", 0xEA8F}, {"folder", 0xE8B7}, {"code", 0xE943}, {"check", 0xE73E}, {"cross", 0xE711}, {"globe", 0xE774}, {"music", 0xE8D6},
        {"file", 0xE7C3}, {"mail", 0xE715}, {"chart", 0xE9D9}, {"cup", 0xEC32}, {"gear", 0xE713}, {"camera", 0xE722}, {"apps", 0xE71D}, {"download", 0xE896},
        {"pin", 0xE718}, {"people", 0xE716}, {"screen", 0xE7F4}, {"sun", 0xE706}, {"moon", 0xE708}, {"cart", 0xE7BF}, {"list", 0xE8FD}, {"edit", 0xE70F}};
    return map;
}
}

// ---------- папки ----------

QString kindId(const QString& folder) { return QStringLiteral("my:") + folder; }
bool isMine(const QString& id) { return id.startsWith(QLatin1String("my:")); }
QString folderOf(const QString& id) { return isMine(id) ? id.mid(3) : QString(); }

void setEnabled(bool on)
{
    if (on == g_on)
        return;
    g_on = on;
    g_read = false;
    ++g_rev;
}
bool enabled() { return g_on; }

QString root() { return g_root.isEmpty() ? QFileInfo(Settings::filePath()).path() + QStringLiteral("/islands") : g_root; }

void setRoots(const QString& islands, const QString& localDir)
{
    g_root = islands;
    g_local = localDir;
    g_read = false;
    g_list.clear();
    ++g_rev;
}

Def read(const QString& dir)
{
    Def d;
    d.dir = QDir::cleanPath(dir);
    d.id = QFileInfo(d.dir).fileName();
    d.title = d.text = d.id;
    d.icon = QStringLiteral("code");
    QFile f(d.dir + QStringLiteral("/island.json"));
    if (!f.open(QIODevice::ReadOnly) || f.size() > 256 * 1024)
    {
        d.error = TXT("Нет файла %1").arg(QStringLiteral("island.json"));
        return d;
    }
    QByteArray raw = f.readAll();
    if (raw.startsWith("\xEF\xBB\xBF"))
        raw.remove(0, 3);
    QJsonParseError e;
    const QJsonObject o = QJsonDocument::fromJson(raw, &e).object();
    if (e.error != QJsonParseError::NoError)
    {
        d.error = TXT("Ошибка в island.json, строка %1").arg(raw.left(e.offset).count('\n') + 1);
        return d;
    }
    if (const QString t = clean(o["title"], TextMax).trimmed(); !t.isEmpty())
        d.title = t;
    d.desc = clean(o["about"], TipMax);
    d.text = o.contains(QLatin1String("text")) ? clean(o["text"], TextMax) : d.title;
    d.sub = clean(o["sub"], TextMax);
    d.tip = clean(o["tip"], TipMax);
    if (o.contains(QLatin1String("icon")))
        d.icon = clean(o["icon"], TextMax);
    const int w = o["width"].toInt();
    d.width = w <= 0 ? 0 : qBound(44, w, 320);
    d.every = qBound(0, o["every"].toInt(), 86400);
    d.answer = qBound(0, o["answer"].toInt(), 3600);
    if (o["run"].isArray())
        for (const QJsonValue& v : o["run"].toArray())
            d.run << v.toString();
    else if (const QString r = o["run"].toString().trimmed(); !r.isEmpty())
        d.run << r;
    d.on = o["on"].toObject();
    for (const QJsonValue& v : o["events"].toArray())
        d.events.insert(v.toString());
    return d;
}

QList<Def> onDisk()
{
    QList<Def> out;
    for (const QFileInfo& f : QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase))
        if (goodName(f.fileName()) && !f.isSymLink() && !f.isJunction() && out.size() < MaxIslands && QFileInfo::exists(f.filePath() + QStringLiteral("/island.json")))
            out.append(read(f.filePath()));
    return out;
}

const QList<Def>& all()
{
    if (!g_read)
    {
        g_read = true;
        g_list = g_on ? onDisk() : QList<Def>();
    }
    return g_list;
}

int revision() { return g_rev; }

bool rescan()
{
    const QList<Def> was = g_list;
    const bool had = g_read;
    g_read = false;
    const QList<Def>& now = all();
    bool same = had && was.size() == now.size();
    for (qsizetype i = 0; same && i < now.size(); ++i)
        same = was[i].id == now[i].id && was[i].title == now[i].title && was[i].text == now[i].text && was[i].sub == now[i].sub && was[i].icon == now[i].icon
               && was[i].tip == now[i].tip && was[i].desc == now[i].desc && was[i].width == now[i].width && was[i].error == now[i].error;
    if (!same)
        ++g_rev;
    return !same;
}

const Def* find(const QString& folder)
{
    for (const Def& d : all())
        if (d.id == folder)
            return &d;
    return nullptr;
}

bool exists(const QString& id)
{
    const QString f = folderOf(id);
    return goodName(f) && QFileInfo(dirOf(f)).isDir();
}

// ---------- доверие ----------

QString fingerprint(const QString& folder)
{
    const QString dir = dirOf(folder);
    QStringList names;
    qint64 total = 0;
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString rel = QDir(dir).relativeFilePath(it.next());
        if (rel == QLatin1String(".own") || rel.startsWith(QLatin1String("data/"), Qt::CaseInsensitive))
            continue;
        names << rel;
        total += it.fileInfo().size();
        if (names.size() > MaxFiles || total > MaxBytes)
            return {};
    }
    names.sort();
    QCryptographicHash h(QCryptographicHash::Sha256);
    for (const QString& n : names)
    {
        QFile f(dir + QLatin1Char('/') + n);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        h.addData(n.toUtf8() + '\0' + QByteArray::number(f.size()) + '\0');
        h.addData(&f);
    }
    return QString::fromLatin1(h.result().toHex());
}

Trust trust(const QString& folder)
{
    const QJsonObject t = readObject(trustFile())[folder].toObject();
    // «Свой» — по случайной метке в папке: чужая папка с тем же именем её не знает
    const QString own = t["own"].toString();
    if (!own.isEmpty() && QString::fromLatin1(readFile(dirOf(folder) + QStringLiteral("/.own"), 256)).trimmed() == own)
        return Trust::Own;
    const QString sum = t["sum"].toString();
    return !sum.isEmpty() && sum == fingerprint(folder) ? Trust::Allowed : Trust::Ask;
}

void allow(const QString& folder, const QString& seen)
{
    if (seen.isEmpty() || seen != fingerprint(folder))
        return;
    QJsonObject t = readObject(trustFile());
    t[folder] = QJsonObject{{"sum", seen}};
    writeObject(trustFile(), t);
}

void makeOwn(const QString& folder)
{
    const QString mark = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QFile f(dirOf(folder) + QStringLiteral("/.own"));
    if (!f.open(QIODevice::WriteOnly) || f.write(mark.toLatin1()) < 0)
        return;
    f.close();
    SetFileAttributesW(reinterpret_cast<const wchar_t*>(f.fileName().utf16()), FILE_ATTRIBUTE_HIDDEN);
    QJsonObject t = readObject(trustFile());
    t[folder] = QJsonObject{{"own", mark}};
    writeObject(trustFile(), t);
}

QStringList iconNames()
{
    QStringList out = glyphs().keys();
    out.sort();
    return out;
}

QStringList files(const QString& folder)
{
    QStringList out;
    const QString dir = dirOf(folder);
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext() && out.size() <= MaxFiles)
        if (const QString rel = QDir(dir).relativeFilePath(it.next()); rel != QLatin1String(".own"))
            out << rel;
    out.sort(Qt::CaseInsensitive);
    return out;
}

QString contents(const QString& folder)
{
    QStringList order = files(folder);
    if (order.removeAll(QStringLiteral("island.json")))
        order.prepend(QStringLiteral("island.json"));
    QString out;
    for (const QString& n : std::as_const(order))
    {
        const QByteArray raw = readFile(dirOf(folder) + QLatin1Char('/') + n, 512 * 1024);
        const bool text = !raw.isEmpty() && !raw.contains('\0');
        out += QStringLiteral("── ") + n + QStringLiteral(" ──\n") + (text ? QString::fromUtf8(raw) : TXT("(не текст: показать нельзя)")) + QStringLiteral("\n\n");
    }
    return out;
}

QString startsWith(const Def& d)
{
    return d.run.join(QLatin1Char(' '));
}

QString logFile(const QString& folder) { return local() + QLatin1Char('/') + folder + QStringLiteral(".log"); }

QHash<QString, Status> status()
{
    QHash<QString, Status> out;
    const QJsonObject o = readObject(statusFile());
    for (auto it = o.begin(); it != o.end(); ++it)
        out.insert(it.key(), {it.value().toObject()["state"].toString(), it.value().toObject()["text"].toString()});
    return out;
}

bool remove(const QString& folder)
{
    if (!goodName(folder) || !QFile::moveToTrash(dirOf(folder)))
        return false;
    QJsonObject t = readObject(trustFile());
    t.remove(folder);
    writeObject(trustFile(), t);
    return true;
}

// ---------- вид ----------

View viewOf(const QString& folder)
{
    View v;
    if (g_host && g_host->view(folder, &v))
        return v;
    if (g_demo.contains(folder))
        return g_demo.value(folder);
    if (g_mirror.contains(folder))
        return g_mirror.value(folder);
    if (const Def* d = find(folder))
        v = {d->dir, d->text, d->sub, d->icon, d->tip, -1, d->width, !d->error.isEmpty(), false};
    return v;
}

void setMirror(const QString& folder, const View& v) { g_mirror.insert(folder, v); }
void clearMirror() { g_mirror.clear(); }
void setDemoView(const QString& folder, const View& v) { g_demo.insert(folder, v); }

bool drawIcon(QPainter& p, const QRectF& r, const QString& icon, const QString& dir, const QColor& ink)
{
    if (icon.isEmpty())
        return false;
    p.save();
    const char16_t code = glyphs().value(icon.toLower(), 0);
    const bool raw = icon.size() == 1 && icon.at(0).unicode() >= 0xE000 && icon.at(0).unicode() < 0xF900;
    if (code || raw)
    {
        QFont f(QStringLiteral("Segoe MDL2 Assets"));
        f.setPixelSize(qRound(r.height()));
        p.setFont(f);
        p.setPen(ink);
        p.drawText(r.adjusted(-4, -4, 4, 4), Qt::AlignCenter, code ? QString(QChar(code)) : icon);
    }
    else if (icon.contains(QLatin1Char('.')) && icon == QFileInfo(icon).fileName()) // только файл из своей папки, без путей
    {
        static QHash<QString, QPixmap> cache;
        const QFileInfo f(dir + QLatin1Char('/') + icon);
        const int px = qMax(1, qRound(r.height() * p.device()->devicePixelRatioF()));
        const QString key = f.filePath() + QLatin1Char('|') + QString::number(f.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') + QString::number(px);
        if (!cache.contains(key))
        {
            QImageReader in(f.filePath());
            QPixmap pix;
            if (const QSize s = in.size(); s.isValid() && s.width() <= 4096 && s.height() <= 4096)
            {
                in.setScaledSize(s.scaled(px, px, Qt::KeepAspectRatio));
                pix = QPixmap::fromImage(in.read());
            }
            if (cache.size() > 100)
                cache.clear();
            cache.insert(key, pix);
        }
        const QPixmap& pix = cache[key];
        if (pix.isNull())
        {
            p.restore();
            return false;
        }
        QRectF to(QPointF(), QSizeF(pix.size()).scaled(r.size(), Qt::KeepAspectRatio));
        to.moveCenter(r.center());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(to, pix, QRectF(pix.rect()));
    }
    else // эмодзи или пара букв
    {
        QFont f(QStringLiteral("Segoe UI Emoji"));
        f.setPixelSize(qRound(r.height() * 0.9));
        p.setFont(f);
        p.setPen(ink);
        p.drawText(r.adjusted(-6, -4, 6, 4), Qt::AlignCenter, icon.left(8));
    }
    p.restore();
    return true;
}

// ---------- исполнитель ----------

struct Host::Run
{
    Def def;
    QString sign;                      // отпечаток кода: изменился — перезапуск
    View v;
    QObject* ctx = nullptr;            // живёт, пока жив этот запуск: ожидания цепочек обрываются вместе с ним
    QProcess* proc = nullptr;
    HANDLE job = nullptr;
    HANDLE in = nullptr;               // вход сценария: свой канал, запись не ждёт
    QByteArray buf;
    QString lastErr;
    QSet<QString> busy;                // события, чья цепочка ещё ждёт
    QTimer* every = nullptr;
    QTimer* answer = nullptr;
    QTimer* single = nullptr;          // нажатие ждёт, не станет ли двойным
    int crashes = 0;
    qint64 crashAt = 0, clickAt = 0, touchedAt = -100000;
    qint64 rateAt = 0, noteAt = -100000, openAt = -100000;
    int rate = 0, opens = 0;
    bool started = false;              // «start» уже отправлен этому процессу
};

namespace
{
qint64 nowMs()
{
    static QElapsedTimer t = [] { QElapsedTimer e; e.start(); return e; }();
    return t.elapsed();
}
}

Host* Host::get()
{
    if (!g_host)
        g_host = new Host(QCoreApplication::instance());
    return g_host;
}
Host* Host::running() { return g_host; }

Host::Host(QObject* parent) : QObject(parent)
{
    const auto timer = [this](int ms, bool single, auto fn) {
        auto* t = new QTimer(this);
        t->setInterval(ms);
        t->setSingleShot(single);
        connect(t, &QTimer::timeout, this, fn);
        return t;
    };
    m_scan = timer(300, true, [this] { refresh(); });
    m_paint = timer(33, true, [this] {
        for (const QString& f : std::exchange(m_dirty, {}))
            emit changed(f);
    });
    m_status = timer(400, true, [this] { saveStatus(); });
    m_window = timer(500, false, [this] { pollWindow(); });
    m_watch = new QFileSystemWatcher(this);
    connect(m_watch, &QFileSystemWatcher::directoryChanged, m_scan, qOverload<>(&QTimer::start));
    connect(m_watch, &QFileSystemWatcher::fileChanged, m_scan, qOverload<>(&QTimer::start));
}

Host::~Host()
{
    for (Run* r : std::as_const(m_runs))
    {
        stop(r);
        delete r;
    }
    m_runs.clear();
    if (g_host == this)
        g_host = nullptr;
}

void Host::watch()
{
    QStringList want;
    if (enabled())
    {
        want << root();
        for (const Def& d : all())
        {
            want << d.dir;
            for (const QFileInfo& f : QDir(d.dir).entryInfoList(QDir::Files))
                if (f.fileName() == QLatin1String("island.json") || isCode(f.fileName()))
                    want << f.filePath();
        }
    }
    const QStringList had = m_watch->files() + m_watch->directories();
    QStringList drop, add;
    for (const QString& p : had)
        if (!want.contains(p))
            drop << p;
    for (const QString& p : std::as_const(want))
        if (!had.contains(p) && QFileInfo::exists(p))
            add << p;
    if (!drop.isEmpty())
        m_watch->removePaths(drop);
    if (!add.isEmpty())
        m_watch->addPaths(add);
}

void Host::refresh()
{
    const bool listed = rescan();
    for (Run* r : m_runs.values())
    {
        const Def* d = find(r->def.id);
        if (!d)
        {
            stop(r);
            m_runs.remove(r->def.id);
            delete r;
            continue;
        }
        const bool ask = trust(d->id) == Trust::Ask;
        if (codeSign(d->dir) != r->sign || ask != r->v.ask)
        {
            stop(r);
            r->def = *d;
            r->crashes = 0;
            build(r);
        }
    }
    watch();
    m_status->start();
    if (listed)
        emit listChanged();
}

void Host::sync(const QStringList& folders)
{
    for (Run* r : m_runs.values())
        if (!folders.contains(r->def.id) || !find(r->def.id))
        {
            stop(r);
            m_runs.remove(r->def.id);
            delete r;
        }
    for (const QString& f : folders)
        if (const Def* d = find(f); d && !m_runs.contains(f))
        {
            auto* r = new Run;
            r->def = *d;
            m_runs.insert(f, r);
            build(r);
        }
    watch();
    m_status->start();
}

// Поставить островок: вид из файла, проверка доверия, запуск
void Host::build(Run* r)
{
    const Def& d = r->def;
    r->sign = codeSign(d.dir);
    r->v = {d.dir, d.text, d.sub, d.icon, d.tip, -1, d.width, false, false};
    r->ctx = new QObject(this);
    r->started = false;
    touch(r);
    if (!d.error.isEmpty())
    {
        fail(r, d.error);
        return;
    }
    if (trust(d.id) == Trust::Ask)
    {
        r->v = {d.dir, d.title, TXT("нужно разрешение"), QStringLiteral("code"), TXT("Нажмите, чтобы посмотреть, что внутри, и разрешить"), -1, 0, false, true};
        return;
    }
    if (elevated())
    {
        fail(r, TXT("Панель запущена от администратора: свои островки не работают"));
        return;
    }
    if (d.every > 0)
    {
        r->every = new QTimer(r->ctx);
        r->every->setInterval(d.every * 1000);
        connect(r->every, &QTimer::timeout, this, [this, r] { push(r, QStringLiteral("timer"), {}); });
        r->every->start();
    }
    const bool window = std::any_of(m_runs.cbegin(), m_runs.cend(), [](const Run* x) { return x->def.events.contains(QStringLiteral("window")) || x->def.on.contains(QStringLiteral("window")); });
    if (window && !m_window->isActive())
        m_window->start();
    if (d.run.isEmpty())
        push(r, QStringLiteral("start"), {});
    else
        start(r);
}

void Host::start(Run* r)
{
    if (r->proc || r->def.run.isEmpty() || r->v.ask)
        return;
    QString why;
    const QStringList cmd = commandFor(r->def, &why);
    if (cmd.isEmpty())
    {
        fail(r, why);
        return;
    }
    r->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_JOB_MEMORY | JOB_OBJECT_LIMIT_PRIORITY_CLASS;
    lim.BasicLimitInformation.ActiveProcessLimit = 32;
    lim.BasicLimitInformation.PriorityClass = BELOW_NORMAL_PRIORITY_CLASS;
    lim.JobMemoryLimit = SIZE_T(1024) * 1024 * 1024;
    if (!r->job || !SetInformationJobObject(r->job, JobObjectExtendedLimitInformation, &lim, sizeof(lim)))
    {
        fail(r, TXT("Не удалось запустить"));
        return;
    }
    auto* p = new QProcess(r->ctx);
    r->proc = p;
    r->buf.clear();
    r->lastErr.clear();
    r->started = false;
    p->setWorkingDirectory(r->def.dir);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("ISLAND_DIR"), QDir::toNativeSeparators(r->def.dir));
    env.insert(QStringLiteral("ISLAND_SCRIPT"), QDir::toNativeSeparators(r->def.dir + QLatin1Char('/') + r->def.run.first()));
    env.insert(QStringLiteral("ISLAND_LANG"), Lang::current());
    env.insert(QStringLiteral("PYTHONUTF8"), QStringLiteral("1"));
    p->setProcessEnvironment(env);
    // Вход — обычный канал, а не канал QProcess: тот открыт для отложенного чтения, и PowerShell, уже ждущий строку, её не получает.
    // Запись без ожидания: сценарий не читает — канал полон, панель не виснет
    HANDLE childIn = nullptr;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    DWORD noWait = PIPE_READMODE_BYTE | PIPE_NOWAIT;
    if (!CreatePipe(&childIn, &r->in, &sa, 256 * 1024) || !SetHandleInformation(r->in, HANDLE_FLAG_INHERIT, 0) || !SetNamedPipeHandleState(r->in, &noWait, nullptr, nullptr))
    {
        if (childIn)
            CloseHandle(childIn);
        fail(r, TXT("Не удалось запустить"));
        return;
    }
    const auto closeChildIn = qScopeGuard([childIn] { CloseHandle(childIn); });
    p->setStandardInputFile(QProcess::nullDevice());
    p->setProgram(cmd.first());
    p->setArguments(cmd.mid(1));

    // Процесс рождается уже внутри задания: ни мгновения без ограничений
    struct Start
    {
        STARTUPINFOEXW ex{};
        std::vector<char> mem;
        HANDLE job = nullptr;
        ~Start()
        {
            if (ex.lpAttributeList)
                DeleteProcThreadAttributeList(ex.lpAttributeList);
        }
    };
    const auto st = std::make_shared<Start>();
    st->job = r->job;
    SIZE_T need = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &need);
    st->mem.resize(need);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(st->mem.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &need))
    {
        fail(r, TXT("Не удалось запустить"));
        return;
    }
    st->ex.lpAttributeList = list;
    if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &st->job, sizeof(HANDLE), nullptr, nullptr))
    {
        fail(r, TXT("Не удалось запустить"));
        return;
    }
    p->setCreateProcessArgumentsModifier([st, childIn](QProcess::CreateProcessArguments* a) {
        a->flags |= CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT;
        static_cast<STARTUPINFOW&>(st->ex.StartupInfo) = *reinterpret_cast<STARTUPINFOW*>(a->startupInfo);
        st->ex.StartupInfo.cb = sizeof(STARTUPINFOEXW);
        st->ex.StartupInfo.hStdInput = childIn;
        a->startupInfo = reinterpret_cast<Q_STARTUPINFO*>(&st->ex);
    });
    connect(p, &QProcess::readyReadStandardOutput, this, [this, r] { feed(r); });
    connect(p, &QProcess::readyReadStandardError, this, [r, p] {
        for (const QByteArray& l : p->readAllStandardError().left(16 * 1024).split('\n'))
            if (const QString t = QString::fromUtf8(l).trimmed(); !t.isEmpty())
            {
                logTo(r->def.id, t);
                if (r->lastErr.isEmpty()) // первая строка ошибки понятнее последней
                    r->lastErr = t.left(200);
            }
    });
    connect(p, &QProcess::errorOccurred, this, [this, r](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            fail(r, TXT("Не удалось запустить"));
    });
    connect(p, &QProcess::finished, this, [this, r, p](int code, QProcess::ExitStatus how) {
        if (r->proc != p)
            return;
        feed(r);
        p->deleteLater();
        if (r->proc != p) // остановлен за поток сообщений
            return;
        r->proc = nullptr;
        if (r->in)
            CloseHandle(std::exchange(r->in, nullptr));
        if (r->job)
            CloseHandle(std::exchange(r->job, nullptr));
        if (how == QProcess::NormalExit && code == 0) // сделал своё и вышел: следующее событие запустит снова
            return;
        const QString why = r->lastErr.isEmpty() ? TXT("Остановился с кодом %1").arg(code) : TXT("Остановился: %1").arg(r->lastErr);
        const qint64 now = nowMs();
        if (now - r->crashAt > 10 * 60000)
            r->crashes = 0;
        r->crashAt = now;
        const int n = ++r->crashes;
        fail(r, why);
        if (n <= 3) // три попытки, потом ждём нажатия
            QTimer::singleShot(n == 1 ? 2000 : n == 2 ? 10000 : 30000, r->ctx, [this, r] {
                if (!r->proc)
                    start(r);
            });
    });
    p->start();
    if (r->proc != p)
        return;
    if (!r->answer)
    {
        r->answer = new QTimer(r->ctx);
        r->answer->setSingleShot(true);
        connect(r->answer, &QTimer::timeout, this, [this, r] { fail(r, TXT("Не отвечает")); });
    }
    push(r, QStringLiteral("start"), {{"lang", Lang::current()}});
    if (r->proc == p && !m_track.isEmpty() && r->def.events.contains(QStringLiteral("track"))) // музыка уже играет: смены можно ждать долго
        push(r, QStringLiteral("track"), m_track);
    if (r->v.fault) // проработал три секунды — считаем, что ожил, даже если молчит
        QTimer::singleShot(3000, r->ctx, [this, r, p] {
            if (r->proc != p || !r->v.fault)
                return;
            r->v.fault = false;
            r->v.tip = r->def.tip;
            touch(r);
            m_status->start();
        });
    m_status->start();
}

// Остановить процесс и всё, что он запустил (кроме открытого через open)
void Host::stop(Run* r)
{
    QProcess* p = std::exchange(r->proc, nullptr);
    if (p)
    {
        p->disconnect(this);
    }
    if (r->in)
        CloseHandle(std::exchange(r->in, nullptr));
    if (r->job)
    {
        TerminateJobObject(r->job, 1);
        CloseHandle(std::exchange(r->job, nullptr));
    }
    if (p)
    {
        p->setParent(nullptr);
        if (p->state() == QProcess::NotRunning || p->waitForFinished(1000))
            delete p;
        else
        {
            connect(p, &QProcess::finished, p, &QObject::deleteLater);
            p->kill();
        }
    }
    delete std::exchange(r->ctx, nullptr); // вместе с таймерами и ожиданиями
    r->every = r->answer = r->single = nullptr;
    r->busy.clear();
}

void Host::fail(Run* r, const QString& why)
{
    logTo(r->def.id, why);
    if (QProcess* p = std::exchange(r->proc, nullptr))
    {
        p->disconnect(this);
        if (r->job)
            TerminateJobObject(r->job, 1);
        connect(p, &QProcess::finished, p, &QObject::deleteLater);
        if (p->state() == QProcess::NotRunning)
            p->deleteLater();
    }
    if (r->in)
        CloseHandle(std::exchange(r->in, nullptr));
    if (r->job)
        CloseHandle(std::exchange(r->job, nullptr));
    if (r->answer)
        r->answer->stop();
    r->v.fault = true;
    r->v.tip = why;
    touch(r);
    m_status->start();
}

void Host::feed(Run* r)
{
    if (!r->proc)
        return;
    r->buf += r->proc->readAllStandardOutput();
    for (qsizetype at; (at = r->buf.indexOf('\n')) >= 0;)
    {
        const QByteArray line = r->buf.left(at).trimmed();
        r->buf.remove(0, at + 1);
        if (line.isEmpty())
            continue;
        const qint64 now = nowMs();
        if (now - r->rateAt >= 1000)
        {
            r->rateAt = now;
            r->rate = 0;
        }
        if (++r->rate > 60)
        {
            if (r->rate > 1000)
            {
                fail(r, TXT("Слишком много сообщений"));
                return;
            }
            continue; // лишнее просто не показываем
        }
        if (r->answer)
            r->answer->stop();
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (doc.isNull())
        {
            logTo(r->def.id, QString::fromUtf8(line)); // обычный вывод сценария — в журнал
            continue;
        }
        if (r->v.fault)
        {
            r->v.fault = false; // ожил
            r->v.tip = r->def.tip;
            touch(r);
            m_status->start();
        }
        if (doc.isArray())
            chain(r, {}, doc.array(), {});
        else
            act(r, doc.object(), {}, true);
        if (!r->proc)
            return;
    }
    if (r->buf.size() > MaxLine)
        fail(r, TXT("Слишком длинная строка"));
}

void Host::touch(Run* r)
{
    m_dirty.insert(r->def.id);
    if (!m_paint->isActive())
        m_paint->start();
}

// Одно действие. Ключей может быть несколько сразу: {"text": "Готово", "open": "C:\\отчёт.pdf"}
void Host::act(Run* r, const QJsonObject& a, const QJsonObject& ev, bool fromScript)
{
    const View was = r->v;
    if (a.contains(QLatin1String("text")))
        r->v.text = clean(a["text"], TextMax);
    if (a.contains(QLatin1String("sub")))
        r->v.sub = clean(a["sub"], TextMax);
    if (a.contains(QLatin1String("icon")))
        r->v.icon = clean(a["icon"], TextMax);
    if (a.contains(QLatin1String("tip")))
        r->v.tip = clean(a["tip"], TipMax);
    if (a.contains(QLatin1String("bar")))
        r->v.bar = a["bar"].isDouble() ? qBound(-1.0, a["bar"].toDouble(), 100.0) : -1;
    if (was.text != r->v.text || was.sub != r->v.sub || was.icon != r->v.icon || was.tip != r->v.tip || was.bar != r->v.bar)
        touch(r);

    const qint64 now = nowMs();
    if (QString what = a["open"].toString().trimmed(); !what.isEmpty())
    {
        if (now - r->openAt > 10000)
        {
            r->openAt = now;
            r->opens = 0;
        }
        if (++r->opens > 8)
            logTo(r->def.id, TXT("Слишком часто открывает: пропущено"));
        else
        {
            QString args = a["args"].toString();
            QStringList quoted;
            for (const QJsonValue& f : ev["files"].toArray())
                quoted << QLatin1Char('"') + QDir::toNativeSeparators(f.toString()) + QLatin1Char('"');
            args.replace(QLatin1String("{files}"), quoted.join(QLatin1Char(' ')));
            args.replace(QLatin1String("{file}"), quoted.value(0));
            if (what == QLatin1String("{file}"))
                what = ev["files"].toArray().first().toString();
            what = expand(what);
            if (QDir::isRelativePath(what) && !what.contains(QLatin1String("..")) && !what.contains(QLatin1Char(':')) && QFileInfo::exists(r->def.dir + QLatin1Char('/') + what))
                what = r->def.dir + QLatin1Char('/') + what;
            if (!what.contains(QLatin1String("://")))
                what = QDir::toNativeSeparators(what);
            openTarget(what, expand(args), QDir::toNativeSeparators(r->def.dir));
        }
    }
    if (const QString what = a["close"].toString(); !what.trimmed().isEmpty())
        if (HWND w = findWindow(what); w && !WinShell::testRun(what))
            PostMessageW(w, WM_CLOSE, 0, 0); // мягко: программа сама спросит про несохранённое
    if (a["menu"].isArray() && now - r->touchedAt < 5000) // список — только в ответ на человека
    {
        r->touchedAt = -100000;
        emit menu(r->def.id, a["menu"].toArray());
    }
    if (const QString t = clean(a["note"], TextMax).trimmed(); !t.isEmpty())
    {
        if (now - r->noteAt >= 5000)
        {
            r->noteAt = now;
            emit note(r->def.id, t);
        }
        else
            logTo(r->def.id, TXT("Слишком часто напоминает: пропущено"));
    }
    if (a.contains(QLatin1String("log")))
        logTo(r->def.id, clean(a["log"], 2000));
    if (a["do"].isArray() && fromScript)
        chain(r, {}, a["do"].toArray(), ev);
}

// Действия по порядку; wait и waitWindow откладывают остальные
void Host::chain(Run* r, const QString& key, QJsonArray left, const QJsonObject& ev)
{
    QObject* ctx = r->ctx;
    while (!left.isEmpty())
    {
        const QJsonObject a = left.takeAt(0).toObject();
        if (const QString what = a["waitWindow"].toString(); !what.isEmpty())
        {
            r->busy.insert(key);
            auto* t = new QTimer(ctx);
            const qint64 until = nowMs() + qBound(1, a["timeout"].toInt(30), 600) * 1000ll;
            connect(t, &QTimer::timeout, this, [this, r, key, left, ev, t, what, until] {
                const bool there = findWindow(what);
                if (!there && nowMs() < until)
                    return;
                t->stop();
                t->deleteLater();
                r->busy.remove(key);
                if (there)
                    chain(r, key, left, ev);
                else
                    logTo(r->def.id, TXT("Не дождался окна: %1").arg(what));
            });
            t->start(300);
            return;
        }
        if (a["wait"].isDouble())
        {
            r->busy.insert(key);
            QTimer::singleShot(qBound(0, int(a["wait"].toDouble() * 1000), 3600 * 1000), ctx, [this, r, key, left, ev] {
                r->busy.remove(key);
                chain(r, key, left, ev);
            });
            return;
        }
        act(r, a, ev, false);
    }
}

void Host::push(Run* r, const QString& event, const QJsonObject& extra)
{
    QJsonObject ev = extra;
    ev["event"] = event;
    if (event == QLatin1String("click") || event == QLatin1String("double") || event == QLatin1String("right") || event == QLatin1String("menu") || event == QLatin1String("wheel")
        || event == QLatin1String("drop"))
        r->touchedAt = nowMs();
    if (const QJsonValue list = r->def.on.value(event); !list.isUndefined() && !(event != QLatin1String("wheel") && r->busy.contains(event)))
        chain(r, event, list.isArray() ? list.toArray() : QJsonArray{list}, ev);
    if (r->def.run.isEmpty())
        return;
    if (!r->proc)
    {
        // Упавший по таймеру не поднимаем: только человек или запланированная попытка
        if (r->v.fault && event != QLatin1String("click") && event != QLatin1String("double"))
            return;
        start(r);
        if (!r->proc || event == QLatin1String("start"))
            return;
    }
    if (event == QLatin1String("start") && std::exchange(r->started, true))
        return;
    const QByteArray line = QJsonDocument(ev).toJson(QJsonDocument::Compact) + '\n';
    DWORD put = 0;
    if (!r->in || !WriteFile(r->in, line.constData(), DWORD(line.size()), &put, nullptr))
        return; // уже закрывается: о конце скажет finished
    if (put < DWORD(line.size())) // не читает, канал полон
    {
        fail(r, TXT("Не отвечает"));
        return;
    }
    if (r->def.answer > 0 && r->answer && !r->answer->isActive() && event != QLatin1String("start") && event != QLatin1String("timer") && event != QLatin1String("leave"))
        r->answer->start(r->def.answer * 1000);
}

bool Host::wants(const QString& folder, const QString& event) const
{
    const Run* r = m_runs.value(folder);
    if (!r || r->v.ask)
        return false;
    static const QSet<QString> usual{QStringLiteral("click"), QStringLiteral("wheel"), QStringLiteral("menu"), QStringLiteral("timer"), QStringLiteral("start")};
    return r->def.on.contains(event) || r->def.events.contains(event) || (!r->def.run.isEmpty() && usual.contains(event));
}

void Host::send(const QString& folder, const QString& event, const QJsonObject& extra)
{
    if (wants(folder, event))
        push(m_runs.value(folder), event, extra);
}

void Host::click(const QString& folder)
{
    Run* r = m_runs.value(folder);
    if (!r || r->v.ask)
        return;
    if (r->v.fault && !r->proc)
    {
        restart(folder);
        return;
    }
    if (!wants(folder, QStringLiteral("double"))) // двойного не ждёт — отвечаем сразу
    {
        send(folder, QStringLiteral("click"));
        return;
    }
    if (!r->single)
    {
        r->single = new QTimer(r->ctx);
        r->single->setSingleShot(true);
        connect(r->single, &QTimer::timeout, this, [this, folder] { send(folder, QStringLiteral("click")); });
    }
    if (r->single->isActive())
    {
        r->single->stop();
        send(folder, QStringLiteral("double"));
    }
    else
        r->single->start(int(GetDoubleClickTime()));
}

void Host::choose(const QString& folder, const QJsonObject& item)
{
    Run* r = m_runs.value(folder);
    if (!r || r->v.ask)
        return;
    r->touchedAt = nowMs();
    if (item["do"].isArray())
        chain(r, QStringLiteral("menu"), item["do"].toArray(), {});
    else
        push(r, QStringLiteral("menu"), {{"id", item["id"]}, {"text", item["text"]}});
}

void Host::restart(const QString& folder)
{
    Run* r = m_runs.value(folder);
    if (!r)
        return;
    stop(r);
    r->crashes = 0;
    if (const Def* d = find(folder))
        r->def = *d;
    build(r);
    m_status->start();
}

void Host::broadcast(const QString& event, const QJsonObject& extra)
{
    if (event == QLatin1String("track"))
        m_track = extra;
    for (const QString& f : m_runs.keys())
        send(f, event, extra);
}

void Host::pollWindow()
{
    const bool window = std::any_of(m_runs.cbegin(), m_runs.cend(), [](const Run* x) { return x->def.events.contains(QStringLiteral("window")) || x->def.on.contains(QStringLiteral("window")); });
    if (!window)
    {
        m_window->stop();
        m_windowWas.clear();
        return;
    }
    const HWND w = GetForegroundWindow();
    if (!w || !isAppWindow(w))
        return;
    const QString exe = exeOf(w), title = titleOf(w), key = exe + QLatin1Char('|') + title;
    if (key == m_windowWas)
        return;
    m_windowWas = key;
    broadcast(QStringLiteral("window"), {{"exe", exe}, {"title", title}});
}

bool Host::view(const QString& folder, View* out) const
{
    const Run* r = m_runs.value(folder);
    if (r)
        *out = r->v;
    return r;
}

bool Host::alive(const QString& folder) const
{
    const Run* r = m_runs.value(folder);
    return r && r->proc;
}

void Host::saveStatus()
{
    QJsonObject o;
    for (const Run* r : std::as_const(m_runs))
        o[r->def.id] = QJsonObject{{"state", r->v.ask ? "ask" : r->v.fault ? "fault" : "ok"}, {"text", r->v.fault ? r->v.tip : QString()}};
    if (readObject(statusFile()) != o)
        writeObject(statusFile(), o);
}
}
