#include "RecentRow.h"

#include "Config.h"
#include "HoverFade.h"
#include "Lang.h"
#include "RecentProjects.h"
#include "Shell.h"
#include "Skin.h"
#include "Theme.h"
#include "widgets/PathCheck.h"
#include "widgets/RecentLinks.h"

#include <QAbstractButton>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <algorithm>
#include <atomic>
#include <thread>

#include <objbase.h>
#include <shlwapi.h>

namespace
{
    constexpr int Gap = 10, PlateH = 44, PlateTop = 20;
    constexpr int PlateMin = 170, PlateMax = 320;
    constexpr int MaxLinks = 200;

    bool s_blocked = false;
    std::atomic_bool s_netBusy{false};   // сетевая папка может отвечать долго: больше одного ожидания не держим

    // Чем открывается файл — по реестру, сам файл не читается. «Microsoft PowerPoint 2024» → «PowerPoint»
    QString appName(const QString& suffix)
    {
        if (suffix.isEmpty())
            return {};
        if (suffix == QLatin1String("uproject"))
            return QStringLiteral("Unreal");
        if (suffix == QLatin1String("aep") || suffix == QLatin1String("aepx"))
            return QStringLiteral("After Effects");
        const std::wstring ext = (QLatin1Char('.') + suffix).toStdWString();
        wchar_t buf[256];
        DWORD len = DWORD(std::size(buf));
        if (FAILED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_FRIENDLYAPPNAME, ext.c_str(), nullptr, buf, &len)))
            return {};
        static const QRegularExpression brand(QStringLiteral("^(Microsoft|Adobe) |\\s+(20\\d\\d|\\d+(\\.\\d+)+)$"));
        return QString::fromWCharArray(buf).remove(brand).trimmed();
    }

    RecentItem::Kind kindOf(const QString& suffix, bool dir)
    {
        static const QStringList pictures{"png", "jpg", "jpeg", "gif", "bmp", "webp", "tif", "tiff", "heic", "exr", "tga"};
        static const QStringList videos{"mp4", "mov", "avi", "mkv", "webm", "wmv"};
        static const QStringList audio{"mp3", "wav", "flac", "ogg", "m4a", "aac"};
        if (dir)
            return RecentItem::Folder;
        return pictures.contains(suffix) ? RecentItem::Picture
               : videos.contains(suffix) ? RecentItem::Video
               : audio.contains(suffix)  ? RecentItem::Audio
                                         : RecentItem::File;
    }

    RecentItem makeItem(const QString& path, const QDateTime& used, bool dir)
    {
        RecentItem it;
        const QFileInfo fi(path);
        it.name = fi.fileName().isEmpty() ? QDir::toNativeSeparators(path) : fi.fileName();
        it.path = path;
        it.used = used;
        const QString suffix = dir ? QString() : fi.suffix().toLower();
        it.kind = kindOf(suffix, dir);
        if (it.kind == RecentItem::File)
            it.program = appName(suffix);
        return it;
    }

    // Только в фоне. remote — сетевые цели (отдельным заходом, чтобы не задерживать локальные)
    QList<RecentItem> collect(const QString& dir, const QList<RecentProjects::Project>& projects, bool remote)
    {
        QList<RecentItem> all;
        for (const RecentLink& l : readRecentLinks(dir, MaxLinks, RecentRow::Max,
                                                   [remote](const QString& t) { return isRemotePath(t) == remote; }))
            all.append(makeItem(l.target, l.used, l.dir));
        for (const RecentProjects::Project& p : projects)
            if (isRemotePath(p.path) == remote && QFileInfo(p.path).isFile())
                all.append(makeItem(p.path, p.opened, false));
        return all;
    }

    // Новые первыми, один путь — одна плашка
    QList<RecentItem> newest(QList<RecentItem> all)
    {
        std::stable_sort(all.begin(), all.end(), [](const RecentItem& a, const RecentItem& b) { return a.used > b.used; });
        QList<RecentItem> out;
        QSet<QString> seen;
        for (const RecentItem& it : std::as_const(all))
        {
            const QString key = QDir::fromNativeSeparators(it.path).toLower();
            if (out.size() >= RecentRow::Max || seen.contains(key))
                continue;
            seen.insert(key);
            out.append(it);
        }
        return out;
    }

    QList<RecentItem> withIcons(QList<RecentItem> items)
    {
        for (RecentItem& it : items)
            it.icon = WinShell::loadIcon(it.path, 48).toImage();
        return items;
    }

    QString subtitle(const RecentItem& it)
    {
        const QString kind = it.kind == RecentItem::Folder    ? TXT("Папка")
                             : it.kind == RecentItem::Picture ? TXT("Картинка")
                             : it.kind == RecentItem::Video   ? TXT("Видео")
                             : it.kind == RecentItem::Audio   ? TXT("Музыка")
                             : !it.program.isEmpty()          ? it.program
                                                              : QFileInfo(it.path).suffix().toUpper();
        QString when;
        const QDate day = it.used.date(), today = QDate::currentDate();
        if (day == today)
            when = TXT("сегодня");
        else if (day == today.addDays(-1))
            when = TXT("вчера");
        else if (day.isValid())
            when = Lang::locale().toString(day, day.year() == today.year() ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy"));
        return QStringList{kind, when}.filter(QRegularExpression(QStringLiteral("."))).join(QStringLiteral(" · "));
    }

    QFont rowFont(int px)
    {
        QFont f = Skin::current().font(Skin::Font::ListRow);
        f.setPixelSize(px);
        return f;
    }
}

class RecentPlate : public QAbstractButton
{
public:
    explicit RecentPlate(QWidget* parent) : QAbstractButton(parent)
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
    }

    void setItem(const RecentItem& it)
    {
        m_item = it;
        setAccessibleName(it.name + QStringLiteral(", ") + subtitle(it));
        setToolTip(QDir::toNativeSeparators(it.path).toHtmlEscaped());
        update();
    }

protected:
    void enterEvent(QEnterEvent* e) override
    {
        m_fade.set(0);
        QAbstractButton::enterEvent(e);
    }
    void leaveEvent(QEvent* e) override
    {
        m_fade.set(HoverFade::None);
        QAbstractButton::leaveEvent(e);
    }
    void hideEvent(QHideEvent* e) override
    {
        m_fade.clear();
        QAbstractButton::hideEvent(e);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const qreal hot = m_fade.at(0);
        QColor edge = Theme::TextColor.color();
        edge.setAlphaF(float(0.08 + 0.05 * hot));
        p.setPen(QPen(edge, 1));
        p.setBrush(isDown() ? Theme::TilePressed.color() : Skin::mix(Theme::TileBg.color(), Theme::TileHover.color(), hot));
        const qreal rad = Theme::TileRadius + 1;
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
        const QRect icon(12, (height() - 24) / 2, 24, 24);
        if (!m_item.icon.isNull())
            p.drawImage(icon, m_item.icon);
        const int x = icon.right() + 12, w = width() - x - 10;
        const QFont name = rowFont(13), sub = rowFont(11);
        p.setFont(name);
        p.setPen(Theme::TextColor.color());
        p.drawText(QRect(x, 5, w, 18), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(name).elidedText(Config::displayName(m_item.name), Qt::ElideMiddle, w));
        p.setFont(sub);
        p.setPen(Theme::metaText());
        p.drawText(QRect(x, 23, w, 16), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(sub).elidedText(subtitle(m_item), Qt::ElideRight, w));
    }

private:
    RecentItem m_item;
    HoverFade m_fade{this, [this](int) { update(); }};
};

RecentRow::RecentRow(QWidget* parent) : QWidget(parent)
{
    setAccessibleName(TXT("Недавнее"));
}

void RecentRow::blockReading()
{
    s_blocked = true;
}

void RecentRow::setFake(const QList<RecentItem>& items)
{
    m_fake = true;
    setItems(items);
}

void RecentRow::refresh()
{
    if (s_blocked || m_fake || m_loading)
        return;
    const QString dir = recentLinksDir();
    if (dir.isEmpty())
        return;
    m_loading = true;
    const QList<RecentProjects::Project> projects = RecentProjects::all();   // из кэша; выключены в настройках — пусто
    const QPointer<RecentRow> guard(this);
    std::thread([guard, dir, projects] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const auto post = [guard](const QList<RecentItem>& items, bool remote) {
            if (QCoreApplication* app = QCoreApplication::instance())
                QMetaObject::invokeMethod(app, [guard, items, remote] {
                    if (!guard || guard->m_fake)
                        return;
                    if (remote)
                        guard->m_remote = items;
                    else
                    {
                        guard->m_local = items;
                        guard->m_loading = false;
                    }
                    guard->apply();
                }, Qt::QueuedConnection);
        };
        post(withIcons(newest(collect(dir, projects, false))), false);
        if (!s_netBusy.exchange(true))
        {
            post(withIcons(newest(collect(dir, projects, true))), true);
            s_netBusy = false;
        }
        if (SUCCEEDED(co))
            CoUninitialize();
    }).detach();
}

void RecentRow::apply()
{
    setItems(newest(m_local + m_remote));
}

void RecentRow::setItems(const QList<RecentItem>& items)
{
    const bool same = items.size() == m_items.size()
                      && std::equal(items.cbegin(), items.cend(), m_items.cbegin(), [](const RecentItem& a, const RecentItem& b) {
                             return a.path == b.path && a.used == b.used;
                         });
    if (same && m_ready)
        return;
    m_ready = true;
    m_items = items;
    while (m_plates.size() < m_items.size())
    {
        const int i = int(m_plates.size());
        auto* plate = new RecentPlate(this);
        connect(plate, &QAbstractButton::clicked, this, [this, i] { open(i); });
        m_plates.append(plate);
    }
    for (int i = 0; i < m_items.size(); ++i)
        m_plates[i]->setItem(m_items[i]);
    layoutPlates();
    emit itemsChanged();
}

int RecentRow::shownCount() const
{
    return qMin(count(), qMax(1, (width() + Gap) / (PlateMin + Gap)));
}

void RecentRow::layoutPlates()
{
    // Ширина плашки — как для полного ряда: с двумя файлами они не растягиваются на всё меню
    const int places = qBound(1, (width() + Gap) / (PlateMin + Gap), int(Max));
    const int w = qMin(PlateMax, (width() - (places - 1) * Gap) / places);
    for (int i = 0; i < m_plates.size(); ++i)
    {
        m_plates[i]->setGeometry(i * (w + Gap), PlateTop, w, PlateH);
        m_plates[i]->setVisible(i < count() && i < places);
    }
}

void RecentRow::resizeEvent(QResizeEvent*)
{
    layoutPlates();
}

void RecentRow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setFont(rowFont(12));
    p.setPen(Theme::metaText());
    p.drawText(QRect(0, 0, width(), 16), Qt::AlignLeft | Qt::AlignVCenter, TXT("Недавнее"));
    if (m_items.isEmpty())   // включили, а показывать ещё нечего: ряд не должен выглядеть сломанным
        p.drawText(QRect(0, PlateTop, width(), PlateH), Qt::AlignLeft | Qt::AlignVCenter, TXT("Здесь появится недавнее"));
}

void RecentRow::open(int i)
{
    if (i < 0 || i >= m_items.size())
        return;
    const RecentItem& it = m_items[i];
    bool missing = false;
    if (WinShell::launch(Item{it.name, it.path, {}, {}}, false, &missing))
        emit launched();
    else if (missing)
        emit notFound(it.name);
}

void RecentRow::contextMenuEvent(QContextMenuEvent* e)
{
    int hit = -1;
    for (int i = 0; i < m_plates.size() && i < count(); ++i)
        if (m_plates[i]->isVisible() && m_plates[i]->geometry().contains(e->pos()))
            hit = i;
    menu(hit, e->globalPos());
    e->accept();
}

void RecentRow::menu(int i, const QPoint& globalPos)
{
    const RecentItem it = m_items.value(i);   // пока меню открыто, список могут перечитать
    QMenu menu(this);
    QAction* openIt = nullptr;
    QAction* show = nullptr;
    if (i >= 0)
    {
        openIt = menu.addAction(TXT("Открыть"));
        show = menu.addAction(TXT("Показать в Проводнике"));
        menu.addSeparator();
    }
    QAction* remove = menu.addAction(TXT("Убрать «Недавнее»"));
    emit busyChanged(true);
    // Ряд у самого низа: меню — вверх, иначе последний пункт прячется под панелью
    const QAction* chosen = menu.exec(globalPos - QPoint(0, menu.sizeHint().height()));
    emit busyChanged(false);
    if (!chosen)
        return;
    if (chosen == remove)
        emit removeRequested();
    else if (chosen == openIt)
    {
        if (WinShell::launch(Item{it.name, it.path, {}, {}}))
            emit launched();
    }
    else if (chosen == show)
        WinShell::showInFolder(it.path);
}

QList<RecentItem> RecentRow::demoItems()
{
    // Значки — буквы на цветном квадрате: настоящих файлов нет
    const auto badge = [](const char* text, QRgb back, QRgb fore) {
        QImage img(48, 48, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(back));
        p.drawRoundedRect(img.rect(), 10, 10);
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(22);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(fore));
        p.drawText(img.rect(), Qt::AlignCenter, QLatin1String(text));
        return img;
    };
    const QDateTime now = QDateTime::currentDateTime();
    const auto mk = [&](const QString& name, const char* program, RecentItem::Kind kind, int daysAgo, const QImage& icon) {
        return RecentItem{name, QStringLiteral("C:/Demo/") + name, QString::fromLatin1(program), kind, now.addDays(-daysAgo), icon};
    };
    return {mk(QStringLiteral("Titles_v3.aep"), "After Effects", RecentItem::File, 0, badge("Ae", 0xff00005b, 0xff9a9aff)),
            mk(QStringLiteral("Showreel.uproject"), "Unreal", RecentItem::File, 1, badge("U", 0xff101010, 0xffffffff)),
            mk(QStringLiteral("Смета.pptx"), "PowerPoint", RecentItem::File, 1, badge("P", 0xffc43e1c, 0xffffffff)),
            mk(QStringLiteral("Референсы"), "", RecentItem::Folder, 2, badge("", 0xffd9a62e, 0xffffffff)),
            mk(QStringLiteral("frame_0120.png"), "", RecentItem::Picture, 3, badge("", 0xff3a7bd5, 0xffffffff))};
}
