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
// A Steam Machine (Valve's console for the TV, 2026) runs the same SteamOS and has a mode of its own beside the Deck's: its
// board is named Fremont, it has no screen of its own, and its graphics chip is about five times the Deck's. Told by its name
// before anything else: SteamOS has said SteamDeck=1 there too.
//
// TF_DECK=1 / machine / 0: as if this were a Deck / a Steam Machine / neither. TF_DECK_SYSFS=<folder> (tests): that folder read
// in place of /sys.

#include <string>

namespace deck
{
    // main(), before play_mode::begin.
    void begin();
    bool isDeck();
    bool isMachine();
    // Whether the Steam Deck and Steam Machine modes can be chosen here: on those, and where Proton or Linux may hide them.
    bool possible();

    struct Screen
    {
        bool known = false;     // (the system says which screen is lit)
        bool internal = false;  // the Deck's own
        int width = 0, height = 0; // its size, as it is held (0: not known)
        int lines = 0;          // a monitor or a TV: the lines of its best size (0: not known)
    };
    Screen screen();
    // The picture is on the Deck's own 7-inch screen (whatever the mode): the menu's text is larger there.
    bool handheld();

    // SteamOS upscaling (TF_DECK_UPSCALE, F1 > Graphics, the Steam Deck mode): the window made smaller than the screen, so that
    // SteamOS enlarges it - with its own FSR when the player picks that filter in the Deck's performance menu. The FSR ON / OFF
    // of Steam's performance overlay tells exactly this (gamescope, SteamOS's compositor, sets it when it enlarges the game's
    // window with its FSR filter): it knows nothing of an FSR inside the game, the port's own FSR 1 included, which enlarges
    // the picture before the window has it and leaves the menus and the HUD at the screen's full size.
    void addSettings();
    // What the window is enlarged from and to: false while SteamOS has nothing to enlarge (`toWidth` x `toHeight`: the screen).
    bool steamUpscales(int &width, int &height, int &toWidth, int &toHeight);
    // The choice to try first, as its row names it ("848 x 530").
    std::string suggestedSize();

    // main(), after the mode's settings are read and before the window: the window and the controller as the mode wants them.
    void prepare();
    // The window's thread, every picture: a change of screen.
    void frame();
}
