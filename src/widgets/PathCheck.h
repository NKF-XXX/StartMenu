#pragma once
#include <QDir>
#include <QString>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Путь ведёт на сеть (\\сервер\ресурс или сетевой диск)? Обращения к нему могут зависнуть на секунды (таймаут SMB),
// поэтому в потоке интерфейса с таким путём файловую систему не трогаем (значок — общий, без чтения файла).
// Сама проверка ничего не читает с диска: GetDriveType по букве отвечает сразу.
inline bool isRemotePath(const QString& path)
{
    const QString p = QDir::toNativeSeparators(path);
    if (p.startsWith(QLatin1String("\\\\")))
    {
        // \\?\C:\... — локальный длинный путь; всё остальное (\\server, \\?\UNC\...) — сеть
        if (p.startsWith(QLatin1String("\\\\?\\")) && p.size() >= 6 && p.at(5) == QLatin1Char(':'))
        {
            const wchar_t root[4] = {wchar_t(p.at(4).unicode()), L':', L'\\', 0};
            return GetDriveTypeW(root) == DRIVE_REMOTE;
        }
        return true;
    }
    if (p.size() >= 2 && p.at(1) == QLatin1Char(':'))
    {
        const wchar_t root[4] = {wchar_t(p.at(0).unicode()), L':', L'\\', 0};
        return GetDriveTypeW(root) == DRIVE_REMOTE;
    }
    return false;
}
