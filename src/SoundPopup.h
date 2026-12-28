#pragma once
#include <QPoint>
#include <QWidget>

class MixerView;

// Маленькое окошко «Звук» у кнопки на боковой панели: тот же микшер, что и в панели рядом с меню (MixerView).
class SoundPopup : public QWidget
{
    Q_OBJECT
public:
    explicit SoundPopup(QWidget* parent);
    void popupAt(const QPoint& globalTopLeft); // показать справа от кнопки, не вылезая за экран

signals:
    void closed();

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void place();

    MixerView* m_view = nullptr;
    QPoint m_pos;
};
