#include "FileWorkHost.h"
#include "AppIcon.h"
#include "Lang.h"
#include "PanelEvents.h"
#include "Settings.h"
#include "Shell.h"
#include "SysControl.h"
#include "WaitLogic.h"
#include "widgets/PathCheck.h"

#include <QApplication>
#include <QClipboard>
#include <QCollator>
#include <QCursor>
#include <QDir>
#include <QDrag>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QImageReader>
#include <QScreen>
#include <QMimeData>
#include <QMouseEvent>
#include <QThread>
#include <QUrl>
#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

namespace
{
// Сетевой путь открываем в своём потоке: ShellExecute на недоступной сети висит секундами
void openFile(const QString& path)
{
    if (!isRemotePath(path))
    {
        WinShell::open(path);
        return;
    }
    QThread* t = QThread::create([native = QDir::toNativeSeparators(path).toStdWString()] {
        const bool co = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_NOASYNC;
        info.lpFile = native.c_str();
        info.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&info);
        if (co)
            CoUninitialize();
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}
}

FileWorkHost::FileWorkHost(QObject* parent) : QObject(parent)
{
    connect(&m_tick, &QTimer::timeout, this, &FileWorkHost::tick);
}

FileWorkHost::~FileWorkHost() { cancel(); }

void FileWorkHost::cancel()
{
    if (m_ctl)
        m_ctl->cancel = true;
}

void FileWorkHost::attach(ShelfFlyout* fly)
{
    using Do = ShelfFlyout::Do;
    m_fly = fly;
    connect(fly, &ShelfFlyout::act, this, [this](Do d, const QStringList& files) {
        if (files.isEmpty())
            return;
        if (d == Do::Reveal)
        {
            WinShell::showInFolder(files.first());
            if (m_fly)
                m_fly->closeAnimated();
            return;
        }
        if (d == Do::Open)
        {
            openFile(files.first());
            if (m_fly)
                m_fly->closeAnimated();
            return;
        }
        QStringList out;
        for (const QString& f : files)
            out.append(QDir::toNativeSeparators(f));
        QGuiApplication::clipboard()->setText(out.join(QLatin1Char('\n')));
        if (m_fly && !working())
            m_fly->setNote(TXT("Путь скопирован"));
    }, Qt::QueuedConnection);
    connect(fly, &ShelfFlyout::start, this, [this](const FileWork::Job& job, const QStringList& files) { start(job, files); }, Qt::QueuedConnection);
    connect(fly, &ShelfFlyout::cancel, this, &FileWorkHost::cancel);
    connect(fly, &ShelfFlyout::needInfo, this, [this](const QString& path) {
        SysControl::runAsync<MediaWork::Info>(this, [path] { return MediaWork::probe(path); }, [this, path](MediaWork::Info i) {
            if (m_fly)
                m_fly->setInfo(path, i);
        });
    });
    if (working())
    {
        fly->setBusy(true);
        tick();
    }
}

bool FileWorkHost::start(const FileWork::Job& job, const QStringList& files)
{
    if (working() || files.isEmpty())
        return false;
    const auto ctl = std::make_shared<MediaWork::Control>();
    m_ctl = ctl;
    m_act = job.act;
    m_clock.start();
    m_tick.start(100);
    if (m_fly)
        m_fly->setBusy(true);
    tick();
    SysControl::runAsync<FileWork::Result>(this, [job, files, ctl, spare = ClipEvent::keepDir()] { return FileWork::run(job, files, spare, ctl.get()); }, [this](FileWork::Result r) {
        m_tick.stop();
        m_ctl.reset();
        if (m_fly)
        {
            m_fly->setBusy(false);
            if (!r.error.isEmpty())
                m_fly->setNote(r.error, true);
            else if (r.cancelled)
                m_fly->setNote(TXT("Отменено"));
            else if (r.made.size() == 1)
            {
                const QFileInfo fi(r.made.first());
                QString text = fi.fileName() + QStringLiteral(" · ") + Downloads::sizeText(fi.size());
                if (const QSize px = FileWork::isImage(fi.filePath()) ? QImageReader(fi.filePath()).size() : QSize(); px.isValid())
                    text += QStringLiteral(" · %1×%2").arg(px.width()).arg(px.height());
                m_fly->setNote(TXT("Готово: %1").arg(text));
            }
            else
                m_fly->setNote(TXT("Готово: %1").arg(r.made.size()));
        }
        emit finished(r);
    });
    return true;
}

void FileWorkHost::tick()
{
    if (!m_ctl)
        return;
    const int k = permille();
    const qint64 ms = m_clock.elapsed();
    QString text = m_ctl->cancel ? TXT("Отменяю…") : TXT("Делаю копию…");
    if (!m_ctl->cancel && k > 0)
    {
        text = QStringLiteral("%1%").arg(k / 10);
        if (ms > 2000 && k >= 30 && k < 1000) // раньше оценка скачет
            text += QStringLiteral(" · ") + TXT("осталось %1").arg(TimerFile::left(ms * (1000 - k) / k));
    }
    if (m_fly)
        m_fly->setProgress(k, text);
    emit progress();
}

// ---------- окошко из Проводника ----------

namespace
{
constexpr wchar_t FileClass[] = L"StartMenu.App.FileWork";
QStringList g_paths;
qint64 g_last = 0;

LRESULT CALLBACK collect(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_COPYDATA)
    {
        const auto* d = reinterpret_cast<const COPYDATASTRUCT*>(lp);
        if (!d || d->dwData != 1 || !d->lpData || d->cbData % 2 || d->cbData > 65536)
            return FALSE;
        const QString path = QString::fromWCharArray(static_cast<const wchar_t*>(d->lpData), static_cast<int>(d->cbData / 2));
        if (!g_paths.contains(path, Qt::CaseInsensitive) && g_paths.size() < 500)
            g_paths.append(path);
        g_last = static_cast<qint64>(GetTickCount64());
        return TRUE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}

int FileWorkHost::runCommand(int& argc, char** argv, const QString& path)
{
    const QString mine = QDir::cleanPath(QDir::fromNativeSeparators(path));
    HANDLE mutex = nullptr;
    // Кто-то уже собирает — отдаём ему путь и выходим, не запуская Qt
    for (int i = 0; i < 60; ++i)
    {
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\StartMenu.App.FileWork");
        if (mutex && GetLastError() != ERROR_ALREADY_EXISTS)
            break;
        if (mutex)
            CloseHandle(mutex);
        mutex = nullptr;
        if (const HWND w = FindWindowExW(HWND_MESSAGE, nullptr, FileClass, nullptr))
        {
            const std::wstring s = mine.toStdWString();
            COPYDATASTRUCT d{1, static_cast<DWORD>(s.size() * 2), const_cast<wchar_t*>(s.data())};
            DWORD_PTR ok = 0;
            if (SendMessageTimeoutW(w, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&d), SMTO_ABORTIFHUNG, 3000, &ok) && ok)
                return 0;
        }
        Sleep(50);
    }
    if (!mutex)
        return 1;
    WNDCLASSW wc{};
    wc.lpfnWndProc = collect;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = FileClass;
    RegisterClassW(&wc);
    HWND box = CreateWindowExW(0, FileClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    g_paths = {mine};
    g_last = static_cast<qint64>(GetTickCount64());

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("StartMenu"));
    QApplication::setStyle(QStringLiteral("Fusion"));
    app.setWindowIcon(AppIcon::icon());
    app.setQuitOnLastWindowClosed(false);
    const QPoint at = QCursor::pos();
    Settings::panelProcess = true; // тема и вид — как у панели
    Settings::get().load();
    Lang::load(Settings::get().language);

    FileWorkHost host;
    bool shown = false;
    QPointer<ShelfFlyout> fly;
    const auto done = [&] {
        if (shown && !fly && !host.working())
            app.quit();
    };
    connect(&host, &FileWorkHost::finished, &app, done);
    const auto show = [&] {
        QCollator order;
        order.setNumericMode(true);
        std::sort(g_paths.begin(), g_paths.end(), [&order](const QString& a, const QString& b) { return order.compare(a, b) < 0; });
        QList<ShelfFlyout::File> files;
        QFileIconProvider icons;
        const qreal dpr = app.devicePixelRatio();
        for (const QString& p : std::as_const(g_paths))
        {
            const QFileInfo fi(p);
            const QString name = fi.fileName();
            const bool remote = isRemotePath(p);
            files.append({p, name.isEmpty() ? QDir::toNativeSeparators(p) : name, fi.isFile() ? fi.size() : -1, !fi.exists(),
                          (remote || files.size() > 40 ? icons.icon(QFileIconProvider::File) : icons.icon(fi)).pixmap(qRound(20 * dpr))});
        }
        fly = new ShelfFlyout(lookForSettings(Settings::get()), files, false);
        host.attach(fly);
        connect(fly, &ShelfFlyout::dragOut, &app, [&fly](const QString& p) {
            if (!fly)
                return;
            auto* mime = new QMimeData;
            mime->setUrls({QUrl::fromLocalFile(p)});
            auto* drag = new QDrag(fly);
            drag->setMimeData(mime);
            drag->exec(Qt::CopyAction);
        }, Qt::QueuedConnection);
        connect(fly, &QObject::destroyed, &app, [&] { QTimer::singleShot(0, &app, done); });
        shown = true;
        if (const QString shot = qEnvironmentVariable("STARTMENU_FILE_SHOT"); !shot.isEmpty()) // проверка без показа: снимок, нажатия, снимок
        {
            fly->grab().save(shot + QStringLiteral("-1.png"));
            QString info = QStringLiteral("dpi %1, курсор %2,%3\n").arg(GetDpiForSystem()).arg(at.x()).arg(at.y());
            info += QStringLiteral("осведомлён %1\n").arg(GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext()));
            for (const QScreen* s : app.screens())
            {
                const QRect g = s->geometry(), a = s->availableGeometry();
                info += QStringLiteral("экран %1,%2 %3x%4 рабочая %5,%6 %7x%8 dpr %9\n").arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height()).arg(a.x()).arg(a.y()).arg(a.width()).arg(a.height()).arg(s->devicePixelRatio());
            }
            if (qEnvironmentVariable("STARTMENU_FILE_DO") == QLatin1String("place")) // окошко по всему экрану, не выводя его: целиком ли видно и стоит ли верх на месте
            {
                fly->setAttribute(Qt::WA_DontShowOnScreen);
                const QRect a = app.primaryScreen()->availableGeometry();
                int n = 0, out = 0, jumps = 0;
                for (int ix = 0; ix <= 8; ++ix)
                    for (int iy = 0; iy <= 24; ++iy)
                    {
                        const QPoint c(a.left() + (a.width() - 1) * ix / 8, a.top() + (a.height() - 1) * iy / 24);
                        fly->popupAt(c);
                        int top = -1;
                        for (const ShelfFlyout::Do d : {ShelfFlyout::Do::Open, ShelfFlyout::Do::Shrink, ShelfFlyout::Do::Convert, ShelfFlyout::Do::Convert})
                        {
                            if (d != ShelfFlyout::Do::Open)
                                fly->pressTile(d);
                            const QRect g = fly->islandRect().translated(fly->pos());
                            ++n;
                            out += !a.contains(g);
                            jumps += top >= 0 && g.top() != top;
                            top = g.top();
                            if (ix == 4 && iy % 8 == 0)
                                info += QStringLiteral("курсор y %1 → окошко %2…%3\n").arg(c.y()).arg(g.top()).arg(g.bottom());
                        }
                    }
                // Мышь: взять за нижнюю строку и сдвинуть, раскрыть настройки, нажать на выбранный файл
                fly->disconnect(&host);
                int reveals = 0;
                connect(fly, &ShelfFlyout::act, &app, [&reveals](ShelfFlyout::Do d, const QStringList&) { reveals += d == ShelfFlyout::Do::Reveal; });
                const auto mouse = [&](QEvent::Type t, const QPoint& local) {
                    QMouseEvent e(t, QPointF(local), QPointF(fly->pos() + local), Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(fly, &e);
                };
                const auto drag = [&](const QPoint& from, const QPoint& by) {
                    mouse(QEvent::MouseButtonPress, from);
                    mouse(QEvent::MouseMove, from + by);
                    mouse(QEvent::MouseButtonRelease, from);
                };
                fly->popupAt(a.center());
                fly->finishShow();
                const QPoint bottom(fly->width() / 2, fly->height() - 20), was = fly->pos();
                drag(bottom, {-300, -200});
                const QPoint now = fly->pos();
                fly->pressTile(ShelfFlyout::Do::Shrink);
                info += QStringLiteral("сдвиг %1,%2; после раскрытия верх %3\n").arg(now.x() - was.x()).arg(now.y() - was.y()).arg(fly->pos() == now ? QStringLiteral("на месте") : QStringLiteral("УШЁЛ"));
                drag({fly->width() / 2, fly->height() - 8}, {5000, 5000});
                info += QStringLiteral("за угол экрана: %1\n").arg(a.contains(fly->islandRect().translated(fly->pos())) ? QStringLiteral("не вышло") : QStringLiteral("ВЫШЛО"));
                const QPoint row = fly->innerOrigin() + QPoint(60, 15);
                mouse(QEvent::MouseButtonPress, row);
                mouse(QEvent::MouseButtonRelease, row);
                info += QStringLiteral("показать в Проводнике: %1\n").arg(reveals);
                info += QStringLiteral("проверено %1, за краем %2, верх прыгнул %3\n").arg(n).arg(out).arg(jumps);
            }
            if (QFile f(shot + QStringLiteral("-info.txt")); f.open(QIODevice::WriteOnly))
                f.write(info.toUtf8());
            const QString act = qEnvironmentVariable("STARTMENU_FILE_DO");
            connect(&host, &FileWorkHost::finished, &app, [&fly, &app, shot] {
                fly->grab().save(shot + QStringLiteral("-2.png"));
                app.quit();
            });
            if (act.isEmpty() || act == QLatin1String("place"))
                QTimer::singleShot(0, &app, &QCoreApplication::quit);
            else
                fly->selfPress(act == QLatin1String("zip") ? ShelfFlyout::Do::Zip : act == QLatin1String("shrink") || act == QLatin1String("frame") ? ShelfFlyout::Do::Shrink : ShelfFlyout::Do::Convert, act == QLatin1String("frame"));
            return;
        }
        fly->popupAt(at);
    };
    QTimer wait;
    connect(&wait, &QTimer::timeout, &app, [&] {
        if (static_cast<qint64>(GetTickCount64()) - g_last < 250)
            return;
        wait.stop();
        DestroyWindow(box); // следующий правый клик — уже новое окошко
        CloseHandle(mutex);
        show();
    });
    wait.start(30);
    return app.exec();
}
