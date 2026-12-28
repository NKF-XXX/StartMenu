// Панель: напоминания из календаря — островок «~plan» у часов и строки в «Ждёт вас»;
// дела, которые что-то открывают, — плашка вверху экрана (PlanPlate.h)
#include "TaskbarWindow.h"

#include "Lang.h"
#include "PanelText.h"
#include "Scenes.h"
#include "Settings.h"
#include "Shell.h"
#include "TaskbarModel.h"
#include "Theme.h"
#include "widgets/PathCheck.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>
#include <QScopeGuard>
#include <QScreen>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <climits>
#include <windows.h>
#include <shellapi.h>

namespace
{
constexpr char PlanId[] = "~plan", WaitId[] = "~wait";
constexpr int CellH = 40, CompactW = 32, BtnH = 28, TextMax = 190, NarrowText = 96;
constexpr int ReplyMs = 60000, LookMs = 60000, RetryMs = 5000; // ответа ждём минуту; будильник не спит дольше минуты (сон, перевод часов)
// Привлечь внимание: кадры не чаще 30 в секунду; OnceMs — одно посветление «Спокойно»; GlowCycles периодов — та же минута на ответ
constexpr int FrameMs = 33, GlowMs = 1600, GlowCycles = 38, OnceMs = 1800, PulseMs = 1600, PopMs = 560, DropArc = 16;
// Плашки: столбиком не больше PlateMax; BusyMs — как часто смотреть, кончился ли полный экран
constexpr int PlateTop = 14, PlateGap = 8, PlateMax = 3, BusyMs = 1000, SoonMs = 50000;

// Рядом с plans.json: всё, на что ещё не ответили, — переживает перезапуск меню
QString waitFile() { return QFileInfo(Plans::path()).absolutePath() + QStringLiteral("/plans-wait.json"); }

QString clockText(const QDateTime& at) { return Lang::locale().toString(at.time(), QStringLiteral("HH:mm")); }

QString whenText(const Plans::Due& d, const QDateTime& now)
{
    // У дела без времени день начинается в DeskHour: за полночь — ещё «сегодня»
    const QDate today = (d.plain ? now.addSecs(-Plans::DeskHour * 3600) : now).date();
    if (d.at.date() == today)
        return d.plain ? TXT("сегодня") : clockText(d.at);
    if (d.at.date() == today.addDays(-1))
        return d.plain ? TXT("вчера") : TXT("вчера, %1").arg(clockText(d.at));
    const QString day = Lang::locale().toString(d.at.date(), QStringLiteral("d MMMM"));
    return d.plain ? day : day + QStringLiteral(", ") + clockText(d.at);
}

// «2 из 3»; один раз и «пока не отвечу» — ничего
QString countText(const Plans::Due& d) { return d.of > 1 ? TXT("%1 из %2").arg(d.n).arg(d.of) : QString(); }

QString subText(const Plans::Due& d, const QDateTime& now)
{
    QString when = whenText(d, now);
    if (const QString n = countText(d); !n.isEmpty())
        when += QStringLiteral(", ") + n; // не « · »: в тесной строке списка остаётся всё после него
    return (d.missed ? TXT("Напоминание пропущено · %1") : TXT("Напоминание · %1")).arg(when);
}

// 0…1…0 за период
qreal breath(qint64 ms, int period) { return (1 - std::cos(2 * M_PI * static_cast<qreal>(ms) / period)) / 2; }

QString keyOf(const Plans::Due& d) { return QStringLiteral("plan:") + d.key(); }

bool dropKey(QList<Plans::Due>& list, const QString& key)
{
    return list.removeIf([&key](const Plans::Due& d) { return keyOf(d) == key; }) > 0;
}

void paintClock(QPainter& p, const QPointF& c, const QColor& ink)
{
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, 6.5, 6.5);
    p.drawLine(c, c + QPointF(0, -3.5));
    p.drawLine(c, c + QPointF(2.5, 0));
}
}

bool TaskbarWindow::planWanted() const { return m_plan.on && overlaysAllowed(); }

// ---------- будильник ----------

void TaskbarWindow::planTimers()
{
    if (m_plan.alarm)
        return;
    m_plan.alarm = new QTimer(this);
    m_plan.alarm->setSingleShot(true);
    m_plan.alarm->setTimerType(Qt::PreciseTimer);
    connect(m_plan.alarm, &QTimer::timeout, this, [this] {
        planTick(QDateTime::currentDateTime());
        planArm(RetryMs);
    });
    m_plan.reply = new QTimer(this);
    m_plan.reply->setSingleShot(true);
    connect(m_plan.reply, &QTimer::timeout, this, [this] { planExpire(false); });
    m_plan.anim = new QTimer(this);
    m_plan.anim->setInterval(FrameMs);
    connect(m_plan.anim, &QTimer::timeout, this, &TaskbarWindow::planAnimStep);
    m_plan.boxTick = new QTimer(this);
    m_plan.boxTick->setInterval(BusyMs);
    connect(m_plan.boxTick, &QTimer::timeout, this, &TaskbarWindow::planBoxSync);
}

// retry — пауза, если срок уже настал, а забрать нечего (файл занят): не крутиться вхолостую
void TaskbarWindow::planArm(int retry)
{
    if (!m_plan.alarm)
        return;
    const QDateTime now = QDateTime::currentDateTime();
    const qint64 next = Plans::nextAt(Plans::load(), now), ms = now.toMSecsSinceEpoch();
    // Сигналов нет — всё равно раз в минуту: дела без времени ждут человека, а перерыв виден только по частым замерам
    m_plan.alarm->start(!next ? LookMs : next <= ms ? retry : static_cast<int>(qMin<qint64>(next - ms, LookMs)));
}

QList<Plans::Due> TaskbarWindow::planDesk(const QDateTime& now)
{
    LASTINPUTINFO li = {sizeof(li), 0};
    if (!m_plan.watch || !GetLastInputInfo(&li)) // снимки и самопроверки человека не ждут
        return {};
    const qint64 ms = now.toMSecsSinceEpoch(), idle = static_cast<DWORD>(GetTickCount() - li.dwTime);
    if (!PanelWait::sit(m_plan.seat, ms, ms - idle)) // за компьютером никого: напоминание не должно пройти мимо пустого кресла
        return {};
    return Plans::takeDesk(now, QDateTime::fromMSecsSinceEpoch(m_plan.seat.satAt));
}

void TaskbarWindow::planSync()
{
    if (m_preview)
        return;
    planTimers();
    if (!m_plan.watch)
    {
        m_plan.persist = true;
        m_plan.seat.since = QDateTime::currentMSecsSinceEpoch();
        m_plan.watch = new Plans::Watcher(this);
        connect(m_plan.watch, &Plans::Watcher::changed, this, [this] {
            planReconcile();
            planArm();
        });
        planRestore();
    }
    planReconcile();
    planArm();
}

// Компьютер проснулся: таймер за время сна отстал
void TaskbarWindow::planWake()
{
    if (m_plan.alarm && m_plan.alarm->isActive())
        m_plan.alarm->start(0);
}

void TaskbarWindow::planTick(const QDateTime& now)
{
    QList<Plans::Due> due = Plans::takeDue(now);
    due += planDesk(now);
    planSignal(due);
    planWarn(Plans::takeWarn(now), now);
}

void TaskbarWindow::planSignal(QList<Plans::Due> due)
{
    if (due.isEmpty())
        return;
    std::stable_sort(due.begin(), due.end(), [](const Plans::Due& a, const Plans::Due& b) { return a.at < b.at; });
    bool sound = false;
    for (const Plans::Due& d : std::as_const(due))
    {
        const QString key = keyOf(d);
        dropKey(m_plan.queue, key);
        dropKey(m_plan.flying, key);
        dropKey(m_plan.listed, key);
        m_plan.seen.remove(key); // новый сигнал того же дела — снова непросмотренное
        // Дело что-то открывает — плашка вместо островка. Пропущенное не открываем: обычный путь
        if (!d.missed && !d.plain && !d.target.empty())
        {
            PlanBox box;
            box.due = d;
            box.kind = planBusy() ? PlanBox::Held : planLaunch(d);
            planBoxPut(box);
            sound = true;
            continue;
        }
        if (const int i = planBoxFind(d.id); i >= 0 && (m_plan.boxes[i].kind == PlanBox::Warn || keyOf(m_plan.boxes[i].due) == key))
            planBoxDrop(i);
        if (!d.missed)
            m_plan.unshown.insert(key);
        if (d.missed && Settings::get().taskbarWait)
            m_plan.listed.prepend(d);
        else
            m_plan.queue.append(d);
        sound = sound || !d.missed;
    }
    if (sound) // один на пачку
    {
        ++m_plan.beeps;
        if (!m_preview)
            QApplication::beep();
    }
    planSave();
    planShow();
    syncWait();
    planBoxSync();
}

// Показать первого в очереди (или убрать островок)
void TaskbarWindow::planShow()
{
    const bool on = !m_plan.queue.isEmpty(), wait = Settings::get().taskbarWait;
    bool fresh = false, signal = false;
    if (on)
    {
        signal = m_plan.unshown.remove(keyOf(m_plan.queue.first()));
        fresh = !m_plan.on || m_plan.cur.key() != m_plan.queue.first().key() || signal;
        m_plan.cur = m_plan.queue.first(); // при уходе островка остаётся прежнее содержимое
    }
    if (fresh || !on) // прежняя капля больше не о том
    {
        m_plan.glowMs = 0;
        m_plan.popAt = 0;
        m_wait.flights.removeIf([](const WaitUi::Flight& f) { return f.plan; });
    }
    m_plan.on = on;
    if (on)
        planTimers();
    if (m_plan.reply)
    {
        if (!on || !wait) // «Ждёт вас» выключено — островок стоит, пока не ответят
            m_plan.reply->stop();
        else if (fresh || !m_plan.reply->isActive())
            m_plan.reply->start(ReplyMs);
    }
    const bool want = planWanted();
    const int w = on ? planSize(0).width() : 0;
    if ((phantomItem(PlanId) >= 0) != want || (want && w != m_plan.w))
        waitRelayout(want);
    m_plan.w = w;
    if (signal && want)
        planDrop();
    if (want)
        updateItem(QLatin1String(PlanId));
    planAnim();
}

// ---------- привлечь внимание ----------

// Капля из часов в островок. Часов на панели нет, движение выключено или полный экран — островок просто появляется
void TaskbarWindow::planDrop()
{
    if (Settings::get().taskbarAttention != 0 || !canAnimate())
        return;
    const QRectF clock = shownRect("clock");
    if (clock.isEmpty() || planTarget().isNull())
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QRectF from(clock.center() - QPointF(11, 8), QSizeF(22, 16));
    m_wait.flights.append({from, planItem(m_plan.cur), now, false, true, 0, 0, true});
    m_plan.popAt = now + PanelWait::FlyMs;
    m_plan.glowMs = -(PanelWait::FlyMs + PopMs); // мигать начнёт, когда островок приземлится
    startFly();
}

QPointF TaskbarWindow::planTarget() const
{
    const int item = phantomItem(PlanId);
    for (const Cell& c : m_layout.cells)
        if (item >= 0 && c.item == item)
            return QRectF(c.rect).center();
    return {};
}

// Подскок на месте приземления: вырастает чуть больше себя и садится
TaskbarWindow::PlanPop TaskbarWindow::planPop() const
{
    if (m_plan.popAt <= 0)
        return {};
    const qreal t = static_cast<qreal>(QDateTime::currentMSecsSinceEpoch() - m_plan.popAt) / PopMs;
    if (t < 0)
        return {0, 1, 1, false};
    if (t >= 1)
        return {};
    const auto step = [t](qreal a, qreal b, qreal from, qreal to) { return TaskbarAnim::lerp(from, to, TaskbarAnim::easeOutCubic((t - a) / (b - a))); };
    if (t < 0.42)
        return {qMin(1.0, t / 0.2), step(0, 0.42, 0.5, 1.07), step(0, 0.42, 0.7, 1.05), false};
    if (t < 0.72)
        return {1, step(0.42, 0.72, 1.07, 0.98), step(0.42, 0.72, 1.05, 0.98), false};
    return {1, step(0.72, 1, 0.98, 1), step(0.72, 1, 0.98, 1), false};
}

qint64 TaskbarWindow::planGlowLimit() const
{
    if (Settings::get().taskbarAttention == 1)
        return OnceMs;
    // Без «Ждёт вас» островок стоит до ответа: мигаем только первую минуту
    return Settings::get().taskbarWait ? LLONG_MAX : qint64(GlowCycles) * GlowMs;
}

qreal TaskbarWindow::planGlow() const
{
    if (m_plan.lit) // снимок
        return 1;
    const int mode = Settings::get().taskbarAttention;
    if (!m_plan.on || mode == 2 || !canAnimate() || m_plan.glowMs <= 0 || m_plan.glowMs >= planGlowLimit())
        return 0;
    return breath(m_plan.glowMs, mode == 1 ? OnceMs : GlowMs);
}

qreal TaskbarWindow::planPulse() const
{
    if (m_plan.lit)
        return 1;
    if (Settings::get().taskbarAttention != 0 || !canAnimate() || !planUnseen())
        return 0;
    return breath(m_plan.pulseMs, PulseMs);
}

bool TaskbarWindow::planUnseen() const
{
    return std::any_of(m_plan.listed.cbegin(), m_plan.listed.cend(), [this](const Plans::Due& d) { return !m_plan.seen.contains(keyOf(d)); });
}

void TaskbarWindow::planSee()
{
    bool changed = false;
    for (const Plans::Due& d : std::as_const(m_plan.listed))
        if (!m_plan.seen.contains(keyOf(d)))
        {
            m_plan.seen.insert(keyOf(d));
            changed = true;
        }
    if (changed)
    {
        planSave();
        updateItem(QLatin1String(WaitId));
    }
    planAnim();
}

// Таймер идёт, только пока есть что двигать; панели не видно или полный экран — стоит
void TaskbarWindow::planAnim()
{
    if (!m_plan.anim)
        return;
    const int mode = Settings::get().taskbarAttention;
    const bool move = mode != 2 && canAnimate();
    const bool glow = move && m_plan.on && planWanted() && m_plan.glowMs < planGlowLimit();
    const bool pulse = move && mode == 0 && waitWanted() && planUnseen();
    if (!glow && !pulse)
        m_plan.anim->stop();
    else if (!m_plan.anim->isActive())
    {
        m_plan.animAt = QDateTime::currentMSecsSinceEpoch();
        m_plan.anim->start();
    }
}

void TaskbarWindow::planAnimStep()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch(), dt = qBound(Q_INT64_C(0), now - m_plan.animAt, Q_INT64_C(100));
    m_plan.animAt = now;
    // Под курсором мигание замирает
    if (m_plan.on && m_plan.glowMs < planGlowLimit() && !hovered(PlanId) && m_menuFor != QLatin1String(PlanId))
    {
        m_plan.glowMs += dt;
        updateItem(QLatin1String(PlanId));
    }
    if (Settings::get().taskbarAttention == 0 && planUnseen())
    {
        // За компьютером никого: пульс замирает на ярком, панель не перерисовывается часами 30 раз в секунду
        LASTINPUTINFO li = {sizeof(li), 0};
        const bool away = m_plan.watch && GetLastInputInfo(&li) && GetTickCount() - li.dwTime > 120000;
        if (!away)
            m_plan.pulseMs += dt;
        else if (std::exchange(m_plan.pulseMs, PulseMs / 2) == PulseMs / 2)
        {
            planAnim();
            return;
        }
        updateItem(QLatin1String(WaitId));
    }
    planAnim();
}

// Минуту не отвечали: дело каплей уходит в «Ждёт вас»
void TaskbarWindow::planExpire(bool force)
{
    if (m_plan.queue.isEmpty() || !Settings::get().taskbarWait)
        return;
    if (!force && (hovered(PlanId) || m_menuFor == QLatin1String(PlanId)))
    {
        m_plan.reply->start(1000); // под курсором остров не исчезает
        return;
    }
    const Plans::Due d = m_plan.queue.takeFirst();
    const QRectF from = shownRect(PlanId);
    m_plan.flying.append(d);
    planShow();
    flyToWait(Settings::get().taskbarAttention == 2 ? QRectF() : from, planItem(d), false); // «Выкл.» — без полёта
}

// ---------- ответы ----------

void TaskbarWindow::planDone(const Plans::Due& d)
{
    Plans::setDone(d.id, d.at.date(), true);
    planReconcile(); // не записалось — дело остаётся на месте
    planArm();
}

void TaskbarWindow::planSnooze(const Plans::Due& d, const QDateTime& now)
{
    if (!Plans::snooze(d, now.addMSecs(Plans::SnoozeMs)))
        return;
    const QRectF from = shownRect(PlanId); // пока островок не закрылся
    dropKey(m_plan.queue, keyOf(d));
    planSave();
    planShow();
    planArm();
    flySnooze(from, now.addMSecs(Plans::SnoozeMs));
}

// Напоминание уходит в часы: под временем ненадолго «в 15:10» вместо даты
void TaskbarWindow::flySnooze(const QRectF& from, const QDateTime& at)
{
    if (shownRect("clock").isEmpty())
        return;
    const QString text = TXT("в %1").arg(Lang::locale().toString(at.time(), QStringLiteral("HH:mm")));
    fly({.from = from, .to = QStringLiteral("clock"), .fold = 160, .ms = 500, .landed = [this, text] {
             m_snoozeText = text;
             updateItem(QStringLiteral("clock"));
             QTimer::singleShot(2000, this, [this, serial = ++m_snoozeSerial] {
                 if (serial != m_snoozeSerial)
                     return;
                 m_snoozeText.clear();
                 updateItem(QStringLiteral("clock"));
             });
         }});
}

// Сделано, убрано или перенесено в календаре — напоминать больше не о чем
void TaskbarWindow::planReconcile()
{
    const Plans::Data store = Plans::load();
    if (store.ok)
    {
        const auto stale = [&store](Plans::Due& d) {
            for (const Plans::Item& it : store.items)
            {
                if (it.id != d.id)
                    continue;
                const QDate day = d.at.date();
                const bool done = it.repeat == Plans::Repeat::None ? it.done : it.doneDays.contains(day);
                // Дело без времени должно так и остаться без него; у остальных — тот же час и минута
                const bool moved = d.plain ? it.time.isValid() : it.time.hour() != d.at.time().hour() || it.time.minute() != d.at.time().minute();
                if (done || !Plans::occurs(it, day) || moved)
                    return true;
                d.text = it.text;
                return false;
            }
            return true;
        };
        for (QList<Plans::Due>* list : {&m_plan.queue, &m_plan.flying, &m_plan.listed})
            for (qsizetype i = list->size() - 1; i >= 0; --i)
                if (stale((*list)[i])) // заодно подхватывает новый текст
                    list->removeAt(i);
        for (int i = static_cast<int>(m_plan.boxes.size()) - 1; i >= 0; --i)
        {
            PlanBox& b = m_plan.boxes[i];
            bool gone = stale(b.due);
            for (const Plans::Item& it : store.items)
            {
                if (gone || it.id != b.due.id || it.target == b.due.target)
                    continue;
                // Что открывать, поменяли в календаре. До запуска — берём новое; «не найдено» уже исправили
                if (b.kind == PlanBox::Warn || b.kind == PlanBox::Held)
                {
                    gone = it.target.empty();
                    b.due.target = it.target;
                    b.icon = planIcon(it.target);
                }
                else
                    gone = b.kind != PlanBox::Opened;
            }
            for (const Plans::Item& it : store.items)
                if (it.id == b.due.id && b.kind == PlanBox::Warn && it.skipOpen == b.due.at.toMSecsSinceEpoch())
                    gone = true;
            if (gone)
                planBoxDrop(i);
        }
    }
    if (!Settings::get().taskbarWait) // списка нет — всё несделанное стоит островком
    {
        m_plan.queue += m_plan.flying + m_plan.listed;
        m_plan.flying.clear();
        m_plan.listed.clear();
    }
    planSave();
    planShow();
    syncWait();
    planBoxSync();
}

// ---------- «Ждёт вас» ----------

PanelWait::Item TaskbarWindow::planItem(const Plans::Due& d) const
{
    return {PanelWait::What::Plan, keyOf(d), d.text, subText(d, QDateTime::currentDateTime()), {}, {}, d.at.toMSecsSinceEpoch(), d.plain};
}

QList<PanelWait::Item> TaskbarWindow::planRows() const
{
    QList<PanelWait::Item> out;
    for (const Plans::Due& d : m_plan.listed)
        out.append(planItem(d));
    return out;
}

// Капля долетела (или лететь было неоткуда). Пока летела, дело могли отметить — тогда строки не будет
void TaskbarWindow::planCatch(const QString& key)
{
    for (int i = 0; i < m_plan.flying.size(); ++i)
        if (keyOf(m_plan.flying[i]) == key)
        {
            m_plan.listed.prepend(m_plan.flying.takeAt(i));
            while (m_plan.listed.size() > PanelWait::MaxKeep)
                m_plan.listed.removeLast();
            planSave();
            break;
        }
    syncWait();
}

// Крестик и «Очистить»: об этом разе больше не напоминать, само дело не отмечаем
void TaskbarWindow::planRemove(const QString& key)
{
    const Plans::Due* found = planFind(key);
    if (!found)
        return;
    const Plans::Due d = *found;
    dropKey(m_plan.listed, key);
    planSave();
    Plans::quiet(d);
}

void TaskbarWindow::planForget()
{
    const QList<Plans::Due> gone = m_plan.listed;
    m_plan.listed.clear();
    planSave();
    for (const Plans::Due& d : gone)
        Plans::quiet(d);
}

const Plans::Due* TaskbarWindow::planFind(const QString& key) const
{
    for (const Plans::Due& d : m_plan.listed)
        if (keyOf(d) == key)
            return &d;
    return nullptr;
}

void TaskbarWindow::planSave()
{
    if (!m_plan.persist || m_plan.badFile) // снимки и чужие самопроверки настоящий файл не трогают
        return;
    QList<Plans::Due> open = m_plan.queue + m_plan.flying + m_plan.listed;
    for (const PlanBox& b : std::as_const(m_plan.boxes))
        if (b.kind != PlanBox::Warn) // предупреждение ещё впереди: после перезапуска дело прозвонит само
            open.append(b.due);
    QJsonArray items;
    for (const Plans::Due& d : std::as_const(open))
    {
        QJsonObject o{{QStringLiteral("id"), d.id}, {QStringLiteral("at"), d.at.toMSecsSinceEpoch()},
                      {QStringLiteral("text"), d.text}, {QStringLiteral("missed"), d.missed},
                      {QStringLiteral("n"), d.n}, {QStringLiteral("of"), d.of}};
        if (d.plain)
            o.insert(QStringLiteral("plain"), true);
        if (!d.target.empty())
            o.insert(QStringLiteral("target"), QJsonObject{{QStringLiteral("app"), d.target.app}, {QStringLiteral("name"), d.target.name},
                                                           {QStringLiteral("what"), d.target.what}});
        if (m_plan.seen.contains(keyOf(d)))
            o.insert(QStringLiteral("seen"), true);
        items.append(o);
    }
    const QString path = waitFile();
    if (items.isEmpty())
    {
        QFile::remove(path);
        return;
    }
    const QByteArray bytes = QJsonDocument(QJsonObject{{QStringLiteral("items"), items}}).toJson(QJsonDocument::Indented);
    if (QFile old(path); old.open(QIODevice::ReadOnly) && old.readAll() == bytes)
        return;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly))
    {
        f.write(bytes);
        f.commit();
    }
}

// После перезапуска всё несделанное — сразу в списке, без звука
void TaskbarWindow::planRestore()
{
    QFile f(waitFile());
    if (!f.exists())
        return;
    const QJsonDocument doc = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()) : QJsonDocument();
    if (!doc.isObject())
    {
        m_plan.badFile = true; // нечитаемый файл не перезаписываем
        return;
    }
    for (const QJsonValue& v : doc.object().value(QStringLiteral("items")).toArray())
    {
        const QJsonObject o = v.toObject();
        Plans::Due d;
        d.id = o.value(QStringLiteral("id")).toString();
        d.text = o.value(QStringLiteral("text")).toString();
        d.at = QDateTime::fromMSecsSinceEpoch(o.value(QStringLiteral("at")).toInteger());
        d.missed = o.value(QStringLiteral("missed")).toBool();
        d.n = o.value(QStringLiteral("n")).toInt(1);
        d.of = o.value(QStringLiteral("of")).toInt(1);
        d.plain = o.value(QStringLiteral("plain")).toBool();
        const QJsonObject t = o.value(QStringLiteral("target")).toObject();
        d.target = {t.value(QStringLiteral("app")).toString(), t.value(QStringLiteral("name")).toString(), t.value(QStringLiteral("what")).toString()};
        if (d.id.isEmpty())
            continue;
        m_plan.listed.append(d);
        if (o.value(QStringLiteral("seen")).toBool())
            m_plan.seen.insert(keyOf(d));
    }
}

// ---------- островок ----------

// 0 — полный, 1 — вместо «Через 10 мин» значок, 2 — только колокольчик
QSize TaskbarWindow::planSize(int mode, bool count, bool narrow) const
{
    if (mode >= 2 || TaskbarSide::on())
        return {CompactW, CellH};
    const QFontMetrics time(numFont(Theme::Scale::FontSmall, false)), f(textFont(Theme::Scale::FontSmall, true));
    if (narrow) // две строки: что сделать и когда; кнопки — часы и «Готово»
    {
        const int under = m_plan.cur.plain ? 0 : time.horizontalAdvance(clockText(m_plan.cur.at));
        const int w = qMin(NarrowText, qMax(f.horizontalAdvance(m_plan.cur.text) + 2, under));
        return {8 + w + 10 + BtnH + 6 + f.horizontalAdvance(TXT("Готово")) + 24 + 2, CellH};
    }
    const int text = qMin(TextMax, f.horizontalAdvance(m_plan.cur.text) + 2);
    const int later = mode == 0 ? f.horizontalAdvance(TXT("Через 10 мин")) + 20 : BtnH;
    const int at = m_plan.cur.plain ? 0 : time.horizontalAdvance(clockText(m_plan.cur.at)) + 8;
    const QString n = mode == 0 && count ? countText(m_plan.cur) : QString();
    const int of = n.isEmpty() ? 0 : time.horizontalAdvance(n) + 8;
    return {8 + at + text + of + 10 + later + 6 + f.horizontalAdvance(TXT("Готово")) + 24 + 2, CellH};
}

// part: 1 — отложить, 2 — готово
QList<TaskbarWindow::RenderBtn> TaskbarWindow::planButtons(const QRectF& cell) const
{
    if (TaskbarSide::on() || cell.width() < qMin(planSize(1).width(), planSize(1, false, true).width()) - 4)
        return {};
    const QFontMetrics f(textFont(Theme::Scale::FontSmall, true));
    const qreal y = cell.center().y() - BtnH / 2.0, done = f.horizontalAdvance(TXT("Готово")) + 24;
    const qreal later = cell.width() >= planSize(0, false).width() - 4 ? f.horizontalAdvance(TXT("Через 10 мин")) + 20 : BtnH;
    const QRectF d(cell.right() - 2 - done, y, done, BtnH);
    return {{1, QRectF(d.left() - 6 - later, y, later, BtnH)}, {2, d}};
}

void TaskbarWindow::paintPlan(QPainter& p, const QRectF& r, const QColor& meta) const
{
    const QColor ink = Theme::TextColor.color();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QList<RenderBtn> btns = planButtons(r);
    if (btns.isEmpty())
        paintBell(p, r.center(), ink);
    else
    {
        const QFont time = numFont(Theme::Scale::FontSmall, false), f = textFont(Theme::Scale::FontSmall, true);
        const QString at = m_plan.cur.plain ? QString() : clockText(m_plan.cur.at);
        if (r.width() < planSize(1, false).width() - 4) // узко: что сделать, под ним — когда
        {
            const QRectF tr(r.left() + 8, r.top(), btns.first().rect.left() - 10 - r.left() - 8, r.height());
            if (at.isEmpty())
            {
                p.setFont(f);
                p.setPen(ink);
                p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(m_plan.cur.text, Qt::ElideRight, qCeil(tr.width()) + 1));
            }
            else
                twoLines(p, tr, f, time, QFontMetrics(f).elidedText(m_plan.cur.text, Qt::ElideRight, qCeil(tr.width()) + 1), at, meta, 0, ink);
        }
        else
        {
            const QString n = r.width() >= planSize(0).width() - 4 ? countText(m_plan.cur) : QString();
            const qreal x = r.left() + 8, tx = at.isEmpty() ? x : x + QFontMetrics(time).horizontalAdvance(at) + 8;
            const qreal nw = n.isEmpty() ? 0 : QFontMetrics(time).horizontalAdvance(n) + 8, tw = btns.first().rect.left() - 10 - nw - tx;
            const QString text = QFontMetrics(f).elidedText(m_plan.cur.text, Qt::ElideRight, qCeil(tw) + 1);
            p.setFont(time);
            p.setPen(meta);
            p.drawText(QRectF(x, r.top(), tx - x, r.height()), Qt::AlignLeft | Qt::AlignVCenter, at);
            if (!n.isEmpty())
                p.drawText(QRectF(tx + QFontMetrics(f).horizontalAdvance(text) + 8, r.top(), nw, r.height()), Qt::AlignLeft | Qt::AlignVCenter, n);
            p.setFont(f);
            p.setPen(ink);
            p.drawText(QRectF(tx, r.top(), tw, r.height()), Qt::AlignLeft | Qt::AlignVCenter, text);
        }
        p.setFont(f);
        for (const RenderBtn& b : btns)
        {
            const Hov hv = m_hov.value(QStringLiteral("g:") + QString::number(b.part));
            const qreal k = qMin(1.0, qMax(hv.h, qMax(hv.d, hv.f)));
            p.setPen(Qt::NoPen);
            if (b.part == 1)
            {
                QColor c = ink;
                c.setAlpha(22 + qRound(20 * k));
                p.setBrush(c);
                p.drawRoundedRect(b.rect, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
                if (b.rect.width() > BtnH)
                {
                    p.setPen(ink);
                    p.drawText(b.rect, Qt::AlignCenter, TXT("Через 10 мин"));
                }
                else
                    paintClock(p, b.rect.center(), ink);
            }
            else
            {
                const qreal op = p.opacity();
                p.setOpacity(op * (1 - 0.15 * k));
                p.setBrush(ink);
                p.drawRoundedRect(b.rect, Theme::Scale::RadiusChip, Theme::Scale::RadiusChip);
                p.setPen(Theme::Light ? QColor(Qt::white) : QColor(24, 25, 28));
                p.drawText(b.rect, Qt::AlignCenter, TXT("Готово"));
                p.setOpacity(op);
            }
        }
    }
    p.restore();
}

QString TaskbarWindow::planTip() const
{
    QString s = m_plan.cur.text + QLatin1Char('\n') + subText(m_plan.cur, QDateTime::currentDateTime());
    if (planWindow(m_plan.cur.id))
        return s + QLatin1Char('\n') + TXT("Нажмите, чтобы открыть окно");
    for (const Cell& c : m_layout.cells)
        if (m_items[c.item].widgetId == QLatin1String(PlanId) && planButtons(c.rect).isEmpty() && Settings::get().taskbarWait)
            s += QLatin1Char('\n') + TXT("Нажмите, чтобы переложить в «Ждёт вас»");
    return s;
}

// Календарь у часов; часов на панели нет — нечего открывать
void TaskbarWindow::planCalendar()
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].widgetId == QLatin1String("clock"))
        {
            openCalendar(i);
            return;
        }
}

bool TaskbarWindow::remindWindow(quintptr w, const QString& title, const QDateTime& at)
{
    const Plans::Data before = Plans::load();
    Plans::Parsed p;
    p.text = title.simplified().left(80);
    p.day = at.date();
    p.time = QTime(at.time().hour(), at.time().minute());
    p.times = before.lastTimes; // сколько раз напоминать — как человек выбирал в календаре
    p.every = before.lastEvery;
    Plans::Data now;
    if (!Plans::add(p, QDateTime::currentDateTime(), &now) || now.items.isEmpty())
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(w), &pid);
    m_plan.windows.insert(now.items.last().id, {w, pid});
    planArm();
    return true;
}

quintptr TaskbarWindow::planWindow(const QString& id) const
{
    const auto [w, pid] = m_plan.windows.value(id);
    DWORD now = 0; // номер закрытого окна Windows отдаёт другому: сверяем процесс
    if (!w || !GetWindowThreadProcessId(reinterpret_cast<HWND>(w), &now) || now != pid)
        return 0;
    return w;
}

void TaskbarWindow::planOpenWindow(const QString& id)
{
    if (const quintptr w = planWindow(id))
        raiseWindow(w);
    else
        planCalendar();
}

void TaskbarWindow::planClick(int part)
{
    if (m_preview || !m_plan.on || planPop().alpha <= 0) // капля ещё летит: нажимать нечего
        return;
    hideTip();
    const Plans::Due d = m_plan.cur;
    if (part == 1)
        planSnooze(d, QDateTime::currentDateTime());
    else if (part == 2)
        planDone(d);
    else if (const quintptr w = planWindow(d.id)) // напоминание про окно: вернулись к нему — дело сделано
    {
        raiseWindow(w);
        planDone(d);
    }
    else if (planButtons(shownRect(PlanId)).isEmpty())
    {
        // Узкий островок без кнопок: в список, а если списка нет — меню с теми же действиями
        if (Settings::get().taskbarWait)
            planExpire(true);
        else
            ctxMenu(QLatin1String(PlanId), alongGlobal(shownRect(PlanId).center().toPoint()));
    }
    else
        planCalendar();
}

// ---------- плашка дела, которое что-то открывает ----------

bool TaskbarWindow::planBusy() const
{
    if (m_plan.busy)
        return m_plan.busy();
    if (m_preview)
        return false;
    if (m_fullscreen || m_gameShow || m_gameLatch)
        return true;
    QUERY_USER_NOTIFICATION_STATE st = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&st)))
        return false;
    // QUNS_BUSY Windows ставит и из-за прозрачных окон поверх экрана — верим только настоящему окну на весь экран
    return st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE || (st == QUNS_BUSY && planScreenBusy());
}

TaskbarWindow::PlanBox::Kind TaskbarWindow::planLaunch(const Plans::Due& d)
{
    const PlanOpen::Result r = m_plan.open ? m_plan.open(d.target, d.text) : m_preview ? PlanOpen::check(d.target) : PlanOpen::open(d.target, d.text);
    switch (r)
    {
    case PlanOpen::Result::Ok: return PlanBox::Opened;
    case PlanOpen::Result::NoApp: return PlanBox::NoApp;
    case PlanOpen::Result::NoFile: return PlanBox::NoFile;
    case PlanOpen::Result::Refused: break;
    }
    return PlanBox::Refused;
}

void TaskbarWindow::planWarn(const QList<Plans::Due>& due, const QDateTime& now)
{
    if (due.isEmpty())
        return;
    const Plans::Data store = Plans::load();
    for (const Plans::Due& d : due)
    {
        if (d.target.empty())
            continue;
        qint64 at = d.at.toMSecsSinceEpoch();
        for (const Plans::Item& it : store.items)
            if (it.id == d.id && it.warned)
                at = it.warned; // момент сигнала: у отложенного он не равен исходному времени
        PlanBox box;
        box.due = d;
        box.kind = PlanBox::Warn;
        box.soon = at - now.toMSecsSinceEpoch() < SoonMs;
        planBoxPut(box);
    }
    planSave();
    planBoxSync();
}

int TaskbarWindow::planBoxFind(const QString& id) const
{
    for (int i = 0; i < m_plan.boxes.size(); ++i)
        if (m_plan.boxes[i].due.id == id)
            return i;
    return -1;
}

// Предупреждение в срок превращается в плашку срока: окно и место остаются
void TaskbarWindow::planBoxPut(PlanBox box)
{
    planTimers();
    box.icon = planIcon(box.due.target);
    if (const int i = planBoxFind(box.due.id); i >= 0)
    {
        box.win = m_plan.boxes[i].win;
        m_plan.boxes[i] = box;
    }
    else
        m_plan.boxes.append(box);
}

void TaskbarWindow::planBoxDrop(int i)
{
    if (PlanPlate* w = m_plan.boxes[i].win)
        w->dismiss();
    m_plan.boxes.removeAt(i);
}

// Столбиком вверху экрана с панелью; поверх игры и показа экрана не стоят — ждут конца
void TaskbarWindow::planBoxSync()
{
    const bool any = !m_plan.boxes.isEmpty();
    if (m_plan.boxTick)
    {
        if (!any)
            m_plan.boxTick->stop();
        else if (!m_plan.boxTick->isActive())
            m_plan.boxTick->start();
    }
    if (!any)
        return;
    const bool busy = planBusy();
    const QRect area = screen() ? screen()->availableGeometry() : QRect();
    int shown = 0, y = area.top() + PlateTop;
    for (PlanBox& b : m_plan.boxes)
    {
        b.shown = !busy && shown < PlateMax;
        shown += b.shown ? 1 : 0;
        if (!m_plan.watch) // окна — только у настоящей панели: самопроверки на экран ничего не выводят
            continue;
        if (!b.shown)
        {
            if (b.win)
                b.win->dismiss();
            b.win = nullptr;
            continue;
        }
        const QPoint pos(area.left() + (area.width() - PlanPlate::W) / 2, y);
        y += PlanPlate::H + PlateGap;
        const bool fresh = !b.win;
        if (fresh)
        {
            b.win = new PlanPlate(planFonts());
            connect(this, &QObject::destroyed, b.win.data(), &QObject::deleteLater);
            // Через очередь: «Указать» открывает системное окно, и плашка за это время может удалиться
            connect(
                b.win.data(), &PlanPlate::clicked, this,
                [this, id = b.due.id](bool primary) { planBoxClick(id, primary, QDateTime::currentDateTime()); }, Qt::QueuedConnection);
        }
        b.win->setView(planBoxView(b));
        b.win->setAttention(Settings::get().taskbarAttention);
        if (fresh)
            b.win->appear(pos);
        else
            b.win->moveAt(pos);
    }
}

// primary — правая, светлая кнопка: «Сейчас», «Указать», «Открыть» или «ОК»
void TaskbarWindow::planBoxClick(const QString& id, bool primary, const QDateTime& now)
{
    const int i = planBoxFind(id);
    if (i < 0)
        return;
    const PlanBox b = m_plan.boxes[i];
    if (b.kind == PlanBox::Warn)
    {
        if (!primary) // «Не открывать»: в срок придёт обычное напоминание
        {
            if (!Plans::skipOpen(b.due))
                return;
            planBoxDrop(i);
        }
        else // «Сейчас»: сначала отметка — не записалась, значит в срок открылось бы второй раз
        {
            if (!Plans::openedEarly(b.due))
                return;
            m_plan.boxes[i].kind = planLaunch(b.due);
        }
    }
    else if (b.kind == PlanBox::Held && primary) // «Открыть»
    {
        const PlanBox::Kind k = planLaunch(b.due);
        if (k == PlanBox::Opened)
        {
            Plans::quiet(b.due);
            planBoxDrop(i);
        }
        else
            m_plan.boxes[i].kind = k;
    }
    else if (b.kind == PlanBox::Opened && !primary) // «Через 10 мин»: потом предупредим и откроем снова
    {
        if (!Plans::snooze(b.due, now.addMSecs(Plans::SnoozeMs)))
            return;
        planBoxDrop(i);
    }
    else if (primary && b.kind != PlanBox::Opened && b.kind != PlanBox::Held) // «Указать»
    {
        if (b.kind == PlanBox::NoFile && PlanOpen::kind(b.due.target) == PlanOpen::Kind::File)
            planPick(id);
        else
            planCalendar();
        return;
    }
    else // «ОК»: больше не напоминать, дело не отмечаем
    {
        Plans::quiet(b.due);
        planBoxDrop(i);
    }
    planSave();
    planBoxSync();
    planArm();
}

void TaskbarWindow::planPick(const QString& id)
{
    const int i = planBoxFind(id);
    if (i < 0 || m_plan.picking)
        return;
    const Plans::Target old = m_plan.boxes[i].due.target;
    const QString dir = QFileInfo(QDir::fromNativeSeparators(old.what)).path();
    m_plan.picking = true;
    const QString file = m_plan.pick  ? m_plan.pick(dir)
                         : m_preview ? QString()
                                     : QFileDialog::getOpenFileName(nullptr, TXT("Выбрать файл"), dir);
    m_plan.picking = false;
    const int j = planBoxFind(id); // пока выбирали, дело могли убрать
    if (file.isEmpty() || j < 0)
        return;
    Plans::Target t = old;
    t.what = QDir::toNativeSeparators(file);
    Plans::setTarget(id, t);
    PlanBox& b = m_plan.boxes[j];
    b.due.target = t;
    b.icon = planIcon(t);
    b.kind = planLaunch(b.due);
    planSave();
    planBoxSync();
}

// Значок программы; у файла без программы — его собственный (по нему видно, чем откроется); у ссылки без программы нет
QPixmap TaskbarWindow::planIcon(const Plans::Target& t) const
{
    if (!m_plan.watch) // самопроверки значки не грузят
        return {};
    if (PlanOpen::kind(t) == PlanOpen::Kind::Scene)
        return Scenes::mosaic(Scenes::byName(t.name), PlanPlate::IconPx, devicePixelRatioF(), [this](const ::Item& it, int px) { return WinShell::loadIcon(it.path, qRound(px * devicePixelRatioF())); });
    const bool file = !t.what.isEmpty() && PlanOpen::kind(t) == PlanOpen::Kind::File && !isRemotePath(t.what);
    const QString path = !t.app.isEmpty() ? t.app : file ? t.what : QString();
    if (path.isEmpty())
        return {};
    const qreal dpr = devicePixelRatioF();
    const int px = qRound(PlanPlate::IconPx * dpr);
    QPixmap pm = WinShell::loadIcon(path, px * 2);
    if (pm.isNull())
        return {};
    pm = pm.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    pm.setDevicePixelRatio(dpr);
    return pm;
}

PlanPlate::View TaskbarWindow::planBoxView(const PlanBox& b) const
{
    const bool scene = PlanOpen::kind(b.due.target) == PlanOpen::Kind::Scene;
    const QString title = PlanOpen::title(b.due.target), name = scene ? TXT("сцена «%1»").arg(title) : title, at = clockText(b.due.at);
    // Не получилось открыть — светлой становится полезная кнопка, «ОК» уходит влево
    PlanPlate::View v{b.due.text, {}, b.icon, TXT("ОК"), TXT("Указать")};
    switch (b.kind)
    {
    case PlanBox::Warn:
        v.sub = (b.soon ? TXT("сейчас откроется %1") : TXT("через 1 мин откроется %1")).arg(name);
        v.secondary = TXT("Не открывать");
        v.primary = TXT("Сейчас");
        break;
    case PlanBox::Opened:
        v.sub = scene ? TXT("%1 · открыта %2").arg(at, name) : TXT("%1 · открыт %2").arg(at, name);
        v.secondary = TXT("Через 10 мин");
        v.primary = TXT("ОК");
        break;
    case PlanBox::NoFile: v.sub = TXT("%1 · файл не найден").arg(at); break;
    case PlanBox::NoApp: v.sub = scene ? TXT("%1 · сцена не найдена").arg(at) : TXT("%1 · программа не найдена").arg(at); break;
    case PlanBox::Refused: v.sub = TXT("%1 · адрес не открывается").arg(at); break;
    case PlanBox::Held:
        v.sub = TXT("%1 · не открыто, был полный экран").arg(at);
        v.primary = TXT("Открыть");
        break;
    }
    return v;
}

PlanPlate::Fonts TaskbarWindow::planFonts() const
{
    return {textFont(Theme::Scale::FontBody, true), textFont(Theme::Scale::FontBody), textFont(Theme::Scale::FontSmall, true)};
}

// ---------- снимки и проверка ----------

// Все виды плашки столбиком на фоне «чужого окна»
QImage TaskbarWindow::planPlateShot()
{
    struct Case
    {
        PlanBox::Kind kind;
        const char *text, *what, *app;
        bool icon, soon;
    };
    const QList<Case> cases = {
        {PlanBox::Warn, "Созвон по ролику", "https://meet.google.com/abc-defg-hij", "", false, false},
        {PlanBox::Opened, "Созвон по ролику", "https://meet.google.com/abc-defg-hij", "", false, false},
        {PlanBox::Opened, "Доделать титры", "C:\\work\\intro_v07.aep", "Ae", true, false},
        {PlanBox::NoFile, "Доделать титры", "C:\\work\\intro_v07.aep", "Ae", true, false},
        {PlanBox::NoApp, "Свести звук", "C:\\work\\mix.wav", "Reaper", false, false},
        {PlanBox::Held, "Созвон по ролику", "https://meet.google.com/abc-defg-hij", "", false, false},
        {PlanBox::Warn, "Отправить черновик ролика заказчику и спросить про сроки финала",
         "C:\\work\\very_long_project_name_final_v12_color.aep", "Ae", true, true},
    };
    const qreal dpr = 1.5;
    const int step = PlanPlate::H + 2 * PlanPlate::Margin;
    QImage out(QSize(PlanPlate::W + 2 * PlanPlate::Margin + 40, step * static_cast<int>(cases.size()) + 16) * dpr, QImage::Format_ARGB32_Premultiplied);
    out.setDevicePixelRatio(dpr);
    out.fill(Theme::Light ? QColor(212, 215, 222) : QColor(38, 42, 54));
    QPainter p(&out);
    int y = 8;
    for (const Case& c : cases)
    {
        PlanBox b;
        b.kind = c.kind;
        b.soon = c.soon;
        b.due.text = QString::fromUtf8(c.text);
        b.due.at = QDateTime(QDate(2026, 12, 18), QTime(c.icon ? 11 : 15, c.icon ? 0 : 30));
        b.due.target = {{}, QString::fromLatin1(c.app), QString::fromLatin1(c.what)};
        if (c.icon) // выдуманная программа: значок с буквами, как на макете
        {
            QPixmap pm(QSize(PlanPlate::IconPx, PlanPlate::IconPx) * dpr);
            pm.setDevicePixelRatio(dpr);
            pm.fill(Qt::transparent);
            QPainter ip(&pm);
            ip.setRenderHint(QPainter::Antialiasing);
            ip.setPen(Qt::NoPen);
            ip.setBrush(QColor(0x5a, 0x4b, 0xd6));
            const QRect box(0, 0, PlanPlate::IconPx, PlanPlate::IconPx);
            ip.drawRoundedRect(box, 6, 6);
            ip.setPen(Qt::white);
            ip.setFont(textFont(10, true));
            ip.drawText(box, Qt::AlignCenter, b.due.target.name);
            ip.end();
            b.icon = pm;
        }
        PlanPlate plate(planFonts());
        plate.setView(planBoxView(b));
        p.drawImage(QPoint(20, y), plate.shot(dpr));
        y += step;
    }
    p.end();
    return out;
}

void TaskbarWindow::setPreviewPlan(int kind, bool lit)
{
    m_plan.lit = lit;
    if (kind <= 0)
        return;
    Plans::Due d;
    d.id = QStringLiteral("demo");
    d.text = kind == 2 ? QStringLiteral("Отправить черновик ролика заказчику и спросить про сроки финала") : QStringLiteral("Отправить черновик");
    d.at = QDateTime(QDate::currentDate(), QTime(17, 0));
    if (kind == 3)
    {
        d.text = QStringLiteral("Позвонить маме");
        d.at.setTime(QTime(12, 40));
        d.of = 3;
    }
    if (kind == 4)
    {
        d.text = QStringLiteral("Купить подарки");
        d.at.setTime(QTime(Plans::DeskHour, 0));
        d.plain = true;
    }
    m_plan.queue = {d};
    m_plan.cur = d;
    m_plan.on = true;
}

void TaskbarWindow::selfTestPlan(QStringList& bad)
{
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok)
            bad << QStringLiteral("напоминания: ") + what;
    };
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        check(false, QStringLiteral("нет временной папки"));
        return;
    }
    Plans::setTestPath(tmp.filePath(QStringLiteral("plans.json"))); // настоящие дела не читаем и не пишем
    Settings& st = Settings::get(); // только в памяти
    const bool savedWait = st.taskbarWait;
    const int savedMode = st.taskbarMode, savedAttention = st.taskbarAttention;
    const bool savedAnimation = st.noMotion;
    const QList<TaskbarItem> savedItems = m_items;
    const State savedState = m_state;
    const QSize savedSize = size();
    const WaitUi savedUi = m_wait;
    const auto reset = [this] {
        delete m_plan.alarm;
        delete m_plan.reply;
        delete m_plan.anim;
        delete m_plan.boxTick;
        m_plan = PlanUi();
    };
    const auto restart = [this, &reset] { // как после перезапуска меню
        reset();
        m_plan.persist = true;
        planRestore();
        planReconcile();
    };
    st.taskbarWait = true;
    st.taskbarMode = 0;
    st.taskbarAttention = 0;
    m_wait = WaitUi();
    m_state = demoState();
    m_islSnap.clear();
    QWidget::resize(2560, height());
    m_items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                 {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                 {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true);
    reset();
    m_plan.persist = true;

    const QDate today = QDate::currentDate();
    const auto at = [today](int h, int m, int s = 0) { return QDateTime(today, QTime(h, m, s)); };
    const auto add = [&at, today](const char* text, int hour) {
        Plans::Parsed p;
        p.text = QString::fromUtf8(text);
        p.day = today;
        p.time = QTime(hour, 0);
        Plans::add(p, at(hour - 1, 0));
    };
    const auto item = [](const char* text) {
        for (const Plans::Item& it : Plans::load().items)
            if (it.text == QString::fromUtf8(text))
                return it;
        return Plans::Item();
    };
    const auto shown = [this] { return phantomItem(PlanId) >= 0; };

    add("первое", 12);
    add("второе", 12);
    planTick(at(11, 59));
    check(!m_plan.on && !shown() && m_plan.beeps == 0, QStringLiteral("рано"));
    planTick(at(12, 0, 5));
    check(m_plan.on && shown() && m_plan.queue.size() == 2 && m_plan.cur.text == QStringLiteral("первое") && m_plan.listed.isEmpty(), QStringLiteral("появление и очередь"));
    check(m_plan.beeps == 1, QStringLiteral("звук один на пачку"));
    check(m_plan.reply && m_plan.reply->isActive() && m_plan.reply->interval() == ReplyMs, QStringLiteral("минута на ответ не пошла"));
    bool found = false;
    for (const Cell& c : std::as_const(m_layout.cells))
        if (m_items[c.item].widgetId == QLatin1String(PlanId))
        {
            found = true;
            const QList<RenderBtn> btns = planButtons(QRectF(c.rect));
            check(btns.size() == 2, QStringLiteral("кнопки островка"));
            for (const RenderBtn& b : btns)
                check(hitAt(b.rect.center().toPoint()).part == b.part && QRectF(c.rect).contains(b.rect), QStringLiteral("кнопка %1 не нажимается").arg(b.part));
        }
    check(found, QStringLiteral("островка нет в раскладке"));
    {
        const quintptr self = quintptr(winId());
        const auto kept = m_plan.windows;
        check(remindWindow(self, QStringLiteral("  Окно   с проектом "), at(23, 40)) && item("Окно с проектом").time == QTime(23, 40)
                  && planWindow(item("Окно с проектом").id) == self, QStringLiteral("«Напомнить про окно» не записалось"));
        m_plan.windows[QStringLiteral("x")] = {self, 1};
        check(!planWindow(QStringLiteral("x")) && !planWindow(QStringLiteral("нет")), QStringLiteral("чужое окно под старым номером"));
        QList<Plans::Removed> gone;
        Plans::remove(item("Окно с проектом").id, gone);
        m_plan.windows = kept;
    }
    const QList<RenderBtn> mid = planButtons(QRectF(0, 0, planSize(1).width(), CellH));
    check(mid.size() == 2 && mid.first().rect.width() == BtnH && planButtons(QRectF(0, 0, planSize(2).width(), CellH)).isEmpty(), QStringLiteral("тесные виды"));

    planDone(Plans::Due(m_plan.cur));
    check(item("первое").done && m_plan.on && m_plan.cur.text == QStringLiteral("второе"), QStringLiteral("«Готово»"));
    planSnooze(Plans::Due(m_plan.cur), at(12, 0, 20));
    check(!m_plan.on && !shown() && item("второе").snooze == at(12, 10, 20).toMSecsSinceEpoch(), QStringLiteral("отложить"));
    planTick(at(12, 10, 21));
    check(m_plan.on && m_plan.cur.at == at(12, 0) && m_plan.beeps == 2, QStringLiteral("отложенное вернулось"));

    planExpire(true);
    check(!m_plan.on && !shown() && planRows().size() == 1 && planRows().first().title == QStringLiteral("второе")
              && planRows().first().what == PanelWait::What::Plan && planRows().first().sub == TXT("Напоминание · %1").arg(clockText(at(12, 0))),
          QStringLiteral("минута — в «Ждёт вас»"));

    add("пропущенное", 9);
    planTick(at(12, 30));
    check(!m_plan.on && planRows().size() == 2 && m_plan.beeps == 2
              && planRows().first().sub == TXT("Напоминание пропущено · %1").arg(clockText(at(9, 0))),
          QStringLiteral("пропущенное — сразу в список, без звука"));

    const QList<PanelWait::Item> rows = planRows();
    restart();
    check(planRows() == rows && !m_plan.on && m_plan.beeps == 0, QStringLiteral("перезапуск потерял строки"));

    Plans::setDone(item("второе").id, today, true);
    planReconcile();
    check(planRows().size() == 1, QStringLiteral("сделано в календаре — строка осталась"));
    QList<Plans::Removed> removed;
    Plans::remove(item("пропущенное").id, removed);
    planReconcile();
    check(planRows().isEmpty() && !QFileInfo::exists(waitFile()), QStringLiteral("убрано из календаря — строка осталась"));

    add("отметят", 13);
    planTick(at(13, 0, 1));
    Plans::setDone(item("отметят").id, today, true);
    planReconcile();
    check(!m_plan.on && !shown(), QStringLiteral("сделано в календаре — островок остался"));
    add("перепишут", 14);
    planTick(at(14, 0, 1));
    Plans::Parsed p;
    p.text = QStringLiteral("переписали");
    p.day = today;
    p.time = QTime(14, 0);
    Plans::change(item("перепишут").id, p, at(14, 0, 2));
    planReconcile();
    check(m_plan.on && m_plan.cur.text == QStringLiteral("переписали"), QStringLiteral("переписали текст — островок должен остаться с новым"));
    p.time = QTime(18, 0);
    Plans::change(item("переписали").id, p, at(14, 0, 3));
    planReconcile();
    check(!m_plan.on && !shown(), QStringLiteral("перенесли на другое время — островок остался"));
    Plans::setDone(item("переписали").id, today, true);

    add("поверх игры", 15);
    m_fullscreen = true;
    planTick(at(15, 0, 1));
    check(m_plan.on && !shown() && m_plan.beeps == 3, QStringLiteral("полный экран: только звук"));
    planExpire(false);
    check(!m_plan.on && planRows().size() == 1, QStringLiteral("полный экран: через минуту в список"));
    m_fullscreen = false;
    removeWait(planRows().first()); // крестик
    check(planRows().isEmpty() && !item("поверх игры").done, QStringLiteral("крестик"));

    st.taskbarWait = false;
    add("без списка", 16);
    planTick(at(18, 0));
    check(m_plan.on && shown() && planRows().isEmpty() && !m_plan.reply->isActive() && m_plan.beeps == 3, QStringLiteral("без «Ждёт вас»: пропущенное островком, без звука"));
    planExpire(true);
    check(m_plan.on, QStringLiteral("без «Ждёт вас» островок ушёл сам"));
    restart();
    check(m_plan.on && shown() && m_plan.queue.size() == 1, QStringLiteral("без «Ждёт вас»: перезапуск"));

    // ---------- «2 из 3», дела без времени, привлечь внимание ----------
    // Повторы сигнала и дела без времени отдаёт PlanStore; здесь сигналы собираем руками
    const auto fresh = [this, &reset, &st] {
        reset();
        m_wait = WaitUi();
        QFile::remove(Plans::path());
        QFile::remove(waitFile());
        st.taskbarWait = true;
        m_plan.persist = true;
        relayout();
    };
    const auto dueFor = [&at, &item](const char* text, int hour) {
        Plans::Due d;
        d.id = item(text).id;
        d.text = QString::fromUtf8(text);
        d.at = at(hour, 0);
        return d;
    };
    const QString twoOfThree = TXT("%1 из %2").arg(2).arg(3);

    fresh();
    add("позвонить", 12);
    Plans::Due call = dueFor("позвонить", 12);
    call.n = 2;
    call.of = 3;
    planSignal({call});
    const int full = planSize(0).width(), noCount = planSize(0, false).width();
    check(full > noCount && planSize(1).width() < noCount, QStringLiteral("«2 из 3»: место только в полном виде"));
    const QList<RenderBtn> wide = planButtons(QRectF(0, 0, noCount, CellH));
    check(wide.size() == 2 && wide.first().rect.width() > BtnH, QStringLiteral("без «2 из 3» «Через 10 мин» остаётся словами"));
    check(planTip().contains(twoOfThree), QStringLiteral("«2 из 3» в подсказке"));
    m_plan.cur.of = Plans::UntilAnswer;
    check(planSize(0).width() == noCount && !planTip().contains(twoOfThree), QStringLiteral("«пока не отвечу» — без счёта"));
    m_plan.cur.of = 3;

    planExpire(true);
    check(planRows().size() == 1 && planRows().first().sub.contains(twoOfThree) && planUnseen(), QStringLiteral("в «Ждёт вас»: «2 из 3», не просмотрено"));
    const QList<PanelWait::Item> before = planRows();
    restart();
    check(planRows() == before && planUnseen(), QStringLiteral("перезапуск: «2 из 3» и непросмотренность на месте"));
    planSee();
    restart();
    check(!planUnseen(), QStringLiteral("просмотренное после перезапуска снова стало новым"));
    call.n = 3;
    planSignal({call});
    check(m_plan.on && planRows().isEmpty() && m_plan.cur.n == 3 && m_plan.seen.isEmpty() && m_plan.beeps == 1,
          QStringLiteral("повтор: строка снова островок, без двойника и снова новая"));
    planExpire(true);
    check(planRows().size() == 1 && planUnseen(), QStringLiteral("после повтора не просмотрено"));
    planRemove(planRows().first().key);
    check(planRows().isEmpty() && !item("позвонить").done, QStringLiteral("крестик не отмечает дело"));

    // Дело без времени
    fresh();
    const QDate deskDay = QDateTime::currentDateTime().addSecs(-Plans::DeskHour * 3600).date();
    Plans::Parsed note;
    note.text = QStringLiteral("подарки");
    note.day = deskDay;
    note.desk = true;
    Plans::add(note, QDateTime(deskDay, QTime(8, 0)));
    Plans::Due gift;
    gift.id = item("подарки").id;
    gift.text = note.text;
    gift.at = QDateTime(deskDay, QTime(Plans::DeskHour, 0));
    gift.plain = true;
    planSignal({gift});
    const int plainW = planSize(0).width();
    m_plan.cur.plain = false;
    check(planSize(0).width() > plainW, QStringLiteral("без времени: на островке нет часов"));
    m_plan.cur.plain = true;
    check(planItem(gift).sub == TXT("Напоминание · %1").arg(TXT("сегодня")) && PanelWait::when(planItem(gift), 0).isEmpty(),
          QStringLiteral("без времени: «Напоминание · сегодня»"));
    Plans::Due timed = gift;
    timed.plain = false;
    check(PanelWait::when(planItem(timed), 0).isEmpty(), QStringLiteral("время напоминания в строке один раз"));
    planReconcile();
    check(m_plan.on && m_plan.cur.plain, QStringLiteral("без времени: сочли устаревшим"));
    gift.target = {QStringLiteral("app"), QStringLiteral("name"), QStringLiteral("what")};
    gift.n = 2;
    gift.of = 5;
    m_plan.queue = {gift};
    planSave();
    restart();
    check(m_plan.listed.size() == 1 && m_plan.listed.first().plain && m_plan.listed.first().n == 2 && m_plan.listed.first().of == 5
              && m_plan.listed.first().target == gift.target,
          QStringLiteral("plans-wait.json: n, of, plain, target"));
    note.time = QTime(10, 0);
    Plans::change(gift.id, note, QDateTime(deskDay, QTime(8, 0)));
    planReconcile();
    check(planRows().isEmpty(), QStringLiteral("делу назначили время — строка без времени осталась"));
    {
        QFile f(waitFile());
        if (f.open(QIODevice::WriteOnly))
            f.write("{\"items\":[{\"id\":\"x\",\"at\":1000,\"text\":\"t\",\"missed\":true}]}");
    }
    reset();
    planRestore();
    check(m_plan.listed.size() == 1 && m_plan.listed.first().n == 1 && m_plan.listed.first().of == 1 && !m_plan.listed.first().plain
              && m_plan.listed.first().target.empty() && planUnseen(),
          QStringLiteral("старый plans-wait.json не читается"));

    // Режимы внимания: таймер идёт, только пока есть что двигать
    st.noMotion = false;
    m_previewAnim = true; // окна нет на экране: без этого canAnimate() == false
    const auto signal = [this, &fresh, &add, &dueFor](int attention) {
        Settings::get().taskbarAttention = attention;
        fresh();
        add("внимание", 12);
        planSignal({dueFor("внимание", 12)});
    };
    const auto moving = [this] { return m_plan.anim && m_plan.anim->isActive(); };
    const auto drops = [this] { return std::count_if(m_wait.flights.cbegin(), m_wait.flights.cend(), [](const WaitUi::Flight& f) { return f.plan; }); };
    const auto toList = [this] {
        planExpire(true);
        planCatch(keyOf(m_plan.flying.value(0))); // капля до «Ждёт вас» долетела
        m_wait.flights.clear();
        m_wait.items = planRows(); // в проверке окно «для снимка»: сам список не собирается
        relayout();
    };

    signal(0);
    check(drops() == 1 && m_plan.popAt > 0 && planPop().alpha == 0 && planGlow() == 0 && moving(), QStringLiteral("«Заметно»: капля из часов, островок ждёт её"));
    m_plan.popAt = 0;
    m_wait.flights.clear();
    m_plan.glowMs = GlowMs / 2;
    check(planGlow() > 0.99, QStringLiteral("«Заметно»: пик света"));
    m_press.item = phantomItem(PlanId);
    m_plan.animAt -= 50;
    planAnimStep();
    check(m_plan.glowMs == GlowMs / 2, QStringLiteral("под курсором мигание не замерло"));
    m_press = {};
    m_plan.animAt -= 50;
    planAnimStep();
    check(m_plan.glowMs > GlowMs / 2 && moving(), QStringLiteral("мигание не идёт"));
    m_fullscreen = true;
    planAnim();
    check(!moving(), QStringLiteral("полный экран: таймер не остановился"));
    m_fullscreen = false;
    planAnim();
    check(moving(), QStringLiteral("после полного экрана мигание не вернулось"));
    toList();
    m_plan.pulseMs = PulseMs / 2;
    check(!m_plan.on && planRows().size() == 1 && moving() && planPulse() > 0.99, QStringLiteral("«Заметно»: точка не пульсирует"));
    planSee();
    check(!moving() && planPulse() == 0, QStringLiteral("список открыли — точка не успокоилась"));

    signal(1);
    check(drops() == 0 && m_plan.popAt == 0 && moving(), QStringLiteral("«Спокойно»: без капли, островок светлеет"));
    m_plan.glowMs = OnceMs / 2;
    check(planGlow() > 0.99, QStringLiteral("«Спокойно»: пик света"));
    m_plan.glowMs = OnceMs;
    planAnim();
    check(!moving() && planGlow() == 0, QStringLiteral("«Спокойно»: посветлел не один раз"));
    toList();
    check(planUnseen() && !moving() && planPulse() == 0, QStringLiteral("«Спокойно»: точка пульсирует"));

    signal(2);
    m_plan.glowMs = GlowMs / 2;
    check(drops() == 0 && !moving() && planGlow() == 0 && m_plan.beeps == 1, QStringLiteral("«Выкл.»: движение есть или пропал звук"));
    toList();
    check(drops() == 0 && m_wait.flights.isEmpty() && !moving() && planPulse() == 0, QStringLiteral("«Выкл.»: полёт или пульс"));

    st.noMotion = true;
    signal(0);
    check(m_plan.on && shown() && drops() == 0 && m_plan.popAt == 0 && !moving(), QStringLiteral("анимации выключены: островок просто появляется"));
    m_previewAnim = false;

    // Когда человек сел за компьютер
    {
        PanelWait::Seat s;
        const qint64 t = 1'000'000'000, min = 60000;
        check(!PanelWait::sit(s, t, t - 5000), QStringLiteral("сел: после старта ввода ещё не было"));
        check(PanelWait::sit(s, t + 10000, t + 8000) && s.satAt == t + 8000, QStringLiteral("сел: первый ввод после старта"));
        check(PanelWait::sit(s, t + 9 * min, t + 9 * min - 1000) && s.satAt == t + 8000, QStringLiteral("сел: перерыв меньше 15 минут — не считается"));
        check(!PanelWait::sit(s, t + 20 * min, t + 9 * min - 1000), QStringLiteral("сел: человека нет"));
        check(PanelWait::sit(s, t + 30 * min, t + 30 * min - 1000) && s.satAt == t + 30 * min - 1000, QStringLiteral("сел: вернулся после перерыва"));
        s.since = t + 33 * min; // проснулись
        check(!PanelWait::sit(s, t + 33 * min + 5000, t + 30 * min - 1000), QStringLiteral("сел: после сна ввода ещё не было"));
        check(PanelWait::sit(s, t + 34 * min, t + 34 * min - 1000) && s.satAt == t + 34 * min - 1000, QStringLiteral("сел: первый ввод после сна"));
    }

    // ---------- дела, которые что-то открывают: плашка ----------
    st.noMotion = true;
    st.taskbarAttention = 0;
    const QString project = QDir::toNativeSeparators(tmp.filePath(QStringLiteral("проект.aep")));
    const QString moved = QDir::toNativeSeparators(tmp.filePath(QStringLiteral("переехал.aep")));
    for (const QString& path : {project, moved})
    {
        QFile f(path);
        check(f.open(QIODevice::WriteOnly), QStringLiteral("временный файл проекта"));
    }
    const QString meet = QStringLiteral("https://meet.google.com/abc-defg-hij");
    int opened = 0;
    bool busy = false;
    const auto hook = [this, &opened, &busy] { // запуск подменён: только считаем
        m_plan.open = [&opened](const Plans::Target& t, const QString&) {
            const PlanOpen::Result r = PlanOpen::check(t);
            opened += r == PlanOpen::Result::Ok ? 1 : 0;
            return r;
        };
        m_plan.busy = [&busy] { return busy; };
    };
    const auto clean = [&fresh, &hook, &opened, &busy] {
        fresh();
        hook();
        opened = 0;
        busy = false;
    };
    const auto addOpen = [&at, today](const char* text, const QString& what) {
        Plans::Parsed p;
        p.text = QString::fromUtf8(text);
        p.day = today;
        p.time = QTime(12, 0);
        p.target.what = what;
        Plans::add(p, at(11, 0));
    };
    const auto box = [this](PlanBox::Kind kind) { return m_plan.boxes.size() == 1 && m_plan.boxes.first().kind == kind; };
    const auto answer = [this, &at](bool primary, int minute = 0) {
        planBoxClick(m_plan.boxes.value(0).due.id, primary, at(12, minute, 10));
    };
    const auto sub = [this] { return m_plan.boxes.isEmpty() ? QString() : planBoxView(m_plan.boxes.first()).sub; };
    const auto buttons = [this](const QString& left, const QString& right) {
        if (m_plan.boxes.isEmpty())
            return false;
        const PlanPlate::View v = planBoxView(m_plan.boxes.first());
        return v.secondary == left && v.primary == right;
    };
    const QString noon = clockText(at(12, 0)), name = QStringLiteral("Google Meet");

    clean();
    addOpen("созвон", meet);
    planTick(at(11, 58));
    check(m_plan.boxes.isEmpty() && !m_plan.boxTick, QStringLiteral("плашка раньше времени"));
    planTick(at(11, 59));
    check(box(PlanBox::Warn) && sub() == TXT("через 1 мин откроется %1").arg(name) && !m_plan.on && !shown() && opened == 0 && m_plan.beeps == 0
              && m_plan.boxTick->isActive() && !QFileInfo::exists(waitFile()),
          QStringLiteral("предупреждение за минуту"));
    planTick(at(11, 59, 30));
    check(box(PlanBox::Warn), QStringLiteral("предупредили дважды"));
    planTick(at(12, 0, 1));
    check(box(PlanBox::Opened) && sub() == TXT("%1 · открыт %2").arg(noon, name) && opened == 1 && m_plan.beeps == 1 && !m_plan.on && !shown()
              && QFileInfo::exists(waitFile()),
          QStringLiteral("срок: предупреждение становится плашкой срока"));
    planTick(at(12, 0, 30));
    planReconcile();
    check(box(PlanBox::Opened) && opened == 1 && !m_plan.on, QStringLiteral("открыли не один раз"));
    answer(true); // «ОК»
    planTick(at(12, 1));
    check(m_plan.boxes.isEmpty() && !item("созвон").done && !m_plan.boxTick->isActive() && !QFileInfo::exists(waitFile()) && opened == 1 && !m_plan.on,
          QStringLiteral("«ОК»: плашка уходит, дело не отмечено, таймер стоит"));

    clean();
    addOpen("не открывать", meet);
    planTick(at(11, 59));
    answer(false);
    check(m_plan.boxes.isEmpty() && opened == 0, QStringLiteral("«Не открывать»: плашка осталась"));
    planTick(at(12, 0, 1));
    check(m_plan.on && shown() && m_plan.boxes.isEmpty() && opened == 0 && m_plan.beeps == 1, QStringLiteral("«Не открывать»: в срок нужен островок"));

    clean();
    addOpen("сейчас", meet);
    planTick(at(11, 59));
    planBoxClick(item("сейчас").id, true, at(11, 59, 20));
    check(box(PlanBox::Opened) && opened == 1 && sub() == TXT("%1 · открыт %2").arg(noon, name), QStringLiteral("«Сейчас»"));
    planTick(at(12, 0, 1));
    check(box(PlanBox::Opened) && opened == 1 && m_plan.beeps == 0 && !m_plan.on, QStringLiteral("«Сейчас»: в срок должна быть тишина"));

    clean();
    addOpen("отсрочка", meet);
    planTick(at(12, 0, 1));
    answer(false); // «Через 10 мин», нажали в 12:00:10
    check(m_plan.boxes.isEmpty() && item("отсрочка").snooze == at(12, 10, 10).toMSecsSinceEpoch(), QStringLiteral("«Через 10 мин»"));
    planTick(at(12, 9, 30));
    check(box(PlanBox::Warn) && sub() == TXT("сейчас откроется %1").arg(name) && opened == 1, QStringLiteral("перед отложенным — снова предупреждение"));
    planTick(at(12, 10, 11));
    check(box(PlanBox::Opened) && opened == 2 && !m_plan.on, QStringLiteral("отложенное открылось снова"));

    clean();
    addOpen("поверх показа", meet);
    busy = true;
    planTick(at(11, 59));
    check(box(PlanBox::Warn) && !m_plan.boxes.first().shown, QStringLiteral("полный экран: предупреждение на экране"));
    planTick(at(12, 0, 1));
    check(box(PlanBox::Held) && !m_plan.boxes.first().shown && opened == 0 && m_plan.beeps == 1 && !m_plan.on, QStringLiteral("полный экран: только звук"));
    busy = false;
    planBoxSync();
    check(m_plan.boxes.first().shown && sub() == TXT("%1 · не открыто, был полный экран").arg(noon) && opened == 0,
          QStringLiteral("после полного экрана — «не открыто»"));
    check(buttons(TXT("ОК"), TXT("Открыть")), QStringLiteral("не открыто: светлая кнопка — «Открыть»"));
    answer(true); // «Открыть»
    check(m_plan.boxes.isEmpty() && opened == 1 && !item("поверх показа").done, QStringLiteral("«Открыть»"));

    clean();
    addOpen("проспали", meet);
    planTick(at(11, 59));
    planTick(at(12, 30));
    check(m_plan.boxes.isEmpty() && opened == 0 && planRows().size() == 1 && m_plan.beeps == 0, QStringLiteral("пропущенное открывать нельзя"));

    clean();
    addOpen("удалят", meet);
    addOpen("отметят", meet);
    addOpen("перенесут", meet);
    planTick(at(12, 0, 1));
    check(m_plan.boxes.size() == 3 && opened == 3, QStringLiteral("три дела — три плашки"));
    QList<Plans::Removed> gone;
    Plans::remove(item("удалят").id, gone);
    Plans::setDone(item("отметят").id, today, true);
    Plans::Parsed later;
    later.text = QStringLiteral("перенесут");
    later.day = today;
    later.time = QTime(18, 0);
    later.target.what = meet;
    Plans::change(item("перенесут").id, later, at(12, 0, 5));
    planReconcile();
    check(m_plan.boxes.isEmpty() && !QFileInfo::exists(waitFile()), QStringLiteral("убрали из календаря — плашка осталась"));

    clean();
    for (const char* text : {"раз", "два", "три", "четыре"})
        addOpen(text, meet);
    planTick(at(12, 0, 1));
    const auto visible = [this] { return std::count_if(m_plan.boxes.cbegin(), m_plan.boxes.cend(), [](const PlanBox& b) { return b.shown; }); };
    check(m_plan.boxes.size() == 4 && visible() == 3 && !m_plan.boxes.last().shown && m_plan.beeps == 1, QStringLiteral("не больше трёх плашек"));
    answer(true);
    check(m_plan.boxes.size() == 3 && visible() == 3, QStringLiteral("четвёртая не дождалась очереди"));

    clean();
    addOpen("проект", project + QStringLiteral(".нет"));
    planTick(at(12, 0, 1));
    check(box(PlanBox::NoFile) && sub() == TXT("%1 · файл не найден").arg(noon) && opened == 0 && m_plan.beeps == 1, QStringLiteral("файл не найден"));
    QString asked;
    m_plan.pick = [&asked, &moved](const QString& dir) {
        asked = dir;
        return moved;
    };
    check(buttons(TXT("ОК"), TXT("Указать")), QStringLiteral("файл не найден: светлая кнопка — «Указать»"));
    answer(true); // «Указать»
    planReconcile();
    check(box(PlanBox::Opened) && opened == 1 && item("проект").target.what == moved && asked == QDir::fromNativeSeparators(tmp.path()),
          QStringLiteral("«Указать»: новый файл записан и открыт"));

    clean();
    addOpen("программы нет", project);
    {
        Plans::Target t = item("программы нет").target;
        t.app = tmp.filePath(QStringLiteral("нет.exe"));
        Plans::setTarget(item("программы нет").id, t);
    }
    planTick(at(12, 0, 1));
    check(box(PlanBox::NoApp) && sub() == TXT("%1 · программа не найдена").arg(noon) && opened == 0, QStringLiteral("программа не найдена"));
    check(buttons(TXT("ОК"), TXT("Указать")), QStringLiteral("программа не найдена: светлая кнопка — «Указать»"));
    Plans::Target fixed = item("программы нет").target;
    fixed.app.clear();
    Plans::setTarget(item("программы нет").id, fixed);
    planReconcile();
    check(m_plan.boxes.isEmpty(), QStringLiteral("исправили в календаре — плашка «не найдено» осталась"));

    clean();
    addOpen("просто ок", project + QStringLiteral(".нет"));
    planTick(at(12, 0, 1));
    asked.clear();
    m_plan.pick = [&asked](const QString&) { // настоящий выбор файла в проверке не открывать
        asked = QStringLiteral("спросили");
        return QString();
    };
    answer(false); // «ОК» — левая: файл не спрашивают, дело не отмечено
    check(m_plan.boxes.isEmpty() && asked.isEmpty() && opened == 0 && !item("просто ок").done, QStringLiteral("«ОК» слева: плашка уходит без выбора файла"));
    for (const PlanBox::Kind k : {PlanBox::Warn, PlanBox::Opened, PlanBox::Refused})
    {
        PlanBox b;
        b.kind = k;
        const PlanPlate::View v = planBoxView(b);
        check(k == PlanBox::Warn     ? v.secondary == TXT("Не открывать") && v.primary == TXT("Сейчас")
              : k == PlanBox::Opened ? v.secondary == TXT("Через 10 мин") && v.primary == TXT("ОК")
                                     : v.secondary == TXT("ОК") && v.primary == TXT("Указать"),
              QStringLiteral("кнопки плашки, вид %1").arg(int(k)));
    }

    clean();
    addOpen("перезапуск", meet);
    planTick(at(12, 0, 1));
    restart();
    hook();
    planTick(at(12, 0, 40));
    check(m_plan.boxes.isEmpty() && opened == 1 && planRows().size() == 1 && m_plan.listed.first().target.what == meet && !m_plan.on,
          QStringLiteral("перезапуск: без второго открытия, дело в «Ждёт вас»"));

    { // «Отложить»: капля в часы
        clean();
        add("в часы", 12);
        planTick(at(12, 0, 1));
        const auto undo = qScopeGuard(stageFlights(m_items));
        m_snoozeText.clear();
        const QString due = TXT("в %1").arg(QStringLiteral("12:10"));
        check(m_plan.on && !shownRect(PlanId).isEmpty(), QStringLiteral("островок перед откладыванием"));
        planSnooze(Plans::Due(m_plan.cur), at(12, 0, 20));
        check(!m_plan.on && item("в часы").snooze == at(12, 10, 20).toMSecsSinceEpoch(), QStringLiteral("отложено сразу"));
        check(m_hops.size() == 1 && m_hops.first().to == QLatin1String("clock") && m_hops.first().ms == 500 && m_snoozeText.isEmpty(), QStringLiteral("капля в часы"));
        check(landHops() == 1 && m_hops.isEmpty() && m_snoozeText == due, QStringLiteral("долетела один раз — в часах новое время"));
        st.noMotion = true;
        m_snoozeText.clear();
        flySnooze(QRectF(100, 10, 120, 40), at(12, 10));
        check(m_hops.isEmpty() && m_snoozeText == due, QStringLiteral("без анимаций — время сразу"));
        m_snoozeText.clear();
        ++m_snoozeSerial;
    }

    reset();
    Plans::setTestPath(QString());
    st.taskbarWait = savedWait;
    st.taskbarMode = savedMode;
    st.taskbarAttention = savedAttention;
    st.noMotion = savedAnimation;
    m_items = savedItems;
    m_state = savedState;
    m_wait = savedUi;
    m_islSnap.clear();
    QWidget::resize(savedSize);
    relayout();
    snapAnim();
}
