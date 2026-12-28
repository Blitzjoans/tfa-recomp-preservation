// An MP4 (or anything Windows' own Media Foundation reads) made into one of the game's films: a .PSS with MPEG-2 video at
// 640 lines across and one stereo PS2 ADPCM track at 48 kHz, packed as the disc's are (16 KB packs of four packets). The
// making-of film of the main menu (transformers/src/making_of.h) is such a file: FMV/MAKINGOF.PSS plays in every build with
// the game's own player, no FFmpeg and no other program.
//
//   film_to_pss <in.mp4> <out.PSS> [--fps 30|25] [--mbps 6] [--seconds n] [--from s] [--check]
//   film_to_pss --black <seconds> <out.PSS> [...]     a black, silent film
//
// --check: the video read back with the port's own decoder and compared with the encoder's pictures, to the last bit.
// Built by build.ps1 beside it (the Visual Studio command line; nothing is downloaded).

#include "../../PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Mpeg2Decoder.cpp" // (the code tables, the inverse transform, the check; before windows.h, whose near and far it names)

#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <emmintrin.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>

using namespace ps2_mpeg2;

namespace
{
    [[noreturn]] void fail(const char *what, HRESULT h = 0)
    {
        std::fprintf(stderr, "film_to_pss: %s", what);
        if (h)
            std::fprintf(stderr, " (%08lx)", static_cast<unsigned long>(h));
        std::fprintf(stderr, "\n");
        std::exit(1);
    }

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

    struct Encoder
    {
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

        void writeCoefficients(const int level[64], bool intra)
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
            __m128i s = _mm_setzero_si128();
            for (int y = 0; y < 16; ++y, a += as, b += bs)
                s = _mm_add_epi64(s, _mm_sad_epu8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(a)), _mm_loadu_si128(reinterpret_cast<const __m128i *>(b))));
            return _mm_cvtsi128_si32(s) + _mm_cvtsi128_si32(_mm_srli_si128(s, 8));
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
            if (my)
                offer(motion[at - mbWide]), offer(motion[at - mbWide + (mx + 1 < mbWide ? 1 : 0)]);
            offer(lastMotion[at]);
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

        void writeMotion(int delta)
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

            for (int my = 0; my < mbHigh; ++my)
            {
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
                            writeMotion(vx - pmvX), writeMotion(vy - pmvY), pmvX = vx, pmvY = vy;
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
                        writeCoefficients(level[b], intra);
                    }
                }
            }
            out.align();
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

    std::vector<uint8_t> soundTrack(const std::vector<int16_t> &stereo)
    {
        const size_t samples = stereo.size() / 2, pairs = (samples + 55) / 56; // (32 bytes of each side in turn)
        std::vector<uint8_t> t(40 + pairs * 64);
        const uint32_t head[10] = {0x64685353u, 24u, 16u, 48000u, 2u, 32u, ~0u, ~0u, 0x64625353u, static_cast<uint32_t>(pairs * 64)};
        std::memcpy(t.data(), head, 40);
        Adpcm side[2];
        for (size_t p = 0; p < pairs; ++p)
            for (int c = 0; c < 2; ++c)
                for (int b = 0; b < 2; ++b)
                {
                    int16_t in[28];
                    for (int i = 0; i < 28; ++i)
                    {
                        const size_t at = p * 56 + b * 28 + i;
                        in[i] = at < samples ? stereo[at * 2 + c] : 0;
                    }
                    side[c].block(in, t.data() + 40 + p * 64 + c * 32 + b * 16);
                }
        return t;
    }

    // ---- the packs ---------------------------------------------------------------------------------------------------
    void putTime(uint8_t *to, int mark, int64_t t)
    {
        to[0] = static_cast<uint8_t>(mark << 4 | (t >> 30 & 7) << 1 | 1);
        to[1] = static_cast<uint8_t>(t >> 22), to[2] = static_cast<uint8_t>((t >> 15 & 127) << 1 | 1);
        to[3] = static_cast<uint8_t>(t >> 7), to[4] = static_cast<uint8_t>((t & 127) << 1 | 1);
    }

    std::vector<uint8_t> pack(const std::vector<uint8_t> &video, const std::vector<size_t> &pictures, const std::vector<uint8_t> &sound, int fps)
    {
        std::vector<uint8_t> file;
        file.reserve(video.size() + sound.size() + video.size() / 64 + 65536);
        const int64_t step = 90000 / fps, first = 4855;
        size_t v = 0, s = 0, next = 0; // (next: the first picture that starts at v or after)
        const uint32_t rate = static_cast<uint32_t>(1600000 / 50);
        while (v < video.size() || s < sound.size())
        {
            const size_t base = file.size();
            file.resize(base + 16384, 0xFFu);
            uint8_t *p = file.data() + base;
            const int64_t shownBy = first + static_cast<int64_t>(next) * step, clock = std::max<int64_t>(0, shownBy - 9000);
            const uint8_t head[14] = {0, 0, 1, 0xBA, static_cast<uint8_t>(0x44 | (clock >> 30 & 7) << 3 | (clock >> 28 & 3)), static_cast<uint8_t>(clock >> 20),
                                      static_cast<uint8_t>((clock >> 15 & 31) << 3 | 4 | (clock >> 13 & 3)), static_cast<uint8_t>(clock >> 5),
                                      static_cast<uint8_t>((clock & 31) << 3 | 4), 1, static_cast<uint8_t>(rate >> 14), static_cast<uint8_t>(rate >> 6),
                                      static_cast<uint8_t>((rate & 63) << 2 | 3), 0xF8};
            std::memcpy(p, head, 14);
            size_t at = 14;
            if (base == 0)
            {
                const uint8_t system[15] = {0, 0, 1, 0xBB, 0, 9, 0x80, 0x6A, 0x3B, 0, 0x21, 0x7F, 0xE0, 0xE7, 6};
                std::memcpy(p + at, system, 15), at += 15;
            }
            for (int slot = 0; slot < 4; ++slot)
            {
                const size_t end = slot == 3 ? 16384 : 14 + static_cast<size_t>(slot + 1) * 4096 + (base == 0 ? 15 : 0);
                const size_t room = end - at;
                uint8_t *q = p + at;
                const int64_t heard = first + static_cast<int64_t>(static_cast<double>(s > 40 ? s - 40 : 0) * 90000.0 / (48000.0 / 28.0 * 32.0));
                size_t used = 0;
                if (s < sound.size() && (v >= video.size() || (v > 0 && heard <= first + static_cast<int64_t>(next) * step + 4500)))
                {
                    const size_t n = std::min(room - 23, sound.size() - s);
                    used = 23 + n;
                    const uint8_t h[9] = {0, 0, 1, 0xBD, static_cast<uint8_t>((used - 6) >> 8), static_cast<uint8_t>(used - 6), 0x83, 0x80, 10};
                    std::memcpy(q, h, 9), putTime(q + 9, 2, heard);
                    const uint8_t track[4] = {0xFF, 0xA1, 0, 0};
                    std::memcpy(q + 19, track, 4), std::memcpy(q + 23, sound.data() + s, n);
                    s += n;
                }
                else if (v < video.size())
                {
                    const bool opening = v == 0;
                    const size_t header = opening ? 22 : 19, n = std::min(room - header, video.size() - v);
                    used = header + n;
                    const bool starts = next < pictures.size() && pictures[next] < v + n;
                    const uint8_t h[9] = {0, 0, 1, 0xE0, static_cast<uint8_t>((used - 6) >> 8), static_cast<uint8_t>(used - 6), 0x83,
                                          static_cast<uint8_t>(opening ? 0xC1 : starts ? 0xC0 : 0), static_cast<uint8_t>(opening ? 13 : 10)};
                    std::memcpy(q, h, 9);
                    if (starts)
                        putTime(q + 9, 3, first + static_cast<int64_t>(next + 1) * step), putTime(q + 14, 1, first + static_cast<int64_t>(next) * step);
                    if (opening)
                        q[19] = 0x1E, q[20] = 0x67, q[21] = 6;
                    std::memcpy(q + header, video.data() + v, n);
                    v += n;
                    while (next < pictures.size() && pictures[next] < v)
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
        }
        const uint8_t end[4] = {0, 0, 1, 0xB9};
        file.insert(file.end(), end, end + 4);
        return file;
    }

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

    void scalePlane(const uint8_t *in, ptrdiff_t stride, int step, int inW, int inH, float *out, int outW, int outH)
    {
        static Scaler sx[2], sy[2];
        static int key[2][4] = {};
        const int which = step == 1 ? 0 : 1; // (luma, chroma)
        if (key[which][0] != inW || key[which][1] != inH || key[which][2] != outW || key[which][3] != outH)
        {
            sx[which].make(inW, outW), sy[which].make(inH, outH);
            key[which][0] = inW, key[which][1] = inH, key[which][2] = outW, key[which][3] = outH;
        }
        const Scaler &x = sx[which], &y = sy[which];
        std::vector<float> rows(static_cast<size_t>(outW) * inH);
        for (int r = 0; r < inH; ++r)
            for (int o = 0; o < outW; ++o)
            {
                float s = 0.0f;
                for (int k = 0; k < x.count; ++k)
                    s += x.weight[static_cast<size_t>(o) * x.count + k] * in[r * stride + static_cast<ptrdiff_t>(x.from[static_cast<size_t>(o) * x.count + k]) * step];
                rows[static_cast<size_t>(r) * outW + o] = s;
            }
        std::fill_n(out, static_cast<size_t>(outW) * outH, 0.0f);
        for (int o = 0; o < outH; ++o)
            for (int k = 0; k < y.count; ++k)
            {
                const float w = y.weight[static_cast<size_t>(o) * y.count + k];
                const float *r = rows.data() + static_cast<size_t>(y.from[static_cast<size_t>(o) * y.count + k]) * outW;
                if (w != 0.0f)
                    for (int i = 0; i < outW; ++i)
                        out[static_cast<size_t>(o) * outW + i] += w * r[i];
            }
    }

    template <typename T>
    struct Com
    {
        T *p = nullptr;
        ~Com()
        {
            if (p)
                p->Release();
        }
        T *operator->() const { return p; }
        T **put()
        {
            if (p)
                p->Release();
            p = nullptr;
            return &p;
        }
    };

    struct Source
    {
        Com<IMFSourceReader> reader;
        int width = 0, height = 0, shownWidth = 0, shownHeight = 0, stride = 0;
        double shape = 0.0; // (as shown: width over height)
        bool matrix709 = false, yuy2 = false;
        int rate = 0, channels = 0;
        double fps = 0.0;

        void format()
        {
            Com<IMFMediaType> t;
            HRESULT h = reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), t.put());
            if (FAILED(h))
                fail("the video's format", h);
            UINT32 w = 0, hh = 0, n = 1, d = 1, m = 0, s = 0;
            MFGetAttributeSize(t.p, MF_MT_FRAME_SIZE, &w, &hh);
            width = static_cast<int>(w), height = static_cast<int>(hh), shownWidth = width, shownHeight = height;
            MFVideoArea area{};
            if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8 *>(&area), sizeof(area), nullptr)) && area.Area.cx > 0)
                shownWidth = area.Area.cx, shownHeight = area.Area.cy;
            MFGetAttributeRatio(t.p, MF_MT_PIXEL_ASPECT_RATIO, &n, &d);
            shape = static_cast<double>(shownWidth) * n / (static_cast<double>(shownHeight) * std::max(d, 1u));
            matrix709 = SUCCEEDED(t->GetUINT32(MF_MT_YUV_MATRIX, &m)) ? m == MFVideoTransferMatrix_BT709 : shownHeight >= 720;
            stride = SUCCEEDED(t->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)) ? static_cast<int>(s) : width;
            UINT32 fn = 0, fd = 0;
            MFGetAttributeRatio(t.p, MF_MT_FRAME_RATE, &fn, &fd);
            fps = fd ? static_cast<double>(fn) / fd : 0.0;
            GUID g{};
            t->GetGUID(MF_MT_SUBTYPE, &g);
            yuy2 = g == MFVideoFormat_YUY2;
        }
    };

    // The picture into the film's: scaled into the frame at its own shape, black around it.
    void compose(const Source &src, const uint8_t *bytes, size_t size, int W, int H, std::vector<uint8_t> &out)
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
        const size_t luma = static_cast<size_t>(src.stride) * src.height;
        if (size < luma * 3 / 2)
            fail("a picture is shorter than its format says");
        scalePlane(bytes, src.stride, 1, src.shownWidth, src.shownHeight, Y.data(), w, h);
        scalePlane(bytes + luma, src.stride, 2, src.shownWidth / 2, src.shownHeight / 2, U.data(), w / 2, h / 2);
        scalePlane(bytes + luma + 1, src.stride, 2, src.shownWidth / 2, src.shownHeight / 2, V.data(), w / 2, h / 2);
        const size_t all = static_cast<size_t>(W) * H;
        out.assign(all * 3 / 2, 128u);
        std::fill_n(out.begin(), all, static_cast<uint8_t>(16u));
        const auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 1, 254)); };
        for (int y = 0; y < h; ++y)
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
        for (int y = 0; y < h / 2; ++y)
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
    }

    // 48 kHz stereo out of any rate and number of channels.
    std::vector<int16_t> resample(const std::vector<float> &in, int rate)
    {
        const size_t have = in.size() / 2;
        const size_t want = static_cast<size_t>(static_cast<double>(have) * 48000.0 / rate);
        std::vector<int16_t> out(want * 2);
        const double ratio = rate / 48000.0, cut = std::min(1.0, 48000.0 / rate) * 0.97;
        for (size_t i = 0; i < want; ++i)
        {
            const double at = static_cast<double>(i) * ratio;
            const long long n = static_cast<long long>(at);
            double s[2] = {0.0, 0.0};
            if (rate == 48000)
                s[0] = in[i * 2], s[1] = in[i * 2 + 1];
            else
                for (int k = -23; k <= 24; ++k)
                {
                    const long long j = n + k;
                    if (j < 0 || j >= static_cast<long long>(have))
                        continue;
                    const double x = at - static_cast<double>(j), a = 3.14159265358979323846 * x * cut;
                    const double w = (std::fabs(a) < 1e-9 ? 1.0 : std::sin(a) / a) * cut * (0.5 + 0.5 * std::cos(3.14159265358979323846 * x / 24.5));
                    s[0] += w * in[j * 2], s[1] += w * in[j * 2 + 1];
                }
            for (int c = 0; c < 2; ++c)
                out[i * 2 + c] = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(s[c] * 32767.0)), -32768, 32767));
        }
        return out;
    }
}

int wmain(int argc, wchar_t **argv)
{
    std::vector<std::wstring> names;
    int fps = 30;
    constexpr int lines = 384; // (the game's own films': at 448 its player has the sound and no picture)
    double mbps = 6.0, seconds = 0.0, from = 0.0, black = 0.0;
    bool check = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::wstring a = argv[i];
        const auto number = [&] { return i + 1 < argc ? _wtof(argv[++i]) : 0.0; };
        if (a == L"--fps") fps = static_cast<int>(number());
        else if (a == L"--mbps") mbps = number();
        else if (a == L"--seconds") seconds = number();
        else if (a == L"--from") from = number();
        else if (a == L"--black") black = number();
        else if (a == L"--check") check = true;
        else names.push_back(a);
    }
    if (names.size() != (black > 0.0 ? 1u : 2u) || (fps != 25 && fps != 30) || mbps <= 0.0)
        fail("film_to_pss <in.mp4> <out.PSS> [--fps 30|25] [--mbps 6] [--seconds n] [--from s] [--check] | --black <s> <out.PSS>");
    const auto began = std::chrono::steady_clock::now();
    const int W = 640, H = lines;
    Encoder encoder(W, H, fps, mbps);
    std::vector<size_t> pictures;
    std::vector<uint8_t> frame;
    std::vector<int16_t> sound;
    uint64_t marks = 1469598103934665603ull; // (of the encoder's pictures, for the check)
    const auto mark = [](uint64_t h, const uint8_t *p, size_t n) {
        for (size_t i = 0; i < n; ++i)
            h = (h ^ p[i]) * 1099511628211ull;
        return h;
    };
    const auto add = [&] {
        pictures.push_back(encoder.encode(frame));
        if (check)
            marks = mark(marks, encoder.rec.data(), encoder.rec.size());
        if (encoder.count % (fps * 20) == 0)
            std::fprintf(stderr, "\r%d s of film", encoder.count / fps);
    };

    if (black > 0.0)
    {
        frame.assign(static_cast<size_t>(W) * H * 3 / 2, 128u);
        std::fill_n(frame.begin(), static_cast<size_t>(W) * H, static_cast<uint8_t>(16u));
        for (int i = 0; i < std::max(2, static_cast<int>(black * fps)); ++i)
            add();
        sound.assign(static_cast<size_t>(black * 48000.0) * 2, 0);
    }
    else
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION);
        Source src;
        Com<IMFAttributes> how;
        MFCreateAttributes(how.put(), 1);
        HRESULT h = MFCreateSourceReaderFromURL(names[0].c_str(), how.p, src.reader.put());
        if (FAILED(h))
            fail("Windows cannot open the film", h);
        const DWORD video = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), audio = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
        Com<IMFMediaType> t;
        MFCreateMediaType(t.put());
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        if (FAILED(h = src.reader->SetCurrentMediaType(video, nullptr, t.p)))
            fail("Windows has no decoder for the film's video (H.264 is the one every Windows has)", h);
        src.format();
        std::fprintf(stderr, "video %dx%d (shown %.3f:1) %.3f a second, matrix BT.%s; the film: %dx%d, %d a second\n", src.shownWidth, src.shownHeight, src.shape, src.fps,
                     src.matrix709 ? "709" : "601", W, H, fps);

        // The sound first, whole.
        MFCreateMediaType(t.put());
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        std::vector<float> heard;
        if (SUCCEEDED(src.reader->SetCurrentMediaType(audio, nullptr, t.p)))
        {
            Com<IMFMediaType> now;
            src.reader->GetCurrentMediaType(audio, now.put());
            UINT32 r = 0, c = 0;
            now->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &r), now->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &c);
            src.rate = static_cast<int>(r), src.channels = static_cast<int>(c);
            src.reader->SetStreamSelection(video, FALSE);
            for (;;)
            {
                DWORD flags = 0;
                LONGLONG when = 0;
                Com<IMFSample> sample;
                if (FAILED(h = src.reader->ReadSample(audio, 0, nullptr, &flags, &when, sample.put())))
                    fail("reading the sound", h);
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                    break;
                if (!sample.p)
                    continue;
                if (heard.empty() && when > 0) // (a sound that begins later than the picture)
                    heard.assign(static_cast<size_t>(when * 1e-7 * r) * 2, 0.0f);
                Com<IMFMediaBuffer> buffer;
                sample->ConvertToContiguousBuffer(buffer.put());
                BYTE *p = nullptr;
                DWORD n = 0;
                buffer->Lock(&p, nullptr, &n);
                const float *f = reinterpret_cast<const float *>(p);
                for (size_t i = 0; i < n / 4 / c; ++i, f += c)
                {
                    float l = f[0], rr = c > 1 ? f[1] : f[0];
                    if (c >= 6)
                        l = 0.5f * (l + 0.7071f * f[2] + 0.7071f * f[4]), rr = 0.5f * (rr + 0.7071f * f[2] + 0.7071f * f[5]);
                    heard.push_back(l), heard.push_back(rr);
                }
                buffer->Unlock();
                if (seconds > 0.0 && heard.size() / 2 > static_cast<size_t>((from + seconds + 1.0) * r))
                    break;
            }
            heard.erase(heard.begin(), heard.begin() + static_cast<ptrdiff_t>(std::min(heard.size(), static_cast<size_t>(from * r) * 2)));
            if (seconds > 0.0)
                heard.resize(std::min(heard.size(), static_cast<size_t>(seconds * r) * 2));
            sound = resample(heard, src.rate);
            src.reader->SetStreamSelection(video, TRUE), src.reader->SetStreamSelection(audio, FALSE);
            PROPVARIANT zero;
            PropVariantInit(&zero);
            zero.vt = VT_I8;
            zero.hVal.QuadPart = 0;
            src.reader->SetCurrentPosition(GUID_NULL, zero);
            std::fprintf(stderr, "sound %d Hz, %d channel(s), %.2f s\n", src.rate, src.channels, sound.size() / 96000.0);
        }
        else
            std::fprintf(stderr, "no sound in the film (or none Windows reads)\n");

        // Each of the film's pictures: the source's that is on the screen at the middle of its time.
        std::vector<uint8_t> next;
        bool have = false, ended = false;
        double nextAt = 0.0;
        const auto advance = [&] {
            for (;;)
            {
                DWORD flags = 0;
                LONGLONG when = 0;
                Com<IMFSample> sample;
                if (FAILED(h = src.reader->ReadSample(video, 0, nullptr, &flags, &when, sample.put())))
                    fail("reading the video", h);
                if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                    src.format();
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                {
                    ended = true;
                    return;
                }
                if (!sample.p)
                    continue;
                nextAt = when * 1e-7 - from;
                const double length = 1.0 / std::max(src.fps, 1.0);
                if (nextAt < -2.0 * length)
                    continue;
                Com<IMFMediaBuffer> buffer;
                sample->ConvertToContiguousBuffer(buffer.put());
                BYTE *p = nullptr;
                DWORD n = 0;
                buffer->Lock(&p, nullptr, &n);
                const int whole = src.stride;
                if (n == static_cast<DWORD>(src.width) * src.height * 3 / 2)
                    src.stride = src.width; // (a contiguous copy has no margin)
                compose(src, p, n, W, H, next);
                src.stride = whole;
                buffer->Unlock();
                return;
            }
        };
        advance();
        for (int i = 0;; ++i)
        {
            const double middle = (i + 0.5) / fps;
            if (seconds > 0.0 && middle > seconds)
                break;
            while (!ended && (!have || nextAt <= middle))
                frame = next, have = true, advance();
            if (!have || (ended && middle > nextAt + 1.0 / std::max(src.fps, 1.0)))
                break;
            add();
        }
    }
    if (pictures.empty())
        fail("no picture in the film");
    encoder.out.start(0xB7u);
    encoder.out.align();
    // The sound as long as the picture: the film ends when both have.
    sound.resize(static_cast<size_t>(static_cast<double>(encoder.count) / fps * 48000.0) * 2, 0);
    const std::vector<uint8_t> track = soundTrack(sound), file = pack(encoder.out.bytes, pictures, track, fps);
    std::FILE *f = _wfopen(names.back().c_str(), L"wb");
    if (!f || std::fwrite(file.data(), 1, file.size(), f) != file.size() || std::fclose(f) != 0)
        fail("the film cannot be written");
    const double length = static_cast<double>(encoder.count) / fps;
    std::fprintf(stderr, "\r%d pictures, %.1f s, %.1f MB (video %.2f Mbit/s, scale %.1f on average), made in %.1f s\n", encoder.count, length, file.size() / 1048576.0,
                 encoder.out.bytes.size() * 8.0 / length / 1e6, encoder.scaleUsed / encoder.count,
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());

    if (check)
    {
        uint64_t read = 1469598103934665603ull;
        int n = 0;
        Decoder decoder;
        const Sink sink = [&](const Picture &p) {
            ++n;
            for (int k = 0; k < 3; ++k)
                for (int y = 0; y < (k ? H / 2 : H); ++y)
                    read = mark(read, p.plane[k] + y * p.stride[k], k ? W / 2 : W);
        };
        for (size_t at = 0; at < encoder.out.bytes.size(); at += 65536)
            decoder.feed(encoder.out.bytes.data() + at, std::min<size_t>(65536, encoder.out.bytes.size() - at), -1, sink);
        decoder.flush(sink);
        std::fprintf(stderr, "check: %d of %d pictures read back, %s\n", n, encoder.count, read == marks ? "the same to the last bit" : "DIFFERENT");
        return read == marks && n == encoder.count ? 0 : 2;
    }
    return 0;
}
