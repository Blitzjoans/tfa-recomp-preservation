// The game's surface impacts: the dust of a landing on grass (surface_impacts.h).

#include "surface_impacts.h"

#include "game_version.h"
#include "ps2_runtime.h"
#include "runtime/ps2_settings.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace surface_impacts
{
    namespace
    {
        // The event (impact manager, what was hit, the kind of hit, ...): the first of the 11 masks the surface's flags have
        // is its row in the table of handlers - pointers to member functions of 12 bytes, 11 for each kind of hit - and the
        // handler takes an effect of its pool and starts it. The table is filled when the game starts, with constants.
        constexpr uint32_t kEvent = TF_GA(0x0040C690u);
        constexpr uint32_t kTable = 0x007279B0u, kMasks = 0x0064F570u;
        constexpr uint32_t kSurfaces = 11u, kEntry = 12u, kFunction = 8u;
        constexpr uint32_t kLanding = 4u, kGrass = 2u; // (the kind of hit; the surface: 1 earth, 2 grass)
        constexpr uint32_t kGrassLanding = kTable + (kLanding * kSurfaces + kGrass) * kEntry + kFunction;
        constexpr uint32_t kOnEarth = TF_GA(0x0040C1F0u), kOnGrass = TF_GA(0x0040BEB0u); // (the handlers: the pools 3 and 10)

        PS2Runtime::RecompiledFunction g_event = nullptr;
        std::atomic<bool> g_dust{true};

        uint32_t word(const uint8_t *rdram, uint32_t a)
        {
            uint32_t v = 0u;
            if (a >= 0x00100000u && a <= PS2_RAM_SIZE - 4u)
                std::memcpy(&v, rdram + a, 4);
            return v;
        }

        void log(const uint8_t *rdram, R5900Context *ctx)
        {
            const uint32_t flags = word(rdram, getRegU32(ctx, 5) + 0x38u), kind = getRegU32(ctx, 6);
            uint32_t s = 0u;
            while (s < kSurfaces && (flags & word(rdram, kMasks + s * 4u)) == 0u)
                ++s;
            std::fprintf(stderr, "[impact] hit %u, surface %u (flags %08x): the handler %08x\n", kind, s, flags,
                         s < kSurfaces ? word(rdram, kTable + (kind * kSurfaces + s) * kEntry + kFunction) : 0u);
        }

        void event(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            static const bool kept = (g_dust.store(ps2_settings::value("TF_LANDING_DUST") != "ring"), true); // (the value saved)
            (void)kept;
            // (Before each event: the setting is live, and a save state brings the table it was made with. Only over the
            // game's own handler or ours.)
            const uint32_t now = word(rdram, kGrassLanding), want = g_dust.load(std::memory_order_relaxed) ? kOnEarth : kOnGrass;
            if (now != want && (now == kOnEarth || now == kOnGrass))
                std::memcpy(rdram + kGrassLanding, &want, 4);
            static const bool logged = std::getenv("TF_IMPACT_LOG") && *std::getenv("TF_IMPACT_LOG") == '1';
            if (logged)
                log(rdram, ctx);
            g_event(rdram, ctx, runtime);
        }
    }

    void install(PS2Runtime &runtime)
    {
        if ((g_event = runtime.lookupFunction(kEvent)) != nullptr)
            runtime.registerFunction(kEvent, event);
        else
            std::fprintf(stderr, "[tf] surface impacts: the game's event not found - a landing on grass as on the disc\n");
    }

    void addSettings()
    {
        ps2_settings::Setting s;
        s.key = "TF_LANDING_DUST";
        s.section = "Graphics";
        s.label = "Landing on grass";
        s.order = 59;
        s.help = "What a fall or a jump raises on grass. Dust: the same cloud as on earth. Ring: the disc of light the game's own "
                 "files have there (their cloud for grass is in them too, switched off).";
        s.choices = {{"dust", "Dust"}, {"ring", "Ring (the game's files)"}};
        s.defaultValue = "dust";
        s.apply = [](const std::string &value)
        {
            g_dust.store(value != "ring");
            return true;
        };
        ps2_settings::add(s);
    }
}
