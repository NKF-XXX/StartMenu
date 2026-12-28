#include "IslandLink.h"
#include "UserIsland.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonDocument>
#include <QSet>
#include <QTimer>
#include <utility>

#define NOMINMAX
#include <windows.h>

namespace IslandLink
{
void clientGot(const QJsonObject& o);
QStringList selfTest();
}

namespace
{
constexpr ULONG_PTR Magic = 0x4D49534C;     // «MISL»
constexpr DWORD MaxBytes = 512 * 1024;

QString g_suffix;                           // самопроверка не говорит с настоящей панелью
HWND g_serverWnd = nullptr, g_clientWnd = nullptr;
std::function<void()> g_wantedChanged;
QStringList g_wanted;                       // просьба меню
bool g_live = false;
QSet<QString> g_byMenu;                     // последним нажимали в меню
IslandLink::Client* g_client = nullptr;
bool g_serverHooked = false;

QString className(bool server) { return (server ? QStringLiteral("StartMenu.Islands.Panel") : QStringLiteral("StartMenu.Islands.Menu")) + g_suffix; }

HWND findWnd(bool server) { return FindWindowExW(HWND_MESSAGE, nullptr, reinterpret_cast<LPCWSTR>(className(server).utf16()), nullptr); }

bool post(HWND to, const QJsonObject& o)
{
    if (!to)
        return false;
    QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact);
    COPYDATASTRUCT d{Magic, DWORD(b.size()), b.data()};
    DWORD_PTR ok = 0;
    // Получатель только складывает письмо в очередь, поэтому ждать почти нечего; завис — не ждём
    return SendMessageTimeoutW(to, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&d), SMTO_ABORTIFHUNG | SMTO_BLOCK, 300, &ok) && ok;
}

QJsonObject packView(const QString& folder)
{
    const UserIsland::View v = UserIsland::viewOf(folder);
    return {{"view", folder}, {"text", v.text}, {"sub", v.sub}, {"icon", v.icon}, {"tip", v.tip}, {"bar", v.bar}, {"fault", v.fault}, {"ask", v.ask}};
}

void pushView(const QString& folder)
{
    if (g_live && g_wanted.contains(folder))
        post(findWnd(false), packView(folder));
}

void hookServer()
{
    UserIsland::Host* h = UserIsland::Host::running();
    if (!h || g_serverHooked)
        return;
    g_serverHooked = true;
    QObject::connect(h, &UserIsland::Host::changed, h, [](const QString& f) { pushView(f); });
}

void serverGot(const QJsonObject& o)
{
    if (o.contains(QLatin1String("want")))
    {
        QStringList want;
        for (const QJsonValue& v : o["want"].toArray())
            if (const QString f = v.toString(); !f.isEmpty() && !want.contains(f) && want.size() < 100)
                want << f;
        g_live = o["live"].toBool();
        if (want != g_wanted)
        {
            g_wanted = want;
            if (g_wantedChanged)
                g_wantedChanged();
        }
        hookServer();
        for (const QString& f : std::as_const(g_wanted))
            pushView(f);
        return;
    }
    UserIsland::Host* h = UserIsland::Host::running();
    const QString folder = o["folder"].toString(), act = o["act"].toString();
    if (!h || !g_wanted.contains(folder))
        return;
    g_byMenu.insert(folder);
    if (act == QLatin1String("click"))
        h->click(folder);
    else if (act == QLatin1String("choose"))
        h->choose(folder, o["arg"].toObject());
    else if (act == QLatin1String("restart"))
        h->restart(folder);
    else if (act.startsWith(QLatin1String("on:")))
        h->send(folder, act.mid(3), o["arg"].toObject());
}

LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m != WM_COPYDATA)
        return DefWindowProcW(w, m, wp, lp);
    const auto* d = reinterpret_cast<const COPYDATASTRUCT*>(lp);
    if (!d || d->dwData != Magic || !d->lpData || d->cbData > MaxBytes)
        return 0;
    const QJsonObject o = QJsonDocument::fromJson(QByteArray(static_cast<const char*>(d->lpData), qsizetype(d->cbData))).object();
    if (o.isEmpty())
        return 0;
    const bool server = w == g_serverWnd;
    QMetaObject::invokeMethod(QCoreApplication::instance(), [o, server] { server ? serverGot(o) : IslandLink::clientGot(o); }, Qt::QueuedConnection);
    return 1;
}

HWND makeWnd(bool server)
{
    const QString name = className(server);
    WNDCLASSEXW c{sizeof(c)};
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = reinterpret_cast<LPCWSTR>(name.utf16());
    RegisterClassExW(&c);
    return CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, c.hInstance, nullptr);
}
}

namespace IslandLink
{
void serve(const std::function<void()>& wantedChanged)
{
    g_wantedChanged = wantedChanged;
    if (g_serverWnd)
        return;
    g_serverWnd = makeWnd(true);
    // Меню закрыли совсем (выключили, упало): его островки больше не нужны
    auto* t = new QTimer(QCoreApplication::instance());
    QObject::connect(t, &QTimer::timeout, t, [] {
        if (g_wanted.isEmpty() || findWnd(false))
            return;
        g_wanted.clear();
        g_live = false;
        if (g_wantedChanged)
            g_wantedChanged();
    });
    t->start(30000);
}

QStringList wanted() { return g_wanted; }

bool takeMenu(const QString& folder, const QJsonArray& items)
{
    return g_byMenu.contains(folder) && g_live && post(findWnd(false), {{"menu", folder}, {"items", items}});
}

void touchedHere(const QString& folder) { g_byMenu.remove(folder); }

void clientGot(const QJsonObject& o)
{
    if (!g_client || g_client->m_local)
        return;
    if (const QString f = o["view"].toString(); !f.isEmpty())
    {
        UserIsland::View v;
        if (const UserIsland::Def* d = UserIsland::find(f))
            v.dir = d->dir;
        v.text = o["text"].toString();
        v.sub = o["sub"].toString();
        v.icon = o["icon"].toString();
        v.tip = o["tip"].toString();
        v.bar = o["bar"].toDouble(-1);
        v.fault = o["fault"].toBool();
        v.ask = o["ask"].toBool();
        UserIsland::setMirror(f, v);
        emit g_client->changed();
    }
    else if (const QString m = o["menu"].toString(); !m.isEmpty())
        emit g_client->menu(m, o["items"].toArray());
}

Client* Client::get()
{
    if (!g_client)
        g_client = new Client(QCoreApplication::instance());
    return g_client;
}

Client::Client(QObject* parent) : QObject(parent)
{
    g_clientWnd = makeWnd(false);
    m_look = new QTimer(this);
    m_look->setInterval(1000);
    connect(m_look, &QTimer::timeout, this, &Client::look);
}

void Client::setWanted(const QStringList& folders)
{
    if (folders == m_wanted)
        return;
    m_wanted = folders;
    if (m_local)
        UserIsland::Host::get()->sync(m_wanted);
    else
        state();
    if (m_live)
        look();
}

void Client::setLive(bool on)
{
    if (on == m_live)
        return;
    m_live = on;
    m_missing = 0;
    if (on)
    {
        look();
        if (m_server)
            state();
        m_look->start();
    }
    else
    {
        m_look->stop();
        state();
    }
}

void Client::state()
{
    if (const HWND w = findWnd(true))
        post(w, {{"want", QJsonArray::fromStringList(m_wanted)}, {"live", m_live}});
}

// Есть ли панель. Появилась — отдаём островки ей; нет три секунды — исполняем сами
void Client::look()
{
    const auto now = reinterpret_cast<quintptr>(findWnd(true));
    if (now)
    {
        m_missing = 0;
        if (m_local)
            goLocal(false);
        if (now != std::exchange(m_server, now))
            state();
        return;
    }
    m_server = 0;
    if (!m_local && !m_wanted.isEmpty() && ++m_missing > 3)
        goLocal(true);
}

void Client::goLocal(bool on)
{
    m_local = on;
    UserIsland::Host* h = UserIsland::Host::get();
    if (on && !std::exchange(m_hooked, true))
    {
        connect(h, &UserIsland::Host::changed, this, [this] { emit changed(); });
        connect(h, &UserIsland::Host::listChanged, this, [this] { emit changed(); });
        connect(h, &UserIsland::Host::menu, this, &Client::menu, Qt::QueuedConnection);
    }
    h->sync(on ? m_wanted : QStringList());
    emit changed();
}

void Client::act(const QString& what, const QString& folder, const QJsonObject& arg)
{
    if (!m_local)
    {
        post(findWnd(true), {{"act", what}, {"folder", folder}, {"arg", arg}});
        return;
    }
    UserIsland::Host* h = UserIsland::Host::get();
    if (what == QLatin1String("click"))
        h->click(folder);
    else if (what == QLatin1String("choose"))
        h->choose(folder, arg);
    else if (what == QLatin1String("restart"))
        h->restart(folder);
    else
        h->send(folder, what.mid(3), arg);
}

void Client::send(const QString& folder, const QString& event, const QJsonObject& extra) { act(QStringLiteral("on:") + event, folder, extra); }
void Client::click(const QString& folder)
{
    AllowSetForegroundWindow(ASFW_ANY); // нажатие было здесь, а программу открывает панель: иначе её окно останется позади
    act(QStringLiteral("click"), folder, {});
}
void Client::choose(const QString& folder, const QJsonObject& item)
{
    AllowSetForegroundWindow(ASFW_ANY);
    act(QStringLiteral("choose"), folder, item);
}
void Client::restart(const QString& folder) { act(QStringLiteral("restart"), folder, {}); }

QStringList selfTest()
{
    QStringList fails;
    const auto check = [&fails](bool ok, const char* what) { if (!ok) fails << QStringLiteral("связь островков: ") + QString::fromUtf8(what); };
    g_suffix = QStringLiteral(".test%1").arg(GetCurrentProcessId());
    int asked = 0, seen = 0;
    serve([&asked] { ++asked; });
    Client* c = Client::get();
    const auto con = QObject::connect(c, &Client::changed, c, [&seen] { ++seen; });
    c->setWanted({QStringLiteral("a"), QStringLiteral("b")});
    c->setLive(true);
    QCoreApplication::sendPostedEvents();
    QCoreApplication::sendPostedEvents();
    check(asked == 1 && wanted() == QStringList({QStringLiteral("a"), QStringLiteral("b")}), "просьба меню дошла до панели один раз");
    check(seen >= 2 && !c->local(), "вид островков пришёл обратно");
    check(post(g_clientWnd, {{"view", "a"}, {"text", "12:30"}, {"bar", 40}}), "письмо принято");
    QCoreApplication::sendPostedEvents();
    check(UserIsland::viewOf(QStringLiteral("a")).text == QLatin1String("12:30") && UserIsland::viewOf(QStringLiteral("a")).bar == 40, "вид показан");
    check(!takeMenu(QStringLiteral("a"), {}), "список после нажатия на панели остаётся на панели");
    g_byMenu.insert(QStringLiteral("a"));
    QString menuOf;
    const auto con2 = QObject::connect(c, &Client::menu, c, [&menuOf](const QString& f, const QJsonArray&) { menuOf = f; });
    check(takeMenu(QStringLiteral("a"), {QStringLiteral("x")}), "список после нажатия в меню отдан меню");
    QCoreApplication::sendPostedEvents();
    check(menuOf == QLatin1String("a"), "список дошёл");
    touchedHere(QStringLiteral("a"));
    check(!takeMenu(QStringLiteral("a"), {}), "снова нажали на панели");
    const int was = seen;
    c->setLive(false);
    QCoreApplication::sendPostedEvents();
    pushView(QStringLiteral("a"));
    QCoreApplication::sendPostedEvents();
    check(seen == was, "меню закрыто — писем нет");
    c->setWanted({});
    QCoreApplication::sendPostedEvents();
    check(wanted().isEmpty() && asked == 2, "виджет убрали — островки отпущены");
    QObject::disconnect(con);
    QObject::disconnect(con2);
    UserIsland::clearMirror();
    return fails;
}
}
