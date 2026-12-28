// Панель: ряд программ — перестановка значков мышью и закрепление брошенного ярлыка (порядок — TaskbarOrder.h)
#include "TaskbarWindow.h"

#include "Config.h"
#include "Settings.h"
#include "Shell.h"
#include "TaskbarModel.h"

#include <windows.h>
#include <shobjidl.h>
#include <shlguid.h>

#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QMouseEvent>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUrl>

namespace
{
constexpr int RowDragStart = 6;    // столько пикселей вбок — уже перетаскивание, а не щелчок
constexpr qreal HeldScale = 1.08;  // значок в руке чуть крупнее соседей

// Ярлык: куда ведёт и с какими параметрами
bool readShortcut(const QString& file, QString& target, QString& args)
{
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
        return false;
    bool ok = false;
    IPersistFile* store = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store))))
    {
        if (SUCCEEDED(store->Load(reinterpret_cast<LPCOLESTR>(QDir::toNativeSeparators(file).utf16()), STGM_READ)))
        {
            wchar_t raw[MAX_PATH] = {}, full[MAX_PATH] = {}, a[1024] = {};
            if (SUCCEEDED(link->GetPath(raw, MAX_PATH, nullptr, SLGP_RAWPATH)) && raw[0])
            {
                ExpandEnvironmentStringsW(raw, full, MAX_PATH);
                target = QString::fromWCharArray(full[0] ? full : raw);
            }
            if (SUCCEEDED(link->GetArguments(a, 1024)))
                args = QString::fromWCharArray(a);
            ok = true;
        }
        store->Release();
    }
    link->Release();
    return ok;
}
}

QStringList TaskbarOrder::targets(const QStringList& files)
{
    QStringList out;
    for (const QString& file : files)
    {
        const QFileInfo fi(file);
        const QString suffix = fi.suffix().toLower();
        if (!fi.isFile() || (suffix != QLatin1String("exe") && suffix != QLatin1String("lnk")))
            return {};
        QString path = QDir::toNativeSeparators(file), target, args;
        if (suffix == QLatin1String("lnk") && readShortcut(file, target, args) && args.trimmed().isEmpty()
            && target.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) && QFileInfo(target).isFile())
            path = QDir::toNativeSeparators(target); // по цели узнаются окна программы; ярлык можно потом удалить
        if (indexOfPath(out, path) < 0)
            out.append(path);
    }
    return out;
}

// ---------- перестановка мышью ----------

bool TaskbarWindow::appPull(const QPoint& pos)
{
    if (m_appSpent)
        return true;
    const auto find = [this](const QString& key) {
        for (int i = 0; i < m_layout.apps.size(); ++i)
            if (m_state.groups.value(m_layout.apps[i].group).key == key)
                return i;
        return -1;
    };
    if (m_appDrag.key.isEmpty())
    {
        if (m_appPress.isEmpty() || m_resizing || m_layout.apps.size() < 2 || qAbs(pos.x() - m_pressPos.x()) < RowDragStart)
            return false;
        const int at = find(m_appPress);
        if (at < 0)
            return false;
        m_appDrag = {};
        m_appDrag.key = m_appPress;
        m_appDrag.grab = m_pressPos.x() - m_layout.apps[at].rect.left();
        m_appDrag.pins = m_pins;
        m_appDrag.row = m_row;
        for (const AppGroup& g : std::as_const(m_state.groups))
            m_appDrag.keys.append(g.key);
        m_dragging = true;
        m_dragId.clear(); // иначе весь остров программ рисовался бы «в руке»
        m_press = {};
        m_hover = {};
        m_gripCursor = m_handCursor = false;
        setCursor(Qt::SizeHorCursor);
        hideTip();
        hidePreview();
        fxMouse(pos, Hit{}); // увеличенные значки опускаются
        syncHover();
        if (!m_preview)
            RegisterHotKey(reinterpret_cast<HWND>(winId()), TaskbarOrder::EscHotkey, MOD_NOREPEAT, VK_ESCAPE);
    }
    const int cur = find(m_appDrag.key);
    if (cur < 0 || (!m_preview && (GetAsyncKeyState(VK_ESCAPE) & 0x8000))) // программу закрыли, ушла в «+N» или Esc
    {
        appDragCancel();
        return true;
    }
    // Значок ходит только по своему ряду: над рабочим столом его не бывает
    const int n = static_cast<int>(m_layout.apps.size());
    const int first = m_layout.apps.first().rect.left(), last = m_layout.apps.last().rect.left();
    const int pitch = n > 1 ? m_layout.apps[1].rect.left() - first : m_layout.apps.first().rect.width();
    m_appDrag.x = qBound(first, pos.x() - m_appDrag.grab, qMax(first, last));
    if (const int to = TaskbarOrder::slot(cur, m_appDrag.x, first, pitch, n); to != cur)
    {
        m_state.groups.move(cur, to); // видимые кнопки — это первые группы по порядку
        QStringList keys, shown, pinned, open;
        for (const AppGroup& g : std::as_const(m_state.groups))
        {
            keys.append(g.key);
            if (g.pinPath.isEmpty())
                open.append(g.key);
            else
            {
                pinned.append(g.key);
                shown.append(g.pinPath);
            }
        }
        m_pins = TaskbarOrder::pins(m_pins, shown);
        // Переставили только закреплённые — помнить нечего: их порядок и так уходит в настройки
        QStringList usual = m_order;
        usual.removeIf([&open](const QString& k) { return !open.contains(k); });
        m_row = usual == open && keys == pinned + open ? QStringList() : keys;
        relayout(); // соседи плавно расступаются
    }
    else
        rebuildShown(m_tweenE);
    update();
    return true;
}

bool TaskbarWindow::appDrop()
{
    if (m_appDrag.key.isEmpty())
        return false;
    const bool pinsMoved = m_pins != m_appDrag.pins;
    holdShownApp();
    appDragEnd();
    if (pinsMoved)
    {
        QStringList shown;
        for (const AppGroup& g : std::as_const(m_state.groups))
            if (!g.pinPath.isEmpty())
                shown.append(g.pinPath);
        editPins([&shown](QStringList& pins) { pins = TaskbarOrder::pins(pins, shown); });
    }
    relayout();
    update();
    return true;
}

void TaskbarWindow::appDragCancel()
{
    if (m_appDrag.key.isEmpty())
        return;
    holdShownApp();
    m_pins = m_appDrag.pins;
    m_row = m_appDrag.row;
    const QStringList keys = m_appDrag.keys;
    const auto at = [&keys](const AppGroup& g) {
        const qsizetype i = keys.indexOf(g.key);
        return i < 0 ? keys.size() : i; // появившиеся за это время остаются в конце
    };
    std::stable_sort(m_state.groups.begin(), m_state.groups.end(), [&at](const AppGroup& a, const AppGroup& b) { return at(a) < at(b); });
    appDragEnd();
    m_appSpent = true;
    relayout();
    update();
}

void TaskbarWindow::appDragEnd()
{
    m_appDrag = {};
    m_appPress.clear();
    m_dragging = false;
    unsetCursor();
    if (!m_preview && internalWinId())
        UnregisterHotKey(reinterpret_cast<HWND>(internalWinId()), TaskbarOrder::EscHotkey);
}

void TaskbarWindow::holdShownApp()
{
    const auto tw = m_twApp.find(m_appDrag.key);
    if (tw == m_twApp.end())
        return;
    for (const ShownApp& a : std::as_const(m_shown.apps))
        if (a.key == m_appDrag.key && a.group >= 0)
        {
            tw->from = tw->to = a.rect;
            tw->a0 = tw->a1 = 1;
            tw->s0 = a.scale;
            tw->s1 = 1;
        }
}

void TaskbarWindow::liftApp(Shown& sh) const
{
    if (m_appDrag.key.isEmpty())
        return;
    for (int i = 0; i < sh.apps.size(); ++i)
        if (sh.apps[i].key == m_appDrag.key && sh.apps[i].group >= 0)
        {
            ShownApp a = sh.apps.takeAt(i);
            a.rect.moveLeft(m_appDrag.x);
            a.alpha = 1;
            a.scale = HeldScale;
            sh.apps.append(a); // рисуется последним — поверх соседей
            return;
        }
}

// ---------- порядок при пересканировании ----------

void TaskbarWindow::putGap(QList<AppGroup>& all) const
{
    all.removeIf([](const AppGroup& g) { return g.key == TaskbarOrder::GapKey; });
    if (m_dropAt < 0)
        return;
    AppGroup gap;
    gap.key = TaskbarOrder::GapKey;
    all.insert(qMin<qsizetype>(m_dropAt, all.size()), gap);
}

void TaskbarWindow::applyRow(QList<AppGroup>& all)
{
    if (!m_row.isEmpty())
    {
        QStringList pinned, open;
        for (const AppGroup& g : std::as_const(all))
            (g.pinPath.isEmpty() ? open : pinned).append(g.key);
        const QStringList order = TaskbarOrder::row(pinned, open, m_row);
        std::stable_sort(all.begin(), all.end(), [&order](const AppGroup& a, const AppGroup& b) { return order.indexOf(a.key) < order.indexOf(b.key); });
        m_row = order == pinned + open ? QStringList() : order; // закрытые из памяти уходят
    }
    putGap(all);
}

QString TaskbarWindow::rowFile()
{
    return QFileInfo(Settings::filePath()).path() + QStringLiteral("/taskbar-row.json");
}

void TaskbarWindow::loadRow()
{
    m_rowLoaded = true;
    QFile f(rowFile());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const auto list = [&o](const char* name) {
        QStringList out;
        for (const QJsonValue& v : o[QLatin1String(name)].toArray())
            if (const QString s = v.toString(); !s.isEmpty() && !out.contains(s))
                out.append(s);
        return out;
    };
    m_order = m_savedOrder = list("open");
    m_row = m_savedRow = list("row");
}

void TaskbarWindow::saveRow()
{
    if (!m_appDrag.key.isEmpty() || (m_order == m_savedOrder && m_row == m_savedRow)) // значок в руке — ещё не решено
        return;
    QSaveFile f(rowFile());
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("open"), QJsonArray::fromStringList(m_order)}, {QStringLiteral("row"), QJsonArray::fromStringList(m_row)}}).toJson());
    if (f.commit())
    {
        m_savedOrder = m_order;
        m_savedRow = m_row;
    }
}

// ---------- закрепить броском ----------

int TaskbarWindow::dropSlot(const QPoint& pos) const
{
    if (m_pinFiles.isEmpty())
        return -1;
    const bool onRow = std::any_of(m_layout.cells.cbegin(), m_layout.cells.cend(), [this, &pos](const Cell& c) {
        return m_items[c.item].widgetId == QLatin1String("apps") && c.hit.contains(pos);
    });
    if (!onRow)
        return -1;
    int at = 0;
    for (const AppButton& b : m_layout.apps)
        if (m_state.groups.value(b.group).key != TaskbarOrder::GapKey && b.rect.center().x() < pos.x())
            ++at;
    return at;
}

void TaskbarWindow::setDropGap(int at)
{
    if (at == m_dropAt)
        return;
    const auto shown = [this] {
        return std::any_of(m_layout.apps.cbegin(), m_layout.apps.cend(),
                           [this](const AppButton& b) { return m_state.groups.value(b.group).key == TaskbarOrder::GapKey; });
    };
    const auto apply = [this](int where) {
        m_dropAt = where;
        putGap(m_state.groups);
        m_islSnap.clear(); // щель временная: соседние островки за ней не тянем и места не переписываем
        relayout();
    };
    apply(at);
    if (at >= 0 && !shown() && !m_layout.apps.isEmpty()) // тесно и конец ряда ушёл в «+N»: щель — перед ней
        apply(static_cast<int>(m_layout.apps.size()) - 1);
    update();
}

bool TaskbarWindow::editPins(const std::function<void(QStringList&)>& edit)
{
    {
        FileLock lock;
        Settings& s = Settings::get();
        s.load();
        if (s.loadFailed)
            return false;
        edit(s.taskbarPins);
        s.save();
        m_pins = s.taskbarPins;
    }
    if (!m_preview)
    {
        tellOthers();
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.SettingsReload")) // открытые настройки не должны вернуть прежний порядок
        {
            SetEvent(ev);
            CloseHandle(ev);
        }
    }
    return true;
}

void TaskbarWindow::pinFiles(const QStringList& files, int at)
{
    m_dropAt = -1;
    QList<AppGroup> was = m_state.groups;
    putGap(was);
    QStringList keys;
    QString left; // ближайшая закреплённая слева от щели
    int where = 0;
    for (int i = 0; i < was.size(); ++i)
    {
        const AppGroup& g = was[i];
        if (!g.pinPath.isEmpty() && TaskbarOrder::indexOfPath(files, g.pinPath) >= 0)
            continue; // уже закреплена — переезжает в щель
        if (i < at)
        {
            ++where;
            if (!g.pinPath.isEmpty())
                left = g.pinPath;
        }
        keys.append(g.key);
    }
    QHash<QString, AppGroup> groups;
    for (const AppGroup& g : std::as_const(was))
        groups.insert(g.key, g);
    for (const QString& path : files)
    {
        AppGroup g; // значок встаёт сразу; окна к нему подберёт пересканирование
        g.pinPath = path;
        g.key = QStringLiteral("pin:") + path.toLower();
        if (!groups.contains(g.key))
        {
            g.icon = iconFor(g);
            groups.insert(g.key, g);
        }
        keys.insert(where++, g.key);
    }
    if (editPins([&files, &left](QStringList& pins) { pins = TaskbarOrder::insert(pins, files, left); }))
    {
        m_state.groups.clear();
        for (const QString& k : std::as_const(keys))
            m_state.groups.append(groups.value(k));
        m_row = keys;
    }
    else
        putGap(m_state.groups);
    m_islSnap.clear();
    relayout();
    scanWindows();
    update();
}

void TaskbarWindow::pinFromRow(const QString& path, const QString& key)
{
    for (int i = 0; i < m_state.groups.size() && !m_row.isEmpty(); ++i)
        if (m_state.groups[i].key == key)
        {
            m_state.groups.removeAt(i);
            pinFiles({path}, i);
            return;
        }
    setPinned(path, true);
}

// ---------- самопроверка ----------

QStringList TaskbarWindow::selfTestRow()
{
    using namespace TaskbarOrder;
    QStringList bad;
    const auto check = [&bad](bool ok, const QString& what) {
        if (!ok && bad.size() < 40)
            bad << QStringLiteral("ряд программ: ") + what;
    };
    const auto s = [](const char* list) { return QString::fromLatin1(list).split(QLatin1Char(' '), Qt::SkipEmptyParts); };

    // --- чистые функции ---
    check(row(s("A B C"), s("x y"), {}) == s("A B C x y"), QStringLiteral("без перестановки: закреплённые, потом открытые"));
    check(row(s("A B C"), s("x y"), s("A x B C y")) == s("A x B C y"), QStringLiteral("открытая между закреплёнными остаётся там"));
    check(row(s("A B"), s("x y"), s("x A B y")) == s("x A B y"), QStringLiteral("открытая в самом начале"));
    check(row(s("B A"), s("x"), s("A x B")) == s("B A x"), QStringLiteral("порядок закреплённых — из настроек"));
    check(row(s("A B"), s("y z"), s("A x B y")) == s("A B y z"), QStringLiteral("закрытая забыта, новая — в конец"));
    check(row(s("A B"), s("x y"), s("A x y B")) == s("A x y B"), QStringLiteral("две открытые подряд"));
    check(pins(s("A gone B C"), s("C A B")) == s("C gone A B"), QStringLiteral("удалённая группа остаётся на своём месте"));
    check(pins(s("A B"), s("B new A")) == s("B A"), QStringLiteral("чужое в настройки не попадает"));
    check(insert(s("A B C"), s("n"), QStringLiteral("A")) == s("A n B C") && insert(s("A B C"), s("n"), {}) == s("n A B C")
              && insert(s("A B C"), s("A"), QStringLiteral("C")) == s("B C A") && insert(s("A B C"), s("n m"), QStringLiteral("C")) == s("A B C n m"),
          QStringLiteral("закрепить на место"));
    check(slot(0, 100, 100, 46, 4) == 0 && slot(0, 100 + 26, 100, 46, 4) == 0 && slot(0, 100 + 28, 100, 46, 4) == 1 && slot(1, 100 + 20, 100, 46, 4) == 1
              && slot(1, 100 + 18, 100, 46, 4) == 0 && slot(0, 100 + 3 * 46, 100, 46, 4) == 3,
          QStringLiteral("место под курсором, с запасом от дрожи"));

    // --- мышью ---
    Settings& st = Settings::get();
    const Settings saved = st;
    const QList<TaskbarItem> savedItems = m_items;
    const State savedState = m_state;
    const Placement savedLayout = m_layout;
    const QStringList savedPins = m_pins, savedOrder = m_order, savedRow = m_row;

    st.taskbarShelf = false;
    st.taskbarMode = 0;
    st.taskbarAppVolume = false;
    const QStringList three{QStringLiteral("C:\\selftest\\a.exe"), QStringLiteral("C:\\selftest\\b.exe"), QStringLiteral("C:\\selftest\\c.exe")};
    st.taskbarPins = three;
    st.save();
    const auto onDisk = [] {
        Settings f;
        f.load();
        return f.taskbarPins;
    };
    const auto group = [](const QString& pin, const QString& key) {
        AppGroup g;
        g.pinPath = pin;
        g.key = pin.isEmpty() ? key : QStringLiteral("pin:") + pin.toLower();
        return g;
    };
    const QString a = QStringLiteral("pin:c:\\selftest\\a.exe"), b = QStringLiteral("pin:c:\\selftest\\b.exe"), c = QStringLiteral("pin:c:\\selftest\\c.exe"),
                  x = QStringLiteral("exe:x"), y = QStringLiteral("exe:y");
    m_items = Taskbar::sanitize({{QStringLiteral("st"), QStringLiteral("start"), 1, 0, -1},
                                 {QStringLiteral("ap"), QStringLiteral("apps"), 1, 0, -1},
                                 {QStringLiteral("ck"), QStringLiteral("clock"), 2, 2, 0}}, true);
    QWidget::resize(1600, height());
    const auto reset = [&] {
        m_appDrag = {};
        m_appSpent = false;
        m_appPress.clear();
        m_pressButton = Qt::NoButton;
        m_press = {};
        m_dragging = false;
        m_dropAt = -1;
        m_row.clear();
        m_pins = three;
        m_order = {x, y};
        st.taskbarPins = three;
        st.save();
        m_state = demoState();
        m_state.groups = {group(three[0], {}), group(three[1], {}), group(three[2], {}), group({}, x), group({}, y)};
        m_islSnap.clear();
        relayout();
    };
    const auto keys = [this] {
        QStringList out;
        for (const AppGroup& g : std::as_const(m_state.groups))
            out.append(g.key);
        return out;
    };
    const auto mid = [this](int i) { return m_layout.apps.value(i).rect.center(); };
    const auto press = [this](const QPoint& p, Qt::MouseButton btn = Qt::LeftButton) {
        QMouseEvent e(QEvent::MouseButtonPress, QPointF(p), QPointF(p), btn, btn, Qt::NoModifier);
        mousePressEvent(&e);
    };
    const auto move = [this](const QPoint& p) {
        QMouseEvent e(QEvent::MouseMove, QPointF(p), QPointF(p), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        mouseMoveEvent(&e);
    };
    const auto release = [this](const QPoint& p, Qt::MouseButton btn = Qt::LeftButton) {
        QMouseEvent e(QEvent::MouseButtonRelease, QPointF(p), QPointF(p), btn, Qt::NoButton, Qt::NoModifier);
        mouseReleaseEvent(&e);
    };
    const QStringList usual{a, b, c, x, y};

    reset();
    check(m_layout.apps.size() == 5 && m_layout.hidden.isEmpty(), QStringLiteral("пять значков в ряду: %1").arg(m_layout.apps.size()));
    if (m_layout.apps.size() == 5)
    {
        // Щелчок с дрогнувшей рукой — по-прежнему щелчок
        const QPoint p3 = mid(3);
        m_clickedApp.clear();
        press(p3);
        move(p3 + QPoint(4, 3));
        check(!m_dragging && m_appDrag.key.isEmpty(), QStringLiteral("4 px — ещё не перетаскивание"));
        release(p3 + QPoint(4, 3));
        check(m_clickedApp == x && keys() == usual, QStringLiteral("короткий щелчок доходит до программы"));

        // Закреплённую в третье место: соседи расступились, запомнено в настройках, щелчка нет
        reset();
        m_clickedApp.clear();
        const QPoint from = mid(0), to = mid(2);
        press(from);
        move(from + QPoint(RowDragStart, 0));
        check(m_dragging && m_appDrag.key == a, QStringLiteral("взяли значок"));
        move(to);
        const QStringList moved{b, c, a, x, y};
        check(keys() == moved, QStringLiteral("порядок в руке: %1").arg(keys().join(QLatin1Char(' '))));
        check(!m_shown.apps.isEmpty() && m_shown.apps.last().key == a && qRound(m_shown.apps.last().rect.left()) == to.x() - (from.x() - m_layout.apps[0].rect.left()),
              QStringLiteral("значок идёт за курсором и рисуется поверх"));
        check(onDisk() == three, QStringLiteral("пока держим — в файл не пишем"));
        release(to);
        const QStringList newPins{three[1], three[2], three[0]};
        check(onDisk() == newPins && m_pins == newPins && m_row.isEmpty(), QStringLiteral("отпустили — порядок запомнен в настройках"));
        check(m_clickedApp.isEmpty() && !m_dragging && m_appDrag.key.isEmpty(), QStringLiteral("это не щелчок"));

        // Esc и потеря захвата: всё как было
        reset();
        press(mid(0));
        move(mid(4));
        check(keys().last() == a, QStringLiteral("утащили в конец"));
        appDragCancel();
        check(keys() == usual && m_pins == three && m_row.isEmpty() && !m_dragging, QStringLiteral("отмена вернула порядок"));
        move(mid(2));
        check(keys() == usual, QStringLiteral("после отмены движение ничего не двигает"));
        release(mid(2));
        check(m_clickedApp.isEmpty() && onDisk() == three, QStringLiteral("после отмены отпускание — не щелчок"));
        // Правая кнопка посреди перетаскивания — тоже отмена
        press(mid(0));
        move(mid(3));
        press(mid(3), Qt::RightButton);
        release(mid(3), Qt::RightButton);
        release(mid(3));
        check(keys() == usual && m_appDrag.key.isEmpty() && !m_dragging && onDisk() == three, QStringLiteral("правый клик отменяет"));

        // Открытую между закреплёнными: сама не закрепляется, переживает пересканирование, новые — в конец
        reset();
        press(mid(3));
        move(mid(1));
        release(mid(1));
        const QStringList between{a, x, b, c, y};
        check(keys() == between && onDisk() == three && m_row == between, QStringLiteral("открытая между закреплёнными: %1").arg(keys().join(QLatin1Char(' '))));
        const auto scan = [&](const QStringList& open) { // то же, что делает scanWindows: закреплённые по настройкам, открытые по появлению
            QList<AppGroup> all;
            for (const QString& pin : std::as_const(m_pins))
                all.append(group(pin, {}));
            for (const QString& k : open)
                all.append(group({}, k));
            applyRow(all);
            QStringList out;
            for (const AppGroup& g : std::as_const(all))
                out.append(g.key);
            return out;
        };
        const QString z = QStringLiteral("exe:z");
        check(scan({x, y}) == between, QStringLiteral("пересканирование порядок не сбивает"));
        check(scan({x, y, z}) == between + QStringList{z}, QStringLiteral("новая программа — в конец"));
        check(scan({y, z}) == QStringList({a, b, c, y, z}), QStringLiteral("закрытая забыта"));
        check(scan({y, z, x}) == QStringList({a, b, c, y, z, x}), QStringLiteral("открыли снова — в конец"));
        // Перезапуск панели: порядок возвращается из файла (рядом с временным settings.json)
        {
            QFile::remove(rowFile());
            m_order = {y, z, x};
            m_row = between;
            saveRow();
            m_order.clear();
            m_row.clear();
            loadRow();
            check(m_order == QStringList({y, z, x}) && m_row == between, QStringLiteral("порядок пережил перезапуск панели"));
            QFile::remove(rowFile());
            m_savedOrder.clear();
            m_savedRow.clear();
            m_rowLoaded = false;
        }
        // «Закрепить» из меню в переставленном ряду — на месте
        reset();
        press(mid(3));
        move(mid(1));
        release(mid(1));
        const QString xPath = QStringLiteral("C:\\selftest\\x.exe");
        pinFromRow(xPath, x);
        check(onDisk() == QStringList({three[0], xPath, three[1], three[2]}) && keys().value(1) == QStringLiteral("pin:c:\\selftest\\x.exe"),
              QStringLiteral("«Закрепить»: осталась на своём месте"));

        // Каждый пиксель туда и обратно: соседи меняются по одному разу и на месте не дрожат
        for (const int start : {0, 2, 4})
        {
            reset();
            const QPoint p = mid(start);
            const int goal = start == 4 ? mid(0).x() : mid(4).x(), dir = goal > p.x() ? 1 : -1;
            press(p);
            move(p + QPoint(dir * RowDragStart, 0));
            int swaps = 0, shaky = 0;
            const auto step = [&](int px, int py) {
                const QStringList before = keys();
                move({px, py});
                const QStringList once = keys();
                move({px, py});
                swaps += once != before;
                shaky += once != keys();
            };
            for (int px = p.x(); dir > 0 ? px <= goal : px >= goal; px += dir)
                step(px, p.y());
            const int need = start == 2 ? 2 : 4;
            check(swaps == need && !shaky, QStringLiteral("тянем %1: обменов %2 из %3, дрожи %4").arg(start).arg(swaps).arg(need).arg(shaky));
            for (int px = goal; dir > 0 ? px >= p.x() : px <= p.x(); px -= dir)
                step(px, p.y() - 400); // курсор над «рабочим столом»: значок всё равно в ряду
            check(swaps == 2 * need && !shaky && keys() == usual, QStringLiteral("обратно %1: обменов %2, дрожи %3").arg(start).arg(swaps).arg(shaky));
            move({-500, 0});
            check(keys().first() == m_appDrag.key && qRound(m_appDrag.x) == m_layout.apps.first().rect.left(), QStringLiteral("за край влево не уходит"));
            move({5000, 0});
            check(keys().last() == m_appDrag.key && qRound(m_appDrag.x) == m_layout.apps.last().rect.left(), QStringLiteral("за край вправо не уходит"));
            appDragCancel();
            release(p);
        }

        // Тесно: спрятанные за «+N» на месте
        reset();
        for (int i = 0; i < 60; ++i)
            m_state.groups.append(group({}, QStringLiteral("exe:more%1").arg(i)));
        relayout();
        const QList<int> hidden = m_layout.hidden;
        check(!hidden.isEmpty() && !m_layout.more.isNull(), QStringLiteral("«+N» есть"));
        if (!hidden.isEmpty())
        {
            const QStringList tail = keys().mid(m_layout.apps.size());
            const int lastShown = static_cast<int>(m_layout.apps.size()) - 1;
            press(mid(0));
            move(QPoint(5000, mid(0).y()));
            release(QPoint(5000, mid(0).y()));
            check(keys().value(lastShown) == a && keys().mid(m_layout.apps.size()) == tail && m_layout.hidden == hidden, QStringLiteral("за «+N» ничего не сдвинулось"));
        }
    }

    // --- закрепить броском ---
    QTemporaryDir tmp;
    const auto file = [&tmp](const char* name) {
        QFile f(tmp.filePath(QString::fromLatin1(name)));
        if (f.open(QIODevice::WriteOnly))
            f.write("x");
        return QDir::toNativeSeparators(f.fileName());
    };
    const QString exe = file("drop.exe"), txt = file("note.txt");
    const auto shortcut = [&tmp](const QString& name, const QString& target, const QString& args) {
        const QString path = QDir::toNativeSeparators(tmp.filePath(name));
        IShellLinkW* link = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
            return path;
        link->SetPath(reinterpret_cast<LPCWSTR>(target.utf16()));
        link->SetArguments(reinterpret_cast<LPCWSTR>(args.utf16()));
        IPersistFile* store = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store))))
        {
            store->Save(reinterpret_cast<LPCOLESTR>(path.utf16()), TRUE);
            store->Release();
        }
        link->Release();
        return path;
    };
    const QString plain = shortcut(QStringLiteral("plain.lnk"), exe, {}), withArgs = shortcut(QStringLiteral("args.lnk"), exe, QStringLiteral("--profile 2"));
    check(targets({exe}) == QStringList{exe}, QStringLiteral("бросок .exe"));
    check(targets({plain}).size() == 1 && samePath(targets({plain}).value(0), exe), QStringLiteral("ярлык без параметров — его программа: ") + targets({plain}).value(0));
    check(targets({withArgs}) == QStringList{withArgs}, QStringLiteral("ярлык с параметрами — сам ярлык"));
    check(targets({txt}).isEmpty() && targets({exe, txt}).isEmpty() && targets({tmp.path()}).isEmpty(), QStringLiteral("другие файлы и папки не берём"));

    QMimeData other, good;
    other.setUrls({QUrl::fromLocalFile(txt)});
    good.setUrls({QUrl::fromLocalFile(exe)});
    const auto enter = [this](const QMimeData& m, const QPoint& p) {
        QDragEnterEvent e(p, Qt::CopyAction | Qt::LinkAction, &m, Qt::LeftButton, Qt::NoModifier);
        dragEnterEvent(&e);
        return e.dropAction() == Qt::CopyAction;
    };
    const auto over = [this](const QMimeData& m, const QPoint& p) {
        QDragMoveEvent e(p, Qt::CopyAction | Qt::LinkAction, &m, Qt::LeftButton, Qt::NoModifier);
        dragMoveEvent(&e);
        return e.dropAction() == Qt::CopyAction;
    };
    const auto leave = [this] {
        QDragLeaveEvent e;
        dragLeaveEvent(&e);
    };
    reset();
    if (m_layout.apps.size() == 5)
    {
        const QPoint second(m_layout.apps[1].rect.left() + 4, mid(1).y());
        check(!enter(other, second) && m_dropAt == -1 && m_state.groups.size() == 5, QStringLiteral("обычный файл на ряд не принимается"));
        leave();
        const bool taken = enter(good, second);
        check(taken && m_dropAt == 1 && keys().value(1) == GapKey && m_layout.apps.size() == 6, QStringLiteral("щель перед второй: %1").arg(m_dropAt));
        const QStringList once = keys();
        int shaky = 0;
        for (int i = 0; i < 3; ++i)
        {
            over(good, second);
            shaky += keys() != once;
        }
        check(!shaky, QStringLiteral("щель не дрожит"));
        over(good, QPoint(m_layout.apps.last().rect.right() - 2, second.y()));
        check(keys().last() == GapKey, QStringLiteral("щель переехала в конец"));
        leave();
        check(m_dropAt == -1 && keys() == usual && m_layout.apps.size() == 5 && onDisk() == three, QStringLiteral("унесли — щели нет"));
        enter(good, second);
        over(good, second);
        {
            QDropEvent e(QPointF(second), Qt::CopyAction | Qt::LinkAction, &good, Qt::LeftButton, Qt::NoModifier);
            dropEvent(&e);
            check(e.dropAction() == Qt::CopyAction, QStringLiteral("бросок принят"));
        }
        const QStringList with{three[0], exe, three[1], three[2]};
        check(onDisk() == with && m_dropAt == -1 && keys().value(1) == QStringLiteral("pin:") + exe.toLower() && m_state.groups.size() == 6,
              QStringLiteral("закреплена на месте броска: %1").arg(onDisk().join(QLatin1Char(' '))));
        // Уже закреплённую бросили ещё раз — переезжает, а не двоится
        const QPoint end(m_layout.apps.last().rect.right() - 2, second.y());
        enter(good, end);
        {
            QDropEvent e(QPointF(end), Qt::CopyAction, &good, Qt::LeftButton, Qt::NoModifier);
            dropEvent(&e);
        }
        check(onDisk() == three + QStringList{exe} && keys().size() == 6 && keys().last() == QStringLiteral("pin:") + exe.toLower(),
              QStringLiteral("повторный бросок переносит: %1").arg(onDisk().join(QLatin1Char(' '))));
    }
    m_pinFiles.clear();
    m_shelf.over.clear();

    st = saved;
    st.save();
    m_items = savedItems;
    m_state = savedState;
    m_layout = savedLayout;
    m_pins = savedPins;
    m_order = savedOrder;
    m_row = savedRow;
    m_clickedApp.clear();
    m_appSpent = false;
    return bad;
}
