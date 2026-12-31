// The Powerlinx as a player option (powerlinx.h).
//
// The game's own, measured in a level and read in its per-frame update of the player's record (0x34FFE0, a0 the record at
// 0x716FB0, f12 the frame's time; its numbers come from the Autobot's record in the MetaGame data, the same for the three):
//   - linked (the record's +0x2), everything but the Autobot runs at 0.45 of its speed (taGame +0x84), and the link costs
//     SidekickDrainRate (+0x220, 10) health a second of that slowed time - 4.5 a real second of the 100 to 125 there is -
//     or SidekickDrainRateHurt (+0x224, 3.3; 1.5 a real second) once health is under SidekickHurtPercentage (+0x228, 0.3);
//     at 1% of the health the link breaks;
//   - what it cost is added up (the record's +0xA8), and once unlinked it is worked off at
//     SidekickEnergyRecoverRatePerSecond (+0x230, 3) a second, SidekickEnergyRetentionLevel of it (+0x22C, 0.5) given back
//     as health: half of what the link cost comes back, at 1.5 a second. What enemies took meanwhile never does;
//   - there is no change of the damage dealt or taken anywhere: the slow time is all the link gives.
//
// With the option on: the two drains at 0.85 of theirs, all of the cost given back (the same time to work it off, so 3
// health a second), never past the health there was when the link began; and a link begun while it is still coming back
// starts the count again, from the health there is then. The game's own arithmetic does it, on those numbers changed for
// the length of the call and put back after it, so nothing of it stays in the game's memory (a save state, the option
// switched off). And the hits of the player's Autobot take TF_POWERLINX_DAMAGE per cent more from a Decepticon while the
// link lasts: the amount is raised where the creature loses its health, after the game has decided how he reacts to the
// hit (a stagger, a knock-down) by the hit's own amount. A shield's strength is not health: it takes the hit's own.
// TF_POWERLINX_TRACE=1: the link's beginning and end, and every hit raised (or, off, seen).
//
// Decomp equivalent: taPlayerData's Update (0x34FFE0) and taCreatureBase::TakeDamage (0x2A6300).

#include "powerlinx.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_memory.h"
#include "runtime/ps2_settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "game_version.h" // (TF_GA: the code addresses that differ in the PAL release)

namespace powerlinx
{
    namespace
    {
        constexpr uint32_t kPlayerUpdate = TF_GA(0x0034FFE0u); // (record, f12 seconds)
        constexpr uint32_t kTakeDamage = 0x002A6300u;          // taCreatureBase::TakeDamage(creature, details)
        constexpr uint32_t kShipTakeDamage = TF_GA(0x003E29A0u); // taCreatureDropShip's own
        constexpr uint32_t kPlayerRecord = 0x00716FB0u, kPlayerManager = 0x006CF498u;
        constexpr uint32_t kLinked = 0x02u, kHealth = 0x04u, kFraction = 0x08u, kMost = 0x0Cu, kOwed = 0xA8u; // (the record's)
        constexpr uint32_t kAutobots = 0x00717490u, kAutobotSize = 0x240u;                                     // (the MetaGame data's)
        constexpr uint32_t kDrain = 0x220u, kDrainHurt = 0x224u, kGivenBack = 0x22Cu;                          // (an Autobot's)
        constexpr uint32_t kAmount = 0x54u, kWeapon = 0x34u, kAuthor = 0x30u;                                   // (a hit's details)
        constexpr float kLessDrain = 0.85f;

        std::atomic<bool> g_on{false};
        std::atomic<float> g_moreDamage{0.20f};
        PS2Runtime::RecompiledFunction g_update = nullptr, g_takeDamage = nullptr, g_shipTakeDamage = nullptr;

        bool g_wasLinked = false;
        float g_from = -1.0f; // the health the link began at (-1: not seen)
        float g_owedSeen = 0.0f;

        bool traceOn()
        {
            static const bool on = std::getenv("TF_POWERLINX_TRACE") && *std::getenv("TF_POWERLINX_TRACE") == '1';
            return on;
        }

        template <typename T> T read(const uint8_t *rdram, uint32_t at)
        {
            T v{};
            if (at >= 0x00100000u && at < PS2_RAM_SIZE - 16u)
                if (const uint8_t *p = getConstMemPtr(rdram, at))
                    std::memcpy(&v, p, sizeof(v));
            return v;
        }
        void writeFloat(uint8_t *rdram, uint32_t at, float v)
        {
            if (uint8_t *p = getMemPtr(rdram, at))
                std::memcpy(p, &v, sizeof(v));
        }

        void playerUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t record = getRegU32(ctx, 4);
            const uint32_t autobot = read<uint16_t>(rdram, record);
            if (ctx->pc != kPlayerUpdate || record != kPlayerRecord || autobot > 2u || !g_on.load(std::memory_order_relaxed))
            {
                g_from = -1.0f;
                g_wasLinked = record == kPlayerRecord && read<uint8_t>(rdram, record + kLinked) != 0u;
                g_update(rdram, ctx, runtime);
                return;
            }
            const bool linked = read<uint8_t>(rdram, record + kLinked) != 0u;
            const float health = read<float>(rdram, record + kHealth);
            const float owed = read<float>(rdram, record + kOwed);
            if (linked && !g_wasLinked)
            {
                // The link begins: this is as far as the health comes back, and what an earlier one still owed is let go.
                g_from = health;
                writeFloat(rdram, record + kOwed, 0.0f);
                if (traceOn())
                    std::fprintf(stderr, "[powerlinx] begins at %.2f of %.2f (%.2f still owed let go)\n", health, read<float>(rdram, record + kMost), owed);
            }
            else if (!linked && owed != g_owedSeen)
                g_from = -1.0f; // (changed without us: another level, a save state)
            const uint32_t numbers = kAutobots + autobot * kAutobotSize;
            const float drain = read<float>(rdram, numbers + kDrain), drainHurt = read<float>(rdram, numbers + kDrainHurt),
                        givenBack = read<float>(rdram, numbers + kGivenBack);
            writeFloat(rdram, numbers + kDrain, drain * kLessDrain);
            writeFloat(rdram, numbers + kDrainHurt, drainHurt * kLessDrain);
            writeFloat(rdram, numbers + kGivenBack, 1.0f);
            g_update(rdram, ctx, runtime);
            writeFloat(rdram, numbers + kDrain, drain);
            writeFloat(rdram, numbers + kDrainHurt, drainHurt);
            writeFloat(rdram, numbers + kGivenBack, givenBack);
            const bool still = read<uint8_t>(rdram, record + kLinked) != 0u;
            if (!linked && !still && g_from >= 0.0f)
            {
                // (A pick-up or the repair Mini-Con brought some of it back too: no further than where the link began.)
                const float now = read<float>(rdram, record + kHealth), most = read<float>(rdram, record + kMost);
                if (read<float>(rdram, record + kOwed) > 0.0f && now >= g_from)
                {
                    const float stop = std::max(g_from, health);
                    if (now > stop && most > 0.0f)
                    {
                        writeFloat(rdram, record + kHealth, stop);
                        writeFloat(rdram, record + kFraction, stop / most);
                    }
                    writeFloat(rdram, record + kOwed, 0.0f);
                }
            }
            if (linked && !still && traceOn())
                std::fprintf(stderr, "[powerlinx] breaks at %.2f, begun at %.2f\n", read<float>(rdram, record + kHealth), g_from);
            g_wasLinked = still;
            g_owedSeen = read<float>(rdram, record + kOwed);
        }

        // The player's creature (taPlayerManager's first player's), else 0.
        uint32_t playerCreature(const uint8_t *rdram)
        {
            const uint32_t manager = read<uint32_t>(rdram, kPlayerManager), node = read<uint32_t>(rdram, manager + 8u);
            if (!node || node == manager + 4u)
                return 0u;
            return read<uint32_t>(rdram, read<uint32_t>(rdram, node + 8u) + 8u);
        }

        // A creature loses health: the hit is the player's, the link on - its amount raised for the call.
        void hit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t entry, PS2Runtime::RecompiledFunction original)
        {
            const uint32_t creature = getRegU32(ctx, 4), details = getRegU32(ctx, 5);
            const bool on = g_on.load(std::memory_order_relaxed);
            if (ctx->pc != entry || (!on && !traceOn()) || read<uint8_t>(rdram, kPlayerRecord + kLinked) == 0u)
                return original(rdram, ctx, runtime);
            const uint32_t player = playerCreature(rdram);
            const uint32_t weapon = read<uint32_t>(rdram, details + kWeapon);
            uint32_t author = weapon ? read<uint32_t>(rdram, weapon + 0x10u) : 0u;
            if (!author)
                author = read<uint32_t>(rdram, details + kAuthor);
            uint8_t *amountAt = getMemPtr(rdram, details + kAmount);
            // (the author is the creature itself, or a body whose creature is at +0x18)
            const bool his = player && author && creature != player && (author == player || read<uint32_t>(rdram, author + 0x18u) == player);
            const float amount = read<float>(rdram, details + kAmount);
            const float raised = on ? amount * (1.0f + g_moreDamage.load(std::memory_order_relaxed)) : amount;
            if (traceOn())
                std::fprintf(stderr, "[powerlinx] hit: creature %08x (class %08x) by %08x%s, %.2f -> %.2f\n", creature, read<uint32_t>(rdram, creature),
                             author, his ? " (the player)" : "", amount, his ? raised : amount);
            if (!his || !amountAt || !(amount > 0.0f) || !std::isfinite(raised) || raised == amount)
                return original(rdram, ctx, runtime);
            std::memcpy(amountAt, &raised, sizeof(raised));
            original(rdram, ctx, runtime);
            std::memcpy(amountAt, &amount, sizeof(amount));
        }
        void takeDamage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) { hit(rdram, ctx, runtime, kTakeDamage, g_takeDamage); }
        void shipTakeDamage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) { hit(rdram, ctx, runtime, kShipTakeDamage, g_shipTakeDamage); }

        float moreOf(const std::string &value) { return std::clamp(static_cast<float>(std::atof(value.c_str())) / 100.0f, 0.0f, 1.0f); }
    }

    void install(PS2Runtime &runtime)
    {
        if ((g_update = runtime.lookupFunction(kPlayerUpdate)) != nullptr)
            runtime.registerFunction(kPlayerUpdate, playerUpdate);
        if ((g_takeDamage = runtime.lookupFunction(kTakeDamage)) != nullptr)
            runtime.registerFunction(kTakeDamage, takeDamage);
        if ((g_shipTakeDamage = runtime.lookupFunction(kShipTakeDamage)) != nullptr)
            runtime.registerFunction(kShipTakeDamage, shipTakeDamage);
    }

    void addSettings()
    {
        if (const char *env = std::getenv("TF_POWERLINX"); env && *env)
            g_on.store(*env != '0');
        if (const char *env = std::getenv("TF_POWERLINX_DAMAGE"); env && *env)
            g_moreDamage.store(moreOf(env));
        ps2_settings::Setting s;
        s.key = "TF_POWERLINX";
        s.section = "Gameplay";
        s.label = "Powerlinx";
        s.help = "Original: it uses up your health as on the console, and only half of that comes back. Improved: it uses 15% less, "
                 "all of it comes back up to the health you had when you linked, and you hit harder while it lasts. What enemies "
                 "take does not come back.";
        s.choices = {{"0", "Original"}, {"1", "Improved"}};
        s.defaultValue = "0";
        s.apply = [](const std::string &value)
        {
            g_on.store(value == "1");
            return true;
        };
        ps2_settings::add(s);
        ps2_settings::Setting d;
        d.key = "TF_POWERLINX_DAMAGE";
        d.section = "Gameplay";
        d.label = "Powerlinx damage";
        d.help = "How much more damage your hits do while you are linked, with the improved Powerlinx. The original adds none: it only "
                 "slows down everything around you.";
        d.choices = {{"0", "As the original"}, {"10", "+10%"}, {"20", "+20%"}, {"30", "+30%"}, {"50", "+50%"}, {"100", "+100%"}};
        d.defaultValue = "20";
        d.apply = [](const std::string &value)
        {
            g_moreDamage.store(moreOf(value));
            return true;
        };
        d.available = []() { return g_on.load(std::memory_order_relaxed); };
        d.unavailableHelp = "Choose Improved in Powerlinx first.";
        ps2_settings::add(d);
    }
}
