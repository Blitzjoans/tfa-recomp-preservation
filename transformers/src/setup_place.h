#pragma once
// Where the program itself goes, when the setup screen was opened by the downloaded installer (installer/one_file: one .exe with the
// whole program in it, that unpacks it into a temporary folder and opens it there with TF_SETUP_FROM = the folder the .exe is in).
// The screen is then the installer: it copies the program where the player says, puts the game beside it, and leaves an icon on the
// desktop. Started from the place it was installed in, or from an unpacked .zip, nothing of this applies but the icon.

#include "setup_disc.h"
#include "setup_screen.h"

#include <filesystem>
#include <string>
#include <vector>

namespace setup_place
{
    // Opened by the installer: the program has to be put somewhere first.
    bool installing();
    // The folder the installer is in (the disc's image may be beside it).
    std::filesystem::path installerFolder();
    // The folder offered: where it is installed already (the desktop's icon says so), or "Games" on a drive with room.
    std::filesystem::path first();
    // The program's own folder in one the player chose; that one itself when it is the program's already, or empty and named for it.
    std::filesystem::path inside(const std::filesystem::path &chosen);
    // The program copied there, over an older one: the player's settings, saves and game stay. "" or the problem (menu_words.inc).
    std::string put(const std::filesystem::path &to, setup_disc::Progress &progress, std::vector<std::string> &parts);
    // An icon on the desktop that opens the program in `folder`. False: it could not be made, or this is not a Windows PC.
    bool icon(const std::filesystem::path &folder, const std::filesystem::path &picture);
    // That icon taken away, if it is this folder's.
    void removeIcon(const std::filesystem::path &folder);
    // The program in `folder` started, as if from its icon.
    bool start(const std::filesystem::path &folder);

    // The versions for other devices, made on this PC once the game is installed here: a folder with everything that device needs and
    // a text that says what to do with it. A Steam Deck gets the program, the game and its code as they are here (Proton runs them)
    // and what adds it to Steam (installer/deck); a phone gets the app, downloaded from this version's release, and the disc's image
    // the app makes the game from, with the film and the manual found beside it.
    enum class Device
    {
        Deck,
        Phone
    };
    bool others(); // (a Windows PC, and a program that was downloaded)
    std::filesystem::path folderFor(Device device, const std::filesystem::path &in);
    std::string makeFor(Device device, const std::filesystem::path &program, const setup_screen::Game &game, const setup_work::Pack &pack, const std::filesystem::path &in,
                        setup_disc::Progress &progress, std::vector<std::string> &parts);
    void show(const std::filesystem::path &folder); // (in the Explorer)
}
