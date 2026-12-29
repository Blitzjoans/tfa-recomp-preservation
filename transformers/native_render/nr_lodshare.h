#pragma once
// The level's pieces changing between detail levels, told by the game's side (lod_dither.cpp) to the renderer's (nr_lodmorph.h).
#include <cstdint>

namespace nr
{
    // What the game draws now is a piece of the level changing between two detail levels (lod_dither.cpp): side 1 its nearer
    // level (the pixels under `share`), 2 the next one (the others), 0 neither. From the game's thread.
    struct LodShare
    {
        int side = 0;                    // (3: a model of both levels, or of a piece not changing now: drawn as ever)
        float share = 0.0f;
        uint32_t piece = 0;              // (the same for all the models of a piece; 0: nothing to change into, it thins out)
        uint8_t levels = 0, level = 0;   // (the detail levels the model is made for, a bit each; the one shown now)
    };
    void setLodShare(const LodShare &share);
    LodShare lodShare();
    // Sliding one model onto the other as well (F1's Morph), or the pattern of pixels alone. Any thread.
    void setLodMorph(bool on);
}
