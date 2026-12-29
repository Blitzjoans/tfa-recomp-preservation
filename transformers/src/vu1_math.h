#pragma once
// VU1's arithmetic as its routines in C++ use it (vu1_native.cpp), in a header of its own: the grass's program, translated from the
// player's disc (tools/make_vu1_grass.py), is compiled with it too - in the program, or in the game module (game_module/).
// Single precision rounded toward zero by the caller's float mode, operands clamped.

#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(_MSC_VER) && !defined(__clang__)
#define TF_INLINE __forceinline // (the game's sources build with /Ob1: only what is marked inlines)
#else
#define TF_INLINE inline __attribute__((always_inline))
#endif

// (the includer brings the SIMD types: immintrin.h or sse2neon.h)
namespace vu1_math
{
    TF_INLINE uint32_t word(const uint8_t *data, uint32_t qword, uint32_t lane)
    {
        uint32_t value = 0;
        std::memcpy(&value, data + ((qword & 0x3FFu) * 16u + lane * 4u), 4u);
        return value;
    }

    TF_INLINE __m128 loadQ(const uint8_t *data, uint32_t qword)
    {
        return _mm_loadu_ps(reinterpret_cast<const float *>(data + (qword & 0x3FFu) * 16u));
    }

    // ISW/ISWR: a VI register's 16 bits into a word, zero-extended.
    TF_INLINE void storeHalf(uint8_t *data, uint32_t qword, uint32_t laneIndex, uint32_t value)
    {
        const uint32_t bits = value & 0xFFFFu;
        std::memcpy(data + (qword & 0x3FFu) * 16u + laneIndex * 4u, &bits, 4u);
    }

    // An FMAC operand: exponent 255 reads as +-FLT_MAX (denormals read as zero by the float mode).
    TF_INLINE __m128 clamp(__m128 value)
    {
        __m128i bits = _mm_castps_si128(value);
        bits = _mm_min_epu32(bits, _mm_set1_epi32(static_cast<int>(0xFF7FFFFFu)));
        bits = _mm_min_epi32(bits, _mm_set1_epi32(0x7F7FFFFF));
        return _mm_castsi128_ps(bits);
    }

    TF_INLINE __m128 lane(__m128 value, int index)
    {
        switch (index)
        {
        case 0:
            return _mm_shuffle_ps(value, value, 0x00);
        case 1:
            return _mm_shuffle_ps(value, value, 0x55);
        case 2:
            return _mm_shuffle_ps(value, value, 0xAA);
        default:
            return _mm_shuffle_ps(value, value, 0xFF);
        }
    }

    // FTOI0/FTOI4 (`scale` 1 or 16): toward zero, 2^31 and above as 0x7FFFFFFF (the rest
    // saturates in the conversion itself).
    TF_INLINE __m128i ftoi(__m128 value, float scale)
    {
        const __m128 scaled = _mm_mul_ps(clamp(value), _mm_set1_ps(scale));
        const __m128i converted = _mm_cvttps_epi32(scaled);
        const __m128 high = _mm_cmpge_ps(scaled, _mm_set1_ps(2147483648.0f));
        return _mm_castps_si128(_mm_blendv_ps(_mm_castsi128_ps(converted), _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)), high));
    }

    // MINI: the smaller as sign-and-magnitude floats, on the bits - as integers the smaller,
    // unless both are negative (then the larger). No clamp.
    TF_INLINE __m128 mini(__m128 a, __m128 b)
    {
        const __m128i ia = _mm_castps_si128(a), ib = _mm_castps_si128(b);
        const __m128i bothNegative = _mm_srai_epi32(_mm_and_si128(ia, ib), 31);
        return _mm_castsi128_ps(_mm_blendv_epi8(_mm_min_epi32(ia, ib), _mm_max_epi32(ia, ib), bothNegative));
    }

    // MAX: the larger as sign-and-magnitude floats, on the bits (the smaller as integers when
    // both are negative). No clamp.
    TF_INLINE __m128 maxBits(__m128 a, __m128 b)
    {
        const __m128i ia = _mm_castps_si128(a), ib = _mm_castps_si128(b);
        const __m128i bothNegative = _mm_srai_epi32(_mm_and_si128(ia, ib), 31);
        return _mm_castsi128_ps(_mm_blendv_epi8(_mm_max_epi32(ia, ib), _mm_min_epi32(ia, ib), bothNegative));
    }

    TF_INLINE __m128 signOf(__m128 value) { return _mm_and_ps(value, _mm_castsi128_ps(_mm_set1_epi32(static_cast<int>(0x80000000u)))); }

    TF_INLINE __m128 floatMax() { return _mm_castsi128_ps(_mm_set1_epi32(0x7F7FFFFF)); }

    // DIV: num / den, or +-FLT_MAX by the two signs for a zero den (a denormal is zero).
    TF_INLINE __m128 divide(__m128 num, __m128 den)
    {
        num = clamp(num);
        den = clamp(den);
        const __m128 zero = _mm_cmpeq_ps(den, _mm_setzero_ps());
        const __m128 limit = _mm_or_ps(_mm_xor_ps(signOf(num), signOf(den)), floatMax());
        return _mm_blendv_ps(_mm_div_ps(num, den), limit, zero);
    }

    // CLIP's judgement of x, y and z against +-|w|, on the bits (an exponent of 0 counts as
    // zero): its six flags (bit 0 x above +|w|, bit 1 x below -|w|, then y, then z).
    TF_INLINE uint32_t clipFlags(__m128 value)
    {
        const __m128i bits = _mm_castps_si128(value);
        const uint32_t w = static_cast<uint32_t>(_mm_extract_epi32(bits, 3));
        const __m128i limit = _mm_set1_epi32((w & 0x7F800000u) != 0u ? static_cast<int>(w & 0x7FFFFFFFu) : 0x007FFFFF);
        const uint32_t above = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(bits, limit))));
        const uint32_t below = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(
            _mm_cmpgt_epi32(_mm_xor_si128(bits, _mm_set1_epi32(static_cast<int>(0x80000000u))), limit))));
        return (above & 1u) | ((below & 1u) << 1) | ((above & 2u) << 1) | ((below & 2u) << 2) | ((above & 4u) << 2) |
               ((below & 4u) << 3);
    }

    TF_INLINE float fromBits(uint32_t bits)
    {
        float value;
        std::memcpy(&value, &bits, 4u);
        return value;
    }

    // SQ with a dest mask (x = 1 in `mask`).
    TF_INLINE void storeMasked(uint8_t *data, uint32_t qword, __m128 value, int mask)
    {
        float *target = reinterpret_cast<float *>(data + (qword & 0x3FFu) * 16u);
        const __m128 old = _mm_loadu_ps(target);
        const __m128 lanes = _mm_castsi128_ps(_mm_set_epi32((mask & 8) ? -1 : 0, (mask & 4) ? -1 : 0, (mask & 2) ? -1 : 0, (mask & 1) ? -1 : 0));
        _mm_storeu_ps(target, _mm_blendv_ps(old, value, lanes));
    }

    TF_INLINE void pushQ(float (&history)[8], uint32_t &count, float value) { history[count++ & 7u] = value; }

    TF_INLINE void pushP(float (&history)[8], uint32_t &count, float value) { history[count++ & 7u] = value; }

    TF_INLINE void pushClip(uint32_t (&history)[8], uint32_t &count, uint32_t value) { history[count++ & 7u] = value; }

    TF_INLINE void pushFlags(uint32_t (&history)[8], uint32_t &count, uint32_t value) { history[count++ & 7u] = value; }

    // ELENG / ERLENG: the length of x, y, z (each squared and the sum rounded in turn), and its
    // reciprocal (or the length itself when 0).
    TF_INLINE float eleng(__m128 value)
    {
        const __m128 c = clamp(value);
        const __m128 squares = _mm_mul_ps(c, c);
        const __m128 sum = _mm_add_ss(_mm_add_ss(squares, lane(squares, 1)), lane(squares, 2));
        return _mm_cvtss_f32(_mm_sqrt_ss(sum));
    }

    // The MAC flags (low 16 bits) and the status register's Z, S, U, O (bits 16-19) of an FMAC
    // result, from its exact value in double precision as the engine works them out. Kind: 0
    // ADD, 1 SUB, 2 MUL, 3 MADD, 4 MSUB, 5 OPMSUB, 6 OPMULA (w +0 for the last two); the
    // operands as read (clamped).
    inline uint32_t fmacFlags(int kind, __m128 a, __m128 b, __m128 acc, uint32_t dest)
    {
        alignas(16) float fa[4], fb[4], fc[4];
        _mm_store_ps(fa, a);
        _mm_store_ps(fb, b);
        _mm_store_ps(fc, acc);
        uint32_t mac = 0, status = 0;
        for (int l = 0; l < 4; ++l)
        {
            if (!(dest & (8u >> l)))
                continue;
            const __m128d x = _mm_set_sd(fa[l]), y = _mm_set_sd(fb[l]), z = _mm_set_sd(fc[l]);
            __m128d r;
            switch (kind)
            {
            case 0: r = _mm_add_sd(x, y); break;
            case 1: r = _mm_sub_sd(x, y); break;
            case 2: case 6: r = _mm_mul_sd(x, y); break;
            case 3: r = _mm_add_sd(z, _mm_mul_sd(x, y)); break;
            default: r = _mm_sub_sd(z, _mm_mul_sd(x, y)); break;
            }
            if (kind >= 5 && l == 3)
                r = _mm_setzero_pd();
            const double value = _mm_cvtsd_f64(r), magnitude = std::fabs(value);
            const bool sign = (_mm_movemask_pd(r) & 1) != 0;
            const bool under = magnitude != 0.0 && magnitude < 1.1754943508222875e-38;
            const bool zero = magnitude == 0.0 || under;
            const bool over = magnitude > 3.4028234663852886e38;
            const uint32_t bit = 1u << (3 - l);
            mac |= (zero ? bit : 0u) | (sign ? bit << 4 : 0u) | (under ? bit << 8 : 0u) | (over ? bit << 12 : 0u);
            status |= (zero ? 1u : 0u) | (sign ? 2u : 0u) | (under ? 4u : 0u) | (over ? 8u : 0u);
        }
        return (status << 16) | mac;
    }
}
