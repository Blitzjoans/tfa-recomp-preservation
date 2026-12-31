// The CRT filter's drawing (nr_crt.h): in OpenGL with raylib, or by the backend where it presents the window itself (Vulkan).

#include "nr_crt.h"

#include "nr_backend.h"
#include "nr_frame.h"
#include "phone.h"

#include "runtime/ps2_platform.h" // (no OpenGL under SDL3)

#include "raylib.h"
#include "rlgl.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace nr::crt
{
    namespace
    {
        const char *const kPrelude = R"(#version 330
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define lerp mix
#define frac fract
#define saturate(x) clamp(x, 0.0, 1.0)
in vec2 fragTexCoord;
out vec4 finalColor;
uniform sampler2D texture0;
uniform sampler2D texture1;
uniform vec4 k[16];
#define SAMPLE0(uv) textureLod(texture0, uv, 0.0)
#define SAMPLE1(uv) textureLod(texture1, uv, 0.0)
)";
        const char *const kBody =
#include "nr_crt_body.inc"
            ;

        Shader g_shaders[kPasses]{};
        int g_kLoc[kPasses] = {}, g_haloLoc = -1;
        RenderTexture2D g_pictures[kPasses - 1]{};
        bool g_tried = false, g_ok = false;

        bool ready()
        {
            if (g_tried)
                return g_ok;
            g_tried = true;
            if (ps2_platform::sdl3()) // (SDL3's window has no OpenGL)
            {
                std::fprintf(stderr, "[native render] CRT filter: not in this window (SDL3 without Vulkan)\n");
                return false;
            }
            std::string body = kBody;
            // (TF_CRT_BODY=<file>: the passes read from there instead, for trying a change without a build)
            if (const char *file = std::getenv("TF_CRT_BODY"); file && *file)
                if (std::ifstream in(file, std::ios::binary); in)
                {
                    body.assign(std::istreambuf_iterator<char>(in), {});
                    const size_t from = body.find("R\"CRT("), to = body.rfind(")CRT\"");
                    if (from != std::string::npos && to != std::string::npos)
                        body = body.substr(from + 6u, to - from - 6u);
                }
            g_ok = true;
            const unsigned int fallback = rlGetShaderIdDefault();
            for (int p = 0; p < kPasses; ++p)
            {
                const std::string text = std::string(kPrelude) + body + "void main() { finalColor = " + kPassNames[p] + "(fragTexCoord); }\n";
                g_shaders[p] = LoadShaderFromMemory(nullptr, text.c_str());
                g_ok = g_ok && g_shaders[p].id != 0u && g_shaders[p].id != fallback;
                g_kLoc[p] = GetShaderLocation(g_shaders[p], "k");
                if (g_kLoc[p] < 0)
                    g_kLoc[p] = GetShaderLocation(g_shaders[p], "k[0]");
            }
            g_haloLoc = GetShaderLocation(g_shaders[kScreen], "texture1");
            std::fprintf(stderr, "[native render] CRT filter: %s\n", g_ok ? "ready" : "its shaders did not build - the picture is shown without it");
            return g_ok;
        }

        bool sized(RenderTexture2D &rt, Size size)
        {
            if (rt.id != 0u && rt.texture.width == size.w && rt.texture.height == size.h)
                return true;
            if (rt.id != 0u)
                UnloadRenderTexture(rt);
            rt = LoadRenderTexture(size.w, size.h);
            if (rt.id == 0u)
                return false;
            SetTextureFilter(rt.texture, TEXTURE_FILTER_BILINEAR);
            SetTextureWrap(rt.texture, TEXTURE_WRAP_CLAMP);
            return true;
        }
    }

    bool draw(unsigned int texture, int width, int height, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh, int lines)
    {
        // (in the pixels of the window's images, which on a phone are fewer than the window's: nr_frame.h)
        const float share = frame::windowShare();
        const int ow = static_cast<int>(std::lround(dw * share)), oh = static_cast<int>(std::lround(dh * share));
        if (!on() || !texture || width <= 8 || height <= 8 || sw < 1.0f || sh < 1.0f || ow < 64 || oh < 64) // (the 4 x 4 black of a start: as it is)
            return false;
        const float src[4] = {sx, sy, sw, sh};
        if (lines <= 0)
            lines = static_cast<int>(std::lround(static_cast<float>(g_lines.load(std::memory_order_relaxed)) * std::min(sh / static_cast<float>(height), 1.0f)));
        lines = std::clamp(lines, 64, 576);
        // (whole pixels of the window: the mask is laid on them)
        const Rectangle dst{std::round(dx * share) / share, std::round(dy * share) / share, static_cast<float>(ow) / share, static_cast<float>(oh) / share};
        static const bool byBackend = backend().presentsWindow();
        if (byBackend)
        {
            unsigned int shown = 0u;
            if (!backend().crtWindowPicture(texture, width, height, src, ow, oh, lines, shown))
                return false;
            const Texture2D picture{shown, ow, oh, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
            DrawTexturePro(picture, Rectangle{0.0f, 0.0f, static_cast<float>(ow), static_cast<float>(oh)}, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
            return true;
        }
        if (!ready())
            return false;
        for (int p = 0; p < kPasses - 1; ++p)
            if (!sized(g_pictures[p], sizeOf(static_cast<Pass>(p), ow, oh, lines)))
                return false;
        Constants c[kPasses];
        constants(src, width, height, ow, oh, lines, true, phone::on(), share, c);
        // (each pass is drawn as a whole picture: the shaders do their own reading, from the place across and down alone)
        const auto pass = [&](int p, Texture2D from, const Rectangle &to)
        {
            BeginShaderMode(g_shaders[p]);
            SetShaderValueV(g_shaders[p], g_kLoc[p], c[p].k, SHADER_UNIFORM_VEC4, 16);
            if (p == kScreen)
                SetShaderValueTexture(g_shaders[p], g_haloLoc, g_pictures[kGlowDown].texture);
            DrawTexturePro(from, Rectangle{0.0f, 0.0f, static_cast<float>(from.width), static_cast<float>(from.height)}, to, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
            EndShaderMode();
        };
        for (int p = 0; p < kPasses - 1; ++p)
        {
            const Texture2D from = p == kTv ? Texture2D{texture, width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8} : g_pictures[p - 1].texture;
            BeginTextureMode(g_pictures[p]);
            pass(p, from, Rectangle{0.0f, 0.0f, static_cast<float>(g_pictures[p].texture.width), static_cast<float>(g_pictures[p].texture.height)});
            EndTextureMode();
        }
        pass(kScreen, g_pictures[kSignal].texture, dst);
        return true;
    }
}
