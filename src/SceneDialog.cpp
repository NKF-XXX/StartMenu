// Окно «Сцена»: схема экрана сверху, список окон снизу, одна главная кнопка. Вид — как у остальных наших окон
#include "Ask.h"
#include "Config.h"
#include "settings/Components.h"
#include "Scenes.h"
#include "CheckList.h"
#include "Lang.h"
#include "Shell.h"
#include "Theme.h"

#include <QScreen>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <vector>

namespace Scenes
{
namespace
{
    constexpr int RowH = 46;
    constexpr int MapH = 168;

    QColor withAlpha(QColor c, qreal a)
    {
        c.setAlphaF(float(a));
        return c;
    }

    QColor blend(const QColor& a, const QColor& b, qreal t)
    {
        return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                                float(a.blueF() + (b.blueF() - a.blueF()) * t));
    }

    // Экраны окон. Имени нет среди подключённых (снимок с выдуманными окнами) — берём размер, записанный у окна
    QList<Monitor> screensFor(const QList<Window>& open)
    {
        const QList<Monitor> real = monitors();
        QList<Monitor> out;
        for (const Window& w : open)
        {
            const auto same = [&w](const Monitor& m) { return m.name == w.entry.monitor; };
            if (std::any_of(out.cbegin(), out.cend(), same))
                continue;
            if (const auto it = std::find_if(real.cbegin(), real.cend(), same); it != real.cend())
                out.append(*it);
            else if (!w.entry.work.isEmpty())
            {
                Monitor m;
                m.name = w.entry.monitor;
                m.full = m.work = QRect(QPoint(out.isEmpty() ? 0 : out.last().full.right() + 1, 0), w.entry.work);
                out.append(m);
            }
        }
        std::sort(out.begin(), out.end(), [](const Monitor& a, const Monitor& b) { return a.full.left() < b.full.left(); });
        return out;
    }

    // Где стоит окно, словами
    QString placeText(const Entry& e)
    {
        if (e.state == State::Maximized)
            return TXT("на весь экран");
        if (e.state == State::Minimized)
            return TXT("свёрнуто");
        if (e.work.isEmpty() || e.rect.isEmpty())
            return {};
        const qreal cx = (e.rect.x() + e.rect.width() / 2.0) / e.work.width(), cy = (e.rect.y() + e.rect.height() / 2.0) / e.work.height();
        const bool wide = e.rect.width() > e.work.width() * 0.8, tall = e.rect.height() > e.work.height() * 0.7;
        if (wide && tall)
            return TXT("на весь экран");
        const int h = wide ? 1 : cx < 0.4 ? 0 : cx > 0.6 ? 2 : 1;
        const int v = tall ? 1 : cy < 0.42 ? 0 : cy > 0.58 ? 2 : 1;
        const QString names[3][3] = {{TXT("слева вверху"), TXT("сверху"), TXT("справа вверху")},
                                     {TXT("слева"), TXT("по центру"), TXT("справа")},
                                     {TXT("слева внизу"), TXT("снизу"), TXT("справа внизу")}};
        return names[v][h];
    }

    // Схема экранов: отмеченные окна на своих местах, верхние закрывают нижние
    class SceneMap : public QWidget
    {
    public:
        SceneMap(const QList<Window>& open, const QListWidget* list) : m_open(open), m_screens(screensFor(open)), m_list(list)
        {
            setFixedHeight(MapH);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QRect all;
            for (const Monitor& m : m_screens)
                all |= m.full;
            if (all.isEmpty())
                return;
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            const QColor text = Theme::TextColor.color();
            QColor bg = Theme::PanelBg.color();
            bg.setAlpha(255);
            const qreal k = std::min(qreal(width()) / all.width(), qreal(height()) / all.height());
            const QPointF o((width() - all.width() * k) / 2, (height() - all.height() * k) / 2);
            const auto map = [&](const QRect& r) { return QRectF(o.x() + (r.x() - all.x()) * k, o.y() + (r.y() - all.y()) * k, r.width() * k, r.height() * k); };
            for (const Monitor& m : m_screens)
            {
                const QRectF s = map(m.full).adjusted(1, 1, -1, -1);
                QPainterPath clip;
                clip.addRoundedRect(s, 8, 8);
                p.fillPath(clip, Theme::Light ? blend(bg, Qt::black, 0.10) : blend(bg, Qt::black, 0.45));
                p.save();
                p.setClipPath(clip);
                for (int i = int(m_open.size()) - 1; i >= 0; --i) // openWindows() — сверху вниз
                {
                    const Entry& e = m_open[i].entry;
                    if (e.monitor != m.name || e.state == State::Minimized || i >= m_list->count() || m_list->item(i)->checkState() != Qt::Checked)
                        continue;
                    const QRect real = e.state == State::Maximized ? m.work : e.rect.translated(m.work.topLeft());
                    const QRectF r = map(real).adjusted(2, 2, -2, -2);
                    p.setPen(QPen(blend(bg, text, 0.24), 1));
                    p.setBrush(blend(bg, text, 0.10));
                    p.drawRoundedRect(r, 5, 5);
                    const qreal side = std::min({28.0, r.width() - 8, r.height() - 8});
                    if (side >= 10)
                        m_list->item(i)->icon().paint(&p, QRectF(r.center().x() - side / 2, r.center().y() - side / 2, side, side).toRect());
                }
                p.restore();
            }
        }

    private:
        QList<Window> m_open;
        QList<Monitor> m_screens;
        const QListWidget* m_list;
    };
}

void buildDialog(Ask::Window& dlg, const QString& name, const QList<Window>& open, const QList<Entry>& preset)
{
    QVBoxLayout* v = dlg.body();
    v->setSpacing(12);
    v->setSizeConstraint(QLayout::SetFixedSize);
    auto* title = new QLineEdit(name);
    title->setObjectName(QStringLiteral("sceneName"));
    title->setPlaceholderText(TXT("Название"));
    title->setAccessibleName(TXT("Название"));
    title->selectAll();
    title->setMinimumHeight(34);
    title->setFixedWidth(488);
    title->setFocus();
    v->addWidget(title);

    auto* list = new QListWidget;
    list->setObjectName(QStringLiteral("sceneWindows"));
    list->setItemDelegate(new CheckRowDelegate(RowH, list));
    list->setMouseTracking(true);
    list->setStyleSheet(QStringLiteral("QListWidget { background: transparent; border: none; outline: none; }"));
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    const QList<Monitor> screens = screensFor(open);
    for (int i = 0; i < open.size(); ++i)
    {
        const Window& w = open[i];
        auto* it = new QListWidgetItem(w.app, list);
        it->setData(Qt::UserRole, i);
        QStringList second;
        if (w.admin)
            second << TXT("от администратора — Windows не даёт двигать");
        else
        {
            second << placeText(w.entry);
            for (int m = 0; screens.size() > 1 && m < screens.size(); ++m)
                if (screens[m].name == w.entry.monitor)
                    second << TXT("экран %1").arg(m + 1);
            if (w.entry.title != w.app)
                second << w.entry.title;
        }
        second.removeAll(QString());
        it->setData(CheckRowDelegate::SubRole, second.join(QStringLiteral(" · ")));
        it->setToolTip(w.entry.title);
        const QString source = w.entry.aumid.isEmpty() ? w.entry.exe : QStringLiteral("shell:AppsFolder\\") + w.entry.aumid;
        if (const QPixmap pm = WinShell::loadIcon(source, 48); !pm.isNull())
            it->setIcon(QIcon(pm));
        const bool on = !w.admin
                        && (preset.isEmpty()
                            || std::any_of(preset.cbegin(), preset.cend(), [&](const Entry& e) { return sameProgram(e, w.entry); }));
        it->setFlags(w.admin ? Qt::NoItemFlags : Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        it->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    }
    // Программы сцены, которых сейчас нет среди открытых: иначе «Обновить сцену» молча их теряла
    std::vector<bool> used(size_t(open.size()));
    for (int k = 0; k < preset.size(); ++k)
    {
        int at = 0;
        while (at < open.size() && (used[size_t(at)] || open[at].admin || !sameProgram(preset[k], open[at].entry)))
            ++at;
        if (at < open.size())
        {
            used[size_t(at)] = true;
            continue;
        }
        const Entry& e = preset[k];
        const Item shown = Config::itemFromPath(e.exe);
        auto* it = new QListWidgetItem(!e.title.isEmpty() ? e.title : !shown.name.isEmpty() ? shown.name : QFileInfo(e.exe).completeBaseName(), list);
        it->setData(Qt::UserRole, int(open.size()) + k);
        it->setData(CheckRowDelegate::SubRole, TXT("сейчас не запущена — останется как была"));
        if (const QPixmap pm = WinShell::loadIcon(e.aumid.isEmpty() ? e.exe : QStringLiteral("shell:AppsFolder\\") + e.aumid, 48); !pm.isNull())
            it->setIcon(QIcon(pm));
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Checked);
    }
    toggleByRow(list);
    auto* map = new SceneMap(open, list);
    v->addWidget(map);
    v->addWidget(list, 1);
    auto* hint = new QLabel(TXT("Щелчок по сцене откроет отмеченное разом и расставит окна по местам. Документы и параметры запуска не сохраняются."));
    hint->setWordWrap(true);
    hint->setFixedWidth(488);
    hint->setObjectName(QStringLiteral("sub"));
    v->addWidget(hint);

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* count = new QLabel;
    count->setObjectName(QStringLiteral("sub"));
    auto* cancel = actionButton(TXT("Отмена"));
    auto* ok = actionButton(TXT("Сохранить"), true);
    ok->setDefault(true);
    row->addWidget(count, 1);
    row->addWidget(ok);
    row->addWidget(cancel);
    v->addLayout(row);
    const auto refresh = [list, count, ok, title, map] {
        int n = 0;
        for (int i = 0; i < list->count(); ++i)
            n += list->item(i)->checkState() == Qt::Checked;
        count->setText(!list->count() ? TXT("Открытых окон нет") : !n ? TXT("Отметьте хотя бы одно окно") : title->text().trimmed().isEmpty() ? TXT("Введите название") : TXT("Выбрано: %1").arg(n));
        ok->setEnabled(n > 0 && !title->text().trimmed().isEmpty());
        map->update();
    };
    QObject::connect(list, &QListWidget::itemChanged, &dlg, refresh);
    QObject::connect(title, &QLineEdit::textChanged, &dlg, refresh);
    QObject::connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    refresh();
    // Низкий экран (ноутбук с масштабом 150 %): сначала меньше строк, потом без схемы экрана — список прокручивается
    const int room = dlg.screen()->availableGeometry().height() - 40 - 236; // 236 — всё, кроме списка и схемы
    const bool showMap = !screens.isEmpty() && room >= MapH + 12 + 2 * RowH;
    map->setVisible(showMap);
    const int rows = std::clamp(list->count(), 2, std::clamp((room - (showMap ? MapH + 12 : 0)) / RowH, 2, 6));
    list->setFixedHeight(rows * RowH);
}

bool askScene(QWidget* parent, QString& name, const QList<Entry>& preset, QList<Entry>& out)
{
    const QList<Window> open = openWindows();
    Ask::Window dlg(parent, TXT("Сцена из открытых окон"));
    buildDialog(dlg, name, open, preset);
    if (dlg.exec() != QDialog::Accepted)
        return false;
    name = dlg.findChild<QLineEdit*>(QStringLiteral("sceneName"))->text().trimmed();
    out = chosen(dlg, open, preset);
    trimTitles(out);
    return !out.isEmpty();
}

QList<Entry> chosen(const QDialog& dlg, const QList<Window>& open, const QList<Entry>& preset)
{
    QList<Entry> out;
    const auto* list = dlg.findChild<QListWidget*>(QStringLiteral("sceneWindows"));
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked)
        {
            const int n = list->item(i)->data(Qt::UserRole).toInt();
            out.append(n < open.size() ? open[n].entry : preset[n - int(open.size())]);
        }
    return out;
}
}
