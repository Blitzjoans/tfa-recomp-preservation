#pragma once
// The "making of" film of the Director's Cut disc, played from the main menu as one more of the game's own films.
//
// That disc (a DVD of its own, sold with some editions) is not part of the game: the player brings the film. Once it is at
// FMV/MAKINGOF.PSS, beside the game's own films and in their format, the main menu has one more row; without it the menu is
// the game's. The film is played by a small player of the port's own, with a time line (film_player.h); in a build without
// it by the game's own, on the screen the title's demonstration film uses ("Attract"), which is what most of this is for.
//
// The menu's row is pc_settings_row.cpp's; the calls below come from there, from the films' hook (overrides.cpp) and from
// the start screens' (start_screens.cpp).

#include <cstdint>
#include <filesystem>
#include <string>

struct R5900Context;

namespace making_of
{
    // The film is there (looked for again every couple of seconds, so it can be added with the game open).
    bool available();
    std::filesystem::path file(); // (empty: none)

    // The row was chosen: the next demonstration film is this one. TEST AID: TF_MAKING_OF_LOG=1.
    void ask();
    bool asked();

    // A film is about to be opened; `path` is the guest address of its name's characters. Puts this film's name in the
    // demonstration film's place when it was asked for (and the other way round when a name was left behind by a save
    // state). `movie` is made to say what is really played.
    void opening(uint8_t *rdram, uint32_t path, std::string &movie);
    // The film (any) has ended.
    void ended();

    // Its film is on the screen: the demonstration's "PRESS START" is not shown over it.
    bool playing();
    // It has ended and the menu has not come back yet: the title screen is passed by itself.
    bool returning();
    // The main menu is up.
    void menuShown();
}
