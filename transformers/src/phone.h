#pragma once
// What a phone needs that a PC does not (phone.cpp; Android, or TF_PHONE=1 in a test): its graphics chip has no fan, so
// a game that asks for all of it is slowed down after some minutes by the phone itself. So:
//   - the render scale's Auto draws about a million pixels whatever the screen has (dynamic_scale.cpp), fewer when hot;
//   - the frame rate limit's "Match the screen" goes back to 60 for the session when the graphics chip cannot hold the
//     screen's rate with room to spare, or the phone says it is hot - an even 60 (the screen is asked for it too) and not
//     whatever is left, uneven: 45 of a 90 Hz screen. Choosing the limit again in F1 asks for the screen's rate again.
// The rate the player sets by number is never changed.

#include <string>

namespace phone
{
    bool on();

    // Android's word for how hot the phone is (PowerManager's thermal status: 0 not, 1 a little, 2 moderate - it starts to
    // slow down -, 3 and up severe), told once a second by screen_rate.cpp. Any thread.
    void setHeat(int status);
    int heat();
    // How near it is to that, ten seconds from now (PowerManager.getThermalHeadroom: 1 is the slowing down, 0 not known), and
    // whether the phone is saving its battery (its own battery saver, or Android's battery mode for this game).
    void setHeadroom(float share);
    float headroom();
    void setSaving(bool on);
    // The phone is getting warm (or saves its battery): time to ask less of it, before it slows itself down. And cool: time to
    // ask for more again. Between the two, as it is.
    bool warm();
    bool cool();
    // What the phone says of itself (temperature, battery, its game mode), a line for the log.
    void setNote(const std::string &text);
    std::string note();

    // The rate "Match the screen" means now: the screen's, or 60 while held.
    int rateFor(int screenHz);
    enum class Held { No, Work, Heat };
    Held held();
    void hold(Held why, double gpuMs); // (the game's thread: dynamic_scale.cpp)
    void release();                    // (the limit chosen again)

    // F1 > Sound's row of the phone's own: which of Android's two ways the sound goes out by (TF_PHONE_SOUND,
    // raudio_android.c). None on a PC.
    void addSettings();
}
