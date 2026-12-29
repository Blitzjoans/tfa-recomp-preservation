#pragma once
// The first start (setup_screen.cpp, setup_work.cpp): without the disc's files the program opens this screen in place of the
// game, and the player gives it the disc's image there. It looks like the game's own main menu - its letters and its
// background, in the same places and colours - and has rows for the two things that can be added to that menu: the making of
// (making_of.h; an MP4, a film of the game's or a disc that has one) and the printed manual (game_manual.h; a PDF or its pages).
// The same screen on Windows, a Steam Deck and a phone: a gamepad, the keyboard, the mouse or a finger. The installed game's
// row takes it away again (removeGame).
//
// It opens a window of its own before the game's, and the game then starts as a new process, so a first start is afterwards
// any other start. Its pictures are in setup_screen\ beside settings.example.ini: made from the disc of who built the program
// (tools/setup_screen/make_setup_screen.py), never in the repository. Without them it is a plain screen that does the same, until it
// finds a disc: the pictures are then made from it (disc_art.h) and the screen dressed with them there and then.
//
// A program made without the game's code (game_module.h) makes that from the disc too, after the copy: a step more of the same row.
//
// What it needs is looked for by itself (setup_beside.cpp): the image, the film and the manual beside the program or in a
// folder there named "Para instalar" / "To install", so that one press installs all of it. A phone does not tell an app where
// its .apk was: there it is the Downloads folder, once the player allows it, or the package's .zip chosen as it is. A file in a
// folder of its own counts by its kind; beside the program its name must say what it is, and in Downloads name the game too.
//
// TF_SETUP=1 opens it with the game installed too (F1 > About: "Add the making of or the manual"); TF_SETUP=0 never.
// TF_SETUP_GET=<tag> with it: that release is downloaded and put in this one's place (updates.h, setup_place.h).
// Tests: TF_SETUP_BESIDE=<folder>;?<folder>: beside the program is there (? as a phone's Downloads). TF_SETUP_PLACES=<folder>;<folder>: the file list looks there and nowhere else. TF_SETUP_SCRIPT=<step>,<step>...:
// up down left right ok back, wait:<seconds>, done (waits for the work), shot:<file.png>, click:<x>:<y> (0 to 1), quit.

#include "setup_disc.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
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
    // A file chosen: its path, or on Android the address its picker gives. `piece`: what is meant is in that file, a .zip, under
    // this name (with a / at its end: a folder of it).
    struct Chosen
    {
        std::filesystem::path path;
        std::string address;
        std::string piece;
    };
    FILE *openChosen(const Chosen &from); // (the file itself, not the piece)

    // What was found to install from.
    struct Pack
    {
        std::optional<Chosen> disc, film, manual;
        std::string discName, filmName, manualName;
        bool manualPages = false; // (a folder of pictures: Manual/es/01.jpg)
        std::string names() const;
    };
    // `already`: a disc found somewhere else, for what lies beside that one.
    Pack beside(const setup_screen::Game &game, const std::atomic<bool> &stop, const Pack *already = nullptr);
    // A .zip with the disc's image in it, and what else it has for this. False: not one.
    bool inZip(const Chosen &zip, const setup_screen::Game &game, Pack &pack, const std::string &zipName);

    using Parts = std::vector<std::string>;

    // `more`: what a .zip chosen by hand has besides the game.
    std::string installGame(const setup_screen::Game &game, const Chosen &from, setup_disc::Progress &progress, Parts &parts, Pack *more = nullptr);
    std::string addFilm(const setup_screen::Game &game, const Chosen &from, setup_disc::Progress &progress, Parts &parts);
    std::string addManual(const setup_screen::Game &game, const Chosen &from, const std::string &language, setup_disc::Progress &progress, Parts &parts);

    // The game taken away again: the disc's files, the film and the manual, by their names - a file of the player's own in that
    // folder stays, and nothing is looked for through a link. `all`: the memory cards, the saved moments and the settings too.
    // The program itself is a folder to delete (an app to uninstall): it writes nowhere else.
    std::string removeGame(const setup_screen::Game &game, bool all, setup_disc::Progress &progress, Parts &parts);
    uint64_t gameSize(const setup_screen::Game &game);

    // The disc's files and the game's code, where the program needs one of its own.
    bool gameThere(const setup_screen::Game &game);
    bool filesThere(const setup_screen::Game &game);
    bool codeThere(const setup_screen::Game &game);
    // (setup_code.cpp) The game's code made from the disc's files; one that was stopped goes on where it was.
    std::string makeCode(const setup_screen::Game &game, setup_disc::Progress &progress, Parts &parts);
    // The pictures this screen and the program take from the disc, made from what was found of it: an image read as it is. (Any thread.)
    std::string makeArt(const setup_screen::Game &game, const Chosen &from);
    // (setup_code.cpp) The sharp fonts and buttons, made with the game's code (disc_art.h). "" or why not; the game does without them.
    std::string makeFonts(const setup_screen::Game &game, const std::filesystem::path &tools, const std::atomic<bool> &stop);
    // The game about to start: the renderer told where they are, or, when this version of the program has not made them yet, made
    // meanwhile for the next time.
    void useFonts(const std::filesystem::path &gameFolder);
    bool openDisc(setup_disc::Disc &disc, const Chosen &from, std::string &problem);

    // A program of ours run without a window until it ends; what it writes given a line at a time. -1: not started.
    int runProgram(const std::filesystem::path &program, const std::vector<std::filesystem::path> &args, setup_disc::Progress &progress,
                   const std::function<void(const std::string &)> &said);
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
// Whether the player lets the app see the phone's files, and the system's page where that is asked (the answer: the first one).
bool androidCanSearch();
void androidAskSearch();
// The folder the app's own libraries and programs were installed in.
std::filesystem::path androidPrograms();
// The files the game's code is made with, out of the app into its own storage while it is made ({}: the app has none).
std::filesystem::path androidMaker();
// A file of the web's (https). False: not there, not whole, or stopped.
bool androidDownload(const std::string &address, const std::string &file, setup_disc::Progress &progress);
// Android's installer opened on the version downloaded (UpdateFile.java): it asks the player.
bool androidInstall();
#endif
