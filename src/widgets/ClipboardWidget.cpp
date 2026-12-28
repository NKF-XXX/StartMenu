#include "ClipboardWidget.h"
#include "WidgetOptions.h"
#include "../ClipboardView.h"
#include "../Config.h"
#include "../Demo.h"
#include "../Lang.h"
#include "../Settings.h"
#include "../Skin.h"
#include "../Theme.h"
#include "../Glyphs.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
constexpr int Pad = 12;        // поля виджета
constexpr int PadBottom = 14;  // снизу место под уголок растягивания
constexpr int HeaderH = 24;
constexpr int Gap = 8;         // между записями и под заголовком
constexpr int Inner = 10;      // отступ внутри записи
constexpr int TextRow = 46;
constexpr int ImageRow = 64;
constexpr int MaxItems = 50;
constexpr int ButtonH = 24;

// Подписи — шрифтом списка, как у остальных виджетов
QFont captionFont()
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(11);
    return f;
}

// Карточка «история выключена»: в малом размере без подзаголовка, кнопка всегда целиком
struct OffLayout
{
    QRect card, title, text, button;
};

QString offText()
{
    return TXT("Скопированное будет храниться на этом компьютере.");
}

OffLayout offLayout(const QSize& size)
{
    OffLayout o;
    o.card = QRect(Pad, Pad + HeaderH + Gap, std::max(0, size.width() - 2 * Pad), std::max(0, size.height() - Pad - HeaderH - Gap - PadBottom));
    const int inset = o.card.height() < 100 ? 6 : Gap;   // в малом размере дорог каждый пиксель
    const QRect in = o.card.adjusted(Inner + 2, inset, -Inner - 2, -inset);
    const Skin& sk = Skin::current();
    QFont head = sk.font(Skin::Font::ListRow);
    head.setWeight(QFont::DemiBold);
    const QFontMetrics mfm(captionFont());
    const int textH = mfm.boundingRect(QRect(0, 0, in.width(), 1000), Qt::TextWordWrap, offText()).height();
    const int th = QFontMetrics(head).height();
    // Заголовок, текст и кнопка — одним блоком посередине карточки
    const bool titled = th + Gap + textH + Gap + ButtonH <= in.height();
    int y = in.top() + std::max(0, (in.height() - (titled ? th + Gap : 0) - textH - 4 - ButtonH) / 2);
    if (titled)
    {
        o.title = QRect(in.left(), y, in.width(), th);
        y += th + Gap;
    }
    const int textRoom = std::max(0, std::min(textH, in.bottom() + 1 - y - ButtonH - 4));
    o.text = QRect(in.left(), y, in.width(), textRoom);
    const int bw = std::min(in.width(), mfm.horizontalAdvance(TXT("Включить")) + 28);
    o.button = QRect(in.left() + (in.width() - bw) / 2, y + textRoom + 4, bw, ButtonH);
    return o;
}
}

ClipboardWidget::ClipboardWidget(QWidget* owner)
    : WidgetBase(owner)
{
    setMouseTracking(true);
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(150);   // трей может писать файл несколько раз подряд
    connect(&m_debounce, &QTimer::timeout, this, [this] {
        watch();
        if (isVisible() || isTiled())
            reload();
    });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_debounce, qOverload<>(&QTimer::start));
    m_flashTimer.setSingleShot(true);
    m_flashTimer.setInterval(1200);
    connect(&m_flashTimer, &QTimer::timeout, this, [this] {
        m_flash = false;
        update();
    });
    resize(defaultSize());
}

QString ClipboardWidget::widgetTitle()
{
    return TXT("Буфер обмена");
}

bool ClipboardWidget::enabled() const
{
    return Settings::get().clipboardHistory;
}

void ClipboardWidget::watch()
{
    const QString dir = ClipboardStore::dir();
    QDir().mkpath(dir);
    // После замены файла наблюдатель теряет его — добавляем заново
    if (!m_watcher.directories().contains(dir))
        m_watcher.addPath(dir);
    const QString file = dir + QStringLiteral("/history.json");
    if (QFileInfo::exists(file) && !m_watcher.files().contains(file))
        m_watcher.addPath(file);
}

void ClipboardWidget::reload()
{
    m_items.clear();
    m_previews.clear();
    if (enabled())
    {
        m_items = ClipboardStore::load();
        if (m_items.size() > MaxItems)
            m_items = m_items.mid(0, MaxItems);
    }
    QSet<QString> images;
    for (const auto& e : m_items)
    {
        if (!e.image.isEmpty())
            images.insert(e.image);
        m_previews.append(e.text.left(300));   // для показа хватает начала
    }
    m_thumbs.removeIf([&images](const auto& it) { return !images.contains(it.key()); });
    m_hover = -1;
    m_clearHover = false;
    m_scroll = std::clamp(m_scroll, 0, maxScroll());
    update();
}

void ClipboardWidget::setTestItems(const QList<ClipboardStore::Entry>& items)
{
    m_items = items;
    m_previews.clear();
    for (const auto& e : m_items)
        m_previews.append(e.text.left(300));
    m_scroll = 0;
    update();
}

void ClipboardWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    watch();
    reload();   // настройка или история могли поменяться, пока виджета не было на экране
}

void ClipboardWidget::hideEvent(QHideEvent* e)
{
    m_debounce.stop();
    m_flashTimer.stop();
    m_flash = false;
    WidgetBase::hideEvent(e);
}

void ClipboardWidget::tileLiveChanged(bool on)
{
    if (!on)
        return;
    watch();
    reload();
}

QRect ClipboardWidget::foldHeader() const
{
    return QRect(0, Pad + HeaderH / 2 - 17, width(), 34);
}

// «Очистить» стоит в той же строке — она остаётся своей кнопкой
bool ClipboardWidget::headerAt(const QPoint& local) const
{
    return WidgetBase::headerAt(local) && (isFolded() || m_items.isEmpty() || !enabled() || !clearRect().contains(local));
}

void ClipboardWidget::resizeEvent(QResizeEvent* e)
{
    WidgetBase::resizeEvent(e);
    m_scroll = std::clamp(m_scroll, 0, maxScroll());
}

// ---- геометрия ----

int ClipboardWidget::rowHeight(int i) const
{
    return m_items[i].type == ClipboardStore::Type::Image ? ImageRow : TextRow;
}

// Сколько целых строк входит, начиная с first (первая — всегда); used — их высота вместе с зазорами
int ClipboardWidget::fitFrom(int first, int* used) const
{
    const int room = listRect().height();
    int n = 0, h = 0;
    for (int i = first; i < m_items.size(); ++i, ++n)
    {
        const int next = h + (n ? Gap : 0) + rowHeight(i);
        if (n && next > room)
            break;
        h = next;
    }
    if (used)
        *used = h;
    return n;
}

int ClipboardWidget::maxScroll() const
{
    int f = int(m_items.size()) - 1;
    while (f > 0 && f - 1 + fitFrom(f - 1) >= m_items.size())
        --f;
    return std::max(0, f);
}

QRect ClipboardWidget::listRect() const
{
    const int top = Pad + HeaderH + Gap;
    return QRect(Pad, top, std::max(0, width() - 2 * Pad), std::max(0, height() - top - PadBottom));
}

// Пустой прямоугольник — строки сейчас не видно. Остаток высоты раздаётся строкам (понемногу), чтобы внизу не было щели
QRect ClipboardWidget::rowRect(int i) const
{
    const QRect lr = listRect();
    int used = 0;
    const int n = fitFrom(m_scroll, &used);
    if (i < m_scroll || i >= m_scroll + n)
        return {};
    const int extra = maxScroll() > 0 ? std::clamp((lr.height() - used) / n, 0, 16) : 0;
    int y = lr.top();
    for (int k = m_scroll; k < i; ++k)
        y += rowHeight(k) + extra + Gap;
    return QRect(lr.left(), y, lr.width(), rowHeight(i) + extra);
}

QRect ClipboardWidget::clearRect() const
{
    const int w = QFontMetrics(captionFont()).horizontalAdvance(TXT("Очистить")) + 4;
    return QRect(width() - Pad - foldReserve() - w, Pad, w, HeaderH);
}

int ClipboardWidget::rowAt(const QPoint& pos) const
{
    if (!listRect().contains(pos))
        return -1;
    for (int i = 0; i < m_items.size(); ++i)
        if (rowRect(i).contains(pos))
            return i;
    return -1;
}

QPixmap ClipboardWidget::thumb(const ClipboardStore::Entry& e, const QSize& box)
{
    if (const auto it = m_thumbs.constFind(e.image); it != m_thumbs.constEnd())
        return *it;
    const qreal dpr = devicePixelRatioF();
    const QImage img = Demo::active() ? Demo::clipboardImage(e.image) : QImage(ClipboardStore::dir() + QLatin1Char('/') + e.image);
    QPixmap pm;
    if (!img.isNull())
    {
        pm = QPixmap::fromImage(img.scaled(box * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        pm.setDevicePixelRatio(dpr);
    }
    m_thumbs.insert(e.image, pm);
    return pm;
}

// ---- рисование ----

void ClipboardWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const Skin& sk = Skin::current();
    const QColor text = Theme::TextColor.color();
    const QColor sub = Theme::SubText.color();
    const QFont rowFont = sk.font(Skin::Font::ListRow);
    const QFont meta = captionFont();
    const QFontMetrics fm(rowFont);

    // Заголовок и «Очистить»
    const bool on = enabled();
    QFont head = rowFont;
    head.setWeight(QFont::DemiBold);
    p.setFont(head);
    p.setPen(m_flash ? Theme::Accent.color() : text);
    const QRect titleR(Pad, Pad, std::max(0, width() - 2 * Pad - foldReserve() - (on && !m_items.isEmpty() ? clearRect().width() + Gap : 0)), HeaderH);
    p.drawText(titleR, Qt::AlignLeft | Qt::AlignVCenter,
               QFontMetrics(head).elidedText(m_flash ? TXT("Скопировано") : widgetTitle(), Qt::ElideRight, titleR.width()));

    if (!on)
    {
        // Историю не включаем сами — только по кнопке
        const OffLayout o = offLayout(size());
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TileBg.color());
        p.drawRoundedRect(QRectF(o.card), Theme::TileRadius, Theme::TileRadius);
        if (!o.title.isNull())
        {
            p.setFont(head);
            p.setPen(text);
            p.drawText(o.title, Qt::AlignCenter,
                       QFontMetrics(head).elidedText(TXT("История буфера выключена"), Qt::ElideRight, o.title.width()));
        }
        p.setFont(meta);
        p.setPen(sub);
        p.drawText(o.text, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, offText());
        p.setPen(Qt::NoPen);
        p.setBrush(m_clearHover ? Theme::controlFill().lighter(112) : Theme::controlFill());
        p.drawRoundedRect(QRectF(o.button), 6, 6);
        p.setPen(Theme::onControl());
        p.drawText(o.button, Qt::AlignCenter, TXT("Включить"));
        return;
    }

    if (!m_items.isEmpty())
    {
        p.setFont(meta);
        p.setPen(m_clearHover ? text : sub);
        p.drawText(clearRect(), Qt::AlignRight | Qt::AlignVCenter, TXT("Очистить"));
    }
    else
    {
        p.setFont(meta);
        p.setPen(sub);
        p.drawText(listRect(), Qt::AlignCenter | Qt::TextWordWrap, TXT("Пока пусто.\nСкопируйте текст, картинку или файлы — они появятся здесь."));
        return;
    }

    p.setClipRect(listRect());
    const QFontMetrics mfm(meta);
    for (int i = 0; i < m_items.size(); ++i)
    {
        const QRect r = rowRect(i);
        if (r.isNull())
            continue;
        const ClipboardStore::Entry& e = m_items[i];
        p.setPen(Qt::NoPen);
        p.setBrush(i == m_hover ? Theme::TilePressed.color() : Theme::TileBg.color());
        p.drawRoundedRect(QRectF(r), Theme::TileRadius, Theme::TileRadius);

        QString age = ClipboardStore::describeAge(e.time);
        if (e.pinned)
            age += QStringLiteral(" · ") + TXT("закреплено");
        const QRect body = r.adjusted(Inner, 0, -Inner, 0);

        auto drawTwoLines = [&](const QRect& area, const QString& l1, const QString& l2) {
            const int h = fm.height() + 2 + mfm.height();
            const int y = area.center().y() - h / 2;
            p.setFont(rowFont);
            p.setPen(text);
            p.drawText(QRect(area.x(), y, area.width(), fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                       fm.elidedText(l1, Qt::ElideRight, area.width()));
            p.setFont(meta);
            p.setPen(sub);
            p.drawText(QRect(area.x(), y + fm.height() + 2, area.width(), mfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                       mfm.elidedText(l2, Qt::ElideRight, area.width()));
        };

        switch (e.type)
        {
        case ClipboardStore::Type::Text:
        {
            QString t = m_previews.value(i);
            t.replace(QLatin1Char('\t'), QLatin1Char(' '));
            const QString first = t.split(QLatin1Char('\n'), Qt::SkipEmptyParts).value(0).trimmed();
            drawTwoLines(body, first, age);
            break;
        }
        case ClipboardStore::Type::Image:
        {
            const QPixmap pm = thumb(e, QSize(72, r.height() - 16));
            int textX = body.x();
            if (!pm.isNull())
            {
                QRect tr(body.x(), 0, int(pm.width() / pm.devicePixelRatio()), int(pm.height() / pm.devicePixelRatio()));
                tr.moveTop(r.center().y() - tr.height() / 2);
                QPainterPath clip;
                clip.addRoundedRect(QRectF(tr), 4, 4);
                p.save();
                p.setClipPath(clip, Qt::IntersectClip);
                p.drawPixmap(tr, pm);
                p.restore();
                textX = tr.right() + 1 + Inner;
            }
            drawTwoLines(QRect(textX, r.top(), std::max(0, body.right() + 1 - textX), r.height()),
                         TXT("Картинка  %1×%2").arg(e.size.width()).arg(e.size.height()), age);
            break;
        }
        case ClipboardStore::Type::Files:
            drawTwoLines(body, ClipboardStore::filesTitle(e), age);
            break;
        }
    }
}

// ---- мышь ----

void ClipboardWidget::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    const bool on = enabled();
    const int h = on ? rowAt(pos) : -1;
    // без истории подсветка «Очистить» достаётся кнопке «Включить»
    const bool clearHot = on ? !m_items.isEmpty() && clearRect().contains(pos) : offLayout(size()).button.contains(pos);
    if (h != m_hover || clearHot != m_clearHover)
    {
        m_hover = h;
        m_clearHover = clearHot;
        if (h >= 0 || clearHot)
            setCursor(Qt::PointingHandCursor);
        else
            unsetCursor();
        update();
    }
    WidgetBase::mouseMoveEvent(e);   // перетаскивание панели
}

void ClipboardWidget::leaveEvent(QEvent* e)
{
    m_hover = -1;
    m_clearHover = false;
    unsetCursor();
    update();
    WidgetBase::leaveEvent(e);
}

void ClipboardWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton && !enabled() && offLayout(size()).button.contains(e->position().toPoint()))
    {
        m_pressed = -3;
        e->accept();
        return;
    }
    if (e->button() == Qt::LeftButton && enabled())
    {
        const QPoint pos = e->position().toPoint();
        if (!m_items.isEmpty() && clearRect().contains(pos))
        {
            m_pressed = -2;
            e->accept();
            return;
        }
        const int i = rowAt(pos);
        if (i >= 0)
        {
            m_pressed = i;
            e->accept();
            return;
        }
    }
    m_pressed = -1;
    e->ignore();
    WidgetBase::mousePressEvent(e);   // пустое место — тянуть панель
}

void ClipboardWidget::mouseReleaseEvent(QMouseEvent* e)
{
    const int pressed = m_pressed;
    m_pressed = -1;
    if (e->button() == Qt::LeftButton && pressed != -1)
    {
        const QPoint pos = e->position().toPoint();
        if (pressed == -3)
        {
            if (offLayout(size()).button.contains(pos))
            {
                enableHistory();
                watch();
                reload();
            }
        }
        else if (pressed == -2 && clearRect().contains(pos))
        {
            ClipboardStore::clearUnpinned();
            reload();
        }
        else if (pressed >= 0 && pressed < m_items.size() && rowAt(pos) == pressed)
        {
            const ClipboardStore::Entry entry = m_items[pressed];
            if (ClipboardStore::putToClipboard(entry))
            {
                m_flash = true;
                m_flashTimer.start();
                update();
                emit pasteRequested(entry);
            }
        }
        e->accept();
        return;
    }
    e->ignore();
    WidgetBase::mouseReleaseEvent(e);
}

void ClipboardWidget::contextMenuEvent(QContextMenuEvent* e)
{
    const int i = enabled() ? rowAt(e->pos()) : -1;
    if (i < 0 || i >= m_items.size())
    {
        WidgetBase::contextMenuEvent(e);   // мимо записи — меню виджета
        return;
    }
    const ClipboardStore::Entry entry = m_items[i];   // пока открыто меню, список могли перечитать
    emit busyChanged(true);   // меню «Пуск» не закрывается, пока открыто это
    const ClipboardView::Chosen chosen = ClipboardView::execEntryMenu(this, entry, e->globalPos());
    emit busyChanged(false);
    if (chosen == ClipboardView::Chosen::Changed)
        reload();
    else if (chosen == ClipboardView::Chosen::Paste && ClipboardStore::putToClipboard(entry))
        emit pasteRequested(entry);
    if (chosen == ClipboardView::Chosen::Paste || chosen == ClipboardView::Chosen::Copied)
    {
        m_flash = true;
        m_flashTimer.start();
        update();
    }
    e->accept();
}

void ClipboardWidget::enableHistory()
{
    WidgetOptions::change([](Settings& s) { s.clipboardHistory = true; });   // пишет трей, кнопку слева показывает меню — перечитают все
}

QStringList ClipboardWidget::selfTest()
{
    QStringList fails;
    const auto check = [&fails](bool ok, const char* what) {
        if (!ok)
            fails << QStringLiteral("clipboard: ") + QString::fromUtf8(what);
    };
    for (const QSize size : {QSize(220, 140), QSize(280, 340)})
    {
        const OffLayout o = offLayout(size);
        check(o.card.contains(o.button) && o.card.contains(o.text), "выключено: текст и кнопка внутри карточки");
        check(!o.text.intersects(o.button), "выключено: кнопка не накрывает текст");
        const QFontMetrics fm(captionFont());
        check(o.text.height() >= fm.boundingRect(QRect(0, 0, o.text.width(), 1000), Qt::TextWordWrap, offText()).height(),
              "выключено: текст помещается целиком");
    }
    QTemporaryDir tmp;
    const QByteArray envBefore = qgetenv("STARTMENU_SETTINGS_FILE");
    const Settings before = Settings::get();
    qputenv("STARTMENU_SETTINGS_FILE", tmp.filePath(QStringLiteral("settings.json")).toUtf8());
    Settings::get().clipboardHistory = false;
    Settings::get().save();
    enableHistory();
    check(readJsonFile(tmp.filePath(QStringLiteral("settings.json"))).value(QStringLiteral("clipboardHistory")).toBool(),
          "«Включить» записывает настройку");
    if (envBefore.isEmpty())
        qunsetenv("STARTMENU_SETTINGS_FILE");
    else
        qputenv("STARTMENU_SETTINGS_FILE", envBefore);
    Settings::get() = before;
    return fails;
}

void ClipboardWidget::wheelEvent(QWheelEvent* e)
{
    const int last = maxScroll();
    if (!enabled() || last == 0)
    {
        e->ignore();
        return;
    }
    m_wheel += e->angleDelta().y();
    m_scroll = std::clamp(m_scroll - m_wheel / 120, 0, last);
    m_wheel %= 120;
    update();
    e->accept();
}

QString ClipboardWidget::foldTitle() const
{
    return TXT("Буфер");
}

QString ClipboardWidget::foldSummary() const
{
    if (!enabled())
        return TXT("Выключен");
    return m_items.isEmpty() ? QString() : TXT("Записей: %1").arg(m_items.size());
}

FoldInfo ClipboardWidget::foldInfo() const
{
    FoldInfo i;
    if (enabled() && !m_items.isEmpty())
        i.value = QString::number(m_items.size());
    i.tip = foldSummary();
    return i;
}

void ClipboardWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, Glyphs::Kind::Clipboard, r, c, Theme::PanelBg.color());
}
