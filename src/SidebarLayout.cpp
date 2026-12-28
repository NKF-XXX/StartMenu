#include "SidebarLayout.h"
#include "Lang.h"

#include <QDir>
#include <QStandardPaths>

#ifdef _WIN32
#include <windows.h>
#endif

namespace SidebarLayout
{
namespace
{
    int indexOf(const QList<SideEntry>& l, const QString& id)
    {
        for (int i = 0; i < l.size(); ++i)
            if (l[i].id == id)
                return i;
        return -1;
    }

    // Соседняя видимая кнопка в нужную сторону (скрытые пропускаем); -1 — нет или дальше разделитель
    int neighbour(const QList<SideEntry>& l, int from, int dir)
    {
        for (int j = from + dir; j >= 0 && j < l.size(); j += dir)
        {
            if (l[j].id == IdSpacer)
                return -1;
            if (l[j].visible)
                return j;
        }
        return -1;
    }

    // Открытое окно настроек перечитает файл, а не затрёт правку своей копией
    void notifySettingsWindow()
    {
#ifdef _WIN32
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
#endif
    }
}

bool isFixed(const QString& id)
{
    return id == IdSettings || id == IdPower || id == IdSpacer;
}

bool isFolder(const QString& id)
{
    return id.startsWith(QLatin1String("folder:"));
}

bool isCustom(const QString& id)
{
    return id.startsWith(QLatin1String("c:"));
}

QString folderId(const Item& folder)
{
    return QStringLiteral("folder:") + QDir::cleanPath(folder.path).toLower();
}

QString customId(const SideCustom& c)
{
    return QStringLiteral("c:") + c.id;
}

const Item* folderOf(const QString& id)
{
    const auto& folders = Config::instance().sidebar();
    for (const Item& f : folders)
        if (folderId(f) == id)
            return &f;
    return nullptr;
}

const SideCustom* customOf(const QString& id)
{
    for (const SideCustom& c : ::Settings::get().sideCustom)
        if (customId(c) == id)
            return &c;
    return nullptr;
}

Item customItem(const SideCustom& c)
{
    return {c.name.isEmpty() ? c.path : c.name, c.path, c.args, c.icon};
}

QList<SideEntry> defaults()
{
    QList<SideEntry> out{{IdTiles}, {IdApps}, {IdClipboard}, {IdSpacer}, {IdSound}};
    for (const Item& f : Config::instance().sidebar())
        out.append({folderId(f)});
    for (const SideCustom& c : ::Settings::get().sideCustom)
        out.append({customId(c)});
    out.append({IdTheme});
    out.append({IdSettings});
    out.append({IdRun});
    out.append({IdPower});
    return out;
}

QList<SideEntry> resolve(const QList<SideEntry>& stored)
{
    const QList<SideEntry> def = defaults();
    if (stored.isEmpty())
        return def;
    QList<SideEntry> out;
    for (const SideEntry& e : stored)
        if (indexOf(def, e.id) >= 0 && indexOf(out, e.id) < 0)
            out.append({e.id, isFixed(e.id) ? true : e.visible});
    // Чего не хватает (новая папка, своя кнопка, кнопка из новой версии) — встаёт после своей предшественницы из умолчания
    for (int i = 0; i < def.size(); ++i)
    {
        if (indexOf(out, def[i].id) >= 0)
            continue;
        int at = 0;
        for (int j = i - 1; j >= 0; --j)
            if (const int k = indexOf(out, def[j].id); k >= 0)
            {
                at = k + 1;
                break;
            }
        out.insert(at, def[i]);
    }
    return out;
}

QList<SideEntry> effective()
{
    return resolve(::Settings::get().sideLayout);
}

bool isDefault()
{
    const ::Settings& s = ::Settings::get();
    return s.sideCustom.isEmpty() && resolve(s.sideLayout) == defaults();
}

Glyphs::Kind folderGlyph(const QString& path)
{
    const QString p = QDir::cleanPath(path);
    const QString docs = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    const QString downloads = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    return p.compare(docs, Qt::CaseInsensitive) == 0        ? Glyphs::Kind::Documents
           : p.compare(downloads, Qt::CaseInsensitive) == 0 ? Glyphs::Kind::Downloads
                                                            : Glyphs::Kind::Folder;
}

bool glyphOf(const QString& id, Glyphs::Kind* out)
{
    Glyphs::Kind k = Glyphs::Kind::Window;
    bool ok = true;
    if (id == IdTiles)          k = Glyphs::Kind::Tiles;
    else if (id == IdApps)      k = Glyphs::Kind::List;
    else if (id == IdClipboard) k = Glyphs::Kind::Clipboard;
    else if (id == IdSound)     k = Glyphs::Kind::Volume;
    else if (id == IdTheme)     k = Glyphs::Kind::Sun;
    else if (id == IdRun)       k = Glyphs::Kind::Run;
    else if (id == IdSettings)  k = Glyphs::Kind::Settings;
    else if (id == IdPower)     k = Glyphs::Kind::Power;
    else if (const Item* f = isFolder(id) ? folderOf(id) : nullptr)
        k = folderGlyph(f->path);
    else if (const SideCustom* c = isCustom(id) ? customOf(id) : nullptr)
        ok = Glyphs::fromName(c->glyph, &k);
    else
        ok = false;
    if (ok && out)
        *out = k;
    return ok;
}

QString title(const QString& id)
{
    if (id == IdTiles)     return TXT("Плитки");
    if (id == IdApps)      return TXT("Все программы");
    if (id == IdClipboard) return TXT("Буфер обмена");
    if (id == IdSound)     return TXT("Звук");
    if (id == IdTheme)     return TXT("Тема: светлая или тёмная");
    if (id == IdRun)       return TXT("Выполнить");
    if (id == IdSettings)  return TXT("Параметры");
    if (id == IdPower)     return TXT("Питание");
    if (id == IdSpacer)    return TXT("Пустое место");
    if (const Item* f = folderOf(id))
        return f->name;
    if (const SideCustom* c = customOf(id))
        return c->name.isEmpty() ? c->path : c->name;
    return id;
}

QString widgetOf(const QString& buttonId)
{
    if (buttonId == IdClipboard)
        return QStringLiteral("clipboard");
    return {};   // «Звук» от микшера не зависит: это громкость и выбор устройства, у кнопки свой переключатель
}

bool widgetAllows(const QString& buttonId)
{
    const QString w = widgetOf(buttonId);
    if (w.isEmpty())
        return true;
    for (const WidgetCfg& c : ::Settings::get().widgets)
        if (c.id == w)
            return c.mode != 0;
    return true;   // человек этот виджет ещё не настраивал — кнопка на месте, как по умолчанию
}

QString newCustomId()
{
    for (int n = 1;; ++n)
    {
        const QString id = QString::number(n);
        bool used = false;
        for (const SideCustom& c : ::Settings::get().sideCustom)
            used = used || c.id == id;
        if (!used)
            return id;
    }
}

void hide(const QString& id)
{
    if (isFixed(id))
        return;
    const FileLock lock; // прочитать-поменять-записать одним куском
    ::Settings& s = ::Settings::get();
    s.load();
    QList<SideEntry> l = effective();
    if (const int i = indexOf(l, id); i >= 0)
        l[i].visible = false;
    s.sideLayout = l;
    s.save();
    notifySettingsWindow();
}

bool canMove(const QString& id, int direction)
{
    const QList<SideEntry> l = effective();
    const int i = indexOf(l, id);
    return i >= 0 && neighbour(l, i, direction < 0 ? -1 : 1) >= 0;
}

void move(const QString& id, int direction)
{
    const FileLock lock;
    ::Settings& s = ::Settings::get();
    s.load();
    QList<SideEntry> l = effective();
    const int i = indexOf(l, id);
    const int j = i < 0 ? -1 : neighbour(l, i, direction < 0 ? -1 : 1);
    if (j < 0)
        return;
    l.move(i, j);
    s.sideLayout = l;
    s.save();
    notifySettingsWindow();
}
}
