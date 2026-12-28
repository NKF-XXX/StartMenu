#include "WidgetFlyout.h"

#include "widgets/WidgetBase.h"
#include "widgets/WidgetRegistry.h"

WidgetFlyout::WidgetFlyout(const TaskbarLook& look, const QString& widgetId)
    : Flyout(look, QStringLiteral("widget"))
{
    if (const auto* info = WidgetRegistry::find(widgetId))
        m_w = info->create(nullptr);
    if (!m_w)
        return;
    m_w->setTitled(true);
    m_w->setDocked(this);   // без своего окна и подложки: фон — остров окошка
    connect(m_w, &WidgetBase::preferredSizeChanged, this, &WidgetFlyout::fit);   // сменили набор показателей
    fit();
    m_w->show();
}

void WidgetFlyout::fit()
{
    setInnerSize(m_w->defaultSize() - QSize(2 * Pad, 2 * Pad));   // поля у виджета свои
    m_w->setGeometry(islandRect());
}

void WidgetFlyout::resizeEvent(QResizeEvent* e)
{
    Flyout::resizeEvent(e);
    if (m_w)
        m_w->setGeometry(islandRect());
}
