#pragma once
#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>

class QPainter;
class QTimer;
class QFileSystemWatcher;

// Свои островки (режим разработчика): папка %APPDATA%\StartMenu\islands\<имя>\ с island.json и, если нужно, сценарием.
// Сценарий — отдельный процесс: события получает строками JSON на вход, действия отдаёт строками JSON на выход.
// Чужой островок не запускается, пока человек не посмотрел, что внутри, и не разрешил (отпечаток файлов).
namespace UserIsland
{
    struct Def
    {
        QString id, dir;           // имя папки и путь
        QString title, desc;
        QString text, sub, icon, tip; // что показано, пока сценарий не сказал другого
        int width = 0;             // 0 — по тексту
        int every = 0;             // событие «timer» раз в столько секунд; 0 — нет
        int answer = 0;            // после нажатия ждать ответа не дольше стольких секунд; 0 — не следить
        QStringList run;           // сценарий и его параметры; пусто — без программы, только «on»
        QJsonObject on;            // событие → список действий
        QSet<QString> events;      // что ещё присылать сценарию
        QString error;             // island.json не прочитался
    };

    struct View                    // что рисовать
    {
        QString dir, text, sub, icon, tip;
        double bar = -1;           // 0…100, меньше нуля — полоски нет
        int width = 0;
        bool fault = false, ask = false;
    };

    QString kindId(const QString& folder);     // «my:<папка>» — вид элемента панели
    bool isMine(const QString& widgetId);
    QString folderOf(const QString& widgetId);

    void setEnabled(bool on);                  // Settings::taskbarIslands; выключен — островков как будто нет
    bool enabled();
    QString root();
    void setRoots(const QString& islands, const QString& local); // самопроверки: свои папки; пусто — настоящие
    Def read(const QString& dir);
    const QList<Def>& all();                   // при выключенном режиме пуст
    QList<Def> onDisk();                       // то же, но всегда с диска: для окна настроек
    int revision();                            // растёт, когда список поменялся
    bool rescan();                             // перечитать папки; true — что-то изменилось
    const Def* find(const QString& folder);
    bool exists(const QString& widgetId);      // папка на месте, даже если режим выключен

    enum class Trust { Own, Allowed, Ask };
    Trust trust(const QString& folder);
    void allow(const QString& folder, const QString& seen); // seen — отпечаток, который человек видел; с тех пор изменилось — не разрешаем
    QString fingerprint(const QString& folder); // пусто — папка слишком большая
    QStringList files(const QString& folder);
    QString contents(const QString& folder);   // island.json и сценарии одним текстом — для окна разрешения

    int sampleCount();
    QString sampleTitle(int i);
    QString sampleDesc(int i);
    void makeOwn(const QString& folder);        // пометить своей: правки больше не спрашивают разрешения
    QStringList iconNames();
    QString create(int sample);                // имя новой папки; пусто — не вышло
    bool remove(const QString& folder);        // в корзину
    QString guide();                           // записать инструкцию и вернуть путь

    QString logFile(const QString& folder);
    struct Status { QString state, text; };    // ok, ask, fault; пусто — не запущен
    QHash<QString, Status> status();           // пишет панель, читает окно настроек

    View viewOf(const QString& folder);        // от работающего островка, а нет его — из island.json
    void setMirror(const QString& folder, const View& v); // меню: вид островка, который исполняет панель (IslandLink)
    void clearMirror();
    bool drawIcon(QPainter& p, const QRectF& r, const QString& icon, const QString& dir, const QColor& ink); // false — значка нет
    QString startsWith(const Def& d);          // чем запустится — для окна разрешения

    // Исполнитель: один на процесс панели, сколько бы ни было экранов
    class Host : public QObject
    {
        Q_OBJECT
    public:
        static Host* get();
        static Host* running();                // без создания
        explicit Host(QObject* parent = nullptr);
        ~Host() override;

        void sync(const QStringList& folders); // какие островки стоят на панели: лишние останавливаются
        bool wants(const QString& folder, const QString& event) const;
        void send(const QString& folder, const QString& event, const QJsonObject& extra = {});
        void click(const QString& folder);     // одиночное или двойное — решает сам
        void choose(const QString& folder, const QJsonObject& item); // пункт своего списка
        void restart(const QString& folder);
        void broadcast(const QString& event, const QJsonObject& extra); // всем, кто просил
        void refresh();                        // перечитать папки сейчас
        bool view(const QString& folder, View* out) const;
        bool alive(const QString& folder) const;

    signals:
        void changed(const QString& folder);
        void listChanged();
        void menu(const QString& folder, const QJsonArray& items);
        void note(const QString& folder, const QString& text);

    private:
        struct Run;
        void start(Run* r);
        void stop(Run* r);
        void build(Run* r);
        void fail(Run* r, const QString& why);
        void feed(Run* r);
        void act(Run* r, const QJsonObject& a, const QJsonObject& ev, bool fromScript);
        void chain(Run* r, const QString& key, QJsonArray left, const QJsonObject& ev);
        void push(Run* r, const QString& event, const QJsonObject& extra);
        void touch(Run* r);
        void saveStatus();
        void watch();
        void pollWindow();

        QHash<QString, Run*> m_runs;
        QSet<QString> m_dirty;
        QFileSystemWatcher* m_watch = nullptr;
        QTimer* m_scan = nullptr;
        QTimer* m_paint = nullptr;
        QTimer* m_status = nullptr;
        QTimer* m_window = nullptr;
        QString m_windowWas;
        QJsonObject m_track; // последнее событие о музыке
    };

    QStringList demo();                        // снимки: выдуманные островки во временной папке; имена папок
    void setDemoView(const QString& folder, const View& v);
    int selfTest();
}
