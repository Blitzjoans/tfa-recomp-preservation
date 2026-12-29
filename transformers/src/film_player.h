#pragma once
// The "making of" film (making_of.h) in a small player of its own: a time line to go anywhere in it, a pause, ten seconds
// back or on. The game's own player, made for its cutscenes, knows only to play a film and to stop it.
//
// It reads the same file (FMV/MAKINGOF.PSS), decodes it on a thread of its own and draws it over the main menu, as the
// manual's pages are (game_manual.h): mod_menu.cpp calls draw() and gives it the controller, and the game gets no input and
// no sound meanwhile. The film's sound is brought to the level films are given everywhere (-16 LUFS), measured in the file.
//
//   Cross / Enter / Space   pause and go on         Left / Right   ten seconds      Up / Down   a minute
//   Circle / Esc            back to the menu        a finger or the mouse: the line, the buttons in the middle
//
// Opened again in the same session it goes on where it was left. TF_FILM_DUMP=<file.wav>: what it plays (tests).

#include <filesystem>

namespace film_player
{
    // This build has it (a build without ImGui, TF_NO_OVERLAY=1 or TF_FILM_PLAYER=0: the game's own player).
    bool available();
    // From any thread; it begins at the window's next picture.
    void open(const std::filesystem::path &file);
    bool isOpen();
    void close(); // (the window's thread)

    struct Input
    {
        bool up = false, down = false, left = false, right = false, confirm = false, back = false; // (pressed, repeated while held)
        bool any = false; // (some button is down)
        const char *hint = "";
    };
    // The film's picture, once a picture of the window's while it is open, before ImGui's frame (main.cpp).
    void drawPicture();
    // The controls over it, inside ImGui's frame. `takes`: the input is this one's (F1 is not over it). False: just closed.
    bool draw(const Input &in, bool takes);
}
