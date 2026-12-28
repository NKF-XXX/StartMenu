#include "Shell.h"
#include "PlayBox.h"
#include "Commands.h"
#include "OpenWindows.h"
#include "WaitLogic.h"
#include "Scenes.h"
#include "Settings.h"
#include "Lang.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <algorithm>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#include <shellapi.h>
#include <psapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <knownfolders.h>
#include <shlguid.h>
#include <appmodel.h>
#include <tlhelp32.h>
#include <propkey.h>
#include <propsys.h>
#include <powrprof.h>
#endif

namespace
{
#ifdef _WIN32
    const wchar_t* wstr(const QString& s) { return reinterpret_cast<const wchar_t*>(s.utf16()); }

    // HBITMAP от Shell — 32-битный DIB с премультиплицированной альфой, строки часто идут снизу вверх.
    // QImage::fromHBITMAP это читает неверно (иконки вверх ногами и на чёрном фоне), поэтому копируем сами.
    QImage imageFromShellBitmap(HBITMAP hbm)
    {
        DIBSECTION ds = {};
        if (GetObjectW(hbm, sizeof(ds), &ds) != sizeof(ds) || ds.dsBm.bmBitsPixel != 32 || !ds.dsBm.bmBits)
            return QImage::fromHBITMAP(hbm);

        const int w = ds.dsBm.bmWidth;
        const int h = ds.dsBm.bmHeight;
        const bool bottomUp = ds.dsBmih.biHeight > 0;
        // Иконки приложений из Store приходят с обычной (непремультиплицированной) альфой, хотя Shell обещает обратное:
        // цвет в краевых пикселях ярче их прозрачности. Если читать их как премультиплицированные, по краю иконки
        // появляется цветная «бахрома». Проверяем пиксели и выбираем верный формат.
        bool straightAlpha = false;
        {
            const auto* base = static_cast<const uchar*>(ds.dsBm.bmBits);
            for (int y = 0; y < h && !straightAlpha; ++y)
            {
                const auto* line = reinterpret_cast<const QRgb*>(base + qsizetype(y) * ds.dsBm.bmWidthBytes);
                for (int x = 0; x < w; ++x)
                {
                    const QRgb c = line[x];
                    const int a = qAlpha(c);
                    if (qRed(c) > a || qGreen(c) > a || qBlue(c) > a)
                    {
                        straightAlpha = true;
                        break;
                    }
                }
            }
        }
        QImage img(static_cast<const uchar*>(ds.dsBm.bmBits), w, h, ds.dsBm.bmWidthBytes,
                   straightAlpha ? QImage::Format_ARGB32 : QImage::Format_ARGB32_Premultiplied);
        img = bottomUp ? img.mirrored(false, true) : img.copy(); // copy — отвязываемся от памяти HBITMAP
        if (straightAlpha)
            img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);

        // Старые иконки бывают совсем без альфы — тогда считаем картинку непрозрачной.
        bool hasAlpha = false;
        for (int y = 0; y < h && !hasAlpha; ++y)
        {
            const auto* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < w; ++x)
                if (qAlpha(line[x]) != 0) { hasAlpha = true; break; }
        }
        if (!hasAlpha)
            img = img.convertToFormat(QImage::Format_RGB32);
        return img;
    }

    QString currentUserSid()
    {
        QString out;
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return out;
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        QByteArray buf(int(size), 0);
        if (GetTokenInformation(token, TokenUser, buf.data(), size, &size))
        {
            LPWSTR sid = nullptr;
            if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid))
            {
                out = QString::fromWCharArray(sid);
                LocalFree(sid);
            }
        }
        CloseHandle(token);
        return out;
    }
#endif
}

namespace WinShell
{
bool quietRun();
bool isLocalFile(const QString& path)
{
    return !path.startsWith(QStringLiteral("shell:"), Qt::CaseInsensitive) && QFileInfo::exists(path);
}

bool launch(const Item& item, bool asAdmin, bool* notFound)
{
    if (PlayBox::active())
    {
        PlayBox::log(QStringLiteral("запуск программы: %1 (%2)").arg(item.name, item.path));
        return true;
    }
    if (Scenes::isScene(item)) // сцену открывает отдельный процесс: ждёт окна, меню не держит
    {
        Scenes::start(item);
        return true;
    }
    // Псевдо-адрес калькулятора из поиска: «запуск» = скопировать результат.
    if (item.path.startsWith(QStringLiteral("calc:")))
    {
        QGuiApplication::clipboard()->setText(item.path.mid(5));
        return true;
    }
    if (OpenWindows::is(item.path))
        return OpenWindows::activate(item.path);
    if (Commands::is(item.path))
    {
        Commands::run(item.path);
        return true;
    }
    if (item.path.startsWith(QStringLiteral("timer:"))) // «таймер 10 рендер» из поиска: timer:мс:название
    {
        TimerFile::add(item.path.section(QLatin1Char(':'), 2), item.path.section(QLatin1Char(':'), 1, 1).toLongLong());
        return true;
    }
#ifdef _WIN32
    // Слэши меняем только у путей к файлам: у «https://», «search-ms:», «ms-settings:» и «shell:» их трогать нельзя.
    const bool shellPath = item.path.startsWith(QStringLiteral("shell:"), Qt::CaseInsensitive)
                           || item.path.contains(QStringLiteral("://")) || item.path.startsWith(QStringLiteral("search-ms:"))
                           || item.path.startsWith(QStringLiteral("ms-settings:"));
    const QString path = shellPath ? item.path : QDir::toNativeSeparators(item.path);
    const QFileInfo fi(item.path);
    // Для .lnk рабочую папку берёт сам ярлык; для exe — папка exe.
    const bool isLink = path.endsWith(QStringLiteral(".lnk"), Qt::CaseInsensitive);
    const QString dir = (!shellPath && !isLink && fi.isFile()) ? QDir::toNativeSeparators(fi.absolutePath()) : QString();
    // Ссылка на сайт и в настройках выбран свой браузер — открываем ею
    const QString browser = Settings::get().linkBrowser;
    if (Config::isWebLink(item.path) && !browser.isEmpty() && QFileInfo::exists(browser))
    {
        ShellExecuteW(nullptr, nullptr, wstr(browser), wstr(QLatin1Char('"') + item.path + QLatin1Char('"')), nullptr, SW_SHOWNORMAL);
        return true;
    }
    // verb = nullptr — действие по умолчанию (для .uproject, .url и т.п. это не всегда "open").
    SHELLEXECUTEINFOW info = {sizeof(info)};
    info.fMask = notFound ? SEE_MASK_FLAG_NO_UI : 0;
    info.lpVerb = asAdmin ? L"runas" : nullptr;
    const std::wstring file = path.toStdWString(), args = item.args.toStdWString(), work = dir.toStdWString();
    info.lpFile = file.c_str();
    info.lpParameters = args.empty() ? nullptr : args.c_str();
    info.lpDirectory = work.empty() ? nullptr : work.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info))
        return true;
    const DWORD error = GetLastError();
    if (error == ERROR_CANCELLED)
        return false;
    if (!notFound)
        return true;   // окно с ошибкой Windows уже показала сама
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_BAD_NETPATH || error == ERROR_BAD_NET_NAME
        || error == ERROR_INVALID_DRIVE)
    {
        *notFound = true;
        return false;
    }
    // Другая беда (нет программы для файла, нет доступа): пусть Windows скажет или спросит сама — один раз
    info.fMask = 0;
    return ShellExecuteExW(&info) != FALSE;
#else
    Q_UNUSED(item) Q_UNUSED(asAdmin) Q_UNUSED(notFound)
    return true;
#endif
}

// Самопроверки и снимки: ничего не открывают и не пишут в журнал человека
bool quietRun()
{
    static const bool test = [] {
        const QStringList args = QCoreApplication::arguments();
        return std::any_of(args.begin(), args.end(), [](const QString& a) {
            return a.startsWith(QLatin1String("--selftest-")) || a.startsWith(QLatin1String("--render"));
        });
    }();
    return test;
}

bool testRun(const QString& target)
{
    const bool test = quietRun();
    if (test)
        fprintf(stderr, "не открываю в самопроверке: %s\n", qPrintable(target));
    return test;
}

void open(const QString& target)
{
    if (testRun(target))
        return;
#ifdef _WIN32
    ShellExecuteW(nullptr, nullptr, wstr(target), nullptr, nullptr, SW_SHOWNORMAL);
#else
    Q_UNUSED(target)
#endif
}

void showInFolder(const QString& path)
{
    // Папка приложения из Microsoft Store (WindowsApps) — открываем её саму: «выбрать» её в родительской нельзя, туда нет доступа
    if (path.contains(QStringLiteral("WindowsApps"), Qt::CaseInsensitive) && QFileInfo(path).isDir())
    {
        QProcess::startDetached(QStringLiteral("explorer.exe"), {QDir::toNativeSeparators(path)});
        return;
    }
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
}

// Источник звука Windows называет по-разному: «Spotify.exe» (имя программы), «Chrome» или «MSEdge» (пункты списка «Все приложения»),
// «Семейство!Приложение» (Store). Возвращаем то, из чего loadIcon достанет значок.
QString mediaSourcePath(const QString& appId)
{
    if (appId.isEmpty())
        return {};
#ifdef _WIN32
    if (appId.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
    {
        // Программа с таким именем уже запущена (раз играет) — берём её файл
        QString found;
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE)
        {
            PROCESSENTRY32W pe = {sizeof(pe)};
            for (BOOL ok = Process32FirstW(snap, &pe); ok && found.isEmpty(); ok = Process32NextW(snap, &pe))
                if (QString::fromWCharArray(pe.szExeFile).compare(appId, Qt::CaseInsensitive) == 0)
                {
                    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID))
                    {
                        wchar_t path[MAX_PATH * 2] = {};
                        DWORD len = DWORD(std::size(path));
                        if (QueryFullProcessImageNameW(h, 0, path, &len))
                            found = QString::fromWCharArray(path, int(len));
                        CloseHandle(h);
                    }
                }
            CloseHandle(snap);
        }
        return found;
    }
    return QStringLiteral("shell:AppsFolder\\") + appId;
#else
    return {};
#endif
}

// Где лежит то, что запускает плитка: у ярлыка — его цель (exe), у программы из списка «Все приложения» — её файл,
// у приложения из Store — папка пакета. Пусто, если у этого пункта нет файла (сайт, калькулятор, страница «Параметров»).
QString fileLocation(const Item& item)
{
    const QString p = item.path;
    if (p.isEmpty() || p.startsWith(QStringLiteral("calc:")) || p.startsWith(QStringLiteral("timer:")) || Commands::is(p) || OpenWindows::is(p) || Config::isWebLink(p))
        return {};
    if (!p.startsWith(QStringLiteral("shell:"), Qt::CaseInsensitive))
    {
        if (!QFileInfo::exists(p))
            return {};
        if (p.endsWith(QStringLiteral(".lnk"), Qt::CaseInsensitive))
        {
            const QString target = locationOf(item);
            if (QFileInfo::exists(target))
                return target;
        }
        return p;
    }
#ifdef _WIN32
    static const QString apps = QStringLiteral("shell:AppsFolder\\");
    if (!p.startsWith(apps, Qt::CaseInsensitive))
        return {};
    const QString id = p.mid(apps.size());
    if (id.contains(QLatin1Char('!')))
    {
        // Приложение из Store: «Семейство_издатель!Приложение» → папка установленного пакета
        const QString family = id.section(QLatin1Char('!'), 0, 0);
        UINT32 count = 0, bufLen = 0;
        GetPackagesByPackageFamily(reinterpret_cast<PCWSTR>(family.utf16()), &count, nullptr, &bufLen, nullptr);
        if (!count || !bufLen)
            return {};
        std::vector<PWSTR> names(count);
        std::vector<WCHAR> buf(bufLen);
        if (GetPackagesByPackageFamily(reinterpret_cast<PCWSTR>(family.utf16()), &count, names.data(), &bufLen, buf.data()) != ERROR_SUCCESS || !count)
            return {};
        UINT32 pathLen = 0;
        GetPackagePathByFullName(names[0], &pathLen, nullptr);
        if (!pathLen)
            return {};
        std::vector<WCHAR> path(pathLen);
        if (GetPackagePathByFullName(names[0], &pathLen, path.data()) != ERROR_SUCCESS)
            return {};
        return QString::fromWCharArray(path.data());
    }
    // Обычная программа в списке: «{GUID папки}\путь\программа.exe» — locationOf раскрывает это в настоящий путь
    const QString real = locationOf(item);
    if (QFileInfo::exists(real))
        return real;
    // Программа с идентификатором вместо пути (например, «ai.storyteller.artcraft-launcher»): цель знает сама Windows
    QString target;
    IShellItem2* si = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<PCWSTR>(p.utf16()), nullptr, IID_PPV_ARGS(&si))))
    {
        LPWSTR path = nullptr;
        if (SUCCEEDED(si->GetString(PKEY_Link_TargetParsingPath, &path)) && path)
            target = QString::fromWCharArray(path);
        CoTaskMemFree(path);
        si->Release();
    }
    return !target.isEmpty() && QFileInfo::exists(target) ? QDir::toNativeSeparators(target) : QString();
#else
    return {};
#endif
}

void openRunDialog()
{
    // CLSID штатного окна «Выполнить» (то же, что Win+R).
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("shell:::{2559a1f3-21d7-11d4-bdaf-00c04f60b9f0}")});
}

bool framedIcon(const QImage& img)
{
    const int n = img.width();
    if (n < 64 || img.height() != n)
        return false;
    // Доля закрашенного по квадратному кольцу на расстоянии d от края
    const auto ring = [&img, n](int d) {
        int ink = 0;
        for (int i = d; i < n - d; ++i)
            ink += (qAlpha(img.pixel(i, d)) > 12) + (qAlpha(img.pixel(i, n - 1 - d)) > 12) + (qAlpha(img.pixel(d, i)) > 12) + (qAlpha(img.pixel(n - 1 - d, i)) > 12);
        return ink / (4.0 * (n - 2 * d));
    };
    int line = 0;
    while (line < n / 16 && ring(line) < 0.85)
        ++line;
    if (line == n / 16)
        return false;
    for (int d = line + std::max(3, n / 40); d < n / 4; ++d) // между рамкой и мелким значком пусто
        if (ring(d) > 0.02)
            return false;
    return true;
}

QPixmap loadIcon(const QString& path, int px)
{
#ifdef _WIN32
    const bool shellPath = path.startsWith(QStringLiteral("shell:"), Qt::CaseInsensitive);
    const QString native = shellPath ? path : QDir::toNativeSeparators(path);
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(wstr(native), nullptr, IID_PPV_ARGS(&factory))))
        return {};
    QPixmap pm;
    HBITMAP hbm = nullptr;
    if (SUCCEEDED(factory->GetImage(SIZE{px, px}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hbm)) && hbm)
    {
        QImage img = imageFromShellBitmap(hbm);
        DeleteObject(hbm);
        if (framedIcon(img)) // берём сам мелкий значок, без рамки
        {
            HBITMAP little = nullptr;
            if (SUCCEEDED(factory->GetImage(SIZE{48, 48}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &little)) && little)
            {
                if (const QImage plain = imageFromShellBitmap(little); !plain.isNull())
                    img = plain;
                DeleteObject(little);
            }
        }
        if (!img.isNull())
        {
            if (img.width() != px || img.height() != px)
                img = img.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            pm = QPixmap::fromImage(std::move(img));
        }
    }
    factory->Release();
    return pm;
#else
    Q_UNUSED(path) Q_UNUSED(px)
    return {};
#endif
}

QList<Item> allApps(QSet<QString>* service)
{
    if (PlayBox::active())
        return PlayBox::apps();
    QList<Item> out;
#ifdef _WIN32
    // shell:AppsFolder — тот же список, что во «Всех приложениях» Windows, вместе с приложениями из Store.
    IShellItem* folder = nullptr;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))))
        return out;
    IEnumShellItems* items = nullptr;
    if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items))))
    {
        IShellItem* it = nullptr;
        while (items->Next(1, &it, nullptr) == S_OK)
        {
            LPWSTR name = nullptr;
            LPWSTR id = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &name))
                && SUCCEEDED(it->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id)))
            {
                const QString n = QString::fromWCharArray(name), app = QString::fromWCharArray(id);
                const QString path = QStringLiteral("shell:AppsFolder\\") + app;
                if (service && isServiceEntry(n, app))
                    service->insert(path);
                if (service || !isUninstaller(n))
                    out.append({n, path, {}});
            }
            CoTaskMemFree(name);
            CoTaskMemFree(id);
            it->Release();
        }
        items->Release();
    }
    folder->Release();
    std::sort(out.begin(), out.end(), [](const Item& a, const Item& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
#endif
    return out;
}

QList<QPair<QString, QString>> installedBrowsers()
{
    // Браузеры регистрируются в Clients\StartMenuInternet (для всех пользователей и для текущего)
    QList<QPair<QString, QString>> out;
    for (const char* root : {"HKEY_LOCAL_MACHINE\\SOFTWARE\\Clients\\StartMenuInternet",
                             "HKEY_CURRENT_USER\\SOFTWARE\\Clients\\StartMenuInternet"})
    {
        QSettings reg(QString::fromLatin1(root), QSettings::NativeFormat);
        for (const QString& key : reg.childGroups())
        {
            const QString name = reg.value(key + QStringLiteral("/Default")).toString();
            QString cmd = reg.value(key + QStringLiteral("/shell/open/command/Default")).toString().trimmed();
            // «"C:\...\chrome.exe" --flag» → путь к exe
            QString exe = cmd.startsWith(QLatin1Char('"')) ? cmd.section(QLatin1Char('"'), 1, 1) : cmd.section(QLatin1Char(' '), 0, 0);
            if (name.isEmpty() || exe.isEmpty() || !QFileInfo::exists(exe))
                continue;
            exe = QDir::toNativeSeparators(exe);
            bool dup = false;
            for (const auto& b : out)
                dup = dup || b.second.compare(exe, Qt::CaseInsensitive) == 0;
            if (!dup)
                out.append({name, exe});
        }
    }
    return out;
}

QString defaultBrowserExe()
{
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, L"http", L"open", buf, &size)))
        return QString::fromWCharArray(buf);
#endif
    return {};
}

QString userPicturePath()
{
#ifdef _WIN32
    const QString sid = currentUserSid();
    if (sid.isEmpty())
        return {};
    QSettings reg(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\") + sid,
                  QSettings::NativeFormat);
    for (const char* key : {"Image96", "Image192", "Image64", "Image448"})
    {
        const QString p = reg.value(QLatin1String(key)).toString();
        if (!p.isEmpty() && QFileInfo::exists(p))
            return p;
    }
#endif
    return {};
}

void setAcrylic(QWidget* window, bool enabled, const QColor& tint, bool clear)
{
#ifdef _WIN32
    // SetWindowCompositionAttribute — недокументированная, но стабильная функция user32,
    // ей пользуются почти все «стеклянные» программы. Ищем её динамически, чтобы не зависеть от SDK.
    struct AccentPolicy { int state; int flags; DWORD gradient; int animation; };
    struct CompositionData { int attribute; void* data; SIZE_T size; };
    using Fn = BOOL(WINAPI*)(HWND, CompositionData*);
    static const auto fn = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute")));
    if (!fn)
        return;
    // Цвет подложки в формате AABBGGRR. Совсем прозрачная (0) ломает эффект — минимум 1.
    const DWORD abgr = (DWORD(qMax(1, tint.alpha())) << 24) | (DWORD(tint.blue()) << 16)
                       | (DWORD(tint.green()) << 8) | DWORD(tint.red());
    // Вместо своего размытия (живые обои) — то же стекло, что под панелью: без зерна и оттенка Windows
    const bool plain = clear || Settings::get().shownEffect() != Settings::get().effect;
    AccentPolicy accent{!enabled ? 0 /*DISABLED*/ : plain ? 3 /*BLURBEHIND*/ : 4 /*ACRYLICBLURBEHIND*/, plain ? 0 : 2 /*с ним режим 3 заливает фон чёрным*/, abgr, 0};
    CompositionData data{19 /*WCA_ACCENT_POLICY*/, &accent, sizeof(accent)};
    fn(reinterpret_cast<HWND>(window->winId()), &data);
#else
    Q_UNUSED(window) Q_UNUSED(enabled) Q_UNUSED(tint)
#endif
}

QColor screenMean(const QRect& px)
{
    QColor out;
#ifdef _WIN32
    constexpr int W = 32, H = 16;
    const HDC from = GetDC(nullptr), to = CreateCompatibleDC(from);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    const HBITMAP bmp = CreateDIBSection(from, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits)
    {
        const HGDIOBJ old = SelectObject(to, bmp);
        SetStretchBltMode(to, HALFTONE);
        SetBrushOrgEx(to, 0, 0, nullptr);
        if (StretchBlt(to, 0, 0, W, H, from, px.x(), px.y(), px.width(), px.height(), SRCCOPY))
        {
            GdiFlush();
            int r = 0, g = 0, b = 0;
            const auto* v = static_cast<const DWORD*>(bits);
            for (int i = 0; i < W * H; ++i)
            {
                b += v[i] & 0xFF;
                g += v[i] >> 8 & 0xFF;
                r += v[i] >> 16 & 0xFF;
            }
            out = QColor(r / (W * H), g / (W * H), b / (W * H));
        }
        SelectObject(to, old);
    }
    if (bmp)
        DeleteObject(bmp);
    DeleteDC(to);
    ReleaseDC(nullptr, from);
#else
    Q_UNUSED(px)
#endif
    return out;
}

unsigned liveMessage()
{
    static const UINT msg = RegisterWindowMessageW(L"StartMenu.LiveBackground");
    return msg;
}

void markLive(QWidget* window, const wchar_t* prop)
{
    SetPropW(reinterpret_cast<HWND>(window->winId()), prop, reinterpret_cast<HANDLE>(1));
}

int postLive(const wchar_t* prop, unsigned value)
{
    struct Job { const wchar_t* prop; unsigned value; int sent; } job{prop, value, 0};
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        auto* j = reinterpret_cast<Job*>(p);
        if (IsWindowVisible(h) && GetPropW(h, j->prop) && PostMessageW(h, liveMessage(), j->value, 0))
            ++j->sent;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&job));
    return job.sent;
}

bool wallpaperMoves()
{
#ifdef _WIN32
    // Живые обои ставят своё окно внутрь рабочего стола: в Progman или в WorkerW (верхний или вложенный)
    struct Look { DWORD shell = 0; bool found = false; } look;
    const HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman)
        return false;
    GetWindowThreadProcessId(progman, &look.shell);
    const auto child = [](HWND h, LPARAM lp) -> BOOL {
        auto& l = *reinterpret_cast<Look*>(lp);
        DWORD pid = 0;
        RECT r = {};
        GetWindowThreadProcessId(h, &pid);
        if (pid && pid != l.shell && pid != GetCurrentProcessId() && IsWindowVisible(h) && GetWindowRect(h, &r) && r.right - r.left >= 600 && r.bottom - r.top >= 400)
            l.found = true;
        return !l.found;
    };
    EnumChildWindows(progman, child, reinterpret_cast<LPARAM>(&look));
    for (HWND w = nullptr; !look.found && (w = FindWindowExW(nullptr, w, L"WorkerW", nullptr)) != nullptr;)
        if (IsWindowVisible(w))
            EnumChildWindows(w, child, reinterpret_cast<LPARAM>(&look));
    return look.found;
#else
    return false;
#endif
}

void setRoundCorners(QWidget* window, bool round)
{
#ifdef _WIN32
    // Windows 11: системное скругление углов окна (DWMWA_WINDOW_CORNER_PREFERENCE = 33).
    const int pref = round ? 2 /*DWMWCP_ROUND*/ : 1 /*DWMWCP_DONOTROUND*/;
    using Fn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static const auto fn = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")));
    if (fn)
        fn(reinterpret_cast<HWND>(window->winId()), 33, &pref, sizeof(pref));
#else
    Q_UNUSED(window) Q_UNUSED(round)
#endif
}

void setCornerRadius(QWidget* window, int px)
{
#ifdef _WIN32
    const int pref = px == 0 ? 1 /*DONOTROUND*/ : px <= 6 ? 3 /*ROUNDSMALL*/ : 2 /*ROUND*/;
    using Fn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static const auto fn = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")));
    if (fn)
        fn(reinterpret_cast<HWND>(window->winId()), 33, &pref, sizeof(pref));
#else
    Q_UNUSED(window) Q_UNUSED(px)
#endif
}

void setDarkTitleBar(QWidget* window)
{
#ifdef _WIN32
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 — тёмный заголовок окна, как у системных приложений.
    const BOOL dark = TRUE;
    using Fn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static const auto fn = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")));
    if (fn)
        fn(reinterpret_cast<HWND>(window->winId()), 20, &dark, sizeof(dark));
#else
    Q_UNUSED(window)
#endif
}

// По началу названия, а не по куску слова: «Удаленный рабочий стол» — настоящая программа
bool isUninstaller(const QString& name)
{
    static const QRegularExpression re(QStringLiteral("uninstall|^(удалить|удаление|деинсталл\\w*|видалити|видалення|d[ée]sinstaller|desinstalar|disinstalla|deinstallier\\w*|odinstaluj)\\b|^卸载|アンインストール"),
                                       QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return re.match(name).hasMatch();
}

// Не программы, а то, что установщики кладут рядом с ними: в списке выбора они внизу, за строкой «Служебные»
bool isServiceEntry(const QString& name, const QString& id)
{
    if (isUninstaller(name))
        return true;
    static const QRegularExpression doc(QStringLiteral("\\.(chm|hlp|html?|txt|pdf|rtf|md|url)$|^https?:|\\\\unins\\d*\\.exe$|\\\\uninst[^\\\\]*\\.exe$"),
                                        QRegularExpression::CaseInsensitiveOption);
    if (doc.match(id).hasMatch())
        return true;
    // «Командная строка» и «Command Prompt» сами по себе — программы Windows; служебные — «… для VS», «Node.js …»
    static const QRegularExpression words(
        QStringLiteral("(?<!get )\\bhelp\\b|\\breadme\\b|read me|\\bmanuals?\\b|documentation|module docs|release notes|web ?site|\\bfaqs?\\b|what'?s ?new|"
                       "\\bsample\\b.*\\bapps\\b|\\btools for\\b.*\\bapps\\b|\\S command prompt|command prompt \\S|verifier|debuggable|install additional tools|"
                       "справк|руководств|документац|веб-сайт|командная строка \\S|новости в последней|что нового"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return words.match(name).hasMatch();
}

QString programKey(const Item& item)
{
    static const QString apps = QStringLiteral("shell:AppsFolder\\");
    const QString p = item.path;
    const auto key = [](const QString& target, const QString& args) {
        return QDir::toNativeSeparators(target).toLower() + QLatin1Char('|') + args.trimmed().toLower();
    };
    if (p.startsWith(apps, Qt::CaseInsensitive))
    {
        const QString id = p.mid(apps.size());
        if (id.contains(QLatin1Char('!')))
            return key(p, item.args); // приложение Store: своё имя и есть программа
        if (id.startsWith(QLatin1Char('{')))
            return key(locationOf(item), item.args);
        QString target, args = item.args;
#ifdef _WIN32
        IShellItem2* si = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<PCWSTR>(p.utf16()), nullptr, IID_PPV_ARGS(&si))))
        {
            LPWSTR text = nullptr;
            if (SUCCEEDED(si->GetString(PKEY_Link_TargetParsingPath, &text)) && text)
                target = QString::fromWCharArray(text);
            CoTaskMemFree(text);
            text = nullptr;
            // Без ключей все веб-приложения браузера выглядели бы одной программой
            if (SUCCEEDED(si->GetString(PKEY_Link_Arguments, &text)) && text && args.isEmpty())
                args = QString::fromWCharArray(text);
            CoTaskMemFree(text);
            si->Release();
        }
#endif
        return key(target.isEmpty() ? p : target, args);
    }
    if (p.endsWith(QStringLiteral(".lnk"), Qt::CaseInsensitive))
    {
        QString args = item.args;
#ifdef _WIN32
        IShellLinkW* link = nullptr;
        if (args.isEmpty() && SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
        {
            IPersistFile* file = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))))
            {
                wchar_t text[1024] = {};
                if (SUCCEEDED(file->Load(reinterpret_cast<LPCOLESTR>(QDir::toNativeSeparators(p).utf16()), STGM_READ))
                    && SUCCEEDED(link->GetArguments(text, 1024)))
                    args = QString::fromWCharArray(text);
                file->Release();
            }
            link->Release();
        }
#endif
        return key(locationOf(item), args);
    }
    return key(p, item.args);
}

// Где на самом деле лежит то, что запускает плитка. Для строки состояния при наведении.
QString locationOf(const Item& item)
{
    static QHash<QString, QString> cache; // ярлыки разбираем один раз
    const QString p = item.path;
    if (p.isEmpty())
        return {};
    if (const auto it = cache.constFind(p); it != cache.constEnd())
        return *it;

    QString out = QDir::toNativeSeparators(p);
    static const QString apps = QStringLiteral("shell:AppsFolder\\");
    if (p.startsWith(apps, Qt::CaseInsensitive))
    {
        QString id = p.mid(apps.size());
        if (id.contains(QLatin1Char('!')))
            out = TXT("Программа из Microsoft Store · ") + id.section(QLatin1Char('_'), 0, 0);
        else if (id.startsWith(QLatin1Char('{')) && id.contains(QLatin1Char('}')))
        {
            // «{GUID известной папки}\Adobe\…» → «C:\Program Files\Adobe\…»
            GUID g{};
            const QString guid = id.left(id.indexOf(QLatin1Char('}')) + 1);
            PWSTR base = nullptr;
            if (SUCCEEDED(CLSIDFromString(reinterpret_cast<LPCOLESTR>(guid.utf16()), &g)) &&
                SUCCEEDED(SHGetKnownFolderPath(g, 0, nullptr, &base)))
                out = QString::fromWCharArray(base) + QDir::toNativeSeparators(id.mid(guid.size()));
            CoTaskMemFree(base);
        }
        else
            out = id;
    }
    else if (p.endsWith(QStringLiteral(".lnk"), Qt::CaseInsensitive))
    {
        // Ярлык — показываем, куда он ведёт.
        IShellLinkW* link = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
        {
            IPersistFile* file = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))))
            {
                if (SUCCEEDED(file->Load(reinterpret_cast<LPCOLESTR>(QDir::toNativeSeparators(p).utf16()), STGM_READ)))
                {
                    wchar_t target[MAX_PATH] = {};
                    if (SUCCEEDED(link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH)) && target[0])
                    {
                        wchar_t expanded[MAX_PATH] = {};
                        ExpandEnvironmentStringsW(target, expanded, MAX_PATH);
                        out = QString::fromWCharArray(expanded[0] ? expanded : target);
                    }
                }
                file->Release();
            }
            link->Release();
        }
    }
    cache.insert(p, out);
    return out;
}

// Рабочий стол и сама панель задач тоже «на весь экран», но это не игра: под ними панель прятать нельзя
static bool isShellSurface(HWND w)
{
    wchar_t cls[64] = {};
    GetClassNameW(w, cls, 64);
    for (const wchar_t* c : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        if (wcscmp(cls, c) == 0)
            return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId(); // наше же окно (меню, плеер)
}

// Окно нашей панели задач (отдельный процесс --taskbar), пересекающее этот монитор
static HWND ourTaskbarWnd(const RECT& screen)
{
    struct Ctx { RECT screen; HWND found; } ctx{screen, nullptr};
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        wchar_t title[40] = {};
        GetWindowTextW(w, title, 40);
        if (wcscmp(title, L"StartMenu Taskbar") != 0 && wcscmp(title, L"StartMenu Taskbar 2") != 0) // вторая — панель другого монитора
            return TRUE;
        auto* c = reinterpret_cast<Ctx*>(lp);
        RECT r, x;
        if (GetWindowRect(w, &r) && IntersectRect(&x, &r, &c->screen))
        {
            c->found = w;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

bool coversScreen(const QRect& win, const QRect& screen) { return win.contains(screen); }

static QRect toQRect(const RECT& r) { return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top); }

bool raiseTaskbar(const QRect& onScreen)
{
    // Над игрой на весь экран Windows прячет панель задач, а родной «Пуск» её показывает.
    // Поднять панель «поверх всех» мало — Проводник сразу возвращает её назад. Работает другое:
    // на миг сделать активной саму панель (как будто по ней кликнули) — Проводник её показывает,
    // а потом фокус забирает меню. Делаем это, только если активное окно занимает весь этот монитор.
    HWND fg = GetForegroundWindow();
    if (!fg || isShellSurface(fg))
        return false;
    RECT fr;
    if (!GetWindowRect(fg, &fr))
        return false;
    const RECT screen{onScreen.left(), onScreen.top(), onScreen.right() + 1, onScreen.bottom() + 1};
    if (!coversScreen(toQRect(fr), onScreen))
        return false;
    // Панель задач этого монитора: основная или дополнительная
    struct Ctx { RECT screen; HWND found; } ctx{screen, nullptr};
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        wchar_t cls[64] = {};
        GetClassNameW(w, cls, 64);
        if (wcscmp(cls, L"Shell_TrayWnd") != 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0)
            return TRUE;
        auto* c = reinterpret_cast<Ctx*>(lp);
        RECT r, x;
        if (GetWindowRect(w, &r) && IntersectRect(&x, &r, &c->screen))
        {
            c->found = w;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    if (!ctx.found || ctx.found == fg)
        return false;
    const DWORD fgThread = GetWindowThreadProcessId(fg, nullptr);
    const DWORD me = GetCurrentThreadId();
    const bool attach = fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE);
    SetForegroundWindow(ctx.found);
    if (attach)
        AttachThreadInput(me, fgThread, FALSE);
    return true;
}

void keepTaskbarAbove(const QRect& onScreen)
{
    // Меню уже активно — ставим панель задач этого монитора поверх игры (без фокуса)
    const RECT screen{onScreen.left(), onScreen.top(), onScreen.right() + 1, onScreen.bottom() + 1};
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        wchar_t cls[64] = {};
        GetClassNameW(w, cls, 64);
        if (wcscmp(cls, L"Shell_TrayWnd") != 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0)
            return TRUE;
        RECT r, x;
        if (GetWindowRect(w, &r) && IntersectRect(&x, &r, reinterpret_cast<const RECT*>(lp)))
        {
            ShowWindow(w, SW_SHOWNA);
            SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&screen));
    // Наша панель (родная при этом спрятана) — тоже поверх игры, пока открыто меню
    if (HWND ours = ourTaskbarWnd(screen))
        SetWindowPos(ours, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void dismissForeground()
{
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_ESCAPE;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

bool lowerTaskbar(const QRect& onScreen)
{
    // Пока меню было открыто, панель задач стояла «поверх всех». Сама она обратно не уходит, и над игрой
    // в окне на весь экран оставалась кнопка «Пуск», перехватывая клики. Если снова активна такая игра —
    // ставим панель этого монитора сразу под неё (так же её прячет сам Проводник).
    HWND fg = GetForegroundWindow();
    RECT fr;
    if (!fg || isShellSurface(fg) || !GetWindowRect(fg, &fr))
        return false; // рабочий стол «на весь экран», но панель под него прятать нельзя — она бы пропала
    const RECT screen{onScreen.left(), onScreen.top(), onScreen.right() + 1, onScreen.bottom() + 1};
    if (!coversScreen(toQRect(fr), onScreen))
        return false; // впереди обычное окно — панель задач остаётся как есть
    struct Ctx { RECT screen; HWND fg; } ctx{screen, fg};
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        wchar_t cls[64] = {};
        GetClassNameW(w, cls, 64);
        if (wcscmp(cls, L"Shell_TrayWnd") != 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0)
            return TRUE;
        auto* c = reinterpret_cast<Ctx*>(lp);
        RECT r, x;
        if (GetWindowRect(w, &r) && IntersectRect(&x, &r, &c->screen))
            SetWindowPos(w, c->fg, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    if (HWND ours = ourTaskbarWnd(screen))
        SetWindowPos(ours, fg, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return true;
}

void startSelf(const QString& arg)
{
    startSelf(QStringList{arg});
}

void startSelf(const QStringList& args)
{
    if (PlayBox::active())
        return PlayBox::self(args);
    // Свой CreateProcess вместо QProcess: флаг STARTF_FORCEOFFFEEDBACK убирает «крутящийся» курсор,
    // который Windows иначе показывает, пока у нового процесса не появится окно (у меню «наготове» его нет).
    const std::wstring exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    std::wstring cmd = L"\"" + exe + L"\"";
    for (const QString& a : args)
        cmd += L" \"" + a.toStdWString() + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

void log(const QString& line)
{
    if (quietRun())
    {
        fprintf(stderr, "журнал: %s\n", qPrintable(line));
        return;
    }
    const QString file = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/menu.log");
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    if (f.size() > 64 * 1024 && f.open(QIODevice::ReadWrite))
    {
        // Журнал разросся — оставляем последнюю половину.
        QByteArray tail = f.readAll().right(32 * 1024);
        tail = tail.mid(tail.indexOf('\n') + 1); // с начала строки — чтобы не разрезать букву
        f.resize(0);
        f.write(tail);
        f.close();
    }
    if (f.open(QIODevice::Append | QIODevice::Text))
        f.write((QDateTime::currentDateTime().toString(QStringLiteral("dd.MM HH:mm:ss.zzz ")) + line + QLatin1Char('\n')).toUtf8());
}

QString describeWindow(quintptr hwnd)
{
#ifdef _WIN32
    HWND h = reinterpret_cast<HWND>(hwnd);
    if (!h)
        return QStringLiteral("(нет окна)");
    wchar_t cls[128] = {};
    GetClassNameW(h, cls, 128);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    QString exe = QStringLiteral("?");
    if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
    {
        wchar_t buf[MAX_PATH] = {};
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(proc, 0, buf, &size))
            exe = QFileInfo(QString::fromWCharArray(buf, int(size))).fileName();
        CloseHandle(proc);
    }
    return exe + QStringLiteral(" · ") + QString::fromWCharArray(cls);
#else
    Q_UNUSED(hwnd)
    return {};
#endif
}

bool isPassiveWindow(quintptr hwnd)
{
#ifdef _WIN32
    HWND h = reinterpret_cast<HWND>(hwnd);
    if (!h)
        return true; // фокус «ни у кого» — это не переключение пользователем
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    // Окна «без активации», служебные и прозрачные для мыши оверлеи (запись экрана, счётчики FPS и т.п.).
    return (ex & WS_EX_NOACTIVATE) || ((ex & WS_EX_TOOLWINDOW) && !IsWindowEnabled(h))
           || ((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED));
#else
    Q_UNUSED(hwnd)
    return false;
#endif
}

bool mouseButtonDown()
{
#ifdef _WIN32
    return (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
#else
    return false;
#endif
}

void markDropOpen()
{
#ifdef _WIN32
    static const HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, L"Local\\StartMenu.App.DropOpen"); // живёт, пока жива панель
    if (ev)
        SetEvent(ev);
#endif
}

bool takeDropOpen()
{
    bool on = false;
#ifdef _WIN32
    if (const HANDLE ev = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, L"Local\\StartMenu.App.DropOpen"))
    {
        on = WaitForSingleObject(ev, 0) == WAIT_OBJECT_0;
        ResetEvent(ev);
        CloseHandle(ev);
    }
#endif
    return on;
}

bool switchKeysDown()
{
#ifdef _WIN32
    return (GetAsyncKeyState(VK_MENU) | GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000;
#else
    return false;
#endif
}

static QString& perfLine()
{
    static QString s;
    return s;
}

void perfMark(const char* stage)
{
#ifdef _WIN32
    static const bool on = !qEnvironmentVariableIsEmpty("STARTMENU_PERF");
    if (!on)
        return;
    FILETIME created, exited, kernel, user, now;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimeAsFileTime(&now);
    auto ticks = [](const FILETIME& f) { return (quint64(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    perfLine() += QStringLiteral("%1=%2 ").arg(QLatin1String(stage)).arg((ticks(now) - ticks(created)) / 10000);
#else
    Q_UNUSED(stage)
#endif
}

void perfFlush(const QString& extra)
{
    const QString log = qEnvironmentVariable("STARTMENU_PERF");
    if (log.isEmpty() || perfLine().isEmpty())
        return;
    QFile f(log);
    if (f.open(QIODevice::Append | QIODevice::Text))
        f.write((perfLine() + extra + QLatin1Char('\n')).toUtf8());
    perfLine().clear();
}

bool lockWorkingSet(int headroomMb)
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc = {};
    pmc.cb = sizeof(pmc);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return false;
    const SIZE_T minWs = pmc.WorkingSetSize + SIZE_T(headroomMb) * 1024 * 1024;
    const SIZE_T maxWs = minWs + SIZE_T(512) * 1024 * 1024;
    return SetProcessWorkingSetSizeEx(GetCurrentProcess(), minWs, maxWs,
                                      QUOTA_LIMITS_HARDWS_MIN_ENABLE | QUOTA_LIMITS_HARDWS_MAX_DISABLE) != FALSE;
#else
    Q_UNUSED(headroomMb)
    return false;
#endif
}

void forceForeground(QWidget* window)
{
#ifdef _WIN32
    // Windows не даёт фоновому процессу просто так забрать фокус.
    // Временно подключаемся к очереди ввода текущего активного окна — тогда можно.
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    HWND fg = GetForegroundWindow();
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD me = GetCurrentThreadId();
    const bool attach = fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE);
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    SetFocus(hwnd);
    if (attach)
        AttachThreadInput(me, fgThread, FALSE);
#else
    Q_UNUSED(window)
#endif
}

quintptr foregroundWindow()
{
#ifdef _WIN32
    return reinterpret_cast<quintptr>(GetForegroundWindow());
#else
    return 0;
#endif
}

#ifdef _WIN32
static bool isOurProcess(DWORD pid)
{
    if (pid == GetCurrentProcessId())
        return true;
    bool ours = false;
    if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
    {
        wchar_t buf[MAX_PATH] = {};
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(proc, 0, buf, &size))
            ours = QString::fromWCharArray(buf, int(size))
                       .compare(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()), Qt::CaseInsensitive) == 0;
        CloseHandle(proc);
    }
    return ours;
}
#endif

void watchClicks(quintptr hwnd, bool on)
{
#ifdef _WIN32
    RAWINPUTDEVICE dev{0x01, 0x02, DWORD(on ? RIDEV_INPUTSINK : RIDEV_REMOVE), on ? reinterpret_cast<HWND>(hwnd) : nullptr};
    RegisterRawInputDevices(&dev, 1, sizeof(dev));
#else
    Q_UNUSED(hwnd) Q_UNUSED(on)
#endif
}

bool isClickElsewhere(void* message)
{
#ifdef _WIN32
    const MSG* m = static_cast<MSG*>(message);
    if (m->message != WM_INPUT)
        return false;
    RAWINPUT ri;
    UINT size = sizeof(ri);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(m->lParam), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) == UINT(-1) || ri.header.dwType != RIM_TYPEMOUSE
        || !(ri.data.mouse.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_DOWN)))
        return false;
    POINT pt;
    DWORD pid = 0;
    if (!GetCursorPos(&pt))
        return false;
    if (const HWND w = WindowFromPoint(pt))
        GetWindowThreadProcessId(w, &pid);
    return pid != 0 && !isOurProcess(pid);
#else
    Q_UNUSED(message)
    return false;
#endif
}

bool foregroundIsOurs()
{
#ifdef _WIN32
    HWND fg = GetForegroundWindow();
    if (!fg)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    // Окно другого нашего процесса (настройки) — тоже «своё»: предпросмотр не должен от него закрываться.
    return isOurProcess(pid);
#else
    return true;
#endif
}
}

namespace WinShell
{
// Спящий режим и гибернация требуют права SE_SHUTDOWN_NAME — у обычного пользователя оно есть, но выключено.
static void enableShutdownPrivilege()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return;
    TOKEN_PRIVILEGES tp{};
    if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid))
    {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
    }
    CloseHandle(token);
}

bool hibernateAvailable()
{
    return IsPwrHibernateAllowed() != FALSE;
}

// Проверка без настоящего обновления: пункт виден, а нажатие только пишет в журнал
static bool fakeUpdate()
{
    return qEnvironmentVariableIsSet("STARTMENU_FAKE_UPDATE");
}

bool updateRestartPending()
{
    if (fakeUpdate())
        return true;
    // По этому числу родное меню питания Windows само решает, показывать ли «Обновить и…»: 0 — обновлений нет
    DWORD options = 0, size = sizeof(options);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\WindowsUpdate\\Orchestrator", L"ShutdownFlyoutOptions",
                     RRF_RT_REG_DWORD, nullptr, &options, &size) == ERROR_SUCCESS && options != 0)
        return true;
    // Раздел существует, только пока обновление ждёт перезагрузки
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired",
                      0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

// Обычная «shutdown /r» ставить обновление не обещает, для этого у Windows отдельный флаг
static void updateAndRestart()
{
    if (PlayBox::active())
        return;
    if (fakeUpdate())
    {
        log(QStringLiteral("обновить и перезагрузить: проверка, ничего не делаю"));
        return;
    }
    enableShutdownPrivilege();
    const DWORD err = InitiateShutdownW(nullptr, nullptr, 0, SHUTDOWN_RESTART | SHUTDOWN_INSTALL_UPDATES,
                                        SHTDN_REASON_MAJOR_OPERATINGSYSTEM | SHTDN_REASON_MINOR_UPGRADE | SHTDN_REASON_FLAG_PLANNED);
    log(QStringLiteral("обновить и перезагрузить: код %1").arg(err));
    if (err != ERROR_SUCCESS) // Windows отказала — показываем её Центр обновления, там своя кнопка
        open(QStringLiteral("ms-settings:windowsupdate"));
}

void power(Power action)
{
    if (PlayBox::active())
        return PlayBox::log(QStringLiteral("питание: действие %1").arg(int(action)));
    switch (action)
    {
    case Power::Lock:
        LockWorkStation();
        break;
    case Power::SignOut:
        ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED);
        break;
    case Power::Sleep:
    case Power::Hibernate:
        enableShutdownPrivilege();
        SetSuspendState(action == Power::Hibernate ? TRUE : FALSE, FALSE, FALSE);
        break;
    case Power::Restart:
        QProcess::startDetached(QStringLiteral("shutdown"), {QStringLiteral("/r"), QStringLiteral("/t"), QStringLiteral("0")});
        break;
    case Power::Shutdown:
        QProcess::startDetached(QStringLiteral("shutdown"), {QStringLiteral("/s"), QStringLiteral("/t"), QStringLiteral("0")});
        break;
    case Power::UpdateRestart:
        updateAndRestart();
        break;
    }
}
}
