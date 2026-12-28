#include "ClipboardView.h"
#include "Lang.h"
#include "Glyphs.h"
#include "Demo.h"
#include "Skin.h"
#include "Theme.h"

#include <QContextMenuEvent>
#include <QFileInfo>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QWheelEvent>

namespace
{
    constexpr int kHeader = 40;
    constexpr int kTextRow = 54;
    constexpr int kImageRow = 84;

    // Подписи — шрифтом списка, как у виджетов
    QFont captionFont()
    {
        QFont f = Skin::current().font(Skin::Font::ListRow);
        f.setPixelSize(11);
        return f;
    }
}

ClipboardView::ClipboardView(QWidget* parent)
    : QWidget(parent), m_ticker(this, [this](double ms) {
          const bool more = m_glide.step(ms);
          m_scroll = m_glide.at();
          update();
          return more;
      })
{
    setMouseTracking(true);
}

void ClipboardView::reload()
{
    m_items = ClipboardStore::load();
    // Миниатюры картинок, которых в истории больше нет, — вон (меню «наготове» живёт неделями)
    QSet<QString> images;
    for (const auto& e : m_items)
        if (!e.image.isEmpty())
            images.insert(e.image);
    m_thumbs.removeIf([&images](const auto& it) { return !images.contains(it.key()); });
    // Для отрисовки хватает начала текста: длинные (до 20 000 символов) строки не меряем при каждой перерисовке
    m_previews.clear();
    for (const auto& e : m_items)
        m_previews.append(e.text.left(400));
    m_selected = m_items.isEmpty() ? -1 : 0;
    jumpScroll(0);
    m_hover = -1;
    update();
}

void ClipboardView::jumpScroll(int y)
{
    m_ticker.stop();
    m_scroll = y;
    m_glide.jump(y);
}

int ClipboardView::rowHeight(int i) const
{
    return m_items[i].type == ClipboardStore::Type::Image ? kImageRow : kTextRow;
}

QRect ClipboardView::rowRect(int i) const
{
    int y = kHeader - m_scroll;
    for (int k = 0; k < i; ++k)
        y += rowHeight(k) + 4;
    return QRect(Theme::ContentInsetX, y, qMin(width() - Theme::ContentInsetX - 8, 900), rowHeight(i));
}

QRect ClipboardView::clearRect() const
{
    const int w = qMin(width() - Theme::ContentInsetX - 8, 900);
    return QRect(Theme::ContentInsetX + w - 130, 6, 130, 26);
}

int ClipboardView::rowAt(const QPoint& pos) const
{
    if (pos.y() < kHeader)
        return -1;
    for (int i = 0; i < m_items.size(); ++i)
        if (const QRect r = rowRect(i); r.contains(pos) && (r.bottom() <= height() - 4 || r.top() <= kHeader))
            return i;
    return -1;
}

// Прокрутка — только по целым строкам: в покое m_scroll равен месту начала какой-то строки
int ClipboardView::rowTop(int i) const
{
    int y = 0;
    for (int k = 0; k < i; ++k)
        y += rowHeight(k) + 4;
    return y;
}

int ClipboardView::maxScroll() const
{
    const int room = height() - kHeader - 4, all = rowTop(int(m_items.size())) - 4;
    int i = 0;
    while (i + 1 < m_items.size() && all - rowTop(i) > room)
        ++i;
    return rowTop(i);
}

void ClipboardView::ensureVisible(int i)
{
    const int room = height() - kHeader - 4;
    m_scroll = qMin(m_glide.target, rowTop(i));
    for (int k = 0; k < i && rowTop(i) + rowHeight(i) - m_scroll > room; ++k)
        if (rowTop(k) >= m_scroll)
            m_scroll = rowTop(k + 1);
    jumpScroll(m_scroll);   // клавиши — точно и сразу
}

QPixmap ClipboardView::thumb(const ClipboardStore::Entry& e)
{
    if (const auto it = m_thumbs.constFind(e.image); it != m_thumbs.constEnd())
        return *it;
    const qreal dpr = devicePixelRatioF();
    const QImage img = Demo::active() ? Demo::clipboardImage(e.image) : QImage(ClipboardStore::dir() + QLatin1Char('/') + e.image);
    QPixmap pm;
    if (!img.isNull())
    {
        pm = QPixmap::fromImage(img.scaled(QSize(140, kImageRow - 16) * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        pm.setDevicePixelRatio(dpr);
    }
    m_thumbs.insert(e.image, pm);
    return pm;
}

void ClipboardView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const Skin& sk = Skin::current();
    sk.paintListTitle(p, QRect(Theme::ContentInsetX, 0, width() - Theme::ContentInsetX, kHeader - 6), TXT("Буфер обмена"));

    const QColor text = Theme::TextColor.color();
    const QColor sub = Theme::SubText.color();
    if (!m_items.isEmpty())
    {
        const QRect cr = clearRect();
        p.setFont(captionFont());
        p.setPen(m_clearHover ? text : sub);
        p.drawText(cr, Qt::AlignRight | Qt::AlignVCenter, TXT("Очистить историю"));
    }
    else
    {
        p.setFont(sk.font(Skin::Font::ListRow));
        p.setPen(sub);
        p.drawText(rect().adjusted(0, kHeader, 0, 0), Qt::AlignCenter,
                   TXT("Пока пусто.\nСкопируйте текст, картинку или файлы — они появятся здесь."));
        return;
    }

    p.setClipRect(QRect(0, kHeader, width(), height() - kHeader));
    const QFont rowFont = sk.font(Skin::Font::ListRow);
    const QFont meta = captionFont();
    const QFontMetrics fm(rowFont);
    for (int i = 0; i < m_items.size(); ++i)
    {
        const QRect r = rowRect(i);
        // В покое — только целые записи: нижняя не режется пополам. Пока едет, видны и части, у цели нижняя гаснет
        const bool cut = r.bottom() > height() - 4 && r.top() > kHeader;
        if (m_ticker.active())
        {
            if (r.bottom() < kHeader || r.top() >= height())
                continue;
            p.setOpacity(cut ? std::min(1.0, std::abs(m_glide.target - m_glide.pos) / 24.0) : 1.0);
        }
        else if (r.top() < kHeader || cut)
            continue;
        const ClipboardStore::Entry& e = m_items[i];
        const bool hot = i == m_hover, sel = i == m_selected;
        p.setPen(Qt::NoPen);
        p.setBrush(hot || sel ? Theme::TilePressed.color() : Theme::TileBg.color());
        p.drawRoundedRect(QRectF(r), Theme::TileRadius, Theme::TileRadius);
        if (sel)
        {
            // Выбранная строка — тонкая акцентная полоска слева
            p.setBrush(Theme::Accent.color());
            p.drawRoundedRect(QRectF(r.left(), r.top() + 8, 3, r.height() - 16), 1.5, 1.5);
        }

        // Справа: время и булавка
        const QRect metaR(r.right() - 90, r.top() + 8, 80, 16);
        p.setFont(meta);
        p.setPen(sub);
        p.drawText(metaR, Qt::AlignRight | Qt::AlignVCenter, ClipboardStore::describeAge(e.time));
        if (e.pinned)
        {
            p.setPen(Theme::Accent.color());
            p.drawText(QRect(r.right() - 90, r.bottom() - 22, 80, 16), Qt::AlignRight | Qt::AlignVCenter, TXT("закреплено"));
        }

        const QRect body(r.left() + 14, r.top() + 6, r.width() - 14 - 100, r.height() - 12);
        p.setFont(rowFont);
        p.setPen(text);
        switch (e.type)
        {
        case ClipboardStore::Type::Text:
        {
            // Две строки текста, переносы и табы — пробелами
            QString t = m_previews.value(i);
            t.replace(QLatin1Char('\t'), QLatin1Char(' '));
            const QStringList lines = t.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            const QString l1 = lines.value(0).trimmed();
            QString l2 = lines.size() > 1 ? lines.mid(1).join(QLatin1Char(' ')).simplified() : QString();
            if (l2.isEmpty() && fm.horizontalAdvance(l1) > body.width())
            {
                // Одна длинная строка — переносим на вторую
                Skin::drawLabel(p, body, l1, rowFont, text, 2, Qt::AlignLeft | Qt::AlignVCenter);
                break;
            }
            // Одна строка — по центру записи, две — друг под другом
            const QRect firstLine = l2.isEmpty() ? body : QRect(body.x(), body.y() + 2, body.width(), body.height() / 2);
            p.drawText(firstLine, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(l1, Qt::ElideRight, body.width()));
            if (!l2.isEmpty())
            {
                p.setPen(sub);
                p.drawText(QRect(body.x(), body.center().y(), body.width(), body.height() / 2), Qt::AlignLeft | Qt::AlignVCenter,
                           fm.elidedText(l2, Qt::ElideRight, body.width()));
            }
            break;
        }
        case ClipboardStore::Type::Image:
        {
            const QPixmap pm = thumb(e);
            QRect tr(body.x(), r.top() + 8, 1, r.height() - 16);
            if (!pm.isNull())
            {
                tr.setWidth(int(pm.width() / pm.devicePixelRatio()));
                tr.setHeight(int(pm.height() / pm.devicePixelRatio()));
                tr.moveTop(r.center().y() - tr.height() / 2);
                QPainterPath clip;
                clip.addRoundedRect(QRectF(tr), 4, 4);
                p.save();
                p.setClipPath(clip, Qt::IntersectClip);
                p.drawPixmap(tr, pm);
                p.restore();
            }
            p.setFont(rowFont);
            p.setPen(text);
            p.drawText(QRect(tr.right() + 14, r.top(), body.right() - tr.right() - 14, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                       TXT("Картинка  %1×%2").arg(e.size.width()).arg(e.size.height()));
            break;
        }
        case ClipboardStore::Type::Files:
        {
            const QRectF g(body.x(), r.center().y() - 10, 20, 20);
            Glyphs::draw(p, Glyphs::Kind::Folder, g, sub, Theme::PanelBg.color());
            const QRect tr(body.x() + 30, body.y(), body.width() - 30, body.height());
            p.setFont(rowFont);
            p.setPen(text);
            p.drawText(QRect(tr.x(), tr.y() + 2, tr.width(), tr.height() / 2), Qt::AlignLeft | Qt::AlignVCenter,
                       fm.elidedText(ClipboardStore::filesTitle(e),
                                     Qt::ElideRight, tr.width()));
            p.setPen(sub);
            p.drawText(QRect(tr.x(), tr.center().y(), tr.width(), tr.height() / 2), Qt::AlignLeft | Qt::AlignVCenter,
                       fm.elidedText(QFileInfo(e.files.value(0)).absolutePath(), Qt::ElideMiddle, tr.width()));
            break;
        }
        }
    }
}

void ClipboardView::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    const int h = rowAt(pos);
    const bool clearHot = !m_items.isEmpty() && clearRect().contains(pos);
    if (h != m_hover || clearHot != m_clearHover)
    {
        m_hover = h;
        m_clearHover = clearHot;
        setCursor(h >= 0 || clearHot ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void ClipboardView::leaveEvent(QEvent*)
{
    m_hover = -1;
    m_clearHover = false;
    update();
}

void ClipboardView::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint pos = e->position().toPoint();
    if (!m_items.isEmpty() && clearRect().contains(pos))
    {
        ClipboardStore::clearUnpinned();
        reload();
        return;
    }
    const int i = rowAt(pos);
    if (i >= 0)
        emit pasteRequested(m_items[i]);
}

void ClipboardView::wheelEvent(QWheelEvent* e)
{
    const int delta = e->angleDelta().y();
    // Крутнули обратно, пока едет, — считаем от того места, где сейчас
    const bool back = (m_glide.target - m_glide.pos) * delta > 0;
    if (back)
        m_wheel = 0;
    m_wheel += delta;
    const int steps = m_wheel / 120;
    m_wheel %= 120;
    if (!steps)
        return;
    const int from = back ? m_scroll : m_glide.target;
    int first = 0;
    if (steps > 0)   // вверх: от первой строки не выше from
        while (first + 1 < m_items.size() && rowTop(first) < from)
            ++first;
    else             // вниз: от последней строки не ниже from
        while (first + 1 < m_items.size() && rowTop(first + 1) <= from)
            ++first;
    first = std::clamp(first - steps, 0, qMax(0, int(m_items.size()) - 1));
    const int to = qMin(rowTop(first), maxScroll());
    if (!Theme::motion())
        jumpScroll(to);
    else
    {
        m_glide.target = to;
        if (m_glide.moving())
            m_ticker.kick();
    }
    update();
}

void ClipboardView::moveSelection(int dy)
{
    if (m_items.isEmpty())
        return;
    m_selected = std::clamp(m_selected + dy, 0, int(m_items.size()) - 1);
    ensureVisible(m_selected);
    update();
}

void ClipboardView::activateSelected()
{
    if (m_selected >= 0 && m_selected < m_items.size())
        emit pasteRequested(m_items[m_selected]);
}

void ClipboardView::contextMenuEvent(QContextMenuEvent* e)
{
    const int i = rowAt(e->pos());
    if (i < 0)
        return;
    const ClipboardStore::Entry entry = m_items[i];   // пока открыто меню, список могли перечитать
    emit busyChanged(true);
    const Chosen chosen = execEntryMenu(this, entry, e->globalPos());
    emit busyChanged(false);
    if (chosen == Chosen::Paste)
        emit pasteRequested(entry);
    else if (chosen == Chosen::Changed)
        reload();
}

ClipboardView::Chosen ClipboardView::execEntryMenu(QWidget* parent, const ClipboardStore::Entry& entry, const QPoint& global)
{
    QMenu menu(parent);
    QAction* paste = menu.addAction(TXT("Вставить"));
    QAction* copy = menu.addAction(TXT("Только скопировать"));
    QAction* pin = menu.addAction(entry.pinned ? TXT("Открепить") : TXT("Закрепить"));
    menu.addSeparator();
    QAction* del = menu.addAction(TXT("Удалить"));
    const QAction* chosen = menu.exec(global);
    if (chosen == paste)
        return Chosen::Paste;
    if (chosen == copy)
        return ClipboardStore::putToClipboard(entry) ? Chosen::Copied : Chosen::Nothing;
    if (chosen == pin)
    {
        ClipboardStore::togglePin(entry);
        return Chosen::Changed;
    }
    if (chosen == del)
    {
        ClipboardStore::remove(entry);
        return Chosen::Changed;
    }
    return Chosen::Nothing;
}
