#pragma once
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QTimer>
#include <memory>

#include "WidgetBase.h"

class QLineEdit;
class QThread;
class HttpCancel;

// Виджет «Погода»: сейчас, «ощущается», ветер, влажность, прогноз на 5 дней и почасовая линия.
// Источник — Open-Meteo (без ключа): геокодинг и прогноз, только HTTPS на два хоста, без редиректов, таймаут 10 с.
// По умолчанию ВЫКЛЮЧЕН: пока владелец не нажал «Включить», в сеть виджет не ходит. Отправляется только название города.
// Город, координаты, флаг и кэш последнего ответа — %LOCALAPPDATA%/StartMenu/widgets/weather.json.
class WeatherWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit WeatherWidget(QWidget* owner);
    ~WeatherWidget() override;

    static QString widgetId() { return QStringLiteral("weather"); }
    static QString widgetTitle();
    // Для часов на панели: обновить файл погоды, если он старше получаса. Блокирующее (сеть), звать из фонового потока.
    // Город не настроен или погода выключена — в сеть не ходит
    // now — человек открыл часы: не ждать получаса, хватит минуты
    static bool refreshCache(bool now = false);
    // Поиск города по названию (ответ разбирает Cities::fromGeo). Блокирующее, из фонового потока; false — нет связи
    static bool findCity(HttpCancel& ctl, const QString& name, const QString& lang, QByteArray& json);
    static bool cacheStale(const QJsonObject& file, qint64 nowSecs);

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    QSize defaultSize() const override;
    QSize minSize() const override;

    struct Day
    {
        QString date;        // yyyy-MM-dd
        int code = -1;       // WMO weather_code
        double mx = 0;
        double mn = 0;
        int pop = -1;        // наибольшая за день вероятность осадков, %; -1 — нет данных
    };
    struct Hour              // один час подробной погоды; -1 — нет данных
    {
        int hour = 0;        // час суток
        double t = 0;
        double feels = 0;
        int code = -1;
        int pop = -1;        // вероятность осадков, %
        double mm = -1;      // осадки за час, мм
        double wind = -1;    // км/ч
        int dir = -1;        // откуда дует, градусы
        int hum = -1;        // %
        double uv = -1;
    };
    struct FullDay
    {
        Day d;
        int rise = -1;       // восход и закат, минуты от полуночи
        int set = -1;
        double uv = -1;      // наибольший за день
        double mm = -1;      // осадки за день, мм
        QList<Hour> hours;
    };
    struct Weather
    {
        double temp = 0;
        double feels = 0;
        double wind = 0;     // км/ч
        int hum = -1;        // %, -1 — нет данных
        int code = -1;
        bool day = true;     // светло ли там сейчас: ночью вместо солнца луна
        QList<Day> days;
        QList<double> hours; // температура на ближайшие часы подряд
        QList<int> hourPop;  // вероятность осадков по тем же часам, %; пусто — нет данных (старый кэш)
        QList<int> hourCode; // и коды погоды
        int hourStart = 0;   // час суток первого значения
        QList<FullDay> week; // до 7 дней со всеми часами; пусто — старый кэш
    };
    struct Cached
    {
        bool ok = false;     // погода включена и данные есть
        qint64 at = 0;       // когда получены (unix-секунды)
        Weather w;
    };
    static Cached cached();
    static void drawWeather(QPainter& p, const QRectF& r, int code, bool day);
    static QString describe(int code);
    // «Дождь с 17:00, 70 %», «Снег до 19:00»; пусто — осадков в ближайшие 12 часов не ждём. elapsed — сколько часов прошло с прогноза
    static QString rainLine(const Weather& w, int elapsed);
    static QStringList selfTest();
    enum class Err { None, NotFound, Net, Server, BadData };
    struct Req
    {
        QString city;
        bool geo = false;    // сначала найти город по названию
        bool submit = false; // ответ на «Включить»/«Применить», а не плановое обновление
        double lat = 0;
        double lon = 0;
    };
    struct Res
    {
        Err err = Err::None;
        bool submit = false;
        QString name;
        double lat = 0;
        double lon = 0;
        QByteArray body;
    };

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    void foldChanged(bool folded) override;
    void asleepChanged(bool asleep) override;
    FoldInfo foldInfo() const override;
    RowInfo rowInfo() const override;
    QRect foldHeader() const override { return QRect(0, 4, width(), 34); }

protected:
    void paintContent(QPainter& p) override;
    void paintBig(QPainter& p, const QRect& r) const;   // большой размер: график и дни строками
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void hoverChanged(bool over) override;      // «Сменить город / Отключить» видны только под курсором
    void contextMenuEvent(QContextMenuEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void tileLiveChanged(bool on) override;
    void resizeEvent(QResizeEvent* e) override;
    bool event(QEvent* e) override;
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    enum class Hit { None, Enable, Cancel, Change, Disable };
    struct CardRects
    {
        QRect text, err, input, btn, cancel;
    };

    bool cardMode() const { return !m_enabled || m_changing; }
    Hit hitAt(const QPoint& pt) const;
    CardRects cardLayout(const QRect& r) const;
    int cardTextHeight(int width) const;
    void updateMode();
    void applyStyle();
    void beginEdit();
    void endEdit(bool giveBackToMenu);
    void submit();
    void cancelChange();
    void startChange();
    void disableAll();
    void onTick();
    void startFetch(const Req& q);
    void onResult(const Res& r);
    void loadFile();
    void saveFile() const;
    void updateTooltip();
    void checkShape();
    QString hintText() const;
    QString rainNow() const;
    void paintDays(QPainter& p, const QRect& area, int count) const;

    bool m_enabled = false;
    bool m_changing = false;     // открыта карточка смены города
    bool m_submitting = false;   // ждём ответ на «Включить»/«Применить»
    QString m_city;              // как показываем (имя из геокодинга)
    double m_lat = 0;
    double m_lon = 0;
    bool m_hasData = false;
    Weather m_w;
    qint64 m_okAt = 0;           // когда последний раз получили данные (unix-секунды)
    Err m_err = Err::None;       // ошибка планового обновления
    Err m_cardErr = Err::None;   // ошибка на карточке
    bool m_fetching = false;
    qint64 m_lastAttempt = 0;
    QTimer m_tick;
    std::shared_ptr<HttpCancel> m_http;   // отмена текущего запроса (деструктор не ждёт поток)
    int m_lastShape = -1;

    QLineEdit* m_input = nullptr;
    bool m_editing = false;

    Hit m_hover = Hit::None;
    bool m_over = false;       // курсор над виджетом
    Hit m_pressHit = Hit::None;
    QRect m_btnRect;
    QRect m_cancelRect;
    QRect m_changeRect;
    QRect m_offRect;
};
