#pragma once
#include <QElapsedTimer>
#include <QFont>
#include <QImage>
#include <QPixmap>
#include <QString>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

// Плашка поверх окон вверху экрана: дело календаря что-то открыло или вот-вот откроет.
// Только вид: что писать и что делать по кнопкам, решает панель (TaskbarPlan.cpp).
// Фокус не берёт, в Alt+Tab и на панели задач её нет.
class PlanPlate : public QWidget
{
    Q_OBJECT
public:
    static constexpr int W = 480, H = 62;  // сама плашка
    static constexpr int Margin = 14;      // прозрачное поле под тень вокруг неё
    static constexpr int IconPx = 22;
    static constexpr int BtnH = 28;

    struct View
    {
        QString title, sub;
        QPixmap icon;                      // пустой — без значка
        QString secondary, primary;        // левая и правая (светлая) кнопки
    };
    struct Fonts { QFont title, sub, button; };

    explicit PlanPlate(const Fonts& fonts);

    void setView(const View& v);
    void setAttention(int mode) { m_mode = mode; breathe(); } // 0 — дышит, 1 — один раз, 2 — без движения
    void appear(const QPoint& at);         // at — левый верх самой плашки на экране
    void moveAt(const QPoint& at);
    void dismiss();                        // плавно уйти и удалиться
    QRect plateRect() const { return QRect(Margin, Margin, W, H); }
    QRect buttonRect(bool primary) const;
    QImage shot(qreal dpr);                // снимок без экрана, с полем под тень

signals:
    void clicked(bool primary);

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    static bool motion();                  // анимации разрешены
    void fade(qreal to, int ms);
    void place();
    void breathe();                        // пустить или остановить дыхание подложки
    int hit(const QPoint& p) const;        // 0 — мимо, 1 — левая, 2 — правая

    Fonts m_fonts;
    View m_view;
    QPoint m_at;
    QTimer m_breath;
    QVariantAnimation m_anim;
    qreal m_t = 1;                         // появление 0…1
    qint64 m_glowMs = 0;
    int m_mode = 0, m_hot = 0, m_down = 0;
    bool m_hover = false, m_leaving = false;
    QElapsedTimer m_swapped;               // когда сменились кнопки
};
