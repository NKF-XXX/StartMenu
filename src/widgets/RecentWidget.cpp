#include "RecentWidget.h"
#include "FileActions.h"
#include "PathCheck.h"
#include "RecentLinks.h"
#include "../Lang.h"
#include "../Skin.h"
#include "../Theme.h"
#include "../Glyphs.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDrag>
#include <QMimeData>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QMouseEvent>
#include <QCoreApplication>
#include <QPainter>
#include <QPointer>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QWheelEvent>
#include <algorithm>

namespace
{
constexpr int Pad = 12;
constexpr int RowH = 40, RowMax = 72;
constexpr int IconSz = 24;
constexpr int IconGap = 10;
constexpr int TabH = 28;
constexpr int GripReserve = 14;   // снизу место под уголок растягивания
constexpr int MaxFiles = 200;
constexpr int MaxShown = 30;

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}

QString whenText(const QDateTime& t)
{
    const QDate d = t.date(), today = QDate::currentDate();
    if (d == today)
        return TXT("сегодня");
    if (d == today.addDays(-1))
        return TXT("вчера");
    return Lang::locale().toString(d, QStringLiteral("d MMM yyyy"));
}
}

RecentWidget::RecentWidget(QWidget* owner)
    : WidgetBase(owner)
{
    setMouseTracking(true);
    m_timer.setInterval(20000);
    connect(&m_timer, &QTimer::timeout, this, &RecentWidget::reload);
    buildFolders();
    resize(defaultSize());
}

QString RecentWidget::widgetTitle()
{
    return TXT("Недавние файлы и папки");
}

void RecentWidget::buildFolders()
{
    struct Def
    {
        QStandardPaths::StandardLocation loc;
        QString name;
    };
    const Def defs[] = {
        {QStandardPaths::DownloadLocation, TXT("Загрузки")},
        {QStandardPaths::DocumentsLocation, TXT("Документы")},
        {QStandardPaths::DesktopLocation, TXT("Рабочий стол")},
        {QStandardPaths::PicturesLocation, TXT("Изображения")},
        {QStandardPaths::MoviesLocation, TXT("Видео")},
        {QStandardPaths::MusicLocation, TXT("Музыка")},
    };
    m_folders.clear();
    for (const Def& d : defs)
    {
        const QString path = QStandardPaths::writableLocation(d.loc);
        if (path.isEmpty() || (!isRemotePath(path) && !QFileInfo::exists(path)))
            continue;
        Row r;
        r.name = d.name;
        r.sub = QDir::toNativeSeparators(path);
        r.iconKey = path;
        r.url = QUrl::fromLocalFile(path);
        m_folders.append(r);
    }
    Row t;
    t.name = TXT("Корзина");
    t.iconKey = QStringLiteral(":trash");
    t.url = QUrl(QStringLiteral("shell:RecycleBinFolder"));
    t.trash = true;
    m_folders.append(t);
}

void RecentWidget::setTestState(int tab)
{
    m_recent.clear();
    const char* names[] = {"Отчёт за квартал.xlsx", "scene_final_v12.aep", "Очень длинное имя файла презентации для проверки обрезки текста.pptx", "notes.txt", "photo_2026-12-12.jpg", "Договор.pdf"};
    const char* whens[] = {"сегодня", "сегодня", "вчера", "вчера", "10.12.2026", "08.12.2026"};
    for (int i = 0; i < 6; ++i)
    {
        Row r;
        r.name = QString::fromUtf8(names[i]);
        r.sub = QStringLiteral("D:\\Projects\\Работа\\Папка с длинным названием\\%1").arg(i);
        r.when = QString::fromUtf8(whens[i]);
        r.iconKey = QStringLiteral("C:/NoSuch/") + r.name;
        m_recent.append(r);
    }
    m_tab = tab;
    update();
}

// Чтение ярлыков и проверка целей идут в фоне: цель может быть на недоступной сети, и тогда exists() висит секундами.
// Пока предыдущее чтение не закончилось, новое не запускаем.
void RecentWidget::reload()
{
    if (m_loading)
        return;
    const QString dir = recentLinksDir();
    if (dir.isEmpty())
        return;
    m_loading = true;
    const QPointer<RecentWidget> guard(this);
    QThread* t = QThread::create([guard, dir] {
        QList<Row> out;
        for (const RecentLink& l : readRecentLinks(dir, MaxFiles, MaxShown))
        {
            const QFileInfo ti(l.target);
            Row r;
            r.name = ti.fileName().isEmpty() ? QDir::toNativeSeparators(l.target) : ti.fileName();
            r.sub = QDir::toNativeSeparators(ti.absolutePath());
            r.mtime = l.used.toSecsSinceEpoch();
            r.iconKey = l.target;
            r.url = QUrl::fromLocalFile(l.link);   // для .lnk открываем сам ярлык
            out.append(r);
        }
        QMetaObject::invokeMethod(
            qApp, [guard, out] {
                if (guard)
                    guard->applyRecent(out);
            },
            Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void RecentWidget::applyRecent(const QList<Row>& rows)
{
    m_loading = false;
    m_recent = rows;
    for (Row& r : m_recent)
        r.when = whenText(QDateTime::fromSecsSinceEpoch(r.mtime));   // перевод и локаль — в потоке интерфейса
    m_scroll = std::clamp(m_scroll, 0, maxScroll());
    update();
}

QIcon RecentWidget::iconFor(const Row& r)
{
    auto it = m_icons.constFind(r.iconKey);
    if (it != m_icons.constEnd())
        return *it;
    static QFileIconProvider provider;
    QIcon ic;
    if (r.trash)
        ic = provider.icon(QFileIconProvider::Trashcan);
    else if (isRemotePath(r.iconKey))   // сеть: настоящий значок читает файл и может повесить меню — ставим общий
        ic = provider.icon(QFileInfo(r.iconKey).suffix().isEmpty() ? QFileIconProvider::Folder : QFileIconProvider::File);
    else
        ic = provider.icon(QFileInfo(r.iconKey));
    if (m_icons.size() > 300)
        m_icons.clear();
    m_icons.insert(r.iconKey, ic);
    return ic;
}

QRect RecentWidget::tabRect(int i) const
{
    const int w = (width() - 2 * Pad - 4 - foldReserve()) / 2;
    return QRect(Pad + i * (w + 4), titleH() ? titleH() + 6 : Pad, w, TabH);
}

QRect RecentWidget::listRect() const
{
    const int top = tabRect(0).bottom() + 1 + 6;
    return QRect(0, top, width(), std::max(0, height() - GripReserve - top));
}

// Только целые строки; высота подгоняется, чтобы внизу не оставалась щель, но список не разъезжается
int RecentWidget::rowH() const
{
    const int h = listRect().height(), shown = std::max(1, std::min(int(rows().size()), h / RowH));
    return std::clamp(h / shown, RowH, RowMax);
}

int RecentWidget::shownRows() const
{
    return listRect().height() / rowH();
}

int RecentWidget::maxScroll() const
{
    return std::max(0, int(rows().size()) - std::max(1, shownRows())) * rowH();
}

int RecentWidget::rowAt(const QPoint& pt) const
{
    const QRect lr = listRect();
    if (!lr.contains(pt))
        return -1;
    if (pt.y() >= lr.top() + shownRows() * rowH())
        return -1;
    const int i = (pt.y() - lr.top() + m_scroll) / rowH();
    return i >= 0 && i < rows().size() ? i : -1;
}

void RecentWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::TextAntialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();

    // Вкладки
    const QString names[2] = {TXT("Недавние"), TXT("Папки")};
    for (int i = 0; i < 2; ++i)
    {
        const QRect r = tabRect(i);
        const bool hov = m_hover == -2 - i;
        if (i == m_tab || hov)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(i == m_tab ? Theme::ChipBg.color() : Theme::TileHover.color());
            p.drawRoundedRect(r, 6, 6);
        }
        p.setFont(sized(13, i == m_tab ? QFont::DemiBold : QFont::Normal));
        p.setPen(i == m_tab ? text : sub);
        p.drawText(r, Qt::AlignCenter, names[i]);
    }

    // Список
    const QRect lr = listRect();
    const QList<Row>& rs = rows();
    if (rs.isEmpty())
    {
        p.setFont(sized(13));
        p.setPen(sub);
        p.drawText(lr, Qt::AlignCenter, emptyText(m_tab));
        return;
    }
    p.save();
    const int rh = rowH(), is = rh >= 50 ? 32 : IconSz;   // мало строк в большом виджете — строки, значки и шрифт крупнее
    m_scroll = std::clamp(m_scroll / rh * rh, 0, maxScroll());
    p.setClipRect(QRect(lr.left(), lr.top(), lr.width(), shownRows() * rh));
    const QFont nameFont = sized(rh >= 50 ? 14 : 13), subFont = sized(rh >= 50 ? 12 : 11);
    const QFontMetrics nfm(nameFont), sfm(subFont);
    const int first = m_scroll / rh;
    for (int i = first; i < rs.size() && i < first + shownRows(); ++i)
    {
        const int y = lr.top() + i * rh - m_scroll;
        const Row& r = rs[i];
        const QRect row(Pad / 2, y, width() - Pad, rh);
        if (i == m_hover)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TileHover.color());
            p.drawRoundedRect(row, 6, 6);
        }
        const QRect ir(Pad, y + (rh - is) / 2, is, is);
        iconFor(r).paint(&p, ir);
        const int tx = ir.right() + 1 + IconGap;
        const int tw = std::max(0, width() - Pad - tx - (maxScroll() > 0 ? 6 : 0));
        p.setFont(nameFont);
        p.setPen(text);
        p.drawText(QRect(tx, y + (rh - 34) / 2, tw, 18), Qt::AlignLeft | Qt::AlignVCenter, nfm.elidedText(r.name, Qt::ElideRight, tw));
        p.setFont(subFont);
        p.setPen(sub);
        const QRect sr(tx, y + (rh - 34) / 2 + 18, tw, 16);
        int subW = tw;
        if (!r.when.isEmpty())
        {
            const int ww = sfm.horizontalAdvance(r.when);
            p.drawText(sr, Qt::AlignRight | Qt::AlignVCenter, r.when);
            subW = std::max(0, tw - ww - 8);
        }
        p.drawText(QRect(tx, sr.top(), subW, sr.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   sfm.elidedText(r.sub, Qt::ElideMiddle, subW));
    }
    // Тонкая полоса прокрутки
    if (maxScroll() > 0)
    {
        const int total = rs.size() * rh;
        const int hh = std::max(20, lr.height() * lr.height() / total);
        const int hy = lr.top() + (lr.height() - hh) * m_scroll / maxScroll();
        p.setPen(Qt::NoPen);
        p.setBrush(sub);
        p.setOpacity(0.5);
        p.drawRoundedRect(QRect(width() - 8, hy, 3, hh), 1.5, 1.5);
    }
    p.restore();
}

void RecentWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    m_scroll = 0;
    m_hover = -1;
    if (isFolded())
        return;   // список не показываем — не перечитываем
    reload();
    m_timer.start();
}

void RecentWidget::hideEvent(QHideEvent* e)
{
    m_timer.stop();
    WidgetBase::hideEvent(e);
}

void RecentWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
    {
        const QPoint pt = e->position().toPoint();
        for (int i = 0; i < 2; ++i)
            if (tabRect(i).contains(pt))
            {
                m_press = -2 - i;
                return;
            }
        const int r = rowAt(pt);
        if (r >= 0)
        {
            m_press = r;
            m_pressPos = pt;
            return;
        }
    }
    m_press = -1;
    WidgetBase::mousePressEvent(e);   // пустое место — перетаскивание панели
}

void RecentWidget::mouseMoveEvent(QMouseEvent* e)
{
    WidgetBase::mouseMoveEvent(e);
    if (isBusy())
        return;
    const QPoint pt = e->position().toPoint();
    if (m_press >= 0 && (e->buttons() & Qt::LeftButton)
        && (pt - m_pressPos).manhattanLength() >= QApplication::startDragDistance())
    {
        const int i = m_press;
        m_press = -1;
        if (i < rows().size())
            startDrag(rows()[i]);
        return;
    }
    int h = rowAt(pt);
    for (int i = 0; i < 2; ++i)
        if (tabRect(i).contains(pt))
            h = -2 - i;
    setCursor(h != -1 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (h != m_hover)
    {
        m_hover = h;
        update();
    }
}

void RecentWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_press != -1 && e->button() == Qt::LeftButton)
    {
        const QPoint pt = e->position().toPoint();
        const int press = m_press;
        m_press = -1;
        if (press <= -2)
        {
            const int tab = -2 - press;
            if (tabRect(tab).contains(pt) && tab != m_tab)
            {
                m_tab = tab;
                m_scroll = 0;
                update();
            }
        }
        else if (press < rows().size() && rowAt(pt) == press)
            QDesktopServices::openUrl(rows()[press].url);
        return;
    }
    WidgetBase::mouseReleaseEvent(e);
}

// Наружу тянется сам файл (а не ярлык из «Недавних»), копированием: исходный остаётся на месте
void RecentWidget::startDrag(const Row& row)
{
    if (row.trash)
        return;
    const Row r = row;   // пока тянем, список могут перечитать
    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(r.iconKey)});
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->setPixmap(iconFor(r).pixmap(IconSz));
    drag->setHotSpot(QPoint(IconSz / 2, IconSz / 2));
    drag->exec(Qt::CopyAction);
    m_hover = -1;
    update();
}

void RecentWidget::contextMenuEvent(QContextMenuEvent* e)
{
    const int i = rowAt(e->pos());
    if (i < 0)
    {
        WidgetBase::contextMenuEvent(e);   // мимо строки — меню виджета
        return;
    }
    const Row r = rows()[i];
    QMenu menu(this);
    FileActions::Ids ids;
    if (r.trash)
        ids.open = menu.addAction(TXT("Открыть"));
    else
        ids = FileActions::add(menu);
    emit busyChanged(true);
    const QAction* chosen = menu.exec(e->globalPos());
    emit busyChanged(false);
    FileActions::run(ids, chosen, r.iconKey, r.url);
    e->accept();
}

QString RecentWidget::emptyText(int tab)
{
    return tab == 0 ? TXT("Нет недавних файлов") : TXT("Нет недавних папок");
}

QStringList RecentWidget::selfTest()
{
    QStringList fails;
    const auto check = [&fails](bool ok, const char* what) {
        if (!ok)
            fails << QStringLiteral("recent: ") + QString::fromUtf8(what);
    };
    check(emptyText(0) == TXT("Нет недавних файлов") && emptyText(1) == TXT("Нет недавних папок"), "пустая вкладка: свой текст");
    RecentWidget w(nullptr);
    w.m_folders.clear();
    w.m_tab = 1;
    check(w.rows().isEmpty() && w.rowAt(w.listRect().center()) == -1 && w.maxScroll() == 0, "пустые «Папки»: строк и прокрутки нет");
    return fails;
}

void RecentWidget::wheelEvent(QWheelEvent* e)
{
    if (maxScroll() <= 0)
    {
        e->ignore();
        return;
    }
    const int dy = e->angleDelta().y();
    m_wheel += dy;
    m_scroll = std::clamp(m_scroll - m_wheel / 120 * rowH(), 0, maxScroll());
    m_wheel %= 120;
    m_hover = rowAt(e->position().toPoint());
    update();
    e->accept();
}

void RecentWidget::leaveEvent(QEvent* e)
{
    m_hover = -1;
    update();
    WidgetBase::leaveEvent(e);
}

QString RecentWidget::foldTitle() const
{
    return TXT("Недавние");
}

void RecentWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, Glyphs::Kind::Folder, r, c, Theme::PanelBg.color());
}

void RecentWidget::foldChanged(bool folded)
{
    if (folded)
        m_timer.stop();
    else if (isVisible())
    {
        reload();
        m_timer.start();
    }
}

void RecentWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_timer.stop();
    else if (!isFolded())
    {
        reload();
        m_timer.start();
    }
}
