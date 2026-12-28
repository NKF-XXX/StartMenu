#pragma once
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QPlainTextEdit;

// Заметки и задачи (widgets/notes.json), общие для виджета меню и островка панели — это РАЗНЫЕ процессы.
// Каждая правка: замок, свежий файл, изменение одной вещи, QSaveFile. Нечитаемый файл не перезаписывается.
namespace Notes
{
    struct Task
    {
        QString id, text;
        bool done = false;
    };
    struct Data
    {
        QString note;
        QList<Task> tasks;
        bool ok = true; // false — файл есть, но не прочитался: ничего не пишем
        int open() const;
        QString firstOpen() const;
    };
    struct Removed
    {
        int row;
        QJsonObject task;
    };

    QString path();
    void setTestPath(const QString& file); // самопроверки: только временный файл; пусто — настоящий

    Data load();
    // false — не записано (файл занят или битый); out — что в файле после правки
    bool add(const QString& text, Data* out = nullptr);
    bool setDone(const QString& id, bool done, Data* out = nullptr);
    bool setText(const QString& id, const QString& text, Data* out = nullptr); // задачу убрали в другом окне — добавится снова
    bool remove(const QString& id, QList<Removed>& removed, Data* out = nullptr);
    bool clearDone(QList<Removed>& removed, Data* out = nullptr);
    bool restore(const QList<Removed>& removed, Data* out = nullptr);
    // base — что было в поле до правки. Заметку успели изменить и там и тут — сохраняются обе версии
    bool setNote(const QString& mine, const QString& base, Data* out = nullptr);

    // Поле свободной заметки: чужое обновление не стирает набранное и ещё не записанное
    class Field
    {
    public:
        void bind(QPlainTextEdit* edit) { m_edit = edit; }
        void apply(const QString& fileNote); // показать то, что в файле (курсор на месте)
        bool dirty() const;
        bool save(Data* out);                // true — записано или писать нечего

    private:
        QPlainTextEdit* m_edit = nullptr;
        QString m_base, m_shown;             // что было в файле и как это выглядит в поле
    };

    // Сообщает, что содержимое файла изменилось (в том числе нашими же записями)
    class Watcher : public QObject
    {
        Q_OBJECT
    public:
        explicit Watcher(QObject* parent);
    signals:
        void changed();
    };

    QStringList selfTest();
}
