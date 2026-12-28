#pragma once
#include <QByteArray>
#include <QtGlobal>

// Заряд наушников realme, OPPO и OnePlus напрямую у самих наушников: то число, что хранит Windows, у них отстаёт на часы.
// Спрашиваем так же, как их телефонное приложение: один короткий вопрос, настройки наушников не меняются
namespace BudsBattery
{
    int parse(const QByteArray& stream); // ответ наушников → процент меньшего из двух, -1 — ответа (пока) нет
    int read(quint64 address);           // -1 — не умеют или не ответили; блокирующее, до нескольких секунд
}
