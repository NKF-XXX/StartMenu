#pragma once

#include <QDir>
#include <QStringList>

// Порядок ряда программ на панели: перестановка мышью и закрепление броском (TaskbarRow.cpp). Только чистые функции
namespace TaskbarOrder
{
    inline const QString GapKey = QStringLiteral("~gap"); // ключ щели под брошенный ярлык
    constexpr int EscHotkey = 0x5A10;                      // Esc, пока значок в руке: у панели нет фокуса клавиатуры

    // Что закрепить вместо брошенных файлов: .exe — сам, ярлык на .exe без параметров — его цель, прочий ярлык — сам.
    // Есть хоть один другой файл — пусто (на ряд такой бросок не принимается)
    QStringList targets(const QStringList& files);

    inline bool samePath(const QString& a, const QString& b)
    {
        return QDir::cleanPath(QDir::fromNativeSeparators(a)).compare(QDir::cleanPath(QDir::fromNativeSeparators(b)), Qt::CaseInsensitive) == 0;
    }

    inline int indexOfPath(const QStringList& list, const QString& path)
    {
        for (int i = 0; i < list.size(); ++i)
            if (samePath(list[i], path))
                return i;
        return -1;
    }

    // Ряд: закреплённые в порядке настроек, за ними открытые в порядке появления. memory — ряд после перестановки мышью:
    // открытая из него встаёт за тем же соседом слева, порядок закреплённых — только из настроек, новые программы — в конец
    inline QStringList row(const QStringList& pinned, const QStringList& open, const QStringList& memory)
    {
        QStringList out = pinned;
        for (int m = 0; m < memory.size(); ++m)
        {
            if (!open.contains(memory[m]) || out.contains(memory[m]))
                continue;
            int at = 0;
            for (int j = m - 1; j >= 0 && at == 0; --j)
                at = static_cast<int>(out.indexOf(memory[j])) + 1;
            out.insert(at, memory[m]);
        }
        for (const QString& k : open)
            if (!out.contains(k))
                out.append(k);
        return out;
    }

    // Переставили закреплённые: shown — их новый порядок в ряду. Записи, которых в ряду нет (удалённая группа меню), остаются на своих местах
    inline QStringList pins(const QStringList& all, const QStringList& shown)
    {
        QStringList mine;
        for (const QString& p : shown)
            if (indexOfPath(all, p) >= 0 && indexOfPath(mine, p) < 0)
                mine.append(p);
        QStringList out = all;
        int next = 0;
        for (QString& p : out)
            if (next < mine.size() && indexOfPath(mine, p) >= 0)
                p = mine[next++];
        return out;
    }

    // Закрепить added подряд сразу за left (пусто — в начало); уже закреплённые переезжают
    inline QStringList insert(QStringList all, const QStringList& added, const QString& left)
    {
        for (const QString& a : added)
            all.removeIf([&a](const QString& p) { return samePath(p, a); });
        int at = left.isEmpty() ? 0 : indexOfPath(all, left) + 1;
        if (!left.isEmpty() && at == 0)
            at = static_cast<int>(all.size());
        for (const QString& a : added)
            if (indexOfPath(all, a) < 0)
                all.insert(at++, a);
        return all;
    }

    // Место значка в руке: cur — где он сейчас, x — его левый край, first — левый край первого места, pitch — шаг мест.
    // Сосед уступает за серединой, с запасом: дрожащая рука не гоняет значки туда-сюда
    inline int slot(int cur, qreal x, qreal first, qreal pitch, int n)
    {
        constexpr qreal Slack = 4;
        if (n <= 0 || pitch <= 0)
            return cur;
        cur = qBound(0, cur, n - 1);
        while (cur + 1 < n && x - (first + cur * pitch) > pitch / 2 + Slack)
            ++cur;
        while (cur > 0 && first + cur * pitch - x > pitch / 2 + Slack)
            --cur;
        return cur;
    }
}
