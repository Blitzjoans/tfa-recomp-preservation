#ifndef PS2_LEAN_VITA_H
#define PS2_LEAN_VITA_H

// The Vita's own way of what the lean code does most (ps2_lean.h includes this in its build). Included after
// ps2_runtime_macros.h, whose macros it replaces: the meaning is the same, the code a fraction.
//
//  * main RAM's accesses: one test, then the load or store. Anything else goes to lean_vita_calls.S, which keeps every
//    register, so that a function pays for the rare way only where it is taken.
//  * the scratchpad follows main RAM in the same block (kLeanScratchpad), so a constant address in it is a plain access.
//  * calls and checkpoints: one short call each (lean_vita.cpp).
//  * floating point: the CPU's own, with results kept in the PS2's range. (Operands are not clamped as on the PC, where the
//    results are compared bit by bit: a value past the range only comes from data that is not a number at all.)

#include <arm_neon.h>

inline constexpr uint32_t kLeanRamSize = 32u * 1024u * 1024u;
inline constexpr uint32_t kLeanScratchpad = kLeanRamSize + 0x10000u; // (from the start of RAM)

#define LV_INLINE static inline __attribute__((always_inline))
#define LV_LIKELY(x) __builtin_expect(!!(x), 1)

// lean_vita.cpp and lean_vita_calls.S
extern "C"
{
    bool TfLeanCall(R5900Context *ctx, uint32_t target, uint32_t back);    // sets $ra and the pc, false: leave
    bool TfLeanCallKeepRa(R5900Context *ctx, uint32_t target, uint32_t back);
    bool TfLeanCallReg(R5900Context *ctx, uint32_t target, uint32_t back); // through a pointer
    bool TfLeanCallRegKeepRa(R5900Context *ctx, uint32_t target, uint32_t back);
    bool TfLeanJumpReg(R5900Context *ctx, uint32_t target, uint32_t source);
    uint32_t TfLeanResume(uint32_t offset, const uint16_t *points, uint32_t count);
}

// ------------------------------------------------------------------------------------------------ memory
// The rare ways: the address in r0, the value in r0 (r0/r1, q0) - every other register kept (ip: a far call's veneer uses it).
#define LV_SLOW_READ(name, type)                                                                        \
    LV_INLINE type LvSlow##name(uint32_t address)                                                       \
    {                                                                                                   \
        register uint32_t r0 __asm__("r0") = address;                                                   \
        __asm__ volatile("bl TfLeanSlow" #name : "+r"(r0) : : "ip", "lr", "cc", "memory");                    \
        return static_cast<type>(r0);                                                                   \
    }
LV_SLOW_READ(Read8, uint8_t)
LV_SLOW_READ(Read16, uint16_t)
LV_SLOW_READ(Read32, uint32_t)
#undef LV_SLOW_READ
LV_INLINE uint64_t LvSlowRead64(uint32_t address)
{
    register uint32_t r0 __asm__("r0") = address;
    register uint32_t r1 __asm__("r1");
    __asm__ volatile("bl TfLeanSlowRead64" : "+r"(r0), "=r"(r1) : : "ip", "lr", "cc", "memory");
    return (static_cast<uint64_t>(r1) << 32) | r0;
}
LV_INLINE __m128i LvSlowRead128(uint32_t address)
{
    register uint32_t r0 __asm__("r0") = address;
    register uint64x2_t q0 __asm__("q0");
    __asm__ volatile("bl TfLeanSlowRead128" : "+r"(r0), "=w"(q0) : : "ip", "lr", "cc", "memory");
    return vreinterpretq_s64_u64(q0);
}
#define LV_SLOW_WRITE(name)                                                                             \
    LV_INLINE void LvSlow##name(uint32_t address, uint32_t value)                                       \
    {                                                                                                   \
        register uint32_t r0 __asm__("r0") = address;                                                   \
        register uint32_t r1 __asm__("r1") = value;                                                     \
        __asm__ volatile("bl TfLeanSlow" #name : : "r"(r0), "r"(r1) : "ip", "lr", "cc", "memory");            \
    }
LV_SLOW_WRITE(Write8)
LV_SLOW_WRITE(Write16)
LV_SLOW_WRITE(Write32)
#undef LV_SLOW_WRITE
LV_INLINE void LvSlowWrite64(uint32_t address, uint64_t value)
{
    register uint32_t r0 __asm__("r0") = address;
    register uint32_t r2 __asm__("r2") = static_cast<uint32_t>(value);
    register uint32_t r3 __asm__("r3") = static_cast<uint32_t>(value >> 32);
    __asm__ volatile("bl TfLeanSlowWrite64" : : "r"(r0), "r"(r2), "r"(r3) : "ip", "lr", "cc", "memory");
}
LV_INLINE void LvSlowWrite128(uint32_t address, __m128i value)
{
    register uint32_t r0 __asm__("r0") = address;
    register uint64x2_t q0 __asm__("q0") = vreinterpretq_u64_s64(value);
    __asm__ volatile("bl TfLeanSlowWrite128" : : "r"(r0), "w"(q0) : "ip", "lr", "cc", "memory");
}

typedef uint16_t __attribute__((may_alias)) LvU16;
typedef uint32_t __attribute__((may_alias)) LvU32;
typedef uint64_t __attribute__((may_alias, aligned(8))) LvU64;
typedef __m128i __attribute__((may_alias)) LvU128;

// Main RAM and its uncached mirror (0x20000000: where the game writes its DMA lists) by one test; the mirror's bit is then
// dropped. A constant address in the scratchpad: its place after main RAM.
#define LV_IN_RAM(a) LV_LIKELY(((a) & 0xDE000000u) == 0u)
#define LV_RAM(a) (rdram + ((a) & 0x1FFFFFFFu))
#define LV_CONST_SPR(a) (__builtin_constant_p(a) && (a) - 0x70000000u < 0x4000u)
#define LV_SPR(a) (rdram + kLeanScratchpad + ((a) & 0x3FFFu))
#define LV_READ(bits, type, ptr)                                                                        \
    LV_INLINE type LvRead##bits(uint8_t *rdram, uint32_t a)                                             \
    {                                                                                                   \
        if (LV_CONST_SPR(a))                                                                            \
            return *reinterpret_cast<ptr *>(LV_SPR(a));                                                 \
        if (LV_IN_RAM(a))                                                                               \
            return *reinterpret_cast<ptr *>(LV_RAM(a));                                                 \
        return LvSlowRead##bits(a);                                                                     \
    }
LV_READ(8, uint8_t, uint8_t)
LV_READ(16, uint16_t, LvU16)
LV_READ(32, uint32_t, LvU32)
LV_READ(64, uint64_t, LvU64)
LV_READ(128, __m128i, LvU128)
#undef LV_READ
// (a 32-bit store in the scratchpad also hands on finished DMA handlers: the rare way does it)
#define LV_WRITE(bits, type, ptr, spr)                                                                  \
    LV_INLINE void LvWrite##bits(uint8_t *rdram, uint32_t a, type v)                                    \
    {                                                                                                   \
        if (spr && LV_CONST_SPR(a))                                                                     \
            *reinterpret_cast<ptr *>(LV_SPR(a)) = v;                                                    \
        else if (LV_IN_RAM(a))                                                                          \
            *reinterpret_cast<ptr *>(LV_RAM(a)) = v;                                                    \
        else                                                                                            \
            LvSlowWrite##bits(a, v);                                                                    \
    }
LV_WRITE(8, uint8_t, uint8_t, true)
LV_WRITE(16, uint16_t, LvU16, true)
LV_WRITE(32, uint32_t, LvU32, false)
LV_WRITE(64, uint64_t, LvU64, true)
LV_WRITE(128, __m128i, LvU128, true)
#undef LV_WRITE

#undef READ8
#undef READ16
#undef READ32
#undef READ64
#undef READ128
#undef WRITE8
#undef WRITE16
#undef WRITE32
#undef WRITE64
#undef WRITE128
#define READ8(addr) LvRead8(rdram, (uint32_t)(addr))
#define READ16(addr) LvRead16(rdram, (uint32_t)(addr))
#define READ32(addr) LvRead32(rdram, (uint32_t)(addr))
#define READ64(addr) LvRead64(rdram, (uint32_t)(addr))
#define READ128(addr) LvRead128(rdram, (uint32_t)(addr))
#define WRITE8(addr, val) LvWrite8(rdram, (uint32_t)(addr), (uint8_t)(val))
#define WRITE16(addr, val) LvWrite16(rdram, (uint32_t)(addr), (uint16_t)(val))
#define WRITE32(addr, val) LvWrite32(rdram, (uint32_t)(addr), (uint32_t)(val))
#define WRITE64(addr, val) LvWrite64(rdram, (uint32_t)(addr), (uint64_t)(val))
#define WRITE128(addr, val) LvWrite128(rdram, (uint32_t)(addr), (val))

// The stack: always main RAM (lean_vita.cpp refuses a thread whose stack is not), no test.
#define LV_STACK(type, addr) (*reinterpret_cast<type *>(rdram + (uint32_t)(addr)))
#define LC_STACK_READ8(addr) LV_STACK(uint8_t, addr)
#define LC_STACK_READ16(addr) LV_STACK(LvU16, addr)
#define LC_STACK_READ32(addr) LV_STACK(LvU32, addr)
#define LC_STACK_READ64(addr) LV_STACK(LvU64, addr)
#define LC_STACK_READ128(addr) LV_STACK(LvU128, addr)
#define LC_STACK_WRITE8(addr, val) (LV_STACK(uint8_t, addr) = (uint8_t)(val))
#define LC_STACK_WRITE16(addr, val) (LV_STACK(LvU16, addr) = (uint16_t)(val))
#define LC_STACK_WRITE32(addr, val) (LV_STACK(LvU32, addr) = (uint32_t)(val))
#define LC_STACK_WRITE64(addr, val) (LV_STACK(LvU64, addr) = (uint64_t)(val))
#define LC_STACK_WRITE128(addr, val) (LV_STACK(LvU128, addr) = (val))

// Constant addresses in main RAM, and in the scratchpad.
#undef FAST_READ8
#undef FAST_READ16
#undef FAST_READ32
#undef FAST_READ64
#undef FAST_READ128
#undef FAST_WRITE8
#undef FAST_WRITE16
#undef FAST_WRITE32
#undef FAST_WRITE64
#undef FAST_WRITE128
#define LV_AT(type, addr) (*reinterpret_cast<type *>(LV_RAM((uint32_t)(addr))))
#define FAST_READ8(addr) LV_AT(uint8_t, addr)
#define FAST_READ16(addr) LV_AT(LvU16, addr)
#define FAST_READ32(addr) LV_AT(LvU32, addr)
#define FAST_READ64(addr) LV_AT(LvU64, addr)
#define FAST_READ128(addr) LV_AT(LvU128, addr)
#define FAST_WRITE8(addr, val) (LV_AT(uint8_t, addr) = (uint8_t)(val))
#define FAST_WRITE16(addr, val) (LV_AT(LvU16, addr) = (uint16_t)(val))
#define FAST_WRITE32(addr, val) (LV_AT(LvU32, addr) = (uint32_t)(val))
#define FAST_WRITE64(addr, val) (LV_AT(LvU64, addr) = (uint64_t)(val))
#define FAST_WRITE128(addr, val) (LV_AT(LvU128, addr) = (val))
#define ps2TraceGuestWrite(...) ((void)0)

#undef PS2_SPR_LOAD8
#undef PS2_SPR_LOAD16
#undef PS2_SPR_LOAD32
#undef PS2_SPR_LOAD64
#undef PS2_SPR_LOAD128
#undef PS2_SPR_STORE8
#undef PS2_SPR_STORE16
#undef PS2_SPR_STORE32
#undef PS2_SPR_STORE64
#undef PS2_SPR_STORE128
#define PS2_SPR_LOAD8(addr) READ8(addr)
#define PS2_SPR_LOAD16(addr) READ16(addr)
#define PS2_SPR_LOAD32(addr) READ32(addr)
#define PS2_SPR_LOAD64(addr) READ64(addr)
#define PS2_SPR_LOAD128(addr) READ128(addr)
#define PS2_SPR_STORE8(addr, val) WRITE8(addr, val)
#define PS2_SPR_STORE16(addr, val) WRITE16(addr, val)
#define PS2_SPR_STORE32(addr, val) WRITE32(addr, val)
#define PS2_SPR_STORE64(addr, val) WRITE64(addr, val)
#define PS2_SPR_STORE128(addr, val) WRITE128(addr, val)

// ------------------------------------------------------------------------------------------------ registers
// (the context's registers as plain pairs of words: no vector types on the way)
LV_INLINE uint64_t LvLoad64(const __m128i &r) { return *reinterpret_cast<const LvU64 *>(&r); }
LV_INLINE void LvStore64(__m128i &r, uint64_t v) { *reinterpret_cast<LvU64 *>(&r) = v; }
#undef RC_LD
#undef RC_WB
#undef RC_VEC
#define RC_LD(n) (rc_##n = LvLoad64(ctx->r[n]))
#define RC_WB(n) LvStore64(ctx->r[n], rc_##n)
#define RC_VEC(n) (LvStore64(ctx->r[n], rc_##n), ctx->r[n])

// ------------------------------------------------------------------------------------------------ calls
#define LC_RESUME(offset, points, count) TfLeanResume((offset), (points), (count))
#define LV_OR_LEAVE(call)                                                                               \
    do                                                                                                  \
    {                                                                                                   \
        if (__builtin_expect(!(call), 0))                                                               \
            return;                                                                                     \
    } while (0)
#define LC_CALL(target, source, back) LV_OR_LEAVE(TfLeanCall(ctx, target, back))
#define LC_CALL_KEEP_RA(target, source, back) LV_OR_LEAVE(TfLeanCallKeepRa(ctx, target, back))
#define LC_CALL_REG(target, source, back) LV_OR_LEAVE(TfLeanCallReg(ctx, target, back))
#define LC_CALL_REG_KEEP_RA(target, source, back) LV_OR_LEAVE(TfLeanCallRegKeepRa(ctx, target, back))
#define LC_JUMP_REG(target, source, back) LV_OR_LEAVE(TfLeanJumpReg(ctx, target, source))
// A loop's checkpoint: every register but r0 kept.
LV_INLINE bool LvDue()
{
    register uint32_t r0 __asm__("r0");
    __asm__ volatile("bl TfLeanDue" : "=r"(r0) : : "ip", "lr", "cc", "memory");
    return __builtin_expect(r0 != 0u, 0);
}
#define LC_DUE() LvDue()

// ------------------------------------------------------------------------------------------------ floating point
// Kept within +/-FLT_MAX (the exponent of 255 the PS2 does not have), the sign as it is.
LV_INLINE float LvKeep(float value)
{
    int32x2_t bits = vreinterpret_s32_f32(vdup_n_f32(value));
    bits = vmin_s32(bits, vdup_n_s32(0x7F7FFFFF));
    bits = vreinterpret_s32_u32(vmin_u32(vreinterpret_u32_s32(bits), vdup_n_u32(0xFF7FFFFFu)));
    return vget_lane_f32(vreinterpret_f32_s32(bits), 0);
}
#undef FPU_ADD_S
#undef FPU_ADD_S_KN
#undef FPU_ADD_S_NK
#undef FPU_ADD_S_KK
#undef FPU_SUB_S
#undef FPU_SUB_S_KN
#undef FPU_SUB_S_NK
#undef FPU_SUB_S_KK
#undef FPU_MUL_S
#undef FPU_MUL_S_KN
#undef FPU_MUL_S_NK
#undef FPU_MUL_S_KK
#undef FPU_MAX_S
#undef FPU_MIN_S
#undef FPU_C_EQ_S
#undef FPU_C_OLT_S
#undef FPU_C_OLE_S
#undef FPU_CVT_W_S
#define FPU_ADD_S(a, b) LvKeep((float)(a) + (float)(b))
#define FPU_ADD_S_KN(a, b) FPU_ADD_S(a, b)
#define FPU_ADD_S_NK(a, b) FPU_ADD_S(a, b)
#define FPU_ADD_S_KK(a, b) FPU_ADD_S(a, b)
#define FPU_SUB_S(a, b) LvKeep((float)(a) - (float)(b))
#define FPU_SUB_S_KN(a, b) FPU_SUB_S(a, b)
#define FPU_SUB_S_NK(a, b) FPU_SUB_S(a, b)
#define FPU_SUB_S_KK(a, b) FPU_SUB_S(a, b)
#define FPU_MUL_S(a, b) LvKeep((float)(a) * (float)(b))
#define FPU_MUL_S_KN(a, b) FPU_MUL_S(a, b)
#define FPU_MUL_S_NK(a, b) FPU_MUL_S(a, b)
#define FPU_MUL_S_KK(a, b) FPU_MUL_S(a, b)
#define FPU_MAX_S(a, b) ((float)(a) > (float)(b) ? (float)(a) : (float)(b))
#define FPU_MIN_S(a, b) ((float)(a) > (float)(b) ? (float)(b) : (float)(a))
#define FPU_C_EQ_S(a, b) ((float)(a) == (float)(b))
#define FPU_C_OLT_S(a, b) ((float)(a) < (float)(b))
#define FPU_C_OLE_S(a, b) ((float)(a) <= (float)(b))
#define FPU_CVT_W_S(a) LvToWord((float)(a))
LV_INLINE int32_t LvToWord(float value) // (the CPU's conversion saturates as the PS2's; written out for the compiler)
{
    int32_t word;
    __asm__("vcvt.s32.f32 %0, %1" : "=t"(word) : "t"(value));
    return word;
}
#undef FPU_DIV_S
#undef FPU_SQRT_S
#undef FPU_RSQRT_S
extern "C" float TfLeanDiv(float a, float b);
extern "C" float TfLeanSqrt(float a);
extern "C" float TfLeanRsqrt(float a, float b);
#define FPU_DIV_S(ctx, a, b) TfLeanDiv((float)(a), (float)(b))
#define FPU_SQRT_S(ctx, a) TfLeanSqrt((float)(a))
#define FPU_RSQRT_S(ctx, a, b) TfLeanRsqrt((float)(a), (float)(b))

#endif // PS2_LEAN_VITA_H
