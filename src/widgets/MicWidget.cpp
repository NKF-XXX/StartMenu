#include "MicWidget.h"
#include "../Lang.h"
#include "../Skin.h"
#include "../Theme.h"

#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace
{
constexpr int kPad = 12;        // поля
constexpr int kGap = 8;         // зазор между строками
constexpr int kGapBig = 8;      // зазор перед полосой и списком
constexpr int kTitleH = 18, kSubH = 16;   // заголовок и имя устройства под ним
constexpr int kButtonH = 44;
constexpr int kMeterH = 8;
constexpr int kSliderH = 20;
constexpr int kPctW = 34;
constexpr int kHeadH = 18;
constexpr int kRowH = 22;
constexpr int kMaxRows = 5;
constexpr int kDevHeadH = 20;
constexpr int kDevRowH = 24;
constexpr int kDevLineH = 28;
constexpr int kMaxDevRows = 6;
constexpr int kWidth = WidgetBase::DefaultWidth;
constexpr int kMinWidth = 220;
constexpr int kMissingH = 84;

inline QColor muteColor() { return Theme::Signal.color(); }   // «микрофон выключен» — тем же цветом сигнала, что на панели и в острове

// Значок микрофона: капсула, дужка и ножка; при mute — перечёркнут
void drawMic(QPainter& p, const QRectF& r, const QColor& c, bool slash)
{
    const qreal s = std::min(r.width(), r.height());
    const QPointF m = r.center();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRoundedRect(QRectF(m.x() - s * 0.17, m.y() - s * 0.42, s * 0.34, s * 0.52), s * 0.17, s * 0.17);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(c, std::max(1.6, s * 0.08), Qt::SolidLine, Qt::RoundCap));
    p.drawArc(QRectF(m.x() - s * 0.30, m.y() - s * 0.30, s * 0.60, s * 0.60), 180 * 16, 180 * 16);
    p.drawLine(QPointF(m.x(), m.y() + s * 0.30), QPointF(m.x(), m.y() + s * 0.44));
    p.drawLine(QPointF(m.x() - s * 0.14, m.y() + s * 0.44), QPointF(m.x() + s * 0.14, m.y() + s * 0.44));
    if (slash)
        p.drawLine(QPointF(m.x() - s * 0.40, m.y() - s * 0.40), QPointF(m.x() + s * 0.40, m.y() + s * 0.44));
    p.restore();
}
}

MicWidget::MicWidget(QWidget* owner)
    : WidgetBase(owner)
{
    setMouseTracking(true);
    m_fast = new QTimer(this);
    m_fast->setInterval(40);
    connect(m_fast, &QTimer::timeout, this, &MicWidget::tickFast);
    refresh();
    resize(defaultSize());
}

QString MicWidget::widgetTitle()
{
    return TXT("Микрофон");
}

int MicWidget::plainHeight() const
{
    return kPad + headH() + kGap / 2 + kButtonH + kGapBig + kMeterH + kGap + kSliderH + kGapBig
           + kHeadH + 4 + std::clamp(int(m_apps.size()), 1, kMaxRows + 1) * kRowH + kPad;
}

// Устройств несколько — имя выбранного уже видно в списке, второй раз не пишем
int MicWidget::headH() const
{
    return m_devices.size() < 2 ? kTitleH + kSubH : kTitleH;
}

int MicWidget::devicesHeight(bool full) const
{
    const int n = int(m_devices.size());
    if (n < 2)
        return 0;
    return kGap + (full && n <= kMaxDevRows ? kDevHeadH + n * kDevRowH : kDevLineH);
}

bool MicWidget::devicesFull() const
{
    const int n = int(m_devices.size());
    return n >= 2 && n <= kMaxDevRows && height() >= plainHeight() + devicesHeight(true);
}

QRect MicWidget::deviceRect(int i) const
{
    return QRect(6, sliderRect().bottom() + 1 + kGap + kDevHeadH + i * kDevRowH, width() - 12, kDevRowH);
}

QRect MicWidget::deviceLineRect() const
{
    return QRect(6, sliderRect().bottom() + 1 + kGap, width() - 12, kDevLineH);
}

int MicWidget::naturalHeight() const
{
    return m_has ? plainHeight() + devicesHeight(true) : kMissingH;
}

QSize MicWidget::defaultSize() const
{
    return QSize(kWidth, naturalHeight());
}

QSize MicWidget::minSize() const
{
    return QSize(kMinWidth, m_has ? plainHeight() + devicesHeight(false) : kMissingH);
}

QRect MicWidget::nameRect() const { return QRect(kPad, kPad - 2, width() - 2 * kPad - foldReserve(), headH()); }
QRect MicWidget::buttonRect() const { return QRect(kPad, kPad + headH() + kGap / 2, width() - 2 * kPad, kButtonH); }
QRect MicWidget::meterRect() const { return QRect(kPad, buttonRect().bottom() + 1 + kGapBig + historyH(), width() - 2 * kPad, kMeterH); }
QRect MicWidget::sliderRect() const
{
    return QRect(kPad + 6, meterRect().bottom() + 1 + kGap, width() - 2 * kPad - kPctW - 6 - 6, kSliderH);
}
int MicWidget::historyH() const
{
    const int extra = height() - plainHeight() - devicesHeight(devicesFull());
    return m_has && extra >= 56 ? extra : 0;
}
QRect MicWidget::historyRect() const
{
    const int h = historyH();
    return h ? QRect(kPad, buttonRect().bottom() + 1 + kGapBig, width() - 2 * kPad, h - kGapBig) : QRect();
}
int MicWidget::listTop() const { return sliderRect().bottom() + 1 + devicesHeight(devicesFull()) + kGapBig; }

void MicWidget::showEvent(QShowEvent* e)
{
    WidgetBase::showEvent(e);
    refresh();
    if (isFolded())
        return;   // уровень не показываем — поток записи и быстрый таймер не нужны
    if (!m_test)
        Audio::micMeterStart();
    m_fast->start();
}

void MicWidget::foldChanged(bool folded)
{
    if (folded)
    {
        m_fast->stop();
        if (!m_test && isVisible())
            Audio::micMeterStop();
        m_level = 0;
    }
    else if (isVisible())
    {
        if (!m_test)
            Audio::micMeterStart();
        m_fast->start();
    }
}

void MicWidget::foldTick()
{
    refresh();
}

QString MicWidget::foldSummary() const
{
    if (!m_has)
        return QStringLiteral("—");
    return m_muted ? TXT("Выключен") : QStringLiteral("%1%").arg(qRound(m_volume * 100));
}

FoldInfo MicWidget::foldInfo() const
{
    FoldInfo i;
    i.value = !m_has ? QStringLiteral("—") : m_muted ? TXT("выкл") : QStringLiteral("%1%").arg(qRound(m_volume * 100));
    i.level = m_has ? m_volume : -1;
    i.alert = foldAlert();
    i.tip = !m_has ? TXT("Микрофон не найден") : foldSummary() + QStringLiteral(" · ") + m_name;
    return i;
}

QString MicWidget::foldHint() const
{
    return m_has ? TXT("Колесо — уровень, средняя кнопка — выключить") : QString();
}

bool MicWidget::foldWheel(int steps)
{
    if (!m_has)
        return false;
    m_volume = std::clamp(m_volume + steps * 0.02f, 0.0f, 1.0f);
    if (!m_test && !Audio::isTestData())
        Audio::setMicVolume(m_volume);
    return true;
}

bool MicWidget::foldMiddle()
{
    if (!m_has)
        return false;
    m_muted = !m_muted;
    if (!m_test && !Audio::isTestData())
        Audio::setMicMuted(m_muted);
    return true;
}

void MicWidget::foldMenu(QMenu& menu)
{
    const QList<Audio::Device> devices = Audio::inputs();
    const QStringList names = Audio::shortNames(devices);
    for (int i = 0; devices.size() > 1 && i < devices.size(); ++i)
    {
        QAction* a = menu.addAction(names.value(i).replace(QLatin1Char('&'), QStringLiteral("&&")));
        a->setCheckable(true);
        a->setChecked(devices[i].isDefault);
        connect(a, &QAction::triggered, this, [this, id = devices[i].id] {
            if (!Audio::isTestData())
                Audio::setDefault(id);
            foldTick();
        });
    }
    if (!menu.isEmpty())
        menu.addSeparator();
    if (m_has)
        connect(menu.addAction(m_muted ? TXT("Включить микрофон") : TXT("Выключить микрофон")), &QAction::triggered, this, [this] { foldMiddle(); });
}

void MicWidget::paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const
{
    drawMic(p, r, c, m_muted);
}

void MicWidget::hideEvent(QHideEvent* e)
{
    m_fast->stop();
    if (!m_test)
        Audio::micMeterStop();
    m_level = 0;
    m_history.clear();
    m_drag = false;
    WidgetBase::hideEvent(e);
}

void MicWidget::setTestState(const QString& name, float volume, bool muted, float level, const QList<Audio::AppSession>& apps,
                             const QList<Audio::Device>& devices)
{
    m_test = true;
    m_devices = devices;
    m_name = name;
    m_has = !name.isEmpty();
    m_volume = volume;
    m_muted = muted;
    m_level = level;
    m_apps = apps;
    m_history.clear();
    for (int i = 0; i < 200; ++i)   // похоже на речь: слова и паузы
        m_history.push_back(muted ? 0.0f : float(level * std::abs(std::sin(i * 0.9) * std::sin(i * 0.13))));
    emit preferredSizeChanged();
    update();
}

void MicWidget::refresh()
{
    if (m_test)
        return;
    const int oldH = naturalHeight();
    m_name = Audio::micName();
    m_has = !m_name.isEmpty();
    if (m_has)
    {
        if (!m_drag)
            m_volume = Audio::micVolume();
        m_muted = Audio::micMuted();
        m_apps = Audio::micSessions();
        if (!isFolded() && !isTiled())
            m_devices = Audio::inputs();
    }
    else
    {
        m_devices.clear();
        m_apps.clear();
        m_level = 0;
    }
    if (naturalHeight() != oldH)
        emit preferredSizeChanged();
    update();
}

void MicWidget::tickFast()
{
    if (m_test)
        return;
    if (++m_slowCount >= 25)   // раз в секунду — всё остальное
    {
        m_slowCount = 0;
        refresh();
    }
    if (!m_has)
        return;
    float peak = m_muted ? 0.0f : Audio::micPeak();
    // Речь тихая по сравнению с «полной шкалой»: показываем по децибелам (−48…0 дБ → 0…1)
    peak = peak > 0.002f ? std::clamp((20.0f * std::log10(peak) + 48.0f) / 48.0f, 0.0f, 1.0f) : 0.0f;
    const float old = m_level;
    m_level = std::max(peak, m_level * 0.90f);   // атака мгновенная, спад медленный
    if (m_level < 0.01f)
        m_level = 0;
    if (const QRect hr = historyRect(); !hr.isNull() && (m_historySkip = !m_historySkip))
    {
        m_history.push_back(m_level);
        while (m_history.size() > 400)
            m_history.pop_front();
        update(hr);
    }
    if (m_level == old)
        return;
    update(meterRect().adjusted(-2, -2, 2, 2));
}

void MicWidget::paintContent(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = Theme::TextColor.color(), sub = Theme::SubText.color(), acc = Theme::controlFill();
    const Skin& sk = Skin::current();
    const QFont f = sk.font(Skin::Font::ListRow);
    QFont meta = f;   // подписи — шрифтом списка, как у остальных виджетов
    meta.setPixelSize(11);

    if (!m_has)
    {
        drawMic(p, QRectF(width() / 2.0 - 14, 12, 28, 28), sub, true);
        p.setFont(f);
        p.setPen(sub);
        p.drawText(QRect(kPad, 44, width() - 2 * kPad, height() - 44 - kPad), Qt::AlignHCenter | Qt::AlignTop, TXT("Микрофон не найден"));
        return;
    }

    QFont head = f;
    head.setPixelSize(13);
    head.setWeight(QFont::DemiBold);
    const QRect headR = nameRect();
    p.setFont(head);
    p.setPen(text);
    p.drawText(QRect(headR.left(), headR.top(), headR.width(), kTitleH), Qt::AlignLeft | Qt::AlignVCenter, widgetTitle());
    if (m_devices.size() < 2)
    {
        p.setFont(meta);
        p.setPen(sub);
        p.drawText(QRect(headR.left(), headR.top() + kTitleH, width() - 2 * kPad, kSubH), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(meta).elidedText(m_name, Qt::ElideRight, width() - 2 * kPad));
    }

    // Кнопка-переключатель
    const QRect br = buttonRect();
    QColor bg = text;
    bg.setAlphaF(0.08f);
    p.setPen(Qt::NoPen);
    p.setBrush(m_muted ? muteColor() : bg);
    p.drawRoundedRect(QRectF(br), 10, 10);
    const QColor fg = m_muted ? Theme::onFill(muteColor()) : text;
    drawMic(p, QRectF(br.left() + 14, br.top() + 10, br.height() - 20, br.height() - 20), fg, m_muted);
    QFont bf = f;
    bf.setWeight(QFont::DemiBold);
    p.setFont(bf);
    p.setPen(fg);
    const QRect tr = br.adjusted(14 + br.height() - 20 + 10, 0, -12, 0);
    p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter,
               [&] {
                   // узко — короткое слово: значок микрофона и так рядом
                   const QString full = m_muted ? TXT("Микрофон выключен") : TXT("Микрофон включён");
                   const QFontMetrics bm(bf);
                   return bm.horizontalAdvance(full) <= tr.width()
                              ? full
                              : bm.elidedText(m_muted ? TXT("Выключен") : TXT("Включён"), Qt::ElideRight, tr.width());
               }());

    QColor track = text;
    track.setAlphaF(0.12f);
    // Большой виджет: громкость за последние секунды столбиками, новое справа
    if (const QRect hr = historyRect(); !hr.isNull())
    {
        constexpr int step = 5;
        const int n = hr.width() / step;
        p.setPen(Qt::NoPen);
        for (int i = 0; i < n; ++i)
        {
            const int k = int(m_history.size()) - 1 - i;
            const float v = k >= 0 ? std::min(1.0f, m_history[size_t(k)]) : 0.0f;
            const qreal h = std::max<qreal>(3, v * hr.height());
            p.setBrush(v > 0.01f ? (m_muted ? sub : acc) : track);
            p.drawRoundedRect(QRectF(hr.right() + 1 - (i + 1) * step + 2, hr.center().y() + 0.5 - h / 2, 3, h), 1.5, 1.5);
        }
    }

    // Уровень
    const QRect mr = meterRect();
    p.setPen(Qt::NoPen);
    p.setBrush(track);
    p.drawRoundedRect(QRectF(mr), kMeterH / 2.0, kMeterH / 2.0);
    const qreal lw = mr.width() * std::min(1.0f, m_level);
    if (lw >= 1)
    {
        p.setBrush(m_level > 0.92f ? muteColor() : acc);
        p.drawRoundedRect(QRectF(mr.left(), mr.top(), std::max<qreal>(lw, kMeterH), mr.height()), kMeterH / 2.0, kMeterH / 2.0);
    }

    // Чувствительность
    const QRect sr = sliderRect();
    const qreal cy = sr.center().y() + 0.5;
    const qreal x = sr.left() + sr.width() * m_volume;
    p.setPen(QPen(track, 4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(sr.left(), cy), QPointF(sr.right(), cy));
    p.setPen(QPen(m_muted ? sub : acc, 4, Qt::SolidLine, Qt::RoundCap));
    if (x > sr.left() + 1)
        p.drawLine(QPointF(sr.left(), cy), QPointF(x, cy));
    p.setPen(Qt::NoPen);
    p.setBrush(m_muted ? sub : text);
    p.drawEllipse(QPointF(x, cy), m_drag ? 8 : 7, m_drag ? 8 : 7);
    p.setFont(f);
    p.setPen(text);
    p.drawText(QRect(width() - kPad - kPctW, sr.top(), kPctW, sr.height()), Qt::AlignRight | Qt::AlignVCenter,
               QString::number(qRound(m_volume * 100)));

    // Выбор микрофона — как «Вывод» в микшере
    QColor line = text;
    line.setAlphaF(0.08f);
    QColor plate = text;
    plate.setAlphaF(0.07f);
    if (devicesFull())
    {
        const int headTop = sr.bottom() + 1 + kGap;
        p.fillRect(QRect(kPad, headTop, width() - 2 * kPad, 1), line);
        p.setFont(meta);
        p.setPen(sub);
        p.drawText(QRect(kPad, headTop + 2, width() - 2 * kPad, kDevHeadH - 2), Qt::AlignLeft | Qt::AlignVCenter, TXT("Устройства записи"));
        p.setFont(f);
        const QFontMetrics dfm(f);
        for (int i = 0; i < m_devices.size(); ++i)
        {
            const QRect r = deviceRect(i);
            const bool on = m_devices[i].isDefault;
            if (i == m_hoverDev)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(plate);
                p.drawRoundedRect(QRectF(r), 6, 6);
            }
            const QPointF c(kPad + 8, r.center().y() + 0.5);
            p.setPen(QPen(on ? Theme::controlText() : sub, 1.4));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, 6, 6);
            if (on)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(Theme::controlText());
                p.drawEllipse(c, 3, 3);
            }
            p.setPen(on ? text : sub);
            const QRect nr(kPad + 24, r.top(), width() - 2 * kPad - 24, r.height());
            p.drawText(nr, Qt::AlignLeft | Qt::AlignVCenter, dfm.elidedText(m_devices[i].name, Qt::ElideRight, nr.width()));
        }
    }
    else if (m_devices.size() > 1)
    {
        const QRect r = deviceLineRect();
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TileBg.color());
        p.drawRoundedRect(QRectF(r), 6, 6);
        if (m_hoverDev == -2)
        {
            p.setBrush(plate);
            p.drawRoundedRect(QRectF(r), 6, 6);
        }
        p.setFont(f);
        p.setPen(text);
        const QRect nr = r.adjusted(8, 0, -24, 0);
        p.drawText(nr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(m_name, Qt::ElideRight, nr.width()));
        const QPointF c(r.right() - 12, r.center().y() + 0.5);
        p.setPen(QPen(sub, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygonF{c + QPointF(-4, -2), c + QPointF(0, 2), c + QPointF(4, -2)});
    }

    // Кто сейчас пишет с микрофона
    const int top = listTop();
    p.fillRect(QRect(kPad, top - 4, width() - 2 * kPad, 1), line);
    p.setFont(meta);
    p.setPen(sub);
    p.drawText(QRect(kPad, top, width() - 2 * kPad, kHeadH), Qt::AlignLeft | Qt::AlignVCenter, TXT("Используют микрофон"));
    const int rowsTop = top + kHeadH + 4;
    const int fit = std::max(1, (height() - kPad - rowsTop) / kRowH);
    p.setFont(f);
    if (m_apps.isEmpty())
    {
        p.setPen(sub);
        p.drawText(QRect(kPad, rowsTop, width() - 2 * kPad, kRowH), Qt::AlignLeft | Qt::AlignVCenter, TXT("Сейчас никто"));
        return;
    }
    const int shown = std::min({int(m_apps.size()), kMaxRows, fit});
    const bool more = int(m_apps.size()) > shown && fit > shown;
    const QFontMetrics fm(f);
    for (int i = 0; i < shown; ++i)
    {
        const QRect rr(kPad, rowsTop + i * kRowH, width() - 2 * kPad, kRowH);
        p.setPen(Qt::NoPen);
        p.setBrush(m_muted ? sub : muteColor());
        p.drawEllipse(QPointF(rr.left() + 5, rr.center().y() + 0.5), 3.5, 3.5);
        p.setPen(text);
        const QRect nr = rr.adjusted(18, 0, 0, 0);
        p.drawText(nr, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(m_apps[i].name, Qt::ElideRight, nr.width()));
    }
    if (more)
    {
        p.setPen(sub);
        p.drawText(QRect(kPad + 18, rowsTop + shown * kRowH, width() - 2 * kPad - 18, kRowH), Qt::AlignLeft | Qt::AlignVCenter,
                   TXT("и ещё %1").arg(int(m_apps.size()) - shown));
    }
}

void MicWidget::setFromX(int x)
{
    const QRect sr = sliderRect();
    m_volume = std::clamp(float(x - sr.left()) / float(std::max(1, sr.width())), 0.0f, 1.0f);
    Audio::setMicVolume(m_volume);
    update();
}

void MicWidget::chooseDevice(const QString& id)
{
    if (m_test)
    {
        for (Audio::Device& d : m_devices)
        {
            d.isDefault = d.id == id;
            if (d.isDefault)
                m_name = d.name;
        }
    }
    else if (Audio::setDefault(id))
        refresh();   // живой уровень переедет на новое устройство сам (Audio::micPeak)
    update();
}

void MicWidget::deviceMenu(const QPoint& global)
{
    QMenu menu(this);
    for (const Audio::Device& d : std::as_const(m_devices))
    {
        QString name = d.name;
        QAction* a = menu.addAction(name.replace(QLatin1Char('&'), QLatin1String("&&")));
        a->setCheckable(true);
        a->setChecked(d.isDefault);
        a->setData(d.id);
    }
    emit busyChanged(true);
    const QAction* chosen = menu.exec(global);
    emit busyChanged(false);
    if (chosen)
        chooseDevice(chosen->data().toString());
}

void MicWidget::leaveEvent(QEvent* e)
{
    m_hoverDev = -1;
    unsetCursor();
    update();
    WidgetBase::leaveEvent(e);
}

QStringList MicWidget::selfTest()
{
    QStringList fails;
    const auto check = [&fails](bool ok, const char* what) {
        if (!ok)
            fails << QStringLiteral("mic: ") + QString::fromUtf8(what);
    };
    const QList<Audio::Device> two{{QStringLiteral("m1"), QStringLiteral("USB Microphone"), true}, {QStringLiteral("m2"), QStringLiteral("Webcam"), false}};
    MicWidget w(nullptr);
    w.setTestState(QStringLiteral("USB Microphone"), 0.5f, false, 0, {}, {two.first()});
    const int one = w.naturalHeight();
    check(w.devicesHeight(true) == 0 && !w.devicesFull(), "один микрофон: выбора нет");
    w.setTestState(QStringLiteral("USB Microphone"), 0.5f, false, 0, {}, two);
    w.resize(w.defaultSize());
    check(w.naturalHeight() > one && w.devicesFull(), "два микрофона: список под ползунком");
    check(w.deviceRect(1).bottom() < w.listTop() && w.deviceRect(0).top() > w.sliderRect().bottom(), "список между ползунком и приложениями");
    w.chooseDevice(QStringLiteral("m2"));
    check(!w.m_devices[0].isDefault && w.m_devices[1].isDefault && w.m_name == QLatin1String("Webcam"), "выбор микрофона");
    w.resize(w.minSize());
    check(!w.devicesFull() && w.deviceLineRect().bottom() < w.listTop(), "мало места: одна строка с именем");
    return fails;
}

void MicWidget::mousePressEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    if (m_has && e->button() == Qt::LeftButton)
    {
        if (buttonRect().contains(pos))
        {
            m_muted = !m_muted;
            Audio::setMicMuted(m_muted);
            update();
            return;
        }
        if (devicesFull())
        {
            for (int i = 0; i < m_devices.size(); ++i)
                if (deviceRect(i).contains(pos))
                {
                    if (!m_devices[i].isDefault)
                        chooseDevice(m_devices[i].id);
                    return;
                }
        }
        else if (m_devices.size() > 1 && deviceLineRect().contains(pos))
        {
            deviceMenu(mapToGlobal(deviceLineRect().bottomLeft()));
            return;
        }
        if (sliderRect().adjusted(-8, -10, 8, 10).contains(pos))
        {
            m_drag = true;
            setFromX(pos.x());
            return;
        }
    }
    // Пустое место — не наше: основа может потянуть виджет
    WidgetBase::mousePressEvent(e);
}

void MicWidget::mouseMoveEvent(QMouseEvent* e)
{
    if (m_drag)
    {
        setFromX(e->position().toPoint().x());
        return;
    }
    const QPoint pos = e->position().toPoint();
    int h = -1;
    if (devicesFull())
    {
        for (int i = 0; i < m_devices.size(); ++i)
            if (deviceRect(i).contains(pos))
                h = i;
    }
    else if (m_has && m_devices.size() > 1 && deviceLineRect().contains(pos))
        h = -2;
    if (h != m_hoverDev)
    {
        m_hoverDev = h;
        if (h != -1)
            setCursor(Qt::PointingHandCursor);
        else
            unsetCursor();
        update();
    }
    WidgetBase::mouseMoveEvent(e);
}

void MicWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_drag)
    {
        m_drag = false;
        update();
        return;
    }
    WidgetBase::mouseReleaseEvent(e);
}
