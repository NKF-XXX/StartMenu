// Раздел «Копия и перенос»: резервные копии, перенос меню через файл, папка настроек; в «Дополнительно» — кэш значков.
#include "Sections.h"
#include "../Ask.h"
#include "../Backups.h"
#include "../IconCache.h"
#include "../Config.h"
#include "../Lang.h"
#include "../PinSync.h"
#include "../Shell.h"
#include "../SettingsWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QPushButton>
#include <QStandardPaths>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace
{
    QString title() { return TXT("Копия и перенос"); }

    SectionIndex index()
    {
        return {
            {QStringLiteral("data.restore"), TXT("Восстановить из копии"),
             TXT("Раз в день меню само сохраняет группы и плитки, хранится 7 копий. Текущее меню тоже сохранится в копиях."),
             TXT("резервная копия бэкап восстановление")},
            {QStringLiteral("data.copyNow"), TXT("Сделать копию сейчас"),
             TXT("Меню, вид, панель и виджеты. Пригодится перед большими переменами; хранится 7 таких копий."), TXT("резервная копия бэкап")},
            {QStringLiteral("data.export"), TXT("Сохранить меню в файл"), TXT("Только группы и плитки: поделиться или взять с собой."),
             TXT("экспорт перенос файл")},
            {QStringLiteral("data.exportAll"), TXT("Сохранить всё в файл"),
             TXT("Меню, вид, панель и виджеты — для другого компьютера. Ссылка на календарь и согласия не сохраняются."),
             TXT("экспорт перенос файл настройки") + QLatin1Char(' ') + TXT("перенести настройки новый компьютер")},
            {QStringLiteral("data.import"), TXT("Загрузить из файла"),
             TXT("Файл проверяется, а всё прежнее сначала уходит в копии."), TXT("импорт перенос файл")},
            {QStringLiteral("data.pins"), TXT("Перенести закреплённое из «Пуска» Windows"),
             TXT("Что уже есть в меню, второй раз не добавится."), TXT("импорт закреплённые пуск windows перенос")},
            {QStringLiteral("data.folder"), TXT("Открыть папку с настройками"),
             TXT("Здесь лежат файлы меню и настроек."),
             TXT("папка appdata json")},
            {QStringLiteral("data.clearIcons"), TXT("Очистить кэш значков"),
             TXT("Удаляет сохранённые значки; при следующем открытии перерисуются заново."), TXT("иконки кэш очистить")},
            {QStringLiteral("data.resetAll"), TXT("Сбросить все настройки"),
             TXT("Всё станет как по умолчанию. Стиль, язык, копии, автозапуск и личное (кнопки, календарь, города, значки трея) останутся."),
             TXT("сбросить всё настройки по умолчанию заново вернуть как было reset")},
        };
    }

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title(), TXT("Резервные копии, перенос меню и папка с настройками"));
        SettingsContext* c = &ctx;

        // ---- Резервные копии ----
        SettingGroup* backup = page->addGroup(TXT("Резервные копии"));
        SettingRow* restoreRow = backup->addRow(idx["data.restore"]);
        QComboBox* copies = comboBox();
        copies->setMinimumWidth(180);
        QPushButton* restoreBtn = actionButton(TXT("Восстановить"));
        copies->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        restoreBtn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        restoreRow->setControl(hbox({copies, restoreBtn}), SettingRow::Place::Below);
        auto fillCopies = [copies, restoreBtn] {
            copies->clear();
            const QLocale loc = Lang::locale();
            for (const Backups::Entry& e : Backups::list())
                copies->addItem(loc.toString(e.time, QLocale::ShortFormat) + QStringLiteral(" · ")
                                    + (Backups::hasSettings(e.file) ? TXT("меню и настройки") : TXT("только меню")), e.file);
            const bool any = copies->count() > 0;
            if (!any)
                copies->addItem(TXT("Копий пока нет — появится сама или по кнопке ниже"), QString());
            copies->setEnabled(any);
            restoreBtn->setEnabled(any);
        };
        fillCopies();
        QPushButton* nowBtn = actionButton(TXT("Сделать копию"));
        backup->addRow(idx["data.copyNow"])->setControl(nowBtn, SettingRow::Place::Right);
        QObject::connect(nowBtn, &QPushButton::clicked, nowBtn, [c, nowBtn, fillCopies] {
            c->saveNow();
            const bool ok = Backups::snapshot();
            nowBtn->setText(ok ? TXT("Копия сделана") : TXT("Не удалось"));
            fillCopies();
        });

        // Общая логика: проверка файла, подтверждение, восстановление
        auto restoreFrom = [c, fillCopies](const QString& file) {
            if (file.isEmpty())
                return;
            QWidget* w = c->window();
            if (!Backups::isValidMenuFile(file))
            {
                Ask::tell(w, TXT("Резервные копии меню"), TXT("Это не файл меню StartMenu."));
                return;
            }
            if (Backups::hasSettings(file)) // файл «Сохранить всё»
            {
                if (!Ask::confirm(w, TXT("Резервные копии меню"),
                                          TXT("Заменить меню, вид, панель и виджеты? Всё прежнее сохранится в папке копий."), TXT("Заменить"), Ask::Kind::Danger))
                    return;
                c->saveNow();
                const bool done = Backups::restoreAll(file);
                c->s().load();
                {
                    const SettingsContext::PresetScope guard(c);
                    c->refreshAll();
                    c->changed();
                }
                c->saveNow();
                fillCopies();
                if (done)
                    Ask::tell(w, TXT("Резервные копии меню"), TXT("Всё загружено."));
                else
                    Ask::tell(w, TXT("Резервные копии меню"), TXT("Не удалось загрузить файл."));
                return;
            }
            if (!Ask::confirm(w, TXT("Резервные копии меню"),
                                      TXT("Заменить текущие группы и плитки? Текущее меню тоже сохранится в копиях."), TXT("Заменить"), Ask::Kind::Danger))
                return;
            if (Backups::restore(file))
                Ask::tell(w, TXT("Резервные копии меню"), TXT("Меню восстановлено."));
            else
                Ask::tell(w, TXT("Резервные копии меню"), TXT("Не удалось восстановить меню."));
            fillCopies();
        };
        QObject::connect(restoreBtn, &QPushButton::clicked, restoreRow, [copies, restoreFrom] {
            restoreFrom(copies->currentData().toString());
        });

        // ---- Перенос в файл ----
        SettingGroup* transfer = page->addGroup(TXT("Перенос"));
        SettingRow* exportRow = transfer->addRow(idx["data.export"]);
        QPushButton* exportBtn = actionButton(TXT("Сохранить…"));
        exportRow->setControl(exportBtn);
        QObject::connect(exportBtn, &QPushButton::clicked, exportRow, [c] {
            const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            const QString file = QFileDialog::getSaveFileName(c->window(), TXT("Сохранить меню в файл"),
                                                              docs + QStringLiteral("/StartMenu-menu.json"), QStringLiteral("JSON (*.json)"));
            if (!file.isEmpty() && !Backups::exportTo(file))
                Ask::tell(c->window(), TXT("Резервные копии меню"), TXT("Не удалось сохранить файл."));
        });

        SettingRow* allRow = transfer->addRow(idx["data.exportAll"]);
        QPushButton* allBtn = actionButton(TXT("Сохранить…"));
        allRow->setControl(allBtn);
        QObject::connect(allBtn, &QPushButton::clicked, allRow, [c] {
            c->saveNow();
            const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            const QString file = QFileDialog::getSaveFileName(c->window(), TXT("Сохранить всё в файл"),
                                                              docs + QStringLiteral("/StartMenu-all.json"), QStringLiteral("JSON (*.json)"));
            if (!file.isEmpty() && !Backups::exportAll(file))
                Ask::tell(c->window(), TXT("Резервные копии меню"), TXT("Не удалось сохранить файл."));
        });

        SettingRow* importRow = transfer->addRow(idx["data.import"]);
        QPushButton* importBtn = actionButton(TXT("Загрузить…"));
        importRow->setControl(importBtn);
        QObject::connect(importBtn, &QPushButton::clicked, importRow, [c, restoreFrom] {
            const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            restoreFrom(QFileDialog::getOpenFileName(c->window(), TXT("Загрузить из файла"), docs, QStringLiteral("JSON (*.json)")));
        });

        SettingRow* pinsRow = transfer->addRow(idx["data.pins"]);
        QPushButton* pinsBtn = actionButton(TXT("Перенести"));
        pinsRow->setControl(pinsBtn);
        QObject::connect(pinsBtn, &QPushButton::clicked, pinsRow, [pinsBtn] {
            int added = 0;
            QApplication::setOverrideCursor(Qt::WaitCursor); // экспорт закреплений Windows — пара секунд
            {
                const FileLock lock;
                Config& cfg = Config::instance();
                cfg.load();
                added = PinSync::importWindowsPins();
                cfg.save();
            }
            QApplication::restoreOverrideCursor();
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.Items"))
            {
                SetEvent(ev); // открытое меню перечитает плитки
                CloseHandle(ev);
            }
            pinsBtn->setText(added ? TXT("Добавлено: %1").arg(added) : TXT("Новых нет"));
        });

        // ---- Папка настроек ----
        SettingGroup* files = page->addGroup(TXT("Файлы"));
        SettingRow* folderRow = files->addRow(idx["data.folder"]);
        QPushButton* folderBtn = actionButton(TXT("Открыть"));
        folderRow->setControl(folderBtn);
        QObject::connect(folderBtn, &QPushButton::clicked, folderRow, [] {
            WinShell::open(QFileInfo(Settings::filePath()).absolutePath());
        });
        page->addHint(TXT("Группы и плитки — в items.json, внешний вид — в settings.json."));

        // ---- Сброс всего: отдельной группой, подальше от «Сбросить раздел» внизу окна ----
        SettingRow* resetRow = page->addGroup()->addRow(idx["data.resetAll"]);
        QPushButton* resetBtn = actionButton(TXT("Сбросить всё"));
        resetRow->setControl(resetBtn);
        QObject::connect(resetBtn, &QPushButton::clicked, resetRow, [c] {
            if (auto* w = qobject_cast<SettingsWindow*>(c->window()))
                w->resetAll();
        });

        // ---- Дополнительно ----
        Collapsible* adv = page->addAdvanced();
        SettingRow* iconRow = adv->addRow(idx["data.clearIcons"]);
        QPushButton* iconBtn = actionButton(TXT("Очистить"));
        iconRow->setControl(iconBtn);
        QObject::connect(iconBtn, &QPushButton::clicked, iconRow, [iconBtn] {
            IconCache::clearDiskCache();
            iconBtn->setText(TXT("Кэш очищен"));
        });
        return page;
    }
}

// Сбрасывать нечего: копии и файлы настройками не являются
SectionDef dataSection()
{
    return {QStringLiteral("data"), title(), SectionIcon::Data, &index, &create, nullptr};
}
