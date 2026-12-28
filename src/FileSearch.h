#pragma once
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QPixmap>
#include <QString>

#include <functional>
#include <memory>

class QTimer;

// Файлы по имени прямо в поиске меню. Источник — индекс Windows Search, только чтение: своего обхода диска нет.
namespace FileSearch
{
    constexpr int kInAll = 5;     // строк на вкладке «Все»
    constexpr int kInFiles = 30;  // строк на вкладке «Файлы»

    struct Hit
    {
        QString name;             // имя файла
        QString path;             // полный путь, слэши Windows
        QDateTime modified;
        qint64 size = -1;         // -1 — неизвестен
        bool dir = false;
    };

    // ---------- чистая логика ----------
    bool searchable(const QString& query);              // от 2 знаков и без знаков, которых в имени не бывает
    QString likeEscape(const QString& text);            // для подстановки в LIKE '…'
    enum class Part { Starts, Words, Contains };        // какой заход запроса к индексу
    QString sql(const QString& query, Part part, int limit);
    int rank(const QString& name, const QString& query); // 0 начало имени, 1 начало слова, 2 внутри, 3 нет
    bool excluded(const QString& path, quint32 attributes);
    QString pathFromUrl(const QString& url);            // «file:C:/…» → «C:\…», не файл — пусто
    // Отбор по запросу, без повторов, по порядку: место совпадения, внутри — свежие выше
    QList<Hit> arranged(const QList<Hit>& hits, const QString& query, int limit);

    // ---------- служба Windows Search ----------
    bool serviceRunning();
    bool enableService();   // запрос администратора: автозапуск и старт; ждёт ответа — только из фонового потока
    int indexAllDrives();   // добавить в индекс все постоянные диски; сколько в нём теперь, -1 — ошибка. Только из фона
    int itemsLeft();        // сколько ещё предстоит собрать, -1 — неизвестно. Только из фона

    // ---------- источник ----------
    // Всё вызывается из фонового потока одного Searcher.
    class Source
    {
    public:
        virtual ~Source() = default;
        // false — службы нет или ошибка; stale() — ответ уже не нужен
        virtual bool find(const QString& query, int limit, const std::function<bool()>& stale, QList<Hit>& out) = 0;
        virtual void close() {}   // отпустить соединение
        virtual int unmatched() const { return 0; }   // для замера: сколько строк индекса не подошли под запрос
    };
    std::shared_ptr<Source> indexSource();                  // настоящий индекс Windows
    std::shared_ptr<Source> currentSource();                // чем искать меню; null — файлов нет
    void setSource(std::shared_ptr<Source> source);         // снимки и проверки: подменить (null — выключить)

    // Значок по расширению (сам файл не читается)
    QPixmap typeIcon(const QString& name, bool dir, int logicalSize, qreal dpr);

    // Запрос в фоне: пауза после последней буквы, новый запрос отменяет старый, меню не ждёт никогда
    class Searcher : public QObject
    {
        Q_OBJECT
    public:
        explicit Searcher(std::shared_ptr<Source> source, QObject* parent = nullptr);
        ~Searcher() override;

        void request(const QString& query);  // тот же запрос второй раз не повторяется
        void cancel();                       // ответ больше не нужен
        void release();                      // меню спрятано: отменить и закрыть соединение
        bool pending() const { return m_pending; }

    signals:
        void found(const QString& query, const QList<FileSearch::Hit>& hits);  // нет службы — пустой список

    private:
        struct Shared;
        void send();
        static void work(std::shared_ptr<Shared> s);

        std::shared_ptr<Shared> m_shared;
        QTimer* m_pause = nullptr;
        QString m_query;          // что спросили последним
        bool m_pending = false;
        bool m_started = false;
    };
}
