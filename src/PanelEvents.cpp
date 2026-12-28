#include "PanelEvents.h"

#include "Lang.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>

namespace ClipEvent
{
    bool isShotTool(const QString& exe)
    {
        if (exe.isEmpty())
            return true; // PrintScreen: владельца у буфера нет
        const QString name = QFileInfo(exe).completeBaseName().toLower();
        for (const char* s : {"snippingtool", "screenclippinghost", "screensketch", "sharex", "greenshot", "lightshot", "flameshot", "snagit32",
                              "snagiteditor", "picpick", "monosnap", "explorer", "csrss"})
            if (name == QLatin1String(s))
                return true;
        return false;
    }

    Kind classify(const Formats& f, const QString& ownerExe)
    {
        if (f.excluded || !f.any)
            return Kind::None;
        if (f.files)
            return Kind::Files;
        if (f.image && !f.text && !f.html && isShotTool(ownerExe))
            return Kind::Shot;
        if (f.text)
            return Kind::Text;
        if (f.image)
            return Kind::Image;
        return Kind::Other;
    }

    bool allowed(bool present, bool opened, quint32 value)
    {
        return !present || (opened && value != 0); // не смогли прочитать метку — считаем, что нельзя
    }

    QColor colorOf(const QByteArray& utf16)
    {
        if (utf16.size() > ColorBytes)
            return {};
        QString s;
        for (qsizetype i = 0; i + 1 < utf16.size(); i += 2)
        {
            const char16_t c = static_cast<char16_t>(static_cast<uchar>(utf16[i]) | (static_cast<uchar>(utf16[i + 1]) << 8));
            if (!c)
                break;
            s += QChar(c);
        }
        s = s.trimmed();
        if (s.size() != 7 || s[0] != QLatin1Char('#'))
            return {};
        QRgb v = 0;
        for (int i = 1; i < 7; ++i)
        {
            const ushort c = s[i].unicode();
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0)
                return {};
            v = v * 16 + static_cast<QRgb>(d);
        }
        return QColor::fromRgb(v);
    }

    QString unrealColor(const QColor& c)
    {
        // Unreal разбирает эту строку в FLinearColor как есть, поэтому sRGB переводим в линейные
        const auto lin = [](int v) {
            const double s = v / 255.0;
            return QString::number(s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4), 'f', 6);
        };
        return QStringLiteral("(R=%1,G=%2,B=%3,A=1.000000)").arg(lin(c.red()), lin(c.green()), lin(c.blue()));
    }

    namespace
    {
        QString ownerExe()
        {
            const HWND h = GetClipboardOwner();
            DWORD pid = 0;
            if (!h || !GetWindowThreadProcessId(h, &pid) || !pid)
                return {};
            QString out = QStringLiteral("?"); // владелец есть, но кто — не узнали
            if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
            {
                wchar_t buf[1024] = {};
                DWORD n = 1024;
                if (QueryFullProcessImageNameW(ph, 0, buf, &n))
                    out = QString::fromWCharArray(buf, static_cast<int>(n));
                CloseHandle(ph);
            }
            return out;
        }

        QByteArray bytesOf(UINT format, qsizetype cap)
        {
            QByteArray out;
            if (HANDLE h = GetClipboardData(format))
            {
                const SIZE_T n = GlobalSize(h);
                if (n > 0 && n <= static_cast<SIZE_T>(cap))
                    if (const void* d = GlobalLock(h))
                    {
                        out = QByteArray(static_cast<const char*>(d), static_cast<qsizetype>(n));
                        GlobalUnlock(h);
                    }
            }
            return out;
        }

        // CF_DIB → файл BMP в памяти
        QByteArray bmpOf(const QByteArray& dib)
        {
            if (dib.size() < static_cast<qsizetype>(sizeof(BITMAPINFOHEADER)))
                return {};
            const auto* bih = reinterpret_cast<const BITMAPINFOHEADER*>(dib.constData());
            if (bih->biSize < sizeof(BITMAPINFOHEADER) || bih->biSize > static_cast<DWORD>(dib.size()) || bih->biClrUsed > 256)
                return {};
            const DWORD palette = bih->biClrUsed ? bih->biClrUsed : (bih->biBitCount <= 8 ? 1u << bih->biBitCount : 0);
            const DWORD masks = bih->biCompression == BI_BITFIELDS && bih->biSize == sizeof(BITMAPINFOHEADER) ? 12 : 0;
            BITMAPFILEHEADER bf = {};
            bf.bfType = 0x4D42;
            bf.bfSize = static_cast<DWORD>(sizeof(bf) + dib.size());
            bf.bfOffBits = static_cast<DWORD>(sizeof(bf)) + bih->biSize + masks + palette * 4;
            return QByteArray(reinterpret_cast<const char*>(&bf), sizeof(bf)) + dib;
        }
    }

    Snap read(quintptr window, bool wantShot, bool wantCopy, bool wantColor)
    {
        static const UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
        static const UINT viewerIgnore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
        static const UINT canHistory = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
        static const UINT pngFormat = RegisterClipboardFormatW(L"PNG");
        static const UINT htmlFormat = RegisterClipboardFormatW(L"HTML Format");
        Snap out;
        Formats f;
        f.excluded = IsClipboardFormatAvailable(exclude) || IsClipboardFormatAvailable(viewerIgnore);
        if (f.excluded)
            return out;
        f.any = CountClipboardFormats() > 0;
        f.text = IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_TEXT);
        f.html = IsClipboardFormatAvailable(htmlFormat);
        f.image = IsClipboardFormatAvailable(CF_DIB) || IsClipboardFormatAvailable(CF_BITMAP) || IsClipboardFormatAvailable(pngFormat);
        f.files = IsClipboardFormatAvailable(CF_HDROP);
        const Kind kind = classify(f, ownerExe());
        const bool colorOnly = kind == Kind::Text && wantColor && !wantCopy; // «Скопировано» выключено: важен только цвет
        if (kind == Kind::None || (kind == Kind::Shot ? !wantShot : !wantCopy && !colorOnly))
            return out;
        const bool marked = IsClipboardFormatAvailable(canHistory);
        if (!marked && kind != Kind::Shot)
        {
            out.kind = colorOnly ? Kind::None : kind; // показываем только тип
            if (kind != Kind::Text || !wantColor || !IsClipboardFormatAvailable(CF_UNICODETEXT))
                return out;  // открывать буфер незачем; у текста проверим, не цвет ли это
        }
        bool opened = false;
        for (int i = 0; i < 3 && !opened; ++i)
        {
            opened = OpenClipboard(reinterpret_cast<HWND>(window)) != FALSE;
            if (!opened)
                Sleep(10);
        }
        if (!opened)
            return out;
        // За время ожидания запись могла смениться на помеченную
        const bool nowMarked = IsClipboardFormatAvailable(canHistory);
        const QByteArray mark = nowMarked ? bytesOf(canHistory, 64) : QByteArray();
        const quint32 value = mark.size() >= 4 ? *reinterpret_cast<const quint32*>(mark.constData()) : 0;
        const bool ok = !IsClipboardFormatAvailable(exclude) && !IsClipboardFormatAvailable(viewerIgnore) && allowed(nowMarked, mark.size() >= 4, value);
        if (!ok)
            out.kind = Kind::None;
        else
        {
            out.kind = kind;
            if (kind == Kind::Shot)
            {
                constexpr qsizetype cap = 256 * 1024 * 1024;
                out.png = bytesOf(pngFormat, cap);
                if (out.png.isEmpty())
                    out.bmp = bytesOf(CF_DIB, cap);
            }
            else if (kind == Kind::Text && wantColor)
                out.color = colorOf(bytesOf(CF_UNICODETEXT, ColorBytes)); // длинный текст bytesOf не копирует
            if (colorOnly && !out.color.isValid())
                out.kind = Kind::None;
        }
        CloseClipboard();
        if (kind == Kind::Shot && out.png.isEmpty())
        {
            out.bmp = bmpOf(out.bmp);
            if (out.bmp.isEmpty())
                out.kind = Kind::None;
        }
        return out;
    }

    Decoded decode(const Snap& s, const QSize& thumb)
    {
        Decoded d;
        QImage img;
        const bool png = !s.png.isEmpty();
        if (!img.loadFromData(png ? s.png : s.bmp, png ? "PNG" : "BMP") || img.isNull())
            return d;
        if (!png)
            img = img.convertToFormat(QImage::Format_RGB32); // у CF_DIB четвёртый байт — мусор, а не прозрачность
        // Миниатюра: заполняет рамку, лишнее по краям обрезано
        const QImage sc = img.scaled(thumb, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        d.thumb = sc.copy((sc.width() - thumb.width()) / 2, (sc.height() - thumb.height()) / 2, thumb.width(), thumb.height());
        if (png)
            d.png = s.png;
        else
        {
            QBuffer buf(&d.png);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG", 80); // чуть крупнее, зато быстрее
        }
        return d;
    }

    QString shotDir()
    {
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/StartMenu/shots");
    }

    QString keepDir()
    {
        QString base;
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &p)) && p) // папку могли перенести на другой диск или в OneDrive
            base = QDir::fromNativeSeparators(QString::fromWCharArray(p));
        CoTaskMemFree(p);
        if (base.isEmpty())
            base = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        return base + QStringLiteral("/StartMenu");
    }

    QString writeShot(const QByteArray& png, const QString& name, const QString& dir)
    {
        if (png.isEmpty() || dir.isEmpty() || !QDir().mkpath(dir))
            return {};
        const QFileInfo want(dir + QLatin1Char('/') + name);
        QString path = want.filePath();
        QFile f(path);
        // Чужой файл с тем же именем не затираем: он может быть уже вставлен в проект
        for (int n = 2; !f.open(QIODevice::WriteOnly | QIODevice::NewOnly); ++n)
        {
            if (n > 99 || !QFileInfo::exists(path))
                return {};
            path = dir + QStringLiteral("/%1 (%2).%3").arg(want.completeBaseName()).arg(n).arg(want.suffix());
            f.setFileName(path);
        }
        const bool ok = f.write(png) == png.size();
        f.close();
        if (!ok)
        {
            QFile::remove(path);
            return {};
        }
        return path;
    }

    void ShotFiles::expire(const QString& path)
    {
        if (m_temp.remove(path))
            QFile::remove(path);
    }

    void ShotFiles::clear()
    {
        for (const QString& p : std::as_const(m_temp))
            QFile::remove(p);
        m_temp.clear();
    }

    void cleanShots(int olderSec)
    {
        const QDateTime edge = QDateTime::currentDateTime().addSecs(-olderSec);
        const QDir dir(shotDir());
        for (const QFileInfo& fi : dir.entryInfoList({QStringLiteral("*.png")}, QDir::Files))
            if (olderSec <= 0 || fi.lastModified() < edge)
                QFile::remove(fi.absoluteFilePath());
    }
}

Audio::Device HeadphoneWatch::update(const QList<Audio::Device>& outputs, qint64 nowMs)
{
    // Одни наушники бывают двумя устройствами («стерео» и Hands-Free): объединяем по контейнеру Windows
    QHash<QString, Audio::Device> now;
    const auto rank = [](const Audio::Device& d) { return (d.name.contains(QLatin1String("Hands-Free"), Qt::CaseInsensitive) ? 0 : 2) + (d.form == 3 ? 1 : 0); };
    for (const Audio::Device& d : outputs)
    {
        if (Audio::kindOf(d) != Audio::Kind::Headphones)
            continue;
        // {…FFFF-FFFFFFFFFFFF} — общий контейнер всего встроенного в компьютер
        const QString key = d.container.isEmpty() || d.container.contains(QLatin1String("ffffffffffff"), Qt::CaseInsensitive) ? d.id : d.container;
        if (!now.contains(key) || rank(d) > rank(now[key]))
            now.insert(key, d);
    }
    Audio::Device out;
    for (auto it = now.cbegin(); it != now.cend(); ++it)
        if (m_primed && !m_present.contains(it.key()) && (!m_shown.contains(it.key()) || nowMs - m_shown.value(it.key()) >= QuietMs))
        {
            m_shown.insert(it.key(), nowMs);
            out = it.value();
        }
    m_present = QSet<QString>(now.keyBegin(), now.keyEnd());
    m_primed = true;
    return out;
}

namespace PanelOverlay
{
    bool insert(const QList<Span>& in, int dock, int sys, int w, int lo, int hi, int gap, QList<int>& lefts, int& left)
    {
        const int n = static_cast<int>(in.size());
        // Опорный остров: «Система», иначе док, иначе самый правый
        int ref = sys >= 0 && sys < n ? sys : dock;
        if (ref < 0)
            for (int i = 0; i < n; ++i)
                if (ref < 0 || in[i].l > in[ref].l)
                    ref = i;
        int from = lo, to = hi; // свободный участок: между краем экрана и доком
        const bool leftSide = dock >= 0 && ref >= 0 && ref != dock && in[ref].l < in[dock].l;
        if (dock >= 0)
        {
            if (leftSide)
                to = in[dock].l - gap;
            else
                from = in[dock].l + in[dock].w + gap;
        }
        QList<int> seg; // острова участка слева направо
        for (int i = 0; i < n; ++i)
            if (i != dock && (dock < 0 || (in[i].l < in[dock].l) == leftSide))
                seg.append(i);
        std::stable_sort(seg.begin(), seg.end(), [&in](int a, int b) { return in[a].l < in[b].l; });
        int need = w;
        for (const int i : std::as_const(seg))
            need += in[i].w + gap;
        if (need > to - from)
            return false;
        const int at = static_cast<int>(seg.indexOf(ref)) + 1; // -1 + 1 = 0: сразу после дока
        seg.insert(at, -1);
        const auto widthOf = [&](int i) { return i < 0 ? w : in[i].w; };
        QList<int> pos(seg.size());
        for (int k = 0; k < seg.size(); ++k)
        {
            const int want = seg[k] < 0 ? (k > 0 ? pos[k - 1] + widthOf(seg[k - 1]) + gap : from) : in[seg[k]].l;
            pos[k] = k > 0 ? std::max(want, pos[k - 1] + widthOf(seg[k - 1]) + gap) : std::max(want, from);
        }
        int edge = to;
        for (int k = static_cast<int>(seg.size()) - 1; k >= 0; --k)
        {
            pos[k] = std::min(pos[k], edge - widthOf(seg[k]));
            edge = pos[k] - gap;
        }
        QList<int> out;
        for (const Span& s : in)
            out.append(s.l);
        for (int k = 0; k < seg.size(); ++k)
            (seg[k] < 0 ? left : out[seg[k]]) = pos[k];
        lefts = out;
        return true;
    }
}

namespace FocusMode
{
    int minutes(int v) { return v == 25 || v == 90 ? v : 50; }

    QString left(qint64 ms)
    {
        const qint64 s = std::max<qint64>(0, (ms + 999) / 1000);
        return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
    }

    qreal part(qint64 ms, int minutes)
    {
        return minutes > 0 ? std::clamp(static_cast<qreal>(ms) / (minutes * 60000.0), 0.0, 1.0) : 0.0;
    }
}

namespace WinTitle
{
    Parts split(const QString& titleIn, const QString& appIn)
    {
        const QString title = titleIn.simplified(), app = appIn.simplified();
        const auto same = [&app](const QString& s) {
            return !app.isEmpty() && !s.isEmpty()
                   && (s.compare(app, Qt::CaseInsensitive) == 0 || s.contains(app, Qt::CaseInsensitive) || (s.size() >= 4 && app.contains(s, Qt::CaseInsensitive)));
        };
        const auto file = [](const QString& s) { // «C:\\Проекты\\Ролик.aep *» → «Ролик.aep *»
            const int cut = static_cast<int>(std::max(s.lastIndexOf(QLatin1Char('\\')), s.lastIndexOf(QLatin1Char('/'))));
            return s.size() > 2 && s[1] == QLatin1Char(':') && cut > 0 && cut + 1 < s.size() ? s.mid(cut + 1) : s;
        };
        if (title.isEmpty())
            return {app, {}};
        for (const QString& sep : {QStringLiteral(" — "), QStringLiteral(" – "), QStringLiteral(" - "), QStringLiteral(" | ")})
        {
            const int last = static_cast<int>(title.lastIndexOf(sep));
            if (last <= 0)
                continue;
            if (const QString tail = title.mid(last + sep.size()); same(tail))
                return {file(title.left(last)), tail};
            const int first = static_cast<int>(title.indexOf(sep));
            if (const QString head = title.left(first); same(head))
                return {file(title.mid(first + sep.size())), head};
        }
        if (same(title))
            return {title, {}};
        return {file(title), app};
    }
}

namespace BatteryState
{
    Info read(quint8 acLine, quint8 flag, quint8 percent, quint32 lifeSec)
    {
        Info b;
        b.has = (flag & 128) == 0; // 128 — батареи нет (255 — неизвестно, тоже не рисуем)
        b.pct = percent <= 100 ? percent : 0;
        b.charging = flag != 255 && (flag & 8) != 0;
        b.plugged = acLine == 1;
        if (acLine == 0 && lifeSec != 0xFFFFFFFFu)
            b.leftMin = static_cast<int>(qMax<quint32>(5, (lifeSec / 60 + 2) / 5 * 5));
        return b;
    }

    Info now()
    {
        SYSTEM_POWER_STATUS ps = {};
        if (!GetSystemPowerStatus(&ps))
            return {};
        return read(ps.ACLineStatus, ps.BatteryFlag, ps.BatteryLifePercent, ps.BatteryLifeTime);
    }

    QString timeText(int minutes)
    {
        const int h = minutes / 60, m = minutes % 60;
        return h > 0 && m > 0 ? TXT("%1 ч %2 мин").arg(h).arg(m) : h > 0 ? TXT("%1 ч").arg(h) : TXT("%1 мин").arg(m);
    }

    QString tipTail(const Info& b)
    {
        if (b.charging)
            return TXT("заряжается");
        if (b.plugged)
            return b.pct >= 100 ? TXT("заряжена") : TXT("от сети");
        return b.leftMin < 0 ? QString() : TXT("осталось примерно %1").arg(timeText(b.leftMin));
    }

    QString line(const Info& b, bool saver)
    {
        if (b.charging)
            return TXT("Заряжается");
        if (b.plugged)
            return b.pct >= 100 ? TXT("Заряжена") : TXT("От сети");
        if (b.leftMin >= 0)
            return TXT("Осталось примерно %1").arg(timeText(b.leftMin));
        return saver ? TXT("Экономия заряда включена") : TXT("От батареи");
    }
}

namespace PanelHide
{
    bool sameRender(const RenderWatch::Job& a, const RenderWatch::Job& b)
    {
        // Имя файла программа может назвать позже: пока одно из двух пусто, рендер тот же
        return a.key == b.key && a.start == b.start && (a.output.isEmpty() || b.output.isEmpty() || a.output == b.output);
    }

    bool renders(RenderWatch::Snap& s, const QList<RenderWatch::Job>& hidden)
    {
        const auto gone = [&hidden](const RenderWatch::Job& j) {
            return std::any_of(hidden.cbegin(), hidden.cend(), [&j](const RenderWatch::Job& h) { return sameRender(j, h); });
        };
        const bool still = s.running.removeIf(gone) > 0;
        s.finished.removeIf([&gone](const RenderWatch::Finish& f) { return gone(f.job); });
        return still;
    }

    void downloads(Downloads::Scan& s, const QSet<quint64>& hidden)
    {
        s.parts.removeIf([&hidden](const Downloads::File& f) { return hidden.contains(f.id); });
    }
}
