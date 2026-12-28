#include "Sidebar.h"
#include <algorithm>
#include <utility>
#include "Lang.h"
#include "AudioControl.h"
#include "Config.h"
#include "Glyphs.h"
#include "IconCache.h"
#include "SidebarLayout.h"
#include "Settings.h"
#include "Skin.h"
#include "Shell.h"
#include "Theme.h"
#include "Updater.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QHelpEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStandardPaths>
#include <QToolTip>
#include <QWheelEvent>

Sidebar::Sidebar(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAcceptDrops(true);
}

void Sidebar::setMode(Mode m)
{
    m_mode = m;
    update();
}

void Sidebar::setUpdateDot(bool on)
{
    if (m_updateDot == on)
        return;
    m_updateDot = on;
    update();
}

void Sidebar::setClipboardDot(bool on)
{
    if (m_clipDot == on)
        return;
    m_clipDot = on;
    update();
}

void Sidebar::setIcons(IconCache* icons)
{
    if (m_icons == icons)
        return;
    m_icons = icons;
    if (m_icons)
        connect(m_icons, &IconCache::changed, this, [this] { update(); }); // значок своей кнопки догрузился
}

bool Sidebar::makeButton(const QString& id, Button& out) const
{
    out = {};
    out.id = id;
    if (!SidebarLayout::widgetAllows(id))
        return false; // парный виджет выключен — кнопки нет
    if (id == SidebarLayout::IdTiles)          out.kind = Kind::Tiles;
    else if (id == SidebarLayout::IdApps)      out.kind = Kind::AllApps;
    else if (id == SidebarLayout::IdClipboard)
    {
        if (!Settings::get().clipboardHistory)
            return false; // история буфера выключена — кнопки нет, как и раньше
        out.kind = Kind::Clipboard;
    }
    else if (id == SidebarLayout::IdSound)     out.kind = Kind::Sound;
    else if (id == SidebarLayout::IdTheme)
    {
        if (Settings::get().skin == 4)
            return false; // у стиля «Стекло» темы нет — кнопка не нужна
        out.kind = Kind::Theme;
    }
    else if (id == SidebarLayout::IdRun)       out.kind = Kind::Run;
    else if (id == SidebarLayout::IdSettings)  out.kind = Kind::Settings;
    else if (id == SidebarLayout::IdPower)     out.kind = Kind::Power;
    else if (const Item* f = SidebarLayout::isFolder(id) ? SidebarLayout::folderOf(id) : nullptr)
    {
        out.kind = Kind::Folder;
        out.item = *f;
    }
    else if (const SideCustom* c = SidebarLayout::isCustom(id) ? SidebarLayout::customOf(id) : nullptr)
    {
        out.kind = Kind::Custom;
        out.item = SidebarLayout::customItem(*c);
        out.glyph = c->glyph;
        out.tip = c->tip.isEmpty() ? c->name : c->tip;
    }
    else
        return false;
    return true;
}

void Sidebar::relayout()
{
    m_muted = Audio::muted(); // значок звука: перечёркнутый, если звук выключен
    const QList<Button> was = std::exchange(m_buttons, {});
    m_overflow.clear();
    const int b = Theme::SidebarButton;
    const int x = (width() - b) / 2;
    constexpr int topGap = 4, bottomGap = 2; // между кнопками: у верхней группы просторнее, как и раньше

    // Видимые кнопки по порядку из настроек; всё, что выше разделителя, прижато к верху, ниже — к низу.
    QList<Button> top, bottom;
    bool afterSpacer = false;
    for (const SideEntry& e : SidebarLayout::effective())
    {
        if (e.id == SidebarLayout::IdSpacer)
        {
            afterSpacer = true;
            continue;
        }
        Button bt;
        if (e.visible && makeButton(e.id, bt))
            (afterSpacer ? bottom : top).append(bt);
    }

    // Низкое окно: что не помещается, не пропадает, а собирается в одну кнопку «⋯» с меню.
    // Важность: «Питание» и «Параметры» — всегда на виду, дальше плитки и приложения, звук, «Выполнить», папки.
    auto priority = [](const Button& bt) {
        switch (bt.kind)
        {
        case Kind::Power: return 0;
        case Kind::Settings: return 1;
        case Kind::Tiles:
        case Kind::AllApps: return 2;
        case Kind::Sound:
        case Kind::Clipboard: return 3;
        case Kind::Theme:
        case Kind::Run: return 4;
        default: return 5;
        }
    };
    struct Ref
    {
        bool bottom;
        int index;
        int prio;
    };
    QList<Ref> drop; // кандидаты на «⋯»: сначала самые неважные, а среди равных — те, что ниже по списку
    for (int i = 0; i < top.size(); ++i)
        drop.append({false, i, priority(top[i])});
    for (int i = 0; i < bottom.size(); ++i)
        drop.append({true, i, priority(bottom[i])});
    std::stable_sort(drop.begin(), drop.end(), [](const Ref& a, const Ref& c) {
        if (a.prio != c.prio)
            return a.prio > c.prio;
        return (a.bottom ? 1000 : 0) + a.index > (c.bottom ? 1000 : 0) + c.index;
    });

    QList<bool> shownTop(top.size(), true), shownBottom(bottom.size(), true);
    auto column = [&](int n, int gap) { return n > 0 ? n * b + (n - 1) * gap : 0; };
    auto fits = [&](bool more) {
        const int nt = int(shownTop.count(true));
        const int nb = int(shownBottom.count(true)) + (more ? 1 : 0);
        return column(nt, topGap) + column(nb, bottomGap) + (nt > 0 && nb > 0 ? topGap : 0) <= height() - 24;
    };
    bool overflow = !fits(false);
    if (overflow)
        for (int k = 0; k < drop.size() && !fits(true); ++k)
            (drop[k].bottom ? shownBottom : shownTop)[drop[k].index] = false;

    QList<Button> bottomShown;
    for (int i = 0; i < top.size(); ++i)
        if (!shownTop[i])
            m_overflow.append(top[i]);
    for (int i = 0; i < bottom.size(); ++i)
        (shownBottom[i] ? bottomShown : m_overflow).append(bottom[i]);
    if (overflow && height() >= 24 + b)
    {
        Button more;
        more.kind = Kind::More;
        bottomShown.prepend(more); // «⋯» — на верхнем краю нижней группы
    }
    else
        m_overflow.clear();

    int y = 12;
    for (int i = 0; i < top.size(); ++i)
        if (shownTop[i])
        {
            top[i].rect = QRect(x, y, b, b);
            m_buttons.append(top[i]);
            y += b + topGap;
        }
    y = height() - 12 - column(int(bottomShown.size()), bottomGap);
    for (Button& bt : bottomShown)
    {
        bt.rect = QRect(x, y, b, b);
        m_buttons.append(bt);
        y += b + bottomGap;
    }
    // Те же кнопки на тех же местах — подсветку и начатый клик не трогаем
    const auto same = [](const Button& a, const Button& c) { return a.kind == c.kind && a.id == c.id && a.rect == c.rect; };
    if (!std::equal(was.begin(), was.end(), m_buttons.begin(), m_buttons.end(), same))
        resetHover();
}

void Sidebar::repaintButton(int i)
{
    // Полоса во всю ширину: вместе с кнопкой меняется и отметка у края
    if (i >= 0 && i < m_buttons.size())
        update(0, m_buttons[i].rect.y() - 2, width(), m_buttons[i].rect.height() + 4);
}

void Sidebar::resetHover()
{
    m_hover = m_pressed = -1;
    m_hoverFade.clear();
    m_pressFade.clear();
}

void Sidebar::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    resetHover();
}

void Sidebar::resizeEvent(QResizeEvent*)
{
    relayout();
}

int Sidebar::buttonAt(const QPoint& p) const
{
    for (int i = 0; i < m_buttons.size(); ++i)
        if (m_buttons[i].rect.contains(p))
            return i;
    return -1;
}

void Sidebar::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // Просветы в значках — цвета того, что под ними: на прозрачном меню заливка меню смотрелась бы кляксами
    QColor bg = Theme::Rgba::from(Theme::PanelBg.color(), 255).color();
    if (const QColor back = Settings::menuBack(); back.isValid())
        bg = !Theme::Light && Settings::get().skin == 1 ? Theme::sunk(back, QColor(6, 7, 9), 100 / 255.0) : back;

    static bool first = true;
    if (first)
        WinShell::perfMark("side_paint");
    first = false;
    {
        // Фон панели не должен вылезать за скруглённые углы окна меню: клип тем же радиусом, что у подложки
        p.save();
        if (const QWidget* win = parentWidget())
        {
            const int rad = Settings::get().shownEffect() == Settings::Effect::Acrylic ? Skin::glassRadius() : Theme::Radius;
            QPainterPath clip;
            clip.addRoundedRect(QRectF(mapFromParent(QPoint(0, 0)), QSizeF(win->size())).adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
            p.setClipPath(clip);
        }
        Skin::current().paintSidebarBack(p, rect());
        p.restore();
    }
    for (int i = 0; i < m_buttons.size(); ++i)
    {
        const Button& b = m_buttons[i];
        const bool active = (b.kind == Kind::Tiles && m_mode == Mode::Tiles) || (b.kind == Kind::AllApps && m_mode == Mode::AllApps) ||
                            (b.kind == Kind::Clipboard && m_mode == Mode::Clipboard);
        SidebarButtonPaint sb;
        sb.r = b.rect;
        sb.hover = m_hoverFade.at(i);
        sb.pressed = (i == m_pressed);
        sb.active = active;
        sb.scale = HoverFade::pressScale(m_pressFade.at(i));
        Skin::current().paintSidebarButton(p, sb);
        if (i == m_keyFocus)
            Skin::current().paintFocus(p, b.rect);
        // Неактивные значки чуть приглушены.
        QColor fg = Theme::TextColor.color();
        if (!active)
            fg.setAlpha(qRound(185 + (fg.alpha() - 185) * sb.hover));
        p.save();
        Skin::squeeze(p, b.rect, sb.scale);

        const QPointF mid = QRectF(b.rect).center(); // QRect::center() округляет вверх-влево на 1 px
        const QRectF g(mid.x() - 10, mid.y() - 10, 20, 20);
        switch (b.kind)
        {
        case Kind::Tiles:    Glyphs::draw(p, Glyphs::Kind::Tiles, g, fg, bg); break;
        case Kind::AllApps:  Glyphs::draw(p, Glyphs::Kind::List, g, fg, bg); break;
        case Kind::Clipboard:
            Glyphs::draw(p, Glyphs::Kind::Clipboard, g, fg, bg);
            if (m_clipDot && !active)
            {
                // Скопировали что-то новое — маленькая акцентная точка в углу
                p.setPen(Qt::NoPen);
                p.setBrush(Theme::Accent.color());
                p.drawEllipse(QPointF(b.rect.right() - 11, b.rect.top() + 11), 3.5, 3.5);
            }
            break;
        case Kind::Sound:
            Glyphs::draw(p, m_muted ? Glyphs::Kind::VolumeMute : Glyphs::Kind::Volume, g, fg, bg);
            break;
        case Kind::Settings:
            Glyphs::draw(p, Glyphs::Kind::Settings, g, fg, bg);
            if (m_updateDot)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(Theme::Accent.color());
                p.drawEllipse(QPointF(b.rect.right() - 11, b.rect.top() + 11), 3.5, 3.5);
            }
            break;
        case Kind::More:
        {
            // Три точки: «ещё»
            p.setPen(Qt::NoPen);
            p.setBrush(fg);
            for (int k = -1; k <= 1; ++k)
                p.drawEllipse(QPointF(b.rect.center().x() + k * 6.5, b.rect.center().y()), 1.9, 1.9);
            const bool settingsInside = std::any_of(m_overflow.cbegin(), m_overflow.cend(), [](const Button& o) { return o.kind == Kind::Settings; });
            if (m_updateDot && settingsInside)
            {
                p.setBrush(Theme::Accent.color());
                p.drawEllipse(QPointF(b.rect.right() - 11, b.rect.top() + 11), 3.5, 3.5);
            }
            break;
        }
        case Kind::Theme:    Glyphs::draw(p, Theme::lightTheme() ? Glyphs::Kind::Sun : Glyphs::Kind::Moon, g, fg, bg); break;
        case Kind::Run:      Glyphs::draw(p, Glyphs::Kind::Run, g, fg, bg); break;
        case Kind::Power:    Glyphs::draw(p, Glyphs::Kind::Power, g, fg, bg); break;
        case Kind::Folder:
            Glyphs::draw(p, SidebarLayout::folderGlyph(b.item.path), g, fg, bg);
            break;
        case Kind::Custom:
        {
            Glyphs::Kind gk;
            if (Glyphs::fromName(b.glyph, &gk))
                Glyphs::draw(p, gk, g, fg, bg);
            else if (m_icons)
            {
                // Значок программы или файла: настоящая иконка, а пока грузится — ничего
                const QPixmap pm = m_icons->get(b.item, 22, devicePixelRatioF());
                if (!pm.isNull())
                    p.drawPixmap(QPointF(b.rect.center().x() - 11, b.rect.center().y() - 11), pm);
            }
            break;
        }
        }
        p.restore();
    }
}

void Sidebar::mouseMoveEvent(QMouseEvent* e)
{
    const int h = buttonAt(e->position().toPoint());
    if (h != m_hover)
    {
        m_hover = h;
        setCursor(h >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        m_hoverFade.set(h);
    }
}

void Sidebar::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
    {
        m_pressed = buttonAt(e->position().toPoint());
        m_pressFade.set(m_pressed);
        update();
    }
}

void Sidebar::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const int i = buttonAt(e->position().toPoint());
    const bool click = (i >= 0 && i == m_pressed);
    m_pressed = -1;
    m_pressFade.set(HoverFade::None);
    update();
    if (click)
        trigger(m_buttons[i]);
}

void Sidebar::wheelEvent(QWheelEvent* e)
{
    const int i = buttonAt(e->position().toPoint());
    if (i < 0 || m_buttons[i].kind != Kind::Sound)
        return;
    const float v = qBound(0.0f, Audio::volume() + (e->angleDelta().y() > 0 ? 0.02f : -0.02f), 1.0f);
    Audio::setVolume(v);
    if (v > 0 && m_muted)
    {
        Audio::setMuted(false);
        m_muted = false;
    }
    QToolTip::showText(e->globalPosition().toPoint(), TXT("Громкость: %1%").arg(qRound(v * 100)), this);
    update();
}

void Sidebar::leaveEvent(QEvent*)
{
    m_hover = m_pressed = -1;
    m_hoverFade.set(HoverFade::None);
    m_pressFade.set(HoverFade::None);
    update();
}

void Sidebar::setKeyFocus(int i)
{
    if (i == m_keyFocus)
        return;
    m_keyFocus = i;
    update();
}

void Sidebar::triggerButton(int i)
{
    if (i >= 0 && i < m_buttons.size())
    {
        const Button b = m_buttons[i];   // копия: нажатие может перестроить панель
        trigger(b);
    }
}

void Sidebar::trigger(const Button& b)
{
    switch (b.kind)
    {
    case Kind::Tiles:
        emit tilesRequested();
        break;
    case Kind::AllApps:
        emit allAppsRequested();
        break;
    case Kind::Clipboard:
        emit clipboardRequested();
        break;
    case Kind::Sound:
        emit soundRequested(mapToGlobal(QPoint(b.rect.right() + 8, b.rect.top())));
        break;
    case Kind::Folder:
    case Kind::Custom:
    {
        bool gone = false;
        if (WinShell::launch(b.item, false, &gone))
            emit launched();
        else if (gone)
            emit notFound(b.item.name);
        break;
    }
    case Kind::Settings:
        settingsMenu(mapToGlobal(b.rect.topRight()));
        break;
    case Kind::Run:
        WinShell::openRunDialog();
        emit launched();
        break;
    case Kind::Power:
        emit powerRequested(mapToGlobal(b.rect.topRight()));
        break;
    case Kind::More:
        moreMenu(mapToGlobal(b.rect.topRight()));
        break;
    case Kind::Theme:
        emit themeToggleRequested();
        break;
    }
}

QString Sidebar::menuText(const Button& b) const
{
    switch (b.kind)
    {
    case Kind::Tiles: return TXT("Плитки");
    case Kind::AllApps: return TXT("Все программы");
    case Kind::Clipboard: return TXT("Буфер обмена");
    case Kind::Sound: return TXT("Звук и устройство вывода…");
    case Kind::Settings: return TXT("Настройки меню и параметры Windows…");
    case Kind::Theme: return Theme::lightTheme() ? TXT("Тёмная тема") : TXT("Светлая тема");
    case Kind::Run: return TXT("Выполнить");
    case Kind::Power: return TXT("Питание");
    case Kind::Folder: return b.item.name;
    case Kind::Custom: return b.item.name;
    case Kind::More: break;
    }
    return {};
}

void Sidebar::moreMenu(const QPoint& globalPos)
{
    // Всё, что не поместилось на низкой панели: звук, «Выполнить», папки быстрого доступа, свои кнопки
    emit busyChanged(true);
    QMenu menu(this);
    QList<QAction*> actions;
    for (const Button& bt : m_overflow)
    {
        const QString text = menuText(bt);
        actions.append(menu.addAction(text));
    }
    QAction* chosen = menu.exec(globalPos);
    emit busyChanged(false);
    if (!chosen)
        return;
    const int i = int(actions.indexOf(chosen));
    if (i >= 0 && i < m_overflow.size())
    {
        Button bt = m_overflow[i];
        for (const Button& other : m_buttons)
            if (other.kind == Kind::More)
                bt.rect = other.rect; // всплывающие окна встают рядом с кнопкой «⋯»
        trigger(bt);
    }
}

void Sidebar::settingsMenu(const QPoint& globalPos)
{
    // Два вида настроек — сразу оба на выбор, чтобы настройки самого меню было легко найти
    emit busyChanged(true);
    QMenu menu(this);
    QAction* upd = nullptr;
    const auto info = Settings::get().checkUpdates ? Updater::available() : std::nullopt;
    if (info)
    {
        upd = menu.addAction(TXT("Обновить до версии %1").arg(info->version) + QStringLiteral("…"));
        menu.addSeparator();
    }
    QAction* own = menu.addAction(TXT("Настройки меню…"));
    QAction* win = menu.addAction(TXT("Параметры Windows"));
    QAction* chosen = menu.exec(globalPos);
    emit busyChanged(false);
    if (upd && chosen == upd)
        emit updateRequested();
    else if (chosen == own)
    {
        WinShell::startSelf(QStringLiteral("--settings"));
        emit settingsOpened();
    }
    else if (chosen == win)
    {
        WinShell::open(QStringLiteral("ms-settings:"));
        emit launched();
    }
}

QString Sidebar::tipFor(const Button& b) const
{
    switch (b.kind)
    {
    case Kind::Tiles:    return TXT("Плитки");
    case Kind::AllApps:  return TXT("Все программы");
    case Kind::Clipboard: return TXT("Буфер обмена — что вы копировали");
    case Kind::Sound:    return TXT("Звук: %1% (колёсико — громкость, клик — устройство)").arg(qRound(Audio::volume() * 100));
    case Kind::Folder:   return b.item.name;
    case Kind::Custom:   return b.tip;
    case Kind::Settings: return TXT("Настройки меню и параметры Windows");
    case Kind::Run:      return TXT("Выполнить");
    case Kind::Power:    return TXT("Питание");
    case Kind::More:     return TXT("Ещё кнопки");
    case Kind::Theme:    return (Theme::lightTheme() ? TXT("Сейчас светлая тема — клик: тёмная") : TXT("Сейчас тёмная тема — клик: светлая"))
                                + QStringLiteral("\n") + TXT("Правый клик — «как в Windows» или по расписанию");
    }
    return {};
}

bool Sidebar::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        auto* he = static_cast<QHelpEvent*>(e);
        const int i = buttonAt(he->pos());
        if (i >= 0)
            QToolTip::showText(he->globalPos(), tipFor(m_buttons[i]), this);
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

void Sidebar::contextMenuEvent(QContextMenuEvent* e)
{
    const int i = buttonAt(e->pos());
    if (i >= 0 && m_buttons[i].kind == Kind::Settings)
    {
        settingsMenu(e->globalPos());
        return;
    }
    if (i >= 0 && m_buttons[i].kind == Kind::Theme)
    {
        // Режим темы: тёмная / светлая / как в Windows / по расписанию
        emit busyChanged(true);
        QMenu menu(this);
        const int cur = Settings::get().theme;
        const QStringList names{TXT("Тёмная"), TXT("Светлая"), TXT("Как в Windows"), TXT("По расписанию: днём светлая, вечером тёмная")};
        QList<QAction*> acts;
        for (int k = 0; k < names.size(); ++k)
        {
            QAction* a = menu.addAction(names[k]);
            a->setCheckable(true);
            a->setChecked(k == cur);
            acts.append(a);
        }
        QAction* chosen = menu.exec(e->globalPos());
        emit busyChanged(false);
        const int k = int(acts.indexOf(chosen));
        if (k >= 0)
            emit themeModeRequested(k);
        return;
    }
    if (i < 0 || m_buttons[i].kind == Kind::More)
        return;
    const Button bt = m_buttons[i];
    const bool launchable = bt.kind == Kind::Folder || bt.kind == Kind::Custom;

    emit busyChanged(true);
    QMenu menu(this);
    QAction* open = launchable ? menu.addAction(TXT("Открыть")) : nullptr;
    QAction* up = SidebarLayout::canMove(bt.id, -1) ? menu.addAction(TXT("Выше")) : nullptr;
    QAction* down = SidebarLayout::canMove(bt.id, 1) ? menu.addAction(TXT("Ниже")) : nullptr;
    // Папку можно убрать совсем; остальное — спрятать (вернуть можно в настройках: «Меню»)
    QAction* remove = bt.kind == Kind::Folder ? menu.addAction(TXT("Убрать с панели"))
                      : !SidebarLayout::isFixed(bt.id) ? menu.addAction(TXT("Скрыть с панели")) : nullptr;
    if (menu.isEmpty())
    {
        emit busyChanged(false);
        return;
    }
    QAction* chosen = menu.exec(e->globalPos());
    emit busyChanged(false);
    if (!chosen)
        return;

    if (chosen == open)
    {
        trigger(bt);
        return;
    }
    if (chosen == up)
        SidebarLayout::move(bt.id, -1);
    else if (chosen == down)
        SidebarLayout::move(bt.id, 1);
    else if (chosen == remove && bt.kind == Kind::Folder)
    {
        auto& folders = Config::instance().sidebar();
        folders.removeIf([&](const Item& f) { return SidebarLayout::folderId(f) == bt.id; });
        Config::instance().save();
    }
    else if (chosen == remove)
        SidebarLayout::hide(bt.id);
    relayout();
    update();
}

void Sidebar::dragEnterEvent(QDragEnterEvent* e)
{
    for (const QUrl& url : e->mimeData()->urls())
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir())
        {
            e->setDropAction(Qt::CopyAction); e->accept(); // всегда копия: на «переместить» (Shift) Проводник удалил бы исходный файл
            return;
        }
}

void Sidebar::dropEvent(QDropEvent* e)
{
    auto& folders = Config::instance().sidebar();
    for (const QUrl& url : e->mimeData()->urls())
    {
        if (!url.isLocalFile() || !QFileInfo(url.toLocalFile()).isDir())
            continue;
        const Item it = Config::itemFromPath(url.toLocalFile());
        const bool exists = std::any_of(folders.cbegin(), folders.cend(), [&](const Item& f) {
            return QDir::cleanPath(f.path).compare(QDir::cleanPath(it.path), Qt::CaseInsensitive) == 0;
        });
        if (!exists)
            folders.append(it);
    }
    Config::instance().save();
    relayout();
    update();
    e->setDropAction(Qt::CopyAction); e->accept(); // всегда копия: на «переместить» (Shift) Проводник удалил бы исходный файл
}
