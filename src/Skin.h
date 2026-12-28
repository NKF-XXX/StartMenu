#pragma once
#include <array>
#include <QBrush>
#include <QColor>
#include <QFont>
#include <QImage>
#include <QRect>
#include <QString>
#include <QStringList>
#include <functional>

#include "Config.h"
#include "Theme.h"
#include <QFontMetrics>
#include <QPainter>

class QPainter;
struct Settings;

// Стиль оформления («скин»). Логика меню (группы, перетаскивание, поиск, адаптивность) общая,
// а всё, чем стили отличаются, — размеры, шрифты и рисование отдельных элементов — здесь.
// Базовый класс = «Классический» стиль; Studio, Bento и Fluent переопределяют нужное (SkinStyles.cpp).

using IconPainter = std::function<void(QPainter&, const Item&, const QRect&)>;

struct TilePaint
{
    const Tile* tile = nullptr;
    QRect r;
    bool clean = false;        // группа без фона — у плитки своя подложка
    qreal hover = 0;           // 0…1, плавная подсветка
    bool pressed = false;
    bool focused = false;      // выбрана с клавиатуры
    bool showLabel = true;     // подпись видна (плитка → группа → общая настройка)
    QColor tint;               // основной цвет иконки (Bento красит им плитку)
    IconPainter icon;
};

struct GroupPaint
{
    const Group* group = nullptr;
    QRect frame, header, body;
    bool hover = false;
    int hoverTab = -1;
    std::function<qreal(int)> tabLit;   // плавная подсветка вкладки 0…1 (без неё — по hoverTab)
    qreal tabHover(int i) const { return tabLit ? tabLit(i) : hoverTab == i ? 1.0 : 0.0; }
    QColor auto1, auto2;       // цвета из иконок группы (Bento)
    int reserveRight = 0;      // место справа в заголовке под «+»: название туда не заезжает
    std::function<QRect(int)> tabRect;
    std::function<QString(int)> tabText;   // подпись вкладки, обрезанная, если вкладкам тесно
};

struct SidebarButtonPaint
{
    QRect r;
    qreal hover = 0;           // 0…1, плавная подсветка
    bool pressed = false, active = false;
    qreal scale = 1;           // нажатие: сжатие подложки
};

struct ListRowPaint
{
    QRect r;
    const Item* item = nullptr;
    QStringList highlight;     // что подсветить в названии (запрос и его транслит)
    qreal hover = 0;           // 0…1, плавная подсветка
    bool selected = false, pressed = false;
    IconPainter icon;
    bool large = false;        // «лучшее совпадение» в поиске: крупная строка с подписью (высота ≈ 56)
    QString sub;               // подпись под названием (у крупной строки)
};

// Мини-плеер справа от поиска (что играет в Windows: Spotify, браузер…).
struct MediaPaint
{
    QRect r;
    QString title, artist;
    QImage art;                // обложка; пустая — рисуем значок приложения-источника на размытом фоне из него же
    QImage appIcon;            // значок источника звука (Spotify, браузер…) или наш, если не нашли
    QImage appSoft;            // его размытый фон 32×32
    QColor appPlate;           // цвет подложки значка
    bool playing = false, canPrev = true, canNext = true;
    int hover = -1;            // Skin::MediaPart под курсором
    int pressed = -1;
    std::array<qreal, 11> lit{};   // по Skin::MediaPart: плавная подсветка 0…1
    std::array<qreal, 11> push{};  // и нажатие 0…1
    // Смена трека на большой панели: 0…1, пока меньше единицы — прошлый трек уходит, новый проявляется
    qreal trk = 1;
    QImage prevArt, prevArtBlur, prevAppIcon, prevAppSoft;
    QColor prevAppPlate;
    QString prevTitle, prevArtist;
    qreal prevTextAlpha = 1;
    // Большая панель над меню: ползунок времени, волна, обложка фоном.
    bool panel = false;
    qint64 positionMs = 0, durationMs = 0;
    bool canSeek = false;
    qreal seekFrac = -1;       // тянут ползунок: 0…1, иначе -1
    bool artBackground = false; // обложка на весь фон панели
    qreal artOpacity = 0.4;
    QImage artBlur;            // размытая обложка для фона
    qreal wavePhase = 0, waveAmp = 0; // волна на пройденной части ползунка (амплитуда 0…1)
    qreal glow = -1;           // подсветка снизу в ритм музыки: 0…1, меньше нуля — выключена
    QColor glowA, glowB;       // её цвета
    qreal glowK = 1;           // её сила: 0…1
    // Цвет плеера (полоса, кнопка «играть»): пусто — как задумано стилем, иначе — эти цвета (акцент или из обложки)
    QColor tintA, tintB;
    qreal panelRadius = 12;
    bool card = false;         // карточка в виджете «Плеер»: своя раскладка (mediaCardRect), обложка всегда отдельным квадратом
};

// Как выглядит мини-плеер в конкретном стиле. Рисует его общий код (Skin::paintMediaPlayer).
struct MediaStyle
{
    qreal radius = 6, artRadius = 4;
    bool roundButtons = true;  // круглые кнопки или скруглённые квадраты
    QColor bg, border, hoverBg;
    QBrush playBg;             // подложка кнопки «играть/пауза»
    QColor playGlyph, glyph;
    QFont title, sub;
    QBrush progress;           // заполненная часть ползунка времени
    QColor titleColor, subColor;
};

class Skin
{
public:
    enum Kind { Classic = 0, Studio = 1, Bento = 2, Fluent = 3, Glass = 4 };
    enum class Font { Tile, TileBig, GroupTitle, ListRow, ListSection, ListTitle, Search, Meta };

    virtual ~Skin() = default;
    static Skin& current();
    static void select(int kind);
    static QStringList names();

    virtual int kind() const { return Classic; }
    virtual void applyMetrics() const;            // размеры и отступы в Theme
    virtual void preset(Settings& s) const;       // цвета и фон по умолчанию для стиля
    virtual QFont font(Font role) const;
    virtual int searchFieldHeight() const { return 36; }
    virtual int titleCenterY(const QRect& header) const { return header.center().y(); } // середина строки названия группы

    virtual void paintPanel(QPainter& p, const QRect& r, const QImage& backdrop, int effect) const;
    // «Жидкое стекло»: плитка или группа как кусочек стекла — светлая кромка (ярче сверху) и блик по верху.
    // Ничего не рисует при других эффектах фона.
    // Край, блик и плёнка «Стекла» поверх готовой подложки (панель задач, её окна и меню); готовые картинки помним
    static void paintGlassCoat(QPainter& p, const QRectF& r, qreal radius, bool topOnly = false);
    static void paintGlassFace(QPainter& p, const QRectF& r, qreal radius);
    // Подложка виджета, прикреплённого внутрь меню (плитка-виджет): фон меню уже нарисован, поверх — карточка как у плиток
    // Цвет стиля поверх фона отдельного виджета (paintPanel уже нарисован); по умолчанию ничего
    virtual void paintWidgetCard(QPainter&, const QRect&, const QString& /*id*/, qreal /*radius*/) const {}
    virtual void paintWidgetTile(QPainter& p, const QRect& r) const;
    // Лист под содержимым меню (Fluent): боковая полоса и нижняя строка остаются на фоне окна. По умолчанию ничего
    virtual void paintSheet(QPainter&, const QRect& /*window*/, const QRect& /*content*/) const {}
    virtual void paintSidebarBack(QPainter& p, const QRect& r) const;
    virtual void paintSidebarButton(QPainter& p, const SidebarButtonPaint& b) const;
    // focused — по полю кликнули (курсор мигает и без текста).
    virtual void paintSearchField(QPainter& p, const QRect& r, const QString& text, bool caret, bool focused) const;
    // Ctrl+A в поиске: весь текст выделен (рисуется подложкой цвета текста; следующая буква заменит текст)
    inline static bool s_searchSelected = false;
    static void paintSearchSelection(QPainter& p, const QRect& textRect, const QFontMetrics& fm, const QString& text)
    {
        if (!s_searchSelected || text.isEmpty())
            return;
        const int w = qMin(fm.horizontalAdvance(text), textRect.width());
        QColor c = Theme::TextColor.color();
        c.setAlpha(56);
        p.fillRect(QRect(textRect.x() - 1, textRect.center().y() - fm.height() / 2, w + 2, fm.height()), c);
    }
    // Справа от поиска — служебная строка (Studio: «СЕТКА 46·4 | 07 ГРУПП | 15 ПЛИТОК»).
    virtual void paintToolbarInfo(QPainter& p, const QRect& r, const QStringList& parts) const;
    // Нижняя строка состояния: элемент под курсором и подсказки клавиш («клавиша|подпись»). 0 — строки нет.
    virtual int statusBarHeight() const { return 26; }
    // Сколько места справа в нижней строке занято часами и номером версии: подсказки клавиш и название плитки сюда не заходят.
    inline static int s_statusReserve = 0;
    // name — название, path — «ГРУППА / 01 · 2×2», location — где лежит файл (цель ярлыка).
    virtual void paintStatusBar(QPainter& p, const QRect& r, const QString& name, const QString& path,
                                const QString& location, const QStringList& hints) const;
    // Фон рабочей области под группами (Studio: крестики в узлах сетки).
    virtual void paintStats(QPainter& p, const QRect& r, const QString& line) const;   // монитор системы внизу слева
    virtual void paintCanvas(QPainter&, const QRect&, const QPoint&, int, const QList<QRect>&) const {}

    virtual void paintGroup(QPainter& p, const GroupPaint& g) const;
    // Где стиль рисует карточку группы и с каким скруглением (для стеклянной кромки поверх неё)
    virtual QRect groupCard(const GroupPaint& g) const { return g.frame; }
    virtual qreal groupCardRadius() const { return Theme::GroupRadius; }
    virtual void paintTile(QPainter& p, const TilePaint& t) const;
    virtual void paintFocus(QPainter& p, const QRect& r) const;
    virtual void paintInsert(QPainter& p, const QRect& r) const;
    virtual void paintFolderTarget(QPainter& p, const QRect& r) const;
    virtual void paintNewGroup(QPainter& p, const QRect& r) const;

    virtual void paintListTitle(QPainter& p, const QRect& r, const QString& title) const;
    virtual void paintListSection(QPainter& p, const QRect& r, const QString& title, bool letter) const;
    virtual void paintListRow(QPainter& p, const ListRowPaint& row) const;
    // Крупная строка «лучшего совпадения»: иконка 40, название 15/600, под ним подпись; plate — подложка выбранной/наведённой.
    void paintBestRow(QPainter& p, const ListRowPaint& row, const QColor& plate, qreal radius, const QColor& text,
                      const QColor& subText) const;

    // Мини-плеер: раскладка общая для рисования и кликов, вид — из mediaStyle() стиля.
    // Компактный — в строке поиска; панель — отдельным окном над меню (крупно, с перемоткой).
    enum MediaPart { MediaBody = 0, MediaPrev, MediaPlay, MediaNext, MediaClose, MediaArt, MediaText,
                     MediaSeek, MediaTimeLeft, MediaTimeRight, MediaCollapse };
    static QRect mediaPartRect(const QRect& r, int part);
    static QRect mediaPanelRect(const QRect& r, int part, bool artBackground);
    // Карточка в виджете «Плеер» (r — весь виджет, поля внутри): большая обложка сверху или миниатюра рядом с названием,
    // ✕ справа, ниже ползунок со временем и кнопки по центру. Меньше kCardMinH по высоте — вместо неё компактная строка.
    static constexpr int kCardMinH = 126;   // высота внутри полей, с которой карточка помещается
    static QRect mediaCardRect(const QRect& r, int part);
    virtual MediaStyle mediaStyle(const QRect& r) const;
    void paintMediaPlayer(QPainter& p, const MediaPaint& m) const;   // компактный
    void paintMediaPanel(QPainter& p, const MediaPaint& m) const;    // большая панель

    // Общие помощники для стилей
    static QFont makeFont(const QStringList& families, int px, int weight = QFont::Normal);
    static void drawLabel(QPainter& p, const QRect& r, const QString& text, const QFont& f, const QColor& c,
                          int maxLines, Qt::Alignment align);
    static void drawHighlighted(QPainter& p, const QRect& r, const QString& text, const QStringList& needles,
                                const QFont& f, const QColor& c);
    static QColor mix(const QColor& a, const QColor& b, qreal k);
    // Тот же цвет с прозрачностью × k — подложка, которая плавно загорается
    static QColor faded(QColor c, qreal k)
    {
        c.setAlphaF(static_cast<float>(c.alphaF() * qBound(0.0, k, 1.0)));
        return c;
    }
    // Насколько видна подложка строки списка: выбранная и нажатая — целиком
    static qreal rowPlate(const ListRowPaint& row) { return row.selected || row.pressed ? 1.0 : row.hover; }
    // Сжатие рисунка вокруг середины (нажатая кнопка); раскладка и область клика не меняются
    static void squeeze(QPainter& p, const QRectF& r, qreal scale)
    {
        if (scale == 1.0)
            return;
        p.translate(r.center());
        p.scale(scale, scale);
        p.translate(-r.center());
    }
    // При стекле Windows углы скругляет сама система, и бывает только 0 / 4 / 8 px.
    static int glassRadius() { return Theme::Radius == 0 ? 0 : Theme::Radius <= 6 ? 4 : 8; }
    // «05 ГРУПП» → «5 групп», «ESC» → «Esc»: для стилей с обычным регистром.
    static QString humanize(const QString& s);
    // Подсказки клавиш справа налево: keycap рисует клавишу в заданном прямоугольнике. Возвращает левый край.
    using KeycapPainter = std::function<void(QPainter&, const QRectF&, const QString&)>;
    static int paintHints(QPainter& p, const QRect& r, const QStringList& hints, const QFont& f, const QColor& label,
                          bool human, int keyH, const KeycapPainter& keycap);
    // Название и путь элемента под курсором — слева, не заходя на подсказки (до right).
    static void paintHoverName(QPainter& p, const QRect& r, int x, int right, const QString& name, const QString& path,
                               const QString& location, const QFont& nf, const QColor& nc, const QFont& pf, const QColor& pc, const QColor& placeColor = {});
    static void paintFolderIcons(QPainter& p, const Tile& tile, const QRect& area, int iconPx, const IconPainter& icon);
};
