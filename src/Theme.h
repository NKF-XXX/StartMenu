#pragma once
#include <QColor>
#include <QString>
#include <cmath>

// Размеры и цвета меню. Значения с пометкой «настройка» перезаписываются из settings.json
// (Settings::apply), остальные — просто правь здесь и пересобирай.
namespace Theme
{
    struct Rgba
    {
        int r, g, b, a = 255;
        QColor color() const { return QColor(r, g, b, a); }
        QString css() const { return QStringLiteral("rgba(%1,%2,%3,%4)").arg(r).arg(g).arg(b).arg(a); }
        static Rgba from(const QColor& c, int alpha) { return {c.red(), c.green(), c.blue(), alpha}; }
    };

    // Окно
    inline int WindowWidth   = 1400;  // настройка; если экран уже — окно сузится
    inline int WindowHeight  = 520;   // настройка
    inline int Radius        = 12;    // настройка
    inline int BottomGap     = 12;    // настройка: отступ от панели задач
    inline int ContentMargin    = 16;
    inline int ContentInsetX    = 0;     // отступ рабочей области слева (у стиля Studio — свой)
    inline int GroupBleed       = 0;     // на сколько фон группы выступает за её сетку (Studio)

    // Боковая панель
    constexpr int SidebarWidth  = 56;
    constexpr int SidebarButton = 44;
    constexpr int AvatarSize    = 28;

    // Сетка плиток: всё меряется в ячейках. Маленькая = 1×1, средняя = 2×2, широкая = 4×2, большая = 4×4.
    inline int Cell             = 46;    // настройка
    inline bool CellFitted      = false; // меню подогнало ячейку под окно: Settings::apply её не трогает
    inline int CellGap          = 4;
    inline int TileRadius       = 4;
    inline int IconSmall        = 28;    // считаются от Cell
    inline int IconMedium       = 48;
    inline int IconLarge        = 80;
    inline bool ShowLabels      = true;  // настройка
    inline int TileFill         = 0;     // настройка: 0 — нет, 1 — цвет иконки, 2 — размытая иконка
    inline int TileFillOpacity  = 85;    // настройка, %
    inline bool Adaptive        = true;  // настройка: плитки подстраиваются под размер окна
    constexpr int MinCell       = 32;    // пределы адаптивной ячейки
    constexpr int MaxCell       = 96;
    constexpr int ReflowCell    = 40;    // меньше — перестраиваем колонки, а не мельчим плитки
    constexpr int LabelMinCell  = 38;    // меньше — подписи на средних плитках скрываются

    // Группы
    inline int GroupPad             = 10;
    inline int GroupHeader          = 32;
    inline int GroupRadius          = 8;
    inline int GroupGapX            = 16;
    inline int GroupGapY            = 14;
    constexpr int GroupMinCells     = 2;
    constexpr int GroupMaxCells     = 16;
    constexpr int GroupDefaultCells = 8;

    // Список «Все приложения» / поиск
    inline int ListTitle          = 36;
    inline int ListRow            = 36;
    inline int ListHeader         = 30;
    inline int ListIcon           = 24;
    inline int ListColumnWidth    = 270;

    // Шрифты (px)
    inline int TitleFontPx    = 13;
    inline int TileFontPx     = 12;   // настройка
    inline int TileFontScaled = 12;   // с учётом адаптивной ячейки (считает Workspace)
    inline int ListFontPx     = 13;

    inline Rgba PanelBg      {20, 20, 22, 245};   // настройка: цвет + непрозрачность
    inline Rgba PanelBorder  {255, 255, 255, 22};
    inline bool Light        = false;             // светлая тема: фон светлый, подложки и линии — тёмные
    constexpr double BarToneDark = 0.55, BarToneLight = 0.965; // фон панели темнее фона меню
    inline Rgba GroupBg      {255, 255, 255, 14}; // настройка
    inline Rgba TileBg       {255, 255, 255, 16}; // настройка
    inline Rgba TileHover    {255, 255, 255, 30};
    inline Rgba TilePressed  {255, 255, 255, 48};
    inline Rgba ChipBg       {255, 255, 255, 40};
    inline Rgba TextColor    {237, 239, 244};     // настройка
    inline Rgba SubText      {154, 160, 174};
    inline Rgba Accent       {76, 141, 255};      // настройка
    constexpr Rgba SignalDark  {0xFF, 0x5A, 0x1F};
    constexpr Rgba SignalLight {0xC2, 0x41, 0x0C};   // темнее: на светлом острове контраст 4,5:1
    inline Rgba Signal       = SignalDark;        // цвет сигналов (микрофон выключен, звук на нуле, нагрузка ≥ 80 %, ошибка): от акцента и стиля не зависит; считает Settings::apply
    constexpr int SignalPct    = 80;                 // нагрузка и лимиты: с этого процента — сигнал
    inline bool PanelColor   = false;             // настройка panelAccent: false — монохром, true — активные элементы цветом акцента
    inline bool MotionOn     = true;              // анимации разрешены (настройка + системное «Анимация элементов»); считает Settings::apply
    inline Rgba ScrollHandle {255, 255, 255, 50};
    inline Rgba MenuBg       {32, 35, 43};
    inline Rgba Overlay      {0, 0, 0, 130};
    inline Rgba FolderBg     {38, 40, 46, 252};

    // Шкала (сетка 4): кегли px, вложенные радиусы 12 → 8 → 6 → 4, отступы. Новые элементы берут значения отсюда
    namespace Scale
    {
        constexpr int FontCaption = 11, FontSmall = 12, FontBody = 13, FontTitle = 15;
        constexpr int RadiusTile = 8, RadiusRow = 6, RadiusChip = 4;
        constexpr int Space1 = 4, Space2 = 8, Space3 = 12, Space4 = 16, Space5 = 24;
        constexpr qreal FocusRing = 2.0;   // кольцо фокуса с клавиатуры, px
        constexpr int HitMin = 28;         // наименьшая высота/ширина интерактивной цели, px (проверяет selftest-menu)
        // Всплывающие окна панели (флайауты, меню, превью): одно время для всех видов, кривая OutCubic.
        // Появление — снизу вверх на PopInShift px, исчезновение — вниз на PopOutShift px
        constexpr int PopInMs = 150, PopOutMs = 100;
        constexpr int PopInShift = 6, PopOutShift = 3;
    }

    // Читаемый цвет текста/значка поверх заливки: белый или тёмный — тот, у кого контраст (WCAG) выше
    inline double relLuminance(const QColor& c)
    {
        auto lin = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
    }
    // Цвет обложки для кнопки и полосы плеера: сочнее и не темнее, чем нужно на тёмном (чистый синий сам по себе почти не виден)
    inline QColor coverColor(const QColor& c)
    {
        float h, s, l;
        c.getHslF(&h, &s, &l);
        h = h < 0 ? 0 : h;
        s = qMin(1.0f, s * 1.4f + 0.15f);
        l = qBound(0.45f, l * 1.2f, 0.68f);
        QColor out = QColor::fromHslF(h, s, l);
        while (relLuminance(out) < 0.17 && l < 0.76f)
            out = QColor::fromHslF(h, s, l += 0.02f);
        return out;
    }
    inline QColor onFill(const QColor& fill)
    {
        const double l = relLuminance(fill);
        const double cw = 1.05 / (l + 0.05);           // контраст с белым
        const double cd = (l + 0.05) / (0.007 + 0.05); // контраст с тёмным (20,20,24)
        return cw >= cd ? QColor(255, 255, 255) : QColor(20, 20, 24);
    }

    // Текст на плотной плашке (подсказки): «Цвет текста», а если он с ней сливается — белый или тёмный
    inline QColor textOn(const QColor& fill)
    {
        const double a = relLuminance(TextColor.color()), b = relLuminance(fill);
        return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05) >= 3.0 ? TextColor.color() : onFill(fill);
    }

    // Светлая тема: цвет затемняется (тон сохраняется), пока контраст с фоном не станет ratio (не меньше 3:1);
    // на пёстром или тёмном фоне не выходит — цвет текста темы
    inline QColor readableOn(const QColor& c, double bgLum, double ratio = 3.1)
    {
        const double maxLum = (bgLum + 0.05) / ratio - 0.05;
        if (relLuminance(c) <= maxLum)
            return c;
        float h, s, l;
        c.getHslF(&h, &s, &l);
        for (float v = l - 0.02f; v >= 0.12f; v -= 0.02f)
        {
            const QColor d = QColor::fromHslF(h < 0 ? 0.0f : h, s, v);
            if (relLuminance(d) <= maxLum)
                return d;
        }
        return TextColor.color();
    }

    // Мелкий второстепенный текст (номера групп, счётчики, подсказки клавиш, версия, строка монитора):
    // не ниже 4,5:1 к окну меню — тёмная #8E919B (5,4:1), светлая #5E626D (5,3:1)
    inline bool OnColor = false;   // стиль Bento: под текстом цветная карточка — мелкие подписи тоже от «Цвета текста»
    inline bool OnGlass = false;   // стиль «Стекло»: под текстом живой фон, мелкие подписи — от «Цвета текста»
    inline bool OnVeil = false;    // рисуется окошко с прозрачным фоном меню: мелкий текст ярче (ставит Flyout::event)
    inline bool OnAcrylic = false; // стиль Fluent: фон полупрозрачный, мелкий текст плотнее
    inline double Lift = 0;        // 0…1: фон прозрачный, а обои светлые — мелкий текст ближе к белому (считает Settings::apply)
    inline bool PaleInk = false;   // тема светлая, но фон прозрачный, а под меню темно: весь текст и линии белые (Light при этом false)
    inline bool DeepInk = false;   // наоборот: тема тёмная, фон прозрачный, а под меню светло — текст тёмный (Light при этом true)
    inline bool lightTheme() { return (Light || PaleInk) && !DeepInk; } // какую тему выбрал человек
    inline double Sink = 0;        // то же для светлой темы: фон прозрачный — мелкий текст темнее, почти как основной
    inline QColor sunk(const QColor& c, const QColor& to, double k)
    {
        const auto go = [k](int a, int b) { return int(a + (b - a) * k + 0.5); };
        return QColor(go(c.red(), to.red()), go(c.green(), to.green()), go(c.blue(), to.blue()), c.alpha());
    }
    inline QColor lifted(const QColor& c, double k)
    {
        const auto up = [k](int v) { return int(v + (255 - v) * k + 0.5); };
        return QColor(up(c.red()), up(c.green()), up(c.blue()), c.alpha());
    }
    inline bool DarkInk = false;   // рисуется островок прямо на светлых обоях: весь текст тёмный, мелкий — на ступень серее
    inline QColor plainMeta() { if (DarkInk) return QColor(58, 61, 69); if (OnAcrylic) return Light ? QColor(0x3E, 0x42, 0x4D) : TextColor.color().darker(112); return Light ? QColor(0x5E, 0x62, 0x6D) : OnGlass || OnColor || OnVeil ? TextColor.color().darker(125) : QColor(0x8E, 0x91, 0x9B); }
    inline QColor metaText() { if (Light && Sink > 0 && !DarkInk) return sunk(plainMeta(), TextColor.color(), 0.75 * Sink); return Light || Lift <= 0 ? plainMeta() : lifted(plainMeta(), 0.55 * Lift); }

    // Все краски разом: чтобы на миг вернуть прежние и снять кадр «до» для плавной смены
    struct Inks
    {
        bool light = Light, pale = PaleInk, deep = DeepInk;
        double lift = Lift, sink = Sink;
        Rgba c[13] = {TextColor, SubText, GroupBg, TileBg, PanelBg, MenuBg, Accent, Signal, TileHover, TilePressed, ChipBg, ScrollHandle, PanelBorder};
        void put() const
        {
            Light = light;
            PaleInk = pale;
            DeepInk = deep;
            Lift = lift;
            Sink = sink;
            Rgba* const to[13] = {&TextColor, &SubText, &GroupBg, &TileBg, &PanelBg, &MenuBg, &Accent, &Signal, &TileHover, &TilePressed, &ChipBg, &ScrollHandle, &PanelBorder};
            for (int i = 0; i < 13; ++i)
                *to[i] = c[i];
        }
    };

    // Белые заливки светлой темы (плитки, поле поиска) тают вместе с фоном меню: на прозрачном сплошные белые квадраты режут глаз
    inline double lightPlate() { return 0.3 + 0.7 * std::clamp(PanelBg.a / 255.0 / 0.7, 0.0, 1.0); }

    // Цвет обложки на прозрачном фоне: светлеет, пока не отделится от того, что под ним (красная полоса на красных обоях)
    inline QColor apartFrom(const QColor& c, const QColor& back, double ratio = 1.7)
    {
        const double b = relLuminance(back);
        QColor out = c;
        for (double k = 0; k <= 1.0; k += 0.05)
        {
            out = lifted(c, k);
            const double l = relLuminance(out);
            if ((std::max(l, b) + 0.05) / (std::min(l, b) + 0.05) >= ratio)
                break;
        }
        return out;
    }

    // Ролевые поверхности (одна температура серого: B−R = +4). Окна берут цвет только отсюда.
    namespace Surface
    {
        inline QColor window()  { return Light ? QColor(238, 239, 242) : QColor(26, 27, 31); }
        inline QColor rail()    { return Light ? QColor(232, 233, 236) : QColor(18, 19, 22); }
        inline QColor flyout()  { return Light ? QColor(238, 239, 242) : QColor(22, 23, 27); }
        inline QColor island()  { return Light ? QColor(244, 245, 248) : QColor(34, 35, 39); }
        inline QColor tile()    { return Light ? QColor(228, 229, 232) : QColor(32, 33, 37); }
    }

    // Выключенное, но читаемое (вкладка поиска без результатов): бледнее обычного мелкого текста, контраст с окном не ниже 3:1
    inline QColor dimText()
    {
        const QColor bg = Surface::window(), fg = metaText();
        const double back = relLuminance(bg);
        QColor c = fg;
        for (int step = 10; step <= 20; ++step) // от половины пути к тексту
        {
            const double k = step / 20.0;
            c = QColor::fromRgbF(float(bg.redF() + (fg.redF() - bg.redF()) * k), float(bg.greenF() + (fg.greenF() - bg.greenF()) * k),
                                 float(bg.blueF() + (fg.blueF() - bg.blueF()) * k));
            const double l = relLuminance(c);
            if ((std::max(l, back) + 0.05) / (std::min(l, back) + 0.05) >= 3.2)
                break;
        }
        return c;
    }

    // Анимации разрешены: в настройках не «Нет» и не 0 мс, в Windows включены «Эффекты анимации»
    inline bool motion() { return MotionOn; }
    // Активная заливка элемента: монохром — цвет текста темы (белый в тёмной, почти чёрный в светлой), цвет — акцент
    inline QColor controlFill()
    {
        if (PanelColor)
            return Accent.color();
        QColor c = TextColor.color();
        c.setAlphaF(0.92f);
        return c;
    }
    // Плеер без цветов обложки (настройка выключена или обложки нет): нейтральный, акцент сюда не попадает
    inline QColor playerNeutral()
    {
        QColor c = TextColor.color();
        c.setAlpha(255);
        return c;
    }
    // Текст и значок поверх controlFill()
    inline QColor onControl() { return onFill(controlFill()); }
    // «Выбрано» (вкладка, переключатель, чип): серая, на ступень заметнее обычной кнопки, текст обычный; белой остаётся только главное действие.
    // lift — добавка под курсором; onChip — рисуется поверх подложки ChipBg: доля меньше, итог тот же
    inline QColor selectedFill(double lift = 0, bool onChip = false)
    {
        const double a = 0.32 + lift, under = onChip ? ChipBg.a / 255.0 : 0.0;
        QColor c = TextColor.color();
        c.setAlphaF(static_cast<float>(1 - (1 - a) / (1 - under)));
        return c;
    }
    // Цвет отметок и выбранного (замена акцентного текста): монохром — цвет текста, цвет — акцент (на светлом темнее)
    inline QColor controlText()
    {
        if (!PanelColor)
            return TextColor.color();
        const QColor a = Accent.color();
        if (!Light)
            return a;
        return QColor(qRound(a.red() * 0.68), qRound(a.green() * 0.68), qRound(a.blue() * 0.68));
    }
}
