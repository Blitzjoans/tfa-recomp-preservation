// tf-make-game: makes the game module from the player's disc (make_game.h). The program runs it beside itself and reads its lines:
//     @ <stage> <done> <total>      how far it is
//     ! <text>                      why it could not go on (and an exit code of 1)

#include "make_game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#endif

namespace
{
    std::vector<std::filesystem::path> arguments(int argc, char **argv)
    {
        std::vector<std::filesystem::path> out;
#if defined(_WIN32) // (as they are: main's own are in the system's old code page)
        (void)argc, (void)argv;
        int count = 0;
        if (wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count))
        {
            out.assign(wide + 1, wide + count);
            LocalFree(wide);
        }
#else
        out.assign(argv + 1, argv + argc);
#endif
        return out;
    }

    void say(const std::string &line)
    {
        // (whoever started this is gone: nobody waits for the module any more)
        if (std::fputs((line + "\n").c_str(), stdout) < 0 || std::fflush(stdout) != 0)
            std::_Exit(3);
    }
}

int main(int argc, char **argv)
{
    make_game::Options options;
    const std::map<std::string, std::filesystem::path *> paths = {{"--elf", &options.elf}, {"--config", &options.config}, {"--support", &options.support}, {"--out", &options.out},
                                                                  {"--clang", &options.clang}, {"--lld", &options.lld}, {"--resource", &options.resource}};
    const std::vector<std::filesystem::path> args = arguments(argc, argv);
    for (size_t i = 0; i < args.size(); ++i)
    {
        const std::string name = args[i].string();
        if (name == "--keep" || name == "--try-compiler")
        {
            (name == "--keep" ? options.keep : options.justTry) = true;
            continue;
        }
        if (i + 1 == args.size())
        {
            say("! " + name + " needs a value");
            return 2;
        }
        const std::filesystem::path &value = args[++i];
        if (const auto path = paths.find(name); path != paths.end())
            *path->second = value;
        else if (name == "--clang-first")
            options.clangFirst = value.string();
        else if (name == "--lld-first")
            options.lldFirst = value.string();
        else if (name == "--jobs")
            options.jobs = std::atoi(value.string().c_str());
        else if (name == "--target" && (value == "windows" || value == "android"))
            options.target = value == "windows" ? make_game::Target::Windows : make_game::Target::Android;
        else
        {
            say("! unknown option " + name);
            return 2;
        }
    }
    for (const auto &[name, path] : paths)
        if (path->empty() && !(options.justTry && (name == "--elf" || name == "--config" || name == "--lld")))
        {
            say("! " + name + " is missing");
            return 2;
        }
    std::string error;
    const auto progress = [](const char *stage, int done, int total) { say(std::string("@ ") + stage + " " + std::to_string(done) + " " + std::to_string(total)); };
    if (make_game::run(options, progress, error))
        return 0;
    for (char &c : error)
        if (c == '\n' || c == '\r')
            c = ' ';
    say("! " + error);
    return 1;
}
