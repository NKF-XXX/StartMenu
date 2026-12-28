// Стопка виджетов: несколько виджетов на месте одного. Колесо и точки справа листают, виден один.
#include "Workspace.h"
#include "Lang.h"
#include "Skin.h"
#include "Theme.h"
#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"

#include <QApplication>
#include <QMenu>
#include <QPainter>
#include <QVariantAnimation>
#include <QWheelEvent>

namespace
{
    QString titleOf(const QString& id)
    {
        const WidgetInfo* info = WidgetRegistry::find(id);
        return info ? info->title() : id;
    }

    constexpr int DotGap = 8;   // между точками: шаг 14, в соседнюю не попасть

    QRect middle(const QRect& r)
    {
        return r.adjusted(r.width() / 4, r.height() / 4, -r.width() / 4, -r.height() / 4);
    }
}

// ---------- где что стоит ----------

QRect Workspace::dockedRect(const Tile& tile, const QRect& r) const
{
    const QRect in = r.adjusted(WidgetBand, WidgetBand, -WidgetBand, -WidgetBand);
    return tile.isStack() ? in.adjusted(0, 0, -StackStrip, -StackPeek) : in;
}

QSize Workspace::minCells(const Tile& tile) const
{
    QSize out(2, 2);
    for (const QString& id : tile.widgetIds())
        out = out.expandedTo(minCells(id));
    return out;
}

// Точки столбиком у правого края; у видимого виджета — чёрточка
QRect Workspace::stackDotRect(const QRect& r, int count, int active, int i)
{
    constexpr int D = 6, Long = 14, Gap = DotGap;
    const int total = (count - 1) * (D + Gap) + Long;
    const int x = r.right() + 1 - (WidgetBand + StackStrip) / 2 - D / 2;
    int y = r.top() + (r.height() - StackPeek - total) / 2;
    for (int k = 0; k < i; ++k)
        y += (k == active ? Long : D) + Gap;
    return QRect(x, y, D, i == active ? Long : D);
}

int Workspace::stackDotAt(const Tile& tile, const QRect& r, const QPoint& cp) const
{
    if (!tile.isStack())
        return -1;
    const int n = int(tile.stack.size()), active = int(tile.stack.indexOf(tile.widget));
    for (int i = 0; i < n; ++i)
    {
        // Зона щелчка — вся полоса справа от виджета (24 px): его кнопки она не накрывает
        const QRect dot = stackDotRect(r, n, active, i);
        const int zone = WidgetBand + StackStrip;
        if (QRect(r.right() + 1 - zone, dot.y() - DotGap / 2, zone, dot.height() + DotGap).contains(cp))
            return i;
    }
    return -1;
}

void Workspace::paintStackDots(QPainter& p, const Tile& tile, const QRect& r)
{
    const int n = int(tile.stack.size()), active = int(tile.stack.indexOf(tile.widget));
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (int i = 0; i < n; ++i)
    {
        QColor c = Theme::TextColor.color();
        c.setAlphaF(i == active ? 0.95f : 0.4f);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(stackDotRect(r, n, active, i)), 3, 3);
    }
    p.restore();
}

// ---------- листание ----------

bool Workspace::flipStack(const QString& id, int step)
{
    for (const Group& g : Config::instance().groups())
        for (const Tile& t : g.tiles())
            if (t.isStack() && t.stack.contains(id) && step)
            {
                const int n = int(t.stack.size());
                return showInStack(t.stack[((t.stack.indexOf(t.widget) + step) % n + n) % n], step);
            }
    return false;
}

bool Workspace::showInStack(const QString& id, int direction)
{
    if (id.isEmpty() || m_mode != Mode::Idle || folderOpen())
        return false;
    auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
        for (int t = 0; t < groups[g].tiles().size() && t < m_geo[g].tiles.size(); ++t)
        {
            Tile& tile = groups[g].tiles()[t];
            if (!tile.isStack() || !tile.stack.contains(id) || tile.widget == id)
                continue;
            endFlip();
            const QString was = tile.widget;
            const int dir = direction ? direction : int(tile.stack.indexOf(id) - tile.stack.indexOf(was));
            QWidget* from = m_docked.value(was);
            const bool animate = WidgetBase::animationsEnabled() && isVisible() && !testAttribute(Qt::WA_DontShowOnScreen)
                                 && from && from->isVisible();
            const QPixmap shot = animate ? from->grab() : QPixmap();
            // Печатали в заметках — буквы не должны уйти в соседний виджет
            if (from && QApplication::focusWidget() && (from == QApplication::focusWidget() || from->isAncestorOf(QApplication::focusWidget())))
                window()->setFocus();
            tile.widget = id;
            if (g < m_geoKeys.size())
                m_geoKeys[g] = groupKey(groups[g]);
            const QRect place = toView(m_geo[g].tiles[t]);
            QWidget* to = widgetFor ? widgetFor(id) : nullptr;
            if (animate && to && to->parentWidget() == this)
            {
                to->setGeometry(dockedRect(tile, place));
                m_flip = {id, shot, to->grab(), dir > 0 ? 1 : -1, 0};
                if (!m_flipAnim)
                {
                    m_flipAnim = new QVariantAnimation(this);
                    m_flipAnim->setDuration(180);
                    m_flipAnim->setEasingCurve(QEasingCurve::OutCubic);
                    m_flipAnim->setStartValue(0.0);
                    m_flipAnim->setEndValue(1.0);
                    connect(m_flipAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                        if (m_flip.id.isEmpty())
                            return;
                        m_flip.k = v.toDouble();
                        update(widgetViewRect(m_flip.id));
                    });
                    connect(m_flipAnim, &QVariantAnimation::finished, this, [this] { endFlip(); });
                }
                m_flipAnim->start();
            }
            placeDocked();
            update(place);
            if (!m_stackSave.isSingleShot())
            {
                m_stackSave.setSingleShot(true);
                m_stackSave.setInterval(500);
                connect(&m_stackSave, &QTimer::timeout, this, [] { Config::instance().save(); });
            }
            m_stackSave.start();
            return true;
        }
    return false;
}

void Workspace::endFlip()
{
    if (m_flip.id.isEmpty())
        return;
    const QRect r = widgetViewRect(m_flip.id);
    m_flip = {};
    if (m_flipAnim)
        m_flipAnim->stop();
    placeDocked();
    update(r);
}

void Workspace::paintFlip(QPainter& p, const Tile& tile, const QRect& r)
{
    const QRect in = dockedRect(tile, r);
    const qreal h = in.height(), k = m_flip.k;
    p.save();
    p.setClipRect(in, Qt::IntersectClip);
    p.setOpacity(1 - k);
    p.drawPixmap(QPointF(in.x(), in.y() - m_flip.dir * k * h), m_flip.from);
    p.setOpacity(k);
    p.drawPixmap(QPointF(in.x(), in.y() + m_flip.dir * (1 - k) * h), m_flip.to);
    p.restore();
}

// Сюда колесо доходит, если самому виджету оно не нужно (списки и громкость листаются внутри); над точками — всегда
bool Workspace::stackWheel(QWheelEvent* e)
{
    const int dy = e->angleDelta().y();
    if (!dy || m_mode != Mode::Idle || folderOpen() || (e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)))
        return false;
    const QPoint cp = toContent(e->position().toPoint());
    const auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size() && g < m_geo.size(); ++g)
        for (int t = 0; t < groups[g].tiles().size() && t < m_geo[g].tiles.size(); ++t)
        {
            const Tile& tile = groups[g].tiles()[t];
            if (!tile.isStack() || !m_geo[g].tiles[t].contains(cp))
                continue;
            // Меню прокручивали, и стопка сама приехала под курсор — прокрутку не обрываем
            if (m_scrolledAt.isValid() && m_scrolledAt.elapsed() < 350)
                return false;
            e->accept();
            if (!m_flip.id.isEmpty() && m_flip.k < 0.7)
                return true;
            if ((m_wheelSum > 0) != (dy > 0))
                m_wheelSum = 0;
            m_wheelSum += dy;
            if (qAbs(m_wheelSum) >= 120)
            {
                const int step = m_wheelSum < 0 ? 1 : -1;
                m_wheelSum = 0;
                flipStack(tile.widget, step);
            }
            return true;
        }
    return false;
}

// ---------- собрать и разобрать ----------

QString Workspace::stackTargetAt(const QPoint& view)
{
    if (!m_pv || folderOpen())
        return {};
    const QPoint cp = toContent(view);
    if (!m_pvTarget.stackWith.isEmpty() && m_pvStackKeep.contains(cp))
        return m_pvTarget.stackWith;
    const auto baseRect = [this](const QString& id) {
        for (int g = 0; g < m_pvBase.size() && g < m_pvGeo.geo.size(); ++g)
            for (int t = 0; t < m_pvBase[g].tiles().size() && t < m_pvGeo.geo[g].tiles.size(); ++t)
                if (m_pvBase[g].tiles()[t].widget == id)
                    return m_pvGeo.geo[g].tiles[t];
        return QRect();
    };
    // Смотрим и на то, что видно сейчас (место уже раздвинуто), и на раскладку без показа
    const auto& groups = Config::instance().groups();
    for (int g = 0; g < groups.size() && g < m_animTo.size(); ++g)
        for (int t = 0; t < groups[g].tiles().size() && t < m_animTo[g].tiles.size(); ++t)
        {
            const Tile& tile = groups[g].tiles()[t];
            if (!tile.isWidget() || !WidgetRegistry::find(tile.widget))
                continue;
            const QRect seen = m_animTo[g].tiles[t], base = baseRect(tile.widget);
            if (base.isEmpty() || !(middle(seen).contains(cp) || middle(base).contains(cp)))
                continue;
            m_pvStackKeep = middle(seen).contains(cp) ? seen.united(base) : base;
            return tile.widget;
        }
    m_pvStackKeep = {};
    return {};
}

bool Workspace::addToStack(const QString& id, const QString& host)
{
    Config& c = Config::instance();
    if (id == host || !c.findWidget(host).valid())
        return false;
    const auto tileOf = [&c](const WidgetSpot& s) -> Tile& { return c.layouts()[s.layout].groups[s.group].tabs[s.tab].tiles[s.tile]; };
    if (tileOf(c.findWidget(host)).widgetIds().contains(id))
        return showInStack(id);
    endFlip();
    if (c.findWidget(id).valid())
        c.removeWidgetTile(id);
    else if (widgetAdopt)
        widgetAdopt(id);
    const WidgetSpot sp = c.findWidget(host);   // после удаления плитки номера могли сдвинуться
    if (!sp.valid())
        return false;
    Tile& t = tileOf(sp);
    QStringList ids = t.widgetIds();
    ids.insert(ids.indexOf(host) + 1, id);
    t.widget = id;
    t.setWidgetIds(ids);
    applyDockCells(id, QSize(t.cells));   // подрастает, если новому тесно
    finish();
    return true;
}

bool Workspace::takeFromStack(const QString& id)
{
    Config& c = Config::instance();
    const WidgetSpot sp = c.findWidget(id);
    if (!sp.valid())
        return false;
    const Tile t = c.layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile];
    if (!t.isStack())
        return false;
    endFlip();
    const bool here = sp.layout == c.activeLayout();
    const QList<Group> before = c.groups();
    c.insertWidgetDefault(id, widgetCells ? widgetCells(id) : t.cells);   // сама вынимает его из прежнего места
    finish();
    roomToTheRight(id);
    if (here)
        setUndo(before, TXT("Виджет «%1» — вне стопки").arg(titleOf(id)), -1, {});   // заодно вернётся и прежний размер
    return true;
}

// ---------- правый клик ----------

void Workspace::addStackMenu(QMenu& menu, const QString& id)
{
    const WidgetSpot sp = Config::instance().findWidget(id);
    if (!sp.valid())
        return;
    const Tile t = Config::instance().layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile];
    menu.addSeparator();
    if (t.isStack())
    {
        QMenu* show = menu.addMenu(TXT("Показать из стопки"));
        for (const QString& other : t.stack)
        {
            QAction* a = show->addAction(titleOf(other));
            a->setCheckable(true);
            a->setChecked(other == t.widget);
            a->setData(QStringLiteral("show:") + other);
        }
        menu.addAction(TXT("Вынуть из стопки"))->setData(QStringLiteral("take:") + id);
    }
    QMenu* add = menu.addMenu(t.isStack() ? TXT("Добавить в стопку") : TXT("Собрать в стопку с"));
    for (const WidgetInfo& info : WidgetRegistry::all())
        if (!t.widgetIds().contains(info.id))
            add->addAction(info.title())->setData(QStringLiteral("add:") + info.id);
    add->menuAction()->setVisible(!add->isEmpty());
}

bool Workspace::stackChosen(const QAction* chosen, const QString& id)
{
    const QString what = chosen->data().toString();
    const QString arg = what.section(QLatin1Char(':'), 1);
    if (what.startsWith(QLatin1String("show:")))
        showInStack(arg);
    else if (what.startsWith(QLatin1String("take:")))
        takeFromStack(arg);
    else if (what.startsWith(QLatin1String("add:")))
        addToStack(arg, id);
    else
        return false;
    return true;
}
