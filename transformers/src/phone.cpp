// A phone's heat and frame rate (phone.h has the long form).

#include "phone.h"

#include "runtime/ps2_settings.h"
#include "screen_rate.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

void tfScreenRateChanged(); // (overrides.cpp: the limit that follows the screen, worked out again)

namespace phone
{
    namespace
    {
        std::atomic<int> g_heat{0};
        std::atomic<float> g_headroom{0.0f};
        std::atomic<bool> g_saving{false};
        std::mutex g_noteMutex;
        std::string g_note;
        std::atomic<Held> g_held{Held::No};
    }

    bool on()
    {
        static const bool is = [] {
            if (const char *e = std::getenv("TF_PHONE"); e && *e)
                return *e == '1';
#if defined(__ANDROID__)
            return true;
#else
            return false;
#endif
        }();
        return is;
    }

    void addSettings()
    {
        if (!on())
            return;
        ps2_settings::Setting s;
        s.key = "TF_PHONE_SOUND";
        s.section = "Sound";
        s.label = "Sound output";
        s.order = 25;
        s.help = "Fast: the sound right with the picture. As other apps: with the phone's own sound effects (Dolby and the like), "
                 "louder on many phones, but a moment later. Takes a restart.";
        s.choices.push_back(ps2_settings::Choice{"", "Fast"});
        s.choices.push_back(ps2_settings::Choice{"apps", "As other apps"});
        ps2_settings::add(s);
    }

    void setHeat(int status)
    {
        const int was = g_heat.exchange(status, std::memory_order_relaxed);
        if (was != status)
            std::fprintf(stderr, "[phone] temperature: %d (0 cool, 1 warm, 2 hot, 3 and up very hot), it was %d\n", status, was);
    }
    int heat() { return g_heat.load(std::memory_order_relaxed); }
    void setHeadroom(float share) { g_headroom.store(share, std::memory_order_relaxed); }
    float headroom() { return g_headroom.load(std::memory_order_relaxed); }
    void setSaving(bool on)
    {
        if (g_saving.exchange(on, std::memory_order_relaxed) != on)
            std::fprintf(stderr, "[phone] battery saving %s\n", on ? "on" : "off");
    }
    bool warm() { return heat() >= 1 || headroom() >= 0.85f || g_saving.load(std::memory_order_relaxed); }
    bool cool() { return heat() == 0 && headroom() < 0.75f && !g_saving.load(std::memory_order_relaxed); }
    void setNote(const std::string &text)
    {
        std::lock_guard<std::mutex> lock(g_noteMutex);
        g_note = text;
    }
    std::string note()
    {
        std::lock_guard<std::mutex> lock(g_noteMutex);
        return g_note;
    }

    int rateFor(int screenHz) { return held() == Held::No ? screenHz : std::min(screenHz, 60); }
    Held held() { return g_held.load(std::memory_order_relaxed); }

    void hold(Held why, double gpuMs)
    {
        if (held() != Held::No)
            return;
        g_held.store(why, std::memory_order_relaxed);
        std::fprintf(stderr, "[phone] the frame rate held to 60 from now on (%s: the graphics chip %.2f ms a frame, the screen %d Hz)\n",
                     why == Held::Heat ? "the phone is hot" : "no room for the screen's rate", gpuMs, screen_rate::now());
        tfScreenRateChanged();
    }

    void release()
    {
        if (g_held.exchange(Held::No, std::memory_order_relaxed) != Held::No)
            std::fprintf(stderr, "[phone] the frame rate follows the screen again\n");
    }
}
