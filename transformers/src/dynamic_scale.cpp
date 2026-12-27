// (TODO 295) The dynamic render scale. See dynamic_scale.h.
//
// The UHD 620's cost is a cliff, not a slope (lane A's ThinkPad profile, Deep Amazon at cap 60: 67% = 18.8-22 ms a
// frame, 50% = 3.3 ms - ~5.7x for 1.8x the pixels), so the steps are lopsided:
//   - down fast: two judged seconds in a row over budget -> straight to the first level that fitted the last time it was
//     drawn (its p90 under 85% of the budget then), else the floor - not one level a step;
//   - up slowly: the current level's p90 under 70% of the budget for 10 s in a row, then one level up - and never back to a
//     level that failed (left downwards) within the last 60 s, so it cannot swing across the cliff.

#include "dynamic_scale.h"

#include "mod_menu.h"
#include "nr_frame.h"
#include "nr_install.h"
#include "play_mode.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace dynamic_scale
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr int kLowEndLevels[] = {67, 63, 58, 54, 50}, kDeckLevels[] = {100, 90, 80, 72, 67, 60, 54, 50};
        constexpr int kMostLevels = static_cast<int>(sizeof(kDeckLevels) / sizeof(kDeckLevels[0]));
        const int *kLevels = kLowEndLevels;
        int kLevelCount = static_cast<int>(sizeof(kLowEndLevels) / sizeof(kLowEndLevels[0]));
        bool g_byPixels = false;             // (the Deck's: a level judged by what the one drawn costs a pixel)
        constexpr double kOverShare = 1.00;  // (over the budget: a judged second that missed)
        // (the Deck's: the window's own work - FSR 1, the picture handed over - is not in the time measured)
        constexpr double kDeckOverShare = 0.92, kDeckFitShare = 0.82, kDeckUpShare = 0.78;
        constexpr double kFitShare = 0.85;   // (a level that fitted: its p90 under this share)
        constexpr double kUpShare = 0.70;    // (the way up: under this share at the current level)
        constexpr int kDownSeconds = 2, kUpSeconds = 10, kDeckUpSeconds = 6;
        constexpr auto kFailMemory = std::chrono::seconds(60);

        int g_level = -1; // (kLevels' index; -1 before the first tick)
        int g_overSeconds = 0, g_upSeconds = 0;
        unsigned g_frames = 0;
        double g_levelP90[kMostLevels] = {}; // (each level's last judged p90 while drawn; 0: not drawn yet)
        Clock::time_point g_failedAt[kMostLevels] = {};
        Clock::time_point g_lastJudge{};

        // A level's pixels, as a share of the window's: its lines, and its width no more than the Horizontal resolution's.
        double pixels(int level)
        {
            const double down = kLevels[level] / 100.0, across = std::min(kLevels[level], nr::frame::horizontalScale()) / 100.0;
            return down * across;
        }

        void change(int next, double gpu, double budget, const char *why)
        {
            std::fprintf(stderr, "[dynscale] render scale %d%% -> %d%% (%s: the GPU %.2f ms a frame at the 90th percentile, budget %.2f ms)\n",
                         kLevels[g_level], kLevels[next], why, gpu, budget);
            g_level = next;
            g_overSeconds = g_upSeconds = 0;
            nr::frame::setRenderScaleAuto(kLevels[g_level], g_level > 0); // (below the start: the 480-line floor waived)
        }
    }

    bool active() { return nr::frame::scaleAuto(); }

    bool canGiveWay() { return nr::frame::scaleAuto() && g_level >= 0 && g_level + 1 < kLevelCount; }

    void tick(int cap)
    {
        if (!nr::frame::scaleAuto())
            return;
        if (play_mode::deck() && !g_byPixels)
        {
            g_byPixels = true;
            kLevels = kDeckLevels;
            kLevelCount = kMostLevels;
        }
        ++g_frames;
        const auto now = Clock::now();
        if (g_level >= 0 && kLevels[g_level] != nr::frame::renderScale()) // (it was off, and is on again: from its start)
            g_level = -1, g_overSeconds = g_upSeconds = 0;
        if (g_level < 0)
        {
            // (The level nearest the scale it starts at: 67 from the low-end default)
            const int start = nr::frame::renderScale();
            g_level = 0;
            for (int i = 0; i < kLevelCount; ++i)
                if (std::abs(kLevels[i] - start) < std::abs(kLevels[g_level] - start))
                    g_level = i;
            g_lastJudge = now;
            g_frames = 0;
            return;
        }
        // (TODO 470) Not judged while the F1 menu is open: behind the menu the GPU's frame time says nothing of the game (on
        // the ThinkCentre's UHD 630 it read 3-4 ms, and the scale climbed 50 -> 67% in four steps), and each step re-made the
        // live picture at a new size while the menu was drawn over it - the green flashes the player saw only with F1 open.
        // The scale stays as it is until the menu closes; that second's frames are not counted. TF_DYNSCALE_IN_MENU=1: as before.
        static const bool inMenuToo = std::getenv("TF_DYNSCALE_IN_MENU") && *std::getenv("TF_DYNSCALE_IN_MENU") == '1';
        if (!inMenuToo && mod_menu::isOpen())
        {
            g_upSeconds = g_overSeconds = 0;
            g_frames = 0;
            g_lastJudge = now;
            return;
        }
        if (now - g_lastJudge < std::chrono::seconds(1))
            return;
        const unsigned frames = std::clamp(g_frames, 8u, 1024u);
        g_frames = 0;
        g_lastJudge = now;
        const double gpu = nr::gpuFrameMs(0.90, frames);
        if (gpu <= 0.0)
            return; // (no timestamps yet: a menu, a load)
        const int target = cap <= 0 ? 60 : std::min(cap, 60);
        const double budget = 1000.0 / target;
        g_levelP90[g_level] = gpu;
        const auto wouldTake = [&](int level) { return gpu * pixels(level) / std::max(0.01, pixels(g_level)); };
        if (g_byPixels && gpu <= kDeckOverShare * budget)
        {
            g_overSeconds = 0;
            // (up: the largest size that would fit, one that failed within the minute and those above it left out)
            int up = g_level;
            while (up > 0 && wouldTake(up - 1) < kDeckUpShare * budget &&
                   !(g_failedAt[up - 1] != Clock::time_point{} && now - g_failedAt[up - 1] < kFailMemory))
                --up;
            g_upSeconds = up < g_level ? g_upSeconds + 1 : 0;
            if (g_upSeconds >= kDeckUpSeconds)
                change(up, gpu, budget, "room");
            return;
        }
        if (g_byPixels)
        {
            g_upSeconds = 0;
            if (++g_overSeconds < kDownSeconds || g_level + 1 >= kLevelCount)
                return;
            g_failedAt[g_level] = now;
            int next = g_level + 1;
            while (next + 1 < kLevelCount && wouldTake(next) >= kDeckFitShare * budget)
                ++next;
            change(next, gpu, budget, "over budget");
            return;
        }
        if (gpu > kOverShare * budget)
        {
            g_upSeconds = 0;
            if (++g_overSeconds < kDownSeconds || g_level + 1 >= kLevelCount)
                return;
            g_failedAt[g_level] = now;
            int next = kLevelCount - 1; // (the floor, unless a level between fitted when it was drawn)
            for (int i = g_level + 1; i < kLevelCount; ++i)
                if (g_levelP90[i] > 0.0 && g_levelP90[i] < kFitShare * budget)
                {
                    next = i;
                    break;
                }
            change(next, gpu, budget, "over budget");
            return;
        }
        g_overSeconds = 0;
        if (gpu >= kUpShare * budget || g_level == 0)
        {
            g_upSeconds = 0;
            return;
        }
        if (++g_upSeconds < kUpSeconds)
            return;
        const int up = g_level - 1;
        if (g_failedAt[up] != Clock::time_point{} && now - g_failedAt[up] < kFailMemory)
            return; // (it failed there less than a minute ago: the cliff)
        change(up, gpu, budget, "room");
    }
}
