#pragma once
// A Steam Deck: whether this is one, and which screen the picture goes to (deck.cpp).
//
// The Windows build runs there through Proton, which says little of the machine: the size it gives the game for the screen
// is the one Steam chose for it (1920x1080, say, on the Deck's own 1280x800 screen), so the game drew more than twice the
// pixels the screen has, with bars above and below. What the machine says of itself is in Linux's /sys, which Proton shows
// as Z:\\sys: the board's name (Jupiter, the LCD Deck; Galileo, the OLED one) and the screens connected, each with
// its own size.
//
// The Steam Deck mode (play_mode.h) uses it: full screen at the Deck's own 1280x800 (16:10) while its own screen is the one
// lit; on a monitor or a TV, full screen as on any PC. The screen is looked at every two seconds, so the dock can be used
// while the game runs.
//
// TF_DECK=1 / 0: as if this were one / not. TF_DECK_SYSFS=<folder> (tests): that folder read in place of /sys.

#include <string>

namespace deck
{
    // main(), before play_mode::begin.
    void begin();
    bool isDeck();
    // Whether the Steam Deck mode can be chosen here: on a Deck, and where Proton or Linux may hide that it is one.
    bool possible();

    struct Screen
    {
        bool known = false;     // (the system says which screen is lit)
        bool internal = false;  // the Deck's own
        int width = 0, height = 0; // its size, as it is held (0: not known)
    };
    Screen screen();
    // The picture is on the Deck's own 7-inch screen (whatever the mode): the menu's text is larger there.
    bool handheld();

    // main(), after the mode's settings are read and before the window: the window and the controller as the mode wants them.
    void prepare();
    // The window's thread, every picture: a change of screen.
    void frame();
}
