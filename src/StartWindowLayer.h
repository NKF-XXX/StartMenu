#pragma once
#include <QGraphicsEffect>
#include <QPixmap>

// Смена слоя: прежний слой гаснет снимком, уходя от выбранной вкладки, новый проявляется с её стороны.
// Эффект на рабочей области: двигаются и виджеты внутри неё, а нажатия сразу идут новому слою.
class LayerShift : public QGraphicsEffect
{
public:
    static constexpr int Ms = 160, Shift = 12;

    LayerShift(const QPixmap& before, int dir) : m_before(before), m_dir(dir) {}
    void setProgress(double k)
    {
        m_k = k;
        update();
    }
    QRectF boundingRectFor(const QRectF& r) const override { return r.adjusted(-Shift, 0, Shift, 0); }

protected:
    void draw(QPainter* p) override;

private:
    QPixmap m_before;
    int m_dir;          // +1 — выбрали вкладку правее
    double m_k = 0;
};
