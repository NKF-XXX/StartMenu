#pragma once
#include <QList>
#include <QRectF>
#include <QString>

class QPainter;

// Цифры, которые перекатываются: только изменившиеся, вверх при росте, вниз при убывании
class RollText
{
public:
    static constexpr int Ms = 170;
    // value — само число, по нему направление. Первый показ и animate == false — сразу
    void set(const QString& text, qint64 value, qint64 now, bool animate);
    bool rolling(qint64 now) const;
    // То же, что p.drawText(r, align, text); пока идёт перекат — по знакам
    void paint(QPainter& p, const QRectF& r, int align, qint64 now) const;
    // Для самопроверки: перекатывающиеся знаки, стоящие — точками; dir: +1 вверх, −1 вниз
    QString moving(qint64 now) const;
    QChar leaving(int fromRight) const { return m_cells.value(fromRight).from; }
    int dir() const { return m_dir; }

private:
    struct Cell { QChar from; qint64 at = -1; }; // at < 0 — знак стоит
    bool moves(int i, qint64 now) const; // i — номер знака слева
    QString m_text;
    QList<Cell> m_cells; // справа налево: разряды не съезжают, когда число становится длиннее
    qint64 m_value = 0;
    int m_dir = 1;
};
