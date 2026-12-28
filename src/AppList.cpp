#include "AppList.h"
#include "Commands.h"
#include "OpenWindows.h"
#include "FileSearch.h"
#include "Lang.h"
#include "Glyphs.h"
#include "IconCache.h"
#include "RecentProjects.h"
#include "Shell.h"
#include "Skin.h"
#include "Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QHelpEvent>
#include <QMenu>
#include "Settings.h"
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <climits>

namespace
{
    constexpr int kBestH = 56;   // высота крупной строки «лучшего совпадения»

    QString letterOf(const QString& name)
    {
        const QChar c = name.isEmpty() ? QChar() : name.at(0).toUpper();
        return c.isLetter() ? QString(c) : QStringLiteral("#");
    }
}

AppList::AppList(IconCache* icons, QWidget* parent)
    : QWidget(parent), m_icons(icons), m_ticker(this, [this](double ms) {
          const bool more = m_glide.step(ms);
          m_scroll = m_glide.at();
          rehover();
          update();
          return more;
      })
{
    setMouseTracking(true);
    m_font = font();
    m_font.setPixelSize(Theme::ListFontPx);
    m_headerFont = m_font;
    m_headerFont.setBold(true);
    connect(m_icons, &IconCache::changed, this, qOverload<>(&QWidget::update));
}

void AppList::setItems(QList<Item> items, bool letterHeaders, const QString& title,
                       const QList<QPair<int, QString>>& sections, const QStringList& highlight,
                       int best, const QString& bestSub, bool wide, int plainFrom)
{
    m_plainFrom = plainFrom;
    m_items = std::move(items);
    m_best = best;
    m_bestSub = bestSub;
    m_wide = wide;
    m_letters = letterHeaders;
    m_title = title;
    m_sections = sections;
    m_highlight = highlight;
    m_scroll = 0;
    m_glide.jump(0);
    m_links = m_fileFirst = -1;
    m_files.clear();
    m_hover = m_pressed = -1;
    m_selected = m_items.isEmpty() ? -1 : 0;
    relayout();
    update();
    emit selectionChanged(m_selected);
}

void AppList::updateItems(QList<Item> items, const QList<QPair<int, QString>>& sections, const QStringList& highlight,
                          int best, const QString& bestSub, int select)
{
    const Item was = m_items.value(m_selected);
    const QString pressed = m_pressed >= 0 && m_pressed < m_rows.size() ? m_items.value(m_rows[m_pressed].item).path : QString();
    const int target = m_glide.target;
    if (Commands::is(was.path)) // команда уже спрашивает подтверждение — вопрос не стираем
        for (Item& it : items)
            if (it.path == was.path)
                it = was;
    m_items = std::move(items);
    m_sections = sections;
    m_highlight = highlight;
    m_best = best;
    m_bestSub = bestSub;
    m_pressed = -1;
    relayout();
    m_selected = m_items.isEmpty() ? -1 : std::clamp(select, 0, int(m_items.size()) - 1);
    for (int i = 0; !pressed.isEmpty() && i < m_rows.size(); ++i)
        if (m_rows[i].item >= 0 && m_items[m_rows[i].item].path == pressed)
        {
            m_pressed = i;
            break;
        }
    if (target != m_scroll)
        scrollAnimated(target);
    rehover();
    update();
    const Item now = m_items.value(m_selected);
    if (now.path != was.path || now.name != was.name)
        emit selectionChanged(m_selected);
}

void AppList::setFiles(int first, const QList<FileRow>& rows, const QString& needle)
{
    m_fileFirst = rows.isEmpty() ? -1 : first;
    m_files = rows;
    m_needle = needle;
    update();
}

void AppList::relayout()
{
    m_rows.clear();
    m_hover = -1;              // номера строк меняются — старой подсветке не за что держаться
    m_hoverFade.clear();
    m_colW = m_single ? qMax(120, width()) : m_wide ? qBound(Theme::ListColumnWidth, 560, qMax(Theme::ListColumnWidth, width() - 12)) : Theme::ListColumnWidth;
    const int top = m_title.isEmpty() ? 0 : Theme::ListTitle;
    const int areaH = m_single ? INT_MAX / 2 : qMax(Theme::ListRow, height() - top); // одна колонка — без переносов
    int x = 0, y = 0;
    QString lastLetter;

    auto place = [&](Row row, int h) {
        if (y + h > areaH && y > 0)
        {
            x += m_colW;
            y = 0;
        }
        row.rect = QRect(x, top + y, m_colW - 12, h);
        m_rows.append(row);
        y += h;
    };

    int nextSection = 0;
    for (int i = 0; i < m_items.size(); ++i)
    {
        while (nextSection < m_sections.size() && m_sections[nextSection].first == i)
        {
            if (y + Theme::ListHeader + (i == m_best ? kBestH : Theme::ListRow) > areaH && y > 0)
            {
                x += m_colW;
                y = 0;
            }
            place({-2, m_sections[nextSection].second, {}}, Theme::ListHeader); // -2 — заголовок раздела
            ++nextSection;
        }
        if (m_letters && (m_sections.isEmpty() || i >= m_sections.last().first) && (m_plainFrom < 0 || i < m_plainFrom)) // у «Недавно установленных» и «Скрытых» букв нет
        {
            const QString l = letterOf(m_items[i].name);
            if (l != lastLetter)
            {
                lastLetter = l;
                // Буква не должна остаться последней строкой колонки без элементов под ней.
                if (y + Theme::ListHeader + Theme::ListRow > areaH && y > 0)
                {
                    x += m_colW;
                    y = 0;
                }
                place({-1, l, {}}, Theme::ListHeader);
            }
        }
        place({i, {}, {}}, i == m_best ? kBestH : Theme::ListRow);
    }
    m_contentW = m_rows.isEmpty() ? 0 : x + m_colW;
    m_contentH = m_rows.isEmpty() ? 0 : m_rows.last().rect.bottom() + 1;
    setScroll(m_scroll);
}

void AppList::setSingleColumn(bool on)
{
    if (m_single == on)
        return;
    m_single = on;
    m_scroll = 0;
    m_glide.jump(0);
    relayout();
    update();
}

void AppList::setLinks(int first, const QString& key)
{
    m_links = first;
    m_linkKey = key;
    update();
}

int AppList::maxScroll() const
{
    return qMax(0, m_single ? m_contentH - height() : m_contentW - width());
}

void AppList::resizeEvent(QResizeEvent*)
{
    relayout();
}

void AppList::setScroll(int x)
{
    m_scroll = std::clamp(x, 0, maxScroll());
    m_glide.jump(m_scroll);
    m_ticker.stop();
    update();
}

void AppList::scrollAnimated(int x)
{
    if (!Theme::motion())
    {
        setScroll(x);
        rehover();
        return;
    }
    m_glide.target = std::clamp(x, 0, maxScroll());
    if (m_glide.moving())
        m_ticker.kick();
}

int AppList::rowAt(const QPoint& view) const
{
    const QPoint cp = view + offset();
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows[i].item >= 0 && m_rows[i].rect.contains(cp))
            return i;
    return -1;
}

int AppList::rowOfItem(int item) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows[i].item == item)
            return i;
    return -1;
}

void AppList::ensureVisible(int item)
{
    const int r = rowOfItem(item);
    if (r < 0)
        return;
    const QRect rr = m_rows[r].rect;
    if (m_single)
    {
        const int head = item == 0 ? rr.top() : Theme::ListHeader; // у первого — вместе с заголовком раздела
        if (rr.top() - head < m_glide.target)
            scrollAnimated(rr.top() - head);
        else if (rr.bottom() + 1 > m_glide.target + height())
            scrollAnimated(rr.bottom() + 1 - height());
        return;
    }
    if (rr.left() < m_glide.target)
        scrollAnimated(rr.left());
    else if (rr.right() > m_glide.target + width())
        scrollAnimated(rr.right() - width() + 12);
}

void AppList::selectItem(int item)
{
    if (item < 0 || item >= m_items.size())
        return;
    const bool changed = item != m_selected;
    m_selected = item;
    ensureVisible(item);
    update();
    if (changed)
        emit selectionChanged(m_selected);
}

void AppList::moveSelection(int dx, int dy)
{
    if (m_items.isEmpty())
        return;
    const int before = m_selected;
    if (m_selected < 0)
        m_selected = 0;
    else if (dy != 0)
        m_selected = std::clamp(m_selected + dy, 0, int(m_items.size()) - 1);
    else if (dx != 0 && !m_single)
    {
        // Влево/вправо — в соседнюю колонку, на ту же высоту.
        const int r = rowOfItem(m_selected);
        const QRect cur = m_rows[r].rect;
        int best = -1, bestDist = INT_MAX;
        for (const Row& row : m_rows)
        {
            if (row.item < 0 || row.rect.x() != cur.x() + dx * m_colW)
                continue;
            const int dist = qAbs(row.rect.center().y() - cur.center().y());
            if (dist < bestDist)
            {
                bestDist = dist;
                best = row.item;
            }
        }
        if (best >= 0)
            m_selected = best;
    }
    ensureVisible(m_selected);
    update();
    if (m_selected != before)
        emit selectionChanged(m_selected);
}

void AppList::activateSelected()
{
    if (m_selected < 0 || m_selected >= m_items.size())
        return;
    if (!Commands::confirmed(m_items[m_selected].path))
    {
        m_items[m_selected].name = Commands::askText(m_items[m_selected].path); // то же место, второе нажатие выполнит
        update();
        return;
    }
    launch(Item(m_items[m_selected]));
}

void AppList::launch(const Item& item, bool admin)
{
    if (Commands::runsInMenu(item.path))
    {
        emit menuCommand(item.path);
        return;
    }
    bool gone = false;
    if (WinShell::launch(item, admin, &gone))
        emit launched();
    else if (gone)
        emit notFound(item.name);
}

bool AppList::menuForSelected()
{
    const int r = rowOfItem(m_selected);
    if (r < 0 || Commands::is(m_items[m_selected].path) || OpenWindows::is(m_items[m_selected].path))
        return false;
    itemMenu(m_selected, mapToGlobal(m_rows[r].rect.translated(offset() * -1).center()));
    return true;
}

void AppList::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const Skin& skin = Skin::current();
    const int top = m_title.isEmpty() ? 0 : Theme::ListTitle;
    // Заголовок не листается
    if (!m_title.isEmpty())
        skin.paintListTitle(p, QRect(4, 0, width() - 8, Theme::ListTitle - 6), m_title);

    if (m_items.isEmpty())
    {
        p.setFont(skin.font(Skin::Font::ListRow));
        p.setPen(Theme::SubText.color());
        p.drawText(QRect(8, top, width() - 8, Theme::ListRow), Qt::AlignLeft | Qt::AlignVCenter, TXT("Ничего не найдено"));
        return;
    }

    p.setClipRect(QRect(0, top, width(), height() - top));
    p.translate(-offset());
    const QRect seen = rect().translated(offset());
    const qreal dpr = devicePixelRatioF();
    const IconPainter icon = [this, dpr](QPainter& pp, const Item& it, const QRect& ir) {
        const QPixmap pm = m_icons->getFitted(it, ir.width(), dpr);
        if (!pm.isNull())
            pp.drawPixmap(ir, pm);
    };

    for (int i = 0; i < m_rows.size(); ++i)
    {
        const Row& row = m_rows[i];
        if (!row.rect.intersects(seen))
            continue;
        if (row.item < 0)
        {
            skin.paintListSection(p, row.rect, row.letter, row.item == -1); // -1 — буква, -2 — раздел поиска
            continue;
        }
        ListRowPaint lr;
        lr.r = row.rect;
        lr.item = &m_items[row.item];
        lr.highlight = m_highlight;
        lr.hover = m_hoverFade.at(i);
        lr.selected = (row.item == m_selected);
        lr.pressed = (i == m_pressed);
        lr.icon = icon;
        lr.large = (row.item == m_best);
        if (lr.large)
            lr.sub = m_bestSub;
        if (Commands::is(lr.item->path))
            lr.icon = [](QPainter& pp, const Item& it, const QRect& ir) {
                Commands::paintIcon(pp, it.path, QRectF(ir).adjusted(1, 1, -1, -1), Theme::TextColor.color(), Theme::Surface::window());
            };
        const bool link = m_links >= 0 && row.item >= m_links;
        if (link)
            lr.icon = [](QPainter& pp, const Item& it, const QRect& ir) {
                const QRectF box = QRectF(ir).adjusted(3, 3, -3, -3);
                const QColor ink = Theme::TextColor.color();
                if (it.path.startsWith(QStringLiteral("search-ms:")))
                {
                    Glyphs::draw(pp, Glyphs::Kind::Folder, box, ink, Theme::Surface::window());
                    return;
                }
                pp.save();
                pp.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
                pp.setBrush(Qt::NoBrush);
                const qreal s = box.width();
                pp.drawEllipse(QPointF(box.x() + s * 0.42, box.y() + s * 0.42), s * 0.32, s * 0.32);
                pp.drawLine(QPointF(box.x() + s * 0.66, box.y() + s * 0.66), QPointF(box.x() + s * 0.94, box.y() + s * 0.94));
                pp.restore();
            };
        // Найденный файл: значок по типу, имя (длинное — без середины, чтобы видеть расширение) и мелко папка справа
        Item shown;
        QString folder;
        QRect folderRect;
        QFont small = skin.font(Skin::Font::Meta);
        small.setPixelSize(Theme::Scale::FontCaption);
        if (isFile(row.item))
        {
            const FileRow& file = m_files[row.item - m_fileFirst];
            shown = *lr.item;
            QFont bold = skin.font(Skin::Font::ListRow);
            bold.setWeight(QFont::Bold);
            const QFontMetrics nm(bold), sm(small);
            const int room = row.rect.width() - Theme::ListIcon - 44;
            const int nameW = nm.horizontalAdvance(shown.name) + 4, dirW = sm.horizontalAdvance(file.folder) + 4; // запас: впритык — уже обрезает
            // Папке — что осталось от имени, но не меньше трети строки (если самой столько нужно)
            const int folderW = qMin(dirW, qMax(room - nameW - 16, qMin(dirW, room / 3)));
            const int nameRoom = room - folderW - 16;
            shown.name = nm.elidedText(shown.name, Qt::ElideMiddle, nameRoom);
            folder = sm.elidedText(file.folder, Qt::ElideMiddle, folderW);
            folderRect = QRect(row.rect.right() - 8 - folderW, row.rect.y(), folderW, row.rect.height());
            lr.item = &shown;
            lr.highlight = {m_needle};
            const bool dir = file.dir;
            lr.icon = [dir, dpr](QPainter& pp, const Item& it, const QRect& ir) {
                const QPixmap pm = FileSearch::typeIcon(it.path, dir, ir.width(), dpr);
                if (!pm.isNull())
                    pp.drawPixmap(ir, pm);
            };
        }
        skin.paintListRow(p, lr);
        if (!folderRect.isEmpty())
        {
            p.setFont(small);
            p.setPen(Theme::metaText());
            p.drawText(folderRect, Qt::AlignRight | Qt::AlignVCenter, folder);
        }
        if (link && row.item == m_links && !m_linkKey.isEmpty())
        {
            QFont f = skin.font(Skin::Font::Meta);
            f.setPixelSize(11);
            p.setFont(f);
            const int w = QFontMetrics(f).horizontalAdvance(m_linkKey) + 12;
            const QRect key(row.rect.right() - w - 8, row.rect.center().y() - 9, w, 18);
            QColor line = Theme::TextColor.color();
            line.setAlphaF(0.22f);
            p.setPen(QPen(line, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(key).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            p.setPen(Theme::metaText());
            p.drawText(key, Qt::AlignCenter, m_linkKey);
        }
    }

    p.resetTransform();
    p.setClipping(false);
    if (const QRect r = barHandle(); !r.isEmpty())
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::ScrollHandle.color());
        const qreal round = qMin(r.width(), r.height()) / 2.0;
        p.drawRoundedRect(r, round, round);
    }
}

QRect AppList::barHandle() const
{
    const int t = m_barDrag || m_barHot ? 6 : 4;
    if (maxScroll() <= 0)
        return {};
    if (m_single && m_contentH > height())
    {
        const int h = qMax(30, height() * height() / m_contentH);
        return QRect(width() - t, m_scroll * (height() - h) / maxScroll(), t, h);
    }
    if (!m_single && m_contentW > width())
    {
        const int w = qMax(30, width() * width() / m_contentW);
        return QRect(m_scroll * (width() - w) / maxScroll(), height() - t, w, t);
    }
    return {};
}

bool AppList::onBar(const QPoint& pos) const
{
    const QRect r = barHandle();
    if (r.isEmpty())
        return false;
    return m_single ? pos.x() >= width() - 8 && pos.y() >= r.top() && pos.y() <= r.bottom()
                    : pos.y() >= height() - 8 && pos.x() >= r.left() && pos.x() <= r.right();
}

void AppList::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint bp = e->position().toPoint();
    if (m_barDrag)
    {
        const QRect r = barHandle();
        const int room = m_single ? height() - r.height() : width() - r.width();
        if (room > 0)
            setScroll(((m_single ? bp.y() : bp.x()) - m_barGrab) * maxScroll() / room);
        return;
    }
    if (const bool hot = !e->buttons() && onBar(bp); hot != m_barHot)
    {
        m_barHot = hot;
        update();
    }
    // Потянули нажатую строку — перетаскивание в группу плиток.
    if ((e->buttons() & Qt::LeftButton) && m_pressed >= 0
        && (e->position().toPoint() - m_pressPos).manhattanLength() >= QApplication::startDragDistance())
    {
        const Item item = m_items[m_rows[m_pressed].item];
        m_pressed = -1;
        update();
        if (Commands::is(item.path) || OpenWindows::is(item.path))
            return;   // команда — не ярлык
        emit dragRequested(item);
        return;
    }
    m_mouse = e->position().toPoint();
    m_mouseIn = true;
    setHover(rowAt(m_mouse));
}

void AppList::setHover(int row)
{
    if (row == m_hover)
        return;
    m_hover = row;
    setCursor(row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    m_hoverFade.set(row);
}

void AppList::rehover()
{
    if (m_mouseIn)
        setHover(rowAt(m_mouse));
}

void AppList::repaintRow(int row)
{
    if (row >= 0 && row < m_rows.size())
        update(m_rows[row].rect.translated(-offset()).adjusted(-2, -2, 2, 2));
}

void AppList::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    m_mouseIn = false;
    m_hover = m_pressed = -1;
    m_hoverFade.clear();
}

void AppList::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
    {
        if (const QPoint bp = e->position().toPoint(); onBar(bp))
        {
            m_barDrag = true;
            m_barGrab = m_single ? bp.y() - barHandle().top() : bp.x() - barHandle().left();
            update();
            return;
        }
        m_pressed = rowAt(e->position().toPoint());
        m_pressPos = e->position().toPoint();
        update();
    }
}

void AppList::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (std::exchange(m_barDrag, false))
    {
        update();
        return;
    }
    const int r = rowAt(e->position().toPoint());
    const bool click = (r >= 0 && r == m_pressed);
    m_pressed = -1;
    update();
    if (click)
    {
        m_selected = m_rows[r].item;
        activateSelected();
    }
}

void AppList::leaveEvent(QEvent*)
{
    m_barHot = false;
    m_mouseIn = false;
    m_pressed = -1;
    setHover(-1);
    update();
}

void AppList::wheelEvent(QWheelEvent* e)
{
    const QPoint px = e->pixelDelta();
    const QPoint ang = e->angleDelta();
    const int d = !px.isNull() ? (px.y() + px.x()) : (ang.y() + ang.x()) * (m_single ? Theme::ListRow * 3 : m_colW) / (m_single ? 120 : 240);
    m_mouse = e->position().toPoint();
    m_mouseIn = true;
    Glide to = m_glide;
    to.push(-d, maxScroll());   // быстрое вращение складывается, обратное — сразу
    scrollAnimated(to.target);
    e->accept();
}

bool AppList::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        auto* he = static_cast<QHelpEvent*>(e);
        const int r = rowAt(he->pos());
        if (r >= 0)
        {
            const Item& it = m_items[m_rows[r].item];
            QString tip = WinShell::isLocalFile(it.path) ? it.name + QLatin1Char('\n') + QDir::toNativeSeparators(it.path)
                                                         : it.name;
            if (it.path.startsWith(QStringLiteral("calc:")))
                tip = TXT("Enter или клик — скопировать результат");
            else if (it.path.startsWith(QStringLiteral("timer:")) || Commands::is(it.path))
                tip = it.name;
            QToolTip::showText(he->globalPos(), tip, this);
        }
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

void AppList::contextMenuEvent(QContextMenuEvent* e)
{
    const int r = rowAt(e->pos());
    if (r >= 0 && !Commands::is(m_items[m_rows[r].item].path) && !OpenWindows::is(m_items[m_rows[r].item].path))
        itemMenu(m_rows[r].item, e->globalPos());
}

void AppList::addPinMenu(QMenu& menu)
{
    auto& groups = Config::instance().groups();
    QMenu* pin = menu.addMenu(TXT("Закрепить в группе"));
    // Данные пункта: (группа, вкладка); блоки свободных ярлыков безымянные — для них один общий пункт
    for (int g = 0; g < groups.size(); ++g)
    {
        if (groups[g].loose)
            continue;
        const auto title = [&](int t) { return groups[g].tabs[t].title.isEmpty() ? TXT("Без названия") : groups[g].tabs[t].title; };
        for (int t = 0; t < groups[g].tabs.size(); ++t)
            pin->addAction(t ? title(0) + QStringLiteral(" › ") + title(t) : title(0))->setData(QPoint(g, t));
    }
    if (!pin->isEmpty())
        pin->addSeparator();
    pin->addAction(TXT("Новая группа"))->setData(QPoint(-1, 0));
    pin->addAction(TXT("Отдельной плиткой"))->setData(QPoint(-2, 0));
}

void AppList::fileMenu(int index, const QPoint& globalPos)
{
    emit busyChanged(true);
    const Item item = m_items[index]; // пока меню открыто, список может обновиться
    static const QStringList programs{QStringLiteral(".exe"), QStringLiteral(".bat"), QStringLiteral(".cmd"), QStringLiteral(".msi")};
    const bool program = !m_files[index - m_fileFirst].dir
                         && std::any_of(programs.begin(), programs.end(),
                                        [&item](const QString& x) { return item.path.endsWith(x, Qt::CaseInsensitive); });

    QMenu menu(this);
    QAction* open = menu.addAction(TXT("Открыть"));
    QAction* admin = program ? menu.addAction(TXT("Запуск от имени администратора")) : nullptr;
    QAction* where = menu.addAction(TXT("Показать в Проводнике"));
    QAction* copy = menu.addAction(TXT("Копировать путь"));
    menu.addSeparator();
    addPinMenu(menu);

    QAction* chosen = menu.exec(globalPos);
    emit busyChanged(false);
    if (!chosen)
        return;
    if (chosen == open || chosen == admin)
        launch(item, chosen == admin);
    else if (chosen == where)
    {
        if (!WinShell::testRun(item.path))
            WinShell::showInFolder(item.path);
        emit launched();
    }
    else if (chosen == copy)
    {
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(item.path));
        emit launched();
    }
    else if (chosen->data().isValid())
    {
        const QPoint to = chosen->data().toPoint();
        emit pinRequested(item, to.x(), to.y());
    }
}

void AppList::itemMenu(int index, const QPoint& globalPos)
{
    if (isFile(index))
    {
        fileMenu(index, globalPos);
        return;
    }
    emit busyChanged(true);
    const Item item = m_items[index];

    QMenu menu(this);
    const RecentProjects::MenuEntries projects = RecentProjects::addToMenu(menu, item);
    QAction* open = menu.addAction(TXT("Открыть"));
    QAction* admin = menu.addAction(TXT("Запуск от имени администратора"));
    const QString whereFile = WinShell::fileLocation(item);
    QAction* where = !whereFile.isEmpty() ? menu.addAction(TXT("Открыть расположение файла")) : nullptr;
    menu.addSeparator();
    addPinMenu(menu);
    // Удаляет сама Windows: открываем её список установленных программ
    const bool program = item.path.startsWith(QLatin1String("shell:"), Qt::CaseInsensitive) || item.path.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)
                         || item.path.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive);
    QAction *uninstall = nullptr, *hide = nullptr, *unhide = nullptr;
    // Скрытая находится поиском — там её и возвращают
    if (Settings::get().appHidden(item.path))
        unhide = menu.addAction(TXT("Вернуть во «Все программы»"));
    else if (m_letters)
        hide = menu.addAction(TXT("Скрыть из этого списка"));
    if (program)
    {
        menu.addSeparator();
        uninstall = menu.addAction(TXT("Удалить программу…"));
    }

    QAction* chosen = menu.exec(globalPos);
    emit busyChanged(false);
    if (!chosen)
        return;
    if (chosen == hide || chosen == unhide)
    {
        emit hideRequested(item, chosen == hide);
        return;
    }
    if (chosen == uninstall)
    {
        WinShell::open(QStringLiteral("ms-settings:appsfeatures"));
        emit launched();
        return;
    }
    if (RecentProjects::openChosen(projects, chosen))
    {
        emit launched();
        return;
    }

    if (chosen == open || chosen == admin)
        launch(item, chosen == admin);
    else if (chosen == where)
    {
        WinShell::showInFolder(whereFile);
        emit launched();
    }
    else if (chosen->data().isValid())
    {
        const QPoint to = chosen->data().toPoint();
        emit pinRequested(item, to.x(), to.y());
    }
}
