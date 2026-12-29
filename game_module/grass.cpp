// The grass's VU1 program (transformers/src/vu1_native.cpp), translated from the game's microcode when the module is made.
#include "ps2_runtime.h"
#include "runtime/ps2_vu1_state.h"
#include "vu1_math.h"

namespace
{
    using namespace vu1_math;
    using Kick = void (*)(ps2vu1native::Run &run, const uint8_t *data, uint32_t start);
    Kick g_kick = nullptr; // (VU1's runs come one at a time)
    inline void kickAt(ps2vu1native::Run &run, const uint8_t *data, uint32_t start) { g_kick(run, data, start); }

#include "vu1_grass47dd.inc"
}

bool tfGrass(VU1State &state, uint8_t *data, ps2vu1native::Run &run, Kick kick)
{
    g_kick = kick;
    return runGrass47dd(state, data, run);
}
