#pragma once
// Motion blur (F1 > Graphics > Effects): the game's own, which the native renderer did not draw, and an optional one of
// the port's for the transformations. screen_blur.cpp says how the original's works.
#include <cstdint>

class PS2Runtime;

namespace screen_blur
{
    // How much of the picture before stays in this frame's (0: none), and how far it is drawn outwards from a point of
    // the picture (0..1 from its top left corner).
    struct Blur
    {
        float weight = 0.0f, zoom = 0.0f;
        float x = 0.5f, y = 0.6f;
        bool keep = false; // this frame's picture will be wanted by the next, though nothing is mixed into this one
    };
    void install(PS2Runtime &runtime);
    void addSettings();
    // The frame just ended (its last VBlank count): once a frame, on the game's thread.
    Blur take(uint64_t tick);
}
