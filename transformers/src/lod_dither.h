// The level's pieces changing between their detail levels pixel by pixel instead of all at once (lod_dither.cpp).
#pragma once

#include <cstdint>

class PS2Runtime;

namespace lod_dither
{
    void install(PS2Runtime &runtime);
    // Game thread, at the frame's end (nr_capture.cpp).
    void endFrame(uint8_t *rdram);
}
