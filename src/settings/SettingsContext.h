#pragma once
#include <QList>
#include <QObject>
#include <QPointer>
#include <functional>

#include "../Settings.h"
#include "Components.h"

class QComboBox;
class QTimeEdit;
class QTimer;
class PreviewWidget;

// Вариант для CardPicker: подпись и картинка (превью-виджет или QPixmap).
struct CardSpec
{
    QString label;
    PreviewWidget* preview = nullptr;   // карточка заберёт виджет себе
    QPixmap pixmap;
    QString tip;                        // всплывающая подсказка (необязательно)
};

// Целое поле Settings или «как будто целое» (enum, bool как 0/1, своё правило).
struct IntField
{
    std::function<int(const Settings&)> get;
    std::function<void(Settings&, int)> set;
    const void* member = nullptr;       // адрес поля в Settings (для метки «для этого стиля»); nullptr — неизвестно

    template <class T>
    static IntField of(T Settings::* f)
    {
        return {[f](const Settings& s) { return int(s.*f); }, [f](Settings& s, int v) { s.*f = T(v); }, memberAddress(f)};
    }
    template <class T>
    static const void* memberAddress(T Settings::* f)
    {
        return &(probe().*f);
    }
    static const Settings& probe(); // один общий образец: адреса полей сравнимы между собой
};

// Связь окна настроек с разделами: живое применение, обновление контролов, зависимости, привязки к полям.
// Одна на окно; фабрика раздела получает её по ссылке.
class SettingsContext : public QObject
{
    Q_OBJECT
public:
    explicit SettingsContext(QWidget* window);

    QWidget* window() const { return m_window; }
    Settings& s() const { return Settings::get(); }

    // ---- Живое применение ----
    void changed();               // правка: зависимости, превью; сохранить и уведомить через ~0,1 с.
                                  // Если поменялся вид (поля стиля; тема наборами не задаётся и не в счёт) — пресет становится «Свои настройки».
    void saveNow();               // сохранить и уведомить меню сразу (например, перед пересозданием окна)
    void refreshAll();            // перечитать все контролы из Settings (после загрузки, сброса, пресета)
    bool loading() const { return m_loading; }
    bool pending() const;         // есть несохранённая правка
    const Settings& defaults();   // значения по умолчанию для текущего стиля (Settings + пресет стиля)

    // Правки от пресета/сброса/смены стиля: не переключать пресет на «Свои настройки».
    // { auto guard = ctx.presetScope(); ...; ctx.refreshAll(); ctx.changed(); }
    struct PresetScope
    {
        explicit PresetScope(SettingsContext* c) : ctx(c) { ++ctx->m_presetDepth; }
        ~PresetScope() { --ctx->m_presetDepth; }
        PresetScope(const PresetScope&) = delete;
        PresetScope& operator=(const PresetScope&) = delete;
        SettingsContext* ctx;
    };
    PresetScope presetScope() { return PresetScope(this); }
    void resetRows(const QList<SettingRow*>& rows); // вернуть сразу несколько строк: сохранение и обновление — за вызвавшим (applyReset)

    void requestLanguageChange(); // язык поменяли: сохранить и пересоздать окно

    // ---- Регистрация (owner — виджет раздела; после его удаления функция не вызывается) ----
    void onRefresh(QObject* owner, std::function<void()> fn);     // при refreshAll
    void onChange(QObject* owner, std::function<void()> fn);      // после каждой правки и после refreshAll
    void enableWhen(QWidget* w, std::function<bool(const Settings&)> pred); // зависимость: доступен, когда pred
    void showWhen(QWidget* w, std::function<bool(const Settings&)> pred);   // зависимость: виден, когда pred
    // Строка гаснет с причиной, пока why не пуста. linkRow — id строки, где это задаётся: появится кнопка «Перейти».
    void describeNow(SettingRow* row, std::function<QString(const Settings&)> now, const QString& rest = {}); // rest — вместо общего пояснения; «Сейчас …» перед пояснением, следит за настройкой
    void blockWhen(SettingRow* row, std::function<QString(const Settings&)> why, const QString& linkRow = {});
    // Точка «изменено» для своей строки: differs — отличается ли от умолчания, reset — вернуть умолчание.
    void trackModified(SettingRow* row, std::function<bool(const Settings& s, const Settings& d)> differs,
                       std::function<void(Settings& s, const Settings& d)> reset);

    // ---- Привязки к полям: контрол + обновление + точка «изменено» + сброс по точке + changed() ----
    Toggle* bindToggle(SettingRow* row, bool Settings::* field);
    SliderRow* bindSlider(SettingRow* row, int Settings::* field, int min, int max, const QString& suffix = {},
                          SettingRow::Place place = SettingRow::Place::Auto);
    CardPicker* bindCards(SettingRow* row, const IntField& field, const QList<CardSpec>& cards);
    template <class T>
    CardPicker* bindCards(SettingRow* row, T Settings::* field, const QList<CardSpec>& cards)
    {
        return bindCards(row, IntField::of(field), cards);
    }
    QComboBox* bindCombo(SettingRow* row, const IntField& field, const QStringList& items,
                         SettingRow::Place place = SettingRow::Place::Auto); // если вариантов > 6
    template <class T>
    QComboBox* bindCombo(SettingRow* row, T Settings::* field, const QStringList& items)
    {
        return bindCombo(row, IntField::of(field), items);
    }
    ColorButton* bindColor(SettingRow* row, QColor Settings::* field);
    QTimeEdit* bindTime(SettingRow* row, int Settings::* minutesOfDay);

    // Хранится ли поле отдельно для каждого стиля (Settings::readLook) — тогда метка «для этого стиля»
    static bool isPerStyle(const void* member);
    template <class T>
    static bool isPerStyle(T Settings::* f) { return isPerStyle(IntField::memberAddress(f)); }

signals:
    void edited();                // человек что-то поправил (сразу, без паузы)
    void saved();                 // настройки записаны на диск (окно перекрашивается, если сменилась тема)
    void languageChangeRequested();

private:
    template <class T>
    void trackField(SettingRow* row, T Settings::* f)
    {
        trackModified(row, [f](const Settings& s, const Settings& d) { return !(s.*f == d.*f); },
                      [f](Settings& s, const Settings& d) { s.*f = d.*f; });
        row->setPerStyle(isPerStyle(f));
    }
    void runChangeHooks();
    void notify();
    static QJsonObject lookSnapshot(); // вид стиля без номера пресета — чтобы понять, правили ли вид

    struct Hook
    {
        QPointer<QObject> owner;
        std::function<void()> fn;
    };
    QWidget* m_window;
    QList<Hook> m_refresh, m_change;
    QTimer* m_debounce = nullptr;
    Settings m_defaults;
    QJsonObject m_look;
    bool m_loading = false;
    int m_presetDepth = 0;
    bool m_batch = false;                  // идёт resetRows
};
