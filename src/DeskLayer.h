#pragma once
#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include <algorithm>
#include <functional>

#include "Settings.h"

class MediaPlayer;
class QScreen;
class WidgetBase;

// Виджеты на рабочем столе (design/DESKTOP-WIDGETS.md): копии виджетов меню, которые лежат под окнами и видны всегда.
// Живут в процессе меню «наготове». Список и места — Settings::desktopWidgets. В Проводник не встраиваемся:
// это свои окна в самом низу стопки, а на время Win+D они встают сразу над поднятым столом.
class DeskLayer : public QObject
{
    Q_OBJECT
public:
    enum class Mode
    {
        Live,
        Offscreen,   // самопроверка: окна не показываются и в стопку не ставятся
        StoreOnly    // меню без «наготове»: только запись, карточки покажет постоянный процесс, который трей из-за неё запустит
    };
    explicit DeskLayer(QObject* parent = nullptr, Mode mode = Mode::Live);
    ~DeskLayer() override;

    void reload();                                  // настройки перечитаны: добавить, убрать, расставить
    void toggle(const QString& id, QScreen* on);    // положить на стол (на экран on) или убрать
    // Вытащили мышью из меню: куда ляжет карточка, если отпустить сейчас (corner — её левый верх), и сама укладка
    QRect dropRect(const QString& id, const QPoint& corner, const QPoint& cursor);
    void put(const QString& id, const QRect& at);
    WidgetBase* widget(const QString& id) const;

    // Микрофон не кладём: пока его виджет виден, запись открыта и Windows всё время показывала бы «микрофон используется»
    static bool allowed(const QString& id);

    // ---- чистая логика, её проверяет --selftest-desk ----
    struct ScreenKey
    {
        QString key;
        bool primary = false;
    };
    // Для панели: она в другом процессе, поэтому только пишет настройки, а карточку ставит меню.
    static QString widgetForIsland(const QString& panelWidgetId);   // какой виджет — близнец островка; пусто — на стол нельзя
    static bool isStored(const QString& id);                        // читает файл: у панели настройки могут быть старее
    static void storeRow(const QString& id, const QPoint* corner);  // строкой; corner — где отпустили, nullptr — место выберет меню
    static void removeStored(const QString& id);

    // Тянут за край карточку или строку: чем она станет
    static bool looksRow(int wantHeight, int cardMinHeight) { return wantHeight < (48 + std::max(cardMinHeight, 72)) / 2; }
    static constexpr int PullDistance = 160;   // дальше этого от меню — уже стол
    static bool farFromMenu(const QRect& widget, const QList<QRect>& menu);   // menu — окно меню и колонки виджетов у него
    static int screenFor(const DeskItem& item, const QList<ScreenKey>& screens);   // -1 — его монитор отключён
    struct ScreenId
    {
        QString name, serial;
        QPoint pos;
    };
    static QStringList screenKeys(const QList<ScreenId>& screens);   // два одинаковых монитора различаются по расположению
    struct ZWindow
    {
        QRect rect;
        int card = -1;       // номер карточки; -1 — чужое непрозрачное окно
    };
    static QList<bool> coveredCards(const QList<ZWindow>& topDown, int cards);   // какие карточки не видны ни одной точкой
    static QRect placeOn(const QPoint& offset, const QSize& size, const QRect& screen, const QRect& avail);
    static QPoint freeSpot(const QRect& avail, const QSize& size, const QList<QRect>& busy);   // колонками от правого верхнего угла
    // Куда на мониторе ложится картинка обоев; position — DESKTOP_WALLPAPER_POSITION (span — общий прямоугольник мониторов)
    static QRectF wallpaperRect(int position, const QSizeF& image, const QRectF& monitor, const QRectF& span);

signals:
    void themeOutdated();   // по расписанию пора сменить тему, а меню закрыто

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Card
    {
        QPointer<WidgetBase> w;
        QPointer<MediaPlayer> media;   // у «Плеера» свой источник: плеер меню живёт в меню
        QPointer<QScreen> screen;
        bool top = false;
        bool asleep = false;           // не видна: таймеры виджета стоят
        int coveredTicks = 0;
        bool flash = false;            // только что положили: пару секунд виден поверх окон
    };

    WidgetBase* ensure(const QString& id);
    void drop(const QString& id);
    QSize sizeFor(const QString& id);   // какой карточка будет на столе
    void flash(const QString& id);
    void setRow(const QString& id, bool row);
    void place(const DeskItem& item, Card& c);
    void saveGeometry(const QString& id, bool size);
    static bool write(const std::function<void(QList<DeskItem>&)>& change, bool fromPanel);
    void edit(const std::function<void(QList<DeskItem>&)>& change);
    void menuFor(const QString& id, const QPoint& global);
    void applyBackdrop(Card& c);
    void requestWallpaper();
    void settle(Card& c);              // место окна в стопке окон Windows
    void settleAll();
    void checkRaised();                // подняли ли рабочий стол (Win+D)
    void onForeground();
    void updateSleep(bool canSleep);   // какие карточки закрыты окнами; будить можно всегда, усыплять — только по таймеру
    void watchScreen(QScreen* s);
    void tick();
    QRect usable(const QScreen* s) const;

    QHash<QString, Card> m_cards;
    QTimer m_tick, m_dropPaper, m_rescreen;
    QHash<QString, QImage> m_paper;    // обои по экранам в их пикселях; держим недолго
    bool m_paperBusy = false, m_paperAgain = false;
    QHash<QString, QSize> m_sizes;     // sizeFor создаёт виджет — на каждый шаг мыши дорого
    bool m_started = false;            // карточки уже стоят: новая — только что положенная, её показываем поверх окон
    bool m_offscreen = false, m_storeOnly = false, m_raised = false;
    void* m_beacon = nullptr;          // невидимое окно-маячок внизу стопки
    void* m_hook = nullptr;
    int m_ticks = 0;
};

int runDeskSelfTest(const QString& shotsDir);   // --selftest-desk
