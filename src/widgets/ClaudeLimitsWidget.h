#pragma once
#include <QDateTime>
#include <QList>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include <atomic>
#include <memory>

#include "WidgetBase.h"

class QThread;
class HttpCancel;

// Виджет «Лимиты Claude»: расход лимитов подписки (сессия 5 ч, неделя, по моделям) и время до сброса.
// Данные берёт у api.anthropic.com/api/oauth/usage с токеном входа Claude Code (недокументированный эндпоинт —
// формат разбираем защитно). По умолчанию ВЫКЛЮЧЕН: пока владелец не выдал согласие (Settings::limitsConsent, раздел
// «Виджеты» → «Лимиты ИИ») и не нажал «Включить», в сеть виджет не ходит и файл входа не читает (allowLimitsAccess). Токен живёт в памяти только на время запроса. Флаг и кэш ответа (без токена) —
// %LOCALAPPDATA%/StartMenu/widgets/claudelimits.json.
// Вход: токен сами не обновляем и OAuth не делаем — кнопка запускает официальную `claude auth login` в окне терминала,
// а перед кнопкой один раз тихо запускается `claude auth status` (клиент сам обновит токен, если сможет).
class ClaudeLimitsWidget : public WidgetBase
{
    Q_OBJECT
public:
    // kind: 0 — Claude, 1 — ChatGPT (Codex), 2 — Gemini. Логика общая, отличаются вход, файл токена и запрос.
    explicit ClaudeLimitsWidget(QWidget* owner, int kind = 0);
    ~ClaudeLimitsWidget() override;

    static QString widgetId() { return QStringLiteral("claudelimits"); }
    static QString widgetTitle();
    static QString codexId() { return QStringLiteral("codexlimits"); }
    static QString codexTitle();
    static QString geminiId() { return QStringLiteral("geminilimits"); }
    static QString geminiTitle();
    // Служебная проверка (--limits-check): один запрос и итог одной строкой — код ошибки, HTTP, ключи ответа. Без токена.
    static QString diagnose(int kind);

    QString id() const override;
    QString title() const override;
    QSize defaultSize() const override;
    QSize minSize() const override;

    struct Limit
    {
        QString key;           // five_hour, seven_day… (Claude), win:<секунды> (Codex), model:<id> (Gemini)
        double pct = 0;        // 0..100
        qint64 resetsAt = 0;   // unix-секунды, 0 — неизвестно
    };
    enum class Err { None, NoToken, Expired, Unauthorized, RateLimited, Server, Net, BadData, NoLicense, NoConsent };
    struct FetchResult
    {
        Err err = Err::None;
        int retryAfter = 0;    // секунды из Retry-After (429), 0 — не было
        int status = 0;        // код HTTP последнего запроса (для журнала)
        QString step;          // какой запрос не прошёл (для журнала)
        bool legacyUa = false; // ответ получен только после повтора со старым User-Agent (для журнала)
        QByteArray body;
    };

    // Только для снимков (--render-widgets): задать состояние без файла и сети
    void setTestState(bool enabled, const QList<Limit>& limits, Err err, qint64 okAt);
    void setTestConsent(bool consent);   // только для снимков: согласие без Settings (заглушка «Включите чтение данных входа»)
    // Убрать сохранённые данные лимитов (кэш) у всех трёх виджетов; флаги «включён» остаются. Файлов входа не касается.
    static void clearCache();
    static int accessCount();            // для самопроверки: сколько раз читали файл входа или шли в сеть (без согласия — всегда 0)

    // Самый израсходованный лимит (при равенстве — первый); список непуст
    static int worstLimit(const QList<Limit>& limits);
    // Какие лимиты показать в rows строках: порядок обычный, самый израсходованный — обязательно среди них
    static QList<int> shownLimits(const QList<Limit>& limits, int rows);
    static QStringList selfTest();

    // Для свёрнутой строки: «Claude Неделя 100%» по самому израсходованному; пусто — нет данных или выключен
    QString foldValue(double* pct = nullptr) const;
    QList<RowInfo::Col> rowCols(bool named) const;   // первые два лимита; named — с названием сервиса
    // Опрос идёт и без показа виджета (скрытый экземпляр в процессе панели задач держит кэш свежим для всех)
    void setBackgroundPolling(bool on);
    // Панель задач: «Лимиты ИИ» стоят на панели — виджет включается сам (флаг в файле), но только при согласии (limitsConsent)
    void ensureEnabled();
    void syncFromFile();   // подхватить кэш, который записал другой процесс, если он новее

    // Раздел внутри составного виджета «Лимиты ИИ» (AiLimitsWidget): сам на экране не появляется, рисует в чужую область
    // и получает мышь от хозяина. Хозяин зовёт setActive(true), пока он на экране (опрос, подхват кэша, как при показе).
    void setActive(bool on);
    int sectionHeight() const;      // нужная высота раздела без внешних полей (заголовок и тело)
    int sectionMinHeight() const;
    int sectionWidth() const;
    void paintSection(QPainter& p, const QRect& box);
    bool sectionGrows() const { return !cardShown() && !m_limits.isEmpty(); }   // box — область раздела; координаты кнопок остаются в системе хозяина
    bool sectionHover(const QPoint& pt);                 // true — курсор над кнопкой или ссылкой
    bool sectionPress(const QPoint& pt);                 // true — нажатие поймано (иначе хозяин тянет виджет)
    void sectionRelease(const QPoint& pt);
    void sectionLeave();
signals:
    void contentChanged();   // содержимое перерисовывать (раздел сам не виден — хозяин обновит себя)
public:

protected:
    void paintContent(QPainter& p) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    enum class Hit { None, Enable, Disable, Login };
    enum class Login { Idle, Silent, Waiting };   // вход: ничего / тихая проверка через claude auth status / ждём окно входа

    Hit hitAt(const QPoint& pt) const;
    void refresh();                    // update() и сигнал для хозяина-контейнера
    bool shownNow() const { return isVisible() || m_active; }
    void paintBox(QPainter& p, const QRect& r);   // r — область содержимого (уже без полей)
    void onTick();
    void fetchNow();
    void onResult(const FetchResult& r);
    bool loginNeeded() const;
    bool consentNow() const;           // согласие на чтение данных входа выдано (Settings или тестовое значение)
    bool cardShown() const;            // вместо данных показана карточка: нет согласия или виджет не включён
    bool access() const;               // allowLimitsAccess для этого виджета
    QString cardText() const;
    void openConsentSettings();
    void startSilent();
    void onSilentDone();
    void startLogin();
    void pollLogin();
    void stopWait();
    void refreshCredInfo();
    void setEnabled(bool on);
    void loadFile();
    void saveFile() const;
    void updateTooltip();
    void checkShape();
    QString hintText() const;
    int cardTextHeight(int width) const;

    int m_kind = 0;
    bool m_active = false;      // хозяин-контейнер на экране (раздел сам не показывается)
    int m_testConsent = -1;     // -1 — из Settings; 0/1 — только для снимков
    bool m_enabled = false;
    QList<Limit> m_limits;
    qint64 m_okAt = 0;          // когда последний раз получили данные (unix-секунды)
    Err m_err = Err::None;
    bool m_fetching = false;
    qint64 m_lastAttempt = 0;
    bool m_background = false;  // опрос не прекращается при скрытии
    int m_interval = 180;       // секунд между запросами; при 429 растёт до 900
    QTimer m_tick;
    std::shared_ptr<HttpCancel> m_http;   // отмена текущего запроса (деструктор не ждёт поток)
    int m_lastShape = -1;       // чтобы сообщать меню о смене нужного размера

    Login m_login = Login::Idle;
    bool m_silentTried = false;   // тихую проверку делаем один раз за показ виджета
    bool m_noCli = false;         // команда claude не найдена
    qint64 m_waitUntil = 0;       // когда перестаём ждать вход (unix-секунды)
    QDateTime m_credMtime;        // время файла токена в момент запуска входа
    QDateTime m_lastLogin;        // время последней записи файла токена («последний вход»)
    QTimer m_loginPoll;
    std::shared_ptr<std::atomic_bool> m_cancel;

    Hit m_hover = Hit::None;
    Hit m_pressHit = Hit::None;
    QRect m_btnRect;
    QRect m_offRect;
    QRect m_loginRect;
};
