#include "SettingsContext.h"
#include "Previews.h"
#include "../Skin.h"
#include "../Lang.h"
#include "../SettingsWindow.h"

#include <QComboBox>
#include <QSet>
#include <QSignalBlocker>
#include <QTime>
#include <QTimeEdit>
#include <QToolButton>
#include <QTimer>
#include <QWheelEvent>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
    void signalEvent(const wchar_t* name)
    {
#ifdef _WIN32
        if (HANDLE h = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
        {
            SetEvent(h);
            CloseHandle(h);
        }
#else
        Q_UNUSED(name)
#endif
    }

    class QuietTime : public QTimeEdit
    {
    public:
        QuietTime() { setFocusPolicy(Qt::StrongFocus); }

    protected:
        void wheelEvent(QWheelEvent* e) override
        {
            if (hasFocus())
                QTimeEdit::wheelEvent(e);
            else
                e->ignore();
        }
    };
}

const Settings& IntField::probe()
{
    static const Settings p;
    return p;
}

SettingsContext::SettingsContext(QWidget* window) : QObject(window), m_window(window)
{
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(100);
    // Сохранение и сигнал меню — одним разом после паузы, а не на каждый шаг ползунка
    connect(m_debounce, &QTimer::timeout, this, [this] {
        Settings::get().save();
        notify();
        emit saved();
    });
    defaults();
    m_look = lookSnapshot();
}

QJsonObject SettingsContext::lookSnapshot()
{
    const Settings& s = Settings::get();
    QJsonObject o = s.lookJson();
    o.remove(QStringLiteral("preset"));
    return o;
}

const Settings& SettingsContext::defaults()
{
    m_defaults = Settings();
    m_defaults.skin = Settings::get().skin;
    Skin::current().preset(m_defaults); // у каждого стиля свои цвета «по умолчанию»
    return m_defaults;
}

void SettingsContext::resetRows(const QList<SettingRow*>& rows)
{
    const QJsonObject was = lookSnapshot();
    m_batch = true;
    for (SettingRow* r : rows)
        r->resetValue();
    m_batch = false;
    const QJsonObject now = lookSnapshot();
    if (now == was)
        return;
    // Вид вернулся к заводскому целиком — это снова «Стандартный» набор, иначе — «Свои настройки»
    QJsonObject def = defaults().lookJson();
    def.remove(QStringLiteral("preset"));
    Settings::get().preset = now == def ? 1 : 0;
}

void SettingsContext::changed()
{
    if (m_batch)
        return;
    Settings& s = Settings::get();
    // Ручная правка вида — это уже «Свои настройки» (поведение и окно пресет не трогают)
    const QJsonObject look = lookSnapshot();
    const bool dropPreset = m_presetDepth == 0 && s.preset != 0 && look != m_look;
    m_look = look;
    if (dropPreset)
        s.preset = 0;
    s.apply();
    if (dropPreset)
        refreshAll(); // карточки пресета и всё, что от него зависит
    else
        runChangeHooks();
    PreviewWidget::updateAll();
    m_debounce->start();
    emit edited();
}

void SettingsContext::saveNow()
{
    m_debounce->stop();
    Settings::get().save();
    notify();
    emit saved();
}

bool SettingsContext::pending() const
{
    return m_debounce->isActive();
}

void SettingsContext::refreshAll()
{
    if (m_batch)
        return;
    Settings::get().apply();
    defaults();
    m_look = lookSnapshot();
    m_loading = true;
    for (int i = 0; i < m_refresh.size(); ++i)
        if (m_refresh[i].owner)
            m_refresh[i].fn();
    m_loading = false;
    m_refresh.removeIf([](const Hook& h) { return h.owner.isNull(); });
    runChangeHooks();
    PreviewWidget::updateAll();
}

void SettingsContext::runChangeHooks()
{
    defaults();
    const bool was = m_loading;
    m_loading = true; // зависимости могут двигать контролы — это не правка пользователя
    for (int i = 0; i < m_change.size(); ++i)
        if (m_change[i].owner)
            m_change[i].fn();
    m_loading = was;
    m_change.removeIf([](const Hook& h) { return h.owner.isNull(); });
}

void SettingsContext::notify()
{
    signalEvent(L"Local\\StartMenu.App.MenuReload");
    signalEvent(L"Local\\StartMenu.App.HostReload");
    signalEvent(L"Local\\StartMenu.App.TaskbarReload");
}

void SettingsContext::requestLanguageChange()
{
    saveNow();
    emit languageChangeRequested();
}

void SettingsContext::onRefresh(QObject* owner, std::function<void()> fn)
{
    m_refresh.append({owner, std::move(fn)});
}

void SettingsContext::onChange(QObject* owner, std::function<void()> fn)
{
    m_change.append({owner, std::move(fn)});
}

void SettingsContext::enableWhen(QWidget* w, std::function<bool(const Settings&)> pred)
{
    w->setEnabled(pred(Settings::get()));
    onChange(w, [w, pred] { w->setEnabled(pred(Settings::get())); });
}

void SettingsContext::showWhen(QWidget* w, std::function<bool(const Settings&)> pred)
{
    auto apply = [w, pred] {
        const bool v = pred(Settings::get());
        if (w->parentWidget() || !v) // без родителя setVisible(true) показал бы отдельное окно
            w->setVisible(v);
    };
    apply();
    onChange(w, apply);
}

void SettingsContext::describeNow(SettingRow* row, std::function<QString(const Settings&)> now, const QString& rest)
{
    if (!rest.isEmpty())
        row->setDescription(rest);   // полное пояснение остаётся в индексе поиска
    const auto apply = [row, now] { row->setNow(now(Settings::get())); };
    apply();
    onChange(row, apply);
}

void SettingsContext::blockWhen(SettingRow* row, std::function<QString(const Settings&)> why, const QString& linkRow)
{
    if (!linkRow.isEmpty())
        row->setLink(TXT("К настройке"), [this, linkRow] {
            if (auto* w = qobject_cast<SettingsWindow*>(m_window))
                w->openSetting(linkRow);
        });
    auto apply = [row, why] { row->setBlocked(why(Settings::get())); };
    apply();
    onChange(row, apply);
}

void SettingsContext::trackModified(SettingRow* row, std::function<bool(const Settings&, const Settings&)> differs,
                                    std::function<void(Settings&, const Settings&)> reset)
{
    row->setResetHandler([this, reset] {
        reset(Settings::get(), defaults());
        changed();    // сначала правка (пресет → «Свои настройки», если это вид)
        refreshAll(); // потом контролы
    });
    onChange(row, [this, row, differs] { row->setModified(differs(Settings::get(), m_defaults)); });
    row->setModified(differs(Settings::get(), defaults()));
}

bool SettingsContext::isPerStyle(const void* member)
{
    // Поля из Settings::readLook — у каждого стиля свои
    static const QSet<const void*> look = [] {
        const Settings& p = IntField::probe();
        return QSet<const void*>{&p.preset, &p.background, &p.opacity, &p.effect, &p.blurRadius, &p.glassStrength, &p.glassFilm, &p.glassFilmAll, &p.radius, &p.accent,
                                 &p.systemAccent, &p.textColor, &p.groupColor, &p.groupOpacity, &p.tileOpacity, &p.border,
                                 &p.cell, &p.showLabels, &p.adaptive, &p.fontPx, &p.animation, &p.animationMs, &p.tileFill,
                                 &p.tileFillOpacity};
    }();
    return member && look.contains(member);
}

// ---------- привязки ----------

Toggle* SettingsContext::bindToggle(SettingRow* row, bool Settings::* field)
{
    auto* t = new Toggle;
    row->setControl(t, SettingRow::Place::Right);
    auto sync = [t, field] {
        const QSignalBlocker b(t);
        t->setChecked(Settings::get().*field);
    };
    sync();
    onRefresh(t, sync);
    connect(t, &QAbstractButton::toggled, this, [this, field](bool on) {
        if (m_loading)
            return;
        Settings::get().*field = on;
        changed();
    });
    trackField(row, field);
    return t;
}

SliderRow* SettingsContext::bindSlider(SettingRow* row, int Settings::* field, int min, int max, const QString& suffix,
                                       SettingRow::Place place)
{
    auto* sl = new SliderRow(min, max, suffix);
    row->setControl(sl, place);
    auto sync = [this, sl, field] {
        sl->setValue(Settings::get().*field);
        sl->setDefault(m_defaults.*field);
    };
    sync();
    onRefresh(sl, sync);
    onChange(sl, [this, sl, field] { sl->setDefault(m_defaults.*field); });
    connect(sl, &SliderRow::valueChanged, this, [this, field](int v) {
        if (m_loading)
            return;
        Settings::get().*field = v;
        changed();
    });
    trackField(row, field);
    return sl;
}

CardPicker* SettingsContext::bindCards(SettingRow* row, const IntField& field, const QList<CardSpec>& cards)
{
    auto* cp = new CardPicker;
    for (const CardSpec& c : cards)
    {
        const int i = c.preview ? cp->addCard(c.label, c.preview) : !c.pixmap.isNull() ? cp->addCard(c.label, c.pixmap) : cp->addCard(c.label);
        if (!c.tip.isEmpty())
            cp->setCardToolTip(i, c.tip);
    }
    row->setControl(cp, SettingRow::Place::Below);
    auto sync = [cp, field] { cp->setCurrent(field.get(Settings::get())); };
    sync();
    onRefresh(cp, sync);
    connect(cp, &CardPicker::activated, this, [this, field](int i) {
        if (m_loading || field.get(Settings::get()) == i)
            return;
        field.set(Settings::get(), i);
        changed();
    });
    trackModified(row, [field](const Settings& s, const Settings& d) { return field.get(s) != field.get(d); },
                  [field](Settings& s, const Settings& d) { field.set(s, field.get(d)); });
    row->setPerStyle(isPerStyle(field.member));
    return cp;
}

QComboBox* SettingsContext::bindCombo(SettingRow* row, const IntField& field, const QStringList& items, SettingRow::Place place)
{
    QComboBox* box = comboBox(items);
    row->setControl(box, place);
    auto sync = [box, field] {
        const QSignalBlocker b(box);
        box->setCurrentIndex(field.get(Settings::get()));
    };
    sync();
    onRefresh(box, sync);
    connect(box, &QComboBox::activated, this, [this, field](int i) {
        if (m_loading || field.get(Settings::get()) == i)
            return;
        field.set(Settings::get(), i);
        changed();
    });
    trackModified(row, [field](const Settings& s, const Settings& d) { return field.get(s) != field.get(d); },
                  [field](Settings& s, const Settings& d) { field.set(s, field.get(d)); });
    row->setPerStyle(isPerStyle(field.member));
    return box;
}

ColorButton* SettingsContext::bindColor(SettingRow* row, QColor Settings::* field)
{
    auto* b = new ColorButton;
    b->setAccessibleName(row->title());
    row->setControl(b, SettingRow::Place::Right);
    auto sync = [b, field] { b->setColor(Settings::get().*field); };
    sync();
    onRefresh(b, sync);
    connect(b, &ColorButton::colorPicked, this, [this, field](const QColor& c) {
        if (m_loading)
            return;
        Settings::get().*field = c;
        changed();
    });
    trackField(row, field);
    return b;
}

QTimeEdit* SettingsContext::bindTime(SettingRow* row, int Settings::* minutesOfDay)
{
    auto* te = new QuietTime;
    te->setDisplayFormat(QStringLiteral("HH:mm"));
    te->setButtonSymbols(QAbstractSpinBox::NoButtons);   // цифры или стрелки ↑ ↓; кнопки стиль рисовал пустыми квадратами
    row->setControl(te, SettingRow::Place::Right);
    auto sync = [te, minutesOfDay] {
        const QSignalBlocker b(te);
        const int m = Settings::get().*minutesOfDay;
        te->setTime(QTime(m / 60, m % 60));
    };
    sync();
    onRefresh(te, sync);
    connect(te, &QTimeEdit::timeChanged, this, [this, minutesOfDay](const QTime& t) {
        if (m_loading)
            return;
        Settings::get().*minutesOfDay = t.hour() * 60 + t.minute();
        changed();
    });
    trackField(row, minutesOfDay);
    return te;
}
