#include "TimerWidget.h"
#include "ClickWatch.h"
#include "../Glyphs.h"
#include "../Lang.h"
#include "../Skin.h"
#include "../Theme.h"
#include "../WaitLogic.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QToolTip>
#include <QWheelEvent>
#include <QWindow>
#include <cmath>

namespace
{
constexpr int Pad = 12;
constexpr int PadBottom = 14;     // снизу место под уголок растягивания
constexpr int Gap = 8;
constexpr int TabH = 28;
constexpr int BtnH = 32;
constexpr int SmallBtnH = 28;
constexpr int LapRowH = 22, LapRowBig = 30;
constexpr int RingMax = 340;
constexpr int RunRowH = 28;
constexpr qint64 WorkMs = 25 * 60 * 1000;
constexpr qint64 BreakMs = 5 * 60 * 1000;
constexpr qint64 MinTimerMs = 60 * 1000;
constexpr qint64 MaxTimerMs = 24 * 3600 * 1000;   // как у разбора TimerFile::parseTime
constexpr qint64 FlashMs = 4000;

enum Act
{
    ActTab0 = 0, ActTab1, ActTab2,
    ActStart = 10, ActReset, ActSkip, ActLap, ActMinus, ActPlus,
    ActPreset = 100,  // + минуты
    ActRun = 1000, ActRunDel = 1100   // + номер таймера панели
};

QFont sized(int px, int weight = QFont::Normal)
{
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}

// Текст с «табличными» цифрами: каждая цифра в ячейке по самой широкой, ширина не меняется при смене цифр
void drawTabular(QPainter& p, const QRect& r, Qt::Alignment h, const QString& s)
{
    const QFontMetrics fm(p.font());
    int digW = 0;
    for (QChar ch = u'0'; ch <= u'9'; ch = QChar(ch.unicode() + 1))
        digW = qMax(digW, fm.horizontalAdvance(ch));
    int w = 0;
    for (const QChar c : s)
        w += c.isDigit() ? digW : fm.horizontalAdvance(c);
    int x = h & Qt::AlignRight ? r.right() + 1 - w : h & Qt::AlignLeft ? r.left() : r.left() + (r.width() - w) / 2;
    const int base = r.top() + (r.height() + fm.ascent() - fm.descent()) / 2;
    for (const QChar c : s)
    {
        const int cw = c.isDigit() ? digW : fm.horizontalAdvance(c);
        p.drawText(QPoint(x + (cw - fm.horizontalAdvance(c)) / 2, base), QString(c));
        x += cw;
    }
}

QString statePath()
{
    return TimerFile::path();
}

QString fmtHms(qint64 sec)
{
    const int h = int(sec / 3600), m = int(sec / 60 % 60), s = int(sec % 60);
    if (h > 0)
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
}

QString fmtCountdown(qint64 ms)
{
    return fmtHms((ms + 999) / 1000);
}

QString fmtLap(qint64 ms)
{
    return QStringLiteral("%1.%2").arg(fmtHms(ms / 1000)).arg(int(ms / 10 % 100), 2, 10, QLatin1Char('0'));
}
}

TimerWidget::TimerWidget(QWidget* owner)
    : WidgetBase(owner)
{
    m_clock.start();
    setMouseTracking(true);

    m_pomo.total = m_pomo.left = WorkMs;
    m_timer.total = m_timer.left = 5 * 60 * 1000;
    for (Countdown* c : {&m_pomo, &m_timer})
    {
        c->alarm = new QTimer(this);
        c->alarm->setSingleShot(true);
        c->alarm->setTimerType(Qt::PreciseTimer);
    }
    connect(m_pomo.alarm, &QTimer::timeout, this, [this] { finish(m_pomo, true); });
    connect(m_timer.alarm, &QTimer::timeout, this, [this] { finish(m_timer, false); });

    m_tick.setInterval(250);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        const qint64 now = nowMs();
        if (m_pomo.running || m_timer.running || m_swRunning || m_pomo.flashUntil + 400 > now || m_timer.flashUntil + 400 > now || (m_mode == 1 && !m_runs.isEmpty()))
            update();
    });
    loadState();
    reloadRuns();
    watchState();
    resize(defaultSize());
    m_click = new ClickWatch(this, [this](QPoint at) {
        if (editable() && m_digitsRect.contains(at))
            beginEdit();
    });
}

void TimerWidget::watchState()
{
    const QString folder = QFileInfo(statePath()).absolutePath();
    QDir().mkpath(folder);
    // Файл заменяется целиком, поэтому следим за папкой
    auto* watch = new QFileSystemWatcher({folder}, this);
    auto* later = new QTimer(this);
    later->setSingleShot(true);
    later->setInterval(100);
    connect(watch, &QFileSystemWatcher::directoryChanged, later, qOverload<>(&QTimer::start));
    connect(later, &QTimer::timeout, this, &TimerWidget::reloadState);
    connect(later, &QTimer::timeout, this, &TimerWidget::reloadRuns);
}

void TimerWidget::reloadRuns()
{
    if (m_noPersist)
        return;
    m_runs = TimerFile::readAll();
    m_runs.removeIf([](const TimerFile::Run& r) { return !r.key.startsWith(QLatin1Char('#')); }); // свой таймер виджета — в кольце
    update();
}

void TimerWidget::reloadState()
{
    if (m_noPersist)
        return;
    const QByteArray raw = TimerFile::readRaw();
    if (raw.isEmpty() || raw == m_disk || QJsonDocument::fromJson(raw).object().isEmpty())
        return; // своя же запись или файл другого виджета
    for (Countdown* c : {&m_pomo, &m_timer})
    {
        c->running = false;
        c->alarm->stop();
        c->flashUntil = 0;
    }
    m_swRunning = false;
    m_laps.clear();
    m_lapScroll = 0;
    loadState();
    if (m_mode != 1 || m_timer.running)
        endEdit(false);
    update();
}

// ---- состояние в файле: метки конца хранятся как абсолютное время, поэтому переживают перезапуск меню ----

void TimerWidget::saveState() const
{
    if (m_noPersist)
        return;
    const qint64 now = nowMs(), wall = QDateTime::currentMSecsSinceEpoch();
    auto cd = [&](const Countdown& c) {
        return QJsonObject{{QLatin1String("running"), c.running},
                           {QLatin1String("endWall"), double(wall + (c.endAt - now))},
                           {QLatin1String("left"), double(c.left)},
                           {QLatin1String("total"), double(c.total)}};
    };
    QJsonArray laps;
    for (qint64 l : m_laps)
        laps.append(double(l));
    const QJsonObject o{{QLatin1String("mode"), m_mode},
                        {QLatin1String("phaseWork"), m_phaseWork},
                        {QLatin1String("cycles"), m_cycles},
                        {QLatin1String("pomo"), cd(m_pomo)},
                        {QLatin1String("timer"), cd(m_timer)},
                        {QLatin1String("swRunning"), m_swRunning},
                        {QLatin1String("swStartWall"), double(wall - (now - m_swStart))},
                        {QLatin1String("swAcc"), double(m_swAcc)},
                        {QLatin1String("laps"), laps}};
    const QString path = statePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly))
    {
        const QByteArray raw = QJsonDocument(o).toJson(QJsonDocument::Compact);
        f.write(raw);
        if (f.commit())
            m_disk = raw;
    }
}

void TimerWidget::loadState()
{
    m_disk = TimerFile::readRaw();
    const QJsonObject o = QJsonDocument::fromJson(m_disk).object();
    if (o.isEmpty())
        return;
    const qint64 now = nowMs(), wall = QDateTime::currentMSecsSinceEpoch();
    auto num = [](const QJsonValue& v, qint64 def) {
        const double d = v.toDouble(double(def));
        return std::isfinite(d) ? qint64(d) : def;
    };

    m_mode = qBound(0, o.value(QLatin1String("mode")).toInt(0), 2);
    m_phaseWork = o.value(QLatin1String("phaseWork")).toBool(true);
    m_cycles = qBound(0, o.value(QLatin1String("cycles")).toInt(0), 9999);

    // Обратный отсчёт: идущий пересчитываем по часам; если конец прошёл, пока меню было закрыто, — без сигнала
    auto loadCd = [&](Countdown& c, const QJsonObject& j, qint64 minTotal, qint64 maxTotal) {
        c.total = qBound(minTotal, num(j.value(QLatin1String("total")), minTotal), maxTotal);
        c.left = qBound<qint64>(0, num(j.value(QLatin1String("left")), c.total), c.total);
        if (!j.value(QLatin1String("running")).toBool(false))
            return;
        const qint64 rem = num(j.value(QLatin1String("endWall")), 0) - wall;
        if (rem <= 0)
        {
            c.left = 0;
            return;
        }
        c.left = qMin(rem, c.total);
        c.endAt = now + c.left;
        c.running = true;
        c.alarm->start(int(c.left));
    };
    loadCd(m_pomo, o.value(QLatin1String("pomo")).toObject(), BreakMs, WorkMs);
    loadCd(m_timer, o.value(QLatin1String("timer")).toObject(), 1000, MaxTimerMs);   // своё время бывает и короче минуты
    // Помодоро: длина фазы строго по фазе
    if (m_pomo.total != phaseMs())
    {
        m_pomo.running = false;
        m_pomo.alarm->stop();
        m_pomo.total = m_pomo.left = phaseMs();
    }
    else if (!m_pomo.running && m_pomo.left <= 0)
    {
        // фаза закончилась, пока меню было закрыто: переходим к следующей
        if (m_phaseWork)
            ++m_cycles;
        m_phaseWork = !m_phaseWork;
        m_pomo.total = m_pomo.left = phaseMs();
    }

    m_swAcc = qBound<qint64>(0, num(o.value(QLatin1String("swAcc")), 0), 365LL * 24 * 3600 * 1000);
    if (o.value(QLatin1String("swRunning")).toBool(false))
    {
        const qint64 ran = wall - num(o.value(QLatin1String("swStartWall")), wall);
        if (ran >= 0 && ran < 365LL * 24 * 3600 * 1000)
        {
            m_swStart = now - ran;
            m_swRunning = true;
        }
    }
    for (const QJsonValue& v : o.value(QLatin1String("laps")).toArray())
    {
        if (m_laps.size() >= 1000)
            break;
        m_laps.append(qMax<qint64>(0, num(v, 0)));
    }
}

void TimerWidget::setTestState(int mode)
{
    m_noPersist = true;   // снимки не пишут состояние в файл
    m_mode = mode;
    if (mode == 0)
    {
        m_cycles = 2;
        m_pomo.running = true;
        m_pomo.endAt = nowMs() + 17 * 60 * 1000 + 23000;
    }
    else if (mode == 1)
    {
        m_timer.total = 10 * 60 * 1000;
        m_timer.left = 6 * 60 * 1000 + 42000;
        m_runs = {{1000000 + 432000, 600000, 0, QStringLiteral("#1"), TXT("Рендер")}, {0, 1500000, 550000, QStringLiteral("#2"), TXT("Перерыв"), 1}};
    }
    else
    {
        m_swAcc = 754321;
        m_laps = {61200, 140500, 251000, 403900, 560100, 754321};
    }
    update();
}

QString TimerWidget::widgetTitle()
{
    return TXT("Таймер");
}

void TimerWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    m_hover = -1;
    if (!isFolded())
        m_tick.start();
}

void TimerWidget::hideEvent(QHideEvent* e)
{
    endEdit(false);
    m_tick.stop();
    WidgetBase::hideEvent(e);
}

qint64 TimerWidget::phaseMs() const
{
    return m_phaseWork ? WorkMs : BreakMs;
}

qint64 TimerWidget::swElapsed(qint64 now) const
{
    return m_swAcc + (m_swRunning ? now - m_swStart : 0);
}

void TimerWidget::startStop(Countdown& c)
{
    const qint64 now = nowMs();
    if (c.running)
    {
        c.left = c.remaining(now);
        c.running = false;
        c.alarm->stop();
    }
    else
    {
        if (c.left <= 0)
            c.left = c.total;
        c.endAt = now + c.left;
        c.running = true;
        c.flashUntil = 0;
        c.alarm->start(int(c.left));
    }
}

void TimerWidget::finish(Countdown& c, bool pomo)
{
    c.running = false;
    c.flashUntil = nowMs() + FlashMs;
    static QElapsedTimer lastBeep;   // тот же таймер может стоять и в меню, и на рабочем столе — звук один
    if (!lastBeep.isValid() || lastBeep.elapsed() > 1000)
        QApplication::beep();
    lastBeep.start();
    if (pomo)
    {
        if (m_phaseWork)
            ++m_cycles;
        m_phaseWork = !m_phaseWork;
        c.total = c.left = phaseMs();
    }
    else
        c.left = 0;
    saveState();
    update();
}

void TimerWidget::adjustTimer(qint64 delta)
{
    Countdown& c = m_timer;
    const qint64 now = nowMs();
    const qint64 base = c.running ? c.remaining(now) : (c.left > 0 ? c.left : c.total);
    c.total = qBound(MinTimerMs, c.total + delta, MaxTimerMs);
    const qint64 nl = qBound<qint64>(1000, base + delta, MaxTimerMs);
    c.flashUntil = 0;
    if (c.running)
    {
        c.endAt = now + nl;
        c.alarm->start(int(nl));
    }
    else
        c.left = nl;
    if (c.total < nl)
        c.total = nl;
}

void TimerWidget::setPreset(int minutes)
{
    m_timer.running = false;
    m_timer.alarm->stop();
    m_timer.total = m_timer.left = qint64(minutes) * 60 * 1000;
    m_timer.flashUntil = 0;
}

void TimerWidget::act(int a)
{
    const qint64 now = nowMs();
    if (a >= ActRun)
    {
        const TimerFile::Run r = m_runs.value(a % 100);
        if (r.total > 0 && !m_noPersist)
            TimerFile::apply(r.key, a >= ActRunDel ? TimerFile::Act::Reset : r.paused() ? TimerFile::Act::Resume : TimerFile::Act::Pause);
        reloadRuns();
        return;
    }
    if (a >= ActTab0 && a <= ActTab2)
    {
        m_mode = a;
        m_hover = -1;
    }
    else if (a >= ActPreset)
        setPreset(a - ActPreset);
    else if (a == ActStart)
    {
        if (m_mode == 0)
            startStop(m_pomo);
        else if (m_mode == 1)
            startStop(m_timer);
        else if (m_swRunning)
        {
            m_swAcc += now - m_swStart;
            m_swRunning = false;
        }
        else
        {
            m_swStart = now;
            m_swRunning = true;
        }
    }
    else if (a == ActReset)
    {
        if (m_mode == 0)
        {
            m_pomo.running = false;
            m_pomo.alarm->stop();
            m_phaseWork = true;
            m_cycles = 0;
            m_pomo.total = m_pomo.left = WorkMs;
            m_pomo.flashUntil = 0;
        }
        else if (m_mode == 1)
        {
            m_timer.running = false;
            m_timer.alarm->stop();
            m_timer.left = m_timer.total;
            m_timer.flashUntil = 0;
        }
        else
        {
            m_swRunning = false;
            m_swAcc = 0;
            m_laps.clear();
            m_lapScroll = 0;
        }
    }
    else if (a == ActSkip)
    {
        m_pomo.running = false;
        m_pomo.alarm->stop();
        m_phaseWork = !m_phaseWork;
        m_pomo.total = m_pomo.left = phaseMs();
        m_pomo.flashUntil = 0;
    }
    else if (a == ActLap)
    {
        if (m_swRunning)
        {
            m_laps.append(swElapsed(now));
            m_lapScroll = 0;
        }
    }
    else if (a == ActMinus)
        adjustTimer(-60 * 1000);
    else if (a == ActPlus)
        adjustTimer(60 * 1000);
    saveState();
    update();
}

// ---- своё время: поле на месте цифр (клавиатура в безфокусном окне — как в NotesWidget) ----

void TimerWidget::openField(const QString& text)
{
    m_bad = false;
    m_digitsHot = false;
    unsetCursor();
    m_field = new QLineEdit(this);
    m_field->setText(text);
    m_field->setMaxLength(12);
    m_field->setAlignment(Qt::AlignCenter);
    m_field->setContextMenuPolicy(Qt::NoContextMenu);
    m_field->setAccessibleName(TXT("Время таймера"));
    m_field->setFont(sized(m_digitsPx, QFont::DemiBold));
    m_field->setStyleSheet(QStringLiteral("QLineEdit{color:%1;background:%2;border:1px solid %3;border-radius:8px;padding:0;selection-background-color:%4;selection-color:%5;}")
                               .arg(Theme::TextColor.css(), Theme::TileBg.css(), Theme::SubText.css(), Theme::Rgba::from(Theme::controlFill(), 255).css(),
                                    Theme::onControl().name()));
    m_field->setGeometry(m_fieldRect);
    m_field->selectAll();
    m_field->show();
    connect(m_field, &QLineEdit::textEdited, this, [this] {
        if (m_bad)
        {
            m_bad = false;
            update();
        }
    });
    update();
}

void TimerWidget::beginEdit()
{
    QWindow* w = isDocked() ? nullptr : windowHandle();
    if (m_field || (!isDocked() && !w))
        return;
    const qint64 now = nowMs();
    openField(fmtCountdown(m_timer.left > 0 ? m_timer.remaining(now) : m_timer.total));
    m_holding = true;
    emit busyChanged(true);   // меню: «занято», не закрываться, пока мы забираем активность
    if (w)
    {
        w->setFlag(Qt::WindowDoesNotAcceptFocus, false);
        w->requestActivate();
    }
    m_field->setFocus(Qt::MouseFocusReason);
    m_field->installEventFilter(this);
    new OutsideWatch(m_field, [this] { endEdit(false); });
}

void TimerWidget::endEdit(bool giveBackToMenu)
{
    QLineEdit* f = std::exchange(m_field, nullptr);
    if (!f)
        return;
    f->removeEventFilter(this);
    f->clearFocus();
    f->hide();
    f->deleteLater();
    m_bad = false;
    if (QWindow* w = isDocked() ? nullptr : windowHandle())
        w->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    if (giveBackToMenu && parentWidget() && !isDocked())
        if (QWindow* mw = parentWidget()->window()->windowHandle())
            mw->requestActivate();
    if (std::exchange(m_holding, false))
        emit busyChanged(false);
    update();
}

bool TimerWidget::startEntered(const QString& text)
{
    const qint64 ms = TimerFile::parseTime(text);
    if (ms < 1000 || ms > MaxTimerMs)
        return false;
    setPreset(0);
    m_timer.total = m_timer.left = ms;
    startStop(m_timer);
    saveState();
    update();
    return true;
}

bool TimerWidget::event(QEvent* e)
{
    // Активность ушла (клик в другое окно) — поле закрываем, окно снова безфокусное
    if (e->type() == QEvent::WindowDeactivate && m_field)
        endEdit(false);
    if (e->type() == QEvent::ToolTip) // у кнопки-значка подсказка — её слово
    {
        const auto* he = static_cast<QHelpEvent*>(e);
        if (const int i = hitButton(he->pos()); i >= 0 && m_btns[i].icon >= 0)
        {
            QToolTip::showText(he->globalPos(), m_btns[i].text, this, m_btns[i].r);
            return true;
        }
    }
    return WidgetBase::event(e);
}

bool TimerWidget::eventFilter(QObject* o, QEvent* e)
{
    if (m_field && o == m_field && (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride))
    {
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter)
        {
            e->accept();
            if (e->type() == QEvent::ShortcutOverride)
                return true;
            if (key == Qt::Key_Escape || startEntered(m_field->text()))
                endEdit(true);
            else
            {
                m_bad = true;
                m_field->selectAll();
                update();
            }
            return true;   // меню этот Enter/Esc получать не должно
        }
    }
    return WidgetBase::eventFilter(o, e);
}

void TimerWidget::setTestInput(const QString& text, bool bad)
{
    endEdit(false);
    openField(text);
    m_bad = bad;
}

QStringList TimerWidget::selfTest()
{
    QStringList fails;
    auto check = [&](bool ok, const char* what) { if (!ok) fails << QStringLiteral("таймер: ") + QString::fromUtf8(what); };
    QTemporaryDir tmp;
    const QByteArray old = qgetenv("STARTMENU_TIMER_FILE");
    qputenv("STARTMENU_TIMER_FILE", tmp.filePath(QStringLiteral("timer.json")).toUtf8());
    {
        QWidget host;
        TimerWidget w(&host);
        w.m_mode = 1;
        const auto entered = [&w](const char* t) { return w.startEntered(QString::fromUtf8(t)) ? w.m_timer.total : 0; };
        check(entered("25") == 1500000 && entered("21:40") == 1300000 && entered("0:40") == 40000 && entered("25 мин") == 1500000, "ввод минут и минут с секундами");
        check(!w.startEntered(QStringLiteral("abc")) && !w.startEntered(QString()) && !w.startEntered(QStringLiteral("0")) && !w.startEntered(QStringLiteral("25:00:00"))
                  && w.m_timer.total == 1500000,
              "неверный ввод таймер не трогает");
        check(entered("1,5 ч") == 5400000 && w.m_timer.running && !w.editable(), "запуск, пока идёт — не редактируется");
        TimerWidget again(&host);
        check(again.m_timer.running && again.m_timer.total == 5400000, "полтора часа переживают перезапуск");
    }
    if (old.isEmpty())
        qunsetenv("STARTMENU_TIMER_FILE");
    else
        qputenv("STARTMENU_TIMER_FILE", old);
    return fails;
}

// Главная кнопка: «Запустить» / «Пауза» / «Продолжить», в узком виджете — значок
TimerWidget::Spec TimerWidget::startSpec(bool running, bool paused)
{
    return {ActStart, running ? TXT("Пауза") : paused ? TXT("Продолжить") : TXT("Запустить"), {}, true, false, 2, int(running ? Glyphs::Kind::Pause : Glyphs::Kind::Play)};
}

void TimerWidget::addRow(const QRect& area, const QList<Spec>& specs)
{
    int totalW = 0;
    for (const Spec& s : specs)
        totalW += s.weight;
    const int free = area.width() - Gap * (int(specs.size()) - 1);
    int x = area.left(), used = 0, acc = 0;
    // Не влезла одна подпись — короче становятся все: «5 мин, 10 мин, 25» в одном ряду читается как ошибка
    const auto wide = [this](const Spec& s) { return QFontMetrics(sized(13, QFont::DemiBold)).horizontalAdvance(s.text) + 12; };
    const bool allFit = std::all_of(specs.cbegin(), specs.cend(), [&](const Spec& s) { return s.alt.isEmpty() || wide(s) <= free * s.weight / totalW; });
    for (int i = 0; i < specs.size(); ++i)
    {
        const Spec& s = specs[i];
        acc += s.weight;
        const int w = (i == specs.size() - 1) ? free - used : free * acc / totalW - used;   // без накопления округления
        used += w;
        Btn b;
        b.r = QRect(x, area.top(), w, area.height());
        b.act = s.act;
        const bool fits = wide(s) <= w && (allFit || s.alt.isEmpty());
        b.icon = fits ? -1 : s.icon;
        b.text = fits || s.icon >= 0 ? s.text : s.alt;
        b.primary = s.primary;
        b.on = s.on;
        m_btns.append(b);
        x += w + Gap;
    }
}

void TimerWidget::drawRing(QPainter& p, const QRect& area, double frac, const QString& mainText, const QString& subText, bool flash)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color(), acc = Theme::controlFill();   // акцента в виджете нет: заливка — как у контролов меню
    const int side = qBound(40, qMin(area.width(), area.height()), RingMax);
    const QRect sq(area.left() + (area.width() - side) / 2, area.top() + (area.height() - side) / 2, side, side);
    const int pw = qMax(5, side / 16);
    const QRectF rr = QRectF(sq).adjusted(pw / 2.0, pw / 2.0, -pw / 2.0, -pw / 2.0);
    const bool pulse = flash && ((nowMs() / 350) % 2 == 0);

    // Пока вводят время, кольца нет: поле и подсказке нужна вся ширина
    if (m_field && m_mode == 1)
    {
        const int px = qBound(20, side * 22 / 100, 44);
        const int fw = qMin(area.width(), 200), fh = QFontMetrics(sized(px, QFont::DemiBold)).height() + 4;
        p.setFont(sized(11));
        const QString hint = m_bad ? TXT("Не понял. Например: 25 или 1,5 ч") : TXT("минуты, мин:сек или 1,5 ч");
        const int hh = QFontMetrics(p.font()).boundingRect(0, 0, area.width(), 1000, Qt::TextWordWrap, hint).height();
        const int top = area.top() + qMax(0, (area.height() - fh - 6 - hh) / 2);
        m_fieldRect = QRect(area.left() + (area.width() - fw) / 2, top, fw, fh);
        m_digitsPx = px;
        if (m_field->geometry() != m_fieldRect)
        {
            m_field->setFont(sized(px, QFont::DemiBold));
            m_field->setGeometry(m_fieldRect);
        }
        p.setPen(m_bad ? text : sub);
        p.drawText(QRect(area.left(), m_fieldRect.bottom() + 7, area.width(), hh), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, hint);
        return;
    }

    p.setRenderHint(QPainter::Antialiasing);
    if (flash)
    {
        QColor g = Theme::Signal.color();   // таймер сработал — это сигнал
        g.setAlpha(pulse ? 70 : 30);
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawEllipse(rr);
        p.setBrush(Qt::NoBrush);
    }
    p.setPen(QPen(Theme::ChipBg.color(), pw));
    p.drawEllipse(rr);
    QColor ringCol = acc;
    if (!m_phaseWork && m_mode == 0)
        ringCol.setAlphaF(0.6f);   // отдых — то же кольцо, тише
    if (pulse)
        ringCol = Theme::Signal.color();
    p.setPen(QPen(ringCol, pw, Qt::SolidLine, Qt::RoundCap));
    if (frac >= 0.999)
        p.drawEllipse(rr);
    else if (frac > 0.0)
        p.drawArc(rr, 90 * 16, -int(frac * 360 * 16));

    int mainPx = qMax(14, side * 22 / 100);
    const int subPx = qMax(11, side * 8 / 100);
    const int inW = side - 2 * (pw + 4);
    while (mainPx > 14 && QFontMetrics(sized(mainPx, QFont::DemiBold)).horizontalAdvance(mainText) > inW)   // «1:30:00» длиннее обычного
        --mainPx;
    const int mh = QFontMetrics(sized(mainPx, QFont::DemiBold)).height();
    const int sh = subText.isEmpty() ? 0 : QFontMetrics(sized(subPx)).height();
    const int y0 = sq.center().y() - (mh + sh) / 2;
    const QRect inner = sq.adjusted(pw + 4, 0, -pw - 4, 0);
    p.setFont(sized(mainPx, QFont::DemiBold));
    const int textW = QFontMetrics(p.font()).horizontalAdvance(mainText) + 20;
    m_digitsRect = QRect(inner.center().x() - textW / 2, y0, textW, mh);
    m_fieldRect = QRect(inner.left(), y0, inner.width(), mh);
    m_digitsPx = mainPx;
    if (m_digitsHot)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TileHover.color());
        p.drawRoundedRect(m_digitsRect, 8, 8);
        p.setBrush(Qt::NoBrush);
    }
    p.setPen(text);   // на вспышке подложка — тот же акцент, акцентный текст на ней не читается
    drawTabular(p, QRect(inner.left(), y0, inner.width(), mh), Qt::AlignHCenter, mainText);
    if (sh)
    {
        p.setFont(sized(subPx));
        p.setPen(sub);
        p.drawText(QRect(inner.left(), y0 + mh, inner.width(), sh), Qt::AlignCenter, subText);
    }
    p.setRenderHint(QPainter::Antialiasing, false);
}

void TimerWidget::drawButtons(QPainter& p)
{
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color(), acc = Theme::controlFill();   // акцента в виджете нет: заливка — как у контролов меню
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < m_btns.size(); ++i)
    {
        const Btn& b = m_btns[i];
        if (b.tab || b.run)
            continue;
        const bool hot = i == m_hover;
        p.setPen(Qt::NoPen);
        QColor ink = text;
        if (b.primary)
        {
            p.setBrush(hot ? acc.lighter(112) : acc);
            ink = Theme::onFill(acc);
        }
        else
            p.setBrush(b.on ? Theme::selectedFill(hot ? 0.05 : 0) : (hot ? Theme::TileHover.color() : Theme::ChipBg.color()));
        p.drawRoundedRect(b.r, 6, 6);
        p.setPen(ink);
        p.setBrush(Qt::NoBrush);
        if (b.icon >= 0) // целые координаты: значок не размывается
        {
            const QPoint c = b.r.center();
            Glyphs::draw(p, static_cast<Glyphs::Kind>(b.icon), QRectF(c.x() - 7, c.y() - 7, 16, 16), ink, Qt::transparent);
            continue;
        }
        p.setFont(sized(13, QFont::DemiBold));
        p.drawText(b.r, Qt::AlignCenter, b.text);
    }
    p.setRenderHint(QPainter::Antialiasing, false);
}

void TimerWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::TextAntialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color();
    const qint64 now = nowMs();
    const QRect all = body();
    const QRect box = all.adjusted(Pad, all.top() ? 6 : Pad, -Pad, -PadBottom);
    m_btns.clear();
    m_lapRect = QRect();
    m_digitsRect = QRect();

    // Вкладки-переключатель
    const QRect track(box.left(), box.top(), box.width() - foldReserve(), TabH);   // справа — шеврон
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::ChipBg.color());
    p.drawRoundedRect(track, 8, 8);
    const QString names[3] = {TXT("Помодоро"), TXT("Таймер"), TXT("Секундомер")};
    const QString alts[3] = {TXT("Пом."), TXT("Таймер"), TXT("Секунд.")};
    for (int i = 0; i < 3; ++i)
    {
        const int x0 = track.left() + track.width() * i / 3, x1 = track.left() + track.width() * (i + 1) / 3;
        Btn b;
        b.r = QRect(x0, track.top(), x1 - x0, TabH);
        b.act = i;
        b.tab = true;
        b.text = QFontMetrics(sized(12, QFont::DemiBold)).horizontalAdvance(names[i]) + 8 <= b.r.width() ? names[i] : alts[i];
        m_btns.append(b);
        const QRect seg = b.r.adjusted(2, 2, -2, -2);
        p.setPen(Qt::NoPen); // перо от подписи прошлой вкладки обвело бы заливку контуром
        if (i == m_mode)
        {
            p.setBrush(Theme::selectedFill(i == m_hover ? 0.05 : 0, true));
            p.drawRoundedRect(seg, 6, 6);
        }
        else if (i == m_hover)
        {
            p.setBrush(Theme::TileHover.color());
            p.drawRoundedRect(seg, 6, 6);
        }
        p.setBrush(Qt::NoBrush);
        p.setFont(sized(12, QFont::DemiBold));
        p.setPen(i == m_mode ? text : sub);
        p.drawText(b.r, Qt::AlignCenter, b.text);
    }
    p.setRenderHint(QPainter::Antialiasing, false);

    const int top = track.bottom() + 1 + Gap;
    const int bottom = box.bottom() + 1;
    const QRect ctrl(box.left(), bottom - BtnH, box.width(), BtnH);
    // Низкий широкий виджет: кольцо слева, кнопки столбиком справа
    const bool wide = m_mode != 2 && box.width() >= 420 && bottom - top < 240;
    const int ringW = wide ? qMin(bottom - top, box.width() / 2 - 8) : 0;
    const QRect ringBox(box.left(), top, ringW, bottom - top);
    const QRect right(box.left() + ringW + 16, top, box.width() - ringW - 16, bottom - top);

    if (m_mode == 0)
    {
        const qint64 rem = m_pomo.remaining(now);
        const double frac = m_pomo.total > 0 ? double(rem) / double(m_pomo.total) : 0.0;
        const bool flash = m_pomo.flashUntil > now;
        const int cyH = 20;
        const QRect row = wide ? QRect(right.left(), right.top() + (right.height() - cyH - Gap - BtnH) / 2 + cyH + Gap, right.width(), BtnH) : ctrl;
        addRow(row, {startSpec(m_pomo.running, rem > 0 && rem < m_pomo.total),
                     {ActReset, TXT("Сброс"), {}, false, false, 1, int(Glyphs::Kind::Reset)},
                     {ActSkip, TXT("Пропуск"), {}, false, false, 1, int(Glyphs::Kind::Skip)}});
        const QRect cy(row.left(), row.top() - Gap - cyH, row.width(), cyH);
        p.setFont(sized(13));
        p.setPen(sub);
        p.drawText(cy, Qt::AlignCenter, TXT("Циклов:") + QLatin1Char(' ') + QString::number(m_cycles));
        drawRing(p, wide ? ringBox : QRect(box.left(), top, box.width(), cy.top() - Gap - top), frac, fmtCountdown(rem),
                 m_phaseWork ? TXT("Работа") : TXT("Отдых"), flash);
    }
    else if (m_mode == 1)
    {
        const qint64 rem = m_timer.remaining(now);
        const double frac = m_timer.total > 0 ? double(rem) / double(m_timer.total) : 0.0;
        const bool flash = m_timer.flashUntil > now;
        // Таймеры панели — строками, сколько влезает
        int n = qMin(3, static_cast<int>(m_runs.size()));
        const int rowsH = SmallBtnH + Gap + BtnH;
        while (wide && n > 0 && n * RunRowH + Gap + rowsH > right.height())
            --n;
        const QRect col = wide ? QRect(right.left(), right.top() + (right.height() - rowsH - (n ? n * RunRowH + Gap : 0)) / 2, right.width(),
                                       rowsH + (n ? n * RunRowH + Gap : 0))
                               : box;
        const QRect main = wide ? QRect(col.left(), col.bottom() + 1 - BtnH, col.width(), BtnH) : ctrl;
        addRow(main, {{ActMinus, TXT("−1 мин"), TXT("−1")},
                      startSpec(m_timer.running, rem > 0 && rem < m_timer.total),
                      {ActPlus, TXT("+1 мин"), TXT("+1")},
                      {ActReset, TXT("Сброс"), {}, false, false, 1, int(Glyphs::Kind::Reset)}});
        const QRect pr(main.left(), main.top() - Gap - SmallBtnH, main.width(), SmallBtnH);
        QList<Spec> presets;
        for (int m : {5, 10, 25, 45})
            presets.append({ActPreset + m, QString::number(m) + QLatin1Char(' ') + TXT("мин"), QString::number(m),
                            false, !m_timer.running && m_timer.total == qint64(m) * 60000});
        addRow(pr, presets);
        // Клик по строке — пауза, крестик — убрать
        const qint64 wall = m_noPersist ? 1000000 : QDateTime::currentMSecsSinceEpoch();
        while (!wide && n > 0 && pr.top() - Gap - top - n * RunRowH - Gap < 90)
            --n;
        for (int i = 0; i < n; ++i)
        {
            const TimerFile::Run& r = m_runs[i];
            const QRect row(col.left(), (wide ? col.top() : top) + i * RunRowH, col.width(), RunRowH);
            const QRect del(row.right() - RunRowH + 1, row.top(), RunRowH, RunRowH);
            Btn rb;
            rb.run = true;
            rb.r = row.adjusted(0, 0, -RunRowH, 0);
            rb.act = ActRun + i;
            m_btns.append(rb);
            const bool hotRow = m_hover == int(m_btns.size()) - 1;
            rb.r = del;
            rb.act = ActRunDel + i;
            m_btns.append(rb);
            const bool hotDel = m_hover == int(m_btns.size()) - 1;
            p.setRenderHint(QPainter::Antialiasing);
            if (hotRow || hotDel)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(Theme::TileHover.color());
                p.drawRoundedRect(hotDel ? del : row, 6, 6);
            }
            const QRectF mark(row.left() + 4, row.top() + 6, 2, RunRowH - 12);
            p.fillRect(mark, Theme::ChipBg.color());
            p.fillRect(mark.adjusted(0, mark.height() * (1 - r.done(wall)), 0, 0), timerColor(r.color));
            const QString time = TimerFile::left(r.remaining(wall));
            p.setFont(sized(13));
            p.setPen(r.paused() ? sub : text);
            const QRect tr = row.adjusted(14, 0, -RunRowH - 4, 0);
            drawTabular(p, tr, Qt::AlignRight, time);
            const int tw = QFontMetrics(p.font()).horizontalAdvance(QStringLiteral("8:88:88")) + 8;
            p.drawText(tr.adjusted(0, 0, -tw, 0), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(p.font()).elidedText(r.name.isEmpty() ? TXT("Таймер") : r.name, Qt::ElideRight, tr.width() - tw));
            if (hotRow || hotDel)
            {
                const QPointF c = QRectF(del).center();
                p.setPen(QPen(hotDel ? text : sub, 1.5, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(c + QPointF(-3.5, -3.5), c + QPointF(3.5, 3.5));
                p.drawLine(c + QPointF(-3.5, 3.5), c + QPointF(3.5, -3.5));
            }
            p.setBrush(Qt::NoBrush);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
        const int ringTop = top + (n > 0 ? n * RunRowH + Gap : 0);
        drawRing(p, wide ? ringBox : QRect(box.left(), ringTop, box.width(), pr.top() - Gap - ringTop), frac, fmtCountdown(rem), flash ? TXT("Время вышло") : QString(), flash);
    }
    else
    {
        const qint64 el = swElapsed(now);
        const int timePx = qBound(24, qMin(box.width() / 5, (bottom - top) / 4), 76);
        const int timeH = QFontMetrics(sized(timePx, QFont::DemiBold)).height();
        p.setFont(sized(timePx, QFont::DemiBold));
        p.setPen(text);
        drawTabular(p, QRect(box.left(), top, box.width(), timeH), Qt::AlignHCenter, fmtHms(el / 1000));
        const QRect row(box.left(), top + timeH + Gap, box.width(), BtnH);
        addRow(row, {startSpec(m_swRunning, el > 0),
                     {ActLap, TXT("Круг"), {}, false, false, 1, int(Glyphs::Kind::Lap)},
                     {ActReset, TXT("Сброс"), {}, false, false, 1, int(Glyphs::Kind::Reset)}});

        const int n = int(m_laps.size());
        const bool big = bottom - top >= 400;
        m_lapH = big ? LapRowBig : LapRowH;
        QRect area(box.left(), row.bottom() + 1 + Gap, box.width(), bottom - (row.bottom() + 1 + Gap));
        // В высоком виджете под списком — лучший и средний круг
        const int sumH = 62;
        const bool summary = n > 1 && area.height() >= sumH + 4 * m_lapH;
        if (summary)
        {
            const QRect s(area.left(), area.bottom() + 1 - sumH, area.width(), sumH);
            area.setBottom(s.top() - Gap);
            QColor line = text;
            line.setAlphaF(0.12f);
            p.fillRect(QRect(s.left(), s.top(), s.width(), 1), line);
            qint64 best = m_laps[0];
            for (int i = 1; i < n; ++i)
                best = qMin(best, m_laps[i] - m_laps[i - 1]);
            const QString captions[2] = {TXT("Лучший круг"), TXT("Средний круг")};
            const qint64 values[2] = {best, m_laps[n - 1] / n};
            for (int i = 0; i < 2; ++i)
            {
                const QRect c(s.left() + 4 + i * s.width() / 2, s.top() + 8, s.width() / 2 - 8, sumH - 8);
                p.setFont(sized(22, QFont::DemiBold));
                p.setPen(text);
                drawTabular(p, QRect(c.left(), c.top(), c.width(), 30), Qt::AlignLeft, fmtLap(values[i]));
                p.setFont(sized(11));
                p.setPen(sub);
                p.drawText(QRect(c.left(), c.top() + 30, c.width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
                           p.fontMetrics().elidedText(captions[i], Qt::ElideRight, c.width()));
            }
        }
        // Только целые строки: нижняя пополам не режется
        const int fit = area.height() / m_lapH;
        if (fit > 0)
        {
            m_lapRect = QRect(area.left(), area.top(), area.width(), fit * m_lapH);
            m_lapScroll = qBound(0, m_lapScroll, qMax(0, n - fit));
            p.setFont(sized(big ? 14 : 13));
            const bool totals = area.width() >= 260;   // общее время на момент круга — отдельной колонкой
            for (int k = 0; k < fit && k + m_lapScroll < n; ++k)
            {
                const int i = n - 1 - k - m_lapScroll;   // новые круги сверху
                const QRect r(area.left(), area.top() + k * m_lapH, area.width(), m_lapH);
                const qint64 delta = m_laps[i] - (i > 0 ? m_laps[i - 1] : 0);
                p.setPen(sub);
                p.drawText(r.adjusted(4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, TXT("Круг") + QLatin1Char(' ') + QString::number(i + 1));
                if (totals)
                    drawTabular(p, QRect(r.left(), r.top(), r.width() * 2 / 3, r.height()), Qt::AlignRight, fmtLap(m_laps[i]));
                p.setPen(text);
                drawTabular(p, r.adjusted(0, 0, -4, 0), Qt::AlignRight, fmtLap(delta));
            }
        }
    }
    drawButtons(p);
}

int TimerWidget::hitButton(const QPoint& pt) const
{
    for (int i = 0; i < m_btns.size(); ++i)
        if (m_btns[i].r.contains(pt))
            return i;
    return -1;
}

void TimerWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton)
    {
        const int i = hitButton(e->position().toPoint());
        if (i >= 0)
        {
            act(m_btns[i].act);
            return;
        }
    }
    if (editable() && m_digitsRect.contains(e->position().toPoint()))
        m_click->press(e);
    WidgetBase::mousePressEvent(e);   // пустое место — перетаскивание панели
}

void TimerWidget::mouseMoveEvent(QMouseEvent* e)
{
    const int i = hitButton(e->position().toPoint());
    if (i != m_hover)
    {
        m_hover = i;
        setAccessibleDescription(i >= 0 && m_btns[i].icon >= 0 ? m_btns[i].text : QString()); // имя значка для чтения с экрана
        update();
    }
    if (const bool hot = editable() && m_digitsRect.contains(e->position().toPoint()); hot != m_digitsHot)
    {
        m_digitsHot = hot;
        if (hot)
            setCursor(Qt::IBeamCursor);
        else
            unsetCursor();
        update();
    }
    WidgetBase::mouseMoveEvent(e);
}

void TimerWidget::leaveEvent(QEvent* e)
{
    if (m_digitsHot)
    {
        m_digitsHot = false;
        unsetCursor();
        update();
    }
    if (m_hover != -1)
    {
        m_hover = -1;
        update();
    }
    WidgetBase::leaveEvent(e);
}

void TimerWidget::wheelEvent(QWheelEvent* e)
{
    if (m_mode == 2 && m_lapRect.contains(e->position().toPoint()))
    {
        m_lapScroll = qMax(0, m_lapScroll - (e->angleDelta().y() > 0 ? 1 : -1));
        update();
        e->accept();
        return;
    }
    e->ignore();
}

// Что идёт — то и в строке; если ничего не идёт, значение открытой вкладки
QString TimerWidget::foldSummary() const
{
    const qint64 now = nowMs();
    if (foldAlert())
        return TXT("Время вышло");
    const auto pomo = [&] { return fmtCountdown(m_pomo.remaining(now)) + QStringLiteral(" · ") + (m_phaseWork ? TXT("Работа") : TXT("Отдых")); };
    if (m_pomo.running)
        return pomo();
    if (m_timer.running)
        return fmtCountdown(m_timer.remaining(now));
    if (m_swRunning)
        return fmtHms(swElapsed(now) / 1000);
    if (m_mode == 0)
        return pomo();
    return m_mode == 1 ? fmtCountdown(m_timer.remaining(now)) : fmtHms(swElapsed(now) / 1000);
}

int TimerWidget::foldMode() const
{
    return m_pomo.running ? 0 : m_timer.running ? 1 : m_swRunning ? 2 : m_mode;
}

bool TimerWidget::foldRunning() const
{
    return m_pomo.running || m_timer.running || m_swRunning;
}

RowInfo TimerWidget::rowInfo() const
{
    RowInfo r = WidgetBase::rowInfo();
    const QString names[3] = {TXT("Помодоро"), TXT("Таймер"), TXT("Секундомер")};
    r.cols = {{r.cols.value(0).top, names[foldMode()]}};
    r.button = foldRunning() ? 2 : 1;
    return r;
}

FoldInfo TimerWidget::foldInfo() const
{
    const qint64 now = nowMs();
    const int mode = foldMode();
    const Countdown& c = mode == 0 ? m_pomo : m_timer;
    const qint64 sec = mode == 2 ? swElapsed(now) / 1000 : (c.remaining(now) + 999) / 1000;
    FoldInfo i;
    // Больше часа — часы и минуты: в квадратик входит пять знаков
    i.value = sec >= 3600 ? QStringLiteral("%1:%2").arg(sec / 3600).arg(sec / 60 % 60, 2, 10, QLatin1Char('0')) : fmtHms(sec);
    i.dim = !foldRunning();
    i.alert = foldAlert();
    if (mode != 2 && c.total > 0)
        i.bar = qreal(c.remaining(now)) / qreal(c.total);
    i.tip = foldSummary();
    return i;
}

QString TimerWidget::foldHint() const
{
    return foldRunning() ? TXT("Средняя кнопка — пауза") : TXT("Средняя кнопка — запустить");
}

bool TimerWidget::foldMiddle()
{
    const int was = m_mode;
    m_mode = foldMode();
    act(ActStart);
    m_mode = was;
    return true;
}

void TimerWidget::foldMenu(QMenu& menu)
{
    connect(menu.addAction(foldRunning() ? TXT("Пауза") : TXT("Запустить")), &QAction::triggered, this, [this] { foldMiddle(); });
    QMenu* set = menu.addMenu(TXT("Поставить таймер"));
    for (const int min : {5, 10, 15, 25, 45, 60})
        connect(set->addAction(TXT("%1 мин").arg(min)), &QAction::triggered, this, [this, min] {
            endEdit(true);
            m_mode = 1;
            setPreset(min);
            startStop(m_timer);
            saveState();
            update();
        });
}

bool TimerWidget::foldAlert() const
{
    const qint64 now = nowMs();
    return m_pomo.flashUntil > now || m_timer.flashUntil > now;
}

void TimerWidget::foldChanged(bool folded)
{
    if (folded)
    {
        endEdit(false);
        m_tick.stop();   // сигнал об окончании даёт отдельный одноразовый таймер
    }
    else if (isVisible())
        m_tick.start();
}

void TimerWidget::asleepChanged(bool asleep)
{
    if (asleep)
        m_tick.stop();   // сигнал об окончании даёт отдельный таймер, он не спит
    else if (!isFolded())
    {
        update();
        m_tick.start();
    }
}
