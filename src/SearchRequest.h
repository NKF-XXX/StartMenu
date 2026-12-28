#pragma once
// Просьба панели к меню: открыться сразу с поиском. Процессы разные, поэтому — короткий файл, который меню читает и удаляет
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <optional>

namespace SearchRequest
{
    inline QString file()
    {
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/StartMenu/search-open.txt");
    }
    inline void put(const QString& text)
    {
        QDir().mkpath(QFileInfo(file()).absolutePath());
        QFile f(file());
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(text.toUtf8());
    }
    // Пустая строка — просто курсор в поиске; нет просьбы (или устарела) — nullopt
    inline std::optional<QString> take()
    {
        QFile f(file());
        if (!f.exists())
            return std::nullopt;
        const bool fresh = QFileInfo(f).lastModified().secsTo(QDateTime::currentDateTime()) <= 10;
        QString text;
        if (f.open(QIODevice::ReadOnly))
            text = QString::fromUtf8(f.read(1024));
        f.close();
        f.remove();
        return fresh ? std::optional<QString>(text) : std::nullopt;
    }
}
