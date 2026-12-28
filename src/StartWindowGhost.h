#pragma once
#include <QPixmap>
#include <QWidget>

class QVariantAnimation;

// Уход меню: само окно прячется сразу, а здесь 100 мс гаснет и на 3 px опускается его снимок.
// Без фокуса и пропускает мышь — ввод уже у других.
class MenuGhost : public QWidget
{
public:
    static constexpr int Ms = 100, Sink = 3;

    MenuGhost();
    void leave(const QPixmap& shot, const QPoint& topLeft, qreal opacity);
    bool fading() const { return isVisible(); }
    int sunk() const { return (pos() - m_from).manhattanLength(); }   // насколько уже отъехал к панели
    void dismiss();

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QPixmap m_shot;
    QPoint m_from;
    qreal m_start = 1;
    QVariantAnimation* m_anim = nullptr;
};
