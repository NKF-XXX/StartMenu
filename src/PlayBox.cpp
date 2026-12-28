#include "PlayBox.h"

#include "Config.h"
#include "Demo.h"
#include "FileSearch.h"
#include "Lang.h"
#include "Settings.h"
#include "SettingsWindow.h"
#include "StartWindow.h"
#include "Welcome.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QWheelEvent>

#include <windows.h>
#include <sddl.h>

namespace
{
    bool g_active = false;
    QStringList g_out;
    QString g_dir;

    class Player : public QObject
    {
    public:
        void open(const QString& what)
        {
            QWidget* w = nullptr;
            for (QWidget* other : {static_cast<QWidget*>(m_settings), static_cast<QWidget*>(m_wizard)}) // меню без соседей, как у человека
                if (other && what == QLatin1String("menu"))
                    other->lower();
            if (what == QLatin1String("menu") || what == QLatin1String("search"))
            {
                if (m_menu && what == QLatin1String("search")) // меню песочницы после закрытия удаляется — поле открываем в новом
                {
                    m_menu->close();
                    m_menu = nullptr;
                }
                if (!m_menu)
                {
                    m_menu = new StartWindow(true);
                    m_menu->setAppsForTest(PlayBox::apps());
                    m_menu->setNewAppsForTest({{QStringLiteral("demo:design"), QDateTime::currentSecsSinceEpoch() - 3600}});
                }
                if (what == QLatin1String("search"))
                    m_menu->popupSearch();
                else
                    m_menu->popup();
                w = m_menu;
            }
            else if (what == QLatin1String("settings"))
            {
                if (!m_settings)
                    m_settings = new SettingsWindow;
                m_settings->resize(1000, 720);
                m_settings->show();
                w = m_settings;
            }
            else if (what == QLatin1String("wizard"))
            {
                if (!m_wizard)
                    m_wizard = new WelcomeWindow;
                m_wizard->resize(1040, 700);
                m_wizard->show();
                w = m_wizard;
            }
            if (!w)
            {
                g_out << QStringLiteral("не знаю окна: ") + what;
                return;
            }
            w->raise();
            w->activateWindow();
            QApplication::setActiveWindow(w);
        }

        void start()
        {
            QTimer::singleShot(100, this, [this] { tick(); });
        }

    private:
        // Одна команда за раз; следующий шаг назначается до неё: клик может открыть меню или вопрос и не вернуться
        void tick()
        {
            QTimer::singleShot(m_queue.isEmpty() ? 100 : 180, this, [this] { tick(); });
            if (m_until > QDateTime::currentMSecsSinceEpoch())
                return;
            if (!m_queue.isEmpty())
            {
                const QString c = m_queue.takeFirst();
                m_idle.restart();
                run(c);
                if (m_queue.isEmpty())
                    m_finish = true;
                return;
            }
            if (m_finish)
            {
                m_finish = false;
                reloadChanged();
                m_until = QDateTime::currentMSecsSinceEpoch() + 300;
                m_answer = true;
                return;
            }
            if (m_answer)
            {
                m_answer = false;
                answer();
                return;
            }
            QFile f(g_dir + QStringLiteral("/cmd.txt"));
            if (f.exists() && f.open(QIODevice::ReadOnly))
            {
                const QString all = QString::fromUtf8(f.readAll());
                f.close();
                if (!f.remove())
                    return;
                g_out.clear();
                for (const QString& line : all.split(QLatin1Char('\n')))
                    if (!line.trimmed().isEmpty())
                        m_queue << line.trimmed();
                m_finish = m_queue.isEmpty();
            }
            else if (m_idle.isValid() && m_idle.elapsed() > 20 * 60 * 1000)
                ::ExitProcess(0);
            if (!m_idle.isValid())
                m_idle.start();
        }

        // Настоящие процессы сообщают друг другу событиями; здесь всё в одном процессе — сверяем файлы
        void reloadChanged()
        {
            const auto stamp = [](const QString& p) { return QFileInfo(p).lastModified().toMSecsSinceEpoch(); };
            const qint64 s = stamp(Settings::filePath()), i = stamp(Config::instance().filePath());
            if (m_menu && s != m_sStamp)
                m_menu->reloadSettings();
            if (m_menu && i != m_iStamp && ((m_settings && m_settings->isVisible()) || (m_wizard && m_wizard->isVisible()))) // сама правка меню подсказку «Вернуть» не гасит
                m_menu->itemsChangedOutside();
            m_sStamp = s;
            m_iStamp = i;
        }

        QList<QWidget*> windows() const // снизу вверх
        {
            QList<QWidget*> out;
            for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
                if (QWidget* w = QWidget::find(WId(h)); w && w->isWindow() && w->isVisible())
                    out.prepend(w);
            return out;
        }

        QWidget* target(const QPoint& g, QPoint& local) const
        {
            QWidget* top = QApplication::activePopupWidget();
            if (!top || !top->geometry().contains(g))
            {
                const auto all = windows();
                QWidget* hit = nullptr;
                for (auto it = all.crbegin(); it != all.crend() && !hit; ++it)
                    if ((*it)->geometry().contains(g) && !(*it)->testAttribute(Qt::WA_TransparentForMouseEvents))
                        hit = *it;
                if (top) // клик мимо открытого меню закрывает его
                {
                    local = top->mapFromGlobal(g);
                    return top;
                }
                top = hit;
            }
            if (!top)
                return nullptr;
            QWidget* c = top->childAt(top->mapFromGlobal(g));
            c = c ? c : top;
            if (QWidget* modal = QApplication::activeModalWidget(); modal && !qobject_cast<QMenu*>(top) && modal != c->window())
            {
                g_out << QStringLiteral("клик не прошёл: поверх открыт вопрос «%1»").arg(modal->windowTitle());
                return nullptr;
            }
            local = c->mapFromGlobal(g);
            return c;
        }

        void mouse(QEvent::Type t, QWidget* w, const QPoint& g, Qt::MouseButton b, Qt::MouseButtons held)
        {
            if (!w)
                return;
            QMouseEvent e(t, QPointF(w->mapFromGlobal(g)), QPointF(w->window()->mapFromGlobal(g)), QPointF(g), b, held, m_mods);
            QApplication::sendEvent(w, &e);
        }

        void hover(QWidget* w, const QPoint& g)
        {
            if (m_under != w)
            {
                if (m_under)
                {
                    QEvent leave(QEvent::Leave);
                    m_under->setAttribute(Qt::WA_UnderMouse, false);
                    QApplication::sendEvent(m_under, &leave);
                }
                m_under = w;
                if (w)
                {
                    const QPointF l = w->mapFromGlobal(g);
                    QEnterEvent in(l, l, QPointF(g));
                    w->setAttribute(Qt::WA_UnderMouse, true);
                    QApplication::sendEvent(w, &in);
                }
            }
            mouse(QEvent::MouseMove, w, g, Qt::NoButton, Qt::NoButton);
        }

        void click(const QPoint& g, Qt::MouseButton b, bool twice)
        {
            QPoint l;
            QPointer<QWidget> w = target(g, l);
            if (!w)
                return;
            hover(w, g);
            if (!w)
                return;
            for (QWidget* f = w; f; f = f->isWindow() ? nullptr : f->parentWidget())
                if (f->isEnabled() && (f->focusPolicy() & Qt::ClickFocus))
                {
                    QApplication::setActiveWindow(f->window());
                    f->setFocus(Qt::MouseFocusReason);
                    break;
                }
            mouse(QEvent::MouseButtonPress, w, g, b, b);
            if (b == Qt::RightButton && w)
            {
                QContextMenuEvent c(QContextMenuEvent::Mouse, w->mapFromGlobal(g), g, m_mods);
                QTimer::singleShot(0, w, [w, g, this] { mouse(QEvent::MouseButtonRelease, w, g, Qt::RightButton, Qt::NoButton); });
                QApplication::sendEvent(w, &c);
                return;
            }
            mouse(QEvent::MouseButtonRelease, w, g, b, Qt::NoButton);
            if (twice && w)
            {
                mouse(QEvent::MouseButtonDblClick, w, g, b, b);
                mouse(QEvent::MouseButtonRelease, w, g, b, Qt::NoButton);
            }
        }

        void drag(const QPoint& a, const QPoint& b)
        {
            QPoint l;
            QPointer<QWidget> w = target(a, l);
            if (!w)
                return;
            hover(w, a);
            mouse(QEvent::MouseButtonPress, w, a, Qt::LeftButton, Qt::LeftButton);
            for (int i = 1; i <= 12 && w; ++i)
            {
                mouse(QEvent::MouseMove, w, a + (b - a) * i / 12, Qt::NoButton, Qt::LeftButton);
                QEventLoop wait;
                QTimer::singleShot(16, &wait, &QEventLoop::quit);
                wait.exec();
            }
            if (!m_hold)
                mouse(QEvent::MouseButtonRelease, w, b, Qt::LeftButton, Qt::NoButton);
        }

        void key(int k, Qt::KeyboardModifiers mods, const QString& text)
        {
            QWidget* w = QApplication::activePopupWidget();
            if (!w)
                w = QApplication::focusWidget();
            if (!w)
                w = QApplication::activeWindow();
            if (!w && !windows().isEmpty())
                w = windows().last();
            if (!w)
                return;
            QPointer<QWidget> p = w;
            if (k == Qt::Key_Menu || (k == Qt::Key_F10 && (mods & Qt::ShiftModifier))) // так это присылает Windows
            {
                QContextMenuEvent c(QContextMenuEvent::Keyboard, w->rect().center(), w->mapToGlobal(w->rect().center()));
                QApplication::sendEvent(w, &c);
                return;
            }
            QKeyEvent down(QEvent::KeyPress, k, mods, text);
            QKeyEvent sc(QEvent::ShortcutOverride, k, mods, text);
            QApplication::sendEvent(w, &sc);
            if (p)
                QApplication::sendEvent(p, &down);
            QKeyEvent up(QEvent::KeyRelease, k, mods, text);
            if (p)
                QApplication::sendEvent(p, &up);
        }

        // Что написано на экране и где: по нему команда «tap» находит кнопку
        struct Named
        {
            QString text, kind;
            QRect rect;
        };
        QList<Named> named() const
        {
            QList<Named> out;
            QWidget* only = QApplication::activeModalWidget();
            for (QWidget* top : windows())
            {
                if (auto* m = qobject_cast<QMenu*>(top))
                {
                    for (QAction* a : m->actions())
                        if (a->isVisible() && !a->isSeparator() && !a->text().isEmpty())
                            out.prepend({a->text().remove(QLatin1Char('&')), a->isEnabled() ? QStringLiteral("пункт") : QStringLiteral("пункт, серый"),
                                         QRect(m->mapToGlobal(m->actionGeometry(a).topLeft()), m->actionGeometry(a).size())});
                    continue;
                }
                if (only && top != only)
                    continue;
                for (QWidget* w : top->findChildren<QWidget*>())
                {
                    if (!w->isVisible() || w->visibleRegion().isEmpty() || w->window() != top)
                        continue;
                    QString text = w->accessibleName(), kind;
                    if (auto* b = qobject_cast<QAbstractButton*>(w))
                    {
                        text = text.isEmpty() ? b->text() : text;
                        kind = b->isCheckable() ? (b->isChecked() ? QStringLiteral("вкл") : QStringLiteral("выкл")) : QStringLiteral("кнопка");
                    }
                    else if (auto* e = qobject_cast<QLineEdit*>(w))
                    {
                        text = text.isEmpty() ? e->placeholderText() : text;
                        kind = QStringLiteral("поле «%1»").arg(e->text());
                    }
                    else if (auto* lab = qobject_cast<QLabel*>(w))
                    {
                        text = lab->text();
                        kind = QStringLiteral("надпись");
                    }
                    else if (w->focusPolicy() != Qt::NoFocus)
                        kind = QStringLiteral("элемент");
                    if (text.isEmpty() || kind.isEmpty())
                        continue;
                    const QRect vis = w->visibleRegion().boundingRect();
                    out.append({text.remove(QLatin1Char('&')), w->isEnabled() ? kind : kind + QStringLiteral(", серый"), QRect(w->mapToGlobal(vis.topLeft()), vis.size())});
                }
            }
            return out;
        }

        void run(const QString& line)
        {
            const QString cmd = line.section(QLatin1Char(' '), 0, 0), rest = line.section(QLatin1Char(' '), 1);
            const QStringList n = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            const auto at = [&](int i) { return QPoint(n.value(i).toInt(), n.value(i + 1).toInt()) + m_origin; };
            if (cmd == QLatin1String("open"))
                open(rest);
            else if (cmd == QLatin1String("click"))
                click(at(0), Qt::LeftButton, false);
            else if (cmd == QLatin1String("dclick"))
                click(at(0), Qt::LeftButton, true);
            else if (cmd == QLatin1String("rclick"))
                click(at(0), Qt::RightButton, false);
            else if (cmd == QLatin1String("mclick"))
                click(at(0), Qt::MiddleButton, false);
            else if (cmd == QLatin1String("move"))
            {
                QPoint l;
                hover(target(at(0), l), at(0));
            }
            else if (cmd == QLatin1String("drag"))
                drag(at(0), at(2));
            else if (cmd == QLatin1String("hold")) // начать перенос и не отпускать: посмотреть, что видно по пути
            {
                m_hold = true;
                drag(at(0), at(2));
                m_hold = false;
            }
            else if (cmd == QLatin1String("wheel"))
            {
                QPoint l;
                if (QWidget* w = target(at(0), l))
                {
                    QWheelEvent e(QPointF(l), QPointF(at(0)), {}, QPoint(0, n.value(2).toInt() * 120), Qt::NoButton, m_mods, Qt::NoScrollPhase, false);
                    QApplication::sendEvent(w, &e);
                    for (QWidget* p = w; !e.isAccepted() && !p->isWindow() && p->parentWidget();)
                    {
                        p = p->parentWidget();
                        QWheelEvent up(QPointF(p->mapFromGlobal(at(0))), QPointF(at(0)), {}, QPoint(0, n.value(2).toInt() * 120), Qt::NoButton, m_mods, Qt::NoScrollPhase, false);
                        QApplication::sendEvent(p, &up);
                        if (up.isAccepted())
                            break;
                    }
                }
            }
            else if (cmd == QLatin1String("tap") || cmd == QLatin1String("rtap"))
            {
                QList<Named> hits;
                for (const Named& x : named())
                    if (x.text.compare(rest, Qt::CaseInsensitive) == 0)
                        hits << x;
                if (hits.isEmpty())
                    for (const Named& x : named())
                        if (x.text.contains(rest, Qt::CaseInsensitive))
                            hits << x;
                std::stable_sort(hits.begin(), hits.end(), [](const Named& a, const Named& b) {                     const auto rank = [](const Named& x) { return x.kind.startsWith(QStringLiteral("надпись")) ? 2 : x.kind.startsWith(QStringLiteral("вкл")) || x.kind.startsWith(QStringLiteral("выкл")) ? 0 : 1; };
                    return rank(a) < rank(b);
                });
                if (hits.isEmpty())
                    g_out << QStringLiteral("не вижу на экране: ") + rest;
                else
                    click(hits[0].rect.center(), cmd == QLatin1String("tap") ? Qt::LeftButton : Qt::RightButton, false);
            }
            else if (cmd == QLatin1String("type"))
            {
                for (const QChar c : rest)
                    key(0, Qt::NoModifier, QString(c));
            }
            else if (cmd == QLatin1String("key"))
            {
                const QKeySequence s(rest, QKeySequence::PortableText);
                if (s.isEmpty())
                    g_out << QStringLiteral("не знаю клавиши: ") + rest;
                else
                    key(s[0].key(), s[0].keyboardModifiers(), s[0].key() == Qt::Key_Return ? QStringLiteral("\r") : s[0].key() == Qt::Key_Space ? QStringLiteral(" ") : QString());
            }
            else if (cmd == QLatin1String("wait"))
                m_until = QDateTime::currentMSecsSinceEpoch() + qBound(0, rest.toInt(), 10000);
            else if (cmd == QLatin1String("list"))
                m_list = true;
            else if (cmd == QLatin1String("close")) // крестик верхнего окна
            {
                if (!windows().isEmpty())
                    windows().last()->close();
            }
            else if (cmd == QLatin1String("guard")) // проверка самой защиты
            {
                HANDLE t = nullptr;
                DWORD n1 = 0;
                BYTE buf[128];
                OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t);
                GetTokenInformation(t, TokenIntegrityLevel, buf, sizeof(buf), &n1);
                const PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf)->Label.Sid;
                g_out << QStringLiteral("уровень %1").arg(*GetSidSubAuthority(sid, 0));
                const BOOL opened = OpenClipboard(nullptr);
                g_out << QStringLiteral("буфер: данные %1").arg(opened && GetClipboardData(CF_UNICODETEXT) ? QStringLiteral("ВИДНЫ") : QStringLiteral("закрыты"));
                if (opened)
                    CloseClipboard();
                STARTUPINFOW si{sizeof(si)};
                PROCESS_INFORMATION pi{};
                wchar_t cmdline[] = L"cmd.exe /c exit";
                g_out << QStringLiteral("чужая программа: %1").arg(CreateProcessW(nullptr, cmdline, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) ? QStringLiteral("ЗАПУСТИЛАСЬ") : QStringLiteral("запрещена"));
                HKEY k = nullptr;
                g_out << QStringLiteral("реестр: %1").arg(RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS ? QStringLiteral("ОТКРЫТ") : QStringLiteral("закрыт"));
                HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\StartMenu.App.Show");
                g_out << QStringLiteral("меню владельца: %1").arg(ev ? QStringLiteral("ДОСТУПНО") : QStringLiteral("недоступно"));
                g_out << QStringLiteral("файл настроек: ") + Settings::filePath();
                g_out << QStringLiteral("файл плиток: ") + Config::instance().filePath();
            }
            else if (cmd == QLatin1String("quit"))
                ::ExitProcess(0);
            else
                g_out << QStringLiteral("не знаю команды: ") + line;
        }

        void answer()
        {
            const auto all = windows();
            QRect box;
            for (QWidget* w : all)
                box |= w->geometry();
            if (box.isEmpty())
                box = QRect(0, 0, 400, 100);
            box.adjust(-20, -20, 20, 20);
            m_origin = box.topLeft();
            QImage img(box.size(), QImage::Format_RGB32);
            img.fill(QColor(0x5A, 0x6B, 0x7C));
            {
                QPainter p(&img);
                for (QWidget* w : all)
                    p.drawPixmap(QRect(w->geometry().topLeft() - m_origin, w->size()), w->grab());
            }
            img.save(g_dir + QStringLiteral("/screen.png"));
            for (QWidget* w : all)
                g_out << QStringLiteral("окно: %1 «%2» %3,%4 %5×%6").arg(QString::fromLatin1(w->metaObject()->className()), w->windowTitle())
                             .arg(w->geometry().x() - m_origin.x()).arg(w->geometry().y() - m_origin.y()).arg(w->width()).arg(w->height());
            if (QWidget* f = QApplication::focusWidget())
                g_out << QStringLiteral("фокус: ") + (f->accessibleName().isEmpty() ? QString::fromLatin1(f->metaObject()->className()) : f->accessibleName());
            if (std::exchange(m_list, false))
                for (const Named& x : named())
                    g_out << QStringLiteral("  [%1,%2] %3: %4").arg(x.rect.center().x() - m_origin.x()).arg(x.rect.center().y() - m_origin.y()).arg(x.kind, x.text);
            QFile f(g_dir + QStringLiteral("/out.tmp"));
            if (f.open(QIODevice::WriteOnly))
            {
                f.write(g_out.join(QLatin1Char('\n')).toUtf8() + '\n');
                f.close();
                QFile::remove(g_dir + QStringLiteral("/out.txt"));
                f.rename(g_dir + QStringLiteral("/out.txt"));
            }
        }

        QPointer<StartWindow> m_menu;
        QPointer<SettingsWindow> m_settings;
        QPointer<WelcomeWindow> m_wizard;
        QPointer<QWidget> m_under;
        QStringList m_queue;
        QPoint m_origin;
        Qt::KeyboardModifiers m_mods;
        qint64 m_until = 0, m_sStamp = 0, m_iStamp = 0;
        bool m_finish = false, m_answer = false, m_list = false, m_hold = false;
        QElapsedTimer m_idle;
    };
    Player* g_player = nullptr;

    // Папку — на запись процессу с низким уровнем доверия (только внутрь песочницы)
    void openForLow(const QString& dir)
    {
        QDir().mkpath(dir);
        QProcess p;
        p.start(QStringLiteral("icacls.exe"), {QDir::toNativeSeparators(dir), QStringLiteral("/setintegritylevel"), QStringLiteral("(OI)(CI)L"), QStringLiteral("/T"), QStringLiteral("/Q")});
        p.waitForFinished(15000);
    }

    int fail(const char* what)
    {
        fprintf(stderr, "play: %s, %lu\n", what, GetLastError());
        return 2;
    }
}

namespace PlayBox
{
bool active() { return g_active; }
void log(const QString& line) { g_out << line; }

QList<Item> apps()
{
    static const char* const list[][2] = {
        {"Браузер", "browser"}, {"Почта", "mail"}, {"Календарь", "calendar"}, {"Заметки", "notes"}, {"Файлы", "files"},
        {"Дизайн", "design"}, {"Фото", "photos"}, {"Видео", "video"}, {"Код", "code"}, {"Музыка", "music"}, {"Игры", "games"}, {"Чат", "chat"}};
    QList<Item> out;
    for (const auto& a : list)
    {
        Item it;
        it.name = Lang::tr(QString::fromUtf8(a[0]));
        it.path = QStringLiteral("demo:") + QLatin1String(a[1]);
        it.icon = it.path;
        out << it;
    }
    std::sort(out.begin(), out.end(), [](const Item& x, const Item& y) { return x.name.localeAwareCompare(y.name) < 0; });
    return out;
}

void self(const QStringList& args)
{
    if (!g_player)
        return;
    const QString a = args.value(0);
    const QString what = a == QLatin1String("--settings") ? QStringLiteral("settings") : a == QLatin1String("--welcome") ? QStringLiteral("wizard")
                         : a == QLatin1String("--menu") ? QStringLiteral("menu") : QString();
    log(QStringLiteral("программа открыла себя: ") + args.join(QLatin1Char(' ')));
    if (!what.isEmpty())
        QTimer::singleShot(0, g_player, [what] { g_player->open(what); });
}

int host(const QString& dir, const QStringList& args)
{
    const QString full = QDir(dir).absolutePath();
    // Все данные песочницы — в самой папке (AppData внутри неё: см. USERPROFILE в inner)
    if (args.contains(QStringLiteral("--fresh")))
        QDir(full + QStringLiteral("/AppData")).removeRecursively();
    openForLow(full);
    for (const char* f : {"/cmd.txt", "/out.txt", "/screen.png"})
        QFile::remove(full + QLatin1String(f));

    // Свой рабочий стол: окна никто не видит, мышь и фокус владельца не затронуты
    PSECURITY_DESCRIPTOR sd = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;WD)S:(ML;;NW;;;LW)", SDDL_REVISION_1, &sd, nullptr);
    SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
    HDESK desk = CreateDesktopW(L"StartMenuPlay", nullptr, nullptr, 0, GENERIC_ALL, &sa);
    if (!desk)
        return fail("рабочий стол");

    // Урезанный токен: без привилегий и с низким уровнем доверия
    HANDLE own = nullptr, token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &own) || !CreateRestrictedToken(own, DISABLE_MAX_PRIVILEGE, 0, nullptr, 0, nullptr, 0, nullptr, &token))
        return fail("токен");
    PSID low = nullptr;
    ConvertStringSidToSidW(L"S-1-16-4096", &low);
    TOKEN_MANDATORY_LABEL label{};
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    label.Label.Sid = low;
    if (!SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(low)))
        return fail("уровень доверия");

    // Ни дочерних процессов, ни буфера, ни выключения, ни системных параметров
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    lim.BasicLimitInformation.ActiveProcessLimit = 1;
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
    ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_READCLIPBOARD | JOB_OBJECT_UILIMIT_WRITECLIPBOARD
                             | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS | JOB_OBJECT_UILIMIT_DESKTOP;
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof(lim))
        || !SetInformationJobObject(job, JobObjectBasicUIRestrictions, &ui, sizeof(ui)))
        return fail("ограничения");

    std::wstring cmd = L"\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString() + L"\" --play-inner \""
                       + QDir::toNativeSeparators(full).toStdWString() + L"\"";
    for (const QString& a : args)
        cmd += L" \"" + a.toStdWString() + L"\"";
    STARTUPINFOW si{sizeof(si)};
    std::wstring deskName = L"StartMenuPlay";
    si.lpDesktop = deskName.data();
    PROCESS_INFORMATION pi{};
    if (!CreateProcessAsUserW(token, nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi))
        return fail("запуск");
    if (!AssignProcessToJobObject(job, pi.hProcess))
    {
        TerminateProcess(pi.hProcess, 3); // без ограничений не запускаем
        return fail("ограничения процесса");
    }
    ResumeThread(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    return int(code);
}

int inner(int argc, char* argv[])
{
    // Запустили без песочницы — отказ: защита держится на урезанных правах
    BOOL inJob = FALSE;
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
    IsProcessInJob(GetCurrentProcess(), nullptr, &inJob);
    if (!inJob || !QueryInformationJobObject(nullptr, JobObjectBasicUIRestrictions, &ui, sizeof(ui), nullptr) || !(ui.UIRestrictionsClass & JOB_OBJECT_UILIMIT_READCLIPBOARD))
        return 4;
    g_active = true;
    QStandardPaths::setTestModeEnabled(true);
    FileSearch::setSource(nullptr);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("StartMenu"));
    app.setQuitOnLastWindowClosed(false);
    QApplication::setStyle(QStringLiteral("Fusion"));
    const QStringList args = app.arguments();
    g_dir = QDir::fromNativeSeparators(args.value(args.indexOf(QStringLiteral("--play-inner")) + 1));
    for (const char* v : {"APPDATA", "LOCALAPPDATA", "USERPROFILE"}) // ключи и списки других программ не читаем
        qputenv(v, g_dir.toUtf8());
    qputenv("STARTMENU_NO_MEDIA", "1");
    Demo::enable();
    Settings& s = Settings::get();
    const bool first = !QFile::exists(Settings::filePath());
    s.load();
    const int li = int(args.indexOf(QStringLiteral("--lang")));
    if (li >= 0)
        s.language = args.value(li + 1);
    if (args.contains(QStringLiteral("--light")))
        s.theme = 1;
    if (li >= 0 || args.contains(QStringLiteral("--light"))) // окна перечитывают файл
        s.save();
    s.apply();
    Lang::load(s.language);
    Config& c = Config::instance();
    c.load();
    if (!first || !args.contains(QStringLiteral("--fresh")))
        if (!QFile::exists(c.filePath()))
        {
            Demo::fillConfig();
            c.save();
        }
    Player player;
    g_player = &player;
    player.start();
    return app.exec();
}
}
