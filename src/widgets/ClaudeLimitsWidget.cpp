#include "ClaudeLimitsWidget.h"
#include "../PlayBox.h"
#include "HttpCancel.h"
#include "../Lang.h"
#include "../Settings.h"
#include "../Shell.h"
#include "../Theme.h"
#include "../Updater.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QStringList>
#include <QStandardPaths>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>

#include <windows.h>
#include <winhttp.h>

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

using Err = ClaudeLimitsWidget::Err;
using FetchResult = ClaudeLimitsWidget::FetchResult;
using Limit = ClaudeLimitsWidget::Limit;

namespace
{
constexpr int kBaseInterval = 180;   // не чаще раза в 3 минуты
constexpr int kMaxInterval = 900;    // потолок паузы при 429 — 15 минут
constexpr int kPad = 12;
constexpr int kHeader = 22;
constexpr int kRowFull = 48;
constexpr int kRowCompact = 24;
constexpr int kFooter = 18;
constexpr int kCardWidth = WidgetBase::DefaultWidth;
constexpr int kButtonH = 28;
constexpr qint64 kMaxBody = 256 * 1024;
std::atomic_int g_accessCount{0};   // сколько раз читали файл входа или шли в сеть — только для --selftest-settings

const char* const kKeys[] = {"five_hour", "seven_day", "seven_day_opus", "seven_day_sonnet"};

// Поставщик: как войти, где лежит токен и откуда брать расход. Остальной код общий.
struct Provider
{
    const char* id;            // ключ виджета в settings.json
    const char* name;          // название официального клиента для подсказок
    const char* cli;           // команда официального клиента
    const char* loginArgs;     // вход (в окне терминала)
    const char* statusArgs;    // тихая проверка (клиент сам обновляет токен); nullptr — не умеет без окна
    const char* credRelPath;   // файл токена относительно %USERPROFILE%
    const wchar_t* host;       // единственный хост, куда уходит токен
    const char* install;       // как установить клиент
};
const Provider kProviders[] = {
    // Тихая проверка — «mcp list»: «auth status» токен не обновляет, а «mcp list» обновляет (проверено, 2.1.227)
    {"claudelimits", "Claude Code", "claude", "auth login", "mcp list", ".claude/.credentials.json", L"api.anthropic.com",
     "npm i -g @anthropic-ai/claude-code"},
    {"codexlimits", "Codex CLI", "codex", "login", "login status", ".codex/auth.json", L"chatgpt.com", "npm i -g @openai/codex"},
    // Gemini CLI входит при первом запуске без аргументов (выбор «Login with Google»)
    {"geminilimits", "Gemini CLI", "gemini", "", nullptr, ".gemini/oauth_creds.json", L"cloudcode-pa.googleapis.com",
     "npm i -g @google/gemini-cli"},
};
enum Kind { Claude = 0, Codex = 1, Gemini = 2 };

const Provider& prov(int kind)
{
    return kProviders[std::clamp(kind, 0, 2)];
}

QString credPath(int kind)
{
    return qEnvironmentVariable("USERPROFILE") + QLatin1Char('/') + QLatin1String(prov(kind).credRelPath);
}

QString keyLabel(const QString& key)
{
    if (key == QLatin1String("five_hour"))
        return TXT("Сессия (5 ч)");
    if (key == QLatin1String("seven_day"))
        return TXT("Неделя");
    if (key == QLatin1String("seven_day_opus"))
        return TXT("Неделя, Opus");
    if (key == QLatin1String("seven_day_sonnet"))
        return TXT("Неделя, Sonnet");
    if (key.startsWith(QLatin1String("win:")))
    {
        const qint64 s = key.mid(4).toLongLong();
        if (s == 5 * 3600)
            return TXT("Сессия (5 ч)");
        if (s == 7 * 86400)
            return TXT("Неделя");
        if (s >= 28 * 86400 && s <= 31 * 86400)
            return TXT("Месяц");
        if (s >= 86400)
            return TXT("Окно %1 д").arg(s / 86400);
        if (s >= 3600)
            return TXT("Окно %1 ч").arg(s / 3600);
        return TXT("Окно");
    }
    if (key.startsWith(QLatin1String("model:")))
        return key.mid(6);
    return key;
}

bool keyKnown(const QString& key)
{
    return key.startsWith(QLatin1String("win:")) || key.startsWith(QLatin1String("model:"))
           || std::any_of(std::begin(kKeys), std::end(kKeys), [&](const char* k) { return key == QLatin1String(k); });
}

QString dataPath(int kind)
{
    return Settings::limitsDataPath(QLatin1String(prov(kind).id));
}

// Согласие на чтение данных входа прямо с диска: для --limits-check, где Settings не загружены
bool consentFromDisk()
{
    QFile f(Settings::filePath());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    return o.contains(QLatin1String("limitsConsent")) ? o.value(QLatin1String("limitsConsent")).toBool(false) : Settings::limitsUsedBefore(o, false);
}

// Число секунд или миллисекунд (по порядку величины) -> unix-секунды
qint64 epochFromNumber(double v)
{
    if (!std::isfinite(v) || v <= 0)
        return 0;
    if (v > 1e11)
        v /= 1000.0;
    return qint64(v);
}

// resets_at: ISO 8601 (с долями секунды любой длины и зоной) или число (секунды/миллисекунды)
qint64 parseResets(const QJsonValue& v)
{
    if (v.isDouble())
        return epochFromNumber(v.toDouble());
    if (!v.isString())
        return 0;
    QString s = v.toString().trimmed();
    bool ok = false;
    const double num = s.toDouble(&ok);
    if (ok)
        return epochFromNumber(num);
    // Qt надёжно читает доли секунды только из трёх цифр — приводим к ним
    const int dot = s.indexOf(QLatin1Char('.'));
    if (dot > 0) {
        int end = dot + 1;
        while (end < s.size() && s.at(end).isDigit())
            ++end;
        QString frac = s.mid(dot + 1, end - dot - 1).left(3);
        while (frac.size() < 3)
            frac += QLatin1Char('0');
        s = s.left(dot + 1) + frac + s.mid(end);
    }
    QDateTime dt = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(s, Qt::ISODate);
    return dt.isValid() ? dt.toSecsSinceEpoch() : 0;
}

bool parsePct(const QJsonValue& v, double& out)
{
    double d = 0;
    if (v.isDouble())
        d = v.toDouble();
    else if (v.isString()) {
        bool ok = false;
        d = v.toString().toDouble(&ok);
        if (!ok)
            return false;
    } else
        return false;
    if (!std::isfinite(d))
        return false;
    out = std::clamp(d, 0.0, 100.0);
    return true;
}

// Разбор ответа: любое поле может отсутствовать, быть null или странным — такое просто пропускаем
bool parseLimits(int kind, const QByteArray& body, QList<Limit>& out)
{
    out.clear();
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (!doc.isObject())
        return false;
    const QJsonObject o = doc.object();
    if (kind == Codex) {
        // {"rate_limit": {"primary_window": {"used_percent", "limit_window_seconds", "reset_at" | "reset_after_seconds"}, "secondary_window": …}}
        const QJsonObject rl = o.value(QLatin1String("rate_limit")).isObject() ? o.value(QLatin1String("rate_limit")).toObject() : o;
        for (const char* name : {"primary_window", "secondary_window"}) {
            const QJsonObject w = rl.value(QLatin1String(name)).toObject();
            Limit l;
            if (w.isEmpty() || !parsePct(w.value(QLatin1String("used_percent")), l.pct))
                continue;
            const qint64 secs = qint64(w.value(QLatin1String("limit_window_seconds")).toDouble(0));
            l.key = secs > 0 ? QStringLiteral("win:%1").arg(secs) : QStringLiteral("win:0");
            l.resetsAt = parseResets(w.value(QLatin1String("reset_at")));
            const double after = w.value(QLatin1String("reset_after_seconds")).toDouble(0);
            if (l.resetsAt <= 0 && after > 0)
                l.resetsAt = QDateTime::currentSecsSinceEpoch() + qint64(after);
            out.append(l);
        }
        return !out.isEmpty();
    }
    if (kind == Gemini) {
        // {"buckets": [{"modelId", "remainingFraction", "resetTime", "tokenType"}]} — по модели берём самый израсходованный
        QHash<QString, Limit> byModel;
        for (const QJsonValue& v : o.value(QLatin1String("buckets")).toArray()) {
            const QJsonObject b = v.toObject();
            const QJsonValue frac = b.value(QLatin1String("remainingFraction"));
            const QString model = b.value(QLatin1String("modelId")).toString();
            if (!frac.isDouble() || model.isEmpty())
                continue;
            Limit l;
            l.key = QStringLiteral("model:") + model.left(40);
            l.pct = std::clamp((1.0 - frac.toDouble()) * 100.0, 0.0, 100.0);
            l.resetsAt = parseResets(b.value(QLatin1String("resetTime")));
            auto it = byModel.find(l.key);
            if (it == byModel.end() || it->pct < l.pct)
                byModel.insert(l.key, l);
        }
        out = byModel.values();
        std::sort(out.begin(), out.end(), [](const Limit& a, const Limit& b) { return a.pct != b.pct ? a.pct > b.pct : a.key < b.key; });
        if (out.size() > 4)
            out = out.mid(0, 4);
        return !out.isEmpty();
    }
    for (const char* k : kKeys) {
        const QJsonValue v = o.value(QLatin1String(k));
        if (!v.isObject())
            continue;
        const QJsonObject lo = v.toObject();
        Limit l;
        if (!parsePct(lo.value(QLatin1String("utilization")), l.pct))
            continue;
        l.key = QLatin1String(k);
        l.resetsAt = parseResets(lo.value(QLatin1String("resets_at")));
        out.append(l);
    }
    return !out.isEmpty();
}

QString resetText(qint64 resetsAt)
{
    if (resetsAt <= 0)
        return {};
    const qint64 s = resetsAt - QDateTime::currentSecsSinceEpoch();
    if (s <= 0)
        return TXT("сброс сейчас");
    const qint64 mins = (s + 59) / 60;
    const qint64 d = mins / 1440, h = (mins % 1440) / 60, m = mins % 60;
    if (d > 0)
        return TXT("сброс через %1 д %2 ч").arg(d).arg(h);
    if (h > 0)
        return TXT("сброс через %1 ч %2 мин").arg(h).arg(m);
    return TXT("сброс через %1 мин").arg(m);
}

QColor barColor(double pct)
{
    // От 80 % — цвет сигнала, ниже — цвет текста (акцента в виджетах нет)
    return pct >= 80 ? Theme::Signal.color() : Theme::TextColor.color();
}

// ---- сеть (WinHTTP). Токен читается только здесь, в потоке запроса, и нигде не сохраняется и не пишется ----

// Срок из JWT (поле exp) — у Codex в файле срока нет. Подпись не проверяем: это только подсказка «пора войти заново».
qint64 jwtExpiry(const QString& token)
{
    const QStringList parts = token.split(QLatin1Char('.'));
    if (parts.size() != 3)
        return 0;
    const QByteArray payload = QByteArray::fromBase64(parts[1].toLatin1(), QByteArray::Base64UrlEncoding);
    return epochFromNumber(QJsonDocument::fromJson(payload).object().value(QLatin1String("exp")).toDouble(0));
}

bool headerSafe(const QString& s)
{
    // Только печатные ASCII без пробелов: иначе в заголовок можно подсунуть лишнее
    return !s.isEmpty() && std::all_of(s.begin(), s.end(), [](QChar c) { return c.unicode() > 0x20 && c.unicode() < 0x7F; });
}

// Читает файл токена. Строки затираются вызывающим. Без согласия файл не открывается вообще.
Err readToken(int kind, bool consent, QString& token, QString& account)
{
    if (!allowLimitsAccess(consent))
        return Err::NoConsent;
    ++g_accessCount;
    QFile f(credPath(kind));
    if (!f.open(QIODevice::ReadOnly))
        return Err::NoToken;
    QByteArray raw = f.readAll();
    f.close();
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    raw.fill('\0');
    qint64 exp = 0;
    if (kind == Codex) {
        const QJsonObject t = doc.object().value(QLatin1String("tokens")).toObject();
        token = t.value(QLatin1String("access_token")).toString();
        account = t.value(QLatin1String("account_id")).toString();
        exp = jwtExpiry(token);
    } else if (kind == Gemini) {
        const QJsonObject o = doc.object();
        token = o.value(QLatin1String("access_token")).toString();
        exp = epochFromNumber(o.value(QLatin1String("expiry_date")).toDouble(0));
    } else {
        const QJsonObject oauth = doc.object().value(QLatin1String("claudeAiOauth")).toObject();
        token = oauth.value(QLatin1String("accessToken")).toString();
        exp = epochFromNumber(oauth.value(QLatin1String("expiresAt")).toDouble(0));
    }
    if (token.isEmpty())
        return Err::NoToken;
    if (exp > 0 && exp <= QDateTime::currentSecsSinceEpoch())
        return Err::Expired;   // сами токен не обновляем — это дело официального клиента
    if (!headerSafe(token) || (!account.isEmpty() && !headerSafe(account)))
        return Err::NoToken;
    return Err::None;
}

// Собирает заголовки с токеном. Err::None — готово; иначе причина, по которой в сеть идти нельзя.
Err buildHeaders(int kind, bool consent, std::wstring& headers)
{
    QString token, account;
    const Err result = readToken(kind, consent, token, account);
    if (result == Err::None) {
        headers = L"Authorization: Bearer " + token.toStdWString() + L"\r\nAccept: application/json\r\n";
        if (kind == Claude)
            headers += L"anthropic-beta: oauth-2025-04-20\r\n";
        else if (kind == Codex && !account.isEmpty())
            headers += L"ChatGPT-Account-Id: " + account.toStdWString() + L"\r\n";
        else if (kind == Gemini)
            headers += L"Content-Type: application/json\r\n";
    }
    token.fill(QChar(0));
    account.fill(QChar(0));
    return result;
}

// Как представляться серверу. По умолчанию честно: «StartMenu/<версия>». Старые имена официальных клиентов остались только запасом:
// если сервер отверг запрос из-за незнакомого клиента (HTTP 403/400), один повтор идёт под старым именем, и если он удался,
// дальше этот поставщик в этом процессе сразу так и работает (g_uaLegacy). Проверить живыми запросами из разработки нельзя.
std::atomic_bool g_uaLegacy[3];

std::wstring userAgent(int kind, bool legacy)
{
    if (!legacy)
        return L"StartMenu/" + Updater::currentVersion().toStdWString();
    return kind == Codex ? L"codex_cli_rs/0.1" : kind == Gemini ? L"GeminiCLI/0.1" : L"claude-code/2.0.0";
}

// Один HTTPS-запрос к хосту поставщика. Заголовки не затирает — это делает вызывающий.
void httpCall(HttpCancel& ctl, int kind, const wchar_t* verb, const wchar_t* path, const std::wstring& headers,
              const QByteArray& body, FetchResult& res, bool legacyUa = false)
{
    ++g_accessCount;
    res.err = Err::Net;
    res.body.clear();
    if (PlayBox::active())   // песочница в сеть не ходит
        return;
    const std::wstring uaText = userAgent(kind, legacyUa);
    const wchar_t* ua = uaText.c_str();
    HttpHandle session(&ctl, true, WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h)
        session.h = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h || !session.attach())
        return;
    WinHttpSetTimeouts(session.h, 10000, 10000, 10000, 10000);

    HttpHandle conn(&ctl, false, WinHttpConnect(session.h, prov(kind).host, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!conn.h)
        return;
    HttpHandle req(&ctl, false, WinHttpOpenRequest(conn.h, verb, path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req.h)
        return;
    // Редиректы запрещены: токен не должен уйти на другой хост
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));

    const BOOL sent = WinHttpSendRequest(req.h, headers.c_str(), DWORD(-1), body.isEmpty() ? WINHTTP_NO_REQUEST_DATA : LPVOID(body.constData()),
                                         DWORD(body.size()), DWORD(body.size()), 0);
    if (!sent || !WinHttpReceiveResponse(req.h, nullptr))
        return;

    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return;
    res.status = int(status);
    if (status != 200) {
        // Текст ошибки сервера — для журнала (в нём нет токена); не больше 2 КБ
        DWORD avail = 0;
        if (WinHttpQueryDataAvailable(req.h, &avail) && avail > 0) {
            QByteArray chunk(int(std::min<DWORD>(avail, 2048)), Qt::Uninitialized);
            DWORD got = 0;
            if (WinHttpReadData(req.h, chunk.data(), DWORD(chunk.size()), &got))
                res.body = chunk.left(int(got));
        }
    }

    if (status == 429) {
        wchar_t buf[32] = {};
        DWORD bs = sizeof(buf) - sizeof(wchar_t);
        if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CUSTOM, L"Retry-After", buf, &bs, WINHTTP_NO_HEADER_INDEX))
            res.retryAfter = QString::fromWCharArray(buf).trimmed().toInt();
        res.err = Err::RateLimited;
        return;
    }
    if (status == 401 || status == 403) {
        res.err = Err::Unauthorized;
        return;
    }
    if (status >= 500) {
        res.err = Err::Server;
        return;
    }
    if (status != 200)
        return;   // в том числе 3xx: не идём по редиректам

    for (;;) {
        if (ctl.cancelled() || ctl.expired(25000))
            return;
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail))
            return;
        if (avail == 0)
            break;
        if (res.body.size() + qint64(avail) > kMaxBody)
            return;
        QByteArray chunk(int(avail), Qt::Uninitialized);
        DWORD got = 0;
        if (!WinHttpReadData(req.h, chunk.data(), avail, &got))
            return;
        res.body.append(chunk.constData(), int(got));
    }
    res.err = Err::None;
}

// Запрос с честным User-Agent и одним запасным повтором под старым именем (см. g_uaLegacy)
void httpCallUa(HttpCancel& ctl, int kind, const wchar_t* verb, const wchar_t* path, const std::wstring& headers,
                const QByteArray& body, FetchResult& res)
{
    const int k = std::clamp(kind, 0, 2);
    const bool legacy = g_uaLegacy[k].load();
    httpCall(ctl, kind, verb, path, headers, body, res, legacy);
    res.legacyUa = legacy;
    if (legacy || ctl.cancelled() || (res.status != 403 && res.status != 400) || res.body.contains("license"))
        return;
    FetchResult retry;
    retry.step = res.step;
    httpCall(ctl, kind, verb, path, headers, body, retry, true);
    if (retry.err == Err::None) {
        g_uaLegacy[k].store(true);
        retry.legacyUa = true;
        res = retry;
    }
}

FetchResult fetchUsage(int kind, bool consent, HttpCancel& ctl)
{
    FetchResult res;
    std::wstring headers;
    res.err = buildHeaders(kind, consent, headers);
    if (res.err != Err::None)
        return res;
    if (kind == Codex) {
        res.step = QStringLiteral("wham/usage");
        httpCallUa(ctl, kind, L"GET", L"/backend-api/wham/usage", headers, {}, res);
    }
    else if (kind == Gemini) {
        // Сначала узнаём проект Code Assist, потом его квоты
        const QByteArray meta = R"({"metadata":{"ideType":"IDE_UNSPECIFIED","platform":"PLATFORM_UNSPECIFIED","pluginType":"GEMINI"}})";
        res.step = QStringLiteral("loadCodeAssist");
        httpCallUa(ctl, kind, L"POST", L"/v1internal:loadCodeAssist", headers, meta, res);
        if (res.err == Err::None) {
            const QJsonValue p = QJsonDocument::fromJson(res.body).object().value(QLatin1String("cloudaicompanionProject"));
            const QString project = p.isObject() ? p.toObject().value(QLatin1String("id")).toString() : p.toString();
            QJsonObject q;
            if (!project.isEmpty())
                q.insert(QLatin1String("project"), project);
            res.step = QStringLiteral("retrieveUserQuota");
            httpCallUa(ctl, kind, L"POST", L"/v1internal:retrieveUserQuota", headers, QJsonDocument(q).toJson(QJsonDocument::Compact), res);
        }
    } else
        httpCallUa(ctl, kind, L"GET", L"/api/oauth/usage", headers, {}, res);
    std::fill(headers.begin(), headers.end(), L'\0');
    return res;
}

// Проверка файла токена без запроса: токен читается, но не сохраняется и тут же затирается
Err probeToken(int kind, bool consent)
{
    QString token, account;
    const Err e = readToken(kind, consent, token, account);
    token.fill(QChar(0));
    account.fill(QChar(0));
    return e;
}

// ---- официальный клиент (npm-шим .cmd или .exe) ----

QString findCli(int kind)
{
    const QString name = QString::fromLatin1(prov(kind).cli);
    const QStringList files{name + QStringLiteral(".cmd"), name + QStringLiteral(".exe")};
    for (const QString& n : files) {
        const QString f = QStandardPaths::findExecutable(n);
        if (!f.isEmpty())
            return QDir::toNativeSeparators(f);
    }
    // PATH у меню мог быть урезан — смотрим обычные места установки
    const QStringList dirs{qEnvironmentVariable("APPDATA") + QStringLiteral("/npm"), qEnvironmentVariable("USERPROFILE") + QStringLiteral("/.local/bin")};
    for (const QString& d : dirs)
        for (const QString& n : files)
            if (QFileInfo::exists(d + QLatin1Char('/') + n))
                return QDir::toNativeSeparators(d + QLatin1Char('/') + n);
    return {};
}

// cmd.exe <флаг> ""путь" аргументы" — внешние кавычки cmd снимает сам
std::wstring cmdLine(const QString& cli, const char* args, const wchar_t* flag)
{
    std::wstring s = L"cmd.exe ";
    s += flag;
    s += L" \"\"";
    s += cli.toStdWString();
    s += L"\" ";
    s += QString::fromLatin1(args).toStdWString();
    s += L"\"";
    return s;
}

// Вход: видимое окно терминала, чтобы пользователь видел ссылку и подтверждение. Окно остаётся открытым (/k).
bool launchLogin(int kind, const QString& cli)
{
    std::wstring line = cmdLine(cli, prov(kind).loginArgs, L"/k");
    std::wstring title = QString::fromLatin1(prov(kind).name).toStdWString() + L" login";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.lpTitle = title.data();
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// Скрытый запуск проверки входа: вывод уходит в NUL (в нём может быть почта), нужен только факт запуска.
// Таймаут 45 с; при отмене или таймауте процесс и его потомки убиваются через job.
void runStatusHidden(int kind, const QString& cli, const std::shared_ptr<std::atomic_bool>& cancel)
{
    if (!prov(kind).statusArgs)
        return;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (nul == INVALID_HANDLE_VALUE)
        return;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li));
    }
    std::wstring line = cmdLine(cli, prov(kind).statusArgs, L"/c");
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = si.hStdOutput = si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) {
        if (job)
            AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
        for (int waited = 0; waited < 45000 && !cancel->load(); waited += 100)   // «mcp list» опрашивает серверы — бывает дольше 15 с
            if (WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0)
                break;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    if (job)
        CloseHandle(job);   // убивает всё, что ещё живо
    CloseHandle(nul);
}

QString noConsentText()
{
    return TXT("Включите чтение данных входа в настройках");
}

QString consentText(int kind)
{
    const Provider& pv = prov(kind);
    const char* company = kind == Codex ? "OpenAI" : kind == Gemini ? "Google" : "Anthropic";
    return TXT("Берёт вход из %1 и спрашивает расход лимитов у %2 (%3). Больше никуда ничего не отправляет и вход нигде не сохраняет. До нажатия «Включить» ничего не читает.")
        .arg(QLatin1String(pv.name), QLatin1String(company), QString::fromWCharArray(pv.host));
}

// Какой файл читается — в подсказке виджета
QString credHint(int kind)
{
    return TXT("Файл входа: %1")
        .arg(QStringLiteral("%USERPROFILE%\\") + QString::fromLatin1(prov(kind).credRelPath).replace(QLatin1Char('/'), QLatin1Char('\\')));
}
}   // namespace

// ---- виджет ----

ClaudeLimitsWidget::ClaudeLimitsWidget(QWidget* owner, int kind)
    : WidgetBase(owner), m_kind(std::clamp(kind, 0, 2))
{
    setMouseTracking(true);
    m_tick.setInterval(30 * 1000);
    connect(&m_tick, &QTimer::timeout, this, &ClaudeLimitsWidget::onTick);
    m_loginPoll.setInterval(5000);
    connect(&m_loginPoll, &QTimer::timeout, this, &ClaudeLimitsWidget::pollLogin);
    loadFile();
    refreshCredInfo();
    updateTooltip();
    m_lastShape = -1;
    resize(defaultSize());
    checkShape();
}

ClaudeLimitsWidget::~ClaudeLimitsWidget()
{
    // Не ждём потоки: отмена и немедленный выход. Потоки сами доживут и удалятся, результат отбрасывается.
    if (m_cancel)
        m_cancel->store(true);
    if (m_http)
        m_http->cancel();
}

QString ClaudeLimitsWidget::widgetTitle()
{
    return TXT("Лимиты Claude");
}

QString ClaudeLimitsWidget::codexTitle()
{
    return TXT("Лимиты ChatGPT");
}

QString ClaudeLimitsWidget::geminiTitle()
{
    return TXT("Лимиты Gemini");
}

QString ClaudeLimitsWidget::id() const
{
    return QLatin1String(prov(m_kind).id);
}

QString ClaudeLimitsWidget::title() const
{
    return m_kind == Codex ? codexTitle() : m_kind == Gemini ? geminiTitle() : widgetTitle();
}

bool ClaudeLimitsWidget::consentNow() const
{
    return m_testConsent >= 0 ? m_testConsent != 0 : Settings::get().limitsConsent;
}

bool ClaudeLimitsWidget::access() const
{
    return allowLimitsAccess(consentNow(), m_enabled);
}

bool ClaudeLimitsWidget::cardShown() const
{
    return !consentNow() || !m_enabled;
}

QString ClaudeLimitsWidget::cardText() const
{
    return consentNow() ? consentText(m_kind) : noConsentText();
}

void ClaudeLimitsWidget::setTestConsent(bool consent)
{
    m_testConsent = consent ? 1 : 0;
    updateTooltip();
    resize(defaultSize());
}

// Заглушка без согласия: клик открывает окно настроек сразу на группе «Лимиты ИИ»
void ClaudeLimitsWidget::openConsentSettings()
{
    if (m_testConsent >= 0)
        return;   // снимки
    emit busyChanged(true);
    WinShell::startSelf(QStringList{QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("widgets.limitsConsent")});
    emit busyChanged(false);
}

int ClaudeLimitsWidget::accessCount()
{
    return g_accessCount.load();
}

void ClaudeLimitsWidget::clearCache()
{
    for (const QString& id : Settings::limitsWidgetIds()) {
        const QString path = Settings::limitsDataPath(id);
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        if (!o.contains(QLatin1String("cache")))
            continue;
        o.remove(QLatin1String("cache"));
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
            out.commit();
        }
    }
}

int ClaudeLimitsWidget::cardTextHeight(int width) const
{
    QFont f = font();
    f.setPixelSize(12);
    const QString text = cardText();
    return QFontMetrics(f).boundingRect(QRect(0, 0, width, 10000), Qt::TextWordWrap, text).height();
}

QSize ClaudeLimitsWidget::defaultSize() const
{
    if (cardShown())
        return QSize(kCardWidth, kPad * 2 + kHeader + 8 + cardTextHeight(kCardWidth - kPad * 2) + 12 + kButtonH);
    const int rows = std::max(int(m_limits.size()), 2);
    return QSize(DefaultWidth, kPad * 2 + kHeader + rows * kRowFull + kFooter);
}

QSize ClaudeLimitsWidget::minSize() const
{
    if (cardShown())
        return defaultSize();
    // Без данных виджет показывает подсказку об ошибке — ей нужно до трёх строк (и кнопка входа под ними)
    const bool hint = m_limits.isEmpty() && m_err != Err::None;
    const int btn = hint && loginNeeded() ? 8 + kButtonH : 0;
    return QSize(200, kPad * 2 + kHeader + (hint ? 3 * 16 : kRowCompact) + btn);
}

// ---- файл: флаг и кэш (токена тут нет) ----

void ClaudeLimitsWidget::loadFile()
{
    QFile f(dataPath(m_kind));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    m_enabled = o.value(QLatin1String("enabled")).toBool(false);
    if (!m_enabled)
        return;
    const QJsonObject cache = o.value(QLatin1String("cache")).toObject();
    m_okAt = qint64(cache.value(QLatin1String("savedAt")).toDouble(0));
    for (const QJsonValue& v : cache.value(QLatin1String("limits")).toArray()) {
        const QJsonObject lo = v.toObject();
        Limit l;
        l.key = lo.value(QLatin1String("key")).toString();
        if (!keyKnown(l.key))
            continue;
        double pct = 0;
        if (!parsePct(lo.value(QLatin1String("pct")), pct))
            continue;
        l.pct = pct;
        l.resetsAt = qint64(lo.value(QLatin1String("resetsAt")).toDouble(0));
        m_limits.append(l);
    }
    if (m_limits.isEmpty())
        m_okAt = 0;
}

void ClaudeLimitsWidget::saveFile() const
{
    QJsonObject o;
    o.insert(QLatin1String("enabled"), m_enabled);
    if (m_enabled && !m_limits.isEmpty()) {
        QJsonArray arr;
        for (const Limit& l : m_limits)
            arr.append(QJsonObject{{QLatin1String("key"), l.key}, {QLatin1String("pct"), l.pct}, {QLatin1String("resetsAt"), double(l.resetsAt)}});
        o.insert(QLatin1String("cache"), QJsonObject{{QLatin1String("savedAt"), double(m_okAt)}, {QLatin1String("limits"), arr}});
    }
    const QString path = dataPath(m_kind);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

void ClaudeLimitsWidget::setEnabled(bool on)
{
    m_enabled = on;
    m_err = Err::None;
    m_interval = kBaseInterval;
    m_lastAttempt = 0;
    if (!on) {
        m_limits.clear();
        m_okAt = 0;
    }
    saveFile();
    updateTooltip();
    checkShape();
    refresh();
    if (on && shownNow())
        fetchNow();
}

void ClaudeLimitsWidget::setTestState(bool enabled, const QList<Limit>& limits, Err err, qint64 okAt)
{
    m_testConsent = 1;
    m_enabled = enabled;
    m_limits = limits;
    m_err = err;
    m_okAt = okAt;
    m_lastAttempt = QDateTime::currentSecsSinceEpoch();   // в сеть не ходим
    updateTooltip();
    resize(defaultSize());
}

// Нужный размер зависит от состояния (карточка / число строк) — говорим меню, когда он поменялся
void ClaudeLimitsWidget::checkShape()
{
    const bool hint = m_limits.isEmpty() && m_err != Err::None;
    const int shape = !consentNow() ? 40 : m_enabled ? 1 + std::min(int(m_limits.size()), 4) + (hint ? 8 : 0) + (hint && loginNeeded() ? 16 : 0) : 0;
    if (shape == m_lastShape)
        return;
    const bool first = m_lastShape < 0;
    m_lastShape = shape;
    if (!first)
        emit preferredSizeChanged();
}

// ---- запросы ----

void ClaudeLimitsWidget::setBackgroundPolling(bool on)
{
    m_background = on;
    if (on)
    {
        m_tick.start();
        onTick();
    }
    else if (!shownNow())
        m_tick.stop();
}

void ClaudeLimitsWidget::ensureEnabled()
{
    if (!m_enabled && consentNow())
        setEnabled(true);
}

void ClaudeLimitsWidget::syncFromFile()
{
    if (!access() || m_fetching)
        return;
    QFile f(dataPath(m_kind));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject cache = QJsonDocument::fromJson(f.readAll()).object().value(QLatin1String("cache")).toObject();
    const qint64 at = qint64(cache.value(QLatin1String("savedAt")).toDouble(0));
    if (at <= m_okAt)
        return;
    QList<Limit> fresh;
    for (const QJsonValue& v : cache.value(QLatin1String("limits")).toArray()) {
        const QJsonObject lo = v.toObject();
        Limit l;
        l.key = lo.value(QLatin1String("key")).toString();
        double pct = 0;
        if (!keyKnown(l.key) || !parsePct(lo.value(QLatin1String("pct")), pct))
            continue;
        l.pct = pct;
        l.resetsAt = qint64(lo.value(QLatin1String("resetsAt")).toDouble(0));
        fresh.append(l);
    }
    if (fresh.isEmpty())
        return;
    m_limits = fresh;
    m_okAt = at;
    m_err = Err::None;
    updateTooltip();
    checkShape();
    refresh();
}

void ClaudeLimitsWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    setActive(true);
}

void ClaudeLimitsWidget::hideEvent(QHideEvent* e)
{
    setActive(false);
    WidgetBase::hideEvent(e);
}

void ClaudeLimitsWidget::refresh()
{
    update();
    emit contentChanged();
}

void ClaudeLimitsWidget::setActive(bool on)
{
    m_active = on;
    if (!on) {
        if (!m_background && !isVisible())
            m_tick.stop();
        m_loginPoll.stop();
        return;
    }
    m_tick.start();   // опрос идёт только пока виджет виден
    checkShape();     // согласие могли выдать или забрать, пока виджета не было видно
    updateTooltip();
    syncFromFile();   // панель задач могла уже получить свежие данные
    m_silentTried = false;
    if (m_login == Login::Waiting) {
        if (QDateTime::currentSecsSinceEpoch() >= m_waitUntil)
            stopWait();
        else {
            m_loginPoll.start();
            pollLogin();
        }
    }
    // Данные старше минуты — обновляем сразу, не дожидаясь обычной паузы (если сервер не просил подождать)
    if (access() && !m_fetching && m_err != Err::RateLimited && QDateTime::currentSecsSinceEpoch() - qMax(m_okAt, m_lastAttempt) >= 60)
        fetchNow();
    else
        onTick();
}

void ClaudeLimitsWidget::onTick()
{
    refresh();   // обновляем «сброс через …»
    checkShape();
    updateTooltip();
    syncFromFile();
    if (access() && !m_fetching && QDateTime::currentSecsSinceEpoch() - qMax(m_lastAttempt, m_okAt) >= m_interval)
        fetchNow();
}

void ClaudeLimitsWidget::fetchNow()
{
    if (!access() || m_fetching)
        return;   // без согласия ни файл входа, ни сеть не трогаем
    m_fetching = true;
    m_lastAttempt = QDateTime::currentSecsSinceEpoch();
    if (m_http)
        m_http->cancel();   // прошлый запрос (если ещё висит) больше не нужен
    m_http = std::make_shared<HttpCancel>();
    const QPointer<ClaudeLimitsWidget> guard(this);
    const auto http = m_http;
    const int kind = m_kind;
    const bool consent = consentNow();
    QThread* t = QThread::create([guard, http, kind, consent] {
        const FetchResult r = fetchUsage(kind, consent, *http);
        if (http->cancelled())
            return;
        QMetaObject::invokeMethod(
            qApp, [guard, r] {
                if (guard)
                    guard->onResult(r);
            },
            Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

QString ClaudeLimitsWidget::diagnose(int kind)
{
    const bool consent = consentFromDisk();
    if (!allowLimitsAccess(consent))
        return QStringLiteral("нет согласия (limitsConsent): файл входа не читается, запрос не отправлен");
    // Почему нет токена — только факты о файле, без значений
    {
        QFile f(credPath(kind));
        if (!f.open(QIODevice::ReadOnly))
            return QStringLiteral("нет доступа к файлу: ") + credPath(kind);
        QByteArray raw = f.readAll();
        QJsonParseError pe{};
        const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
        raw.fill('\0');
        if (pe.error != QJsonParseError::NoError)
            return QStringLiteral("файл не JSON: ") + pe.errorString();
        if (kind == Claude) {
            const QJsonObject oauth = doc.object().value(QLatin1String("claudeAiOauth")).toObject();
            QString t = oauth.value(QLatin1String("accessToken")).toString();
            const bool safe = headerSafe(t);
            const qsizetype n = t.size();
            t.fill(QChar(0));
            if (n == 0 || !safe)
                return QStringLiteral("токен: длина %1, допустимые символы: %2").arg(n).arg(safe ? 1 : 0);
        }
    }
    HttpCancel ctl;
    const FetchResult r = fetchUsage(kind, consent, ctl);
    QList<Limit> parsed;
    const bool ok = r.err == Err::None && parseLimits(kind, r.body, parsed);
    return QStringLiteral("err=%1 http=%2 parsed=%3 keys=%4").arg(int(r.err)).arg(r.status).arg(ok ? parsed.size() : -1)
        .arg(QJsonDocument::fromJson(r.body).object().keys().join(QLatin1Char(',')));
}

void ClaudeLimitsWidget::onResult(const FetchResult& r)
{
    m_fetching = false;
    m_lastAttempt = QDateTime::currentSecsSinceEpoch();
    if (!access())
        return;   // пока ждали ответ, функцию выключили или забрали согласие
    refreshCredInfo();
    if (r.err != Err::None && r.status != 0) {
        // Почему сервер отказал: только сообщение из ответа, без заголовков и токена
        const QJsonObject eo = QJsonDocument::fromJson(r.body).object().value(QLatin1String("error")).toObject();
        QString msg = eo.value(QLatin1String("message")).toString();
        if (msg.isEmpty())
            msg = QString::fromUtf8(r.body.left(300)).simplified();
        WinShell::log(QStringLiteral("%1: %2 → HTTP %3 %4").arg(id(), r.step).arg(r.status).arg(msg.left(300)));
    }
    if (r.legacyUa)
        WinShell::log(QStringLiteral("%1: сервер принял запрос только под старым User-Agent, дальше работаем так").arg(id()));
    // Gemini: Google закрыл Code Assist для личных аккаунтов («нет лицензии») — повторный вход не поможет
    if (m_kind == Gemini && r.status == 403 && r.body.contains("license")) {
        m_err = Err::NoLicense;
        m_interval = kMaxInterval;
        updateTooltip();
        checkShape();
        refresh();
        return;
    }
    if (r.err != Err::None && r.status == 0)
        WinShell::log(QStringLiteral("%1: ошибка %2 без ответа сервера").arg(id()).arg(int(r.err)));
    switch (r.err) {
    case Err::None: {
        QList<Limit> fresh;
        if (parseLimits(m_kind, r.body, fresh)) {
            m_limits = fresh;
            m_okAt = m_lastAttempt;
            m_err = Err::None;
            m_noCli = false;
            m_interval = kBaseInterval;
            if (m_login == Login::Waiting)
                stopWait();
            saveFile();
        } else {
            m_err = Err::BadData;
            WinShell::log(QStringLiteral("%1: ответ не разобран, ключи: %2").arg(id(), QJsonDocument::fromJson(r.body).object().keys().join(QLatin1Char(','))));
        }
        break;
    }
    case Err::RateLimited:
        m_err = r.err;
        m_interval = r.retryAfter > 0 ? std::clamp(r.retryAfter, kBaseInterval, kMaxInterval) : std::min(m_interval * 2, kMaxInterval);
        break;
    case Err::Server:
        m_err = r.err;
        m_interval = std::min(m_interval * 2, kMaxInterval);
        break;
    case Err::Expired:
        m_err = r.err;
        if (!m_silentTried && m_login == Login::Idle)
            startSilent();   // официальный клиент сам обновит токен, если сможет
        break;
    default:
        m_err = r.err;
        break;
    }
    updateTooltip();
    checkShape();
    refresh();
}

// ---- вход ----

bool ClaudeLimitsWidget::loginNeeded() const
{
    return access() && m_login == Login::Idle && (m_err == Err::NoToken || m_err == Err::Expired || m_err == Err::Unauthorized);
}

void ClaudeLimitsWidget::refreshCredInfo()
{
    if (!consentNow()) {
        m_lastLogin = QDateTime();
        return;
    }
    m_lastLogin = QFileInfo(credPath(m_kind)).lastModified();
}

void ClaudeLimitsWidget::startSilent()
{
    m_silentTried = true;
    if (m_login != Login::Idle || !access())
        return;
    if (!prov(m_kind).statusArgs)
        return;   // клиент не умеет проверять вход без окна
    const QString cli = findCli(m_kind);
    if (cli.isEmpty())
        return;   // подсказку «установите» покажем по нажатию кнопки
    if (m_cancel)
        m_cancel->store(true);   // прошлая тихая проверка (если ещё идёт) больше не нужна
    m_login = Login::Silent;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    const QPointer<ClaudeLimitsWidget> guard(this);
    const auto cancel = m_cancel;
    const int kind = m_kind;
    QThread* t = QThread::create([guard, cancel, cli, kind] {
        runStatusHidden(kind, cli, cancel);
        QMetaObject::invokeMethod(
            qApp, [guard] {
                if (guard)
                    guard->onSilentDone();
            },
            Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
    checkShape();
    refresh();
}

void ClaudeLimitsWidget::onSilentDone()
{
    if (m_login != Login::Silent)
        return;
    m_login = Login::Idle;
    refreshCredInfo();
    if (access() && probeToken(m_kind, consentNow()) == Err::None) {
        // клиент обновил файл — сразу берём данные
        m_err = Err::None;
        m_interval = kBaseInterval;
        m_lastAttempt = 0;
        if (shownNow())
            fetchNow();
    }
    updateTooltip();
    checkShape();
    refresh();
}

void ClaudeLimitsWidget::startLogin()
{
    if (m_login != Login::Idle || !access())
        return;
    const QString cli = findCli(m_kind);
    bool ok = !cli.isEmpty();
    if (ok) {
        emit busyChanged(true);   // пока запускаем окно, меню не должно закрыться
        ok = launchLogin(m_kind, cli);
        emit busyChanged(false);
    }
    m_noCli = !ok;
    if (ok) {
        m_login = Login::Waiting;
        m_waitUntil = QDateTime::currentSecsSinceEpoch() + 10 * 60;
        m_credMtime = QFileInfo(credPath(m_kind)).lastModified();
        if (shownNow())
            m_loginPoll.start();
    }
    checkShape();
    refresh();
}

// Раз в 5 с смотрим, не обновился ли файл токена после входа
void ClaudeLimitsWidget::pollLogin()
{
    if (m_login != Login::Waiting || !consentNow()) {
        m_loginPoll.stop();
        if (m_login == Login::Waiting)
            stopWait();
        return;
    }
    if (QDateTime::currentSecsSinceEpoch() >= m_waitUntil) {
        stopWait();   // время вышло — снова кнопка
        return;
    }
    const QDateTime mt = QFileInfo(credPath(m_kind)).lastModified();
    if (mt == m_credMtime)
        return;
    m_credMtime = mt;
    if (probeToken(m_kind, consentNow()) == Err::None) {
        m_err = Err::None;
        stopWait();
        m_interval = kBaseInterval;
        m_lastAttempt = 0;
        refreshCredInfo();
        fetchNow();
        refresh();
    }
}

void ClaudeLimitsWidget::stopWait()
{
    m_login = Login::Idle;
    m_loginPoll.stop();
    checkShape();
    refresh();
}

// ---- мышь ----

ClaudeLimitsWidget::Hit ClaudeLimitsWidget::hitAt(const QPoint& pt) const
{
    if (m_btnRect.contains(pt))
        return Hit::Enable;
    if (m_offRect.contains(pt))
        return Hit::Disable;
    if (m_loginRect.contains(pt))
        return Hit::Login;
    return Hit::None;
}

void ClaudeLimitsWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) {
        m_pressHit = hitAt(e->pos());
        if (m_pressHit != Hit::None) {
            e->accept();
            return;
        }
    }
    WidgetBase::mousePressEvent(e);   // пустое место — перетаскивание
}

void ClaudeLimitsWidget::mouseMoveEvent(QMouseEvent* e)
{
    const Hit h = hitAt(e->pos());
    if (h != m_hover) {
        m_hover = h;
        if (h == Hit::None)
            unsetCursor();
        else
            setCursor(Qt::PointingHandCursor);
        refresh();
    }
    WidgetBase::mouseMoveEvent(e);
}

void ClaudeLimitsWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_pressHit != Hit::None) {
        const Hit pressed = m_pressHit;
        m_pressHit = Hit::None;
        e->accept();
        if (e->button() == Qt::LeftButton && hitAt(e->pos()) == pressed) {
            if (pressed == Hit::Enable && !consentNow())
                openConsentSettings();
            else if (pressed == Hit::Login)
                startLogin();
            else
                setEnabled(pressed == Hit::Enable);
        }
        return;
    }
    WidgetBase::mouseReleaseEvent(e);
}

void ClaudeLimitsWidget::leaveEvent(QEvent* e)
{
    if (m_hover != Hit::None) {
        m_hover = Hit::None;
        unsetCursor();
        refresh();
    }
    WidgetBase::leaveEvent(e);
}

// ---- рисование ----

QString ClaudeLimitsWidget::hintText() const
{
    if (m_login == Login::Silent)
        return TXT("Проверяем вход…");
    if (m_login == Login::Waiting)
        return TXT("Завершите вход в окне терминала…");
    if (m_noCli && loginNeeded())
        return TXT("Установите %1 (%2) и нажмите «Войти»").arg(QLatin1String(prov(m_kind).name), QLatin1String(prov(m_kind).install));
    switch (m_err) {
    case Err::NoToken:
        return TXT("Сначала войдите в %1").arg(QLatin1String(prov(m_kind).name));
    case Err::Expired:
        if (m_lastLogin.isValid())
            return TXT("Нужно войти заново (последний вход %1)").arg(m_lastLogin.date().toString(QStringLiteral("dd.MM.yyyy")));
        return TXT("Нужно войти заново");
    case Err::Unauthorized:
        return TXT("Вход не принят, войдите заново");
    case Err::RateLimited:
        return TXT("Слишком частые запросы, повтор позже");
    case Err::Server:
    case Err::Net:
        return TXT("Нет связи с сервером");
    case Err::BadData:
        return TXT("Данные недоступны");
    case Err::NoLicense:
        return TXT("Google больше не даёт личным аккаунтам лимиты через Gemini CLI (нужна рабочая лицензия Gemini Code Assist)");
    case Err::NoConsent:
        return noConsentText();
    default:
        return {};
    }
}

void ClaudeLimitsWidget::updateTooltip()
{
    if (!consentNow()) {
        setToolTip(noConsentText());
        return;
    }
    if (cardShown()) {
        setToolTip(credHint(m_kind));
        return;
    }
    QStringList lines;
    for (const Limit& l : m_limits) {
        QString s = QStringLiteral("%1: %2%").arg(keyLabel(l.key)).arg(qRound(l.pct));
        const QString rt = resetText(l.resetsAt);
        if (!rt.isEmpty())
            s += QStringLiteral(", ") + rt;
        lines << s;
    }
    setToolTip(lines.join(QLatin1Char('\n')));
}

void ClaudeLimitsWidget::paintContent(QPainter& p)
{
    p.setClipRect(rect());
    paintBox(p, rect().adjusted(kPad, kPad, -kPad, -kPad));
}

// ---- раздел в составном виджете «Лимиты ИИ» ----

int ClaudeLimitsWidget::sectionWidth() const
{
    return defaultSize().width() - 2 * kPad;
}

int ClaudeLimitsWidget::sectionHeight() const
{
    return defaultSize().height() - 2 * kPad;
}

int ClaudeLimitsWidget::sectionMinHeight() const
{
    return minSize().height() - 2 * kPad;
}

void ClaudeLimitsWidget::paintSection(QPainter& p, const QRect& box)
{
    p.save();
    p.setClipRect(box);
    paintBox(p, box);
    p.restore();
}

bool ClaudeLimitsWidget::sectionHover(const QPoint& pt)
{
    const Hit h = hitAt(pt);
    if (h != m_hover) {
        m_hover = h;
        refresh();
    }
    return h != Hit::None;
}

bool ClaudeLimitsWidget::sectionPress(const QPoint& pt)
{
    m_pressHit = hitAt(pt);
    return m_pressHit != Hit::None;
}

void ClaudeLimitsWidget::sectionRelease(const QPoint& pt)
{
    const Hit pressed = m_pressHit;
    m_pressHit = Hit::None;
    if (pressed == Hit::None || hitAt(pt) != pressed)
        return;
    if (pressed == Hit::Enable && !consentNow())
        openConsentSettings();
    else if (pressed == Hit::Login)
        startLogin();
    else
        setEnabled(pressed == Hit::Enable);
}

void ClaudeLimitsWidget::sectionLeave()
{
    if (m_hover != Hit::None) {
        m_hover = Hit::None;
        refresh();
    }
}

void ClaudeLimitsWidget::paintBox(QPainter& p, const QRect& r)
{
    m_btnRect = QRect();
    m_offRect = QRect();
    m_loginRect = QRect();
    if (r.width() < 40 || r.height() < 20)
        return;

    QFont base = font();
    base.setPixelSize(12);
    QFont bold = base;
    bold.setPixelSize(13);
    bold.setWeight(QFont::DemiBold);
    QFont fine = base;
    fine.setPixelSize(11);
    const QColor text = Theme::TextColor.color();
    const QColor sub = Theme::SubText.color();

    auto drawButton = [&](const QRect& rc, const QString& label, bool hovered) {
        p.setRenderHint(QPainter::Antialiasing);
        QColor bg = Theme::controlFill();
        if (hovered)
            bg = bg.lighter(115);
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(rc, 6, 6);
        p.setPen(Theme::onFill(bg));
        p.setFont(base);
        p.drawText(rc, Qt::AlignCenter, QFontMetrics(base).elidedText(label, Qt::ElideRight, rc.width() - 8));
    };

    // Заголовок
    p.setFont(bold);
    p.setPen(text);
    const QRect headRect(r.left(), r.top(), r.width(), kHeader);
    const int titleW = QFontMetrics(bold).horizontalAdvance(title());
    p.drawText(headRect, Qt::AlignLeft | Qt::AlignTop, QFontMetrics(bold).elidedText(title(), Qt::ElideRight, r.width()));

    // Карточка согласия (или заглушка, пока нет общего согласия)
    if (cardShown()) {
        const bool noConsent = !consentNow();
        const int btnW = std::min(noConsent ? 170 : 140, r.width());
        const int textTop = r.top() + kHeader + 8, room = r.bottom() + 1 - textTop - 12 - kButtonH;
        const int textH = std::max(0, std::min(cardTextHeight(r.width()), room));
        const int top = textTop + std::max(0, (room - textH) / 2);
        m_btnRect = QRect(r.left() + (r.width() - btnW) / 2, top + textH + 12, btnW, kButtonH);
        const QRect textRect(r.left(), top, r.width(), textH);
        p.setFont(base);
        p.setPen(sub);
        p.drawText(textRect, Qt::TextWordWrap | Qt::AlignHCenter | Qt::AlignTop, cardText());
        drawButton(m_btnRect, noConsent ? TXT("Открыть настройки") : TXT("Включить"), m_hover == Hit::Enable);
        return;
    }

    // Состояние справа в заголовке
    const bool stale = m_err != Err::None && m_okAt > 0;
    if (stale && r.width() - titleW > 90) {
        const QString st = TXT("устарело (%1)").arg(QDateTime::fromSecsSinceEpoch(m_okAt).time().toString(QStringLiteral("HH:mm")));
        p.setFont(fine);
        p.setPen(sub);
        p.drawText(headRect.adjusted(0, 0, -foldReserve(), 0), Qt::AlignRight | Qt::AlignTop,
                   QFontMetrics(fine).elidedText(st, Qt::ElideLeft, r.width() - titleW - 8 - foldReserve()));
    }

    const int n = int(m_limits.size());
    const int bodyTop = r.top() + kHeader;
    const int bodyH = r.bottom() - bodyTop + 1;

    if (n == 0) {
        const QString msg = m_err != Err::None ? hintText() : TXT("Загрузка…");
        const bool btn = loginNeeded() && bodyH >= kButtonH + 8 + 16;
        const int under = btn ? 8 + kButtonH : 0;
        const int textH = std::min(bodyH - under, QFontMetrics(base).boundingRect(QRect(0, 0, r.width(), 10000), Qt::TextWordWrap, msg).height());
        const int top = bodyTop + std::max(0, (bodyH - under - textH) / 2);
        if (btn) {
            const int bw = std::min(190, r.width());
            m_loginRect = QRect(r.left() + (r.width() - bw) / 2, top + textH + 8, bw, kButtonH);
        }
        p.setFont(base);
        p.setPen(sub);
        p.drawText(QRect(r.left(), top, r.width(), textH), Qt::TextWordWrap | Qt::AlignHCenter | Qt::AlignTop, msg);
        if (btn)
            drawButton(m_loginRect, TXT("Войти в %1").arg(QLatin1String(prov(m_kind).name)), m_hover == Hit::Login);
        return;
    }

    const bool full = n * kRowFull <= bodyH || bodyH >= kRowFull * 2;
    const bool footer = full && n * kRowFull + kFooter <= bodyH;
    // Большой виджет: строки занимают всю высоту, проценты и полоса растут вместе с ними
    const int pitch = !full ? kRowCompact : std::clamp((bodyH - (footer ? kFooter + 4 : 0)) / n, kRowFull, 110);
    const qreal grow = full ? std::clamp((pitch - kRowFull) / 60.0, 0.0, 1.0) : 0;
    const int rows = std::min(n, std::max(1, bodyH / pitch));
    // Строк мало для такой высоты — стоят посередине, а не разъезжаются
    const int lift = full ? std::max(0, (bodyH - (footer ? kFooter + 4 : 0) - rows * pitch) / 2) : 0;

    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm(base);
    const QList<int> shown = shownLimits(m_limits, rows);
    for (int i = 0; i < shown.size(); ++i) {
        const Limit& l = m_limits.at(shown.at(i));
        const int y = bodyTop + lift + i * pitch;
        const QString pct = QStringLiteral("%1%").arg(qRound(l.pct));
        const int pctW = fm.horizontalAdvance(QStringLiteral("100%"));
        const QColor col = barColor(l.pct);
        if (full) {
            QFont nameF = base, pctF = base, resetF = fine;
            nameF.setPixelSize(qRound(12 + 2 * grow));
            pctF.setPixelSize(qRound(12 + 16 * grow));
            if (grow > 0.2)
                pctF.setWeight(QFont::DemiBold);
            resetF.setPixelSize(qRound(11 + grow));
            const int lineH = qRound(16 + 20 * grow), barH = qRound(6 + 2 * grow);
            const int bigW = QFontMetrics(pctF).horizontalAdvance(QStringLiteral("100%"));
            const Qt::Alignment base1 = grow > 0.2 ? Qt::AlignBottom : Qt::AlignVCenter;
            p.setFont(nameF);
            p.setPen(text);
            p.drawText(QRect(r.left(), y, r.width() - bigW - 6, lineH), Qt::AlignLeft | base1, QFontMetrics(nameF).elidedText(keyLabel(l.key), Qt::ElideRight, r.width() - bigW - 6));
            p.setFont(pctF);
            p.setPen(l.pct >= 80 ? col : text);
            p.drawText(QRect(r.right() - bigW + 1, y, bigW, lineH), Qt::AlignRight | base1, pct);
            const QRect bar(r.left(), y + lineH + 4 + qRound(4 * grow), r.width(), barH);
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::ChipBg.color());
            p.drawRoundedRect(QRectF(bar), barH / 2.0, barH / 2.0);
            QRect fill = bar;
            fill.setWidth(std::max(l.pct > 0 ? barH : 0, int(bar.width() * l.pct / 100.0)));
            p.setBrush(col);
            p.drawRoundedRect(QRectF(fill), barH / 2.0, barH / 2.0);
            const QString rt = resetText(l.resetsAt);
            if (!rt.isEmpty()) {
                p.setFont(resetF);
                p.setPen(sub);
                p.drawText(QRect(r.left(), bar.bottom() + 3 + qRound(4 * grow), r.width(), 14 + qRound(2 * grow)), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(resetF).elidedText(rt, Qt::ElideRight, r.width()));
            }
        } else {
            // Компактно: название, полоска и процент в одну строку (подробности — во всплывающей подсказке)
            const int labelW = std::min(r.width() / 2 - 8, 96);
            p.setFont(base);
            p.setPen(text);
            p.drawText(QRect(r.left(), y, labelW, 18), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(keyLabel(l.key), Qt::ElideRight, labelW));
            p.setPen(l.pct >= 80 ? col : text);
            p.drawText(QRect(r.right() - pctW + 1, y, pctW, 18), Qt::AlignRight | Qt::AlignVCenter, pct);
            const int bx = r.left() + labelW + 6;
            const QRect bar(bx, y + 6, std::max(10, r.right() - pctW - 6 - bx), 6);
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::ChipBg.color());
            p.drawRoundedRect(bar, 3, 3);
            QRect fill = bar;
            fill.setWidth(std::max(l.pct > 0 ? 6 : 0, int(bar.width() * l.pct / 100.0)));
            p.setBrush(col);
            p.drawRoundedRect(fill, 3, 3);
        }
    }

    if (footer) {
        const int y = r.bottom() - kFooter + 1;
        p.setFont(fine);
        const QString off = TXT("Отключить");
        const int offW = QFontMetrics(fine).horizontalAdvance(off);
        m_offRect = QRect(r.right() - offW + 1, y, offW, kFooter);
        const QString hint = hintText();
        int hintW = r.width() - offW - 8;
        QFont link = fine;
        if (loginNeeded()) {
            // С устаревшими данными вместо кнопки — ссылка «Войти» рядом с «Отключить»
            const QString in = TXT("Войти");
            const int inW = QFontMetrics(fine).horizontalAdvance(in);
            m_loginRect = QRect(m_offRect.left() - 12 - inW, y, inW, kFooter);
            hintW -= inW + 12;
            link.setUnderline(m_hover == Hit::Login);
            p.setFont(link);
            p.setPen(text);
            p.drawText(m_loginRect, Qt::AlignRight | Qt::AlignVCenter, in);
        }
        if (!hint.isEmpty() && hintW > 20) {
            p.setFont(fine);
            p.setPen(sub);
            p.drawText(QRect(r.left(), y, hintW, kFooter), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(fine).elidedText(hint, Qt::ElideRight, hintW));
        }
        link = fine;
        link.setUnderline(m_hover == Hit::Disable);
        p.setFont(link);
        p.setPen(m_hover == Hit::Disable ? text : sub);
        p.drawText(m_offRect, Qt::AlignRight | Qt::AlignVCenter, off);
    }
}

QList<RowInfo::Col> ClaudeLimitsWidget::rowCols(bool named) const
{
    QList<RowInfo::Col> out;
    if (cardShown())
        return out;
    for (const Limit& l : m_limits)
        if (out.size() < 2)
            out.append({QStringLiteral("%1%").arg(qRound(l.pct)), named ? QLatin1String(prov(m_kind).name) + QStringLiteral(" · ") + keyLabel(l.key) : keyLabel(l.key)});
    return out;
}

QString ClaudeLimitsWidget::foldValue(double* pct) const
{
    if (cardShown() || m_limits.isEmpty())
        return {};
    const Limit& l = m_limits.at(worstLimit(m_limits));
    if (pct)
        *pct = l.pct;
    return QStringLiteral("%1 %2 %3%").arg(QLatin1String(prov(m_kind).name), keyLabel(l.key)).arg(qRound(l.pct));
}

int ClaudeLimitsWidget::worstLimit(const QList<Limit>& limits)
{
    int worst = 0;
    for (int i = 1; i < limits.size(); ++i)
        if (limits.at(i).pct > limits.at(worst).pct)
            worst = i;
    return worst;
}

QList<int> ClaudeLimitsWidget::shownLimits(const QList<Limit>& limits, int rows)
{
    QList<int> out;
    for (int i = 0; i < std::min(int(limits.size()), rows); ++i)
        out.append(i);
    if (!out.isEmpty())
        if (const int worst = worstLimit(limits); worst >= out.size())
            out.last() = worst;
    return out;
}

QStringList ClaudeLimitsWidget::selfTest()
{
    QStringList fails;
    auto check = [&](bool ok, const char* what) { if (!ok) fails << QStringLiteral("лимиты: ") + QString::fromUtf8(what); };
    const QList<Limit> week = {{QStringLiteral("five_hour"), 20, 0}, {QStringLiteral("seven_day"), 100, 0}, {QStringLiteral("seven_day_opus"), 100, 0}};
    check(worstLimit(week) == 1, "самый израсходованный, при равенстве — первый");
    check(worstLimit({{QStringLiteral("five_hour"), 50, 0}, {QStringLiteral("seven_day"), 50, 0}}) == 0, "всё поровну — первый");
    check(shownLimits(week, 1) == QList<int>{1}, "одна строка — самый израсходованный");
    check(shownLimits(week, 2) == QList<int>{0, 1} && shownLimits(week, 5) == QList<int>{0, 1, 2}, "порядок обычный");
    const QList<Limit> last = {{QStringLiteral("five_hour"), 1, 0}, {QStringLiteral("seven_day"), 2, 0}, {QStringLiteral("seven_day_opus"), 90, 0}};
    check(shownLimits(last, 2) == QList<int>{0, 2}, "самый израсходованный не выпадает из видимых");
    check(shownLimits({}, 2).isEmpty(), "нет лимитов");
    return fails;
}
