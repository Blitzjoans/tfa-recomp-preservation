// Hidden things left out (TF_OCCLUSION_CULL) and small far ones (TF_SMALL_OBJECTS): two settings of F1, both off unless the
// Low preset or the player turns them on.
//
// The game leaves out what lies outside the camera's view, and nothing else: whatever stands behind a cliff or a ruin is
// prepared, sent and then hidden by the depth test, triangle by triangle (Amazon on Low: 14-22% of the triangles; the start of
// Antarctica: 2,165 of 2,623 draws, a crowd behind the ice).
//
// Where: the scene's walk (0x20C3A0, one a scene and frame) tests each node against the view (0x2132D0; an animated actor's
// parts in 0x162E20) and puts each one that passes on its DRAW LIST (the node's +0x4C, 0..31 - the order the lists are drawn
// in), through the list's own Add (its vtable's third entry: a0 the list, a1 the node, a2 the node's matrix to the camera's
// space, a3 the planes it crosses). A node left out THERE is not drawn and nothing else changes: its visibility flags, its
// animation and the game's own code see it as before.
//
// How: the renderer reads the depth its 3D had once the opaque lists were drawn (0-13: characters, scenery - before the sky, the
// water, the trees, the see-through ones), as 64 x 64 blocks each with its FARTHEST depth, back from the GPU one to three frames
// later (nr_frame.cpp runOcclusion). A node is hidden when its bounding sphere, seen from THAT frame's camera, lies inside that
// picture and behind the farthest depth of every block it touches. The sphere is grown by what the camera moved since; what that
// picture did not show, a camera that jumped and an old picture count as visible.
#include "occlusion_cull.h"

#include "game_version.h"
#include "graphics_driver.h"
#include "play_mode.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_settings.h"
#include "nr_types.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace occlusion_cull
{
    namespace
    {
        constexpr uint32_t kSceneWalk = 0x0020C3A0u;        // vlSceneDisplay's walk: a0 the display, [a0+4] its state
        constexpr uint32_t kDrawList = 0x0020AE60u;         // one list drawn: a0 the display, a1 the list (0..31)
        constexpr uint32_t kOpaqueLists = 14u;              // (the lists before it write the depth and hide what is behind them)
        constexpr uint32_t kWorldToView = 0x1B0u;           // (the state's matrix, its rows: the walk's first)
        constexpr uint32_t kViewToScreen = 0x700006A0u;     // (scratchpad: the camera's space to the GS's screen)
        constexpr uint32_t kNodeCallReturn = 0x00213704u;   // (the Add called by the node's own walk, not by an actor's)
        constexpr float kDepthOfZ = 16.0f / 4294967296.0f;  // (the native depth: GS Z x 16 / 2^32)
        constexpr int kGrid = nr::OcclusionPicture::kSize;

        std::atomic<bool> g_on{false};
        std::atomic<float> g_small{1.0f}; // (x the console's own smallest size)

        bool envOn(const char *name)
        {
            const char *e = std::getenv(name);
            return e && *e && *e != '0';
        }

        // ---- What the GPU read back: the newest picture (render thread -> game thread) ----
        struct Picture
        {
            nr::OcclusionView view;
            nr::OcclusionPicture picture;
        };
        std::mutex g_mutex;
        std::shared_ptr<const Picture> g_newest;

        // ---- The walk going on (game thread) ----
        struct Walk
        {
            bool test = false;    // (a picture to test against)
            std::shared_ptr<const Picture> picture;
            float toOld[16] = {}; // this frame's camera space to the picture's
            float grow = 0.0f;    // (units: what the camera moved since)
        } g_walk;
        uint64_t g_serial = 1; // (the game's frames)

        // ---- This frame's view, for the renderer ----
        struct View
        {
            uint32_t display = 0;
            float view[16] = {}, before[16] = {};
            bool known = false, beforeKnown = false;
            uint32_t adds = 0; // (what this frame's walks put on its lists)
        } g_views[8]; // (the displays of a frame, by their address: the scene, its shadows' and reflections', a menu's)
        View *g_walked = nullptr;
        uint32_t g_scene = 0; // (the display with the most on its lists in the frame before: the scene)
        std::shared_ptr<nr::OcclusionView> g_frameView;
        bool g_markNext = false;

        struct Counts
        {
            uint64_t tested = 0, hidden = 0, outside = 0, tooNear = 0, small = 0, noPicture = 0, frames = 0;
            uint64_t seen = 0, agree = 0; // (visible ones: the nearest depth in their rect at or before their far side)
            uint64_t age = 0, aged = 0;
        } g_counts;
        bool logging()
        {
            static const bool on = envOn("TF_OCCLUSION_LOG");
            return on;
        }

        // (row vectors: p' = p x M)
        void multiply(const float a[16], const float b[16], float out[16])
        {
            float r[16];
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    r[4 * i + j] = a[4 * i] * b[j] + a[4 * i + 1] * b[4 + j] + a[4 * i + 2] * b[8 + j] + a[4 * i + 3] * b[12 + j];
            std::memcpy(out, r, sizeof(r));
        }
        bool invertAffine(const float m[16], float out[16])
        {
            const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
            const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
            if (!(std::fabs(det) > 1e-9f))
                return false;
            const float k = 1.0f / det;
            const float r[9] = {(e * i - f * h) * k, (c * h - b * i) * k, (b * f - c * e) * k, (f * g - d * i) * k, (a * i - c * g) * k,
                                (c * d - a * f) * k, (d * h - e * g) * k, (b * g - a * h) * k, (a * e - b * d) * k};
            for (int y = 0; y < 3; ++y)
            {
                for (int x = 0; x < 3; ++x)
                    out[4 * y + x] = r[3 * y + x];
                out[4 * y + 3] = 0.0f;
            }
            for (int x = 0; x < 3; ++x)
                out[12 + x] = -(m[12] * out[x] + m[13] * out[4 + x] + m[14] * out[8 + x]);
            out[15] = 1.0f;
            return true;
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

        // ---- The test ----
        enum class Verdict
        {
            Visible,
            Outside, // (partly out of the old picture: not known)
            TooNear,
            Hidden
        };
        Verdict verdictOf(const Walk &w, const float centre[3], float radius, bool counted = true)
        {
            const Picture &p = *w.picture;
            const float *t = w.toOld;
            const float c[3] = {centre[0] * t[0] + centre[1] * t[4] + centre[2] * t[8] + t[12],
                                centre[0] * t[1] + centre[1] * t[5] + centre[2] * t[9] + t[13],
                                centre[0] * t[2] + centre[1] * t[6] + centre[2] * t[10] + t[14]};
            const float r = radius * 1.05f + w.grow;
            if (c[2] - r < 1.0f)
                return Verdict::TooNear;
            const float *s = p.view.screen;
            float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, nearest = 0.0f, farthest = 1e30f;
            for (int k = 0; k < 8; ++k)
            {
                const float q[3] = {c[0] + (k & 1 ? r : -r), c[1] + (k & 2 ? r : -r), c[2] + (k & 4 ? r : -r)};
                const float d = q[0] * s[3] + q[1] * s[7] + q[2] * s[11] + s[15];
                if (!(d > 1e-4f))
                    return Verdict::TooNear;
                const float i = 1.0f / d;
                const float x = (q[0] * s[0] + q[1] * s[4] + q[2] * s[8] + s[12]) * i, y = (q[0] * s[1] + q[1] * s[5] + q[2] * s[9] + s[13]) * i,
                            z = (q[0] * s[2] + q[1] * s[6] + q[2] * s[10] + s[14]) * i;
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                nearest = std::max(nearest, z), farthest = std::min(farthest, z);
            }
            const float kx = static_cast<float>(kGrid) / p.picture.width, ky = static_cast<float>(kGrid) / p.picture.height;
            const float u0 = (x0 - p.picture.originX) * kx, u1 = (x1 - p.picture.originX) * kx, v0 = (y0 - p.picture.originY) * ky,
                        v1 = (y1 - p.picture.originY) * ky;
            if (u0 < 0.0f || v0 < 0.0f || u1 > static_cast<float>(kGrid) || v1 > static_cast<float>(kGrid))
                return Verdict::Outside;
            const int a = std::max(0, static_cast<int>(u0 - 0.25f)), b = std::min(kGrid - 1, static_cast<int>(u1 + 0.25f)),
                      e = std::max(0, static_cast<int>(v0 - 0.25f)), f = std::min(kGrid - 1, static_cast<int>(v1 + 0.25f));
            const float limit = nearest * kDepthOfZ * 1.0002f;
            const float *depth = p.picture.farthest;
            if (counted && logging())
            {
                // (a check of the two spaces: what is drawn has depths between its sphere's near and far side somewhere in its rect)
                bool within = false;
                for (int y = e; y <= f && !within; ++y)
                    for (int x = a; x <= b && !within; ++x)
                        within = depth[y * kGrid + x] <= limit && depth[y * kGrid + x] >= farthest * kDepthOfZ;
                ++g_counts.seen;
                g_counts.agree += within;
            }
            for (int y = e; y <= f; ++y)
                for (int x = a; x <= b; ++x)
                    if (depth[y * kGrid + x] <= limit) // (larger = nearer: something farther than the sphere's front shows here)
                        return Verdict::Visible;
            return Verdict::Hidden;
        }

        // ---- TF_OCCLUSION_LOG=1: what was left out, tested again against its OWN frame's depth once that is back ----
        // A sphere that shows there may have been missed in that picture (its box is larger than the thing in it, so this counts
        // too many, never too few).
        struct LeftOut
        {
            uint32_t node, list;
            float centre[3], radius;
        };
        struct FrameLeftOut
        {
            uint64_t serial = 0;
            std::vector<LeftOut> nodes;
        } g_left[32]; // (under g_mutex)
        uint64_t g_checked = 0, g_shown = 0, g_checkedFrames = 0, g_shownFrames = 0, g_shownCharacters = 0;
        void noteLeftOut(uint32_t node, uint32_t list, const float centre[3], float radius)
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            FrameLeftOut &f = g_left[g_serial % 32u];
            if (f.serial != g_serial)
                f.serial = g_serial, f.nodes.clear();
            f.nodes.push_back(LeftOut{node, list, {centre[0], centre[1], centre[2]}, radius});
        }
        void checkLeftOut(const std::shared_ptr<const Picture> &p) // (g_mutex held)
        {
            const FrameLeftOut &f = g_left[p->view.serial % 32u];
            if (f.serial != p->view.serial || p->picture.moment < 0.999f)
                return;
            Walk own;
            own.picture = p;
            own.toOld[0] = own.toOld[5] = own.toOld[10] = own.toOld[15] = 1.0f;
            uint64_t shown = 0;
            for (const LeftOut &n : f.nodes)
                if (verdictOf(own, n.centre, n.radius, false) == Verdict::Visible)
                {
                    ++shown;
                    g_shownCharacters += n.list >= 4u && n.list <= 9u;
                    if (static int told = 0; told < 40)
                    {
                        ++told;
                        std::fprintf(stderr, "[occlusion] frame %llu: node %08x (list %u, %.1f away, radius %.2f) may have shown while left out\n",
                                     static_cast<unsigned long long>(f.serial), n.node, n.list, n.centre[2], n.radius);
                    }
                }
            g_checked += f.nodes.size(), g_shown += shown, ++g_checkedFrames, g_shownFrames += shown > 0;
            if (g_checkedFrames % 300u == 0u)
                std::fprintf(stderr, "[occlusion] check: %llu left out in %llu frames, %llu of them (in %llu frames; %llu characters' parts) may have shown\n",
                             static_cast<unsigned long long>(g_checked), static_cast<unsigned long long>(g_checkedFrames),
                             static_cast<unsigned long long>(g_shown), static_cast<unsigned long long>(g_shownFrames), static_cast<unsigned long long>(g_shownCharacters));
        }

        // Whether a node being put on a list is left out.
        bool leftOut(const uint8_t *rdram, R5900Context *ctx)
        {
            const float times = g_small.load(std::memory_order_relaxed);
            const bool small = times > 1.0f && getRegU32(ctx, 31) == kNodeCallReturn; // (scenery alone: an actor's parts are the game's)
            if (!g_walk.test && !small)
                return false;
            const uint8_t *node = guest(rdram, getRegU32(ctx, 5));
            const uint8_t *matrix = guest(rdram, getRegU32(ctx, 6));
            if (!node || !matrix)
                return false;
            const float radius = floatAt(node, 0x3Cu);
            if (!(radius > 0.0f && radius < 1e6f)) // (no sphere of its own: the game does not test it either)
                return false;
            const uint32_t list = wordAt(node, 0x4Cu);
            float m[16], centre[3];
            std::memcpy(m, matrix, sizeof(m));
            const float s[3] = {floatAt(node, 0x30u), floatAt(node, 0x34u), floatAt(node, 0x38u)};
            for (int i = 0; i < 3; ++i)
                centre[i] = s[0] * m[i] + s[1] * m[4 + i] + s[2] * m[8 + i] + m[12 + i];
            if (small && list <= 15u && list != 10u)
            {
                // (the game's own test - radius under k x the view's scale x the depth, 0x213524 - asked again with a larger k)
                const uint8_t *gp = guest(rdram, getRegU32(ctx, 28) - 0x464Cu);
                const uint8_t *walk = gp ? guest(rdram, wordAt(gp, 0u)) : nullptr;
                if (walk && centre[2] > 0.0f && radius < times * floatAt(walk, 0x2Cu) * centre[2])
                {
                    ++g_counts.small;
                    return true;
                }
            }
            // (the sky, and the effects that read the picture behind them, are never tested)
            if (!g_walk.test || list == 16u || list == 24u || list == 25u || list > 28u)
                return false;
            float scale = 0.0f;
            for (int row = 0; row < 3; ++row)
                scale = std::max(scale, m[4 * row] * m[4 * row] + m[4 * row + 1] * m[4 * row + 1] + m[4 * row + 2] * m[4 * row + 2]);
            const float size = radius * std::sqrt(scale);
            // (characters move while the picture is on its way, and a whole one showing late is noticed: more room for theirs)
            const bool character = (list >= 4u && list <= 9u) || (list >= 26u && list <= 28u);
            const Verdict v = verdictOf(g_walk, centre, character ? size * 1.25f + 2.0f : size);
            if (logging())
            {
                if (v == Verdict::Hidden)
                    noteLeftOut(getRegU32(ctx, 5), list, centre, size);
                ++g_counts.tested;
                g_counts.outside += v == Verdict::Outside;
                g_counts.tooNear += v == Verdict::TooNear;
                g_counts.hidden += v == Verdict::Hidden;
            }
            return v == Verdict::Hidden;
        }

        // The lists' Add functions (PAL: 0x35F7D0 taDisplayList_StaticSceneProxy, 0x360130 StaticScene, 0x361630
        // StaticSceneWorldSpace, 0x4B9780 CreatureEffects, 0x5A81A0 the plain ones', 0x2B7B10 taDisplayList, 0x2B7230 SortPerNode).
        // Not the dispatchers and proxies (0x2B7580, 0x2B7790: they pass the node on to one of these) nor the sky's (0x353300).
        constexpr uint32_t kAdds[] = {TF_GA(0x0035F7E0u), TF_GA(0x00360140u), TF_GA(0x00361640u), TF_GA(0x004B97A0u),
                                      TF_GA(0x005A81C0u), 0x002B7B10u, 0x002B7230u};
        constexpr size_t kAddCount = sizeof(kAdds) / sizeof(kAdds[0]);
        PS2Runtime::RecompiledFunction g_adds[kAddCount] = {};
        template <size_t I>
        void addToList(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kAdds[I])
            {
                if (g_walked)
                    ++g_walked->adds;
                if (leftOut(rdram, ctx))
                {
                    ctx->pc = getRegU32(ctx, 31);
                    return;
                }
            }
            g_adds[I](rdram, ctx, runtime);
        }
        template <size_t I>
        void wrapAdd(PS2Runtime &runtime)
        {
            g_adds[I] = runtime.lookupFunction(kAdds[I]);
            if (g_adds[I])
                runtime.registerFunction(kAdds[I], addToList<I>);
        }
        template <size_t... I>
        void wrapAdds(PS2Runtime &runtime, std::index_sequence<I...>)
        {
            (wrapAdd<I>(runtime), ...);
        }

        View *viewOf(uint32_t display)
        {
            for (View &v : g_views)
                if (v.display == display)
                    return &v;
            static size_t next = 0;
            View &v = g_views[next++ % 8u];
            v = View{};
            v.display = display;
            return &v;
        }

        PS2Runtime::RecompiledFunction g_sceneWalk = nullptr;
        void sceneWalk(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kSceneWalk)
            {
                const uint32_t display = getRegU32(ctx, 4);
                Walk &w = g_walk;
                w.test = false;
                w.picture.reset();
                g_walked = nullptr;
                const uint8_t *d = guest(rdram, display);
                const uint8_t *state = d ? guest(rdram, wordAt(d, 4u)) : nullptr;
                if (g_on.load(std::memory_order_relaxed) && state)
                {
                    View &v = *viewOf(display);
                    std::memcpy(v.before, v.view, sizeof(v.before));
                    v.beforeKnown = v.known;
                    std::memcpy(v.view, state + kWorldToView, sizeof(v.view));
                    for (int row = 0; row < 4; ++row)
                        v.view[4 * row + 3] = row == 3 ? 1.0f : 0.0f; // (the game leaves the last column unset)
                    v.known = true;
                    g_walked = &v;
                    {
                        std::lock_guard<std::mutex> lock(g_mutex);
                        w.picture = g_newest;
                    }
                    float back[16], oldBack[16];
                    if (w.picture && w.picture->view.display == display && g_serial <= w.picture->view.serial + 8u &&
                        invertAffine(v.view, back) && invertAffine(w.picture->view.view, oldBack))
                    {
                        multiply(back, w.picture->view.view, w.toOld);
                        const float e[3] = {back[12] - oldBack[12], back[13] - oldBack[13], back[14] - oldBack[14]};
                        const float moved = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                        w.grow = 0.1f + 2.0f * moved;
                        w.test = moved < 6.0f; // (further in a few frames: a cut, a respawn)
                        g_counts.age += g_serial - w.picture->view.serial;
                        ++g_counts.aged;
                    }
                    else
                        ++g_counts.noPicture;
                }
            }
            g_sceneWalk(rdram, ctx, runtime);
        }

        PS2Runtime::RecompiledFunction g_drawList = nullptr;
        void drawList(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kDrawList && getRegU32(ctx, 5) == kOpaqueLists && !g_frameView && getRegU32(ctx, 4) == g_scene &&
                g_on.load(std::memory_order_relaxed))
            {
                // (The scene's opaque lists are drawn: its camera, for the frame's picture.)
                const uint32_t display = getRegU32(ctx, 4);
                const View *v = nullptr;
                for (const View &k : g_views)
                    if (k.display == display && k.known)
                        v = &k;
                const uint8_t *screen = getConstMemPtr(rdram, kViewToScreen);
                if (v && screen)
                {
                    auto out = std::make_shared<nr::OcclusionView>();
                    out->display = display;
                    out->serial = g_serial;
                    std::memcpy(out->view, v->view, sizeof(out->view));
                    std::memcpy(out->before, v->beforeKnown ? v->before : v->view, sizeof(out->before));
                    std::memcpy(out->screen, screen, sizeof(out->screen));
                    g_frameView = std::move(out);
                    g_markNext = true;
                }
            }
            g_drawList(rdram, ctx, runtime);
        }

        void addSettings()
        {
            {
                ps2_settings::Setting s;
                s.key = "TF_OCCLUSION_CULL";
                s.section = "Graphics";
                s.label = "Hidden objects";
                s.order = 45;
                s.help = "What stands behind a cliff, a wall or a ruin. Drawn: everything in the camera's view is drawn, as on the "
                         "console, even where something nearer covers it. Skipped: what was fully covered in the last pictures is "
                         "left out until it can come into view - less work for the processor and the graphics card, most where the "
                         "scenery is dense. If something shows up a moment late as you turn a corner, set it to Drawn.";
                s.choices.push_back(ps2_settings::Choice{"0", "Drawn"});
                s.choices.push_back(ps2_settings::Choice{"1", "Skipped"});
                s.defaultValue = play_mode::ps2() ? "0" : graphics_driver::defaultFor("TF_OCCLUSION_CULL", "0");
                s.apply = [](const std::string &value)
                {
                    g_on.store(value == "1");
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
            {
                ps2_settings::Setting s;
                s.key = "TF_SMALL_OBJECTS";
                s.section = "Graphics";
                s.label = "Tiny distant objects";
                s.order = 45;
                s.help = "How small a piece of scenery may get in the distance before it is no longer drawn. The console's: the "
                         "game's own limit. The others drop stones, plants and props sooner, while they are still a few pixels "
                         "tall. Enemies, characters and pickups always keep the game's limit.";
                s.choices.push_back(ps2_settings::Choice{"1", "The console's"});
                s.choices.push_back(ps2_settings::Choice{"1.5", "Dropped a little sooner"});
                s.choices.push_back(ps2_settings::Choice{"2", "Dropped sooner"});
                s.choices.push_back(ps2_settings::Choice{"3", "Dropped much sooner"});
                s.defaultValue = play_mode::ps2() ? "1" : graphics_driver::defaultFor("TF_SMALL_OBJECTS", "1");
                s.apply = [](const std::string &value)
                {
                    g_small.store(std::clamp(static_cast<float>(std::atof(value.c_str())), 1.0f, 8.0f));
                    return true;
                };
                ps2_settings::add(s);
            }
        }
    }

    bool takeOpaqueEnd()
    {
        if (!g_markNext)
            return false;
        g_markNext = false;
        return true;
    }

    std::shared_ptr<const nr::OcclusionView> endFrame()
    {
        ++g_serial;
        {
            const View *most = nullptr;
            for (const View &v : g_views)
                if (v.display && (!most || v.adds > most->adds))
                    most = &v;
            if (static int told = 0; logging() && told < 12 && most && most->adds > 50u && g_serial % 60u == 0u)
            {
                ++told;
                for (const View &v : g_views)
                    if (v.display)
                        std::fprintf(stderr, "[occlusion] display %08x: %u on its lists%s\n", v.display, v.adds, v.display == g_scene ? " (the scene)" : "");
            }
            g_scene = most && most->adds ? most->display : 0u;
            for (View &v : g_views)
                v.adds = 0;
            g_walked = nullptr;
        }
        // (nothing drawn after the opaque lists: no place to read the depth at, no view asked for)
        std::shared_ptr<const nr::OcclusionView> out;
        if (!g_markNext)
            out = std::move(g_frameView);
        g_frameView.reset();
        g_markNext = false;
        if (logging() && ++g_counts.frames >= 120u)
        {
            const Counts &c = g_counts;
            std::fprintf(stderr, "[occlusion] a frame: %.1f nodes tested, %.1f hidden, %.1f partly outside the old picture, %.1f too near; %.1f small ones left "
                                 "out; %llu of %llu walks without a picture, its age %.1f frames; %.1f%% with their own depth in their rect\n",
                         c.tested / 120.0, c.hidden / 120.0, c.outside / 120.0, c.tooNear / 120.0, c.small / 120.0,
                         static_cast<unsigned long long>(c.noPicture), static_cast<unsigned long long>(c.noPicture + c.aged),
                         c.aged ? static_cast<double>(c.age) / static_cast<double>(c.aged) : 0.0,
                         c.seen ? 100.0 * static_cast<double>(c.agree) / static_cast<double>(c.seen) : 0.0);
            g_counts = Counts{};
        }
        return out;
    }

    void deliver(const nr::OcclusionView &view, const nr::OcclusionPicture &picture)
    {
        if (static int told = 0; logging() && told < 3)
        {
            ++told;
            std::fprintf(stderr, "[occlusion] depth of frame %llu back: origin %g,%g size %gx%g moment %g; blocks 0,0 %g, 32,32 %g, 32,60 %g\n",
                         static_cast<unsigned long long>(view.serial), picture.originX, picture.originY, picture.width, picture.height, picture.moment,
                         picture.farthest[0], picture.farthest[32 * 64 + 32], picture.farthest[60 * 64 + 32]);
        }
        auto p = std::make_shared<Picture>();
        p->view = view;
        p->picture = picture;
        // (the camera of the picture drawn: between the frame before's and this one's, then the picture's own turn - view_turn.h)
        if (picture.moment < 0.999f)
            for (int i = 0; i < 16; ++i)
                p->view.view[i] = view.before[i] + (view.view[i] - view.before[i]) * picture.moment;
        multiply(view.screen, picture.turn, p->view.screen);
        std::lock_guard<std::mutex> lock(g_mutex);
        if (logging())
            checkLeftOut(p);
        g_newest = std::move(p);
    }

    void install(PS2Runtime &runtime)
    {
        addSettings();
        g_on.store(envOn("TF_OCCLUSION_CULL"));
        if (const char *e = std::getenv("TF_SMALL_OBJECTS"); e && *e)
            g_small.store(std::clamp(static_cast<float>(std::atof(e)), 1.0f, 8.0f));
        g_sceneWalk = runtime.lookupFunction(kSceneWalk);
        g_drawList = runtime.lookupFunction(kDrawList);
        if (!g_sceneWalk || !g_drawList)
        {
            std::fprintf(stderr, "[occlusion] the scene's walk is not there: nothing left out\n");
            return;
        }
        runtime.registerFunction(kSceneWalk, sceneWalk);
        runtime.registerFunction(kDrawList, drawList);
        wrapAdds(runtime, std::make_index_sequence<kAddCount>{});
    }
}
