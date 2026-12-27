#include "restart_wait.h"

#if defined(_WIN32)
// Before windows.h, whose macros clash with names in the runtime headers.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

void tfHoldExitWatchdog(); // (profiler.cpp: the watchdog that ends a process 5 s after the stop request is told to leave this one)

namespace
{
    // The other threads of this process (the game's, the renderer's, the sound's, the loaders', the drivers' and the watchdogs'),
    // as handles that can suspend them. Collected before any is suspended: a suspended thread may hold the heap's lock.
    std::vector<HANDLE> otherThreads()
    {
        std::vector<HANDLE> threads;
        const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0u);
        if (snapshot == INVALID_HANDLE_VALUE)
            return threads;
        THREADENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        const DWORD me = GetCurrentProcessId(), self = GetCurrentThreadId();
        for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
        {
            if (entry.th32OwnerProcessID != me || entry.th32ThreadID == self)
                continue;
            if (const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID))
                threads.push_back(thread);
        }
        CloseHandle(snapshot);
        return threads;
    }
}

// Only a launcher that keeps the game's place by the process it started needs this: Steam (it puts SteamGameId / SteamAppId in the
// game's environment, on Windows and under Proton) and Wine itself. A plain Windows launch has nothing to keep: the first process
// exits at once, as it did before.
static bool launcherTracksTheProcess()
{
    wchar_t value[8];
    if (GetEnvironmentVariableW(L"SteamGameId", value, 8) != 0u || GetEnvironmentVariableW(L"SteamAppId", value, 8) != 0u)
        return true;
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
}

// The processes `parent` started from this program, still running: the game, started again.
static std::vector<HANDLE> gamesStartedBy(DWORD parent, DWORD access)
{
    std::vector<HANDLE> children;
    wchar_t path[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, path, MAX_PATH) == 0u)
        return children;
    const wchar_t *slash = std::wcsrchr(path, L'\\');
    const wchar_t *name = slash ? slash + 1 : path;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0u);
    if (snapshot == INVALID_HANDLE_VALUE)
        return children;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
    {
        if (entry.th32ParentProcessID != parent || entry.th32ProcessID == parent || entry.th32ProcessID == GetCurrentProcessId() ||
            _wcsicmp(entry.szExeFile, name) != 0)
            continue;
        if (const HANDLE process = OpenProcess(access, FALSE, entry.th32ProcessID))
            children.push_back(process);
        if (children.size() >= MAXIMUM_WAIT_OBJECTS)
            break;
    }
    CloseHandle(snapshot);
    return children;
}

// The keeper this process was started by, or by whose game it was: there and running this program.
static bool keptByAnother()
{
    wchar_t value[16] = {};
    if (GetEnvironmentVariableW(L"TF_RESTART_KEEPER", value, 16) == 0u)
        return false;
    const DWORD id = std::wcstoul(value, nullptr, 10);
    if (id == 0u || id == GetCurrentProcessId())
        return false;
    const HANDLE keeper = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!keeper)
        return false;
    wchar_t mine[MAX_PATH] = {}, its[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    const bool there = WaitForSingleObject(keeper, 0u) == WAIT_TIMEOUT && GetModuleFileNameW(nullptr, mine, MAX_PATH) != 0u &&
                       QueryFullProcessImageNameW(keeper, 0u, its, &size) && _wcsicmp(mine, its) == 0;
    CloseHandle(keeper);
    return there;
}

bool restart_wait::keep(int &code)
{
    if (!launcherTracksTheProcess())
        return false;
    wchar_t value[16] = {};
    if (GetEnvironmentVariableW(L"TF_RESTART_KEEPER", value, 16) != 0u && std::wcscmp(value, L"0") == 0)
        return false;
    if (keptByAnother())
        return false;
    std::swprintf(value, 16, L"%lu", GetCurrentProcessId());
    SetEnvironmentVariableW(L"TF_RESTART_KEEPER", value);
    const std::wstring line = GetCommandLineW();
    std::vector<wchar_t> command(line.begin(), line.end());
    command.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    GetStartupInfoW(&startup); // (its output where this one's goes, its window as this one's was asked for)
    startup.lpReserved = nullptr;
    startup.cbReserved2 = 0;
    startup.lpReserved2 = nullptr;
    startup.dwFlags |= STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0u, nullptr, nullptr, &startup, &process))
    {
        SetEnvironmentVariableW(L"TF_RESTART_KEEPER", nullptr); // (this process is the game then, as without a keeper)
        return false;
    }
    CloseHandle(process.hThread);
    // The game, then the one it started again before it ended (found by its parent: an ended process keeps its number for as
    // long as a handle to it is open).
    HANDLE game = process.hProcess;
    DWORD id = process.dwProcessId;
    for (;;)
    {
        WaitForSingleObject(game, INFINITE);
        DWORD ended = 0u;
        GetExitCodeProcess(game, &ended);
        code = static_cast<int>(ended);
        const std::vector<HANDLE> next = gamesStartedBy(id, SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION);
        CloseHandle(game);
        if (next.empty())
            return true;
        game = next.back();
        id = GetProcessId(game);
        for (size_t i = 0; i + 1u < next.size(); ++i)
            CloseHandle(next[i]);
    }
}

void restart_wait::wait()
{
    if (!launcherTracksTheProcess())
        return;
    const std::vector<HANDLE> children = gamesStartedBy(GetCurrentProcessId(), SYNCHRONIZE);
    if (children.empty())
        return;
    if (keptByAnother())
    {
        std::fprintf(stderr, "[restart] the game started again: this one ends, the keeper holds the launcher's place\n");
        std::fflush(stderr);
        return;
    }
    tfHoldExitWatchdog();
    std::fprintf(stderr, "[restart] the game started again (%zu process): this one waits for it to end, so the launcher keeps its place\n",
                 children.size());
    std::fflush(stderr);
    // Nothing of this process is needed while it waits, and nothing should run (the game, the renderer, the sound, the loaders and the
    // drivers' threads would else keep a core and the memory they use busy next to the new game): every other thread is suspended, and
    // this one only waits. Nothing is allocated or logged from here on, and the process is ended by TerminateProcess, which takes
    // no lock a suspended thread may hold (ExitProcess takes the loader's).
    const std::vector<HANDLE> threads = otherThreads();
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1)); // (its memory is not needed: given back)
    for (const HANDLE thread : threads)
        SuspendThread(thread);
    WaitForMultipleObjects(static_cast<DWORD>(children.size()), children.data(), TRUE, INFINITE);
    TerminateProcess(GetCurrentProcess(), 0u);
}
#else
bool restart_wait::keep(int &) { return false; }
void restart_wait::wait() {}
#endif
