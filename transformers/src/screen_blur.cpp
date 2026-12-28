// Motion blur: the game's own (TF_IMAGE_BLUR) and the port's for the transformations (TF_TRANSFORM_BLUR).
//
// The original's. When a frame ends (vlSupersamplingRenderScheme, slot 2: 0x244E10) the PS2 game mixes the picture it
// showed before into the new one (0x206A50, a blended copy) with the weight 0.5 x the render state's float 19, held
// between 0 and 1. The cameras set that float: 0.6 in the third person view (30% of the picture before), rising to about
// 1.3 in the aiming one. At 60 frames a second (0x6CD984 off, the port's PC mode) the game raises it to 1.1 itself: 55% twice
// is the 30% of one frame at 30, so the trail lasts the same. The copy is done with the GS's SCANMSK on, on every other
// line; the lines between then get as much of their neighbour, which already holds the mix: seen from a sofa a line and the
// next are one, and what stays of the picture before is (w + w x w) / 2. "Original" is that; "strong" is the whole w on every line.
// The native renderer never drew it: the copies are made with the display's buffers once the frame's list is closed, and are
// not among the frame's draws. Here the game's own weight is read as it makes the first copy, so whatever the game does with it -
// the aiming view, a cutscene without it, the films and loads that switch it off - the renderer does (nr_frame.cpp: runEcho),
// before the HUD is drawn and not after: the HUD stands still, and mixed with itself it is the same.
//
// The transformations'. The robot folds (state 13, its animation moved by hand: its phase, 0..1, given each frame to 0x2D87F0)
// and the vehicle stands in its place from one frame to the next, the first of state 8; back, the robot is there from the
// first frame of state 12, and then unfolds. A pulse of the same mix at that change, the picture before drawn a little outwards, melts
// one into the other: up with the end of the robot's folding, whole at the change, gone in a fifth of a second.
#include "screen_blur.h"

#include "camera_mode.h"
#include "game_version.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace screen_blur
{
    namespace
    {
        constexpr uint32_t kBlendSurface = 0x00206A50u; // (from, to, rect, rect, mode, weight)
        constexpr uint32_t kFromPicture = 0x00245054u;  // the return address of the copy from the picture before (0x244E10)
        constexpr uint32_t kSetPhase = 0x002D87F0u;     // (animation, phase)
        constexpr uint32_t kHalfRate = 0x006CD984u;     // a byte: 1 = the game's frames last two fields (30 a second on the console)
        constexpr uint32_t kStates = 0x80u, kStateAnimation = 0x50u;
        constexpr uint32_t kVehicle = 8u, kToRobot = 12u, kToVehicle = 13u;

        PS2Runtime::RecompiledFunction g_blend = nullptr, g_setPhase = nullptr;
        PS2Runtime *g_runtime = nullptr;
        std::atomic<int> g_image{-1};     // 0 off, 1 the original's, 2 strong; -1 not read yet (TF_IMAGE_BLUR)
        std::atomic<int> g_transform{-1}; // 0 off, 1 soft, 2 strong; -1 not read yet (TF_TRANSFORM_BLUR)
        int imageOf(const std::string &value) { return value == "original" ? 1 : value == "strong" ? 2 : 0; }
        int transformOf(const std::string &value) { return value == "off" ? 0 : value == "strong" ? 2 : 1; }
        // (the setting as the program started with it - settings.ini's lines are in the environment -, then as F1 changes it)
        int now(std::atomic<int> &setting, const char *key, int (*of)(const std::string &))
        {
            int v = setting.load(std::memory_order_relaxed);
            if (v < 0)
            {
                const char *e = std::getenv(key);
                int none = -1;
                setting.compare_exchange_strong(none, of(e ? e : ""));
                v = setting.load(std::memory_order_relaxed);
            }
            return v;
        }
        float g_weight = 0.0f;           // the game's, of the frame being made (its thread, as all below)
        float g_weightLasts = 1.0f;      // the time that weight is meant for, in sixtieths of a second (two for the console's 30)
        float g_phase = -1.0f;           // the folding's, this frame (-1: none)
        uint32_t g_state = ~0u;          // the player's state in the frame before
        float g_pulse = 0.0f;            // the transformation's blur now, 0..1
        uint64_t g_tick = 0u;

        uint32_t word(const uint8_t *rdram, uint32_t address)
        {
            uint32_t v = 0u;
            if (const uint8_t *p = getConstMemPtr(rdram, address))
                std::memcpy(&v, p, sizeof(v));
            return v;
        }
        bool logs()
        {
            static const bool on = std::getenv("TF_SCREEN_BLUR_LOG") != nullptr;
            return on;
        }

        void blendSurface(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kBlendSurface && getRegU32(ctx, 31) == kFromPicture)
            {
                g_weight = std::isfinite(ctx->f[12]) ? std::clamp(ctx->f[12], 0.0f, 1.0f) : 0.0f;
                const uint8_t *half = getConstMemPtr(rdram, kHalfRate);
                g_weightLasts = half && *half ? 2.0f : 1.0f;
            }
            g_blend(rdram, ctx, runtime);
        }

        void setPhase(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == kSetPhase)
            {
                if (camera_mode::stateId() == kToVehicle)
                {
                    const uint32_t object = word(rdram, camera_mode::stateActor() + kStates + 4u * kToVehicle);
                    if (object && word(rdram, object + kStateAnimation) == getRegU32(ctx, 4) && std::isfinite(ctx->f[12]))
                        g_phase = std::clamp(ctx->f[12], 0.0f, 1.0f);
                }
            }
            g_setPhase(rdram, ctx, runtime);
        }

        float smooth(float from, float to, float v)
        {
            const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }
    }

    Blur take(uint64_t tick)
    {
        Blur out;
        const uint64_t passed = tick > g_tick ? std::min<uint64_t>(tick - g_tick, 6u) : 1u;
        g_tick = tick;
        // (the frame's time in sixtieths of a second: a VBlank is half of one on a 120 Hz screen, or any other part)
        const float lasts = g_runtime ? static_cast<float>(static_cast<double>(passed) * static_cast<double>(g_runtime->eeScheduler().vblankPeriod().count()) /
                                                           static_cast<double>(EeScheduler::kConsoleVBlankPeriod.count()))
                                      : static_cast<float>(passed);
        const float game = g_weight;
        g_weight = 0.0f;
        const int image = now(g_image, "TF_IMAGE_BLUR", imageOf);
        if (image != 0)
        {
            // (a frame shorter than the one the weight is meant for keeps more of the picture before: the trail lasts the same at
            // any rate. A longer one - the game behind - keeps the weight, as on the console.)
            const float whole = image == 2 ? game : 0.5f * (game + game * game);
            out.weight = std::pow(whole, std::min(1.0f, lasts / g_weightLasts));
        }
        // (the pulse)
        const int transform = now(g_transform, "TF_TRANSFORM_BLUR", transformOf);
        const uint32_t state = camera_mode::stateId();
        const bool changed = (state == kVehicle && g_state == kToVehicle) || (state == kToRobot && g_state == kVehicle);
        const float phase = g_phase;
        g_phase = -1.0f;
        g_state = state;
        const float aim = changed ? 1.0f : state == kToVehicle && phase >= 0.0f ? 0.8f * smooth(0.6f, 0.9f, phase) : 0.0f;
        g_pulse = std::max(aim, g_pulse - lasts / 12.0f);
        out.keep = transform != 0 && (state == kVehicle || state == kToVehicle);
        if (transform != 0 && g_pulse > 0.0f)
        {
            // (what stays of the picture before after a sixtieth of a second, at the pulse's top; a frame that lasts more keeps less)
            const float top = transform == 2 ? 0.88f : 0.76f;
            const float weight = std::pow(top * g_pulse, lasts);
            if (weight > out.weight)
                out.weight = weight;
            out.zoom = (transform == 2 ? 0.030f : 0.016f) * g_pulse * lasts;
        }
        if (logs() && (phase >= 0.0f || g_pulse > 0.0f || tick % 60u < passed))
            std::fprintf(stderr, "[blur] tick %llu: the game's weight %.3f, state %u phase %.3f pulse %.2f -> %.3f zoom %.3f\n",
                         static_cast<unsigned long long>(tick), game, state, phase, g_pulse, out.weight, out.zoom);
        return out;
    }

    void addSettings()
    {
        const auto native = []() {
            const char *on = std::getenv("TF_NATIVE_RENDER");
            return ps2_settings::choice("TF_RENDERER") == "native" || (on && *on && *on != '0');
        };
        {
            ps2_settings::Setting s;
            s.key = "TF_IMAGE_BLUR";
            s.section = "Graphics";
            s.label = "Motion blur";
            s.order = 59;
            s.help = "The PS2 game leaves a little of the last picture in each new one: a light blur when the camera moves, stronger while "
                     "aiming. Original: as the console shows it. Strong: twice as visible. Off: every picture sharp.";
            s.choices = {{"off", "Off"}, {"original", "Original"}, {"strong", "Strong"}};
            s.defaultValue = "off";
            s.apply = [](const std::string &value) {
                g_image.store(imageOf(value), std::memory_order_relaxed);
                return true;
            };
            s.available = native;
            s.unavailableHelp = "Only for the native renderer (Display: Renderer).";
            ps2_settings::add(s);
        }
        {
            ps2_settings::Setting s;
            s.key = "TF_TRANSFORM_BLUR";
            s.section = "Graphics";
            s.label = "Blur when transforming";
            s.order = 60;
            s.help = "A short motion blur at the moment the robot turns into the vehicle, and back. The original game does not have it.";
            s.choices = {{"off", "Off"}, {"soft", "Soft"}, {"strong", "Strong"}};
            s.defaultValue = "soft";
            s.apply = [](const std::string &value) {
                g_transform.store(transformOf(value), std::memory_order_relaxed);
                return true;
            };
            s.available = native;
            s.unavailableHelp = "Only for the native renderer (Display: Renderer).";
            ps2_settings::add(s);
        }
    }

    void install(PS2Runtime &runtime)
    {
        g_runtime = &runtime;
        if ((g_blend = runtime.lookupFunction(kBlendSurface)) != nullptr)
            runtime.registerFunction(kBlendSurface, blendSurface);
        if ((g_setPhase = runtime.lookupFunction(kSetPhase)) != nullptr)
            runtime.registerFunction(kSetPhase, setPhase);
    }
}
