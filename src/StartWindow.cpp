#include "StartWindow.h"
#include "LookFade.h"
#include "WidgetCatalog.h"
#include "Ask.h"
#include "Flyout.h"
#include "widgets/WidgetOptions.h"
#include "SearchRequest.h"
#include "StartWindowGhost.h"
#include "StartWindowLayer.h"
#include "Glide.h"
#include "FoldTiles.h"
#include "Lang.h"
#include "AppList.h"
#include "SearchDetails.h"
#include "IconCache.h"
#include "ClipboardStore.h"
#include "ClipboardView.h"
#include "Demo.h"
#include "DeskLayer.h"
#include "FileSearch.h"
#include "MediaPlayer.h"
#include "PaperTint.h"
#include "SoundPopup.h"
#include "SystemStats.h"
#include "PanelSources.h"
#include "PlayerWindow.h"
#include "RecentQueries.h"
#include "RecentRow.h"
#include "SearchExtras.h"
#include "SearchWords.h"
#include "OpenWindows.h"
#include "Commands.h"
#include "PanelScreen.h"
#include "Settings.h"
#include <cmath>
#include "Skin.h"
#include "Shell.h"
#include "Sidebar.h"
#include "Theme.h"
#include "Updater.h"
#include "WhatsNew.h"
#include "Workspace.h"
#include "LiquidGlass.h"
#include "LiveRim.h"
#include "widgets/WidgetBase.h"
#include "WidgetSnap.h"
#include "widgets/WidgetRegistry.h"
#include "widgets/ClipboardWidget.h"
#include "widgets/PlayerWidget.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

namespace
{
// Идёт снимок фона под меню: окна меню и виджетов намеренно невидимы, чужие таймеры не должны их «проявлять»
bool g_grabbingBackdrop = false;
}

#include <QAbstractButton>
#include <QApplication>
#include <QCursor>
#include <QFile>
#include <QGuiApplication>
#include <QDrag>
#include <QJsonDocument>
#include <QJsonObject>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QJsonArray>
#include <QKeyEvent>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <thread>
#include <QMimeData>
#include <QMouseEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QCloseEvent>
#include <QLineEdit>
#include <QContextMenuEvent>
#include <QWheelEvent>
#include <QHelpEvent>
#include <QToolTip>
#include <QScreen>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QLabel>
#include <QWidgetAction>
#include <QVariantAnimation>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#undef small // rpcndr.h объявляет макрос small — мешает обычным именам переменных
#include <powrprof.h>
#include <psapi.h>
#endif

namespace
{
    // Размытие по прямоугольнику в одну сторону (скользящая сумма) — быстро при любом радиусе.
    void boxBlurLine(QRgb* line, int count, int stride, int r, QList<QRgb>& tmp)
    {
        tmp.resize(count);
        for (int i = 0; i < count; ++i)
            tmp[i] = line[i * stride];
        int sa = 0, sr = 0, sg = 0, sb = 0;
        const int window = 2 * r + 1;
        auto at = [&](int i) { return tmp[std::clamp(i, 0, count - 1)]; };
        for (int i = -r; i <= r; ++i)
        {
            const QRgb c = at(i);
            sa += qAlpha(c); sr += qRed(c); sg += qGreen(c); sb += qBlue(c);
        }
        for (int i = 0; i < count; ++i)
        {
            line[i * stride] = qRgba(sr / window, sg / window, sb / window, sa / window);
            const QRgb out = at(i - r), in = at(i + r + 1);
            sa += qAlpha(in) - qAlpha(out); sr += qRed(in) - qRed(out);
            sg += qGreen(in) - qGreen(out); sb += qBlue(in) - qBlue(out);
        }
    }

    // Матовое стекло своими силами: уменьшаем снимок в 4 раза, три прохода box blur
    // (в сумме почти гаусс) и растягиваем обратно — мягко и быстро.
    QImage frostedGlassImpl(const QImage& src, int radius)
    {
        if (src.isNull() || radius <= 0)
            return src;
        const int factor = 4;
        QImage small = src.scaled(qMax(1, src.width() / factor), qMax(1, src.height() / factor), Qt::IgnoreAspectRatio,
                                  Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const int r = qMax(1, radius / factor);
        QList<QRgb> tmp;
        for (int pass = 0; pass < 3; ++pass)
        {
            for (int y = 0; y < small.height(); ++y)
                boxBlurLine(reinterpret_cast<QRgb*>(small.scanLine(y)), small.width(), 1, r, tmp);
            auto* bits = reinterpret_cast<QRgb*>(small.bits());
            const int stride = int(small.bytesPerLine() / 4);
            for (int x = 0; x < small.width(); ++x)
                boxBlurLine(bits + x, small.height(), stride, r, tmp);
        }
        return small.scaled(src.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
}

// Окошки панели (календарь, звук…) ещё гаснут, когда открывается меню, и отпечатались бы в его стекле. Гаснущие прячем
// сразу; true — есть и незакрытые: они уйдут чуть позже, и фон надо переснять
static bool clearPanelFlyouts()
{
    bool stay = false, hidden = false;
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, nullptr, L"StartMenu Flyout")) != nullptr;)
    {
        if (!IsWindowVisible(h))
            continue;
        if (GetPropW(h, L"StartMenu.Closing") && !IsHungAppWindow(h))
        {
            ShowWindow(h, SW_HIDE);
            hidden = true;
        }
        else
            stay = true;
    }
    if (hidden)
        DwmFlush();
    return stay;
}

QImage frostedGlass(const QImage& src, int radius)
{
    return frostedGlassImpl(src, radius);
}

// Кнопка справа вверху: «Все приложения ›», а внутри списка «‹ Плитки». Тесно — только значок с подсказкой
class AllAppsButton : public QAbstractButton
{
public:
    explicit AllAppsButton(QWidget* parent) : QAbstractButton(parent)
    {
        setFocusPolicy(Qt::NoFocus);   // клавиши остаются у меню
        setCursor(Qt::PointingHandCursor);
    }

    bool back() const { return m_back; }
    int fullWidth(bool back) const { return QFontMetrics(textFont()).horizontalAdvance(label(back)) + 42; }

    void setState(bool back, bool iconOnly)
    {
        m_back = back;
        m_iconOnly = iconOnly;
        setText(label(back));
        setAccessibleName(label(back));
        setToolTip(iconOnly ? label(back) : QString());
        update();
    }

protected:
    void enterEvent(QEnterEvent* e) override
    {
        m_fade.set(0);
        QAbstractButton::enterEvent(e);
    }
    void leaveEvent(QEvent* e) override
    {
        m_fade.set(HoverFade::None);
        QAbstractButton::leaveEvent(e);
    }
    void hideEvent(QHideEvent* e) override
    {
        m_fade.clear();
        QAbstractButton::hideEvent(e);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor text = Theme::TextColor.color();
        const qreal hot = m_fade.at(0);
        QColor fill = text, edge = text;
        fill.setAlphaF(float(isDown() ? 0.14 : 0.05 + 0.05 * hot));
        edge.setAlphaF(0.09f);
        p.setPen(QPen(edge, 1));
        p.setBrush(fill);
        const qreal rad = qMin(Theme::TileRadius + 1, 8);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
        p.setPen(QPen(text, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const qreal cy = height() / 2.0;
        const auto chevron = [&](qreal x, int dir) {   // dir: 1 — вправо, -1 — влево
            p.drawPolyline(QPolygonF{QPointF(x - 2 * dir, cy - 4), QPointF(x + 2 * dir, cy), QPointF(x - 2 * dir, cy + 4)});
        };
        if (m_iconOnly)
        {
            if (m_back)
                chevron(width() / 2.0, -1);
            else
                for (int i = -1; i <= 1; ++i)   // три строки списка
                {
                    const qreal y = cy + i * 5;
                    p.drawPoint(QPointF(width() / 2.0 - 7, y));
                    p.drawLine(QPointF(width() / 2.0 - 3, y), QPointF(width() / 2.0 + 7, y));
                }
            return;
        }
        chevron(m_back ? 16 : width() - 16, m_back ? -1 : 1);
        p.setFont(textFont());
        p.setPen(text);
        p.drawText(rect().adjusted(m_back ? 27 : 15, 0, m_back ? -15 : -27, 0), Qt::AlignCenter, this->text());
    }

private:
    static QString label(bool back) { return back ? TXT("Плитки") : TXT("Все программы"); }
    static QFont textFont()
    {
        QFont f = Skin::current().font(Skin::Font::ListRow);
        f.setPixelSize(Theme::Scale::FontBody);
        return f;
    }

    bool m_back = false;
    bool m_iconOnly = false;
    HoverFade m_fade{this, [this](int) { update(); }};
};

StartWindow::StartWindow(bool preview, bool persistent)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), m_preview(preview), m_persistent(persistent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);              // чтобы курсор менялся над краями окна
    qApp->installEventFilter(this);      // края перехватываем раньше дочерних виджетов

    m_icons = new IconCache(this);
    m_sidebar = new Sidebar(this);
    m_sidebar->setIcons(m_icons);
    m_workspace = new Workspace(m_icons, this);
    m_workspace->widgetMenuTop = [this](QMenu& m, const QString& id) { WidgetOptions::addTop(m, m_widgets.value(id)); };
    m_list = new AppList(m_icons, this);
    m_list->hide();
    m_details = new SearchDetails(m_icons, this);
    m_details->hide();
    connect(m_details, &SearchDetails::keysChanged, this, [this] { update(); });
    connect(RecentProjects::notifier(), &RecentProjects::Notifier::changed, this, &StartWindow::projectsChanged);
    m_clip = new ClipboardView(this);
    m_clip->hide();
    m_allApps = new AllAppsButton(this);
    m_allApps->hide();
    connect(m_allApps, &QAbstractButton::clicked, this, [this] {
        m_query.clear();
        setView(m_allApps->back() ? View::Tiles : View::AllApps);
    });
    connect(m_workspace, &Workspace::recentRowRequested, this, &StartWindow::setRecentRow);
    connect(m_clip, &ClipboardView::busyChanged, this, &StartWindow::setBusy);
    connect(m_clip, &ClipboardView::pasteRequested, this, &StartWindow::pasteFromHistory);
    // Монитор системы: замер раз в секунду, только пока меню на экране
    if (Settings::get().systemMonitor)
        m_stats = std::make_unique<SystemStats>(); // счётчики подключаются в фоне, пока меню готовится
    // Расписание темы: пока меню видно, раз в 30 с проверяем время — и тема меняется на глазах, плавно
    m_themeTimer = new QTimer(this);
    m_themeTimer->setInterval(30000);
    connect(m_themeTimer, &QTimer::timeout, this, [this] {
        if (Settings::get().theme == 3 && Settings::get().wantsLight() != Theme::lightTheme())
            reloadSettings();
    });
    m_statsTimer = new QTimer(this);
    m_statsTimer->setInterval(1000);
    connect(m_statsTimer, &QTimer::timeout, this, &StartWindow::sampleStats);
    // Мини-плеер справа от поиска: виден, только когда в Windows что-то играет.
    m_playerWin = new PlayerWindow(this);
    m_media = new MediaPlayer(this);
    m_media->setWindowShown(false); // окно ещё не на экране (у «наготове» — до первого Win)
    connect(m_media, &MediaPlayer::availabilityChanged, this, [this] { layoutChildren(); });
    connect(m_media, &MediaPlayer::busyChanged, this, &StartWindow::setBusy);

    auto close = [this] {
        if (Settings::get().closeOnLaunch && !m_preview)
        {
            logClose(QStringLiteral("запуск"));
            this->close();
        }
    };
    // Раньше закрытия: оно стирает текст поиска
    connect(m_list, &AppList::launched, this, &StartWindow::rememberQuery);
    connect(m_details, &SearchDetails::launched, this, &StartWindow::rememberQuery);
    connect(m_list, &AppList::menuCommand, this, &StartWindow::rememberQuery);
    connect(m_details, &SearchDetails::menuCommand, this, &StartWindow::rememberQuery);
    connect(m_workspace, &Workspace::launched, this, close);
    connect(m_list, &AppList::launched, this, close);
    connect(m_details, &SearchDetails::launched, this, close);
    connect(m_list, &AppList::menuCommand, this, &StartWindow::runMenuCommand);
    connect(m_details, &SearchDetails::menuCommand, this, &StartWindow::runMenuCommand);
    connect(m_sidebar, &Sidebar::launched, this, close);
    // Файла программы нет — меню остаётся, внизу «Не нашёл программу»
    const auto missing = [this](const QString& name) {
        for (const FileSearch::Hit& h : std::as_const(m_docs))
            if (h.name == name)
            {
                m_workspace->showNotice(TXT("Не нашёл файл «%1»").arg(name));
                return;
            }
        m_workspace->showNotFound(name);
    };
    connect(m_list, &AppList::notFound, this, missing);
    connect(m_details, &SearchDetails::notFound, this, missing);
    connect(m_sidebar, &Sidebar::notFound, m_workspace, &Workspace::showNotFound);
    // Закрепляет рабочая область: заодно гасит старое «Вернуть» и говорит, куда попало
    connect(m_list, &AppList::pinRequested, m_workspace, &Workspace::pinItem);
    connect(m_list, &AppList::hideRequested, this, &StartWindow::setAppHidden);
    connect(m_details, &SearchDetails::pinRequested, m_workspace, [this](const Item& it) { m_workspace->pinItem(it, -3); });
    // Открыли настройки — меню всегда уходит (кроме режима предпросмотра из самих настроек):
    // настройки не путаются с открытым меню, а посмотреть результат можно кнопкой «Открыть предпросмотр».
    auto closeForSettings = [this] {
        if (!m_preview)
        {
            logClose(QStringLiteral("открыты настройки"));
            this->close();
        }
    };
    connect(m_workspace, &Workspace::settingsOpened, this, closeForSettings);
    // Солнце/луна на боковой панели: клик — сразу другая тема (плавно), правый клик — режим
    auto setThemeMode = [this](int mode) {
        Settings::get().load();
        Settings::get().theme = mode;
        Settings::get().save();
        reloadSettings();
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
        {
            SetEvent(ev); // открытое окно настроек обновит выбор темы
            CloseHandle(ev);
        }
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.TaskbarReload"))
        {
            SetEvent(ev); // панель задач перечитает настройки и плавно сменит тему следом (если не задана своя)
            CloseHandle(ev);
        }
    };
    connect(m_sidebar, &Sidebar::themeToggleRequested, this, [this, setThemeMode] { setThemeMode(Theme::lightTheme() ? 0 : 1); });
    connect(m_sidebar, &Sidebar::themeModeRequested, this, setThemeMode);
    connect(m_sidebar, &Sidebar::settingsOpened, this, closeForSettings);
    connect(m_workspace, &Workspace::busyChanged, this, &StartWindow::setBusy);
    connect(m_workspace, &Workspace::backgroundTuned, this, [this](bool blur) { tuneBackground(blur); });
    setupDocking();
    connect(m_list, &AppList::busyChanged, this, &StartWindow::setBusy);
    connect(m_list, &AppList::selectionChanged, this, [this](int item) {
        if (m_view != View::Search)
            return;
        if (m_scope != 0 && !m_filesView)
            m_scope = SearchExtras::scopeOfItem(m_found, item);   // стрелками ушли в другую область — подсветка идёт следом
        update(m_searchRect.right(), 0, width(), m_searchRect.bottom() + 8);
        updateDetails();
    });
    connect(m_sidebar, &Sidebar::busyChanged, this, &StartWindow::setBusy);
    connect(m_sidebar, &Sidebar::updateRequested, this, &StartWindow::showUpdateCard);
    connect(m_sidebar, &Sidebar::tilesRequested, this, [this] {
        m_query.clear();
        setView(View::Tiles);
    });
    connect(m_workspace, &Workspace::allAppsRequested, this, [this] {
        m_query.clear();
        setView(View::AllApps);
    });
    connect(m_sidebar, &Sidebar::allAppsRequested, this, [this] {
        m_query.clear();
        setView(View::AllApps);
    });
    connect(m_sidebar, &Sidebar::powerRequested, this, &StartWindow::powerMenu);
    connect(m_sidebar, &Sidebar::clipboardRequested, this, [this] {
        m_query.clear();
        setView(m_view == View::Clipboard ? View::Tiles : View::Clipboard);
    });
    connect(m_sidebar, &Sidebar::soundRequested, this, [this](const QPoint& pos) {
        auto* popup = new SoundPopup(this);
        setBusy(true); // всплывающее окно забирает фокус — меню не должно от этого закрыться
        connect(popup, &SoundPopup::closed, this, [this] {
            setBusy(false);
            m_sidebar->relayout(); // значок звука (выключен/включён)
            m_sidebar->update();
        });
        popup->popupAt(pos);
    });
    connect(m_list, &AppList::dragRequested, this, &StartWindow::startDragToTiles);
    connect(m_workspace, &Workspace::layersRestored, this, [this] {
        layoutChildren();
        update();
    });
    connect(m_workspace, &Workspace::undoChanged, this, [this] {
        if (!m_workspace->toastShown())
        {
            m_toastHot = false;
            m_toastRect = m_toastBtn = QRect();
        }
        update(toastStrip());
        if (foldPlace() == FoldLayout::Status && !m_tiles.isEmpty())
            syncWidgets();   // тост встаёт в ту же строку: кнопки свёрнутых виджетов уступают место
    });
    connect(m_workspace, &Workspace::hoverInfo, this, [this](const QString& name, const QString& path, const QString& location) {
        m_statusName = name;
        m_statusPath = path;
        m_statusLocation = location;
        if (const int sh = statusHeight(); sh > 0 && Settings::get().statusTip)
            update(0, height() - sh, width(), sh);
    });


    applyStyle();

    // Мигающий курсор в поле поиска (только пока что-то набрано).
    m_caretTimer = new QTimer(this);
    m_caretTimer->setInterval(530);
    connect(m_caretTimer, &QTimer::timeout, this, [this] {
        m_caretOn = !m_caretOn;
        update(m_searchRect.adjusted(-4, -4, 4, 4));
    });

    // Подстраховка к WindowDeactivate: раз в 250 мс проверяем, у кого фокус.
    m_focusTimer = new QTimer(this);
    m_focusTimer->setInterval(250);
    connect(m_focusTimer, &QTimer::timeout, this, &StartWindow::checkFocus);
    refreshRecent();
}

StartWindow::~StartWindow() = default; // здесь, где SystemStats уже известен целиком

QString StartWindow::menuCss()
{
    return QStringLiteral(R"(
        QMenu { background: %1; color: %2; border: 1px solid %5; border-radius: 8px; padding: 5px; }
        QMenu::item { padding: 7px 22px; border-radius: 5px; }
        QMenu::item:selected { background: %3; }
        QMenu::separator { height: 1px; background: %6; margin: 4px 8px; }
        QMenu::indicator { width: 12px; height: 12px; left: 6px; }
        QToolTip { background: %4; color: %7; border: 1px solid %3; padding: 5px 8px; font-size: 12px; }
    )")
                      .arg(Theme::Rgba::from(Theme::MenuBg.color(), 150).css(), Theme::TextColor.css(), Theme::TilePressed.css(),
                           Theme::Rgba::from(Theme::MenuBg.color(), 255).css(),
                           // Рамка и разделители — от цвета текста: белые в светлой теме пропадали
                           Theme::Rgba::from(Theme::TextColor.color(), 30).css(), Theme::Rgba::from(Theme::TextColor.color(), 25).css(),
                           Theme::Rgba::from(Theme::textOn(Theme::MenuBg.color()), 255).css());
}

void StartWindow::applyStyle()
{
    // Контекстные меню наследуют этот стиль. setStyleSheet заново оформляет все дочерние виджеты (заметная
    // пауза на каждом показе «наготове») — поэтому применяем только изменившийся.
    const QString css = menuCss();
    if (css != styleSheet())
        setStyleSheet(css);
}

// Рабочая область для меню: у плавающей панели (без резерва места) Windows её не вычитает, поэтому
// сами оставляем место под островами (высота окна панели 56 − 6 прозрачных сверху).
// Монитор экрана и стоит ли на нём наша панель
static quintptr monitorOf(const QScreen* screen)
{
    const auto* n = screen ? screen->nativeInterface<QNativeInterface::QWindowsScreen>() : nullptr;
    return n ? reinterpret_cast<quintptr>(n->handle()) : 0;
}

static bool panelOnScreen(const QScreen* screen)
{
    if (!Settings::get().taskbarEnabled)
        return false;
    return screen == QGuiApplication::primaryScreen() || (Settings::get().taskbarScreens != 0 && PanelScreen::panelOn(monitorOf(screen)) != 0);
}

QRect StartWindow::menuArea(const QScreen* screen)
{
    if (!s_testArea.isNull())
        return s_testArea;
    QRect r = screen->availableGeometry();
    // Qt в «спящем» процессе меню может не знать, что панель уже зарезервировала место — спрашиваем Windows напрямую
    if (screen == QGuiApplication::primaryScreen())
    {
        RECT wa{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0))
        {
            const qreal d = screen->devicePixelRatio();
            const int bottom = qRound(wa.bottom / d) - 1;
            if (bottom < r.bottom())
                r.setBottom(bottom);
            r.setTop(qMax(r.top(), qRound(wa.top / d)));
            r.setLeft(qMax(r.left(), qRound(wa.left / d)));
            r.setRight(qMin(r.right(), qRound(wa.right / d) - 1));
        }
    }
    else if (MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(reinterpret_cast<HMONITOR>(monitorOf(screen)), &mi))
    {
        // Другой монитор: Windows считает от угла монитора в пикселях, Qt — в своих единицах
        const qreal d = screen->devicePixelRatio();
        const QRect g = screen->geometry();
        r = QRect(QPoint(g.left() + qRound((mi.rcWork.left - mi.rcMonitor.left) / d), g.top() + qRound((mi.rcWork.top - mi.rcMonitor.top) / d)),
                  QPoint(g.right() - qRound((mi.rcMonitor.right - mi.rcWork.right) / d), g.bottom() - qRound((mi.rcMonitor.bottom - mi.rcWork.bottom) / d)));
    }
    const Settings& st = Settings::get();
    const bool ours = panelOnScreen(screen);
    if (ours && !st.taskbarReserves())
        st.panelLeft() ? r.setLeft(r.left() + st.panelThick()) : st.panelRight() ? r.setRight(r.right() - st.panelThick()) : st.panelTop() ? r.setTop(r.top() + 50) : r.setBottom(r.bottom() - 50);
    // Место зарезервировано, но Проводник мог его забыть (перезапуск): под панель не заходим всё равно
    if (ours && st.taskbarReserves())
    {
        const QRect g = screen->geometry();
        st.panelLeft()    ? r.setLeft(qMax(r.left(), g.left() + st.panelThick()))
        : st.panelRight() ? r.setRight(qMin(r.right(), g.right() - st.panelThick()))
        : st.panelTop()   ? r.setTop(qMax(r.top(), g.top() + 50))
                          : r.setBottom(qMin(r.bottom(), g.bottom() - 50));
    }
    return r;
}

// Меню поднимается строго снизу вверх, где бы ни был курсор: сдвиг вбок к «Пуску» владелец видел как выезд слева (23.12.2026)
QPoint StartWindow::growOffset(const QRect& geo, int slide)
{
    return Settings::get().panelOut() * (slide > 0 ? slide : qRound(geo.height() * 0.02)); // панель сверху — сверху вниз, сбоку — вбок от неё
}

QRect StartWindow::targetGeometry(QScreen* on) const
{
    QScreen* screen = on ? on : QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect r = menuArea(screen);
    const int w = qMin(m_bar ? 640 : Theme::WindowWidth, r.width() - 2 * Theme::BottomGap);
    const int h = qMin(m_bar ? barHeight() : Theme::WindowHeight, r.height() - 2 * Theme::BottomGap);
    int x = r.left() + Theme::BottomGap;
    if (Settings::get().position != Settings::Position::Left)
    {
        x = TaskbarAxis::menuLeft(r.left(), r.width(), w, 0, Theme::BottomGap); // ровно по центру экрана
        // Над «Пуском» — только по выбору в настройках и если наша панель на этом же экране
        if (Settings::get().position == Settings::Position::StartButton && panelOnScreen(screen))
        {
            const HWND bar = reinterpret_cast<HWND>(PanelScreen::panelOn(monitorOf(screen)));
            const int axis = bar && IsWindowVisible(bar) ? static_cast<int>(reinterpret_cast<qintptr>(GetPropW(bar, TaskbarAxis::PropName))) : 0;
            if (axis > 0)
                x = TaskbarAxis::menuLeft(r.left(), r.width(), w, axis, Theme::BottomGap);
        }
    }
    if (Settings::get().panelSide()) // панель столбиком: всегда рядом с ней, «Пуск» — внизу
        x = Settings::get().panelLeft() ? r.left() + Theme::BottomGap : r.right() + 1 - w - Theme::BottomGap;
    const bool hang = Settings::get().panelHangs();
    const int y = hang ? r.top() + Theme::BottomGap : r.bottom() + 1 - h - Theme::BottomGap;
    if (m_bar)
        return m_testHome.isNull() ? QRect(x, y, w, h)
                                   : QRect(m_testHome.center().x() - w / 2, m_testHome.bottom() + 1 - h, w, h);
    const QRect base = m_testHome.isNull() ? QRect(x, y, w, h) : m_testHome;
    return FoldLayout::menuWithRow(base, r, m_foldRowsNow, foldPlace() == FoldLayout::Below, Theme::BottomGap, hang && m_testHome.isNull());
}

bool& StartWindow::grabbing()
{
    return g_grabbingBackdrop;
}

void StartWindow::grabBackdrop(const QRect& geo)
{
    m_backdrop = {};
    if (!Settings::get().usesShot())
        return;
    QScreen* screen = QGuiApplication::screenAt(geo.center());
    if (!screen)
        return;
    // Снимок экрана под будущим окном (самого окна в этот момент на экране нет), потом размываем.
    const QRect sg = screen->geometry();
    // Жидкому стеклу нужен фон и вокруг окна: кромка показывает то, что за краем
    const bool liquid = Settings::get().effect == Settings::Effect::Liquid;
    const int m = liquid ? LiquidGlassMargin : 0;
    const QRect shotRect = geo.adjusted(-m, -m, m, m).intersected(sg);
    const QPixmap shot = screen->grabWindow(0, shotRect.x() - sg.x(), shotRect.y() - sg.y(), shotRect.width(), shotRect.height());
    const qreal dpr = shot.devicePixelRatio();
    const QImage sharp = shot.toImage();
    m_backdrop = frostedGlassImpl(sharp, qRound(Settings::get().blurRadius * dpr));
    if (liquid)
    {
        const QRect inner(qRound((geo.x() - shotRect.x()) * dpr), qRound((geo.y() - shotRect.y()) * dpr), qRound(geo.width() * dpr),
                          qRound(geo.height() * dpr));
        m_backdrop = liquidGlass(m_backdrop, sharp, inner, Theme::Radius, dpr, Theme::Light, Settings::get().glassStrength / 100.f, Settings::get().filmStrength(), Settings::get().glassFilmAll);
    }
}

int StartWindow::barHeight() const
{
    const int field = Skin::current().searchFieldHeight() + 2 * BarPad;
    if (m_view == View::Search)
        return 480;
    const int queries = m_queries && Settings::get().recentQueries ? m_queries->fullHeight() : 0;
    return field + (queries ? queries + BarPad : 0);
}

// Полю поиска нужны два снимка: пока оно на экране, под собой уже не снять
void StartWindow::grabHome(const QRect& geo)
{
    grabBackdrop(geo);
    m_barShort = m_barTall = {};
    if (!m_bar || m_backdrop.isNull())
        return;
    const View now = m_view;
    const QImage own = m_backdrop;
    const bool tall = now == View::Search;
    m_view = tall ? View::Tiles : View::Search;
    const int other = Settings::get().panelHangs() ? barHeight() : qMin(barHeight(), geo.bottom() + 1 - (QGuiApplication::screenAt(geo.center()) ? menuArea(QGuiApplication::screenAt(geo.center())).top() : 0));
    m_view = now;
    grabBackdrop(QRect(geo.x(), Settings::get().panelHangs() ? geo.y() : geo.bottom() + 1 - other, geo.width(), other));
    (tall ? m_barShort : m_barTall) = m_backdrop;
    (tall ? m_barTall : m_barShort) = own;
    m_backdrop = own;
}

void StartWindow::fitBar()
{
    if (!m_bar)
        return;
    const QRect was = m_home.isNull() ? geometry() : m_home;
    const QRect area = menuArea(screen() ? screen() : QGuiApplication::primaryScreen());
    const bool hang = Settings::get().panelHangs();
    const int h = qMin(barHeight(), hang ? area.bottom() + 1 - was.y() : was.bottom() + 1 - qMax(0, area.top()));
    if (h == was.height() && size() == was.size())
        return layoutChildren();
    m_home = QRect(was.x(), hang ? was.y() : was.bottom() + 1 - h, was.width(), h);
    if (const QImage& back = m_view == View::Search ? m_barTall : m_barShort; !back.isNull())
    {
        m_backdrop = back;
        // Недавних запросов стало меньше или больше — вырезаем из высокого снимка полосу по новому росту
        const int px = qRound(double(back.width()) * h / qMax(1, was.width()));
        if (m_view != View::Search && qAbs(px - back.height()) > 2 && !m_barTall.isNull())
        {
            const int cut = qMin(px, m_barTall.height());
            m_backdrop = m_barTall.copy(0, hang ? 0 : m_barTall.height() - cut, m_barTall.width(), cut);
        }
    }
    // Размер и место — одним шагом, иначе поле подпрыгнет
    setMinimumSize(0, 0);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    setGeometry(m_home);
    setFixedSize(m_home.size());
    layoutChildren();
}

void StartWindow::layoutBar()
{
    const int fieldH = Skin::current().searchFieldHeight();
    const bool hang = Settings::get().panelHangs(); // поле у панели, результаты — от неё
    m_searchRect = QRect(BarPad, hang ? BarPad : height() - BarPad - fieldH, width() - 2 * BarPad, fieldH);
    m_layerRects.clear();
    m_layerMore = m_layerAdd = m_layerArea = {};
    m_mediaRect = {};
    m_panelMode = false;
    for (QWidget* w : {static_cast<QWidget*>(m_sidebar), static_cast<QWidget*>(m_workspace), static_cast<QWidget*>(m_allApps),
                       static_cast<QWidget*>(m_clip), static_cast<QWidget*>(m_details)})
        w->hide();
    if (m_recent)
        m_recent->hide();
    if (m_media->parentWidget() == this)
        m_media->hide();
    m_scopeRects.clear();
    if (m_view == View::Search)
    {
        layoutScopes();
        m_list->setSingleColumn(true);
        const int from = hang ? m_scopeRects.first().bottom() + 7 : BarPad;
        m_list->setGeometry(BarPad, from, width() - 2 * BarPad, (hang ? height() - BarPad : m_scopeRects.first().top() - 6) - from);
        m_list->show();
    }
    else
        m_list->hide();
    syncPlayer();
    syncWidgets();
    syncQueries();
    update();
}

void StartWindow::leaveBar()
{
    if (!m_bar)
        return;
    m_bar = false;
    m_searchFocused = false;   // в полном меню список запросов сам не всплывает
    m_barShort = m_barTall = {};
    const QRect geo = settleHome(screen());
    setMinimumSize(0, 0);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    setGeometry(geo);
    setFixedSize(geo.size());
    m_sidebar->show();
    layoutChildren();
    scheduleBackdropRefresh();
}

void StartWindow::applyEffect()
{
    LiveRim::watch(this);
    const auto effect = Settings::get().shownEffect();
    // Системное стекло рисует Windows; углы тогда скругляет тоже Windows (Win11), а мы не рисуем подложку.
    // Оттенок стекла рисуем сами (paintPanel) — Windows почти не учитывает его прозрачность
    WinShell::setAcrylic(this, effect == Settings::Effect::Acrylic, Theme::Rgba::from(Theme::PanelBg.color(), 1).color());
    // Стекло рисует Windows — углы тоже её: 0 / малые / обычные по настройке «Скругление углов».
    if (effect == Settings::Effect::Acrylic)
        WinShell::setCornerRadius(this, Theme::Radius);
    else
        WinShell::setRoundCorners(this, false);
}

// Панель плеера живёт над меню: та же ширина, двигается и проявляется вместе с ним.
void StartWindow::syncPlayer()
{
    if (!m_playerWin)
        return;
    if (m_panelMode && isVisible())
    {
        m_playerWin->setGeometry(PlayerWindow::geometryAbove(geometry()));
        m_playerWin->setWindowOpacity(windowOpacity());
        if (!m_playerWin->isVisible())
            m_playerWin->show();
        if (!m_lifting)
            m_playerWin->update();
    }
    else if (m_playerWin->isVisible())
        m_playerWin->hide();
}

WidgetBase* StartWindow::ensureWidget(const WidgetInfo& info)
{
    if (WidgetBase* w = m_widgets.value(info.id))
        return w;
    WidgetBase* w = info.create(this);
    m_widgets.insert(info.id, w);
    const QString id = info.id;
    // Содержимое выросло или уменьшилось — переставляем окна
    connect(w, &WidgetBase::preferredSizeChanged, this, &StartWindow::syncWidgets);
    connect(w, &WidgetBase::introStep, this, &StartWindow::syncWidgets);
    // Пока панель тянут или растягивают, меню занято: не закрывается и не прячется от потери фокуса
    connect(w, &FloatingPanel::busyChanged, this, &StartWindow::setBusy);
    if (auto* cw = qobject_cast<ClipboardWidget*>(w))
        connect(cw, &ClipboardWidget::pasteRequested, this, &StartWindow::pasteFromHistory);
    connect(w, &FloatingPanel::dragMoved, this, [this, id](QPoint global) { onWidgetDrag(id, global); });
    connect(w, &FloatingPanel::dragFinished, this, [this, id](int dx, int dy) { finishWidgetDrag(id, dx, dy); });
    connect(w, &FloatingPanel::dragCancelled, this, [this, id] { cancelWidgetDrag(id); });
    connect(w, &WidgetBase::foldToggleRequested, this, [this, w, id] { toggleFold(id, w->takeTogglePoint()); });
    connect(w, &FloatingPanel::resizeFinished, this, [this, id](QSize size) { saveWidgetCfg(id, [size](WidgetCfg& c) { c.size = size; }, true); });
    connect(w, &WidgetBase::menuRequested, this, &StartWindow::widgetMenu);
    connect(w, &WidgetBase::stackStep, this, [this, id](int step) { flipWindowStack(id, step); });
    connect(w, &WidgetBase::stackPick, this, [this, id](int index) {
        if (const WidgetStack* st = Settings::get().widgetStack(id))
            showInWindowStack(st->ids.value(index));
    });
    return w;
}

// Где стоит каждый виджет. Слева/справа — колонкой: первый верхом по верху меню, следующие ниже через зазор,
// не ниже низа меню. Сбоку не помещается на экране (или в колонке нет места) — пробуем другую сторону, потом не показываем.
// «Свободно» — по своему смещению от меню, прижатым к краю экрана. Выше меню виджет не бывает.
// Свёрнутые в квадратик места рядом с меню не занимают: их список — m_tiles. Кому в колонке не хватило места,
// тоже становится квадратиком: уходит тот, кого раскрывали раньше всех (в настройки это не пишется).
void StartWindow::planWidgets(const QRect& menu, bool shown)
{
    QScreen* screen = QGuiApplication::screenAt(menu.center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect avail = menuArea(screen);
    const int gap = FloatingPanel::Gap;
    const int place = foldPlace();
    const bool tiles = place != FoldLayout::Line;

    struct Spot
    {
        WidgetBase* w = nullptr;
        QString id;
        WidgetCfg cfg;
        QSize minS, want;
        bool autoHeight = false;
        bool shut = false;     // свёрнут строкой
        int side = 0;          // куда встал; 0 — места нет
        QRect geo;
        QSize limit;
        bool over = false;     // сбоку не помещается: раскрыт поверх края меню
    };
    // Высота не больше limit; урезанную «по содержимому» виджет может чуть уменьшить под целые строки
    const auto heightIn = [](const Spot& s, int limit) {
        if (s.want.height() <= limit)
            return s.want.height();
        return s.autoHeight ? std::clamp(s.w->fittedHeight(limit), 1, limit) : limit;
    };

    m_tiles.clear();
    QList<Spot> column;
    QStringList under;   // в стопке, но не сверху: решаем после всех, по тому, свёрнут ли верхний
    for (const WidgetInfo& info : widgetOrder())
    {
        const WidgetCfg cfg = Settings::get().widgetCfg(info.id);
        const WidgetStack* stack = Settings::get().widgetStack(info.id);
        WidgetBase* w = m_widgets.value(info.id);
        if (info.id == m_tearing || (w && w->isDocked()))
            continue;   // внутри меню или отрывается — место решает рабочая область
        if (shown && stack && stack->top != info.id)
        {
            under << info.id;
            continue;
        }
        if (!shown || cfg.mode < 1 || cfg.mode > 3)
        {
            if (w)
            {
                if (w->isTiled())
                    w->dropBackdrop();
                w->setTiled(false);
                w->setPlan(0, {});
            }
            continue;
        }
        if (!w)
            w = ensureWidget(info);
        const bool tile = tiles && cfg.collapsed;
        if (!tiles)
        {
            w->setTiled(false);
            w->setFolded(cfg.collapsed, w->isVisible());
        }
        Spot s;
        s.w = w;
        s.id = info.id;
        s.cfg = cfg;
        s.shut = !tiles && w->isFolded() && !w->isFolding();   // окно — одна строка (пока идёт анимация — ещё полное)
        s.minS = w->minSize();
        w->setStack(stack ? int(stack->ids.size()) : 0, stack ? int(stack->ids.indexOf(info.id)) : 0);
        if (stack)   // размер у стопки общий: не меньше, чем нужно каждому
            for (const WidgetInfo& other : WidgetRegistry::all())
                if (other.id != info.id && stack->ids.contains(other.id))
                    s.minS = s.minS.expandedTo(ensureWidget(other)->minSize());
        s.want = w->defaultSize();
        if (cfg.size.width() > 0)
            s.want.setWidth(std::max(cfg.size.width(), s.minS.width()));
        if (cfg.size.height() > 0)
            s.want.setHeight(std::max(cfg.size.height(), s.minS.height()));
        s.autoHeight = cfg.size.height() <= 0 && !w->isResizing();
        if (w->isResizing())
            s.want = w->size();   // растягивают прямо сейчас — размер ведёт мышь
        s.want.setHeight(heightIn(s, menu.height()));
        const QSize box(s.want.width(), s.shut ? WidgetBase::FoldHeight : s.want.height());
        w->setFreePos(cfg.pos);

        if (cfg.mode == 3)
        {
            const QRect free = w->freeGeometry(menu, box);
            const int closest = free.center().x() < menu.center().x() ? 1 : 2;   // свободный сворачивается к ближнему краю меню
            if (tile)
            {
                w->setTiled(true);
                w->setPlan(0, {});
                m_tiles.append({info.id, closest, false});
                continue;
            }
            if (tiles)
            {
                w->setTiled(false);
                w->setFolded(false, false);
            }
            w->setDense(false);
            w->setFoldAway(place, closest == 1);
            w->setSizeLimits(s.minS, QSize(avail.width(), menu.height()));
            // Меню растягивают: без прилипания свободный виджет стоит на месте; с прилипанием — едет за ближайшим краем меню
            const auto held = m_freeHold.constFind(info.id);
            if (m_resizeEdges != 0 && held != m_freeHold.constEnd())
            {
                QPoint at = *held;
                if (Settings::get().snapWidgets)
                {
                    const QPoint a = m_freeAnchor.value(info.id);
                    at.rx() += a.x() ? menu.right() - m_resizeStart.right() : menu.left() - m_resizeStart.left();
                    at.ry() += a.y() ? menu.bottom() - m_resizeStart.bottom() : menu.top() - m_resizeStart.top();
                }
                w->setPlan(3, FloatingPanel::clampToScreen(QRect(at, box), menu));
            }
            else
            {
                QRect geo = free;
                if (w->isFolding() && s.want.height() > WidgetBase::FoldHeight)
                {
                    // У нижнего края экрана развёрнутый прижат выше строки — едем туда вместе с анимацией, без скачка
                    const int from = w->freeGeometry(menu, QSize(s.want.width(), WidgetBase::FoldHeight)).y();
                    const double open = double(w->shownHeight(s.want.height()) - WidgetBase::FoldHeight) / (s.want.height() - WidgetBase::FoldHeight);
                    geo.moveTop(from + qRound((geo.y() - from) * open));
                }
                w->setPlan(3, geo);
            }
            continue;
        }
        if (tile)
        {
            w->setTiled(true);
            w->setPlan(0, {});
            m_tiles.append({info.id, cfg.mode, false});
            continue;
        }
        column.append(s);
    }

    // Колонки: сначала считаем, потом расставляем — вытеснение пересчитывает всё заново
    QStringList evicted;
    const bool menuFits = menu.top() >= avail.top() && menu.bottom() <= avail.bottom();
    while (true)
    {
        int columnTop[3] = {0, menu.top(), menu.top()};   // [1] — слева, [2] — справа: где начнётся следующий виджет
        const Spot* stuck = nullptr;
        bool narrow = false;                              // не помещается по ширине экрана — вытеснять других бесполезно
        for (Spot& s : column)
        {
            s.side = 0;
            s.over = false;
            if (evicted.contains(s.id))
                continue;
            const int least = s.shut ? WidgetBase::FoldHeight : std::min(s.minS.height(), s.want.height());
            bool fitsWide = false;
            const auto put = [&](int side, int x, int room, int maxW) {
                s.side = side;
                s.geo = QRect(x, columnTop[side], s.want.width(), s.shut ? WidgetBase::FoldHeight : heightIn(s, room));
                columnTop[side] += (tiles ? s.geo.height() : s.w->shownHeight(s.geo.height())) + gap;   // соседи подтягиваются вместе с анимацией
                // Растянуть можно до края экрана (слева — пока помещается до меню) и до низа меню
                s.limit = QSize(maxW, room);
            };
            for (const int side : {s.cfg.mode, 3 - s.cfg.mode})
            {
                const int x = side == 1 ? menu.left() - gap - s.want.width() : menu.right() + 1 + gap;
                const int room = menu.bottom() + 1 - columnTop[side];
                const bool onScreen = x >= avail.left() && x + s.want.width() <= avail.right() + 1 && menuFits;
                fitsWide = fitsWide || onScreen;
                if (!onScreen || room < least)
                    continue;
                put(side, x, room, side == 1 ? menu.left() - gap - avail.left() : avail.right() + 1 - x);
                break;
            }
            if (!s.side && !fitsWide && tiles && menuFits && m_openSeq.contains(s.id))
            {
                // Маленький экран: сам не помещается ни с одной стороны, но его раскрыли — ложится поверх края меню
                const int side = s.cfg.mode, room = menu.bottom() + 1 - columnTop[side];
                const int x = side == 1 ? avail.left() : avail.right() + 1 - s.want.width();
                if (room >= least && s.want.width() <= avail.width())
                {
                    put(side, x, room, avail.width());
                    s.over = true;
                }
            }
            if (!s.side && !stuck)
            {
                stuck = &s;
                narrow = !fitsWide && !m_openSeq.contains(s.id);
            }
        }
        if (!stuck || !tiles)
            break;
        const Spot* victim = stuck;
        if (!narrow)
            for (const Spot& s : std::as_const(column))
                if (!evicted.contains(s.id) && m_openSeq.value(s.id) <= m_openSeq.value(victim->id)
                    && (m_openSeq.value(s.id) < m_openSeq.value(victim->id) || &s > victim))
                    victim = &s;
        evicted << victim->id;
    }
    for (const Spot& s : std::as_const(column))
    {
        if (evicted.contains(s.id))
        {
            s.w->setTiled(true);
            s.w->setPlan(0, {});
            m_tiles.append({s.id, s.cfg.mode, true});
            continue;
        }
        if (!s.side)
        {
            s.w->setPlan(0, {});
            continue;
        }
        if (tiles)
        {
            s.w->setTiled(false);
            s.w->setFolded(false, false);
        }
        s.w->setDense(s.over);
        s.w->setFoldAway(place, s.side == 1);
        s.w->setSizeLimits(s.minS, s.limit);
        s.w->setPlan(s.side, s.geo);
    }
    // Свёрнутая стопка — ряд квадратиков, по одному на каждый виджет: видны все значения, нажатие раскрывает стопку на нём
    for (const QString& id : std::as_const(under))
    {
        const QString top = Settings::get().widgetStack(id)->top;
        const auto t = std::find_if(m_tiles.cbegin(), m_tiles.cend(), [&](const FoldEntry& e) { return e.id == top; });
        WidgetBase* w = m_widgets.value(id);
        if (t != m_tiles.cend())
        {
            const FoldEntry e{id, t->side, t->evicted};
            if (!w)
                w = ensureWidget(*WidgetRegistry::find(id));
            w->setTiledUnder(*m_widgets.value(top));
            w->setPlan(0, {});
            m_tiles.append(e);
        }
        else if (w)
        {
            if (w->isTiled())
                w->dropBackdrop();
            w->setTiled(false);
            w->setFolded(!tiles && Settings::get().widgetCfg(id).collapsed, false);
            w->setPlan(0, {});
        }
    }
    // Порядок квадратиков постоянный, как у виджетов: рука запоминает место
    if (m_tiles.size() > 1)
    {
        QHash<QString, int> order;
        for (const WidgetInfo& info : widgetOrder())   // виджеты одной стопки — рядом
            order.insert(info.id, int(order.size()));
        std::sort(m_tiles.begin(), m_tiles.end(), [&](const FoldEntry& a, const FoldEntry& b) { return order.value(a.id) < order.value(b.id); });
    }
}

// Заново снять фон под одним видимым виджетом, не трогая меню. Пока снимаем, g_grabbingBackdrop не даёт
// syncWidgets (его зовут анимации «призрака» и появления) вернуть виджету видимость — иначе виджет попадал
// в собственный снимок, и после каждого перетаскивания под ним копилось размытое свечение.
void StartWindow::regrabWidgetBackdrop(WidgetBase* w)
{
    // Пока растягивают меню — не снимаем: виджет мигал бы на каждом шаге, а меню дёргалось (снимет finishResize)
    if (!w || w->isDocked() || !w->isVisible() || w->isBusy() || g_grabbingBackdrop || !isVisible() || m_resizeEdges != 0
        || !Settings::get().grabsBackdrop())
        return;
    if (widgetBackdropOverlaps(w))
    {
        refreshBackdrop();   // виджет над меню или другим виджетом: прячем всё, иначе в снимок попадут и они
        return;
    }
    g_grabbingBackdrop = true;
    w->setWindowOpacity(0.0);
    w->repaint();   // прозрачному окну Windows применяет новую прозрачность только при перерисовке
    QApplication::processEvents();
    DwmFlush();
    QThread::msleep(30);
    w->prepareBackdrop(geometry());
    g_grabbingBackdrop = false;
    w->setWindowOpacity(windowOpacity() * w->opacityFactor());
    w->update();
}

// Область снимка под виджетом (до высоты меню) пересекается с меню или другим видимым виджетом?
bool StartWindow::widgetBackdropOverlaps(const WidgetBase* w) const
{
    const QRect g = w->plannedGeometry();
    const int top = std::min(g.y(), y()) - 200;   // как в WidgetBase::prepareBackdrop (с запасом сверху)
    const int bottom = std::max(g.y() + std::max(g.height(), height()), geometry().bottom() + 1);
    const QRect snap(g.x() - LiquidGlassMargin, top, g.width() + 2 * LiquidGlassMargin, bottom - top);
    if (isVisible() && snap.intersects(geometry()))
        return true;
    for (const WidgetBase* o : m_widgets)
        if (o != w && !o->isDocked() && o->isVisible() && snap.intersects(o->geometry()))
            return true;
    return false;
}

// Виджеты рядом с меню: ставим по плану, лишние прячем. Окна виджетов не берут фокус, поэтому клики по ним
// меню не закрывают (как у панели плеера).
void StartWindow::syncWidgets()
{
    if (g_grabbingBackdrop)
        return;   // идёт снимок фона: виджеты должны оставаться невидимыми
    const QRect menu = geometry();
    // Откуда полетят раскрытые: место квадратика (или карточки в полёте) до перестановки ряда
    QHash<QString, QRect> was;
    for (auto it = m_tileIds.cbegin(); m_flyNow && it != m_tileIds.cend(); ++it)
        if (const FoldRow* row = foldRow())
            was.insert(it.key(), row->tileRect(it.key()).isValid() ? row->tileRect(it.key()) : row->tileRect({}));
    planWidgets(menu, (isVisible() || m_testShown) && !m_bar);
    if ((!isVisible() && !m_testShown) || m_bar)
        dropFold();
    const bool blur = Settings::get().grabsBackdrop();
    const bool animOn = WidgetBase::animationsEnabled();
    bool allowGlide = m_resizeEdges == 0;   // пока растягивают само меню, колонка не «едет»
    for (const WidgetBase* w : std::as_const(m_widgets))
        if (w->isFolding())
            allowGlide = false;   // соседи и так двигаются по кадрам сворачивания
    for (WidgetBase* w : std::as_const(m_widgets))
    {
        if (w->isDocked() || w->id() == m_tearing)
            continue;   // стоит внутри меню (или его отрывают мышью) — им управляет рабочая область
        if (w->isTiled())
            continue;   // окно спрячет syncFold — когда на его месте уже нарисована карточка полёта
        if (w->placement() == 0)
        {
            if (w == m_flipOut)
                continue;
            if (w->isVisible())
                w->fadeOutAndHide();   // плавно (≤140 мс) или сразу — решает сам виджет
            continue;
        }
        w->abortFade(false);   // снова нужен — исчезновение отменяем
        if (was.contains(w->id()) && foldMotion())
            w->setVeiled(true);   // вместо окна летит карточка
        if ((w->isDragging() && w->isAnchored()) || w->isSettling())
        {
            // Тянут от края (место в колонке за ним сохраняется) или только что отпустили — окно не трогаем
            w->setWindowOpacity(windowOpacity() * w->opacityFactor());
            continue;
        }
        if (blur && !w->isBusy() && m_resizeEdges == 0 && !w->backdropMatches(menu))
        {
            // Снимок под панелью устарел (сменили сторону, размер, сбросили положение). Видимую панель сначала надо спрятать — это делает refreshBackdrop.
            if (w->isVisible())
            {
                // Прячем только этот виджет (не всё меню): иначе после каждого перетаскивания меню мигало и пропадало
                QPointer<WidgetBase> pw = w;
                QTimer::singleShot(0, this, [this, pw] {
                    if (pw && !pw->backdropMatches(geometry()))   // уже сняли (например, при сохранении места) — второй раз не нужно
                        regrabWidgetBackdrop(pw);
                });
            }
            else if (!m_flyNow || !captureClean([&] { w->prepareBackdrop(menu); }))
                w->prepareBackdrop(menu);
        }
        const bool fresh = !w->isVisible();
        QRect geo = w->glideGeometry(menu, allowGlide);
        if (!w->isResizing())
            w->setGeometry(geo.translated(w->introOffset()));
        // Новая панель стартует с нуля: иначе на первом кадре мелькнёт полная непрозрачность до начала проявления
        w->setWindowOpacity(fresh && animOn ? 0.0 : windowOpacity() * w->opacityFactor());
        if (fresh)
        {
            w->show();   // showEvent запускает анимацию появления
            w->setWindowOpacity(windowOpacity() * w->opacityFactor());
            geo = w->glideGeometry(menu, allowGlide);
            if (!w->isResizing())
                w->setGeometry(geo.translated(w->introOffset()));
        }
        if (!m_lifting)   // меню едет вместе с виджетами: картинка та же, перерисовывать нечего
            w->update();
    }
    if (m_flipOut)   // новый виджет стопки уже на экране
    {
        m_flipOut->abortFade(true);
        m_flipOut->hide();
        m_flipOut.clear();
    }
    syncFold(was);
}

// Снимки фона под виджетами для «своего размытия». Ни меню, ни виджетов в этот момент на экране быть не должно.
void StartWindow::refreshWidgetBackdrops(const QRect& menu)
{
    planWidgets(menu, true);
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w->placement() != 0)
            w->prepareBackdrop(menu);
        else if (w->isTiled())
            w->dropBackdrop();   // снимется, когда виджет раскроют
    if (!m_tiles.isEmpty())
        if (FoldRow* row = foldRow())
            row->prepareBackdrop(foldCells().strip);
    else if (FoldRow* row = Settings::get().grabsBackdrop() && !m_widgets.isEmpty() ? foldRow() : nullptr)
    {
        // Свёрнутых ещё нет, но место под них снимаем заранее: иначе первое сворачивание запнётся на съёмке
        for (const WidgetBase* w : std::as_const(m_widgets))
            if (w->placement() != 0 && !w->isDocked())
                m_tiles.append({w->id(), w->placement() == 2 ? 2 : 1, false});
        const QRect strip = foldCells().strip;
        m_tiles.clear();
        row->dropBackdrop();
        if (!strip.isEmpty())
            row->prepareBackdrop(strip);
    }
}

void StartWindow::scheduleBackdropRefresh()
{
    if (m_backdropPending)
        return;
    m_backdropPending = true;
    QTimer::singleShot(0, this, [this] {
        if (m_backdropPending)
            refreshBackdrop();
    });
}

void StartWindow::paintLayers(QPainter& p)
{
    const auto& layers = Config::instance().layouts();
    const int active = Config::instance().activeLayout();
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(Theme::Scale::FontBody);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const qreal rad = 6;
    QColor hoverPlate = Theme::TextColor.color();
    hoverPlate.setAlphaF(0.06f);   // та же плашка наведения, что у вкладок групп
    for (int i = 0; i < m_layerRects.size(); ++i)
    {
        const QRect r = m_layerRects[i];
        if (r.isNull())   // слой убран в «…»
            continue;
        const bool on = i == active;
        const qreal hot = m_layerFade.at(i);
        if (hot > 0 && !on)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Skin::faded(hoverPlate, hot));
            p.drawRoundedRect(QRectF(r), rad, rad);
        }
        if (i == m_barFocus)
            Skin::current().paintFocus(p, r);
        if (i == m_layerDrop)   // сюда ляжет группа
        {
            p.setPen(QPen(Theme::TextColor.color(), 1.5));
            p.setBrush(hoverPlate);
            p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), rad, rad);
        }
        QFont tf = f;
        tf.setWeight(on ? QFont::DemiBold : QFont::Normal);
        p.setFont(tf);
        // Активная — основной цвет и линия 2 px цветом текста (в меню акцента нет), остальные — вторичный
        const QString label = layers[i].name.isEmpty() ? QString::number(i + 1)
                                                       : QFontMetrics(tf).elidedText(layers[i].name, Qt::ElideRight, 90);
        p.setPen(on ? Theme::TextColor.color() : Skin::mix(Theme::SubText.color(), Theme::TextColor.color(), hot));
        p.drawText(r, Qt::AlignCenter, label);   // на одной линии с полем поиска и кнопкой
    }
    // Черта под активной вкладкой — одна, при смене слоя переезжает
    if (const QRectF line = shownLayerLine(); !line.isNull())
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::TextColor.color());
        p.drawRoundedRect(line, 1, 1);
    }
    // «…» — слои, которым не хватило места
    if (const QRect more = m_layerMore; !more.isNull())
    {
        const qreal hot = m_layerFade.at(-3);
        if (hot > 0)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Skin::faded(hoverPlate, hot));
            p.drawRoundedRect(QRectF(more), rad, rad);
        }
        if (m_barFocus == MoreStop)
            Skin::current().paintFocus(p, more);
        p.setPen(Qt::NoPen);
        p.setBrush(Skin::mix(Theme::SubText.color(), Theme::TextColor.color(), hot));
        for (int k = -1; k <= 1; ++k)
            p.drawEllipse(QPointF(more.center().x() + 0.5 + 5 * k, more.center().y() + 0.5), 1.4, 1.4);
    }
    // «+ Слой» — добавить страницу плиток
    const QRect a = m_layerAdd;
    if (a.isNull())
    {
        p.restore();
        return;
    }
    const qreal addHot = m_layerFade.at(-2);
    if (addHot > 0)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Skin::faded(hoverPlate, addHot));
        p.drawRoundedRect(QRectF(a), rad, rad);
    }
    p.setFont(f);
    p.setPen(QPen(Theme::SubText.color(), 1.5, Qt::SolidLine, Qt::RoundCap));
    const QPointF c(a.left() + 14, a.center().y() + 0.5);
    p.drawLine(QPointF(c.x() - 4, c.y()), QPointF(c.x() + 4, c.y()));
    p.drawLine(QPointF(c.x(), c.y() - 4), QPointF(c.x(), c.y() + 4));
    p.setPen(Skin::mix(Theme::SubText.color(), Theme::TextColor.color(), addHot));
    p.drawText(a.adjusted(26, 0, -4, 0), Qt::AlignLeft | Qt::AlignVCenter, TXT("Слой"));
    p.restore();
}

QRect StartWindow::toastStrip() const
{
    const int h = qMax(statusHeight(), 30);
    if (m_bar)
        return QRect(0, m_searchRect.top() - h - 4, width(), h + 2);
    return QRect(Theme::SidebarWidth, height() - h - 2, width() - Theme::SidebarWidth, h + 2);
}

// Шрифты и части тоста одни и те же для рисования и для расчёта места
QRect StartWindow::undoToastRect() const
{
    if (!m_workspace->toastShown())
        return {};
    const QRect strip = toastStrip();
    QFont ui = Skin::current().font(Skin::Font::ListRow);
    ui.setPixelSize(Theme::Scale::FontSmall);
    QFont mono = Skin::current().font(Skin::Font::Meta);
    mono.setPixelSize(Theme::Scale::FontCaption);
    const QFontMetrics fm(ui), mfm(mono);
    const int buttons = m_workspace->undoAvailable()
        ? 8 + fm.horizontalAdvance(TXT("Вернуть")) + 34 + 6 + mfm.horizontalAdvance(QStringLiteral("Ctrl+Z")) : 0;
    const int msgW = qMin(fm.horizontalAdvance(m_workspace->toastText()) + 2, qMin(420, strip.width() - buttons - 40));
    const int w = 12 + msgW + buttons + 12;
    const int h = Theme::Scale::HitMin + 2;
    return QRect(strip.center().x() - w / 2, strip.bottom() - h - 1, w, h);
}

void StartWindow::paintUndoToast(QPainter& p)
{
    if (!m_workspace->toastShown())
        return;
    QFont ui = Skin::current().font(Skin::Font::ListRow);
    ui.setPixelSize(Theme::Scale::FontSmall);
    QFont mono = Skin::current().font(Skin::Font::Meta);
    mono.setPixelSize(Theme::Scale::FontCaption);
    const QFontMetrics fm(ui), mfm(mono);
    const QString msg = m_workspace->toastText();
    const QString btn = TXT("Вернуть");
    const QString key = QStringLiteral("Ctrl+Z");
    const int btnW = fm.horizontalAdvance(btn) + 34;
    const int keyW = mfm.horizontalAdvance(key);
    m_toastRect = undoToastRect();
    const bool canUndo = m_workspace->undoAvailable();
    const int msgW = m_toastRect.width() - 24 - (canUndo ? 8 + btnW + 6 + keyW : 0);
    const int h = m_toastRect.height();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QColor back = Theme::Surface::island();
    back.setAlpha(250);
    p.setPen(QPen(Theme::Light ? QColor(0, 0, 0, 30) : QColor(255, 255, 255, 26), 1));
    p.setBrush(back);
    p.drawRoundedRect(QRectF(m_toastRect).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    p.setFont(ui);
    p.setPen(Theme::TextColor.color());
    p.drawText(QRect(m_toastRect.x() + 12, m_toastRect.y(), msgW, h), Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(msg, Qt::ElideRight, msgW));
    if (!canUndo)   // просто сообщение: ни кнопки, ни отсчёта
    {
        m_toastBtn = {};
        p.restore();
        return;
    }
    m_toastBtn = QRect(m_toastRect.x() + 12 + msgW + 8, m_toastRect.y() + 1, btnW, Theme::Scale::HitMin);
    QColor plate = Theme::TextColor.color();
    plate.setAlphaF(m_toastHot ? 0.16f : 0.09f);
    p.setPen(Qt::NoPen);
    p.setBrush(plate);
    p.drawRoundedRect(QRectF(m_toastBtn), 6, 6);
    // Значок «вернуть»: дуга со стрелкой
    const QPointF c(m_toastBtn.x() + 14, m_toastBtn.center().y() + 0.5);
    p.setPen(QPen(Theme::TextColor.color(), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawArc(QRectF(c.x() - 5, c.y() - 5, 10, 10), 110 * 16, -260 * 16);
    const QPointF tip(c.x() + 5 * std::cos(110 * 3.14159265358979 / 180), c.y() - 5 * std::sin(110 * 3.14159265358979 / 180));
    p.drawLine(tip, tip + QPointF(3.5, 0));
    p.drawLine(tip, tip + QPointF(0, 3.5));
    QFont bold = ui;
    bold.setWeight(QFont::DemiBold);
    p.setFont(bold);
    p.setPen(Theme::TextColor.color());
    p.drawText(m_toastBtn.adjusted(26, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, btn);
    p.setFont(mono);
    p.setPen(Theme::metaText());
    p.drawText(QRect(m_toastBtn.right() + 6, m_toastRect.y(), keyW + 4, h), Qt::AlignLeft | Qt::AlignVCenter, key);
    // Остаток времени — полоска 2 px по низу тоста
    const qreal left = m_workspace->undoLeft();
    p.setPen(Qt::NoPen);
    QColor bar = Theme::TextColor.color();
    bar.setAlphaF(0.5f);
    p.setBrush(bar);
    p.drawRoundedRect(QRectF(m_toastRect.x() + 8, m_toastRect.bottom() - 2, (m_toastRect.width() - 16) * left, 2), 1, 1);
    p.restore();
}

void StartWindow::demoUndo()
{
    m_workspace->demoUndo();
}

int StartWindow::layerAt(const QPoint& pos) const
{
    if (m_view == View::Search)
        return -1;   // на месте слоёв — области поиска
    for (int i = 0; i < m_layerRects.size(); ++i)
        if (m_layerRects[i].contains(pos))
            return i;
    if (m_layerMore.contains(pos))
        return -3;
    return m_layerAdd.contains(pos) ? -2 : -1;
}

void StartWindow::switchLayer(int i)
{
    auto& cfg = Config::instance();
    if (i < 0 || i >= cfg.layouts().size() || i == cfg.activeLayout())
        return;
    const bool animate = isVisible() && Theme::motion() && cfg.activeLayout() < m_layerRects.size();
    const int dir = i > cfg.activeLayout() ? 1 : -1;
    const QPixmap before = animate ? contentShot() : QPixmap();   // прошлый переход обрывается с того, что видно
    const QRectF line = animate ? shownLayerLine() : QRectF();
    endLayerFade();
    cfg.setActiveLayout(i);
    cfg.save();
    m_query.clear();
    setView(View::Tiles);
    layoutChildren();
    update();
    if (animate)
        startLayerFade(before, line, dir);
}

// Черта 2 px под названием активной вкладки (как в paintLayers)
QRectF StartWindow::layerLine(int i) const
{
    const auto& layers = Config::instance().layouts();
    if (i < 0 || i >= m_layerRects.size() || i >= layers.size() || m_layerRects[i].isNull())
        return {};
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(Theme::Scale::FontBody);
    f.setWeight(QFont::DemiBold);
    const QRect r = m_layerRects[i];
    const QString label = layers[i].name.isEmpty() ? QString::number(i + 1) : QFontMetrics(f).elidedText(layers[i].name, Qt::ElideRight, 90);
    const int tw = QFontMetrics(f).horizontalAdvance(label);
    return QRectF(r.center().x() - tw / 2.0, r.bottom() - 4.5, tw, 2);
}

QRectF StartWindow::shownLayerLine() const
{
    const QRectF to = layerLine(Config::instance().activeLayout());
    if (!layerFading() || m_lineFrom.isNull())
        return to;
    const qreal k = m_layerAnim->currentValue().toReal();
    return QRectF(m_lineFrom.x() + (to.x() - m_lineFrom.x()) * k, to.y(), m_lineFrom.width() + (to.width() - m_lineFrom.width()) * k, to.height());
}

bool StartWindow::layerFading() const
{
    return m_layerAnim && m_layerAnim->state() == QAbstractAnimation::Running;
}

QPixmap StartWindow::contentShot()
{
    QWidget* view = m_view == View::Tiles       ? static_cast<QWidget*>(m_workspace)
                    : m_view == View::Clipboard ? static_cast<QWidget*>(m_clip)
                                                : static_cast<QWidget*>(m_list);
    const qreal dpr = devicePixelRatioF();
    QPixmap shot(m_workspace->size() * dpr);
    shot.setDevicePixelRatio(dpr);
    shot.fill(Qt::transparent);
    view->render(&shot, view->pos() - m_workspace->pos(), QRegion(), QWidget::DrawChildren);
    return shot;
}

void StartWindow::startLayerFade(const QPixmap& before, const QRectF& line, int dir)
{
    auto* shift = new LayerShift(before, dir);
    m_workspace->setGraphicsEffect(shift);
    m_lineFrom = line;
    auto* anim = new QVariantAnimation(this);
    m_layerAnim = anim;
    anim->setDuration(LayerShift::Ms);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setEasingCurve(MenuEase::move());
    connect(anim, &QVariantAnimation::valueChanged, this, [this, shift](const QVariant& v) {
        if (m_workspace->graphicsEffect() == shift)
            shift->setProgress(v.toDouble());
        if (!m_layerRects.isEmpty())
            update(m_layerArea);
    });
    connect(anim, &QVariantAnimation::finished, this, &StartWindow::endLayerFade);
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void StartWindow::endLayerFade()
{
    if (m_layerAnim)
    {
        QVariantAnimation* anim = m_layerAnim;
        m_layerAnim.clear();
        anim->stop();
    }
    if (m_workspace->graphicsEffect())
    {
        m_workspace->setGraphicsEffect(nullptr);   // эффект удаляется вместе со снимком
        update();
    }
}

void StartWindow::addLayer()
{
    auto& cfg = Config::instance();
    const bool animate = isVisible() && Theme::motion() && cfg.activeLayout() < m_layerRects.size();
    const QPixmap before = animate ? contentShot() : QPixmap();
    const QRectF line = animate ? shownLayerLine() : QRectF();
    endLayerFade();
    // У первого слоя появляется номер, у нового — «Слой N»
    cfg.layouts().append({TXT("Слой %1").arg(cfg.layouts().size() + 1), {}});
    cfg.setActiveLayout(int(cfg.layouts().size()) - 1);
    cfg.save();
    m_query.clear();
    setView(View::Tiles);
    layoutChildren();
    update();
    if (animate)
        startLayerFade(before, line, 1);
}

// Версия и часы стоят по центру нижней строки (как монитор); цель нажатия не ниже HitMin
int StartWindow::statusTextHeight() const
{
    return qMax(int(Theme::Scale::HitMin), statusHeight());
}

int StartWindow::statusTextTop() const
{
    return height() - statusHeight() - (statusTextHeight() - statusHeight()) / 2;
}

int StartWindow::statusHeight() const
{
    return Settings::get().statusBar && !m_bar ? Skin::current().statusBarHeight() : 0;
}

bool StartWindow::versionShown() const
{
    return Settings::get().statusBar && Settings::get().statusVersion && !m_bar;
}

QRect StartWindow::updateRect() const
{
    if (!versionShown())
        return {}; // номер версии выключен: не рисуется и не нажимается
    QFont f = Skin::current().font(Skin::Font::Meta);
    f.setPixelSize(11);
    const QString text = m_updateBusy ? TXT("Скачиваю установщик…") : QStringLiteral("v") + Updater::currentVersion();
    const int w = QFontMetrics(f).horizontalAdvance(text) + 8 + (m_updateNew ? 22 : 0); // слева место под кружок
    return QRect(width() - Theme::ContentMargin - w, statusTextTop(), w, statusTextHeight());
}

// После обновления программы при первом открытии меню — небольшая карточка с тем, что изменилось.
void StartWindow::maybeShowWhatsNew(bool force)
{
    const QString cur = Updater::currentVersion();
    if (!force && (Settings::get().lastSeenVersion == cur || !QFile::exists(Settings::filePath())))
        return; // файла нет — мастер ещё не пройден: создав его, мы бы мастер больше не показали
    if (!force && !Settings::get().showWhatsNew)
    {
        // Человек отключил карточку — версию просто запоминаем
        Settings::get().lastSeenVersion = cur;
        Settings::get().save();
        return;
    }
    const auto rel = Updater::release(cur);
    QList<WhatsNew::Note> notes = rel ? WhatsNew::parse(rel->notes, Lang::current() == QLatin1String("ru")) : QList<WhatsNew::Note>{};
    if (notes.isEmpty())
        notes = WhatsNew::plain(WhatsNew::bulletsFor(cur));
    if (notes.isEmpty() && !force && Settings::get().checkUpdates && !testAttribute(Qt::WA_DontShowOnScreen))
    {
        // Прошлая версия описание не сохраняла: спрашиваем один раз, без сети — в следующий запуск
        if (!std::exchange(m_notesAsked, true))
        {
            QPointer<StartWindow> self(this);
            Updater::check(true, [self, cur](bool ok) {
                if (!self || !ok)
                    return;
                if (const auto r = Updater::release(cur); r && !r->notes.isEmpty())
                {
                    if (self->isVisible())
                        self->maybeShowWhatsNew();
                    return;
                }
                Settings::get().lastSeenVersion = cur; // описания нет — больше не спрашиваем
                Settings::get().save();
            });
        }
        return;
    }
    if (notes.isEmpty())
    {
        // Для этой версии показывать нечего — просто запоминаем, чтобы не проверять каждый раз
        if (!force)
        {
            Settings::get().lastSeenVersion = cur;
            Settings::get().save();
        }
        return;
    }
    if (!m_whatsNew)
    {
        m_whatsNew = new WhatsNewCard(this);
        connect(m_whatsNew, &WhatsNewCard::dismissed, this, [this, force](bool dontShowAgain) {
            if (!force)
            {
                Settings::get().lastSeenVersion = Updater::currentVersion();
                if (dontShowAgain)
                    Settings::get().showWhatsNew = false; // обновления приходят, а «Что нового» больше не показываем
                Settings::get().save();
            }
        });
    }
    m_whatsNew->setContent(cur, rel ? rel->date : QDate(), notes);
    m_whatsNew->placeIn(QRect(mapToGlobal(m_workspace->geometry().topLeft()), m_workspace->size()));
    m_whatsNew->showCard();
}

void StartWindow::showUpdateCard()
{
    const auto info = Updater::available();
    if (!info)
        return updateMenu();
    if (!m_updateCard)
    {
        m_updateCard = new WhatsNewCard(this);
        connect(m_updateCard, &WhatsNewCard::updateRequested, this, &StartWindow::startUpdate);
    }
    const auto fill = [this](const Updater::Info& i, bool loading) {
        m_updateCard->setOffer(i.version, i.date, Updater::currentVersion(), WhatsNew::parse(i.notes, Lang::current() == QLatin1String("ru")), loading);
        m_updateCard->placeIn(QRect(mapToGlobal(m_workspace->geometry().topLeft()), m_workspace->size()));
    };
    const bool loading = info->notes.isEmpty(); // ответ сохранила прошлая версия программы — описания в нём ещё нет
    fill(*info, loading);
    if (m_whatsNew)
        m_whatsNew->hide();
    m_updateCard->showCard();
    if (!loading)
        return;
    QPointer<StartWindow> self(this);
    Updater::check(true, [self, fill](bool) {
        if (!self || !self->m_updateCard->isVisible())
            return;
        if (const auto now = Updater::available())
            fill(*now, false);
        else
            self->m_updateCard->hide();
        self->refreshUpdate();
    });
}

void StartWindow::startUpdate()
{
    const auto info = Updater::available();
    if (!info || m_updateBusy)
        return;
    m_updateBusy = true;
    update();
    QPointer<StartWindow> self(this);
    Updater::install(*info, [self](bool) {
        if (!self)
            return;
        self->m_updateBusy = false;
        self->update();
    });
}

void StartWindow::refreshUpdate()
{
    const auto upd = Updater::visible();
    m_updateNew = upd.has_value();
    m_updateVersion = upd ? upd->version : QString();
    m_sidebar->setUpdateDot(m_updateNew);
    if (!m_pulseTimer)
    {
        // Пульсация идёт только пока меню на экране и есть что показывать
        m_pulseTimer = new QTimer(this);
        m_pulseTimer->setInterval(16);
        m_pulseTimer->setTimerType(Qt::PreciseTimer);
        connect(m_pulseTimer, &QTimer::timeout, this, [this] {
            m_pulse = double(m_pulseClock.elapsed() % 2400) / 2400.0; // один оборот — 2,4 с
            update(updateRect().adjusted(-6, -8, 6, 8));
        });
    }
    if (m_updateNew && isVisible() && versionShown())
    {
        m_pulseClock.start();
        m_pulseTimer->start();
    }
    else
        m_pulseTimer->stop();
}

// Маленькое меню по номеру версии (всегда доступно): что нового, обновить, проверить и все переключатели про обновления.
void StartWindow::updateMenu()
{
    const auto info = Updater::available();
    setBusy(true);
    QMenu menu(this);
    // Заголовок — просто надпись (не пункт): какая версия стоит сейчас
    auto* titleLabel = new QLabel(TXT("Установлена версия StartMenu %1").arg(Updater::currentVersion()));
    QColor sub = Theme::SubText.color();
    titleLabel->setStyleSheet(QStringLiteral("QLabel { color: %1; padding: 6px 14px 4px 14px; font-size: 12px; }").arg(sub.name()));
    auto* title = new QWidgetAction(&menu);
    title->setDefaultWidget(titleLabel);
    title->setEnabled(false);
    menu.addAction(title);
    menu.addSeparator();
    QAction* upd = info ? menu.addAction(TXT("Обновить до версии %1").arg(info->version) + QStringLiteral("…")) : nullptr;
    QAction* hide = (info && m_updateNew) ? menu.addAction(TXT("Скрыть уведомление")) : nullptr;
    QAction* check = menu.addAction(TXT("Проверить сейчас"));
    menu.addSeparator();
    // Переключатели: каждый сразу сохраняется
    Settings& st = Settings::get();
    auto toggle = [&](const QString& text, bool on, bool enabled = true) {
        QAction* a = menu.addAction(text);
        a->setCheckable(true);
        a->setChecked(on);
        a->setEnabled(enabled);
        return a;
    };
    QAction* notify = toggle(TXT("Уведомлять о новых версиях"), st.checkUpdates);
    QAction* autoInst = toggle(TXT("Устанавливать автоматически"), st.autoUpdate, st.checkUpdates);
    QAction* whatsNew = toggle(TXT("Показывать «Что нового»"), st.showWhatsNew);
    const QRect r = updateRect();
    const QSize sz = menu.sizeHint();
    // Пока меню открыто — свежая проверка в фоне, чтобы надпись и кружок знали о самой новой версии
    {
        QPointer<StartWindow> self(this);
        Updater::check(true, [self](bool) {
            if (self)
            {
                self->refreshUpdate();
                self->update();
            }
        });
    }
    QAction* chosen = menu.exec(mapToGlobal(QPoint(r.right() - sz.width(), r.top() - sz.height() - 4)));
    setBusy(false);
    if (!chosen)
        return;
    auto saveSettings = [this] {
        Settings::get().save();
        refreshUpdate();
        // Трей перечитает настройки (значок, автоустановка)
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.HostReload"))
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
        update();
    };
    if (upd && chosen == upd)
        showUpdateCard();
    else if (hide && chosen == hide)
    {
        st.hiddenUpdate = info->version;
        saveSettings();
    }
    else if (chosen == check)
    {
        QPointer<StartWindow> self(this);
        Updater::check(true, [self](bool) {
            if (self)
            {
                self->refreshUpdate();
                self->update();
            }
        });
    }
    else if (chosen == notify)
    {
        st.checkUpdates = notify->isChecked();
        saveSettings();
    }
    else if (chosen == autoInst)
    {
        st.autoUpdate = autoInst->isChecked();
        saveSettings();
    }
    else if (chosen == whatsNew)
    {
        st.showWhatsNew = whatsNew->isChecked();
        saveSettings();
    }
}

// Подсветка того, что меню рисует само: номер версии, тост, вкладки слоёв и поиска
void StartWindow::hoverAt(const QPoint& pos)
{
    {
        const bool over = updateRect().contains(pos); // номер версии нажимается всегда
        if (over != m_updateHover)
        {
            m_updateHover = over;
            setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update(updateRect().adjusted(-4, -2, 4, 2));
        }
    }
    if (m_workspace->toastShown())
    {
        const bool over = m_toastRect.contains(pos);
        if (over != m_toastHot)
        {
            m_toastHot = over;
            m_workspace->pauseUndo(over);   // курсор на тосте — отсчёт стоит
            setCursor(over && m_workspace->undoAvailable() ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update(toastStrip());
        }
    }
    const int h = layerAt(pos);
    const int sh = scopeAt(pos);
    if (h != m_layerHover || sh != m_scopeHover)
    {
        m_layerHover = h;
        m_scopeHover = sh;
        setCursor(h != -1 || sh != -1 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        m_layerFade.set(h);
        m_scopeFade.set(sh);
    }
}

void StartWindow::mouseMoveEvent(QMouseEvent* e)
{
    hoverAt(e->position().toPoint());
    QWidget::mouseMoveEvent(e);
}

// Первое движение в только что открытое меню приходит как «курсор вошёл», а не как движение
void StartWindow::enterEvent(QEnterEvent* e)
{
    hoverAt(e->position().toPoint());
    QWidget::enterEvent(e);
}

void StartWindow::leaveEvent(QEvent* e)
{
    hoverAt({-1, -1});
    QWidget::leaveEvent(e);
}

void StartWindow::wheelEvent(QWheelEvent* e)
{
    // Колёсико над переключателем — следующий/предыдущий слой
    const QPoint pos = e->position().toPoint();
    if (m_view == View::Search)
        return;
    if (layerAt(pos) == -1 && !(!m_layerRects.isEmpty() && m_layerArea.contains(pos)))
        return;
    const int n = int(Config::instance().layouts().size());
    if (n > 1)
        switchLayer((Config::instance().activeLayout() + (e->angleDelta().y() < 0 ? 1 : n - 1)) % n);
}

// Двойной щелчок по вкладке слоя — переименовать (первый щелчок его уже открыл)
void StartWindow::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (const int i = layerAt(e->position().toPoint()); i >= 0 && e->button() == Qt::LeftButton)
        renameLayer(i);
    else
        QWidget::mouseDoubleClickEvent(e);
}

void StartWindow::renameLayer(int i)
{
    auto& cfg = Config::instance();
    setBusy(true);
    QString name = cfg.layouts()[i].name;
    if (Ask::text(this, TXT("Слой"), TXT("Название:"), name))
    {
        cfg.layouts()[i].name = name;
        cfg.save();
    }
    setBusy(false);
    layoutChildren();
    update();
}

void StartWindow::contextMenuEvent(QContextMenuEvent* e)
{
    if (e->reason() == QContextMenuEvent::Keyboard)   // Menu и Shift+F10 — меню выбранной плитки или строки списка
    {
        if (m_view == View::Tiles && m_bar)
            return;
        if (m_view == View::Tiles)
            m_workspace->focusMenu();
        else if (m_view != View::Clipboard)
            m_list->menuForSelected();
        return;
    }
    const int i = layerAt(e->pos());
    if (i < 0)
        return;
    auto& cfg = Config::instance();
    setBusy(true);
    QMenu menu(this);
    QAction* rename = menu.addAction(TXT("Переименовать слой…"));
    QAction* remove = cfg.layouts().size() > 1 ? menu.addAction(TXT("Удалить слой")) : nullptr;
    QAction* chosen = menu.exec(e->globalPos());
    if (chosen == rename)
        renameLayer(i);
    else if (chosen && chosen == remove)
    {
        int tiles = 0;
        for (const Group& g : cfg.layouts()[i].groups)
            for (const Tab& t : g.tabs)
                tiles += int(t.tiles.size());
        if (tiles == 0 || Ask::confirm(this, TXT("Удалить слой"),
                                                TXT("Удалить слой «%1» со всеми его плитками (%2)?")
                                                    .arg(cfg.layouts()[i].name).arg(tiles), TXT("Удалить"), Ask::Kind::Danger))
        {
            const int active = cfg.activeLayout();
            const QList<Layout> before = cfg.layouts();
            const QString removed = before[i].name;
            cfg.layouts().removeAt(i);
            cfg.setActiveLayout(qMin(active > i ? active - 1 : active, int(cfg.layouts().size()) - 1));
            cfg.save();
            m_workspace->reload();
            m_workspace->offerLayerUndo(before, active, removed);
        }
    }
    setBusy(false);
    layoutChildren();
    update();
}

void StartWindow::logClose(const QString& reason)
{
    // Закрытие может прийти дважды (после запуска и затем от потери фокуса) — в журнал пишем один раз
    if (m_closeLogged)
        return;
    m_closeLogged = true;
    WinShell::log(QStringLiteral("закрыто: ") + reason);
}

void StartWindow::startStats()
{
    // Раз в секунду, пока меню на экране: замер системы (если монитор включён) и часы (если они включены)
    const Settings& st = Settings::get();
    const bool needed = st.statusBar && (st.systemMonitor || st.statusClock);
    if (needed && isVisible())
    {
        if (!m_statsTimer->isActive())
        {
            m_statsTimer->start();
            QTimer::singleShot(250, this, &StartWindow::sampleStats); // первое значение — сразу
        }
    }
    else
        m_statsTimer->stop();
}

void StartWindow::prepareRender(bool clipboard)
{
    refreshUpdate();
    if (qEnvironmentVariableIsSet("STARTMENU_WHATSNEW"))
        maybeShowWhatsNew(true); // для снимков: показать карточку «Что нового»
    if (clipboard)
        setView(View::Clipboard);
    if (Settings::get().systemMonitor)
    {
        sampleStats();
        QThread::msleep(400);
    }
    sampleStats(); // и часы: в снимке они уже есть
    if (qEnvironmentVariableIsSet("STARTMENU_SHOT_TIP"))
    {
        // Для снимков: как будто курсор стоит на плитке — видна подсказка в нижней строке
        m_statusName = QStringLiteral("Browser");
        m_statusPath = QStringLiteral("WORK / 01 · 2×2");
        m_statusLocation = QStringLiteral("C:\\Program Files\\Browser\\browser.exe");
    }
}

void StartWindow::sampleStats()
{
    const Settings& st = Settings::get();
    bool changed = false;
    if (st.systemMonitor)
    {
        if (!m_stats)
            m_stats = std::make_unique<SystemStats>(); // обычно уже создан в конструкторе — здесь на всякий случай
        if (Demo::active())
            {
            m_stats->setFake(7, 9.8, 32, 12, 512); // снимки для страницы проекта — не настоящие цифры
            m_stats->setFakeVram(8.1, 16);
        }
        m_stats->setWantVram(st.monitorMetrics & 16);
        m_stats->sample();
        m_statsLine = m_stats->line(st.monitorMetrics);
        changed = true;
    }
    if (st.statusClock)
    {
        // Часы и дата по настройкам языка Windows/интерфейса; перерисовываем нижнюю строку, только когда текст сменился
        const QLocale loc = Lang::locale();
        const QDateTime now = QDateTime::currentDateTime();
        const QString text = loc.toString(now.date(), QStringLiteral("ddd, d MMM")) + QStringLiteral("  ")
                             + loc.toString(now.time(), QLocale::ShortFormat);
        if (text != m_clockText)
        {
            m_clockText = text;
            changed = true;
        }
    }
    const int sh = statusHeight();
    if (sh > 0 && changed)
        update(0, height() - sh, width(), sh);
}

void StartWindow::clipboardChanged()
{
    const bool on = Settings::get().clipboardHistory;
    if (m_view == View::Clipboard && isVisible())
    {
        m_clip->reload();
        ClipboardStore::markSeen();
    }
    else
        m_sidebar->setClipboardDot(on && ClipboardStore::hasUnseen());
}

void StartWindow::pasteFromHistory(const ClipboardStore::Entry& entry)
{
    // Кладём запись в буфер, прячем меню, возвращаем фокус окну, где был курсор, и нажимаем Ctrl+V.
    if (!ClipboardStore::putToClipboard(entry))
        return;
    logClose(QStringLiteral("вставка из истории буфера"));
    const HWND target = reinterpret_cast<HWND>(m_prevForeground);
    leaveGhost();
    hide();
    if (target && IsWindow(target))
    {
        SetForegroundWindow(target);
        QThread::msleep(90);
        INPUT in[4] = {};
        for (INPUT& i : in)
            i.type = INPUT_KEYBOARD;
        in[0].ki.wVk = VK_CONTROL;
        in[1].ki.wVk = 'V';
        in[2].ki.wVk = 'V';
        in[2].ki.dwFlags = KEYEVENTF_KEYUP;
        in[3].ki.wVk = VK_CONTROL;
        in[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, in, sizeof(INPUT));
    }
    close();
}

void StartWindow::closeEvent(QCloseEvent* e)
{
    if (!m_persistent)
    {
        QWidget::closeEvent(e);
        return;
    }
    // «Наготове»: не закрываемся, а прячемся и возвращаемся к плиткам — следующее открытие мгновенное
    e->ignore();
    m_focusTimer->stop();      // спрятанное меню фокус не проверяет и не забирает
    WinShell::watchClicks(winId(), false);
    if (m_showAnim)
        m_showAnim->stop();    // закрыли посреди появления — анимация не должна двигать спрятанное окно
    m_closePending = false;
    if (QWidget* popup = QApplication::activePopupWidget())
        popup->close();
    m_busy = 0;                // всплывающие меню закрылись вместе с окном
    leaveGhost();              // картинка гаснет отдельно, окно и ввод отдаются сразу
    hide();
    m_hiddenAt.start();
    m_barHidden = m_bar;
    m_query.clear();
    m_searchFocused = false;
    m_caretTimer->stop();
    m_workspace->closeFolder();
    setView(View::Tiles);
    syncQueries();
    if (m_bar)   // наготове ждёт обычное меню
    {
        m_bar = false;
        m_barShort = m_barTall = {};
        setFixedSize(settleHome(nullptr).size());
        m_sidebar->show();
        m_workspace->show();
        layoutChildren();
    }
    m_icons->releaseSources();
#ifdef _WIN32
    // Разрослось (много иконок, длинные сессии) — перезапускаемся: трей сразу поднимет свежее меню
    PROCESS_MEMORY_COUNTERS_EX pmc = {};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
    if (pmc.PrivateUsage > 160ull * 1024 * 1024)
    {
        WinShell::log(QStringLiteral("меню наготове заняло %1 МБ — перезапуск").arg(pmc.PrivateUsage / 1048576));
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    }
#endif
}

void StartWindow::itemsChangedOutside()
{
    // Не дёргаем раскладку посреди перетаскивания или открытого меню — чуть позже
    if (m_busy > 0)
    {
        QTimer::singleShot(300, this, &StartWindow::itemsChangedOutside);
        return;
    }
    Config::instance().load();
    m_workspace->reload();
    layoutChildren();
    update();
}

void StartWindow::moveEvent(QMoveEvent* e)
{
    QWidget::moveEvent(e);
    syncPlayer();
    syncWidgets();

    if (m_whatsNew && m_whatsNew->isVisible())
        m_whatsNew->placeIn(QRect(mapToGlobal(m_workspace->geometry().topLeft()), m_workspace->size()));
}

// Сигнал панели задач: «меню открыто» (манульный сброс; панель держит себя поверх игры, пока он взведён)
static HANDLE menuOpenEvent()
{
    static HANDLE h = CreateEventW(nullptr, TRUE, FALSE, L"Local\\StartMenu.App.MenuOpen");
    return h;
}

void StartWindow::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (!testAttribute(Qt::WA_DontShowOnScreen))
        WinShell::markLive(this, WinShell::LiveMenu);
    if (HANDLE ev = testAttribute(Qt::WA_DontShowOnScreen) ? nullptr : menuOpenEvent())   // самопроверка панель не дёргает
        SetEvent(ev);
    openStep("показ");
    m_media->setWindowShown(true);
    layoutChildren();
    openStep("раскладка");
    if (!m_bar)
        startSpill();
    m_sidebar->setClipboardDot(Settings::get().clipboardHistory && ClipboardStore::hasUnseen());
    refreshUpdate();
    if (!m_bar)
        maybeShowWhatsNew();
    openStep("прочее");
    startStats();
    openStep("монитор");
    if (Settings::get().theme == 3)
        m_themeTimer->start();
}

void StartWindow::resetTabHover()
{
    if (m_layerHover != -1 || m_scopeHover != -1)
        setCursor(Qt::ArrowCursor);   // иначе «рука» останется до следующего наведения
    m_layerHover = m_scopeHover = -1;
    m_layerFade.clear();
    m_scopeFade.clear();
}

void StartWindow::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    for (WhatsNewCard* c : {m_whatsNew, m_updateCard})
        if (c)
            c->hide();
    m_workspace->forgetUndo();   // «Вернуть» и Ctrl+Z живут, пока меню открыто
    m_workspace->showNumbers(false);
    resetTabHover();
    setFoldFocus({});
    setBarFocus(-1);
    endLayerFade();
    dropFold();
    m_edgeSide = 0;
    hideEdgeHint();
    if (HANDLE ev = testAttribute(Qt::WA_DontShowOnScreen) ? nullptr : menuOpenEvent())
        ResetEvent(ev);
    syncPlayer();
    syncWidgets();
    m_statsTimer->stop();
    m_themeTimer->stop();
    stopSpill();
    if (m_pulseTimer)
        m_pulseTimer->stop();
    m_media->setWindowShown(false);
    if (m_fileSearch)
        m_fileSearch->release();   // спрятанное меню соединение с индексом не держит
    m_hits.clear();                // и прошлые файлы к следующему открытию не тащит
    m_docs.clear();
    if (m_view == View::Clipboard)
        setView(View::Tiles); // в следующий раз меню открывается с плиток
    if (!m_taskbarRaisedOn.isNull())
    {
        // Над игрой поднимали панель задач — после закрытия возвращаем её под игру (фокус возвращается не сразу)
        const QRect scr = m_taskbarRaisedOn;
        m_taskbarRaisedOn = QRect();
        for (int ms : {50, 250, 700})
            QTimer::singleShot(ms, this, [this, scr] {
                if (!isVisible())
                    WinShell::lowerTaskbar(scr);
            });
    }
}

void StartWindow::leaveGhost()
{
    if (!m_persistent || !isVisible() || !Theme::motion() || windowOpacity() < 0.02 || g_grabbingBackdrop)
        return;
    const bool player = m_panelMode && m_playerWin->isVisible();
    // Окна, которые уходят вместе с меню: панель плеера и ряд свёрнутых виджетов
    QList<QWidget*> along;
    if (player)
        along.append(m_playerWin);
    if (m_foldWin && m_foldWin->isVisible())
        along.append(m_foldWin);
    QRect all = geometry();
    for (const QWidget* w : std::as_const(along))
        all = all.united(w->geometry());
    QPixmap shot;
    QScreen* scr = screen();
    if (Settings::get().shownEffect() == Settings::Effect::Acrylic && !testAttribute(Qt::WA_DontShowOnScreen) && scr)
    {
        // Стекло рисует Windows, в снимок окна оно не попадает — берём то, что на экране
        const QRect on = all.translated(-scr->geometry().topLeft());
        shot = scr->grabWindow(0, on.x(), on.y(), on.width(), on.height());
    }
    else if (along.isEmpty())
        shot = grab();
    else
    {
        const qreal dpr = devicePixelRatioF();
        shot = QPixmap(all.size() * dpr);
        shot.setDevicePixelRatio(dpr);
        shot.fill(Qt::transparent);
        QPainter p(&shot);
        p.drawPixmap(geometry().topLeft() - all.topLeft(), grab());
        for (QWidget* w : std::as_const(along))
            p.drawPixmap(w->geometry().topLeft() - all.topLeft(), w->grab());
    }
    if (shot.isNull())
        return;
    if (!m_ghost)
        m_ghost = std::make_unique<MenuGhost>();
    m_ghost->setAttribute(Qt::WA_DontShowOnScreen, testAttribute(Qt::WA_DontShowOnScreen));
    m_ghostHome = m_home;
    m_ghost->leave(shot, all.topLeft(), windowOpacity());
}

qreal StartWindow::ghostOpacity(const QRect& home) const
{
    return m_ghost && m_ghost->fading() && m_ghostHome == home ? m_ghost->windowOpacity() : 0.0;
}

QImage StartWindow::renderWithPlayer()
{
    // Для --render: меню и (если есть) панель плеера над ним одной картинкой.
    demoSpill();
    const QPixmap menu = grab();
    if (!m_panelMode)
        return menu.toImage();
    m_playerWin->resize(width(), PlayerWindow::PanelHeight);
    const QPixmap panel = m_playerWin->grab();
    const qreal dpr = menu.devicePixelRatio();
    QImage out(QSize(width(), height() + PlayerWindow::PanelHeight + PlayerWindow::Gap) * dpr, QImage::Format_ARGB32_Premultiplied);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    QPainter p(&out);
    const bool hang = Settings::get().panelHangs();
    p.drawPixmap(0, hang ? height() + PlayerWindow::Gap : 0, panel);
    p.drawPixmap(0, hang ? 0 : PlayerWindow::PanelHeight + PlayerWindow::Gap, menu);
    return out;
}

void StartWindow::popup()
{
    RecentProjects::refresh();   // в фоне: к первому поиску проекты уже прочитаны
    refreshRecent();
    // Меню открыли — заодно тихо проверяем обновления (не чаще раза в 2 часа): кружок появится, пока меню на экране
    if (Settings::get().checkUpdates)
    {
        // С задержкой в пару секунд: ничего не делаем в момент открытия, пока идёт анимация появления
        QPointer<StartWindow> self(this);
        QTimer::singleShot(2500, this, [self] {
            if (!self || !self->isVisible())
                return;
            Updater::check(false, [self](bool) {
                if (self)
                {
                    self->refreshUpdate();
                    self->update();
                }
            });
        });
    }
    // Тема «как в Windows»: если в Windows переключили светлую/тёмную — перекрашиваемся
    if ((Settings::get().theme == 2 && Settings::windowsLight() != Theme::lightTheme())
        || (Settings::get().theme == 3 && Settings::get().wantsLight() != Theme::lightTheme())
        || PaperTint::changed())
        reloadSettings();
    if (const bool moves = WinShell::wallpaperMoves(); moves != Settings::liveWallpaper)
    {
        Settings::liveWallpaper = moves;
        Settings::get().apply(); // яркость под текстом теперь другая
        WinShell::log(moves ? QStringLiteral("обои движутся: фон меню размывает Windows") : QStringLiteral("обои стоят: фон меню — снимок"));
        applyEffect();
        if (m_playerWin)
            m_playerWin->applyEffect();
        for (WidgetBase* w : std::as_const(m_widgets))
            w->applyEffect();
    }
    if (const QRect at = targetGeometry(); !isVisible() && ghostOpacity(at) <= 0) // прошлое меню ещё гаснет — цвет прежний
    {
        seeUnderMenu(at);
        const bool paleWas = Theme::PaleInk, deepWas = Theme::DeepInk;
        Settings::get().apply();
        if (Theme::PaleInk != paleWas || Theme::DeepInk != deepWas)
        {
            reloadSettings();
            openStep("перекраска");
        }
        openStep("цвет");
    }
    m_media->refresh();
    const QRect geo = settleHome(nullptr);
    setFixedSize(geo.size());
    // Открыли, пока прошлое меню ещё гаснет на этом месте: продолжаем с его прозрачности. Снимки фона — прежние:
    // на экране сейчас гаснущее меню, и новый снимок захватил бы его
    const qreal resume = ghostOpacity(geo);
    const int sunk = resume > 0 ? m_ghost->sunk() : 0;
    if (m_ghost && resume <= 0 && m_ghost->fading())
    {
        m_ghost->dismiss();   // открываемся в другом месте
        DwmFlush();
    }
    if (resume <= 0)
    {
        if (Settings::get().grabsBackdrop() && clearPanelFlyouts())
            QTimer::singleShot(350, this, [this] {
                if (isVisible())
                    refreshBackdrop();
            });
        grabHome(geo);
        if (m_panelMode)
            m_playerWin->prepareBackdrop(PlayerWindow::geometryAbove(geo));
    }
    for (WidgetBase* w : std::as_const(m_widgets))
        w->abortFade(true);   // не успели погаснуть после прошлого закрытия — прячем, иначе попадут на снимок фона
    openStep("снимок");
    if (resume <= 0)
        refreshWidgetBackdrops(geo);   // виджеты сейчас не на экране — снимаем сразу

    openStep("фон");
    const auto& s = Settings::get();
    const bool animate = s.animation != Settings::Animation::None && s.animationMs > 0 && Theme::motion(); // и «Эффекты анимации» Windows
    const int slide = (s.animation == Settings::Animation::Slide) ? 24 : 0;
    const QPoint grow = !animate ? QPoint() : resume > 0 ? Settings::get().panelOut() * qAbs(sunk) : growOffset(geo, slide);
    const int openMs = s.animationMs == 140 ? 160 : s.animationMs;   // 140 — значение по умолчанию
    move(geo.topLeft() + grow);
    if (m_showAnim)
        m_showAnim->stop(); // прошлое появление ещё идёт (быстрые нажатия) — останавливаем
    setWindowOpacity(animate ? resume : 1.0);

    m_prevForeground = WinShell::foregroundWindow();
    QRect screenRect;
    bool overFullscreen = false;
    if (QScreen* scr = QGuiApplication::screenAt(geo.center()))
    {
        screenRect = scr->geometry();
        overFullscreen = WinShell::raiseTaskbar(screenRect); // в играх панель задач появляется вместе с меню
    }
    m_fileDrag = WinShell::takeDropOpen() && WinShell::mouseButtonDown();
    setAttribute(Qt::WA_ShowWithoutActivating, m_fileDrag);
    show();
    openStep("окно");
    setAttribute(Qt::WA_ShowWithoutActivating, false);
    applyEffect();
    openStep("эффект");
    raise();
    if (m_ghost && m_ghost->fading())
    {
        repaint();            // сначала своя картинка, потом убираем гаснущую — без мигания
        m_ghost->dismiss();
    }
    if (!m_fileDrag) // чужое перетаскивание от смены фокуса могло бы оборваться
    {
        WinShell::forceForeground(this);
        activateWindow();
        setFocus();
    }
    m_busy = 0; // при открытии никаких всплывающих меню ещё нет
    m_closePending = false;
    m_busyStale = 0;
    m_hiddenByFocus = false;
    m_wasActive = false; // с прошлого показа (режим «наготове») — не считается: фокус этого показа ещё не получен
    m_focusTimer->start();
    m_openedAt.start();
    m_regrabs = 0;
    m_clickedAway = false;
    WinShell::watchClicks(winId(), true);
    m_taskbarRaisedOn = overFullscreen ? screenRect : QRect();
    if (overFullscreen)
    {
        // Проводник прячет панель, когда фокус уходит с неё на меню, — возвращаем её поверх игры несколько раз
        WinShell::keepTaskbarAbove(screenRect);
        for (int ms : {80, 200, 400, 800})
            QTimer::singleShot(ms, this, [this, screenRect] {
                if (isVisible())
                    WinShell::keepTaskbarAbove(screenRect);
            });
    }
    m_closeLogged = false;
    WinShell::log(QStringLiteral("открыто (до этого фокус: %1), мс:%2").arg(WinShell::describeWindow(m_prevForeground), m_openSteps));

    if (animate)
    {
        auto* anim = new QVariantAnimation(this);
        m_showAnim = anim;
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->setDuration(openMs);
        anim->setEasingCurve(QEasingCurve::OutCubic);
        connect(anim, &QVariantAnimation::valueChanged, this, [this, grow, resume](const QVariant& v) {
            const double k = v.toDouble();
            if (g_grabbingBackdrop)
                return;
            setWindowOpacity(resume + (1.0 - resume) * k);
            move(m_home.topLeft() + QPoint(qRound((1.0 - k) * grow.x()), qRound((1.0 - k) * grow.y())));
            syncPlayer();
            syncWidgets();
            // У прозрачного окна Windows применяет новую прозрачность только при перерисовке — без неё
            // повторно показанное меню оставалось невидимым, пока что-нибудь не обновится
            update();
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }
    // Страховка: что бы ни случилось с анимацией, через её длительность меню полностью видно и на месте
    {
        const int settle = (animate ? openMs : 0) + 40;
        QTimer::singleShot(settle, this, [this] {
            if (!isVisible())
                return;
            if (g_grabbingBackdrop)
                return;
            if (windowOpacity() < 1.0)
                setWindowOpacity(1.0);
            if (pos() != m_home.topLeft() && !m_lifting)
                move(m_home.topLeft());
            syncPlayer();
            syncWidgets();
            update();
        });
    }
}

// Средний цвет экрана там, где сейчас встанет меню: по нему выбирается белый или тёмный текст (снимать до показа)
void StartWindow::seeUnderMenu(const QRect& geo)
{
    if (!m_underSoon.valid())
        startSeeing(geo);
    if (m_underSoon.valid())
        if (const QColor c = m_underSoon.get(); c.isValid())
            Settings::underMenu = c;
}

// Снимок экрана ждёт кадра (около 10 мс) — пусть ждёт в стороне, пока меню читает настройки
void StartWindow::startSeeing(const QRect& geo)
{
    const QScreen* scr = screen();
    if (!scr || geo.isEmpty())
        return;
    const qreal d = scr->devicePixelRatio();
    const QPoint o = scr->geometry().topLeft();
    m_underSoon = std::async(std::launch::async, [px = QRect(o + ((geo.topLeft() - o) * d), geo.size() * d)] { return WinShell::screenMean(px); });
}

void StartWindow::openStep(const char* what)
{
    if (m_openClock.isValid())
        m_openSteps += QStringLiteral(" %1 %2").arg(QString::fromUtf8(what)).arg(m_openClock.elapsed());
}

void StartWindow::tuneBackground(bool blur, bool fromSettings)
{
    const Theme::Inks was;
    Settings::get().apply();
    Shots before;
    if (Theme::PaleInk != was.pale || Theme::DeepInk != was.deep) // фон стал плотнее или прозрачнее: текст сменил цвет
    {
        // Кадр «до» — прежними красками, но без самого фона: он уже новый и дважды не ложится
        const Theme::Inks now;
        const QImage back = std::exchange(m_backdrop, QImage());
        was.put();
        Theme::PanelBg.a = 0;
        before = lookShots();
        now.put();
        m_backdrop = back;
        m_workspace->applyTheme();
        m_sidebar->update();
        m_list->update();
        m_media->update();
    }
    applyEffect();
    if (m_playerWin)
    {
        m_playerWin->applyEffect();
        m_playerWin->update();
    }
    update();
    m_workspace->update();
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w->isVisible())
            w->update();
    if (m_foldWin)
        m_foldWin->update();
    fadeShots(before);
#ifdef _WIN32
    // Панель — другая программа: из файла она узнала бы о новом фоне только после остановки ползунка
    const Settings& now = Settings::get();
    const UINT live = WinShell::liveMessage();
    if (!fromSettings) // открытое окно настроек идёт за ползунком
        WinShell::postLive(WinShell::LiveSettings, Settings::packBackground(now.opacity, now.taskbarOpacity, now.blurRadius));
    if (const HWND bar = now.taskbarEnabled ? FindWindowW(nullptr, L"StartMenu Taskbar") : nullptr)
        PostMessageW(bar, live, Settings::packBackground(now.opacity, now.taskbarOpacity, now.blurRadius),
                     now.taskbarMatch == 2 || Theme::OnGlass ? 0 : Theme::PaleInk || !Theme::Light ? 2 : 1); // какой текст взяло меню: панель берёт такой же
#endif
    if (!blur)
        return;
    if (!m_blurTune)
    {
        m_blurTune = new QTimer(this);
        m_blurTune->setSingleShot(true);
        connect(m_blurTune, &QTimer::timeout, this, &StartWindow::refreshBackdrop);
    }
    if (!m_blurTune->isActive()) // срок не отодвигаем: размытие меняется на ходу, последнее значение не потеряется
        m_blurTune->start(100);
}

void StartWindow::refreshBackdrop()
{
    if (!isVisible() || !Settings::get().grabsBackdrop())
    {
        m_backdropPending = false;
        if (!Settings::get().grabsBackdrop())
            m_backdrop = {};
        return;
    }
    if (g_grabbingBackdrop)
        return;
    // Пока растягивают меню или тянут виджет, снимок не делаем: окно мигало бы на каждом шаге (обновится по отпусканию)
    bool anyBusy = m_resizeEdges != 0;
    for (const WidgetBase* w : std::as_const(m_widgets))
        anyBusy = anyBusy || w->isBusy();
    if (anyBusy)
    {
        m_backdropPending = false;
        return;
    }
    // Летят квадратики или едет меню: снимок подождёт, иначе движение запнётся
    const bool flying = std::any_of(m_flights.cbegin(), m_flights.cend(), [](const QPointer<FoldFlight>& f) { return f && f->flying(); });
    if (flying || m_lifting)
    {
        m_backdropPending = false;
        m_regrabAfter = true;
        return;
    }
    m_regrabAfter = false;
    m_backdropPending = true; // пока снимаем, новый снимок не планируем
    // Windows 10 2004+: окна остаются на экране, но в снимок экрана не попадают — меню не мигает.
    // Если Windows так не умеет, ниже старый способ: на мгновение делаем окна невидимыми.
    if (captureClean([this] {
            grabHome(geometry());
            refreshWidgetBackdrops(geometry());
        }))
    {
        WinShell::log(QStringLiteral("снимок фона меню: пересъёмка без скрытия"));
        m_backdropPending = false;
        update();
        for (WidgetBase* w : std::as_const(m_widgets))
            if (w->isVisible())
                w->update();
        return;
    }
    g_grabbingBackdrop = true;
    WinShell::log(QStringLiteral("снимок фона меню: пересъёмка со скрытием"));
    // Чтобы снять фон без самого меню, на мгновение делаем окно невидимым.
    setWindowOpacity(0.0);
    QList<QPointer<WidgetBase>> shown;
    for (WidgetBase* w : std::as_const(m_widgets))
    {
        if (w->isFadingOut())
            w->abortFade(true);   // гаснущий виджет таймером проявляет окно обратно — на снимок он попасть не должен
        if (w->isVisible() && !w->isDocked())
        {
            shown.append(w);
            w->setWindowOpacity(0.0); // виджеты тоже не должны попасть на снимок
        }
    }
    if (m_foldWin && m_foldWin->isVisible())
        m_foldWin->setWindowOpacity(0.0);
    repaint();
    QApplication::processEvents();
    // Ждём, пока рабочий стол Windows (DWM) действительно перерисуется без нашего окна: одной паузы в 30 мс
    // хватало не всегда, и в снимок попадало само меню — плитки «светились» размытыми цветными пятнами
    DwmFlush();
    QThread::msleep(30);
    grabHome(geometry());
    refreshWidgetBackdrops(geometry());
    g_grabbingBackdrop = false;
    setWindowOpacity(1.0);
    for (const QPointer<WidgetBase>& w : shown)
        if (w && !w->isFadingOut())
            w->setWindowOpacity(1.0);
    if (m_foldWin && m_foldWin->isVisible())
        m_foldWin->setWindowOpacity(1.0);
    m_backdropPending = false;
    update();
}

// Снять экран без наших окон, не пряча их. false — Windows так не умеет, снимок не сделан
bool StartWindow::captureClean(const std::function<void()>& grab)
{
    if (g_grabbingBackdrop)
        return false;
    if (!isVisible())   // нас на экране нет — исключать нечего
    {
        grab();
        return true;
    }
    g_grabbingBackdrop = true;
    QList<HWND> ours{HWND(winId())};
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w->isVisible() && !w->isDocked())   // у прикреплённого нет своего окна
            ours.append(HWND(w->winId()));
    for (QWidget* w : {static_cast<QWidget*>(m_playerWin), static_cast<QWidget*>(m_foldWin)})
        if (w && w->isVisible())
            ours.append(HWND(w->winId()));
    for (const QPointer<FoldFlight>& f : std::as_const(m_flights))
        if (f && f->isVisible())
            ours.append(HWND(f->winId()));
    for (QWidget* w : QApplication::topLevelWidgets()) // открытое контекстное меню (ползунок размытия) — тоже не фон
        if (w->isVisible() && w->windowType() == Qt::Popup)
            ours.append(HWND(w->winId()));
    constexpr DWORD ExcludeFromCapture = 0x11;   // WDA_EXCLUDEFROMCAPTURE (нет в старых заголовках)
    bool ok = true;
    for (HWND h : ours)
        ok = ok && SetWindowDisplayAffinity(h, ExcludeFromCapture);
    if (ok)
    {
        DwmFlush();
        grab();
    }
    for (HWND h : ours)
        SetWindowDisplayAffinity(h, WDA_NONE);
    g_grabbingBackdrop = false;
    return ok;
}

StartWindow::Shots StartWindow::lookShots()
{
    Shots out;
    if (!isVisible() || !Settings::get().themeFade || !Theme::motion())
        return out;
    QList<QWidget*> wins{this, m_playerWin, m_foldWin};
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w && !w->isDocked())
            wins.append(w);
    for (QWidget* w : std::as_const(wins))
        if (w && w->isVisible() && (w == this || w->isWindow()))
            out.append({w, w->grab()});
    return out;
}

void StartWindow::fadeShots(const Shots& before)
{
    for (const auto& [w, shot] : before)
        if (w && w->isVisible() && !shot.isNull())
        {
            for (QObject* c : w->children()) // прошлая смена ещё не догорела — её кадр уже в новом снимке
                if (auto* old = dynamic_cast<LookFade*>(c))
                    delete old;
            new LookFade(w, shot);
        }
}

void StartWindow::reloadSettings()
{
    // Тема может смениться (по расписанию или в Windows): снимок «до» для плавного перехода — только если меню на экране
    Shots themeBefore;
    const bool lightBefore = Theme::lightTheme(), paleBefore = Theme::PaleInk, deepBefore = Theme::DeepInk;
    if (isVisible())
        themeBefore = lookShots();
    const bool labelsBefore = Settings::get().showLabels;
    const QString langBefore = Lang::current();
    // Всё, из чего считается стекло: поменялось — картинку под меню пересчитать сразу
    auto glassLook = [] {
        const Settings& s = Settings::get();
        return QList<int>{s.skin, int(s.effect), s.blurRadius, s.glassStrength, s.glassFilm, s.glassFilmAll, s.radius};
    };
    const QList<int> glassBefore = glassLook();
    const QRect geoBefore = m_lifting ? m_home : geometry();
    Settings::get().load();
    Lang::load(Settings::get().language); // подписи рисуются при отрисовке — новый язык виден сразу
    if (Settings::get().showLabels != labelsBefore || Lang::current() != langBefore)
    {
        // Окно настроек сбросило частные подписи в items.json — берём свежие плитки.
        Config::instance().load();
        m_workspace->reload();
    }
    reconcileDocked();   // в настройках могли поставить или снять «В меню»
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w)
            w->settingsReloaded();   // «Монитор», «Лимиты ИИ»: состав по общим настройкам
    applyStyle();
    const QRect geo = settleHome(nullptr);
    if (!m_lifting || geo != geoBefore)
    {
        if (m_lift)
            m_lift->stop();
        setFixedSize(geo.size());
        move(geo.topLeft());
    }
    // Новый снимок фона нужен только при смене размытия или размера — иначе окно мигало бы на каждый шаг ползунка
    if (glassLook() != glassBefore || geo != geoBefore)
        refreshBackdrop();
    applyEffect();
    // Стекло Windows у открытых виджетов и плеера помнит прежний цвет: без этого после смены темы они светлее меню
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w && w->isVisible())
            w->applyEffect();
    if (m_playerWin && m_playerWin->isVisible())
        m_playerWin->applyEffect();
    refreshRecent();           // ряд «Недавнее» могли включить или выключить
    layoutChildren();          // у стиля свои отступы и высота поля поиска
    m_workspace->applyTheme();
    if (Settings::get().recentRow)
        layoutChildren();      // место под ряд — уже по новым размерам плиток
    m_list->update();
    if (Theme::lightTheme() != lightBefore || Theme::PaleInk != paleBefore || Theme::DeepInk != deepBefore)
        fadeShots(themeBefore);
    emit settingsApplied();
    m_sidebar->relayout(); // кнопки могли включить/выключить
    m_sidebar->setClipboardDot(Settings::get().clipboardHistory && ClipboardStore::hasUnseen());
    startStats(); // монитор и часы нижней строки могли включить/выключить
    if (m_stats && Settings::get().systemMonitor)
        m_statsLine = m_stats->line(Settings::get().monitorMetrics);
    refreshUpdate(); // номер версии могли скрыть или вернуть
    update();
}

void StartWindow::closeFromHost()
{
    m_hiddenByFocus = false; // закрыли клавишей Win / кнопкой «Пуск» — следующее нажатие сразу открывает
    logClose(QStringLiteral("Win / кнопка «Пуск» / трей"));
    m_focusTimer->stop(); // окно уже закрывается — проверка фокуса не нужна
    WinShell::watchClicks(winId(), false);
    // Если открыто контекстное меню или диалог — сначала закрываем их, само окно — следующим тактом.
    if (m_busy > 0)
    {
        QWidget* popup = QApplication::activePopupWidget();
        QWidget* modal = QApplication::activeModalWidget();
        if (popup || modal || QApplication::mouseButtons() != Qt::NoButton)
        {
            // Открыто меню/диалог/идёт перетаскивание: закрываем их, а само окно — когда они завершатся (setBusy).
            m_closePending = true;
            if (popup)
                popup->close();
            if (modal)
                modal->close();
            // Страховка: если метку «занято» так и не сняли, через 1,5 с закрываемся всё равно —
            // иначе меню осталось бы на экране и не закрывалось ни Win, ни кликом (сторож фокуса уже выключен).
            QTimer::singleShot(1500, this, [this] {
                if (!m_closePending || !isVisible())
                    return;
                WinShell::log(QStringLiteral("метка «занято» не снялась — закрываю принудительно"));
                m_busy = 0;
                m_closePending = false;
                close();
            });
            return;
        }
        m_busy = 0; // ни меню, ни диалога, ни перетаскивания — метка «занято» зависла
    }
    QTimer::singleShot(0, this, &QWidget::close);
}

void StartWindow::resizeEvent(QResizeEvent*)
{
    endLayerFade();   // снимок прежнего слоя под новый размер не подходит
    layoutChildren();
}

void StartWindow::layoutChildren()
{
    if (m_bar)
        return layoutBar();
    if (m_whatsNew && m_whatsNew->isVisible())
        m_whatsNew->placeIn(QRect(mapToGlobal(m_workspace->geometry().topLeft()), m_workspace->size()));
    m_sidebar->setGeometry(0, 0, Theme::SidebarWidth, height());
    const int left = Theme::SidebarWidth + 10;
    const int contentW = width() - left - Theme::ContentMargin;
    const int fieldH = Skin::current().searchFieldHeight();
    m_searchRect = QRect(left + Theme::ContentInsetX, Theme::ContentMargin, qMin(444, contentW - Theme::ContentInsetX), fieldH);
    const int top = m_searchRect.bottom() + 1 + 14;
    const int status = statusHeight();
    int bottom = status > 0 ? status + 6 : Theme::ContentMargin;

    // Плеер: панелью над меню (если выбран и помещается на экране) или компактно в строке поиска.
    m_mediaRect = {};
    m_mediaAtRight = false;
    // Виджет «Плеер» включён и нашёл место рядом с меню — плеер живёт в нём, а панель над меню и строка поиска не нужны
    PlayerWidget* playerWidget = nullptr;
    if (const int wmode = Settings::get().widgetCfg(PlayerWidget::widgetId()).mode; wmode >= 1 && wmode <= 3)
    {
        planWidgets(isVisible() ? geometry() : targetGeometry(), true);
        playerWidget = qobject_cast<PlayerWidget*>(m_widgets.value(PlayerWidget::widgetId()));
        if (playerWidget && playerWidget->placement() == 0 && !playerWidget->isTiled())
            playerWidget = nullptr;
    }
    if (!playerWidget)
    {
        if (m_media->widgetLayout() != 0)
            m_media->setWidgetLayout(0);   // плеер вернулся из виджета
        m_panelMode = m_media->hasMedia() && m_media->wantsPanel() &&
                      PlayerWindow::fitsAbove((isVisible() ? geometry() : targetGeometry())
                                                  .translated(0, Settings::get().panelHangs() ? (foldPlace() == FoldLayout::Below ? FoldLayout::reserve(m_foldRowsNow) : 0)
                                                                    : foldPlace() == FoldLayout::Above ? -FoldLayout::reserve(m_foldRowsNow) : 0));
        m_media->setPanel(m_panelMode);
    }
    else
        m_panelMode = false;
    const bool compactPlayer = !playerWidget && !m_panelMode && m_media->hasMedia();
    layoutLayers(compactPlayer);
    // Области поиска («Все · Приложения · Параметры · Файлы») встают на место слоёв, пока открыт поиск
    layoutScopes();
    int afterLayers = m_view == View::Search && !m_scopeRects.isEmpty() ? m_scopeRects.last().right() + 3 : m_layerArea.right() + 1;
    placeAllApps(compactPlayer);
    if (playerWidget)
        playerWidget->attach(m_media);
    else if (m_panelMode)
    {
        if (m_media->parentWidget() != m_playerWin)
            m_media->setParent(m_playerWin);
        m_playerWin->resize(width(), PlayerWindow::PanelHeight);
        m_media->setGeometry(m_playerWin->rect());
        m_media->show();
    }
    else
    {
        if (m_media->parentWidget() != this)
            m_media->setParent(this);
        if (m_media->hasMedia())
        {
            // Компактный — у правого края верхней строки (на одной линии с поиском и вкладками); слева от него
            // остаётся место для строки сведений. В узком окне — как раньше: сразу за вкладками.
            const int mx = afterLayers + 12;
            const int rightEdge = !m_allApps->isHidden() ? m_allApps->x() - 12 : width() - Theme::ContentMargin - 10;
            const int avail = rightEdge - mx;
            int mw = qMin(340, avail - (Settings::get().skin == Skin::Bento ? 150 : 200));   // у Bento шрифт и кнопки крупнее
            if (mw >= 220)
            {
                m_mediaRect = QRect(rightEdge - mw, m_searchRect.y(), mw, m_searchRect.height());
                m_mediaAtRight = true;
            }
            else
            {
                mw = qMin(300, avail);
                if (mw >= 200)
                    m_mediaRect = QRect(mx, m_searchRect.y(), mw, m_searchRect.height());
            }
        }
        if (m_mediaRect.isValid())
        {
            m_media->setGeometry(m_mediaRect);
            m_media->show();
            m_media->raise();
        }
        else
            m_media->hide();
    }
    syncPlayer();
    syncWidgets();

    const QRect content(left, top, contentW, height() - top - bottom);
    bool recent = false;
    if (m_view == View::Tiles && Settings::get().recentRow && m_recent && (m_recent->count() > 0 || m_recent->ready()))
    {
        // Без нижней строки под рядом оставляем место тосту «Вернуть»: ряд не должен его закрывать
        const int spare = qMax(0, toastStrip().height() - bottom);
        recent = m_workspace->placeAbove(content, RecentRow::Height + spare);
        if (recent)
        {
            const int x = m_searchRect.x();
            m_recent->setGeometry(x, content.bottom() + 1 - spare - RecentRow::Height,
                                  width() - Theme::ContentMargin - 10 - x, RecentRow::Height);
        }
        else if (m_recentNotice)
            m_workspace->showNotice(TXT("«Недавнее» не помещается: сделайте меню выше"));
        m_recentNotice = false;
    }
    else
        m_workspace->placeFull(content);
    if (m_recent)
    {
        m_recent->setVisible(recent);
        m_recent->update();
    }
    layoutSearch(content);
    m_clip->setGeometry(content);
    syncQueries();
    update();
}

// Слои: «1 2 3 +» (если слой один — только «+»). Что не помещается — в «…»; открытый слой всегда на виду
void StartWindow::layoutLayers(bool compactPlayer)
{
    m_layerRects.clear();
    m_layerMore = m_layerAdd = m_layerArea = {};
    const auto& layers = Config::instance().layouts();
    const int active = Config::instance().activeLayout();
    // Тот же вид, что у вкладок внутри групп: текст 13, цель не ниже HitMin (находки 2, 20)
    QFont f = Skin::current().font(Skin::Font::ListRow);
    f.setPixelSize(Theme::Scale::FontBody);
    f.setWeight(QFont::DemiBold);
    const QFontMetrics fm(f);
    const int h = qBound(int(Theme::Scale::HitMin), m_searchRect.height(), 32);
    const int y = m_searchRect.center().y() - h / 2;
    constexpr int Gap = 4;
    const int n = layers.size() > 1 ? int(layers.size()) : 0;
    QList<int> widths;
    int tabs = 0;
    for (int i = 0; i < n; ++i)
    {
        const QString label = layers[i].name.isEmpty() ? QString::number(i + 1) : fm.elidedText(layers[i].name, Qt::ElideRight, 90);
        widths.append(qMax(h, fm.horizontalAdvance(label) + 20));
        tabs += widths.last() + Gap;
    }
    // «+ Слой» подписан, чтобы его не приняли за «добавить приложение»
    const int addW = fm.horizontalAdvance(TXT("Слой")) + h + 4;
    const int edge = width() - Theme::ContentMargin - 10;
    // В узком меню вкладкам уступает поле поиска: сначала ради вкладок и «+ Слой», до крайности — только ради
    // открытого слоя и «…»
    const int least = n ? widths[active] + Gap + h : addW;
    const auto squeeze = [&](int need, int narrowest) {
        const int w = m_searchRect.width(), over = m_searchRect.right() + 1 + 12 + need + 12 + h - edge;
        if (over > 0)
            m_searchRect.setWidth(qMax(qMin(narrowest, w), w - over));
    };
    squeeze(qMin(tabs + addW, 260), 280);
    squeeze(least, 200);
    int x = m_searchRect.right() + 1 + 12;

    const int room = edge - x;
    const int label = m_allApps->fullWidth(m_view == View::AllApps);
    int player = compactPlayer ? 212 : 0;
    QList<bool> shown(n, true);
    bool add = true, more = false;
    // Надпись «Все программы» уступает место только в совсем узком меню, а не последней вкладке
    const int all = room - 12 - label - player >= least + Gap + addW + 100 ? label : h;
    if (tabs + addW + 12 + all + player > room)
    {
        int budget = room - 12 - all - player;
        if (budget < least)
            budget += player;   // совсем тесно: плееру места нет
        if (tabs + addW > budget)
        {
            more = true;
            add = budget >= least + (n ? Gap + addW : 0);   // иначе «+ Слой» — последним пунктом в «…»
            const int forTabs = budget - h - (add ? addW + Gap : 0);
            int used = n ? widths[active] + Gap : 0;
            shown.fill(false);
            if (n)
                shown[active] = true;
            for (int i = 0; i < n; ++i)
            {
                if (i == active)
                    continue;
                if (used + widths[i] + Gap > forTabs)
                    break;
                shown[i] = true;
                used += widths[i] + Gap;
            }
        }
    }
    const auto place = [&](int w) {
        const QRect r(x, y, w, h);
        x += w + Gap;
        m_layerArea = m_layerArea.united(r);
        return r;
    };
    for (int i = 0; i < n; ++i)
        m_layerRects.append(shown[i] ? place(widths[i]) : QRect());
    if (more)
        m_layerMore = place(h);
    if (add)
        m_layerAdd = place(addW);
}

// Список под «…»: все слои (открытый отмечен) и, если кнопке не хватило места, «+ Слой»
void StartWindow::fillLayersMenu(QMenu& menu) const
{
    const auto& layers = Config::instance().layouts();
    if (layers.size() > 1)
        for (int i = 0; i < layers.size(); ++i)
        {
            QString name = layers[i].name.isEmpty() ? QString::number(i + 1) : layers[i].name;
            name.replace(QLatin1Char('&'), QStringLiteral("&&"));
            if (i < 9)
                name += QStringLiteral("\tCtrl+%1").arg(i + 1);
            QAction* a = menu.addAction(name);
            a->setCheckable(true);
            a->setChecked(i == Config::instance().activeLayout());
            a->setData(i);
        }
    if (m_layerAdd.isNull())
    {
        if (!menu.isEmpty())
            menu.addSeparator();
        menu.addAction(TXT("+ Слой"))->setData(-1);
    }
}

void StartWindow::layersMenu()
{
    setBusy(true);
    QMenu menu(this);
    fillLayersMenu(menu);
    const QAction* chosen = menu.exec(mapToGlobal(m_layerMore.bottomLeft() + QPoint(0, 4)));
    setBusy(false);
    if (!chosen)
        return;
    if (const int i = chosen->data().toInt(); i < 0)
        addLayer();
    else
        switchLayer(i);
}

void StartWindow::placeAllApps(bool compactPlayer)
{
    if (m_view != View::Tiles && m_view != View::AllApps)
    {
        m_allApps->hide();
        return;
    }
    const bool back = m_view == View::AllApps;
    const int right = width() - Theme::ContentMargin - 10;
    const int h = qBound(int(Theme::Scale::HitMin), m_searchRect.height(), 32);
    const int room = right - (m_layerArea.right() + 1) - 12;   // от вкладок слоёв до правого края
    int w = m_allApps->fullWidth(back);
    const bool iconOnly = w + (compactPlayer ? 212 : 0) > room;
    if (iconOnly)
        w = h;
    m_allApps->setState(back, iconOnly);
    m_allApps->setGeometry(right - w, m_searchRect.center().y() - h / 2, w, h);
    m_allApps->setVisible(w <= room);
}

QWidget* StartWindow::allAppsForTest() const
{
    return m_allApps;
}

// ---------- недавние запросы ----------

void StartWindow::loadQueries()
{
    if (!m_queries)
    {
        m_queries = new QueryList(this);
        m_queries->setMenuBack([this](QPainter& p) {
            const Skin& skin = Skin::current();
            skin.paintPanel(p, rect(), m_backdrop, int(Settings::get().shownEffect()));
            skin.paintSheet(p, rect(), QRect(Theme::SidebarWidth, 0, width() - Theme::SidebarWidth, height() - statusHeight()));
        });
        connect(m_queries, &QueryList::picked, this, [this](const QString& q) {
            setQuery(q);
            update();
        });
        connect(m_queries, &QueryList::changed, this, [this] {
            if (m_bar)
                fitBar();
            else
                syncQueries();
        });
        connect(m_queries, &QueryList::pressedOutside, this, [this](const QPoint& global) {
            if (m_bar || m_searchRect.contains(mapFromGlobal(global)))
                return;
            m_searchFocused = false;
            m_caretTimer->stop();
            syncQueries();
            update();
        });
    }
    m_queries->reload();
}

void StartWindow::syncQueries()
{
    if (!Settings::get().recentQueries || !m_query.isEmpty() || m_view == View::Search || !(m_bar || m_searchFocused))
    {
        if (m_queries)
            m_queries->hide();
        return;
    }
    if (!m_queries || (!m_bar && m_queries->isHidden()))
        loadQueries();
    const int full = m_queries->fullHeight();
    if (!full)
    {
        m_queries->hide();
        return;
    }
    m_queries->setPlate(!m_bar);
    if (m_bar)
    {
        const int y = Settings::get().panelHangs() ? m_searchRect.bottom() + 1 + BarPad : m_searchRect.top() - BarPad - full;
        m_queries->setGeometry(m_searchRect.x(), y, m_searchRect.width(), full);
    }
    else
        m_queries->setGeometry(m_searchRect.x(), m_searchRect.bottom() + 1 + 6, m_searchRect.width(), full);
    m_queries->raise();
    m_queries->show();
}

void StartWindow::rememberQuery()
{
    if (m_view != View::Search || !Settings::get().recentQueries || (m_preview && !RecentQueries::testing()))
        return;
    RecentQueries::add(m_query);
    if (m_bar)
        loadQueries();   // меню могло остаться открытым
}

QueryList* StartWindow::queriesForTest()
{
    m_searchFocused = true;
    layoutChildren();   // окно не показано — раскладка сама не прошла
    return m_queries;
}

void StartWindow::barForTest()
{
    m_bar = true;
    loadQueries();
    setFixedSize(640, barHeight());
    layoutChildren();
}

// ---------- ряд «Недавнее» ----------

void StartWindow::refreshRecent()
{
    if (!Settings::get().recentRow)
    {
        if (m_recent)
            m_recent->hide();
        return;
    }
    if (!m_recent)
    {
        m_recent = new RecentRow(this);
        m_recent->hide();
        connect(m_recent, &RecentRow::itemsChanged, this, [this] { layoutChildren(); });
        connect(m_recent, &RecentRow::busyChanged, this, &StartWindow::setBusy);
        connect(m_recent, &RecentRow::notFound, m_workspace, &Workspace::showNotFound);
        connect(m_recent, &RecentRow::removeRequested, this, [this] { setRecentRow(false); }, Qt::QueuedConnection);
        connect(m_recent, &RecentRow::launched, this, [this] {
            if (Settings::get().closeOnLaunch && !m_preview)
            {
                logClose(QStringLiteral("запуск"));
                close();
            }
        });
    }
    RecentProjects::refresh();   // проекты Unreal и AE — в фоне, придут сигналом
    m_recent->refresh();
}

void StartWindow::setRecentRow(bool on)
{
    {
        const FileLock lock;
        Settings::get().load(); // остальное могли сменить в окне настроек
        Settings::get().recentRow = on;
        Settings::get().save();
    }
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev); // открытое окно настроек покажет новое положение переключателя
        CloseHandle(ev);
    }
    m_recentNotice = on;
    reloadSettings();
}

QString StartWindow::scopeLabel(int scope) const
{
    const QStringList names = {TXT("Все"), TXT("Программы"), TXT("Параметры"), TXT("Файлы")};
    const int n = scope > 0 && m_view == View::Search ? m_counts[scope] : 0;
    const bool counted = n || (m_view == View::Search && (scope == 1 || scope == 2)); // пустая область пишет «0», а не только гаснет
    return counted ? names.value(scope) + QStringLiteral("  ") + QString::number(n) : names.value(scope);
}

void StartWindow::layoutScopes()
{
    m_scopeRects.clear();
    const QFontMetrics fm(Skin::current().font(Skin::Font::Meta));
    const int h = qMin(int(Theme::Scale::HitMin), m_searchRect.height());
    int y = m_searchRect.center().y() - h / 2 + 1;
    int x = m_searchRect.right() + 1 + 12;
    if (m_bar)   // строкой над полем
    {
        y = Settings::get().panelHangs() ? m_searchRect.bottom() + 1 + 8 : m_searchRect.top() - 8 - h;
        x = m_searchRect.x();
    }
    for (int i = 0; i < SearchExtras::kScopes; ++i)
    {
        const int w = fm.horizontalAdvance(scopeLabel(i)) + 22;
        m_scopeRects.append(QRect(x, y, w, h));
        x += w + 2;
    }
}

void StartWindow::layoutSearch(const QRect& content)
{
    // В поиске: список одной колонкой слева и «Выбрано» справа; в узком меню — как раньше, только список
    const bool split = m_view == View::Search && content.width() >= 760;
    m_list->setSingleColumn(split);
    if (!split)
    {
        m_list->setGeometry(content);
        m_details->leave();
        m_details->hide();
        return;
    }
    const int listW = std::clamp(content.width() * 42 / 100, 340, 560);
    m_list->setGeometry(content.x(), content.y(), listW, content.height());
    const int gap = 28;
    m_details->setGeometry(content.x() + listW + gap, content.y(),
                           qMin(760, content.width() - listW - gap - 8), content.height());
    m_details->show();
}

void StartWindow::updateDetails()
{
    if (m_view != View::Search)
        return;
    const int i = m_list->selectedItem();
    if (i < 0 || i >= m_found.items.size())
    {
        m_details->clear();
        return;
    }
    const Item item = m_found.items[i];
    using T = SearchDetails::Type;
    T type = T::App;
    for (const SearchExtras::Section& s : std::as_const(m_found.sections))
        if (i >= s.first && i < s.first + s.count)
            switch (s.origin)
            {
            case SearchExtras::Kind::Calc:     type = item.path.startsWith(QLatin1String("timer:")) ? T::Timer : T::Calc; break;
            case SearchExtras::Kind::Rows:
            case SearchExtras::Kind::Commands: type = T::Command; break;
            case SearchExtras::Kind::Windows:  type = T::Window; break;
            case SearchExtras::Kind::Settings: type = T::Setting; break;
            case SearchExtras::Kind::Projects: type = T::Project; break;
            case SearchExtras::Kind::Docs:     type = T::Document; break;
            case SearchExtras::Kind::Files:    type = T::Files; break;
            case SearchExtras::Kind::Web:      type = T::Web; break;
            default: break;
            }
    m_details->setItem(item, type, m_projects.value(item.path), m_docs.value(item.path));
}

// Список проектов дочитался в фоне: если на экране поиск — дополняем, не сбивая выбор
void StartWindow::projectsChanged()
{
    if (m_recent && Settings::get().recentRow)
        m_recent->refresh();   // ряд берёт проекты из того же кэша
    if (m_view != View::Search)
        return;
    const int i = m_list->selectedItem();
    const QString path = i > 0 && i < m_found.items.size() ? m_found.items[i].path : QString();
    updateSearch();
    for (int k = 0; !path.isEmpty() && k < m_found.items.size(); ++k)
        if (m_found.items[k].path == path)
        {
            m_list->selectItem(k);
            break;
        }
}

void StartWindow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!m_firstPaintLogged)
        WinShell::perfMark("win_paint");
    const Skin& skin = Skin::current();
    if (m_resizeEdges != 0 && !m_backdrop.isNull() && Settings::get().grabsBackdrop() && Settings::get().shownEffect() != Settings::Effect::Acrylic)
    {
        // Окно тянут: снимок фона сделан для старого размера. Растянутый, он «плывёт» за мышью — кладём его
        // на прежнее место экрана (поверх растянутого, который закрывает только новые края).
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius, Theme::Radius);
        p.save();
        p.setClipPath(clip);
        p.drawImage(rect(), m_backdrop);
        p.drawImage(m_resizeStart.topLeft() - geometry().topLeft(), m_backdrop);
        p.restore();
        skin.paintPanel(p, rect(), QImage(), 0);
    }
    else
        skin.paintPanel(p, rect(), m_backdrop, int(Settings::get().shownEffect()));
    if (m_bar)
    {
        skin.paintSearchField(p, m_searchRect, m_query, m_caretOn, true);
        if (m_query.isEmpty())   // поле одно на экране: подсказка нужна и при мигающем курсоре
        {
            const QFont f = skin.font(Skin::Font::Search);
            const QRect hint = m_searchRect.adjusted(41, 0, -60, 0);
            p.setFont(f);
            p.setPen(Theme::SubText.color());
            p.drawText(hint, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(TXT("Поиск программ, параметров и файлов"), Qt::ElideRight, hint.width()));
        }
        if (m_view == View::Search)
            paintScopes(p);
        paintUndoToast(p);
        return;
    }
    skin.paintSheet(p, rect(), QRect(Theme::SidebarWidth, 0, width() - Theme::SidebarWidth, height() - statusHeight()));
    paintSpill(p);
    skin.paintSearchField(p, m_searchRect, m_query, m_caretOn, m_searchFocused);
    // Служебная строка справа от поиска и строка состояния внизу (есть не у всех стилей).
    // На плитках и во «Всех приложениях» там кнопка перехода между ними.
    QStringList info;
    const bool hintsOn = Settings::get().showHints;
    if (m_view == View::Search)
        info = {TXT("Найдено: %1").arg(SearchExtras::found(m_found))};
    else if (m_view == View::Clipboard)
        info = {TXT("Записей: %1").arg(m_clip->count())};
    if (m_view == View::Search && !m_scopeRects.isEmpty())
        paintScopes(p);
    else
        paintLayers(p);
    const int tabsRight = m_view == View::Search && !m_scopeRects.isEmpty() ? m_scopeRects.last().right() : m_layerArea.right();
    const int infoLeft = (m_mediaRect.isValid() && !m_mediaAtRight ? m_mediaRect.right() : tabsRight) + 24;
    const int infoRight = m_mediaAtRight ? m_mediaRect.left() - 12 : width() - Theme::ContentMargin - 10;
    if (infoRight - infoLeft > 40)
        skin.paintToolbarInfo(p, QRect(infoLeft, m_searchRect.y(), infoRight - infoLeft, m_searchRect.height()), info);
    const Settings& st = Settings::get();
    if (const int sh = statusHeight())
    {
        const QStringList hints = !hintsOn ? QStringList{}
            : m_view == View::Tiles     ? QStringList{TXT("↵|ЗАПУСК"), TXT("←→↑↓|НАВИГАЦИЯ"), TXT("ESC|ЗАКРЫТЬ")}
            : m_view == View::Clipboard ? QStringList{TXT("↵|ВСТАВИТЬ"), TXT("↑↓|ВЫБОР"), TXT("ESC|НАЗАД")}
                                        : m_details->hasKeys()        ? QStringList{TXT("↵|ВЫПОЛНИТЬ"), TXT("←→↑↓|ВЫБОР"), TXT("ESC|К СПИСКУ")}
            : m_details->isVisibleTo(this) ? QStringList{TXT("↵|ЗАПУСК"), TXT("↑↓|ВЫБОР"), TXT("→|ДЕЙСТВИЯ"), TXT("ESC|ОЧИСТИТЬ")}
                                        : QStringList{TXT("↵|ЗАПУСК"), TXT("↑↓|ВЫБОР"), TXT("ESC|ОЧИСТИТЬ")};
        // Справа — часы и номер версии (если включены); подсказки клавиш и название плитки сюда не заходят
        const int rightEdge = width() - Theme::ContentMargin;
        int usedLeft = rightEdge;
        QFont sf = skin.font(Skin::Font::Meta);
        sf.setPixelSize(11);
        if (st.statusVersion)
            usedLeft = updateRect().left();
        QRect clockRect;
        if (st.statusClock && !m_clockText.isEmpty())
        {
            const QString txt = m_clockText;
            const int w = QFontMetrics(sf).horizontalAdvance(txt) + 4;
            const int right = st.statusVersion ? usedLeft - 6 : rightEdge;
            clockRect = QRect(right - w, statusTextTop(), w, statusTextHeight());
            usedLeft = clockRect.left();
        }
        if (m_foldChips && !m_foldChips->isHidden())
            usedLeft = m_foldChips->x();   // свёрнутые виджеты — левее часов и версии
        Skin::s_statusReserve = usedLeft < rightEdge ? rightEdge - usedLeft + 8 : 0;
        const bool tip = st.statusTip;
        skin.paintStatusBar(p, QRect(Theme::SidebarWidth, height() - sh, width() - Theme::SidebarWidth, sh),
                            tip ? m_statusName : QString(), tip ? m_statusPath : QString(), tip ? m_statusLocation : QString(), hints);
        Skin::s_statusReserve = 0;
        if (clockRect.isValid())
        {
            p.setFont(sf);
            p.setPen(Theme::metaText());
            p.drawText(clockRect, Qt::AlignRight | Qt::AlignVCenter, m_clockText);
        }
        if ((!tip || m_statusName.isEmpty()) && st.systemMonitor && !m_statsLine.isEmpty())
        {
            // Монитор системы — тихо, приглушённым цветом, пока курсор не на плитке
            QFont f = skin.font(Skin::Font::Meta);
            p.setFont(f);
            p.setPen(Theme::metaText());
            const int x = m_searchRect.x();   // один левый край с поиском и группами
            const QRect r(x, height() - sh, qMax(0, qMin(width() / 2, usedLeft - 14 - x)), sh);
            skin.paintStats(p, r, m_statsLine);
        }
    }

    if (versionShown())
    {
        // Номер версии — мелко и приглушённо. Есть обновление — рядом пульсирует кружок с расходящимися волнами.
        const QRect ur = updateRect();
        QFont f = skin.font(Skin::Font::Meta);
        f.setPixelSize(11);
        f.setUnderline(m_updateHover && !m_updateBusy);
        p.setFont(f);
        p.setPen(m_updateHover ? Theme::TextColor.color() : Theme::metaText());
        p.drawText(ur, Qt::AlignRight | Qt::AlignVCenter,
                   m_updateBusy ? TXT("Скачиваю установщик…") : QStringLiteral("v") + Updater::currentVersion());
        if (m_updateNew && !m_updateBusy)
        {
            // Кружок слева от номера: две расходящиеся волны и мерцание
            const QPointF ctr(ur.left() + 8, ur.center().y() + 0.5);
            const QColor acc = Theme::Accent.color();
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(Qt::NoBrush);
            for (int k = 0; k < 2; ++k)
            {
                const qreal ph = std::fmod(m_pulse + k * 0.5, 1.0);
                QColor wc = acc;
                wc.setAlphaF(float(0.55 * (1.0 - ph)));
                p.setPen(QPen(wc, 1.2));
                const qreal rad = 3.0 + 7.0 * ph;
                p.drawEllipse(ctr, rad, rad);
            }
            QColor dc = acc;
            dc.setAlphaF(float(0.65 + 0.35 * std::sin(m_pulse * 6.2831853)));
            p.setPen(Qt::NoPen);
            p.setBrush(dc);
            p.drawEllipse(ctr, 3.2, 3.2);
        }
    }

    paintUndoToast(p);

    if (!m_firstPaintLogged)
    {
        // Замер (STARTMENU_PERF): время первой отрисовки и память — после того, как кадр отрисован.
        m_firstPaintLogged = true;
        QTimer::singleShot(0, this, [] {
            WinShell::perfMark("painted");
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS_EX pmc = {};
            GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
            WinShell::perfFlush(QStringLiteral("private_mb=%1").arg(pmc.PrivateUsage / 1048576.0, 0, 'f', 1));
#endif
        });
    }
}

namespace
{
    QString appsCacheFile()
    {
        return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/apps.json");
    }

    constexpr qint64 NewAppSecs = 7 * 24 * 3600;   // неделю программа считается новой

    QList<Item> readAppsCache(QHash<QString, qint64>* fresh)
    {
        QList<Item> out;
        const QJsonObject all = readJsonFile(appsCacheFile());
        const QJsonObject added = all["new"].toObject();
        for (auto it = added.begin(); it != added.end(); ++it)
            fresh->insert(it.key(), it.value().toInteger());
        for (const auto& v : all["apps"].toArray())
        {
            const QJsonObject o = v.toObject();
            out.append({o["name"].toString(), o["path"].toString(), {}, {}});
        }
        return out;
    }

    void writeAppsCache(const QList<Item>& apps, const QHash<QString, qint64>& fresh)
    {
        QJsonObject added;
        for (auto it = fresh.begin(); it != fresh.end(); ++it)
            added.insert(it.key(), it.value());
        QJsonArray arr;
        for (const Item& it : apps)
            arr.append(QJsonObject{{"name", it.name}, {"path", it.path}});
        QDir().mkpath(QFileInfo(appsCacheFile()).absolutePath());
        QSaveFile f(appsCacheFile());
        if (f.open(QIODevice::WriteOnly))
        {
            f.write(QJsonDocument(QJsonObject{{"apps", arr}, {"new", added}}).toJson(QJsonDocument::Compact));
            f.commit();
        }
    }
}

// Список всех приложений: сразу из кэша на диске (≈1 мс), а свежий — в фоне (Windows отдаёт его ≈120 мс).
void StartWindow::ensureApps()
{
    if (m_appsLoaded)
        return;
    m_appsLoaded = true;
    if (Demo::active())
        return;   // снимки: без личного списка приложений
    m_apps = readAppsCache(&m_newApps);
    if (m_apps.isEmpty())
    {
        // Кэша ещё нет (самое первое открытие) — один раз ждём Windows.
        m_apps = WinShell::allApps();
        writeAppsCache(m_apps, m_newApps);
        return;
    }
    prefetchApps();
}

void StartWindow::prefetchApps()
{
    if (!m_appsLoaded)
    {
        ensureApps();
        return;
    }
    if (m_appsRefreshing)
        return;
    // Меню «наготове» живёт долго: перечитывать все приложения на каждом открытии незачем
    static QElapsedTimer lastRefresh;
    if (lastRefresh.isValid() && lastRefresh.elapsed() < 10 * 60 * 1000)
        return;
    lastRefresh.start();
    m_appsRefreshing = true;
    QPointer<StartWindow> self(this);
    std::thread([self] {
        // Shell-объекты требуют COM; у потока своя «квартира», с окном он не пересекается.
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        QList<Item> fresh = WinShell::allApps();
        CoUninitialize();
        QMetaObject::invokeMethod(qApp, [self, fresh] {
            if (self)
                self->applyFreshApps(fresh);
        }, Qt::QueuedConnection);
    }).detach();
}

void StartWindow::setAppHidden(const Item& app, bool hide)
{
    {
        const FileLock lock;
        Settings::get().load(); // остальное могли сменить в окне настроек
        Settings::get().setAppHidden(app.path, app.name, hide);
        Settings::get().save();
    }
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
    if (m_view == View::AllApps)
    {
        const int at = m_list->scrollPos();
        showAllApps();
        m_list->restoreScroll(at);
    }
    if (hide)
        m_workspace->offerUndo(TXT("«%1» скрыта, в поиске осталась").arg(app.name), [this, app] { setAppHidden(app, false); });
    else
        m_workspace->showNotice(TXT("«%1» снова во «Всех программах»").arg(app.name));
}

void StartWindow::showAllApps()
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QList<Item> top, shown, hidden;
    for (const Item& it : std::as_const(m_apps))
        (Settings::get().appHidden(it.path) ? hidden : shown) << it;
    for (const Item& it : std::as_const(shown))
        if (const auto f = m_newApps.constFind(it.path); f != m_newApps.cend() && now - *f <= NewAppSecs)
            top << it;
    std::stable_sort(top.begin(), top.end(), [this](const Item& a, const Item& b) { return m_newApps.value(a.path) > m_newApps.value(b.path); });
    top = top.mid(0, 4);
    QList<QPair<int, QString>> sections;
    if (!top.isEmpty())
        sections = {{0, TXT("Недавно установленные")}, {int(top.size()), TXT("По алфавиту")}};
    QList<Item> all = top + shown;
    const int tail = int(all.size());
    if (!hidden.isEmpty()) // последней строкой: раскрыть и вернуть правым кликом
    {
        all << Item{TXT("Скрытые (%1)").arg(hidden.size()),
                    m_hiddenOpen ? QStringLiteral("cmd:menu:hidden:open") : QStringLiteral("cmd:menu:hidden"), {}, {}};
        if (m_hiddenOpen)
            all += hidden;
    }
    m_list->setItems(all, true, TXT("Все программы"), sections, {}, -1, {}, false, tail);
}

void StartWindow::applyFreshApps(const QList<Item>& apps)
{
    m_appsRefreshing = false;
    if (apps.isEmpty())
        return;
    bool same = apps.size() == m_apps.size();
    for (int i = 0; same && i < apps.size(); ++i)
        same = apps[i].path == m_apps[i].path && apps[i].name == m_apps[i].name;
    if (same)
        return;
    // Чего не было в прошлом списке — только что установлено. Много сразу — сменился язык Windows или сам список
    QSet<QString> known, present;
    for (const Item& it : std::as_const(m_apps))
        known.insert(it.path);
    QStringList added;
    for (const Item& it : apps)
    {
        present.insert(it.path);
        if (!known.contains(it.path))
            added << it.path;
    }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    m_newApps.removeIf([&](const auto& it) { return now - it.value() > NewAppSecs || !present.contains(it.key()); });
    if (added.size() <= 8)
        for (const QString& p : std::as_const(added))
            m_newApps.insert(p, now);
    m_apps = apps;
    writeAppsCache(apps, m_newApps);
    // Если список сейчас на экране — обновим его.
    if (m_view == View::AllApps)
        showAllApps();
    else if (m_view == View::Search)
        updateSearch();
}

void StartWindow::setView(View v)
{
    if (v == View::AllApps || v == View::Clipboard)
        leaveBar();
    const bool leavingSearch = m_view == View::Search && v != View::Search;
    const bool changed = m_view != v;
    if (v != View::Tiles)
    {
        endLayerFade();
        setBarFocus(-1);   // Enter теперь для списка
    }
    if ((v == View::Search) != (m_view == View::Search))
        resetTabHover();
    m_view = v;
    if (v != View::Search && !m_searchFocused)
    {
        m_caretTimer->stop();
        update(m_searchRect.adjusted(-4, -4, 4, 4));
    }
    if (v != View::Search)
    {
        m_details->leave();
        m_details->hide();
    }
    m_sidebar->setMode(v == View::AllApps ? Sidebar::Mode::AllApps : v == View::Clipboard ? Sidebar::Mode::Clipboard : Sidebar::Mode::Tiles);
    if (v == View::Clipboard)
    {
        m_workspace->closeFolder();
        m_workspace->hide();
        m_list->hide();
        m_clip->reload();
        m_clip->show();
        ClipboardStore::markSeen();
        m_sidebar->setClipboardDot(false);
    }
    else if (v == View::Tiles)
    {
        m_clip->hide();
        m_list->hide();
        m_workspace->reload();
        m_workspace->show();
    }
    else
    {
        m_workspace->closeFolder();
        m_workspace->hide();
        m_clip->hide();
        m_list->show();
        if (v == View::AllApps)
        {
            m_list->setSingleColumn(false);
            ensureApps();
            m_hiddenOpen = false;
            showAllApps();
        }
    }
    if (m_bar)
        fitBar();
    else if (changed || leavingSearch)
        layoutChildren();   // кнопка «Все приложения», ряд «Недавнее», слои вместо областей поиска
    setFocus();
}

void StartWindow::reloadTiles()
{
    // Не дёргаем раскладку посреди перетаскивания или открытого меню — обновим, когда освободится.
    if (m_busy > 0)
    {
        QTimer::singleShot(300, this, &StartWindow::reloadTiles);
        return;
    }
    if (m_view == View::Tiles)
        m_workspace->reload();
}

void StartWindow::startSearchCaret()
{
    m_caretOn = true;
    m_caretTimer->start();
    update();
}

void StartWindow::mousePressEvent(QMouseEvent* e)
{
    setBarFocus(-1);
    // Есть новая версия — щелчок открывает карточку с описанием; правый — переключатели обновлений
    if ((e->button() == Qt::LeftButton || e->button() == Qt::RightButton) && !m_updateBusy && updateRect().contains(e->position().toPoint()))
    {
        if (m_updateCard && m_updateCard->isVisible())
            m_updateCard->hide();
        else if (e->button() == Qt::LeftButton && m_updateNew)
            showUpdateCard();
        else
            updateMenu();
        return;
    }
    if (e->button() == Qt::LeftButton && m_workspace->toastShown() && m_toastRect.contains(e->position().toPoint()))
    {
        if (m_toastBtn.contains(e->position().toPoint()))
            m_workspace->undoRemove();
        return;
    }
    if (e->button() == Qt::LeftButton)
    {
        if (const int sc = scopeAt(e->position().toPoint()); sc >= 0)
        {
            jumpScope(sc);
            return;
        }
        const int l = layerAt(e->position().toPoint());
        if (l == -2)
        {
            addLayer();
            return;
        }
        if (l == -3)
        {
            layersMenu();
            return;
        }
        if (l >= 0)
        {
            switchLayer(l);
            return;
        }
    }
    // Клик по полю поиска — оно становится активным (курсор), печатать можно сразу.
    if (e->button() == Qt::LeftButton && m_searchRect.contains(e->position().toPoint()))
    {
        m_searchFocused = true;
        setFocus();
        startSearchCaret();
        syncQueries();
        return;
    }
    if (m_searchFocused && m_query.isEmpty() && !m_bar)
    {
        m_searchFocused = false;
        m_caretTimer->stop();
        syncQueries();
        update();
    }
    QWidget::mousePressEvent(e);
}

void StartWindow::prepareHidden()
{
    IconCache::pruneExact();
    for (const Group& g : Config::instance().groups())
        for (const Tab& t : g.tabs)
            for (const Tile& tile : t.tiles)
                if (!tile.isFolder && !tile.isWidget())
                    WinShell::locationOf(tile.item); // кэш: при наведении путь уже готов
    // Один раз рисуем окно в картинку: Qt загрузит шрифты (≈35 мс), иконки, посчитает раскладку.
    // При показе всё это уже готово.
    setFixedSize(targetGeometry().size());
    QImage warm(size(), QImage::Format_ARGB32_Premultiplied);
    warm.fill(Qt::transparent);
    render(&warm);
}

void StartWindow::applySearchRequest(const QString& text)
{
    if (!text.isEmpty())
    {
        setQuery(text);
        update();
        return;
    }
    m_searchFocused = true;
    startSearchCaret();
    syncQueries();
}

void StartWindow::showFromStandby()
{
    const std::optional<QString> find = SearchRequest::take(); // забираем всегда: иначе сработает при следующем Win
    if (isVisible())
    {
        if (find && !find->isEmpty())
        {
            applySearchRequest(*find);
            return;
        }
        const bool other = find && !m_bar;
        closeFromHost(); // второе нажатие — закрыть
        if (other)       // открыто меню, а нажали лупу — поле вместо него
            QTimer::singleShot(120, this, [this] {
                if (!isVisible())
                    popupSearch();
            });
        return;
    }
    // Клик по значку в трее: сначала меню теряет фокус и прячется, сразу за этим приходит сам клик — не открываем снова.
    // Только для этого случая: если меню закрыли клавишей Win, следующее нажатие открывает его сразу.
    if (m_hiddenByFocus && m_hiddenAt.isValid() && m_hiddenAt.elapsed() < 300 && (!find || m_barHidden))
        return;
    if (find)
        return popupSearch(*find);
    WinShell::perfMark("show_req");
    m_firstPaintLogged = false; // замер (если включён): записать и первый кадр после показа
    m_openClock.start();
    m_openSteps.clear();
    if (const QRect at = targetGeometry(); ghostOpacity(at) <= 0)
        startSeeing(at);
    // Пока ждали, могли поменяться плитки (закрепление) и настройки.
    Config::instance().load();
    openStep("файл");
    reloadSettings();
    openStep("настройки");
    m_workspace->reload();
    openStep("плитки");
    popup();
    m_openClock.invalidate();
    m_underSoon = {};
}

void StartWindow::popupSearch(const QString& text)
{
    if (!isVisible())
    {
        m_firstPaintLogged = false;
        m_query.clear();
        m_view = View::Tiles;
        m_bar = true;
        loadQueries();   // до показа: от числа строк зависит высота окна
        Config::instance().load();
        reloadSettings();
        popup();
    }
    applySearchRequest(text);
}

void StartWindow::openRequested()
{
    if (const std::optional<QString> find = SearchRequest::take())
        popupSearch(*find);
    else
        popup();
}

void StartWindow::setQuery(const QString& q)
{
    m_viewBeforeSearch = m_view;
    m_query = q;
    updateSearch();
}

// «Новая группа», «Добавить сайт», «Новая сцена», «Новый слой» из поиска: поиск уходит, дальше — обычное действие меню
void StartWindow::runMenuCommand(const QString& path)
{
    if (path.startsWith(QLatin1String("cmd:menu:hidden"))) // строка «Скрытые» внизу «Всех приложений»
    {
        m_hiddenOpen = !m_hiddenOpen;
        const int at = m_list->scrollPos();
        showAllApps();
        m_list->restoreScroll(at);
        int row = 0;
        while (row < m_list->count() && !m_list->items()[row].path.startsWith(QLatin1String("cmd:menu:hidden")))
            ++row;
        if (m_hiddenOpen) // раскрытое должно быть видно, даже если ушло в следующую колонку
        {
            m_list->selectItem(m_list->count() - 1);
            m_list->selectItem(row + 1);
        }
        else
            m_list->selectItem(row);
        return;
    }
    m_query.clear();
    Skin::s_searchSelected = false;
    leaveBar();   // из поля поиска — в полное меню
    const QString what = path.section(QLatin1Char(':'), 2);
    if (what == QLatin1String("layer"))
        return addLayer();
    setView(View::Tiles);
    // Окошку с вопросом нужен уже показанный набор плиток
    QTimer::singleShot(0, m_workspace, [this, what] { m_workspace->searchAction(what); });
}

void StartWindow::updateSearch()
{
    if (m_query.isEmpty())
    {
        setView(m_viewBeforeSearch);
        return;
    }
    ensureApps();

    startSearchCaret();

    // Сначала закреплённое (включая содержимое папок), потом всё остальное из списка приложений.
    QList<Item> pool;
    for (const Group& g : Config::instance().groups())
        for (const Tab& tab : g.tabs)
            for (const Tile& t : tab.tiles)
            {
                if (t.isWidget())
                    continue;   // плитка-виджет — не ярлык
                if (t.isFolder)
                    pool += t.children;
                else
                    pool.append(t.item);
            }
    pool += m_apps;

    // Ищем и по самому запросу, и по его вариантам: «фото» → «photo», «ыеуфь» → «steam».
    const QStringList vars = SearchExtras::variants(m_query);
    QList<Item> starts, contains;
    QSet<QString> seen;
    for (const Item& it : pool)
    {
        const QString key = it.name.toLower();
        if (seen.contains(key))
            continue;
        bool st = false, hit = false;
        for (const QString& v : vars)
        {
            st |= it.name.startsWith(v, Qt::CaseInsensitive);
            hit |= it.name.contains(v, Qt::CaseInsensitive);
        }
        // Слово внутри названия тоже считается началом: «Effects» в «Adobe After Effects».
        for (const QString& v : vars)
            st |= it.name.contains(QLatin1Char(' ') + v, Qt::CaseInsensitive);
        if (!hit)
            continue;
        seen.insert(key);
        (st ? starts : contains).append(it);
    }
    // Несколько слов — каждое начало слова в названии, в любом порядке («after 2026»)
    if (const QStringList parts = SearchWords::words(m_query); parts.size() > 1)
        for (const Item& it : pool)
        {
            const QString key = it.name.toLower(), name = SearchWords::normalize(it.name);
            if (seen.contains(key) || !std::all_of(parts.cbegin(), parts.cend(), [&name](const QString& w) { return SearchWords::atWordStart(name, w); }))
                continue;
            seen.insert(key);
            contains.append(it);
        }
    // Разделы: калькулятор, «Лучшее совпадение» (Enter запускает его), «Приложения», «Параметры», «Файлы», «Интернет».
    if (m_view != View::Search)
        m_filesView = false;   // новый поиск начинается со «Всех»
    m_scope = m_filesView ? 3 : 0;
    // Недавние проекты Unreal и After Effects по имени; значок — программы, если она нашлась среди приложений
    RecentProjects::refresh();
    m_projects.clear();
    QList<Item> projects;
    for (const RecentProjects::Project& pr : RecentProjects::all())
    {
        bool hit = false;
        for (const QString& v : vars)
            hit |= pr.name.contains(v, Qt::CaseInsensitive);
        if (!hit)
            continue;
        projects.append(RecentProjects::toItem(pr));
        if (Demo::active()) // у выдуманных файлов нет значка Windows
            projects.last().icon = pr.app == RecentProjects::App::Unreal ? QStringLiteral("demo:design") : QStringLiteral("demo:video");
        m_projects.insert(pr.path, pr);
        if (projects.size() >= 5)
            break;
    }
    if (m_view != View::Search)   // начали искать: что сейчас со звуком, темой, Wi-Fi и какие окна открыты
    {
        Commands::refresh(this, [this] { projectsChanged(); });
        OpenWindows::refresh();
    }
    const Commands::Found cmds = Commands::find(m_query);
    // Ничего точного — прощаем опечатку, но это лишь догадка. Слова самого меню («виджет») не угадываем: на них есть команда
    QList<Item> guesses;
    if (starts.isEmpty() && contains.isEmpty()
        && std::none_of(cmds.items.cbegin(), cmds.items.cend(), [](const Item& it) { return Commands::isMenu(it.path); }))
        for (const Item& it : pool)
        {
            const QString key = it.name.toLower();
            if (seen.contains(key) || guesses.size() >= 6 || !SearchExtras::typo(it.name, m_query))
                continue;
            seen.insert(key);
            guesses.append(it);
        }
    m_parts = {starts + contains, SearchExtras::settings(m_query), SearchExtras::top(m_query), SearchExtras::files(m_query),
               SearchExtras::web(m_query), projects, cmds.items, OpenWindows::find(vars), guesses, vars,
               cmds.direct && (starts.isEmpty() || m_query.trimmed().contains(QLatin1Char(' '))),
               Commands::rows(m_query, cmds.items)};
    findFiles();
    showResults(false);
}

bool StartWindow::filesPendingForTest() const
{
    return m_fileSearch && m_fileSearch->pending();
}

// Файлы ищет фон (FileSearch.h): приложения и параметры его не ждут
void StartWindow::findFiles()
{
    if (!FileSearch::searchable(m_query))
    {
        if (m_fileSearch)
            m_fileSearch->cancel();
        m_hits.clear();
        return;
    }
    // Пока идёт новый ответ, остаются те прежние файлы, что подходят и под новый запрос — раздел не мигает
    m_hits = FileSearch::arranged(m_hits, m_query, FileSearch::kInFiles);
    if (!m_fileSearch)
    {
        m_fileSearch = new FileSearch::Searcher(FileSearch::currentSource(), this);
        connect(m_fileSearch, &FileSearch::Searcher::found, this,
                [this](const QString&, const QList<FileSearch::Hit>& hits) { filesArrived(hits); });
    }
    m_fileSearch->request(m_query);
}

void StartWindow::filesArrived(const QList<FileSearch::Hit>& hits)
{
    if (m_view != View::Search)
        return;
    m_hits = hits;
    showResults(true);
}

void StartWindow::showResults(bool keep)
{
    const int wasSelected = m_list->selectedItem();
    const Item was = m_found.items.value(wasSelected);
    const bool wasDefault = wasSelected == SearchExtras::firstChoice(m_found); // выбор не трогали

    m_docs.clear();
    QList<Item> docs;
    const QList<FileSearch::Hit> hits = FileSearch::arranged(m_hits, m_query, FileSearch::kInFiles);
    for (const FileSearch::Hit& h : hits)
    {
        docs.append(Item{h.name, h.path, {}, {}});
        m_docs.insert(h.path, h);
    }
    const SearchParts& parts = m_parts;
    const SearchExtras::Arranged all = SearchExtras::arrange(parts.apps, parts.settings, parts.calc, parts.links, parts.web,
                                                             parts.projects, parts.commands, parts.commandsTop,
                                                             docs.mid(0, FileSearch::kInAll), parts.windows, parts.guesses, parts.rows);
    m_counts[1] = SearchExtras::foundIn(all, 1);
    m_counts[2] = SearchExtras::foundIn(all, 2);
    m_counts[3] = int(parts.projects.size() + docs.size());
    m_found = m_filesView ? SearchExtras::arrangeFiles(parts.projects, docs, parts.links) : all;

    QList<QPair<int, QString>> sections;
    int best = -1;
    QString bestSub;
    for (const SearchExtras::Section& s : std::as_const(m_found.sections))
    {
        QString title;
        switch (s.kind)
        {
        case SearchExtras::Kind::Calc:     title = m_found.items.value(s.first).path.startsWith(QLatin1String("timer:")) ? TXT("Таймер") : TXT("Калькулятор"); break;
        case SearchExtras::Kind::Commands: title = TXT("Команды"); break;
        case SearchExtras::Kind::Best:     title = TXT("Лучшее совпадение"); break;
        case SearchExtras::Kind::Windows:  title = TXT("Открытые окна"); break;
        case SearchExtras::Kind::Apps:     title = TXT("Программы"); break;
        case SearchExtras::Kind::Settings: title = TXT("Параметры"); break;
        case SearchExtras::Kind::Projects: title = TXT("Проекты"); break;
        case SearchExtras::Kind::Docs:     title = TXT("Файлы"); break;
        case SearchExtras::Kind::Guess:    title = TXT("Возможно, вы искали"); break;
        case SearchExtras::Kind::Rows:     title = TXT("Настройки StartMenu"); break;
        case SearchExtras::Kind::Files:
        case SearchExtras::Kind::Web:      break;
        }
        if (s.kind == SearchExtras::Kind::Best)
        {
            best = s.first;
            bestSub = s.origin == SearchExtras::Kind::Web        ? TXT("Поиск в интернете")
                      : s.origin == SearchExtras::Kind::Settings ? TXT("Параметры Windows")
                      : s.origin == SearchExtras::Kind::Projects ? TXT("Проект")
                                                                 : TXT("Программа");
        }
        if (!title.isEmpty())
            sections.append({s.first, title});
    }
    const int links = SearchExtras::linksStart(m_found);
    if (links >= 0)
    {
        // Пока индекс не ответил, «ничего не найдено» не пишем
        if (!SearchExtras::found(m_found) && SearchExtras::firstChoice(m_found) == 0 && !(m_fileSearch && m_fileSearch->pending()))
            sections.append({links, TXT("Ничего не найдено")});
        sections.append({links, TXT("Продолжить поиск")});
    }

    const bool enteringSearch = m_view != View::Search;
    if (enteringSearch)
        resetTabHover();
    m_view = View::Search;
    if (enteringSearch && m_bar)
        fitBar();
    else if (enteringSearch)
        layoutChildren();   // вместо слоёв — области поиска
    else
        layoutScopes();     // счётчики на вкладках меняют их ширину
    if (!keep)
        m_details->leave();
    m_sidebar->setMode(Sidebar::Mode::Tiles);
    m_workspace->closeFolder();
    m_workspace->hide();
    m_clip->hide();
    m_list->show();
    if (keep)
    {
        // Верхняя строка остаётся верхней (приложения и параметры не сдвигаются; если там была только ссылка —
        // на её место встаёт найденный файл), любая другая — той же самой
        int select = wasDefault ? SearchExtras::firstChoice(m_found) : wasSelected;
        for (int k = 0; !wasDefault && wasSelected >= 0 && k < m_found.items.size(); ++k)
            if (m_found.items[k].path == was.path)
            {
                select = k;
                break;
            }
        m_list->updateItems(m_found.items, sections, parts.highlight, best, bestSub, select);
    }
    else
    {
        m_list->setItems(m_found.items, false, QString(), sections, parts.highlight, best, bestSub, true);
        if (const int first = SearchExtras::firstChoice(m_found))
            m_list->selectItem(first);   // Enter не запускает догадку
    }
    // Подсказка Ctrl+4 — только пока клавиша ведёт прямо на эту строку
    m_list->setLinks(links, m_counts[3] ? QString() : QStringLiteral("Ctrl+4"));
    QList<AppList::FileRow> rows;
    int first = -1;
    for (const SearchExtras::Section& section : std::as_const(m_found.sections))
        if (section.kind == SearchExtras::Kind::Docs)
        {
            first = section.first;
            for (int k = 0; k < section.count; ++k)
            {
                const FileSearch::Hit h = m_docs.value(m_found.items[first + k].path);
                rows.append({QDir::toNativeSeparators(QFileInfo(h.path).path()), h.dir});
            }
        }
    m_list->setFiles(first, rows, m_query.trimmed());
    update();
}

int StartWindow::scopeAt(const QPoint& pos) const
{
    if (m_view != View::Search)
        return -1;
    for (int i = 0; i < m_scopeRects.size(); ++i)
        if (m_scopeRects[i].contains(pos))
            return i;
    return -1;
}

void StartWindow::jumpScope(int scope)
{
    // «Файлы» — отдельный список (до 30 файлов), остальные вкладки — переход по общему
    const bool files = scope == 3;
    if (files != m_filesView)
    {
        if (!files && scope > 0 && !m_counts[scope])
            return;
        m_filesView = files;
        showResults(false);
        layoutScopes();
    }
    const int target = SearchExtras::scopeStart(m_found, scope);
    if (target < 0)
        return;
    m_scope = scope;
    m_list->selectItem(target);
    update(m_searchRect.right(), 0, width(), m_searchRect.bottom() + 8);
}

void StartWindow::paintScopes(QPainter& p)
{
    const int active = m_scope;
    QFont f = Skin::current().font(Skin::Font::Meta);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(f);
    const qreal rad = qMin(Theme::TileRadius, 8) * 1.0;
    for (int i = 0; i < m_scopeRects.size(); ++i)
    {
        const QRect r = m_scopeRects[i];
        const bool on = i == active;
        const qreal hot = m_scopeFade.at(i);
        const bool has = i == 0 || i == 3 || m_counts[i] > 0;
        if (hot > 0 && !on)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Skin::faded(Theme::TileHover.color(), hot));
            p.drawRoundedRect(QRectF(r), rad, rad);
        }
        if (on)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::controlFill());
            p.drawRoundedRect(QRectF(r.left() + 8, r.bottom() - 1.5, r.width() - 16, 2), 1, 1);
        }
        QColor c = on ? Theme::TextColor.color() : Skin::mix(Theme::SubText.color(), Theme::TextColor.color(), hot);
        if (!has && !on)
            c = Theme::dimText();   // в результатах такой области нет
        p.setPen(c);
        p.drawText(r, Qt::AlignCenter, scopeLabel(i));
    }
    p.restore();
}

// Tab по плиткам: выбор виден сразу. В поле внутри виджета — Enter на его плитке; оттуда Tab идёт по полям, Esc — назад
bool StartWindow::focusNextPrevChild(bool next)
{
    if (m_bar)
        return true;
    const QWidget* fw = QApplication::focusWidget();
    if (m_view != View::Tiles || (fw && fw != this))
        return QWidget::focusNextPrevChild(next);
    // Круг: плитки → вкладки слоёв → боковая панель → снова плитки
    const int step = next ? 1 : -1;
    QList<int> stops;
    for (int i = 0; i < m_layerRects.size(); ++i)
        if (!m_layerRects[i].isNull())
            stops << i;
    if (!m_layerMore.isNull())
        stops << MoreStop;
    for (int i = 0; i < m_sidebar->buttonCount(); ++i)
        stops << int(m_layerRects.size()) + i;
    if (m_barFocus < 0)
    {
        if (!m_workspace->stepFocus(step) && !stops.isEmpty())
            setBarFocus(next ? stops.first() : stops.last());
        return true;
    }
    const int to = int(stops.indexOf(m_barFocus)) + step;
    setBarFocus(to >= 0 && to < stops.size() ? stops[to] : -1);
    if (m_barFocus < 0 && !m_workspace->stepFocus(step) && !stops.isEmpty())
        setBarFocus(next ? stops.first() : stops.last());   // плиток нет вовсе
    return true;
}

void StartWindow::setBarFocus(int i)
{
    if (i == m_barFocus)
        return;
    m_barFocus = i;
    const int layers = int(m_layerRects.size());
    m_sidebar->setKeyFocus(i >= layers && i != MoreStop ? i - layers : -1);
    update();
}

void StartWindow::keyPressEvent(QKeyEvent* e)
{
    // Сами по себе Ctrl/Shift/Alt выделение не снимают (иначе Ctrl+C после Ctrl+A не сработал бы)
    const int key = e->key();
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta)
        return QWidget::keyPressEvent(e);
    if (key == Qt::Key_Escape && m_updateCard && m_updateCard->isVisible())
        return m_updateCard->hide();
    // Поверх меню открыто окошко («Монитор»): Esc сначала закрывает его. Оно следит за Esc и само, поэтому считаем и гаснущее
    if (key == Qt::Key_Escape)
        for (QWidget* w : QApplication::topLevelWidgets())
            if (auto* fly = qobject_cast<Flyout*>(w); fly && fly->isVisible())
            {
                if (!fly->closing())
                    fly->escape();
                return;
            }
    if (m_queries && !m_queries->isHidden() && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) && m_queries->key(key))
        return;
    if (m_bar)   // плиток, слоёв и виджетов здесь нет: лишние клавиши молчат
    {
        const bool ctrl = e->modifiers() & Qt::ControlModifier;
        const bool plain = m_view != View::Search;
        if (plain && key == Qt::Key_Escape)
        {
            logClose(QStringLiteral("Esc"));
            close();
            return;
        }
        const bool move = key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Left || key == Qt::Key_Right
                          || key == Qt::Key_Return || key == Qt::Key_Enter;
        const bool digit = key >= Qt::Key_1 && key <= Qt::Key_9 && (ctrl || (e->modifiers() & Qt::AltModifier));
        if (key == Qt::Key_F6 || key == Qt::Key_Tab || key == Qt::Key_Backtab || (plain && (move || digit))
            || (digit && key - Qt::Key_1 >= SearchExtras::kScopes))
            return;
    }
    if ((key == Qt::Key_Tab || key == Qt::Key_Backtab) && (e->modifiers() & Qt::ControlModifier))   // Ctrl+Tab — следующий слой
    {
        const int n = int(Config::instance().layouts().size());
        if (n > 1)
            switchLayer((Config::instance().activeLayout() + (key == Qt::Key_Backtab || (e->modifiers() & Qt::ShiftModifier) ? n - 1 : 1)) % n);
        return;
    }
    if (key == Qt::Key_F6)
    {
        cycleFoldFocus(e->modifiers() & Qt::ShiftModifier ? -1 : 1);
        return;
    }
    if (m_barFocus >= 0)
    {
        const int i = m_barFocus, layers = int(m_layerRects.size());
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space)
        {
            if (i == MoreStop)
                layersMenu();
            else if (i < layers)
                switchLayer(i);
            else
                m_sidebar->triggerButton(i - layers);
            return;
        }
        setBarFocus(-1);
        if (key == Qt::Key_Escape)
            return;   // первый Esc только снимает выбор
    }
    if (!m_foldFocus.isEmpty())
    {
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space)
        {
            toggleFold(m_foldFocus);
            return;
        }
        if (key == Qt::Key_Plus || key == Qt::Key_Equal || key == Qt::Key_Minus)   // то же, что колесо над квадратиком
        {
            const FoldRow* row = foldRow();
            FoldTile* tile = row ? row->tile(m_foldFocus) : nullptr;
            if (tile && tile->wheel(key == Qt::Key_Minus ? -1 : 1))
                return;
        }
        WidgetBase* chosen = m_widgets.value(m_foldFocus);
        setFoldFocus({});
        if (key == Qt::Key_Escape)
            return;   // первый Esc только снимает выбор виджета
        if (key == Qt::Key_Down && chosen && !chosen->isTiled() && chosen->enterKeys())
            return;
    }
    // Ctrl+A — выделить весь текст поиска; Ctrl+C / Ctrl+X — скопировать / вырезать его
    const bool selected = Skin::s_searchSelected && !m_query.isEmpty();
    Skin::s_searchSelected = false;
    if (e->matches(QKeySequence::SelectAll))
    {
        Skin::s_searchSelected = !m_query.isEmpty();
        update();
        return;
    }
    if (e->matches(QKeySequence::Copy) || e->matches(QKeySequence::Cut))
    {
        if (!m_query.isEmpty())
        {
            QGuiApplication::clipboard()->setText(m_query);
            if (e->matches(QKeySequence::Cut))
            {
                m_query.clear();
                updateSearch();
            }
        }
        Skin::s_searchSelected = selected && !e->matches(QKeySequence::Cut); // после копирования выделение остаётся
        update();
        return;
    }
    if (selected)
    {
        // Выделено всё: стирание очищает, вставка и печать заменяют текст целиком
        if (key == Qt::Key_Backspace || key == Qt::Key_Delete)
        {
            m_query.clear();
            updateSearch();
            return;
        }
        const QString t = e->text();
        if (e->matches(QKeySequence::Paste) || (!t.isEmpty() && t.at(0).isPrint() && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier))))
            m_query.clear();
    }
    update();
    // Фокус в правой части поиска: стрелки, Enter и Esc — её; печать и стирание возвращают к списку
    if (m_view == View::Search && m_details->hasKeys())
    {
        if (m_details->key(key))
            return;
        if (key == Qt::Key_Backspace || (!e->text().isEmpty() && e->text().at(0).isPrint()))
            m_details->leave();
    }
    else if (m_view == View::Search && m_details->isVisibleTo(this) && key == Qt::Key_Right
             && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier)))
    {
        m_details->enter();
        return;
    }
    switch (e->key())
    {
    case Qt::Key_Escape:
        if (m_workspace->cancelDrag())
        {
        }
        else if (QWidget* fw = QApplication::focusWidget(); fw && fw != this && m_workspace->isAncestorOf(fw))
            fw->clearFocus();   // первый Escape снимает фокус с виджета внутри меню, второй закроет меню
        else if (m_searchFocused && m_query.isEmpty())
        {
            m_searchFocused = false;
            m_caretTimer->stop();
            syncQueries();
            update();
        }
        else if (m_view == View::Search)
        {
            m_query.clear();
            setView(m_viewBeforeSearch);
        }
        else if (m_workspace->closeFolder())
        {
        }
        else if (m_view == View::AllApps || m_view == View::Clipboard)
            setView(View::Tiles);
        else
        {
            logClose(QStringLiteral("Esc"));
            close();
        }
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (e->isAutoRepeat() && m_view == View::Search)
            return;   // держат Enter — это не второе нажатие (выключение спрашивает дважды)
        if (m_view == View::Clipboard)
            m_clip->activateSelected();
        else if (m_view != View::Tiles)
            m_list->activateSelected();
        else
            m_workspace->activateFocus();
        return;
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Left:
    case Qt::Key_Right:
    {
        const int dx = e->key() == Qt::Key_Left ? -1 : e->key() == Qt::Key_Right ? 1 : 0;
        const int dy = e->key() == Qt::Key_Up ? -1 : e->key() == Qt::Key_Down ? 1 : 0;
        if (m_view == View::Clipboard)
            m_clip->moveSelection(dy ? dy : dx);
        else if (m_view != View::Tiles)
            m_list->moveSelection(dx, dy);
        else
            m_workspace->moveFocus(dx, dy);
        return;
    }
    case Qt::Key_Delete:
    case Qt::Key_F2:
        // Только на плитках с пустым полем поиска: в поиске Delete стирает текст
        if (m_view == View::Tiles && m_query.isEmpty() && !e->isAutoRepeat() && !e->modifiers()
            && (!QApplication::focusWidget() || QApplication::focusWidget() == this))
        {
            if (e->key() == Qt::Key_Delete)
                m_workspace->focusRemove();
            else
                m_workspace->focusRename();
            return;
        }
        break;
    case Qt::Key_Z:
        // Пока сообщение на виду — отовсюду; после — только на плитках, где видно, что вернулось
        if ((e->modifiers() & Qt::ControlModifier) && m_workspace->undoAvailable()
            && (m_workspace->toastShown() || (m_view == View::Tiles && !m_bar)))
        {
            m_workspace->undoRemove();
            return;
        }
        if ((e->modifiers() & Qt::ControlModifier) && m_view == View::Tiles && !m_bar && !m_workspace->toastShown())
        {
            m_workspace->showNotice(TXT("Больше нечего возвращать"));
            return;
        }
        break;
    case Qt::Key_1: case Qt::Key_2: case Qt::Key_3: case Qt::Key_4: case Qt::Key_5:
    case Qt::Key_6: case Qt::Key_7: case Qt::Key_8: case Qt::Key_9:
        // Alt+цифра — к группе с этим номером (находка 11); Ctrl+цифра — переключить рабочее пространство; в поиске Ctrl+1…4 — к области результатов
        if ((e->modifiers() & Qt::AltModifier) && !(e->modifiers() & Qt::ControlModifier))
        {
            if (m_view == View::Tiles)
                m_workspace->focusGroupNumber(e->key() - Qt::Key_0);
            return;
        }
        if (e->modifiers() & Qt::ControlModifier)
        {
            const int i = e->key() - Qt::Key_1;
            if (m_view == View::Search && i < SearchExtras::kScopes)
            {
                jumpScope(i);
                return;
            }
            if (i < Config::instance().layouts().size())
            {
                switchLayer(i);
            }
            return;
        }
        break;
    case Qt::Key_Backspace:
        if (!m_query.isEmpty())
        {
            if (e->modifiers() & Qt::ControlModifier)
                m_query.clear();
            else
                m_query.chop(1);
            updateSearch();
        }
        return;
    default:
        break;
    }

    // Ctrl+V — вставить текст из буфера в поиск.
    if (e->matches(QKeySequence::Paste))
    {
        const QString clip = QGuiApplication::clipboard()->text().simplified();
        if (!clip.isEmpty())
        {
            if (m_view != View::Search)
                m_viewBeforeSearch = m_view;
            m_query += clip;
            updateSearch();
        }
        return;
    }
    // Любой печатный символ начинает поиск — поле ввода не нужно.
    const QString text = e->text();
    if (!text.isEmpty() && text.at(0).isPrint() && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier)))
    {
        if (m_view != View::Search)
            m_viewBeforeSearch = m_view;
        if (!(m_query.isEmpty() && text.trimmed().isEmpty())) // пробел в начале игнорируем
        {
            m_query += text;
            updateSearch();
        }
        return;
    }
    QWidget::keyPressEvent(e);
}

// Строку из «Всех приложений» или поиска потянули мышью: переключаемся на плитки
// и запускаем перетаскивание — бросить можно в любую группу, на плитку (папка) или в пустое место.
void StartWindow::startDragToTiles(const Item& item)
{
    leaveBar();   // бросать некуда, пока нет плиток
    setBusy(true);
    m_query.clear();
    setView(View::Tiles);

    auto* mime = new QMimeData;
    mime->setData(QString::fromLatin1(Workspace::itemMime()),
                  QJsonDocument(QJsonObject{{"name", item.name}, {"path", item.path}, {"args", item.args}, {"icon", item.icon}})
                      .toJson(QJsonDocument::Compact));
    auto* drag = new QDrag(m_workspace);
    drag->setMimeData(mime);
    const QPixmap pm = m_icons->get(item, Theme::IconMedium, devicePixelRatioF());
    if (!pm.isNull())
    {
        drag->setPixmap(pm);
        drag->setHotSpot(QPoint(Theme::IconMedium / 2, Theme::IconMedium / 2));
    }
    drag->exec(Qt::CopyAction);
    setBusy(false);
}

void StartWindow::powerMenu(const QPoint& globalPos)
{
    setBusy(true);
    QMenu menu(this);
    // Пункты — те, что выбраны в настройках («Поведение» → «Меню кнопки питания»), в порядке как в Windows
    const Settings& st = Settings::get();
    using P = WinShell::Power;
    struct Entry { bool on; const QString text; P action; };
    const Entry entries[] = {
        {st.powerLock, TXT("Блокировка"), P::Lock},
        {st.powerSignOut, TXT("Выход из системы"), P::SignOut},
        {st.powerSleep, TXT("Спящий режим"), P::Sleep},
        {st.powerHibernate && WinShell::hibernateAvailable(), TXT("Гибернация"), P::Hibernate},
        {WinShell::updateRestartPending(), TXT("Обновить и перезагрузить"), P::UpdateRestart}, // только пока обновление ждёт
        {st.powerRestart, TXT("Перезагрузка"), P::Restart},
        {st.powerShutdown, TXT("Завершение работы"), P::Shutdown},
    };
    int prevBlock = -1;
    for (const Entry& e : entries)
    {
        if (!e.on)
            continue;
        // Разделители между блоками: сеанс | сон | выключение
        const int block = e.action <= P::SignOut ? 0 : e.action <= P::Hibernate ? 1 : 2;
        if (prevBlock >= 0 && block != prevBlock)
            menu.addSeparator();
        prevBlock = block;
        menu.addAction(e.text)->setData(int(e.action));
    }
    if (menu.isEmpty()) // всё выключили — хотя бы «Завершение работы»
        menu.addAction(TXT("Завершение работы"))->setData(int(P::Shutdown));

    // Меню справа от кнопки, нижним краем на уровне кнопки.
    const QSize sz = menu.sizeHint();
    QAction* chosen = menu.exec(QPoint(globalPos.x() + 8, globalPos.y() + Theme::SidebarButton - sz.height()));
    setBusy(false);
    if (!chosen)
        return;

    close();
    const auto action = WinShell::Power(chosen->data().toInt());
    // Чуть позже: меню успевает скрыться, прежде чем экран погаснет или заблокируется
    QTimer::singleShot(250, [action] { WinShell::power(action); });
}

void StartWindow::setBusy(bool busy)
{
    m_busy = qMax(0, m_busy + (busy ? 1 : -1));
    if (m_busy == 0 && m_closePending)
    {
        QTimer::singleShot(0, this, &QWidget::close);
        return;
    }
    if (m_busy == 0 && isVisible())
    {
        activateWindow();
        setFocus();
        // Пока было открыто меню, пользователь мог кликнуть мимо — проверим чуть позже.
        QTimer::singleShot(100, this, &StartWindow::checkFocus);
    }
}

// ---------- изменение размера мышью ----------
// Тянуть можно за верхний, левый и правый края (и верхние углы). Нижний край прижат к панели задач.
// Если меню по центру, ширина меняется симметрично — меню остаётся по центру.

int StartWindow::edgesAt(const QPoint& local) const
{
    constexpr int zone = 6;
    if (!rect().contains(local))
        return 0;
    int edges = 0;
    if (local.x() < zone && !Settings::get().panelLeft()) // край у панели — на месте
        edges |= EdgeLeft;
    else if (local.x() >= width() - zone && !Settings::get().panelRight())
        edges |= EdgeRight;
    if (Settings::get().panelHangs() ? local.y() >= height() - zone : local.y() < zone)
        edges |= EdgeTop; // свободный край: у панели сверху это нижний
    return edges;
}

void StartWindow::setEdgeCursor(int edges)
{
    if (edges == m_cursorEdges)
        return;
    if (m_cursorEdges)
        QApplication::restoreOverrideCursor();
    m_cursorEdges = edges;
    if (!edges)
        return;
    Qt::CursorShape shape = Qt::SizeHorCursor;
    if (edges == EdgeTop)
        shape = Qt::SizeVerCursor;
    else if (edges == (EdgeTop | EdgeLeft))
        shape = Settings::get().panelHangs() ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor;
    else if (edges == (EdgeTop | EdgeRight))
        shape = Settings::get().panelHangs() ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
    QApplication::setOverrideCursor(shape);
}

void StartWindow::resizeTo(const QPoint& globalPos)
{
    const QPoint d = globalPos - m_resizePress;
    const QRect g = m_resizeStart;
    const QRect avail = menuArea(screen());
    const bool centered = Settings::get().position != Settings::Position::Left && !Settings::get().panelSide();

    int w = g.width();
    int h = g.height();
    if (m_resizeEdges & EdgeRight)
        w += centered ? 2 * d.x() : d.x();
    if (m_resizeEdges & EdgeLeft)
        w -= centered ? 2 * d.x() : d.x();
    if (m_resizeEdges & EdgeTop)
        h += Settings::get().panelHangs() ? d.y() : -d.y();
    w = std::clamp(w, 600, qMax(600, avail.width() - 2 * Theme::BottomGap));
    h = std::clamp(h, 300, qMax(300, avail.height() - 2 * Theme::BottomGap - FoldLayout::reserve(m_foldRowsNow)));

    int x = g.x();
    if (centered)
        x = g.center().x() + 1 - w / 2;
    else if (m_resizeEdges & EdgeLeft)
        x = g.right() + 1 - w;
    const int y = Settings::get().panelHangs() ? g.y() : g.bottom() + 1 - h;

    // Мышь присылает сотни движений в секунду — применяем только последнее, не чаще раза за проход событий
    m_resizeTarget = QRect(x, y, w, h);
    if (m_resizeQueued)
        return;
    m_resizeQueued = true;
    QTimer::singleShot(0, this, &StartWindow::applyResizeTarget);
}

void StartWindow::applyResizeTarget()
{
    if (!m_resizeQueued)
        return;
    m_resizeQueued = false;
    const QRect r = m_resizeTarget;
    if (r == geometry())
        return;
    Theme::WindowWidth = r.width();
    if (m_resizeEdges & EdgeTop)   // высоту мог урезать ряд свёрнутых виджетов — без руки человека её не запоминаем
        Theme::WindowHeight = r.height();
    m_home = r;
    // Размер и место — одним вызовом: два шага (сначала размер, потом сдвиг) давали кадр со старым местом,
    // и при растягивании от центра меню дрожало
    setMinimumSize(0, 0);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    setGeometry(r);
    setFixedSize(r.size());
}

// Виджет отпустили на новом месте или с новым размером: кладём это в файл настроек
// (свежий файл — его мог менять диалог настроек)
void StartWindow::writeWidgetCfg(const QString& id, const std::function<void(WidgetCfg&)>& change)
{
    {
        const FileLock lock;
        Settings::get().load();
        change(Settings::get().editWidget(id));
        Settings::get().syncWidgetStack(id);
        Settings::get().save();
    }
    if (!qEnvironmentVariableIsEmpty("STARTMENU_SETTINGS_FILE"))
        return;   // самопроверка со своим файлом — настоящую программу не тревожим
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
}

void StartWindow::saveWidgetCfg(const QString& id, const std::function<void(WidgetCfg&)>& change, bool onlyThisBackdrop)
{
    writeWidgetCfg(id, change);
    syncWidgets();     // новый размер мог сдвинуть соседей в колонке
    if (!onlyThisBackdrop)
    {
        refreshBackdrop(); // под панелью теперь другая часть экрана — снимок для размытия надо обновить
        return;
    }
    // Тянули один виджет: прячем только его (меню не мигает), снимаем фон под ним заново
    for (WidgetBase* w : std::as_const(m_widgets))
        if (w->id() == id)
            regrabWidgetBackdrop(w);
}

void StartWindow::finishResize()
{
    applyResizeTarget();   // последнее движение мыши могло ещё не примениться
    const bool tall = m_resizeEdges & EdgeTop;
    IconCache::s_persistExact = true;
    m_resizeEdges = 0;
    setEdgeCursor(0);
    // Берём свежий файл (его могло поменять окно настроек) и меняем в нём только размер.
    const int w = width(), h = tall ? height() : Theme::WindowHeight;
    {
        const FileLock lock; // прочитать-поменять-записать одним куском: окно настроек не вклинится
        Settings::get().load();
        Settings::get().width = w;
        Settings::get().height = h;
        // Свободные виджеты остались на своих местах экрана — запоминаем их смещение от нового угла меню
        for (auto it = m_freeHold.cbegin(); it != m_freeHold.cend(); ++it)
        {
            const WidgetBase* fw = m_widgets.value(it.key());
            const QPoint abs = fw && fw->placement() == 3 ? fw->plannedGeometry().topLeft() : it.value();
            const QPoint off = abs - geometry().topLeft();
            Settings::get().editWidget(it.key()).pos = WidgetPos{true, off.x(), off.y()};
            Settings::get().syncWidgetStack(it.key());
        }
        Settings::get().save();
    }
    m_freeHold.clear();
    m_workspace->update();   // иконки — снова точного размера (пока тянули, они масштабировались)
    Theme::WindowWidth = w;
    Theme::WindowHeight = h;
    // Открытое окно настроек должно увидеть новый размер, иначе при следующей правке вернёт старый.
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
    updateHome();   // стало уже — ряду квадратиков могла понадобиться вторая строка
    refreshBackdrop();
}

bool StartWindow::eventFilter(QObject* watched, QEvent* e)
{
    const auto type = e->type();
    // Фильтр стоит на всём приложении и видит каждое событие (таймеры, отрисовку) — сначала дешёвая проверка типа.
    if (type == QEvent::KeyPress || type == QEvent::KeyRelease)
    {
        // Пока зажат Alt, на группах видны номера. Ctrl+Alt (AltGr) не считаем
        const auto* ke = static_cast<QKeyEvent*>(e);
        const auto* child = qobject_cast<QWidget*>(watched);
        if (ke->key() == Qt::Key_Alt && !ke->isAutoRepeat() && child && child->window() == this)
            m_workspace->showNumbers(type == QEvent::KeyPress && m_view == View::Tiles && !(ke->modifiers() & Qt::ControlModifier));
        return false;
    }
    if ((type == QEvent::Paint || type == QEvent::Hide) && !m_menuGlass.isEmpty())
    {
        if (const auto it = m_menuGlass.find(watched); it != m_menuGlass.end())
        {
            if (type == QEvent::Hide)
                m_menuGlass.erase(it);
            else if (auto* menu = static_cast<QMenu*>(watched); !it->isNull())
            {
                QPainter p(menu); // пункты меню рисует следом само
                GlassPane::paint(p, QRectF(menu->rect()), 8, it->face(menu->geometry(), 8));
            }
        }
        return false;
    }
    if (type != QEvent::Polish && type != QEvent::Show && type != QEvent::MouseMove && type != QEvent::MouseButtonPress
        && type != QEvent::MouseButtonRelease && type != QEvent::Enter)
        return false;
    if (type == QEvent::Enter)
    {
        // Курсор вошёл на плитки или боковую панель — самому меню об этом не сообщают, движения может и не быть
        auto* child = qobject_cast<QWidget*>(watched);
        if (child && child != this && child->window() == this && !m_resizeEdges && m_busy <= 0)
            hoverAt(mapFromGlobal(static_cast<QEnterEvent*>(e)->globalPosition().toPoint()));
        return false;
    }
    // Все всплывающие меню (питание, ПКМ) — полупрозрачные, со стеклом Windows и скруглёнными углами.
    if (auto* menu = qobject_cast<QMenu*>(watched))
    {
        if (type == QEvent::Polish)
        {
            menu->setAttribute(Qt::WA_TranslucentBackground);
            menu->setWindowFlag(Qt::FramelessWindowHint);
        }
        else if (type == QEvent::Show && Settings::get().skin == 4 && Settings::get().effect == Settings::Effect::Liquid)
        {
            // Стиль «Стекло»: меню — такая же пластина, как окно
            menu->setStyleSheet(QStringLiteral("QMenu { background: transparent; border: 1px solid transparent; }"));
            m_menuGlass[menu].grab(menu->geometry());
            WinShell::setAcrylic(menu, false, QColor());
            WinShell::setRoundCorners(menu, true); // иначе тень Windows остаётся с прямыми углами
        }
        else if (type == QEvent::Show)
        {
            WinShell::setAcrylic(menu, true, Theme::Rgba::from(Theme::MenuBg.color(), 110).color());
            WinShell::setRoundCorners(menu, true);
        }
        return false;
    }
    if (type != QEvent::MouseMove && type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease)
        return false;
    auto* w = qobject_cast<QWidget*>(watched);
    if (!w || w->window() != this)
        return false;
    auto* me = static_cast<QMouseEvent*>(e);
    const QPoint global = me->globalPosition().toPoint();

    if (m_resizeEdges)
    {
        if (type == QEvent::MouseMove)
            resizeTo(global);
        else if (type == QEvent::MouseButtonRelease && me->button() == Qt::LeftButton)
            finishResize();
        return true;
    }
    if (m_busy > 0 || m_bar)
        return false;

    const int edges = edgesAt(mapFromGlobal(global));
    if (type == QEvent::MouseMove && me->buttons() == Qt::NoButton)
    {
        setEdgeCursor(edges);
        if (w != this)   // курсор ушёл на плитки или боковую панель — самому меню об этом не сообщают
            hoverAt(mapFromGlobal(global));
        return edges != 0;
    }
    if (type == QEvent::MouseButtonPress && me->button() == Qt::LeftButton && edges)
    {
        m_resizeEdges = edges;
        IconCache::s_persistExact = false; // пока тянем — промежуточные размеры иконок на диск не пишем
        m_resizeStart = geometry();
        m_resizePress = global;
        m_freeHold.clear();
        for (const WidgetBase* fw : std::as_const(m_widgets))
            if (fw->isVisible() && fw->placement() == 3)
            {
                const QRect g = fw->plannedGeometry();
                m_freeHold.insert(fw->id(), g.topLeft());
                // К какому краю меню виджет ближе: x — левый (0) / правый (1), y — верхний (0) / нижний (1)
                const QPoint c = g.center(), mc = m_resizeStart.center();
                m_freeAnchor.insert(fw->id(), QPoint(c.x() > mc.x() ? 1 : 0, c.y() > mc.y() ? 1 : 0));
            }
        return true;
    }
    return false;
}

void StartWindow::checkFocus()
{
    if (!isVisible() || !m_focusTimer->isActive())
        return;
    if (m_fileDrag)
    {
        if (WinShell::mouseButtonDown())
            return;
        m_fileDrag = false;
        if (!QApplication::widgetAt(QCursor::pos())) // бросили мимо или передумали
        {
            logClose(QStringLiteral("файл бросили мимо меню"));
            close();
            return;
        }
        m_openedAt.start(); // дальше — как только что открытое
        m_regrabs = 0;
        WinShell::forceForeground(this);
        activateWindow();
        setFocus();
        return;
    }
    if (m_busy > 0)
    {
        // «Занято», а ни меню, ни диалога, ни зажатой кнопки нет уже ~1,5 с — метку забыли снять, снимаем сами
        if (!QApplication::activePopupWidget() && !QApplication::activeModalWidget() && QApplication::mouseButtons() == Qt::NoButton)
        {
            if (++m_busyStale < 6)
                return;
            m_busy = 0;
            WinShell::log(QStringLiteral("метка «занято» зависла — сброшена"));
        }
        else
        {
            m_busyStale = 0;
            return;
        }
    }
    m_busyStale = 0;
    // Нажали мимо меню — закрываемся, у кого бы ни был фокус (в момент клика он может быть «ни у кого» или вернуться к нам)
    if (m_clickedAway)
    {
        logClose(QStringLiteral("клик мимо меню"));
        m_hiddenByFocus = true;
        close();
        return;
    }
    if (WinShell::foregroundIsOurs())
    {
        m_wasActive = true;
        return;
    }
    const quintptr fg = WinShell::foregroundWindow();
    const qint64 sinceOpen = m_openedAt.isValid() ? m_openedAt.elapsed() : 1000000;
    // Фокус «ни у кого» (кнопка мыши ещё зажата после клика по «Пуску», окно переключается) —
    // это не уход пользователя: забираем фокус, а если не выходит — просто ждём.
    if (!fg)
    {
        if (m_regrabs < 8)
        {
            ++m_regrabs;
            WinShell::forceForeground(this);
            activateWindow();
        }
        return;
    }
    // Поиск и «Пуск» самой Windows (SearchHost, StartMenuExperienceHost…) после нажатия Win
    // ещё секунду-две пытаются забрать фокус — это не действие пользователя.
    const QString who = WinShell::describeWindow(fg);
    const bool shellPopup = who.startsWith(QStringLiteral("SearchHost.exe")) || who.startsWith(QStringLiteral("StartMenuExperienceHost.exe"))
                            || who.startsWith(QStringLiteral("ShellExperienceHost.exe")) || who.contains(QStringLiteral("XamlExplorerHostIslandWindow"))
                            // родная панель при нажатии Win тоже тянет фокус на себя (при нашей панели она спрятана)
                            || (who.contains(QStringLiteral("Shell_TrayWnd")) && Settings::get().taskbarEnabled);
    // Фокус «украло» служебное окно (оверлей записи экрана, уведомление) или что-то перехватило его
    // в первые 0,6 с после открытия без клика пользователя — забираем фокус обратно, а не закрываемся.
    const bool userClick = WinShell::mouseButtonDown();
    const bool justOpened = sinceOpen < 600;
    // Игра на весь экран (WoW и др.) через полсекунды после открытия сама забирает фокус обратно —
    // пользователь при этом ничего не нажимал. Без клика и Alt+Tab это не «ушёл», а «отобрали».
    // Игра с захваченной мышью даёт «зажатую кнопку» без реального клика, поэтому её не учитываем
    const bool gameTookBack = fg == m_prevForeground && sinceOpen < 3000 && !WinShell::switchKeysDown();
    if ((shellPopup && sinceOpen < 2500 && m_regrabs < 10) ||
        (!userClick && m_regrabs < 4 && (WinShell::isPassiveWindow(fg) || justOpened)) ||
        (gameTookBack && m_regrabs < 8))
    {
        ++m_regrabs;
        WinShell::log(QStringLiteral("фокус перехватил %1 — забираю обратно").arg(who));
        // Родной «Пуск» или поиск Windows всё-таки открылся (под нагрузкой Windows иногда отдаёт ему Win или клик,
        // не дождавшись нашего перехвата) — закрываем его, как Esc, иначе он висит поверх и спорит за фокус.
        if (who.startsWith(QStringLiteral("SearchHost.exe")) || who.startsWith(QStringLiteral("StartMenuExperienceHost.exe")))
            WinShell::dismissForeground();
        WinShell::forceForeground(this);
        activateWindow();
        return;
    }
    // Если фокус так и не получили, закрываемся, когда пользователь переключился куда-то ещё
    // или кликнул в окно, где был до меню.
    if (m_wasActive || fg != m_prevForeground || userClick)
    {
        logClose(QStringLiteral("фокус ушёл к %1%2").arg(who, userClick ? QStringLiteral(" (клик)") : QString()));
        m_hiddenByFocus = true; // см. showFromStandby: клик по трею сразу после этого не должен открыть меню снова
        close();
    }
}

bool StartWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result)
{
#ifdef _WIN32
    if (const MSG* m = static_cast<const MSG*>(message); m->message == WinShell::liveMessage()) // ползунок ведут в окне настроек
    {
        const int blur = Settings::get().blurRadius;
        Settings::get().takeBackground(unsigned(m->wParam));
        if (isVisible())
            tuneBackground(Settings::get().blurRadius != blur, true);
        *result = 0;
        return true;
    }
#endif
    if (!m_clickedAway && m_busy == 0 && isVisible() && WinShell::isClickElsewhere(message))
    {
        m_clickedAway = true;
        QTimer::singleShot(0, this, &StartWindow::checkFocus);
    }
#ifdef _WIN32
    // Сменили обои: стиль Fluent берёт оттенок у них. Картинку Windows дописывает чуть позже сообщения
    if (const MSG* m = static_cast<const MSG*>(message); m->message == WM_SETTINGCHANGE && m->wParam == SPI_SETDESKWALLPAPER)
        QTimer::singleShot(900, this, [this] {
            if (PaperTint::changed())
                reloadSettings();
        });
#endif
    return QWidget::nativeEvent(type, message, result);
}

bool StartWindow::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip)
    {
        const auto* he = static_cast<QHelpEvent*>(e);
        const int l = layerAt(he->pos());
        if (const int sc = scopeAt(he->pos()); sc >= 0)
            QToolTip::showText(he->globalPos(), TXT("Перейти к области результатов · Ctrl+%1").arg(sc + 1), this);
        else if (l == -2)
            QToolTip::showText(he->globalPos(), TXT("Новая страница плиток · Ctrl+1…9"), this);
        else if (l == -3)
            QToolTip::showText(he->globalPos(), TXT("Ещё слои"), this);
        else if (l >= 0)
            QToolTip::showText(he->globalPos(), TXT("Слой «%1» · Ctrl+%2 · колёсико — листать, правый клик — переименовать")
                                                    .arg(Config::instance().layouts()[l].name).arg(l + 1), this);
        else
            QToolTip::hideText();
        return true;
    }
    if (e->type() == QEvent::Leave && !m_resizeEdges)
        setEdgeCursor(0);
    if (e->type() == QEvent::WindowActivate)
        m_wasActive = true;
    else if (e->type() == QEvent::WindowDeactivate)
    {
        m_workspace->showNumbers(false);   // Alt отпустят уже не у нас
        if (m_busy == 0)
            QTimer::singleShot(0, this, &StartWindow::checkFocus);
    }
    return QWidget::event(e);
}


// ---------- виджеты внутри меню ----------

QSize StartWindow::widgetMinCells(const QString& id)
{
    const WidgetInfo* info = WidgetRegistry::find(id);
    if (!info)
        return {2, 2};
    // Номинальная ячейка 46: от настоящей (адаптивной) считать нельзя — ячейка зависит от плиток, плитки от minCells
    constexpr int Nominal = 46;
    const QSize m = ensureWidget(*info)->minSize();
    return QSize(std::clamp((m.width() + Nominal - 1) / Nominal, 2, 16), std::clamp((m.height() + Nominal - 1) / Nominal, 2, 8));
}

QSize StartWindow::widgetCellsFor(const QString& id)
{
    const WidgetInfo* info = WidgetRegistry::find(id);
    if (!info)
        return {2, 2};
    WidgetBase* w = ensureWidget(*info);
    QSize px = w->isVisible() ? w->size() : w->defaultSize();
    if (w->isFolded())   // свёрнутый встаёт в меню своим полным размером
    {
        const QSize set = Settings::get().widgetCfg(id).size, def = w->defaultSize();
        px = QSize(set.width() > 0 ? set.width() : def.width(), set.height() > 0 ? set.height() : def.height());
    }
    const int cell = std::max(Theme::Cell, 32);
    const QSize cells(std::clamp(int(std::lround(double(px.width()) / cell)), 2, 16),
                      std::clamp(int(std::lround(double(px.height()) / cell)), 2, 8));
    return cells.expandedTo(widgetMinCells(id));
}

void StartWindow::setupDocking()
{
    m_workspace->widgetFor = [this](const QString& id) -> QWidget* {
        const WidgetInfo* info = WidgetRegistry::find(id);
        if (!info || id == m_tearing)
            return nullptr;
        WidgetBase* w = ensureWidget(*info);
        w->setDocked(m_workspace);
        return w;
    };
    m_workspace->widgetReleased = [this](const QString& id) {
        if (WidgetBase* w = m_widgets.value(id); w && w->isDocked())
            w->setDocked(nullptr);
    };
    m_workspace->minCellsFor = [this](const QString& id) { return widgetMinCells(id); };
    m_workspace->layerDrop = [this](const QPoint& global, bool hover) {
        const int l = layerAt(mapFromGlobal(global));
        const int over = l >= 0 && l != Config::instance().activeLayout() ? l : -1;
        if (const int now = hover ? over : -1; now != m_layerDrop)
        {
            m_layerDrop = now;
            for (const QRect& r : std::as_const(m_layerRects))
                update(r.adjusted(-2, -2, 2, 4));
        }
        return over;
    };
    m_workspace->widgetCells = [this](const QString& id) { return widgetCellsFor(id); };
    m_workspace->widgetAdopt = [this](const QString& id) {
        if (WidgetBase* w = m_widgets.value(id); w && !w->isDocked())
            w->hide();
        // Только запись: плитку ставит сама рабочая область сразу после этого
        writeWidgetCfg(id, [](WidgetCfg& c) {
            if (c.mode >= 1 && c.mode <= 3)
                c.back = c.mode;
            c.mode = 4;
        });
    };

    // Плитки пропали вместе с группой или вкладкой — виджет возвращается туда, где был до меню
    connect(m_workspace, &Workspace::widgetTilesRemoved, this, [this](const QStringList& ids) {
        for (const QString& id : ids)
        {
            if (WidgetBase* w = m_widgets.value(id); w && w->isDocked())
                w->setDocked(nullptr);
            saveWidgetCfg(id, [](WidgetCfg& c) {
                if (c.mode == 4)
                    c.mode = std::clamp(c.back, 1, 3);
            }, false);
        }
    });
    connect(m_workspace, &Workspace::deskToggleRequested, this, &StartWindow::deskToggleRequested);
    connect(m_workspace, &Workspace::widgetAdded, this, [this](const QString& id, bool ok) {
        if (!ok)   // в меню не встал — рядом с меню
        {
            undockToWindow(id, WidgetCatalog::DefaultMenuMode, {});
            return;
        }
        m_workspace->placeDocked();
        syncWidgets();
        refreshBackdrop();
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
    });
    connect(m_workspace, &Workspace::widgetUndock, this, [this](const QString& id, int mode, const QPoint& topLeft, const QStringList& rest) {
        undockToWindow(id, mode, topLeft, rest);
    });
    // Отрыв: плитку вытащили за край — дальше за курсором едет уже окно виджета
    connect(m_workspace, &Workspace::widgetTearOff, this, [this](const QString& id, const QPoint& global, const QPoint& grab) {
        WidgetBase* w = m_widgets.value(id);
        if (!w)
            return;
        m_tearing = id;
        m_tearOffset = grab;
        const QSize sz = w->size();
        w->setDocked(nullptr);
        w->resize(sz);
        w->move(global - grab);
        w->setWindowOpacity(windowOpacity() * 0.92);
        w->show();
        w->raise();
    });
    connect(m_workspace, &Workspace::widgetDragMoved, this, [this](const QString& id, const QPoint& global) {
        if (id != m_tearing)
            return;
        if (WidgetBase* w = m_widgets.value(id))
        {
            w->move(global - m_tearOffset);
            updateEdgeTarget(id, global);
            w->setWindowOpacity(windowOpacity() * (m_deskDrop.isValid() ? 0.75 : 0.92));
        }
    });
    m_workspace->tearOffToDesk = [this] {
        const QRect at = std::exchange(m_deskDrop, {});
        if (at.isValid())   // сначала плитка вернётся на место, потом появится копия
            QTimer::singleShot(0, this, [this, id = m_tearing, at] { emit deskDropRequested(id, at); });
        return at.isValid();
    };
    connect(m_workspace, &Workspace::widgetTearOffCancelled, this, [this](const QString& id) {
        if (id != m_tearing)
            return;
        m_tearing.clear();
        m_edgeSide = 0;
        m_deskDrop = {};
        hideEdgeHint();
        if (WidgetBase* w = m_widgets.value(id))
        {
            w->setWindowOpacity(1.0);
            w->hide();
        }
        m_workspace->placeDocked();   // widgetFor снова переносит виджет в рабочую область
    });
}

void StartWindow::undockToWindow(const QString& id, int mode, const QPoint& globalTopLeft, const QStringList& rest)
{
    if (mode == 3 && m_edgeSide && id == m_tearing)
        mode = m_edgeSide;   // вытащили из меню и отпустили у края
    m_edgeSide = 0;
    m_deskDrop = {};
    hideEdgeHint();
    m_tearing.clear();
    WidgetBase* w = m_widgets.value(id);
    if (w)
    {
        w->hide();
        w->setDocked(nullptr);
    }
    const QPoint off = globalTopLeft - geometry().topLeft();
    QSize size = w ? w->size() : QSize();
    for (const QString& other : rest)
        if (WidgetBase* o = m_widgets.value(other))
        {
            o->hide();
            o->setDocked(nullptr);
            size = size.expandedTo(o->minSize());   // окно у стопки общее: в него должен помещаться каждый
        }
    const auto place = [mode, off, size](WidgetCfg& c) {
        c.mode = std::clamp(mode, 0, 3);
        if (mode >= 1 && mode <= 3)
            c.back = mode;
        if (mode == 3)
        {
            c.pos = WidgetPos{true, off.x(), off.y()};
            if (size.isValid())
                c.size = size;
        }
    };
    if (!rest.isEmpty() && mode >= 1 && mode <= 3)
    {
        const FileLock lock;
        Settings& s = Settings::get();
        s.load();
        place(s.editWidget(id));
        const bool folded = s.widgetCfg(id).collapsed;
        const QSize box = s.widgetCfg(id).size.isValid() ? s.widgetCfg(id).size : size;
        for (int i = int(rest.size()) - 1; i >= 0; --i)   // каждый встаёт сразу за id — идём с конца
            s.joinWidgetStack(rest[i], id, box);
        for (WidgetStack& st : s.widgetStacks)
            if (st.ids.contains(id))
                st.top = id;
        s.editWidget(id).collapsed = folded;
        s.syncWidgetStack(id);
        s.save();
    }
    saveWidgetCfg(id, place, false);
}

bool StartWindow::overWorkspace(const QPoint& global) const
{
    // Над окном меню (не только над плитками) — чтобы можно было поставить виджет к самому левому и правому краю
    return isVisible() && m_workspace->isVisible() && geometry().contains(global);
}

// ---------- перетаскивание виджета и сворачивание ----------

void StartWindow::layoutWidgetsForTest(const QRect& menu)
{
    m_testShown = true;
    m_testHome = menu;
    m_foldRowsNow = 0;
    const QRect home = settleHome(nullptr);
    setFixedSize(home.size());
    move(home.topLeft());
    syncWidgets();
}

QRect StartWindow::edgeSlot(const QString& id, int side) const
{
    const WidgetBase* w = m_widgets.value(id);
    if (!w)
        return {};
    const QRect menu = geometry();
    QScreen* screen = QGuiApplication::screenAt(menu.center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect avail = menuArea(screen);
    const int gap = FloatingPanel::Gap;
    int top = menu.top();   // колонка — в порядке реестра: ниже тех, кто в списке раньше
    for (const WidgetInfo& info : widgetOrder())
    {
        if (info.id == id)
            break;
        const WidgetBase* o = m_widgets.value(info.id);
        if (o && !o->isDocked() && o->placement() == side)
            top = std::max(top, o->plannedGeometry().y() + o->plannedGeometry().height() + gap);
    }
    const int x = side == 1 ? menu.left() - gap - w->width() : menu.right() + 1 + gap;
    const int room = menu.bottom() + 1 - top;
    const bool onScreen = x >= avail.left() && x + w->width() <= avail.right() + 1 && menu.top() >= avail.top()
                          && menu.bottom() <= avail.bottom();
    if (!onScreen || room < std::min(w->minSize().height(), w->height()))
        return {};
    return QRect(x, top, w->width(), std::min(w->height(), room));
}

void StartWindow::updateEdgeTarget(const QString& id, const QPoint& global)
{
    WidgetBase* w = m_widgets.value(id);
    if (!w)
        return;
    QRect slot[2];
    m_edgeSide = 0;
    if (!(QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier))
    {
        slot[0] = edgeSlot(id, 1);
        slot[1] = edgeSlot(id, 2);
        m_edgeSide = WidgetSnap::edgeSide(w->geometry(), global, geometry(), slot[0], slot[1]);
    }
    m_deskDrop = {};
    if (!m_edgeSide)
    {
        updateDeskTarget(id, global);
        return;
    }
    if (!m_edgeHint)
        m_edgeHint = new SlotHint(this);
    m_edgeHint->showAt(slot[m_edgeSide - 1], m_edgeSide == 1 ? TXT("К левому краю") : TXT("К правому краю"));
    w->raise();   // отметка — под виджетом, который несут
}

void StartWindow::updateDeskTarget(const QString& id, const QPoint& global)
{
    const WidgetBase* w = m_widgets.value(id);
    const bool shift = QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier;
    if (!deskRect || !DeskLayer::allowed(id) || (geometry().contains(global) && !shift))
    {
        hideEdgeHint();
        return;
    }
    QList<QRect> around{geometry()};
    for (const WidgetBase* o : std::as_const(m_widgets))
        if (o && o != w && o->isVisible() && !o->isDocked() && (o->placement() == 1 || o->placement() == 2))
            around << o->geometry();
    if (!shift && DeskLayer::farFromMenu(w->geometry(), around))
        m_deskDrop = deskRect(id, w->pos(), global);
    if (!m_edgeHint)
        m_edgeHint = new SlotHint(this);
    if (m_deskDrop.isValid())
        m_edgeHint->showAround(m_deskDrop, TXT("Останется на столе"));
    else
    {
        // Из меню несут стопку: она едет целиком, с Ctrl — только этот виджет
        const WidgetSpot sp = id == m_tearing ? Config::instance().findWidget(id) : WidgetSpot{};
        const bool stack = sp.valid() && Config::instance().layouts()[sp.layout].groups[sp.group].tabs[sp.tab].tiles[sp.tile].isStack();
        const bool one = QGuiApplication::queryKeyboardModifiers() & Qt::ControlModifier;
        m_edgeHint->showAround(w->geometry(), stack && !one ? TXT("Вся стопка, с Ctrl — один виджет") : TXT("Рядом с меню"));
    }
}

void StartWindow::hideEdgeHint()
{
    if (m_edgeHint)
        m_edgeHint->hide();
}

void StartWindow::onWidgetDrag(const QString& id, const QPoint& global)
{
    WidgetBase* w = m_widgets.value(id);
    if (!w)
        return;
    m_stackHost = stackHostAt(id, global);
    if (!m_stackHost.isEmpty())
    {
        m_edgeSide = 0;
        m_deskDrop = {};
        if (m_dockHover == id)
        {
            m_dockHover.clear();
            m_workspace->clearWidgetDropPreview();
        }
        SnapOverlay::of(this)->clear();   // направляющие здесь ни к чему
        if (!m_edgeHint)
            m_edgeHint = new SlotHint(this);
        m_edgeHint->showAt(m_widgets.value(m_stackHost)->geometry(), TXT("В стопку"));
        m_edgeHint->raise();
        w->setWindowOpacity(0.55);        // сквозь виджет видно, куда он ляжет
        w->raise();
        return;
    }
    updateEdgeTarget(id, global);
    if (!m_edgeSide)
    {
        previewDockDrop(id, global);
        if (m_deskDrop.isValid())
            w->setWindowOpacity(0.75);
        return;
    }
    // У края — не в меню: убираем показ места среди плиток
    if (m_dockHover == id)
    {
        m_dockHover.clear();
        m_workspace->clearWidgetDropPreview();
    }
    w->setWindowOpacity(1.0);
}

void StartWindow::finishWidgetDrag(const QString& id, int dx, int dy)
{
    WidgetBase* w = m_widgets.value(id);
    if (!w)
        return;
    const int side = m_edgeSide;
    m_edgeSide = 0;
    hideEdgeHint();
    w->setWindowOpacity(1.0);
    if (const QString host = std::exchange(m_stackHost, {}); !host.isEmpty())
    {
        w->endSettle();
        joinWindowStack(id, host);
        return;
    }
    if (const QRect at = std::exchange(m_deskDrop, {}); at.isValid())
    {
        // На стол ложится копия, а сам виджет возвращается на прежнее место у меню
        w->endSettle();
        cancelWidgetDrag(id);
        emit deskDropRequested(id, at);
        return;
    }
    if (!side && tryDockDrop(id))
        return;   // отпустили над плитками — виджет теперь в меню
    w->landFrom(w->dropGeometry());
    w->endSettle();
    const QPoint off(dx, dy);
    saveWidgetCfg(id, [side, off](WidgetCfg& c) { c.placeAt(side, off); }, true);
}

void StartWindow::cancelWidgetDrag(const QString& id)
{
    m_stackHost.clear();
    m_edgeSide = 0;
    m_deskDrop = {};
    hideEdgeHint();
    if (m_dockHover == id)
    {
        m_dockHover.clear();
        m_workspace->clearWidgetDropPreview();
    }
    if (WidgetBase* w = m_widgets.value(id))
        w->setWindowOpacity(1.0);
    syncWidgets();
}

// Свободный виджет тянут над плитками — пунктирная рамка показывает, куда он встанет (Shift — не прикреплять)
void StartWindow::previewDockDrop(const QString& id, const QPoint& global)
{
    WidgetBase* w = m_widgets.value(id);
    const bool want = w && overWorkspace(global) && !(QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier);
    // Над плитками виджет полупрозрачный — сквозь него видно рамку, куда он встанет
    if (w)
        w->setWindowOpacity(want ? 0.55 : 1.0);
    if (!want)
    {
        if (m_dockHover == id)
        {
            m_dockHover.clear();
            m_workspace->clearWidgetDropPreview();
        }
        return;
    }
    m_dockHover = id;
    m_workspace->previewWidgetDrop(m_workspace->mapFromGlobal(global), widgetCellsFor(id), id, w->grabOffset());
}

bool StartWindow::tryDockDrop(const QString& id)
{
    if (m_dockHover != id)
        return false;
    m_dockHover.clear();
    WidgetBase* w = m_widgets.value(id);
    const QPoint global = QCursor::pos();
    if (!w || !overWorkspace(global) || (QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier))
    {
        m_workspace->clearWidgetDropPreview();
        return false;
    }
    return dockAt(id, global);
}

bool StartWindow::undoForTest() { return m_workspace->undoRemove(); }

bool StartWindow::dockAt(const QString& id, const QPoint& global)
{
    WidgetBase* w = m_widgets.value(id);
    if (!w)
        return false;
    const QSize cells = widgetCellsFor(id);
    const QPoint grab = w->grabOffset();
    QStringList with;   // несут стопку — в меню ложится вся
    if (const WidgetStack* st = Settings::get().widgetStack(id))
        with = st->ids;
    with.removeAll(id);
    // Для «Вернуть»: где виджет (или вся стопка) лежал до переноса
    const QList<Layout> layoutsWas = m_workspace->layoutsNoPreview();
    const QList<WidgetStack> stacksWas = Settings::get().widgetStacks;
    QList<QPair<QString, WidgetCfg>> cfgWas{{id, Settings::get().widgetCfg(id)}};
    for (const QString& other : std::as_const(with))
        cfgWas.append({other, Settings::get().widgetCfg(other)});
    m_tearing = id;   // пока летит в плитку — окно не трогают ни рабочая область, ни раскладка окон
    // Сначала настройки (mode 4), потом плитка: reconcileDocked иначе успел бы убрать «лишнюю» плитку
    {
        const FileLock lock;
        Settings::get().load();
        WidgetCfg& c = Settings::get().editWidget(id);
        if (c.mode >= 1 && c.mode <= 3)
            c.back = c.mode;
        c.mode = 4;
        Settings::get().syncWidgetStack(id);
        Settings::get().save();
    }
    if (!m_workspace->dockWidget(id, cells, m_workspace->mapFromGlobal(global), grab))
    {
        m_tearing.clear();
        saveWidgetCfg(id, [](WidgetCfg& c) { c.mode = std::clamp(c.back, 1, 3); }, false);
        return false;
    }
    for (const QString& other : std::as_const(with))
        m_workspace->addToStack(other, id);
    if (!with.isEmpty())
        m_workspace->showInStack(id);
    if (const WidgetInfo* info = WidgetRegistry::find(id))
        m_workspace->offerUndo(TXT("Виджет «%1» перенесён").arg(info->title()), [this, layoutsWas, stacksWas, cfgWas] {
            undoDock(layoutsWas, stacksWas, cfgWas);
        });
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
    QPointer<WidgetBase> pw = w;
    auto land = [this, pw, id] {
        if (m_tearing == id)
            m_tearing.clear();
        if (pw)
            pw->hide();
        m_workspace->placeDocked();   // widgetFor переносит виджет в плитку
        syncWidgets();
        refreshBackdrop();
    };
    const QRect tile = m_workspace->widgetViewRect(id);
    if (!WidgetBase::animationsEnabled() || tile.isEmpty())
    {
        land();
        return true;
    }
    // Влёт: окно плавно садится в свою плитку (160 мс), потом подменяется самим виджетом в плитке
    const QRect to(m_workspace->mapToGlobal(tile.topLeft()), tile.size());
    auto* anim = new QVariantAnimation(this);
    anim->setDuration(160);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    anim->setStartValue(w->geometry());
    anim->setEndValue(to);
    connect(anim, &QVariantAnimation::valueChanged, this, [pw](const QVariant& v) {
        if (pw)
            pw->setGeometry(v.toRect());
    });
    connect(anim, &QVariantAnimation::finished, this, land);
    anim->start(QAbstractAnimation::DeleteWhenStopped);
    return true;
}

void StartWindow::undoDock(const QList<Layout>& layouts, const QList<WidgetStack>& stacks, const QList<QPair<QString, WidgetCfg>>& cfgs)
{
    m_tearing.clear();
    // Сначала настройки, потом плитки: иначе reconcileDocked вернул бы плитку обратно
    {
        const FileLock lock;
        Settings::get().load();
        for (const auto& [id, was] : cfgs)
            Settings::get().editWidget(id) = was;
        Settings::get().widgetStacks = stacks;
        Settings::get().save();
    }
    Config& c = Config::instance();
    const int active = c.activeLayout();
    c.layouts() = layouts;
    c.setActiveLayout(std::clamp(active, 0, int(layouts.size()) - 1));
    c.save();
    for (const auto& [id, was] : cfgs)
        if (WidgetBase* w = m_widgets.value(id); w && w->isDocked())
        {
            w->hide();
            w->setDocked(nullptr);
        }
    m_workspace->refitTiles();
    m_workspace->reload();
    syncWidgets();
    updateHome();
    refreshBackdrop();
    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload"))
    {
        SetEvent(ev);
        CloseHandle(ev);
    }
}

void StartWindow::reconcileDocked()
{
    Config& cfg = Config::instance();
    QStringList add, drop;
    for (const WidgetInfo& info : WidgetRegistry::all())
    {
        const bool tile = cfg.findWidget(info.id).valid();
        const int mode = Settings::get().widgetCfg(info.id).mode;
        if (mode == 4 && !tile)
            add << info.id;   // «В меню» выбрали в настройках — плитки ещё нет
        else if (mode != 4 && tile && info.id != m_tearing)
            drop << info.id;  // в настройках выбрали другое место
    }
    if (add.isEmpty() && drop.isEmpty())
        return;
    {
        const FileLock lock;
        cfg.load();
        for (const QString& id : std::as_const(add))
            if (!cfg.findWidget(id).valid())
                cfg.insertWidgetDefault(id, widgetCellsFor(id));
        for (const QString& id : std::as_const(drop))
            cfg.removeWidgetTile(id);
        cfg.save();
    }
    for (const QString& id : std::as_const(drop))
        if (WidgetBase* w = m_widgets.value(id); w && w->isDocked())
        {
            w->hide();
            w->setDocked(nullptr);
        }
    m_workspace->reload();
}
