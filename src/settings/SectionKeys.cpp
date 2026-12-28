// Раздел «Запуск и игры»: как открывать меню (Win, кнопка «Пуск»), автозапуск, Проводник,
// в «Дополнительно» — быстрый запуск и Win в окнах администратора. Своя панель задач (и она же в играх) —
// в разделе «Панель задач».
#include "Sections.h"
#include "../WelcomeApply.h"
#include "../AdminHook.h"
#include "../Lang.h"
#include "../PinSync.h"
#include "../SettingsWindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>

namespace
{
    const char* kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";

    QString title() { return TXT("Запуск и игры"); }

    // Как открывать меню: одно поле вместо трёх переключателей (startMenuKind + winKey + startButton). Файл настроек прежний.
    // 0 — наше: Win и кнопка «Пуск»; 1 — наше: только Win; 2 — наше: только кнопка «Пуск»; 3 — родное меню Windows; 4 — ничего не перехватывать.
    const IntField& openField()
    {
        static const IntField f{
            [](const Settings& s) {
                if (s.startMenuKind == 1)
                    return 3;
                return s.winKey ? (s.startButton ? 0 : 1) : (s.startButton ? 2 : 4);
            },
            [](Settings& s, int v) {
                s.startMenuKind = v == 3 ? 1 : 0;
                if (v == 3)
                    return;   // у родного меню Win и кнопка «Пуск» открывают его же; прежние значения не трогаем
                s.winKey = v == 0 || v == 1;
                s.startButton = v == 0 || v == 2;
            },
            nullptr};
        return f;
    }

    SectionIndex index()
    {
        return {
            {QStringLiteral("keys.startMenuKind"), TXT("Как открывать меню «Пуск»"),
             TXT("Что открывают клавиша Win и кнопка «Пуск» на панели задач: наше меню, родное меню Windows или ничего. Родное меню при нашем остаётся на Ctrl+Esc."),
             TXT("меню пуск родное стандартное наше windows выбор win виндовс клавиша кнопка панель задач перехват")},
            {QStringLiteral("keys.giveBack"), TXT("Вернуть как было в Windows"),
             TXT("Клавиша Win снова откроет «Пуск» Windows, внизу встанет панель Windows. Плитки и настройки сохранятся, а наше меню останется в значке у часов."),
             TXT("вернуть отключить убрать обратно стандартный пуск панель windows как раньше отмена")},
            {QStringLiteral("keys.autostart"), TXT("Запускать вместе с Windows"),
             TXT("Добавляет меню в автозагрузку, чтобы оно было готово после входа."), TXT("автозапуск автозагрузка старт")},
            {QStringLiteral("keys.explorerVerb"), TXT("«Закрепить в StartMenu» в меню Проводника"),
             TXT("Добавляет пункт в контекстное меню файла в Проводнике (в Windows 11 — в «Показать дополнительные параметры»)."),
             TXT("проводник контекстное меню закрепить")},
            {QStringLiteral("keys.fileVerb"), TXT("«Работа с файлом» в меню Проводника"),
             TXT("Правый клик по файлу: сжать, сменить формат, упаковать в ZIP. Исходный файл не меняется."),
             TXT("проводник сжать формат конвертировать музыка видео картинка zip")},
            {QStringLiteral("keys.games"), TXT("Игры на весь экран"),
             TXT("Пока игра на весь экран, обновления не ставятся, а меню открывается поверх неё."),
             TXT("игры полноэкранный панель задач")},
            {QStringLiteral("keys.fastLaunch"), TXT("Быстрый запуск при включении"),
             TXT("Меню стартует сразу при входе, без задержки обычной автозагрузки, и Win работает с первых секунд. Один раз потребуется разрешение администратора."),
             TXT("планировщик задержка автозагрузка администратор")},
            {QStringLiteral("keys.adminHook"), TXT("Win работает и в окнах администратора"),
             TXT("Windows не даёт обычным программам видеть клавиши, пока активно окно администратора. Включает маленького помощника с правами администратора, который ловит Win и клик по «Пуску», а по щелчку на панели открывает, сворачивает и закрывает такие окна."),
             TXT("администратор uac помощник перехват")},
        };
    }

    // Переключатель, чьё состояние живёт вне Settings (реестр, Планировщик): читаем «как есть» и подтягиваем при refresh
    Toggle* systemToggle(SettingsContext& ctx, SettingRow* row, bool (*current)())
    {
        auto* t = new Toggle;
        t->setChecked(current());
        row->setControl(t);
        ctx.onRefresh(t, [t, current] {
            const QSignalBlocker b(t);
            t->setChecked(current());
        });
        return t;
    }

    bool autostartOn() { return QSettings(kRunKey, QSettings::NativeFormat).contains("StartMenu"); }

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title());

        SettingGroup* keys = page->addGroup();
        SettingRow* openRow = keys->addRow(idx["keys.startMenuKind"]);
        ctx.describeNow(openRow, [](const Settings& s) {
            switch (openField().get(s))
            {
            case 0: return TXT("Сейчас наше меню открывают Win и кнопка «Пуск».");
            case 1: return TXT("Сейчас наше меню открывает только Win.");
            case 2: return TXT("Сейчас наше меню открывает только кнопка «Пуск».");
            case 3: return TXT("Сейчас открывается меню Windows.");
            default: return TXT("Сейчас наше меню открывается только из значка у часов.");
            }
        }, TXT("Выберите, что открывают клавиша Win и кнопка «Пуск». Меню Windows при нашем остаётся на Ctrl+Esc."));
        ctx.bindCombo(openRow, openField(),
                      {TXT("Наше меню: Win и кнопка «Пуск»"), TXT("Наше меню: только Win"), TXT("Наше меню: только кнопка «Пуск»"),
                       TXT("Родное меню Windows"), TXT("Ничего не перехватывать")});

        QPushButton* back = actionButton(TXT("Вернуть как было"));
        keys->addRow(idx["keys.giveBack"])->setControl(back);
        const auto backState = [back] {
            const bool given = Wizard::givenBack(Settings::get());
            back->setEnabled(!given);
            back->setText(given ? TXT("Уже как было") : TXT("Вернуть как было"));
        };
        backState();
        ctx.onChange(back, backState);
        SettingsContext* own = &ctx;
        QObject::connect(back, &QPushButton::clicked, back, [own] {
            if (auto* w = qobject_cast<SettingsWindow*>(own->window()))
                w->giveBack();
        });

        SettingGroup* start = page->addGroup();
        Toggle* autostart = systemToggle(ctx, start->addRow(idx["keys.autostart"]), &autostartOn);
        QObject::connect(autostart, &QAbstractButton::toggled, autostart, [](bool on) {
            QSettings reg(kRunKey, QSettings::NativeFormat);
            if (on)
                reg.setValue("StartMenu", QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
            else
                reg.remove("StartMenu");
        });

        SettingGroup* shell = page->addGroup(TXT("Проводник"));
        Toggle* verb = systemToggle(ctx, shell->addRow(idx["keys.explorerVerb"]), &PinSync::explorerVerbInstalled);
        QObject::connect(verb, &QAbstractButton::toggled, verb, [](bool on) { PinSync::setExplorerVerb(on); });
        Toggle* work = systemToggle(ctx, shell->addRow(idx["keys.fileVerb"]), &PinSync::fileVerbInstalled);
        QObject::connect(work, &QAbstractButton::toggled, work, [](bool on) { PinSync::setFileVerb(on); });
        page->addHint(TXT("Ярлыки, закреплённые через «Закрепить на начальном экране», появляются в группе «Закреплённые» сами."));

        // ---- Дополнительно ----
        Collapsible* adv = page->addAdvanced();
        Toggle* fast = systemToggle(ctx, adv->addRow(idx["keys.fastLaunch"]), &AdminHook::launchTaskInstalled);
        QObject::connect(fast, &QAbstractButton::toggled, fast, [fast](bool on) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const bool ok = on ? AdminHook::enableFastLaunch() : AdminHook::disableFastLaunch();
            QApplication::restoreOverrideCursor();
            if (!ok) // отказались в окне Windows или не вышло — возвращаем как было
            {
                const QSignalBlocker b(fast);
                fast->setChecked(AdminHook::launchTaskInstalled());
            }
        });

        Toggle* hook = systemToggle(ctx, adv->addRow(idx["keys.adminHook"]), &AdminHook::taskInstalled);
        QObject::connect(hook, &QAbstractButton::toggled, hook, [hook](bool on) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const bool ok = on ? AdminHook::enable() : AdminHook::disable();
            QApplication::restoreOverrideCursor();
            if (!ok)
            {
                const QSignalBlocker b(hook);
                hook->setChecked(AdminHook::taskInstalled());
            }
        });

        // Про игры здесь только то, что происходит само, и ссылка на настройки панели
        SettingRow* games = page->addGroup()->addRow(idx["keys.games"]);
        QPushButton* toPanel = actionButton(TXT("Панель в играх"));
        games->setControl(toPanel);
        SettingsContext* c = &ctx;
        QObject::connect(toPanel, &QPushButton::clicked, toPanel, [c] {
            if (auto* w = qobject_cast<SettingsWindow*>(c->window()))
                w->openSetting(QStringLiteral("taskbar.gameBar"));
        });

        return page;
    }

    // Только поля Settings; автозапуск, реестр, Проводник и задания Планировщика не сбрасываем
    void reset(Settings& s, const Settings& d)
    {
        s.startMenuKind = d.startMenuKind;
        s.winKey = d.winKey;
        s.startButton = d.startButton;
    }
}

SectionDef keysSection()
{
    return {QStringLiteral("keys"), title(), SectionIcon::Keys, &index, &create, &reset, TXT("Программа")};
}
