#pragma once

// What the program and a game module say to each other.
//
// The program (everything of this repository) holds nothing of the game's code. The game's own code - its executable translated to C++ and
// compiled on the player's device, from the player's disc - is a library beside it, the game module: game.dll, or libgame.so on Android.
// The program loads it at start and hands it a table with what the translated code asks of the runtime (TfHostApi); the module keeps a copy
// and gives back the game's functions by address (TfGameModule).
//
// Both sides include this header after R5900Context (runtime/ps2_context.h) and the class PS2Runtime. They are made from the same sources and
// by compilers of the same C ABI, but not by the same compiler: plain functions, pointers and numbers alone here, no class of the C++ library.

#include <cstddef>
#include <cstdint>

#include "game_module_number.h"
#include "ps2_call_list.h"

struct VU1State;
namespace ps2vu1native
{
struct Run;
}

using TfGuestFunction = void (*)(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);

// The runtime's functions the translated code calls: result, name, parameters, and the arguments the program's side passes on.
// clang-format off
#define TF_HOST_FUNCTIONS(X) \
    X(bool, dispatchGuestCall, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t target, uint32_t source, uint32_t next, TfGuestFunction function), (rdram, ctx, target, source, next, function)) \
    X(bool, dispatchGuestBranch, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t target, uint32_t source, uint32_t next, int kind, const char *name), (rdram, ctx, target, source, next, static_cast<PS2Runtime::GuestBranchKind>(kind), name)) \
    X(bool, eeCheckpointDue, (PS2Runtime * runtime, uint32_t cycles), (cycles)) \
    X(void, drainCompletedDmacHandlers, (PS2Runtime * runtime, uint8_t *rdram), (rdram)) \
    X(uint8_t, Load8, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(uint16_t, Load16, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(uint32_t, Load32, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(uint64_t, Load64, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(__m128i, Load128, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(void, Store8, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address, uint8_t value), (rdram, ctx, address, value)) \
    X(void, Store16, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address, uint16_t value), (rdram, ctx, address, value)) \
    X(void, Store32, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address, uint32_t value), (rdram, ctx, address, value)) \
    X(void, Store64, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address, uint64_t value), (rdram, ctx, address, value)) \
    X(void, Store128, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address, __m128i value), (rdram, ctx, address, value)) \
    X(void, handleSyscall, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t id), (rdram, ctx, id)) \
    X(void, handleBreak, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx), (rdram, ctx)) \
    X(void, handleTrap, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx), (rdram, ctx)) \
    X(void, handleTLBR, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx), (rdram, ctx)) \
    X(void, handleTLBWI, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx), (rdram, ctx)) \
    X(void, handleTLBWR, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx), (rdram, ctx)) \
    X(void, handleTLBP, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx), (rdram, ctx)) \
    X(void, clearLLBit, (PS2Runtime * runtime, R5900Context *ctx), (ctx)) \
    X(void, SignalException, (PS2Runtime * runtime, R5900Context *ctx, int exception), (ctx, static_cast<PS2Exception>(exception))) \
    X(void, executeVU0Microprogram, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(void, vu0StartMicroProgram, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(void, vu1StartMicroProgram, (PS2Runtime * runtime, uint8_t *rdram, R5900Context *ctx, uint32_t address), (rdram, ctx, address)) \
    X(bool, vu1Busy, (PS2Runtime * runtime, R5900Context *ctx), (ctx))
// clang-format on

// The places of the runtime's own versions of the game's library functions and system calls in TfHostApi::stubs and ::syscalls.
#define TF_CALL_INDEX(name) name,
namespace tf_stub_index
{
enum : uint32_t
{
    PS2_STUB_LIST(TF_CALL_INDEX) kCount
};
}
namespace tf_syscall_index
{
enum : uint32_t
{
    PS2_SYSCALL_LIST(TF_CALL_INDEX) kCount
};
}
#undef TF_CALL_INDEX

struct TfHostApi
{
    // What must be the same on both sides (the module checks them): kTfGameModuleApi, this struct's size, R5900Context's and two places in it.
    uint32_t api, bytes, contextBytes, contextFpu, contextVu;

    // The runtime's switches as they are when the module is loaded (g_ps2... in ps2_runtime.h).
    bool inlineScratchpad, scratchpadConst, drainInline, hotStatsOn;
    uint8_t *const *scratchpad;            // where the runtime keeps the scratchpad's address
    uint64_t dmacPending;                  // how far into the PS2Runtime is "a DMA's end waits to be handled" (PS2Memory::completedDmacPending)
    void (*noteSlowAccess)(uint32_t address, uint32_t bytes, bool store);

#define TF_HOST_MEMBER(result, name, parameters, arguments) result(*name) parameters;
    TF_HOST_FUNCTIONS(TF_HOST_MEMBER)
#undef TF_HOST_MEMBER

    TfGuestFunction stubs[tf_stub_index::kCount];
    TfGuestFunction syscalls[tf_syscall_index::kCount];
};

struct TfGameModule
{
    uint32_t api, bytes;
    TfGuestFunction *functions; // by address: (address - base) / 4; the program may replace any (its own versions of the game's functions)
    uint32_t base, end, slots;
    // The grass's VU1 program as C++ (transformers/src/vu1_native.cpp), made from the game's own microcode.
    bool (*vu1Grass)(VU1State &state, uint8_t *data, ps2vu1native::Run &run, void (*kick)(ps2vu1native::Run &run, const uint8_t *data, uint32_t start));
};

// The module's one exported function: false when the two were not made for each other.
using TfOpenGameModule = bool (*)(const TfHostApi *host, TfGameModule *module);
#define TF_OPEN_GAME_MODULE "tf_open_game_module"
