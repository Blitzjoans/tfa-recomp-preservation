#pragma once
// The first start (setup_screen.cpp, setup_work.cpp): without the disc's files the program opens this screen in place of the
// game, and the player gives it the disc's image there. It looks like the game's own main menu - its letters, Optimus Prime,
// the levels' films blurred behind him - and has rows for the two things that can be added to that menu: the making of
// (making_of.h; an MP4, a film of the game's or a disc that has one) and the printed manual (game_manual.h; a PDF or its pages).
// The same screen on Windows, a Steam Deck and a phone: a gamepad, the keyboard, the mouse or a finger.
//
// It opens a window of its own before the game's, and the game then starts as a new process, so a first start is afterwards
// any other start. Its pictures are in setup_screen\ beside settings.example.ini: made from the disc of who built the program
// (tools/setup_screen/make_setup_screen.py), never in the repository. Without them it is a plain screen that does the same.
//
// TF_SETUP=1 opens it with the game installed too (F1 > About: "Add the making of or the manual"); TF_SETUP=0 never.
// Tests: TF_SETUP_PLACES=<folder>;<folder>: the file list looks there and nowhere else. TF_SETUP_SCRIPT=<step>,<step>...:
// up down left right ok back, wait:<seconds>, done (waits for the work), shot:<file.png>, click:<x>:<y> (0 to 1), quit.

#include "setup_disc.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace setup_screen
{
    struct Game
    {
        std::filesystem::path folder; // where the disc's files go
        setup_disc::Release release;
    };

    bool wanted(bool gameThere);
    // Until the player leaves it. True: to the game.
    bool run(const Game &game);
    // (any thread: the phone's touch controls hide while it is there)
    bool isOpen();
}

// What the rows do, each on a thread of its own (setup_work.cpp). They return "" or the problem, a text of menu_words.inc
// that `parts` fills in.
namespace setup_work
{
    // A file chosen: its path, or on Android the address its picker gives.
    struct Chosen
    {
        std::filesystem::path path;
        std::string address;
    };
    using Parts = std::vector<std::string>;

    std::string installGame(const setup_screen::Game &game, const Chosen &from, setup_disc::Progress &progress, Parts &parts);
    std::string addFilm(const setup_screen::Game &game, const Chosen &from, setup_disc::Progress &progress, Parts &parts);
    std::string addManual(const setup_screen::Game &game, const Chosen &from, const std::string &language, setup_disc::Progress &progress, Parts &parts);

    bool gameThere(const setup_screen::Game &game);
    bool filmThere(const setup_screen::Game &game);
    bool manualThere(const setup_screen::Game &game);

    // Run by Proton or Wine.
    bool underWine();
    // Something that comes with the program ("setup_screen/logo.png"): in the current folder, or in one that holds the program's.
    std::filesystem::path ofProgram(const std::filesystem::path &name);
}

#if defined(__ANDROID__)
// (android/setup_android.cpp) The phone's file picker, and what Java does with a file it gives.
void androidPickFile();
bool androidPicked(std::string &address); // true once when the picker closed ("": nothing chosen)
int androidOpenFile(const std::string &address); // a descriptor, or -1
std::string androidZip(const std::string &address, const std::string &gameFolder, setup_disc::Progress &progress);
std::string androidManual(const std::string &address, const std::string &folder, setup_disc::Progress &progress);
std::string androidFilm(const std::string &address, const std::string &file, setup_disc::Progress &progress);
#endif
