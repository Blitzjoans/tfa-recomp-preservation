// The level's pieces changing between their detail levels by a pattern of pixels (TF_LOD_DITHER, F1 > Graphics > Scenery
// change) instead of all at once - what the forest's trees do (TF_TREE_DITHER).
//
// The game: a vlLODSwitcher (its Cull, 0x26B260) has children made for one or more of the six detail levels, a byte of
// levels each (+0x60: the first Amazon bridge's fine model 0x20 = level 5, its plain one 0x1F = the others). The level is
// the highest whose distance (0x61A960, one a level) lies beyond the piece's depth; its children go on the scene's draw
// lists. So the picture changes from one frame to the next where the depth passes a level's distance.
//
// Here: over the last kBand of a level's distance both levels' children go on the lists, and what each one draws carries its
// share of the pixels: the nearer one those under the share, the next one the others (nr_frame.cpp, Pass::dither), each drawn
// whole. The two meet without a gap and nothing is see-through. At the level's distance itself the nearer one is gone, as in
// the game: the distances are the game's own (or F1's draw distance).
//
// The level's loose objects (barrels, huts, pillars, doors) come out of nothing at a distance of theirs: over the last kBand
// of it they are drawn with their share of the pixels too.
//
// How: the children of the next level get this level's bit in their byte for the one call, and lose it after it. A list's Add
// (its vtable's third entry) tells which entry of the list a node became; the lists' renders ask the entry's size (0x2B7AB0)
// as they take each entry, the entry in the list's iterator (entryAt): from there on the renderer's draws are that entry's.
#include "lod_dither.h"

#include "game_version.h"
#include "graphics_driver.h"
#include "nr_install.h"
#include "play_mode.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lod_dither
{
    namespace
    {
        constexpr uint32_t kSwitcherCull = 0x0026B260u; // vlLODSwitcher::Cull: a0 the switcher
        constexpr uint32_t kEntrySize = 0x002B7AB0u;    // (a list's entry size: a0 the list)
        constexpr uint32_t kDistances = 0x0061A960u;    // (the six levels' distances, 0 the farthest)
        constexpr int kLevels = 6;
        constexpr float kBand = 0.15f; // (the share of a level's distance over which it changes)
        constexpr float kNoLimit = 1e9f;

        std::atomic<bool> g_on{false};
        float band()
        {
            static const float b = []() {
                const char *e = std::getenv("TF_LOD_DITHER_BAND"); // (a test: the band's width)
                return e && *e ? std::clamp(static_cast<float>(std::atof(e)), 0.02f, 0.9f) : kBand;
            }();
            return b;
        }
        uint32_t g_frames = 0; // (the game's, for the test below)
        float held() // (a test, TF_LOD_DITHER_HOLD=<share>: every piece in its band held at that share; =s<frames>: to and fro)
        {
            static const char *const e = std::getenv("TF_LOD_DITHER_HOLD");
            if (e && *e == 's')
            {
                static const uint32_t way = std::max(2, std::atoi(e + 1));
                const uint32_t at = g_frames % (2u * way);
                return static_cast<float>(at < way ? at : 2u * way - at) / static_cast<float>(way);
            }
            static const float h = e && *e ? std::clamp(static_cast<float>(std::atof(e)), 0.0f, 1.0f) : -1.0f;
            return h;
        }
        bool logging()
        {
            static const bool on = []() {
                const char *e = std::getenv("TF_LOD_DITHER_LOG");
                return e && *e == '1';
            }();
            return on;
        }

        const uint8_t *guest(const uint8_t *rdram, uint32_t address)
        {
            return address >= 0x00100000u && address < PS2_RAM_SIZE - 0x400u ? rdram + address : nullptr;
        }
        uint32_t wordAt(const uint8_t *p, uint32_t offset)
        {
            uint32_t v = 0;
            std::memcpy(&v, p + offset, 4);
            return v;
        }
        float floatAt(const uint8_t *p, uint32_t offset)
        {
            float v = 0.0f;
            std::memcpy(&v, p + offset, 4);
            return v;
        }
        std::string nameOf(const uint8_t *rdram, uint32_t node)
        {
            const uint8_t *n = guest(rdram, node);
            const uint8_t *s = n ? guest(rdram, wordAt(n, 0x40u)) : nullptr;
            std::string out;
            for (int i = 0; s && i < 40 && s[i] >= 32 && s[i] < 127; ++i)
                out += static_cast<char>(s[i]);
            return out;
        }

        struct Tag
        {
            float share = 0.0f; // (the nearer level's share of the pixels)
            uint8_t side = 0;   // 1 the nearer level's (under the share), 2 the next one's (the rest), 3 in both, or not changing now
            uint32_t piece = 0; // (the switcher: all its models are matched by it, nr_lodmorph.h; 0: an object thinning out)
            uint8_t levels = 0, level = 0; // (the levels it is made for; the one shown now)
        };
        // (a node's depth as the game's culls work it out: its sphere's centre in the camera's space, less its radius)
        bool depthOf(const uint8_t *rdram, uint32_t gp, const uint8_t *node, uint32_t sphereAt, float &depth)
        {
            // (the walk's state, and its matrices, may lie in the scratchpad)
            const uint8_t *g = guest(rdram, gp - 0x464Cu);
            const uint32_t state = g ? wordAt(g, 0u) : 0u;
            const uint8_t *rc = state ? getConstMemPtr(rdram, state) : nullptr;
            if (!rc)
                return false;
            const uint32_t top = wordAt(rc, 0x3Cu), local = wordAt(node, 0x14u);
            const uint8_t *P = top ? getConstMemPtr(rdram, top - 0x40u) : nullptr;
            if (!P)
                return false;
            float z[4] = {floatAt(P, 0x08u), floatAt(P, 0x18u), floatAt(P, 0x28u), floatAt(P, 0x38u)};
            if (local)
            {
                const uint8_t *L = guest(rdram, local);
                if (!L || L[0xCu] == 0u) // (a matrix not made yet: the game makes it in this call)
                    return false;
                float r[4];
                for (int i = 0; i < 4; ++i)
                    r[i] = floatAt(L, 16u * i) * z[0] + floatAt(L, 16u * i + 4u) * z[1] + floatAt(L, 16u * i + 8u) * z[2] + (i == 3 ? z[3] : 0.0f);
                std::memcpy(z, r, sizeof(z));
            }
            const float radius = floatAt(node, sphereAt + 0xCu);
            if (!(radius >= 0.0f && radius < 1e6f))
                return false;
            depth = std::max(0.0f, floatAt(node, sphereAt) * z[0] + floatAt(node, sphereAt + 4u) * z[1] + floatAt(node, sphereAt + 8u) * z[2] + z[3] - radius);
            return std::isfinite(depth);
        }

        // ---- The switchers being culled (one inside another: the last on top; game thread) ----
        struct Open
        {
            uint32_t node = 0, ra = 0, sp = 0, masks = 0;
            bool instance = false; // (a vlSceneNodeInstance's: the model it stands for hangs from somewhere else in the tree)
            std::vector<std::pair<uint32_t, Tag>> children; // (those that change)
            std::vector<std::pair<uint32_t, uint8_t>> kept; // (a child's byte as it was: its place, its value)
        };
        std::vector<Open> g_open;
        std::unordered_map<uint32_t, Tag> g_entries; // (a list's entry: its node's tag; this frame's)
        bool g_drawing = false;                      // (the renderer was told of a share)
        struct Counts
        {
            uint64_t frames = 0, switched = 0, objects = 0, tagged = 0, whole = 0, drawn = 0;
        } g_counts;

        void close(uint8_t *rdram, Open &o)
        {
            for (const auto &[at, value] : o.kept)
                rdram[at] = value;
        }
        // The game's scheduler may stop a call part-way and finish it past the wrapper here, which then never sees its end:
        // whoever comes next closes it. A call still running lies higher on the stack than what it calls.
        void closeEnded(uint8_t *rdram, uint32_t sp)
        {
            while (!g_open.empty() && g_open.back().sp <= sp)
            {
                close(rdram, g_open.back());
                g_open.pop_back();
            }
        }

        // The levels a switcher has a model for (0: not one).
        uint8_t levelsOf(const uint8_t *rdram, const uint8_t *node)
        {
            const uint32_t masks = wordAt(node, 0x60u);
            if (!guest(rdram, masks))
                return 0u;
            uint8_t all = 0u;
            uint32_t child = wordAt(node, 0xCu);
            for (uint32_t i = 0; child && i < 32u; ++i)
            {
                const uint8_t *c = guest(rdram, child);
                if (!c)
                    break;
                all |= rdram[masks + i];
                child = wordAt(c, 8u);
            }
            return all & ((1u << kLevels) - 1u);
        }
        // The name of the piece a switcher is of (nr_lodmorph.h): its own address - or, for one with a model for some of the levels
        // alone, the first of those that take its place at the others: the great stairs and the wall of the Mid-Atlantic's ruins are
        // two switchers each, with the same sphere, one for the near levels and one for the rest.
        std::vector<uint32_t> g_partial; // (those with a model for some levels alone, as they are met)
        uint32_t pieceOf(const uint8_t *rdram, uint32_t at, const uint8_t *node)
        {
            const uint8_t own = levelsOf(rdram, node);
            if (own == (1u << kLevels) - 1u)
                return at;
            if (std::find(g_partial.begin(), g_partial.end(), at) == g_partial.end())
            {
                if (g_partial.size() >= 64u) // (a level's few; what is left of the levels before)
                    g_partial.erase(g_partial.begin());
                g_partial.push_back(at);
            }
            const float radius = floatAt(node, 0x2Cu);
            uint32_t first = at;
            for (const uint32_t other : g_partial)
            {
                const uint8_t *o = guest(rdram, other);
                if (other == at || !o || wordAt(o, 0u) != wordAt(node, 0u))
                    continue;
                const float x = floatAt(o, 0x20u) - floatAt(node, 0x20u), y = floatAt(o, 0x24u) - floatAt(node, 0x24u), z = floatAt(o, 0x28u) - floatAt(node, 0x28u);
                if (x * x + y * y + z * z < 0.01f * radius * radius && std::fabs(floatAt(o, 0x2Cu) - radius) < 0.1f * radius)
                    if (const uint8_t its = levelsOf(rdram, o); its && !(its & own))
                        first = std::min(first, other);
            }
            return first;
        }

        PS2Runtime::RecompiledFunction g_switcherCull = nullptr;
        bool openSwitcher(uint8_t *rdram, R5900Context *ctx, Open &o)
        {
            const uint32_t at = getRegU32(ctx, 4);
            const uint8_t *node = guest(rdram, at);
            const uint32_t masks = node ? wordAt(node, 0x60u) : 0u;
            float depth = 0.0f;
            if (!node || !guest(rdram, masks) || !depthOf(rdram, getRegU32(ctx, 28), node, 0x20u, depth))
                return false;
            const uint8_t *table = rdram + kDistances;
            int level = kLevels - 1;
            while (level >= 0 && !(depth < floatAt(table, 4u * level)))
                --level;
            if (level < 0)
                return false;
            const float end = floatAt(table, 4u * level), start = end * (1.0f - band());
            const bool changes = end < kNoLimit && depth > start;
            const uint8_t here = static_cast<uint8_t>(1u << level), next = level > 0 ? static_cast<uint8_t>(1u << (level - 1)) : 0u;
            const float share = held() >= 0.0f ? held() : (end - depth) / (end - start);
            const uint32_t piece = pieceOf(rdram, at, node);
            uint32_t child = wordAt(node, 0xCu), changing = 0u;
            for (uint32_t i = 0; child && i < 32u; ++i)
            {
                const uint8_t *c = guest(rdram, child);
                if (!c)
                    break;
                const uint8_t m = rdram[masks + i];
                const bool now = m & here, then = m & next;
                if (now && (then || !changes)) // (what the others grow out of, nr_lodmorph.h)
                    o.children.push_back({child, Tag{1.0f, 3u, piece, m, static_cast<uint8_t>(level)}});
                else if (changes && now != then)
                {
                    ++changing;
                    o.children.push_back({child, Tag{share, static_cast<uint8_t>(now ? 1 : 2), piece, m, static_cast<uint8_t>(level)}});
                    if (then)
                    {
                        o.kept.push_back({masks + i, m});
                        rdram[masks + i] = m | here;
                    }
                }
                child = wordAt(c, 8u);
            }
            if (o.children.empty())
                return false;
            o.node = at;
            o.ra = getRegU32(ctx, 31);
            o.sp = getRegU32(ctx, 29);
            o.masks = masks;
            g_counts.switched += changing != 0u;
            if (logging() && changing)
            {
                static std::unordered_map<uint32_t, int> told;
                if (int &n = told[at]; n < 4)
                {
                    ++n;
                    std::fprintf(stderr, "[lod] switcher %08x '%s' of piece %08x (sphere %.1f %.1f %.1f, %.1f): depth %.1f, level %d to %.1f, share %.2f, %u children change\n", at,
                                 nameOf(rdram, at).c_str(), piece, floatAt(node, 0x20u), floatAt(node, 0x24u), floatAt(node, 0x28u), floatAt(node, 0x2Cu), depth, level, end, share, changing);
                    if (n == 1)
                        for (uint32_t c = wordAt(node, 0xCu), i = 0; c && i < 32u && guest(rdram, c); ++i, c = wordAt(rdram + c, 8u))
                            std::fprintf(stderr, "[lod]   child %u %08x '%s': levels %02x\n", i, c, nameOf(rdram, c).c_str(), rdram[masks + i]);
                }
            }
            return true;
        }
        void switcherCull(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kSwitcherCull)
                closeEnded(rdram, getRegU32(ctx, 29));
            if (ctx->pc == kSwitcherCull && g_on.load(std::memory_order_relaxed))
            {
                Open o;
                if (openSwitcher(rdram, ctx, o))
                    g_open.push_back(std::move(o));
            }
            g_switcherCull(rdram, ctx, runtime);
            // (a call that stopped part-way is finished where it is entered again: closed only once it has returned)
            if (!g_open.empty() && ctx->pc == g_open.back().ra && getRegU32(ctx, 29) == g_open.back().sp)
            {
                close(rdram, g_open.back());
                g_open.pop_back();
            }
        }

        // ---- The level's loose objects (a barrel, a hut, a pillar, a door: taIncidentalObjectStreamlined) ----
        // They have one model, or a switcher of their own (above), and are left out from a distance on: the lesser of their level's
        // and 750 over the view's factor (0x2B2130), both F1's draw distance's. Over the last kBand of it they thin out the same way.
        constexpr uint32_t kObjectCull = TF_VA(0x0033FEE0u, 0x0033FED0u); // (a0 the object)
        constexpr uint32_t kViewFactor = 0x002B2130u;
        constexpr uint32_t kCameraNow = 0x006CF330u; // (the current taRenderingInfo; the same in PAL)
        constexpr float kObjectReach = 750.0f;
        float g_viewFactor = 0.0f; // (as the game last worked it out: the same for all of a view's objects)
        PS2Runtime::RecompiledFunction g_objectCull = nullptr, g_viewFactorOf = nullptr;
        void viewFactor(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ra = getRegU32(ctx, 31);
            const bool entered = ctx->pc == kViewFactor;
            g_viewFactorOf(rdram, ctx, runtime);
            if (entered && ctx->pc == ra)
                g_viewFactor = ctx->f[0];
        }
        bool openObject(const uint8_t *rdram, R5900Context *ctx, Open &o)
        {
            const uint32_t at = getRegU32(ctx, 4);
            const uint8_t *object = guest(rdram, at), *camera = guest(rdram, wordAt(rdram, kCameraNow));
            if (!object || !camera || object[0x174u] == 0u || !(g_viewFactor > 0.0f))
                return false;
            const uint32_t model = wordAt(object, 0x64u) ? wordAt(object, 0x64u) : wordAt(object, 4u), level = wordAt(object, 0x16Cu);
            if (!guest(rdram, model) || level >= static_cast<uint32_t>(kLevels))
                return false;
            const float end = std::min(floatAt(rdram + kDistances, 4u * level), kObjectReach / g_viewFactor), start = end * (1.0f - band());
            const float x = floatAt(camera, 0x40u) - floatAt(object, 0x40u), y = floatAt(camera, 0x44u) - floatAt(object, 0x44u),
                        z = floatAt(camera, 0x48u) - floatAt(object, 0x48u), distance = std::sqrt(x * x + y * y + z * z);
            if (!(end < kNoLimit) || !(distance > start) || !(distance < end))
                return false;
            const float share = held() >= 0.0f ? held() : (end - distance) / (end - start);
            o.children.push_back({model, Tag{share, 1u}});
            o.node = at;
            o.ra = getRegU32(ctx, 31);
            o.sp = getRegU32(ctx, 29);
            ++g_counts.objects;
            if (logging())
            {
                static std::unordered_map<uint32_t, int> told;
                if (int &n = told[at]; n < 2)
                {
                    ++n;
                    std::fprintf(stderr, "[lod] object %08x '%s': at %.1f of %.1f, share %.2f\n", at, nameOf(rdram, model).c_str(), distance, end, share);
                }
            }
            return true;
        }
        void objectCull(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kObjectCull)
            {
                closeEnded(rdram, getRegU32(ctx, 29));
                Open o;
                if (g_on.load(std::memory_order_relaxed) && openObject(rdram, ctx, o))
                    g_open.push_back(std::move(o));
            }
            g_objectCull(rdram, ctx, runtime);
            if (!g_open.empty() && ctx->pc == g_open.back().ra && getRegU32(ctx, 29) == g_open.back().sp)
            {
                close(rdram, g_open.back());
                g_open.pop_back();
            }
        }

        // vlSceneNodeInstance::Cull (a0 it): culls the model it stands for, whose nodes know nothing of it.
        constexpr uint32_t kInstanceCull = 0x002173D0u;
        PS2Runtime::RecompiledFunction g_instanceCull = nullptr;
        void instanceCull(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kInstanceCull && !g_open.empty())
            {
                closeEnded(rdram, getRegU32(ctx, 29));
                if (!g_open.empty()) // (of a piece that changes, or of an object)
                {
                    Open o;
                    o.node = getRegU32(ctx, 4);
                    o.ra = getRegU32(ctx, 31);
                    o.sp = getRegU32(ctx, 29);
                    o.instance = true;
                    g_open.push_back(std::move(o));
                }
            }
            g_instanceCull(rdram, ctx, runtime);
            if (!g_open.empty() && g_open.back().instance && ctx->pc == g_open.back().ra && getRegU32(ctx, 29) == g_open.back().sp)
                g_open.pop_back();
        }

        // What a node on its way to a list carries: the nearest above it that changes; an object that thins out holding a switcher
        // that changes too has the lesser of the two.
        Tag tagOf(const uint8_t *rdram, uint32_t node)
        {
            Tag found;
            size_t within = g_open.size(); // (the instances not gone through yet: those under it)
            for (int up = 0; up < 48 && node; ++up)
            {
                for (const Open &o : g_open)
                    for (const auto &[child, tag] : o.children)
                        if (child == node)
                        {
                            if (!found.side || (found.side == 3u && tag.side != 3u))
                                found = tag;
                            else if (found.side == 1u && tag.side == 1u)
                                found.share = std::min(found.share, tag.share);
                        }
                const uint8_t *n = guest(rdram, node);
                node = n ? wordAt(n, 4u) : 0u;
                while (!node && within) // (the top of a model that instances share: on from the one being culled)
                    if (const Open &o = g_open[--within]; o.instance)
                        node = o.node;
            }
            return found;
        }

        // The lists whose entries can be told apart as they are drawn (PAL: 0x360130 StaticSceneWorldSpace, 0x361630 StaticScene,
        // 0x2B7B10 taDisplayList and what is made from it), then the one that cannot (0x2B7230 SortPerNode, its own order).
        constexpr uint32_t kAdds[] = {TF_GA(0x00360140u), TF_GA(0x00361640u), 0x002B7B10u, 0x002B7230u};
        constexpr size_t kAddCount = sizeof(kAdds) / sizeof(kAdds[0]), kTold = 3;
        PS2Runtime::RecompiledFunction g_adds[kAddCount] = {};
        // The entry a list's Add made is read once the Add is over - or, stopped part-way, before the next one.
        struct Added
        {
            uint32_t list = 0, count = 0;
            Tag tag;
        } g_added;
        void noteEntry(const uint8_t *rdram)
        {
            const Added a = std::exchange(g_added, Added{});
            const uint8_t *l = a.list ? guest(rdram, a.list) : nullptr;
            if (!l || wordAt(l, 0x10u) == 0u || (wordAt(l, 0x10u) == a.count && a.tag.side)) // (nothing was added)
                return;
            const uint32_t entry = wordAt(l, 0x24u) + 0x10u + (wordAt(l, 0x10u) - 1u) * wordAt(l, 8u);
            if (a.tag.side)
                g_entries[entry] = a.tag, g_counts.tagged += a.tag.side != 3u;
            else
                g_entries.erase(entry); // (its block used again)
        }
        template <size_t I>
        void addToList(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kAdds[I])
            {
                noteEntry(rdram);
                closeEnded(rdram, getRegU32(ctx, 29));
            }
            if (ctx->pc != kAdds[I] || (g_open.empty() && g_entries.empty()))
            {
                g_adds[I](rdram, ctx, runtime);
                return;
            }
            const uint32_t list = getRegU32(ctx, 4), node = getRegU32(ctx, 5), ra = getRegU32(ctx, 31);
            const Tag tag = g_open.empty() ? Tag{} : tagOf(rdram, node);
            if (tag.side && tag.side != 3u && logging())
            {
                static std::unordered_map<uint32_t, int> told;
                if (int &n = told[node]; n < 1)
                {
                    ++n;
                    const uint8_t *p = guest(rdram, node);
                    std::fprintf(stderr, "[lod]   node %08x '%s' (side %u) on list %u, kind %zu (%08x)\n", node, nameOf(rdram, node).c_str(), tag.side,
                                 p ? wordAt(p, 0x4Cu) : 99u, I, guest(rdram, list) ? wordAt(rdram + list, 0u) : 0u);
                }
            }
            if (tag.side && tag.side != 3u && I >= kTold)
            {
                ++g_counts.whole;
                if (tag.side == 2u) // (its entry could not be told apart: as in the game, the level's own alone)
                {
                    ctx->pc = ra;
                    return;
                }
            }
            if (I < kTold)
                if (const uint8_t *l = guest(rdram, list))
                    g_added = Added{list, wordAt(l, 0x10u), tag};
            g_adds[I](rdram, ctx, runtime);
            if (ctx->pc == ra)
                noteEntry(rdram);
        }
        template <size_t... I>
        void wrapAdds(PS2Runtime &runtime, std::index_sequence<I...>)
        {
            const auto wrap = [&runtime](size_t i, PS2Runtime::RecompiledFunction with) {
                if ((g_adds[i] = runtime.lookupFunction(kAdds[i])) != nullptr)
                    runtime.registerFunction(kAdds[i], with);
            };
            (wrap(I, addToList<I>), ...);
        }

        void tell(const Tag &tag)
        {
            if (!tag.side && !g_drawing)
                return;
            g_drawing = tag.side != 0u;
            g_counts.drawn += tag.side == 1u || tag.side == 2u;
            nr::setLodShare(nr::LodShare{tag.side, tag.share, tag.piece, tag.levels, tag.level});
        }
        // The entry a render is at (0x35F890, 0x360CE0 and the like): its iterator lies in its frame - the list, the block, the
        // entry, the block's last one - and saved registers point into it. The word two before the entry's is the list's; the
        // last one's is not to be taken for it: a whole block, the ground with it, then had the last piece's share.
        uint32_t entryAt(const uint8_t *rdram, const R5900Context *ctx)
        {
            const uint32_t list = getRegU32(ctx, 4);
            for (int r = 16; r <= 23; ++r)
                if (const uint32_t at = getRegU32(ctx, r); at >= 0x00100000u && at < PS2_RAM_SIZE - 8u && !(at & 3u) && wordAt(rdram, at - 8u) == list)
                    return wordAt(rdram, at);
            return 0u;
        }
        PS2Runtime::RecompiledFunction g_entrySize = nullptr;
        void entrySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_added.list)
                noteEntry(rdram);
            if (g_drawing || !g_entries.empty())
            {
                const auto e = g_entries.find(entryAt(rdram, ctx));
                tell(e != g_entries.end() ? e->second : Tag{});
            }
            g_entrySize(rdram, ctx, runtime);
        }

        constexpr uint32_t kDrawList = 0x0020AE60u; // (one list drawn: a0 the display, a1 the list)
        PS2Runtime::RecompiledFunction g_drawList = nullptr;
        void drawList(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kDrawList && g_drawing) // (the list before it is over)
                tell(Tag{});
            g_drawList(rdram, ctx, runtime);
        }

        void addSettings()
        {
            ps2_settings::Setting s;
            s.key = "TF_LOD_DITHER";
            s.section = "Graphics";
            s.label = "Scenery change: plain to detailed";
            s.order = 43;
            s.help = "How the level's large pieces (a bridge, a temple, stairs) change from their plain far-away model to the "
                     "detailed one as you come nearer. Original: from one moment to the next, as on the PS2. Dithered: the "
                     "detailed one comes in over the plain one in a fine pattern of pixels; the cheapest of the two smooth "
                     "ways. Morph: the shapes themselves turn into each other - the most solid, and a little more work for the "
                     "graphics chip. With both, the small objects (barrels, huts, pillars) appear in the pattern. Live.";
            s.choices.push_back(ps2_settings::Choice{"0", "Original (PS2)"});
            s.choices.push_back(ps2_settings::Choice{"1", "Dithered"});
            s.choices.push_back(ps2_settings::Choice{"2", "Morph"});
            s.defaultValue = play_mode::ps2() ? "0" : graphics_driver::defaultFor("TF_LOD_DITHER", "2");
            s.apply = [](const std::string &value)
            {
                g_on.store(value != "0", std::memory_order_relaxed);
                nr::setLodMorph(value == "2");
                return true;
            };
            s.available = []()
            {
                const char *on = std::getenv("TF_NATIVE_RENDER");
                return ps2_settings::choice("TF_RENDERER") == "native" || (on && *on && *on != '0');
            };
            s.unavailableHelp = "Only for the native renderer (Display: Renderer).";
            ps2_settings::add(s);
        }
    }

    void endFrame(uint8_t *rdram)
    {
        ++g_frames;
        tell(Tag{});
        closeEnded(rdram, ~0u);
        g_added = Added{};
        g_entries.clear();
        if (logging() && ++g_counts.frames >= 120u)
        {
            std::fprintf(stderr, "[lod] a frame: %.1f pieces changing, %.1f objects thinning out, %.1f nodes shared out (%.1f could not be), %.1f drawn so\n", g_counts.switched / 120.0, g_counts.objects / 120.0,
                         g_counts.tagged / 120.0, g_counts.whole / 120.0, g_counts.drawn / 120.0);
            g_counts = Counts{};
        }
    }

    void install(PS2Runtime &runtime)
    {
        addSettings();
        const char *e = std::getenv("TF_LOD_DITHER");
        g_on.store(e && *e ? *e != '0' : !play_mode::ps2(), std::memory_order_relaxed);
        nr::setLodMorph(e && *e ? *e == '2' : ps2_settings::choice("TF_LOD_DITHER") == "2");
        g_switcherCull = runtime.lookupFunction(kSwitcherCull);
        g_entrySize = runtime.lookupFunction(kEntrySize);
        g_drawList = runtime.lookupFunction(kDrawList);
        if (!g_switcherCull || !g_entrySize || !g_drawList)
        {
            std::fprintf(stderr, "[lod] the level's switchers are not there: they change at once\n");
            g_on.store(false);
            return;
        }
        runtime.registerFunction(kSwitcherCull, switcherCull);
        runtime.registerFunction(kEntrySize, entrySize);
        runtime.registerFunction(kDrawList, drawList);
        if ((g_instanceCull = runtime.lookupFunction(kInstanceCull)) != nullptr)
            runtime.registerFunction(kInstanceCull, instanceCull);
        g_objectCull = runtime.lookupFunction(kObjectCull);
        g_viewFactorOf = runtime.lookupFunction(kViewFactor);
        if (g_objectCull && g_viewFactorOf)
        {
            runtime.registerFunction(kObjectCull, objectCull);
            runtime.registerFunction(kViewFactor, viewFactor);
        }
        wrapAdds(runtime, std::make_index_sequence<kAddCount>{});
    }
}
