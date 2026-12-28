// Панель: свои островки (UserIsland) — вид, мышь и события; сценарии исполняет UserIsland::Host
#include "TaskbarWindow.h"
#include "PanelScreen.h"

#include "IslandLink.h"
#include "PanelMenu.h"
#include "PanelText.h"
#include "Settings.h"
#include "Shell.h"
#include "Lang.h"
#include "TaskbarSide.h"
#include "Theme.h"
#include "UserIsland.h"
#include "WaitLogic.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QPainter>
#include <QPointer>

namespace
{
constexpr int IconBox = 28, Pad = 6;

int widthOf(const QFont& f, const QString& s) { return QFontMetrics(f).horizontalAdvance(s); }

void openIslandSettings()
{
    WinShell::startSelf(QStringList{QStringLiteral("--settings"), QStringLiteral("--open"), QStringLiteral("taskbar.islands")});
}
}

int TaskbarWindow::mineWidth(const QString& widgetId) const
{
    const UserIsland::View v = UserIsland::viewOf(UserIsland::folderOf(widgetId));
    if (TaskbarSide::on())
        return v.icon.isEmpty() || v.text.isEmpty() ? 40 : 48;
    if (v.width > 0)
        return v.width;
    const int text = qMax(widthOf(textFont(Theme::Scale::FontSmall, true), v.text), widthOf(numFont(Theme::Scale::FontCaption, false), v.sub));
    if (text == 0)
        return 40;
    // Ступенями по 8: от каждой новой цифры соседи не дрожат
    return qBound(44, (((v.icon.isEmpty() ? Pad : IconBox) + text + Pad + 7) / 8) * 8, 280);
}

void TaskbarWindow::paintMine(QPainter& p, const QString& widgetId, const QRectF& r, const QColor& meta) const
{
    const UserIsland::View v = UserIsland::viewOf(UserIsland::folderOf(widgetId));
    const QColor fg = Theme::TextColor.color();
    const QFont topF = textFont(Theme::Scale::FontSmall, true), lowF = numFont(Theme::Scale::FontCaption, false);
    const bool side = TaskbarSide::standing;
    const bool text = (!v.text.isEmpty() || !v.sub.isEmpty()) && !(side && r.height() < 44 && !v.icon.isEmpty()); // в тесноте столбика — один значок
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (m_mineOver == widgetId)
    {
        QColor c = Theme::TileHover.color();
        c.setAlphaF(qMin(1.0f, c.alphaF() * 2));
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(r, plateRad(r), plateRad(r));
    }
    QPointF c(side || !text ? r.center().x() : r.left() + 14, r.center().y());
    if (side && text && !v.icon.isEmpty())
        c.setY(r.top() + 15);
    const bool icon = UserIsland::drawIcon(p, QRectF(c.x() - 8, c.y() - 8, 16, 16), v.icon, v.dir, fg);
    if (side && text)
    {
        // Столбиком — только первая строка: не помещается — мельче, потом с многоточием
        QFont f = topF;
        while (f.pixelSize() > 9 && QFontMetricsF(f).horizontalAdvance(v.text) > r.width() - 2)
            f.setPixelSize(f.pixelSize() - 1);
        p.setFont(f);
        p.setPen(fg);
        p.drawText(icon ? QRectF(r.left(), r.top() + 26, r.width(), 16) : r, Qt::AlignCenter, QFontMetrics(f).elidedText(v.text, Qt::ElideRight, qFloor(r.width())));
    }
    else if (text)
    {
        const QRectF tr(r.left() + (icon ? IconBox : Pad), r.top(), r.width() - (icon ? IconBox : Pad) - 4, r.height());
        if (!v.sub.isEmpty() && !v.text.isEmpty())
            twoLines(p, tr, topF, lowF, v.text, v.sub, meta);
        else
        {
            const QString& one = v.text.isEmpty() ? v.sub : v.text;
            p.setFont(topF);
            p.setPen(fg);
            p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(topF).elidedText(one, Qt::ElideRight, qCeil(tr.width())));
        }
    }
    if (v.bar >= 0)
    {
        const QRectF line(r.left() + Pad, r.bottom() - 2, r.width() - 2 * Pad, 2);
        QColor track = fg;
        track.setAlpha(40);
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(line, 1, 1);
        p.setBrush(fg);
        if (v.bar > 0)
            p.drawRoundedRect(QRectF(line.topLeft(), QSizeF(qMax(2.0, line.width() * v.bar / 100), 2)), 1, 1);
    }
    if (v.fault || v.ask) // сломался или ждёт разрешения
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::Signal.color());
        p.drawEllipse(icon ? c + QPointF(9, -8) : QPointF(r.right() - 5, r.top() + 6), 3, 3);
    }
    p.restore();
}

// Островки на панели — исполнителю. Зовётся после каждой смены состава и настроек
void TaskbarWindow::syncMine()
{
    if (m_preview)
        return;
    QStringList on;
    for (const TaskbarItem& it : std::as_const(m_items))
        if (UserIsland::isMine(it.widgetId))
            on << UserIsland::folderOf(it.widgetId);
    const bool main = !PanelScreen::second();
    if (main)
        IslandLink::serve([this] { syncMine(); });
    for (const QString& f : main ? IslandLink::wanted() : QStringList()) // островки, которые показывает виджет в меню: исполняем здесь же, одной копией
        if (!on.contains(f))
            on << f;
    if (!UserIsland::Host::running() && !UserIsland::enabled())
        return;
    UserIsland::Host* h = UserIsland::Host::get();
    if (!m_mineOn)
    {
        m_mineOn = true;
        connect(h, &UserIsland::Host::changed, this, [this](const QString& folder) {
            const QString id = UserIsland::kindId(folder);
            for (const Cell& c : std::as_const(m_layout.cells))
                if (m_items[c.item].widgetId == id && m_mineW.value(id) != mineWidth(id))
                {
                    m_mineW[id] = mineWidth(id);
                    relayout();
                    update();
                    return;
                }
            updateItem(id);
        });
        connect(h, &UserIsland::Host::listChanged, this, [this] {
            syncMine();
            relayout();
            update();
        });
        connect(h, &UserIsland::Host::menu, this, [this](const QString& folder, const QJsonArray& items) {
            if (!IslandLink::takeMenu(folder, items))
                mineMenu(folder, items);
        }, Qt::QueuedConnection);
        connect(h, &UserIsland::Host::note, this, [this](const QString& folder, const QString& text) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const UserIsland::Def* d = UserIsland::find(folder);
            flyToWait(shownRect(UserIsland::kindId(folder).toUtf8().constData()), {PanelWait::What::Note, QStringLiteral("my:%1:%2").arg(folder).arg(now), text, d ? d->title : folder, {}, {}, now}, false);
        });
    }
    h->sync(on);
}

void TaskbarWindow::mineMenu(const QString& folder, const QJsonArray& items)
{
    const QString id = UserIsland::kindId(folder);
    int at = -1;
    for (const Cell& c : std::as_const(m_layout.cells))
        if (m_items[c.item].widgetId == id)
            at = alongGlobal(m_layout.islands[c.island].rect.center());
    if (at < 0 || QApplication::activePopupWidget() || m_dragging)
        return;
    hideTip();
    PanelMenu m(flyLook(), this);
    int n = 0;
    for (const QJsonValue& v : items)
    {
        const QJsonObject o = v.isString() ? QJsonObject{{"text", v}, {"id", v}} : v.toObject();
        const QString text = o["text"].toString().left(80);
        if (text == QLatin1String("-"))
        {
            m.addSeparator();
            continue;
        }
        if (text.isEmpty() || ++n > 30)
            continue;
        QAction* a = m.addAction(QString(text).replace(QLatin1Char('&'), QLatin1String("&&")));
        if (o.contains(QLatin1String("checked")))
        {
            a->setCheckable(true);
            a->setChecked(o["checked"].toBool());
        }
        connect(a, &QAction::triggered, this, [folder, o] {
            if (UserIsland::Host* h = UserIsland::Host::running())
                h->choose(folder, o);
        });
    }
    if (n > 0)
        execMenu(m, at);
}

void TaskbarWindow::mineClick(const QString& widgetId)
{
    const QString folder = UserIsland::folderOf(widgetId);
    UserIsland::Host* h = UserIsland::Host::running();
    if (!h || m_preview)
        return;
    IslandLink::touchedHere(folder);
    if (UserIsland::viewOf(folder).ask)
        openIslandSettings();
    else
        h->click(folder);
}

// Правая кнопка: просит сам островок — ему; с Shift — всегда меню панели
bool TaskbarWindow::mineRight(int item)
{
    if (item < 0 || item >= m_items.size() || m_preview || !UserIsland::isMine(m_items[item].widgetId) || (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier))
        return false;
    const QString folder = UserIsland::folderOf(m_items[item].widgetId);
    UserIsland::Host* h = UserIsland::Host::running();
    if (!h || !h->wants(folder, QStringLiteral("right")) || UserIsland::viewOf(folder).fault)
        return false;
    hideTip();
    IslandLink::touchedHere(folder);
    h->send(folder, QStringLiteral("right"));
    return true;
}

bool TaskbarWindow::mineWheel(const QString& widgetId, int dy)
{
    const QString folder = UserIsland::folderOf(widgetId);
    UserIsland::Host* h = UserIsland::Host::running();
    if (!h || m_preview || !h->wants(folder, QStringLiteral("wheel")))
        return false;
    if ((dy > 0) != (m_mineWheel > 0))
        m_mineWheel = 0;
    m_mineWheel += dy;
    for (; qAbs(m_mineWheel) >= 120; m_mineWheel -= m_mineWheel > 0 ? 120 : -120)
        h->send(folder, QStringLiteral("wheel"), {{"delta", m_mineWheel > 0 ? 1 : -1}});
    return true;
}

// Навели и увели: из syncHover, то есть при каждой смене того, что под курсором
void TaskbarWindow::mineHover()
{
    const QString now = m_hover.item >= 0 && m_hover.item < m_items.size() && m_hover.app < 0 && UserIsland::isMine(m_items[m_hover.item].widgetId) ? m_items[m_hover.item].widgetId : QString();
    if (now == m_mineHot || m_preview)
        return;
    const QString was = std::exchange(m_mineHot, now);
    UserIsland::Host* h = UserIsland::Host::running();
    if (!h)
        return;
    if (!was.isEmpty())
        h->send(UserIsland::folderOf(was), QStringLiteral("leave"));
    if (!now.isEmpty())
        h->send(UserIsland::folderOf(now), QStringLiteral("hover"));
}

void TaskbarWindow::setMineOver(const QString& widgetId)
{
    const UserIsland::Host* h = UserIsland::Host::running();
    const QString id = !widgetId.isEmpty() && h && h->wants(UserIsland::folderOf(widgetId), QStringLiteral("drop")) ? widgetId : QString();
    if (id == m_mineOver)
        return;
    const QString was = std::exchange(m_mineOver, id);
    for (const QString& w : {was, id})
        if (!w.isEmpty())
            updateItem(w);
}

void TaskbarWindow::mineDrop(const QString& widgetId, const QStringList& files)
{
    UserIsland::Host* h = UserIsland::Host::running();
    if (!h || files.isEmpty())
        return;
    QJsonArray a;
    for (const QString& f : files)
        a.append(QDir::toNativeSeparators(f));
    h->send(UserIsland::folderOf(widgetId), QStringLiteral("drop"), {{"files", a}});
}

QString TaskbarWindow::mineTip(const QString& widgetId) const { return UserIsland::viewOf(UserIsland::folderOf(widgetId)).tip; }

// Свои пункты в меню правого щелчка
void TaskbarWindow::addMineMenu(PanelMenu& m, const QString& widgetId)
{
    const QString folder = UserIsland::folderOf(widgetId);
    connect(m.addAction(TXT("Перезапустить островок")), &QAction::triggered, this, [folder] {
        if (UserIsland::Host* h = UserIsland::Host::running())
            h->restart(folder);
    });
    connect(m.addAction(TXT("Папка островка")), &QAction::triggered, this, [folder] { WinShell::open(QDir::toNativeSeparators(UserIsland::root() + QLatin1Char('/') + folder)); });
    connect(m.addAction(TXT("Настроить свои островки…")), &QAction::triggered, this, [] { openIslandSettings(); });
    m.addSeparator();
}
