#include "SearchDetails.h"
#include "Commands.h"
#include "OpenWindows.h"
#include "IconCache.h"
#include "Lang.h"
#include "Shell.h"
#include "Skin.h"
#include "Theme.h"

#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <windows.h>

namespace
{
    constexpr int kHeader = 30, kHead = 52, kButton = 32, kRow = 36;

    // Сколько у программы обычных окон (тех, что видны на панели задач)
    int windowsOf(const QString& exe)
    {
        if (!exe.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
            return 0;
        struct Ctx
        {
            QString exe;
            int count = 0;
        } ctx{QDir::toNativeSeparators(exe)};
        EnumWindows(
            [](HWND h, LPARAM param) -> BOOL {
                auto& c = *reinterpret_cast<Ctx*>(param);
                if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || !GetWindowTextLengthW(h)
                    || (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
                    return TRUE;
                DWORD pid = 0;
                GetWindowThreadProcessId(h, &pid);
                if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
                {
                    wchar_t path[MAX_PATH] = {};
                    DWORD len = MAX_PATH;
                    if (QueryFullProcessImageNameW(proc, 0, path, &len) && c.exe.compare(QString::fromWCharArray(path), Qt::CaseInsensitive) == 0)
                        ++c.count;
                    CloseHandle(proc);
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&ctx));
        return ctx.count;
    }

    bool samePath(const Item& a, const QString& path) { return a.path.compare(path, Qt::CaseInsensitive) == 0; }

    bool isPinned(const Item& item)
    {
        for (const Group& g : Config::instance().groups())
            for (const Tab& tab : g.tabs)
                for (const Tile& t : tab.tiles)
                {
                    if (!t.isFolder && samePath(t.item, item.path))
                        return true;
                    for (const Item& child : t.children)
                        if (samePath(child, item.path))
                            return true;
                }
        return false;
    }

    QColor veil(float alpha)
    {
        QColor c = Theme::TextColor.color();
        c.setAlphaF(alpha);
        return c;
    }
}

SearchDetails::SearchDetails(IconCache* icons, QWidget* parent)
    : QWidget(parent), m_icons(icons)
{
    setMouseTracking(true);
    connect(m_icons, &IconCache::changed, this, qOverload<>(&QWidget::update));
}

void SearchDetails::setItem(const Item& item, Type type, const RecentProjects::Project& project, const FileSearch::Hit& file)
{
    m_item = item;
    m_type = type;
    m_project = project;
    m_file = file;
    m_focus = m_hover = -1;
    m_location = type == Type::App ? WinShell::fileLocation(item) : type == Type::Project || type == Type::Document ? item.path : QString();
    m_windows = type == Type::App ? windowsOf(m_location) : 0;
    refresh();
}

void SearchDetails::refresh()
{
    m_actions.clear();
    m_projects.clear();
    if (m_type != Type::None)
        m_actions.append(Action::Open);
    if (m_type == Type::App)
    {
        if (!isPinned(m_item))
            m_actions.append(Action::Pin);
        m_actions.append(Action::Admin);
        // Программа находится по пути к exe, а если он не известен — по названию
        const QString program = RecentProjects::appOf(m_location) != RecentProjects::App::None ? m_location : m_item.name;
        m_projects = RecentProjects::forProgram(program, 5);
    }
    if ((m_type == Type::App && !m_location.isEmpty()) || m_type == Type::Project || m_type == Type::Document)
        m_actions.append(Action::Folder);
    if (m_type == Type::Document)
        m_actions.append(Action::CopyPath);
    layout();
    if (m_focus >= count())
        m_focus = count() - 1;
    update();
}

QString SearchDetails::label(Action a) const
{
    switch (a)
    {
    case Action::Open:   return m_type == Type::Calc ? TXT("Копировать") : m_type == Type::Timer ? TXT("Запустить") : m_type == Type::Command && !Commands::isRow(m_item.path) ? TXT("Выполнить") : m_type == Type::Window ? TXT("Перейти") : TXT("Открыть");
    case Action::Pin:    return TXT("Закрепить в меню");
    case Action::Admin:  return TXT("От администратора");
    case Action::Folder: return m_type == Type::Document ? TXT("Показать в Проводнике") : TXT("Папка");
    case Action::CopyPath: return TXT("Копировать путь");
    }
    return {};
}

QString SearchDetails::subtitle() const
{
    switch (m_type)
    {
    case Type::App:     return m_windows ? TXT("запущена · окон: %1").arg(m_windows) : TXT("Программа");
    case Type::Window:  return OpenWindows::subtitle(m_item.path);
    case Type::Setting: return TXT("Параметры Windows");
    case Type::Project: {
        QString s = m_project.app == RecentProjects::App::Unreal
                        ? TXT("Проект Unreal Engine %1").arg(m_project.engine).trimmed()
                        : TXT("Проект After Effects");
        const QString day = RecentProjects::when(m_project.opened);
        return day.isEmpty() ? s : s + QStringLiteral(" · ") + day;
    }
    case Type::Calc:    return TXT("Калькулятор");
    case Type::Timer:   return TXT("Таймер на панели задач");
    case Type::Command: return Commands::subtitle(m_item.path);
    case Type::Files:   return TXT("Поиск в Проводнике");
    case Type::Web:     return TXT("Поиск в интернете");
    case Type::Document: return m_file.dir ? TXT("Папка") : TXT("Файл");
    case Type::None:    break;
    }
    return {};
}

void SearchDetails::layout()
{
    m_rects.clear();
    m_preview = m_projectsHead = QRect();
    m_shown = 0;
    if (m_type == Type::None)
        return;
    int y = kHeader + 8;
    m_head = QRect(0, y, width(), kHead);
    y += kHead + 14;

    // Кнопки в ряд; не помещаются — переносятся
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(Theme::Scale::FontBody);
    const QFontMetrics fm(f);
    int x = 0;
    for (const Action a : std::as_const(m_actions))
    {
        int w = fm.horizontalAdvance(label(a)) + 28;
        if (a == Action::Open)
            w += fm.horizontalAdvance(QStringLiteral("Enter")) + 10;
        if (x && x + w > width())
        {
            x = 0;
            y += kButton + 8;
        }
        m_rects.append(QRect(x, y, qMin(w, width()), kButton));
        x += w + 8;
    }
    y += kButton + 14;

    if (m_type == Type::Project && !m_project.preview.isNull())
    {
        const int w = qMin(width(), 320);
        const int h = qMin(w * 9 / 16, height() - y - 24);
        if (h >= 60)
        {
            m_preview = QRect(0, y, h * 16 / 9, h);
            y += h + 14;
        }
    }
    if (!m_projects.isEmpty() && y + kHeader + kRow <= height())
    {
        m_projectsHead = QRect(0, y, width(), kHeader);
        y += kHeader + 4;
        m_shown = qMin(int(m_projects.size()), (height() - y) / kRow);
        for (int i = 0; i < m_shown; ++i, y += kRow)
            m_rects.append(QRect(0, y, width(), kRow));
    }
}

void SearchDetails::resizeEvent(QResizeEvent*)
{
    layout();
}

void SearchDetails::paintEvent(QPaintEvent*)
{
    if (m_type == Type::None)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const Skin& skin = Skin::current();
    const qreal dpr = devicePixelRatioF();
    const QColor ink = Theme::TextColor.color();
    const qreal radius = qMin(Theme::TileRadius, 8);

    skin.paintListSection(p, QRect(0, 0, width(), kHeader), TXT("Выбрано"), false);

    // Значок, название, что это
    const QRect ir(0, m_head.y() + (kHead - 44) / 2, 44, 44);
    const bool link = m_type == Type::Files || m_type == Type::Web;
    if (m_type == Type::Command)
        Commands::paintIcon(p, m_item.path, QRectF(ir).adjusted(8, 8, -8, -8), ink, Theme::Surface::window());
    else if (!link)
    {
        const QPixmap pm = m_type == Type::Document ? FileSearch::typeIcon(m_item.name, m_file.dir, ir.width(), dpr)
                                                    : m_icons->getFitted(m_item, ir.width(), dpr);
        if (!pm.isNull())
            p.drawPixmap(ir, pm);
    }
    const int left = link ? 0 : ir.right() + 15;
    QFont nf = skin.font(Skin::Font::ListRow);
    nf.setPixelSize(Theme::Scale::FontTitle);
    nf.setWeight(QFont::DemiBold);
    QFont sf = skin.font(Skin::Font::ListRow);
    sf.setPixelSize(Theme::Scale::FontSmall);
    p.setFont(nf);
    p.setPen(ink);
    p.drawText(QRect(left, m_head.y() + 6, width() - left, 22), Qt::AlignLeft | Qt::AlignVCenter,
               QFontMetrics(nf).elidedText(m_item.name, Qt::ElideRight, width() - left));
    p.setFont(sf);
    p.setPen(Theme::SubText.color());
    p.drawText(QRect(left, m_head.y() + 28, width() - left, 18), Qt::AlignLeft | Qt::AlignVCenter,
               QFontMetrics(sf).elidedText(subtitle(), Qt::ElideRight, width() - left));

    auto ring = [&](const QRect& r) {
        p.setPen(QPen(ink, Theme::Scale::FocusRing));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), radius, radius);
    };

    QFont bf = skin.font(Skin::Font::ListRow);
    bf.setPixelSize(Theme::Scale::FontBody);
    const QFontMetrics bfm(bf);
    for (int i = 0; i < m_actions.size() && i < m_rects.size(); ++i)
    {
        const QRect r = m_rects[i];
        const bool primary = i == 0;
        p.setPen(Qt::NoPen);
        const QColor fill = primary ? (i == m_hover ? veil(0.82f) : veil(0.94f)) : veil(i == m_hover ? 0.16f : 0.09f);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(r), radius, radius);
        const QColor fg = primary ? Theme::onFill(ink) : ink;
        p.setFont(bf);
        p.setPen(fg);
        const QString text = label(m_actions[i]);
        if (primary)
        {
            p.drawText(r.adjusted(14, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
            QColor hint = fg;
            hint.setAlphaF(0.7f);
            p.setPen(hint);
            p.drawText(r.adjusted(0, 0, -14, 0), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("Enter"));
        }
        else
            p.drawText(r, Qt::AlignCenter, text);
        if (i == m_focus)
        {
            // У главной кнопки кольцо снаружи заливки не видно — рисуем внутри цветом подписи
            p.setPen(QPen(primary ? fg : ink, Theme::Scale::FocusRing));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(r).adjusted(2.5, 2.5, -2.5, -2.5), qMax<qreal>(0, radius - 2), qMax<qreal>(0, radius - 2));
        }
    }

    if (!m_preview.isNull())
    {
        QPainterPath clip;
        clip.addRoundedRect(QRectF(m_preview), radius, radius);
        p.save();
        p.setClipPath(clip);
        p.drawImage(m_preview, m_project.preview);
        p.restore();
    }

    QFont meta = skin.font(Skin::Font::Meta);
    meta.setPixelSize(Theme::Scale::FontCaption);
    const QFontMetrics mfm(meta);
    if (m_type == Type::Document)
    {
        // Под кнопками — где лежит, когда менялся и сколько весит
        const QLocale loc = Lang::locale();
        QList<QPair<QString, QString>> rows{{TXT("Папка"), QDir::toNativeSeparators(QFileInfo(m_item.path).path())}};
        if (m_file.modified.isValid())
            rows.append({TXT("Изменён"), loc.toString(m_file.modified, QLocale::ShortFormat)});
        if (m_file.size >= 0)
            rows.append({TXT("Размер"), loc.formattedDataSize(m_file.size, 1, QLocale::DataSizeTraditionalFormat)});
        int labelW = 0;
        for (const auto& row : std::as_const(rows))
            labelW = qMax(labelW, mfm.horizontalAdvance(row.first) + 16);
        int y = (m_rects.isEmpty() ? m_head.bottom() : m_rects.last().bottom()) + 16;
        p.setFont(meta);
        for (const auto& row : std::as_const(rows))
        {
            p.setPen(Theme::metaText());
            p.drawText(QRect(0, y, labelW, 20), Qt::AlignLeft | Qt::AlignVCenter, row.first);
            p.setPen(ink);
            p.drawText(QRect(labelW, y, width() - labelW, 20), Qt::AlignLeft | Qt::AlignVCenter,
                       mfm.elidedText(row.second, Qt::ElideMiddle, width() - labelW));
            y += 22;
        }
    }
    if (m_type == Type::Project)
    {
        // Под кнопками (и миниатюрой) — где лежит проект
        const int y = (m_preview.isNull() ? m_rects.value(int(m_actions.size()) - 1).bottom() : m_preview.bottom()) + 12;
        p.setFont(meta);
        p.setPen(Theme::metaText());
        p.drawText(QRect(0, y, width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
                   mfm.elidedText(QDir::toNativeSeparators(QFileInfo(m_item.path).path()), Qt::ElideMiddle, width()));
    }

    if (m_shown)
        skin.paintListSection(p, m_projectsHead, TXT("Недавние проекты"), false);
    for (int i = 0; i < m_shown; ++i)
    {
        const int idx = int(m_actions.size()) + i;
        const QRect r = m_rects[idx];
        const RecentProjects::Project& pr = m_projects[i];
        if (idx == m_hover || idx == m_focus)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(veil(0.08f));
            p.drawRoundedRect(QRectF(r), radius, radius);
        }
        const QRect thumb(r.x() + 8, r.center().y() - 11, 36, 22);
        if (!pr.preview.isNull())
        {
            QPainterPath clip;
            clip.addRoundedRect(QRectF(thumb), 3, 3);
            p.save();
            p.setClipPath(clip);
            const QSize src = thumb.size().scaled(pr.preview.size(), Qt::KeepAspectRatio); // обрезаем по пропорции
            p.drawImage(thumb, pr.preview, QRect(QPoint((pr.preview.width() - src.width()) / 2, (pr.preview.height() - src.height()) / 2), src));
            p.restore();
        }
        else
        {
            const QRect small(thumb.center().x() - 9, r.center().y() - 9, 18, 18);
            const QPixmap pm = m_icons->getFitted(m_item, small.width(), dpr);
            if (!pm.isNull())
                p.drawPixmap(small, pm);
        }
        const QString day = RecentProjects::when(pr.opened);
        const int dayW = mfm.horizontalAdvance(QStringLiteral("00.00.00")) + 8;
        const int textL = thumb.right() + 11;
        const int textR = r.right() - dayW - 8;
        const int nameW = qMin(bfm.horizontalAdvance(pr.name), textR - textL);
        p.setFont(bf);
        p.setPen(ink);
        p.drawText(QRect(textL, r.y(), nameW + 2, r.height()), Qt::AlignLeft | Qt::AlignVCenter, bfm.elidedText(pr.name, Qt::ElideMiddle, nameW));
        p.setFont(meta);
        p.setPen(Theme::metaText());
        const int dirW = textR - textL - nameW - 24;
        if (dirW > 60)
            p.drawText(QRect(textR - dirW, r.y(), dirW, r.height()), Qt::AlignRight | Qt::AlignVCenter,
                       mfm.elidedText(QDir::toNativeSeparators(QFileInfo(pr.path).path()), Qt::ElideMiddle, dirW));
        p.drawText(QRect(r.right() - dayW - 4, r.y(), dayW - 4, r.height()), Qt::AlignRight | Qt::AlignVCenter, day);
        if (idx == m_focus)
            ring(r);
    }
}

int SearchDetails::at(const QPoint& pos) const
{
    for (int i = 0; i < m_rects.size(); ++i)
        if (m_rects[i].contains(pos))
            return i;
    return -1;
}

void SearchDetails::mouseMoveEvent(QMouseEvent* e)
{
    const int h = at(e->position().toPoint());
    if (h == m_hover)
        return;
    m_hover = h;
    setCursor(h >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void SearchDetails::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
        activate(at(e->position().toPoint()));
}

void SearchDetails::leaveEvent(QEvent*)
{
    m_hover = -1;
    update();
}

bool SearchDetails::enter()
{
    if (!count())
        return false;
    m_focus = 0;
    update();
    emit keysChanged();
    return true;
}

void SearchDetails::leave()
{
    if (m_focus < 0)
        return;
    m_focus = -1;
    update();
    emit keysChanged();
}

bool SearchDetails::key(int key)
{
    if (m_focus < 0)
        return false;
    const int buttons = int(m_actions.size());
    switch (key)
    {
    case Qt::Key_Escape:
        leave();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        activate(m_focus);
        return true;
    case Qt::Key_Left:
        if (m_focus > 0 && m_focus < buttons)
            --m_focus;
        else
            leave();
        break;
    case Qt::Key_Right:
        if (m_focus < buttons - 1)
            ++m_focus;
        break;
    case Qt::Key_Down:
        if (m_focus < buttons)
            m_focus = m_shown ? buttons : m_focus;
        else
            m_focus = qMin(m_focus + 1, count() - 1);
        break;
    case Qt::Key_Up:
        if (m_focus == buttons)
            m_focus = 0;
        else if (m_focus > buttons)
            --m_focus;
        break;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        leave();
        return true;
    default:
        return false;
    }
    update();
    return true;
}

void SearchDetails::pin()
{
    emit pinRequested(m_item);   // пишет рабочая область: в первую группу, с сообщением внизу
}

void SearchDetails::activate(int index)
{
    if (index < 0 || index >= count())
        return;
    if (index >= m_actions.size())
    {
        RecentProjects::open(m_projects[index - m_actions.size()]);
        emit launched();
        return;
    }
    switch (m_actions[index])
    {
    case Action::Open:
    case Action::Admin:
        if (!Commands::confirmed(m_item.path))
        {
            m_item.name = Commands::askText(m_item.path);
            update();
            break;
        }
    {
        if (Commands::runsInMenu(m_item.path))
        {
            emit menuCommand(m_item.path);
            break;
        }
        bool gone = false;
        if (WinShell::launch(m_item, m_actions[index] == Action::Admin, &gone))
            emit launched();
        else if (gone)
            emit notFound(m_item.name);
        break;
    }
    case Action::Folder:
        if (!WinShell::testRun(m_location))
            WinShell::showInFolder(m_location);
        emit launched();
        break;
    case Action::CopyPath:
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(m_item.path));
        emit launched();   // как «Копировать» у калькулятора: меню уходит, путь уже в буфере
        break;
    case Action::Pin:
        pin();
        refresh();   // кнопка пропадает — программа уже в меню
        if (m_focus > 0)
            m_focus = 0;   // на месте кнопки встаёт «От администратора»: второй Enter не должен её нажать
        break;
    }
}
