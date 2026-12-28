// Стопка виджетов-окон рядом с меню: несколько виджетов на одном месте, виден один. Стопка внутри меню — WorkspaceStack.cpp.
#include "StartWindow.h"
#include "Config.h"
#include "Lang.h"
#include "Settings.h"
#include "WidgetSnap.h"
#include "Workspace.h"
#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"

#include <QAction>
#include <QGuiApplication>
#include <QMenu>
#include <QScreen>

QList<WidgetInfo> StartWindow::widgetOrder() const
{
    QList<WidgetInfo> out;
    QStringList done;
    for (const WidgetInfo& info : WidgetRegistry::all())
    {
        if (done.contains(info.id))
            continue;
        const WidgetStack* st = Settings::get().widgetStack(info.id);
        const QStringList ids = st ? st->ids : QStringList{info.id};
        for (const QString& id : ids)
            if (const WidgetInfo* i = WidgetRegistry::find(id); i && !done.contains(id))
            {
                out.append(*i);
                done << id;
            }
    }
    return out;
}

// Курсор над другим виджетом или один почти накрыл другой. Shift — просто положить рядом
QString StartWindow::stackHostAt(const QString& id, const QPoint& global) const
{
    const WidgetBase* w = m_widgets.value(id);
    if (!w || (QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier))
        return {};
    QString best;
    double most = 0.7;
    for (const WidgetBase* o : m_widgets)
    {
        if (!o || o == w || o->isDocked() || o->isTiled() || o->placement() == 0 || !o->isVisible() || o->isFadingOut())
            continue;
        const QRect g = o->geometry();
        // У края меню виджеты стоят колонкой, и там же место для возвращаемого — в стопку только с середины
        if (o->placement() != 3)
        {
            if (g.adjusted(g.width() / 4, g.height() / 4, -g.width() / 4, -g.height() / 4).contains(global))
                return o->id();
            continue;
        }
        if (g.contains(global))
            return o->id();
        if (overWorkspace(global))
            continue;   // над меню решает рабочая область
        const QRect common = g.intersected(w->geometry());
        const double least = std::min(double(g.width()) * g.height(), double(w->width()) * w->height());
        const double part = common.isEmpty() || least <= 0 ? 0 : double(common.width()) * common.height() / least;
        if (part >= most)
        {
            most = part;
            best = o->id();
        }
    }
    return best;
}

void StartWindow::joinWindowStack(const QString& id, const QString& host)
{
    const WidgetInfo* a = WidgetRegistry::find(id);
    const WidgetInfo* b = WidgetRegistry::find(host);
    if (!a || !b)
        return;
    WidgetBase* hw = ensureWidget(*b);
    QSize size = Settings::get().widgetCfg(host).size;
    if (size.width() <= 0)
        size.setWidth(hw->defaultSize().width());
    if (size.height() <= 0)
        size.setHeight(hw->defaultSize().height());
    size = size.expandedTo(hw->minSize()).expandedTo(ensureWidget(*a)->minSize());
    {
        const FileLock lock;
        Settings::get().load();
        if (!Settings::get().joinWidgetStack(id, host, size))
            return;
        Settings::get().save();
    }
    reconcileDocked();                      // был плиткой в меню — оттуда уходит
    saveWidgetCfg(id, [](WidgetCfg&) {}, false);   // сообщить остальным, расставить окна, обновить фон
}

void StartWindow::leaveWindowStack(const QString& id)
{
    const WidgetStack* st = Settings::get().widgetStack(id);
    const WidgetBase* top = st ? m_widgets.value(st->top) : nullptr;
    if (!top)
        return;
    const QRect g = top->plannedGeometry();
    const QScreen* screen = QGuiApplication::screenAt(geometry().center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const int step = g.width() + FloatingPanel::Gap;
    const bool right = g.right() + step <= screen->availableGeometry().right()
                       && !QRect(g.translated(step, 0)).intersects(geometry());
    const QPoint off = g.topLeft() + QPoint(right ? step : -step, 0) - geometry().topLeft();
    {
        const FileLock lock;
        Settings::get().load();
        Settings::get().leaveWidgetStack(id);
        Settings::get().editWidget(id).placeAt(0, off);
        Settings::get().save();
    }
    saveWidgetCfg(id, [](WidgetCfg&) {}, false);
}

void StartWindow::flipWindowStack(const QString& id, int step)
{
    if (const WidgetStack* st = Settings::get().widgetStack(id); st && step)
    {
        const int n = int(st->ids.size());
        showInWindowStack(st->ids[((st->ids.indexOf(st->top) + step) % n + n) % n], step);
    }
}

void StartWindow::setStackTop(QString id)
{
    const FileLock lock;
    Settings::get().load();
    for (WidgetStack& s : Settings::get().widgetStacks)
        if (s.ids.contains(id))
        {
            if (m_openSeq.contains(s.top))   // очередь «кого раскрывали» — у стопки одна
                m_openSeq.insert(id, m_openSeq.value(s.top));
            s.top = id;
        }
    Settings::get().save();
}

// id — копией: ссылка на строку из самой стопки повисла бы после load()
bool StartWindow::showInWindowStack(QString id, int dir)
{
    const WidgetStack* st = Settings::get().widgetStack(id);
    const WidgetInfo* info = WidgetRegistry::find(id);
    if (!st || !info || st->top == id)
        return false;
    WidgetBase* from = m_widgets.value(st->top);
    if (from && from->isBusy())
        return false;
    if (!dir)
        dir = int(st->ids.indexOf(id) - st->ids.indexOf(st->top));
    setStackTop(id);
    WidgetBase* to = ensureWidget(*info);
    if (from && from->isVisible() && !from->isFolded() && !from->isFadingOut())
    {
        from->endFlip();
        to->abortFade(true);
        to->resize(from->size());
        to->adoptBackdrop(*from);
        to->startFlip(from->contentPixmap(), dir > 0 ? 1 : -1);
        m_flipOut = from;
    }
    syncWidgets();
    return true;
}

void StartWindow::addStackActions(QMenu& menu, const QString& id)
{
    const auto titleOf = [](const QString& w) {
        const WidgetInfo* i = WidgetRegistry::find(w);
        return i ? i->title() : w;
    };
    const WidgetStack* st = Settings::get().widgetStack(id);
    menu.addSeparator();
    if (st)
    {
        QMenu* show = menu.addMenu(TXT("Показать из стопки"));
        for (const QString& other : st->ids)
        {
            QAction* a = show->addAction(titleOf(other));
            a->setCheckable(true);
            a->setChecked(other == st->top);
            a->setData(QStringLiteral("show:") + other);
        }
        menu.addAction(TXT("Вынуть из стопки"))->setData(QStringLiteral("take:") + id);
    }
    QMenu* add = menu.addMenu(st ? TXT("Добавить в стопку") : TXT("Собрать в стопку с"));
    for (const WidgetInfo& info : WidgetRegistry::all())
        if (info.id != id && !(st && st->ids.contains(info.id)))
            add->addAction(info.title())->setData(QStringLiteral("add:") + info.id);
    add->menuAction()->setVisible(!add->isEmpty());
}

bool StartWindow::stackActionChosen(const QAction* chosen, const QString& id)
{
    const QString what = chosen->data().toString();
    const QString arg = what.section(QLatin1Char(':'), 1);
    if (what.startsWith(QLatin1String("show:")))
        showInWindowStack(arg);
    else if (what.startsWith(QLatin1String("take:")))
        leaveWindowStack(arg);
    else if (what.startsWith(QLatin1String("add:")))
        joinWindowStack(arg, id);
    else
        return false;
    return true;
}
