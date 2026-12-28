#pragma once

int fittedCell(); // размер ячейки, который сейчас подобрало меню; 0 — меню ещё не открывали
#include <QList>
#include <QString>

#include "Components.h"
#include "SettingsContext.h"

// Разделы окна настроек. Каждый раздел — свой файл src/settings/Section<Имя>.cpp с одной функцией
// <имя>Section(), которая описывает раздел: название, значок, индекс поиска, фабрику страницы и сброс.

enum class SectionIcon { Appearance, Window, Widgets, Taskbar, Keys, Data, About, Motion };

// Индекс поиска раздела: строки описываются здесь статически, без создания виджетов (поиск работает до открытия раздела).
class SectionIndex
{
public:
    SectionIndex() = default;
    SectionIndex(std::initializer_list<SettingInfo> list) : m_list(list) {}
    explicit SectionIndex(const QList<SettingInfo>& list) : m_list(list) {}   // строки, собранные в цикле (виджеты)
    const SettingInfo& operator[](const QString& id) const; // нет такого id — заглушка + предупреждение в отладке
    const QList<SettingInfo>& list() const { return m_list; }

private:
    QList<SettingInfo> m_list;
};

struct SectionDef
{
    QString id;                                    // «appearance», «about»…
    QString title;                                 // уже через TXT
    SectionIcon icon = SectionIcon::Appearance;
    SectionIndex (*index)() = nullptr;             // строки для поиска
    SettingsPage* (*create)(SettingsContext& ctx) = nullptr; // страница; вызывается один раз, при первом открытии
    // Сбросить поля раздела к умолчаниям: s — текущие, d — умолчания для текущего стиля. nullptr — сбрасывать нечего.
    // Только поля Settings (без файлов, реестра и диалогов); язык, резервные копии и служебные поля не трогать.
    void (*reset)(Settings& s, const Settings& d) = nullptr;
    QString group;                                 // тихий заголовок в списке слева перед этим разделом; пусто — продолжение группы
};

// Порядок в навигации
SectionDef appearanceSection(); // SectionAppearance.cpp — Вид (вкладка «Плитки» — SectionTiles.cpp)
SectionDef windowSection();     // SectionWindow.cpp     — Меню (+ поиск)
SectionDef motionSection();     // SectionMotion.cpp     — Анимации (меню и панель)
SectionDef widgetsSection();    // SectionWidgets.cpp    — Виджеты
SectionDef taskbarSection();    // SectionTaskbar.cpp    — Панель задач: включение, вид, элементы, трей
SectionDef keysSection();       // SectionKeys.cpp       — Запуск и игры
SectionDef dataSection();       // SectionData.cpp       — Копия и перенос
SectionDef aboutSection();      // SectionAbout.cpp      — О программе и язык

// Строки, которые живут в чужом разделе: пишет их один файл, показывает другой
SectionIndex joined(const SectionIndex& a, const SectionIndex& b);
SectionIndex tilesIndex();
void addTilesRows(SettingsContext& ctx, SettingsPage& page);
void resetTiles(Settings& s, const Settings& d);
SectionIndex panelPlayerIndex();                                       // подсветка полосы от плеера → Виджеты › Плеер
void addPanelPlayerRows(SettingsContext& ctx, SettingGroup* group);
void resetPanelPlayer(Settings& s, const Settings& d);

// --selftest-settings: согласие на лимиты ИИ, миграция, разделы и их индексы. Код 0 — всё в порядке. Вызывается из main().
int runSettingsSelfTest(int argc, char* argv[]);

inline QList<SectionDef> allSections()
{
    return {appearanceSection(), windowSection(), motionSection(), widgetsSection(), taskbarSection(), keysSection(), dataSection(), aboutSection()};
}
