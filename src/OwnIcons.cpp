#include "OwnIcons.h"
#include "IconFilm.h"

#include "Config.h"
#include "IconCache.h"
#include "Lang.h"
#include "Settings.h"
#include "Shell.h"

#include <QCryptographicHash>
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <propkey.h>
#include <propsys.h>

namespace
{
    struct Entry
    {
        QStringList ids;
        QString file;   // имя внутри папки icons
    };

    QString s_test;
    QList<Entry> s_list;
    QHash<QString, QString> s_found;       // плитка → картинка
    QHash<QString, QStringList> s_ids;     // плитка → приметы: ярлык разбираем один раз
    QDateTime s_stamp;
    bool s_loaded = false;
    QElapsedTimer s_checked;

    QString baseDir() { return s_test.isEmpty() ? QFileInfo(Settings::filePath()).path() : s_test; }
    QString listFile() { return baseDir() + QStringLiteral("/own-icons.json"); }
    QString iconsDir() { return baseDir() + QStringLiteral("/icons"); }

    void load()
    {
        s_loaded = true;
        s_checked.start();
        s_list.clear();
        s_found.clear();
        IconFilm::forget();
        s_stamp = QFileInfo(listFile()).lastModified();
        QFile f(listFile());
        if (!f.open(QIODevice::ReadOnly))
            return;
        const QJsonArray all = QJsonDocument::fromJson(f.readAll()).array();
        for (const QJsonValue& v : all)
        {
            Entry e;
            e.file = QFileInfo(v[QLatin1String("file")].toString()).fileName();   // только имя: за пределы папки не ходим
            for (const QJsonValue& id : v[QLatin1String("ids")].toArray())
                e.ids << id.toString();
            if (!e.ids.isEmpty() && !e.file.isEmpty() && QFileInfo::exists(iconsDir() + QLatin1Char('/') + e.file))
                s_list.append(e);
        }
    }

    // Значок могли сменить в другом процессе (меню ↔ панель): дату файла смотрим не чаще четырёх раз в секунду
    void refresh()
    {
        if (s_loaded && s_checked.elapsed() < 250)
            return;
        if (!s_loaded || QFileInfo(listFile()).lastModified() != s_stamp)
            load();
        s_checked.start();
    }

    bool save()
    {
        QJsonArray all;
        for (const Entry& e : std::as_const(s_list))
            all.append(QJsonObject{{QStringLiteral("ids"), QJsonArray::fromStringList(e.ids)}, {QStringLiteral("file"), e.file}});
        QSaveFile f(listFile());
        if (!f.open(QIODevice::WriteOnly))
            return false;
        f.write(QJsonDocument(all).toJson());
        const bool ok = f.commit();
        load();
        return ok;
    }

    QString norm(const QString& path) { return QDir::cleanPath(QDir::fromNativeSeparators(path)).toLower(); }

    bool frameHost(const QString& exe) { return exe.endsWith(QLatin1String("/applicationframehost.exe")); }

    // Веб-приложение браузера: exe у него общий с браузером, отличает только AUMID
    bool webApp(const QString& aumid) { return aumid.contains(QLatin1String("_crx_"), Qt::CaseInsensitive); }

    void add(QStringList& ids, const QString& id)
    {
        if (!ids.contains(id))
            ids << id;
    }

    void addExe(QStringList& ids, const QString& exe)
    {
        const QString e = norm(exe);
        if (!e.endsWith(QLatin1String(".exe")) || !QDir::isAbsolutePath(e) || frameHost(e))
            return;
        add(ids, QStringLiteral("exe:") + e);
        const QFileInfo fi(e);
        add(ids, QStringLiteral("near:") + fi.path() + QLatin1Char('|') + fi.completeBaseName());
    }

    QString linkAumid(const QString& lnk)
    {
        QString out;
        IPropertyStore* store = nullptr;
        if (SUCCEEDED(SHGetPropertyStoreFromParsingName(reinterpret_cast<PCWSTR>(QDir::toNativeSeparators(lnk).utf16()), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&store))))
        {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
                out = QString::fromWCharArray(v.pwszVal);
            PropVariantClear(&v);
            store->Release();
        }
        return out;
    }

    // Запускалка и программа: Steam.exe и bin\…\steamwebhelper.exe, Update.exe Discord и app-1.0\Discord.exe
    bool nearBy(const QString& id, const QString& exe)
    {
        const QString dir = id.mid(5).section(QLatin1Char('|'), 0, 0), stem = id.section(QLatin1Char('|'), 1);
        if (stem.size() < 4 || dir.count(QLatin1Char('/')) < 2 || !exe.startsWith(dir + QLatin1Char('/')) || exe.contains(QLatin1String("/steamapps/")))
            return false;
        const QString other = QFileInfo(exe).completeBaseName();
        return other.size() >= 4 && (other.startsWith(stem) || stem.startsWith(other));
    }

    QString own(const QString& file) { return iconsDir() + QLatin1Char('/') + file; }

    void drop(const QString& file)
    {
        QFile::remove(own(file));
        QFile::remove(IconFilm::fileOf(own(file)));
    }
}

int OwnIcons::rank(const QStringList& a, const QStringList& b)
{
    int best = 0;
    for (const QString& x : a)
    {
        if (b.contains(x) && !x.startsWith(QLatin1String("near:")))
            best = qMax(best, x.startsWith(QLatin1String("exe:")) ? 2 : 3);
        for (const QString& y : b)
            if ((x.startsWith(QLatin1String("near:")) && y.startsWith(QLatin1String("exe:")) && nearBy(x, y.mid(4)))
                || (y.startsWith(QLatin1String("near:")) && x.startsWith(QLatin1String("exe:")) && nearBy(y, x.mid(4))))
                best = qMax(best, 1);
    }
    return best;
}

QStringList OwnIcons::idsOf(const Item& item)
{
    QStringList ids;
    if (item.path.isEmpty())
        return ids;
    static const QString apps = QStringLiteral("shell:AppsFolder\\");
    QString p = item.path;
    p.replace(QLatin1Char('/'), QLatin1Char('\\'));
    add(ids, QStringLiteral("path:") + p.toLower() + QLatin1Char('|') + item.args.trimmed().toLower());
    if (Config::isWebLink(item.path))
        return {QStringLiteral("path:") + item.path + QLatin1Char('|')};
    QString aumid;
    if (p.startsWith(apps, Qt::CaseInsensitive))
        aumid = p.mid(apps.size());
    else if (p.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive))
        aumid = linkAumid(p);
    if (!aumid.isEmpty())
        add(ids, QStringLiteral("id:") + aumid.toLower());
    if (webApp(aumid) || aumid.contains(QLatin1Char('!')))
        return ids;
    const bool exe = p.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive);
    if (!exe && aumid.isEmpty() && !p.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive))
        return ids;
    const QString key = WinShell::programKey(item);
    const QString target = key.section(QLatin1Char('|'), 0, 0), args = key.section(QLatin1Char('|'), 1).trimmed();
    // Установщик Squirrel: ярлык ведёт на Update.exe, а программа названа в ключах
    static const QRegularExpression start(QStringLiteral("--processstart[ =]+\"?([^\" ]+)\\.exe"));
    if (const auto m = start.match(args); m.hasMatch())
        add(ids, QStringLiteral("near:") + QFileInfo(norm(target)).path() + QLatin1Char('|') + m.captured(1));
    else if (args.isEmpty())   // с ключами это уже не «та же программа»: веб-приложение, документ, профиль
        addExe(ids, target);
    return ids;
}

QStringList OwnIcons::idsOfApp(const QString& exe, const QString& aumid, const QString& pinPath)
{
    QStringList ids;
    if (!aumid.isEmpty())
        add(ids, QStringLiteral("id:") + aumid.toLower());
    if (!webApp(aumid))
        addExe(ids, exe);
    if (!pinPath.isEmpty())
        for (const QString& id : idsOf(Item{{}, pinPath, {}, {}}))
            add(ids, id);
    return ids;
}

QString OwnIcons::fileFor(const QStringList& ids)
{
    refresh();
    const Entry* best = nullptr;
    int top = 0;
    for (const Entry& e : std::as_const(s_list))
        if (const int r = rank(e.ids, ids); r > top)
        {
            top = r;
            best = &e;
        }
    return best ? own(best->file) : QString();
}

QString OwnIcons::fileFor(const Item& item)
{
    refresh();
    if (s_list.isEmpty())   // своих нет — ничего не разбираем
        return {};
    const QString key = item.path + QLatin1Char('|') + item.args;
    if (const auto it = s_found.constFind(key); it != s_found.cend())
        return *it;
    if (!s_ids.contains(key))
        s_ids.insert(key, idsOf(item));
    const QString f = fileFor(s_ids.value(key));
    s_found.insert(key, f);
    return f;
}

bool OwnIcons::isOwn(const QString& path) { return path.startsWith(iconsDir() + QLatin1Char('/')); }

QImage OwnIcons::normalized(const QImage& img)
{
    return normalized(QList<QImage>{img}, 256).value(0);
}

QList<QImage> OwnIcons::normalized(const QList<QImage>& source, int maxCell)
{
    QList<QImage> frames;
    QImage sum;   // всё, что закрашено хотя бы в одном кадре: по нему считаем общую рамку
    for (const QImage& src : source)
    {
        if (src.isNull())
            return {};
        QImage img = src.convertToFormat(QImage::Format_ARGB32);
        img.setDevicePixelRatio(1);
        if (!frames.isEmpty() && img.size() != frames.first().size())
            img = img.scaled(frames.first().size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        else if (qMax(img.width(), img.height()) > 1024)
            img = img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
        if (sum.isNull())
            sum = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        else
            QPainter(&sum).drawImage(0, 0, img);
        frames << img;
    }
    if (frames.isEmpty())
        return {};
    sum = sum.convertToFormat(QImage::Format_ARGB32);
    qint64 clear = 0;
    for (int y = 0; y < sum.height(); ++y)
    {
        const auto* line = reinterpret_cast<const QRgb*>(sum.constScanLine(y));
        for (int x = 0; x < sum.width(); ++x)
            clear += qAlpha(line[x]) < 128;
    }
    const bool photo = clear * 100 < qint64(sum.width()) * sum.height();   // фона нет — обычная картинка
    qreal density = 1;
    QRect cut;
    if (photo)
    {
        const int side = qMin(sum.width(), sum.height());
        cut = QRect((sum.width() - side) / 2, (sum.height() - side) / 2, side, side);
    }
    else
        cut = IconCache::inkBounds(sum, 16, &density);
    if (cut.isEmpty())
        return {};
    const int cell = std::clamp(qMax(cut.width(), cut.height()) * 10 / 9, 64, maxCell);
    const QRectF to = IconCache::fitRect(cut.size(), density, cell);
    const QSize want(qMax(1, qRound(to.width())), qMax(1, qRound(to.height())));
    const QPoint at((cell - want.width()) / 2, (cell - want.height()) / 2);
    QList<QImage> out;
    for (const QImage& frame : std::as_const(frames))
    {
        QImage img = frame.copy(cut).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        while (img.width() >= want.width() * 2 && img.height() >= want.height() * 2)
            img = img.scaled(img.width() / 2, img.height() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        img = img.scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QImage one(cell, cell, QImage::Format_ARGB32_Premultiplied);
        one.fill(Qt::transparent);
        QPainter p(&one);
        p.setRenderHint(QPainter::Antialiasing);
        if (photo)   // острые углы фотографии среди значков выглядят чужими
        {
            QBrush b(img);
            b.setTransform(QTransform::fromTranslate(at.x(), at.y()));
            p.setPen(Qt::NoPen);
            p.setBrush(b);
            p.drawRoundedRect(QRectF(at, want), want.width() * 0.22, want.width() * 0.22);
        }
        else
            p.drawImage(at, img);
        p.end();
        out << one;
    }
    return out;
}

// Гифка: кадры не чаще двадцати в секунду, не длиннее десяти секунд; длинную прореживаем, чтобы она осталась целой
static OwnIcons::Picture readFilm(const QString& path)
{
    QList<QImage> all;
    QList<int> ms;
    int total = 0;
    QImageReader r(path, "gif");
    while (total < IconFilm::MaxMs && all.size() < 1000)
    {
        QImage img = r.read();
        if (img.isNull())
            break;
        int d = r.nextImageDelay();
        d = d <= 10 ? 100 : d;   // «без задержки» браузеры тоже показывают по 0,1 с
        if (qMax(img.width(), img.height()) > 256)
            img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        all << img;
        ms << d;
        total += d;
    }
    if (all.size() < 2)
        return OwnIcons::normalized(all.value(0));
    const int step = qMax(IconFilm::StepMs, (total + IconFilm::MaxFrames - 1) / IconFilm::MaxFrames);
    QList<QImage> kept;
    QList<int> times;
    for (int i = 0; i < all.size(); ++i)
        if (kept.isEmpty() || times.last() >= step)
        {
            kept << all[i];
            times << ms[i];
        }
        else
            times.last() += ms[i];
    const QList<QImage> ready = OwnIcons::normalized(kept, IconFilm::Cell);
    return {ready.value(0), IconFilm::pack(ready, times)};
}

OwnIcons::Picture OwnIcons::read(const QString& path)
{
    if (path.endsWith(QLatin1String(".ico"), Qt::CaseInsensitive))
        // В ICO несколько размеров, Windows отдаёт самый крупный
        if (HICON h = static_cast<HICON>(LoadImageW(nullptr, reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), IMAGE_ICON, 256, 256, LR_LOADFROMFILE)))
        {
            const QImage img = QImage::fromHICON(h);
            DestroyIcon(h);
            return normalized(img);
        }
    QImageReader r(path);
    r.setAutoTransform(true);
    r.setDecideFormatFromContent(true);
    if (r.canRead() && r.format() == "gif")   // по содержимому: гифки часто сохраняют под чужим именем
        return readFilm(path);
    if (const QSize s = r.size(); s.isValid() && qMax(s.width(), s.height()) > 2048)
        r.setScaledSize(s.scaled(2048, 2048, Qt::KeepAspectRatio));
    return normalized(r.read());
}

bool OwnIcons::set(const QStringList& ids, const Picture& icon)
{
    if (ids.isEmpty() || icon.isNull())
        return false;
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    if (!icon.still.save(&buf, "PNG"))
        return false;
    QByteArray reel;
    if (!icon.film.isNull())
    {
        QBuffer out(&reel);
        out.open(QIODevice::WriteOnly);
        if (!icon.film.save(&out, "PNG"))
            return false;
    }
    const QString name = QString::fromLatin1(QCryptographicHash::hash(png + reel, QCryptographicHash::Sha1).toHex().left(16)) + QStringLiteral(".png");
    const FileLock lock;
    if (!QDir().mkpath(iconsDir()))
        return false;
    QSaveFile f(own(name));
    if (!f.open(QIODevice::WriteOnly) || f.write(png) != png.size() || !f.commit())
        return false;
    if (!reel.isEmpty())
        if (QSaveFile film(IconFilm::fileOf(own(name))); !film.open(QIODevice::WriteOnly) || film.write(reel) != reel.size() || !film.commit())
            return false;
    load();
    const QList<Entry> was = s_list;
    s_list.removeIf([&ids](const Entry& e) { return rank(e.ids, ids) > 0; });
    s_list.append({ids, name});
    const bool ok = save();
    for (const Entry& e : was)   // прежняя картинка больше никому не нужна
        if (ok && std::none_of(s_list.cbegin(), s_list.cend(), [&e](const Entry& n) { return n.file == e.file; }))
            drop(e.file);
    return ok;
}

bool OwnIcons::clear(const QStringList& ids)
{
    const FileLock lock;
    load();
    const QList<Entry> was = s_list;
    if (!s_list.removeIf([&ids](const Entry& e) { return rank(e.ids, ids) > 0; }))
        return false;
    const bool ok = save();
    for (const Entry& e : was)
        if (ok && std::none_of(s_list.cbegin(), s_list.cend(), [&e](const Entry& n) { return n.file == e.file; }))
            drop(e.file);
    return ok;
}

QString OwnIcons::filter()
{
    QString f = TXT("Изображения (*.png *.jpg *.jpeg *.ico *.gif *.webp *.bmp)");
    if (!QImageReader::supportedImageFormats().contains("webp"))
        f.remove(QStringLiteral(" *.webp"));
    return f;
}

QString OwnIcons::pick(QWidget* parent)
{
    static QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString f = QFileDialog::getOpenFileName(parent, TXT("Новый значок"), dir, filter());
    if (!f.isEmpty())
        dir = QFileInfo(f).path();
    return f;
}

void OwnIcons::setTestDir(const QString& dir)
{
    s_test = dir;
    s_loaded = false;
    s_found.clear();
    IconFilm::forget();
}

void runOwnIconsSelfTest(const std::function<void(bool, const char*)>& check)
{
    QTemporaryDir tmp;
    OwnIcons::setTestDir(tmp.path());
    const auto ids = [](const char* exe, const char* aumid = "") { return OwnIcons::idsOfApp(QString::fromUtf8(exe), QString::fromUtf8(aumid), {}); };
    const QStringList steam = OwnIcons::idsOf(Item{{}, QStringLiteral("C:/Games/Steam/steam.exe"), {}, {}});
    check(OwnIcons::rank(steam, ids("C:\\Games\\Steam\\steam.exe")) == 2, "свой значок: плитка и окно одной программы");
    check(OwnIcons::rank(steam, ids("C:\\Games\\Steam\\bin\\cef\\steamwebhelper.exe")) == 1, "свой значок: окно запускалки рядом");
    check(OwnIcons::rank(steam, ids("C:\\Games\\Steam\\steamapps\\common\\SteamWorld\\steamworld.exe")) == 0, "свой значок: игра из Steam — не Steam");
    check(OwnIcons::rank({QStringLiteral("near:c:/users/a/discord|discord")}, ids("C:\\Users\\a\\Discord\\app-1.0\\Discord.exe")) == 1, "свой значок: Discord через Update.exe");
    check(OwnIcons::rank(ids("C:\\P\\Chrome\\chrome.exe", "Chrome"), ids("C:\\P\\Chrome\\chrome.exe", "Chrome._crx_abc")) == 0, "свой значок: веб-приложение — не браузер");
    check(OwnIcons::rank(OwnIcons::idsOf(Item{{}, QStringLiteral("shell:AppsFolder\\Demo.App_x!App"), {}, {}}), ids("", "Demo.App_x!App")) == 3, "свой значок: приложение Store");

    QImage photo(200, 100, QImage::Format_RGB32);
    photo.fill(QColor(200, 30, 90));
    const QImage sq = OwnIcons::normalized(photo);
    check(sq.width() == sq.height() && qAlpha(sq.pixel(sq.width() / 2, sq.height() / 2)) == 255 && qAlpha(sq.pixel(sq.width() / 16, sq.height() / 16)) == 0,
          "свой значок: фото — квадрат со скруглёнными углами");
    QImage blank(64, 64, QImage::Format_ARGB32);
    blank.fill(Qt::transparent);
    check(OwnIcons::normalized(blank).isNull() && OwnIcons::read(tmp.filePath(QStringLiteral("no.png"))).isNull(), "свой значок: пустая картинка и нет файла — отказ");

    const Item tile{QStringLiteral("S"), QStringLiteral("C:/Games/Steam/steam.exe"), {}, {}};
    check(OwnIcons::fileFor(tile).isEmpty(), "свой значок: сначала обычный");
    check(OwnIcons::set(ids("C:\\Games\\Steam\\bin\\cef\\steamwebhelper.exe"), sq), "свой значок: сохранён с панели");
    const QString first = OwnIcons::fileFor(tile);
    check(OwnIcons::isOwn(first) && QFileInfo::exists(first), "свой значок: плитка взяла значок, заданный на панели");
    IconCache cache;
    const QImage drawn = cache.get(tile, 40, 1.0).toImage();
    check(drawn.width() == 40 && QColor(drawn.pixel(20, 20)).red() > 150, "свой значок: рисуется картинка, а не значок Windows");
    photo.fill(QColor(20, 160, 60));
    check(OwnIcons::set(steam, OwnIcons::normalized(photo)) && !QFileInfo::exists(first) && OwnIcons::fileFor(tile) != first, "свой значок: новый заменил старый, старый файл убран");
    check(QColor(cache.get(tile, 40, 1.0).toImage().pixel(20, 20)).green() > 120, "свой значок: замена видна сразу");
    check(OwnIcons::clear(steam) && OwnIcons::fileFor(tile).isEmpty() && QDir(tmp.filePath(QStringLiteral("icons"))).isEmpty(), "свой значок: вернули обычный");

    // Живой значок: файл гифки собираем сами — Qt их не пишет. 2×2, три кадра разного цвета
    {
        QByteArray gif("GIF89a\x02\x00\x02\x00\x91\x00\x00\xff\x00\x00\x00\xff\x00\x00\x00\xff\x00\x00\x00", 25);
        const char* pixels[3] = {"\x84\x51", "\x8c\x53", "\x94\x55"};
        for (const char* px : pixels)
        {
            gif += QByteArray("\x21\xf9\x04\x00\x0a\x00\x00\x00\x2c\x00\x00\x00\x00\x02\x00\x02\x00\x00\x02\x02", 20);
            gif += QByteArray(px, 2) + QByteArray("\x00", 1);
        }
        gif += ';';
        QFile f(tmp.filePath(QStringLiteral("live.gif")));
        if (f.open(QIODevice::WriteOnly))
            f.write(gif);
        f.close();
        const OwnIcons::Picture live = OwnIcons::read(f.fileName());
        const QList<int> ms = IconFilm::delaysOf(live.film);
        check(!live.isNull() && ms == QList<int>({100, 100, 100}), "живой значок: гифка разобрана на кадры");
        check(OwnIcons::set(steam, live), "живой значок: сохранён");
        const QString still = OwnIcons::fileFor(tile);
        const IconFilm::Film* film = IconFilm::film(still, 40);
        check(film && film->frames.size() == 3 && film->frames[0].width() == 40 && film->at(0) == 0 && film->at(150) == 1 && film->at(299) == 2 && film->at(300) == 0 && film->left(150) == 50,
              "живой значок: кадр по времени, по кругу");
        const auto mid = [&](int i) { return QColor(film->frames[i].toImage().pixel(20, 20)); };
        check(film && mid(0) != mid(1) && mid(1) != mid(2), "живой значок: кадры разные");
        check(OwnIcons::clear(steam) && QDir(tmp.filePath(QStringLiteral("icons"))).isEmpty(), "живой значок: вернули обычный — кадры тоже убраны");
        QImage a(100, 100, QImage::Format_ARGB32), b2 = a;
        a.fill(Qt::transparent);
        b2.fill(Qt::transparent);
        QPainter(&a).fillRect(0, 40, 20, 20, Qt::red);
        QPainter(&b2).fillRect(80, 40, 20, 20, Qt::red);
        const QList<QImage> two = OwnIcons::normalized({a, b2}, IconFilm::Cell);
        const int w = two.value(0).width();
        check(two.size() == 2 && qAlpha(two[0].pixel(w - w / 8, w / 2)) == 0 && qAlpha(two[1].pixel(w - w / 8, w / 2)) > 200, "живой значок: у всех кадров одна рамка");
    }
    OwnIcons::setTestDir({});
}
