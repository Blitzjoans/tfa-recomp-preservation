#include "process.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace
{
    std::wstring wide(const std::string &utf8)
    {
        const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        std::wstring out(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), length);
        return out;
    }

    // An argument as CommandLineToArgvW reads it back.
    std::wstring quoted(const std::wstring &arg)
    {
        std::wstring out = L"\"";
        size_t slashes = 0;
        for (const wchar_t c : arg)
        {
            if (c == L'\\')
            {
                ++slashes;
                continue;
            }
            out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            out += c;
        }
        out.append(slashes * 2, L'\\');
        return out + L"\"";
    }

    // The programs started here end with this one, however it ends.
    HANDLE job()
    {
        static const HANDLE handle = []() -> HANDLE
        {
            const HANDLE h = CreateJobObjectW(nullptr, nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (h)
                SetInformationJobObject(h, JobObjectExtendedLimitInformation, &info, sizeof(info));
            return h;
        }();
        return handle;
    }
}

namespace process
{
    int run(const std::filesystem::path &program, const std::vector<std::string> &args, const std::filesystem::path &log, std::string &error)
    {
        std::wstring line = quoted(program.wstring());
        for (const std::string &arg : args)
            line += L" " + quoted(wide(arg));
        SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
        const HANDLE file = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherited, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            error = "cannot write " + log.string() + " (error " + std::to_string(GetLastError()) + ")";
            return -1;
        }
        // (only this file is handed on: several of these start at once, and each would hold the others' open)
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        std::vector<unsigned char> list(bytes);
        STARTUPINFOEXW start{};
        start.StartupInfo.cb = sizeof(start);
        start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = file;
        start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list.data());
        HANDLE handles[] = {file};
        PROCESS_INFORMATION child{};
        const bool started = InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &bytes) &&
                             UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) &&
                             CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE,
                                            CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &start.StartupInfo, &child);
        const DWORD why = GetLastError();
        CloseHandle(file);
        if (!started)
        {
            error = "cannot start " + program.string() + " (error " + std::to_string(why) + ")";
            return -1;
        }
        if (job())
            AssignProcessToJobObject(job(), child.hProcess);
        ResumeThread(child.hThread);
        CloseHandle(child.hThread);
        WaitForSingleObject(child.hProcess, INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(child.hProcess, &code);
        CloseHandle(child.hProcess);
        return static_cast<int>(code);
    }
}

#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>

extern char **environ;

namespace process
{
    int run(const std::filesystem::path &program, const std::vector<std::string> &args, const std::filesystem::path &log, std::string &error)
    {
        std::string name = program.string();
        std::vector<std::string> copy = args;
        std::vector<char *> argv{name.data()};
        for (std::string &arg : copy)
            argv.push_back(arg.data());
        argv.push_back(nullptr);
        posix_spawn_file_actions_t files;
        posix_spawn_file_actions_init(&files);
        posix_spawn_file_actions_addopen(&files, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        posix_spawn_file_actions_adddup2(&files, 1, 2);
        pid_t child = 0;
        const int failed = posix_spawn(&child, name.c_str(), &files, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&files);
        if (failed)
        {
            error = "cannot start " + name + " (" + std::strerror(failed) + ")";
            return -1;
        }
        int status = 0;
        while (waitpid(child, &status, 0) < 0)
            if (errno != EINTR)
            {
                error = "lost track of " + name;
                return -1;
            }
        return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
}
#endif
