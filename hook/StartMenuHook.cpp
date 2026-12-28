// StartMenuHook.exe — помощник для хуков Claude Code. Получает событие из stdin и записывает для панели только
// состояние сессии, её id, имя папки проекта и время. Текст запросов и ответов не сохраняется нигде.
// Всегда завершается с кодом 0 и ничего не печатает: на работу Claude Code он не влияет.
#include <windows.h>
#include <shlobj.h>
#include <string>
#include "../src/ClaudeHookJson.h"

namespace
{
    constexpr size_t MaxInput = 64u << 20;
    constexpr ULONGLONG FreshMs = 30000; // «работает» обновляем не чаще

    std::string readAll()
    {
        std::string s;
        const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        if (!in || in == INVALID_HANDLE_VALUE)
            return s;
        char buf[65536];
        DWORD n = 0;
        while (ReadFile(in, buf, sizeof buf, &n, nullptr) && n > 0)
            if (s.size() <= MaxInput) // дочитываем всегда: недочитанный канал — ошибка у Claude Code
                s.append(buf, n);
        return s;
    }

    std::wstring wide(std::string_view s)
    {
        std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
        return w;
    }

    // Время запуска помощника: события приходят параллельно, более позднее главнее
    ULONGLONG bornMs()
    {
        FILETIME c, e, k, u;
        if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
            GetSystemTimeAsFileTime(&c);
        const ULONGLONG t = (static_cast<ULONGLONG>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
        return t / 10000 - 11644473600000ULL;
    }

    std::string projectOf(std::string cwd)
    {
        for (char& c : cwd)
            if (c == '\\')
                c = '/';
        if (const size_t w = cwd.find("/.claude/worktrees/"); w != std::string::npos) // рабочая копия — это тот же проект
            cwd.resize(w);
        while (!cwd.empty() && cwd.back() == '/')
            cwd.pop_back();
        const size_t s = cwd.rfind('/');
        return s == std::string::npos ? cwd : cwd.substr(s + 1);
    }

    std::wstring stateDir()
    {
        wchar_t env[1024];
        const DWORD n = GetEnvironmentVariableW(L"STARTMENU_CLAUDE_STATE", env, 1024);
        if (n > 0 && n < 1024)
            return env;
        PWSTR p = nullptr;
        std::wstring d;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &p)))
        {
            d = std::wstring(p) + L"\\StartMenu";
            CreateDirectoryW(d.c_str(), nullptr);
            d += L"\\claude";
        }
        CoTaskMemFree(p);
        return d;
    }

    std::string readSmall(const std::wstring& path)
    {
        std::string s;
        const HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE)
            return s;
        char buf[4096];
        DWORD n = 0;
        if (ReadFile(f, buf, sizeof buf, &n, nullptr))
            s.assign(buf, n);
        CloseHandle(f);
        return s;
    }

    void run()
    {
        const ULONGLONG at = bornMs();
        const std::string text = readAll();
        HookJson::Node in;
        if (text.size() > MaxInput || !HookJson::Parser(text).parse(in) || in.type != HookJson::Node::Object)
            return;
        const std::string id(in.text("session_id")), ev(in.text("hook_event_name")), kind(in.text("notification_type"));
        if (id.empty() || id.size() > 64 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos)
            return;
        const bool agent = !in.text("agent_id").empty();
        std::string state;
        if (ev == "SessionEnd")
            state = "end";
        else if (ev == "Notification")
        {
            if (kind != "permission_prompt" && kind != "elicitation_dialog" && kind != "elicitation_url_dialog")
                return;
            state = agent ? "waita" : "wait";
        }
        else if (ev == "PreToolUse")
        {
            const std::string_view tool = in.text("tool_name");
            if (tool != "AskUserQuestion" && tool != "ExitPlanMode")
                return;
            state = agent ? "waita" : "wait";
        }
        else if (ev == "Stop" || ev == "StopFailure")
        {
            state = "done";
            if (const HookJson::Node* bg = in.find("background_tasks"); ev == "Stop" && bg && bg->type == HookJson::Node::Array)
                for (const HookJson::Node& t : bg->kids) // ответил, но помощники ещё трудятся
                    if (const std::string_view type = t.text("type"); type == "subagent" || type == "workflow" || type == "teammate")
                        state = "work";
        }
        else if (ev == "UserPromptSubmit" || ev == "PostToolUse" || ev == "PostToolUseFailure")
            state = "work";
        else
            return;

        const std::wstring dir = stateDir();
        if (dir.empty())
            return;
        CreateDirectoryW(dir.c_str(), nullptr);
        const std::wstring wid = wide(id), path = dir + L"\\" + wid + L".json";
        const HANDLE lock = CreateMutexW(nullptr, FALSE, (L"Local\\StartMenuHook." + wid).c_str());
        if (lock)
            WaitForSingleObject(lock, 300);
        const auto finish = [lock] {
            if (lock)
            {
                ReleaseMutex(lock);
                CloseHandle(lock);
            }
        };
        if (state == "end")
        {
            DeleteFileW(path.c_str());
            return finish();
        }
        HookJson::Node old;
        const std::string was = readSmall(path);
        if (!was.empty() && HookJson::Parser(was).parse(old) && old.type == HookJson::Node::Object)
        {
            const std::string_view os = old.text("state");
            const HookJson::Node* ot = old.find("at");
            const ULONGLONG oat = ot && ot->type == HookJson::Node::Number ? strtoull(was.c_str() + ot->from, nullptr, 10) : 0;
            const bool tool = ev == "PostToolUse" || ev == "PostToolUseFailure";
            if (oat > at || (tool && os == "work" && at - oat < FreshMs) || (tool && agent && (os == "wait" || os == "done")))
                return finish();
        }
        const std::string out = "{\"v\":1,\"session\":" + HookJson::quote(id) + ",\"project\":" + HookJson::quote(projectOf(std::string(in.text("cwd"))))
                                + ",\"state\":\"" + state + "\",\"at\":" + std::to_string(at) + "}\n";
        const std::wstring tmp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        const HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
        {
            DWORD n = 0;
            const bool ok = WriteFile(f, out.data(), static_cast<DWORD>(out.size()), &n, nullptr) && n == out.size();
            CloseHandle(f);
            if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
                DeleteFileW(tmp.c_str());
        }
        finish();
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX); // никаких окон с ошибками
    try
    {
        run();
    }
    catch (...)
    {
    }
    return 0;
}
