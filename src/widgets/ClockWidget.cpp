#include "ClockWidget.h"
#include "../Cities.h"
#include "../Config.h"
#include "../Lang.h"
#include "../PlanStore.h"
#include "../Settings.h"
#include "../PlanOpen.h"
#include "../Scenes.h"
#include "../Skin.h"
#include "../SysControl.h"
#include "../Theme.h"

#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QToolTip>
#include <QHelpEvent>
#include <QWindow>

namespace
{
constexpr int Pad = 14;
constexpr int HeaderH = 116;     // время + дата + зазор до календаря
constexpr int TightH = 66;       // то же мелко: время и дата одной строкой
constexpr int CalH = 196;        // заголовок месяца + дни недели + 6 недель
constexpr int ZoneRowH = 28;
constexpr int PlanRowH = 26;     // строка дела под календарём
constexpr int InputH = 28, NoteH = 18;
constexpr int MeetPollMs = 15 * 60000, MeetRetryMs = 3 * 60000;   // как у панели

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}
}

ClockWidget::ClockWidget(QWidget* owner)
    : WidgetBase(owner)
{
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        reloadPlans();
        loadMeetings();
        update();
    });
    m_undo.setSingleShot(true);
    m_undo.setInterval(10000);
    connect(&m_undo, &QTimer::timeout, this, [this] {
        m_removed.clear();
        update();
    });
    m_input = new QLineEdit(this);
    m_input->setMaxLength(200);
    m_input->setPlaceholderText(TXT("17:00 позвонить"));
    m_input->setAccessibleName(TXT("Новое дело"));
    m_input->hide();
    m_input->installEventFilter(this);
    connect(m_input, &QLineEdit::returnPressed, this, [this] { submit(); });
    connect(m_input, &QLineEdit::textChanged, this, [this] {
        m_sel = -1;   // пишут — Enter снова записывает
        m_note.clear();
        update();
    });
    resize(defaultSize());
}

QString ClockWidget::widgetTitle()
{
    return TXT("Часы и календарь");
}

QSize ClockWidget::defaultSize() const
{
    // Под месяцем — строка «Сегодня», а если города выбраны — место и для первых двух: иначе добавленный город не виден
    const int zones = qMin(2, int(Settings::get().clockZones.size()));
    return QSize(DefaultWidth, TitleH + HeaderH + CalH + PlanRowH + 2 + (zones ? zones * ZoneRowH + 10 : 0) + 2 * Pad);
}

bool ClockWidget::titleFits() const
{
    constexpr int Full = HeaderH + CalH + 2 * Pad;   // ради заголовка календарь не прячем
    return WidgetBase::titleFits() && (height() < Full || height() - TitleH >= Full);
}

QSize ClockWidget::minSize() const
{
    return QSize(224, 112);
}

QString ClockWidget::cityName(const QString& entry) { return Cities::title(entry); }

QString ClockWidget::shift(const QDateTime& here, const QTimeZone& there)
{
    const QDateTime t = here.toTimeZone(there);
    if (const qint64 days = here.date().daysTo(t.date()); days != 0)
        return days > 0 ? TXT("завтра") : TXT("вчера");
    const int sec = t.offsetFromUtc() - here.offsetFromUtc();
    if (sec == 0)
        return {};
    return (sec > 0 ? QStringLiteral("+") : QStringLiteral("−")) + TXT("%1 ч").arg(Lang::locale().toString(qAbs(sec) / 3600.0, 'g', 4));
}

QStringList ClockWidget::selfTest()
{
    QStringList fails;
    auto check = [&](bool ok, const char* what) { if (!ok) fails << QStringLiteral("часы: ") + QString::fromUtf8(what); };
    check(cityName(QStringLiteral("America/Argentina/Ushuaia")) == QStringLiteral("Ushuaia"), "имя города из идентификатора");
    fails += Cities::selfTest();
    const QDateTime noon(QDate(2026, 1, 15), QTime(12, 0), QTimeZone("Europe/London")), night(QDate(2026, 1, 15), QTime(22, 0), QTimeZone("Europe/London"));
    check(shift(noon, QTimeZone("Europe/London")).isEmpty(), "тот же пояс — без подписи");
    check(shift(noon, QTimeZone("Asia/Tokyo")) == QStringLiteral("+") + TXT("%1 ч").arg(9), "разница вперёд");
    check(shift(noon, QTimeZone("America/New_York")) == QStringLiteral("−") + TXT("%1 ч").arg(5), "разница назад");
    check(shift(night, QTimeZone("Asia/Tokyo")) == TXT("завтра"), "там уже завтра");
    check(shift(QDateTime(QDate(2026, 1, 15), QTime(8, 0), QTimeZone("Asia/Tokyo")), QTimeZone("America/Los_Angeles")) == TXT("вчера"), "там ещё вчера");
    if (QTemporaryDir tmp; tmp.isValid()) {
        // Дело из виджета: записать, поправить, удалить и вернуть
        Plans::setTestPath(tmp.filePath(QStringLiteral("plans.json")));
        ClockWidget w(nullptr);
        const QDate day = QDate::currentDate().addDays(1);
        w.m_calRect = QRect(0, 0, 240, 200);
        w.openDay(day, false);
        w.m_input->setText(QStringLiteral("17:00 позвонить"));
        check(w.submit() && w.lines(day).size() == 1 && w.lines(day)[0].time == QTime(17, 0) && w.lines(day)[0].text == QStringLiteral("позвонить"), "дело записано");
        check(!w.submit() && !w.m_note.isEmpty() && w.lines(day).size() == 1, "пустая строка не пишется");
        const QString id = w.lines(day).value(0).id;
        w.startEdit(id);
        w.m_input->setText(QStringLiteral("18:30 позвонить маме"));
        check(w.submit() && w.lines(day).size() == 1 && w.lines(day)[0].id == id && w.lines(day)[0].time == QTime(18, 30), "дело исправлено на месте");
        w.removePlan(id);
        check(w.lines(day).isEmpty() && !w.m_removed.isEmpty(), "дело удалено");
        w.undoRemove();
        check(w.lines(day).size() == 1 && Plans::load().items.size() == 1, "удалённое вернулось");
        const QDateTime at(day, QTime(18, 0));
        w.m_meetings = {{QStringLiteral("m"), QStringLiteral("Созвон"), at, at.addSecs(1800), {}}};
        check(w.lines(day).size() == 2 && w.lines(day)[0].id.isEmpty(), "встреча стоит по времени среди дел");
        // То же с клавиатуры
        check(w.dayKey(Qt::Key_Down) && w.m_sel == 0 && w.dayKey(Qt::Key_Return) && w.lines(day).size() == 2, "встречу клавишей не отметить");
        check(w.dayKey(Qt::Key_Down) && w.m_sel == 1 && w.dayKey(Qt::Key_Return) && w.lines(day)[1].done && w.m_sel == 1, "Enter отмечает выбранное дело");
        check(w.dayKey(Qt::Key_Return) && !w.lines(day)[1].done, "второй Enter снимает отметку");
        check(w.dayKey(Qt::Key_F2) && w.m_editId == id && !w.m_input->text().isEmpty() && w.m_sel < 0, "F2 правит выбранное");
        check(!w.dayKey(Qt::Key_PageDown) && !w.dayKey(Qt::Key_Return), "недописанное не бросаем");
        w.m_editId.clear();
        w.m_input->clear();
        check(w.dayKey(Qt::Key_Up) && w.m_sel == 1 && w.dayKey(Qt::Key_Delete) && w.lines(day).size() == 1 && !w.m_removed.isEmpty(), "Delete убирает, вернуть можно");
        w.undoRemove();
        check(w.dayKey(Qt::Key_PageUp) && !w.m_picked.isValid() && w.dayKey(Qt::Key_PageDown) && w.m_picked == day, "PgUp и PgDn листают дни");
        {
            // Только что записанное стоит под календарём первым и видно, даже когда дел больше, чем строк
            for (int i = 0; i < 4; ++i) {
                w.m_input->setText(QStringLiteral("9:0%1 раннее").arg(i));
                w.submit();
            }
            w.m_input->setText(QStringLiteral("23:00 позднее"));
            check(w.submit() && !w.m_fresh.isEmpty() && w.lines(day).last().id == w.m_fresh, "новое дело запомнено");
            QImage img(280, 400, QImage::Format_ARGB32_Premultiplied);
            QPainter p(&img);
            w.m_planRects.clear();
            w.m_dayView = false;
            w.paintPlans(p, QRect(10, 10, 260, 3 * PlanRowH), day, QDate::currentDate());
            check(w.m_planRects.size() == 2 && w.m_planRects[0].second.id == w.m_fresh && !w.m_moreRect.isEmpty(),
                  "под календарём: новое первым, каждое дело своей строкой, остальные — числом в заголовке");
            w.m_dayView = true;
        }
        w.closeDay();
        check(!w.m_dayView && w.m_input->isHidden() && w.enterKeys() && w.m_dayView, "день закрыт и открыт клавишей");
        w.closeDay();
        Plans::setTestPath({});
    }
    return fails;
}

void ClockWidget::paintZones(QPainter& p, const QRect& area, const QStringList& zones, const QDateTime& now) const
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    int y = area.top();
    for (const QString& id : zones) {
        const QTimeZone tz(Cities::zoneOf(id).toUtf8());
        const QRect r(area.left(), y, area.width(), ZoneRowH);
        if (!tz.isValid() || r.bottom() > area.bottom())
            break;
        y += ZoneRowH;
        const QString time = now.toTimeZone(tz).time().toString(QStringLiteral("HH:mm")), name = cityName(id), note = shift(now, tz);
        p.setFont(sized(16, QFont::DemiBold));
        p.setPen(text);
        const int timeW = p.fontMetrics().horizontalAdvance(time);
        p.drawText(r, Qt::AlignRight | Qt::AlignVCenter, time);
        const int room = r.width() - timeW - 8;
        const QFontMetrics nameFm(sized(13)), noteFm(sized(11));
        const bool withNote = !note.isEmpty() && nameFm.horizontalAdvance(name) + noteFm.horizontalAdvance(note) + 8 <= room;
        p.setPen(sub);
        if (withNote) {
            p.setFont(sized(11));
            p.drawText(r.adjusted(0, 0, -timeW - 8, 0), Qt::AlignRight | Qt::AlignVCenter, note);
        }
        p.setFont(sized(13));
        p.drawText(QRect(r.left(), r.top(), room, r.height()), Qt::AlignLeft | Qt::AlignVCenter, nameFm.elidedText(name, Qt::ElideRight, room));
    }
}

// Дела пишет панель, другой процесс: раз в секунду сверяем время файла, читаем только изменившийся
void ClockWidget::reloadPlans()
{
    if (m_planDemo)
        return;
    if (const QDateTime at = QFileInfo(Config::instance().filePath()).lastModified(); at != m_scenesAt || !at.isValid()) {
        m_scenesAt = at;
        m_sceneNames.clear();
        for (const Item& s : Scenes::all())
            m_sceneNames << s.name;
    }
    const QDateTime at = QFileInfo(Plans::path()).lastModified();
    if (at == m_plansAt)
        return;
    m_plansAt = at;
    m_plans = at.isValid() ? Plans::load() : Plans::Data();
}

void ClockWidget::setDemoPlans(const Plans::Data& d)
{
    m_planDemo = true;
    m_plans = d;
    update();
}

QList<ClockWidget::Line> ClockWidget::lines(const QDate& day) const
{
    QList<Line> out;
    for (const CalendarFeed::Meeting& m : CalendarFeed::onDay(m_meetings, day))
        out.append({{}, m.title, m.start.time(), false, m.join});
    for (const Plans::Row& r : Plans::onDay(m_plans, day)) {
        QString text = r.text;
        bool repeat = false;
        for (const Plans::Item& it : m_plans.items)
            if (it.id == r.id) {
                repeat = it.repeat != Plans::Repeat::None;
                if (it.target.empty())
                    continue;
                const bool lost = !m_planDemo && it.target == Scenes::target(Item{it.target.name}) && !m_sceneNames.contains(it.target.name);
                text += QStringLiteral(" → ") + (lost ? TXT("сцена удалена") : PlanOpen::title(it.target));   // что откроется
            }
        out.append({r.id, text, r.time, r.done, {}, repeat});
    }
    std::stable_sort(out.begin(), out.end(), [](const Line& a, const Line& b) {
        if (a.time.isValid() != b.time.isValid())
            return a.time.isValid();
        return a.time.isValid() && a.time < b.time;
    });
    std::stable_partition(out.begin(), out.end(), [](const Line& r) { return !r.done; });   // сделанные — в конец
    return out;
}

// Строки дня: щелчок отмечает дело сделанным, у встречи со ссылкой — подключает
void ClockWidget::paintLines(QPainter& p, const QRect& area, const QList<Line>& all, int from)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const int room = area.height() / PlanRowH;
    const bool cut = all.size() > room;
    // Под календарём все строки — делам (счётчик остальных стоит в заголовке); в открытом дне последняя — «и ещё N»
    m_fits = cut && m_dayView ? qMax(1, room - 1) : room;
    int y = area.top();
    const int end = qMin(int(all.size()), from + m_fits);
    for (int i = from; i < end; ++i, y += PlanRowH) {
        const Line& row = all[i];
        const QRect r(area.left(), y, area.width(), PlanRowH);
        if (m_dayView && i == m_sel) {   // выбрана стрелками
            QColor line = text;
            line.setAlphaF(0.45f);
            p.setPen(QPen(line, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(r).adjusted(-4.5, 1.5, 4.5, -1.5), 5, 5);
        }
        if (row.id.isEmpty()) {   // встреча: не отмечается, поэтому полоска вместо квадратика
            p.setPen(Qt::NoPen);
            p.setBrush(sub);
            p.drawRoundedRect(QRectF(r.left() + 6, r.center().y() - 6.5, 3, 14), 1.5, 1.5);
        } else {
            const QRectF box(r.left() + 0.75, r.center().y() - 6.25, 13.5, 13.5);
            p.setPen(row.done ? Qt::NoPen : QPen(sub, 1.5));
            p.setBrush(row.done ? QBrush(sub) : Qt::NoBrush);
            p.drawRoundedRect(box, 3, 3);
            if (row.done) {
                p.setPen(QPen(Theme::Light ? Qt::white : QColor(20, 20, 24), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.setBrush(Qt::NoBrush);
                p.drawPolyline(QPolygonF({box.topLeft() + QPointF(3.4, 7), box.topLeft() + QPointF(5.9, 9.4), box.topLeft() + QPointF(10.2, 4.4)}));
            }
        }
        int right = 0;
        if (row.time.isValid()) {
            p.setFont(sized(12));
            p.setPen(sub);
            const QString t = (row.repeat ? QStringLiteral("↻ ") : QString()) + row.time.toString(QStringLiteral("H:mm"));
            right = p.fontMetrics().horizontalAdvance(t) + 8;
            p.drawText(r, Qt::AlignRight | Qt::AlignVCenter, t);
        }
        QFont f = sized(13, !row.id.isEmpty() && row.id == m_fresh ? QFont::DemiBold : QFont::Normal);
        f.setStrikeOut(row.done);
        p.setFont(f);
        p.setPen(row.done ? sub : text);
        const QRect tr = r.adjusted(24, 0, -right, 0);
        p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(row.text, Qt::ElideRight, tr.width()));
        m_planRects.append({r, row});
    }
    if (cut && m_dayView && room > 1) {
        m_moreRect = QRect(area.left(), y, area.width(), PlanRowH);
        p.setFont(sized(12));
        p.setPen(sub);
        const int rest = int(all.size()) - end;
        p.drawText(m_moreRect.adjusted(24, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, (from > 0 ? QStringLiteral("↑ %1 · ").arg(from) : QString()) + (rest > 0 ? TXT("и ещё %1").arg(rest) : TXT("К началу")));
    }
}

// Под календарём: название дня, «+», а если есть место — и сами дела
void ClockWidget::paintPlans(QPainter& p, const QRect& area, const QDate& day, const QDate& today)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    QList<Line> all = lines(day);
    const auto fresh = std::find_if(all.begin(), all.end(), [this](const Line& l) { return !l.id.isEmpty() && l.id == m_fresh && !l.done; });
    const bool hasFresh = fresh != all.end();
    if (hasFresh)
        std::rotate(all.begin(), fresh, fresh + 1);   // новое — первым: не прячется за счётчиком
    const bool list = area.height() >= 2 * PlanRowH;
    const int rest = list ? int(all.size()) - (area.height() / PlanRowH - 1) : 0;
    m_headRect = QRect(area.left(), area.top(), area.width(), PlanRowH);
    m_addRect = QRect(area.right() + 1 - 26, area.top(), 26, PlanRowH);
    p.setPen(QPen(text, 1.5, Qt::SolidLine, Qt::RoundCap));
    const QPointF c = QRectF(m_addRect).center() + QPointF(5, 0);
    p.drawLine(c - QPointF(5, 0), c + QPointF(5, 0));
    p.drawLine(c - QPointF(0, 5), c + QPointF(0, 5));

    const QRect head = m_headRect.adjusted(0, 0, -30, 0);
    p.setFont(sized(13, QFont::DemiBold));
    const QString name = day == today ? TXT("Сегодня") : Lang::locale().toString(day, QStringLiteral("d MMMM"));
    p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, name);
    const QRect side = head.adjusted(p.fontMetrics().horizontalAdvance(name) + 12, 0, 0, 0);
    p.setFont(sized(12, m_removed.isEmpty() ? QFont::Normal : QFont::DemiBold));
    QString note;
    if (!m_removed.isEmpty()) {
        note = TXT("Вернуть");
        m_undoRect = side;
    } else if (all.isEmpty())
        note = TXT("Нет дел");
    else if (!list) {   // места на список нет: одно дело — строкой, несколько — числом (только что записанное — само)
        const Line& l = all.first();
        note = all.size() > 1 && !hasFresh ? TXT("Дел: %1").arg(all.size())
                                           : (l.time.isValid() ? l.time.toString(QStringLiteral("H:mm ")) : QString()) + l.text;
    } else if (rest > 0) {
        note = TXT("и ещё %1").arg(rest);
        m_moreRect = side;
    }
    p.setPen(m_removed.isEmpty() ? sub : text);
    p.drawText(side, Qt::AlignRight | Qt::AlignVCenter, p.fontMetrics().elidedText(note, Qt::ElideRight, side.width()));
    if (list && !all.isEmpty())
        paintLines(p, area.adjusted(0, PlanRowH, 0, 0), all, 0);
}

// Открытый день: дела вместо календаря, внизу поле ввода
void ClockWidget::paintDay(QPainter& p, const QRect& area, const QDate& today)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QDate day = m_picked.isValid() ? m_picked : today;
    m_backRect = QRect(area.left(), area.top(), 28, 24);
    p.setFont(sized(15, QFont::DemiBold));
    p.setPen(sub);
    p.drawText(m_backRect, Qt::AlignCenter, QStringLiteral("‹"));
    QString name = day == today ? TXT("Сегодня") + Lang::locale().toString(day, QStringLiteral(", d MMMM")) : Lang::locale().toString(day, day.year() == today.year() ? QStringLiteral("dddd, d MMMM") : QStringLiteral("ddd, d MMMM yyyy"));
    name[0] = name[0].toUpper();
    p.setFont(sized(14, QFont::DemiBold));
    p.setPen(text);
    m_titleRect = area.adjusted(28, 0, -28, 0);
    m_titleRect.setHeight(24);
    p.drawText(m_titleRect, Qt::AlignCenter, p.fontMetrics().elidedText(name, Qt::ElideRight, m_titleRect.width()));

    const QList<Line> all = lines(day);
    const QRect list(area.left(), area.top() + 30, area.width(), area.height() - 30 - InputH - NoteH - 4);
    m_from = qBound(0, m_from, qMax(0, int(all.size()) - 1));
    m_sel = qMin(m_sel, int(all.size()) - 1);
    if (const int room = list.height() / PlanRowH, fits = all.size() > room ? qMax(1, room - 1) : room; m_sel >= 0)   // выбранная всегда видна
        m_from = qBound(qMax(0, m_sel - fits + 1), m_from, m_sel);
    if (std::exchange(m_reveal, false) && m_sel < 0)   // только что записанное — на виду
        for (int i = 0, fits = qMax(1, list.height() / PlanRowH - (all.size() > list.height() / PlanRowH)); i < all.size(); ++i)
            if (all[i].id == m_fresh)
                m_from = qBound(qMax(0, i - fits + 1), m_from, i);
    if (all.isEmpty()) {
        p.setFont(sized(12));
        p.setPen(sub);
        p.drawText(list, Qt::AlignCenter, TXT("Нет дел"));
    } else
        paintLines(p, list, all, m_from);

    // Под полем: что получится из написанного, ошибка или «Вернуть» удалённое
    const QRect note(area.left(), area.bottom() + 1 - NoteH, area.width(), NoteH);
    QString s = m_note;
    if (s.isEmpty() && !m_input->text().trimmed().isEmpty())
        s = Plans::hint(Plans::parse(m_input->text(), day, QDateTime::currentDateTime()), QDateTime::currentDateTime());
    else if (s.isEmpty() && !m_removed.isEmpty()) {
        s = TXT("Удалено. Вернуть");
        m_undoRect = note;
    }
    p.setFont(sized(11, m_undoRect.isEmpty() ? QFont::Normal : QFont::DemiBold));
    p.setPen(m_undoRect.isEmpty() ? sub : text);
    p.drawText(note, Qt::AlignLeft | Qt::AlignBottom, p.fontMetrics().elidedText(s, Qt::ElideRight, note.width()));
}

void ClockWidget::openDay(const QDate& day, bool write)
{
    const bool same = m_dayView && day == (m_picked.isValid() ? m_picked : QDate::currentDate());
    m_picked = day == QDate::currentDate() ? QDate() : day;
    m_dayView = true;
    m_sel = -1;
    if (!same) {
        m_from = 0;
        m_editId.clear();
        m_input->clear();
    }
    m_input->setStyleSheet(QStringLiteral("QLineEdit{color:%1;background:%2;border:none;border-radius:6px;padding:4px 6px;selection-background-color:%3;}")
                               .arg(Theme::TextColor.css(), Theme::TileBg.css(), Theme::Accent.css()));
    m_input->setFont(sized(12));
    placeInput();
    m_input->show();
    if (write)
        beginInput();
    update();
}

bool ClockWidget::enterKeys()
{
    if (isFolded() || m_calRect.isEmpty())
        return false;
    openDay(m_picked.isValid() ? m_picked : QDate::currentDate(), true);
    return true;
}

// PgUp и PgDn листают дни, стрелки ходят по делам: Enter отмечает, F2 правит, Delete убирает
bool ClockWidget::dayKey(int key)
{
    const QDate day = m_picked.isValid() ? m_picked : QDate::currentDate();
    if (key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
        if (!m_input->text().isEmpty())
            return false;   // недописанное не теряем
        const QDate to = day.addDays(key == Qt::Key_PageUp ? -1 : 1);
        openDay(to, true);
        const QDate now = QDate::currentDate();
        m_monthShift = (to.year() - now.year()) * 12 + to.month() - now.month();
        return true;
    }
    const QList<Line> all = lines(day);
    if (key == Qt::Key_Up || key == Qt::Key_Down) {
        if (!m_input->text().isEmpty())
            return false;
        const int n = int(all.size()), step = key == Qt::Key_Down ? 1 : -1;
        m_sel = m_sel < 0 ? (step > 0 ? (n ? 0 : -1) : n - 1) : m_sel + step >= n ? -1 : m_sel + step;   // за краем списка — снова поле
        update();
        return true;
    }
    if (m_sel < 0 || m_sel >= all.size())
        return false;
    const Line row = all[m_sel];
    if (row.id.isEmpty() || m_planDemo)   // встреча из чужого календаря
        return key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_F2 || key == Qt::Key_Delete;
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter: {
        Plans::setDone(row.id, day, !row.done, &m_plans);
        const QList<Line> now = lines(day);   // сделанное уходит вниз — выбор идёт за ним
        for (int i = 0; i < now.size(); ++i)
            if (now[i].id == row.id)
                m_sel = i;
        update();
        return true;
    }
    case Qt::Key_F2:
        startEdit(row.id);
        return true;
    case Qt::Key_Delete:
        removePlan(row.id);
        return true;
    }
    return false;
}

void ClockWidget::closeDay()
{
    m_sel = -1;
    endInput(true);
    m_dayView = false;
    m_editId.clear();
    m_note.clear();
    m_input->clear();
    m_input->hide();
    update();
}

void ClockWidget::placeInput()
{
    m_input->setGeometry(m_calRect.left(), m_calRect.bottom() + 1 - NoteH - InputH, m_calRect.width(), InputH);
}

QDate ClockWidget::dayAt(const QPoint& pt) const
{
    if (!m_gridRect.contains(pt))
        return {};
    const int cell = (pt.y() - m_gridRect.top()) / (m_gridRect.height() / 6) * 7 + (pt.x() - m_gridRect.left()) / (m_gridRect.width() / 7);
    const int d = cell - (m_gridFirst.dayOfWeek() - 1);
    return d >= 0 && d < m_gridFirst.daysInMonth() ? m_gridFirst.addDays(d) : QDate();
}

void ClockWidget::startEdit(const QString& id)
{
    for (const Plans::Item& it : std::as_const(m_plans.items))
        if (it.id == id) {
            openDay(m_picked.isValid() ? m_picked : QDate::currentDate(), true);
            m_editId = id;
            m_input->setText(Plans::editLine(it));
            m_input->selectAll();
            return;
        }
}

bool ClockWidget::submit()
{
    const QDate day = m_picked.isValid() ? m_picked : QDate::currentDate();
    const QDateTime now = QDateTime::currentDateTime();
    Plans::Parsed p = Plans::parse(m_input->text(), day, now);
    if (!p.ok() || m_planDemo) {
        m_note = p.ok() ? QString() : TXT("Напишите, что сделать");
        update();
        return false;
    }
    QStringList had;
    for (const Plans::Item& it : std::as_const(m_plans.items))
        had << it.id;
    p.times = 1;
    p.every = m_plans.lastEvery;
    if (!m_editId.isEmpty())
        for (const Plans::Item& it : std::as_const(m_plans.items))
            if (it.id == m_editId) {   // чего в строке не видно (сколько раз напомнить, что открыть), остаётся
                p.times = it.times;
                p.every = it.every;
                p.desk = it.desk && !p.time.isValid();
                p.target = it.target;
            }
    if (!(m_editId.isEmpty() ? Plans::add(p, now, &m_plans) : Plans::change(m_editId, p, now, &m_plans))) {
        // Правка ничего не поменяла — это не ошибка
        if (m_editId.isEmpty() || !m_plans.ok) {
            m_note = TXT("Не удалось сохранить");
            update();
            return false;
        }
    }
    m_fresh = m_editId;
    for (const Plans::Item& it : std::as_const(m_plans.items))
        if (m_fresh.isEmpty() && !had.contains(it.id))
            m_fresh = it.id;
    m_reveal = true;
    m_editId.clear();
    m_input->clear();
    m_removed.clear();
    // «завтра 9:30 …»: день остаётся открытым, следующие дела — снова в него; куда легло это, говорит строка под полем
    if (p.day != day && p.repeat == Plans::Repeat::None)
        m_note = TXT("Записано: %1").arg(Lang::locale().toString(p.day, QStringLiteral("dddd, d MMMM")));
    update();
    return true;
}

void ClockWidget::removePlan(const QString& id)
{
    m_removed.clear();
    if (!m_planDemo && Plans::remove(id, m_removed, &m_plans))
        m_undo.start();
    if (m_editId == id) {
        m_editId.clear();
        m_input->clear();
    }
    update();
}

void ClockWidget::undoRemove()
{
    if (Plans::restore(m_removed, &m_plans))
        m_removed.clear();
    m_undo.stop();
    update();
}

// ---- клавиатура в безфокусном окне (как в WeatherWidget) ----

void ClockWidget::beginInput()
{
    if (!m_typing) {
        QWindow* w = isDocked() ? nullptr : windowHandle();
        if (!w && !isDocked())
            return;
        m_typing = true;
        emit busyChanged(true);
        if (w) {
            w->setFlag(Qt::WindowDoesNotAcceptFocus, false);
            w->requestActivate();
        }
    }
    m_input->setFocus(Qt::MouseFocusReason);
}

void ClockWidget::endInput(bool giveBackToMenu)
{
    if (!m_typing)
        return;
    m_typing = false;
    m_input->clearFocus();
    if (QWindow* w = isDocked() ? nullptr : windowHandle())
        w->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    if (giveBackToMenu && parentWidget() && !isDocked())
        if (QWindow* mw = parentWidget()->window()->windowHandle())
            mw->requestActivate();
    emit busyChanged(false);
}

bool ClockWidget::event(QEvent* e)
{
    if (e->type() == QEvent::WindowDeactivate)
        endInput(false);
    if (e->type() == QEvent::ToolTip) {   // длинное дело — целиком
        const auto* he = static_cast<QHelpEvent*>(e);
        for (const auto& [rect, line] : std::as_const(m_planRects))
            if (rect.contains(he->pos()) && QFontMetrics(sized(13)).horizontalAdvance(line.text) > rect.width() - 64) {
                QToolTip::showText(he->globalPos(), line.text.toHtmlEscaped(), this);
                return true;
            }
        if (m_dateRect.contains(he->pos()) || (m_peek && !m_dayView && m_titleRect.contains(he->pos()))) {
            QToolTip::showText(he->globalPos(), m_peek ? TXT("Вернуться к часам") : TXT("Показать месяц"), this);
            return true;
        }
        QToolTip::hideText();
    }
    return WidgetBase::event(e);
}

bool ClockWidget::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_input) {
        if (e->type() == QEvent::MouseButtonPress)
            beginInput();
        else if (e->type() == QEvent::FocusOut && isDocked())
            endInput(false);
        else if (e->type() == QEvent::KeyPress && dayKey(static_cast<QKeyEvent*>(e)->key()))
            return true;
        else if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            if (m_input->text().isEmpty())
                closeDay();
            else {
                m_editId.clear();
                m_input->clear();
            }
            return true;
        }
    }
    return WidgetBase::eventFilter(o, e);
}

// ---- встречи из календаря по ссылке (та же настройка, что у панели) ----

void ClockWidget::settingsReloaded()
{
    loadMeetings();
    update();
}

void ClockWidget::loadMeetings()
{
    if (m_planDemo)
        return;
    const QString sealed = Settings::get().calendarLink;
    if (sealed != m_meetSealed) {
        m_meetSealed = sealed;
        ++m_meetSerial;   // ответ на прежнюю ссылку больше не нужен
        m_meetings.clear();
        m_meetNext = 0;
    }
    const QDateTime now = QDateTime::currentDateTime();
    if (sealed.isEmpty() || !isVisible() || now.toMSecsSinceEpoch() < m_meetNext)
        return;
    m_meetNext = now.toMSecsSinceEpoch() + MeetRetryMs;
    const QString link = CalendarFeed::open(sealed);
    if (link.isEmpty())
        return;
    const auto read = [link, now] {
        const auto [from, to] = CalendarFeed::range(now);
        CalendarFeed::Result r = CalendarFeed::fetch(link, from, to);
        CalendarFeed::trim(r.meetings, now);
        return r;
    };
    SysControl::runAsync<CalendarFeed::Result>(this, read, [this, serial = m_meetSerial](CalendarFeed::Result r) {
        if (serial != m_meetSerial || r.error != CalendarFeed::Error::None)
            return;   // нет связи — живём с прежним списком, повтор через MeetRetryMs
        m_meetings = r.meetings;
        m_meetNext = QDateTime::currentMSecsSinceEpoch() + MeetPollMs;
        update();
    });
}

void ClockWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    m_monthShift = 0;
    m_picked = QDate();
    reloadPlans();
    loadMeetings();
    if (!isFolded())
        m_timer.start();
}

void ClockWidget::hideEvent(QHideEvent* e)
{
    m_timer.stop();
    closeDay();   // меню закрыли — в следующий раз снова месяц
    m_fresh.clear();
    m_peek = false;
    WidgetBase::hideEvent(e);
}

void ClockWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::TextAntialiasing);
    const QLocale loc = Lang::locale();
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const QDateTime now = QDateTime::currentDateTime();
    const QRect all = body();
    QRect box = all.adjusted(Pad, all.top() ? 6 : Pad, -Pad, -Pad);
    // Узкая и невысокая: часы мелко, зато месяц и строка дел помещаются
    const bool tight = box.width() >= 150 && box.width() < 380 && all.height() < HeaderH + CalH + PlanRowH + 2 + 2 * Pad
                       && box.height() >= TightH + CalH;
    const bool compact = !tight && all.height() < HeaderH + CalH + 2 * Pad;
    const QStringList zones = Settings::get().clockZones;
    const int zoneN = int(zones.size());
    // Низкий и широкий: города — колонкой справа от времени
    // Широкий и не самый низкий (например, 8×6 среди плиток): месяц — справа от времени
    const bool wideCal = compact && box.width() >= 380 && box.height() >= CalH + 2;
    QRect calBox;
    if (wideCal) {
        const int colW = qBound(196, box.width() * 54 / 100, 300);
        calBox = QRect(box.right() + 1 - colW, box.top(), colW, box.height());
        box.setWidth(box.width() - colW - Pad);
    }
    // Месяцу не хватило места рядом с часами: по щелчку на дате он встаёт вместо них
    const bool canPeek = compact && !wideCal && box.height() >= 28 + 7 * 18;   // строки месяца — не ниже 18
    const bool peek = canPeek && m_peek;
    const bool side = compact && !peek && !wideCal && width() >= 440 && zoneN > 0;
    if (side) {
        const int colW = qMin(220, box.width() / 2);
        const int rows = qMin(zoneN, box.height() / ZoneRowH);
        paintZones(p, QRect(box.right() + 1 - colW, box.top() + (box.height() - rows * ZoneRowH) / 2, colW, rows * ZoneRowH), zones, now);
        box.setWidth(box.width() - colW - Pad);
    }

    m_prevRect = m_nextRect = m_titleRect = m_gridRect = QRect();
    m_backRect = m_addRect = m_headRect = m_undoRect = m_moreRect = m_dateRect = QRect();
    m_planRects.clear();

    p.save();
    if (peek)
        p.setOpacity(0);   // вместо часов раскрыт месяц
    // Время
    // Блок «время + дата» в компактном виде занимает 42 px под датой; время берёт остальное (шрифт ≈ 1,33 высоты)
    const int timePx = tight ? 30 : compact ? qBound(24, (box.height() - 42) * 3 / 4, 56) : 48;
    const QString hm = now.time().toString(QStringLiteral("HH:mm"));
    const QString ss = now.time().toString(QStringLiteral(":ss"));
    QFont tf = sized(timePx, QFont::DemiBold);
    QFont sf = sized(timePx * 40 / 100);
    const QFontMetrics tfm(tf), sfm(sf);
    // Фиксированная ширина по самой широкой цифре — блок не «дёргается» при смене цифр
    int digW = 0, sDigW = 0;
    for (QChar ch = u'0'; ch <= u'9'; ch = QChar(ch.unicode() + 1)) {
        digW = qMax(digW, tfm.horizontalAdvance(ch));
        sDigW = qMax(sDigW, sfm.horizontalAdvance(ch));
    }
    const int hmW = 4 * digW + tfm.horizontalAdvance(QLatin1Char(':'));
    const int ssW = 2 * sDigW + sfm.horizontalAdvance(QLatin1Char(':'));
    const int timeH = tfm.height();
    const int gap = 5;
    const bool withSec = hmW + gap + ssW <= box.width();
    // Низкий, но не совсем: под датой — сколько городов влезет
    const int under = compact && !side ? qBound(0, (box.height() - timeH - 42 - 10) / ZoneRowH, zoneN) : 0;
    const int underH = under ? under * ZoneRowH + 10 : 0;
    const int topY = compact ? box.top() + qMax(0, (box.height() - timeH - 42 - underH) / 2) : box.top();   // в компактном виде — по центру
    const int x0 = box.left() + qMax(0, (box.width() - hmW - (withSec ? ssW + gap : 0)) / 2);
    const int baseY = topY + tfm.ascent();   // общая базовая линия
    p.setFont(tf);
    p.setPen(text);
    // Часы прижаты вправо внутри фиксированной ширины — зазор до секунд постоянный
    p.drawText(QPoint(x0 + hmW - tfm.horizontalAdvance(hm), baseY), hm);
    if (withSec) {
        p.setFont(sf);
        p.setPen(sub);
        p.drawText(QPoint(x0 + hmW + gap, baseY), ss);
    }

    // Дата и день недели
    const int dateTop = topY + timeH;
    p.setFont(sized(tight ? 13 : 15, QFont::DemiBold));
    p.setPen(text);
    QString weekday = loc.dayName(now.date().dayOfWeek(), QLocale::LongFormat);
    if (!weekday.isEmpty())
        weekday[0] = weekday[0].toUpper();
    const QRect wdR(box.left(), dateTop, box.width(), 22);
    if (tight) {
        p.setFont(sized(13));
        p.setPen(sub);
        const QString line = weekday + loc.toString(now.date(), QStringLiteral(", d MMMM"));
        p.drawText(wdR, Qt::AlignCenter, p.fontMetrics().elidedText(line, Qt::ElideRight, wdR.width()));
    } else
        p.drawText(wdR, Qt::AlignHCenter | Qt::AlignVCenter, p.fontMetrics().elidedText(weekday, Qt::ElideRight, wdR.width()));
    p.setFont(sized(13));
    p.setPen(sub);
    const QRect dR(box.left(), dateTop + 22, box.width(), 20);
    if (!tight)
        p.drawText(dR, Qt::AlignHCenter | Qt::AlignVCenter,
               p.fontMetrics().elidedText(loc.toString(now.date(), QStringLiteral("d MMMM yyyy")), Qt::ElideRight, dR.width()));
    p.restore();

    const auto divider = [&](int y) {
        p.setPen(QPen(sub, 1));
        p.setOpacity(0.35);
        p.drawLine(box.left(), y, box.right(), y);
        p.setOpacity(1.0);
    };
    if (compact && !peek) {
        if (canPeek)
            m_dateRect = QRect(x0, topY, qMin(box.width(), hmW + ssW + gap), timeH + 42);
        if (under) {
            const int zy = dateTop + 42 + 10;
            divider(zy - 5);
            paintZones(p, QRect(box.left(), zy, box.width(), under * ZoneRowH), zones, now);
        }
        if (!wideCal) {
            if (m_dayView)   // карточку сжали: дню больше негде быть
                QMetaObject::invokeMethod(this, &ClockWidget::closeDay, Qt::QueuedConnection);
            return;
        }
        box = calBox;
    }
    const int calZones = wideCal ? 0 : zoneN;   // города уже под временем

    // Календарь
    const QDate today = now.date();
    const QDate first = QDate(today.year(), today.month(), 1).addMonths(m_monthShift);
    const int top = box.top() + (wideCal || peek ? 0 : tight ? TightH : HeaderH);
    const QRect cal(box.left(), top, box.width(), box.bottom() + 1 - top);
    if (cal != m_calRect) {
        m_calRect = cal;
        if (m_dayView)
            QMetaObject::invokeMethod(this, &ClockWidget::placeInput, Qt::QueuedConnection);
    }
    if (m_dayView) {
        paintDay(p, cal, today);
        return;
    }
    if (m_input->isVisible())   // развернули из значка: поле закрытого дня показывать нельзя
        QMetaObject::invokeMethod(this, [this] { if (!m_dayView) m_input->hide(); }, Qt::QueuedConnection);
    const int arrowW = 28;
    m_prevRect = QRect(box.left(), top, arrowW, 24);
    m_nextRect = QRect(box.right() - arrowW + 1, top, arrowW, 24);
    m_titleRect = QRect(m_prevRect.right() + 1, top, box.width() - 2 * arrowW, 24);

    p.setFont(sized(15, QFont::DemiBold));
    p.setPen(sub);
    p.drawText(m_prevRect, Qt::AlignCenter, QStringLiteral("‹"));
    p.drawText(m_nextRect, Qt::AlignCenter, QStringLiteral("›"));
    p.setFont(sized(14, QFont::DemiBold));
    p.setPen(text);
    QString title = loc.standaloneMonthName(first.month()) + QLatin1Char(' ') + QString::number(first.year());   // «Декабрь», а не «Декабря»
    if (!title.isEmpty())
        title[0] = title[0].toUpper();
    p.drawText(m_titleRect, Qt::AlignCenter, title);

    const int colW = box.width() / 7;
    const int gridW = colW * 7;
    const int gx = box.left() + (box.width() - gridW) / 2;
    // Высокая карточка: место сначала городам и делам, остаток — чуть просторнее строкам календаря
    const int spare = box.bottom() + 1 - (top + 28 + 7 * 24 + 10) - calZones * ZoneRowH - 4 * PlanRowH;
    const int weeks = (first.dayOfWeek() - 1 + first.daysInMonth() + 6) / 7;   // пустая шестая неделя отдаёт место делам
    const int rowH = peek ? qBound(18, (box.height() - 28) / (1 + weeks), 24) : 24 + qBound(0, spare / 7, 10);
    int y = top + 28;
    p.setFont(sized(12));
    p.setPen(sub);
    for (int c = 0; c < 7; ++c)
        p.drawText(QRect(gx + c * colW, y, colW, rowH), Qt::AlignCenter, loc.dayName(c + 1, QLocale::ShortFormat).left(2));
    y += rowH;

    const int offset = first.dayOfWeek() - 1;   // неделя с понедельника
    p.setFont(sized(13));
    const QHash<QDate, Plans::Marks> marks = Plans::marks(m_plans, first, first.addMonths(1).addDays(-1));
    QHash<QDate, int> meets;
    for (const CalendarFeed::Meeting& m : std::as_const(m_meetings))
        ++meets[m.start.date()];
    const qreal shapeR = qMin<qreal>(Theme::Radius, 8);
    for (int d = 0; d < first.daysInMonth(); ++d) {
        const int cell = offset + d;
        const QRect r(gx + (cell % 7) * colW, y + (cell / 7) * rowH, colW, rowH);
        const QDate day = first.addDays(d);
        const bool isToday = day == today;
        const QRectF plate(r.center().x() + 0.5 - qMin(colW - 4, 34) / 2.0, r.top() + 1, qMin(colW - 4, 34), rowH - 2);
        // Вид тот же, что у календаря панели: сегодня — заливка, день с делами — чёрточки, выбранный — рамка
        if (isToday) {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::controlFill());
            p.drawRoundedRect(plate, shapeR, shapeR);
        } else if (day == m_picked) {
            QColor line = text;
            line.setAlphaF(0.45f);
            p.setPen(QPen(line, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(plate.adjusted(0.5, 0.5, -0.5, -0.5), shapeR, shapeR);
        }
        Plans::Marks mk = marks.value(day);
        mk.timed += meets.value(day);
        const int timed = qMin(3, mk.timed), n = timed + qMin(3 - timed, mk.plain);
        const QColor num = isToday ? Theme::onControl() : text;
        p.setPen(num);
        p.drawText(n ? r.adjusted(0, -3, 0, isToday ? -5 : -3) : r, Qt::AlignCenter, QString::number(d + 1));
        // На плашке «сегодня» метки уже и выше: у скруглённого края они обрезались
        const qreal mw = isToday ? 4 : 5, lift = isToday ? 5 : 4;
        qreal x = plate.center().x() - (n * mw + (n - 1) * 2) / 2.0;
        for (int i = 0; i < n; ++i, x += mw + 2) {
            QColor c = num;
            c.setAlphaF(i < timed ? 1.0f : 0.45f);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(x, plate.bottom() - lift, mw, 2), 1, 1);
        }
    }
    m_gridRect = QRect(gx, y, gridW, 6 * rowH);
    m_gridFirst = first;

    // Под календарём: города, а в оставшемся месте над ними — дела выбранного дня (сами по себе — сегодняшние)
    int zy = top + 28 + rowH + weeks * rowH + 10;
    const int bottom = box.bottom() + 1;
    int fit = qBound(0, (bottom - zy) / ZoneRowH, calZones);
    // Дела нужнее городов: есть что показать — под названием дня остаётся строка и самому делу
    const int need = lines(m_picked.isValid() ? m_picked : today).isEmpty() ? PlanRowH : 2 * PlanRowH;
    while (fit && bottom - zy - fit * ZoneRowH - 10 < need)
        --fit;
    const int left = bottom - zy - (fit ? fit * ZoneRowH + 10 : 0);
    if (left >= PlanRowH) {
        const QDate day = m_picked.isValid() ? m_picked : today;
        const int h = qMin(left / PlanRowH, 1 + int(lines(day).size())) * PlanRowH;
        divider(zy - 5);
        paintPlans(p, QRect(box.left(), zy, box.width(), h), day, today);
        zy += h + 10;
    }
    if (fit == 0)
        return;
    divider(zy - 5);
    paintZones(p, QRect(box.left(), zy, box.width(), fit * ZoneRowH), zones, now);
}

void ClockWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) {
        const QPoint pt = e->position().toPoint();
        m_pressId.clear();
        if (m_prevRect.contains(pt)) {
            --m_monthShift;
            update();
            return;
        }
        if (m_nextRect.contains(pt)) {
            ++m_monthShift;
            update();
            return;
        }
        if (m_dateRect.contains(pt)) {   // низкая карточка: раскрыть месяц
            m_peek = true;
            update();
            return;
        }
        if (m_titleRect.contains(pt)) {   // клик по названию месяца — вернуться к текущему, с текущего раскрытого — к часам
            if (m_peek && !m_dayView && !m_monthShift && !m_picked.isValid())
                m_peek = false;
            m_monthShift = 0;
            m_picked = QDate();
            update();
            return;
        }
        const QDate day = m_picked.isValid() ? m_picked : QDate::currentDate();
        if (m_backRect.contains(pt)) {
            closeDay();
            return;
        }
        if (m_undoRect.contains(pt)) {
            undoRemove();
            return;
        }
        if (m_addRect.contains(pt)) {
            openDay(day, true);
            return;
        }
        if (m_moreRect.contains(pt)) {
            const int next = m_from + m_fits;
            if (!m_dayView)
                openDay(day, false);
            else {
                m_from = next < lines(day).size() ? next : 0;
                update();
            }
            return;
        }
        for (const auto& [rect, line] : QList(m_planRects))
            if (rect.contains(pt)) {
                if (!line.id.isEmpty()) {
                    m_pressId = line.id;
                    m_pressDone = line.done;
                    if (!m_planDemo)
                        Plans::setDone(line.id, day, !line.done, &m_plans);
                } else if (!CalendarFeed::joinLink(line.join.toString(QUrl::FullyEncoded)).isEmpty())   // та же проверка, что у панели
                    QDesktopServices::openUrl(line.join);
                update();
                return;
            }
        if (m_headRect.contains(pt)) {
            openDay(day, true);
            return;
        }
        if (const QDate hit = dayAt(pt); hit.isValid()) {
            const bool room = m_calRect.bottom() - m_gridRect.bottom() >= 4 * PlanRowH;
            if (room) {
                m_picked = hit == m_picked || hit == QDate::currentDate() ? QDate() : hit;   // второй щелчок — снова сегодня
                update();
            } else
                openDay(hit, true);   // день открыт — набранное сразу в него, а не в поиск меню
            return;
        }
    }
    WidgetBase::mousePressEvent(e);   // остальное — перетаскивание панели
}

// Двойной щелчок по дню — сразу писать
void ClockWidget::mouseDoubleClickEvent(QMouseEvent* e)
{
    const QPoint pt = e->position().toPoint();
    if (e->button() == Qt::LeftButton && !m_pressId.isEmpty() && !m_planDemo) {   // по делу — править; отметку первого щелчка снимаем
        const QString id = std::exchange(m_pressId, {});
        Plans::setDone(id, m_picked.isValid() ? m_picked : QDate::currentDate(), m_pressDone, &m_plans);
        startEdit(id);
        return;
    }
    if (e->button() == Qt::LeftButton && !m_dayView)
        if (const QDate day = dayAt(pt); day.isValid()) {
            openDay(day, true);
            return;
        }
    if (e->button() == Qt::LeftButton && m_dayView && m_calRect.contains(pt)) {
        const bool row = std::any_of(m_planRects.cbegin(), m_planRects.cend(), [&](const auto& r) { return r.first.contains(pt); });
        if (!row)   // второе нажатие по только что открытому дню
            beginInput();
        return;
    }
    WidgetBase::mouseDoubleClickEvent(e);
}

bool ClockWidget::wheelIsOwn(const QPoint& local) const
{
    return m_dayView && m_calRect.contains(local) && !m_moreRect.isEmpty();
}

void ClockWidget::wheelEvent(QWheelEvent* e)
{
    if (!wheelIsOwn(e->position().toPoint())) {
        WidgetBase::wheelEvent(e);
        return;
    }
    const int size = int(lines(m_picked.isValid() ? m_picked : QDate::currentDate()).size());
    m_from = qBound(0, m_from + (e->angleDelta().y() < 0 ? 1 : -1), qMax(0, size - m_fits));
    update();
    e->accept();
}

void ClockWidget::contextMenuEvent(QContextMenuEvent* e)
{
    for (const auto& [rect, line] : QList(m_planRects))
        if (rect.contains(e->pos()) && !line.id.isEmpty()) {
            QMenu menu(this);
            const QAction* change = menu.addAction(TXT("Изменить"));
            // Дело со временем может само открыть сцену
            QHash<const QAction*, Plans::Target> open;
            if (line.time.isValid()) {
                Plans::Target now;
                for (const Plans::Item& it : std::as_const(m_plans.items))
                    if (it.id == line.id)
                        now = it.target;
                const bool own = !now.empty() && now == Scenes::target(Item{now.name});   // уже со сценой: отвязать можно всегда
                if (const QList<Item> scenes = Scenes::all(); own || !scenes.isEmpty()) {
                    QMenu* sub = menu.addMenu(TXT("Открыть сцену"));
                    const auto add = [&](const QString& name, const Plans::Target& t) {
                        QAction* a = sub->addAction(QString(name).replace(QLatin1Char('&'), QStringLiteral("&&")));
                        a->setCheckable(true);
                        a->setChecked(t == now);
                        open.insert(a, t);
                    };
                    add(TXT("Не открывать"), {});
                    for (const Item& s : scenes)
                        add(s.name, Scenes::target(s));
                }
            }
            const QAction* del = menu.addAction(TXT("Удалить"));
            emit busyChanged(true);
            const QAction* chosen = menu.exec(e->globalPos());
            emit busyChanged(false);
            if (chosen && chosen == change)
                startEdit(line.id);
            else if (chosen && chosen == del)
                removePlan(line.id);
            else if (chosen && open.contains(chosen) && !m_planDemo) {
                Plans::setTarget(line.id, open.value(chosen), &m_plans);
                update();
            }
            e->accept();
            return;
        }
    WidgetBase::contextMenuEvent(e);
}

QString ClockWidget::foldTitle() const
{
    return TXT("Часы");
}

QString ClockWidget::foldSummary() const
{
    const QDateTime now = QDateTime::currentDateTime();
    return now.time().toString(QStringLiteral("HH:mm")) + QStringLiteral(" · ") + Lang::locale().toString(now.date(), QStringLiteral("d MMMM"));
}

RowInfo ClockWidget::rowInfo() const
{
    const QDateTime now = QDateTime::currentDateTime();
    RowInfo r;
    r.icon = false;
    r.cols = {{now.time().toString(QStringLiteral("HH:mm")), Lang::locale().toString(now.date(), QStringLiteral("ddd, d MMMM"))}};
    for (const QString& z : Settings::get().panelZones())   // те же города, что на панели
        if (const QTimeZone tz(z.section(QLatin1Char('|'), 0, 0).toUtf8()); tz.isValid() && r.cols.size() < 4)
            r.cols.append({now.toTimeZone(tz).toString(QStringLiteral("HH:mm")), cityName(z)});
    return r;
}

FoldInfo ClockWidget::foldInfo() const
{
    const QDateTime now = QDateTime::currentDateTime();
    FoldInfo i;
    i.value = now.time().toString(QStringLiteral("HH:mm"));
    i.sub = Lang::locale().toString(now.date(), QStringLiteral("d MMM")).remove(QLatin1Char('.'));
    i.tip = Lang::locale().toString(now.date(), QStringLiteral("dddd, d MMMM"));
    return i;
}

void ClockWidget::foldChanged(bool folded)
{
    if (folded)
        m_timer.stop();
    else if (isVisible())
        m_timer.start();
}

void ClockWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_timer.stop();
    else if (!isFolded())
    {
        update();
        m_timer.start();
    }
}
