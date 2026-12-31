// The game's own code, made on the player's device from the disc's files (game_module.h): the setup screen's step after the copy.
// tf-make-game does it (game_module/maker), a program of its own beside this one with the compiler it uses: what it takes in memory is
// given back when it ends, and what goes wrong in it does not take the screen along.
#if !defined(__vita__)

#include "setup_screen.h"
#include "disc_art.h"
#include "game_module.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace fs = std::filesystem;
using setup_disc::Progress;

namespace setup_work
{
#if !defined(_WIN32)
    int runProgram(const fs::path &program, const std::vector<fs::path> &args, Progress &progress, const std::function<void(const std::string &)> &said)
    {
        std::vector<std::string> copy{program.string()};
        for (const fs::path &arg : args)
            copy.push_back(arg.string());
        std::vector<char *> argv;
        for (std::string &arg : copy)
            argv.push_back(arg.data());
        argv.push_back(nullptr);
        int ends[2];
        if (pipe(ends) != 0)
            return -1;
        fcntl(ends[0], F_SETFD, FD_CLOEXEC);
        posix_spawn_file_actions_t files;
        posix_spawn_file_actions_init(&files);
        posix_spawn_file_actions_adddup2(&files, ends[1], 1);
        posix_spawn_file_actions_adddup2(&files, ends[1], 2);
        posix_spawn_file_actions_addclose(&files, ends[1]);
        // (a group of its own: with it stop the compilers it started)
        posix_spawnattr_t how;
        posix_spawnattr_init(&how);
        posix_spawnattr_setflags(&how, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&how, 0);
        pid_t child = 0;
        const int failed = posix_spawn(&child, argv[0], &files, &how, argv.data(), environ);
        posix_spawn_file_actions_destroy(&files);
        posix_spawnattr_destroy(&how);
        close(ends[1]);
        if (failed)
        {
            close(ends[0]);
            if (said)
                said(std::string("! ") + std::strerror(failed));
            return -1;
        }
        std::string pending;
        for (bool open = true, stopped = false; open;)
        {
            if (progress.stop && !stopped)
            {
                kill(-child, SIGKILL);
                stopped = true;
            }
            pollfd look{ends[0], POLLIN, 0};
            if (poll(&look, 1, 100) <= 0)
                continue;
            char block[4096];
            const ssize_t got = read(ends[0], block, sizeof(block));
            if (got <= 0)
                open = got < 0 && errno == EINTR;
            else
                pending.append(block, static_cast<size_t>(got));
            for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1))
                if (end > 0 && said)
                    said(pending.substr(0, end));
        }
        close(ends[0]);
        if (!pending.empty() && said)
            said(pending);
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR)
            ;
        return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
#endif

    bool codeThere(const setup_screen::Game &game) { return game_module::made(game.folder); }

    std::string makeCode(const setup_screen::Game &game, Progress &progress, Parts &parts)
    {
        if (!game_module::needed() || codeThere(game))
            return {};
        std::error_code e;
#if defined(__ANDROID__)
        const fs::path tools = androidMaker();
#else
        const fs::path tools = fs::absolute(ofProgram("maker"), e);
#endif
        const fs::path support = tools / "support";
#if defined(__ANDROID__)
        // (an app may only run what was installed with it: the programs lie among its libraries, named as such)
        const fs::path programs = androidPrograms();
        const fs::path maker = programs / "libtfmake.so", clang = programs / "libtfcompile.so", lld = clang;
        const char *const target = "android", *const clangFirst = "clang", *const lldFirst = "ld.lld";
#else
        const fs::path maker = tools / "tf-make-game.exe", clang = tools / "clang.exe", lld = tools / "lld.exe";
        const char *const target = "windows", *const clangFirst = "", *const lldFirst = "-flavor link";
#endif
        for (const fs::path &p : {maker, clang, lld, support / "module.cpp", tools / "config" / game.release.serial / "release.txt"})
            if (!fs::exists(p, e))
            {
                parts = {setup_disc::text(p.filename())};
                return "A part of the program is missing ({0}): download it again.";
            }
        // The translation writes 250 MB of text and the compiler some 100 more: gone when it is done.
        const fs::path out = game_module::folderOf(game.folder);
        fs::create_directories(out, e);
        if (const uint64_t room = setup_disc::freeAt(out); room > 0u && room < (700ull << 20))
        {
            parts = {"", "0.7"};
            return "There is not enough room: {1} GB more are needed.";
        }
        std::vector<fs::path> args = {"--elf", game.folder / game.release.elf, "--config", tools / "config" / game.release.serial, "--support", support, "--out", out,
                                      "--clang", clang, "--lld", lld, "--resource", support / "clang", "--target", target};
        for (const auto &[name, value] : {std::pair{"--clang-first", clangFirst}, std::pair{"--lld-first", lldFirst}})
            if (*value)
                args.insert(args.end(), {name, value});
        // The share of the time each stage takes, in thousandths.
        constexpr int kTranslated = 70, kPrepared = 90, kCompiled = 995;
        progress.total = 1000;
        progress.done = 1;
        std::string problem;
        std::thread fonts([&] { makeFonts(game, tools, progress.stop); });
        const auto said = [&](const std::string &line)
        {
            char stage[16] = {};
            int done = 0, total = 0;
            if (std::sscanf(line.c_str(), "@ %15s %d %d", stage, &done, &total) == 3)
            {
                const std::string s = stage;
                if (s == "prepare")
                    progress.done = kTranslated;
                else if (s == "compile" && total > 0)
                {
                    progress.done = static_cast<uint64_t>(kPrepared + (kCompiled - kPrepared) * done / total);
                    progress.file(std::to_string(done) + " / " + std::to_string(total));
                }
                else if (s == "link")
                    progress.done = kCompiled;
            }
            else
                problem = line.rfind("! ", 0) == 0 ? line.substr(2) : line;
        };
        int code = runProgram(maker, args, progress, said);
#if !defined(_WIN32)
        // (a phone short of memory, or with the app out of sight, ends programs by itself: on from the last file it made)
        for (int again = 0; code == 128 + SIGKILL && !progress.stop && again < 5; ++again)
            code = runProgram(maker, args, progress, said);
#endif
        progress.file("");
        fonts.join();
        if (progress.stop)
            return "Stopped.";
        if (code == 0 && codeThere(game))
        {
            progress.done = 1000;
#if defined(__ANDROID__)
            fs::remove_all(tools, e); // (out of the app again if the code is ever made anew)
#endif
            return {};
        }
        std::fprintf(stderr, "[setup] tf-make-game ended with %d: %s\n", code, problem.c_str());
        parts = {problem.empty() ? "tf-make-game " + std::to_string(code) : problem.substr(0, 300)};
        return "The game's code could not be made. ({0})";
    }

    namespace
    {
        // Where the player's Steam keeps its pictures of the buttons ({}: there is none).
        fs::path steamPictures()
        {
            std::error_code e;
            const fs::path inside = fs::path("controller_base") / "images" / "api";
            if (const char *other = std::getenv("TF_STEAM_GLYPHS"); other && *other)
                return other;
#if defined(_WIN32)
            if (const wchar_t *linux = _wgetenv(L"STEAM_COMPAT_CLIENT_INSTALL_PATH"); linux && *linux == L'/' && underWine()) // (Proton says where Steam is)
                if (const fs::path at = fs::path(L"Z:" + std::wstring(linux)) / inside; fs::is_directory(at, e))
                    return at;
            wchar_t folder[1024];
            DWORD size = sizeof(folder);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, folder, &size) == ERROR_SUCCESS)
                if (const fs::path at = fs::path(folder) / inside; fs::is_directory(at, e))
                    return at;
#endif
            return {};
        }
    }

    std::string makeFonts(const setup_screen::Game &game, const fs::path &tools, const std::atomic<bool> &stop)
    {
        if (disc_art::fontsMade(game.folder))
            return {};
        setup_disc::Disc disc;
        std::string problem;
        if (openDisc(disc, {game.folder, {}, {}}, problem))
            problem = disc_art::makeFonts(disc, game.folder, tools / "crisp_fonts", steamPictures(), stop);
        std::fprintf(stderr, "[setup] the sharp fonts: %s\n", problem.empty() ? "made" : problem.c_str());
        return problem;
    }

    void useFonts(const fs::path &gameFolder)
    {
        if (!game_module::needed())
            return;
        const bool there = disc_art::fontsThere(gameFolder);
        if (there)
        {
            const std::string folder = disc_art::fontsOf(gameFolder).string();
#if defined(_WIN32)
            _putenv_s("TF_ART_HD", folder.c_str());
#else
            setenv("TF_ART_HD", folder.c_str(), 1);
#endif
            if (disc_art::fontsMade(gameFolder))
                return;
        }
        std::thread making([gameFolder]
        {
#if defined(__ANDROID__)
            const fs::path tools = androidMaker();
#else
            const fs::path tools = ofProgram("maker");
#endif
            static const std::atomic<bool> stop{false};
            makeFonts({gameFolder, {}}, tools, stop);
#if defined(__ANDROID__)
            std::error_code e;
            fs::remove_all(tools, e); // (out of the app again)
#endif
        });
        if (there)
            making.join(); // (only the keys' pictures, after an update: a moment, and the game reads the new ones at once)
        else
            making.detach();
    }

    std::string makeArt(const setup_screen::Game &game, const Chosen &from)
    {
        if (disc_art::made(game.folder))
            return {};
        setup_disc::Disc disc;
        std::string problem;
        if (!openDisc(disc, from, problem))
            return problem;
        return disc_art::make(disc, game.folder);
    }
}

#endif
