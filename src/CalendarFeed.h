#pragma once
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <utility>

// Календарь по ссылке iCal (Google, Outlook, iCloud, Яндекс…): скачать, разобрать, найти ближайшую встречу. Только чтение.
// Ссылка — ключ ко всему календарю: в settings.json лежит зашифрованной (seal), в журнал не пишется.
namespace CalendarFeed
{
    struct Meeting
    {
        QString id;               // повтор одной встречи в другой день — другой id
        QString title;
        QDateTime start, end;     // местное время
        QUrl join;                // ссылка на созвон; пусто — не нашли
        bool operator==(const Meeting& o) const { return id == o.id && title == o.title && start == o.start && end == o.end && join == o.join; }
    };
    enum class Error { None, BadLink, Net, Denied, NotCalendar };
    struct Result
    {
        Error error = Error::None;
        QList<Meeting> meetings;  // по времени начала
    };

    constexpr int LeadMs = 10 * 60000;   // островок появляется за 10 минут
    constexpr int AfterMs = 10 * 60000;  // и стоит ещё 10 после начала: опоздавшему он нужнее всего

    QUrl normalize(const QString& link);         // webcal:// → https://; пусто — не ссылка https
    QString seal(const QString& link);           // шифрует Windows (DPAPI): откроет только этот пользователь на этом компьютере
    QString open(const QString& sealed);
    // Встречи, которые начинаются от from до to. Идущие весь день и отменённые — нет
    QList<Meeting> parse(const QByteArray& ics, const QDateTime& from, const QDateTime& to, bool* isCalendar = nullptr);
    QUrl joinLink(const QString& text);          // только https и только известные службы созвонов
    Result fetch(const QString& link, const QDateTime& from, const QDateTime& to); // блокирующее — из фонового потока
    const Meeting* next(const QList<Meeting>& list, const QDateTime& now, const QStringList& dismissed); // что показывать сейчас; nullptr — ничего
    // Для календаря у часов: с прошлого месяца на год вперёд, но не больше MaxKeep встреч — лишними считаются самые дальние
    constexpr int MaxKeep = 2000;
    std::pair<QDateTime, QDateTime> range(const QDateTime& now);
    void trim(QList<Meeting>& list, const QDateTime& now, int max = MaxKeep);
    QList<Meeting> onDay(const QList<Meeting>& list, const QDate& day); // начинающиеся в этот день, по времени
    QString whenText(const Meeting& m, const QDateTime& now);                      // «через 8 мин · 15:30»
    QString errorText(Error e);
    QStringList selfTest();
}
