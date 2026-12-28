// Раздел «О программе и язык» — ОБРАЗЕЦ для агентов этапа 2: индекс поиска, фабрика, сброс,
// привязки, зависимость, «Дополнительно», кнопки-действия и строка с меняющимся пояснением.
#include "HealthRows.h"
#include "Sections.h"
#include "../Lang.h"
#include "../Shell.h"
#include "../Updater.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUrl>

namespace
{
    QString title() { return TXT("О программе и язык"); }

    // Индекс поиска: те же тексты, что и в строках (строки берут их отсюда по id)
    SectionIndex index()
    {
        QList<SettingInfo> all{
            {QStringLiteral("about.language"), TXT("Язык"), TXT("Язык меню и настроек. «Как в Windows» выбирает его сам."),
             TXT("перевод интерфейс language")},
            {QStringLiteral("about.wizard"), TXT("Пройти мастер заново"),
             TXT("Стиль, программы, виджеты и панель по шагам. Ничего не сбрасывается."), TXT("мастер первый запуск приветствие настройка welcome wizard")},
            {QStringLiteral("about.version"), TXT("Версия и обновления"), TXT("Какая версия стоит сейчас и есть ли новее."),
             TXT("обновить скачать github")},
            {QStringLiteral("about.checkUpdates"), TXT("Проверять обновления"),
             TXT("Примерно раз в 30 минут меню спрашивает у GitHub номер последней версии. Данные о вас не отправляются."),
             TXT("обновление автоматически github")},
            {QStringLiteral("about.showWhatsNew"), TXT("Показывать «Что нового»"),
             TXT("После обновления один раз показывает карточку со списком изменений."), TXT("изменения новости обновление")},
            {QStringLiteral("about.autoUpdate"), TXT("Ставить обновления сами"),
             TXT("Раз в сутки скачивает и ставит новую версию, меню перезапускается на пару секунд. Не во время игр и презентаций."),
             TXT("автоматически установка обновление")},
            {QStringLiteral("about.remind"), TXT("Снова напоминать о пропущенной версии"),
             TXT("Вы просили больше не напоминать об одной из версий."), TXT("напоминание обновление скрыть")},
            {QStringLiteral("about.feedback"), TXT("Отзыв, ошибка или идея"),
             TXT("Короткая форма в браузере, регистрация не нужна. С ней уйдут только версия программы и стиль меню."), TXT("ошибка баг идея отзыв github")},
        };
        const SectionIndex health = Health::index(); // не временный объект: ссылка на список иначе повиснет
        for (const SettingInfo& i : health.list())
            all.append(i);
        return SectionIndex(all);
    }

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title(), TXT("Язык, версия, обновления и обратная связь"));

        page->addTab(TXT("Программа"));
        // ---- Язык: особая логика — окно пересоздаётся на новом языке ----
        SettingGroup* lang = page->addGroup();
        SettingRow* langRow = lang->addRow(idx["about.language"]);
        QComboBox* langBox = comboBox();
        langBox->addItem(TXT("Как в Windows"), QStringLiteral("auto"));
        for (const Lang::Info& l : Lang::available())
            langBox->addItem(l.native, l.code);
        langBox->setMinimumWidth(180);
        langRow->setControl(langBox);
        auto syncLang = [langBox] {
            const QSignalBlocker b(langBox);
            langBox->setCurrentIndex(qMax(0, langBox->findData(Settings::get().language)));
        };
        syncLang();
        ctx.onRefresh(langBox, syncLang);
        SettingsContext* c = &ctx; // ctx живёт дольше страницы — в отложенных лямбдах храним указатель
        auto setLanguage = [c](const QString& code) {
            if (code == Settings::get().language)
                return;
            Settings::get().language = code;
            Lang::load(code);
            c->requestLanguageChange(); // сохранит и пересоздаст окно
        };
        QObject::connect(langBox, &QComboBox::activated, langBox, [langBox, setLanguage](int i) {
            setLanguage(langBox->itemData(i).toString());
        });
        // Точка «изменено» вручную: сброс языка тоже пересоздаёт окно, поэтому не trackModified
        ctx.onChange(langRow, [langRow] { langRow->setModified(Settings::get().language != QStringLiteral("auto")); });
        langRow->setModified(Settings::get().language != QStringLiteral("auto"));
        langRow->setResetHandler([setLanguage] { setLanguage(QStringLiteral("auto")); });

        SettingRow* wizard = lang->addRow(idx["about.wizard"]);
        QPushButton* wizardBtn = actionButton(TXT("Открыть мастер"));
        wizard->setControl(wizardBtn);
        QObject::connect(wizardBtn, &QPushButton::clicked, wizardBtn, [c] {
            c->saveNow(); // мастер читает настройки из файла
            WinShell::startSelf(QStringLiteral("--welcome"));
        });

        // ---- Версия и обновления ----
        SettingGroup* upd = page->addGroup(TXT("Обновления"));
        SettingRow* version = upd->addRow(idx["about.version"]);
        QPushButton* checkNow = actionButton(TXT("Проверить сейчас"));
        QPushButton* install = actionButton(QString(), true);
        version->setControl(hbox({checkNow, install}));
        // Пояснение строки — живой статус версии
        auto showState = [version, install] {
            const auto info = Updater::available();
            version->setDescription(info ? TXT("Доступна версия %1 (у вас %2)").arg(info->version, Updater::currentVersion())
                                         : TXT("Версия %1 — последняя").arg(Updater::currentVersion()));
            install->setVisible(info.has_value());
            if (info)
                install->setText(TXT("Обновить до %1").arg(info->version));
        };
        showState();
        QObject::connect(checkNow, &QPushButton::clicked, version, [version, checkNow, showState] {
            checkNow->setEnabled(false);
            version->setDescription(TXT("Проверяю…"));
            QPointer<SettingRow> guard(version);
            Updater::check(true, [guard, checkNow, showState](bool ok) {
                if (!guard)
                    return; // окно уже закрыли
                checkNow->setEnabled(true);
                showState();
                if (!ok)
                    guard->setDescription(TXT("Не удалось связаться с GitHub. Проверьте интернет."));
            });
        });
        QObject::connect(install, &QPushButton::clicked, version, [version, install] {
            const auto info = Updater::available();
            if (!info)
                return;
            install->setEnabled(false);
            version->setDescription(TXT("Скачиваю установщик…"));
            QPointer<SettingRow> guard(version);
            Updater::install(*info, [guard, install](bool ok) {
                if (!guard)
                    return;
                install->setEnabled(true);
                guard->setDescription(ok ? TXT("Установщик запущен.") : TXT("Открыл страницу загрузки в браузере."));
            });
        });

        ctx.bindToggle(upd->addRow(idx["about.checkUpdates"]), &Settings::checkUpdates);
        ctx.bindToggle(upd->addRow(idx["about.showWhatsNew"]), &Settings::showWhatsNew);

        SettingRow* autoRow = upd->addRow(idx["about.autoUpdate"]);
        ctx.bindToggle(autoRow, &Settings::autoUpdate);
        ctx.blockWhen(autoRow, [](const Settings& s) { // зависимость: без проверки нет и автоустановки
            return s.checkUpdates ? QString() : TXT("Сначала включите «Проверять обновления».");
        });

        // Служебное поле hiddenUpdate: строка видна, только если человек скрыл какую-то версию
        SettingRow* remind = upd->addRow(idx["about.remind"]);
        QPushButton* remindBtn = actionButton(TXT("Напоминать снова"));
        remind->setControl(remindBtn);
        ctx.showWhen(remind, [](const Settings& s) { return !s.hiddenUpdate.isEmpty(); });
        auto remindText = [remind] {
            if (!Settings::get().hiddenUpdate.isEmpty())
                remind->setDescription(TXT("Вы просили не напоминать о версии %1.").arg(Settings::get().hiddenUpdate));
        };
        remindText(); // сразу, а не только после первой правки
        ctx.onChange(remind, remindText);
        QObject::connect(remindBtn, &QPushButton::clicked, remind, [c] {
            Settings::get().hiddenUpdate.clear();
            c->changed();
        });

        // ---- Обратная связь ----
        SettingGroup* fb = page->addGroup(TXT("Обратная связь"));
        SettingRow* report = fb->addRow(idx["about.feedback"]);
        QPushButton* reportBtn = actionButton(TXT("Написать"));
        reportBtn->setToolTip(Updater::feedbackUrl());
        report->setControl(reportBtn);
        QObject::connect(reportBtn, &QPushButton::clicked, reportBtn, [] { QDesktopServices::openUrl(QUrl(Updater::feedbackUrl())); });

        page->addTab(TXT("Всё ли работает"));
        Health::build(ctx, page);
        return page;
    }

    // Язык не сбрасываем (решение владельца), служебные поля — тоже
    void reset(Settings& s, const Settings& d)
    {
        s.checkUpdates = d.checkUpdates;
        s.showWhatsNew = d.showWhatsNew;
        s.autoUpdate = d.autoUpdate;
    }
}

SectionDef aboutSection()
{
    return {QStringLiteral("about"), title(), SectionIcon::About, &index, &create, &reset};
}
