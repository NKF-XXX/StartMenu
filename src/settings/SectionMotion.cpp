// Раздел «Анимации»: всё движение в одном месте — выключатель сразу всего, значки и появление меню, значки на панели.
#include "Sections.h"
#include "Previews.h"
#include "../Lang.h"
#include "../Theme.h"

namespace
{
    QString title() { return TXT("Анимации"); }

    SectionIndex index()
    {
        return {
            {QStringLiteral("appearance.noMotion"), TXT("Без анимации"),
             TXT("Выключает движение сразу везде: меню, панель, виджеты и это окно. Настройки отдельных анимаций не сбрасываются и вернутся, когда выключите."),
             TXT("анимация движение эффекты плавность быстрее") + QLatin1Char(' ') + TXT("отключить выключить убрать анимацию")},
            {QStringLiteral("motion.tileZoom"), TXT("Увеличивать значок под курсором"),
             TXT("Наведите мышь на плитку — её значок плавно подрастёт, а когда курсор уйдёт, вернётся к своему размеру. Сама плитка и соседи не двигаются."),
             TXT("анимация увеличение значки иконка ярлык плитка наведение курсор")},
            {QStringLiteral("motion.tileZoomSize"), TXT("Насколько увеличивать"),
             TXT("Прибавка к размеру значка. У мелких значков внутри папок — не больше 8%."),
             TXT("размер увеличение значки масштаб сильнее слабее наведение")},
            {QStringLiteral("motion.tileZoomMs"), TXT("Скорость увеличения"),
             TXT("За сколько значок вырастает. Меньше — резче, больше — плавнее."),
             TXT("скорость длительность увеличение значки быстрее медленнее миллисекунды")},
            {QStringLiteral("motion.filmMenu"), TXT("Живые значки в меню"),
             TXT("Гифка вместо значка: правый щелчок по плитке → «Сменить значок…». Здесь — когда ей двигаться."),
             TXT("гифка gif живые значки анимация иконка крутится")},
            {QStringLiteral("motion.filmPanel"), TXT("Живые значки на панели"),
             TXT("Когда двигаться гифкам на панели задач. Во время игры на весь экран они стоят, без зарядки — оживают под курсором."),
             TXT("гифка gif живые значки анимация иконка крутится") + QLatin1Char(' ') + TXT("батарея зарядка")},
            {QStringLiteral("window.animation"), TXT("Как появляется меню"),
             TXT("Без анимации, плавное появление или выезд снизу."), TXT("анимация открытие fade slide") + QLatin1Char(' ') + TXT("выключить убрать анимацию")},
            {QStringLiteral("window.animationMs"), TXT("Скорость появления"), TXT("Сколько длится анимация открытия."),
             TXT("длительность анимация время миллисекунды")},
            {QStringLiteral("appearance.themeFade"), TXT("Плавная смена темы"),
             TXT("Если время сменить тему наступило при открытом меню, цвета переходят плавно, а не скачком."),
             TXT("анимация переход расписание")},
            {QStringLiteral("taskbar.hoverFx"), TXT("Эффект кнопок программ"),
             TXT("Как реагируют значки в доке на курсор: только подсветка, плавное увеличение у курсора, как в macOS, или упругий прыжок."),
             TXT("эффект анимация увеличение macos прыжок док значки наведение")},
        };
    }

    QString allStill(const Settings& s) { return s.noMotion ? TXT("Сейчас включено «Без анимации».") : QString(); }

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title());

        ctx.bindToggle(page->addGroup()->addRow(idx["appearance.noMotion"]), &Settings::noMotion);

        // ---- Меню ----
        SettingGroup* menu = page->addGroup(TXT("Меню"));
        SettingRow* zoom = menu->addRow(idx["motion.tileZoom"]);
        ctx.bindToggle(zoom, &Settings::tileHoverZoom);
        ctx.blockWhen(zoom, allStill);

        SettingRow* size = menu->addRow(idx["motion.tileZoomSize"]);
        ctx.bindSlider(size, &Settings::tileZoomSize, 5, 30, QStringLiteral("%"));
        SettingRow* speed = menu->addRow(idx["motion.tileZoomMs"]);
        ctx.bindSlider(speed, &Settings::tileZoomMs, 50, 500, TXT(" мс"))->setStep(10);
        for (SettingRow* r : {size, speed})
            ctx.showWhen(r, [](const Settings& s) { return s.tileHoverZoom && !s.noMotion; });

        const QStringList when{TXT("Всегда"), TXT("Под курсором"), TXT("Никогда")};
        SettingRow* filmMenu = menu->addRow(idx["motion.filmMenu"]);
        ctx.bindCombo(filmMenu, &Settings::iconFilmMenu, when);
        ctx.blockWhen(filmMenu, allStill);

        SettingRow* open = menu->addRow(idx["window.animation"]);
        ctx.blockWhen(open, allStill);
        ctx.describeNow(open, [](const Settings& s) {
            return s.animation == Settings::Animation::None ? TXT("Сейчас появляется сразу.") : s.animation == Settings::Animation::Fade ? TXT("Сейчас плавно проявляется.")
                                                                                              : TXT("Сейчас выезжает снизу.");
        });
        ctx.bindCards(open, &Settings::animation,
                      {{TXT("Без анимации"), new AnimationPreview(0)},
                       {TXT("Плавное появление"), new AnimationPreview(1)},
                       {TXT("Выезд снизу"), new AnimationPreview(2)}});
        SettingRow* ms = menu->addRow(idx["window.animationMs"]);
        ctx.bindSlider(ms, &Settings::animationMs, 0, 600, TXT(" мс"))->setStep(10);
        ctx.blockWhen(ms, [](const Settings& s) {
            return s.noMotion ? allStill(s) : s.animation != Settings::Animation::None ? QString() : TXT("Анимация появления выключена.");
        });

        SettingRow* fade = menu->addRow(idx["appearance.themeFade"]);
        ctx.bindToggle(fade, &Settings::themeFade);
        ctx.blockWhen(fade, allStill);
        ctx.showWhen(fade, [](const Settings& s) { return s.theme == 3 && s.skin != 4; }); // только при теме «По расписанию»

        // ---- Панель ----
        SettingGroup* bar = page->addGroup(TXT("Панель задач"));
        SettingRow* filmPanel = bar->addRow(idx["motion.filmPanel"]);
        ctx.bindCombo(filmPanel, &Settings::iconFilmPanel, when);
        ctx.blockWhen(filmPanel, allStill);
        ctx.enableWhen(filmPanel, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* fx = bar->addRow(idx["taskbar.hoverFx"]);
        ctx.bindCombo(fx, &Settings::taskbarHoverFx, {TXT("Только подсветка"), TXT("Увеличение, как в macOS"), TXT("Прыжок")});
        ctx.blockWhen(fx, [](const Settings& s) {
            return s.panelTop() ? TXT("Панель сверху — значкам расти некуда.") : s.panelSide() ? TXT("Панель сбоку — значкам расти некуда.")
                 : s.taskbarEnabled ? allStill(s) : QString();
        });
        ctx.enableWhen(fx, [](const Settings& s) { return s.taskbarEnabled; });
        return page;
    }

    void reset(Settings& s, const Settings& d)
    {
        s.noMotion = d.noMotion;
        s.tileHoverZoom = d.tileHoverZoom;
        s.tileZoomSize = d.tileZoomSize;
        s.tileZoomMs = d.tileZoomMs;
        s.iconFilmMenu = d.iconFilmMenu;
        s.iconFilmPanel = d.iconFilmPanel;
        s.animation = d.animation;
        s.animationMs = d.animationMs;
        s.themeFade = d.themeFade;
        s.taskbarHoverFx = d.taskbarHoverFx;
    }
}

SectionDef motionSection()
{
    return {QStringLiteral("motion"), title(), SectionIcon::Motion, &index, &create, &reset};
}
