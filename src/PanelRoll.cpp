// Перекат цифр на панели: громкость и таймеры
#include "PanelRoll.h"

#include <QFontMetricsF>
#include <QPainter>
#include <algorithm>
#include <cmath>

void RollText::set(const QString& text, qint64 value, qint64 now, bool animate)
{
    if (value != m_value)
        m_dir = value > m_value ? 1 : -1;
    m_value = value;
    if (text == m_text)
        return;
    const int n = static_cast<int>(text.size()), was = static_cast<int>(m_text.size());
    m_cells.resize(n);
    for (int k = 0; k < n; ++k)
    {
        const QChar to = text[n - 1 - k], old = k < was ? m_text[was - 1 - k] : QChar();
        if (to == old)
            continue;
        Cell& c = m_cells[k];
        // Крутим только цифры: слова вокруг них меняются сразу
        if (!animate || was == 0 || !to.isDigit() || !(old.isNull() || old.isDigit()))
        {
            c.at = -1;
            continue;
        }
        // Сменился на полпути — прошлый знак обрываем, новый уже почти на месте
        const bool rush = c.at >= 0 && now - c.at < Ms;
        c.from = old;
        c.at = rush ? now - Ms / 2 : now;
    }
    m_text = text;
}

bool RollText::moves(int i, qint64 now) const
{
    const Cell c = m_cells.value(m_text.size() - 1 - i);
    return c.at >= 0 && now - c.at < Ms;
}

bool RollText::rolling(qint64 now) const
{
    return std::any_of(m_cells.cbegin(), m_cells.cend(), [now](const Cell& c) { return c.at >= 0 && now - c.at < Ms; });
}

QString RollText::moving(qint64 now) const
{
    QString out;
    for (int i = 0; i < m_text.size(); ++i)
        out += moves(i, now) ? m_text[i] : QChar(u'·');
    return out;
}

void RollText::paint(QPainter& p, const QRectF& r, int align, qint64 now) const
{
    if (!rolling(now))
    {
        p.drawText(r, align, m_text);
        return;
    }
    const QFontMetricsF fm(p.font());
    const qreal x0 = align & Qt::AlignHCenter ? r.center().x() - fm.horizontalAdvance(m_text) / 2 : r.left();
    const qreal slide = fm.height() * 0.6, opacity = p.opacity();
    p.save();
    p.setClipRect(QRectF(r.left() - 1, r.center().y() - fm.height() / 2 - 1, r.width() + 2, fm.height() + 2), Qt::IntersectClip);
    for (int i = 0; i < m_text.size(); ++i)
    {
        const qreal l = fm.horizontalAdvance(m_text.left(i)), w = fm.horizontalAdvance(m_text.left(i + 1)) - l;
        const auto draw = [&](QChar ch, qreal dy, qreal a) {
            if (ch.isNull() || a <= 0)
                return;
            p.setOpacity(opacity * a);
            p.drawText(QRectF(x0 + l - 4, r.top() + dy, w + 8, r.height()), Qt::AlignCenter, QString(ch));
        };
        if (!moves(i, now))
        {
            draw(m_text[i], 0, 1);
            continue;
        }
        const Cell& c = m_cells[m_text.size() - 1 - i];
        const qreal e = 1 - std::pow(1 - std::clamp((now - c.at) / qreal(Ms), 0.0, 1.0), 3);
        draw(c.from, -m_dir * slide * e, 1 - e);
        draw(m_text[i], m_dir * slide * (1 - e), e);
    }
    p.restore();
}
