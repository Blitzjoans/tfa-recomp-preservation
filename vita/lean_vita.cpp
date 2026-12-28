// The lean code's way into the runtime on the Vita (vita/include/ps2_lean_vita.h, lean_vita_calls.S): the calls and what
// is left to C of the memory accesses, the loops' checkpoints and the divisions. The contract is the generated code's
// (PS2Runtime::dispatchGuestCall and the rest); only the way there is shorter.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "ps2_lean.h"
#include "ps2_register_cache.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_leaf_call.h"

extern "C"
{
    uint8_t *g_leanRam = nullptr;                   // main RAM, the scratchpad behind it
    const volatile uint8_t *g_leanDmacPending = nullptr; // not 0: a DMA channel's handler waits (Store32 hands it on)
}

namespace
{
    PS2Runtime *g_runtime = nullptr;
    EeScheduler *g_scheduler = nullptr;

    // (outside the scheduler's run - a host function's own call into the guest - there is none: only its flags are read)
    R5900Context *context()
    {
        static R5900Context none{};
        R5900Context *running = g_scheduler->runningContext();
        return running ? running : &none;
    }

    // EeScheduler::run, before the first guest instruction.
    void begin(PS2Runtime &runtime, uint8_t *ram)
    {
        g_runtime = &runtime;
        g_scheduler = runtime.eeSchedulerFast();
        g_leanRam = ram;
        // The CPU's scalar floating point as its vectors work: numbers too small to be normal are 0 (as on the PS2).
        uint32_t fpscr;
        __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
        fpscr |= (1u << 24) | (1u << 25);
        __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
        static_assert(sizeof(std::atomic<bool>) == 1);
        g_leanDmacPending = reinterpret_cast<const volatile uint8_t *>(&runtime.memory().completedDmacPending());
        static_assert(PS2_SCRATCHPAD_AFTER_RAM == kLeanScratchpad);
    }
    [[maybe_unused]] const bool g_set = (EeScheduler::s_runBegin = &begin, true);
}

extern "C"
{
    // ---- calls ----
    bool TfLeanCallKeepRa(R5900Context *ctx, uint32_t target, uint32_t back)
    {
        const PS2Runtime::RecompiledFunction fn = PS2_CALL_TARGET(target);
        if (!fn) [[unlikely]]
            return g_runtime->dispatchGuestCall(g_leanRam, ctx, target, back - 8u, back, fn);
        const uint32_t level = g_runtime->leafBegin(ctx, target);
        if (level == 0u) [[unlikely]]
            return false;
        fn(g_leanRam, ctx, g_runtime);
        return g_runtime->leafEnd(g_leanRam, ctx, target, back, level);
    }

    bool TfLeanCall(R5900Context *ctx, uint32_t target, uint32_t back)
    {
        *reinterpret_cast<LvU64 *>(&ctx->r[31]) = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(back)));
        return TfLeanCallKeepRa(ctx, target, back);
    }

    bool TfLeanCallRegKeepRa(R5900Context *ctx, uint32_t target, uint32_t back)
    {
        return Ps2CallIndirect(g_leanRam, ctx, g_runtime, target, back - 8u, back);
    }

    bool TfLeanCallReg(R5900Context *ctx, uint32_t target, uint32_t back)
    {
        *reinterpret_cast<LvU64 *>(&ctx->r[31]) = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(back)));
        return TfLeanCallRegKeepRa(ctx, target, back);
    }

    bool TfLeanJumpReg(R5900Context *ctx, uint32_t target, uint32_t source)
    {
        ctx->pc = target;
        return g_runtime->dispatchGuestBranch(g_leanRam, ctx, target, source, source + 8u, PS2Runtime::GuestBranchKind::IndirectJump, "JR");
    }

    uint32_t TfLeanResume(uint32_t offset, const uint16_t *points, uint32_t count) { return Ps2LeanResume(offset, points, count); }

    // ---- a loop's checkpoint (TfLeanDue) ----
    // The scheduler's own, without floating point registers: not 0 when its slow part has to answer (given that number).
    __attribute__((target("general-regs-only"))) uint32_t TfLeanDueFast() { return g_scheduler->checkpointGeneralFast(32u); }
    uint32_t TfLeanDueSlow(uint32_t fast)
    {
        static_assert(EeScheduler::kGeneratedCheckpointCycles == 32u);
        return g_scheduler->checkpointGeneralSlow(fast, 32u) ? 1u : 0u;
    }

    // ---- memory outside main RAM ----
    uint32_t TfLeanRead8(uint32_t a) { return Ps2ReadSlow8(g_leanRam, context(), g_runtime, a); }
    uint32_t TfLeanRead16(uint32_t a) { return Ps2ReadSlow16(g_leanRam, context(), g_runtime, a); }
    uint32_t TfLeanRead32(uint32_t a) { return Ps2ReadSlow32(g_leanRam, context(), g_runtime, a); }
    uint64_t TfLeanRead64(uint32_t a) { return Ps2ReadSlow64(g_leanRam, context(), g_runtime, a); }
    void TfLeanRead128(uint32_t a, __m128i *out) { *out = Ps2ReadSlow128(g_leanRam, context(), g_runtime, a); }
    void TfLeanWrite8(uint32_t a, uint32_t v) { Ps2WriteSlow8(g_leanRam, context(), g_runtime, a, static_cast<uint8_t>(v)); }
    void TfLeanWrite16(uint32_t a, uint32_t v) { Ps2WriteSlow16(g_leanRam, context(), g_runtime, a, static_cast<uint16_t>(v)); }
    void TfLeanWrite32(uint32_t a, uint32_t v) { Ps2WriteSlow32(g_leanRam, context(), g_runtime, a, v); }
    void TfLeanWrite64(uint32_t a, uint32_t, uint32_t low, uint32_t high)
    {
        Ps2WriteSlow64(g_leanRam, context(), g_runtime, a, (static_cast<uint64_t>(high) << 32) | low);
    }
    void TfLeanWrite128(uint32_t a, const __m128i *v) { Ps2WriteSlow128(g_leanRam, context(), g_runtime, a, *v); }

    // ---- floating point ----
    float TfLeanDiv(float a, float b) { return ps2_fpu_div(context()->fcr31, a, b); }
    float TfLeanSqrt(float a) { return ps2_fpu_sqrt(context()->fcr31, a); }
    float TfLeanRsqrt(float a, float b) { return ps2_fpu_rsqrt(context()->fcr31, a, b); }
}
