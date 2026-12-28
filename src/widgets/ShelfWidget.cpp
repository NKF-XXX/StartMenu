#include "ShelfWidget.h"
#include "FileActions.h"
#include "PathCheck.h"
#include "../Lang.h"
#include "../PanelShelf.h"
#include "../Shell.h"
#include "../Skin.h"
#include "../Theme.h"
#include "../Glyphs.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointer>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <QWheelEvent>
#include <algorithm>

namespace
{
constexpr int Pad = 12;
constexpr int PadV = 8;
constexpr int RowH = 40, RowMax = 56;
constexpr int IconSz = 24;
constexpr int IconGap = 10;
constexpr int BtnSz = 22;
constexpr int HeaderH = 20;
constexpr int GripReserve = 14;   // снизу место под уголок растягивания
constexpr int MaxItems = ShelfStore::MaxItems;

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}

// Пропавший файл можно только убрать с полки
void fillMenu(QMenu& menu, bool exists, FileActions::Ids& ids, QAction*& remove, QAction*& removeAll)
{
    if (exists)
    {
        ids = FileActions::add(menu);
        menu.addSeparator();
    }
    remove = menu.addAction(TXT("Убрать"));
    removeAll = exists ? menu.addAction(TXT("Убрать всё")) : nullptr;
}

bool hasLocalUrls(const QMimeData* m)
{
    if (!m || !m->hasUrls())
        return false;
    for (const QUrl& u : m->urls())
        if (u.isLocalFile())
            return true;
    return false;
}
}

ShelfWidget::ShelfWidget(QWidget* owner)
    : WidgetBase(owner)
{
    setMouseTracking(true);
    setAcceptDrops(true);   // иначе безфокусное окно не принимает drop
    load();
    // Панель меняет тот же файл: следим за папкой (файл заменяется целиком, поэтому не за ним самим)
    const QString dir = QFileInfo(file()).absolutePath();
    QDir().mkpath(dir);
    auto* watch = new QFileSystemWatcher({dir}, this);
    connect(watch, &QFileSystemWatcher::directoryChanged, this, [this] { reloadIfChanged(); });
    resize(defaultSize());
}

QString ShelfWidget::file()
{
    return s_testFile.isEmpty() ? ShelfStore::filePath() : s_testFile;
}

QString ShelfWidget::widgetTitle()
{
    return TXT("Полка файлов");
}

void ShelfWidget::load()
{
    const QString path = file();
    const QString stamp = ShelfStore::stamp(path);
    QStringList paths;
    if (!ShelfStore::read(path, paths))
        return; // занят или битый: оставляем что было, прочитаем в следующий раз
    m_stamp = stamp;
    setPaths(paths);
}

// Прежние пометки «не найден» остаются, пока фон не проверит заново
void ShelfWidget::setPaths(const QStringList& paths)
{
    QHash<QString, bool> was;
    for (const Item& it : std::as_const(m_items))
        was.insert(it.path, it.exists);
    m_items.clear();
    for (const QString& p : paths)
        m_items.append({p, was.value(p, true)});
    m_scroll = std::clamp(m_scroll, 0, maxScroll());
    m_hover = -1;
    m_press = m_pressX = -1;
    refreshExists();
    update();
}

void ShelfWidget::edit(const std::function<bool(const QString&, QStringList*)>& op)
{
    const QString path = file();
    QStringList now;
    if (!op(path, &now))
        return; // файл занят или битый: ничего не меняем
    m_stamp = ShelfStore::stamp(path);
    setPaths(now);
}

void ShelfWidget::reloadIfChanged()
{
    if (ShelfStore::stamp(file()) != m_stamp)
        load();
}

// Проверка существования идёт в фоне: путь может быть на недоступной сети, и тогда exists() висит секундами.
// До ответа элемент считается существующим (не мигает «Не найден»).
void ShelfWidget::refreshExists()
{
    if (m_items.isEmpty())
        return;
    if (m_checking)
    {
        m_recheck = true;
        return;
    }
    m_checking = true;
    QStringList paths;
    for (const Item& it : m_items)
        paths.append(it.path);
    const QPointer<ShelfWidget> guard(this);
    QThread* t = QThread::create([guard, paths] {
        QList<bool> res;
        for (const QString& p : paths)
            res.append(QFileInfo::exists(p));
        QMetaObject::invokeMethod(
            qApp, [guard, paths, res] {
                if (guard)
                    guard->applyExists(paths, res);
            },
            Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void ShelfWidget::applyExists(const QStringList& paths, const QList<bool>& res)
{
    m_checking = false;
    for (int i = 0; i < paths.size() && i < res.size(); ++i)
        for (Item& it : m_items)
            if (it.path == paths[i])
                it.exists = res[i];
    update();
    if (m_recheck)
    {
        m_recheck = false;
        refreshExists();
    }
}

QIcon ShelfWidget::iconFor(const Item& it)
{
    auto c = m_icons.constFind(it.path);
    if (c != m_icons.constEnd())
        return *c;
    static QFileIconProvider provider;
    // Сеть: настоящий значок читает файл и может повесить меню — ставим общий
    const QIcon ic = isRemotePath(it.path) ? provider.icon(QFileInfo(it.path).suffix().isEmpty() ? QFileIconProvider::Folder : QFileIconProvider::File)
                                           : provider.icon(QFileInfo(it.path));
    if (m_icons.size() > 200)
        m_icons.clear();
    m_icons.insert(it.path, ic);
    return ic;
}

QRect ShelfWidget::listRect() const
{
    constexpr int Top = Pad + HeaderH + 6;
    return QRect(0, Top, width(), std::max(0, height() - GripReserve - Top));
}

// Список показывает только целые строки; высота строки подгоняется так, чтобы внизу не оставалась щель
int ShelfWidget::rowH() const
{
    const int h = listRect().height(), shown = std::max(1, std::min(int(m_items.size()), h / RowH));
    return std::clamp(h / shown, RowH, RowMax);
}

int ShelfWidget::shownRows() const
{
    return listRect().height() / rowH();
}

int ShelfWidget::maxScroll() const
{
    return std::max(0, int(m_items.size()) - std::max(1, shownRows())) * rowH();
}

int ShelfWidget::rowAt(const QPoint& pt) const
{
    const QRect lr = listRect();
    if (!lr.contains(pt))
        return -1;
    if (pt.y() >= lr.top() + shownRows() * rowH())
        return -1;
    const int i = (pt.y() - lr.top() + m_scroll) / rowH();
    return i >= 0 && i < m_items.size() ? i : -1;
}

QRect ShelfWidget::removeRect(int row) const
{
    const int rh = rowH(), y = listRect().top() + row * rh - m_scroll;
    return QRect(width() - Pad - BtnSz - (maxScroll() > 0 ? 6 : 0), y + (rh - BtnSz) / 2, BtnSz, BtnSz);
}

void ShelfWidget::removeAt(int i)
{
    if (i < 0 || i >= m_items.size())
        return;
    removePath(m_items[i].path);
}

void ShelfWidget::removePath(const QString& path)
{
    const QString gone = path;   // ссылка может указывать в m_items, а правка его перестраивает
    edit([&gone](const QString& f, QStringList* now) { return ShelfStore::remove(f, gone, now); });
}

void ShelfWidget::foldMenu(QMenu& menu)
{
    if (!m_items.isEmpty())
        connect(menu.addAction(TXT("Убрать всё")), &QAction::triggered, this, &ShelfWidget::clearAll);
}

// Только с полки: сами файлы не трогаются
void ShelfWidget::clearAll()
{
    edit([](const QString& f, QStringList* now) { return ShelfStore::clear(f, now); });
}

QRect ShelfWidget::foldHeader() const
{
    return QRect(0, Pad + HeaderH / 2 - 17, width(), 33);
}

QStringList ShelfWidget::menuTexts(bool exists)
{
    QMenu menu;
    FileActions::Ids ids;
    QAction* remove = nullptr;
    QAction* removeAll = nullptr;
    fillMenu(menu, exists, ids, remove, removeAll);
    QStringList out;
    for (const QAction* a : menu.actions())
        if (!a->isSeparator())
            out << a->text();
    return out;
}

void ShelfWidget::contextMenuEvent(QContextMenuEvent* e)
{
    const int i = rowAt(e->pos());
    if (i < 0)
    {
        WidgetBase::contextMenuEvent(e);   // мимо строки — меню виджета
        return;
    }
    const Item it = m_items[i];   // пока открыто меню, полку могла изменить панель
    QMenu menu(this);
    FileActions::Ids ids;
    QAction* remove = nullptr;
    QAction* removeAll = nullptr;
    fillMenu(menu, it.exists, ids, remove, removeAll);
    emit busyChanged(true);
    const QAction* chosen = menu.exec(e->globalPos());
    emit busyChanged(false);
    e->accept();
    if (!chosen)
        return;
    if (chosen == remove)
        removePath(it.path);
    else if (chosen == removeAll)
        clearAll();
    else
        FileActions::run(ids, chosen, it.path, QUrl::fromLocalFile(it.path));
}

QStringList ShelfWidget::selfTest()
{
    QStringList fails;
    const auto check = [&fails](bool ok, const char* what) {
        if (!ok)
            fails << QStringLiteral("shelf: ") + QString::fromUtf8(what);
    };
    check(menuTexts(true) == QStringList{TXT("Открыть"), TXT("Показать в папке"), TXT("Копировать путь"), TXT("Убрать"), TXT("Убрать всё")},
          "меню файла");
    check(menuTexts(false) == QStringList{TXT("Убрать")}, "пропавший файл: только «Убрать»");

    QTemporaryDir tmp;
    s_testFile = tmp.filePath(QStringLiteral("shelf.json"));
    QStringList files;
    for (const char* n : {"a.txt", "b.txt", "c.txt"})
    {
        QFile f(tmp.filePath(QLatin1String(n)));
        if (f.open(QIODevice::WriteOnly))
            files << f.fileName();
    }
    ShelfStore::add(s_testFile, files);
    {
        ShelfWidget w(nullptr);
        QStringList now;
        check(w.m_items.size() == 3, "полка прочитана");
        w.removePath(files.value(1));
        check(ShelfStore::read(s_testFile, now) && now == QStringList{files.value(0), files.value(2)} && w.m_items.size() == 2, "«Убрать»");
        w.clearAll();
        check(ShelfStore::read(s_testFile, now) && now.isEmpty() && w.m_items.isEmpty(), "«Убрать всё»");
        check(QFile::exists(files.value(0)) && QFile::exists(files.value(1)) && QFile::exists(files.value(2)), "сами файлы на месте");
        check(w.listRect().top() > w.foldHeader().center().y(), "список под заголовком");
    }
    s_testFile.clear();
    return fails;
}

void ShelfWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QRect lr = listRect();

    QFont head = Skin::current().font(Skin::Font::ListRow);
    head.setWeight(QFont::DemiBold);
    p.setFont(head);
    p.setPen(text);
    p.drawText(QRect(Pad, Pad, std::max(0, width() - 2 * Pad - foldReserve()), HeaderH), Qt::AlignLeft | Qt::AlignVCenter, foldTitle());

    if (m_items.isEmpty())
    {
        const QRect zone = lr.adjusted(Pad, PadV, -Pad, -PadV);
        QColor c = m_dragOver ? Theme::Accent.color() : sub;
        p.setPen(QPen(c, 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(zone, 10, 10);
        p.setFont(sized(height() >= 240 && width() >= 280 ? 15 : 13));
        p.setPen(c);
        p.drawText(zone.adjusted(10, 0, -10, 0), Qt::AlignCenter | Qt::TextWordWrap, TXT("Перетащите сюда файлы"));
        return;
    }

    p.save();
    const int rh = rowH(), is = rh >= 50 ? 32 : IconSz;
    m_scroll = std::clamp(m_scroll / rh * rh, 0, maxScroll());
    p.setClipRect(QRect(lr.left(), lr.top(), lr.width(), shownRows() * rh));
    const QFont nameFont = sized(rh >= 50 ? 14 : 13), subFont = sized(rh >= 50 ? 12 : 11);
    const QFontMetrics nfm(nameFont), sfm(subFont);
    const int first = m_scroll / rh;
    for (int i = first; i < m_items.size() && i < first + shownRows(); ++i)
    {
        const int y = lr.top() + i * rh - m_scroll;
        const Item& it = m_items[i];
        const QRect row(Pad / 2, y, width() - Pad, rh);
        if (i == m_hover)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::TileHover.color());
            p.drawRoundedRect(row, 6, 6);
        }
        const QRect ir(Pad, y + (rh - is) / 2, is, is);
        p.setOpacity(it.exists ? 1.0 : 0.4);
        iconFor(it).paint(&p, ir);
        p.setOpacity(1.0);   // тусклым делаем только значок: текст «Не найден» должен читаться
        const int tx = ir.right() + 1 + IconGap;
        const bool showX = i == m_hover || !it.exists;
        const int tw = std::max(0, removeRect(i).left() - 4 - tx);
        const QFileInfo fi(it.path);
        const QString name = fi.fileName().isEmpty() ? QDir::toNativeSeparators(it.path) : fi.fileName();
        const QString dir = QDir::toNativeSeparators(fi.absolutePath());
        p.setFont(nameFont);
        p.setPen(it.exists ? text : sub);
        const int ty = y + (rh - 34) / 2;
        p.drawText(QRect(tx, ty, tw, 18), Qt::AlignLeft | Qt::AlignVCenter, nfm.elidedText(name, Qt::ElideRight, tw));
        p.setFont(subFont);
        p.setPen(sub);
        p.drawText(QRect(tx, ty + 18, tw, 16), Qt::AlignLeft | Qt::AlignVCenter,
                   sfm.elidedText(it.exists ? dir : TXT("Не найден: ") + dir, Qt::ElideMiddle, tw));
        p.setOpacity(1.0);
        if (showX)
        {
            const QRect br = removeRect(i);
            const bool xHover = m_hover == i && br.contains(mapFromGlobal(QCursor::pos()));
            if (xHover)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(Theme::ChipBg.color());
                p.drawRoundedRect(br, 5, 5);
            }
            p.setPen(QPen(xHover ? text : sub, 1.5, Qt::SolidLine, Qt::RoundCap));
            const QRect c = br.adjusted(7, 7, -7, -7);
            p.drawLine(c.topLeft(), c.bottomRight());
            p.drawLine(c.topRight(), c.bottomLeft());
        }
    }
    if (maxScroll() > 0)
    {
        const int total = m_items.size() * rh;
        const int hh = std::max(20, lr.height() * lr.height() / total);
        const int hy = lr.top() + (lr.height() - hh) * m_scroll / maxScroll();
        p.setPen(Qt::NoPen);
        p.setBrush(sub);
        p.setOpacity(0.5);
        p.drawRoundedRect(QRect(width() - 8, hy, 3, hh), 1.5, 1.5);
        p.setOpacity(1.0);
    }
    p.restore();

    // Список кончился раньше виджета — под ним подсказка, что сюда можно бросать ещё
    if (const int end = lr.top() + int(m_items.size()) * rh; maxScroll() == 0 && lr.bottom() - end >= 48 && m_items.size() < MaxItems)
    {
        const QRect zone(Pad, end + 8, width() - 2 * Pad, lr.bottom() - end - 8);
        p.setPen(sub);
        p.setFont(sized(12));
        p.drawText(zone, Qt::AlignCenter | Qt::TextWordWrap, TXT("Перетащите сюда файлы"));
    }

    if (m_dragOver)
    {
        p.setPen(QPen(Theme::Accent.color(), 2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(rect().adjusted(4, 4, -4, -4), 10, 10);
    }
}

void ShelfWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    m_scroll = 0;
    m_hover = -1;
    reloadIfChanged();
    refreshExists();
}

void ShelfWidget::mousePressEvent(QMouseEvent* e)
{
    m_press = m_pressX = -1;
    if (e->button() == Qt::LeftButton)
    {
        const QPoint pt = e->position().toPoint();
        const int r = rowAt(pt);
        if (r >= 0)
        {
            if (removeRect(r).contains(pt))
                m_pressX = r;
            else
            {
                m_press = r;
                m_pressPos = pt;
            }
            return;
        }
    }
    WidgetBase::mousePressEvent(e);   // пустое место — перетаскивание панели
}

void ShelfWidget::mouseMoveEvent(QMouseEvent* e)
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
        startDrag(i);
        return;
    }
    const int h = rowAt(pt);
    setCursor(h >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (h != m_hover || h >= 0)
    {
        m_hover = h;
        update();
    }
}

void ShelfWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if ((m_press >= 0 || m_pressX >= 0) && e->button() == Qt::LeftButton)
    {
        const QPoint pt = e->position().toPoint();
        const int px = m_pressX;
        m_press = m_pressX = -1;
        if (px >= 0 && rowAt(pt) == px && removeRect(px).contains(pt))
            removeAt(px);
        return;
    }
    WidgetBase::mouseReleaseEvent(e);
}

void ShelfWidget::mouseDoubleClickEvent(QMouseEvent* e)
{
    const QPoint pt = e->position().toPoint();
    const int r = rowAt(pt);
    if (e->button() == Qt::LeftButton && r >= 0)
    {
        if (!removeRect(r).contains(pt) && m_items[r].exists)
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_items[r].path));
        return;
    }
    e->ignore();
}

void ShelfWidget::startDrag(int i)
{
    if (i < 0 || i >= m_items.size() || !m_items[i].exists)
        return;
    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(m_items[i].path)});
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->setPixmap(iconFor(m_items[i]).pixmap(IconSz));
    drag->setHotSpot(QPoint(IconSz / 2, IconSz / 2));
    m_ownDrag = true;
    drag->exec(Qt::CopyAction);   // копирование: исходный файл остаётся на месте
    m_ownDrag = false;
    m_hover = -1;
    refreshExists();
    update();
}

void ShelfWidget::wheelEvent(QWheelEvent* e)
{
    if (maxScroll() <= 0)
    {
        e->ignore();
        return;
    }
    m_wheel += e->angleDelta().y();
    m_scroll = std::clamp(m_scroll - m_wheel / 120 * rowH(), 0, maxScroll());
    m_wheel %= 120;
    m_hover = rowAt(e->position().toPoint());
    update();
    e->accept();
}

void ShelfWidget::leaveEvent(QEvent* e)
{
    m_hover = -1;
    update();
    WidgetBase::leaveEvent(e);
}

void ShelfWidget::dragEnterEvent(QDragEnterEvent* e)
{
    if (m_ownDrag || m_items.size() >= MaxItems || !hasLocalUrls(e->mimeData()))
    {
        e->ignore();
        return;
    }
    m_dragOver = true;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    update();
}

void ShelfWidget::dragMoveEvent(QDragMoveEvent* e)
{
    e->setDropAction(Qt::CopyAction);
    e->accept();
}

void ShelfWidget::dragLeaveEvent(QDragLeaveEvent* e)
{
    m_dragOver = false;
    update();
    e->accept();
}

void ShelfWidget::addFrom(const QMimeData* mime)
{
    QStringList paths;
    for (const QUrl& u : mime->urls())
        if (u.isLocalFile())
            paths.append(u.toLocalFile());
    const int was = static_cast<int>(m_items.size());
    edit([&paths](const QString& f, QStringList* now) { return ShelfStore::add(f, paths, now); });
    if (m_items.size() > was)
        m_scroll = maxScroll();   // показать только что добавленное
}

bool ShelfWidget::foldDrop(const QMimeData* mime, bool commit)
{
    if (m_items.size() >= MaxItems || !hasLocalUrls(mime))
        return false;
    if (commit)
        addFrom(mime);
    return true;
}

QString ShelfWidget::foldHint() const
{
    return TXT("Файлы можно бросать прямо сюда");
}

FoldInfo ShelfWidget::foldInfo() const
{
    FoldInfo i;
    if (!m_items.isEmpty())
        i.value = QString::number(m_items.size());
    i.tip = foldSummary();
    return i;
}

void ShelfWidget::dropEvent(QDropEvent* e)
{
    m_dragOver = false;
    addFrom(e->mimeData());
    e->setDropAction(Qt::CopyAction);
    e->accept();
    update();
}

QString ShelfWidget::foldTitle() const
{
    return TXT("Полка");
}

QString ShelfWidget::foldSummary() const
{
    return m_items.isEmpty() ? QString() : TXT("Файлов: %1").arg(m_items.size());
}

void ShelfWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, Glyphs::Kind::Documents, r, c, Theme::PanelBg.color());
}
