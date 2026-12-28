#include "AdminHook.h"
#include "KeyHook.h"
#include "Settings.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>

#include <windows.h>
#include <shellapi.h>
#include <sddl.h>

#include <string>
#include <thread>

namespace AdminHook
{
namespace
{
    const wchar_t* kTaskName = L"StartMenu\\WinKeyHelper";

    // schtasks без прав администратора: только проверить, есть ли задание
    bool runQuiet(const std::wstring& args)
    {
        std::wstring cmd = L"schtasks.exe " + args;
        STARTUPINFOW si = {sizeof(si)};
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
            return false;
        WaitForSingleObject(pi.hProcess, 10000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return code == 0;
    }

    // Одна команда с правами администратора (один запрос UAC); ждём завершения
    bool runElevated(const std::wstring& cmdLine)
    {
        std::wstring params = L"/c " + cmdLine;
        SHELLEXECUTEINFOW sei = {sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NO_CONSOLE;
        sei.lpVerb = L"runas";
        sei.lpFile = L"cmd.exe";
        sei.lpParameters = params.c_str();
        sei.nShow = SW_HIDE;
        if (!ShellExecuteExW(&sei) || !sei.hProcess)
            return false; // отказались в окне UAC
        WaitForSingleObject(sei.hProcess, 30000);
        DWORD code = 1;
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
        return code == 0;
    }

    QString xmlEscape(QString s)
    {
        return s.replace('&', QStringLiteral("&amp;")).replace('<', QStringLiteral("&lt;")).replace('>', QStringLiteral("&gt;"))
            .replace('"', QStringLiteral("&quot;"));
    }

    QString currentUser()
    {
        return qEnvironmentVariable("USERDOMAIN") + QLatin1Char('\\') + qEnvironmentVariable("USERNAME");
    }

    // Открыть событие, созданное основной программой; пусто — программа не запущена
    bool eventSignaled(const wchar_t* name)
    {
        HANDLE e = OpenEventW(SYNCHRONIZE, FALSE, name);
        if (!e)
            return false;
        const bool on = WaitForSingleObject(e, 0) == WAIT_OBJECT_0;
        CloseHandle(e);
        return on;
    }

    void signal(const wchar_t* name)
    {
        if (HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
        {
            SetEvent(e);
            CloseHandle(e);
        }
    }
}

const wchar_t* kLaunchTask = L"StartMenu\\Launch";

QString taskXml(const QString& args, bool elevated)
{
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const QString user = xmlEscape(currentUser());
    return QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-16\"?>\n"
        "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
        "  <RegistrationInfo><Description>StartMenu</Description></RegistrationInfo>\n"
        "  <Triggers><LogonTrigger><Enabled>true</Enabled><UserId>%1</UserId></LogonTrigger></Triggers>\n"
        "  <Principals><Principal id=\"Author\"><UserId>%1</UserId><LogonType>InteractiveToken</LogonType>"
        "<RunLevel>%3</RunLevel></Principal></Principals>\n"
        "  <Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
        "<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        "<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>4</Priority>"
        "<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings></Settings>\n"
        "  <Actions Context=\"Author\"><Exec><Command>%2</Command>%4</Exec></Actions>\n"
        "</Task>\n")
        .arg(user, xmlEscape(exe), elevated ? QStringLiteral("HighestAvailable") : QStringLiteral("LeastPrivilege"),
             args.isEmpty() ? QString() : QStringLiteral("<Arguments>%1</Arguments>").arg(xmlEscape(args)));
}

QString writeXml(const QString& xml, const QString& name)
{
    const QString path = QDir::toNativeSeparators(QDir::tempPath() + QStringLiteral("/StartMenu-%1.xml").arg(name));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return {};
    f.write("\xFF\xFE");
    f.write(reinterpret_cast<const char*>(xml.utf16()), xml.size() * 2);
    return path;
}

bool launchTaskInstalled()
{
    return runQuiet(std::wstring(L"/Query /TN \"") + kLaunchTask + L"\"");
}

bool enableFastLaunch()
{
    const QString path = writeXml(taskXml(QString(), false), QStringLiteral("launch-task"));
    if (path.isEmpty())
        return false;
    const bool ok = runElevated(L"schtasks /Create /XML \"" + path.toStdWString() + L"\" /TN \"" + kLaunchTask + L"\" /F");
    QFile::remove(path);
    return ok && launchTaskInstalled();
}

bool disableFastLaunch()
{
    runElevated(std::wstring(L"schtasks /Delete /TN \"") + kLaunchTask + L"\" /F");
    return !launchTaskInstalled();
}

bool taskInstalled()
{
    return runQuiet(std::wstring(L"/Query /TN \"") + kTaskName + L"\"");
}

void startIfInstalled()
{
    if (taskInstalled())
        runQuiet(std::wstring(L"/Run /TN \"") + kTaskName + L"\"");
}

bool enable()
{
    // Задание: при входе этого пользователя, с наивысшими правами, без ограничения по времени и от батареи
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const QString user = xmlEscape(currentUser());
    const QString xml = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-16\"?>\n"
        "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
        "  <RegistrationInfo><Description>StartMenu: Win key in administrator windows</Description></RegistrationInfo>\n"
        "  <Triggers><LogonTrigger><Enabled>true</Enabled><UserId>%1</UserId></LogonTrigger></Triggers>\n"
        "  <Principals><Principal id=\"Author\"><UserId>%1</UserId><LogonType>InteractiveToken</LogonType>"
        "<RunLevel>HighestAvailable</RunLevel></Principal></Principals>\n"
        "  <Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
        "<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        "<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>4</Priority>"
        "<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings></Settings>\n"
        "  <Actions Context=\"Author\"><Exec><Command>%2</Command><Arguments>--hook-helper</Arguments></Exec></Actions>\n"
        "</Task>\n").arg(user, xmlEscape(exe));
    const QString path = QDir::toNativeSeparators(QDir::tempPath() + QStringLiteral("/StartMenu-helper-task.xml"));
    {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        f.write("\xFF\xFE"); // UTF-16LE с BOM — так schtasks читает XML без ошибок
        f.write(reinterpret_cast<const char*>(xml.utf16()), xml.size() * 2);
    }
    const std::wstring cmd = L"schtasks /Create /XML \"" + path.toStdWString() + L"\" /TN \"" + kTaskName + L"\" /F && schtasks /Run /TN \""
                             + kTaskName + L"\"";
    const bool ok = runElevated(cmd);
    QFile::remove(path);
    return ok && taskInstalled();
}

bool disable()
{
    const std::wstring cmd = std::wstring(L"schtasks /End /TN \"") + kTaskName + L"\" & schtasks /Delete /TN \"" + kTaskName + L"\" /F";
    runElevated(cmd);
    return !taskInstalled();
}

namespace
{
    struct Ask
    {
        quint32 magic = 0x534D5741;
        quint32 act = 0;
        quint64 hwnd = 0;
    };

    std::wstring pipeName()
    {
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        return L"\\\\.\\pipe\\StartMenu.App.Window." + std::to_wstring(session);
    }

    std::wstring exeOf(DWORD pid)
    {
        wchar_t path[1024] = {};
        DWORD n = 1024;
        if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
        {
            if (!QueryFullProcessImageNameW(p, 0, path, &n))
                n = 0;
            CloseHandle(p);
            return std::wstring(path, n);
        }
        return {};
    }

    // Уровень прав процесса; -1 — не узнали
    int levelOf(HANDLE process)
    {
        HANDLE token = nullptr;
        if (!process || !OpenProcessToken(process, TOKEN_QUERY, &token))
            return -1;
        alignas(TOKEN_MANDATORY_LABEL) BYTE buf[128] = {};
        DWORD n = 0;
        int out = -1;
        if (GetTokenInformation(token, TokenIntegrityLevel, buf, sizeof(buf), &n))
        {
            const PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf)->Label.Sid;
            out = static_cast<int>(*GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1));
        }
        CloseHandle(token);
        return out;
    }

    bool obey(const Ask& a)
    {
        const HWND h = reinterpret_cast<HWND>(static_cast<quintptr>(a.hwnd));
        if (a.magic != Ask().magic || !IsWindow(h) || !IsWindowVisible(h) || GetAncestor(h, GA_ROOT) != h)
            return false;
        switch (static_cast<WindowAct>(a.act))
        {
        case WindowAct::Show:
            if (IsIconic(h))
                ShowWindowAsync(h, SW_RESTORE);
            if (!SetForegroundWindow(h))
                SwitchToThisWindow(h, TRUE);
            return true;
        case WindowAct::Minimize:
            return ShowWindowAsync(h, SW_MINIMIZE);
        case WindowAct::Close:
            return PostMessageW(h, WM_CLOSE, 0, 0); // несохранённое программа спросит сама
        }
        return false;
    }

    void serveWindows()
    {
        // Писать в канал может только этот пользователь; label ME — чтобы достучалась программа без прав администратора
        std::wstring sddl;
        HANDLE token = nullptr;
        alignas(TOKEN_USER) BYTE buf[256] = {};
        DWORD n = 0;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        {
            LPWSTR sid = nullptr;
            if (GetTokenInformation(token, TokenUser, buf, sizeof(buf), &n) && ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf)->User.Sid, &sid))
            {
                sddl = L"D:P(A;;GRGW;;;" + std::wstring(sid) + L")(A;;GA;;;SY)(A;;GA;;;BA)S:(ML;;NW;;;ME)";
                LocalFree(sid);
            }
            CloseHandle(token);
        }
        SECURITY_ATTRIBUTES sa = {sizeof(sa)};
        if (sddl.empty() || !ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
            return;
        const HANDLE pipe = CreateNamedPipeW(pipeName().c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                             PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 64, 64, 0, &sa);
        LocalFree(sa.lpSecurityDescriptor);
        if (pipe == INVALID_HANDLE_VALUE)
            return;
        const std::wstring self = exeOf(GetCurrentProcessId());
        for (;;)
        {
            if (!ConnectNamedPipe(pipe, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED)
            {
                Sleep(200);
                DisconnectNamedPipe(pipe);
                continue;
            }
            ULONG pid = 0;
            Ask ask;
            DWORD got = 0;
            BYTE ok = 0;
            if (GetNamedPipeClientProcessId(pipe, &pid) && !self.empty() && _wcsicmp(exeOf(pid).c_str(), self.c_str()) == 0
                && ReadFile(pipe, &ask, sizeof(ask), &got, nullptr) && got == sizeof(ask))
                ok = obey(ask);
            DWORD sent = 0;
            WriteFile(pipe, &ok, 1, &sent, nullptr);
            FlushFileBuffers(pipe);
            DisconnectNamedPipe(pipe);
        }
    }
}

bool aboveUs(quintptr hwnd)
{
    static const int mine = levelOf(GetCurrentProcess());
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(reinterpret_cast<HWND>(hwnd), &pid) || !pid || pid == GetCurrentProcessId())
        return false;
    const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    const int level = levelOf(p);
    if (p)
        CloseHandle(p);
    return level < 0 || level > mine; // не дают даже спросить — значит, выше нас
}

bool windowAct(quintptr hwnd, WindowAct act)
{
    Ask ask;
    ask.act = static_cast<quint32>(act);
    ask.hwnd = hwnd;
    BYTE ok = 0;
    DWORD got = 0;
    AllowSetForegroundWindow(ASFW_ANY); // щёлкнули у нас — разрешаем помощнику вывести окно вперёд
    return CallNamedPipeW(pipeName().c_str(), &ask, sizeof(ask), &ok, 1, &got, 300) && got == 1 && ok;
}

int runHelper(int argc, char* argv[])
{
    CreateMutexW(nullptr, TRUE, kHelperMutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;
    QApplication app(argc, argv);
    app.setApplicationName("StartMenu");
    app.setQuitOnLastWindowClosed(false);
    Settings::get().load();

    // Перехват работает, только пока запущена основная программа и не стоит на паузе —
    // иначе Win должна открывать обычный «Пуск» Windows.
    auto apply = [] {
        const bool active = eventSignaled(kActiveEvent);
        const auto& s = Settings::get();
        KeyHook::instance().setWinKeyEnabled(active && s.winKey);
        KeyHook::instance().setStartButtonEnabled(active && s.startButton);
    };
    QObject::connect(&KeyHook::instance(), &KeyHook::winTapped, &app, [] {
        // Мы получили последнее нажатие — значит, можем разрешить меню стать активным даже поверх окна администратора
        AllowSetForegroundWindow(ASFW_ANY);
        signal(kTapEvent);
    });
    KeyHook::instance().install();
    apply();
    std::thread(serveWindows).detach();

    QDateTime settingsSeen = QFileInfo(Settings::filePath()).lastModified();
    QTimer timer;
    int ticks = 0;
    bool seenHost = false;
    int hostMissing = 0;
    QObject::connect(&timer, &QTimer::timeout, &app, [&] {
        // Основная программа закрылась (выход, обновление) — уходим и мы: иначе файл программы занят
        // и установщик (без прав администратора) не сможет его заменить. После запуска программа снова нас позовёт.
        HANDLE host = OpenEventW(SYNCHRONIZE, FALSE, kActiveEvent);
        if (host)
        {
            CloseHandle(host);
            seenHost = true;
            hostMissing = 0;
        }
        else if ((seenHost && ++hostMissing >= 2) || (!seenHost && ticks > 60))
        {
            QCoreApplication::quit();
            return;
        }
        signal(kPingEvent);
        const QDateTime m = QFileInfo(Settings::filePath()).lastModified();
        if (m != settingsSeen)
        {
            settingsSeen = m;
            Settings::get().load();
        }
        apply();
        if (KeyHook::instance().installed())
            KeyHook::instance().checkAlive();
        if (++ticks % 5 == 0)
            KeyHook::instance().reinstallOnTop(); // наш перехват должен быть первым — раньше перехвата основной программы
    });
    timer.start(2000);
    signal(kPingEvent);
    const int rc = app.exec();
    KeyHook::instance().uninstall(); // иначе потоки перехвата живы при выходе, и Windows записывает падение
    return rc;
}
}
