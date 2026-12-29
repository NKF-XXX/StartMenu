// Панель: «Полка на панели» (временный остров с файлами) и перетаскивание чужих файлов над панелью
#include "TaskbarWindow.h"
#include "UserIsland.h"
#include "Config.h"
#include "DropWindow.h"

#include "FileWorkHost.h"
#include "Glyphs.h"
#include "Lang.h"
#include "PanelMenu.h"
#include "PanelText.h"
#include "Settings.h"
#include "Shell.h"
#include "TaskbarModel.h"
#include "SysControl.h"
#include "TaskbarPreview.h"
#include "WaitLogic.h"
#include "WorkFlyouts.h"
#include "Theme.h"
#include "widgets/PathCheck.h"

#include <QApplication>
#include <QDir>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QImageReader>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>


namespace
{
constexpr char ShelfId[] = "~shelf";
constexpr int Thumb = 28, ThumbGap = 4, Thumbs = 3, OfferW = 160, MenuFiles = 12;

QStringList localFiles(const QMimeData* m)
{
    QStringList out;
    if (m && m->hasUrls())
        for (const QUrl& u : m->urls())
            if (u.isLocalFile())
                out.append(u.toLocalFile());
    return out;
}

QString fileName(const QString& path)
{
    const QString n = QFileInfo(path).fileName();
    return n.isEmpty() ? QDir::toNativeSeparators(path) : n;
}

struct Checked
{
    QStringList paths;
    QList<bool> exists;
    QList<qint64> sizes;
    QList<QImage> images; // только у картинок среди показываемых
};
}

// ---------- данные ----------

bool TaskbarWindow::shelfWanted() const
{
    return Settings::get().taskbarShelf && (m_shelf.offer || !m_shelf.files.isEmpty()) && !m_shelf.hold && !focusHiding() && !m_fullscreen && !m_gameShow && !m_gameLatch;
}

void TaskbarWindow::shelfRelayout(bool was)
{
    const bool now = shelfWanted();
    if (was != now)
        overlayRelayout(!now);
    else
    {
        relayout();
        update();
    }
}

void TaskbarWindow::syncShelf()
{
    if (!Settings::get().taskbarShelf)
    {
        delete m_shelf.watch;
        m_shelf.watch = nullptr;
        m_shelf.files.clear();
        m_shelf.stamp.clear();
        m_shelf.offer = false;
        return;
    }
    if (!m_shelf.watch)
    {
        const QString dir = QFileInfo(ShelfStore::filePath()).absolutePath();
        QDir().mkpath(dir);
        // Меню пишет тот же файл; он заменяется целиком, поэтому следим за папкой
        m_shelf.watch = new QFileSystemWatcher({dir}, this);
        connect(m_shelf.watch, &QFileSystemWatcher::directoryChanged, this, [this] { reloadShelf(); });
        m_shelf.stamp.clear();
    }
    reloadShelf();
}

void TaskbarWindow::reloadShelf()
{
    const QString file = ShelfStore::filePath(), stamp = ShelfStore::stamp(file);
    if (stamp == m_shelf.stamp)
        return;
    QStringList files;
    if (!ShelfStore::read(file, files))
        return; // занят — придёт следующее событие папки
    m_shelf.stamp = stamp;
    setShelfFiles(files);
}

void TaskbarWindow::setShelfFiles(const QStringList& files)
{
    const bool was = shelfWanted();
    m_shelf.files = files;
    if (!m_preview)
        checkShelf();
    shelfRelayout(was);
    feedShelf();
}

void TaskbarWindow::checkShelf()
{
    if (m_shelf.files.isEmpty())
        return;
    if (m_shelf.checking)
    {
        m_shelf.again = true;
        return;
    }
    m_shelf.checking = true;
    const int px = qRound(ShelfInBig * devicePixelRatioF()); // с запасом: на полку файл летит крупным
    SysControl::runAsync<Checked>(this, [files = m_shelf.files, px] {
        Checked c;
        c.paths = files;
        for (int i = 0; i < files.size(); ++i)
        {
            const QFileInfo fi(files[i]);
            c.exists.append(fi.exists());
            c.sizes.append(fi.isFile() ? fi.size() : -1);
            QImage img;
            if (i >= files.size() - Thumbs && c.exists.last() && !isRemotePath(files[i])
                && QImageReader::supportedImageFormats().contains(QFileInfo(files[i]).suffix().toLower().toLatin1()))
            {
                QImageReader reader(files[i]);
                reader.setAutoTransform(true);
                if (const QSize s = reader.size(); s.isValid())
                {
                    reader.setScaledSize(s.scaled(px, px, Qt::KeepAspectRatioByExpanding));
                    img = reader.read();
                    if (!img.isNull())
                        img = img.copy((img.width() - px) / 2, (img.height() - px) / 2, px, px);
                }
            }
            c.images.append(img);
        }
        return c;
    }, [this, px](Checked c) {
        m_shelf.checking = false;
        static QFileIconProvider icons;
        m_shelf.missing.clear();
        for (int i = 0; i < c.paths.size(); ++i)
        {
            const QString& p = c.paths[i];
            m_shelf.missing.insert(p, !c.exists[i]);
            m_shelf.sizes.insert(p, c.sizes[i]);
            if (!c.images[i].isNull())
                m_shelf.thumbs.insert(p, QPixmap::fromImage(c.images[i]));
            else if (i >= c.paths.size() - Thumbs - MenuFiles)
                // Значок сетевого файла читает его самого и может повесить панель — общий
                m_shelf.thumbs.insert(p, (c.exists[i] && !isRemotePath(p) ? icons.icon(QFileInfo(p)) : icons.icon(QFileIconProvider::File)).pixmap(px));
        }
        update();
        feedShelf();
        if (std::exchange(m_shelf.again, false))
            checkShelf();
    });
}

void TaskbarWindow::setShelfOffer(bool on)
{
    if (m_shelf.offerTimer)
        m_shelf.offerTimer->stop();
    if (on == m_shelf.offer)
        return;
    const bool was = shelfWanted();
    m_shelf.offer = on;
    m_shelf.slide = 0;
    m_shelf.veil = on && !was && canAnimate() ? 0 : 1;
    m_shelf.stepAt = m_clock.isValid() ? m_clock.elapsed() : 0;
    if (on && !m_shelf.follow)
    {
        m_shelf.follow = new QTimer(this);
        m_shelf.follow->setTimerType(Qt::PreciseTimer);
        m_shelf.follow->setInterval(10);
        connect(m_shelf.follow, &QTimer::timeout, this, [this] {
            if (m_shelf.outside)
                pollFileDrag();
            // Над панелью мышь приходит событиями перетаскивания; здесь — весь остальной экран
            aimShelf(m_shelf.outside ? qBound(0, mapFromGlobal(QCursor::pos()).x(), width()) : m_shelf.aim);
        });
    }
    if (on)
        m_shelf.follow->start();
    else if (m_shelf.follow)
        m_shelf.follow->stop();
    shelfRelayout(was);
}

void TaskbarWindow::releaseShelfHold()
{
    if (!m_shelf.hold)
        return;
    if (m_dragging || m_freeDrag || m_resizing || m_pressButton != Qt::NoButton)
    {
        QTimer::singleShot(200, this, [this] { releaseShelfHold(); });
        return;
    }
    const bool was = shelfWanted();
    m_shelf.hold = false;
    shelfRelayout(was);
}

// ---------- вид ----------

QSize TaskbarWindow::shelfSize(bool compact) const
{
    const int h = 40;
    if (m_shelf.offer || m_shelf.files.isEmpty())
    {
        if (compact || TaskbarSide::on())
            return {24, h};
        const int text = QFontMetrics(textFont(Theme::Scale::FontSmall, true)).horizontalAdvance(TXT("Положить сюда"));
        return {qMax(4 + 16 + 8 + text + 8, OfferW - 2 * islPad()), h};
    }
    if (compact || TaskbarSide::on())
        return {Thumb + 8, h};
    const int n = qMin(Thumbs, static_cast<int>(m_shelf.files.size()));
    const int text = qMax(QFontMetrics(textFont(Theme::Scale::FontSmall, true)).horizontalAdvance(TXT("Полка")),
                          QFontMetrics(numFont(Theme::Scale::FontCaption, false)).horizontalAdvance(TXT("Файлов: %1").arg(m_shelf.files.size())));
    return {4 + n * (Thumb + ThumbGap) - ThumbGap + 8 + text + 8, h};
}

int TaskbarWindow::shelfThumbs(const QRect& cell) const
{
    const int n = qMin(Thumbs, static_cast<int>(m_shelf.files.size()));
    return !TaskbarSide::on() && cell.width() >= shelfSize(false).width() ? n : qMin(n, 1);
}

QRect TaskbarWindow::shelfThumbRect(const QRect& cell, int i) const
{
    return QRect(cell.left() + 4 + i * (Thumb + ThumbGap), cell.top() + (cell.height() - Thumb) / 2, Thumb, Thumb);
}

// Миниатюры — самые новые файлы, первым самый последний. Возвращает номер в m_shelf.files
int TaskbarWindow::shelfAt(const QPoint& pos) const
{
    if (m_shelf.offer)
        return -1;
    for (const Cell& c : m_layout.cells)
        if (m_items[c.item].widgetId == QLatin1String(ShelfId))
            for (int i = 0; i < shelfThumbs(c.rect); ++i)
                if (shelfThumbRect(c.rect, i).contains(pos))
                    return static_cast<int>(m_shelf.files.size()) - 1 - i;
    return -1;
}

QPixmap TaskbarWindow::shelfPixmap(const QString& path) const
{
    const auto it = m_shelf.thumbs.constFind(path);
    if (it != m_shelf.thumbs.constEnd())
        return *it;
    static QFileIconProvider icons;
    return icons.icon(QFileIconProvider::File).pixmap(qRound(Thumb * devicePixelRatioF()));
}

void TaskbarWindow::paintShelfCell(QPainter& p, const QRectF& r, const QColor& meta) const
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (m_shelf.offer)
    {
        const QRectF icon(TaskbarSide::standing ? r.center().x() - 8 : r.left() + 4, r.center().y() - 8, 16, 16);
        Glyphs::draw(p, Glyphs::Kind::Documents, icon, Theme::TextColor.color(), Theme::PanelBg.color());
        const QFont f = textFont(Theme::Scale::FontSmall, true);
        const QRectF tr(icon.right() + 8, r.top(), r.right() - icon.right() - 12, r.height());
        if (tr.width() >= 24 && !TaskbarSide::standing)
        {
            p.setFont(f);
            p.setPen(Theme::TextColor.color());
            p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(TXT("Положить сюда"), Qt::ElideRight, static_cast<int>(tr.width()) + 1));
        }
    }
    else if (!m_shelf.files.isEmpty())
    {
        const QRect cell = r.toRect();
        const int n = shelfThumbs(cell);
        for (int i = 0; i < n; ++i)
        {
            const QString& path = m_shelf.files[m_shelf.files.size() - 1 - i];
            if (shelfAway(path))
                continue;
            const QRectF pr = TaskbarSide::standing ? TaskbarSide::real(QRectF(shelfThumbRect(TaskbarSide::flat(cell), i))) : QRectF(shelfThumbRect(cell, i));
            const QPixmap pm = shelfPixmap(path);
            p.save();
            QPainterPath clip;
            clip.addRoundedRect(pr, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
            p.setClipPath(clip, Qt::IntersectClip);
            if (m_shelf.missing.value(path))
                p.setOpacity(p.opacity() * 0.4);
            p.drawPixmap(pr, pm, QRectF(pm.rect()));
            p.restore();
        }
        if (!TaskbarSide::standing && cell.width() >= shelfSize(false).width())
        {
            const int x = shelfThumbRect(cell, n - 1).right() + 1 + 8;
            twoLines(p, QRectF(x, r.top(), r.right() - x, r.height()), textFont(Theme::Scale::FontSmall, true), numFont(Theme::Scale::FontCaption, false),
                     TXT("Полка"), TXT("Файлов: %1").arg(m_shelf.files.size()), meta);
        }
    }
    p.restore();
}

bool TaskbarWindow::shelfAway(const QString& path) const
{
    return path == m_shelfComing || std::any_of(m_shelfIn.cbegin(), m_shelfIn.cend(), [&path](const ShelfIn& f) { return f.path == path; });
}

QList<TaskbarWindow::RenderBtn> TaskbarWindow::eventButtonsOf(const QRectF& cell, const EventInfo& e) const
{
    if (e.kind == 8 && cell.width() >= eventSizeOf(e, false).width() - 1) // назад, пауза, вперёд
    {
        const qreal x = cell.right() - 4 - 84, y = cell.center().y() - 16;
        return {{1, QRectF(x, y, 28, 32)}, {2, QRectF(x + 28, y, 28, 32)}, {3, QRectF(x + 56, y, 28, 32)}};
    }
    if (e.kind != 1 || !Settings::get().taskbarShelf || cell.width() < eventSizeOf(e, false).width() - 1) // в тесноте кнопке нет места
        return {};
    return {{1, QRectF(cell.right() - 2 - eventBtnW(), cell.center().y() - EventBtn / 2.0, eventBtnW(), EventBtn)}};
}

// Снимок на полке сразу; капля только показывает, куда он делся
void TaskbarWindow::shotToShelf(const QString& file, const QString& store)
{
    QStringList now;
    const QString path = QDir::cleanPath(QFileInfo(file).absoluteFilePath()); // так пути записаны на полке
    if (file.isEmpty() || !ShelfStore::add(store, {file}, &now) || !now.contains(path, Qt::CaseInsensitive))
        return; // полка полна или занята: снимок остаётся на островке
    const QRectF from = spot(QStringLiteral("~event"));
    m_shelf.stamp = ShelfStore::stamp(store);
    hideEventIsland();
    setShelfFiles(now);
    flyShot(from, path);
}

void TaskbarWindow::flyShot(const QRectF& from, const QString& path)
{
    if (!shelfWanted())
        return;
    const auto aim = [this, path] {
        const int i = static_cast<int>(m_shelf.files.size() - 1 - m_shelf.files.indexOf(path));
        for (const Cell& c : m_layout.cells)
            if (m_items[c.item].widgetId == QLatin1String(ShelfId) && i >= 0 && i < shelfThumbs(c.rect))
                return QPointF(shelfThumbRect(c.rect, i).center());
        return QPointF();
    };
    m_shelfComing = path;
    fly({.from = from, .to = QLatin1String(ShelfId), .aim = aim, .fold = 160, .ms = 500, .landed = [this, path] {
             if (m_shelfComing == path)
                 m_shelfComing.clear();
             updateItem(QLatin1String(ShelfId));
         }});
}

void TaskbarWindow::flyFiles(const QStringList& files, const QPointF& from)
{
    if (!canAnimate() || !shelfWanted())
        return;
    QStringList dropped;
    for (const QString& f : files)
        dropped.append(QDir::cleanPath(QFileInfo(f).absoluteFilePath())); // так пути записаны на полке
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const int n = static_cast<int>(m_shelf.files.size());
    for (int i = 0; i < qMin(Thumbs, n); ++i)
        if (const QString& path = m_shelf.files[n - 1 - i]; dropped.contains(path, Qt::CaseInsensitive))
            m_shelfIn.append({path, from, now});
    if (m_shelfIn.isEmpty())
        return;
    startFly();
    if (m_previewAnim) // самопроверка: окон не показываем
        return;
    // Крупная картинка выше панели, поэтому рисует её отдельное окно
    for (const ShelfIn& f : std::as_const(m_shelfIn))
        if (f.at == now)
            DropWindow::picture([self = QPointer<TaskbarWindow>(this), f] {
                const QRectF r = self ? self->shelfInRect(f, QDateTime::currentMSecsSinceEpoch()) : QRectF();
                return r.isEmpty() ? QRectF() : TaskbarSide::real(r).translated(self->QWidget::mapToGlobal(QPoint(0, 0)));
            }, [self = QPointer<TaskbarWindow>(this), path = f.path, now] {
                // Картинка ещё читается: чистый лист не показываем, ждём её недолго
                const bool ready = self && (self->m_shelf.thumbs.contains(path) || QDateTime::currentMSecsSinceEpoch() - now > 150);
                return ready ? self->shelfPixmap(path) : QPixmap();
            }, ShelfInMs);
}

QRectF TaskbarWindow::shelfInRect(const ShelfIn& f, qint64 now) const
{
    const int i = static_cast<int>(m_shelf.files.size() - 1 - m_shelf.files.indexOf(f.path));
    for (const Cell& c : m_layout.cells)
        if (m_items[c.item].widgetId == QLatin1String(ShelfId) && i >= 0 && i < shelfThumbs(c.rect))
        {
            // Как в Проводнике: картинка файла над курсором, она и ложится на место
            const qreal big = ShelfInBig;
            const QRectF from(f.from.x() - big / 2, f.from.y() - big - 12, big, big);
            return TaskbarAnim::lerpRect(from, shelfThumbRect(c.rect, i), TaskbarAnim::easeInOutCubic(TaskbarAnim::progress(now - f.at, ShelfInMs)));
        }
    return {};
}

void TaskbarWindow::paintShelfIn(QPainter& p) const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const ShelfIn& f : m_shelfIn)
    {
        const QRectF r = shelfInRect(f, now);
        if (r.isEmpty())
            continue;
        const QPixmap pm = shelfPixmap(f.path);
        QPainterPath clip;
        clip.addRoundedRect(r, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
        p.save();
        p.setClipPath(clip, Qt::IntersectClip);
        p.drawPixmap(r, pm, QRectF(pm.rect()));
        p.restore();
    }
    p.restore();
}

QString TaskbarWindow::shelfTip() const
{
    if (m_shelf.offer)
        return {};
    QStringList names;
    for (int i = static_cast<int>(m_shelf.files.size()) - 1; i >= 0 && names.size() < 6; --i)
        names.append(fileName(m_shelf.files[i]));
    if (m_shelf.files.size() > names.size())
        names.append(TXT("Ещё %1").arg(m_shelf.files.size() - names.size()));
    return names.join(QLatin1Char('\n'));
}

// ---------- мышь ----------

static QList<ShelfFlyout::File> shelfList(const ShelfUi& u, const std::function<QPixmap(const QString&)>& icon)
{
    QList<ShelfFlyout::File> out;
    for (int i = static_cast<int>(u.files.size()) - 1; i >= 0; --i) // новые сверху
        out.append({u.files[i], fileName(u.files[i]), u.sizes.value(u.files[i], -1), u.missing.value(u.files[i]), icon(u.files[i])});
    return out;
}

void TaskbarWindow::feedShelf()
{
    auto* f = qobject_cast<ShelfFlyout*>(Flyout::current());
    if (!f)
        return;
    if (m_shelf.files.isEmpty())
        f->closeAnimated();
    else
        f->setFiles(shelfList(m_shelf, [this](const QString& p) { return shelfPixmap(p); }));
}

void TaskbarWindow::shelfStore(const std::function<bool(const QString&, QStringList*)>& op)
{
    const QString file = ShelfStore::filePath();
    QStringList now;
    if (!op(file, &now))
        return;
    m_shelf.stamp = ShelfStore::stamp(file);
    setShelfFiles(now);
}

void TaskbarWindow::openShelf()
{
    if (m_preview || m_shelf.files.isEmpty())
        return;
    const QString id = QLatin1String(ShelfId);
    if (Flyout* cur = Flyout::current(); cur && cur->triggerId() == id)
    {
        cur->closeAnimated();
        return;
    }
    const QRect anchor = islandOf(ShelfId);
    if (anchor.isNull())
        return;
    hideTip();
    auto* fly = new ShelfFlyout(flyLook(), shelfList(m_shelf, [this](const QString& p) { return shelfPixmap(p); }));
    fly->setTrigger(id, anchor);
    if (!m_shelfWork)
    {
        m_shelfWork = new FileWorkHost(this);
        connect(m_shelfWork, &FileWorkHost::finished, this, [this](const FileWork::Result& r) {
            if (r.made.isEmpty())
                return;
            const auto* f = qobject_cast<ShelfFlyout*>(Flyout::current());
            const bool all = f && f->all();
            shelfStore([&r](const QString& file, QStringList* now) { return ShelfStore::add(file, r.made, now); });
            if (auto* g = qobject_cast<ShelfFlyout*>(Flyout::current()); g && all) // иначе следующее действие взяло бы и готовые копии
                g->select(QDir::cleanPath(r.made.last()));
        });
    }
    m_shelfWork->attach(fly);
    connect(fly, &ShelfFlyout::removed, this, [this](const QString& path) {
        shelfStore([&path](const QString& f, QStringList* now) { return ShelfStore::remove(f, path, now); });
    }, Qt::QueuedConnection);
    connect(fly, &ShelfFlyout::dragOut, this, [this](const QString& path) { dragFile(path, shelfPixmap(path)); }, Qt::QueuedConnection);
    fly->popup(anchor);
    checkShelf(); // размеры могли измениться
}

QImage TaskbarWindow::shelfShot(int files, int panel, int sel, int permille)
{
    setPreviewShelf(files);
    static constexpr qint64 mb = 1048576;
    int i = 0;
    for (const QString& f : std::as_const(m_shelf.files))
        m_shelf.sizes.insert(f, QList<qint64>{184 * mb / 10, 3 * mb, 212 * mb, 42 * mb, mb}[i++ % 5]);
    const QList<ShelfFlyout::File> list = shelfList(m_shelf, [this](const QString& p) { return shelfPixmap(p); });
    return ShelfFlyout(m_look, list).snapshot(static_cast<ShelfFlyout::Do>(panel), list.value(sel).path, permille);
}

void TaskbarWindow::shelfMenu(const QPoint& pos, int globalX)
{
    if (m_shelf.files.isEmpty())
        return;
    hideTip();
    const auto apply = [this](const std::function<bool(const QString&, QStringList*)>& op) { shelfStore(op); };
    PanelMenu m(flyLook(), this);
    const auto addRemove = [this, apply](QAction* a, const QString& path) {
        connect(a, &QAction::triggered, this, [apply, path] { apply([&path](const QString& f, QStringList* now) { return ShelfStore::remove(f, path, now); }); });
    };
    if (const int i = shelfAt(pos); i >= 0)
        addRemove(m.addAction(TXT("Убрать с полки")), m_shelf.files[i]);
    else
    {
        PanelMenu* sub = m.addMenu(TXT("Убрать с полки"));
        for (int k = static_cast<int>(m_shelf.files.size()) - 1, n = 0; k >= 0 && n < MenuFiles; --k, ++n)
        {
            QString name = QFontMetrics(font()).elidedText(fileName(m_shelf.files[k]), Qt::ElideMiddle, 260);
            name.replace(QLatin1Char('&'), QStringLiteral("&&"));
            addRemove(sub->addAction(name), m_shelf.files[k]);
        }
    }
    connect(m.addAction(TXT("Очистить")), &QAction::triggered, this,
            [apply] { apply([](const QString& f, QStringList* now) { return ShelfStore::clear(f, now); }); });
    execMenu(m, globalX);
}

// Миниатюру тащат — один файл, за число или край острова — всю полку
void TaskbarWindow::shelfDrag(const QPoint& pos)
{
    if (m_shelf.dragging || m_shelf.offer || m_shelf.files.isEmpty())
        return;
    const int one = shelfAt(pos);
    QList<QUrl> urls;
    for (int i = 0; i < m_shelf.files.size(); ++i)
        if ((one < 0 || i == one) && !m_shelf.missing.value(m_shelf.files[i]))
            urls.append(QUrl::fromLocalFile(m_shelf.files[i]));
    if (urls.isEmpty())
        return;
    hideTip();
    auto* mime = new QMimeData;
    mime->setUrls(urls);
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->setPixmap(shelfPixmap(m_shelf.files[one >= 0 ? one : m_shelf.files.size() - 1]));
    drag->setHotSpot(QPoint(Thumb / 2, Thumb / 2));
    m_shelf.dragging = true;
    const QPointer<TaskbarWindow> self(this);
    drag->exec(Qt::CopyAction); // только копия: сами файлы не перемещаются
    if (!self)
        return;
    m_shelf.dragging = false;
    m_press = {}; // отпускание кнопки забрало перетаскивание
    m_pressButton = Qt::NoButton;
    m_pressIslKey.clear();
    m_hover = underMouse() ? hitAt(mapFromGlobal(QCursor::pos())) : Hit{};
    syncHover();
    checkShelf();
}

// ---------- чужое перетаскивание над панелью ----------

// Бросить можно только на полку. Над значком — удержание: одно окно поднимаем, несколько — превью
bool TaskbarWindow::dragOver(const QPoint& pos)
{
    // Ярлык или .exe над рядом программ — закрепление: щель вместо подъёма окон
    const int gap = dropSlot(pos);
    setDropGap(gap);
    if (gap >= 0)
    {
        setAutoOver(false);
        setMineOver({});
        m_hover = {};
        syncHover();
        if (m_shelf.holdTimer)
            m_shelf.holdTimer->stop();
        m_shelf.over.clear();
        schedulePreviewHide();
        return true;
    }
    const Hit h = hitAt(pos);
    const bool onAuto = h.item >= 0 && h.item < m_items.size() && m_items[h.item].widgetId == QLatin1String("auto");
    setAutoOver(onAuto);
    setMineOver(h.item >= 0 && h.item < m_items.size() && UserIsland::isMine(m_items[h.item].widgetId) ? m_items[h.item].widgetId : QString());
    if (!(h == m_hover))
    {
        m_hover = h;
        syncHover();
        update();
    }
    QString key;
    if (h.app >= 0 && h.app < m_layout.apps.size())
        key = m_state.groups.value(m_layout.apps[h.app].group).key;
    else if (m_shelf.forMenu && !m_menuOpen && Settings::get().startMenuKind != 1 && h.item >= 0 && h.item < m_items.size()
             && m_items[h.item].widgetId == QLatin1String("start"))
        key = QLatin1String(PanelDrag::StartKey);
    if (!m_shelf.holdTimer)
    {
        m_shelf.holdTimer = new QTimer(this);
        m_shelf.holdTimer->setSingleShot(true);
        connect(m_shelf.holdTimer, &QTimer::timeout, this, &TaskbarWindow::dragHeld);
    }
    if (m_shelf.over.set(key, m_clock.elapsed()))
    {
        if (key.isEmpty())
        {
            m_shelf.holdTimer->stop();
            schedulePreviewHide();
        }
        else
            m_shelf.holdTimer->start(PanelDrag::HoldMs);
    }
    if (onAuto)
        return autoReady();
    return m_shelf.offer && h.item >= 0 && h.item < m_items.size() && m_items[h.item].widgetId == QLatin1String(ShelfId)
           && m_shelf.files.size() < ShelfStore::MaxItems;
}

QString TaskbarWindow::searchDrop(const QPoint& pos, const QMimeData* data) const
{
    const Hit h = hitAt(pos);
    if (h.item < 0 || h.item >= m_items.size() || m_items[h.item].widgetId != QLatin1String("search") || !data)
        return {};
    // Файл — ищем похожие по имени без расширения, текст — первую строку
    if (const QStringList files = localFiles(data); !files.isEmpty())
        return QFileInfo(files.first()).completeBaseName();
    return data->hasText() && !data->hasUrls() ? data->text().trimmed().section(QLatin1Char('\n'), 0, 0).trimmed().left(120) : QString();
}

void TaskbarWindow::dragHeld()
{
    if (m_shelf.over.key() == QLatin1String(PanelDrag::StartKey))
    {
        if (m_preview || m_menuOpen) // открытое повторный сигнал закрыл бы
            return;
        WinShell::log(QStringLiteral("файл над «Пуском» — открываем меню"));
        WinShell::markDropOpen();
        emit startRequested();
        return;
    }
    for (int k = 0; k < m_layout.apps.size(); ++k)
    {
        const AppGroup g = m_state.groups.value(m_layout.apps[k].group);
        if (g.key != m_shelf.over.key())
            continue;
        const PanelDrag::Action a = PanelDrag::action(static_cast<int>(g.windows.size()));
        if (a == PanelDrag::Action::Raise)
        {
            hidePreview();
            PanelDrag::activate(g.windows.first());
            scheduleScan();
        }
        else if (a == PanelDrag::Action::Preview)
        {
            m_previewApp = k;
            showPreview(k, true);
        }
        return;
    }
}

void TaskbarWindow::dragEnterEvent(QDragEnterEvent* e)
{
    hideTip();
    appDragCancel();
    m_pinFiles = e->source() ? QStringList() : TaskbarOrder::targets(localFiles(e->mimeData())); // своё (с полки) не закрепляем
    m_shelf.forMenu = e->mimeData()->hasUrls();
    if (m_shelf.offerTimer)
        m_shelf.offerTimer->stop();
    // Своё не берём (файл уже на полке), кроме снимка, который тащат с островка
    if ((!e->source() || m_evtDrag) && Settings::get().taskbarShelf && !localFiles(e->mimeData()).isEmpty())
    {
        m_shelf.aim = TaskbarSide::flat(e->position().toPoint()).x();
        const bool shown = m_shelf.offer;
        setShelfOffer(true);
        if (shown) // вернулись раньше, чем остров погас
            shelfRelayout(shelfWanted());
    }
    dragMoveEvent(e);
}

int TaskbarWindow::shelfPlace() const
{
    if (m_shelf.offer && m_shelf.aim >= 0)
        return m_shelf.aim;
    return Settings::get().shelfPlace() >= 0 ? Settings::get().shelfPlace() : m_shelf.aim;
}

// Чужое перетаскивание до панели не доходит событиями. Узнаём по признакам: кнопку нажали в Проводнике или на рабочем столе,
// и мышь держит служебное окно OLE (или на экране картинка перетаскивания). src — окно, где нажали; помним, пока кнопка зажата
static bool explorerDragsFile(quintptr& src)
{
    if ((GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) == 0)
    {
        src = 0;
        return false;
    }
    if (!src)
    {
        POINT c = {};
        GetCursorPos(&c);
        const HWND at = WindowFromPoint(c);
        src = reinterpret_cast<quintptr>(at ? GetAncestor(at, GA_ROOT) : GetForegroundWindow());
    }
    const HWND from = reinterpret_cast<HWND>(src);
    wchar_t cls[64] = {};
    if (!GetClassNameW(from, cls, 64) || (wcscmp(cls, L"CabinetWClass") != 0 && wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0))
        return false;
    // У окон Проводника списки живут в своих потоках — смотрим и поток окна, и активный
    for (const DWORD thread : {GetWindowThreadProcessId(from, nullptr), DWORD(0)})
    {
        GUITHREADINFO gi = {};
        gi.cbSize = sizeof(gi);
        if (GetGUIThreadInfo(thread, &gi) && gi.hwndCapture && GetClassNameW(gi.hwndCapture, cls, 64) && wcscmp(cls, L"CLIPBRDWNDCLASS") == 0)
            return true;
    }
    const HWND image = FindWindowW(L"SysDragImage", nullptr);
    return image && IsWindowVisible(image);
}

void TaskbarWindow::pollFileDrag()
{
    if (Flyout::current() && !m_shelf.outside && !m_shelf.offer)
        return; // опрос кнопки съел бы быстрый щелчок мимо окошка, и оно бы не закрылось
    const bool on = Settings::get().taskbarShelf && !m_shelf.dragging && !m_evtDrag && explorerDragsFile(m_shelf.src);
    if (!on)
    {
        if (!std::exchange(m_shelf.outside, false) || !m_shelf.offer)
            return;
        if (!m_shelf.offerTimer)
        {
            m_shelf.offerTimer = new QTimer(this);
            m_shelf.offerTimer->setSingleShot(true);
            connect(m_shelf.offerTimer, &QTimer::timeout, this, [this] { setShelfOffer(false); });
        }
        m_shelf.offerTimer->start(PanelDrag::OfferGoneMs); // бросок на панель закончит сам
        return;
    }
    const QPoint at = mapFromGlobal(QCursor::pos());
    if (!m_shelf.outside)
    {
        m_shelf.outside = true;
        if (!m_shelf.offer)
            WinShell::log(QStringLiteral("полка: тянут файл — показываем «Положить сюда»"));
    }
    if (!m_shelf.offer)
    {
        if (!m_hide.state.shown) // спрятанная панель сама не выскакивает: появится, когда файл поднесут к краю
            return;
        m_shelf.aim = qBound(0, at.x(), width());
        setShelfOffer(true);
    }
}

void TaskbarWindow::shelfMove(const QPoint& pos)
{
    if (m_shelf.dragging || m_shelf.offer || m_shelf.files.isEmpty())
        return;
    const auto island = [this] {
        for (const Cell& c : std::as_const(m_layout.cells))
            if (m_items[c.item].widgetId == QLatin1String(ShelfId))
                return m_layout.islands[c.island].rect;
        return QRect();
    };
    constexpr int Out = 10;
    if (pos.y() < m_layout.top - Out || pos.y() > m_layout.top + 44 + Out) // повели из панели — это файлы
    {
        const QPoint from(m_shelf.moving ? island().center().x() + m_shelf.grab : m_pressPos.x(), m_pressPos.y());
        shelfMoveEnd();
        shelfDrag(from);
        return;
    }
    if (!m_shelf.moving)
    {
        if (qAbs(pos.x() - m_pressPos.x()) < qAbs(pos.y() - m_pressPos.y()))
            return; // тянут вверх — ждём, пока выйдут из панели
        m_shelf.moving = true;
        m_shelf.grab = m_pressPos.x() - island().center().x();
        hideTip();
        setCursor(Qt::SizeHorCursor);
    }
    m_shelf.aim = -1;
    Settings::get().shelfPlace() = qBound(0, pos.x() - m_shelf.grab, width());
    shelfRelayout(shelfWanted());
}

bool TaskbarWindow::shelfMoveEnd()
{
    if (!std::exchange(m_shelf.moving, false))
        return false;
    unsetCursor();
    shelfRelayout(shelfWanted()); // плавно в ближайшее свободное место
    saveShelfPlace();
    return true;
}

void TaskbarWindow::saveShelfPlace()
{
    if (m_preview)
        return;
    const int x = Settings::get().shelfPlace();
    const FileLock lock;
    Settings::get().load();
    Settings::get().shelfPlace() = x;
    Settings::get().save();
}

void TaskbarWindow::waitMove(const QPoint& pos)
{
    if (!m_wait.moving)
    {
        QRect island;
        for (const Cell& c : std::as_const(m_layout.cells))
            if (m_items[c.item].widgetId == QLatin1String("~wait"))
                island = m_layout.islands[c.island].rect;
        if (island.isNull())
            return;
        m_wait.moving = true;
        m_wait.grab = m_pressPos.x() - island.center().x();
        hideTip();
        if (Flyout* cur = Flyout::current(); cur && cur->triggerId() == QLatin1String("~wait"))
            cur->closeAnimated(); // список остался бы на старом месте
        setCursor(Qt::SizeHorCursor);
    }
    Settings::get().waitPlace() = qBound(0, pos.x() - m_wait.grab, width());
    relayout();
    update();
}

bool TaskbarWindow::waitMoveEnd()
{
    if (!std::exchange(m_wait.moving, false))
        return false;
    unsetCursor();
    relayout(); // плавно в ближайшее свободное место
    update();
    if (!m_preview)
    {
        const int x = Settings::get().waitPlace();
        const FileLock lock;
        Settings::get().load();
        Settings::get().waitPlace() = x;
        Settings::get().save();
    }
    return true;
}

// Файл ведут — подсказка идёт под мышью; у панели только по свободному месту
void TaskbarWindow::aimShelf(int x)
{
    if (!m_shelf.offer || m_dropAt >= 0)
        return;
    const qint64 now = m_clock.isValid() ? m_clock.elapsed() : 0;
    glideShelf(x, static_cast<int>(qBound(qint64(0), qint64(now - std::exchange(m_shelf.stepAt, now)), qint64(40))));
}

void TaskbarWindow::glideShelf(int x, int ms)
{
    constexpr qreal OutMs = 70, InMs = 110;
    const qreal veil = m_shelf.veil;
    if (m_shelf.slide != 0)
    {
        m_shelf.veil = qMax(0.0, veil - ms / OutMs);
        if (m_shelf.veil <= 0)
            m_shelf.slide = 0; // погасла — дальше загорается уже на новом месте
    }
    else
        m_shelf.veil = qMin(1.0, veil + ms / InMs);
    if (x == m_shelf.aim && veil == m_shelf.veil)
        return;
    m_shelf.step = std::abs(x - m_shelf.aim);
    m_shelf.aim = x;
    shelfRelayout(shelfWanted());
    m_shelf.step = 0;
}

void TaskbarWindow::dragMoveEvent(QDragMoveEvent* e)
{
    aimShelf(TaskbarSide::flat(e->position().toPoint()).x());
    // Всегда accept с действием: иначе следующие события не придут. IgnoreAction — курсор «нельзя»; Move не называем никогда
    const bool place = dragOver(TaskbarSide::flat(e->position().toPoint())) || !searchDrop(TaskbarSide::flat(e->position().toPoint()), e->mimeData()).isEmpty();
    const bool drop = place && (!e->source() || m_evtDrag) && (e->possibleActions() & Qt::CopyAction);
    e->setDropAction(drop ? Qt::CopyAction : Qt::IgnoreAction);
    e->accept();
}

void TaskbarWindow::dragLeaveEvent(QDragLeaveEvent* e)
{
    setDropGap(-1);
    m_pinFiles.clear();
    if (m_shelf.holdTimer)
        m_shelf.holdTimer->stop();
    m_shelf.over.clear();
    setAutoOver(false);
    setMineOver({});
    m_hover = {};
    syncHover();
    update();
    schedulePreviewHide(); // ушли на превью — оно останется
    if (m_shelf.offer && !m_shelf.outside) // ещё несут рядом — за островом следит pollFileDrag
    {
        if (!m_shelf.offerTimer)
        {
            m_shelf.offerTimer = new QTimer(this);
            m_shelf.offerTimer->setSingleShot(true);
            connect(m_shelf.offerTimer, &QTimer::timeout, this, [this] { setShelfOffer(false); });
        }
        m_shelf.offerTimer->start(PanelDrag::OfferGoneMs); // между островами есть зазор: не мигаем
    }
    e->accept();
}

void TaskbarWindow::dropEvent(QDropEvent* e)
{
    if (const QString find = searchDrop(TaskbarSide::flat(e->position().toPoint()), e->mimeData()); !find.isEmpty() && (e->possibleActions() & Qt::CopyAction))
    {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        if (m_shelf.holdTimer)
            m_shelf.holdTimer->stop();
        m_shelf.over.clear();
        setShelfOffer(false);
        openSearch(find);
        return;
    }
    const bool drop = dragOver(TaskbarSide::flat(e->position().toPoint())) && (!e->source() || m_evtDrag) && (e->possibleActions() & Qt::CopyAction);
    const QStringList files = drop ? localFiles(e->mimeData()) : QStringList();
    e->setDropAction(drop ? Qt::CopyAction : Qt::IgnoreAction);
    e->accept();
    if (m_shelf.holdTimer)
        m_shelf.holdTimer->stop();
    m_shelf.over.clear();
    const bool onAuto = m_autoOver;
    const QString onMine = m_mineOver;
    setAutoOver(false);
    setMineOver({});
    const int gap = drop ? m_dropAt : -1;
    const QStringList pin = std::exchange(m_pinFiles, {});
    if (gap >= 0)
        pinFiles(pin, gap);
    else if (onAuto)
        autoDrop(files);
    else if (!onMine.isEmpty())
        mineDrop(onMine, files);
    else if (!files.isEmpty())
        shelfDrop(files, TaskbarSide::flat(e->position()), ShelfStore::filePath());
    setShelfOffer(false);
}

// Файлы на полке сразу; миниатюры только показывают, куда они легли
void TaskbarWindow::shelfDrop(const QStringList& files, const QPointF& at, const QString& store)
{
    QStringList now;
    if (!ShelfStore::add(store, files, &now))
        return;
    if (m_shelf.offer) // куда положили, там полка и остаётся, даже если раньше стояла в другом месте
        for (const Cell& c : std::as_const(m_layout.cells))
            if (m_items[c.item].widgetId == QLatin1String(ShelfId))
            {
                Settings::get().shelfPlace() = qBound(0, m_layout.islands[c.island].rect.center().x(), width());
                saveShelfPlace();
                break;
            }
    m_shelf.stamp = ShelfStore::stamp(store);
    setShelfFiles(now);
    setShelfOffer(false);
    flyFiles(files, at);
}

// ---------- снимки и проверка ----------

void TaskbarWindow::setPreviewShelf(int files)
{
    static const char* Names[] = {"Макет.docx", "Сцена.uproject", "Звук.wav", "Кадр_01.png", "Кадр_02.png"};
    m_shelf.offer = files <= 0;
    m_shelf.files.clear();
    m_shelf.thumbs.clear();
    m_shelf.missing.clear();
    for (int i = 0; i < files; ++i)
    {
        const QString path = QStringLiteral("C:/demo/%1_%2").arg(i).arg(QString::fromUtf8(Names[(i + 5 - files % 5) % 5]));
        m_shelf.files.append(path);
        if (!path.endsWith(QLatin1String(".png")))
            continue;
        QImage img(Thumb * 2, Thumb * 2, QImage::Format_RGB32); // выдуманный кадр: небо и холм
        img.fill(QColor(0x4B, 0x5F, 0x8A));
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xE8, 0xD9, 0xB0));
        p.drawEllipse(QRectF(32, 8, 14, 14));
        p.setBrush(QColor(i % 2 ? 0x2F : 0x6E, 0x7A, 0x5C));
        p.drawEllipse(QRectF(-16, 34, 76, 50));
        p.end();
        m_shelf.thumbs.insert(path, QPixmap::fromImage(img));
    }
}

void TaskbarWindow::selfTestShelf(QStringList& bad)
{
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("полка на панели: ") + what;
    };
    // Чистая логика удержания
    check(PanelDrag::action(0) == PanelDrag::Action::None && PanelDrag::action(1) == PanelDrag::Action::Raise && PanelDrag::action(3) == PanelDrag::Action::Preview,
          QStringLiteral("выбор действия по числу окон"));
    PanelDrag::Hold hold;
    check(hold.set(QStringLiteral("a"), 1000) && !hold.set(QStringLiteral("a"), 1200) && !hold.due(1399) && hold.due(1400), QStringLiteral("удержание 400 мс"));
    check(hold.set(QStringLiteral("b"), 1500) && !hold.due(1899) && hold.due(1900), QStringLiteral("смена цели начинает отсчёт заново"));
    check(hold.set(QString(), 2000) && !hold.due(9000), QStringLiteral("мимо значков действия нет"));

    // Общий файл: две стороны правят по очереди, чужое не теряется
    {
        QTemporaryDir dir;
        const QString f = dir.filePath(QStringLiteral("widgets/shelf.json"));
        QStringList menu, panel;
        check(ShelfStore::read(f, menu) && menu.isEmpty(), QStringLiteral("нет файла — пустая полка"));
        check(ShelfStore::add(f, {QStringLiteral("C:/a/1.txt")}, &menu), QStringLiteral("запись меню"));
        check(ShelfStore::add(f, {QStringLiteral("C:/a/2.txt"), QStringLiteral("C:/A/1.TXT")}, &panel) && panel.size() == 2, QStringLiteral("панель добавила без повторов"));
        check(ShelfStore::add(f, {QStringLiteral("//server/share/3.txt")}, &menu) && menu.size() == 3, QStringLiteral("меню не затёрло добавленное панелью"));
        check(ShelfStore::remove(f, QStringLiteral("C:/a/1.txt"), &panel) && panel.size() == 2 && ShelfStore::read(f, menu) && menu == panel, QStringLiteral("удаление видно обеим сторонам"));
        check(ShelfStore::clear(f, &panel) && ShelfStore::read(f, menu) && menu.isEmpty(), QStringLiteral("очистка"));
        QFile broken(f);
        if (broken.open(QIODevice::WriteOnly))
            broken.write("{broken");
        broken.close();
        menu = {QStringLiteral("x")};
        check(!ShelfStore::read(f, menu) && menu.size() == 1 && !ShelfStore::add(f, {QStringLiteral("C:/a/4.txt")}) && broken.size() == 7,
              QStringLiteral("битый файл не перезаписывается"));
    }

    // Раскладка острова
    Settings& st = Settings::get();
    const int savedMode = st.taskbarMode;
    const bool savedShelf = st.taskbarShelf;
    const QList<TaskbarItem> savedItems = m_items;
    const State savedState = m_state;
    const QSize savedSize = size();
    st.taskbarShelf = true;
    m_state = demoState();
    m_shelf = ShelfUi();
    const auto snapshot = [this] {
        QHash<QString, QRect> out;
        for (const Cell& c : std::as_const(m_layout.cells))
            out.insert(m_items[c.item].instanceId, m_layout.islands[c.island].rect);
        return out;
    };
    const auto overlaps = [this] {
        for (int i = 0; i < m_layout.islands.size(); ++i)
            for (int j = i + 1; j < m_layout.islands.size(); ++j)
                if (m_layout.islands[i].rect.intersects(m_layout.islands[j].rect))
                    return true;
        return false;
    };
    for (int mode = 0; mode <= 2; ++mode)
        for (const int w : {1600, 2560, 3440})
        {
            st.taskbarMode = mode;
            QWidget::resize(w, height());
            m_islSnap.clear();
            m_items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                         {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                         {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 1},
                                         {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true);
            relayout();
            const QString tag = QStringLiteral("режим %1, ширина %2: ").arg(mode).arg(w);
            const QHash<QString, QRect> before = snapshot();
            const QString id = QLatin1String(ShelfId);
            check(!before.contains(id), tag + QStringLiteral("пустая полка — острова нет"));
            for (const int files : {0, 1, 5})
            {
                setPreviewShelf(files);
                relayout();
                const QHash<QString, QRect> now = snapshot();
                const QString t = tag + QStringLiteral("файлов %1: ").arg(files);
                check(now.contains(id) && (w < 2560 || now.value(id).left() > now.value(QStringLiteral("ap")).right()), t + QStringLiteral("остров не на стороне часов"));
                check(!overlaps() && std::all_of(before.keyBegin(), before.keyEnd(), [&now, &before](const QString& k) { return now.value(k) == before.value(k); }),
                      t + QStringLiteral("перекрытие или острова сдвинулись"));
                for (const TaskbarItem& it : realItems())
                    check(it.widgetId != id, t + QStringLiteral("временный остров ушёл на запись"));
                for (const Cell& c : std::as_const(m_layout.cells))
                    if (m_items[c.item].widgetId == id && files > 0)
                        check(shelfThumbs(c.rect) == qMin(3, files) && c.rect.contains(shelfThumbRect(c.rect, shelfThumbs(c.rect) - 1))
                                  && shelfAt(shelfThumbRect(c.rect, 0).center()) == files - 1,
                              t + QStringLiteral("миниатюры"));
            }
            // Вместе с временным островом события
            setPreviewEvent(1);
            relayout();
            check(!overlaps() && snapshot().contains(id), tag + QStringLiteral("полка и снимок вместе"));
            m_evtOn = false;
            m_evt = EventInfo();
            // Перенос групп убирает остров и возвращает
            dropOverlays();
            relayout();
            check(!snapshot().contains(id), tag + QStringLiteral("при переносе групп остров не убран"));
            releaseShelfHold();
            check(snapshot().contains(id), tag + QStringLiteral("после переноса остров не вернулся"));
            setPreviewFocus(1867, 50);
            relayout();
            check(!snapshot().contains(id), tag + QStringLiteral("в «Фокусе» острова быть не должно"));
            m_focusEnd = 0;
            m_gameShow = true;
            relayout();
            check(!snapshot().contains(id), tag + QStringLiteral("поверх игры острова быть не должно"));
            m_gameShow = false;
            st.taskbarShelf = false;
            relayout();
            check(!snapshot().contains(id), tag + QStringLiteral("настройка выключена, а остров есть"));
            st.taskbarShelf = true;
            m_shelf = ShelfUi();
            relayout();
            check(snapshot() == before, tag + QStringLiteral("соседи не вернулись"));
        }
    m_focusMin = 50;
    m_prevFocusMs = 0;
    st.taskbarMode = savedMode;
    st.taskbarShelf = savedShelf;
    m_items = savedItems;
    m_state = savedState;
    m_islSnap.clear();
    QWidget::resize(savedSize);
    relayout();

    { // Брошенный файл встаёт на полку; настоящую полку не трогаем
        QTemporaryDir dir;
        const auto undo = qScopeGuard(stageFlights(Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                                                      {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                                                      {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 1}}, true)));
        st.taskbarShelf = true;
        m_shelf = ShelfUi();
        const QString store = dir.filePath(QStringLiteral("shelf.json"));
        const QString a = dir.filePath(QStringLiteral("a.txt")), b = dir.filePath(QStringLiteral("b.txt"));
        setShelfOffer(true);
        shelfDrop({a, b}, QPointF(1900, 30), store);
        QStringList saved;
        check(ShelfStore::read(store, saved) && saved.size() == 2 && m_shelf.files == saved && !m_shelf.offer, QStringLiteral("файлы на полке, пока миниатюры летят"));
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        check(m_shelfIn.size() == 2 && shelfAway(saved.last()) && m_hops.isEmpty(), QStringLiteral("летят две миниатюры, капли нет"));
        if (m_shelfIn.size() == 2)
        {
            const QRectF start = shelfInRect(m_shelfIn.first(), m_shelfIn.first().at), end = shelfInRect(m_shelfIn.first(), now + ShelfInMs + 1);
            check(!end.isEmpty() && start.width() > end.width() && qAbs(start.center().x() - 1900) < 1, QStringLiteral("миниатюра уменьшается от точки отпускания"));
            for (ShelfIn& f : m_shelfIn)
                f.at -= ShelfInMs;
            flyStep();
        }
        check(m_shelfIn.isEmpty() && !shelfAway(saved.value(0)), QStringLiteral("долетели — миниатюры на месте"));
        st.noMotion = true;
        shelfDrop({dir.filePath(QStringLiteral("c.txt"))}, QPointF(1900, 30), store);
        check(m_shelf.files.size() == 3 && m_shelfIn.isEmpty(), QStringLiteral("без анимаций — сразу"));
        m_shelf = ShelfUi();
    }
    { // Файл поднесли — остров под мышью; рядом стоит смирно, увели далеко — переезжает
        const auto undo = qScopeGuard(stageFlights(Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                                                      {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                                                      {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 1},
                                                                      {QStringLiteral("cl"), QStringLiteral("clock"), 1, 2, 1}}, true)));
        st.taskbarShelf = true;
        m_shelf = ShelfUi();
        QWidget::resize(3440, height());
        relayout();
        const auto spot = [this] {
            for (const Cell& c : std::as_const(m_layout.cells))
                if (m_items[c.item].widgetId == QLatin1String(ShelfId))
                    return m_layout.islands[c.island].rect;
            return QRect();
        };
        const auto alone = [this, &spot] {
            const QRect r = spot();
            int n = 0;
            for (const Island& is : std::as_const(m_layout.islands))
                n += is.rect.width() > 0 && is.rect.intersects(r);
            return n == 1 && r.left() >= 0 && r.right() < width();
        };
        QMimeData file;
        file.setUrls({QUrl::fromLocalFile(QStringLiteral("C:/demo/a.txt"))});
        const auto enter = [this, &file](int x) {
            QDragEnterEvent e(QPoint(x, height() / 2), Qt::CopyAction, &file, Qt::LeftButton, Qt::NoModifier);
            dragEnterEvent(&e);
            return e.dropAction() == Qt::CopyAction;
        };
        for (const int x : {500, 1000, 2400, 2900})
        {
            const bool taken = enter(x);
            const QRect r = spot();
            check(taken && r.left() <= x && r.right() >= x && alone(), QStringLiteral("поднесли к %1 — остров %2…%3, принял %4").arg(x).arg(r.left()).arg(r.right()).arg(taken));
            m_shelf.offer = false;
            relayout();
        }
        enter(1000);
        const QRect first = spot();
        {
            // Файл ведут мелкими шагами: подсказка под мышью без отставания, у панели — по свободному месту, выше — над чем угодно
            const bool savedAnim = m_previewAnim, savedMotion = std::exchange(st.noMotion, false);
            const auto face = [this] {
                for (const ShownIsland& is : std::as_const(m_shown.islands))
                    if (is.key == QLatin1String(ShelfId))
                        return is;
                return ShownIsland();
            };
            m_previewAnim = true;
            glideShelf(first.center().x(), 10);
            for (int i = 0; i < 40; ++i)
                glideShelf(first.center().x(), 10);
            check(face().alpha > 0.99, QStringLiteral("подсказка проявилась: %1").arg(face().alpha));
            int over = 0, lag = 0, hops = 0, was = face().rect.center().x();
            for (int dir : {7, -7}) // через всю панель туда и обратно
                for (int x = dir > 0 ? 20 : width() - 20; x > 0 && x < width(); x += dir)
                {
                    glideShelf(x, 10);
                    const ShownIsland f = face();
                    const int at = qRound(f.rect.center().x());
                    if (f.alpha > 0.01)
                        for (int k = 0; k < m_layout.islands.size(); ++k) // соседи — по раскладке: их движение здесь на паузе
                            over += m_layout.islands[k].rect.width() > 0 && islandKeyAt(m_layout, k) != f.key && f.rect.intersects(QRectF(m_layout.islands[k].rect));
                    if (qAbs(at - was) > 60 && f.alpha > 0.1)
                        ++hops; // видимый прыжок
                    if (qAbs(spot().center().x() - x) <= 1 && m_shelf.slide == 0)
                        lag = qMax(lag, qAbs(at - x));
                    was = at;
                }
            check(over == 0, QStringLiteral("подсказка заехала на соседа, раз: %1").arg(over));
            check(hops <= 1, QStringLiteral("подсказка видимо прыгает, раз: %1").arg(hops)); // первый шаг — мышь сразу в начале панели
            check(lag <= 1, QStringLiteral("на свободном месте отстаёт на %1").arg(lag));
            m_previewAnim = savedAnim;
            st.noMotion = savedMotion;
            shelfRelayout(shelfWanted());
        }
        aimShelf(2600);
        check(spot().left() <= 2600 && spot().right() >= 2600 && alone(), QStringLiteral("увели далеко — остров под мышью"));
        for (const Island& is : QList<Island>(m_layout.islands)) // над занятым — в ближайшем просвете, ни на кого не налезая
            if (is.rect.width() > 0 && !is.rect.intersects(spot()))
            {
                m_shelf.offer = false;
                relayout();
                enter(is.rect.center().x());
                check(alone(), QStringLiteral("над островом %1 — налезает").arg(is.rect.left()));
            }
        if (m_shelf.offerTimer)
            m_shelf.offerTimer->stop();
        if (m_shelf.holdTimer)
            m_shelf.holdTimer->stop();
        m_pinFiles.clear();
        m_shelf = ShelfUi();
        m_hover = {};
        relayout();
    }
    { // «Полку» двигают вбок; место помнится и после «Положить сюда»
        const auto undo = qScopeGuard(stageFlights(Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                                                      {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                                                      {QStringLiteral("cl"), QStringLiteral("clock"), 1, 2, 1}}, true)));
        const int savedX = st.shelfPlace();
        const bool savedPreview = std::exchange(m_preview, true); // на диск не пишем
        st.taskbarShelf = true;
        st.shelfPlace() = -1;
        m_shelf = ShelfUi();
        m_shelf.files = {QStringLiteral("C:/demo/a.txt")};
        QWidget::resize(3440, height());
        relayout();
        const auto spot = [this] {
            for (const Cell& c : std::as_const(m_layout.cells))
                if (m_items[c.item].widgetId == QLatin1String(ShelfId))
                    return m_layout.islands[c.island].rect;
            return QRect();
        };
        const QRect was = spot();
        m_pressPos = was.center();
        shelfMove(was.center() + QPoint(400, 2));
        check(m_shelf.moving && qAbs(spot().center().x() - was.center().x() - 400) <= 1, QStringLiteral("полку двигают вбок: %1 → %2").arg(was.center().x()).arg(spot().center().x()));
        {
            // Анимация включена, как на экране: сначала мелко по пустому месту, потом через занятые — остров под мышью на каждом шаге
            const bool savedAnim = std::exchange(m_previewAnim, true), savedMotion = std::exchange(st.noMotion, false);
            int worst = 0, seen = 0;
            QList<int> path;
            for (int d = 400; d <= 520; d += 3)
                path.append(d);
            for (int d = 520; d >= -900; d -= 40)
                path.append(d);
            QElapsedTimer took;
            took.start();
            for (const int d : std::as_const(path))
            {
                shelfMove(was.center() + QPoint(d, 2));
                worst = qMax(worst, qAbs(spot().center().x() - was.center().x() - d));
                for (const ShownIsland& is : std::as_const(m_shown.islands))
                    if (is.key == QLatin1String(ShelfId))
                    {
                        ++seen;
                        worst = qMax(worst, qAbs(qRound(is.rect.center().x()) - was.center().x() - d));
                    }
            }
            const double perStep = double(took.nsecsElapsed()) / 1e6 / path.size();
            check(worst <= 1 && seen == path.size(), QStringLiteral("полка в руке отстаёт от мыши на %1, видна %2 из %3").arg(worst).arg(seen).arg(path.size()));
            fprintf(stderr, "shelf step %.2f ms, worst %d, seen %d/%d\n", perStep, worst, seen, int(path.size()));
            m_previewAnim = savedAnim;
            st.noMotion = savedMotion;
            shelfMove(was.center() + QPoint(400, 2));
        }
        check(shelfMoveEnd() && !shelfMoveEnd() && qAbs(spot().center().x() - was.center().x() - 400) <= 1, QStringLiteral("отпустили — осталась на месте"));
        m_shelf.aim = 600;
        m_shelf.offer = true;
        relayout();
        const int under = spot().center().x();
        m_shelf.offer = false;
        relayout();
        check(qAbs(under - 600) < 100 && qAbs(spot().center().x() - was.center().x() - 400) <= 1, QStringLiteral("несут файл — под мышью, потом на своё место"));
        { // Файл над «Пуском» — ждём и открываем меню; текст или открытое меню — нет
            QPoint start;
            for (const Cell& c : std::as_const(m_layout.cells))
                if (m_items[c.item].widgetId == QLatin1String("start"))
                    start = c.rect.center();
            const auto held = [&](bool file, bool open) {
                m_shelf.over.clear();
                m_shelf.forMenu = file;
                const bool was = std::exchange(m_menuOpen, open);
                dragOver(start);
                m_menuOpen = was;
                return m_shelf.over.key() == QLatin1String(PanelDrag::StartKey);
            };
            const int kind = std::exchange(st.startMenuKind, 0);
            check(!start.isNull() && held(true, false) && !held(false, false) && !held(true, true), QStringLiteral("файл над «Пуском» должен открывать меню"));
            st.startMenuKind = kind;
            m_shelf.holdTimer->stop();
            m_shelf.over.clear();
            m_shelf.forMenu = false;
            m_hover = {};
        }
        { // Бросили — полка остаётся там, а не на прежнем месте; пока файл над островком — светлая заливка
            QTemporaryDir dir;
            const QString store = dir.filePath(QStringLiteral("shelf.json")), one = dir.filePath(QStringLiteral("one.txt"));
            QFile(one).open(QIODevice::WriteOnly);
            const bool savedInk = std::exchange(st.taskbarInk, true);
            m_shelf.aim = 2300;
            m_shelf.offer = true;
            relayout();
            const int hint = spot().center().x();
            m_hover = hitAt(spot().center());
            m_preview = false;
            const QString lit = inkTarget();
            m_hover = {};
            const QString off = inkTarget();
            m_preview = true;
            check(!lit.isEmpty() && off.isEmpty(), QStringLiteral("файл над «Положить сюда» — заливка, увели — погасла"));
            shelfDrop({one}, QPointF(2300, 30), store);
            check(!m_shelf.offer && qAbs(spot().center().x() - hint) <= 1 && qAbs(hint - 2300) < 100, QStringLiteral("положили у %1 — полка встала у %2").arg(hint).arg(spot().center().x()));
            st.taskbarInk = savedInk;
            m_shelfIn.clear();
            // Музыка заиграла прямо на этом месте — полка сторонится, замолчала — возвращается
            const auto items = m_items;
            const bool wasPlayer = std::exchange(m_state.playerPresent, true);
            m_items.insert(2, {QStringLiteral("pl"), QStringLiteral("player"), 8, 2, 1});
            const auto player = [this] {
                for (const Cell& c : std::as_const(m_layout.cells))
                    if (m_items[c.item].widgetId == QLatin1String("player"))
                        return m_layout.islands[c.island].rect;
                return QRect();
            };
            relayout();
            const int over = player().center().x();
            m_state.playerPresent = false;
            st.shelfPlace() = over;
            relayout();
            const int quiet = spot().center().x();
            m_state.playerPresent = true;
            relayout();
            const QRect music = player();
            const bool apart = !music.isNull() && !music.intersects(spot());
            const int aside = spot().center().x();
            m_state.playerPresent = false;
            relayout();
            check(apart && aside != quiet && qAbs(spot().center().x() - quiet) <= 1 && qAbs(quiet - over) <= 1, QStringLiteral("плеер появился и ушёл: полка %1 → %2 → %3").arg(quiet).arg(aside).arg(spot().center().x()));
            m_state.playerPresent = wasPlayer;
            m_items = items;
            relayout();
        }
        m_shelf = ShelfUi();
        { // «Ждёт вас» двигают так же
            const int savedWaitX = std::exchange(st.waitPlace(), -1);
            const bool savedWait = std::exchange(st.taskbarWait, true);
            const auto savedItems = m_wait.items;
            PanelWait::Item one;
            one.what = PanelWait::What::Note;
            one.key = one.title = QStringLiteral("demo");
            m_wait.items = {one};
            relayout();
            const auto at = [this] {
                for (const Cell& c : std::as_const(m_layout.cells))
                    if (m_items[c.item].widgetId == QLatin1String("~wait"))
                        return m_layout.islands[c.island].rect;
                return QRect();
            };
            const QRect from = at();
            m_pressPos = from.center();
            waitMove(from.center() - QPoint(900, 0));
            const int hand = at().center().x();
            check(!from.isNull() && m_wait.moving && qAbs(hand - from.center().x() + 900) <= 1, QStringLiteral("«Ждёт вас» идёт под мышью: %1 → %2").arg(from.center().x()).arg(hand));
            check(waitMoveEnd() && !waitMoveEnd() && qAbs(at().center().x() - hand) <= 1, QStringLiteral("«Ждёт вас» отпустили — остался на месте"));
            m_wait.items = savedItems;
            st.waitPlace() = savedWaitX;
            st.taskbarWait = savedWait;
        }
        m_preview = savedPreview;
        st.shelfPlace() = savedX;
        m_shelf = ShelfUi();
        m_press = {};
        relayout();
    }
    { // Раскрытый звук остаётся на месте: ужимается плеер у края, а не уезжает «Пуск»
        const auto undo = qScopeGuard(stageFlights(Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                                                      {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                                                      {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 0},
                                                                      {QStringLiteral("pl"), QStringLiteral("player"), 8, 2, 0},
                                                                      {QStringLiteral("cl"), QStringLiteral("clock"), 1, 2, 0}}, true)));
        const bool savedExpand = std::exchange(st.taskbarSoundExpand, true), wasPlayer = std::exchange(m_state.playerPresent, true), wasOpen = std::exchange(m_sndOpen, false);
        QWidget::resize(1920, height());
        const auto at = [this](const char* id) {
            for (const Cell& c : std::as_const(m_layout.cells))
                if (m_items[c.item].widgetId == QLatin1String(id))
                    return c.rect;
            return QRect();
        };
        for (TaskbarItem& it : m_items) // вплотную к программам: справа от них почти нет запаса
            if (it.widgetId == QLatin1String("sound"))
            {
                it.anchor = 5;
                it.dx = 20;
            }
        relayout();
        const QRect s0 = at("sound"), a0 = at("start"), p0 = at("player");
        m_sndOpen = true;
        relayout();
        const QRect s1 = at("sound"), a1 = at("start"), p1 = at("player");
        m_sndOpen = false;
        relayout();
        check(!s0.isNull() && !p0.isNull() && s1.width() > s0.width() && s1.left() == s0.left() && a1 == a0,
              QStringLiteral("звук раскрылся не на месте: %1 → %2, «Пуск» %3 → %4, плеер %5 → %6").arg(s0.left()).arg(s1.left()).arg(a0.left()).arg(a1.left()).arg(p0.width()).arg(p1.width()));
        check(at("sound") == s0 && at("start") == a0 && at("player") == p0, QStringLiteral("после закрытия звука островки не вернулись"));
        // Три устройства не влезают справа, список — влезает: островок не сдвигается
        const auto outs = std::exchange(m_sndOuts, {{QStringLiteral("a"), QStringLiteral("Проводные наушники"), true, 3}, {QStringLiteral("b"), QStringLiteral("NVIDIA Broadcast"), false, 1}, {QStringLiteral("c"), QStringLiteral("Монитор"), false, 9}});
        const auto shorts = std::exchange(m_sndOutShort, {QStringLiteral("Проводные наушники"), QStringLiteral("NVIDIA Broadcast"), QStringLiteral("Монитор")});
        bool still = true, list = false, segs = false;
        for (int w = 1500; w <= 3440; w += 20)
        {
            QWidget::resize(w, height());
            m_sndOpen = false;
            relayout();
            const int l0 = at("sound").left();
            m_sndOpen = true;
            relayout();
            const int l1 = at("sound").left();
            list = list || (m_sndCompact && l1 == l0);
            segs = segs || (!m_sndCompact && l1 == l0);
            still = still && (l1 == l0 || w < 1900);
        }
        check(still && list && segs, QStringLiteral("звук с тремя устройствами сдвигается: на месте %1, список %2, кнопки %3").arg(still).arg(list).arg(segs));
        m_sndOuts = outs;
        m_sndOutShort = shorts;
        st.taskbarSoundExpand = savedExpand;
        m_state.playerPresent = wasPlayer;
        m_sndOpen = wasOpen;
        QWidget::resize(3440, height());
        relayout();
    }
    { // Снимок экрана — в полку кнопкой островка
        QTemporaryDir dir;
        const auto undo = qScopeGuard(stageFlights(Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                                                      {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                                                      {QStringLiteral("sn"), QStringLiteral("sound"), 1, 2, 1}}, true)));
        m_shelf = ShelfUi();
        const QString store = dir.filePath(QStringLiteral("shelf.json"));
        const QString shot = dir.filePath(QStringLiteral("shot.png"));
        const auto show = [this] {
            setPreviewEvent(1);
            m_previewAnim = false;
            relayout();
            m_previewAnim = true;
        };
        const auto buttons = [this] {
            for (const Cell& c : std::as_const(m_layout.cells))
                if (m_items[c.item].widgetId == QLatin1String("~event"))
                {
                    const QList<RenderBtn> b = eventButtons(QRectF(c.rect));
                    return b.size() == 1 && hitAt(b.first().rect.center().toPoint()).part == 1 && QRectF(c.rect).contains(b.first().rect);
                }
            return false;
        };
        st.taskbarShelf = false;
        show();
        check(!buttons(), QStringLiteral("полка выключена — кнопки «в полку» нет"));
        st.taskbarShelf = true;
        show();
        check(buttons(), QStringLiteral("кнопка «в полку» нажимается"));
        shotToShelf(shot, store);
        QStringList saved;
        check(ShelfStore::read(store, saved) && saved.size() == 1 && m_shelf.files == saved && !m_evtOn, QStringLiteral("снимок на полке сразу"));
        check(m_hops.size() == 1 && m_hops.first().to == QLatin1String(ShelfId) && m_hops.first().ms == 500 && shelfAway(saved.value(0)), QStringLiteral("капля летит на полку"));
        check(landHops() == 1 && m_hops.isEmpty() && !shelfAway(saved.value(0)), QStringLiteral("долетела один раз"));
        st.noMotion = true;
        show();
        shotToShelf(dir.filePath(QStringLiteral("shot2.png")), store);
        check(m_shelf.files.size() == 2 && m_hops.isEmpty() && m_shelfComing.isEmpty(), QStringLiteral("снимок без анимаций"));
        m_evtOn = false;
        m_evt = EventInfo();
        m_shelf = ShelfUi();
    }
}
