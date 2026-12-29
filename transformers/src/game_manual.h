#pragma once
// The game's printed manual, read from the main menu.
//
// The disc does not have it: the player brings its pages as pictures (tools/manual_pages makes them from a PDF or from
// photographs). Once there are any in the game's folder, in MANUAL/, the main menu has one more row under the making of's
// (pc_settings_row.cpp); without them the menu is the game's.
//
//   MANUAL/es/01.jpg, 02.jpg...   a folder for each language: en, fr, es, de, it (any other name is shown as it is)
//   MANUAL/01.jpg...              the pages alone, when there is only one
//
// It opens in the game's language, or in English, or in the first there is. The pages are drawn over the picture by the same
// overlay as F1 (mod_menu.cpp calls draw() and gives it the controller), and the game gets no input meanwhile.

#include <cstdint>

namespace game_manual
{
    // There are pages (looked for again every couple of seconds, so they can be added with the game open).
    bool available();
    // The row was chosen (the game's thread).
    void open();
    bool isOpen();
    void leave(); // (closed at its next picture)

    struct Input
    {
        bool up = false, down = false, left = false, right = false, confirm = false, back = false; // (pressed, repeated while held)
        bool heldUp = false, heldDown = false, heldLeft = false, heldRight = false;
        bool any = false; // (some button is down)
        const char *hint = "";
    };
    // Once a picture while it is open (the window's thread, inside ImGui's frame). `takes`: the input is this one's (F1 is not
    // over it). False: it has just been closed.
    bool draw(const Input &in, bool takes);
}
