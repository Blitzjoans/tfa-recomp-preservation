#pragma once
// Making the game module (game.dll, libgame.so) from the player's own disc, on the player's device: the game's executable translated to C++
// (PS2Recomp), grouped into files, compiled with the clang that comes with the program and linked. What build.ps1 does with Python and Visual
// Studio, without either. See game_module/README.md.

#include <filesystem>
#include <functional>
#include <string>

namespace make_game
{
    enum class Target
    {
        Windows, // game.dll, x86-64
        Android, // libgame.so, ARM64
    };

    struct Options
    {
        std::filesystem::path elf;      // the game's executable, from the disc
        std::filesystem::path config;   // this release's folder: recompile.toml, functions.csv, jump_tables.txt, scratchpad_hot.txt, grass.txt, release.txt
        std::filesystem::path support;  // the module's own sources and headers (support/module.cpp, support/include/...)
        std::filesystem::path out;      // where the module goes (the game's CODE folder); its "making" folder holds the work
        std::filesystem::path clang, lld;
        std::string clangFirst, lldFirst; // first arguments each needs, if any ("clang", "-flavor gnu")
        std::filesystem::path resource;   // clang's own headers (the folder that has include/)
        Target target = Target::Windows;
        int jobs = 0;      // files compiled at once; 0: as many as the processor and the memory allow
        bool keep = false; // the work folder stays when done
        bool justTry = false; // only one of the module's own files compiled, to see that the compiler works here: no elf, config nor lld needed
    };

    // `stage`: "translate", "prepare", "compile", "link", "done".
    using Progress = std::function<void(const char *stage, int done, int total)>;

    // Makes it, taking up what an interrupted run left. False: `error` says why. It works in options.out/making, which becomes the current folder.
    bool run(const Options &options, const Progress &progress, std::string &error);
}
