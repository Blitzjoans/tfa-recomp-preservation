#pragma once
// (in place of the runtime's ps2_runtime.h when the game's translated code is compiled on its own, game_module/game_module_api.h: the EE's
// context as the runtime has it, and a PS2Runtime whose functions are the program's, called through its table)

#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(USE_SSE2NEON)
#include "sse2neon.h"
#else
#include <immintrin.h>
#endif

#include "runtime/ps2_address.h"
#include "runtime/ps2_context.h"

class PS2Runtime;
#include "game_module_api.h"

extern TfHostApi g_tfHost __attribute__((visibility("hidden")));

class PS2Runtime
{
public:
    using RecompiledFunction = TfGuestFunction;
    enum GuestBranchKind
    {
        DirectJump,
        DirectCall,
        IndirectJump,
        IndirectCall,
        Return,
    };

#define TF_RUNTIME_FUNCTION(result, name, parameters, arguments)  \
    template <typename... Values>                                 \
    PS2_FORCEINLINE result name(Values... values)                 \
    {                                                             \
        return g_tfHost.name(this, values...);                    \
    }
    TF_HOST_FUNCTIONS(TF_RUNTIME_FUNCTION)
#undef TF_RUNTIME_FUNCTION

    PS2_FORCEINLINE bool eeCheckpointDue() { return g_tfHost.eeCheckpointDue(this, 32u); }

    // (as the runtime's own: nothing of a DMA's end waiting, the usual case, needs no call)
    PS2_FORCEINLINE void drainCompletedDmacHandlersFast(uint8_t *rdram)
    {
        if (g_tfHost.drainInline && !__atomic_load_n(reinterpret_cast<const unsigned char *>(this) + g_tfHost.dmacPending, __ATOMIC_ACQUIRE)) [[likely]]
            return;
        drainCompletedDmacHandlers(rdram);
    }

    static PS2_FORCEINLINE bool isSpecialAddress(uint32_t addr) { return Ps2IsSpecialAddress(addr); }
};

// The runtime's switches (ps2_runtime.h's globals of these names).
#define g_ps2InlineScratchpad (g_tfHost.inlineScratchpad)
#define g_ps2HotStatsOn (g_tfHost.hotStatsOn)
PS2_FORCEINLINE void ps2HotNoteSlowAccess(uint32_t addr, uint32_t bytes, bool store) { g_tfHost.noteSlowAccess(addr, bytes, store); }
PS2_FORCEINLINE void ps2TraceGuestWrite(uint8_t *, uint32_t, uint32_t, uint64_t, uint64_t, const char *, const R5900Context *) {}
PS2_FORCEINLINE uint8_t *ps2GetScratchpadHostPtr() { return __atomic_load_n(g_tfHost.scratchpad, __ATOMIC_RELAXED); }

// The game's functions by address, in the module itself (game_functions.cpp, made with the translation).
extern const uint32_t g_ps2RecompiledFunctionTableBase __attribute__((visibility("hidden")));
extern const uint32_t g_ps2RecompiledFunctionTableEnd __attribute__((visibility("hidden")));
extern const uint32_t g_ps2RecompiledFunctionTableSlotCount __attribute__((visibility("hidden")));
extern PS2Runtime::RecompiledFunction g_ps2RecompiledFunctionTable[] __attribute__((visibility("hidden")));
#define PS2_CALL_TARGET_IN(address) \
    g_ps2RecompiledFunctionTable[static_cast<uint32_t>((address) - g_ps2RecompiledFunctionTableBase) >> 2]
#define PS2_CALL_TARGET(address)                                                                                                                 \
    (static_cast<uint32_t>((address) - g_ps2RecompiledFunctionTableBase) <                                                                       \
             static_cast<uint32_t>(g_ps2RecompiledFunctionTableEnd - g_ps2RecompiledFunctionTableBase)                                           \
         ? PS2_CALL_TARGET_IN(address)                                                                                                           \
         : nullptr)
