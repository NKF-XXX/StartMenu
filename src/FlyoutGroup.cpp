#include "FlyoutGroup.h"
#include "Lang.h"
#include "Settings.h"
#include "Theme.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

// Плитка группы: значок 28 и подпись в одну строку; у папки — первые четыре значка сеткой
class GroupTile : public FlyoutItem
{
public:
    GroupTile(Flyout* owner, const GroupStack::SCell& cell) : FlyoutItem(owner), m_cell(cell)
    {
        resize(GroupFlyout::TileW, GroupFlyout::TileH);
        setToolTip(name());
    }
    QString name() const { return Config::displayName(m_cell.item.name.isEmpty() ? m_cell.item.path.section(QLatin1Char('\\'), -1) : m_cell.item.name); }
    const GroupStack::SCell& cell() const { return m_cell; }
    QString key() const { return m_cell.folder ? QStringLiteral("dir:") + m_cell.item.name : m_cell.item.path + m_cell.item.icon; }
    void setIcon(const QPixmap& pm) { m_icon = pm; update(); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const qreal k = TaskbarAnim::pressK(owner()->look().pressScale, pressK());
        const QRectF r(rect());
        p.translate(r.center());
        p.scale(k, k);
        p.translate(-r.center());
        p.setPen(Qt::NoPen);
        p.setBrush(owner()->plateColor(hotK(), pressK()));
        p.drawRoundedRect(r, owner()->itemRadius(), owner()->itemRadius());
        const QRectF ir(r.center().x() - 14, 12, 28, 28);
        if (!m_icon.isNull())
            p.drawPixmap(ir, m_icon, QRectF(m_icon.rect()));
        else
        {
            QColor c = Theme::SubText.color();
            c.setAlpha(70);
            p.setBrush(c);
            p.drawRoundedRect(ir, 6, 6);
        }
        const QFont f = owner()->textFont(Theme::Scale::FontCaption);
        p.setFont(f);
        p.setPen(Theme::TextColor.color());
        p.drawText(QRectF(5, 46, r.width() - 10, 18), Qt::AlignCenter, QFontMetrics(f).elidedText(name(), Qt::ElideRight, width() - 10));
    }

private:
    GroupStack::SCell m_cell;
    QPixmap m_icon;
};

namespace
{
    // Вкладка группы или «назад» из папки: текст, выбранная — заливкой
    class HeadTab : public FlyoutItem
    {
    public:
        HeadTab(Flyout* owner, const QString& text, bool on, bool back) : FlyoutItem(owner), m_text(text), m_on(on), m_back(back)
        {
            const int w = QFontMetrics(owner->textFont(Theme::Scale::FontSmall, on)).horizontalAdvance(text) + 18 + (back ? 14 : 0);
            resize(std::min(w, 160), Theme::Scale::HitMin);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const QFont f = owner()->textFont(Theme::Scale::FontSmall, m_on);
            const qreal h = m_on ? 1.0 : hotK();
            if (h > 0.01)
            {
                p.setPen(Qt::NoPen);
                p.setOpacity(h);
                p.setBrush(owner()->plateColor(1, pressK()));
                p.drawRoundedRect(rect(), owner()->rowRadius(), owner()->rowRadius());
                p.setOpacity(1);
            }
            const QColor c = m_on || m_back ? Theme::TextColor.color() : Theme::metaText();
            QRect tr = rect().adjusted(9, 0, -9, 0);
            if (m_back)
            {
                drawFlyoutIcon(p, FIcon::ChevronLeft, QRectF(5, height() / 2.0 - 6, 12, 12), c);
                tr.setLeft(20);
            }
            p.setFont(f);
            p.setPen(c);
            p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(m_text, Qt::ElideRight, tr.width()));
        }

    private:
        QString m_text;
        bool m_on, m_back;
    };
}

int GroupFlyout::columnsFor(int count)
{
    if (count <= MinCols)
        return MinCols;
    if (count <= 8)
        return 4;
    return count <= 15 ? 5 : 6;
}

GroupFlyout::GroupFlyout(const TaskbarLook& look, const GroupStack::Stack& stack)
    : Flyout(look, QStringLiteral("group")), m_stack(stack), m_tab(stack.active)
{
    m_load.setInterval(0);
    connect(&m_load, &QTimer::timeout, this, &GroupFlyout::loadNext);
    rebuild();
}

void GroupFlyout::rebuild()
{
    // Из обработчика клика по самой плитке — удаляем позже
    for (QWidget* w : std::as_const(m_heads))
    {
        w->hide();
        w->deleteLater();
    }
    for (GroupTile* w : std::as_const(m_tiles))
    {
        w->hide();
        w->deleteLater();
    }
    m_heads.clear();
    m_tiles.clear();
    m_top = 0;

    const QList<GroupStack::SCell>& src = m_stack.tabs[m_tab].cells;
    QList<GroupStack::SCell> cells = src;
    if (m_folder >= 0 && m_folder < src.size())
    {
        cells.clear();
        for (const Item& it : src[m_folder].children)
            cells.append({it, false, {}});
        auto* back = new HeadTab(this, Config::displayName(src[m_folder].item.name), false, true);
        connect(back, &FlyoutItem::clicked, this, [this] {
            m_folder = -1;
            rebuild();
        });
        m_heads.append(back);
    }
    else if (m_stack.tabs.size() > 1)
        for (int i = 0; i < m_stack.tabs.size(); ++i)
        {
            const QString t = m_stack.tabs[i].title;
            auto* tab = new HeadTab(this, t.isEmpty() ? TXT("Без названия") : t, i == m_tab, false);
            connect(tab, &FlyoutItem::clicked, this, [this, i] {
                m_tab = i;
                rebuild();
            });
            m_heads.append(tab);
        }

    int widest = static_cast<int>(cells.size()); // ширина одна для всех вкладок: поповер не прыгает
    for (const GroupStack::STab& t : std::as_const(m_stack.tabs))
        widest = std::max(widest, static_cast<int>(t.cells.size()));
    m_cols = columnsFor(widest);
    m_rows = std::max(1, (static_cast<int>(cells.size()) + m_cols - 1) / m_cols);
    for (int i = 0; i < cells.size(); ++i)
    {
        auto* t = new GroupTile(this, cells[i]);
        connect(t, &FlyoutItem::clicked, this, [this, t, i] {
            if (t->cell().folder)
            {
                m_folder = i;
                rebuild();
                return;
            }
            const Item it = t->cell().item;
            closeAnimated();
            emit launched(it);
        });
        m_tiles.append(t);
    }
    const int innerW = m_cols * (TileW + TileGap) - TileGap;
    const int headsH = m_heads.isEmpty() ? 0 : TabsH;
    const int shown = std::min(m_rows, MaxRows);
    setInnerSize(QSize(innerW, HeadH + headsH + shown * (TileH + TileGap) - TileGap));
    int x = innerOrigin().x();
    const int right = innerOrigin().x() + innerW;
    for (QWidget* w : std::as_const(m_heads))
    {
        w->move(x, innerOrigin().y() + HeadH - 2);
        w->setVisible(x + w->width() <= right + 2);
        x += w->width() + 2;
    }
    layoutTiles();
    m_load.start();
    update();
}

void GroupFlyout::layoutTiles()
{
    const int y0 = innerOrigin().y() + HeadH + (m_heads.isEmpty() ? 0 : TabsH);
    for (int i = 0; i < m_tiles.size(); ++i)
    {
        const int row = i / m_cols - m_top;
        m_tiles[i]->move(innerOrigin().x() + (i % m_cols) * (TileW + TileGap), y0 + row * (TileH + TileGap));
        m_tiles[i]->setVisible(row >= 0 && row < MaxRows);
    }
}

void GroupFlyout::loadNext()
{
    const int px = qRound(28 * devicePixelRatioF());
    for (GroupTile* t : std::as_const(m_tiles))
    {
        const QString key = t->key();
        const auto f = m_icons.constFind(key);
        if (f != m_icons.cend())
        {
            if (!t->property("done").toBool())
            {
                t->setProperty("done", true);
                t->setIcon(*f);
            }
            continue;
        }
        QPixmap pm;
        if (t->cell().folder)
        {
            GroupStack::Stack s;
            GroupStack::STab tab;
            for (const Item& it : t->cell().children)
                tab.cells.append({it, false, {}});
            s.tabs.append(tab);
            pm = GroupStack::stackIcon(s, px);
        }
        else
            pm = GroupStack::itemIcon(t->cell().item, px);
        m_icons.insert(key, pm);
        t->setProperty("done", true);
        t->setIcon(pm);
        return;
    }
    m_load.stop();
}

void GroupFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);
    const QRect r(innerOrigin(), QSize(m_cols * (TileW + TileGap) - TileGap, HeadH - 8));
    const QFont mono = numFont(Theme::Scale::FontCaption, false), f = textFont(Theme::Scale::FontBody, true);
    const QString num = QStringLiteral("%1").arg(m_stack.number, 2, 10, QLatin1Char('0')), cnt = QString::number(m_stack.total());
    const QFontMetrics mm(mono);
    p.setFont(mono);
    p.setPen(Theme::metaText());
    p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, num);
    p.drawText(r, Qt::AlignRight | Qt::AlignVCenter, cnt);
    const QRect tr = r.adjusted(mm.horizontalAdvance(num) + 8, 0, -mm.horizontalAdvance(cnt) - 8, 0);
    p.setFont(f);
    p.setPen(Theme::TextColor.color());
    const QString title = m_stack.title().isEmpty() ? TXT("Без названия") : m_stack.title();
    p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(title, Qt::ElideRight, tr.width()));
    if (m_tiles.isEmpty())
    {
        p.setFont(textFont(Theme::Scale::FontSmall));
        p.setPen(Theme::metaText());
        p.drawText(QRect(r.left(), innerOrigin().y() + HeadH + (m_heads.isEmpty() ? 0 : TabsH), r.width(), TileH), Qt::AlignCenter, TXT("В группе нет плиток"));
    }
    if (m_rows > MaxRows) // тонкая отметка прокрутки справа
    {
        const qreal y0 = innerOrigin().y() + HeadH + (m_heads.isEmpty() ? 0 : TabsH), h = MaxRows * (TileH + TileGap) - TileGap;
        QColor c = Theme::SubText.color();
        c.setAlpha(110);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(r.right() + 6, y0 + h * m_top / m_rows, 3, h * MaxRows / m_rows), 1.5, 1.5);
    }
}

void GroupFlyout::wheelEvent(QWheelEvent* e)
{
    const int max = std::max(0, m_rows - MaxRows);
    const int top = std::clamp(m_top - (e->angleDelta().y() > 0 ? 1 : -1), 0, max);
    if (e->angleDelta().y() != 0 && top != m_top)
    {
        m_top = top;
        layoutTiles();
        update();
    }
    e->accept();
}

// Плитка спрятанной программы: значок 24 пиксель в пиксель, черта под ним, как на панели, и имя
class AppTile : public FlyoutItem
{
public:
    AppTile(Flyout* owner, const AppFace& app) : FlyoutItem(owner), m_app(app)
    {
        resize(GroupFlyout::TileW, GroupFlyout::TileH);
        setToolTip(app.name);
        QString say = app.name;
        if (app.attention)
            say += QStringLiteral(", ") + TXT("требует внимания");
        else if (app.active)
            say += QStringLiteral(", ") + TXT("активна");
        setAccessibleName(say);
    }
    const QString& key() const { return m_app.key; }
    std::function<void(Qt::MouseButton)> other; // правая и средняя кнопки

protected:
    void mousePressEvent(QMouseEvent* e) override
    {
        FlyoutItem::mousePressEvent(e);
        m_other = e->button() != Qt::LeftButton ? e->button() : Qt::NoButton;
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        const Qt::MouseButton b = std::exchange(m_other, Qt::NoButton);
        if (b != Qt::NoButton && b == e->button() && rect().contains(e->position().toPoint()) && other)
            other(b);
        else
            FlyoutItem::mouseReleaseEvent(e);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const qreal k = TaskbarAnim::pressK(owner()->look().pressScale, pressK());
        const QRectF r(rect());
        p.translate(r.center());
        p.scale(k, k);
        p.translate(-r.center());
        p.setPen(Qt::NoPen);
        p.setBrush(owner()->plateColor(hotK(), pressK()));
        p.drawRoundedRect(r, owner()->itemRadius(), owner()->itemRadius());
        const qreal cx = r.center().x();
        if (!m_app.face.isNull())
        {
            const QSizeF sz = m_app.face.deviceIndependentSize();
            p.drawPixmap(QPointF(std::round(cx - sz.width() / 2), std::round(24 - sz.height() / 2)), m_app.face);
        }
        if (m_app.running)
        {
            const qreal w = m_app.active ? 16 : 6;
            p.setBrush(m_app.active ? Theme::controlFill() : Theme::SubText.color());
            p.drawRoundedRect(QRectF(cx - w / 2, 40, w, 3), 1.5, 1.5);
        }
        if (m_app.attention) // спокойная точка сигнала у значка, без мигания
        {
            p.setBrush(Theme::Signal.color());
            p.drawEllipse(QPointF(cx + 14, 12), 3, 3);
        }
        const QFont f = owner()->textFont(Theme::Scale::FontCaption);
        p.setFont(f);
        p.setPen(Theme::TextColor.color());
        p.drawText(QRectF(5, 48, r.width() - 10, 18), Qt::AlignCenter, QFontMetrics(f).elidedText(m_app.name, Qt::ElideRight, width() - 10));
    }

private:
    AppFace m_app;
    Qt::MouseButton m_other = Qt::NoButton;
};

AppsFlyout::AppsFlyout(const TaskbarLook& look, const QList<AppFace>& apps) : Flyout(look, QStringLiteral("apps"))
{
    setAccessibleName(TXT("Ещё программы"));
    for (const AppFace& a : apps)
    {
        auto* t = new AppTile(this, a);
        connect(t, &FlyoutItem::clicked, this, [this, key = a.key] { emit picked(key, Qt::LeftButton); });
        // После правого щелчка Qt ещё обращается к плитке: меню открываем, когда он закончит, иначе плитка могла уже исчезнуть
        t->other = [this, key = a.key](Qt::MouseButton b) { QMetaObject::invokeMethod(this, [this, key, b] { emit picked(key, b); }, Qt::QueuedConnection); };
        m_tiles.append(t);
    }
    m_cols = GroupFlyout::columnsFor(static_cast<int>(apps.size()));
    m_rows = std::max(1, (static_cast<int>(apps.size()) + m_cols - 1) / m_cols);
    setInnerSize(QSize(m_cols * (GroupFlyout::TileW + GroupFlyout::TileGap) - GroupFlyout::TileGap,
                       GroupFlyout::HeadH + std::min(m_rows, GroupFlyout::MaxRows) * (GroupFlyout::TileH + GroupFlyout::TileGap) - GroupFlyout::TileGap));
    layoutTiles();
}

void AppsFlyout::layoutTiles()
{
    for (int i = 0; i < m_tiles.size(); ++i)
    {
        const int row = i / m_cols - m_top;
        m_tiles[i]->move(innerOrigin().x() + (i % m_cols) * (GroupFlyout::TileW + GroupFlyout::TileGap),
                         innerOrigin().y() + GroupFlyout::HeadH + row * (GroupFlyout::TileH + GroupFlyout::TileGap));
        m_tiles[i]->setVisible(row >= 0 && row < GroupFlyout::MaxRows);
    }
}

void AppsFlyout::paintEvent(QPaintEvent* e)
{
    Flyout::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);
    const QRect r(innerOrigin(), QSize(m_cols * (GroupFlyout::TileW + GroupFlyout::TileGap) - GroupFlyout::TileGap, GroupFlyout::HeadH - 8));
    const QFont mono = numFont(Theme::Scale::FontCaption, false), f = textFont(Theme::Scale::FontBody, true);
    const QString cnt = QString::number(m_tiles.size());
    p.setFont(mono);
    p.setPen(Theme::metaText());
    p.drawText(r, Qt::AlignRight | Qt::AlignVCenter, cnt);
    const QRect tr = r.adjusted(0, 0, -QFontMetrics(mono).horizontalAdvance(cnt) - 8, 0);
    p.setFont(f);
    p.setPen(Theme::TextColor.color());
    p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(TXT("Ещё программы"), Qt::ElideRight, tr.width()));
}

void AppsFlyout::wheelEvent(QWheelEvent* e)
{
    const int max = std::max(0, m_rows - GroupFlyout::MaxRows);
    const int top = std::clamp(m_top - (e->angleDelta().y() > 0 ? 1 : -1), 0, max);
    if (e->angleDelta().y() != 0 && top != m_top)
    {
        m_top = top;
        layoutTiles();
    }
    e->accept();
}

// ---------- спрятанные значки трея ----------

class TrayTile : public FlyoutItem
{
public:
    explicit TrayTile(TrayFlyout* owner) : FlyoutItem(owner) { resize(TrayFlyout::Cell, TrayFlyout::Cell); }
    void setFace(const TrayFlyout::Face& f)
    {
        m_face = f;
        const QString name = f.app.name();
        if (toolTip() != name)
        {
            setToolTip(name);
            setAccessibleName(name);
        }
        update();
    }
    const TrayFlyout::Face& face() const { return m_face; }
    std::function<void()> right;

protected:
    void mousePressEvent(QMouseEvent* e) override
    {
        FlyoutItem::mousePressEvent(e);
        m_right = e->button() == Qt::RightButton;
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (std::exchange(m_right, false) && e->button() == Qt::RightButton && rect().contains(e->position().toPoint()) && right)
            right();
        else
            FlyoutItem::mouseReleaseEvent(e);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF r(rect());
        const qreal k = TaskbarAnim::pressK(owner()->look().pressScale, pressK());
        p.translate(r.center());
        p.scale(k, k);
        p.translate(-r.center());
        if (hotK() > 0.01 || pressK() > 0.01)
        {
            QColor c = owner()->plateColor(1, pressK());
            c.setAlphaF(c.alphaF() * std::max(hotK(), pressK())); // в покое значки стоят без подложек
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(r, owner()->itemRadius(), owner()->itemRadius());
        }
        const QRectF ir(r.center().x() - 8, r.center().y() - 8, 16, 16);
        if (!m_face.icon.isNull())
        {
            p.drawPixmap(ir, m_face.icon, QRectF(m_face.icon.rect()));
            return;
        }
        p.setPen(Theme::TextColor.color());
        p.setFont(owner()->textFont(Theme::Scale::FontBody, true));
        p.drawText(r, Qt::AlignCenter, m_face.app.name().left(1).toUpper());
    }

private:
    TrayFlyout::Face m_face;
    bool m_right = false;
};

TrayFlyout::TrayFlyout(const TaskbarLook& look, const QList<Face>& faces) : Flyout(look, QStringLiteral("tray"))
{
    setAccessibleName(TXT("Скрытые значки"));
    setFaces(faces);
}

int TrayFlyout::columnsFor(int n)
{
    return n <= 3 ? std::max(1, n) : n <= 8 ? 4 : n <= 25 ? 5 : 8;
}

void TrayFlyout::setFaces(const QList<Face>& faces)
{
    while (m_tiles.size() > faces.size()) // плитки держим: значок мигает от загрузки, а наведение и двойной щелчок не сбиваются
    {
        m_tiles.last()->hide();
        m_tiles.takeLast()->deleteLater();
    }
    while (m_tiles.size() < faces.size())
    {
        auto* t = new TrayTile(this);
        // Не сразу, а после обработки мыши: пока открыто меню, программа может закрыться и плитка исчезнет, а Qt к ней ещё обратится
        const auto pick = [this, t](Qt::MouseButton b) {
            const QRect at(t->mapToGlobal(QPoint(0, 0)), t->size());
            QMetaObject::invokeMethod(this, [this, app = TrayApp(t->face().app), b, at] { emit picked(app, b, at); }, Qt::QueuedConnection);
        };
        connect(t, &FlyoutItem::clicked, this, [pick] { pick(Qt::LeftButton); });
        t->right = [pick] { pick(Qt::RightButton); };
        m_tiles.append(t);
    }
    const int n = static_cast<int>(faces.size()), cols = columnsFor(n), rows = std::max(1, (n + cols - 1) / cols);
    setInnerSize(QSize(cols * (Cell + CellGap) - CellGap, rows * (Cell + CellGap) - CellGap));
    for (int i = 0; i < n; ++i)
    {
        m_tiles[i]->setFace(faces[i]);
        m_tiles[i]->move(innerOrigin() + QPoint((i % cols) * (Cell + CellGap), (i / cols) * (Cell + CellGap)));
        m_tiles[i]->show();
    }
}
