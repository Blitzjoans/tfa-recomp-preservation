// A film for the game's own player, made from any other's pictures and sound: a .PSS with MPEG-2 video at 640 lines across and
// one stereo PS2 ADPCM track at 48 kHz, packed as the disc's are (16 KB packs of four packets). Shared by film_to_pss (the PC's
// program, which reads with Windows' Media Foundation) and the Android app (android/setup_android.cpp, with the phone's codecs):
// the reader gives the sound first, all of it, and then the pictures in order; the file is written as it goes, so a long film
// needs no memory for itself.
//
// Problems are thrown (std::runtime_error, in English).
#pragma once

#define ps2_mpeg2 ps2_mpeg2_film // (the runtime has the decoder under its own name)
#include "../../PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Mpeg2Decoder.cpp" // (the code tables, the inverse transform, the check)
#undef ps2_mpeg2

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#if defined(__aarch64__)
#include <arm_neon.h>
#else
#include <emmintrin.h>
#endif

namespace film
{
    using namespace ps2_mpeg2_film;

    constexpr int kWidth = 640, kHeight = 384; // (the game's own films': at 448 lines its player has the sound and no picture)

    [[noreturn]] inline void fail(const char *what) { throw std::runtime_error(what); }

    namespace
    {
    // ---- the codes, by value -------------------------------------------------------------------------------------
    struct Word
    {
        uint32_t bits = 0;
        int length = 0;
    };
    Word wordOf(const char *s)
    {
        Word w;
        for (; *s; ++s)
            w.bits = w.bits << 1 | static_cast<uint32_t>(*s - '0'), ++w.length;
        return w;
    }
    struct Codes
    {
        Word pattern[64], motion[17], dcLuma[12], dcChroma[12], coefficient[32][41], end, escape;
        template <size_t K, size_t N>
        static void fill(Word (&to)[N], const Code (&from)[K])
        {
            for (const Code &c : from)
                if (c.value >= 0 && static_cast<size_t>(c.value) < N)
                    to[c.value] = wordOf(c.bits);
        }
        Codes()
        {
            fill(pattern, kBlockPattern), fill(motion, kMotion), fill(dcLuma, kDcLuma), fill(dcChroma, kDcChroma);
            for (const RunLevel &c : kCoefficients0)
                (c.level == kEnd ? end : c.level == kLong ? escape : coefficient[c.run][c.level]) = wordOf(c.bits);
            for (const RunLevel &c : kCoefficientsBoth)
                coefficient[c.run][c.level] = wordOf(c.bits);
        }
    };
    const Codes kCodes;

    struct Writer
    {
        std::vector<uint8_t> bytes;
        uint64_t cache = 0;
        int have = 0;
        void put(uint32_t v, int n)
        {
            cache = cache << n | (n < 32 ? v & ((1u << n) - 1u) : v);
            for (have += n; have >= 8; have -= 8)
                bytes.push_back(static_cast<uint8_t>(cache >> (have - 8)));
        }
        void put(const Word &w) { put(w.bits, w.length); }
        void align()
        {
            if (have)
                put(0u, 8 - have);
        }
        void start(uint8_t code)
        {
            align();
            put(0x000001u, 24), put(code, 8);
        }
    };

    // ---- the video encoder: an intra picture every half second, predicted ones between -------------------------------
    constexpr int kPrecision = 2; // (10 bits of DC, as the game's films)

    // f(0) .. f(n - 1), shared between a few threads.
    template <typename F>
    void inParallel(int n, const F &f)
    {
        static const int cores = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 2, 1, 8);
        std::atomic<int> next{0};
        const auto work = [&] {
            for (int i; (i = next.fetch_add(1)) < n;)
                f(i);
        };
        std::vector<std::thread> more;
        for (int i = 1; i < std::min(cores, n); ++i)
            more.emplace_back(work);
        work();
        for (std::thread &t : more)
            t.join();
    }

    struct Encoder
    {
        std::vector<Writer> slices;
        int width, height, mbWide, mbHigh, fpsCode, fps;
        double bitsPerSecond;
        std::vector<uint8_t> rec, ref; // (Y, then Cb and Cr at half size)
        std::vector<std::pair<int, int>> motion, lastMotion;
        Writer out;
        int inGroup = 0, groupLength, count = 0;
        double owed = 0.0; // (bits spent past the even pace)
        double scaleUsed = 0.0;
        float basis[8][8];

        Encoder(int w, int h, int rate, double mbps)
            : width(w), height(h), mbWide(w / 16), mbHigh(h / 16), fpsCode(rate == 25 ? 3 : 5), fps(rate), bitsPerSecond(mbps * 1e6), groupLength(rate / 2)
        {
            rec.assign(static_cast<size_t>(w) * h * 3 / 2, 0u), ref = rec;
            motion.assign(static_cast<size_t>(mbWide) * mbHigh, {0, 0}), lastMotion = motion;
            for (int u = 0; u < 8; ++u)
                for (int x = 0; x < 8; ++x)
                    basis[u][x] = static_cast<float>((u ? 0.5 : std::sqrt(0.125)) * std::cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0));
        }

        uint8_t *planeOf(std::vector<uint8_t> &f, int k) const { return f.data() + (k ? static_cast<size_t>(width) * height * (3 + k) / 4 : 0); }

        void forward(const int16_t in[64], float to[64]) const
        {
            float t[64];
            for (int y = 0; y < 8; ++y)
                for (int u = 0; u < 8; ++u)
                {
                    float s = 0.0f;
                    for (int x = 0; x < 8; ++x)
                        s += basis[u][x] * in[8 * y + x];
                    t[8 * y + u] = s;
                }
            for (int v = 0; v < 8; ++v)
                for (int u = 0; u < 8; ++u)
                {
                    float s = 0.0f;
                    for (int y = 0; y < 8; ++y)
                        s += basis[v][y] * t[8 * y + u];
                    to[8 * v + u] = s;
                }
        }

        // The levels of a block; true when any is left.
        static bool quantize(const float f[64], bool intra, int scale, int level[64])
        {
            bool any = false;
            for (int i = 0; i < 64; ++i)
            {
                if (intra && i == 0)
                {
                    level[0] = std::clamp(static_cast<int>(std::lround(f[0] / static_cast<float>(8 >> kPrecision))), 0, 1023);
                    continue;
                }
                const float a = std::fabs(f[i]) * (intra ? 16.0f / static_cast<float>(kIntraMatrix[i] * scale) : 1.0f / static_cast<float>(scale));
                const int q = std::min(static_cast<int>(a + (intra ? 0.375f : 0.1f)), 2047);
                level[i] = f[i] < 0.0f ? -q : q;
                any = any || q;
            }
            return any;
        }

        // The decoder's side of it: the levels back to a block, onto the picture.
        static void restore(const int level[64], bool intra, int scale, uint8_t *to, ptrdiff_t stride)
        {
            int16_t b[64];
            int sum = 0;
            for (int i = 0; i < 64; ++i)
            {
                int v = 0;
                if (intra && i == 0)
                    v = level[0] * (8 >> kPrecision);
                else if (level[i])
                {
                    const int a = std::abs(level[i]);
                    v = intra ? (2 * a * kIntraMatrix[i] * scale) / 32 : ((2 * a + 1) * 16 * scale) / 32;
                    v = level[i] < 0 ? -std::min(v, 2048) : std::min(v, 2047);
                }
                sum += v;
                b[i] = static_cast<int16_t>(v);
            }
            if (!(sum & 1))
                b[63] = static_cast<int16_t>(b[63] ^ 1);
            inverse(b, to, stride, !intra);
        }

        static void writeCoefficients(Writer &out, const int level[64], bool intra)
        {
            int run = 0;
            bool first = !intra;
            for (int i = intra ? 1 : 0; i < 64; ++i)
            {
                const int v = level[kZigzag[i]];
                if (!v)
                {
                    ++run;
                    continue;
                }
                const int a = std::abs(v);
                if (first && run == 0 && a == 1)
                    out.put(1u, 1), out.put(v < 0, 1);
                else if (run < 32 && a <= 40 && kCodes.coefficient[run][a].length)
                    out.put(kCodes.coefficient[run][a]), out.put(v < 0, 1);
                else
                    out.put(kCodes.escape), out.put(static_cast<uint32_t>(run), 6), out.put(static_cast<uint32_t>(v) & 0xFFFu, 12);
                first = false;
                run = 0;
            }
            out.put(kCodes.end);
        }

        static int sad(const uint8_t *a, ptrdiff_t as, const uint8_t *b, ptrdiff_t bs)
        {
#if defined(__aarch64__)
            uint32x4_t s = vdupq_n_u32(0);
            for (int y = 0; y < 16; ++y, a += as, b += bs)
                s = vpadalq_u16(s, vpaddlq_u8(vabdq_u8(vld1q_u8(a), vld1q_u8(b))));
            return static_cast<int>(vaddvq_u32(s));
#else
            __m128i s = _mm_setzero_si128();
            for (int y = 0; y < 16; ++y, a += as, b += bs)
                s = _mm_add_epi64(s, _mm_sad_epu8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(a)), _mm_loadu_si128(reinterpret_cast<const __m128i *>(b))));
            return _mm_cvtsi128_si32(s) + _mm_cvtsi128_si32(_mm_srli_si128(s, 8));
#endif
        }

        // The best motion of a macroblock, in half samples, and its difference.
        int search(const uint8_t *src, int mx, int my, int &bestX, int &bestY)
        {
            const uint8_t *cur = src + static_cast<ptrdiff_t>(my) * 16 * width + mx * 16;
            const uint8_t *r = ref.data();
            const int x0 = mx * 16, y0 = my * 16;
            const auto inside = [&](int x, int y) { return x >= -30 && x <= 30 && y >= -30 && y <= 30 && x0 + x >= 0 && y0 + y >= 0 && x0 + x + 16 <= width && y0 + y + 16 <= height; };
            const auto cost = [&](int x, int y) { return sad(cur, width, r + static_cast<ptrdiff_t>(y0 + y) * width + x0 + x, width); };
            const size_t at = static_cast<size_t>(my) * mbWide + mx;
            int bx = 0, by = 0, best = cost(0, 0) - 64; // (staying put is the cheapest to say)
            const auto offer = [&](std::pair<int, int> m) {
                const int x = m.first / 2, y = m.second / 2;
                if (!inside(x, y))
                    return;
                const int c = cost(x, y);
                if (c < best)
                    best = c, bx = x, by = y;
            };
            if (mx)
                offer(motion[at - 1]);
            offer(lastMotion[at]); // (the rows around it are being made by other threads: theirs of the picture before)
            if (my)
                offer(lastMotion[at - mbWide]);
            if (my + 1 < mbHigh)
                offer(lastMotion[at + mbWide]);
            if (best > 1200)
                for (int step = 16; step >= 4; step /= 2) // (wide first, when nothing near does)
                {
                    const int cx = bx, cy = by;
                    for (int j = -1; j <= 1; ++j)
                        for (int i = -1; i <= 1; ++i)
                            if (i || j)
                                offer({(cx + i * step) * 2, (cy + j * step) * 2});
                }
            for (int step = 2; step >= 1; --step)
                for (int turns = 0; turns < 16; ++turns)
                {
                    const int cx = bx, cy = by;
                    for (const auto &d : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
                        offer({(cx + d.first * step) * 2, (cy + d.second * step) * 2});
                    if (cx == bx && cy == by)
                        break;
                }
            bestX = bx * 2, bestY = by * 2;
            uint8_t half[256];
            const int hx = bestX, hy = bestY;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i)
                {
                    const int vx = hx + i, vy = hy + j;
                    if ((!i && !j) || x0 * 2 + vx < 0 || y0 * 2 + vy < 0 || x0 * 2 + vx > (width - 16) * 2 || y0 * 2 + vy > (height - 16) * 2)
                        continue;
                    predict<false>(half, 16, r + static_cast<ptrdiff_t>(y0 + (vy >> 1)) * width + x0 + (vx >> 1), width, 16, 16, vx & 1, vy & 1);
                    const int c = sad(cur, width, half, 16);
                    if (c < best)
                        best = c, bestX = vx, bestY = vy;
                }
            return best;
        }

        static void writeMotion(Writer &out, int delta)
        {
            constexpr int kSize = 2, f = 1 << kSize, range = 32 * f; // (f_code 3: 32 samples either way)
            if (delta >= range / 2)
                delta -= range;
            else if (delta < -range / 2)
                delta += range;
            if (!delta)
            {
                out.put(kCodes.motion[0]);
                return;
            }
            const int a = std::abs(delta) - 1;
            out.put(kCodes.motion[a / f + 1]), out.put(delta < 0, 1), out.put(static_cast<uint32_t>(a % f), kSize);
        }

        // One picture (planar 4:2:0); returns where it starts in the stream.
        size_t encode(const std::vector<uint8_t> &picture)
        {
            const bool intraPicture = inGroup == 0;
            // The pace: finer while there are bits to spare, coarser when past it; a second and a half of slack.
            const double second = bitsPerSecond;
            owed = std::max(owed, -1.5 * second);
            const int scaleCode = std::clamp(static_cast<int>(std::lround(3.0 * std::exp(2.3 * owed / second))), 1, 31);
            const int scale = scaleCode * 2;
            scaleUsed += scale;
            std::swap(rec, ref);
            std::swap(motion, lastMotion);

            out.align();
            const size_t begin = out.bytes.size();
            if (intraPicture)
            {
                const uint32_t rate = static_cast<uint32_t>(std::lround(15000000.0 / 400.0));
                out.start(0xB3u);
                out.put(static_cast<uint32_t>(width), 12), out.put(static_cast<uint32_t>(height), 12), out.put(2u, 4), out.put(static_cast<uint32_t>(fpsCode), 4);
                out.put(rate, 18), out.put(1u, 1), out.put(112u, 10), out.put(0u, 3);
                out.start(0xB5u);
                out.put(0x148A0001u, 32), out.put(0u, 16);
                out.start(0xB8u);
                const int s = count / fps;
                out.put(0u, 1), out.put(static_cast<uint32_t>(s / 3600), 5), out.put(static_cast<uint32_t>(s / 60 % 60), 6), out.put(1u, 1), out.put(static_cast<uint32_t>(s % 60), 6);
                out.put(static_cast<uint32_t>(count % fps), 6), out.put(1u, 1), out.put(0u, 1); // (closed)
            }
            out.start(0x00u);
            out.put(static_cast<uint32_t>(inGroup), 10), out.put(intraPicture ? 1u : 2u, 3), out.put(0xFFFFu, 16);
            if (!intraPicture)
                out.put(0u, 1), out.put(7u, 3);
            out.put(0u, 1);
            out.start(0xB5u);
            out.put(8u, 4), out.put(intraPicture ? 0xFFu : 0x33u, 8), out.put(0xFFu, 8), out.put(kPrecision, 2), out.put(3u, 2);
            // (top first no, frame prediction and transform, no concealment, linear scale, table 0, zigzag, no repeat, 4:2:0 progressive)
            out.put(0u, 1), out.put(1u, 1), out.put(0u, 1), out.put(0u, 1), out.put(0u, 1), out.put(0u, 1), out.put(0u, 1), out.put(1u, 1), out.put(1u, 1), out.put(0u, 1);

            // (a slice a row, each on its own: the processor's cores take them)
            slices.resize(static_cast<size_t>(mbHigh));
            inParallel(mbHigh, [&](int my) {
                Writer &out = slices[static_cast<size_t>(my)];
                out.bytes.clear();
                out.start(static_cast<uint8_t>(my + 1));
                out.put(static_cast<uint32_t>(scaleCode), 5), out.put(0u, 1);
                int dc[3] = {512, 512, 512}, pmvX = 0, pmvY = 0, skipped = 0;
                for (int mx = 0; mx < mbWide; ++mx)
                {
                    const size_t at = static_cast<size_t>(my) * mbWide + mx;
                    const uint8_t *cur = picture.data() + static_cast<ptrdiff_t>(my) * 16 * width + mx * 16;
                    int vx = 0, vy = 0;
                    bool intra = intraPicture;
                    if (!intraPicture)
                    {
                        const int difference = search(picture.data(), mx, my, vx, vy);
                        int mean = 0, spread = 0;
                        for (int y = 0; y < 16; ++y)
                            for (int x = 0; x < 16; ++x)
                                mean += cur[y * width + x];
                        mean = (mean + 128) >> 8;
                        for (int y = 0; y < 16; ++y)
                            for (int x = 0; x < 16; ++x)
                                spread += std::abs(cur[y * width + x] - mean);
                        intra = difference > spread + 512;
                    }
                    if (intra)
                        vx = vy = 0;
                    motion[at] = {vx, vy};

                    int level[6][64];
                    int pattern = 0;
                    if (!intra)
                        for (int k = 0; k < 3; ++k)
                        {
                            const int n = k ? 8 : 16, px = k ? vx / 2 : vx, py = k ? vy / 2 : vy;
                            const ptrdiff_t s = k ? width / 2 : width;
                            predict<false>(planeOf(rec, k) + static_cast<ptrdiff_t>(my) * n * s + mx * n, s,
                                           planeOf(ref, k) + static_cast<ptrdiff_t>(my * n + (py >> 1)) * s + mx * n + (px >> 1), s, n, n, px & 1, py & 1);
                        }
                    for (int b = 0; b < 6; ++b)
                    {
                        const int k = b < 4 ? 0 : b - 3;
                        const ptrdiff_t s = k ? width / 2 : width;
                        const ptrdiff_t place = k ? static_cast<ptrdiff_t>(my) * 8 * s + mx * 8 : static_cast<ptrdiff_t>(my * 16 + (b >> 1) * 8) * s + mx * 16 + (b & 1) * 8;
                        const uint8_t *from = picture.data() + (k ? static_cast<size_t>(width) * height * (3 + k) / 4 : 0) + place;
                        uint8_t *to = planeOf(rec, k) + place;
                        int16_t in[64];
                        for (int y = 0; y < 8; ++y)
                            for (int x = 0; x < 8; ++x)
                                in[8 * y + x] = static_cast<int16_t>(from[y * s + x] - (intra ? 0 : to[y * s + x]));
                        float f[64];
                        forward(in, f);
                        if (quantize(f, intra, scale, level[b]) || intra)
                            pattern |= 32 >> b, restore(level[b], intra, scale, to, s);
                    }

                    if (!intra && !pattern && !vx && !vy && mx > 0 && mx + 1 < mbWide)
                    {
                        ++skipped;
                        pmvX = pmvY = 0;
                        dc[0] = dc[1] = dc[2] = 512;
                        continue;
                    }
                    int step = skipped + 1;
                    for (; step > 33; step -= 33)
                        out.put(wordOf("00000001000"));
                    for (const Code &c : kAddressIncrement)
                        if (c.value == step)
                            out.put(wordOf(c.bits));
                    skipped = 0;
                    if (intra)
                    {
                        if (intraPicture)
                            out.put(1u, 1);
                        else
                            out.put(wordOf("00011"));
                        pmvX = pmvY = 0;
                    }
                    else
                    {
                        const bool moves = vx || vy || !pattern;
                        out.put(wordOf(moves ? (pattern ? "1" : "001") : "01"));
                        if (moves)
                            writeMotion(out, vx - pmvX), writeMotion(out, vy - pmvY), pmvX = vx, pmvY = vy;
                        else
                            pmvX = pmvY = 0;
                        if (pattern)
                            out.put(kCodes.pattern[pattern]);
                        dc[0] = dc[1] = dc[2] = 512;
                    }
                    for (int b = 0; b < 6; ++b)
                    {
                        if (!(pattern & 32 >> b))
                            continue;
                        if (intra)
                        {
                            const int k = b < 4 ? 0 : b - 3, d = level[b][0] - dc[k];
                            dc[k] = level[b][0];
                            int size = 0;
                            while (std::abs(d) >> size)
                                ++size;
                            out.put(k ? kCodes.dcChroma[size] : kCodes.dcLuma[size]);
                            if (size)
                                out.put(static_cast<uint32_t>(d < 0 ? d + (1 << size) - 1 : d), size);
                        }
                        writeCoefficients(out, level[b], intra);
                    }
                }
                out.align();
            });
            for (const Writer &w : slices)
                out.bytes.insert(out.bytes.end(), w.bytes.begin(), w.bytes.end());
            owed += static_cast<double>(out.bytes.size() - begin) * 8.0 - bitsPerSecond / fps;
            ++count;
            inGroup = (inGroup + 1) % groupLength;
            return begin;
        }
    };

    // ---- PS2 ADPCM: blocks of 28 samples in 16 bytes -----------------------------------------------------------------
    struct Adpcm
    {
        double old1 = 0.0, old2 = 0.0;
        void block(const int16_t in[28], uint8_t to[16])
        {
            static constexpr double k1[5] = {0.0, 60.0 / 64, 115.0 / 64, 98.0 / 64, 122.0 / 64}, k2[5] = {0.0, 0.0, -52.0 / 64, -55.0 / 64, -60.0 / 64};
            double bestError = 1e300, b1 = 0.0, b2 = 0.0;
            for (int filter = 0; filter < 5; ++filter)
            {
                double peak = 0.0, p1 = old1, p2 = old2;
                for (int i = 0; i < 28; ++i)
                {
                    peak = std::max(peak, std::fabs(in[i] - p1 * k1[filter] - p2 * k2[filter]));
                    p2 = p1, p1 = in[i];
                }
                int shift = 12;
                while (shift > 0 && peak > 7.5 * (4096 >> shift))
                    --shift;
                for (int tryShift = shift; tryShift >= std::max(shift - 1, 0); --tryShift)
                {
                    const double unit = 4096 >> tryShift;
                    double s1 = old1, s2 = old2, error = 0.0;
                    uint8_t b[16] = {static_cast<uint8_t>(tryShift | filter << 4), 0u};
                    for (int i = 0; i < 28; ++i)
                    {
                        const double guess = s1 * k1[filter] + s2 * k2[filter];
                        const int q = std::clamp(static_cast<int>(std::lround((in[i] - guess) / unit)), -8, 7);
                        const double v = std::clamp(guess + q * unit, -32768.0, 32767.0);
                        error += (v - in[i]) * (v - in[i]);
                        s2 = s1, s1 = v;
                        b[2 + i / 2] = static_cast<uint8_t>(b[2 + i / 2] | (q & 15) << (i & 1 ? 4 : 0));
                    }
                    if (error < bestError)
                        bestError = error, b1 = s1, b2 = s2, std::memcpy(to, b, 16);
                }
            }
            old1 = b1, old2 = b2;
        }
    };


    // The sound, given in any rate as stereo pairs, made into the track's data as it comes.
    struct Sound
    {
        std::vector<uint8_t> data; // (32 bytes of each side in turn)

        void begin(int inRate)
        {
            rate = inRate, ratio = inRate / 48000.0, cut = std::min(1.0, 48000.0 / inRate) * 0.97;
        }
        void add(const float *stereo, size_t frames)
        {
            in.insert(in.end(), stereo, stereo + frames * 2);
            have += frames;
            run(false);
        }
        void end() { run(true); }
        double seconds() const { return static_cast<double>(have) / std::max(rate, 1); }
        // Silence up to so many pairs of blocks (a film whose pictures outlast its sound).
        void upTo(size_t pairs)
        {
            while (data.size() / 64 < pairs)
                put(0, 0);
        }

    private:
        int rate = 48000;
        double ratio = 1.0, cut = 0.97;
        std::vector<float> in;
        size_t first = 0, have = 0, made = 0; // (in's first pair, all given, the ones made at 48 kHz)
        int16_t held[2][56];
        int holds = 0;
        Adpcm side[2];

        void put(int16_t l, int16_t r)
        {
            held[0][holds] = l, held[1][holds] = r;
            if (++holds < 56)
                return;
            holds = 0;
            const size_t at = data.size();
            data.resize(at + 64);
            for (int c = 0; c < 2; ++c)
                for (int b = 0; b < 2; ++b)
                    side[c].block(held[c] + b * 28, data.data() + at + c * 32 + b * 16);
        }

        void run(bool last)
        {
            const size_t want = static_cast<size_t>(static_cast<double>(have) * 48000.0 / rate);
            for (; made < want; ++made)
            {
                const double at = static_cast<double>(made) * ratio;
                const long long n = static_cast<long long>(at);
                if (!last && n + 25 > static_cast<long long>(have))
                    break;
                double s[2] = {0.0, 0.0};
                if (rate == 48000)
                    s[0] = in[(made - first) * 2], s[1] = in[(made - first) * 2 + 1];
                else
                    for (int k = -23; k <= 24; ++k)
                    {
                        const long long j = n + k;
                        if (j < 0 || j >= static_cast<long long>(have))
                            continue;
                        const double x = at - static_cast<double>(j), a = 3.14159265358979323846 * x * cut;
                        const double w = (std::fabs(a) < 1e-9 ? 1.0 : std::sin(a) / a) * cut * (0.5 + 0.5 * std::cos(3.14159265358979323846 * x / 24.5));
                        s[0] += w * in[(static_cast<size_t>(j) - first) * 2], s[1] += w * in[(static_cast<size_t>(j) - first) * 2 + 1];
                    }
                const auto word = [](double v) { return static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(v * 32767.0)), -32768, 32767)); };
                put(word(s[0]), word(s[1]));
            }
            // (what no sample to come needs any more)
            const long long oldest = static_cast<long long>(static_cast<double>(made) * ratio) - 24;
            if (oldest > static_cast<long long>(first) + 65536)
            {
                const size_t drop = std::min(static_cast<size_t>(oldest), have) - first;
                in.erase(in.begin(), in.begin() + static_cast<ptrdiff_t>(drop * 2));
                first += drop;
            }
        }
    };

    // ---- the packs, written as there is enough for them --------------------------------------------------------------
    void putTime(uint8_t *to, int mark, int64_t t)
    {
        to[0] = static_cast<uint8_t>(mark << 4 | (t >> 30 & 7) << 1 | 1);
        to[1] = static_cast<uint8_t>(t >> 22), to[2] = static_cast<uint8_t>((t >> 15 & 127) << 1 | 1);
        to[3] = static_cast<uint8_t>(t >> 7), to[4] = static_cast<uint8_t>((t & 127) << 1 | 1);
    }


    struct Packer
    {
        std::FILE *file = nullptr;
        int fps = 30;
        Sound *sound = nullptr;
        std::vector<uint8_t> video;    // (the video still to be packed, from byte `gone` of it)
        std::vector<uint64_t> pictures; // (where each picture starts, from picture `gonePictures`)
        uint64_t gone = 0, v = 0, s = 0, next = 0, gonePictures = 0, written = 0;
        long long sizeAt = -1; // (the sound's length in its header, known at the end)

        uint64_t soundSize = ~0ull; // (the track's, header and all, once the film's length is known)

        void add(const std::vector<uint8_t> &bytes)
        {
            pictures.push_back(gone + video.size());
            video.insert(video.end(), bytes.begin(), bytes.end());
            // (a second kept back: a pack looks at the pictures ahead, and the sound never passes the film's end)
            while (pictures.size() + gonePictures > next + static_cast<uint64_t>(fps) && v + 65536 < gone + video.size())
                pack();
        }
        void finish(const std::vector<uint8_t> &tail, uint64_t count)
        {
            video.insert(video.end(), tail.begin(), tail.end());
            const size_t pairs = (static_cast<size_t>(static_cast<double>(count) / fps * 48000.0) + 55) / 56;
            sound->upTo(pairs);
            soundSize = 40 + static_cast<uint64_t>(pairs) * 64;
            while (v < gone + video.size() || s < soundSize)
                pack();
            const uint8_t end[4] = {0, 0, 1, 0xB9};
            write(end, 4);
            if (sizeAt >= 0)
            {
                const uint32_t size = static_cast<uint32_t>(pairs * 64);
                if (std::fseek(file, static_cast<long>(sizeAt), SEEK_SET) != 0 || std::fwrite(&size, 1, 4, file) != 4)
                    fail("the film cannot be written");
            }
        }

    private:
        void write(const uint8_t *p, size_t n)
        {
            if (std::fwrite(p, 1, n, file) != n)
                fail("the film cannot be written (is the disk full?)");
            written += n;
        }
        // The track's bytes: its header, then the data (silence past what there is).
        void soundBytes(uint8_t *to, uint64_t from, size_t n)
        {
            const uint32_t head[10] = {0x64685353u, 24u, 16u, 48000u, 2u, 32u, ~0u, ~0u, 0x64625353u, 0u};
            const uint64_t end = from + n;
            if (end > 40)
                sound->upTo(static_cast<size_t>((end - 40 + 63) / 64));
            for (size_t i = 0; i < n; ++i, ++from)
                to[i] = from < 40 ? reinterpret_cast<const uint8_t *>(head)[from] : sound->data[static_cast<size_t>(from - 40)];
        }

        void pack()
        {
            const int64_t step = 90000 / fps, first = 4855;
            const uint32_t rate = static_cast<uint32_t>(1600000 / 50);
            const uint64_t videoEnd = gone + video.size(), count = gonePictures + pictures.size();
            const auto startOf = [&](uint64_t i) { return pictures[static_cast<size_t>(i - gonePictures)]; };
            uint8_t p[16384];
            std::memset(p, 0xFF, sizeof(p));
            const bool opens = written == 0;
            const int64_t shownBy = first + static_cast<int64_t>(next) * step, clock = std::max<int64_t>(0, shownBy - 9000);
            const uint8_t head[14] = {0, 0, 1, 0xBA, static_cast<uint8_t>(0x44 | (clock >> 30 & 7) << 3 | (clock >> 28 & 3)), static_cast<uint8_t>(clock >> 20),
                                      static_cast<uint8_t>((clock >> 15 & 31) << 3 | 4 | (clock >> 13 & 3)), static_cast<uint8_t>(clock >> 5),
                                      static_cast<uint8_t>((clock & 31) << 3 | 4), 1, static_cast<uint8_t>(rate >> 14), static_cast<uint8_t>(rate >> 6),
                                      static_cast<uint8_t>((rate & 63) << 2 | 3), 0xF8};
            std::memcpy(p, head, 14);
            size_t at = 14;
            if (opens)
            {
                const uint8_t system[15] = {0, 0, 1, 0xBB, 0, 9, 0x80, 0x6A, 0x3B, 0, 0x21, 0x7F, 0xE0, 0xE7, 6};
                std::memcpy(p + at, system, 15), at += 15;
            }
            for (int slot = 0; slot < 4; ++slot)
            {
                const size_t end = slot == 3 ? 16384 : 14 + static_cast<size_t>(slot + 1) * 4096 + (opens ? 15 : 0);
                const size_t room = end - at;
                uint8_t *q = p + at;
                const int64_t heard = first + static_cast<int64_t>(static_cast<double>(s > 40 ? s - 40 : 0) * 90000.0 / (48000.0 / 28.0 * 32.0));
                size_t used = 0;
                if (s < soundSize && (v >= videoEnd || (v > 0 && heard <= first + static_cast<int64_t>(next) * step + 4500)))
                {
                    const size_t n = static_cast<size_t>(std::min<uint64_t>(room - 23, soundSize - s));
                    used = 23 + n;
                    const uint8_t h[9] = {0, 0, 1, 0xBD, static_cast<uint8_t>((used - 6) >> 8), static_cast<uint8_t>(used - 6), 0x83, 0x80, 10};
                    std::memcpy(q, h, 9), putTime(q + 9, 2, heard);
                    const uint8_t track[4] = {0xFF, 0xA1, 0, 0};
                    std::memcpy(q + 19, track, 4);
                    if (s == 0)
                        sizeAt = static_cast<long long>(written + at + 23 + 36);
                    soundBytes(q + 23, s, n);
                    s += n;
                }
                else if (v < videoEnd)
                {
                    const bool opening = v == 0;
                    const size_t header = opening ? 22 : 19, n = static_cast<size_t>(std::min<uint64_t>(room - header, videoEnd - v));
                    used = header + n;
                    const bool starts = next < count && startOf(next) < v + n;
                    const uint8_t h[9] = {0, 0, 1, 0xE0, static_cast<uint8_t>((used - 6) >> 8), static_cast<uint8_t>(used - 6), 0x83,
                                          static_cast<uint8_t>(opening ? 0xC1 : starts ? 0xC0 : 0), static_cast<uint8_t>(opening ? 13 : 10)};
                    std::memcpy(q, h, 9);
                    if (starts)
                        putTime(q + 9, 3, first + static_cast<int64_t>(next + 1) * step), putTime(q + 14, 1, first + static_cast<int64_t>(next) * step);
                    if (opening)
                        q[19] = 0x1E, q[20] = 0x67, q[21] = 6;
                    std::memcpy(q + header, video.data() + (v - gone), n);
                    v += n;
                    while (next < count && startOf(next) < v)
                        ++next;
                }
                if (room - used >= 6) // (what is left of the slot: a packet of padding)
                {
                    uint8_t *f = q + used;
                    const size_t n = room - used - 6;
                    const uint8_t h[6] = {0, 0, 1, 0xBE, static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n)};
                    std::memcpy(f, h, 6);
                }
                else if (room != used)
                    fail("a packet's end does not fit"); // (cannot be: packets are filled whole or end their stream)
                at = end;
            }
            write(p, sizeof(p));
            if (v - gone > 4u << 20)
            {
                video.erase(video.begin(), video.begin() + static_cast<ptrdiff_t>(v - gone));
                gone = v;
                pictures.erase(pictures.begin(), pictures.begin() + static_cast<ptrdiff_t>(next - gonePictures));
                gonePictures = next;
            }
        }
    };

    // ---- the picture made to the film's size ---------------------------------------------------------------------------
    struct Scaler // (one direction: each sample out from the ones in under it, a cubic widened when it shrinks)
    {
        int count = 0;
        std::vector<int> from;
        std::vector<float> weight;
        void make(int in, int out)
        {
            const double ratio = static_cast<double>(in) / out, wide = std::max(1.0, ratio);
            count = static_cast<int>(std::ceil(wide * 2.0)) * 2 + 1;
            from.assign(static_cast<size_t>(out) * count, 0), weight.assign(static_cast<size_t>(out) * count, 0.0f);
            for (int o = 0; o < out; ++o)
            {
                const double centre = (o + 0.5) * ratio - 0.5;
                const int start = static_cast<int>(std::floor(centre)) - count / 2;
                double sum = 0.0;
                std::vector<double> w(count);
                for (int k = 0; k < count; ++k)
                {
                    const double x = std::fabs((start + k - centre) / wide);
                    w[k] = x < 1.0 ? 1.5 * x * x * x - 2.5 * x * x + 1.0 : x < 2.0 ? -0.5 * x * x * x + 2.5 * x * x - 4.0 * x + 2.0 : 0.0;
                    sum += w[k];
                }
                for (int k = 0; k < count; ++k)
                    from[static_cast<size_t>(o) * count + k] = std::clamp(start + k, 0, in - 1), weight[static_cast<size_t>(o) * count + k] = static_cast<float>(w[k] / sum);
            }
        }
    };

    void scalePlane(int which, const uint8_t *in, ptrdiff_t stride, int step, int inW, int inH, float *out, int outW, int outH) // (which: 0 luma, 1 chroma)
    {
        static Scaler sx[2], sy[2];
        static int key[2][4] = {};
        if (key[which][0] != inW || key[which][1] != inH || key[which][2] != outW || key[which][3] != outH)
        {
            sx[which].make(inW, outW), sy[which].make(inH, outH);
            key[which][0] = inW, key[which][1] = inH, key[which][2] = outW, key[which][3] = outH;
        }
        const Scaler &x = sx[which], &y = sy[which];
        std::vector<float> rows(static_cast<size_t>(outW) * inH);
        inParallel(inH, [&](int r) {
            for (int o = 0; o < outW; ++o)
            {
                float s = 0.0f;
                for (int k = 0; k < x.count; ++k)
                    s += x.weight[static_cast<size_t>(o) * x.count + k] * in[r * stride + static_cast<ptrdiff_t>(x.from[static_cast<size_t>(o) * x.count + k]) * step];
                rows[static_cast<size_t>(r) * outW + o] = s;
            }
        });
        std::fill_n(out, static_cast<size_t>(outW) * outH, 0.0f);
        inParallel(outH, [&](int o) {
            for (int k = 0; k < y.count; ++k)
            {
                const float w = y.weight[static_cast<size_t>(o) * y.count + k];
                const float *r = rows.data() + static_cast<size_t>(y.from[static_cast<size_t>(o) * y.count + k]) * outW;
                if (w != 0.0f)
                    for (int i = 0; i < outW; ++i)
                        out[static_cast<size_t>(o) * outW + i] += w * r[i];
            }
        });
    }


    // A picture of the source: 4:2:0, its chroma in two planes (uvStep 1) or one after the other in one (uvStep 2).
    struct Shot
    {
        const uint8_t *y = nullptr, *u = nullptr, *v = nullptr;
        ptrdiff_t yStride = 0, uvStride = 0;
        int uvStep = 1, width = 0, height = 0;
        double shape = 0.0; // (as shown: width over height)
        bool matrix709 = false;
    };

    // What of a film's pictures is never lit: the black bars a film was made with. seen() with pictures from all over it, then
    // cut(): each picture without them, so that it fills the frame the game gives a film (a wide film, uploaded inside a 4:3 one
    // inside a wide one, is small otherwise).
    struct Bars
    {
        int left = 1 << 30, top = 1 << 30, right = 0, bottom = 0, width = 0, height = 0;

        void seen(const Shot &s)
        {
            width = s.width, height = s.height;
            const auto lit = [&s](int x, int y) { return s.y[y * s.yStride + x] > 34u; };
            for (int y = 0; y < s.height; ++y)
            {
                int n = 0;
                for (int x = 0; x < s.width; ++x)
                    n += lit(x, y);
                if (n * 50 > s.width) // (more than specks)
                    top = std::min(top, y), bottom = std::max(bottom, y + 1);
            }
            for (int x = 0; x < s.width; ++x)
            {
                int n = 0;
                for (int y = 0; y < s.height; ++y)
                    n += lit(x, y);
                if (n * 50 > s.height)
                    left = std::min(left, x), right = std::max(right, x + 1);
            }
        }
        // Worth it from a 25th of the size up; never more than a third at one side (a film that is mostly dark is left alone).
        void cut(Shot &s) const
        {
            if (s.width != width || s.height != height || right <= left || bottom <= top)
                return;
            const auto side = [](int bar, int size) { return bar * 25 > size && bar * 3 < size ? (bar + 2 + 1) & ~1 : 0; }; // (2 more: the bar's soft edge)
            const int l = side(left, width), r = side(width - right, width), a = side(top, height), b = side(height - bottom, height);
            s.shape *= static_cast<double>(width - l - r) / width * height / (height - a - b);
            s.y += a * s.yStride + l;
            s.u += a / 2 * s.uvStride + l / 2 * s.uvStep, s.v += a / 2 * s.uvStride + l / 2 * s.uvStep;
            s.width -= l + r, s.height -= a + b;
        }
    };

    // The picture into the film's: scaled into the frame at its own shape, black around it.
    void compose(const Shot &src, int W, int H, std::vector<uint8_t> &out)
    {
        const double frame = static_cast<double>(W) / H; // (the port shows the game's films with square pixels: 1.667:1)
        int w = W, h = H;
        if (src.shape < frame)
            w = std::clamp(static_cast<int>(std::lround(W * src.shape / frame / 4.0)) * 4, 16, W);
        else
            h = std::clamp(static_cast<int>(std::lround(H * frame / src.shape / 4.0)) * 4, 16, H);
        const int x0 = (W - w) / 4 * 2, y0 = (H - h) / 4 * 2;
        static std::vector<float> Y, U, V;
        Y.resize(static_cast<size_t>(w) * h), U.resize(static_cast<size_t>(w / 2) * (h / 2)), V.resize(U.size());
        scalePlane(0, src.y, src.yStride, 1, src.width, src.height, Y.data(), w, h);
        scalePlane(1, src.u, src.uvStride, src.uvStep, src.width / 2, src.height / 2, U.data(), w / 2, h / 2);
        scalePlane(1, src.v, src.uvStride, src.uvStep, src.width / 2, src.height / 2, V.data(), w / 2, h / 2);
        const size_t all = static_cast<size_t>(W) * H;
        out.assign(all * 3 / 2, 128u);
        std::fill_n(out.begin(), all, static_cast<uint8_t>(16u));
        const auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 1, 254)); };
        inParallel(h, [&](int y) {
            for (int x = 0; x < w; ++x)
            {
                float v = Y[static_cast<size_t>(y) * w + x];
                if (src.matrix709) // (HD's colour matrix to the console's)
                {
                    const size_t c = static_cast<size_t>(y / 2) * (w / 2) + x / 2;
                    v += 0.101579f * (U[c] - 128.0f) + 0.196076f * (V[c] - 128.0f);
                }
                out[static_cast<size_t>(y0 + y) * W + x0 + x] = byte(v);
            }
        });
        inParallel(h / 2, [&](int y) {
            for (int x = 0; x < w / 2; ++x)
            {
                const size_t c = static_cast<size_t>(y) * (w / 2) + x, to = static_cast<size_t>(y0 / 2 + y) * (W / 2) + x0 / 2 + x;
                float u = U[c] - 128.0f, v = V[c] - 128.0f;
                if (src.matrix709)
                {
                    const float a = u, b = v;
                    u = 0.989854f * a - 0.110653f * b, v = -0.072453f * a + 0.983398f * b;
                }
                out[all + to] = byte(u + 128.0f), out[all + all / 4 + to] = byte(v + 128.0f);
            }
        });
    }

    // The whole of it: sound.begin / add / end, then picture() for each of the source's with its time, then finish().
    struct Maker
    {
        Encoder encoder;
        Sound sound;
        Packer packer;
        std::vector<uint8_t> frame, next;
        double lastAt = 0.0;
        bool have = false;
        void (*seen)(void *, const Encoder &) = nullptr; // (each picture made: the tool's check)
        void *seenBy = nullptr;

        Maker(std::FILE *to, int fps, double mbps) : encoder(kWidth, kHeight, fps, mbps)
        {
            packer.file = to, packer.fps = fps, packer.sound = &sound;
        }
        // The film as it stands gets one more of its own pictures.
        void add()
        {
            encoder.encode(frame);
            packer.add(encoder.out.bytes);
            encoder.out.bytes.clear();
            if (seen)
                seen(seenBy, encoder);
        }
        // Each of the film's pictures is the source's that is on the screen at the middle of its time.
        void picture(const Shot &shot, double at)
        {
            compose(shot, kWidth, kHeight, next);
            if (have)
                until(at);
            frame.swap(next), have = true, lastAt = at;
        }
        void finish(double lastLength)
        {
            if (!have && encoder.count == 0)
                fail("no picture in the film");
            if (have)
                until(lastAt + lastLength, true);
            encoder.out.start(0xB7u);
            encoder.out.align();
            packer.finish(encoder.out.bytes, static_cast<uint64_t>(encoder.count));
            if (seen)
                seen(seenBy, encoder);
        }

    private:
        void until(double at, bool with = false)
        {
            for (;;)
            {
                const double middle = (encoder.count + 0.5) / encoder.fps;
                if (with ? middle > at : middle >= at)
                    return;
                add();
            }
        }
    };
    }
}
