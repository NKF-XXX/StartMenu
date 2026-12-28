#include "Welcome.h"
#include "PlayBox.h"
#include "CheckList.h"
#include "Demo.h"
#include "Glyphs.h"
#include "Lang.h"
#include "PinSync.h"
#include "Settings.h"
#include "Shell.h"
#include "Skin.h"
#include "TaskbarModel.h"
#include "Theme.h"
#include "Updater.h"
#include "settings/Previews.h"
#include "settings/Sections.h"
#include "settings/SettingsUi.h"

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QRegularExpression>
#include <QScreen>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <optional>

#include <windows.h>
#include <dwmapi.h>

using SetUi::pal;

namespace
{
    const char* kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";

    bool autostartOn() { return QSettings(kRunKey, QSettings::NativeFormat).contains("StartMenu"); }

    // ---------- плитки-заглушки для превью ----------
    struct Stub
    {
        const char* name;
        QColor color;
        const char* glyph;
    };

    const QList<Stub>& stubs()
    {
        static const QList<Stub> s{
            {"Браузер", QColor(0x3B, 0x82, 0xF6), "B"},  {"Почта", QColor(0x0E, 0xA5, 0xE9), "@"},
            {"Календарь", QColor(0xEF, 0x44, 0x44), "31"}, {"Заметки", QColor(0xF5, 0x9E, 0x0B), "N"},
            {"Файлы", QColor(0xEA, 0xB3, 0x08), "F"},     {"Код", QColor(0x8B, 0x5C, 0xF6), "</>"},
            {"Дизайн", QColor(0xEC, 0x48, 0x99), "D"},    {"Фото", QColor(0x10, 0xB9, 0x81), "P"},
            {"Музыка", QColor(0x22, 0xC5, 0x5E), "♪"},    {"Видео", QColor(0xF9, 0x73, 0x16), "▶"},
            {"Игры", QColor(0x63, 0x66, 0xF1), "G"},      {"Чат", QColor(0x06, 0xB6, 0xD4), "C"},
        };
        return s;
    }

    const Stub& stubFor(const QString& name)
    {
        for (const Stub& s : stubs())
            if (name == Lang::tr(QString::fromUtf8(s.name)))
                return s;
        return stubs().first();
    }

    void paintStubIcon(QPainter& p, const Item& it, const QRect& r)
    {
        const Stub& s = stubFor(it.name);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient g(r.topLeft(), r.bottomRight());
        g.setColorAt(0, s.color.lighter(125));
        g.setColorAt(1, s.color.darker(115));
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawRoundedRect(QRectF(r), r.width() * 0.24, r.width() * 0.24);
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(qMax(6, int(r.height() * (strlen(s.glyph) > 2 ? 0.32 : 0.48))));
        f.setWeight(QFont::Bold);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(r, Qt::AlignCenter, QString::fromUtf8(s.glyph));
        p.restore();
    }

    // Нейтральные обои под превью меню
    QImage wallpaper(const QSize& size)
    {
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        QPainter p(&img);
        QLinearGradient g(0, 0, size.width(), size.height());
        g.setColorAt(0, QColor(0x4A, 0x58, 0x66));
        g.setColorAt(1, QColor(0x22, 0x27, 0x2F));
        p.fillRect(img.rect(), g);
        return img;
    }

    // Обложка-заглушка для плеера в превью
    QImage stubArt()
    {
        QImage img(64, 64, QImage::Format_ARGB32_Premultiplied);
        QPainter p(&img);
        QLinearGradient g(0, 0, 64, 64);
        g.setColorAt(0, QColor(0xF4, 0x3F, 0x5E));
        g.setColorAt(1, QColor(0x8B, 0x5C, 0xF6));
        p.fillRect(img.rect(), g);
        return img;
    }

    struct PlacedTile
    {
        const char* name;
        int col, row, cols, rows;
    };

    TileSize sizeFor(int cols, int rows)
    {
        if (cols == 1)
            return TileSize::Small;
        if (rows == 4)
            return TileSize::Large;
        return cols == 4 ? TileSize::Wide : TileSize::Medium;
    }

    void signalEvent(const wchar_t* name)
    {
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
    }

    // Импорт из Start11 возможен, если он стоял и рядом с программой лежит скрипт переноса.
    QString start11Script()
    {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Stardock\\Start8\\Start8.ini", 0, KEY_READ, &key) != ERROR_SUCCESS)
            return {};
        RegCloseKey(key);
        const QString script = QCoreApplication::applicationDirPath() + QStringLiteral("/tools/import-start11.ps1");
        return QFileInfo::exists(script) ? script : QString();
    }

    QString widgetName(const QString& id)
    {
        if (id == QLatin1String("clock"))
            return TXT("Часы и календарь");
        if (id == QLatin1String("player"))
            return TXT("Плеер");
        if (id == QLatin1String("mixer"))
            return TXT("Микшер громкости");
        if (id == QLatin1String("sysmon"))
            return TXT("Монитор");
        if (id == QLatin1String("weather"))
            return TXT("Погода");
        if (id == QLatin1String("notes"))
            return TXT("Заметки и список");
        if (id == QLatin1String("timer"))
            return TXT("Таймер");
        return TXT("Буфер обмена");
    }

    QString widgetHint(const QString& id)
    {
        if (id == QLatin1String("clock"))
            return TXT("Время, календарь и мировые часы");
        if (id == QLatin1String("player"))
            return TXT("Обложка и кнопки того, что играет");
        if (id == QLatin1String("mixer"))
            return TXT("Громкость каждой программы отдельно");
        if (id == QLatin1String("sysmon"))
            return TXT("Загрузка процессора, памяти, видеокарты и диска");
        if (id == QLatin1String("weather"))
            return TXT("Нужен интернет: отправляется только название города.");
        if (id == QLatin1String("notes"))
            return TXT("Быстрые заметки и список дел");
        if (id == QLatin1String("timer"))
            return TXT("Помодоро, таймер и секундомер");
        return TXT("Хранится только на этом компьютере. Пароли из менеджеров паролей не сохраняются. Можно выключить в настройках.");
    }

    QString sectionTitle(const char* id)
    {
        for (const SectionDef& d : allSections())
            if (d.id == QLatin1String(id))
                return d.title;
        return {};
    }

    QLabel* textLabel(const QString& text, const char* name)
    {
        auto* l = new QLabel(text);
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        return l;
    }

    // Метки в несколько рядов: сколько влезло в ширину, остальные ниже
    class ChipFlow : public QWidget
    {
    public:
        QList<QWidget*> chips;

    protected:
        void showEvent(QShowEvent*) override { relayout(); }
        void resizeEvent(QResizeEvent*) override { relayout(); }

    private:
        void relayout()
        {
            const int gap = 6;
            int x = 0, y = 0, h = 0;
            for (QWidget* c : std::as_const(chips))
            {
                const QSize sz = c->sizeHint();
                if (x > 0 && x + sz.width() > width())
                {
                    x = 0;
                    y += h + gap;
                }
                c->setGeometry(x, y, qMin(sz.width(), width()), sz.height());
                x += sz.width() + gap;
                h = sz.height();
            }
            setFixedHeight(y + h);
        }
    };

    bool hasBattery()
    {
        SYSTEM_POWER_STATUS ps{};
        return GetSystemPowerStatus(&ps) && ps.BatteryFlag != 128 && ps.BatteryFlag != 255;
    }

    // Строка с переключателем
    Toggle* toggleRow(SettingGroup* g, const QString& id, const QString& title, const QString& desc, bool on)
    {
        SettingRow* row = g->addRow(SettingInfo{id, title, desc, {}, {}});
        auto* t = new Toggle;
        t->setObjectName(id);
        t->setChecked(on);
        row->setControl(t, SettingRow::Place::Right);
        return t;
    }
}

// ---------- превью меню ----------

QImage WelcomeWindow::renderPreview(int kind, bool fill, bool labels, int theme, qreal dpr, bool strip, bool clipboard, const PreviewApps* own)
{
    // Тема стиля — как у пресета «Стандартный для стиля», только в памяти.
    Settings tmp;
    tmp.skin = kind;
    Skin::select(kind);
    Skin::current().preset(tmp);
    tmp.showLabels = labels;
    tmp.theme = theme;
    tmp.adaptive = false;
    tmp.cell = 46;
    tmp.tileFill = fill ? 1 : 0;
    tmp.tileFillOpacity = 85;
    tmp.apply();
    Theme::TileFontScaled = Theme::TileFontPx;
    const Skin& sk = Skin::current();

    const QSize logical(780, 360);
    QImage img(logical * dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRect full(QPoint(0, 0), logical);
    p.drawImage(full, wallpaper(logical));
    sk.paintPanel(p, full, wallpaper(logical), 2); // «своё размытие» поверх обоев — так видно стекло

    sk.paintSheet(p, full, QRect(Theme::SidebarWidth, 0, logical.width() - Theme::SidebarWidth, logical.height() - sk.statusBarHeight()));

    // Боковая панель
    sk.paintSidebarBack(p, QRect(0, 0, Theme::SidebarWidth, logical.height()));
    const QColor fg = Theme::TextColor.color();
    auto sideButton = [&](int y, Glyphs::Kind g, bool active) {
        SidebarButtonPaint b;
        b.r = QRect((Theme::SidebarWidth - Theme::SidebarButton) / 2, y, Theme::SidebarButton, Theme::SidebarButton);
        b.active = active;
        sk.paintSidebarButton(p, b);
        const QColor c = active ? fg : Theme::Rgba::from(fg, 185).color();
        Glyphs::draw(p, g, QRectF(b.r.center().x() - 10, b.r.center().y() - 10, 20, 20), c, Theme::PanelBg.color());
    };
    // Как в настоящем меню: плитки, все приложения, буфер; снизу звук, загрузки, параметры, «Выполнить», питание
    sideButton(8, Glyphs::Kind::Tiles, true);
    sideButton(56, Glyphs::Kind::List, false);
    if (clipboard)
        sideButton(104, Glyphs::Kind::Clipboard, false);
    const int sb = Theme::SidebarButton + 2;
    sideButton(logical.height() - 8 - sb * 5 + 2, Glyphs::Kind::Volume, false);
    sideButton(logical.height() - 8 - sb * 4 + 2, Glyphs::Kind::Downloads, false);
    sideButton(logical.height() - 8 - sb * 3 + 2, Glyphs::Kind::Settings, false);
    sideButton(logical.height() - 8 - sb * 2 + 2, Glyphs::Kind::Run, false);
    sideButton(logical.height() - 8 - sb + 2, Glyphs::Kind::Power, false);

    // Поиск, плеер, сведения
    const int left = Theme::SidebarWidth + 10;
    const QRect search(left + Theme::ContentInsetX, Theme::ContentMargin, 300, sk.searchFieldHeight());
    sk.paintSearchField(p, search, QString(), false, false);
    MediaPaint m;
    m.r = QRect(search.right() + 15, search.y(), 290, search.height());
    m.title = TXT("Любимый трек");
    m.artist = TXT("Исполнитель");
    m.art = stubArt();
    m.playing = true;
    if (strip)
        sk.paintMediaPlayer(p, m);
    const int infoLeft = m.r.right() + 24;
    sk.paintToolbarInfo(p, QRect(infoLeft, search.y(), logical.width() - Theme::ContentMargin - 10 - infoLeft, search.height()),
                        {}); // счётчики по умолчанию выключены

    // Группы с плитками-заглушками
    const int cell = Theme::Cell, gap = Theme::CellGap, pad = Theme::GroupPad;
    auto span = [&](int n) { return n * cell + (n - 1) * gap; };
    const int x0 = left + Theme::ContentInsetX;
    const int y0 = search.bottom() + 1 + 14;
    const PlacedTile workTiles[] = {{"Браузер", 0, 0, 4, 2}, {"Почта", 4, 0, 2, 2},  {"Календарь", 0, 2, 2, 2},
                                    {"Заметки", 2, 2, 1, 1}, {"Файлы", 3, 2, 1, 1}, {"Код", 2, 3, 1, 1},
                                    {"Дизайн", 3, 3, 1, 1},  {"Фото", 4, 2, 2, 2}};
    const PlacedTile funTiles[] = {{"Музыка", 0, 0, 2, 2}, {"Видео", 2, 0, 2, 2}, {"Игры", 0, 2, 2, 2}, {"Чат", 2, 2, 2, 2}};

    struct Shown
    {
        Item item;
        PlacedTile at;
        QColor color;
        bool blank;                 // место под закреплённое из «Пуска»: что там будет, заранее неизвестно
    };
    struct GroupDef
    {
        QString title;
        bool clean;
        int cols;
        QList<Shown> tiles;
    };
    QList<GroupDef> defs;
    const auto sample = [&defs](const QString& title, bool clean, int cols, const PlacedTile* tiles, int n) {
        GroupDef d{title, clean, cols, {}};
        for (int i = 0; i < n; ++i)
        {
            const Item it{Lang::tr(QString::fromUtf8(tiles[i].name)), {}, {}, {}};
            d.tiles.append({it, tiles[i], stubFor(it.name).color, false});
        }
        defs.append(d);
    };
    if (!own)
    {
        sample(TXT("Работа"), false, 6, workTiles, int(std::size(workTiles)));
        sample(TXT("Отдых"), true, 4, funTiles, int(std::size(funTiles)));
    }
    else
    {
        // «Избранное» — как в меню: шириной 8 клеток, плитки 2×2; показываем, сколько помещается
        GroupDef fav{TXT("Избранное"), false, 8, {}};
        for (int i = 0; i < qMin(8, int(own->apps.size())); ++i)
            fav.tiles.append({own->apps[i], {"", i % 4 * 2, i / 4 * 2, 2, 2}, PreviewWidget::stubColor(i + 1), false});
        if (!fav.tiles.isEmpty())
            defs.append(fav);
        if (own->pins)
        {
            GroupDef pinned{Lang::tr(QStringLiteral("Закреплённые")), false, 4, {}};
            for (int i = 0; i < 4; ++i)
                pinned.tiles.append({Item{}, {"", i % 2 * 2, i / 2 * 2, 2, 2}, QColor(128, 128, 128), true});
            defs.append(pinned);
        }
    }
    const IconPainter icon = [own](QPainter& g, const Item& it, const QRect& r) {
        if (!own)
            return paintStubIcon(g, it, r);
        if (const QIcon mark = own->icons.value(it.path); !mark.isNull())
            return mark.paint(&g, r);
        g.save();
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(qMax(6, int(r.height() * 0.7)));
        g.setFont(f);
        g.setPen(Theme::TextColor.color());
        g.drawText(r, Qt::AlignCenter, it.name.left(1).toUpper()); // значка нет — первая буква
        g.restore();
    };
    QList<QRect> frames;
    int gx = x0;
    for (const GroupDef& d : defs)
    {
        frames.append(QRect(gx, y0, span(d.cols) + 2 * pad, Theme::GroupHeader + span(4) + pad));
        gx = frames.last().right() + 1 + Theme::GroupGapX;
    }
    const int status = sk.statusBarHeight();
    sk.paintCanvas(p, QRect(left, y0, logical.width() - left, logical.height() - y0 - status), QPoint(x0 + pad, y0 + Theme::GroupHeader),
                   cell + gap, frames);

    for (int gi = 0; gi < defs.size(); ++gi)
    {
        const GroupDef& d = defs[gi];
        Group group;
        group.title() = d.title;
        group.clean = d.clean;
        QList<Tile>& tiles = group.tiles();
        for (const Shown& s : d.tiles)
            tiles.append(Tile{s.item, sizeFor(s.at.cols, s.at.rows)});
        GroupPaint gp;
        gp.group = &group;
        gp.frame = frames[gi];
        gp.header = QRect(gp.frame.x(), gp.frame.y(), gp.frame.width(), Theme::GroupHeader);
        gp.body = QRect(gp.frame.x() + pad, gp.frame.y() + Theme::GroupHeader, span(d.cols), span(4));
        gp.auto1 = d.tiles.first().color;
        gp.auto2 = d.tiles.value(1, d.tiles.first()).color;
        gp.tabRect = [&gp](int) { return gp.header; };
        sk.paintGroup(p, gp);
        for (int i = 0; i < d.tiles.size(); ++i)
        {
            const PlacedTile& pt = d.tiles[i].at;
            const QRect r(gp.body.x() + pt.col * (cell + gap), gp.body.y() + pt.row * (cell + gap), span(pt.cols), span(pt.rows));
            const QColor c = d.tiles[i].color;
            const bool blank = d.tiles[i].blank;
            if (fill && !blank)
            {
                // Заливка плитки цветом иконки — как в меню
                p.save();
                QPainterPath clip;
                clip.addRoundedRect(QRectF(r), Theme::TileRadius, Theme::TileRadius);
                p.setClipPath(clip);
                p.setOpacity(0.85);
                QLinearGradient g(r.topLeft(), r.bottomRight());
                g.setColorAt(0, c.lighter(108));
                g.setColorAt(1, c.darker(118));
                p.fillRect(r, g);
                p.restore();
            }
            TilePaint t;
            t.tile = &tiles[i];
            t.r = r;
            t.clean = d.clean;
            t.showLabel = labels && !blank;
            t.hover = (gi == 0 && i == 0 && !blank) ? 1.0 : 0.0; // плитка «под курсором» — для строки внизу
            t.tint = c;
            t.icon = blank ? IconPainter([](QPainter&, const Item&, const QRect&) {}) : icon;
            sk.paintTile(p, t);
            if (blank)
            {
                QColor mark = Theme::TextColor.color();
                mark.setAlpha(28);
                p.save();
                p.setPen(Qt::NoPen);
                p.setBrush(mark);
                p.drawRoundedRect(QRectF(r).adjusted(2, 2, -2, -2), Theme::TileRadius, Theme::TileRadius);
                p.restore();
            }
        }
    }

    if (status > 0)
    {
        QString name = TXT("Браузер"), where = kind == Skin::Studio ? TXT("РАБОТА / 01 · 4×2") : TXT("Работа"); // как в самом меню
        QString path = QStringLiteral("C:\\Program Files\\Browser\\browser.exe");
        if (own)
        {
            name = own->apps.isEmpty() ? QString() : own->apps.first().name;
            where = own->apps.isEmpty() ? QString() : TXT("Избранное");
            path.clear();
        }
        sk.paintStatusBar(p, QRect(Theme::SidebarWidth, logical.height() - status, logical.width() - Theme::SidebarWidth, status),
                          name, where, path, {}); // подсказки клавиш по умолчанию выключены
    }
    p.end();
    Settings::get().apply(); // вернуть тему процесса как была
    return img;
}

// ---------- живая картинка: меню, отмеченные виджеты и своя панель ----------

class WizardScene : public PreviewWidget
{
public:
    explicit WizardScene(const Wizard::Choice& c, bool again, QWidget* parent = nullptr) : PreviewWidget(-1, parent), m_c(c), m_again(again)
    {
        QSizePolicy sp(QSizePolicy::Expanding, QSizePolicy::Preferred);
        sp.setHeightForWidth(true);
        setSizePolicy(sp);
    }
    // В шагах картинка невысокая и стоит сверху: на всю высоту окна она была бы почти пустой
    int heightForWidth(int w) const override { return qRound(w * (m_closeUp ? 0.85 : 0.72)); }
    QSize sizeHint() const override { return {360, heightForWidth(360)}; }
    // Шаг «вид»: не весь экран, а крупный кусок меню — иначе стиль и подписи не разглядеть
    void setCloseUp()
    {
        m_closeUp = true;
        updateGeometry();
    }
    void set(const Wizard::Choice& c)
    {
        m_c = c;
        update();
    }
    void setApps(const std::optional<PreviewApps>& own) // пусто — пример
    {
        m_own = own;
        m_key.clear();
        update();
    }

protected:
    void paintPreview(QPainter& p, const QRectF& r) override
    {
        const Look l = m_c.skin == 4 ? look(false) : look();   // «Стекло» тёмное в любой теме
        // Спокойный фон: рисунок сам цветной
        QLinearGradient back(r.topLeft(), r.bottomRight());
        back.setColorAt(0, l.light ? QColor(0xD9, 0xDC, 0xE2) : QColor(0x2E, 0x31, 0x38));
        back.setColorAt(1, l.light ? QColor(0xC6, 0xCA, 0xD2) : QColor(0x22, 0x24, 0x2A));
        p.fillRect(r, back);
        if (m_closeUp)
        {
            // Левый верхний угол меню во всю высоту картинки, правый край уходит за рамку
            const qreal pad = r.width() * 0.06;
            const qreal h = r.height() - 2 * pad, w = h * 780.0 / 360.0;
            const QRectF menu(r.left() + pad, r.top() + pad, w, h);
            QPainterPath clip;
            clip.addRoundedRect(menu, w * 0.015, w * 0.015);
            p.save();
            p.setClipRect(r, Qt::IntersectClip);
            p.setClipPath(clip, Qt::IntersectClip);
            p.drawImage(menu, menuImage());
            p.restore();
            return;
        }
        const qreal margin = r.width() * 0.05;
        const qreal taskH = m_c.taskbar ? qMax(12.0, r.width() * 0.055) : 0;
        const QRectF area = r.adjusted(margin, margin, -margin, -margin - taskH);
        // Как в жизни: колонки справа и слева от меню, лишнее — квадратиками над ним
        const Settings& st = Settings::get();
        const int screenW = QGuiApplication::primaryScreen()->availableGeometry().width();
        const QSize real(qMin(m_again ? st.width : Wizard::menuWidth(m_c.widgets, st.width, screenW), screenW), st.height);
        const QList<Wizard::Spot> spots = Wizard::place(m_c.widgets, real, screenW);
        constexpr qreal menuAspect = 780.0 / 360.0;
        const qreal ky = real.width() / menuAspect / real.height();   // рисунок меню чуть выше настоящего — соседи тянутся с ним
        QRectF all(0, 0, real.width(), real.width() / menuAspect);
        const auto scaled = [&](const Wizard::Spot& s) {
            return s.side ? QRectF(s.rect.x(), s.rect.y() * ky, s.rect.width(), s.rect.height() * ky) : QRectF(s.rect);
        };
        for (const Wizard::Spot& s : spots)
            all |= scaled(s);
        const qreal k = qMin(area.width() / all.width(), area.height() / all.height());
        const qreal w = real.width() * k, menuH = w / menuAspect;
        const QPointF o = area.center() - all.center() * k;
        const qreal x = o.x(), y = o.y();
        for (const Wizard::Spot& s : spots)
        {
            const QRectF v = scaled(s), c(o + v.topLeft() * k, v.size() * k);
            const qreal cardW = c.width(), cardH = c.height();
            QColor bg = l.panel;
            bg.setAlpha(qMax(bg.alpha(), 235));
            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            p.drawRoundedRect(c, qMin(8.0, cardH * 0.12), qMin(8.0, cardH * 0.12));
            const QString& id = s.id;
            if (!s.side)
            {
                QColor dot = l.text;
                dot.setAlpha(170);
                p.setBrush(dot);
                p.drawRoundedRect(c.adjusted(cardW * 0.3, cardH * 0.42, -cardW * 0.3, -cardH * 0.42), 1, 1);
                continue;
            }
            const bool clock = id == QLatin1String("clock");
            QFont f = font();
            f.setPixelSize(qMax(6, int(qMin(cardW * (clock ? 0.17 : 0.1), cardH * 0.55))));
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
            p.setPen(l.text);
            const bool lines = cardH > cardW * 0.5;   // в тонкой карточке только название
            const qreal pad = cardW * 0.08;
            const QRectF in = c.adjusted(pad, lines ? pad : 0, -pad, lines ? -pad : 0);
            p.drawText(in, Qt::AlignLeft | (lines ? Qt::AlignTop : Qt::AlignVCenter),
                       QFontMetrics(f).elidedText(clock ? QStringLiteral("10:42") : widgetName(id), Qt::ElideRight, int(in.width())));
            if (!lines)
                continue;
            QColor line = l.subText;
            line.setAlpha(90);
            p.setPen(Qt::NoPen);
            p.setBrush(line);
            const qreal bar = qMax(2.0, cardW * 0.03);
            p.drawRoundedRect(QRectF(in.left(), in.top() + in.height() * 0.6, in.width() * 0.7, bar), bar / 2, bar / 2);
            p.drawRoundedRect(QRectF(in.left(), in.top() + in.height() * 0.85, in.width() * 0.45, bar), bar / 2, bar / 2);
        }
        const QRectF menu(x, y, w, menuH);
        QPainterPath clip;
        clip.addRoundedRect(menu, w * 0.015, w * 0.015);
        p.save();
        p.setClipPath(clip, Qt::IntersectClip);
        p.drawImage(menu, menuImage());
        p.restore();

        if (taskH > 0)
        {
            const QRectF bar(r.left(), r.bottom() - taskH, r.width(), taskH);
            QColor bg = l.panel;
            bg.setAlpha(245);
            p.fillRect(bar, bg);
            const qreal s = taskH * 0.45;
            for (int i = 0; i < 6; ++i)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(i ? stubColor(i) : l.text);
                const QRectF b(bar.center().x() + (i - 3) * s * 1.6, bar.center().y() - s / 2, s, s);
                if (i)
                {
                    p.drawRoundedRect(b, 2, 2);
                    continue;
                }
                const qreal q = s * 0.44;   // «Пуск» — четыре квадратика, как на самой панели
                for (const QPointF& c : {b.topLeft(), QPointF(b.right() - q, b.top()), QPointF(b.left(), b.bottom() - q), QPointF(b.right() - q, b.bottom() - q)})
                    p.drawRoundedRect(QRectF(c, QSizeF(q, q)), q * 0.15, q * 0.15);
            }
            // Островки: справа налево, часы с краю; не поместились справа — продолжаем слева
            const qreal dock = s * 5.4, gap = s * 0.35;
            qreal right = bar.right() - gap, left = bar.left() + gap;
            for (const QString& id : m_c.panel)
            {
                const qreal iw = s * (id == QLatin1String("clock") ? 2.6 : id == QLatin1String("player") || id == QLatin1String("context") ? 3.2 : 1.7);
                QRectF isle(right - iw, bar.center().y() - s * 0.75, iw, s * 1.5);
                if (isle.left() >= bar.center().x() + dock)
                    right = isle.left() - gap;
                else if (left + iw <= bar.center().x() - dock)
                {
                    isle.moveLeft(left);
                    left = isle.right() + gap;
                }
                else
                    continue;
                paintIsle(p, isle, id, l, s, bg);
            }
        }
    }

private:
    const QImage& menuImage()
    {
        const bool strip = !m_c.widgets.contains(QStringLiteral("player")), clipboard = m_c.widgets.contains(QStringLiteral("clipboard"));
        const QString key = QStringLiteral("%1/%2/%3/%4/%5/%6/%7").arg(m_c.skin).arg(m_c.fill).arg(m_c.labels).arg(m_c.theme).arg(Lang::current()).arg(strip).arg(clipboard);
        if (key != m_key)
        {
            m_key = key;
            m_menu = WelcomeWindow::renderPreview(m_c.skin, m_c.fill, m_c.labels, m_c.theme, qMax(1.0, devicePixelRatioF()), strip, clipboard,
                                                  m_own ? &*m_own : nullptr);
        }
        return m_menu;
    }

    // Один островок: подложка и узнаваемый знак
    void paintIsle(QPainter& p, const QRectF& r, const QString& id, const Look& l, qreal s, const QColor& bar) const
    {
        QColor back = l.text;
        back.setAlpha(26);
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.drawRoundedRect(r, s * 0.35, s * 0.35);
        const QString text = id == QLatin1String("clock") ? QStringLiteral("10:42") : id == QLatin1String("lang") ? QStringLiteral("EN")
                             : id == QLatin1String("sysmon") ? QStringLiteral("42%") : QString();
        if (!text.isEmpty())
        {
            QFont f = font();
            f.setPixelSize(qMax(5, int(s * 0.75)));
            p.setFont(f);
            p.setPen(l.text);
            p.drawText(r, Qt::AlignCenter, text);
            return;
        }
        const auto line = [&](const QRectF& b) {
            p.setPen(Qt::NoPen);
            p.setBrush(l.subText);
            p.drawRoundedRect(b, b.height() / 2, b.height() / 2);
        };
        const bool wide = id == QLatin1String("player") || id == QLatin1String("context");
        const QRectF g(wide ? r.left() + s * 0.35 : r.center().x() - s * 0.45, r.center().y() - s * 0.45, s * 0.9, s * 0.9);
        if (wide)
            line(QRectF(g.right() + s * 0.3, r.center().y() - s * 0.08, r.right() - g.right() - s * 0.7, s * 0.16));
        static const std::pair<const char*, Glyphs::Kind> glyphs[] = {
            {"player", Glyphs::Kind::Music}, {"context", Glyphs::Kind::Window}, 
            {"sound", Glyphs::Kind::Volume}, {"notes", Glyphs::Kind::Pencil}, {"timer", Glyphs::Kind::Lap}};
        for (const auto& [name, kind] : glyphs)
            if (id == QLatin1String(name))
            {
                // Знак рассчитан на обычный размер: рисуем его в 20 точек и уменьшаем, иначе линии сливаются в пятно
                p.save();
                p.translate(g.center());
                p.scale(g.width() / 20.0, g.height() / 20.0);
                Glyphs::draw(p, kind, QRectF(-10, -10, 20, 20), l.text, bar);
                p.restore();
                return;
            }
        const QPen pen(l.text, qMax(1.0, s * 0.1), Qt::SolidLine, Qt::RoundCap);
        const QPointF c = g.center();
        if (id == QLatin1String("tray"))
            for (int i = -1; i <= 1; ++i)
                line(QRectF(c.x() + i * s * 0.4 - s * 0.11, c.y() - s * 0.11, s * 0.22, s * 0.22));
        else if (id == QLatin1String("net"))
        {
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            for (const qreal k : {0.22, 0.44})
                p.drawArc(QRectF(c.x() - s * k, g.bottom() - s * (0.14 + k), s * k * 2, s * k * 2), 45 * 16, 90 * 16);
            line(QRectF(c.x() - s * 0.09, g.bottom() - s * 0.22, s * 0.18, s * 0.18));
        }
        else if (id == QLatin1String("netspeed"))
        {
            p.setPen(pen);
            for (const int d : {-1, 1}) // вниз и вверх
            {
                const qreal x = c.x() + d * s * 0.22, tip = c.y() - d * s * 0.36;
                p.drawLine(QPointF(x, c.y() - s * 0.36), QPointF(x, c.y() + s * 0.36));
                p.drawLine(QPointF(x, tip), QPointF(x - s * 0.13, tip + d * s * 0.15));
                p.drawLine(QPointF(x, tip), QPointF(x + s * 0.13, tip + d * s * 0.15));
            }
        }
        else if (id == QLatin1String("notify"))
        {
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawArc(QRectF(c.x() - s * 0.28, c.y() - s * 0.4, s * 0.56, s * 0.56), 0, 180 * 16);
            p.drawLine(QPointF(c.x() - s * 0.28, c.y() - s * 0.12), QPointF(c.x() - s * 0.28, c.y() + s * 0.2));
            p.drawLine(QPointF(c.x() + s * 0.28, c.y() - s * 0.12), QPointF(c.x() + s * 0.28, c.y() + s * 0.2));
            p.drawLine(QPointF(c.x() - s * 0.4, c.y() + s * 0.2), QPointF(c.x() + s * 0.4, c.y() + s * 0.2));
            p.drawLine(QPointF(c.x() - s * 0.08, c.y() + s * 0.4), QPointF(c.x() + s * 0.08, c.y() + s * 0.4));
        }
        else if (id == QLatin1String("battery"))
        {
            line(QRectF(g.left() + s * 0.1, c.y() - s * 0.15, s * 0.45, s * 0.3));
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(g.left(), c.y() - s * 0.27, s * 0.8, s * 0.54), s * 0.12, s * 0.12);
        }
        else if (id == QLatin1String("mic"))
        {
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(c.x() - s * 0.16, g.top(), s * 0.32, s * 0.55), s * 0.16, s * 0.16);
            p.drawLine(QPointF(c.x(), c.y() + s * 0.22), QPointF(c.x(), g.bottom()));
        }
        else // поиск
        {
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QRectF(g.left() + s * 0.08, g.top() + s * 0.08, s * 0.52, s * 0.52));
            p.drawLine(QPointF(g.left() + s * 0.54, g.top() + s * 0.54), QPointF(g.right() - s * 0.08, g.bottom() - s * 0.08));
        }
    }

    Wizard::Choice m_c;
    bool m_again = false;   // повторный проход: ширину меню не трогаем
    bool m_closeUp = false;
    QString m_key;
    QImage m_menu;
    std::optional<PreviewApps> m_own;
};

namespace
{
    // Карточка набора: картинка, название и описание с переносом
    class SetCard : public QAbstractButton
    {
    public:
        SetCard(const QString& title, const QString& desc, const Wizard::Choice& c) : m_desc(desc)
        {
            setText(title);
            setAccessibleName(title);
            setAccessibleDescription(desc);
            setCheckable(true);
            setAutoExclusive(true);
            setFocusPolicy(Qt::StrongFocus);
            setCursor(Qt::PointingHandCursor);
            QSizePolicy sp(QSizePolicy::Expanding, QSizePolicy::Preferred);
            sp.setHeightForWidth(true);
            setSizePolicy(sp);
            m_scene = new WizardScene(c, false, this);
            m_scene->setAttribute(Qt::WA_TransparentForMouseEvents);
        }
        bool hasHeightForWidth() const override { return true; }
        int heightForWidth(int w) const override
        {
            const int inner = w - 2 * Pad;
            const QFontMetrics t(SetUi::font(SetUi::Font::GroupTitle)), d(SetUi::font(SetUi::Font::RowDesc));
            return Pad + imageHeight(w) + 10 + t.boundingRect(0, 0, inner, 200, Qt::TextWordWrap, text()).height() + 4
                   + d.boundingRect(0, 0, inner, 400, Qt::TextWordWrap, m_desc).height() + Pad + 4;
        }
        QSize sizeHint() const override { return {240, heightForWidth(240)}; }
        QSize minimumSizeHint() const override { return {180, heightForWidth(240)}; }

    protected:
        void resizeEvent(QResizeEvent*) override { m_scene->setGeometry(Pad, Pad, width() - 2 * Pad, imageHeight(width())); }
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
            const bool on = isChecked();
            p.setPen(QPen(on ? pal().accentFill : pal().cardBorder, 1));
            p.setBrush(on ? pal().accentFill : underMouse() ? pal().control : pal().card);
            p.drawRoundedRect(r, 10, 10);
            const int inner = width() - 2 * Pad;
            p.setFont(SetUi::font(SetUi::Font::GroupTitle));
            p.setPen(on ? pal().onAccent : pal().text);
            QRect used;
            p.drawText(QRect(Pad, Pad + imageHeight(width()) + 10, inner, 200), Qt::TextWordWrap, text(), &used);
            p.setFont(SetUi::font(SetUi::Font::RowDesc));
            QColor soft = pal().onAccent;
            soft.setAlphaF(0.75f);
            p.setPen(on ? soft : pal().subText);
            p.drawText(QRect(Pad, used.bottom() + 5, inner, 400), Qt::TextWordWrap, m_desc);
            if (hasFocus())
                SetUi::drawFocusRing(p, r.adjusted(3, 3, -3, -3), 8);
        }

    private:
        static constexpr int Pad = 10;
        // В низком окне картинка ниже: переключатели под карточками должны быть видны без прокрутки
        int imageHeight(int w) const { return qMin(int((w - 2 * Pad) / 1.45), qMax(76, window()->height() - 454)); }
        QString m_desc;
        WizardScene* m_scene;
    };

    // Полоски-индикатор шага
    class Steps : public QWidget
    {
    public:
        explicit Steps(int step) : m_step(step)
        {
            setFixedHeight(6);
            setAccessibleName(TXT("Шаг %1 из %2").arg(step).arg(5));
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            for (int i = 0; i < 5; ++i)
            {
                p.setBrush(i < m_step ? pal().text : pal().trackOff);
                p.drawRoundedRect(QRectF(i * 28, 1, 22, 3), 1.5, 1.5);
            }
        }

    private:
        int m_step;
    };
}

// ---------- окно ----------

WelcomeWindow::WelcomeWindow()
{
    setWindowTitle(TXT("Добро пожаловать в StartMenu"));
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(780, 440);
    m_again = QFileInfo::exists(Settings::filePath());
    if (m_again && !Demo::active())
        Config::instance().load(); // только чтение: что уже в меню
    m_was = Wizard::current(Settings::get(), !Demo::active() && autostartOn(), m_again);
    m_now = m_was;
    m_root = new QVBoxLayout(this);
    m_root->setContentsMargins(0, 0, 0, 0);
    for (const Qt::Key k : {Qt::Key_Return, Qt::Key_Enter})
        connect(new QShortcut(k, this), &QShortcut::activated, this, [this] {
            // Выбрана другая кнопка («Готово», «Назад») — нажать её, а не главную
            auto* own = qobject_cast<QPushButton*>(focusWidget());
            if (QPushButton* b = own && own->isEnabled() ? own : m_primary)
                b->click();
        });
    setFont(SetUi::font(SetUi::Font::Body));
    restyle();
    showPage(m_again ? Style : Start);
}

void WelcomeWindow::restyle()
{
    // Только в памяти: перед записью настройки читаются заново
    Settings& s = Settings::get();
    s.theme = m_now.theme;
    s.apply();
    SetUi::updatePalette();
    const SetUi::Palette& p = pal();
    auto c = [](const QColor& col) { return col.name(QColor::HexArgb); };
    setStyleSheet(SetUi::styleSheet()
                  + QStringLiteral("QLabel#title { font-size: 22px; font-weight: 600; }"
                                   "QWidget#footer { border-top: 1px solid %1; }"
                                   "QWidget#footer QLabel { border: none; }"
                                   "QPushButton[seg=\"true\"] { background: %2; border: 1px solid %3; }"
                                   "QPushButton[seg=\"true\"]:checked { background: %4; color: %5; border-color: %4; }"
                                   "QPushButton[seg=\"true\"]:focus { border-color: %6; }"
                                   "QPushButton[chip=\"true\"] { background: transparent; border: 1px solid %1; color: %7; padding: 3px 10px; }"
                                   "QPushButton[chip=\"true\"]:checked { background: %4; border-color: %4; color: %5; }"
                                   "QPushButton[chip=\"true\"]:hover:!checked { color: %4; }"
                                   "QPushButton[chip=\"true\"]:focus { border-color: %6; }"
                                   "QPushButton#quiet { background: transparent; border-color: transparent; }"
                                   "QPushButton#quiet:focus { border-color: %6; }"
                                   "QListWidget { background: %2; border: 1px solid %1; border-radius: 8px; padding: 4px; outline: 0; }")
                        .arg(c(p.cardBorder), c(p.card), c(p.controlBorder), c(p.text), c(p.window), c(p.accent), c(p.subText)));
    QPalette qp = palette();
    qp.setColor(QPalette::Window, p.window);
    qp.setColor(QPalette::Base, p.card);
    qp.setColor(QPalette::WindowText, p.text);
    qp.setColor(QPalette::Text, p.text);
    qp.setColor(QPalette::ButtonText, p.text);
    qp.setColor(QPalette::PlaceholderText, p.subText);
    setPalette(qp);
    setAutoFillBackground(true);
    const BOOL dark = p.light ? FALSE : TRUE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    update();
}

void WelcomeWindow::showPage(Page page)
{
    m_page = page;
    if (page == Apps && m_allApps.isEmpty())
        loadApps();
    rebuild();
}

void WelcomeWindow::rebuild()
{
    const QWidget* focused = focusWidget();
    const QString focusName = focused ? focused->objectName() : QString();
    if (m_body)
    {
        m_body->hide();
        m_root->removeWidget(m_body);
        m_body->deleteLater();
    }
    m_scene = nullptr;
    m_list = nullptr;
    m_primary = nullptr;
    m_body = m_page == Start ? buildStart() : buildStep();
    m_root->addWidget(m_body);
    m_body->show();
    QWidget* f = focusName.isEmpty() ? nullptr : m_body->findChild<QWidget*>(focusName);
    if (f)
        f->setFocus();
    else if (m_primary)
        m_primary->setFocus();
}

// Прокрутка без своего фона
static QScrollArea* scrolled(QWidget* content)
{
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setFocusPolicy(Qt::NoFocus);
    area->setWidget(content);
    content->setAutoFillBackground(false);
    area->viewport()->setAutoFillBackground(false);
    return area;
}

static QPushButton* button(const QString& text, const char* name, bool primary = false)
{
    QPushButton* b = actionButton(text, primary);
    if (!primary)
        b->setObjectName(QLatin1String(name));
    b->setAccessibleName(text);
    b->setAutoDefault(false);
    return b;
}

QWidget* WelcomeWindow::themeSwitch(bool enabled)
{
    auto* box = new QWidget;
    auto* h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    const QString names[] = {TXT("Тёмная"), TXT("Светлая"), TXT("Как в Windows")};
    for (int i = 0; i < 3; ++i)
    {
        auto* b = new QPushButton(names[i]);
        b->setObjectName(QStringLiteral("theme%1").arg(i));
        b->setProperty("seg", true);
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->setAutoDefault(false);
        b->setAccessibleName(TXT("Тема") + QStringLiteral(": ") + names[i]);
        h->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, i] {
            if (m_now.theme == i)
                return;
            m_now.theme = i;
            QTimer::singleShot(0, this, [this] {
                restyle();
                rebuild();
            });
        });
    }
    // Отмечаем, когда все три уже рядом: тогда Tab встаёт на выбранную, а не на первую
    if (auto* on = box->findChild<QPushButton*>(QStringLiteral("theme%1").arg(m_now.theme)))
        on->setChecked(true);
    box->setEnabled(enabled);
    return box;
}

QComboBox* WelcomeWindow::languageBox()
{
    QComboBox* lang = comboBox();
    lang->setObjectName("language");
    lang->addItem(TXT("Как в Windows"), QStringLiteral("auto"));
    for (const Lang::Info& l : Lang::available())
        lang->addItem(l.native, l.code);
    lang->setCurrentIndex(qMax(0, lang->findData(m_now.language)));
    lang->setAccessibleName(TXT("Язык"));
    connect(lang, &QComboBox::activated, this, [this, lang](int i) {
        const QString code = lang->itemData(i).toString();
        if (code == m_now.language)
            return;
        m_now.language = code; // в настройки — только по «Готово»
        QTimer::singleShot(0, this, [this, code] {
            Lang::load(code);
            setWindowTitle(TXT("Добро пожаловать в StartMenu"));
            // Названия системных программ и заглушек — на новом языке
            m_allApps.clear();
            m_icons.clear();
            rebuild();
        });
    });
    return lang;
}

QWidget* WelcomeWindow::buildStart()
{
    auto* body = new QWidget;
    auto* root = new QVBoxLayout(body);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* content = new QWidget;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(32, 16, 32, 12);
    v->setSpacing(8);
    v->addWidget(textLabel(TXT("С чего начать?"), "title"));
    v->addWidget(textLabel(TXT("Виджеты, вид и остальное — на следующих шагах. Потом всё меняется в настройках."), "sub"));

    auto* cards = new QHBoxLayout;
    cards->setSpacing(12);
    const std::pair<QString, QString> sets[] = {
        {TXT("Только меню"), TXT("Плитки и поиск. Панель Windows остаётся.")},
        {TXT("Меню и панель"), TXT("Плюс своя панель внизу: программы, часы и значки трея вместо панели Windows.")}};
    for (int i = 0; i < 2; ++i)
    {
        Wizard::Choice c = m_now;
        Wizard::applySet(c, Wizard::Set(i));
        c.widgets.clear();   // виджеты — дальше, картинка только про меню и панель
        auto* card = new SetCard(sets[i].first, sets[i].second, c);
        card->setObjectName(QStringLiteral("set%1").arg(i));
        card->setChecked(c.taskbar == m_now.taskbar);
        connect(card, &QAbstractButton::clicked, this, [this, i] { Wizard::applySet(m_now, Wizard::Set(i)); });
        cards->addWidget(card, 1);
    }
    v->addLayout(cards);

    auto* group = new SettingGroup;
    SettingRow* theme = group->addRow(SettingInfo{QStringLiteral("wizard.theme"), TXT("Тема"), {}, {}, {}});
    theme->setControl(themeSwitch(true));
    Toggle* pins = toggleRow(group, QStringLiteral("wizard.pins"), TXT("Перенести закреплённое из «Пуска» Windows"), {}, m_now.windowsPins);
    connect(pins, &QAbstractButton::toggled, this, [this](bool on) { m_now.windowsPins = on; });
    v->addWidget(group);
    auto* safe = new SettingGroup;
    SettingRow* backRow = safe->addRow(SettingInfo{QStringLiteral("wizard.giveBack"), TXT("Не понравится — вернёте одной кнопкой"),
                                                   TXT("Снова будут «Пуск» и панель Windows, плитки сохранятся. Потом эта кнопка — в «Настройки → Запуск и игры»."), {}, {}});
    auto* back = button(TXT("Вернуть как было"), "giveBack");
    connect(back, &QPushButton::clicked, this, &WelcomeWindow::giveBack);
    backRow->setControl(back);
    v->addWidget(safe);
    v->addStretch(1);
    root->addWidget(scrolled(content), 1);

    auto* footer = new QWidget;
    footer->setObjectName("footer");
    footer->setAttribute(Qt::WA_StyledBackground);
    auto* bottom = new QHBoxLayout(footer);
    bottom->setContentsMargins(32, 12, 32, 12);
    bottom->setSpacing(8);
    QComboBox* lang = languageBox();
    auto* done = button(TXT("Готово"), "done");
    connect(done, &QPushButton::clicked, this, [this] { finish(true); });
    m_primary = button(TXT("Далее"), "next", true);
    connect(m_primary, &QPushButton::clicked, this, [this] {
        // Выбранное здесь — уже «как было» для шагов: «Оставить как было» его не отменяет
        m_was.taskbar = m_now.taskbar;
        m_was.theme = m_now.theme;
        m_was.windowsPins = m_now.windowsPins;
        m_fromStart = true;
        showPage(Style);
    });
    bottom->addWidget(new QLabel(TXT("Язык")));
    bottom->addWidget(lang);
    bottom->addStretch(1);
    bottom->addWidget(done);
    bottom->addWidget(m_primary);
    root->addWidget(footer);
    return body;
}

QWidget* WelcomeWindow::buildStep()
{
    auto* body = new QWidget;
    auto* root = new QVBoxLayout(body);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* top = new QHBoxLayout;
    top->setContentsMargins(24, 20, 24, 16);
    top->setSpacing(24);
    m_scene = new WizardScene(m_now, m_again);
    m_scene->setMinimumWidth(280);
    m_scene->setAccessibleName(TXT("Как это будет выглядеть"));
    if (m_page == Style)
        m_scene->setCloseUp();
    top->addWidget(m_scene, 9, Qt::AlignVCenter);

    auto* right = new QVBoxLayout;
    right->setSpacing(10);
    right->addWidget(new Steps(m_page - Start));
    const QString titles[] = {TXT("Как будет выглядеть меню?"), TXT("Что сразу добавить в меню?"), TXT("Какие виджеты нужны?"),
                              TXT("Панель и запуск"), TXT("Готово! Несколько подсказок")};
    right->addWidget(textLabel(titles[m_page - Style], "title"));
    auto* content = new QWidget;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 8, 0);
    v->setSpacing(10);
    switch (m_page)
    {
    case Style: buildStyle(v); break;
    case Apps: buildApps(v); break;
    case Widgets: buildWidgets(v); break;
    case Panel: buildPanel(v); break;
    default: buildDone(v); break;
    }
    updatePreviewApps();
    if (m_page != Apps)
        v->addStretch(1);
    right->addWidget(scrolled(content), 1);
    top->addLayout(right, 11);
    root->addLayout(top, 1);

    auto* footer = new QWidget;
    footer->setObjectName("footer");
    footer->setAttribute(Qt::WA_StyledBackground);
    auto* bottom = new QHBoxLayout(footer);
    bottom->setContentsMargins(24, 12, 24, 12);
    bottom->setSpacing(8);
    const char* sections[] = {"appearance", "appearance", "widgets", "taskbar", "keys"};
    QString where = TXT("Потом: Настройки → %1").arg(sectionTitle(sections[m_page - Style]));
    if (m_page == Apps)
        where = TXT("Потом: правый клик по пустому месту меню");
    else if (m_page == Panel)   // панель — в одном разделе, клавиша Win и автозапуск — в другом
        where += QStringLiteral(", ") + sectionTitle("keys");
    else if (m_page == Done)
        where.clear();
    bottom->addWidget(textLabel(where, "sub"), 1);

    if (m_page == Done)
    {
        auto* quiet = button(TXT("Готово"), "quiet");
        connect(quiet, &QPushButton::clicked, this, [this] { finish(false); });
        bottom->addWidget(quiet);
    }
    else
    {
        auto* skip = button(TXT("Оставить как было"), "quiet");
        connect(skip, &QPushButton::clicked, this, &WelcomeWindow::skipStep);
        bottom->addWidget(skip);
    }
    if (m_page != Style || m_fromStart)
    {
        auto* back = button(TXT("Назад"), "back");
        connect(back, &QPushButton::clicked, this, [this] { showPage(Page(m_page - 1)); });
        bottom->addWidget(back);
    }
    m_primary = button(m_page == Done ? TXT("Открыть меню") : TXT("Далее"), "next", true);
    connect(m_primary, &QPushButton::clicked, this, [this] {
        if (m_page == Done)
            finish(true);
        else
            showPage(Page(m_page + 1));
    });
    bottom->addWidget(m_primary);
    root->addWidget(footer);
    return body;
}

void WelcomeWindow::buildStyle(QVBoxLayout* v)
{
    auto* theme = new QHBoxLayout;
    theme->addWidget(new QLabel(TXT("Тема")));
    theme->addSpacing(8);
    theme->addWidget(themeSwitch(m_now.skin != 4)); // у «Стекла» тема одна
    if (m_now.skin == 4)
    {
        theme->addSpacing(8);
        theme->addWidget(textLabel(TXT("У «Стекла» тема одна"), "sub"));
    }
    theme->addStretch(1);
    v->addLayout(theme);

    auto* cards = new CardPicker;
    cards->setMinCardWidth(150);
    cards->setMinimumHeight(1); // иначе прокрутка считает высоту по одной карточке в ряд
    cards->setAspect(780.0 / 360.0);
    const QStringList names = Skin::names();
    for (int i = 0; i < names.size(); ++i)
        cards->addCard(names[i], QPixmap::fromImage(renderPreview(i, m_now.fill, m_now.labels, m_now.theme, qMax(1.0, devicePixelRatioF()))));
    int n = 0;
    for (QAbstractButton* b : cards->findChildren<QAbstractButton*>())
    {
        b->setObjectName(QStringLiteral("style%1").arg(n++));
        b->setAccessibleName(b->text());
    }
    cards->setCurrent(m_now.skin);
    connect(cards, &CardPicker::activated, this, [this](int i) {
        m_now.skin = i;
        QTimer::singleShot(0, this, &WelcomeWindow::rebuild);
    });
    v->addWidget(cards);

    auto* group = new SettingGroup;
    Toggle* labels = toggleRow(group, QStringLiteral("wizard.labels"), TXT("Подписи на плитках"),
                               {}, m_now.labels);
    Toggle* fill = toggleRow(group, QStringLiteral("wizard.fill"), TXT("Заливка плиток"), TXT("Однотонная заливка, цвет берётся из значка"), m_now.fill);
    connect(labels, &QAbstractButton::toggled, this, [this](bool on) {
        m_now.labels = on;
        QTimer::singleShot(0, this, &WelcomeWindow::rebuild);
    });
    connect(fill, &QAbstractButton::toggled, this, [this](bool on) {
        m_now.fill = on;
        QTimer::singleShot(0, this, &WelcomeWindow::rebuild);
    });
    if (m_again)   // первой страницы, где язык выбирают в первый раз, при повторном проходе нет
        group->addRow(SettingInfo{QStringLiteral("wizard.language"), TXT("Язык"), {}, {}, {}})->setControl(languageBox());
    v->addWidget(group);
}

void WelcomeWindow::buildApps(QVBoxLayout* v)
{
    if (m_allApps.isEmpty())
        loadApps();
    v->addWidget(textLabel(m_again ? TXT("Отмеченные добавятся в группу «Избранное». Что уже есть в меню, отмечено серым; убрать можно правым кликом по плитке.")
                                   : TXT("Отмеченные программы появятся плитками в группе «Избранное». Можно ничего не выбирать — меню будет пустым, и вы добавите всё сами."),
                           "sub"));
    auto* tools = new QHBoxLayout;
    auto* filter = new QLineEdit;
    filter->setObjectName("filter");
    filter->setPlaceholderText(TXT("Найти программу…"));
    filter->setAccessibleName(TXT("Найти программу…"));
    auto* popular = button(TXT("Отметить популярные"), "popular");
    connect(popular, &QPushButton::clicked, this, &WelcomeWindow::checkPopular);
    auto* none = button(TXT("Снять все"), "none");
    tools->addWidget(filter, 1);
    tools->addWidget(popular);
    tools->addWidget(none);
    v->addLayout(tools);

    m_list = new QListWidget;
    m_list->setObjectName("apps");
    m_list->setAccessibleName(TXT("Что сразу добавить в меню?"));
    m_list->setItemDelegate(new CheckRowDelegate(36, m_list));
    m_list->setUniformItemSizes(true);
    m_list->setMinimumHeight(150);
    toggleByRow(m_list);
    v->addWidget(m_list, 1);
    auto* count = textLabel({}, "sub");
    v->addWidget(count);
    auto showCount = [this, count] {
        count->setText(m_checked.isEmpty() ? TXT("Ничего не выбрано") : TXT("Выбрано: %1").arg(m_checked.size()));
    };
    fillApps();
    showCount();
    connect(m_list, &QListWidget::itemChanged, this, [this, showCount](QListWidgetItem* it) {
        if (!(it->flags() & Qt::ItemIsEnabled))
            return;
        const QString path = it->data(Qt::UserRole).toString();
        m_checked.removeAll(path);
        if (it->checkState() == Qt::Checked)
            m_checked << path;
        showCount();
        updatePreviewApps();
    });
    connect(none, &QPushButton::clicked, this, [this] {
        for (int i = 0; m_list && i < m_list->count(); ++i)
            if (m_list->item(i)->flags() & Qt::ItemIsEnabled)
                m_list->item(i)->setCheckState(Qt::Unchecked);
    });
    connect(filter, &QLineEdit::textChanged, this, [this](const QString& t) {
        for (int i = 0; m_list && i < m_list->count(); ++i)
            m_list->item(i)->setHidden(!t.isEmpty() && !m_list->item(i)->text().contains(t, Qt::CaseInsensitive));
    });

    auto* group = new SettingGroup;
    Toggle* pins = toggleRow(group, QStringLiteral("wizard.pins"), TXT("Перенести закреплённое из «Пуска» Windows"), {}, m_now.windowsPins);
    connect(pins, &QAbstractButton::toggled, this, [this](bool on) {
        m_now.windowsPins = on;
        updatePreviewApps();
    });
    if (!start11Script().isEmpty())
    {
        Toggle* s11 = toggleRow(group, QStringLiteral("wizard.start11"), TXT("Перенести группы и плитки из Start11"), {}, m_now.start11);
        connect(s11, &QAbstractButton::toggled, this, [this](bool on) { m_now.start11 = on; });
    }
    v->addWidget(group);
}

void WelcomeWindow::buildWidgets(QVBoxLayout* v)
{
    auto* group = new SettingGroup;
    for (const QString& id : Wizard::widgetIds())
    {
        Toggle* t = toggleRow(group, QStringLiteral("wizard.widget.") + id, widgetName(id), widgetHint(id), m_now.widgets.contains(id));
        connect(t, &QAbstractButton::toggled, this, [this, id](bool on) {
            // Порядок всегда как в списке — картинка не переставляет виджеты
            QStringList next;
            for (const QString& w : Wizard::widgetIds())
                if (w == id ? on : m_now.widgets.contains(w))
                    next << w;
            m_now.widgets = next;
            if (m_scene)
                m_scene->set(m_now);
        });
    }
    v->addWidget(group);
    v->addWidget(textLabel(TXT("Отмеченное сразу появляется на картинке. Что не поместится рядом с меню, свернётся в значки над ним."), "sub"));
}

void WelcomeWindow::buildPanel(QVBoxLayout* v)
{
    auto* group = new SettingGroup;
    Toggle* bar = toggleRow(group, QStringLiteral("wizard.taskbar"), TXT("Своя панель задач"),
                            TXT("Программы, часы и значки трея вместо панели Windows"), m_now.taskbar);
    Toggle* win = toggleRow(group, QStringLiteral("wizard.win"), TXT("Открывать клавишей Win"),
                            TXT("Меню Windows останется на Ctrl+Esc"), m_now.winKey);
    Toggle* run = toggleRow(group, QStringLiteral("wizard.autostart"), TXT("Запускать вместе с Windows"), {}, m_now.autostart);
    QLabel* note = textLabel(TXT("Родная панель Windows будет скрыта; при выходе из программы она вернётся."), "sub");
    note->setVisible(m_now.taskbar);

    auto* isles = new QWidget;
    auto* iv = new QVBoxLayout(isles);
    iv->setContentsMargins(0, 4, 0, 0);
    iv->setSpacing(8);
    iv->addWidget(textLabel(TXT("Островки на панели"), "group"));
    auto* flow = new ChipFlow;
    for (const QString& id : Wizard::panelIds())
    {
        const Taskbar::Kind* k = Taskbar::kind(id);
        if (!k || (id == QLatin1String("battery") && !Demo::active() && !hasBattery()))
            continue;
        auto* chip = new QPushButton(k->title, flow);
        chip->setObjectName(QStringLiteral("wizard.isle.") + id);
        chip->setProperty("chip", true);
        chip->setCheckable(true);
        chip->setAutoDefault(false);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setToolTip(k->desc);
        chip->setAccessibleName(TXT("Показывать на панели: %1").arg(k->title));
        chip->setChecked(m_now.panel.contains(id));
        flow->chips << chip;
        connect(chip, &QAbstractButton::toggled, this, [this, id](bool on) {
            QStringList next;
            for (const QString& w : Wizard::panelIds())
                if (w == id ? on : m_now.panel.contains(w))
                    next << w;
            m_now.panel = next;
            if (m_scene)
                m_scene->set(m_now);
        });
    }
    iv->addWidget(flow);
    iv->addWidget(textLabel(TXT("«Пуск» и программы сюда не входят. Другие островки и порядок — в настройках, раздел «Панель задач»."), "sub"));
    isles->setVisible(m_now.taskbar);

    connect(bar, &QAbstractButton::toggled, this, [this, note, isles](bool on) {
        m_now.taskbar = on;
        note->setVisible(on);
        isles->setVisible(on);
        if (m_scene)
            m_scene->set(m_now);
    });
    connect(win, &QAbstractButton::toggled, this, [this](bool on) { m_now.winKey = on; });
    connect(run, &QAbstractButton::toggled, this, [this](bool on) { m_now.autostart = on; });
    v->addWidget(group);
    v->addWidget(note);
    v->addWidget(isles);
}

void WelcomeWindow::buildDone(QVBoxLayout* v)
{
    auto* group = new SettingGroup;
    const std::pair<QString, QString> tips[] = {
        {TXT("Открыть меню"), m_now.winKey ? TXT("Клавиша Win или кнопка «Пуск». Меню Windows — Ctrl+Esc.")
                                           : TXT("Кнопка «Пуск» или значок у часов. Клавиша Win остаётся за Windows.")},
        {TXT("Найти"), TXT("Просто начните печатать: программы, файлы, параметры Windows. Считает и примеры: (12+3)*2.")},
        {TXT("Изменить"), TXT("Правый клик по пустому месту — группы, виджеты, настройки. По плитке — размер, подпись, своя картинка.")},
        {TXT("Вернуть как было"), TXT("Настройки → Запуск и игры: одна кнопка возвращает «Пуск» и панель Windows.")}};
    for (int i = 0; i < int(std::size(tips)); ++i)
        group->addRow(SettingInfo{QStringLiteral("wizard.tip%1").arg(i), tips[i].first, tips[i].second, {}, {}});
    v->addWidget(group);
}

void WelcomeWindow::skipStep()
{
    bool look = false;
    switch (m_page)
    {
    case Style:
        look = m_now.theme != m_was.theme;
        m_now.skin = m_was.skin;
        m_now.theme = m_was.theme;
        m_now.labels = m_was.labels;
        m_now.fill = m_was.fill;
        break;
    case Apps:
        m_checked = m_again ? QStringList() : m_popular;
        m_now.windowsPins = m_was.windowsPins;
        m_now.start11 = m_was.start11;
        break;
    case Widgets: m_now.widgets = m_was.widgets; break;
    case Panel:
        m_now.taskbar = m_was.taskbar;
        m_now.panel = m_was.panel;
        m_now.winKey = m_was.winKey;
        m_now.autostart = m_was.autostart;
        break;
    default: break;
    }
    if (look)
        restyle();
    showPage(Page(m_page + 1));
}

// ---------- программы ----------

void WelcomeWindow::loadApps()
{
    const bool first = m_popular.isEmpty() && m_checked.isEmpty();
    if (Demo::active())
    {
        // Снимки: нейтральный список вместо установленных у человека программ
        m_allApps.clear();
        const std::pair<QString, const char*> demo[] = {
            {TXT("Браузер"), "browser"}, {TXT("Почта"), "mail"}, {TXT("Календарь"), "calendar"}, {TXT("Заметки"), "notes"},
            {TXT("Файлы"), "files"}, {TXT("Дизайн"), "design"}, {TXT("Фото"), "photos"}, {TXT("Видео"), "video"},
            {TXT("Код"), "code"}, {TXT("Музыка"), "music"}, {TXT("Игры"), "games"}, {TXT("Чат"), "chat"}};
        for (const auto& d : demo)
            m_allApps.append({d.first, QStringLiteral("demo:") + QLatin1String(d.second), {}, {}});
    }
    else
        m_allApps = WinShell::allApps();
    std::sort(m_allApps.begin(), m_allApps.end(), [](const Item& a, const Item& b) {
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    // Самое частое, что обычно закрепляют. Ищем по началу названия.
    static const char* fixed[] = {"Google Chrome", "Firefox", "Microsoft Edge", "Opera", "Yandex", "File Explorer", "Telegram",
                                  "Discord", "Spotify", "Steam", "Visual Studio Code", "Notepad", "Calculator", "Settings",
                                  "Adobe Photoshop", "Zoom", "WhatsApp", "VLC", "Microsoft Word", "Microsoft Excel", "Word",
                                  "Excel", "Epic Games Launcher", "Figma", "OBS Studio"};
    QStringList names{TXT("Яндекс"), TXT("Проводник"), TXT("Блокнот"), TXT("Калькулятор"), TXT("Параметры"), TXT("Браузер"),
                      TXT("Почта"), TXT("Календарь"), TXT("Фото"), TXT("Музыка"), TXT("Чат")};
    for (const char* n : fixed)
        names << QLatin1String(n);
    m_popular.clear();
    m_pinned.clear();
    const QList<Layout> layouts = Demo::active() ? QList<Layout>() : Config::instance().layouts();
    for (const Item& a : std::as_const(m_allApps))
    {
        if (Wizard::isPinned(layouts, a))
        {
            m_pinned << a.path;
            continue;
        }
        // «Steam Support Center», «… Uninstall» — спутники программы, а не она сама
        static const QRegularExpression side(QStringLiteral("support|uninstall|help|website|readme|удал|справк|поддержк"), QRegularExpression::CaseInsensitiveOption);
        if (side.match(a.name).hasMatch())
            continue;
        for (const QString& n : std::as_const(names))
            if (a.name.startsWith(n, Qt::CaseInsensitive))
            {
                m_popular << a.path;
                break;
            }
    }
    if (first && !m_again)
        m_checked = m_popular;
    // Отмеченное заранее — первыми: иначе среди сотни программ его не видно
    if (!m_again)
        std::stable_partition(m_allApps.begin(), m_allApps.end(), [this](const Item& a) { return m_popular.contains(a.path); });
}

void WelcomeWindow::fillApps()
{
    const QSignalBlocker block(m_list);
    for (const Item& a : std::as_const(m_allApps))
    {
        const bool pinned = m_pinned.contains(a.path);
        auto* it = new QListWidgetItem(a.name, m_list);
        it->setFlags(pinned ? Qt::ItemIsUserCheckable : it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(pinned || m_checked.contains(a.path) ? Qt::Checked : Qt::Unchecked);
        it->setData(Qt::UserRole, a.path);
        it->setIcon(m_icons.value(a.path));
    }
    // Значки — порциями, чтобы окно отвечало сразу
    m_iconNext = 0;
    QTimer::singleShot(0, this, &WelcomeWindow::loadSomeIcons);
}

void WelcomeWindow::loadSomeIcons()
{
    if (!m_list)
        return;
    for (int loaded = 0; m_iconNext < m_list->count() && loaded < 8; ++m_iconNext)
    {
        QListWidgetItem* it = m_list->item(m_iconNext);
        const QString path = it->data(Qt::UserRole).toString();
        if (m_icons.contains(path))
        {
            const QSignalBlocker block(m_list); // значок уже взяли для картинки
            it->setIcon(m_icons.value(path));
            continue;
        }
        ++loaded;
        const QPixmap pm = Demo::active() ? QPixmap::fromImage(Demo::icon(path, 48)) : WinShell::loadIcon(path, 48);
        m_icons.insert(path, pm.isNull() ? QIcon() : QIcon(pm));
        const QSignalBlocker block(m_list);
        it->setIcon(m_icons.value(path));
        m_list->viewport()->update();
    }
    if (m_iconNext < m_list->count())
        QTimer::singleShot(0, this, &WelcomeWindow::loadSomeIcons);
}

void WelcomeWindow::checkPopular()
{
    for (int i = 0; m_list && i < m_list->count(); ++i)
        if (m_popular.contains(m_list->item(i)->data(Qt::UserRole).toString()))
            m_list->item(i)->setCheckState(Qt::Checked);
}

QList<Item> WelcomeWindow::chosenApps() const
{
    QList<Item> out;
    for (const Item& a : m_allApps)
        if (m_checked.contains(a.path))
            out << a;
    return out;
}

void WelcomeWindow::updatePreviewApps()
{
    if (!m_scene)
        return;
    // При повторном проходе меню уже полно плиток: пока ничего не отметили, пустое рисовать нельзя
    if (m_page < Apps || (m_again && m_checked.isEmpty()))
        return m_scene->setApps({});
    PreviewApps own{chosenApps(), {}, m_now.windowsPins};
    for (int i = 0; i < qMin(8, int(own.apps.size())); ++i)
    {
        const QString& path = own.apps[i].path;
        if (!m_icons.contains(path))
        {
            const QPixmap pm = Demo::active() ? QPixmap::fromImage(Demo::icon(path, 48)) : WinShell::loadIcon(path, 48);
            m_icons.insert(path, pm.isNull() ? QIcon() : QIcon(pm));
        }
        own.icons.insert(path, m_icons.value(path));
    }
    m_scene->setApps(own);
}

// ---------- запись: только отсюда ----------

void WelcomeWindow::giveBack()
{
    if (m_saved)
        return;
    m_saved = true;
    {
        const FileLock lock;
        Settings& s = Settings::get();
        s.load();
        Wizard::giveBack(s);
        s.theme = m_now.theme;
        s.language = m_now.language;
        s.lastSeenVersion = Updater::currentVersion();
        s.save();
        s.apply();
    }
    signalEvent(L"Local\\StartMenu.App.MenuReload");
    signalEvent(L"Local\\StartMenu.App.HostReload");
    signalEvent(L"Local\\StartMenu.App.TaskbarReload");
    signalEvent(L"Local\\StartMenu.App.SettingsReload");
    close();
}

void WelcomeWindow::finish(bool openMenu)
{
    if (m_saved)
        return;
    m_saved = true;

    // Первый запуск и список программ не открывали — берём популярные
    const bool appsUnseen = !m_again && m_popular.isEmpty() && m_checked.isEmpty();
    if (appsUnseen)
        loadApps();

    if (!m_again || !(m_now == m_was))
    {
        const FileLock lock;
        Settings& s = Settings::get();
        s.load();
        Wizard::apply(s, m_was, m_now, m_again);
        if (!m_again)
            s.width = Wizard::menuWidth(m_now.widgets, s.width, QGuiApplication::primaryScreen()->availableGeometry().width());
        if (!m_again)
            s.lastSeenVersion = Updater::currentVersion(); // свежая установка: карточку «Что нового» не показываем
        s.save();
        s.apply();
    }
    if (m_now.autostart != m_was.autostart)
    {
        QSettings reg(kRunKey, QSettings::NativeFormat);
        if (m_now.autostart)
            reg.setValue("StartMenu", QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
        else
            reg.remove("StartMenu");
    }

    // Группы из Start11 — тем же скриптом, что в папке tools
    const QString script = start11Script();
    if (m_now.start11 && !script.isEmpty())
    {
        QProcess ps;
        ps.start(QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"),
                                                    QStringLiteral("Bypass"), QStringLiteral("-File"),
                                                    QDir::toNativeSeparators(script)});
        ps.waitForFinished(30000);
    }

    QList<Item> apps = chosenApps();
    if (m_now.windowsPins || !apps.isEmpty())
    {
        const FileLock lock;
        Config& c = Config::instance();
        c.load();
        int pins = 0;
        if (m_now.windowsPins)
        {
            QApplication::setOverrideCursor(Qt::WaitCursor); // экспорт закреплений Windows — пара секунд
            pins = PinSync::importWindowsPins();
            QApplication::restoreOverrideCursor();
        }
        // Списка человек не видел, а закреплённое приехало — популярные сверху не добавляем
        if (appsUnseen && pins > 0)
            apps.clear();
        Wizard::addFavorites(c.layouts(), c.activeLayout(), apps, TXT("Избранное"));
        c.normalize();
        c.save();
    }

    // Сообщить меню, трею и открытым настройкам
    signalEvent(L"Local\\StartMenu.App.MenuReload");
    signalEvent(L"Local\\StartMenu.App.HostReload");
    signalEvent(L"Local\\StartMenu.App.SettingsReload");
    if (openMenu)
    {
        if (HANDLE m = PlayBox::active() ? nullptr : OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\StartMenu.App.Menu"))
        {
            CloseHandle(m);
            signalEvent(L"Local\\StartMenu.App.Show"); // меню наготове — просто показать
        }
        else
            WinShell::startSelf(QStringLiteral("--menu"));
    }
    close();
}

void WelcomeWindow::saveShots(const QString& dir, QSize size)
{
    QDir().mkpath(dir);
    setAttribute(Qt::WA_DontShowOnScreen);
    resize(size);
    show();
    for (int i = m_again ? Style : Start; i <= Done; ++i)
    {
        m_fromStart = !m_again;
        showPage(Page(i));
        QElapsedTimer t;
        t.start();
        do
            QCoreApplication::processEvents();
        while (t.elapsed() < 300);
        resize(size);
        grab().save(dir + (i == Start ? QStringLiteral("/welcome0.png") : QStringLiteral("/welcome%1.png").arg(i)));
    }
}
