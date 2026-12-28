// StartWindow: сворачивание виджетов — квадратики над меню, под меню или в нижней строке, полёт, подъём меню под ряд.
#include "StartWindow.h"
#include "widgets/WidgetOptions.h"
#include "DeskLayer.h"
#include "FoldTiles.h"
#include "Lang.h"
#include "MediaPlayer.h"
#include "PlayerWindow.h"
#include "Settings.h"
#include "Shell.h"
#include "Skin.h"
#include "Theme.h"
#include "Workspace.h"
#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"

#include <QEasingCurve>
#include <QElapsedTimer>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QMenu>
#include <QScreen>
#include <QTimer>
#include <algorithm>

int StartWindow::foldPlace() const
{
    const int place = Settings::get().widgetFold;
    return place == FoldLayout::Status && statusHeight() <= 0 ? int(FoldLayout::Above) : place;
}

bool StartWindow::foldMotion() const
{
    return Theme::motion() && WidgetBase::animationsEnabled();
}

FoldRow* StartWindow::foldRow()
{
    const int place = foldPlace();
    if (place == FoldLayout::Line)
        return nullptr;
    FoldRow*& row = place == FoldLayout::Status ? m_foldChips : m_foldWin;
    if (!row)
    {
        row = new FoldRow(this, place == FoldLayout::Status);
        connect(row, &FoldRow::pressedAt, this, [this](const QString& id, const QPoint& at) { toggleFold(id, at); });
        connect(row, &FoldRow::menuAt, this, &StartWindow::widgetMenu);
        connect(row, &FoldRow::moreAt, this, &StartWindow::foldMore);
    }
    return row;
}

FoldRow* StartWindow::foldRowForTest() const
{
    return foldPlace() == FoldLayout::Status ? m_foldChips : m_foldWin;
}

FoldFlight* StartWindow::flightForTest(const QString& id) const
{
    return m_flights.value(id);
}

int StartWindow::foldRows(int width) const
{
    const int place = foldPlace();
    if (place != FoldLayout::Above && place != FoldLayout::Below)
        return 0;
    const int left = int(std::count_if(m_tiles.cbegin(), m_tiles.cend(), [](const FoldEntry& t) { return t.side == 1; }));
    return FoldLayout::rowsFor(left, int(m_tiles.size()) - left, width);
}

QRect StartWindow::settleHome(QScreen* on)
{
    if (m_bar)
        return m_home = targetGeometry(on);
    // Ряд меняет высоту высокого меню, а от неё зависит, кому хватит места в колонке, — сходится за один-два шага
    for (int i = 0; i < 4; ++i)
    {
        m_home = targetGeometry(on);
        planWidgets(m_home, true);
        const int rows = foldRows(m_home.width());
        if (rows == m_foldRowsNow)
            break;
        m_foldRowsNow = rows;
    }
    m_home = targetGeometry(on);
    return m_home;
}

QPoint StartWindow::homeShift() const
{
    return m_lifting ? m_home.topLeft() - geometry().topLeft() : QPoint();
}

void StartWindow::updateHome()
{
    if (!isVisible() && !m_testShown)
        return;
    const QRect was = m_home;
    const int rows = m_foldRowsNow;
    // Меню могли растянуть — отсчитываем от того места, где оно стоит
    settleHome(screen());
    if (m_home == geometry() || (m_lifting && m_home == was))
        return;
    if (m_showAnim && m_showAnim->state() == QAbstractAnimation::Running)
        return;   // меню ещё появляется — само придёт на новое место
    if (m_lift)
        m_lift->stop();
    m_lifting = true;
    // Высота меняется сразу (плитки перекладываются один раз), место — плавно
    if (m_home.size() != size())
        setFixedSize(m_home.size());
    const auto done = [this] {
        m_lifting = false;
        move(m_home.topLeft());
        syncPlayer();
        syncWidgets();
        refreshBackdrop();   // под меню другая часть экрана; пока что-то летит — подождёт
    };
    if (!foldMotion() || rows == m_foldRowsNow)
        return done();
    const QPoint from = pos();
    auto* a = new QVariantAnimation(this);
    m_lift = a;
    a->setStartValue(0.0);
    a->setEndValue(1.0);
    a->setDuration(std::max(1, qRound(FoldLayout::FoldMs * std::clamp(Settings::get().animationMs / 140.0, 0.5, 2.0))));
    a->setEasingCurve(FoldLayout::moveCurve());   // в такт карточке
    connect(a, &QVariantAnimation::valueChanged, this, [this, from](const QVariant& v) {
        if (m_lifting && !grabbing())
            move(from + (m_home.topLeft() - from) * v.toReal());
    });
    connect(a, &QVariantAnimation::finished, this, done);
    a->start(QAbstractAnimation::DeleteWhenStopped);
}

int StartWindow::statusRight() const
{
    const Settings& st = Settings::get();
    int right = width() - Theme::ContentMargin;
    if (st.statusVersion)
        right = updateRect().left();
    if (st.statusClock && !m_clockText.isEmpty())
    {
        QFont f = Skin::current().font(Skin::Font::Meta);
        f.setPixelSize(11);
        const QString txt = m_clockText;
        right -= (st.statusVersion ? 6 : 0) + QFontMetrics(f).horizontalAdvance(txt) + 4;
    }
    return right;
}

StartWindow::FoldCells StartWindow::foldCells() const
{
    FoldCells out;
    const int place = foldPlace();
    if (m_tiles.isEmpty() || place == FoldLayout::Line)
        return out;
    if (place == FoldLayout::Status)
    {
        // Левая половина строки — монитору системы и названию плитки; тост «Вернуть» важнее, он временный
        int left = Theme::SidebarWidth + (width() - Theme::SidebarWidth) / 2;
        if (const QRect toast = undoToastRect(); toast.isValid())
            left = std::max(left, toast.x() + toast.width() + 8);
        const FoldLayout::Chips c = FoldLayout::chips(int(m_tiles.size()), left, statusRight() - 10, height() - FoldLayout::ChipH);
        const QPoint at = geometry().topLeft();
        for (int i = 0; i < m_tiles.size(); ++i)
        {
            const bool fits = i < c.cells.size();
            out.cells.insert(m_tiles[i].id, (fits ? c.cells[i] : c.more).translated(at));
            if (fits)
                out.shown << m_tiles[i].id;
        }
        if (!c.more.isNull())
            out.more = c.more.translated(at);
        for (const QRect& r : std::as_const(out.cells))
            out.strip = out.strip.united(r);
        return out;
    }

    // Считаем для меню на своём месте, показываем там, где оно сейчас (пока едет — ряд едет вместе с ним)
    const QRect home = m_lifting ? m_home : geometry();
    const QPoint shift = homeShift();
    QList<QRect> busy;
    if (place == (Settings::get().panelHangs() ? FoldLayout::Below : FoldLayout::Above) && m_panelMode)
        busy << PlayerWindow::geometryAbove(home);
    for (const WidgetBase* w : m_widgets)
        if (!w->isDocked() && !w->isTiled() && w->placement() == 3)
            busy << w->plannedGeometry().translated(shift);
    QScreen* scr = QGuiApplication::screenAt(home.center());
    QStringList left, right;
    for (const FoldEntry& t : m_tiles)
        (t.side == 1 ? left : right) << t.id;
    const FoldLayout::Cells c = FoldLayout::place(home, menuArea(scr ? scr : QGuiApplication::primaryScreen()), place == FoldLayout::Below, int(left.size()),
                                                  int(right.size()), busy);
    for (int i = 0; i < left.size(); ++i)
        out.cells.insert(left[i], c.left[i].translated(-shift));
    for (int i = 0; i < right.size(); ++i)
        out.cells.insert(right[i], c.right[i].translated(-shift));
    out.shown = left + right;
    out.strip = c.strip;
    for (const QRect& r : std::as_const(out.cells))   // квадратик мог обойти занятое место — окно ряда его накрывает
        out.strip = out.strip.united(r);
    out.strip = c.strip.isNull() ? QRect() : out.strip;
    return out;
}

// После расстановки виджетов: ряд квадратиков, кто полетел и кто приземлился
void StartWindow::syncFold(const QHash<QString, QRect>& was)
{
    FoldRow* row = m_tiles.isEmpty() && !m_foldWin && !m_foldChips ? nullptr : foldRow();
    for (FoldRow* other : {m_foldWin, m_foldChips})
        if (other && other != row)   // место в настройках сменили
            other->clearAndHide();
    const FoldCells fc = foldCells();
    const QPoint shift = homeShift();
    const bool motion = m_flyNow && foldMotion();
    const int speed = Settings::get().animationMs;

    const auto flightFor = [&](const QString& id, WidgetBase* w) {
        QPointer<FoldFlight>& f = m_flights[id];
        if (f)
            f->finish();
        f = new FoldFlight(this, id, w, foldPlace() == FoldLayout::Status);
        connect(f, &FoldFlight::landed, this, &StartWindow::foldLanded);
        connect(f, &FoldFlight::cardPressed, this, [this](const QString& wid, const QPoint& at) { toggleFold(wid, at); });
        if (id == m_flyId && !m_flyAt.isNull())
            f->setGuard(m_flyAt);
        const WidgetStack* st = Settings::get().widgetStack(id);
        f->setUnder(st && st->top != id);
        f->setBase(windowOpacity());
        if (const FoldTile* t = row ? row->tile(id) : nullptr)
            f->setTileBack(t->backdrop());
        return f.data();
    };
    const auto inFlight = [this](const QString& id) {
        const QPointer<FoldFlight> f = m_flights.value(id);
        return f && f->flying() ? f.data() : nullptr;
    };

    // Виджет из глубины стопки раскрывается туда же, куда верхний
    const auto hostOf = [this](const QString& id) {
        const WidgetStack* st = Settings::get().widgetStack(id);
        return m_widgets.value(st ? st->top : id);
    };
    for (auto it = m_flights.cbegin(); it != m_flights.cend(); ++it)
        if (const WidgetStack* st = Settings::get().widgetStack(it.key()); it.value())
            it.value()->setUnder(st && st->top != it.key());

    // Снимок фона (десятки мс) — до старта карточек: иначе часы полёта уже идут, и первый кадр прыгает вперёд
    const QRect home = fc.strip.translated(shift);
    if (row && !m_tiles.isEmpty() && !row->backdropFits(home) && (isVisible() || m_testShown)
        && !captureClean([&] { row->prepareBackdrop(home); }) && !grabbing())
        row->prepareBackdrop(home);

    QHash<QString, int> now;
    QStringList arrived;   // появились без полёта — подсветить, чтобы глаз нашёл
    for (const FoldEntry& t : std::as_const(m_tiles))
    {
        WidgetBase* w = m_widgets.value(t.id);
        now.insert(t.id, t.side);
        w->setTileLive(true);
        w->abortFade(true);
        const QRect to = fc.cells.value(t.id).translated(shift);
        FoldFlight* f = inFlight(t.id);
        if (f && !f->folding())
            f->turn(to, true, speed);   // передумали на полпути
        else if (f)
            f->redirect(to);
        else if (!m_tileIds.contains(t.id) && m_flyNow)
        {
            if (motion && !w->foldShot().isNull())
            {
                f = flightFor(t.id, w);
                f->setContent(w->foldShot(), w->foldShotBackdrop());
                f->fly(w->foldShotGeometry(), to, true, speed);
                f->repaint();   // карточка должна быть на экране раньше, чем спрячется окно
            }
            else
            {
                arrived << t.id;
                if (t.id == m_flyId && !m_flyAt.isNull())
                    flightFor(t.id, w)->guardOnly();
            }
        }
        if (w->isVisible())
            w->hide();
    }
    for (auto it = m_tileIds.cbegin(); it != m_tileIds.cend(); ++it)
    {
        WidgetBase* w = m_widgets.value(it.key());
        if (now.contains(it.key()) || !w || !m_flyNow)
            continue;
        FoldFlight* f = inFlight(it.key());
        const WidgetBase* host = hostOf(it.key());
        if (!host)
            host = w;
        const QRect to = host->plannedGeometry().translated(shift);
        if (host->placement() == 0 || !host->isVisible())
        {
            if (f)
                f->finish();
            continue;
        }
        if (motion && f)
            f->turn(to, false, speed);
        else if (motion && was.value(it.key()).isValid())
        {
            f = flightFor(it.key(), w);
            if (host != w)
                w->resize(to.size());
            f->setContent(w->contentPixmap(), host->backdropCrop());
            f->fly(was.value(it.key()), to, false, speed);
            f->repaint();
        }
        else if (it.key() == m_flyId && !m_flyAt.isNull())
            flightFor(it.key(), w)->guardOnly();
    }
    for (auto it = m_flights.begin(); it != m_flights.end();)
        if (it.value())
        {
            const WidgetBase* w = hostOf(it.key());
            if (it.value()->flying() && !it.value()->folding() && w)
                it.value()->redirect(w->plannedGeometry().translated(shift));
            it.value()->setBase(windowOpacity());
            ++it;
        }
        else
            it = m_flights.erase(it);
    for (auto it = m_flights.cbegin(); it != m_flights.cend(); ++it)   // верхний виджет стопки летит поверх остальных
        if (const WidgetStack* st = Settings::get().widgetStack(it.key()); m_flyNow && st && st->top == it.key() && it.value()->flying())
            it.value()->raise();
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w->isVeiled() && !inFlight(w->id()))
        {
            w->setVeiled(false);
            w->setWindowOpacity(windowOpacity() * w->opacityFactor());
        }
    m_tileIds = now;

    if (!row)
        return;
    if (now.isEmpty())
    {
        row->clearAndHide();
        return;
    }
    QList<FoldRow::Item> items;
    for (const QString& id : fc.shown)
        items.append({id, m_widgets.value(id), fc.cells.value(id), inFlight(id) != nullptr});
    if (fc.more.isValid())
        items.append({QString(), nullptr, fc.more, false});
    row->place(fc.strip, geometry().topLeft(), items, m_flyNow || row->isVisible());
    for (auto it = m_flights.cbegin(); it != m_flights.cend(); ++it)
        if (const FoldTile* t = row->tile(it.key()); t && it.value())
            it.value()->setTileBack(t->backdrop());
    row->setRing(m_foldFocus);
    if (foldPlace() != FoldLayout::Status)
        row->setWindowOpacity(windowOpacity());
    if (!row->isVisible())
    {
        row->show();
        row->raise();
    }
    for (const QString& id : std::as_const(arrived))
        if (FoldTile* t = row->tile(fc.shown.contains(id) ? id : QString()))
            t->flash(0.16, 600);
    if (foldPlace() == FoldLayout::Status && isVisible())
        update(0, height() - statusHeight(), width(), statusHeight());
}

void StartWindow::foldLanded(const QString& id)
{
    const QPointer<FoldFlight> f = m_flights.value(id);
    syncWidgets();   // снимет вуаль с окна или покажет квадратик
    if (f)   // карточка уходит на кадр позже, чем под ней появилось настоящее
        QTimer::singleShot(24, f, [f] {
            if (f && !f->flying())
                f->landNow();
        });
    if (m_regrabAfter)
        QTimer::singleShot(30, this, [this] { refreshBackdrop(); });
}

void StartWindow::dropFold()
{
    for (const QPointer<FoldFlight>& f : std::as_const(m_flights))
        if (f)
            f->finish();
    m_flights.clear();
    if (m_lifting)
    {
        m_lifting = false;
        if (m_lift)
            m_lift->stop();
        move(m_home.topLeft());
    }
    m_regrabAfter = false;
    for (FoldRow* row : {m_foldWin, m_foldChips})
        if (row)
        {
            row->clearAndHide();
            row->dropBackdrop();
        }
    for (WidgetBase* w : std::as_const(m_widgets))
        w->setVeiled(false);
    m_tileIds.clear();
}

void StartWindow::toggleFold(const QString& id, const QPoint& at)
{
    const WidgetBase* w = m_widgets.value(id);
    if (!w || w->isDocked())
        return;
    if (!at.isNull())
    {
        if (FloatingPanel::isToggleEcho(at))
            return;   // второй щелчок двойного клика
        FloatingPanel::markToggle(at);
    }
    QElapsedTimer prep;
    prep.start();
    QStringList stack{id};
    if (const WidgetStack* st = Settings::get().widgetStack(id))
    {
        stack = st->ids;
        if (st->top != id)   // нажали квадратик другого виджета стопки — раскрываем на нём
            setStackTop(id);
    }
    const bool evicted = std::any_of(m_tiles.cbegin(), m_tiles.cend(), [&](const FoldEntry& t) { return t.id == id && t.evicted; });
    const bool open = !evicted && !Settings::get().widgetCfg(id).collapsed;
    if (open)
    {
        for (const QString& s : std::as_const(stack))
            m_openSeq.remove(s);
    }
    else
        m_openSeq.insert(id, ++m_openCount);
    m_flyId = id;
    m_flyAt = at;
    m_flyNow = foldPlace() != FoldLayout::Line;
    if (!evicted)
        writeWidgetCfg(id, [open](WidgetCfg& c) { c.collapsed = open; });
    if (m_flyNow)
        updateHome();        // ряд появился или опустел — меню поднимается или опускается
    if (m_media && m_media->wantsPanel())
        layoutChildren();    // панель плеера могла перестать помещаться над рядом
    syncWidgets();           // сворачивает сам виджет (planWidgets по настройке), соседи подтягиваются
    m_flyNow = false;
    setFoldFocus(m_foldFocus);
    if (isVisible() && !QStandardPaths::isTestModeEnabled())
        WinShell::log(QStringLiteral("сворачивание виджета: подготовка %1 мс").arg(prep.elapsed()));
}

void StartWindow::setFoldFocus(const QString& id)
{
    if (WidgetBase* w = m_widgets.value(m_foldFocus); w && m_foldFocus != id)
        w->setFoldFocus(false);
    m_foldFocus = id;
    if (WidgetBase* w = m_widgets.value(id))
        w->setFoldFocus(!w->isTiled());
    for (FoldRow* row : {m_foldWin, m_foldChips})
        if (row)
            row->setRing(id);
}

// F6 — по кругу: виджеты у края и свободные вместе с квадратиками, потом обратно в меню
void StartWindow::cycleFoldFocus(int step)
{
    QStringList ids{QString()};
    for (const WidgetInfo& info : WidgetRegistry::all())
        if (const WidgetBase* w = m_widgets.value(info.id); w && !w->isDocked() && (w->isTiled() || (w->isVisible() && w->placement() != 0)))
            ids << info.id;
    const int n = int(ids.size()), at = std::max(0, int(ids.indexOf(m_foldFocus)));
    setFoldFocus(ids[(at + step + n) % n]);
}

void StartWindow::foldMore(const QPoint& at)
{
    const FoldCells fc = foldCells();
    setBusy(true);
    QMenu menu(this);
    for (const FoldEntry& t : std::as_const(m_tiles))
        if (const WidgetBase* w = m_widgets.value(t.id); w && !fc.shown.contains(t.id))
        {
            const FoldInfo i = w->foldInfo();
            menu.addAction(i.value.isEmpty() ? w->foldTitle() : w->foldTitle() + QLatin1Char('\t') + i.value)->setData(t.id);
        }
    const QSize sz = menu.sizeHint();
    const QAction* chosen = menu.exec(QPoint(at.x() - sz.width() / 2, at.y() - sz.height() - 12));
    setBusy(false);
    if (chosen)
        toggleFold(chosen->data().toString());
}

QAction* StartWindow::addDeskAction(QMenu& menu, const QString& id)
{
    if (!DeskLayer::allowed(id))
        return nullptr;
    return menu.addAction(Settings::get().onDesktop(id) ? TXT("Убрать со стола") : TXT("На рабочий стол"));
}

void StartWindow::widgetMenu(const QString& id, const QPoint& globalPos)
{
    WidgetBase* w = m_widgets.value(id);
    if (!w)
        return;
    if (w->isDocked())
    {
        m_workspace->showWidgetMenu(id, globalPos);   // в меню — там же размер и «Открепить»
        return;
    }
    setBusy(true);   // пока открыто меню, StartMenu не прячется от потери фокуса
    QMenu menu(w->isTiled() ? static_cast<QWidget*>(this) : w);
    const bool folded = w->isFolded();
    const int mode = Settings::get().widgetCfg(id).mode;
    QAction* side = nullptr;
    WidgetOptions::addTop(menu, w);   // быстрые действия и галочки — ради них ни раскрывать, ни лезть в настройки не нужно
    QAction* fold = menu.addAction(folded ? TXT("Развернуть виджет") : TXT("Свернуть виджет"));
    if (w->isTiled() && (mode == 1 || mode == 2))
        side = menu.addAction(mode == 1 ? TXT("Перенести вправо") : TXT("Перенести влево"));
    QAction* toLeft = !w->isTiled() && mode == 3 ? menu.addAction(TXT("Прикрепить слева от меню")) : nullptr;
    QAction* toRight = toLeft ? menu.addAction(TXT("Прикрепить справа от меню")) : nullptr;
    QAction* desk = addDeskAction(menu, id);
    QAction* settings = menu.addAction(TXT("Настройки виджета…"));
    if (!w->isTiled())
        addStackActions(menu, id);
    menu.addSeparator();
    QAction* remove = menu.addAction(TXT("Убрать виджет"));
    QAction* chosen = menu.exec(globalPos);
    setBusy(false);
    if (!chosen)
        return;
    if (stackActionChosen(chosen, id))
        return;
    if (chosen == desk)
        emit deskToggleRequested(id);
    else if (chosen == fold)
        toggleFold(id);
    else if (chosen == side)
        saveWidgetCfg(id, [mode](WidgetCfg& c) { c.mode = c.back = 3 - mode; }, false);
    else if (chosen == toLeft || chosen == toRight)
        saveWidgetCfg(id, [m = chosen == toLeft ? 1 : 2](WidgetCfg& c) { c.mode = c.back = m; }, false);
    else if (chosen == settings)
        WinShell::startSelf({QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("widgets.") + id});
    else if (chosen == remove)
    {
        const WidgetCfg old = Settings::get().widgetCfg(id);
        const QString title = w->foldTitle();
        saveWidgetCfg(id, [](WidgetCfg& c) { c.mode = 0; }, false);
        updateHome();
        // Без виджета плеер возвращается строкой у поиска — иначе кажется, что он не убрался
        const bool strip = id == QLatin1String("player") && Settings::get().mediaPlayer == 1;
        m_workspace->offerUndo((strip ? TXT("Виджет «%1» убран, строка в меню осталась") : TXT("Виджет «%1» убран")).arg(title), [this, id, old] {
            saveWidgetCfg(id, [old](WidgetCfg& c) { c = old; }, false);
            updateHome();
        });
    }
}
