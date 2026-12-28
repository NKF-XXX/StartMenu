#include "PlanOpen.h"
#include "Config.h"
#include "Lang.h"
#include "Scenes.h"
#include "Shell.h"
#include "widgets/PathCheck.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace PlanOpen
{
    namespace
    {
        const QString AppsPrefix = QStringLiteral("shell:AppsFolder\\");
        constexpr int DraftMax = 1000; // длиннее адрес программы могут не принять

        enum class Site { Other, Meet, Zoom, Teams, Telegram, Discord, Asana, WhatsApp };

        // ---------- разбор адреса ----------

        QRegularExpression rx(const char* pattern)
        {
            return QRegularExpression(QString::fromUtf8(pattern), QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        }
        bool matches(const QString& s, const char* pattern) { return rx(pattern).match(s).hasMatch(); }

        QString schemeOf(const QString& link)
        {
            const auto m = rx("^([a-z][a-z0-9+.-]+):").match(link); // от двух букв: «C:» — это диск
            return m.captured(1).toLower();
        }

        bool isPath(const QString& s) { return matches(s, "^([a-z]:[\\\\/]|\\\\\\\\)"); }

        QString hostOf(const QString& url)
        {
            QString host = QUrl(url).host().toLower();
            if (host.startsWith(QLatin1String("www.")))
                host = host.mid(4);
            return host;
        }

        Site siteOf(const QString& url)
        {
            const QString scheme = schemeOf(url);
            if (scheme == QLatin1String("tg"))
                return Site::Telegram;
            if (scheme == QLatin1String("discord"))
                return Site::Discord;
            if (scheme == QLatin1String("asanadesktop"))
                return Site::Asana;
            if (scheme == QLatin1String("whatsapp"))
                return Site::WhatsApp;
            if (scheme == QLatin1String("zoommtg"))
                return Site::Zoom;
            if (scheme == QLatin1String("msteams"))
                return Site::Teams;
            const QString h = hostOf(url);
            const auto is = [&h](const char* name) { return h == QLatin1String(name); };
            if (is("meet.google.com"))
                return Site::Meet;
            if (is("zoom.us") || h.endsWith(QLatin1String(".zoom.us")))
                return Site::Zoom;
            if (is("teams.microsoft.com") || is("teams.live.com"))
                return Site::Teams;
            if (is("t.me") || is("telegram.me"))
                return Site::Telegram;
            if (is("discord.com") || is("ptb.discord.com") || is("canary.discord.com") || is("discordapp.com") || is("discord.gg"))
                return Site::Discord;
            if (is("app.asana.com"))
                return Site::Asana;
            if (is("wa.me") || is("api.whatsapp.com") || is("web.whatsapp.com") || is("chat.whatsapp.com"))
                return Site::WhatsApp;
            return Site::Other;
        }

        // Ссылка как есть или «meet.google.com/abc» без https; пусто — это не ссылка
        QString asUrl(const QString& s)
        {
            if (s.isEmpty() || isPath(s))
                return {};
            if (s.contains(QLatin1String("://")))
                return s;
            const auto m = rx("^(?:[\\p{L}\\p{N}-]+\\.)+(\\p{L}{2,})(?::\\d+)?([/?#]\\S*)?$").match(s);
            if (!m.hasMatch())
                return {};
            const QString url = QStringLiteral("https://") + s;
            if (siteOf(url) != Site::Other || s.startsWith(QLatin1String("www."), Qt::CaseInsensitive))
                return url;
            // Иначе это может быть имя файла («notes.txt», «логотип.ai»): берём только привычные окончания
            const QString zone = m.captured(1).toLower();
            const bool usual = matches(zone, "^(com|ru|org|net)$");
            const bool withPath = m.captured(2).startsWith(QLatin1Char('/')) && matches(zone, "^(com|ru|org|net|io|app|me|us|ai|co|tv|gg|so|link|dev|by|kz|ua|рф)$");
            return usual || withPath ? url : QString();
        }

        // ---------- Telegram ----------

        bool isTelegramApp(const Plans::Target& t)
        {
            return t.name.contains(QLatin1String("telegram"), Qt::CaseInsensitive) || t.app.contains(QLatin1String("telegram"), Qt::CaseInsensitive);
        }
        bool isAtName(const QString& s) { return matches(s, "^@[a-z][a-z0-9_]{2,31}$"); }
        // Имя без «@» и телефон понимаем, только когда выбран сам Telegram
        bool isBareName(const QString& s) { return matches(s, "^[a-z][a-z0-9_]{3,31}$"); }
        bool isPhone(const QString& s) { return matches(s, "^\\+\\d{7,15}$"); }

        QString encode(const QString& s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }

        QString draftOf(const QString& text)
        {
            QString d = text.left(DraftMax);
            if (!d.isEmpty() && d.back().isHighSurrogate())
                d.chop(1);
            if (d.startsWith(QLatin1Char('@'))) // иначе Telegram примет начало за вызов бота
                d.prepend(QLatin1Char(' '));
            return d;
        }

        // base?query&text=…; свой text в ссылке не заменяем
        QString withText(const QString& base, QString query, const QString& draft)
        {
            if (!draft.isEmpty() && !QUrlQuery(query).hasQueryItem(QStringLiteral("text")))
                query += (query.isEmpty() ? QString() : QStringLiteral("&")) + QStringLiteral("text=") + encode(draft);
            return query.isEmpty() ? base : base + (base.contains(QLatin1Char('?')) ? QLatin1Char('&') : QLatin1Char('?')) + query;
        }

        QString chatByName(const QString& name, const QString& query, const QString& draft, bool app)
        {
            return app ? withText(QStringLiteral("tg://resolve?domain=") + name, query, draft)
                       : withText(QStringLiteral("https://t.me/") + name, query, draft);
        }
        QString chatByPhone(const QString& digits, const QString& draft, bool app)
        {
            return app ? withText(QStringLiteral("tg://resolve?phone=") + digits, {}, draft)
                       : withText(QStringLiteral("https://t.me/+") + digits, {}, draft);
        }

        // https://t.me/… → tg://…; незнакомое оставляем ссылкой
        QString telegramLink(const QString& url, const QString& draft, bool app)
        {
            const QUrl q(url);
            const QString web = QString::fromLatin1(q.toEncoded());
            const QStringList seg = q.path(QUrl::FullyEncoded).split(QLatin1Char('/'), Qt::SkipEmptyParts);
            const QString query = q.query(QUrl::FullyEncoded);
            const auto number = [](const QString& s) { return matches(s, "^\\d{1,19}$"); };
            const auto join = [&](const QString& hash) {
                return app && matches(hash, "^[a-z0-9_-]+$") ? QStringLiteral("tg://join?invite=") + hash : web;
            };
            if (seg.isEmpty())
                return web;
            const QString first = seg[0];
            if (first.startsWith(QLatin1Char('+')) || first.startsWith(QLatin1String("%2B"), Qt::CaseInsensitive))
            {
                const QString rest = first.mid(first.startsWith(QLatin1Char('+')) ? 1 : 3);
                return number(rest) ? chatByPhone(rest, draft, app) : join(rest);
            }
            if (first == QLatin1String("joinchat"))
                return seg.size() == 2 ? join(seg[1]) : web;
            if (first == QLatin1String("c")) // закрытый канал: c/<канал>/<сообщение> или c/<канал>/<тема>/<сообщение>
            {
                if (!app || seg.size() < 3 || seg.size() > 4 || !number(seg[1]) || !number(seg[2]) || !number(seg.last()))
                    return web;
                QString out = QStringLiteral("tg://privatepost?channel=") + seg[1] + QStringLiteral("&post=") + seg.last();
                if (seg.size() == 4)
                    out += QStringLiteral("&thread=") + seg[2];
                return out;
            }
            if (!isBareName(first)
                || matches(first, "^(share|proxy|socks|login|confirmphone|iv|boost|contact|setlanguage|addstickers|addemoji|addlist|addtheme|invoice|giftcode|call|auction)$"))
                return web;
            if (seg.size() == 1)
                return chatByName(first, query, draft, app);
            if (seg.size() == 2 && number(seg[1]) && app)
                return QStringLiteral("tg://resolve?domain=") + first + QStringLiteral("&post=") + seg[1];
            return web;
        }

        // Вставленное «tg://…»: дописываем текст в чат; без программы — по возможности обычной ссылкой
        QString telegramScheme(const QString& url, const QString& draft, bool app)
        {
            const auto m = rx("^tg://(resolve|join)/?\\?(.*)$").match(url);
            if (!m.hasMatch())
                return url;
            const QString query = m.captured(2);
            QUrlQuery q(query);
            const bool join = m.captured(1).toLower() == QLatin1String("join");
            if (join)
            {
                const QString hash = q.queryItemValue(QStringLiteral("invite"), QUrl::FullyEncoded);
                return !app && matches(hash, "^[a-z0-9_-]+$") ? QStringLiteral("https://t.me/+") + hash : url;
            }
            const QString name = q.queryItemValue(QStringLiteral("domain")), phone = q.queryItemValue(QStringLiteral("phone"));
            if (!isBareName(name) && phone.isEmpty())
                return url;
            const bool post = q.hasQueryItem(QStringLiteral("post"));
            if (app)
                return post ? url : withText(url, {}, QUrlQuery(query).hasQueryItem(QStringLiteral("text")) ? QString() : draft);
            if (!isBareName(name))
                return url;
            if (post)
                return QStringLiteral("https://t.me/") + name + QLatin1Char('/') + q.queryItemValue(QStringLiteral("post"), QUrl::FullyEncoded);
            q.removeAllQueryItems(QStringLiteral("domain"));
            return withText(QStringLiteral("https://t.me/") + name, q.toString(QUrl::FullyEncoded), draft);
        }

        // ---------- остальные сервисы ----------

        QString discordLink(const QString& url, bool app)
        {
            const bool own = schemeOf(url) == QLatin1String("discord");
            const auto m = rx(own ? "^discord://-(/channels/\\S*)$" : "^https://[^/]+(/channels/(?:@me|\\d+)(?:/\\d+){0,2})/?$").match(url);
            if (!m.hasMatch())
                return own ? url : QString::fromLatin1(QUrl(url).toEncoded());
            if (app)
                return QStringLiteral("discord://-") + m.captured(1);
            return own ? QStringLiteral("https://discord.com") + m.captured(1) : url;
        }

        // Приложение Asana разбирает всё после «app/» как адрес на app.asana.com
        QString asanaLink(const QString& url, bool app)
        {
            const auto own = rx("^asanadesktop:///app(/\\S*)$").match(url);
            if (own.hasMatch())
                return app ? url : QStringLiteral("https://app.asana.com") + own.captured(1);
            if (schemeOf(url) != QLatin1String("https"))
                return url;
            const QString web = QString::fromLatin1(QUrl(url).toEncoded());
            const auto m = rx("^https://[^/?#]+(/[^?#].*)$").match(web);
            return app && m.hasMatch() ? QStringLiteral("asanadesktop:///app") + m.captured(1) : web;
        }

        QString whatsappLink(const QString& url, const QString& draft, bool app)
        {
            if (schemeOf(url) != QLatin1String("https"))
                return url;
            const QUrl q(url);
            const QString web = QString::fromLatin1(q.toEncoded()), host = hostOf(url);
            const QUrlQuery query(q);
            QString phone;
            if (host == QLatin1String("wa.me"))
                phone = q.path().mid(1);
            else if (q.path() == QLatin1String("/send") || q.path() == QLatin1String("/send/"))
                phone = query.queryItemValue(QStringLiteral("phone"), QUrl::FullyDecoded);
            phone.remove(QLatin1Char('+')).remove(QLatin1Char(' ')).remove(QLatin1Char('/'));
            if (host == QLatin1String("chat.whatsapp.com") || !matches(phone, "^\\d{6,16}$"))
                return web;
            // Свой текст в ссылке важнее: он уже закодирован как надо
            QString own;
            for (const QString& part : q.query(QUrl::FullyEncoded).split(QLatin1Char('&'), Qt::SkipEmptyParts))
                if (part.startsWith(QLatin1String("text=")))
                    own = part;
            const QString base = app ? QStringLiteral("whatsapp://send?phone=") + phone : QStringLiteral("https://wa.me/") + phone;
            return withText(base, own, draft);
        }

        // ---------- программы ----------

        bool programExists(const QString& app)
        {
            if (!app.startsWith(QLatin1String("shell:"), Qt::CaseInsensitive))
                return isRemotePath(app) || QFileInfo::exists(app);
            IShellItem* item = nullptr;
            if (FAILED(SHCreateItemFromParsingName(reinterpret_cast<PCWSTR>(app.utf16()), nullptr, IID_PPV_ARGS(&item))))
                return false;
            item->Release();
            return true;
        }

        // Есть ли программа для схемы «tg», «discord»… Ничего не запускает
        bool registered(const QString& scheme)
        {
            const std::wstring w = scheme.toStdWString();
            if (RegGetValueW(HKEY_CLASSES_ROOT, w.c_str(), L"URL Protocol", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS)
                return true;
            IEnumAssocHandlers* list = nullptr; // приложения из Store записываются не в эту ветку реестра
            if (FAILED(SHAssocEnumHandlersForProtocolByApplication(w.c_str(), IID_PPV_ARGS(&list))))
                return false;
            IAssocHandler* handler = nullptr;
            ULONG got = 0;
            const bool any = list->Next(1, &handler, &got) == S_OK && got == 1;
            if (any)
                handler->Release();
            list->Release();
            return any;
        }

        // exe выбранной программы, если это браузер из списка Windows; иначе пусто
        QString browserExe(const Plans::Target& t)
        {
            if (t.app.isEmpty())
                return {};
            const QString exe = QDir::toNativeSeparators(WinShell::fileLocation(::Item{t.name, t.app, {}, {}}));
            if (exe.isEmpty())
                return {};
            const auto browsers = WinShell::installedBrowsers();
            for (const auto& b : browsers)
                if (b.second.compare(exe, Qt::CaseInsensitive) == 0)
                    return exe;
            return {};
        }

        // ---------- запуск в своём потоке: ShellExecute и Store-приложения бывают небыстрыми ----------

        bool execute(const std::wstring& file, const std::wstring& args, const std::wstring& dir)
        {
            SHELLEXECUTEINFOW info{sizeof(info)};
            info.fMask = SEE_MASK_NOASYNC;
            info.lpFile = file.c_str();
            info.lpParameters = args.empty() ? nullptr : args.c_str();
            info.lpDirectory = dir.empty() ? nullptr : dir.c_str();
            info.nShow = SW_SHOWNORMAL;
            return ShellExecuteExW(&info) != FALSE;
        }

        bool activate(const std::wstring& aumid, const std::wstring& file)
        {
            IApplicationActivationManager* manager = nullptr;
            if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&manager))))
                return false;
            bool ok = false;
            IShellItem* item = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(file.c_str(), nullptr, IID_PPV_ARGS(&item))))
            {
                IShellItemArray* files = nullptr;
                if (SUCCEEDED(SHCreateShellItemArrayFromShellItem(item, IID_PPV_ARGS(&files))))
                {
                    CoAllowSetForegroundWindow(manager, nullptr); // иначе окно откроется позади
                    DWORD pid = 0;
                    ok = SUCCEEDED(manager->ActivateForFile(aumid.c_str(), files, L"open", &pid));
                    files->Release();
                }
                item->Release();
            }
            manager->Release();
            return ok;
        }

        template <class F> void inThread(F work)
        {
            std::thread([work] {
                const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                work();
                if (SUCCEEDED(co))
                    CoUninitialize();
            }).detach();
        }

        void openFile(const Plans::Target& t)
        {
            const std::wstring file = QDir::toNativeSeparators(t.what).toStdWString();
            const std::wstring dir = QDir::toNativeSeparators(QFileInfo(t.what).path()).toStdWString(); // только разбор строки
            std::wstring aumid, exe;
            if (t.app.startsWith(AppsPrefix, Qt::CaseInsensitive) && t.app.contains(QLatin1Char('!')))
                aumid = t.app.mid(AppsPrefix.size()).toStdWString();
            else if (!t.app.isEmpty())
            {
                // fileLocation не потокобезопасна (кэш), поэтому здесь, в главном потоке
                const QString found = WinShell::fileLocation(::Item{t.name, t.app, {}, {}});
                if (found.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) || found.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive))
                    exe = QDir::toNativeSeparators(found).toStdWString();
            }
            inThread([file, dir, aumid, exe] {
                if (!aumid.empty() && activate(aumid, file))
                    return;
                if (!exe.empty() && execute(exe, L'"' + file + L'"', dir))
                    return;
                execute(file, {}, dir);
            });
        }
    }

    bool allowed(const QString& link)
    {
        for (const QChar c : link)
            if (c.unicode() <= 0x20 || c.unicode() == 0x7f || c.isSpace() || c == QLatin1Char('"') || c == QLatin1Char('\\') || c == QLatin1Char('<') || c == QLatin1Char('>'))
                return false;
        const auto m = rx("^(https|tg|discord|asanadesktop|whatsapp|zoommtg|msteams)://([^/?#]*)").match(link);
        if (!m.hasMatch() || m.captured(2).contains(QLatin1Char('@'))) // «https://банк@чужой-сайт»
            return false;
        if (m.captured(1).compare(QLatin1String("https"), Qt::CaseInsensitive) != 0)
            return true;
        const QUrl url(link);
        return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty();
    }

    Plans::Target fromText(const QString& text)
    {
        QString s = text.trimmed();
        if (s.size() > 1 && s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"'))) // «Копировать как путь»
            s = s.mid(1, s.size() - 2).trimmed();
        Plans::Target t;
        if (s.isEmpty() || s.contains(QLatin1Char('\n')))
            return t;
        if (isPath(s))
            t.what = QDir::toNativeSeparators(s);
        else if (isAtName(s))
            t.what = s;
        else
        {
            QString url = asUrl(s);
            if (url.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) && siteOf(url) != Site::Other)
                url.insert(4, QLatin1Char('s')); // известные сервисы и так переводят на https
            if (allowed(url))
                t.what = url;
        }
        return t;
    }

    Kind kind(const Plans::Target& t)
    {
        const QString& s = t.what;
        if (Scenes::isScene(::Item{t.name, t.app, {}, {}}))
            return Kind::Scene;
        if (s.isEmpty())
            return Kind::App;
        if (isPath(s))
            return Kind::File;
        if (isAtName(s))
            return Kind::Chat;
        if (const QString url = asUrl(s); !url.isEmpty())
            return siteOf(url) == Site::Telegram ? Kind::Chat : Kind::Link;
        if (isTelegramApp(t) && (isBareName(s) || isPhone(s)))
            return Kind::Chat;
        return schemeOf(s).isEmpty() ? Kind::File : Kind::Link; // «javascript:…» — ссылка, которую не откроем
    }

    QString title(const Plans::Target& t)
    {
        const QString app = !t.name.isEmpty() ? t.name : QFileInfo(t.app).completeBaseName();
        switch (kind(t))
        {
        case Kind::App:
        case Kind::Scene: return app;
        case Kind::File: return QFileInfo(QDir::fromNativeSeparators(t.what)).fileName();
        case Kind::Chat: return QStringLiteral("Telegram");
        case Kind::Link: break;
        }
        const QString url = asUrl(t.what);
        switch (siteOf(url))
        {
        case Site::Meet: return QStringLiteral("Google Meet");
        case Site::Zoom: return QStringLiteral("Zoom");
        case Site::Teams: return QStringLiteral("Microsoft Teams");
        case Site::Telegram: return QStringLiteral("Telegram");
        case Site::Discord: return QStringLiteral("Discord");
        case Site::Asana: return QStringLiteral("Asana");
        case Site::WhatsApp: return QStringLiteral("WhatsApp");
        case Site::Other: break;
        }
        const QString host = hostOf(url);
        return host.isEmpty() ? app : host;
    }

    QString fieldLabel(const Plans::Target& t)
    {
        if (isTelegramApp(t) || kind(t) == Kind::Chat)
            return TXT("Кому: @имя или ссылка на чат");
        // Программы, у которых кроме файлов есть и ссылки
        const bool links = t.app.isEmpty() || kind(t) == Kind::Link
                           || matches(t.name + QLatin1Char(' ') + t.app,
                                      "chrome|msedge|\\bedge\\b|firefox|opera|brave|vivaldi|browser|браузер|yandex|spotify|zoom|teams|discord|asana|whatsapp|slack|notion|figma");
        return links ? TXT("Файл или ссылка") : TXT("Файл: выберите или перетащите сюда");
    }

    QString fieldHint(const Plans::Target& t)
    {
        const Kind k = kind(t);
        if (k == Kind::Scene)
        {
            QStringList names;
            for (const Scenes::Entry& e : Scenes::fromArgs(Scenes::byName(t.name).args))
                if (const QString n = Scenes::shortTitle(e); !names.contains(n))
                    names << n;
            return names.isEmpty() ? TXT("Такой сцены в меню уже нет") : TXT("Откроются: %1").arg(names.join(QStringLiteral(", ")));
        }
        if (k == Kind::App)
            return t.app.isEmpty() ? QString() : TXT("Просто запустится программа");
        if (k == Kind::File)
            return TXT("Откроется этот файл");
        const QString url = address(t, QStringLiteral("x"), true);
        if (!allowed(url))
            return TXT("Такой адрес не откроется: нужна ссылка https");
        if (url.contains(QLatin1String("text=x")))
            return TXT("Откроется чат, текст дела будет вписан");
        return k == Kind::Chat ? TXT("Откроется чат") : TXT("Откроется ссылка");
    }

    QString address(const Plans::Target& t, const QString& text, bool appInstalled)
    {
        const Kind k = kind(t);
        if (k != Kind::Chat && k != Kind::Link)
            return {};
        const QString draft = draftOf(text), url = asUrl(t.what);
        if (url.isEmpty()) // «@имя», а при выбранном Telegram — имя или телефон без «@»
        {
            if (k != Kind::Chat)
                return {};
            if (isPhone(t.what))
                return chatByPhone(t.what.mid(1), draft, appInstalled);
            return chatByName(t.what.startsWith(QLatin1Char('@')) ? t.what.mid(1) : t.what, {}, draft, appInstalled);
        }
        const QString scheme = schemeOf(url);
        const bool web = scheme == QLatin1String("https");
        if (web && !allowed(url) && !allowed(QString::fromLatin1(QUrl(url).toEncoded())))
            return url;
        switch (siteOf(url))
        {
        case Site::Telegram:
            if (scheme == QLatin1String("tg"))
                return telegramScheme(url, draft, appInstalled);
            return web ? telegramLink(url, draft, appInstalled) : url;
        case Site::Discord: return discordLink(url, appInstalled);
        case Site::Asana: return asanaLink(url, appInstalled);
        case Site::WhatsApp: return whatsappLink(url, draft, appInstalled);
        default: break;
        }
        return web ? QString::fromLatin1(QUrl(url).toEncoded()) : url;
    }

    Result check(const Plans::Target& t)
    {
        const Kind k = kind(t);
        if (k == Kind::Scene)
            return Scenes::byName(t.name).args.isEmpty() ? Result::NoApp : Result::Ok;
        if (k == Kind::Chat || k == Kind::Link) // пропавшая программа не мешает: откроется программой по умолчанию
            return allowed(address(t, {}, true)) && allowed(address(t, {}, false)) ? Result::Ok : Result::Refused;
        if (k == Kind::App)
            return !t.app.isEmpty() && programExists(t.app) ? Result::Ok : Result::NoApp;
        if (!isPath(t.what))
            return Result::NoFile;
        if (!t.app.isEmpty() && !programExists(t.app))
            return Result::NoApp;
        return isRemotePath(t.what) || QFileInfo::exists(t.what) ? Result::Ok : Result::NoFile;
    }

    Result open(const Plans::Target& t, const QString& text)
    {
        if (WinShell::testRun(t.what.isEmpty() ? t.app : t.what))
            return check(t);
        if (const Result r = check(t); r != Result::Ok)
            return r;
        switch (kind(t))
        {
        case Kind::App:
            WinShell::launch(::Item{t.name, t.app, {}, {}});
            return Result::Ok;
        case Kind::Scene:
            Scenes::start(Scenes::byName(t.name));
            return Result::Ok;
        case Kind::File:
            openFile(t);
            return Result::Ok;
        default: break;
        }
        // Выбран браузер — ссылку открываем им, обычным https
        if (const QString browser = browserExe(t); !browser.isEmpty())
            if (const QString url = address(t, text, false); url.startsWith(QLatin1String("https://"), Qt::CaseInsensitive) && allowed(url))
            {
                const std::wstring exe = browser.toStdWString(), args = (QLatin1Char('"') + url + QLatin1Char('"')).toStdWString();
                inThread([exe, args] { execute(exe, args, {}); });
                return Result::Ok;
            }
        const QString scheme = schemeOf(address(t, text, true));
        const bool app = scheme != QLatin1String("https") && registered(scheme);
        const QString url = address(t, text, app);
        if (!allowed(url))
            return Result::Refused;
        if (Config::isWebLink(url))
            WinShell::launch(::Item{title(t), url, {}, {}}); // учитывает выбранный в настройках браузер
        else
        {
            const std::wstring w = url.toStdWString();
            inThread([w] { execute(w, {}, {}); });
        }
        return Result::Ok;
    }

    QStringList selfTest()
    {
        QStringList bad;
        const auto check_ = [&bad](bool ok, const QString& what) {
            if (!ok)
                bad << QStringLiteral("открытие: ") + what;
        };
        const auto u = [](const char* s) { return QString::fromUtf8(s); };
        const auto target = [&u](const char* what, const char* name = "", const char* app = "") { return Plans::Target{u(app), u(name), u(what)}; };

        for (const char* link : {"https://meet.google.com/abc-defg-hij", "https://пример.рф/путь", "tg://resolve?domain=durov", "discord://-/channels/1/2",
                                 "asanadesktop:///app/0/1/2", "whatsapp://send?phone=79990000000", "zoommtg://zoom.us/join?confno=1", "msteams://teams.microsoft.com/l/x",
                                 "HTTPS://example.com/a@b"})
            check_(allowed(u(link)), u("должен открываться: ") + u(link));
        for (const char* link : {"", "http://example.com", "file:///C:/Windows/System32/calc.exe", "javascript:alert(1)", "javascript://%0aalert(1)", "data:text/html,x",
                                 "ms-settings:display", "ms-msdt:/id x", "ms-msdt://x", "shell:startup", "search-ms:query=x", "https://a@evil.com", "https://a:b@evil.com/x",
                                 "tg://a@b", "https:example.com", "https://", "https://exa mple.com", "https://example.com/\" --flag", "https://example.com\\@evil.com",
                                 "vbscript://x", "C:\\Windows\\notepad.exe", "\\\\server\\share\\x", " https://example.com", "https://example.com\n"})
            check_(!allowed(u(link)), u("не должен открываться: ") + u(link));

        const auto from = [&](const char* text, const char* what) {
            const Plans::Target t = fromText(u(text));
            check_(t.what == u(what) && t.app.isEmpty(), u("вставка «") + u(text) + u("» → «") + t.what + u("»"));
        };
        from("meet.google.com/abc", "https://meet.google.com/abc");
        from("  https://zoom.us/j/1?pwd=x  ", "https://zoom.us/j/1?pwd=x");
        from("http://t.me/durov", "https://t.me/durov");
        from("@durov", "@durov");
        from("youtube.com", "https://youtube.com");
        from("\"C:\\work\\intro v07.aep\"", "C:\\work\\intro v07.aep");
        from("C:/work/a.aep", "C:\\work\\a.aep");
        from("\\\\nas\\share\\a.aep", "\\\\nas\\share\\a.aep");
        from("intro_v07.aep", "");
        from("notes.txt", "");
        from("логотип.ai", "");
        from("позвонить маме", "");
        from("javascript:alert(1)", "");
        from("file:///C:/x", "");
        from("http://example.com/x", "");
        from("https://a@evil.com", "");

        check_(kind(target("")) == Kind::App && kind(target("C:\\a.aep")) == Kind::File && kind(target("@durov")) == Kind::Chat && kind(target("t.me/durov")) == Kind::Chat
                   && kind(target("https://zoom.us/j/1")) == Kind::Link && kind(target("durov", "Telegram")) == Kind::Chat && kind(target("durov")) == Kind::File,
               u("виды"));

        const auto at = [&](const char* what, const char* text, bool app, const char* want, const char* name = "") {
            const QString got = address(target(what, name), u(text), app);
            check_(got == u(want), u("адрес «") + u(what) + u(app ? "» (программа)" : "» (без программы)") + u(": ") + got);
        };
        at("@durov", "a b&c=#?", true, "tg://resolve?domain=durov&text=a%20b%26c%3D%23%3F");
        at("@durov", "", true, "tg://resolve?domain=durov");
        at("@durov", "да", false, "https://t.me/durov?text=%D0%B4%D0%B0");
        at("@durov", "@bot", true, "tg://resolve?domain=durov&text=%20%40bot");
        at("durov", "x", true, "tg://resolve?domain=durov&text=x", "Telegram");
        at("+79991234567", "x", true, "tg://resolve?phone=79991234567&text=x", "Telegram");
        at("https://t.me/durov", "x", true, "tg://resolve?domain=durov&text=x");
        at("https://t.me/some_bot?start=ref", "x", true, "tg://resolve?domain=some_bot&start=ref&text=x");
        at("https://t.me/durov?text=hi", "x", true, "tg://resolve?domain=durov&text=hi");
        at("https://t.me/durov/15", "x", true, "tg://resolve?domain=durov&post=15");
        at("https://t.me/+AbC_d-1", "x", true, "tg://join?invite=AbC_d-1");
        at("https://t.me/joinchat/AbCd", "x", true, "tg://join?invite=AbCd");
        at("https://t.me/+AbCd", "x", false, "https://t.me/+AbCd");
        at("https://t.me/c/123/45", "x", true, "tg://privatepost?channel=123&post=45");
        at("https://t.me/c/123/7/45", "x", true, "tg://privatepost?channel=123&post=45&thread=7");
        at("https://t.me/addstickers/Pack", "x", true, "https://t.me/addstickers/Pack");
        at("tg://resolve?domain=durov", "x", true, "tg://resolve?domain=durov&text=x");
        at("tg://resolve?domain=durov", "x", false, "https://t.me/durov?text=x");
        at("tg://join?invite=AbCd", "x", false, "https://t.me/+AbCd");
        at("https://discord.com/channels/11/22", "x", true, "discord://-/channels/11/22");
        at("https://discord.com/channels/@me/22", "x", true, "discord://-/channels/@me/22");
        at("https://discord.com/channels/11/22", "x", false, "https://discord.com/channels/11/22");
        at("discord://-/channels/11/22", "x", false, "https://discord.com/channels/11/22");
        at("https://app.asana.com/1/5/project/6/task/7?focus=true", "x", true, "asanadesktop:///app/1/5/project/6/task/7?focus=true");
        at("https://app.asana.com/0/1/2", "x", false, "https://app.asana.com/0/1/2");
        at("https://wa.me/79990000000", "a b", true, "whatsapp://send?phone=79990000000&text=a%20b");
        at("https://wa.me/79990000000", "a", false, "https://wa.me/79990000000?text=a");
        at("https://api.whatsapp.com/send?phone=%2B79990000000&text=hi", "a", true, "whatsapp://send?phone=79990000000&text=hi");
        at("https://chat.whatsapp.com/AbC", "a", true, "https://chat.whatsapp.com/AbC");
        at("meet.google.com/abc", "x", true, "https://meet.google.com/abc");
        at("https://example.com/a b\"c", "x", true, "https://example.com/a%20b%22c");
        at("C:\\a.aep", "x", true, "");

        check_(title(target("https://meet.google.com/abc")) == u("Google Meet") && title(target("@durov")) == u("Telegram")
                   && title(target("C:\\w\\intro_v07.aep", "After Effects")) == u("intro_v07.aep") && title(target("", "After Effects", "x")) == u("After Effects")
                   && title(target("https://www.example.com/x")) == u("example.com"),
               u("названия"));
        check_(fieldLabel(target("", "Telegram", "x")) == TXT("Кому: @имя или ссылка на чат") && fieldLabel(target("", "After Effects", "x")) == TXT("Файл: выберите или перетащите сюда")
                   && fieldLabel(target("", "Google Chrome", "x")) == TXT("Файл или ссылка") && fieldLabel(target("", "Spotify", "x")) == TXT("Файл или ссылка")
                   && fieldLabel({}) == TXT("Файл или ссылка"),
               u("подписи поля"));
        check_(fieldHint(target("@durov")) == TXT("Откроется чат, текст дела будет вписан") && fieldHint(target("t.me/+AbCd")) == TXT("Откроется чат")
                   && fieldHint(target("", "After Effects", "x")) == TXT("Просто запустится программа") && fieldHint({}).isEmpty()
                   && fieldHint(target("javascript:alert(1)")) == TXT("Такой адрес не откроется: нужна ссылка https"),
               u("пояснения"));

        QTemporaryDir tmp;
        const QString file = QDir::toNativeSeparators(tmp.filePath(u("проект 1.aep")));
        QFile f(file);
        check_(f.open(QIODevice::WriteOnly), u("временный файл"));
        f.close();
        const Plans::Target here{{}, {}, file}, gone{{}, {}, file + u(".нет")}, noApp{tmp.filePath(u("нет.exe")), u("x"), file};
        check_(check(here) == Result::Ok && check(gone) == Result::NoFile && check(noApp) == Result::NoApp && check({noApp.app, u("x"), {}}) == Result::NoApp
                   && check({file, u("x"), {}}) == Result::Ok && check({}) == Result::NoApp && check(target("\\\\no-such-server\\x\\a.aep")) == Result::Ok
                   && check(target("calc")) == Result::NoFile,
               u("проверка файлов и программ"));
        check_(check(target("https://zoom.us/j/1")) == Result::Ok && check(target("@durov")) == Result::Ok && check(target("http://example.com")) == Result::Refused
                   && check(target("file:///C:/x")) == Result::Refused && check(target("javascript:alert(1)")) == Result::Refused
                   && check(target("ms-settings:display")) == Result::Refused && check(target("https://a@evil.com")) == Result::Refused,
               u("проверка ссылок"));
        Scenes::setTestScenes({Scenes::makeItem(u("Утро"), {Scenes::fromItem(::Item{u("Calc"), u("C:/Apps/calc.exe"), {}, {}})})}, true);
        const Plans::Target morning = Scenes::target(Scenes::byName(u("Утро")));
        check_(kind(morning) == Kind::Scene && title(morning) == u("Утро") && check(morning) == Result::Ok && fieldHint(morning).contains(u("calc")), u("сцена"));
        Plans::Target lost = morning;
        lost.name = u("Вечер");
        check_(check(lost) == Result::NoApp && fieldHint(lost) == TXT("Такой сцены в меню уже нет"), u("сцены уже нет"));
        Scenes::setTestScenes({}, false);
        // Из самопроверки open() ничего не запускает и только проверяет
        check_(WinShell::testRun(u("самопроверка")), u("самопроверка должна запрещать запуск"));
        if (WinShell::testRun(u("самопроверка")))
            check_(open(here, {}) == Result::Ok && open(gone, {}) == Result::NoFile && open(target("javascript:alert(1)"), {}) == Result::Refused, u("open в самопроверке"));
        return bad;
    }
}
