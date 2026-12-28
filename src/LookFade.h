#pragma once
#include <QPainter>
#include <QPixmap>
#include <QVariantAnimation>
#include <QWidget>

// Прежний вид окна лежит поверх и растворяется — новый проступает плавно
class LookFade : public QWidget
{
public:
    LookFade(QWidget* over, const QPixmap& before) : QWidget(over), m_before(before)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(over->rect());
        m_anim.setDuration(240); // то же время, что у панели
        m_anim.setStartValue(1.0);
        m_anim.setEndValue(0.0);
        m_anim.setEasingCurve(QEasingCurve::InOutSine);
        connect(&m_anim, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
        connect(&m_anim, &QVariantAnimation::finished, this, [this] {
            hide();
            deleteLater();
        });
        show();
        raise();
        m_anim.start();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setOpacity(m_anim.currentValue().toReal());
        p.drawPixmap(0, 0, m_before);
    }

private:
    QPixmap m_before;
    QVariantAnimation m_anim;
};
