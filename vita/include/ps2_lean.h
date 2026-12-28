#ifndef PS2_LEAN_H
#define PS2_LEAN_H

// What the code of vita/lean_codegen.py uses beside the generated code's own macros. On the Vita the calls, the checkpoints
// and main RAM's accesses are made as short as they can be (each is there some hundred thousand times); elsewhere they are
// the runtime's own, so that a PC build with the lean code can be compared with the usual one.

#include "ps2_register_cache.h"

// A whole register whose newest value is the context's.
#define RC_CTXV(n) (ctx->r[n])

#define LC_FCC_WB() (ctx->fcr31 = fcc ? (ctx->fcr31 | 0x800000u) : (ctx->fcr31 & ~0x800000u))
#define LC_FCC_LD() (fcc = (ctx->fcr31 & 0x800000u) != 0u)

// Which of a function's resume points (their offsets in words, ascending) the pc is at; past the last: none.
static inline uint32_t Ps2LeanResume(uint32_t offset, const uint16_t *points, uint32_t count)
{
    uint32_t low = 0u, high = count;
    offset >>= 2;
    while (low < high)
    {
        const uint32_t middle = (low + high) / 2u;
        if (points[middle] < offset)
            low = middle + 1u;
        else
            high = middle;
    }
    return low < count && points[low] == offset ? low : ~0u;
}

#if defined(TF_VITA_LEAN_RUNTIME)
#include "ps2_lean_vita.h"
#else
#define LC_STACK_READ8(addr) READ8(addr)
#define LC_STACK_READ16(addr) READ16(addr)
#define LC_STACK_READ32(addr) READ32(addr)
#define LC_STACK_READ64(addr) READ64(addr)
#define LC_STACK_READ128(addr) READ128(addr)
#define LC_STACK_WRITE8(addr, val) WRITE8(addr, val)
#define LC_STACK_WRITE16(addr, val) WRITE16(addr, val)
#define LC_STACK_WRITE32(addr, val) WRITE32(addr, val)
#define LC_STACK_WRITE64(addr, val) WRITE64(addr, val)
#define LC_STACK_WRITE128(addr, val) WRITE128(addr, val)
#define LC_RESUME(offset, points, count) Ps2LeanResume((offset), (points), (count))
#define LC_DUE() runtime->eeCheckpointDue()
#define LC_CALL_KEEP_RA(target, source, back)                                                                        \
    do                                                                                                               \
    {                                                                                                                \
        if (!runtime->dispatchGuestCall(rdram, ctx, target, source, back, PS2_CALL_TARGET_IN(target)))               \
            return;                                                                                                  \
    } while (0)
#define LC_CALL(target, source, back)                                                                                \
    do                                                                                                               \
    {                                                                                                                \
        Ps2RcStore(ctx->r[31], (uint64_t)(int64_t)(int32_t)(back));                                                  \
        LC_CALL_KEEP_RA(target, source, back);                                                                       \
    } while (0)
#define LC_CALL_REG_KEEP_RA(target, source, back)                                                                    \
    do                                                                                                               \
    {                                                                                                                \
        ctx->pc = target;                                                                                            \
        if (!runtime->dispatchGuestBranch(rdram, ctx, target, source, back, PS2Runtime::GuestBranchKind::IndirectCall, "JALR")) \
            return;                                                                                                  \
    } while (0)
#define LC_CALL_REG(target, source, back)                                                                            \
    do                                                                                                               \
    {                                                                                                                \
        Ps2RcStore(ctx->r[31], (uint64_t)(int64_t)(int32_t)(back));                                                  \
        LC_CALL_REG_KEEP_RA(target, source, back);                                                                   \
    } while (0)
#define LC_JUMP_REG(target, source, back)                                                                            \
    do                                                                                                               \
    {                                                                                                                \
        ctx->pc = target;                                                                                            \
        if (!runtime->dispatchGuestBranch(rdram, ctx, target, source, back, PS2Runtime::GuestBranchKind::IndirectJump, "JR")) \
            return;                                                                                                  \
    } while (0)
#endif

#endif // PS2_LEAN_H
