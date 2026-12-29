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
#include "nr_crt.h"
#include "nr_frame.h"
#include "nr_install.h"
#include "phone.h"
#include "play_mode.h"
#include "screen_rate.h"

#include "raylib.h"
#include "runtime/ps2_host_display.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#if defined(__linux__)
#include <unistd.h>
#endif

int tfFrameCapFollowsScreen(); // (overrides.cpp: 1 while the frame rate limit is "Match the screen")

namespace dynamic_scale
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr int kLowEndLevels[] = {67, 63, 58, 54, 50}, kDeckLevels[] = {100, 90, 80, 72, 67, 60, 54, 50};
        // The PS2 mode's: percents of the console's own size (frame::ps2Size: 512 x 448), not of the window's - from that size down.
        constexpr int kPs2Levels[] = {100, 88, 75, 63, 50};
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

        // (the CRT filter works in the window too, more than FSR 1: 1.2 ms at 1280x800 on a chip like the Deck's)
        constexpr double kCrtShare = 0.92;
        double budgetOf(double milliseconds) { return milliseconds * (nr::crt::on() ? kCrtShare : 1.0); }

        int drawnAt() { return play_mode::ps2() ? nr::frame::ps2Size() : nr::frame::renderScale(); }
        void drawAt(int level, bool belowStart)
        {
            if (play_mode::ps2())
                nr::frame::setPs2SizeAuto(level);
            else
                nr::frame::setRenderScaleAuto(level, belowStart);
        }
        const char *ofWhat() { return play_mode::ps2() ? " of the PS2's own size" : ""; }

        int g_level = -1; // (kLevels' index; -1 before the first tick)
        int g_overSeconds = 0, g_upSeconds = 0;
        unsigned g_frames = 0;
        double g_levelP90[kMostLevels] = {}; // (each level's last judged p90 while drawn; 0: not drawn yet)
        Clock::time_point g_failedAt[kMostLevels] = {};
        Clock::time_point g_lastJudge{};

        // A level's pixels, as a share of the window's: its lines, and its width no more than the Horizontal resolution's.
        double pixels(int level)
        {
            const double down = kLevels[level] / 100.0, across = play_mode::ps2() ? down : std::min(kLevels[level], nr::frame::horizontalScale()) / 100.0;
            return down * across;
        }

        void change(int next, double gpu, double budget, const char *why)
        {
            std::fprintf(stderr, "[dynscale] render scale %d%% -> %d%%%s (%s: the GPU %.2f ms a frame at the 90th percentile, budget %.2f ms)\n",
                         kLevels[g_level], kLevels[next], ofWhat(), why, gpu, budget);
            g_level = next;
            g_overSeconds = g_upSeconds = 0;
            drawAt(kLevels[g_level], g_level > 0); // (below the start: the 480-line floor waived)
        }

        // ---- a phone (phone.h) ----
        // Its screens have 2.7 to 5.5 million pixels, and what a frame costs goes with those drawn (measured on a chip like
        // the Deck's at a foldable's inner screen of 2484x2232: 29 ms at 67% of it, 22 at 50%, 11 at 33%): the levels are chosen by
        // the picture's pixels, not by the screen's - about a million at the start (the Deck's screen has as many; the PS2
        // drew 0.23), and at the least the PS2's own 448 lines, for a phone slowed down by its heat. Judged against the limit in effect: over it, the size goes down at a limit
        // of 60, and a limit that follows a faster screen goes back to 60 first (phone::hold) - the same picture at half the
        // work, and not a softer one at all of it.
        constexpr int kPhoneLevels[] = {100, 90, 80, 72, 67, 60, 54, 48, 43, 38, 34, 30, 27, 25};
        constexpr double kPhoneMost = 1.05e6, kPhoneLeast = 0.36e6, kPhoneLeastLines = 448.0;
        // (a phone getting warm, phone::warm: down to this one, while the graphics chip works for over half of the time. The sizes
        // under it are for one that is hot or cannot keep up: they show)
        constexpr double kPhoneWarm = 0.60e6;
        constexpr int kPs2Warm = 75;
        std::vector<int> g_phoneLevels;
        int g_phoneAt = -1, g_phoneWidth = 0, g_phoneHeight = 0, g_phoneAcross = 0;
        float g_phoneShape = 0.0f;

        double phoneLines(int percent)
        {
            return percent / 100.0 * std::min(static_cast<double>(g_phoneHeight), g_phoneWidth / std::max(0.5, static_cast<double>(g_phoneShape)));
        }

        double phonePixels(int percent)
        {
            if (play_mode::ps2())
            {
                const nr::frame::Size s = nr::frame::ps2SizeOf(g_phoneShape, nr::crt::consoleLines(), percent);
                return static_cast<double>(s.width) * s.height;
            }
            const double down = percent / 100.0, across = std::min(percent, nr::frame::horizontalScale()) / 100.0;
            // (the picture's part of the screen: a 16:9 one leaves bars above and below on a foldable's square inner screen)
            const double lines = std::min(static_cast<double>(g_phoneHeight), g_phoneWidth / std::max(0.5, static_cast<double>(g_phoneShape)));
            return down * across * lines * lines * g_phoneShape;
        }

        // The sizes for the screen and the Horizontal resolution there are now, the largest first.
        void makeLevels()
        {
            g_phoneLevels.clear();
            if (play_mode::ps2())
            {
                g_phoneLevels.assign(std::begin(kPs2Levels), std::end(kPs2Levels));
                return;
            }
            for (const int level : kPhoneLevels)
                if (phonePixels(level) <= kPhoneMost && (g_phoneLevels.empty() || (phonePixels(level) >= kPhoneLeast && phoneLines(level) >= kPhoneLeastLines)))
                    g_phoneLevels.push_back(level);
            if (g_phoneLevels.empty())
                g_phoneLevels.push_back(kPhoneLevels[sizeof(kPhoneLevels) / sizeof(kPhoneLevels[0]) - 1u]);
        }

        void phoneStep(int to, double gpu, double budget, const char *why)
        {
            std::fprintf(stderr, "[dynscale] phone: render scale %d%% -> %d%%%s, %.2f million pixels (%s: the GPU %.2f ms a frame at the 90th percentile, budget %.2f ms)\n",
                         g_phoneLevels[g_phoneAt], g_phoneLevels[to], ofWhat(), phonePixels(g_phoneLevels[to]) / 1.0e6, why, gpu, budget);
            g_phoneAt = to;
            g_overSeconds = g_upSeconds = 0;
            drawAt(g_phoneLevels[g_phoneAt], true);
        }

        // The memory the game holds, in MB (0: not known here): in the log, so a game that grows as it is played shows it there.
        unsigned long long memoryHeld()
        {
#if defined(__linux__)
            unsigned long long all = 0, held = 0;
            if (std::FILE *f = std::fopen("/proc/self/statm", "r"))
            {
                if (std::fscanf(f, "%llu %llu", &all, &held) != 2)
                    held = 0;
                std::fclose(f);
            }
            return held * static_cast<unsigned long long>(sysconf(_SC_PAGESIZE)) >> 20;
#else
            return 0;
#endif
        }

        // What the processor does for the game since the last time asked: how many of its cores' worth, and the busiest threads. A
        // phone's heat is the processor's as much as the graphics chip's, and its log is all there is to tell them apart by.
        std::string processorUse()
        {
#if defined(__linux__)
            struct Thread
            {
                unsigned long long ticks = 0;
                std::string name;
            };
            static std::map<int, unsigned long long> before;
            static Clock::time_point last{};
            const auto now = Clock::now();
            std::map<int, unsigned long long> at;
            std::vector<Thread> busy;
            unsigned long long all = 0;
            std::error_code none;
            for (const auto &e : std::filesystem::directory_iterator("/proc/self/task", none))
            {
                const int id = std::atoi(e.path().filename().c_str());
                std::FILE *f = std::fopen((e.path() / "stat").c_str(), "r");
                if (!f)
                    continue;
                char line[512] = {};
                const size_t got = std::fread(line, 1, sizeof(line) - 1, f);
                std::fclose(f);
                line[got] = 0;
                // (its name in brackets - it can have spaces of its own -, then eleven fields before its two times)
                const char *open = std::strchr(line, '('), *close = std::strrchr(line, ')');
                unsigned long long user = 0, system = 0;
                if (!open || !close || std::sscanf(close + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &user, &system) != 2)
                    continue;
                const unsigned long long ticks = user + system, was = before.count(id) ? before[id] : ticks;
                at[id] = ticks;
                all += ticks - std::min(was, ticks);
                busy.push_back({ticks - std::min(was, ticks), std::string(open + 1, close)});
            }
            before.swap(at);
            const double seconds = std::chrono::duration<double>(now - last).count();
            const bool first = last == Clock::time_point{};
            last = now;
            if (first || busy.empty() || seconds < 1.0)
                return "";
            const double each = 1.0 / (seconds * static_cast<double>(sysconf(_SC_CLK_TCK)));
            std::sort(busy.begin(), busy.end(), [](const Thread &a, const Thread &b) { return a.ticks > b.ticks; });
            char text[256];
            int n = std::snprintf(text, sizeof(text), "; the processor %.2f cores' worth (", all * each);
            for (size_t i = 0; i < std::min<size_t>(4, busy.size()) && n > 0 && n < static_cast<int>(sizeof(text)) - 40; ++i)
                n += std::snprintf(text + n, sizeof(text) - n, "%s%.15s %.2f", i ? ", " : "", busy[i].name.c_str(), busy[i].ticks * each);
            return std::string(text) + ")";
#else
            return "";
#endif
        }

        // Every ten seconds, how it goes: what a log needs to tell a slow game from a slow graphics chip, a hot one or a full memory.
        void phoneLog(double rate, double game, double gpu, int cap)
        {
            static int seconds = 0;
            static double worst = 1.0e9;
            worst = std::min(worst, rate);
            if (++seconds < 10)
                return;
            std::fprintf(stderr, "[phone] now: the game %.0f frames a second, %.0f pictures shown (the least in 10 s: %.0f), limit %d, screen %d Hz; the GPU %.1f ms a frame and %.1f in the window, "
                                 "the drawing's thread %.1f; scale %d%%%s, across %d%%; heat %d%s; memory %llu MB%s%s%s\n",
                         game, rate, worst, cap, screen_rate::now(), gpu, static_cast<double>(nr::frame::g_windowGpuMs.load(std::memory_order_relaxed)), nr::drawnFrameMs(0.90, 60u), drawnAt(), ofWhat(), nr::frame::horizontalScale(),
                         phone::heat(), phone::held() == phone::Held::Heat ? " (held to 60: hot)" : phone::held() == phone::Held::Work ? " (held to 60)" : "", memoryHeld(), phone::note().empty() ? "" : "; ", phone::note().c_str(), processorUse().c_str());
            seconds = 0;
            worst = 1.0e9;
        }

        // Pictures missing, the drawing kept waiting, and the graphics chip's own time does not say why (it counts neither what else runs
        // on the chip nor, on every phone, the waits between its passes): a smaller size is tried for some seconds, and kept only if more
        // pictures come of it. If not, the size goes back and it is not tried again for five minutes. True: a size was changed now.
        bool phoneTry(double rate, bool slow, double gpu, double budget, Clock::time_point now)
        {
            static int seconds = 0, from = -1, to = -1;
            static double sum = 0.0, before = 0.0;
            static Clock::time_point notUntil{};
            if (from >= 0 && g_phoneAt != to) // (another reason changed the size meanwhile)
                from = -1, seconds = 0, sum = 0.0;
            if (from < 0)
            {
                if (!slow || now < notUntil || g_phoneAt + 1 >= static_cast<int>(g_phoneLevels.size()))
                {
                    seconds = 0, sum = 0.0;
                    return false;
                }
                sum += rate;
                if (++seconds < 6)
                    return false;
                before = sum / seconds;
                from = g_phoneAt, to = std::min(g_phoneAt + 2, static_cast<int>(g_phoneLevels.size()) - 1);
                seconds = 0, sum = 0.0;
                phoneStep(to, gpu, budget, "pictures are missing: trying");
                return true;
            }
            if (++seconds > 2) // (the first two: the new size's pictures being made)
                sum += rate;
            if (seconds < 7)
                return false;
            const double after = sum / (seconds - 2);
            const int back = from;
            from = -1, seconds = 0, sum = 0.0;
            std::fprintf(stderr, "[dynscale] phone: %.0f pictures a second before, %.0f now: %s\n", before, after, after >= 1.12 * before ? "kept" : "it was not the size, back");
            if (after >= 1.12 * before)
                return false;
            notUntil = now + std::chrono::minutes(5);
            phoneStep(back, gpu, budget, "back");
            return true;
        }

        void phoneTick(int cap)
        {
            nr::frame::g_upscaleRoom.store(true, std::memory_order_relaxed);
            const bool automatic = nr::frame::scaleAuto();
            int width = nr::frame::g_windowWidth.load(std::memory_order_relaxed);
            const int height = nr::frame::g_windowLines.load(std::memory_order_relaxed);
            const float shape = nr::frame::g_pictureShape.load(std::memory_order_relaxed);
#if !defined(__linux__)
            if (const int w = GetScreenWidth(); w != width && w > 0) // (TF_PHONE=1 in a test on Windows: the picture held to it as there)
                nr::frame::g_windowWidth.store(width = w, std::memory_order_relaxed);
#endif
            const auto now = Clock::now();
            ++g_frames;
            if (width <= 0 || height <= 0 || shape < 0.5f)
                return;
            // (the start, the phone folded or opened, or Auto chosen again: the sizes for this screen)
            if (width != g_phoneWidth || height != g_phoneHeight || std::fabs(shape - g_phoneShape) > 0.02f ||
                (automatic && (g_phoneAt < 0 || g_phoneLevels[g_phoneAt] != drawnAt())))
            {
                g_phoneWidth = width, g_phoneHeight = height, g_phoneShape = shape;
                g_phoneLevels.clear();
                g_phoneAcross = nr::frame::horizontalScale();
                makeLevels();
                g_phoneAt = automatic ? 0 : -1;
                g_overSeconds = g_upSeconds = 0;
                g_lastJudge = now;
                g_frames = 0;
                if (automatic)
                {
                    drawAt(g_phoneLevels[0], true);
                    std::fprintf(stderr, "[dynscale] phone: the window %dx%d drawn at %d%%%s (%.2f million pixels), down to %d%% when needed\n", width,
                                 height, g_phoneLevels[0], ofWhat(), phonePixels(g_phoneLevels[0]) / 1.0e6, g_phoneLevels.back());
                }
                return;
            }
            // (the Horizontal resolution changed: the sizes with it, from the lines drawn now - fewer pixels across are asked for to
            // draw less, not to have more lines)
            if (const int across = nr::frame::horizontalScale(); across != g_phoneAcross && !play_mode::ps2())
            {
                const int lines = g_phoneAt >= 0 ? g_phoneLevels[g_phoneAt] : 0;
                g_phoneAcross = across;
                makeLevels();
                g_overSeconds = g_upSeconds = 0;
                if (automatic)
                {
                    g_phoneAt = static_cast<int>(g_phoneLevels.size()) - 1;
                    while (g_phoneAt > 0 && g_phoneLevels[g_phoneAt] < lines)
                        --g_phoneAt;
                    nr::frame::setRenderScaleAuto(g_phoneLevels[g_phoneAt], true);
                    std::fprintf(stderr, "[dynscale] phone: %d%% across at the most now: drawn at %d%% (%.2f million pixels)\n", across, g_phoneLevels[g_phoneAt],
                                 phonePixels(g_phoneLevels[g_phoneAt]) / 1.0e6);
                }
            }
            if (mod_menu::isOpen())
            {
                g_overSeconds = g_upSeconds = 0;
                g_frames = 0;
                g_lastJudge = now;
                return;
            }
            if (now - g_lastJudge < std::chrono::seconds(1))
                return;
            // (a phone's graphics chip runs slower while it has time to spare, so a frame's milliseconds alone come near any budget:
            // over it counts only with pictures missing too)
            static uint64_t pictures = 0u;
            std::chrono::steady_clock::time_point lastPicture{};
            const uint64_t shownNow = ps2_host_display::pictureCount(lastPicture);
            const double seconds = std::chrono::duration<double>(now - g_lastJudge).count();
            const double rate = static_cast<double>(shownNow - std::min(pictures, shownNow)) / seconds;
            pictures = shownNow;
            // (Not a load. It was over 25 frames a second: a phone slowed down by its heat until the game itself went under 25 was taken
            // for one, and the size stayed as it was, too large, for as long as it was hot - 20 pictures a second and no way out of it.)
            const double game = g_frames / seconds;
            const bool playing = game > 8.0 && seconds < 3.0;
            const unsigned frames = std::clamp(g_frames, 8u, 1024u);
            g_frames = 0;
            g_lastJudge = now;
            // (and the window's own work - the CRT filter, the enlarging -, which the size does not change)
            const double frameGpu = nr::gpuFrameMs(0.90, frames), windowGpu = nr::frame::g_windowGpuMs.load(std::memory_order_relaxed);
            const double gpu = frameGpu > 0.0 ? frameGpu + windowGpu : 0.0;
            phoneLog(rate, game, frameGpu, cap);
            const bool missing = playing && rate < 0.94 * (cap <= 0 ? std::max(60, screen_rate::now()) : cap);
            const bool hot = phone::heat() >= 2, fast = (cap <= 0 || cap > 60) && tfFrameCapFollowsScreen() != 0;
            if (hot && fast)
            {
                phone::hold(phone::Held::Heat, gpu);
                return;
            }
            if (gpu <= 0.0)
                return;
            const double budget = 1000.0 / (cap <= 0 ? 60 : cap);
            if (fast && phone::warm() && gpu > 0.6 * budget) // (getting warm at a fast screen's rate: before Android slows it)
            {
                phone::hold(phone::Held::Heat, gpu);
                return;
            }
            const bool starved = missing && fast && rate < 48.0 && nr::drawnFrameMs(0.90, frames) > 20.0; // (not even 60, whatever its time says)
            if (starved || (missing && gpu > (fast ? 0.80 : kDeckOverShare) * budget))
            {
                g_upSeconds = 0;
                if (++g_overSeconds < (fast ? 4 : kDownSeconds))
                    return;
                if (fast)
                {
                    g_overSeconds = 0;
                    phone::hold(phone::Held::Work, gpu);
                    return;
                }
            }
            else
                g_overSeconds = 0;
            if (!automatic || g_phoneAt < 0)
                return;
            const int last = static_cast<int>(g_phoneLevels.size()) - 1;
            const auto wouldTake = [&](int level)
            { return windowGpu + frameGpu * phonePixels(g_phoneLevels[level]) / std::max(1.0, phonePixels(g_phoneLevels[g_phoneAt])); };
            static Clock::time_point changed{};
            if (g_overSeconds >= kDownSeconds && g_phoneAt < last)
            {
                int next = g_phoneAt + 1;
                while (next < last && wouldTake(next) >= kDeckFitShare * budget)
                    ++next;
                changed = now;
                phoneStep(next, gpu, budget, "over budget");
                return;
            }
            const double limit = cap <= 0 ? 60.0 : cap;
            if (phoneTry(rate, missing && rate < 0.80 * limit && nr::drawnFrameMs(0.90, frames) > 1.2 * budget, gpu, budget, now))
            {
                changed = now;
                return;
            }
            // (hot although it fits: a size less every half minute, until the phone cools down. And getting warm: the same while there
            // is that to gain, but not down to the sizes that show. Waited for until it was hot, the phone had slowed its graphics chip
            // down by then, for good: what came after was always too late.)
            const bool warm = phone::warm() && gpu > 0.5 * budget && g_phoneAt < last &&
                              (play_mode::ps2() ? g_phoneLevels[g_phoneAt + 1] >= kPs2Warm : phonePixels(g_phoneLevels[g_phoneAt + 1]) >= kPhoneWarm);
            if ((hot || warm) && g_phoneAt < last && now - changed > std::chrono::seconds(30))
            {
                changed = now;
                phoneStep(g_phoneAt + 1, gpu, budget, hot ? "the phone is hot" : "the phone is getting warm");
                return;
            }
            const bool room = phone::cool() && g_phoneAt > 0 && wouldTake(g_phoneAt - 1) < 0.65 * budget && now - changed > std::chrono::seconds(60);
            g_upSeconds = room ? g_upSeconds + 1 : 0;
            if (g_upSeconds >= kUpSeconds)
            {
                changed = now;
                phoneStep(g_phoneAt - 1, gpu, budget, "room");
            }
        }
    }

    bool active() { return nr::frame::scaleAuto(); }

    bool canGiveWay()
    {
        if (phone::on())
            return nr::frame::scaleAuto() && g_phoneAt >= 0 && g_phoneAt + 1 < static_cast<int>(g_phoneLevels.size());
        return nr::frame::scaleAuto() && g_level >= 0 && g_level + 1 < kLevelCount;
    }

    void tick(int cap)
    {
        if (phone::on())
        {
            phoneTick(cap);
            return;
        }
        if (!nr::frame::scaleAuto())
            return;
        if ((play_mode::deck() || play_mode::ps2()) && !g_byPixels)
        {
            g_byPixels = true;
            kLevels = play_mode::ps2() ? kPs2Levels : kDeckLevels;
            kLevelCount = play_mode::ps2() ? static_cast<int>(sizeof(kPs2Levels) / sizeof(kPs2Levels[0])) : kMostLevels;
        }
        ++g_frames;
        const auto now = Clock::now();
        if (g_level >= 0 && kLevels[g_level] != drawnAt()) // (it was off, and is on again: from its start)
            g_level = -1, g_overSeconds = g_upSeconds = 0;
        if (g_level < 0)
        {
            // (The level nearest the scale it starts at: 67 from the low-end default)
            if (play_mode::ps2() && drawnAt() == 0)
            {
                drawAt(kLevels[0], false);
                const nr::frame::Size s = nr::frame::ps2SizeOf(4.0f / 3.0f, nr::crt::consoleLines(), 100);
                std::fprintf(stderr, "[dynscale] the PS2 mode: drawn at the console's own size, %d x %d, and fewer pixels when needed\n", s.width, s.height);
            }
            const int start = drawnAt();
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
        const double budget = budgetOf(1000.0 / target);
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
