// Вкладка «Плитки» раздела «Вид»: размер, подписи, заливка плиток и подложки групп.
#include "Sections.h"
#include "Previews.h"
#include "../Config.h"
#include "../Lang.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// Размер ячейки, который сейчас подобрало меню; 0 — меню ещё не открывали
int fittedCell()
    {
        int cell = 0;
        EnumWindows([](HWND h, LPARAM out) -> BOOL {
            const auto v = static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(h, L"StartMenu.Cell")));
            if (v > 0)
                *reinterpret_cast<int*>(out) = v;
            return v <= 0;
        }, reinterpret_cast<LPARAM>(&cell));
        return cell;
    }

namespace
{
    SectionIndex index()
    {
        return {
            {QStringLiteral("tiles.adaptive"), TXT("Подстраивать под размер окна"),
             TXT("Плитки и группы сами меняют размер и число колонок, когда вы тянете окно меню."),
             TXT("адаптивная раскладка колонки окно авто")},
            {QStringLiteral("tiles.cell"), TXT("Размер плиток"),
             TXT("Базовый размер одной ячейки сетки; средняя плитка равна двум ячейкам. Работает, только если выключена подстройка под окно.") + QLatin1Char(' ')
                 + TXT("У самых мелких (меньше 38) названия не помещаются и скрыты."),
             TXT("ячейка размер плитка крупные мелкие") + QLatin1Char(' ') + TXT("большие маленькие значки иконки увеличить") + QLatin1Char(' ') + TXT("крупнее мельче размер значков")},
            {QStringLiteral("tiles.showLabels"), TXT("Подписи на плитках"),
             TXT("Название программы под значком. Выбор действует на все плитки, и на те, где подписи настроены отдельно."),
             TXT("названия текст подписи") + QLatin1Char(' ') + TXT("убрать без подписей")},
            {QStringLiteral("tiles.fontPx"), TXT("Размер шрифта подписей"),
             TXT("Высота букв под значками плиток."), TXT("шрифт текст размер подписи")},
            {QStringLiteral("tiles.folderView"), TXT("Вид папок"),
             TXT("«Строкой» — маленький значок и название рядом. «Плиткой» в группе-списке действует, только если все элементы группы показываются плиткой."),
             TXT("папка строка плитка список значок название")},
            {QStringLiteral("tiles.linkView"), TXT("Вид ссылок"),
             TXT("Как показывать ссылки на сайты: как решает группа, строкой или плиткой."),
             TXT("ссылка сайт строка плитка список значок название")},
            {QStringLiteral("tiles.scenes"), TXT("Сцены: несколько программ одним нажатием"),
             TXT("Правый клик по пустому месту меню → «Добавить» → «Сцену». Состав меняется правым кликом по плитке сцены."),
             TXT("сцена набор запуск вместе окна раскладка")},
            {QStringLiteral("tiles.tileFill"), TXT("Заливка плиток"),
             TXT("Фон плитки в цвет значка: однотонный или мягким размытым пятном самого значка."),
             TXT("цвет иконки фон размытие")},
            {QStringLiteral("tiles.tileFillOpacity"), TXT("Яркость заливки"),
             TXT("Насколько насыщенно заливка видна."), TXT("непрозрачность заливка яркость")},
            {QStringLiteral("tiles.groupColor"), TXT("Цвет подложки групп и плиток"),
             TXT("Цвет полупрозрачной подложки под группами и плитками. Прозрачность задаётся ниже."),
             TXT("цвет фон группа подложка")},
            {QStringLiteral("tiles.groupOpacity"), TXT("Фон групп"),
             TXT("Насколько заметна подложка у групп с общим фоном."), TXT("прозрачность подложка группа")},
            {QStringLiteral("tiles.tileOpacity"), TXT("Фон плиток"),
             TXT("Насколько заметна подложка у плиток в группах без общего фона."), TXT("прозрачность подложка плитка")},
        };
    }

    // Свежий items.json: поправить и сообщить открытому меню
    void editItems(const std::function<void(Config&)>& fn)
    {
        Config& cfg = Config::instance();
        {
            const FileLock lock;
            cfg.load();
            fn(cfg);
            cfg.save();
        }
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.Items"))
        {
            SetEvent(ev); // открытое меню перечитает плитки, а не затрёт сброс своей копией
            CloseHandle(ev);
        }
    }

    // Общий выбор подписей заменяет свои у групп и плиток (иначе переключатель выглядел бы сломанным),
    // но не молча: под строкой сказано, сколько заменено, и кнопка вернуть их
    class OwnLabelsBack : public QWidget
    {
    public:
        OwnLabelsBack()
        {
            auto* h = new QHBoxLayout(this);
            h->setContentsMargins(0, SetUi::S8, 0, 0);
            h->setSpacing(SetUi::S12);
            m_text = new QLabel;
            m_text->setObjectName(QStringLiteral("sub"));
            m_text->setFont(SetUi::font(SetUi::Font::RowDesc));
            m_text->setWordWrap(true);
            h->addWidget(m_text, 1);
            auto* back = actionButton(TXT("Вернуть свои подписи"));
            back->setObjectName(QStringLiteral("labelsBack"));
            h->addWidget(back, 0, Qt::AlignTop);
            QObject::connect(back, &QPushButton::clicked, this, [this] {
                editItems([this](Config& cfg) { cfg.restoreLabelOverrides(m_was); });
                m_was.clear();
                show(false);
            });
        }

        // Общий выбор: убрать свои настройки и запомнить их. Считаются все, даже совпавшие с общим:
        // при следующем переключении они бы уже отличались
        void replace()
        {
            QList<LabelOverride> was;
            editItems([&was](Config& cfg) { was = cfg.resetLabelOverrides(); });
            int groups = 0, tiles = 0;
            for (const LabelOverride& o : std::as_const(was))
                ++(o.tile < 0 ? groups : tiles);
            if (was.isEmpty())
                return; // убирать нечего: прежний запас (если есть) не затираем
            m_was = was;
            m_text->setText(TXT("Заменены свои подписи — групп: %1, плиток: %2. Вернуть можно, пока открыто это окно.").arg(groups).arg(tiles));
            show(true);
        }

    private:
        void show(bool on)
        {
            setVisible(on);
            for (QWidget* w = parentWidget(); w; w = w->parentWidget())
                if (auto* page = qobject_cast<SettingsPage*>(w))
                    return page->refit();
        }

        QLabel* m_text = nullptr;
        QList<LabelOverride> m_was;
    };

}

SectionIndex tilesIndex() { return index(); }

void addTilesRows(SettingsContext& ctx, SettingsPage& target)
{
        const SectionIndex idx = index();
        SettingsPage* page = &target;
        SettingsContext* c = &ctx;

        // ---- Плитки ----
        SettingGroup* tiles = page->addGroup(TXT("Размер и подписи"));

        SettingRow* adaptive = tiles->addRow(idx["tiles.adaptive"]);
        // Выключили подгонку — размер остаётся тем, что сейчас в меню, а не прыгает к давно сохранённому
        QObject::connect(ctx.bindToggle(adaptive, &Settings::adaptive), &QAbstractButton::toggled, adaptive, [c](bool on) {
            if (c->loading() || on)
                return;
            if (const int now = fittedCell(); now > 0 && now != Settings::get().cell)
            {
                Settings::get().cell = std::clamp(now, 32, 80);
                c->changed();
                c->refreshAll();
            }
        });

        SettingRow* cell = tiles->addRow(idx["tiles.cell"]);
        ctx.bindSlider(cell, &Settings::cell, 32, 80, QStringLiteral(" px"));
        cell->addBelow(new TileSizePreview(-1));
        ctx.blockWhen(cell, [](const Settings& s) {
            return s.adaptive ? TXT("Сейчас размер подбирается автоматически. Выключите «Подстраивать под размер окна» выше — и задайте размер сами.")
                              : QString();
        });

        // Подписи: общий переключатель главнее частных, поэтому при правке заменяем частные у плиток (с возвратом)
        SettingRow* labels = tiles->addRow(idx["tiles.showLabels"]);
        auto* ownBack = new OwnLabelsBack;
        IntField labelsField{
            [](const Settings& s) { return s.showLabels ? 0 : 1; }, // карточка 0 = «С подписями»
            [c, ownBack](Settings& s, int v) {
                const bool on = v == 0;
                if (!c->loading() && on != s.showLabels)
                    ownBack->replace();
                s.showLabels = on;
            },
            IntField::memberAddress(&Settings::showLabels)};
        ctx.describeNow(labels, [](const Settings& s) { return s.showLabels ? TXT("Сейчас названия видны.") : TXT("Сейчас видны только значки."); });
        ctx.bindCards(labels, labelsField,
                      {{TXT("С подписями"), new LabelsPreview(1)}, {TXT("Без подписей"), new LabelsPreview(0)}});
        labels->addBelow(ownBack);
        ownBack->setVisible(false); // только после addBelow: без родителя это было бы окно
        // Точка «изменено» — это сброс, как пресет и «Сбросить всё»: подписи отдельных плиток не трогаем
        labels->setResetHandler([c] {
            Settings::get().showLabels = c->defaults().showLabels;
            c->changed();
            c->refreshAll();
        });

        SettingRow* font = tiles->addRow(idx["tiles.fontPx"]);
        ctx.bindSlider(font, &Settings::fontPx, 9, 20, QStringLiteral(" px"));
        ctx.blockWhen(font, [](const Settings& s) { return s.showLabels ? QString() : TXT("Подписи на плитках выключены."); });

        // ---- Папки и ссылки ----
        SettingGroup* views = page->addGroup(TXT("Папки и ссылки"));
        auto viewCards = [](bool link) {
            return QList<CardSpec>{{TXT("Как у группы"), new ViewModePreview(link ? 3 : 0)},
                                   {TXT("Строкой"), new ViewModePreview(link ? 4 : 1)},
                                   {TXT("Плиткой"), new ViewModePreview(link ? 5 : 2)}};
        };
        ctx.bindCards(views->addRow(idx["tiles.folderView"]), &Settings::folderView, viewCards(false));
        ctx.bindCards(views->addRow(idx["tiles.linkView"]), &Settings::linkView, viewCards(true));

        page->addGroup()->addRow(idx["tiles.scenes"]);   // только подсказка: где это делается

        // ---- Заливка ----
        SettingGroup* fill = page->addGroup();
        SettingRow* fillRow = fill->addRow(idx["tiles.tileFill"]);
        ctx.bindCards(fillRow, &Settings::tileFill,
                      {{TXT("Нет"), new TileFillPreview(0)},
                       {TXT("Цвет значка"), new TileFillPreview(1), {}, TXT("Однотонная заливка, цвет берётся из значка")},
                       {TXT("Размытый значок"), new TileFillPreview(2), {}, TXT("Мягкое пятно из цветов значка")}});
        SettingRow* fillOp = fill->addRow(idx["tiles.tileFillOpacity"]);
        ctx.bindSlider(fillOp, &Settings::tileFillOpacity, 10, 100, QStringLiteral("%"));
        ctx.enableWhen(fillOp, [](const Settings& s) { return s.tileFill > 0; });

        // ---- Подложки ----
        SettingGroup* bg = page->addAdvanced()->group();
        ctx.bindColor(bg->addRow(idx["tiles.groupColor"]), &Settings::groupColor);
        SettingRow* groupBack = bg->addRow(idx["tiles.groupOpacity"]);
        ctx.bindSlider(groupBack, &Settings::groupOpacity, 0, 60, QStringLiteral("%"));
        ctx.showWhen(groupBack, [](const Settings& s) { return s.skin != 3 && s.skin != 4; });   // у Fluent и «Стекла» подложек у групп нет
        ctx.bindSlider(bg->addRow(idx["tiles.tileOpacity"]), &Settings::tileOpacity, 0, 60, QStringLiteral("%"));
}

void resetTiles(Settings& s, const Settings& d)
{
        s.adaptive = d.adaptive;
        s.cell = d.cell;
        s.showLabels = d.showLabels;
        s.fontPx = d.fontPx;
        s.folderView = d.folderView;
        s.linkView = d.linkView;
        s.tileFill = d.tileFill;
        s.tileFillOpacity = d.tileFillOpacity;
        s.groupColor = d.groupColor;
        s.groupOpacity = d.groupOpacity;
        s.tileOpacity = d.tileOpacity;
}
