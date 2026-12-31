// nr_crt.h - the CRT filter (F1 > Graphics > CRT filter: TF_CRT, TF_CRT_STRENGTH, TF_CRT_SIZE, TF_CRT_LINES, TF_CRT_CURVE): the game's picture as a TV of
// the console's day showed it. The game draws exactly as without it; the filter is the window's last step, in place of the
// upscaler, and the menus of the port, the frame counter and the like are drawn over it, unfiltered.
//
// Written for this port from how a tube works, not from anybody's shader. Five passes (nr_crt_body.inc, one text for OpenGL and
// Vulkan):
//  1. crtTv: the picture as the console sends it - 922 samples a line (four for each turn of PAL's 4.43 MHz colour carrier in
//     the 52 microseconds a line is seen) by its 448 lines (512 in the 50 Hz mode). A picture drawn at a higher resolution is
//     averaged down, so the edges come out clean.
//  2. crtSignal: the cable and the tuner. Each kind of connection has its filters (kernel()): how fine the brightness and the
//     colour can be. Composite puts the colour on its carrier and takes it off again, faults and all.
//  3., 4. crtGlowAcross, crtGlowDown: the light that spreads in the glass, at a quarter of the size.
//  5. crtScreen: at the window's own pixels - the curve of the glass, the beam's lines (wider where brighter), the glow, the
//     phosphors (stripes, slots or dots) and the corners. The mask keeps the picture's brightness: what it takes from
//     between the phosphors it gives to them.
// The console's 448 lines came in two halves, a half every 60th of a second. Not imitated: a flat screen that holds each picture
// would show it as flicker. Both halves are drawn together, as the eye put them.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace nr::crt
{
    enum class Look
    {
        Off,
        Tv,      // a TV of its day, by the composite cable that came with the console
        Scart,   // a good flat TV, by RGB SCART
        Monitor, // a studio monitor, RGB
        Vga,     // a computer's monitor
    };
    struct Style
    {
        const char *word; // TF_CRT's
        bool composite;
        float lightMHz, colourMHz, crisp; // (how fine the brightness and the colour can be; the TV's own sharpening)
        float beamDark, beamLight;        // (the beam's half width, in lines)
        int mask;                         // 0 stripes, 1 slots, 2 dots
        float sets;                       // (the sets of three phosphors across the screen)
        float between;                    // (the light left between the phosphors)
        float glow, curveX, curveY, corner, shade, gamma;
        float mistakes;                   // (composite: how much of the fine detail the TV takes for colour; 1: a tuner without any care)
    };
    inline constexpr Style kStyles[] = {
        {"0", false, 8.8f, 8.8f, 0.0f, 0.5f, 0.5f, 0, 600.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.2f, 0.0f},
        {"tv", true, 3.4f, 1.1f, 0.35f, 0.44f, 0.74f, 1, 560.0f, 0.30f, 0.10f, 0.026f, 0.036f, 0.030f, 0.16f, 2.22f, 0.40f},
        {"scart", false, 5.8f, 2.6f, 0.25f, 0.36f, 0.62f, 0, 640.0f, 0.25f, 0.07f, 0.016f, 0.004f, 0.012f, 0.08f, 2.22f, 0.0f},
        {"monitor", false, 8.0f, 8.0f, 0.10f, 0.26f, 0.48f, 0, 800.0f, 0.22f, 0.04f, 0.006f, 0.006f, 0.008f, 0.04f, 2.20f, 0.0f},
        {"vga", false, 8.8f, 8.8f, 0.0f, 0.32f, 0.48f, 2, 1000.0f, 0.30f, 0.04f, 0.014f, 0.018f, 0.014f, 0.06f, 2.20f, 0.0f},
    };
    inline constexpr int kLooks = static_cast<int>(sizeof(kStyles) / sizeof(kStyles[0]));

    inline int lookOf(const char *word)
    {
        for (int i = 0; word && i < kLooks; ++i)
            if (std::strcmp(word, kStyles[i].word) == 0)
                return i;
        return 0;
    }

    // ---- the settings (live, any thread) ----
    inline std::atomic<int> g_look{-1}, g_strength{-1}, g_curved{-1}, g_lines{448}, g_dots{-1}, g_thick{-1};
    inline int look()
    {
        int v = g_look.load(std::memory_order_relaxed);
        if (v < 0)
        {
            int expected = -1;
            g_look.compare_exchange_strong(expected, lookOf(std::getenv("TF_CRT")));
            v = g_look.load(std::memory_order_relaxed);
        }
        return v;
    }
    inline void setLook(const char *word) { g_look.store(lookOf(word), std::memory_order_relaxed); }
    inline bool on() { return look() != 0; }
    inline int strength() // (a percentage)
    {
        int v = g_strength.load(std::memory_order_relaxed);
        if (v < 0)
        {
            const char *e = std::getenv("TF_CRT_STRENGTH");
            int expected = -1;
            g_strength.compare_exchange_strong(expected, e && *e ? std::clamp(std::atoi(e), 10, 100) : 100);
            v = g_strength.load(std::memory_order_relaxed);
        }
        return v;
    }
    inline void setStrength(int percent) { g_strength.store(std::clamp(percent, 10, 100), std::memory_order_relaxed); }
    inline bool curved()
    {
        int v = g_curved.load(std::memory_order_relaxed);
        if (v < 0)
        {
            const char *e = std::getenv("TF_CRT_CURVE");
            int expected = -1;
            g_curved.compare_exchange_strong(expected, e && *e == '0' ? 0 : 1);
            v = g_curved.load(std::memory_order_relaxed);
        }
        return v != 0;
    }
    inline void setCurved(bool on) { g_curved.store(on ? 1 : 0, std::memory_order_relaxed); }
    // How large the phosphors are, times the tube's own: 1 to 4. 0, automatic: the tube's own, but never so few pixels that they do not
    // show - and twice as large on a phone, whose pixels are half as far apart as a monitor's and whose window's images the screen
    // enlarges (nr_frame.h's windowShare), which washes a pattern of three of them out.
    inline int dotsOf(const char *word) { return word && *word >= '1' && *word <= '4' ? *word - '0' : 0; }
    inline int dots()
    {
        int v = g_dots.load(std::memory_order_relaxed);
        if (v < 0)
        {
            int expected = -1;
            g_dots.compare_exchange_strong(expected, dotsOf(std::getenv("TF_CRT_SIZE")));
            v = g_dots.load(std::memory_order_relaxed);
        }
        return v;
    }
    inline void setDots(const char *word) { g_dots.store(dotsOf(word), std::memory_order_relaxed); }
    // The beam's lines: the console's 448, or drawn half as many and twice as thick, as a TV showed the consoles before it (the
    // picture keeps its own 448).
    inline bool thick()
    {
        int v = g_thick.load(std::memory_order_relaxed);
        if (v < 0)
        {
            const char *e = std::getenv("TF_CRT_LINES");
            int expected = -1;
            g_thick.compare_exchange_strong(expected, e && std::strcmp(e, "thick") == 0 ? 1 : 0);
            v = g_thick.load(std::memory_order_relaxed);
        }
        return v != 0;
    }
    inline void setThick(bool on) { g_thick.store(on ? 1 : 0, std::memory_order_relaxed); }
    // The pixels a set of three phosphors takes across. `phone`: a phone's screen; `share`: how much of it its images have.
    inline float pitchOf(int outWidth, float sets, int dots, bool phone, float share)
    {
        const float own = static_cast<float>(outWidth) / sets;
        if (dots > 0)
            return std::max(2.0f, std::round(own * static_cast<float>(dots)));
        return std::max(phone ? std::ceil(3.0f / std::max(share, 0.1f)) : 3.0f, std::round(own * (phone ? 2.0f : 1.0f)));
    }
    // The lines the console's picture has (overrides.cpp: 512 in the European disc's 50 Hz mode).
    inline void setLines(int lines) { g_lines.store(std::clamp(lines, 224, 576), std::memory_order_relaxed); }
    inline int consoleLines() { return g_lines.load(std::memory_order_relaxed); }

    // ---- the passes' constants ----
    enum Pass
    {
        kTv,
        kSignal,
        kGlowAcross,
        kGlowDown,
        kScreen,
        kPasses
    };
    inline constexpr const char *kPassNames[kPasses] = {"crtTv", "crtSignal", "crtGlowAcross", "crtGlowDown", "crtScreen"};
    struct Constants
    {
        float k[16][4] = {};
    };
    struct Size
    {
        int w = 0, h = 0;
        bool operator==(const Size &) const = default;
    };
    inline constexpr int kSamples = 922;

    // The signal's filter: nine weights from its middle out, for what passes below `mhz` (the samples come at 17.73 MHz), with
    // `crisp` more of the upper half of it. `carrier`: nothing at the colour carrier (a quarter of the samples' rate), nor at
    // twice it for the colour's own.
    inline void kernel(double mhz, double crisp, bool carrier, bool colour, double out[9])
    {
        constexpr double kRate = 17.734, kPi = 3.14159265358979;
        const auto lowPass = [&](double cut, double w[9])
        {
            if (cut >= 0.49 * kRate)
            {
                for (int i = 0; i < 9; ++i)
                    w[i] = i == 0 ? 1.0 : 0.0;
                return;
            }
            double all = 0.0;
            for (int i = 0; i < 9; ++i)
            {
                const double x = 2.0 * cut / kRate * i;
                w[i] = (i == 0 ? 1.0 : std::sin(kPi * x) / (kPi * x)) * 0.5 * (1.0 + std::cos(kPi * i / 9.0));
                all += (i == 0 ? 1.0 : 2.0) * w[i];
            }
            for (int i = 0; i < 9; ++i)
                w[i] /= all;
        };
        double whole[9], half[9];
        lowPass(mhz, whole);
        lowPass(mhz * 0.5, half);
        for (int i = 0; i < 9; ++i)
            out[i] = whole[i] + crisp * (whole[i] - half[i]);
        // (what is left at a frequency taken out by a windowed wave of that frequency; the whole's weight kept at one)
        for (int round = 0; round < 8; ++round)
            for (int which = 0; which < 3; ++which)
            {
                if ((which == 1 && !carrier) || (which == 2 && !(carrier && colour)))
                    continue;
                const auto wave = [&](int i) { return which == 0 ? 1.0 : which == 1 ? std::cos(kPi * 0.5 * i) : std::cos(kPi * i); };
                double left = 0.0, power = 0.0;
                for (int i = 0; i < 9; ++i)
                {
                    const double twice = i == 0 ? 1.0 : 2.0, window = 0.5 * (1.0 + std::cos(kPi * i / 9.0));
                    left += twice * out[i] * wave(i);
                    power += twice * window * wave(i) * wave(i);
                }
                const double off = (left - (which == 0 ? 1.0 : 0.0)) / power;
                for (int i = 0; i < 9; ++i)
                    out[i] -= off * 0.5 * (1.0 + std::cos(kPi * i / 9.0)) * wave(i);
            }
    }

    inline Size sizeOf(Pass pass, int outWidth, int outHeight, int lines)
    {
        switch (pass)
        {
        case kTv:
        case kSignal: return {kSamples, lines};
        case kGlowAcross:
        case kGlowDown: return {kSamples / 4, lines / 4};
        default: return {outWidth, outHeight};
        }
    }

    // Every pass's constants for a picture's part `src` (x, y, w, h) of a texture texWidth x texHeight shown at outWidth x
    // outHeight pixels. (The colour carrier starts every picture alike. The console's turned over from one to the next, and a
    // tube's glow and the eye mixed them; on a flat screen at 30 pictures a second that is a flicker.)
    // `bottomUp`: the passes' own pictures have their rows bottom up (OpenGL).
    // `phone`, `share`: pitchOf.
    inline void constants(const float src[4], int texWidth, int texHeight, int outWidth, int outHeight, int lines, bool bottomUp,
                          bool phone, float share, Constants out[kPasses])
    {
        const Style &s = kStyles[look()];
        const float power = static_cast<float>(strength()) / 100.0f;
        const float curve = curved() ? 1.0f : 0.0f;
        const Size tv = sizeOf(kTv, outWidth, outHeight, lines), glow = sizeOf(kGlowDown, outWidth, outHeight, lines);
        double light[9], colour[9];
        kernel(s.lightMHz, s.crisp, s.composite, false, light);
        kernel(s.colourMHz, 0.0, s.composite, true, colour);
        const auto reads = [](float cell) { return static_cast<float>(std::clamp(static_cast<int>(std::ceil(cell * 0.5f - 0.05f)), 1, 4)); };
        // (the mask in whole pixels of this screen)
        const float pitch = pitchOf(outWidth, s.sets, dots(), phone, share);
        const float tall = s.mask == 2 ? std::max(2.0f, std::round(pitch * 0.866f)) : std::max(4.0f, 2.0f * std::round(pitch * 0.75f));
        const auto thin = [&](float beam) { return beam + (0.75f - std::min(beam, 0.75f)) * (1.0f - power); };
        for (int p = 0; p < kPasses; ++p)
        {
            Constants &c = out[p];
            c = Constants{};
            const Size size = sizeOf(static_cast<Pass>(p), outWidth, outHeight, lines);
            const Size from = p == kTv ? Size{texWidth, texHeight} : p == kGlowDown ? glow : tv;
            const float rows[16][4] = {
                {src[0], src[1], src[2], src[3]},
                {static_cast<float>(from.w), static_cast<float>(from.h), bottomUp && p != kTv ? 1.0f : 0.0f, bottomUp ? 1.0f : 0.0f},
                {static_cast<float>(size.w), static_cast<float>(size.h), static_cast<float>(tv.w), static_cast<float>(tv.h)},
                {s.composite ? 1.0f : 0.0f, 0.0f, reads(src[2] / static_cast<float>(tv.w)), reads(src[3] / static_cast<float>(tv.h))},
                {thin(s.beamDark), thin(s.beamLight), 0.45f * static_cast<float>(tv.h) / static_cast<float>(std::max(outHeight, 1)), s.gamma},
                {static_cast<float>(s.mask), pitch, tall, 1.0f - (1.0f - s.between) * power},
                {s.glow * power, s.curveX * curve, s.curveY * curve, s.corner * curve},
            };
            std::memcpy(c.k, rows, sizeof(float) * 4u * 7u);
            for (int i = 0; i < 9; ++i)
            {
                c.k[7 + i][0] = static_cast<float>(light[i]);
                c.k[7 + i][1] = static_cast<float>(colour[i]);
            }
            c.k[7][2] = s.shade * power * curve;
            c.k[7][3] = 1.0f / 2.2f;
            c.k[8][2] = s.mistakes;
            c.k[8][3] = thick() ? 1.0f : 0.0f;
        }
    }

    // Draws a texture's part (sx, sy, sw, sh) at (dx, dy, dw, dh) of the window through the filter: on the window's thread, while
    // it draws. `lines`: how many of the TV's lines the part is (0: the console's whole picture, or its share of it). False when
    // it is off or cannot (nothing drawn then). nr_crt.cpp.
    bool draw(unsigned int texture, int width, int height, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh, int lines = 0);
}
