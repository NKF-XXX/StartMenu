#include "WorkLogic.h"
#include "Flyout.h"

#include "Lang.h"
#include "PanelEvents.h"

#include <QBuffer>
#include <QColorSpace>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

#include <zlib.h>

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

// ---------- палитра ----------

namespace PaletteFile
{
QString path()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/palette.json");
}

bool sameDay(qint64 a, qint64 b)
{
    return QDateTime::fromMSecsSinceEpoch(a).date() == QDateTime::fromMSecsSinceEpoch(b).date();
}

QList<Swatch> read(const QString& file, qint64 now)
{
    QList<Swatch> out;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("items")).toArray())
    {
        const QJsonObject o = v.toObject();
        const QColor c = QColor::fromString(o.value(QStringLiteral("color")).toString());
        const qint64 at = o.value(QStringLiteral("at")).toInteger();
        if (c.isValid() && sameDay(at, now) && out.size() < Max)
            out.append({c, at});
    }
    return out;
}

bool write(const QString& file, const QList<Swatch>& list)
{
    QJsonArray items;
    for (const Swatch& s : list)
        items.append(QJsonObject{{QStringLiteral("color"), s.color.name()}, {QStringLiteral("at"), s.at}});
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    const QByteArray bytes = QJsonDocument(QJsonObject{{QStringLiteral("items"), items}}).toJson(QJsonDocument::Compact);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
}

void add(QList<Swatch>& list, const QColor& c, qint64 now)
{
    list.removeIf([now](const Swatch& s) { return !sameDay(s.at, now); }); // наступил новый день
    for (Swatch& s : list)
        if (s.color.rgb() == c.rgb())
        {
            s.at = now;
            return;
        }
    if (list.size() >= Max)
        list.erase(std::min_element(list.begin(), list.end(), [](const Swatch& a, const Swatch& b) { return a.at < b.at; }));
    list.append({c, now});
}

QString text(const QList<QColor>& colors, Format f)
{
    QStringList out;
    for (const QColor& c : colors)
        out.append(f == Format::Hex ? c.name().toUpper() : ClipEvent::unrealColor(c));
    return out.join(QLatin1Char('\n'));
}

QByteArray ase(const QList<QColor>& colors, const QString& group)
{
    QByteArray out;
    QDataStream s(&out, QIODevice::WriteOnly); // порядок байтов — старший первым, как требует формат
    s.setFloatingPointPrecision(QDataStream::SinglePrecision);
    const auto name = [](const QString& n) {
        QByteArray b;
        QDataStream d(&b, QIODevice::WriteOnly);
        d << quint16(n.size() + 1);
        for (const QChar c : n)
            d << quint16(c.unicode());
        d << quint16(0);
        return b;
    };
    const auto block = [&s](quint16 type, const QByteArray& body) {
        s << type << quint32(body.size());
        s.writeRawData(body.constData(), static_cast<int>(body.size()));
    };
    s.writeRawData("ASEF", 4);
    s << quint16(1) << quint16(0) << quint32(colors.size() + 2);
    block(0xC001, name(group));
    for (const QColor& c : colors)
    {
        QByteArray body = name(c.name().toUpper());
        QDataStream d(&body, QIODevice::WriteOnly | QIODevice::Append);
        d.setFloatingPointPrecision(QDataStream::SinglePrecision);
        d.writeRawData("RGB ", 4);
        d << float(c.redF()) << float(c.greenF()) << float(c.blueF()) << quint16(2);
        block(0x0001, body);
    }
    block(0xC002, {});
    return out;
}

QString countText(int n)
{
    const int k = Lang::pluralIndex(n);
    return (k == 0 ? TXT("%1 цвет") : k == 1 ? TXT("%1 цвета") : TXT("%1 цветов")).arg(n);
}
}

// ---------- действия с файлами ----------

namespace FileWork
{
namespace
{
QString suffix(const QString& path) { return QFileInfo(path).suffix().toLower(); }

// WebP и TIFF: своего чтения в сборке нет, просим Windows
QImage loadWindows(const QString& path)
{
    using Microsoft::WRL::ComPtr;
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    QImage out;
    {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICBitmapDecoder> d;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> c;
        UINT w = 0, h = 0;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))
            && SUCCEEDED(f->CreateDecoderFromFilename(QDir::toNativeSeparators(path).toStdWString().c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d))
            && SUCCEEDED(d->GetFrame(0, &frame)) && SUCCEEDED(f->CreateFormatConverter(&c))
            && SUCCEEDED(c->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) && SUCCEEDED(c->GetSize(&w, &h))
            && w > 0 && h > 0 && static_cast<quint64>(w) * h < 500000000)
        {
            QImage img(static_cast<int>(w), static_cast<int>(h), QImage::Format_ARGB32);
            if (!img.isNull() && SUCCEEDED(c->CopyPixels(nullptr, static_cast<UINT>(img.bytesPerLine()), static_cast<UINT>(img.sizeInBytes()), img.bits())))
                out = img;
        }
    }
    if (com)
        CoUninitialize();
    return out;
}

QImage load(const QString& path)
{
    if (QImageReader::allocationLimit() < 2048)
        QImageReader::setAllocationLimit(2048); // по умолчанию 256 МБ: плакат 10 000 × 10 000 не открылся бы
    QImageReader r(path);
    r.setAutoTransform(true);
    const QImage img = r.read();
    return img.isNull() ? loadWindows(path) : img;
}

// В JPEG нет прозрачности: кладём на белое
QImage flat(const QImage& img)
{
    if (!img.hasAlphaChannel())
        return img;
    QImage out(img.size(), QImage::Format_RGB32);
    out.fill(Qt::white);
    out.setColorSpace(img.colorSpace());
    QPainter p(&out);
    p.drawImage(QRect(QPoint(), out.size()), img); // во весь размер: у файла может быть своя плотность точек
    p.end();
    return out;
}

QByteArray encode(const QImage& img, const char* format, int quality)
{
    QByteArray out;
    QBuffer b(&out);
    b.open(QIODevice::WriteOnly);
    QImageWriter w(&b, format);
    w.setQuality(quality);
    return w.write(img) ? out : QByteArray();
}

// Рядом с исходным, а если туда нельзя — в запасную папку. Пусто — не вышло
QString save(const QByteArray& bytes, const QString& source, const QString& base, const QString& ext, const QString& spare)
{
    for (const QString& dir : {QFileInfo(source).absolutePath(), spare})
    {
        if (dir.isEmpty() || !QDir().mkpath(dir))
            continue;
        const QString path = freeName(dir, base, ext);
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit())
            return path;
    }
    return {};
}

struct ZipEntry
{
    QString file;       // пусто — папка
    QByteArray name;    // UTF-8, прямые слеши
    quint32 crc = 0, packed = 0, size = 0, offset = 0, stamp = 0;
};

// Сжимать второй раз бесполезно
bool packedAlready(const QString& path)
{
    static const QSet<QString> list{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("webp"), QStringLiteral("gif"), QStringLiteral("mp4"),
                                    QStringLiteral("mov"), QStringLiteral("mkv"), QStringLiteral("webm"), QStringLiteral("avi"), QStringLiteral("mp3"), QStringLiteral("aac"),
                                    QStringLiteral("m4a"), QStringLiteral("ogg"), QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("rar"), QStringLiteral("docx"),
                                    QStringLiteral("xlsx"), QStringLiteral("pptx")};
    return list.contains(suffix(path));
}

quint32 dosTime(const QDateTime& t)
{
    const QDate d = t.date();
    const QTime c = t.time();
    if (d.year() < 1980)
        return 0x00210000;
    return static_cast<quint32>(((d.year() - 1980) << 25) | (d.month() << 21) | (d.day() << 16) | (c.hour() << 11) | (c.minute() << 5) | (c.second() / 2));
}

// Поток deflate кусками: файл в память целиком не читаем
bool pack(QFile& in, QIODevice& out, int level, ZipEntry& e, const std::function<bool(qint64)>& tick)
{
    z_stream z = {};
    if (deflateInit2(&z, level, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return false;
    QByteArray src, dst(1 << 18, Qt::Uninitialized);
    uLong crc = crc32(0, nullptr, 0);
    quint64 size = 0, packed = 0;
    int flush = Z_NO_FLUSH;
    bool ok = true;
    while (ok && flush != Z_FINISH)
    {
        src = in.read(1 << 18);
        if (src.isEmpty() && in.error() != QFileDevice::NoError)
        {
            ok = false;
            break;
        }
        flush = src.isEmpty() ? Z_FINISH : Z_NO_FLUSH;
        crc = crc32(crc, reinterpret_cast<const Bytef*>(src.constData()), static_cast<uInt>(src.size()));
        size += static_cast<quint64>(src.size());
        z.next_in = reinterpret_cast<Bytef*>(src.data());
        z.avail_in = static_cast<uInt>(src.size());
        do
        {
            z.next_out = reinterpret_cast<Bytef*>(dst.data());
            z.avail_out = static_cast<uInt>(dst.size());
            if (deflate(&z, flush) == Z_STREAM_ERROR)
                ok = false;
            const qint64 n = dst.size() - static_cast<qint64>(z.avail_out);
            packed += static_cast<quint64>(n);
            ok = ok && out.write(dst.constData(), n) == n;
        } while (ok && z.avail_out == 0);
        ok = ok && size <= static_cast<quint64>(ZipMax) && tick(src.size()); // файл мог вырасти, пока его читали
    }
    deflateEnd(&z);
    e.crc = static_cast<quint32>(crc);
    e.size = static_cast<quint32>(size);
    e.packed = static_cast<quint32>(packed);
    return ok;
}

QList<ZipEntry> collect(const QStringList& files, qint64& total)
{
    QList<ZipEntry> out;
    QSet<QString> taken;
    for (const QString& path : files)
    {
        const QFileInfo fi(path);
        // Два файла с одним именем из разных папок
        QString top = fi.fileName();
        for (int n = 2; taken.contains(top.toLower()); ++n)
            top = fi.completeBaseName() + QStringLiteral(" (%1)").arg(n) + (fi.suffix().isEmpty() ? QString() : QLatin1Char('.') + fi.suffix());
        taken.insert(top.toLower());
        const auto put = [&](const QFileInfo& f, const QString& name) {
            ZipEntry e;
            e.file = f.isDir() ? QString() : f.filePath();
            e.name = (f.isDir() ? name + QLatin1Char('/') : name).toUtf8();
            e.stamp = dosTime(f.lastModified());
            total += f.isDir() ? 0 : f.size();
            out.append(e);
        };
        put(fi, top);
        if (!fi.isDir())
            continue;
        const QDir base(path);
        QDirIterator it(path, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext())
        {
            it.next();
            put(it.fileInfo(), top + QLatin1Char('/') + base.relativeFilePath(it.filePath()));
        }
    }
    return out;
}

bool writeZip(const QString& path, QList<ZipEntry>& list, bool& unreadable, const std::function<bool(qint64)>& tick)
{
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    QDataStream s(&out);
    s.setByteOrder(QDataStream::LittleEndian);
    constexpr quint16 Utf8 = 0x0800;
    const auto common = [&s](const ZipEntry& e) {
        s << quint16(20) << Utf8 << quint16(e.file.isEmpty() ? 0 : 8) << e.stamp << e.crc << e.packed << e.size << quint16(e.name.size()) << quint16(0);
    };
    const auto raw = [&s](const QByteArray& b) { s.writeRawData(b.constData(), static_cast<int>(b.size())); };
    for (ZipEntry& e : list)
    {
        e.offset = static_cast<quint32>(out.pos());
        s << quint32(0x04034B50);
        common(e);
        raw(e.name);
        if (e.file.isEmpty())
            continue;
        QFile in(e.file);
        if (!in.open(QIODevice::ReadOnly) || !pack(in, out, packedAlready(e.file) ? 0 : Z_DEFAULT_COMPRESSION, e, tick))
        {
            unreadable = !in.isOpen() || in.error() != QFileDevice::NoError;
            out.cancelWriting();
            return false;
        }
        const qint64 end = out.pos();
        if (end > 0xFFFFFFFFLL || !out.seek(e.offset + 14)) // размеры стали известны только теперь
        {
            out.cancelWriting();
            return false;
        }
        s << e.crc << e.packed << e.size;
        out.seek(end);
    }
    const qint64 dir = out.pos();
    for (const ZipEntry& e : std::as_const(list))
    {
        s << quint32(0x02014B50) << quint16(20);
        common(e);
        s << quint16(0) << quint16(0) << quint16(0) << quint32(e.file.isEmpty() ? 0x10 : 0x20) << e.offset;
        raw(e.name);
    }
    const qint64 size = out.pos() - dir;
    s << quint32(0x06054B50) << quint16(0) << quint16(0) << quint16(list.size()) << quint16(list.size()) << quint32(size) << quint32(dir) << quint16(0);
    if (out.pos() > 0xFFFFFFFFLL || s.status() != QDataStream::Ok)
    {
        out.cancelWriting();
        return false;
    }
    return out.commit();
}

Result zip(const QStringList& files, const QString& spare, MediaWork::Control* ctl)
{
    qint64 total = 0;
    QList<ZipEntry> list = collect(files, total);
    if (total > ZipMax || list.size() > 65000)
        return {{}, TXT("Слишком много для ZIP: больше 4 ГБ")};
    const QFileInfo first(files.first());
    const QString base = files.size() > 1 ? TXT("Архив") : first.isDir() ? first.fileName() : first.completeBaseName();
    bool unreadable = false;
    for (const QString& dir : {first.absolutePath(), spare})
    {
        if (dir.isEmpty() || !QDir().mkpath(dir))
            continue;
        const QString path = freeName(dir, base, QStringLiteral("zip"));
        qint64 done = 0;
        const auto tick = [&done, total, ctl](qint64 n) {
            done += n;
            if (ctl && total > 0)
                ctl->permille = static_cast<int>(qMin<qint64>(done * 1000 / total, 1000));
            return !ctl || !ctl->cancel;
        };
        if (writeZip(path, list, unreadable, tick))
            return {{path}, {}};
        if (ctl && ctl->cancel)
            return {{}, {}, true};
        if (unreadable)
            return {{}, TXT("Файл занят другой программой")};
    }
    return {{}, TXT("Не удалось сохранить файл")};
}
}

Kind kind(const QString& path)
{
    static const QSet<QString> sound{QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("m4a"), QStringLiteral("flac"), QStringLiteral("wma"), QStringLiteral("aac")};
    static const QSet<QString> movie{QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("mkv"), QStringLiteral("avi"), QStringLiteral("webm"), QStringLiteral("wmv"),
                                     QStringLiteral("m4v")};
    const QString s = suffix(path);
    return isImage(path) ? Kind::Image : sound.contains(s) ? Kind::Audio : movie.contains(s) ? Kind::Video : Kind::Other;
}

QStringList formats(Kind k)
{
    switch (k)
    {
    case Kind::Image: return {QStringLiteral("jpg"), QStringLiteral("png")};
    case Kind::Audio: return {QStringLiteral("wav"), QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("flac")};
    case Kind::Video: return {QStringLiteral("mp4"), QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("m4a")}; // последние три — звук из видео
    case Kind::Other: break;
    }
    return {};
}

bool lossless(const QString& format) { return format == QLatin1String("wav") || format == QLatin1String("flac"); }

QList<int> rates(const QString& format)
{
    if (lossless(format))
        return {16, 24};
    if (format == QLatin1String("mp3"))
        return {128, 192, 256, 320};
    if (format == QLatin1String("m4a"))
        return {96, 128, 160, 192}; // больше кодер Windows обещает не на всех компьютерах
    return {};
}

QString formatName(const QString& format) { return format.toUpper(); }

qint64 fitBytes(Kind k) { return k == Kind::Video ? FitVideo : FitBytes; }

bool suits(const Job& job, const QString& path, qint64 size)
{
    if (job.act == Act::Zip)
        return true;
    const Kind k = kind(path);
    if (k == Kind::Other)
        return false;
    if (job.act == Act::Shrink)
        return size > 0 && size > job.target(size);
    if (!formats(k).contains(job.format))
        return false;
    const QString s = suffix(path);
    return k == Kind::Audio || (s == QLatin1String("jpeg") ? QStringLiteral("jpg") : s) != job.format; // звук в том же виде — другой битрейт
}

Job job(Act act, const Pref& p, Kind k)
{
    Job j;
    j.act = act;
    if (act == Act::Convert)
    {
        j.format = p.format;
        j.rate = lossless(p.format) ? p.lossless : p.lossy;
        if (const QList<int> r = rates(p.format); !r.isEmpty() && !r.contains(j.rate))
            j.rate = r.last();
    }
    else if (act == Act::Shrink)
    {
        j.ratio = p.size == Pref::Half ? 0.5 : p.size == Pref::Quarter ? 0.25 : 0;
        j.frame = k == Kind::Image && p.frame;
        j.limit = p.size == Pref::Limit ? fitBytes(k) : static_cast<qint64>(p.ownMb * 1048576);
    }
    return j;
}

QString prefFile() { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/widgets/filework.json"); }

namespace
{
QString prefKey(Kind k) { return k == Kind::Image ? QStringLiteral("image") : k == Kind::Audio ? QStringLiteral("audio") : QStringLiteral("video"); }

QJsonObject prefs(const QString& file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
}

Pref readPref(const QString& file, Kind k)
{
    Pref p;
    p.format = k == Kind::Image ? QStringLiteral("jpg") : QStringLiteral("mp3");
    const QJsonObject o = prefs(file).value(prefKey(k)).toObject();
    if (const QString f = o.value(QLatin1String("format")).toString(); formats(k).contains(f))
        p.format = f;
    p.lossy = o.value(QLatin1String("lossy")).toInt(p.lossy);
    p.lossless = o.value(QLatin1String("lossless")).toInt() == 24 ? 24 : 16;
    p.size = static_cast<Pref::Size>(qBound(0, o.value(QLatin1String("size")).toInt(k == Kind::Video ? Pref::Limit : Pref::Half), 3));
    p.ownMb = qBound(0.01, o.value(QLatin1String("own")).toDouble(p.ownMb), 100000.0);
    p.frame = o.value(QLatin1String("frame")).toBool();
    return p;
}

bool writePref(const QString& file, Kind k, const Pref& p)
{
    QJsonObject all = prefs(file);
    all.insert(prefKey(k), QJsonObject{{QLatin1String("format"), p.format}, {QLatin1String("lossy"), p.lossy}, {QLatin1String("lossless"), p.lossless},
                                       {QLatin1String("size"), static_cast<int>(p.size)}, {QLatin1String("own"), p.ownMb}, {QLatin1String("frame"), p.frame}});
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(all).toJson(QJsonDocument::Compact)) > 0 && f.commit();
}

bool isImage(const QString& path)
{
    static const QSet<QString> list{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp"), QStringLiteral("webp"),
                                    QStringLiteral("tif"), QStringLiteral("tiff")};
    return list.contains(suffix(path));
}

QString freeName(const QString& dir, const QString& base, const QString& ext)
{
    QString path = QStringLiteral("%1/%2.%3").arg(dir, base, ext);
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QStringLiteral("%1/%2 (%4).%3").arg(dir, base, ext).arg(n);
    return path;
}

QByteArray fitQuality(const QImage& source, qint64 limit)
{
    if (source.isNull())
        return {};
    const QImage img = flat(source);
    // Ищем самое высокое качество, которое помещается
    QByteArray best;
    for (int lo = 10, hi = 95; lo <= hi;)
    {
        const int q = (lo + hi + 1) / 2;
        const QByteArray out = encode(img, "jpg", q);
        if (out.isEmpty())
            return {};
        if (out.size() <= limit)
        {
            best = out;
            lo = q + 1;
        }
        else
            hi = q - 1;
    }
    return best;
}

QByteArray fitFrame(const QImage& source, qint64 size, qint64 limit, const char* format)
{
    if (source.isNull())
        return {};
    const bool png = qstrcmp(format, "png") == 0;
    const QImage img = png ? source : flat(source);
    // Файл вдвое меньше — точек вдвое меньше: картинка уменьшается всегда, даже если хватило бы пересохранения
    qreal k = qMin(1.0, std::sqrt(static_cast<qreal>(limit) / qMax<qint64>(1, size)));
    QByteArray out;
    for (int i = 0; i < 16 && (out.isEmpty() || out.size() > limit); ++i)
    {
        if (!out.isEmpty())
            k *= qBound(0.3, std::sqrt(static_cast<qreal>(limit) / out.size()) * 0.98, 0.97);
        const QSize s = (QSizeF(img.size()) * k).toSize();
        if (s.width() < 16 || s.height() < 16)
            return {};
        out = encode(img.scaled(s, Qt::IgnoreAspectRatio, Qt::SmoothTransformation), format, png ? -1 : 92); // каждый раз из исходной — без лишнего мыла
        if (out.isEmpty())
            return {};
    }
    return out.size() <= limit ? out : QByteArray();
}

namespace
{
QString errorText(MediaWork::Code c)
{
    switch (c)
    {
    case MediaWork::Code::CantRead: return TXT("Windows не умеет читать этот файл");
    case MediaWork::Code::NoAudio: return TXT("В файле нет звука");
    case MediaWork::Code::NoVideo: return TXT("В файле нет видео");
    case MediaWork::Code::TooSmall: return TXT("Так сильно не сжать");
    case MediaWork::Code::CantWrite: return TXT("Не удалось сохранить файл");
    default: return {};
    }
}

// Кодер пишет файл сам: сначала под временным именем, готовый получает своё
QString media(const Job& job, const QString& path, const QString& spare, MediaWork::Control* ctl, MediaWork::Code& code)
{
    const QFileInfo fi(path);
    QString dir;
    for (const QString& d : {fi.absolutePath(), spare})
        if (!d.isEmpty() && QDir().mkpath(d) && QTemporaryFile(d + QStringLiteral("/smXXXXXX.tmp")).open())
        {
            dir = d;
            break;
        }
    code = MediaWork::Code::CantWrite;
    if (dir.isEmpty())
        return {};
    const bool movie = kind(path) == Kind::Video, shrink = job.act == Act::Shrink;
    const QString ext = !shrink ? job.format : movie ? QStringLiteral("mp4") : QStringLiteral("mp3");
    const QString temp = freeName(dir, fi.completeBaseName() + QStringLiteral(".~"), ext);
    if (ext == QLatin1String("mp4"))
        code = MediaWork::video(path, temp, shrink ? job.target(fi.size()) : 0, ctl);
    else
    {
        const int rate = shrink ? MediaWork::rateFor(MediaWork::probe(path), job.target(fi.size())) : job.rate;
        code = rate > 0 ? MediaWork::audio(path, temp, ext, rate, ctl) : MediaWork::probe(path).ok ? MediaWork::Code::TooSmall : MediaWork::Code::CantRead;
        if (code == MediaWork::Code::Ok)
            MediaWork::copyTags(path, temp);
    }
    if (code == MediaWork::Code::Ok)
    {
        const QString out = freeName(dir, fi.completeBaseName(), ext);
        if (QFile::rename(temp, out))
            return out;
        code = MediaWork::Code::CantWrite;
    }
    QFile::remove(temp);
    return {};
}
}

Result run(const Job& job, const QStringList& files, const QString& spare, MediaWork::Control* ctl)
{
    if (files.isEmpty())
        return {};
    if (job.act == Act::Zip)
        return zip(files, spare, ctl);
    Result r;
    QStringList todo;
    for (const QString& path : files)
        if (suits(job, path, QFileInfo(path).size()))
            todo.append(path);
    for (int n = 0; n < todo.size(); ++n)
    {
        const QString& path = todo[n];
        if (ctl)
        {
            ctl->span = 1000 / static_cast<int>(todo.size());
            ctl->base = n * 1000 / static_cast<int>(todo.size());
            ctl->permille = ctl->base;
            if (ctl->cancel)
                r.cancelled = true;
        }
        if (r.cancelled)
            break;
        if (!isImage(path))
        {
            MediaWork::Code code = MediaWork::Code::Ok;
            const QString made = media(job, path, spare, ctl, code);
            if (!made.isEmpty())
                r.made.append(made);
            else if (code == MediaWork::Code::Cancelled)
                r.cancelled = true;
            else
                r.error = errorText(code);
            continue;
        }
        const QImage img = load(path);
        if (img.isNull())
        {
            r.error = TXT("Не удалось прочитать картинку");
            continue;
        }
        const bool shrink = job.act == Act::Shrink;
        const qint64 limit = job.target(QFileInfo(path).size());
        // Уменьшенный PNG остаётся PNG: без потерь и с прозрачностью
        const QString ext = !shrink ? job.format : job.frame && suffix(path) == QLatin1String("png") ? QStringLiteral("png") : QStringLiteral("jpg");
        const QByteArray bytes = shrink && job.frame ? fitFrame(img, QFileInfo(path).size(), limit, ext == QLatin1String("png") ? "png" : "jpg")
                                 : shrink ? fitQuality(img, limit)
                                 : ext == QLatin1String("png") ? encode(img, "png", -1)
                                                                : encode(flat(img), "jpg", 92);
        const QString made = bytes.isEmpty() ? QString() : save(bytes, path, QFileInfo(path).completeBaseName(), ext, spare);
        if (!made.isEmpty())
            r.made.append(made);
        else
            r.error = shrink && bytes.isEmpty() ? (job.frame ? TXT("Так сильно не сжать") : TXT("Качества мало: уменьшите картинку")) : TXT("Не удалось сохранить файл");
    }
    return r;
}
}

// ---------- «Вернуться к делу» ----------

namespace WorkReturn
{
void Tracker::sample(qint64 now, qint64 lastInput, quintptr window, bool movie)
{
    const qint64 dt = m_last < 0 ? 0 : qMin<qint64>(qMax<qint64>(0, now - m_last), 5000); // после сна разрыв большой, но это не работа
    m_last = now;
    const qint64 gap = m_input < 0 ? 0 : lastInput - m_input;
    m_input = m_input < 0 ? lastInput : qMax(m_input, lastInput);
    if (gap >= BreakMs)
    {
        const bool watched = std::exchange(m_movie, false);
        m_offer = {};
        auto best = m_score.cend();
        for (auto it = m_score.cbegin(); it != m_score.cend(); ++it)
            if (best == m_score.cend() || *it > *best)
                best = it;
        if (!watched && best != m_score.cend() && *best >= WorkMs) // смотрел фильм или играл с пультом — это не перерыв
        {
            m_offer = {true, best.key(), gap};
            m_until = now + OfferMs;
            m_back = 0;
        }
        m_score.clear();
    }
    const bool idle = now - m_input > 60000;
    if (idle)
        m_movie = m_movie || movie;
    else
    {
        m_movie = false;
        if (window && dt > 0)
        {
            const double keep = std::pow(0.5, static_cast<double>(dt) / (10 * 60000.0));
            for (double& v : m_score)
                v *= keep;
            m_score[window] += static_cast<double>(dt);
        }
    }
    if (!m_offer.window)
        return;
    if (now >= m_until)
        m_offer = {};
    else if (window == m_offer.window)
    {
        m_offer.on = false;
        m_back += dt;
        if (m_back >= BackMs)
            m_offer = {};
    }
    else
        m_offer.on = true;
}

void Tracker::forget(quintptr window)
{
    m_score.remove(window);
    if (m_offer.window == window)
        m_offer = {};
}

QString docName(const QString& title)
{
    QString s = title.trimmed();
    while (s.endsWith(QLatin1Char('*')) || s.startsWith(QLatin1Char('*'))) // метка «не сохранено»
        s = (s.endsWith(QLatin1Char('*')) ? s.chopped(1) : s.mid(1)).trimmed();
    // Полный путь к файлу: After Effects и другие
    if (s.size() > 3 && (s[1] == QLatin1Char(':') || s.startsWith(QLatin1String("\\\\"))))
        if (const int cut = static_cast<int>(qMax(s.lastIndexOf(QLatin1Char('\\')), s.lastIndexOf(QLatin1Char('/')))); cut >= 0 && cut + 1 < s.size())
            s = s.mid(cut + 1);
    return s;
}

QString breakText(qint64 ms)
{
    const qint64 min = qMax<qint64>(1, ms / 60000);
    return TXT("перерыв %1").arg(min < 60 ? TXT("%1 мин").arg(min) : TXT("%1 ч %2 мин").arg(min / 60).arg(min % 60));
}
}

// ---------- проверка ----------

QStringList WorkLogic::selfTest()
{
    QStringList bad;
    const auto check = [&bad](bool ok, const char* what) {
        if (!ok)
            bad << QString::fromUtf8(what);
    };
    QTemporaryDir dir;
    {
        using namespace PaletteFile;
        const qint64 now = QDateTime(QDate(2026, 12, 23), QTime(15, 0)).toMSecsSinceEpoch(), day = 86400000;
        QList<Swatch> l;
        add(l, QColor(0x1B, 0x1F, 0x3B), now - day);
        add(l, QColor(0xE5, 0x8A, 0x4E), now);
        check(l.size() == 1, "палитра: вчерашний цвет остался");
        add(l, QColor(0x3A, 0x5B, 0xA0), now + 1);
        add(l, QColor(0xE5, 0x8A, 0x4E), now + 2);
        check(l.size() == 2 && l[0].color == QColor(0xE5, 0x8A, 0x4E) && l[0].at == now + 2, "палитра: повтор цвета");
        const QString f = dir.filePath(QStringLiteral("p/palette.json"));
        check(write(f, l) && read(f, now) == l && read(f, now + day).isEmpty(), "палитра: запись и чтение");
        check(text({l[0].color, l[1].color}, Format::Hex) == QLatin1String("#E58A4E\n#3A5BA0"), "палитра: HEX");
        check(text({QColor(255, 0, 0)}, Format::Unreal) == QLatin1String("(R=1.000000,G=0.000000,B=0.000000,A=1.000000)"), "палитра: Unreal");
        for (int i = 0; i < Max + 3; ++i)
            add(l, QColor(i, i, i), now + 10 + i);
        check(l.size() == Max && l[0].color == QColor(3, 3, 3), "палитра: вытесняются самые старые");
        const QByteArray a = ase({QColor(255, 0, 0)}, QStringLiteral("AB"));
        // заголовок 12, группа 6 + 2 + 6, цвет 6 + 2 + 16 + 4 + 12 + 2, конец 6
        check(a.startsWith(QByteArray("ASEF\0\1\0\0\0\0\0\3\xC0\1\0\0\0\x08\0\3\0A\0B\0\0", 26)) && a.size() == 12 + 14 + 42 + 6
                  && a.mid(26 + 24, 16) == QByteArray("RGB \x3F\x80\0\0\0\0\0\0\0\0\0\0", 16),
              "палитра: файл .ase");
    }
    {
        using namespace FileWork;
        QImage noise(700, 500, QImage::Format_ARGB32);
        quint32 seed = 1;
        for (int y = 0; y < noise.height(); ++y)
            for (int x = 0; x < noise.width(); ++x)
                noise.setPixel(x, y, 0xFF000000u | ((seed = seed * 1664525 + 1013904223) >> 8));
        noise.setPixel(0, 0, 0); // прозрачная точка
        const QString src = dir.filePath(QString::fromUtf8("Плакат.png")), spare = dir.filePath(QStringLiteral("spare"));
        noise.save(src, "PNG");
        const auto bytesOf = [](const QString& p) {
            QFile f(p);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray before = bytesOf(src);
        const Result j = run({Act::Convert, QStringLiteral("jpg")}, {src}, spare);
        check(j.error.isEmpty() && j.made.size() == 1 && j.made[0].endsWith(QString::fromUtf8("Плакат.jpg")) && QImage(j.made[0]).size() == noise.size(), "полка: JPG");
        const Result j2 = run({Act::Convert, QStringLiteral("jpg")}, {src}, spare);
        check(j2.made.size() == 1 && j2.made[0].endsWith(QString::fromUtf8("Плакат (2).jpg")), "полка: занятое имя");
        const Result back = run({Act::Convert, QStringLiteral("png")}, j.made, spare);
        check(back.made.size() == 1 && back.made[0].endsWith(QString::fromUtf8("Плакат (2).png")), "полка: JPG в PNG");
        constexpr qint64 limit = 60000;
        const Result fit = run({Act::Shrink, {}, 0, 0, limit, true}, {src}, spare);
        check(fit.made.size() == 1 && QFileInfo(fit.made[0]).size() <= limit && QFileInfo(fit.made[0]).size() > limit / 3 && fit.made[0].endsWith(QLatin1String(".png")) && QImage(fit.made[0]).width() < noise.width() && QImage(fit.made[0]).hasAlphaChannel(), "полка: до предела");
        check(!run({Act::Shrink, {}, 0, 0, 5000}, {src}, spare).error.isEmpty(), "файлы: одним качеством не вышло");

        check(run({Act::Shrink, {}, 0, 0, FitBytes}, {src}, spare).made.isEmpty(), "полка: маленький файл сжимать незачем");
        const Result half = run({Act::Shrink, {}, 0, 0.5}, {src}, spare);
        check(half.made.size() == 1 && QFileInfo(half.made[0]).size() <= before.size() / 2 && QImage(half.made[0]).size() == noise.size(), "файлы: картинка в 2 раза, размер прежний");
        const Result less = run({Act::Shrink, {}, 0, 0.5, 0, true}, j.made, spare);
        check(less.made.size() == 1 && QFileInfo(less.made[0]).size() <= QFileInfo(j.made[0]).size() / 2 && less.made[0].endsWith(QLatin1String(".jpg")) && QImage(less.made[0]).width() < noise.width(), "файлы: уменьшить картинку");
        // Окошко у курсора: целиком на экране, верх не зависит от раскрытых настроек
        const QRect scr(0, 0, 1920, 1032);
        for (const QPoint c : {QPoint(0, 0), QPoint(1919, 0), QPoint(900, 500), QPoint(0, 1031), QPoint(1919, 1031)})
        {
            const QSize shut(408, 180), full(408, 420);
            const QPoint p = Flyout::freePos(c, shut, 420, scr), q = Flyout::freePos(c, full, 420, scr);
            check(p == q && scr.contains(QRect(q, full).adjusted(Flyout::Shadow, Flyout::Shadow, -Flyout::Shadow, -Flyout::Shadow)), "файлы: место окошка");
        }
        check(Flyout::freePos({900, 300}, {408, 180}, 420, scr).y() == 302 - Flyout::Shadow, "файлы: окошко вниз от курсора");
        // Самый маленький WebP: одна точка
        const QString wp = dir.filePath(QStringLiteral("точка.webp"));
        QFile wf(wp);
        if (wf.open(QIODevice::WriteOnly))
            wf.write(QByteArray::fromBase64("UklGRiIAAABXRUJQVlA4IBYAAAAwAQCdASoBAAEADsD+JaQAA3AAAAAA"));
        wf.close();
        const Result webp = run({Act::Convert, QStringLiteral("png")}, {wp}, spare);
        check(webp.made.size() == 1 && QImage(webp.made[0]).size() == QSize(1, 1), "файлы: WebP в PNG");
        // Звук: секунда тона → все виды и обратно
        const QString wav = dir.filePath(QString::fromUtf8("Тон.wav"));
        {
            QFile f(wav);
            f.open(QIODevice::WriteOnly);
            QDataStream d(&f);
            d.setByteOrder(QDataStream::LittleEndian);
            constexpr quint32 Hz = 48000, Bytes = Hz * 4 * 3;
            d.writeRawData("RIFF", 4);
            d << quint32(36 + Bytes);
            d.writeRawData("WAVEfmt ", 8);
            d << quint32(16) << quint16(1) << quint16(2) << Hz << quint32(Hz * 4) << quint16(4) << quint16(16);
            d.writeRawData("data", 4);
            d << Bytes;
            for (quint32 i = 0; i < Hz * 3; ++i)
            {
                const auto v = static_cast<qint16>(12000 * std::sin(i * 0.0576));
                d << v << v;
            }
        }
        for (const char* f : {"mp3", "m4a", "flac"})
        {
            const QString name = QLatin1String(f);
            const Result a = run({Act::Convert, name, lossless(name) ? 16 : 192}, {wav}, spare);
            const MediaWork::Info i = a.made.isEmpty() ? MediaWork::Info() : MediaWork::probe(a.made[0]);
            if (a.made.size() != 1 || !i.ok || qAbs(i.ms - 3000) > 150)
                bad << QStringLiteral("файлы: звук в ") + name;
            else if (const Result b = run({Act::Convert, QStringLiteral("wav"), 24}, a.made, spare); b.made.size() != 1 || MediaWork::probe(b.made[0]).bits != 24)
                bad << QStringLiteral("файлы: обратно в WAV из ") + name;
        }
        const Result quiet = run({Act::Shrink, {}, 0, 0, 60000}, {wav}, spare);
        check(quiet.made.size() == 1 && quiet.made[0].endsWith(QLatin1String(".mp3")) && QFileInfo(quiet.made[0]).size() <= 60000, "файлы: звук до предела");
        check(!run({Act::Shrink, {}, 0, 0, 3000}, {wav}, spare).error.isEmpty() && !run({Act::Convert, QStringLiteral("mp4")}, {wav}, spare).made.size(), "файлы: невозможное");
        MediaWork::Control stop;
        stop.cancel = true;
        check(run({Act::Convert, QStringLiteral("mp3"), 192}, {wav}, spare, &stop).cancelled && run({Act::Zip}, {wav}, spare, &stop).cancelled
                  && QDir(dir.path()).entryList({QStringLiteral("*~*")}).isEmpty(), "файлы: отмена не оставляет мусора");
        MediaWork::Info film{true, 20000, true, true, 48000, 2, 16, 1920, 1080, 60};
        const MediaWork::Plan big = MediaWork::plan(film, 50000000, 20000000), tiny = MediaWork::plan(film, 50000000, 2000000);
        check(big.width == 1920 && big.videoBps > 7000000 && big.videoBps < 8000000 && tiny.height < 720 && tiny.width % 2 == 0 && !MediaWork::plan(film, 50000000, 200000).videoBps, "файлы: расчёт видео");
        check(MediaWork::rateFor(film, 500000) == 192 && MediaWork::rateFor(film, 1000) == 0, "файлы: битрейт под предел");
        const QString pf = dir.filePath(QStringLiteral("w/filework.json"));
        Pref pr = readPref(pf, Kind::Audio);
        check(pr.format == QLatin1String("mp3") && readPref(pf, Kind::Video).size == Pref::Limit, "файлы: выбор по умолчанию");
        pr = {QStringLiteral("wav"), 192, 24, Pref::Own, 3.5, true};
        check(writePref(pf, Kind::Audio, pr) && writePref(pf, Kind::Image, Pref{QStringLiteral("png")}) && readPref(pf, Kind::Audio) == pr, "файлы: выбор помнится");
        check(job(Act::Convert, pr, Kind::Audio).rate == 24 && job(Act::Shrink, pr, Kind::Audio).limit == 3670016 && !job(Act::Shrink, pr, Kind::Audio).frame && job(Act::Shrink, pr, Kind::Image).frame && job(Act::Convert, Pref{QStringLiteral("m4a")}, Kind::Audio).rate == 192, "файлы: выбор в задание");
        // ZIP: папка с кириллицей и пустой подпапкой, два файла с одним именем
        const QString folder = dir.filePath(QString::fromUtf8("Папка"));
        QDir().mkpath(folder + QString::fromUtf8("/пусто"));
        QFile t(folder + QString::fromUtf8("/текст.txt"));
        if (t.open(QIODevice::WriteOnly))
            t.write(QByteArray(300000, 'a'));
        t.close();
        QFile::copy(src, folder + QString::fromUtf8("/Плакат.png"));
        const Result z = run({Act::Zip}, {src, folder + QString::fromUtf8("/Плакат.png"), folder}, spare);
        const QByteArray zb = z.made.isEmpty() ? QByteArray() : bytesOf(z.made[0]);
        check(z.error.isEmpty() && zb.startsWith("PK\3\4") && zb.contains(QString::fromUtf8("Папка/пусто/").toUtf8()) && zb.contains(QString::fromUtf8("Плакат (2).png").toUtf8())
                  && zb.size() < 3 * before.size() + 20000 && zb.right(22).startsWith("PK\5\6") && zb[zb.size() - 12] == 6,
              "полка: ZIP");
        // Распаковать первый файл обратно
        const auto le = [&zb](int at) { return static_cast<quint32>(static_cast<uchar>(zb[at]) | (static_cast<uchar>(zb[at + 1]) << 8) | (static_cast<uchar>(zb[at + 2]) << 16) | (static_cast<uchar>(zb[at + 3]) << 24)); };
        if (zb.size() > 100)
        {
            QByteArray out(static_cast<qsizetype>(le(22)) + 1, 0);
            z_stream s = {};
            inflateInit2(&s, -MAX_WBITS);
            QByteArray in = zb.mid(30 + (le(26) & 0xFFFF), le(18));
            s.next_in = reinterpret_cast<Bytef*>(in.data());
            s.avail_in = static_cast<uInt>(in.size());
            s.next_out = reinterpret_cast<Bytef*>(out.data());
            s.avail_out = static_cast<uInt>(out.size());
            const int code = inflate(&s, Z_FINISH);
            inflateEnd(&s);
            out.chop(1);
            check(code == Z_STREAM_END && out == before && le(14) == crc32(0, reinterpret_cast<const Bytef*>(before.constData()), static_cast<uInt>(before.size())), "полка: ZIP распаковывается");
        }
        check(bytesOf(src) == before, "полка: исходный файл изменился");
        check(!run({Act::Zip}, {dir.filePath(QStringLiteral("нет.txt"))}, spare).error.isEmpty(), "полка: файла нет — нужна ошибка");
        if (qEnvironmentVariableIsSet("STARTMENU_KEEP_ZIP") && !z.made.isEmpty()) // посмотреть архив посторонней программой
            QFile::copy(z.made[0], qEnvironmentVariable("STARTMENU_KEEP_ZIP"));
    }
    {
        using namespace WorkReturn;
        constexpr qint64 min = 60000;
        Tracker t;
        qint64 now = 0;
        const auto work = [&](quintptr w, qint64 ms) { // человек за компьютером
            for (const qint64 end = now + ms; now < end; now += 2000)
                t.sample(now, now - 100, w, false);
        };
        const auto away = [&](quintptr w, qint64 ms, bool movie = false) {
            const qint64 in = now;
            for (const qint64 end = now + ms; now < end; now += 2000)
                t.sample(now, in, w, movie);
        };
        work(1, 5 * min);
        work(2, 10000); // заглянул в чат и ушёл
        away(2, 42 * min + 4000);
        check(!t.view().on, "вернуться: пока человека нет, островка нет");
        work(2, 4000);
        check(t.view().on && t.view().window == 1 && t.view().breakMs / min == 42, "вернуться: не то окно или не тот перерыв");
        work(1, 4000);
        check(!t.view().on && t.view().window == 1, "вернуться: в том окне островок не нужен");
        work(2, 4000);
        check(t.view().on, "вернуться: отвлёкся сразу — напомнить снова");
        work(1, 24000);
        work(2, 4000);
        check(!t.view().window, "вернуться: вернулся к делу — больше не напоминать");
        work(1, 5 * min);
        away(1, 8 * min);
        work(2, 4000);
        check(!t.view().window, "вернуться: 8 минут — не перерыв");
        away(2, 60 * min, true);
        work(1, 4000);
        check(!t.view().window, "вернуться: фильм — не перерыв");
        work(1, 5 * min);
        now += 3 * 60 * min; // компьютер спал
        work(2, 4000);
        check(t.view().on && t.view().window == 1 && t.view().breakMs >= 3 * 60 * min, "вернуться: после сна компьютера");
        t.forget(1);
        check(!t.view().window, "вернуться: окно закрыли");
        work(1, 5 * min);
        away(1, 20 * min);
        work(0, 11 * min);
        check(!t.view().window, "вернуться: через 10 минут островок уходит");
        check(docName(QStringLiteral("D:\\work\\intro_v07.aep *")) == QLatin1String("intro_v07.aep") && docName(QStringLiteral("Q3 / Q4")) == QLatin1String("Q3 / Q4"), "вернуться: имя файла");
    }
    return bad;
}
