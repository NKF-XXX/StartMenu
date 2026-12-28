#pragma once
#include "GlassPane.h"
#include "MenuPane.h"
#include <QMenu>
#include <QList>
#include <QPoint>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QVariantAnimation>
#include <functional>

#include "TaskbarWindow.h"
#include "Theme.h"

class QTimer;
class QWidgetAction;

// Контекстное меню панели: тот же API, что у QMenu (addAction/addMenu/addSeparator/exec), но
//  • окно меню и всех подменю — TOPMOST и поднимается над панелью, флайаутами и чужими TOPMOST-окнами;
//  • вид берётся из TaskbarLook (радиус, рамка, плотная заливка, шрифт, подложка пункта как у ячеек панели);
//  • плавное появление/исчезание и плавная подсветка пункта;
//  • подменю откидывается влево/вверх у краёв и никогда не заходит на панель (см. placeRoot / placeSub).
class PanelMenu : public QMenu
{
    Q_OBJECT
public:
    static constexpr int Shadow = 6;      // прозрачное поле вокруг меню под тень
    static constexpr int MinWidth = 196;  // минимальная ширина видимой части
    static constexpr int ShowMs = Theme::Scale::PopInMs;   // как у флайаутов и превью
    static constexpr int HideMs = Theme::Scale::PopOutMs;

    explicit PanelMenu(const TaskbarLook& look, QWidget* parent = nullptr);
    ~PanelMenu() override;

    PanelMenu* addMenu(const QString& title);
    PanelMenu* addMenu(const QIcon& icon, const QString& title);
    // Строка-ползунок прямо в меню: подпись, ползунок min…max, число справа. changed — при каждом изменении; меню при этом не закрывается.
    // format — подпись значения вместо числа (например, «Все» в крайнем положении); колонка — по самой длинной подписи
    QWidgetAction* addSlider(const QString& label, int min, int max, int value, const std::function<void(int)>& changed,
                             const std::function<QString(int)>& format = {});

    // Та же строка-ползунок в обычном QMenu (правый клик по плееру в меню)
    // Показать меню; с STARTMENU_SHOT_MENU=файл.png — только сохранить снимок (проверка без экрана)
    static QAction* execOrShot(QMenu& menu, const QPoint& globalPos);
    static QWidgetAction* addSliderTo(QMenu* menu, const TaskbarLook& look, const QString& label, int min, int max, int value,
                                      const std::function<void(int)>& changed, const std::function<QString(int)>& format = {});

    // Показать над панелью: at.x — где щёлкнули, at.y — верхний край панели; keepOut — окно панели (на него меню не заходит)
    QAction* execAbove(const QPoint& at, const QRect& keepOut);
    void setKeepOut(const QRect& r) { m_keepOut = r; }
    const TaskbarLook& look() const { return m_look; }
    static QStringList selfTest();
    static void refreshOpen();   // фон поменяли ползунком из самого меню: перерисовать открытые целиком, а не одну строку

    // Только для снимков: без анимаций, подсветка сразу на пункте (nullptr — без подсветки)
    void prepareSnapshot(QAction* active);

    // Чистая раскладка (глобальные логические px; size — размер окна меню вместе с полем тени shadow).
    // Корневое меню: над anchor (верхняя кромка панели), не выходит за area; не помещается вверху — под anchor, иначе прижимается к area.top.
    static QPoint placeSide(const QRect& area, int y, const QRect& bar, bool left, const QSize& size, int shadow = Shadow, int gap = 4); // панель столбиком
    static QPoint placeRoot(const QRect& area, const QPoint& anchor, const QSize& size, int shadow = Shadow, int gap = 4);
    struct Sub
    {
        QPoint pos;       // левый верх окна подменю
        bool left = false;  // откинулось влево
        bool up = false;    // сдвинуто вверх, чтобы поместиться
    };
    // Подменю: справа от parentVisible (видимая часть родителя) вровень с пунктом itemRect; нет места справа — слева; снизу — сдвиг вверх.
    static Sub placeSub(const QRect& area, const QRect& parentVisible, const QRect& itemRect, const QSize& size, int shadow = Shadow, int vpad = 4);

    // Поднять открытые меню над всем, что оказалось выше (панель после ABM_SETPOS/HWND_TOPMOST, флайаут, чужое TOPMOST-окно)
    static void raiseOpen();
    static QColor plateColor(const TaskbarLook& look, qreal strength = 1.0);

    void setVisible(bool visible) override;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void place();
    void syncHighlight();
    void startClose();
    bool animOn() const { return m_animated && !m_snapshot && Theme::motion(); }
    QRect visibleRect() const;                 // видимая часть окна (без поля тени), глобальные координаты по m_final
    QRect areaAt(const QPoint& p) const;       // доступная область экрана без окна панели

    TaskbarLook m_look;
    int edge() const { return m_look.menuStyle ? 0 : Shadow; }
    MenuPane m_pane;                           // фон меню «Пуск»
    GlassPane m_glass;                         // стиль «Стекло»: экран под меню
    QRect m_keepOut;
    QPoint m_final;                            // куда окно должно встать
    QPoint m_rootPos;                          // задан execAbove
    bool m_root = false;
    bool m_flipLeft = false;
    bool m_animated = true;
    bool m_snapshot = false;
    bool m_closing = false;
    QPoint m_toBar{0, 1}; // в какую сторону от меню панель: оттуда оно выезжает и туда уходит
    QVariantAnimation m_showAnim;
    QVariantAnimation m_hideAnim;
    QVariantAnimation m_hlAnim;
    QVariantAnimation m_pressAnim;   // нажатие пункта: подложка усиливается за 70 мс
    qreal m_pressK = 0;
    qreal m_hideAnimFrom = 1.0;
    QAction* m_hlAction = nullptr;
    QRectF m_hlRect, m_hlFrom, m_hlTo;
    qreal m_hlOp = 0, m_hlOpFrom = 0, m_hlOpTo = 0;
    QTimer* m_raiseTimer = nullptr;
};
