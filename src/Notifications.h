#pragma once
#include <QObject>
#include <functional>

// Счётчик уведомлений Windows (UserNotificationListener). Берём только количество: сами уведомления не читаем, не храним и не журналируем.
// Событие NotificationChanged у программы без package identity не подписывается (0x80070490), поэтому панель опрашивает изредка.
namespace Notifications
{
    enum class Access { Unknown, Allowed, Denied, Unspecified }; // Unspecified — разрешение ещё не спрашивали
    constexpr int PollMs = 10000;

    Access access();      // блокирующее
    int count();          // блокирующее, из фонового потока; -1 — нет доступа или Windows не ответила
    // Показать системный запрос; звать из потока окон и только по нажатию человека. done — в потоке ctx
    void request(QObject* ctx, std::function<void(Access)> done);
    void openCenter();    // Win+N

    inline QString label(int n) { return n > 99 ? QStringLiteral("99+") : QString::number(n); }
}
