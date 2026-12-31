#pragma once
// What the program shows of the game before (and beside) the game itself, made from the player's own disc on the player's device: the
// main menu's background, letters and logo for the setup screen and the F1 menu, and the icon of the window and the shortcut. A
// program that is handed to others has none of it inside (docs/images are photographs of it running), so the setup screen is plain
// until it finds a disc, and dressed a moment after: only a few entries of TFA.ZIP and TFA2.ZIP are read, from the disc's image as it is.
//
// The same pictures tools/setup_screen/make_setup_screen.py, tools/make_menu_logo.py and tools/make_exe_icon.py make for a build
// made on the player's PC, in C++.

#include "setup_disc.h"

#include <atomic>
#include <filesystem>
#include <string>

namespace disc_art
{
    // Where they are: a folder of their own among the game's files.
    std::filesystem::path folderOf(const std::filesystem::path &gameFolder);
    // Whether this version of the program made them already.
    bool made(const std::filesystem::path &gameFolder);
    // clouds_a.png, clouds_b.png, optimus.png, shadow.png, eyes.png, logo.png, font.png + font.txt, icon.ico. "" or why not.
    std::string make(setup_disc::Disc &disc, const std::filesystem::path &gameFolder);

    // The sharp fonts and each pad's buttons, as tools/hd_textures/make_crisp_fonts.py makes them on a PC with Python: into a folder of
    // the pictures' own that nr_hires.cpp reads as an hd_textures. `own`: the letters and buttons drawn by our tools
    // (assets/crisp_fonts); `steam`: the folder of Steam's own pictures of the buttons, on a device that has it. Half a minute.
    std::filesystem::path fontsOf(const std::filesystem::path &gameFolder);
    bool fontsMade(const std::filesystem::path &gameFolder);
    // Whether there is a whole set, this version's or one before it: good to draw with while makeFonts adds what is new.
    bool fontsThere(const std::filesystem::path &gameFolder);
    std::string makeFonts(setup_disc::Disc &disc, const std::filesystem::path &gameFolder, const std::filesystem::path &own, const std::filesystem::path &steam,
                          const std::atomic<bool> &stop);

    // The game's folder once it is known (main), and one of its pictures ("" while there is none).
    void playing(const std::filesystem::path &gameFolder);
    std::filesystem::path picture(const char *name);
}
