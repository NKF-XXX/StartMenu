#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <vector>

#include "AudioControl.h"

class Flyout;

// Микшер громкости: общая громкость, «без звука», приложения с ползунками и (если устройств больше одного) выбор вывода.
// Фона не рисует — его даёт окно-хозяин (всплывающее «Звук» или панель рядом с меню).
// Обычно сам подгоняет свой размер под содержимое (но не выше предела) и сообщает об этом через sizeChanged.
// fitted — размер задаёт окно-хозяин (виджет рядом с меню), sizeChanged значит «изменилась высота по содержимому» (naturalHeight).
// Список приложений прокручивается; заголовки, общая громкость и выбор вывода остаются на месте.
class MixerView : public QWidget
{
    Q_OBJECT
public:
    bool wheelMatters(const QPoint& p) const;   // над общим ползунком или списком программ
    static constexpr int Width = 340;      // ширина по умолчанию
    static constexpr int MinWidth = 280;   // уже — ползунки становятся слишком короткими

    explicit MixerView(QWidget* parent, bool fitted = false);
    void setPaused(bool on);               // закрыт чужим окном: громкость не опрашиваем
    void setMaxHeight(int h);   // не выше h (лишние приложения скрываются); 0 — без ограничения
    int naturalHeight() const { return m_natural; }   // высота со всеми приложениями (до 40)
    int heightWithin(int limit) const;   // высота содержимого, но не больше limit
    static int minimumHeight(); // заголовок и общая громкость
    void setMovable(bool on);   // окно-хозяин можно тянуть за пустые места: нажатия мимо элементов уходят ему, курсор «перемещение»
    void setHeaderGlow(qreal g) { m_headGlow = g; update(0, 0, width(), 34); }   // мышь на заголовке виджета — название ярче
    QRect returnRect(int i) const; // «Монитор ↩» под именем программы, уведённой на своё устройство: щелчок возвращает её
    void setFlyout(const Flyout* f) { m_fly = f; reload(); } // внутри панели звука: ползунки, числа и колонки — как у её ползунков

signals:
    void sizeChanged();
    void closeRequested();      // нажали Esc

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    qreal m_headGlow = 0;
    void reload();
    QList<Audio::AppSession> collectApps();   // сессии → без скрытых, в нужном порядке; новые приложения запоминает в настройках
    void hideApp(const QString& key);
    void refreshTick();
    void applyState(const QList<Audio::Device>& devices, float volume, bool muted, bool force);
    void relayout();            // раскладка по текущей высоте: окно списка, прокрутка; m_apps — видимые приложения
    void storeApp(int i);       // правку строки m_apps[i] переносим и в полный список
    struct Cols { int iconX, nameX, nameW, sliderX, sliderW, pctX, pctW; };
    Cols cols() const;          // единая сетка колонок строки приложения
    QRect listRect() const;     // окно прокручиваемого списка
    int scrollMax() const;
    void setScroll(int v);
    QRect sbThumbRect() const;
    QRect sbZone() const;       // полоса справа, где ловим ползунок прокрутки
    bool inList(const QPoint& p) const;
    int contentHeight(int apps, int devices) const;
    int topPad() const;         // место под заголовок «Звук»; внутри быстрых настроек заголовка нет
    int appsTop() const;
    int devicesTop() const;
    QRect appRowRect(int i) const;
    QRect appIconRect(int i) const;
    QRect appSliderRect(int i) const;
    void setAppFromX(int i, int x);
    void moveApp(int i, const QString& device); // пусто — туда же, где вся Windows
    int returnAt(const QPoint& p) const;
    QRect muteRect() const;
    QRect sliderRect() const;
    QRect deviceRect(int i) const;
    void setFromX(int x);
    bool onControl(const QPoint& pos) const;   // под точкой кнопка, ползунок или строка выбора (а не пустое место)
    QPixmap iconFor(const QString& exe);
    // Плавный отклик: наведение/нажатие/выбор ≈120 мс (ease-out), бегунок растёт при наведении и перетаскивании, заливка доезжает до значения
    void kickAnim();
    void tickAnim();
    void syncAnimSizes();
    bool sliderHover(const QPoint& pos) const;

    QList<Audio::Device> m_devices;
    QList<Audio::AppSession> m_allApps;   // все приложения (до 40)
    QList<Audio::AppSession> m_apps;      // видимые (пусто, если не хватает места даже на одну строку)
    QHash<QString, QPixmap> m_icons;
    QTimer m_refresh;
    void pollCharge();                 // заряд Bluetooth-наушников у названия в «Выводе»; читается в фоне
    QElapsedTimer m_chargeAt;
    QString m_chargeFor;
    QElapsedTimer m_loadedAt;
    const Flyout* m_fly = nullptr;
    int m_maxHeight = 0;
    int m_natural = 0;
    int m_rowH = 36, m_devH = 32;   // высота строк: в большом виджете растёт (relayout)
    int m_heroH = 0;                // крупное число громкости над ползунком
    bool m_fitted = false;
    int m_dragApp = -1;
    int m_appHover = -1;       // строка приложения под курсором
    int m_scroll = 0;          // прокрутка списка, px
    int m_listH = 0;           // высота окна списка
    bool m_listHover = false;  // курсор над списком (показываем ползунок прокрутки)
    bool m_sbDrag = false;
    bool m_ownPress = false;   // нажали на элементе управления, а не на пустом месте (за него тянут панель)
    int m_sbGrab = 0;

    float m_volume = 0;
    bool m_muted = false;
    bool m_dragging = false;
    bool m_movable = false;
    int m_hover = -1;          // -2 — кнопка «без звука», 0… — устройство
    int m_pressDev = -1;       // нажатая строка устройства (-2 — кнопка «без звука»)
    bool m_sliderHot = false;  // курсор у общего ползунка
    int m_returnHot = -1;      // курсор на «Монитор ↩»
    int m_appSliderHot = -1;   // курсор у ползунка приложения
    QTimer m_anim;
    QElapsedTimer m_animClock;
    qreal m_volShown = 0, m_knobMain = 0, m_muteHot = 0, m_mutePress = 0;
    std::vector<qreal> m_appShown, m_appKnob, m_appHot, m_devHot, m_devPress, m_devSel;
    QStringList m_appKeys;
};
