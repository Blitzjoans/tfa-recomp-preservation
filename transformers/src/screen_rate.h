#pragma once
// The screen's refresh, looked at every second (screen_rate.cpp): for the frame rate limit's "Match the screen"
// (TF_FPS_CAP=screen) and for a screen that changes while the game runs - a monitor or a TV plugged into a Steam Deck, a
// foldable phone opened, a phone that lowers its refresh when it is hot or saving battery.
//
// Android gives a game 60 pictures a second unless it asks for more (since Android 15), so the app asks for what the limit
// needs (GameActivity.screenRate): the most the screen can do for "Match the screen" and Unlimited, the limit itself otherwise.
// The system may still say no: the rate read back is the one in effect.

namespace screen_rate
{
    // The window's thread, every picture.
    void frame();
    // The refresh as last seen, in whole Hz (0: not known yet). Any thread.
    int now();
}
