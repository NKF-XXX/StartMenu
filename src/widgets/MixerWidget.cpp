#include "MixerWidget.h"
#include "../Lang.h"
#include "../AudioControl.h"
#include "../Glyphs.h"
#include "../MixerView.h"
#include "../Theme.h"

#include <QMenu>
#include <algorithm>

MixerWidget::MixerWidget(QWidget* owner)
    : WidgetBase(owner)
{
    m_view = new MixerView(this, true);
    resize(defaultSize());
    // Появилось или пропало приложение — меню пересчитает высоту панели
    connect(m_view, &MixerView::sizeChanged, this, &WidgetBase::preferredSizeChanged);
}

QString MixerWidget::widgetTitle()
{
    return TXT("Микшер громкости");
}

bool MixerWidget::wheelIsOwn(const QPoint& local) const
{
    return WidgetBase::wheelIsOwn(local) && m_view->wheelMatters(m_view->mapFrom(this, local));
}

QSize MixerWidget::defaultSize() const
{
    return QSize(DefaultWidth, m_view->naturalHeight()); // окошко панели шире: MixerView::Width
}

QSize MixerWidget::minSize() const
{
    return QSize(MixerView::MinWidth, MixerView::minimumHeight());
}

int MixerWidget::fittedHeight(int limit) const
{
    return m_view->heightWithin(limit);
}

void MixerWidget::resizeEvent(QResizeEvent* e)
{
    WidgetBase::resizeEvent(e);
    m_view->setGeometry(rect());
}

// В свободном режиме за пустые места микшера панель можно тянуть — курсор «перемещение»
void MixerWidget::freeDragChanged(bool on)
{
    m_view->setMovable(on);
}

QString MixerWidget::foldTitle() const
{
    return TXT("Звук");
}

// Свёрнутому микшеру список не нужен: только общая громкость и куда играет (MixerView спрятан и не опрашивает)
void MixerWidget::foldTick()
{
    m_volume = Audio::volume();
    m_muted = Audio::muted();
    m_device.clear();
    for (const Audio::Device& d : Audio::outputs())
        if (d.isDefault)
            m_device = d.name;
}

QString MixerWidget::foldSummary() const
{
    const QString level = m_muted ? TXT("Без звука") : QStringLiteral("%1%").arg(qRound(m_volume * 100));
    return m_device.isEmpty() ? level : level + QStringLiteral(" · ") + m_device;
}

void MixerWidget::headerGlowChanged()
{
    m_view->setHeaderGlow(headerGlow());
}

FoldInfo MixerWidget::foldInfo() const
{
    FoldInfo i;
    i.value = QStringLiteral("%1%").arg(m_muted ? 0 : qRound(m_volume * 100));
    i.level = m_muted ? 0 : m_volume;
    i.alert = m_muted;
    i.tip = foldSummary();
    return i;
}

QString MixerWidget::foldHint() const
{
    return TXT("Колесо — громкость, средняя кнопка — без звука");
}

bool MixerWidget::foldWheel(int steps)
{
    m_volume = std::clamp(m_volume + steps * 0.02f, 0.0f, 1.0f);
    const bool unmute = m_muted && steps > 0;
    m_muted = m_muted && !unmute;
    if (Audio::isTestData())
        return true;   // снимки и самопроверки: настоящую громкость не трогаем
    Audio::setVolume(m_volume);
    if (unmute)
        Audio::setMuted(false);
    return true;
}

bool MixerWidget::foldMiddle()
{
    m_muted = !m_muted;
    if (!Audio::isTestData())
        Audio::setMuted(m_muted);
    return true;
}

void MixerWidget::foldMenu(QMenu& menu)
{
    const QList<Audio::Device> devices = Audio::outputs();
    const QStringList names = Audio::shortNames(devices);
    for (int i = 0; devices.size() > 1 && i < devices.size(); ++i)
    {
        QAction* a = menu.addAction(names.value(i).replace(QLatin1Char('&'), QStringLiteral("&&")));
        a->setCheckable(true);
        a->setChecked(devices[i].isDefault);
        connect(a, &QAction::triggered, this, [this, id = devices[i].id] {
            if (!Audio::isTestData())
                Audio::setDefault(id);
            foldTick();
        });
    }
    if (!menu.isEmpty())
        menu.addSeparator();
    connect(menu.addAction(m_muted ? TXT("Включить звук") : TXT("Без звука")), &QAction::triggered, this, [this] { foldMiddle(); });
}

void MixerWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    Glyphs::draw(p, m_muted ? Glyphs::Kind::VolumeMute : Glyphs::Kind::Volume, r, c, Theme::PanelBg.color());
}

void MixerWidget::asleepChanged(bool asleep) { m_view->setPaused(asleep); }
