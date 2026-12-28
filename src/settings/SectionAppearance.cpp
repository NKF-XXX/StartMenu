// Раздел «Вид»: стиль, пресет, тема (+расписание), фон и эффект, углы и рамка, цвета.
// Особая логика из старого окна: смена стиля (у каждого свой сохранённый вид) и применение пресета.
#include "Sections.h"
#include "Previews.h"
#include "../Lang.h"
#include "../Skin.h"
#include "../Shell.h"

#include <QTimer>
#include <QLabel>

namespace
{
    QString title() { return TXT("Вид"); }

    SectionIndex index()
    {
        return {
            {QStringLiteral("appearance.skin"), TXT("Стиль меню"),
             TXT("Общий облик меню: формы плиток, шрифты, отступы. У каждого стиля свои сохранённые цвета, они не теряются при переключении."),
             TXT("скин оформление классический studio bento fluent дизайн")},
            {QStringLiteral("appearance.preset"), TXT("Готовый набор"),
             TXT("Одним щелчком задаёт цвета, фон, размер и названия плиток. Поведение, виджеты и тема не меняются. «Свои настройки» включаются сами, как только вы что-то поправили."),
             TXT("пресет шаблон прозрачный сплошной крупный компактный") + QLatin1Char(' ') + TXT("чистый без названий без фона")},
            {QStringLiteral("appearance.theme"), TXT("Тема"),
             TXT("Тёмное или светлое оформление меню. Можно следовать за Windows или менять по времени суток."),
             TXT("тёмная светлая ночь день расписание windows") + QLatin1Char(' ') + TXT("темнее светлее")},
            {QStringLiteral("appearance.lightFromMin"), TXT("Светлая тема с"), TXT("Во сколько утром меню становится светлым."),
             TXT("расписание время утро день")},
            {QStringLiteral("appearance.darkFromMin"), TXT("Тёмная тема с"), TXT("Во сколько вечером меню становится тёмным."),
             TXT("расписание время вечер ночь")},
            {QStringLiteral("appearance.effect"), TXT("Фон меню"),
             TXT("Сплошной цвет, живое матовое стекло Windows, собственное размытие того, что за меню, или жидкое стекло с преломлением и бликами по краю."),
             TXT("эффект стекло acrylic blur размытие прозрачность")},
            {QStringLiteral("appearance.opacity"), TXT("Непрозрачность меню"),
             TXT("Чем меньше, тем сильнее сквозь меню видно рабочий стол. В светлой теме фон автоматически плотнее."),
             TXT("прозрачность прозрачное alpha")},
            {QStringLiteral("appearance.blurRadius"), TXT("Сила размытия"),
             TXT("Насколько размыто то, что видно сквозь меню. Работает при «своём размытии» и «жидком стекле»."),
             TXT("blur размытие фон")},
            {QStringLiteral("appearance.glassStrength"), TXT("Сила стекла"),
             TXT("Насколько выражены выпуклая кромка, преломление фона у края и блики. Работает только при «жидком стекле»."),
             TXT("жидкое стекло кромка преломление блик liquid glass")},
            {QStringLiteral("appearance.glassFilm"), TXT("Мыльная плёнка"),
             TXT("Радужный перелив на стекле. При нуле его нет совсем."),
             TXT("мыльная плёнка радуга перелив жидкое стекло")},
            {QStringLiteral("appearance.glassFilmAll"), TXT("Перелив на всём стекле"),
             TXT("Радужные разводы, как на мыльном пузыре. Выключено — цвет переливается только по краю."),
             TXT("мыльная плёнка радуга перелив жидкое стекло")},
            {QStringLiteral("appearance.background"), TXT("Цвет фона"),
             TXT("Основной цвет окна меню. В светлой теме тёмный цвет автоматически заменяется светлым того же оттенка."),
             TXT("цвет фон заливка") + QLatin1Char(' ') + TXT("темнее светлее")},
            {QStringLiteral("appearance.radius"), TXT("Скругление углов"), TXT("Насколько закруглены углы окна меню."),
             TXT("углы радиус круглые")},
            {QStringLiteral("appearance.border"), TXT("Рамка по краю"), TXT("Тонкая светлая линия по краю окна меню."),
             TXT("граница контур обводка")},
            {QStringLiteral("appearance.accent"), TXT("Акцентный цвет"),
             TXT("Цвет выделений: ползунки, полоса плеера, активные элементы меню."), TXT("акцент цвет выделение")},
            {QStringLiteral("appearance.systemAccent"), TXT("Акцент как в Windows"),
             TXT("Брать акцентный цвет из настроек Windows вместо своего."), TXT("акцент windows системный цвет")},
            {QStringLiteral("appearance.textColor"), TXT("Цвет текста"),
             TXT("Цвет подписей и надписей в меню. Светлый текст в светлой теме заменяется тёмным."), TXT("текст шрифт цвет подписи")},
        };
    }

    // Все поля «вида» (то же, что Settings::readLook): пресет возвращает их к умолчаниям стиля
    void copyLook(Settings& s, const Settings& f)
    {
        s.background = f.background;
        s.opacity = f.opacity;
        s.effect = f.effect;
        s.blurRadius = f.blurRadius;
        s.glassStrength = f.glassStrength;
        s.glassFilm = f.glassFilm;
        s.glassFilmAll = f.glassFilmAll;
        s.radius = f.radius;
        s.accent = f.accent;
        s.systemAccent = f.systemAccent;
        s.textColor = f.textColor;
        s.groupColor = f.groupColor;
        s.groupOpacity = f.groupOpacity;
        s.tileOpacity = f.tileOpacity;
        s.border = f.border;
        s.cell = f.cell;
        s.showLabels = f.showLabels;
        s.adaptive = f.adaptive;
        s.fontPx = f.fontPx;
        s.animation = f.animation;
        s.animationMs = f.animationMs;
        s.tileFill = f.tileFill;
        s.tileFillOpacity = f.tileFillOpacity;
    }

    // Готовые наборы по порядку карточек; числа хранятся в файле, поэтому 2…4 (прежние наборы) не занимаем
    constexpr int PresetIds[] = {0, 1, 6, 9, 7, 8, 5};
    enum { PresetCompact = 5, PresetClear = 6, PresetSolid = 7, PresetLarge = 8, PresetClean = 9 };

    int presetCard(int preset)
    {
        const auto it = std::find(std::begin(PresetIds), std::end(PresetIds), preset);
        return it == std::end(PresetIds) ? 0 : int(it - std::begin(PresetIds));
    }

    // Применить пресет: поведение, виджеты, язык и тему он не трогает
    void applyPreset(SettingsContext* c, int index)
    {
        Settings& s = Settings::get();
        // «Компактный» приносит низкое меню и забирает его с собой
        static int heightBefore = -1;
        if (index == PresetCompact && s.preset != PresetCompact)
            heightBefore = s.height;
        else if (index != PresetCompact && s.preset == PresetCompact)
            s.height = heightBefore >= 0 ? heightBefore : c->defaults().height;
        {
            auto guard = c->presetScope(); // пресет не превращается в «Свои настройки»
            Settings fresh;
            fresh.skin = s.skin;
            Skin::select(s.skin);
            Skin::current().preset(fresh); // цвета и фон «как задумано» в выбранном стиле
            copyLook(s, fresh);
            switch (index)
            {
            case PresetClear: // обои хорошо видны
                s.effect = Settings::Effect::Blur;
                s.blurRadius = 24;
                s.opacity = 35;
                break;
            case PresetClean: // фона нет совсем, у плиток только значки
                if (s.skin != 4) // у «Стекла» своё стекло
                {
                    s.effect = Settings::Effect::Blur;
                    s.blurRadius = 24;
                }
                s.opacity = 0;
                s.showLabels = false;
                break;
            case PresetSolid:
                s.effect = Settings::Effect::None;
                s.opacity = 100;
                break;
            case PresetLarge: // размер задаём сами, иначе его подберёт подстройка под окно
                s.adaptive = false;
                s.cell = std::clamp(qRound(fittedCell() * 1.15), 58, 80); // крупнее того, что подобрало само меню
                s.fontPx = 14;
                break;
            case PresetCompact:
                s.adaptive = false;
                s.cell = 38;
                s.fontPx = 11;
                s.height = 440;
                break;
            default:
                break;
            }
            s.preset = index;
            c->refreshAll();
            c->changed();
        }
    }

    // Смена стиля: у каждого стиля свой сохранённый вид. Если стиль ещё не настраивали — его стандартные цвета.
    void switchSkin(SettingsContext* c, int skin)
    {
        Settings& s = Settings::get();
        if (skin == s.skin)
            return;
        s.save(); // запомнить вид стиля, с которого уходим
        s.taskbarStyle = 0; // один стиль на всё: панель и её окна берут его у меню (своё можно выбрать потом)
        if (!s.restoreStyle(skin))
        {
            applyPreset(c, 1);
            return;
        }
        {
            auto guard = c->presetScope(); // пресет тоже восстановлен из стиля — не сбрасываем
            s.apply();
            c->refreshAll();
            c->changed();
        }
    }

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title());
        SettingsContext* c = &ctx; // ctx живёт дольше страницы — в лямбдах храним указатель

        // Порядок на экране задаём здесь, строки ниже встают в свои группы
        page->addTab(TXT("Стиль и тема"));
        SettingGroup* themeGroup = page->addGroup();
        SettingGroup* look = page->addGroup();
        page->addTab(TXT("Цвета и фон"));
        QLabel* own = page->addHint(QString()); // одна подпись вместо метки «для этого стиля» в каждой строке
        SettingGroup* colors = page->addGroup(TXT("Цвета"));
        SettingGroup* bg = page->addGroup(TXT("Фон"));
        SettingGroup* shape = page->addGroup(TXT("Углы и рамка"));

        // ---- Стиль и пресет ----

        // Стиль: общее для всех стилей поле (не «для этого стиля»); выбор запускает смену стиля
        QList<CardSpec> skinCards;
        const QStringList skinNames = Skin::names();
        for (int i = 0; i < skinNames.size(); ++i)
            skinCards.append(CardSpec{skinNames[i], new StylePreview(i)});
        IntField skinField{[](const Settings& s) { return s.skin; }, [c](Settings&, int v) { switchSkin(c, v); }, nullptr};
        SettingRow* skinRow = look->addRow(idx["appearance.skin"]);
        ctx.bindCards(skinRow, skinField, skinCards)->setMinCardWidth(112); // все пять в ряд
        ctx.describeNow(skinRow, [](const Settings& s) {
            switch (s.skin)
            {
            case 0: return TXT("Сейчас «Классический»: ровная сетка плиток с крупными значками.");
            case 1: return TXT("Сейчас Studio: строгие плитки, тонкие линии, почти острые углы.");
            case 2: return TXT("Сейчас Bento: круглые углы, плитки в цвет значков.");
            case 3: return TXT("Сейчас Fluent: как в Windows 11, лёгкий фон и плитки почти без рамок.");
            default: return TXT("Сейчас «Стекло»: всё меню — одна прозрачная пластина.");
            }
        });

        // Пресет: «Свои настройки» (0) выбираются сами; остальные применяют набор
        IntField presetField{[](const Settings& s) { return presetCard(s.preset); },
                             [c](Settings&, int v) {
                                 if (v > 0)
                                     applyPreset(c, PresetIds[v]);
                                 else
                                     c->refreshAll(); // вернуть отметку на текущий пресет
                             },
                             IntField::memberAddress(&Settings::preset)};
        SettingRow* presetRow = look->addRow(idx["appearance.preset"]);
        CardPicker* presets = ctx.bindCards(presetRow, presetField,
                      {{TXT("Свои настройки"), new PresetPreview(0), {}, TXT("Включается сама, когда вы правите цвета или фон.")},
                       {TXT("Стандартный"), new PresetPreview(1), {}, TXT("Цвета и фон по умолчанию для этого стиля.")},
                       {TXT("Прозрачный"), new PresetPreview(PresetClear)},
                       {TXT("Чистый"), new PresetPreview(PresetClean), {}, TXT("Фона нет, обои размыты, у плиток только значки.")},
                       {TXT("Сплошной"), new PresetPreview(PresetSolid)},
                       {TXT("Крупный"), new PresetPreview(PresetLarge), {}, TXT("Большие значки и подписи.")},
                       {TXT("Компактный"), new PresetPreview(PresetCompact), {}, TXT("Мелкие плитки, низкое меню.")}});
        // Набор, который в этом стиле не отличить от стандартного, не предлагаем
        const auto presetCards = [presets] {
            const int skin = Settings::get().skin;
            presets->setCardEnabled(2, skin != 4);
            presets->setCardToolTip(2, skin == 4 ? TXT("Стиль «Стекло» и так прозрачный.") : TXT("Сквозь меню хорошо видны обои."));
            presets->setCardEnabled(4, skin != 0 && skin != 4);
            presets->setCardToolTip(4, skin == 4 ? TXT("Стиль «Стекло» без прозрачности не бывает.") : skin == 0 ? TXT("Этот стиль и так почти сплошной.") : TXT("Плотный фон, обои не просвечивают."));
        };
        presetCards();
        c->onRefresh(presets, presetCards);
        ctx.describeNow(presetRow, [](const Settings& s) {
            switch (s.preset)
            {
            case 1: return TXT("Сейчас «Стандартный»: как задумано в этом стиле.");
            case PresetClear: return TXT("Сейчас «Прозрачный»: обои хорошо видны.");
            case PresetClean: return TXT("Сейчас «Чистый»: фона нет, у плиток только значки.");
            case PresetSolid: return TXT("Сейчас «Сплошной»: обои не просвечивают.");
            case PresetLarge: return TXT("Сейчас «Крупный»: большие значки и подписи.");
            case PresetCompact: return TXT("Сейчас «Компактный»: мелкие плитки, низкое меню.");
            default: return TXT("Сейчас «Свои настройки»: вы меняли вид сами.");
            }
        });
        presetRow->setResetHandler({}); // сброс стёр бы свои цвета и фон; карточка «Стандартный» рядом

        // ---- Тема ----
        SettingRow* themeRow = themeGroup->addRow(idx["appearance.theme"]);
        ctx.blockWhen(themeRow, [](const Settings& s) { return s.skin == 4 ? TXT("У стиля «Стекло» один вид: светлой и тёмной темы нет.") : QString(); });
        ctx.describeNow(themeRow, [](const Settings& s) {
            return s.theme == 0 ? TXT("Сейчас всегда тёмная.") : s.theme == 1 ? TXT("Сейчас всегда светлая.")
                 : s.theme == 2 ? TXT("Сейчас меняется вместе с Windows.") : TXT("Сейчас меняется по часам.");
        });
        ctx.bindCards(themeRow, &Settings::theme,
                      {{TXT("Тёмная"), new ThemePreview(0)}, {TXT("Светлая"), new ThemePreview(1)}, {TXT("Как в Windows"), new ThemePreview(2)},
                       {TXT("По расписанию"), new ThemePreview(3), {}, TXT("Днём светлая, вечером тёмная.")}});
        SettingRow* lightRow = themeGroup->addRow(idx["appearance.lightFromMin"]);
        ctx.bindTime(lightRow, &Settings::lightFromMin);
        SettingRow* darkRow = themeGroup->addRow(idx["appearance.darkFromMin"]);
        ctx.bindTime(darkRow, &Settings::darkFromMin);
        for (QWidget* r : QList<QWidget*>{lightRow, darkRow})
            ctx.showWhen(r, [](const Settings& s) { return s.theme == 3 && s.skin != 4; }); // расписание — только при теме «По расписанию»

        // ---- Фон меню ----
        // Сквозь почти сплошной фон стекла не видно: вместе с ним убавляем плотность, вместе со «Сплошным» — возвращаем
        const IntField effectField{
            [](const Settings& s) { return int(s.effect); },
            [c](Settings& s, int v) {
                static int solidOpacity = -1, glassOpacity = 60;
                const auto next = Settings::Effect(v);
                if (!c->loading() && next != s.effect)
                {
                    if (s.effect == Settings::Effect::None && s.opacity > 75)
                    {
                        solidOpacity = s.opacity;
                        s.opacity = glassOpacity;
                    }
                    else if (next == Settings::Effect::None && s.opacity <= 75)
                    {
                        // «Сплошной» и правда сплошной, даже если прозрачность убавили давно: плотность стиля
                        glassOpacity = s.opacity;
                        const int own = c->defaults().opacity;
                        s.opacity = solidOpacity >= 0 ? solidOpacity : own > 75 ? own : 100;
                    }
                    QTimer::singleShot(0, c, [c] { c->refreshAll(); });
                }
                s.effect = next;
            },
            IntField::memberAddress(&Settings::effect)};
        SettingRow* effectRow = bg->addRow(idx["appearance.effect"]);
        ctx.describeNow(effectRow, [](const Settings& s) {
            switch (s.effect)
            {
            case Settings::Effect::None: return TXT("Сейчас сплошной цвет: обои за меню не размываются.");
            case Settings::Effect::Acrylic: return TXT("Сейчас матовое стекло Windows.");
            case Settings::Effect::Blur: return TXT("Сейчас своё размытие: обои за меню мягко размыты.");
            default: return TXT("Сейчас жидкое стекло: край меню преломляет обои.");
            }
        });
        ctx.bindCards(effectRow, effectField,
                      {{TXT("Сплошной"), new EffectPreview(0)},
                       {TXT("Стекло Windows"), new EffectPreview(1)},
                       {TXT("Своё размытие"), new EffectPreview(2)},
                       {TXT("Жидкое стекло"), new EffectPreview(3), {}, TXT("Край стекла преломляет фон, по кромке — блик.")}});
        SettingRow* opacityRow = bg->addRow(idx["appearance.opacity"]);
        ctx.bindSlider(opacityRow, &Settings::opacity, 0, 100, QStringLiteral("%"));
        ctx.blockWhen(opacityRow, [](const Settings& s) {
            return s.taskbarEnabled && s.taskbarMatch == 1 ? TXT("Задаётся в «Панель задач › Фон»: меню берёт плотность у панели.") : QString();
        }, QStringLiteral("taskbar.opacity"));
        SettingRow* blurRow = bg->addRow(idx["appearance.blurRadius"]);
        ctx.bindSlider(blurRow, &Settings::blurRadius, 4, 120, QStringLiteral(" px"));
        ctx.blockWhen(blurRow, [](const Settings& s) {
            return s.grabsBackdrop() && WinShell::wallpaperMoves() ? TXT("Обои движутся — размытие задаёт Windows") : QString();
        });
        ctx.showWhen(blurRow, [](const Settings& s) { return s.grabsBackdrop(); }); // размытие — при «своём размытии» и «жидком стекле»
        SettingRow* glassRow = bg->addRow(idx["appearance.glassStrength"]);
        ctx.bindSlider(glassRow, &Settings::glassStrength, 0, 100, QStringLiteral("%"));
        ctx.showWhen(glassRow, [](const Settings& s) { return s.effect == Settings::Effect::Liquid; });
        SettingRow* filmPower = bg->addRow(idx["appearance.glassFilm"]);
        ctx.bindSlider(filmPower, &Settings::glassFilm, 0, 100, QStringLiteral("%"));
        ctx.showWhen(filmPower, [](const Settings& s) { return s.effect == Settings::Effect::Liquid; });
        SettingRow* filmRow = bg->addRow(idx["appearance.glassFilmAll"]);
        ctx.bindToggle(filmRow, &Settings::glassFilmAll);
        ctx.showWhen(filmRow, [](const Settings& s) { return s.effect == Settings::Effect::Liquid && s.glassFilm > 0; });
        ctx.bindColor(colors->addRow(idx["appearance.background"]), &Settings::background);

        // ---- Углы и рамка ----
        SettingRow* radiusRow = shape->addRow(idx["appearance.radius"]);
        ctx.bindSlider(radiusRow, &Settings::radius, 0, 32, QStringLiteral(" px"));
        ctx.bindToggle(shape->addRow(idx["appearance.border"]), &Settings::border);

        // ---- Цвета ----
        SettingRow* accentRow = colors->addRow(idx["appearance.accent"]);
        ctx.bindColor(accentRow, &Settings::accent);
        ctx.blockWhen(accentRow, [](const Settings& s) { // свой цвет не нужен, если берём из Windows
            return s.systemAccent ? TXT("Берётся из Windows: выключите «Акцент как в Windows».") : QString();
        });
        ctx.bindToggle(colors->addRow(idx["appearance.systemAccent"]), &Settings::systemAccent);
        SettingRow* textRow = colors->addRow(idx["appearance.textColor"]);
        ctx.bindColor(textRow, &Settings::textColor);
        // Светлая тема слишком светлый текст исправляет сама, в тёмной цвет берётся как есть
        const auto warn = [textRow, plain = textRow->description()] {
            const Settings& s = Settings::get();
            const bool bad = !Theme::Light && SetUi::contrast(s.textColor, QColor(s.background.rgb())) < 3.0;
            textRow->setDescription(bad ? TXT("Почти сливается с фоном: надписи в меню будет не прочитать. Выберите цвет светлее.") : plain);
        };
        warn();
        ctx.onChange(textRow, warn);

        for (SettingGroup* g : {colors, bg, shape})
            for (SettingRow* r : g->findChildren<SettingRow*>())
                r->setPerStyle(false);
        const auto owner = [own] {
            own->setText(TXT("Эти настройки — свои у каждого стиля меню. Сейчас: %1.").arg(Skin::names().value(Settings::get().skin)));
        };
        owner();
        ctx.onChange(own, owner);

        page->addTab(TXT("Плитки"));
        addTilesRows(ctx, *page);
        return page;
    }

    // Стиль не сбрасываем (решение владельца). Пресет возвращается на «Стандартный»; d — умолчания текущего стиля
    void reset(Settings& s, const Settings& d)
    {
        s.theme = d.theme;
        s.lightFromMin = d.lightFromMin;
        s.darkFromMin = d.darkFromMin;
        s.effect = d.effect;
        s.opacity = d.opacity;
        s.blurRadius = d.blurRadius;
        s.glassStrength = d.glassStrength;
        s.glassFilm = d.glassFilm;
        s.glassFilmAll = d.glassFilmAll;
        s.radius = d.radius;
        s.border = d.border;
        s.background = d.background;
        s.accent = d.accent;
        s.systemAccent = d.systemAccent;
        s.textColor = d.textColor;
        s.preset = 1;
        resetTiles(s, d);
    }

    SectionIndex fullIndex() { return joined(index(), tilesIndex()); }
}

SectionDef appearanceSection()
{
    return {QStringLiteral("appearance"), title(), SectionIcon::Appearance, &fullIndex, &create, &reset, TXT("Внешний вид")};
}
