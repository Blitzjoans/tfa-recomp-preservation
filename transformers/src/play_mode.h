#pragma once
// The play modes, PC, PS2 and (on SteamOS) Steam Deck and Steam Machine, each with a settings file of its own (play_mode.cpp).
//
// PC is the port as it comes: settings.ini (on a phone the menu calls it Phone: the same mode). PS2 is the port set as close to the console as its settings go:
// settings_ps2.ini beside it, made the first time from the table in play_mode.cpp plus what the PC file says about the
// screen, the volume, the language and the controller's buttons. The mode in use is the word in play_mode.txt, also
// beside settings.ini, so the game starts in the mode last played.
//
// Steam Deck is the PC mode made for that console: settings_deck.ini, made the first time from the PC mode's file without
// what it says of the screen and the graphics. The screen is the mode's own to choose (deck.h: the Deck's 1280x800, 16:10,
// or the monitor or TV connected), the graphics start on Low with a render scale that follows the graphics chip from 100%
// down (graphics_driver.h, dynamic_scale.h), and the button prompts are the gamepad's whatever the trackpads do. The first
// start on a Deck takes it by itself; from then on the mode last played, as with the others. A folder last played in it and
// taken to a Windows PC starts in the PC mode there.
//
// Steam Machine is the same for Valve's console for the TV: settings_machine.ini. Full screen on the TV or monitor, the
// graphics on High, and on a 4K screen the game's own FSR 3 / 4 on Quality (its card draws 1440 lines with room to spare, 2160
// without much). The first start on one takes it by itself. A folder that goes between the two (a memory card) starts in the
// mode of the console it is in, unless the other's was chosen there.
//
// The switch is the first row of the F1 menu. Most of what tells the modes apart is read once when the game starts, so a
// switch is the port's own restart (ps2_settings::restartNow): the moment is saved, the game starts again in the other
// mode and goes on from that moment. The new mode is only written down by the game that starts, so a restart that could
// not be made leaves everything as it was.
//
// With no settings file (PS2X_SETTINGS_FILE=0: scripted test runs, replays) there are no modes and nothing here acts.
// TF_PLAY_MODE=pc|ps2|deck|machine starts in that mode without remembering it.

#include <utility>
#include <vector>

class PS2Runtime;

namespace play_mode
{
    // main(), in this order: before anything reads PS2X_SETTINGS_FILE (the PC mode's file is put back in it: a game
    // started again by the PS2 mode inherits that mode's), and right before ps2_settings::loadFile (the mode's file).
    void begin();
    void select();

    bool available(); // there is a settings file, so there are modes
    bool ps2();       // the mode in use is PS2
    bool deck();      // the mode in use is Steam Deck
    bool machine();   // the mode in use is Steam Machine
    bool ownScreen(); // either of the two: the screen is the mode's own to choose (deck.h)

    // The PS2 mode's own values of the picture's settings (F1's Graphics page: that mode's preset).
    std::vector<std::pair<const char *, const char *>> ps2Picture();

    // The F1 menu: the mode's rows, at the top of its first page (the window thread, inside the page).
    void drawRows(PS2Runtime &runtime);
    // The menu's header names the mode ("" without modes).
    const char *headerText();
    // Every picture, the menu open or not: a switch that could not be made is taken back.
    void frame(PS2Runtime &runtime);
}
