#include "WorkFlyouts.h"
#include "Lang.h"
#include "Theme.h"
#include "WaitLogic.h"

#include <QApplication>
#include <QCursor>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpressionValidator>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
void cross(QPainter& p, const QPointF& c, qreal r, const QColor& ink)
{
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c + QPointF(-r, -r), c + QPointF(r, r));
    p.drawLine(c + QPointF(-r, r), c + QPointF(r, -r));
}

QImage shot(QWidget* w)
{
    w->ensurePolished();
    QImage img(w->size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    w->render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    return img;
}
}

// ---------- палитра ----------

PaletteFile::Format PaletteFlyout::s_format = PaletteFile::Format::Hex;

PaletteFlyout::PaletteFlyout(const TaskbarLook& look, const QList<QColor>& colors)
    : Flyout(look, QStringLiteral("palette")), m_colors(colors)
{
    setMouseTracking(true);
    m_noteOff.setSingleShot(true);
    connect(&m_noteOff, &QTimer::timeout, this, [this] { setNote({}); });
    rebuild();
}

void PaletteFlyout::setColors(const QList<QColor>& colors)
{
    if (colors == m_colors)
        return;
    m_colors = colors;
    m_hover = m_press = {};
    rebuild();
}

void PaletteFlyout::setNote(const QString& text)
{
    m_note = text;
    if (!text.isEmpty())
        m_noteOff.start(1800);
    update();
}

void PaletteFlyout::rebuild()
{
    m_btns.clear();
    const QPoint o = innerOrigin();
    const int w = (InnerW - (Cols - 1) * GapX) / Cols;
    for (int i = 0; i < m_colors.size(); ++i)
        m_btns.append({QRect(o.x() + i % Cols * (w + GapX), o.y() + HeadH + i / Cols * RowH, w, SwatchH), Color, i});
    const int y = HeadH + (static_cast<int>(m_colors.size()) + Cols - 1) / Cols * RowH + 6;
    int x = o.x();
    const QFontMetrics fm(textFont(Theme::Scale::FontBody));
    for (const auto& [what, text] : {std::pair{Hex, QStringLiteral("HEX")}, std::pair{Unreal, TXT("RGB для Unreal")}, std::pair{Ase, TXT("Файл .ase")}})
    {
        const int bw = fm.horizontalAdvance(text) + 24;
        m_btns.append({QRect(x, o.y() + y, bw, ChipH), what, 0});
        x += bw + GapX;
    }
    setInnerSize(QSize(InnerW, y + ChipH));
    update();
}

QRect PaletteFlyout::crossRect(int i) const { return QRect(m_btns[i].r.right() - 19, m_btns[i].r.top(), 20, 20); }

PaletteFlyout::Btn PaletteFlyout::at(const QPoint& pos) const
{
    for (const Btn& b : m_btns)
        if (b.r.contains(pos))
            return b.what == Color && crossRect(b.i).contains(pos) ? Btn{crossRect(b.i), Cross, b.i} : b;
    return {};
}

void PaletteFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor fg = Theme::TextColor.color(), sub = Theme::metaText(), fill = Theme::controlFill();
    const QFont title = textFont(Theme::Scale::FontBody, true), num = numFont(Theme::Scale::FontSmall, false), body = textFont(Theme::Scale::FontBody);
    const QRect head(innerOrigin(), QSize(InnerW, 20));
    p.setFont(title);
    p.setPen(fg);
    p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, TXT("Сегодня"));
    p.setFont(m_note.isEmpty() ? num : textFont(Theme::Scale::FontSmall));
    p.setPen(m_note.isEmpty() ? sub : fg);
    p.drawText(head, Qt::AlignRight | Qt::AlignVCenter, m_note.isEmpty() ? PaletteFile::countText(static_cast<int>(m_colors.size())) : m_note);
    for (const Btn& b : std::as_const(m_btns))
    {
        const bool hot = m_hover.i == b.i && (m_hover == b || (b.what == Color && m_hover.what == Cross)), down = hot && m_press == b;
        if (b.what == Color)
        {
            const QColor c = m_colors[b.i];
            const QRectF r = QRectF(b.r).adjusted(0, down ? 1 : 0, 0, down ? 1 : 0);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(r, rowRadius(), rowRadius());
            // Тонкий край: цвет, совпавший с фоном окна, иначе не виден
            QColor edge = fg;
            edge.setAlpha(hot ? 130 : 36);
            p.setPen(QPen(edge, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), rowRadius(), rowRadius());
            if (hot)
            {
                QColor ink = Theme::onFill(c);
                ink.setAlphaF(m_hover.what == Cross ? 1.0f : 0.6f);
                cross(p, QRectF(crossRect(b.i)).center(), 3, ink);
            }
            p.setFont(num);
            p.setPen(hot ? fg : sub);
            p.drawText(QRect(b.r.left() - 3, b.r.bottom() + 1, b.r.width() + 6, 20), Qt::AlignCenter, c.name().mid(1).toUpper());
            continue;
        }
        const bool solid = (b.what == Hex && s_format == PaletteFile::Format::Hex) || (b.what == Unreal && s_format == PaletteFile::Format::Unreal);
        p.setPen(Qt::NoPen);
        p.setBrush(solid ? Theme::selectedFill(down ? 0.08 : hot ? 0.05 : 0) : plateColor(hot ? 1 : 0.6, down ? 1 : 0));
        p.drawRoundedRect(b.r, rowRadius(), rowRadius());
        p.setFont(body);
        p.setPen(fg);
        p.drawText(b.r, Qt::AlignCenter, b.what == Hex ? QStringLiteral("HEX") : b.what == Unreal ? TXT("RGB для Unreal") : TXT("Файл .ase"));
    }
}

QImage PaletteFlyout::snapshot(int hover)
{
    if (hover >= 0 && hover < m_btns.size())
        m_hover = m_btns[hover];
    return shot(this);
}

void PaletteFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const Btn b = at(e->position().toPoint());
    if (b == m_hover)
        return;
    m_hover = b;
    setCursor(b.what == None ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}

void PaletteFlyout::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
        m_press = m_hover = at(e->position().toPoint());
    update();
}

void PaletteFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    const Btn was = std::exchange(m_press, {}), b = at(e->position().toPoint());
    update();
    if (e->button() != Qt::LeftButton || was.what == None || !(was == b))
        return;
    switch (b.what)
    {
    case Color: emit copied({m_colors[b.i]}, s_format); break;
    case Cross: emit removed(m_colors[b.i]); break;
    case Hex:
    case Unreal:
        s_format = b.what == Hex ? PaletteFile::Format::Hex : PaletteFile::Format::Unreal;
        emit copied(m_colors, s_format);
        break;
    case Ase: emit saveAse(); break;
    case None: break;
    }
}

void PaletteFlyout::leaveEvent(QEvent*)
{
    m_hover = {};
    update();
}

// ---------- полка ----------

ShelfFlyout::ShelfFlyout(const TaskbarLook& look, const QList<File>& files, bool removable)
    : Flyout(look, QStringLiteral("shelf")), m_files(files), m_removable(removable)
{
    setMouseTracking(true);
    m_sel = files.isEmpty() || (!removable && files.size() > 1) ? QString() : files.first().path; // из Проводника выделили несколько — работаем со всеми
    m_own = new QLineEdit(this);
    m_own->setObjectName(QStringLiteral("own"));
    m_own->setMaxLength(7);
    m_own->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_own->setFont(numFont(Theme::Scale::FontBody, false));
    m_own->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; border: none; padding: 0; color: %1; }").arg(Theme::TextColor.color().name()));
    m_own->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]*[.,]?[0-9]{0,2}")), m_own));
    m_own->setContextMenuPolicy(Qt::NoContextMenu);
    m_own->installEventFilter(this);
    m_own->hide();
    connect(m_own, &QLineEdit::textEdited, this, [this](QString t) {
        const double mb = t.replace(QLatin1Char(','), QLatin1Char('.')).toDouble();
        m_ownBad = mb < 0.01;
        if (!m_ownBad)
            m_pref.ownMb = mb;
        m_note.clear();
        update();
    });
    connect(m_own, &QLineEdit::returnPressed, this, [this] { run({{}, What::Go, 0}); });
    pick();
    if (m_kind != FileWork::Kind::Other) // место под раскрытые настройки: верх окошка не прыгает
        setReserve(rows() * RowH + 8 + TileH + 10 + ChipH + 6 + ChipH + 4 + SlideH + 10 + ChipH);
}

QList<const ShelfFlyout::File*> ShelfFlyout::chosenFiles() const
{
    QList<const File*> out;
    for (const File& f : m_files)
        if (!f.missing && (m_sel.isEmpty() || f.path == m_sel))
            out.append(&f);
    return out;
}

void ShelfFlyout::pick()
{
    FileWork::Kind k = FileWork::Kind::Other;
    for (const File* f : chosenFiles())
        if (k = FileWork::kind(f->path); k != FileWork::Kind::Other)
            break;
    if (k != m_kind)
    {
        m_kind = k;
        m_pref = FileWork::readPref(m_demo ? QString() : FileWork::prefFile(), k);
        if (m_pref.size == FileWork::Pref::Own && m_pref.ownMb * 1048576 < biggest() * 0.05) // предел остался от маленького файла
            m_pref.size = FileWork::Pref::Half;
        m_ownBad = false;
    }
    if (k == FileWork::Kind::Other && !m_busy)
        m_panel = Do::Open;
    if (m_panel != Do::Open && !m_demo && (k == FileWork::Kind::Audio || k == FileWork::Kind::Video))
        for (const File* f : chosenFiles())
            if (!m_info.contains(f->path) && FileWork::kind(f->path) != FileWork::Kind::Image && FileWork::kind(f->path) != FileWork::Kind::Other)
            {
                m_info.insert(f->path, {});
                emit needInfo(f->path);
            }
    fit();
}

void ShelfFlyout::setPanel(Do d)
{
    m_panel = m_panel == d ? Do::Open : d;
    m_note.clear();
    pick();
}

void ShelfFlyout::setInfo(const QString& path, const MediaWork::Info& info)
{
    m_info.insert(path, info);
    update();
}

void ShelfFlyout::savePref()
{
    m_note.clear();
    if (!m_demo)
        FileWork::writePref(FileWork::prefFile(), m_kind, m_pref);
}

qint64 ShelfFlyout::biggest() const
{
    qint64 out = 0;
    for (const File* f : chosenFiles())
        if (FileWork::kind(f->path) != FileWork::Kind::Other)
            out = qMax(out, f->size);
    return out;
}

ShelfFlyout::Sum ShelfFlyout::sum() const
{
    Sum s;
    const FileWork::Job j = job();
    for (const File* f : chosenFiles())
    {
        ++s.files;
        if (!FileWork::suits(j, f->path, f->size))
            continue;
        ++s.fit;
        s.before += qMax<qint64>(0, f->size);
        const FileWork::Kind k = FileWork::kind(f->path);
        const MediaWork::Info i = m_info.value(f->path);
        if (j.act == FileWork::Act::Shrink)
        {
            const int rate = k == FileWork::Kind::Audio && i.ok ? MediaWork::rateFor(i, j.target(f->size)) : 0; // WAV сжимается сильнее, чем просят
            s.after += rate > 0 ? qMin(j.target(f->size), MediaWork::audioBytes(i, QStringLiteral("mp3"), rate)) : j.target(f->size);
        }
        else if (k == FileWork::Kind::Image || j.format == QLatin1String("mp4") || !i.ok) // заранее не узнать
            s.known = false;
        else
            s.after += MediaWork::audioBytes(i, j.format, j.rate);
    }
    return s;
}

QString ShelfFlyout::outcome(const Sum& s) const
{
    if (m_panel == Do::Shrink && s.fit == 0)
        return biggest() > 0 ? TXT("Уже меньше") : QString();
    if (s.fit == 0)
        return TXT("Файл уже в этом формате");
    const QString part = s.fit < s.files ? TXT("Подойдут %1 из %2").arg(s.fit).arg(s.files) : QString();
    if (!s.known)
        return part.isEmpty() ? TXT("Копия появится рядом") : part;
    const QString after = Downloads::sizeText(s.after);
    return Downloads::sizeText(s.before) + QStringLiteral(" → ") + (m_panel == Do::Shrink ? TXT("не больше %1") : TXT("около %1")).arg(after);
}

QRect ShelfFlyout::slideRect() const { return QRect(innerOrigin().x(), innerOrigin().y() + rows() * RowH + 8 + TileH + 10 + (m_kind == FileWork::Kind::Image ? ChipH + 6 : 0) + ChipH + 4, InnerW, SlideH); }

void ShelfFlyout::fit()
{
    m_scroll = qBound(0, m_scroll, total() - rows());
    m_opts.clear();
    const QPoint o = innerOrigin();
    int y = rows() * RowH + 8 + TileH;
    const auto chips = [&](What what, int n) {
        const int w = (InnerW - (n - 1) * TileGap) / n;
        for (int i = 0; i < n; ++i)
            m_opts.append({QRect(o.x() + i * (w + TileGap), o.y() + y, w, ChipH), what, i});
        y += ChipH;
    };
    const bool shrink = m_panel == Do::Shrink, convert = m_panel == Do::Convert;
    if (convert || shrink)
    {
        y += 10;
        if (shrink && m_kind == FileWork::Kind::Image)
        {
            chips(What::Frame, 2);
            y += 6;
        }
        chips(convert ? What::Format : What::Size, convert ? static_cast<int>(FileWork::formats(m_kind).size()) : 4);
        if (shrink)
        {
            m_opts.append({slideRect(), What::Slider, 0});
            y += 4 + SlideH;
        }
        else if (const QList<int> r = FileWork::rates(m_pref.format); !r.isEmpty())
        {
            y += 6;
            chips(What::Rate, static_cast<int>(r.size()));
        }
    }
    if (convert || shrink || m_busy)
    {
        y += 10;
        const int w = QFontMetrics(textFont(Theme::Scale::FontBody)).horizontalAdvance(m_busy ? TXT("Отмена") : shrink ? TXT("Сжать") : TXT("Сделать %1").arg(QStringLiteral("FLAC"))) + 32;
        m_opts.append({QRect(o.x() + InnerW - w, o.y() + y, w, ChipH), m_busy ? What::Cancel : What::Go, 0});
        y += ChipH;
    }
    else
        y += 8 + NoteH;
    const bool own = shrink && !m_busy && m_pref.size == FileWork::Pref::Own;
    if (own)
    {
        const QRect r = std::find_if(m_opts.cbegin(), m_opts.cend(), [](const Opt& b) { return b.what == What::Size && b.i == FileWork::Pref::Own; })->r;
        const int mb = QFontMetrics(textFont(Theme::Scale::FontBody)).horizontalAdvance(TXT("%1 МБ").arg(QString()).trimmed()) + 5;
        m_own->setGeometry(QRect(r.left() + 6, r.top() + 1, r.width() - 12 - mb, r.height() - 2));
        if (!m_own->hasFocus())
            m_own->setText(Lang::locale().toString(m_pref.ownMb, 'f', m_pref.ownMb < 1 ? 2 : m_pref.ownMb < 10 ? 1 : 0));
    }
    m_own->setVisible(own);
    setInnerSize(QSize(InnerW, y));
    update();
}

void ShelfFlyout::setFiles(const QList<File>& files)
{
    m_files = files;
    const bool all = m_sel.isEmpty() && hasAll();
    if (!all && !files.isEmpty() && std::none_of(files.cbegin(), files.cend(), [this](const File& f) { return f.path == m_sel; }))
        m_sel = files.first().path;
    m_hovRow = m_hovTile = m_pressRow = m_pressTile = -1;
    pick();
    if (isVisible())
        hover(mapFromGlobal(QCursor::pos()));
}

void ShelfFlyout::select(const QString& path)
{
    for (int i = 0; i < m_files.size(); ++i)
        if (m_files[i].path.compare(path, Qt::CaseInsensitive) == 0)
        {
            m_sel = m_files[i].path;
            const int row = i + (hasAll() ? 1 : 0);
            m_scroll = qBound(qMax(0, row - rows() + 1), m_scroll, row);
        }
    pick();
}

void ShelfFlyout::setBusy(bool on)
{
    if (on == m_busy)
        return;
    m_busy = on;
    m_permille = 0;
    m_hovOpt = m_pressOpt = {};
    fit();
}

void ShelfFlyout::setProgress(int permille, const QString& text)
{
    m_permille = permille;
    m_note = text;
    m_error = false;
    update();
}

void ShelfFlyout::setNote(const QString& text, bool error)
{
    m_note = text;
    m_error = error;
    update();
}

QRect ShelfFlyout::rowRect(int shown) const { return QRect(innerOrigin() + QPoint(-4, shown * RowH), QSize(InnerW + 8, RowH)); }

QRect ShelfFlyout::crossRect(int shown) const
{
    const QRect r = rowRect(shown);
    return QRect(r.right() - 31, r.top() + 3, 28, 28);
}

QRect ShelfFlyout::tileRect(int i) const
{
    const int w = (InnerW - (Tiles - 1) * TileGap) / Tiles;
    return QRect(innerOrigin().x() + i * (w + TileGap), innerOrigin().y() + rows() * RowH + 8, w, TileH);
}

int ShelfFlyout::rowAt(const QPoint& pos) const
{
    for (int i = 0; i < rows(); ++i)
        if (rowRect(i).contains(pos))
            return i + m_scroll;
    return -1;
}

int ShelfFlyout::tileAt(const QPoint& pos) const
{
    for (int i = 0; i < Tiles; ++i)
        if (tileRect(i).contains(pos))
            return i;
    return -1;
}

ShelfFlyout::Opt ShelfFlyout::optAt(const QPoint& pos) const
{
    for (const Opt& o : m_opts)
        if (o.r.contains(pos) && (!m_busy || o.what == What::Cancel))
            return o;
    return {};
}

QStringList ShelfFlyout::chosen() const
{
    QStringList out;
    for (const File* f : chosenFiles())
        out.append(f->path);
    return out;
}

bool ShelfFlyout::enabled(Do d) const
{
    if (m_busy && (d == Do::Convert || d == Do::Shrink || d == Do::Zip))
        return false;
    const qsizetype n = chosenFiles().size();
    return d == Do::Open ? n == 1 : d == Do::Convert || d == Do::Shrink ? n > 0 && m_kind != FileWork::Kind::Other : n > 0;
}

QString ShelfFlyout::label(Do d) const
{
    switch (d)
    {
    case Do::Open: return TXT("Открыть");
    case Do::Convert: return TXT("Формат");
    case Do::Shrink: return TXT("Сжать");
    case Do::Zip: return QStringLiteral("ZIP");
    case Do::Path: return TXT("Путь");
    }
    return {};
}

namespace
{
// Значки действий: 20 × 20 вокруг центра
void actIcon(QPainter& p, ShelfFlyout::Do d, const QPointF& c, const QColor& ink)
{
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const auto pt = [&c](qreal x, qreal y) { return c + QPointF(x, y); };
    switch (d)
    {
    case ShelfFlyout::Do::Open:
        p.drawPolyline(QPolygonF{pt(-1, -7), pt(-7, -7), pt(-7, 7), pt(7, 7), pt(7, 1)});
        p.drawPolyline(QPolygonF{pt(2.5, -7), pt(7, -7), pt(7, -2.5)});
        p.drawLine(pt(7, -7), pt(0, 0));
        break;
    case ShelfFlyout::Do::Convert:
        p.drawLine(pt(-6, -3), pt(6, -3));
        p.drawPolyline(QPolygonF{pt(3, -6), pt(6, -3), pt(3, 0)});
        p.drawLine(pt(6, 4), pt(-6, 4));
        p.drawPolyline(QPolygonF{pt(-3, 1), pt(-6, 4), pt(-3, 7)});
        break;
    case ShelfFlyout::Do::Shrink:
        p.drawLine(pt(-8, 0), pt(8, 0));
        p.drawLine(pt(0, -8), pt(0, -3));
        p.drawPolyline(QPolygonF{pt(-2.5, -5.5), pt(0, -3), pt(2.5, -5.5)});
        p.drawLine(pt(0, 8), pt(0, 3));
        p.drawPolyline(QPolygonF{pt(-2.5, 5.5), pt(0, 3), pt(2.5, 5.5)});
        break;
    case ShelfFlyout::Do::Zip:
        p.drawPolygon(QPolygonF{pt(-6, -8), pt(2.5, -8), pt(6, -4.5), pt(6, 8), pt(-6, 8)});
        for (const qreal y : {-5.5, -2.5, 0.5})
            p.drawLine(pt(y == -2.5 ? -1.5 : -3, y), pt(y == -2.5 ? -0.5 : -2, y));
        p.drawRect(QRectF(c.x() - 3, c.y() + 2.5, 2.5, 2.5));
        break;
    case ShelfFlyout::Do::Path:
        p.drawPolygon(QPolygonF{pt(-8, -6), pt(-2.5, -6), pt(-0.5, -3.5), pt(8, -3.5), pt(8, 7), pt(-8, 7)});
        break;
    }
}
}

void ShelfFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QColor fg = Theme::TextColor.color(), sub = Theme::metaText(), fill = Theme::controlFill();
    const QFont body = textFont(Theme::Scale::FontBody), small = textFont(Theme::Scale::FontSmall), num = numFont(Theme::Scale::FontSmall, false);
    for (int i = 0; i < rows(); ++i)
    {
        const int row = i + m_scroll, fi = fileOf(row);
        const File all{{}, TXT("Все файлы"), -1, false, {}};
        const File& f = fi < 0 ? all : m_files[fi];
        const QRect r = rowRect(i);
        const bool sel = f.path == m_sel, hot = row == m_hovRow;
        if (sel || hot)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(sel ? plateColor(1, 0) : Theme::TileHover.color());
            p.drawRoundedRect(r.adjusted(0, 1, 0, -1), rowRadius(), rowRadius());
        }
        p.setOpacity(f.missing ? 0.45 : 1);
        if (!f.icon.isNull())
            p.drawPixmap(QRectF(r.left() + 8, r.top() + 7, 20, 20), f.icon, QRectF(f.icon.rect()));
        const QString size = fi < 0 ? QString::number(m_files.size()) : f.missing ? TXT("Файла нет") : f.size >= 0 ? Downloads::sizeText(f.size) : QString();
        const int sw = QFontMetrics(num).horizontalAdvance(size);
        if (hot && fi >= 0 && m_removable)
        {
            const QRect c = crossRect(i);
            if (m_hovCross)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(plateColor(1, m_pressCross ? 1 : 0));
                p.drawRoundedRect(c, rowRadius(), rowRadius());
            }
            cross(p, QRectF(c).center(), 4, m_hovCross ? fg : sub);
        }
        else
        {
            p.setFont(num);
            p.setPen(sub);
            p.drawText(r.adjusted(0, 0, -10, 0), Qt::AlignRight | Qt::AlignVCenter, size);
        }
        const QRect t = r.adjusted(fi < 0 ? 10 : 38, 0, -qMax(sw + 20, 40), 0);
        p.setFont(body);
        p.setPen(fg);
        p.drawText(t, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(body).elidedText(f.name, Qt::ElideMiddle, t.width()));
        p.setOpacity(1);
    }
    for (int i = 0; i < Tiles; ++i)
    {
        const Do d = static_cast<Do>(i);
        const QRect r = tileRect(i);
        const bool on = enabled(d), hot = on && i == m_hovTile, down = hot && i == m_pressTile, solid = d != Do::Open && open(d);
        p.setOpacity(on ? 1 : 0.4);
        p.setPen(Qt::NoPen);
        p.setBrush(solid ? Theme::selectedFill(down ? 0.08 : hot ? 0.05 : 0) : plateColor(hot ? 1 : 0.6, down ? 1 : 0));
        p.drawRoundedRect(r, rowRadius(), rowRadius());
        const QColor ink = fg;
        actIcon(p, d, QPointF(r.center().x() + 0.5, r.top() + 21), ink);
        p.setFont(small);
        p.setPen(ink);
        p.drawText(QRect(r.left() + 2, r.top() + 36, r.width() - 4, 18), Qt::AlignCenter, QFontMetrics(small).elidedText(label(d), Qt::ElideRight, r.width() - 4));
        p.setOpacity(1);
    }
    if (m_opts.isEmpty())
    {
        const QRect note(innerOrigin().x(), tileRect(0).bottom() + 9, InnerW, NoteH);
        p.setFont(small);
        p.setPen(m_note.isEmpty() ? sub : m_error ? Theme::Signal.color() : fg);
        p.drawText(note, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(small).elidedText(m_note.isEmpty() ? TXT("Исходный файл не меняется, копия появится рядом") : m_note, Qt::ElideMiddle, note.width()));
        return;
    }
    const Sum total = m_busy || m_panel == Do::Open ? Sum() : sum();
    const QList<int> rates = FileWork::rates(m_pref.format);
    for (const Opt& b : std::as_const(m_opts))
    {
        const bool go = b.what == What::Go, dead = go && (total.fit == 0 || (m_panel == Do::Shrink && m_pref.size == FileWork::Pref::Own && m_ownBad));
        const bool hot = b == m_hovOpt && !dead, down = hot && b == m_pressOpt;
        p.setOpacity(m_busy && b.what != What::Cancel ? 0.4 : dead ? 0.4 : 1);
        if (b.what == What::Slider)
        {
            p.setFont(small);
            p.setPen(sub);
            const QString less = TXT("Меньше"), more = TXT("Лучше");
            const int lw = QFontMetrics(small).horizontalAdvance(less), rw = QFontMetrics(small).horizontalAdvance(more);
            p.drawText(b.r, Qt::AlignLeft | Qt::AlignVCenter, less);
            p.drawText(b.r, Qt::AlignRight | Qt::AlignVCenter, more);
            const qint64 size = biggest();
            const qreal k = size > 0 ? qBound(0.0, static_cast<qreal>(job().target(size)) / size, 1.0) : 0;
            paintSlider(p, look(), b.r.left() + lw + 12, b.r.width() - lw - rw - 24, b.r.center().y() + 0.5, k, hot || m_sliding ? 1 : 0, fill, false);
            continue;
        }
        const bool own = b.what == What::Size && b.i == FileWork::Pref::Own, field = own && m_own->isVisibleTo(this);
        const bool picked = (b.what == What::Format && FileWork::formats(m_kind).value(b.i) == m_pref.format) || (b.what == What::Rate && rates.value(b.i) == job().rate)
                           || (b.what == What::Frame && (b.i == 1) == m_pref.frame) || (b.what == What::Size && b.i == m_pref.size && !field);
        QColor plate = go ? fill : picked ? Theme::selectedFill(down ? 0.08 : hot ? 0.05 : 0) : plateColor(hot ? 1 : 0.6, down ? 1 : 0);
        if (go && hot)
            plate.setAlphaF(static_cast<float>(plate.alphaF() * (down ? 0.8 : 0.9)));
        p.setPen(field ? QPen(m_ownBad ? sub : fg, 1) : QPen(Qt::NoPen));
        p.setBrush(field ? QColor(Qt::transparent) : plate);
        p.drawRoundedRect(field ? QRectF(b.r).adjusted(0.5, 0.5, -0.5, -0.5) : QRectF(b.r), rowRadius(), rowRadius());
        p.setFont(body);
        p.setPen(go ? Theme::onFill(fill) : fg);
        QString text;
        switch (b.what)
        {
        case What::Format: text = FileWork::formatName(FileWork::formats(m_kind).value(b.i)); break;
        case What::Rate: text = FileWork::lossless(m_pref.format) ? TXT("%1 бит").arg(rates.value(b.i)) : b.i + 1 < rates.size() ? QString::number(rates.value(b.i)) : TXT("%1 кбит/с").arg(rates.value(b.i)); break;
        case What::Frame: text = b.i == 0 ? TXT("Снизить качество") : TXT("Уменьшить картинку"); break;
        case What::Size:
            text = b.i == 0 ? TXT("В 2 раза") : b.i == 1 ? TXT("В 4 раза") : b.i == 2 ? TXT("До %1 МБ").arg(FileWork::fitBytes(m_kind) / 1000000) : TXT("Свой");
            if (field)
            {
                p.drawText(b.r.adjusted(0, 0, -8, 0), Qt::AlignRight | Qt::AlignVCenter, TXT("%1 МБ").arg(QString()).trimmed());
                text.clear();
            }
            break;
        case What::Go: text = m_panel == Do::Shrink ? TXT("Сжать") : TXT("Сделать %1").arg(FileWork::formatName(m_pref.format)); break;
        case What::Cancel: text = TXT("Отмена"); break;
        default: break;
        }
        p.drawText(b.r, Qt::AlignCenter, QFontMetrics(body).elidedText(text, Qt::ElideRight, b.r.width() - 4));
        if (go || b.what == What::Cancel)
        {
            p.setOpacity(1);
            const QRect left(innerOrigin().x(), b.r.top(), b.r.left() - innerOrigin().x() - 12, b.r.height());
            if (m_busy) // линия хода прямо над строкой: высота окошка не меняется
            {
                const QRectF line(left.left(), left.bottom() - 3, left.width(), 3);
                p.setPen(Qt::NoPen);
                p.setBrush(plateColor(1, 0));
                p.drawRoundedRect(line, 1.5, 1.5);
                p.setBrush(fill);
                p.drawRoundedRect(QRectF(line.topLeft(), QSizeF(qMax(3.0, line.width() * m_permille / 1000), 3)), 1.5, 1.5);
            }
            const QString t = !m_note.isEmpty() || m_busy ? m_note : outcome(total);
            p.setFont(m_busy || !m_note.isEmpty() ? small : body);
            p.setPen(m_error && !m_note.isEmpty() ? Theme::Signal.color() : fg);
            p.drawText(left.adjusted(0, 0, 0, m_busy ? -6 : 0), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(p.font()).elidedText(t, Qt::ElideMiddle, left.width()));
        }
    }
    p.setOpacity(1);
}

QImage ShelfFlyout::snapshot(Do panel, const QString& path, int permille)
{
    m_demo = true;
    m_kind = FileWork::Kind::Other;
    m_sel = path;
    m_panel = panel;
    for (const File& f : std::as_const(m_files)) // выдуманная длина: WAV 24 бита
        m_info.insert(f.path, {true, f.size / 288, true, FileWork::kind(f.path) == FileWork::Kind::Video, 48000, 2, 24, 1920, 1080, 60});
    pick();
    if (permille >= 0)
    {
        setBusy(true);
        setProgress(permille, QStringLiteral("%1% · ").arg(permille / 10) + TXT("осталось %1").arg(QStringLiteral("00:12")));
    }
    return shot(this);
}

void ShelfFlyout::selfPress(Do panel, bool frame)
{
    const auto click = [this](const QPoint& at) {
        for (const QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
        {
            QMouseEvent e(t, QPointF(at), mapToGlobal(QPointF(at)), Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(this, &e);
        }
    };
    click(tileRect(static_cast<int>(panel)).center());
    if (frame)
        for (const Opt& o : QList<Opt>(m_opts))
            if (o.what == What::Frame && o.i == 1)
                click(o.r.center());
    for (const Opt& o : QList<Opt>(m_opts))
        if (o.what == What::Go)
            click(o.r.center());
}

void ShelfFlyout::run(const Opt& o)
{
    switch (o.what)
    {
    case What::Format:
        m_pref.format = FileWork::formats(m_kind).value(o.i);
        savePref();
        break;
    case What::Rate:
        (FileWork::lossless(m_pref.format) ? m_pref.lossless : m_pref.lossy) = FileWork::rates(m_pref.format).value(o.i);
        savePref();
        break;
    case What::Frame:
        m_pref.frame = o.i == 1;
        savePref();
        break;
    case What::Size:
        m_pref.size = static_cast<FileWork::Pref::Size>(o.i);
        m_ownBad = false;
        savePref();
        break;
    case What::Go:
        if (m_busy || m_panel == Do::Open || sum().fit == 0 || (m_panel == Do::Shrink && m_pref.size == FileWork::Pref::Own && m_ownBad))
            return;
        savePref();
        emit start(job(), chosen());
        return;
    case What::Cancel: emit cancel(); return;
    default: return;
    }
    fit();
}

// Ползунок — тот же предел, только на глаз: доля самого большого из выбранных файлов
void ShelfFlyout::slide(int x)
{
    const QRect r = slideRect();
    const QFontMetrics fm(textFont(Theme::Scale::FontSmall));
    const int left = r.left() + fm.horizontalAdvance(TXT("Меньше")) + 12, right = r.right() - fm.horizontalAdvance(TXT("Лучше")) - 12;
    const qint64 size = biggest();
    if (size <= 0 || right <= left)
        return;
    const double mb = qBound(0.03, static_cast<double>(x - left) / (right - left), 0.95) * size / 1048576;
    m_pref.size = FileWork::Pref::Own;
    m_pref.ownMb = qMax(0.01, mb < 1 ? std::round(mb * 100) / 100 : mb < 10 ? std::round(mb * 10) / 10 : std::round(mb));
    m_ownBad = false;
    m_note.clear();
    m_own->clearFocus();
    fit();
}

// Как в окошке таймеров: фокус берём, только когда щёлкнули по полю
bool ShelfFlyout::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_own && e->type() == QEvent::FocusIn)
        QTimer::singleShot(0, m_own, &QLineEdit::selectAll);
    if (o == m_own && e->type() == QEvent::MouseButtonPress && !isActiveWindow())
    {
        const HWND h = reinterpret_cast<HWND>(winId());
        SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~WS_EX_NOACTIVATE);
        SetForegroundWindow(h);
        SetFocus(h);
        m_own->setFocus(Qt::MouseFocusReason);
    }
    return Flyout::eventFilter(o, e);
}

void ShelfFlyout::hover(const QPoint& pos)
{
    const int row = rowAt(pos), tile = tileAt(pos);
    const bool x = m_removable && row >= 0 && fileOf(row) >= 0 && crossRect(row - m_scroll).contains(pos);
    const Opt o = optAt(pos);
    if (row == m_hovRow && tile == m_hovTile && x == m_hovCross && o == m_hovOpt)
        return;
    m_hovOpt = o;
    m_hovRow = row;
    m_hovTile = tile;
    m_hovCross = x;
    setCursor(row >= 0 || o.what != What::None || (tile >= 0 && enabled(static_cast<Do>(tile))) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void ShelfFlyout::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_pressPos = e->position().toPoint();
    m_again = m_moving = false;
    hover(m_pressPos);
    m_pressRow = m_hovRow;
    m_pressTile = m_hovTile;
    m_pressCross = m_hovCross;
    m_pressOpt = m_hovOpt;
    if (m_pressOpt.what == What::Slider)
    {
        m_sliding = true;
        slide(m_pressPos.x());
    }
    if (m_pressRow >= 0 && !m_pressCross) // выбор сразу по нажатию: потом файл можно и потащить
    {
        const int fi = fileOf(m_pressRow);
        const QString path = fi < 0 ? QString() : m_files[fi].path;
        m_again = fi >= 0 && path == m_sel && !m_files[fi].missing;
        if (path != m_sel)
        {
            m_sel = path;
            if (!m_busy)
            {
                setNote({});
                pick();
            }
        }
    }
    update();
}

void ShelfFlyout::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    if (!(e->buttons() & Qt::LeftButton))
    {
        hover(pos);
        return;
    }
    if (m_sliding)
    {
        slide(pos.x());
        return;
    }
    if (!m_moving && (pos - m_pressPos).manhattanLength() < QApplication::startDragDistance())
        return;
    if (m_moving || m_pressRow < 0 || fileOf(m_pressRow) < 0) // не за файл — двигаем окошко; нажатие на кнопку при этом не считается
    {
        if (!m_moving)
        {
            m_moving = true;
            m_pressRow = m_pressTile = -1;
            m_pressCross = false;
            m_pressOpt = {};
            setCursor(Qt::SizeAllCursor);
            update();
        }
        moveTo(e->globalPosition().toPoint() - m_pressPos);
        return;
    }
    if (m_pressCross)
        return;
    const int fi = fileOf(std::exchange(m_pressRow, -1));
    if (fi >= 0 && fi < m_files.size() && !m_files[fi].missing)
        emit dragOut(m_files[fi].path);
}

void ShelfFlyout::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const int row = std::exchange(m_pressRow, -1), tile = std::exchange(m_pressTile, -1);
    const bool x = std::exchange(m_pressCross, false);
    const Opt opt = std::exchange(m_pressOpt, {});
    if (std::exchange(m_moving, false))
    {
        setCursor(Qt::ArrowCursor);
        m_hovRow = m_hovTile = -1;
        m_hovOpt = {};
        hover(e->position().toPoint());
        update();
        return;
    }
    if (std::exchange(m_sliding, false))
    {
        savePref();
        update();
        return;
    }
    hover(e->position().toPoint());
    update();
    if (opt.what != What::None)
    {
        if (opt == m_hovOpt)
            run(opt);
        return;
    }
    if (x && row == m_hovRow && m_hovCross && fileOf(row) < m_files.size())
        emit removed(m_files[fileOf(row)].path);
    else if (!x && row >= 0 && row == m_hovRow && std::exchange(m_again, false))
        emit act(Do::Reveal, {m_sel});
    else if (tile >= 0 && tile == m_hovTile && enabled(static_cast<Do>(tile)))
    {
        const Do d = static_cast<Do>(tile);
        if (d == Do::Convert || d == Do::Shrink)
            setPanel(d);
        else if (d == Do::Zip)
            emit start({FileWork::Act::Zip}, chosen());
        else
            emit act(d, chosen());
    }
}

void ShelfFlyout::mouseDoubleClickEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    hover(pos);
    if (e->button() == Qt::LeftButton && m_hovRow >= 0 && !m_hovCross && fileOf(m_hovRow) >= 0 && fileOf(m_hovRow) < m_files.size() && !m_files[fileOf(m_hovRow)].missing)
        emit act(Do::Reveal, {m_files[fileOf(m_hovRow)].path});
    else
        mousePressEvent(e); // два быстрых нажатия по плитке — это два нажатия
}

void ShelfFlyout::wheelEvent(QWheelEvent* e)
{
    const int was = m_scroll;
    if (e->angleDelta().y() != 0)
        m_scroll = qBound(0, m_scroll + (e->angleDelta().y() > 0 ? -1 : 1), total() - rows());
    if (was != m_scroll)
    {
        m_hovRow = -1;
        hover(e->position().toPoint());
        update();
    }
    e->accept();
}

void ShelfFlyout::leaveEvent(QEvent*)
{
    m_hovRow = m_hovTile = -1;
    m_hovCross = false;
    m_hovOpt = {};
    update();
}
