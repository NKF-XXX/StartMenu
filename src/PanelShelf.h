#pragma once
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <functional>

// Полка файлов (общая для меню и панели) и перетаскивание над панелью: логика без окна, проверяется в --selftest-taskbar.

// shelf.json: только пути. Меню и панель — разные процессы, поэтому любая правка идёт под замком: перечитать, изменить, записать
namespace ShelfStore
{
    constexpr int MaxItems = 60;
    QString filePath();                                             // %LOCALAPPDATA%\StartMenu\widgets\shelf.json
    bool read(const QString& file, QStringList& out);               // false — файл есть, но не прочитался: out не меняется
    // result — что в файле после правки. false — не записано (занят или битый); чужие изменения не теряются
    bool edit(const QString& file, const std::function<void(QStringList&)>& change, QStringList* result = nullptr);
    bool add(const QString& file, const QStringList& paths, QStringList* result = nullptr);
    bool remove(const QString& file, const QString& path, QStringList* result = nullptr);
    bool clear(const QString& file, QStringList* result = nullptr);
    QString stamp(const QString& file);                             // время и размер: изменился ли файл
}

namespace PanelDrag
{
    constexpr int HoldMs = 400;       // столько файл держат над значком или миниатюрой
    constexpr int OfferGoneMs = 1500; // ушли с панели: через столько убираем «Положить сюда»
    constexpr char StartKey[] = "~start"; // держат над «Пуском»
    enum class Action { None, Raise, Preview };
    inline Action action(int windows) { return windows <= 0 ? Action::None : windows == 1 ? Action::Raise : Action::Preview; }
    // Над чем держат и сколько
    class Hold
    {
    public:
        bool set(const QString& key, qint64 now)   // true — цель сменилась, отсчёт заново
        {
            if (key == m_key)
                return false;
            m_key = key;
            m_since = now;
            return true;
        }
        bool due(qint64 now) const { return !m_key.isEmpty() && now - m_since >= HoldMs; }
        const QString& key() const { return m_key; }
        void clear() { m_key.clear(); }
    private:
        QString m_key;
        qint64 m_since = 0;
    };
    // Поднять окно во время чужого перетаскивания (свёрнутое — развернуть)
    void activate(quintptr hwnd);
}

// Состояние острова «Полка» у панели
struct ShelfUi
{
    QStringList files;                 // как в shelf.json
    QHash<QString, QPixmap> thumbs;    // миниатюры и значки
    QHash<QString, qint64> sizes;      // -1 — папка
    QHash<QString, bool> missing;      // файла нет (проверяется в фоне)
    bool offer = false;                // несут файлы: «Положить сюда»
    int aim = -1;                      // x мыши, когда файл поднесли: остров встаёт под ней (-1 — у дока)
    bool outside = false;              // файл тянут в Проводнике или на столе, до панели ещё не донесли
    // «Положить сюда» идёт за мышью только по свободному месту. Между просветами не едет через соседей:
    // гаснет на старом месте (slide держит её там) и загорается на новом
    int slot = -1;                     // середина места, где стоит сейчас; -1 — ещё не стояла
    int step = 0;                      // на сколько ушла мышь с прошлого шага
    qreal slide = 0;                   // сдвиг рисунка от места, пока гаснет
    qreal veil = 1;                    // видимость 0…1
    qint64 stepAt = 0;
    class QTimer* follow = nullptr;    // пока файл в руке, мышь смотрим каждый кадр
    quintptr src = 0;                  // окно, в котором нажали кнопку мыши
    bool moving = false;               // остров двигают мышью вбок
    int grab = 0;                      // точка захвата от середины острова
    bool hold = false;                 // переносят группы: остров убран
    bool dragging = false;             // тащат с полки
    bool checking = false, again = false;
    QString stamp;
    bool forMenu = false;              // несут файл или ссылку: над «Пуском» откроем меню
    PanelDrag::Hold over;
    class QTimer* holdTimer = nullptr;
    class QTimer* offerTimer = nullptr;
    class QFileSystemWatcher* watch = nullptr;
};
