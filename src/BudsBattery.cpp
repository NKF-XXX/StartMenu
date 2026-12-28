#include "BudsBattery.h"

#include <winsock2.h>
#include <ws2bth.h>
#include <windows.h>
#include <QDateTime>
#include <QHash>
#include <QMutex>

#pragma comment(lib, "ws2_32.lib")

namespace
{
    // Служебный канал наушников этой марки
    const GUID kService = {0x0000079a, 0xd102, 0x11e1, {0x9b, 0x23, 0x00, 0x02, 0x5b, 0x00, 0xa5, 0xa5}};

    constexpr qint64 FreshMs = 60 * 1000;       // чаще раза в минуту не спрашиваем
    constexpr qint64 KeepMs = 10 * 60 * 1000;   // не ответили (канал занят телефоном) — столько верим прошлому ответу
    constexpr qint64 RetryMs = 10 * 60 * 1000;  // ни разу не отвечали — столько не пробуем снова

    struct Known
    {
        int pct = -1;
        qint64 at = 0;      // когда ответили
        qint64 failedAt = 0;
    };

    int ask(quint64 address)
    {
        const SOCKET s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
        if (s == INVALID_SOCKET)
            return -1;
        const DWORD wait = 1500;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof(wait));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&wait), sizeof(wait));
        SOCKADDR_BTH to{};
        to.addressFamily = AF_BTH;
        to.btAddr = address;
        to.serviceClassId = kService;
        int out = -1;
        // 0xAA, длина, два нуля, команда 0x0106 «заряд», номер, длина данных 0
        static const char request[] = {char(0xAA), 7, 0, 0, 6, 1, 1, 0, 0};
        if (connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0 && send(s, request, sizeof(request), 0) == sizeof(request))
        {
            QByteArray got;
            const qint64 end = QDateTime::currentMSecsSinceEpoch() + 3000;
            char buf[512];
            while (out < 0 && got.size() < 4096 && QDateTime::currentMSecsSinceEpoch() < end)
            {
                const int n = recv(s, buf, sizeof(buf), 0);
                if (n <= 0)
                    break;
                got.append(buf, n);
                out = BudsBattery::parse(got);
            }
        }
        closesocket(s);
        return out;
    }
}

int BudsBattery::parse(const QByteArray& d)
{
    const auto at = [&d](qsizetype i) { return static_cast<int>(static_cast<uchar>(d[i])); };
    for (qsizetype i = 0; i + 2 <= d.size();)
    {
        if (at(i) != 0xAA)
        {
            ++i;
            continue;
        }
        const int len = at(i + 1);
        const qsizetype body = i + 2;
        if (len < 7 || len > 127) // длиннее 127 — другая запись длины; ответ про заряд короткий
        {
            ++i;
            continue;
        }
        if (body + len > d.size())
            return -1; // пакет пришёл не целиком
        const int code = at(body + 2) | at(body + 3) << 8;
        const int size = at(body + 5) | at(body + 6) << 8;
        if (code == 0x8106 && size == len - 7 && size >= 2 && at(body + 7) == 0)
        {
            // Пары «кто, процент»: 1 — левый, 2 — правый, 3 — кейс; старший бит процента — заряжается
            int worn = -1, any = -1;
            for (qsizetype p = body + 9; p + 1 < body + len; p += 2)
            {
                const int who = at(p), pct = at(p + 1) & 0x7f;
                if (who < 1 || who > 2 || pct < 1 || pct > 100)
                    continue;
                any = any < 0 ? pct : qMin(any, pct);
                if (!(at(p + 1) & 0x80))
                    worn = worn < 0 ? pct : qMin(worn, pct);
            }
            return worn >= 0 ? worn : any; // один в кейсе на зарядке — важен тот, что в ухе
        }
        i = body + len;
    }
    return -1;
}

int BudsBattery::read(quint64 address)
{
    static QMutex lock;
    static QHash<quint64, Known> all;
    static const bool ready = [] { WSADATA w{}; return WSAStartup(MAKEWORD(2, 2), &w) == 0; }();
    if (!ready || !address)
        return -1;
    const QMutexLocker guard(&lock);
    Known& k = all[address];
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (k.pct >= 0 && now - k.at < FreshMs)
        return k.pct;
    if (k.pct < 0 && k.failedAt && now - k.failedAt < RetryMs)
        return -1;
    // Меню и панель — разные процессы, а канал у наушников один: спрашиваем по очереди
    const HANDLE turn = CreateMutexW(nullptr, FALSE, L"Local\\StartMenu.BudsBattery");
    const DWORD w = turn ? WaitForSingleObject(turn, 8000) : WAIT_FAILED;
    int pct = -1;
    for (int i = 0; i < 2 && pct < 0; ++i)
    {
        if (i)
            Sleep(700);
        pct = ask(address);
    }
    if (turn)
    {
        if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED)
            ReleaseMutex(turn);
        CloseHandle(turn);
    }
    if (pct >= 0)
        k = {pct, QDateTime::currentMSecsSinceEpoch(), 0};
    else
    {
        k.failedAt = QDateTime::currentMSecsSinceEpoch();
        if (k.pct >= 0 && k.failedAt - k.at > KeepMs)
            k.pct = -1;
    }
    return k.pct;
}
