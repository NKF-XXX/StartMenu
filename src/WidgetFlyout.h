#pragma once
#include "Flyout.h"

class WidgetBase;

// Окошко над островком с настоящим виджетом меню: «Электричество», «Монитор». Рисует и обновляет себя сам виджет.
class WidgetFlyout : public Flyout
{
    Q_OBJECT
public:
    WidgetFlyout(const TaskbarLook& look, const QString& widgetId);
    WidgetBase* widget() const { return m_w; }

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void fit();
    WidgetBase* m_w = nullptr;
};
