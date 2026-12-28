#include "IslandsWidget.h"
#include "ClickWatch.h"
#include "../IslandLink.h"
#include "../Lang.h"
#include "../PanelMenu.h"
#include "../Settings.h"
#include "../Shell.h"
#include "../Skin.h"
#include "../Theme.h"
#include "../UserIsland.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QHelpEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QToolTip>
#include <algorithm>
#include <utility>

namespace
{
constexpr int CardPad = 12, CardGap = 6, CardMinW = 128, CardMinH = 40, CardH = 52, CardMaxH = 84;

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}

void openIslandSettings()
{
    WinShell::startSelf(QStringList{QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("taskbar.islands")});
}

// Просит ли островок такое событие (то же правило, что у исполнителя)
bool wants(const QString& folder, const char* event)
{
    const UserIsland::Def* d = UserIsland::find(folder);
    const QString e = QLatin1String(event);
    return d && (d->on.contains(e) || d->events.contains(e) || (e == QLatin1String("wheel") && !d->run.isEmpty()));
}

QStringList localFiles(const QMimeData* m)
{
    QStringList out;
    for (const QUrl& u : m->urls())
        if (u.isLocalFile())
            out << QDir::toNativeSeparators(u.toLocalFile());
    return out;
}
}

IslandsWidget::IslandsWidget(QWidget* owner) : WidgetBase(owner)
{
    setMouseTracking(true);
    setAcceptDrops(true);
    reload(false);
    resize(defaultSize());
    m_click = new ClickWatch(this, [this](QPoint pos) { clicked(pos); });
}

IslandsWidget::~IslandsWidget()
{
    if (!m_asked)
        return;
    IslandLink::Client::get()->setLive(false);
    IslandLink::Client::get()->setWanted({});
}

QString IslandsWidget::widgetTitle() { return TXT("Свои островки"); }

QSize IslandsWidget::defaultSize() const
{
    const int n = qBound(1, int(m_folders.size()), 8), rows = (n + 1) / 2;
    return QSize(DefaultWidth, TitleH + 2 + (m_folders.isEmpty() ? 84 : rows * CardH + (rows - 1) * CardGap) + CardPad);
}

QList<QRect> IslandsWidget::cells(const QRect& a, int count)
{
    QList<QRect> out;
    if (count <= 0 || a.width() < 20 || a.height() < 20)
        return out;
    const int cols = qBound(1, (a.width() + CardGap) / (CardMinW + CardGap), count);
    const int fit = std::max(1, (a.height() + CardGap) / (CardMinH + CardGap)), need = (count + cols - 1) / cols, rows = std::min(fit, need);
    const int w = (a.width() - (cols - 1) * CardGap) / cols, h = std::min(CardMaxH, (a.height() - (rows - 1) * CardGap) / rows);
    for (int i = 0; i < std::min(count, rows * cols); ++i)
        out << QRect(a.left() + (i % cols) * (w + CardGap), a.top() + (i / cols) * (h + CardGap), w, h);
    return out;
}

QRect IslandsWidget::area() const { return body().adjusted(CardPad, titleH() ? 2 : CardPad, -CardPad, -CardPad); }

int IslandsWidget::at(const QPoint& pos) const
{
    const QList<QRect> c = cells(area(), int(m_folders.size()));
    for (int i = 0; i < c.size(); ++i)
        if (c[i].contains(pos))
            return i;
    return -1;
}

void IslandsWidget::reload(bool ask)
{
    if (m_demo)
        return;
    QStringList now;
    for (const UserIsland::Def& d : UserIsland::all())
        if (!Settings::get().islandsWidgetOff.contains(d.id))
            now << d.id;
    if (now != m_folders)
    {
        m_folders = now;
        m_hover = m_drop = -1;
        emit preferredSizeChanged();
    }
    if (ask)
    {
        auto* c = IslandLink::Client::get();
        if (!std::exchange(m_asked, true))
        {
            connect(c, &IslandLink::Client::changed, this, qOverload<>(&QWidget::update));
            connect(c, &IslandLink::Client::menu, this, &IslandsWidget::showMenu);
        }
        c->setWanted(m_folders);
    }
    update();
}

void IslandsWidget::settingsReloaded()
{
    if (m_demo)
        return;
    UserIsland::rescan();
    const bool placed = isDesk() || Settings::get().widgetCfg(widgetId()).mode != 0;
    reload(m_asked && placed);
    if (m_asked && !placed) // убрали отовсюду: сценарии ради него больше не держим
    {
        IslandLink::Client::get()->setLive(false);
        IslandLink::Client::get()->setWanted({});
    }
}

void IslandsWidget::setDemo(const QStringList& folders)
{
    m_demo = true;
    m_folders = folders;
    update();
}

void IslandsWidget::live(bool on)
{
    if (m_demo || on == m_live)
        return;
    m_live = on;
    if (on)
    {
        UserIsland::rescan(); // пока меню было закрыто, островок могли создать или удалить
        reload(true);
    }
    if (m_asked)
        IslandLink::Client::get()->setLive(on);
}

void IslandsWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    live(true);
}

void IslandsWidget::hideEvent(QHideEvent* e)
{
    live(false);
    m_hover = m_drop = -1;
    WidgetBase::hideEvent(e);
}

void IslandsWidget::tileLiveChanged(bool on) { live(on || isVisible()); }
void IslandsWidget::asleepChanged(bool asleep) { live(!asleep && isVisible()); }

void IslandsWidget::setHover(int i)
{
    if (i == m_hover)
        return;
    const QString was = m_folders.value(m_hover), now = m_folders.value(i);
    m_hover = i;
    if (!m_demo && m_asked)
    {
        if (!was.isEmpty() && wants(was, "leave"))
            IslandLink::Client::get()->send(was, QStringLiteral("leave"));
        if (!now.isEmpty() && wants(now, "hover"))
            IslandLink::Client::get()->send(now, QStringLiteral("hover"));
    }
    update();
}

void IslandsWidget::mousePressEvent(QMouseEvent* e)
{
    m_click->press(e);
    WidgetBase::mousePressEvent(e);
}

void IslandsWidget::mouseMoveEvent(QMouseEvent* e)
{
    if (!e->buttons())
        setHover(at(e->position().toPoint()));
    WidgetBase::mouseMoveEvent(e);
}

void IslandsWidget::leaveEvent(QEvent* e)
{
    setHover(-1);
    WidgetBase::leaveEvent(e);
}

void IslandsWidget::clicked(const QPoint& pos)
{
    if (m_folders.isEmpty())
    {
        if (area().contains(pos))
            openIslandSettings();
        return;
    }
    const QString f = m_folders.value(at(pos));
    if (f.isEmpty() || m_demo)
        return;
    if (UserIsland::viewOf(f).ask)
        openIslandSettings();
    else
        IslandLink::Client::get()->click(f);
}

bool IslandsWidget::wheelIsOwn(const QPoint& local) const
{
    const QString f = m_folders.value(at(local));
    return WidgetBase::wheelIsOwn(local) && !f.isEmpty() && wants(f, "wheel");
}

void IslandsWidget::wheelEvent(QWheelEvent* e)
{
    const QPoint pos = e->position().toPoint();
    if (!wheelIsOwn(pos) || m_demo)
    {
        WidgetBase::wheelEvent(e);
        return;
    }
    const int dy = e->angleDelta().y();
    if ((dy > 0) != (m_wheel > 0))
        m_wheel = 0;
    m_wheel += dy;
    for (; qAbs(m_wheel) >= 120; m_wheel -= m_wheel > 0 ? 120 : -120)
        IslandLink::Client::get()->send(m_folders[at(pos)], QStringLiteral("wheel"), {{"delta", m_wheel > 0 ? 1 : -1}});
    e->accept();
}

// Правая кнопка: просит сам островок — ему; с Shift и у остальных — наше меню
void IslandsWidget::contextMenuEvent(QContextMenuEvent* e)
{
    const QString f = m_folders.value(at(e->pos()));
    if (f.isEmpty() || m_demo)
    {
        WidgetBase::contextMenuEvent(e);
        return;
    }
    e->accept();
    const UserIsland::View v = UserIsland::viewOf(f);
    if (wants(f, "right") && !v.fault && !v.ask && !(e->modifiers() & Qt::ShiftModifier))
    {
        IslandLink::Client::get()->send(f, QStringLiteral("right"));
        return;
    }
    QMenu menu(this);
    const QAction* restart = menu.addAction(TXT("Перезапустить островок"));
    const QAction* folder = menu.addAction(TXT("Папка островка"));
    const QAction* off = menu.addAction(TXT("Не показывать в меню"));
    const QAction* back = Settings::get().islandsWidgetOff.isEmpty() ? nullptr : menu.addAction(TXT("Вернуть скрытые островки"));
    menu.addSeparator();
    const QAction* tune = menu.addAction(TXT("Настроить свои островки…"));
    const QAction* widget = menu.addAction(TXT("Меню виджета…"));
    const QPoint at = e->globalPos();
    emit busyChanged(true);
    const QAction* chosen = PanelMenu::execOrShot(menu, at);
    emit busyChanged(false);
    if (!chosen)
        return;
    if (chosen == restart)
        IslandLink::Client::get()->restart(f);
    else if (chosen == folder)
        WinShell::open(QDir::toNativeSeparators(UserIsland::root() + QLatin1Char('/') + f));
    else if (chosen == tune)
        openIslandSettings();
    else if (chosen == widget)
        emit menuRequested(id(), at);
    else if (chosen == off || chosen == back)
    {
        QStringList& list = Settings::get().islandsWidgetOff;
        if (chosen == off)
            list << f;
        else
            list.clear();
        Settings::get().save();
        reload(true);
    }
}

// Список, который прислал сценарий
void IslandsWidget::showMenu(const QString& folder, const QJsonArray& items)
{
    const QList<QRect> c = cells(area(), int(m_folders.size()));
    const int i = int(m_folders.indexOf(folder));
    if (i < 0 || i >= c.size() || !isVisible() || QApplication::activePopupWidget())
        return;
    QMenu menu(this);
    QHash<QAction*, QJsonObject> what;
    for (const QJsonValue& v : items)
    {
        const QJsonObject o = v.isString() ? QJsonObject{{"text", v}, {"id", v}} : v.toObject();
        const QString text = o["text"].toString().left(80);
        if (text == QLatin1String("-"))
        {
            menu.addSeparator();
            continue;
        }
        if (text.isEmpty() || what.size() >= 30)
            continue;
        QAction* a = menu.addAction(QString(text).replace(QLatin1Char('&'), QLatin1String("&&")));
        if (o.contains(QLatin1String("checked")))
        {
            a->setCheckable(true);
            a->setChecked(o["checked"].toBool());
        }
        what.insert(a, o);
    }
    if (what.isEmpty())
        return;
    emit busyChanged(true);
    QAction* chosen = PanelMenu::execOrShot(menu, mapToGlobal(c[i].bottomLeft() + QPoint(0, 4)));
    emit busyChanged(false);
    if (what.contains(chosen))
        IslandLink::Client::get()->choose(folder, what.value(chosen));
}

void IslandsWidget::dragEnterEvent(QDragEnterEvent* e)
{
    if (m_demo || localFiles(e->mimeData()).isEmpty() || std::none_of(m_folders.cbegin(), m_folders.cend(), [](const QString& f) { return wants(f, "drop"); }))
    {
        e->ignore();
        return;
    }
    e->setDropAction(Qt::CopyAction);
    e->accept();
}

void IslandsWidget::dragMoveEvent(QDragMoveEvent* e)
{
    int i = at(e->position().toPoint());
    if (i >= 0 && !wants(m_folders[i], "drop"))
        i = -1;
    if (i != std::exchange(m_drop, i))
        update();
    e->setDropAction(Qt::CopyAction);
    e->setAccepted(i >= 0);
}

void IslandsWidget::dragLeaveEvent(QDragLeaveEvent*)
{
    m_drop = -1;
    update();
}

void IslandsWidget::dropEvent(QDropEvent* e)
{
    const int i = std::exchange(m_drop, -1);
    update();
    if (i < 0 || i >= m_folders.size())
        return;
    e->setDropAction(Qt::CopyAction); // файл остаётся на месте: Проводник ничего не удалит
    e->accept();
    IslandLink::Client::get()->send(m_folders[i], QStringLiteral("drop"), {{"files", QJsonArray::fromStringList(localFiles(e->mimeData()))}});
}

bool IslandsWidget::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        auto* h = static_cast<QHelpEvent*>(e);
        if (const QString f = m_folders.value(at(h->pos())); !f.isEmpty())
        {
            const UserIsland::Def* d = UserIsland::find(f);
            const QString tip = UserIsland::viewOf(f).tip;
            QToolTip::showText(h->globalPos(), tip.isEmpty() ? (d ? d->title : f) : tip, this);
            return true;
        }
    }
    return WidgetBase::event(e);
}

void IslandsWidget::drawCard(QPainter& p, const QRect& r, const QString& folder, bool hot) const
{
    const UserIsland::View v = UserIsland::viewOf(folder);
    const bool drop = m_drop >= 0 && m_folders.value(m_drop) == folder;
    const QColor fill = drop ? Theme::selectedFill() : Theme::ChipBg.color();
    const QColor ink = drop ? Theme::onFill(fill) : Theme::TextColor.color();
    QColor low = drop ? ink : Theme::SubText.color();
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(r, 8, 8);
    if (hot && !drop)
    {
        p.setBrush(Theme::TileHover.color());
        p.drawRoundedRect(r, 8, 8);
    }
    const bool big = r.height() >= 66 && r.width() >= 150, words = !v.text.isEmpty() || !v.sub.isEmpty();
    const int is = big ? 24 : 18;
    const QRectF ir(words ? r.left() + 12 : r.center().x() - is / 2.0, r.center().y() - is / 2.0, is, is);
    const bool icon = UserIsland::drawIcon(p, ir, v.icon, v.dir, ink);
    if (words)
    {
        const int left = icon ? int(ir.right()) + 10 : r.left() + 12;
        const QRect tr(left, r.top(), r.right() - 8 - left, r.height());
        const QFont topF = sized(big ? 17 : 14, QFont::DemiBold), lowF = sized(big ? 13 : 12);
        const QFontMetrics tm(topF), lm(lowF);
        if (!v.text.isEmpty() && !v.sub.isEmpty() && r.height() >= tm.height() + lm.height() + (v.bar >= 0 ? 12 : 2)) // низкая карточка — одна строка
        {
            const int h = tm.height() + lm.height(), y = tr.center().y() - h / 2 + 1;
            p.setFont(topF);
            p.setPen(ink);
            p.drawText(QRect(tr.left(), y, tr.width(), tm.height()), Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(v.text, Qt::ElideRight, tr.width()));
            p.setFont(lowF);
            p.setPen(low);
            p.drawText(QRect(tr.left(), y + tm.height(), tr.width(), lm.height()), Qt::AlignLeft | Qt::AlignVCenter, lm.elidedText(v.sub, Qt::ElideRight, tr.width()));
        }
        else
        {
            p.setFont(topF);
            p.setPen(ink);
            p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(v.text.isEmpty() ? v.sub : v.text, Qt::ElideRight, tr.width()));
        }
    }
    if (v.bar >= 0)
    {
        const QRectF line(r.left() + 10, r.bottom() - 4, r.width() - 20, 2);
        QColor track = ink;
        track.setAlpha(40);
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(line, 1, 1);
        p.setBrush(ink);
        if (v.bar > 0)
            p.drawRoundedRect(QRectF(line.topLeft(), QSizeF(std::max(2.0, line.width() * v.bar / 100), 2)), 1, 1);
    }
    if (v.fault || v.ask) // сломался или ждёт разрешения
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::Signal.color());
        p.drawEllipse(QPointF(r.right() - 9, r.top() + 10), 3, 3);
    }
}

void IslandsWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing);
    const QRect a = area();
    if (m_folders.isEmpty())
    {
        const int flags = Qt::AlignCenter | Qt::TextWordWrap;
        const bool hidden = UserIsland::enabled() && !UserIsland::all().isEmpty();
        QString msg = !UserIsland::enabled() ? TXT("Свои островки выключены. Нажмите, чтобы включить их в настройках.")
                      : hidden               ? TXT("Все островки скрыты. Нажмите, чтобы открыть настройки.")
                                             : TXT("Своих островков пока нет. Нажмите, чтобы создать первый.");
        p.setFont(sized(12));
        if (p.fontMetrics().boundingRect(QRect(0, 0, a.width(), 1000), flags, msg).height() > a.height())
            msg = TXT("Нет островков");
        p.setPen(Theme::SubText.color());
        p.drawText(a, flags, msg);
        return;
    }
    const QList<QRect> c = cells(a, int(m_folders.size()));
    for (int i = 0; i < c.size(); ++i)
    {
        const int more = int(m_folders.size() - c.size());
        if (more > 0 && i == c.size() - 1 && c.size() > 1) // не поместились: последнее место — сколько ещё
        {
            p.setFont(sized(13));
            p.setPen(Theme::SubText.color());
            p.drawText(c[i], Qt::AlignCenter, QStringLiteral("+%1").arg(more + 1));
            continue;
        }
        drawCard(p, c[i], m_folders[i], i == m_hover);
    }
}

QString IslandsWidget::foldSummary() const
{
    if (m_folders.isEmpty())
        return QStringLiteral("—");
    const UserIsland::View v = UserIsland::viewOf(m_folders.first());
    return v.text.isEmpty() ? v.sub : v.text;
}

FoldInfo IslandsWidget::foldInfo() const
{
    FoldInfo i;
    i.value = m_folders.isEmpty() ? QStringLiteral("—") : QString::number(m_folders.size());
    i.tip = m_folders.isEmpty() ? widgetTitle() : widgetTitle() + QStringLiteral(" · ") + foldSummary();
    return i;
}

void IslandsWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const { UserIsland::drawIcon(p, r, QStringLiteral("code"), {}, c); }

QStringList IslandsWidget::selfTest()
{
    QStringList fails;
    const auto check = [&fails](bool ok, const char* what) { if (!ok) fails << QStringLiteral("свои островки в меню: ") + QString::fromUtf8(what); };
    const QRect a(10, 30, 276, 110);
    check(cells(a, 0).isEmpty() && cells(a, 1).size() == 1 && cells(a, 1)[0].width() == 276, "одна карточка — во всю ширину");
    const QList<QRect> four = cells(a, 4);
    check(four.size() == 4 && four[0].width() == 135 && four[1].left() == 151 && four[3].bottom() <= a.bottom(), "четыре карточки — два на два");
    check(cells(a, 9).size() == 4 && cells(QRect(0, 0, 108, 36), 5).size() == 1, "не поместившиеся не рисуем");
    for (int w = 60; w < 700; w += 37)
        for (int h = 24; h < 500; h += 31)
            for (int n = 1; n < 12; ++n)
            {
                const QList<QRect> c = cells(QRect(0, 0, w, h), n);
                for (int i = 0; i < c.size(); ++i)
                    if (!QRect(0, 0, w, h).contains(c[i]) || (i && c[i].intersects(c[i - 1])))
                    {
                        check(false, "карточки не выходят за край и не налезают");
                        return fails;
                    }
            }
    return fails;
}
