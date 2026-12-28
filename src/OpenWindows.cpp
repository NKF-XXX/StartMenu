#include "OpenWindows.h"
#include "Lang.h"
#include "Scenes.h"

#include <algorithm>

#include <windows.h>

namespace
{
    QList<OpenWindows::Win> s_list;
    bool s_test = false;

    HWND handle(const QString& path) { return reinterpret_cast<HWND>(path.mid(4).toULongLong()); }
}

namespace OpenWindows
{
void refresh()
{
    if (s_test)
        return;
    s_list.clear();
    for (const Scenes::Window& w : Scenes::openWindows())
    {
        wchar_t text[512] = {};
        GetWindowTextW(reinterpret_cast<HWND>(w.hwnd), text, 512);
        const QString title = QString::fromWCharArray(text).simplified();
        if (title.isEmpty())
            continue;
        s_list.append({w.hwnd, title, w.app,
                       w.entry.aumid.isEmpty() ? w.entry.exe : QStringLiteral("shell:AppsFolder\\") + w.entry.aumid,
                       w.entry.state == Scenes::State::Minimized});
    }
}

void setForTest(const QList<Win>& list)
{
    s_test = true;
    s_list = list;
}

QList<Item> find(const QStringList& variants)
{
    QList<Item> starts, inside;
    for (const Win& w : std::as_const(s_list))
    {
        bool st = false, hit = false;
        for (const QString& v : variants)
        {
            if (v.trimmed().size() < 2) // одна буква есть почти в каждом названии
                continue;
            for (const QString& where : {w.title, w.app})
            {
                hit |= where.contains(v, Qt::CaseInsensitive);
                st |= where.startsWith(v, Qt::CaseInsensitive) || where.contains(QLatin1Char(' ') + v, Qt::CaseInsensitive);
            }
        }
        if (hit)
            (st ? starts : inside).append(Item{w.title, QStringLiteral("win:%1").arg(w.hwnd), {}, w.icon});
    }
    return (starts + inside).mid(0, kMax);
}

bool is(const QString& path) { return path.startsWith(QLatin1String("win:")); }

QString subtitle(const QString& path)
{
    for (const Win& w : std::as_const(s_list))
        if (path == QStringLiteral("win:%1").arg(w.hwnd))
            return w.app + QStringLiteral(" · ") + (w.minimized ? TXT("окно свёрнуто") : TXT("открытое окно"));
    return TXT("Открытое окно");
}

bool activate(const QString& path)
{
    const HWND h = handle(path);
    if (s_test || !IsWindow(h))
        return false;
    if (IsIconic(h))
        ShowWindowAsync(h, SW_RESTORE);
    SetForegroundWindow(h); // меню сейчас впереди, поэтому Windows это разрешает
    return true;
}
}
