#include "PlayerWidget.h"
#include "../Lang.h"
#include "../MediaPlayer.h"
#include "../Skin.h"
#include "../Theme.h"
#include "../Glyphs.h"

#include <QMenu>
#include <QPainter>
#include <algorithm>

namespace
{
constexpr int Pad = 12;         // поля
constexpr int PadBottom = 14;   // снизу место под уголок растягивания
constexpr int RowH = 40;        // высота компактной строки
}

PlayerWidget::PlayerWidget(QWidget* owner)
    : WidgetBase(owner)
{
    resize(defaultSize());
}

QString PlayerWidget::widgetTitle()
{
    return TXT("Плеер-виджет");
}

QSize PlayerWidget::defaultSize() const
{
    return QSize(300, 320);
}

QSize PlayerWidget::minSize() const
{
    return QSize(280, RowH + Pad + PadBottom + 4);
}

bool PlayerWidget::titleFits() const
{
    const int inner = height() - Pad - PadBottom;   // ради заголовка карточка плеера не превращается в строку
    return WidgetBase::titleFits() && (inner < Skin::kCardMinH || inner - TitleH >= Skin::kCardMinH);
}

void PlayerWidget::attach(MediaPlayer* media)
{
    if (!media)
        return;
    m_media = media;
    if (media->parentWidget() != this)
    {
        media->setParent(this);   // скрывает плеер — relayout покажет
        media->lower();           // уголок растягивания остаётся сверху
    }
    relayout();
    update();
}

void PlayerWidget::relayout()
{
    if (!m_media || m_media->parentWidget() != this)
        return;
    if (isFolded())
    {
        if (m_media->widgetLayout() == 0)
            m_media->setWidgetLayout(1);   // меню открылось уже со свёрнутым: плеер всё равно здесь, а не в строке поиска
        m_media->hide();   // спрятанный плеер не крутит свои таймеры
        return;
    }
    const QRect inner = body().adjusted(Pad, Pad, -Pad, -PadBottom);
    const bool card = inner.height() >= Skin::kCardMinH;
    m_media->setWidgetLayout(card ? 2 : 1);
    // Невысокая панель: «✕» плеера стоит у правого верхнего угла — отступаем под шеврон сворачивания
    const bool shortPanel = inner.height() < Skin::kCardMinH + 90;
    if (card)
        m_media->setGeometry(body().adjusted(0, 0, shortPanel ? -foldReserve() : 0, 0));   // поля карточки считает Skin::mediaCardRect
    else
    {
        const int h = std::min(RowH, inner.height());
        m_media->setGeometry(QRect(inner.x(), inner.center().y() - h / 2, inner.width() - foldReserve(), h));
    }
    m_media->setVisible(m_media->hasMedia());
}

void PlayerWidget::resizeEvent(QResizeEvent* e)
{
    WidgetBase::resizeEvent(e);
    relayout();
}

void PlayerWidget::paintContent(QPainter& p)
{
    if (m_media && m_media->parentWidget() == this && m_media->hasMedia())
        return;
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(14);
    p.setFont(f);
    p.setPen(Theme::SubText.color());
    p.drawText(body().adjusted(Pad, Pad, -Pad, -PadBottom), Qt::AlignCenter | Qt::TextWordWrap, TXT("Ничего не играет"));
}

QString PlayerWidget::foldTitle() const
{
    return TXT("Плеер");
}

QString PlayerWidget::foldSummary() const
{
    const QString now = m_media ? m_media->nowPlaying() : QString();
    return now.isEmpty() ? TXT("Ничего не играет") : now;
}

RowInfo PlayerWidget::rowInfo() const
{
    RowInfo r = WidgetBase::rowInfo();
    if (m_media && m_media->hasMedia())
    {
        r.cols = {{m_media->trackTitle(), m_media->trackArtist()}};
        r.button = m_media->isPlaying() ? 2 : 1;
        r.dim = false;
    }
    else
        r.cols = {{TXT("Ничего не играет"), {}}};
    return r;
}

FoldInfo PlayerWidget::foldInfo() const
{
    FoldInfo i;
    i.tip = foldSummary();
    if (m_media && m_media->hasMedia())
    {
        i.cover = m_media->cover();
        i.dim = !m_media->isPlaying();
        i.bar = m_media->progress();
    }
    return i;
}

QString PlayerWidget::foldHint() const
{
    if (!m_media || !m_media->hasMedia())
        return {};
    return m_media->isPlaying() ? TXT("Средняя кнопка — пауза") : TXT("Средняя кнопка — играть");
}

bool PlayerWidget::foldMiddle()
{
    if (!m_media || !m_media->hasMedia())
        return false;
    m_media->playPause();
    return true;
}

void PlayerWidget::foldMenu(QMenu& menu)
{
    if (m_media && m_media->hasMedia())
        connect(menu.addAction(m_media->isPlaying() ? TXT("Пауза") : TXT("Играть")), &QAction::triggered, this, [this] { foldMiddle(); });
}

void PlayerWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, Glyphs::Kind::Music, r, c, Theme::PanelBg.color());
}

void PlayerWidget::foldChanged(bool folded)
{
    if (!folded)
        relayout();
    else if (m_media && m_media->parentWidget() == this)
        m_media->hide();
}

void PlayerWidget::asleepChanged(bool asleep)
{
    if (m_media && m_media->parentWidget() == this)
        m_media->setAsleep(asleep);
}
