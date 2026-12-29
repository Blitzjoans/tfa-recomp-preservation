// The F1 menu's logo: menu_logo.h.
//
// The picture is compiled in (logo.cmake: a PNG of the disc's ARMADALOGO, four times its size), or, in a program without the
// game in it, read from the pictures made on the player's device (disc_art.h). It is shown through a texture of
// ImGui's own kind (ImTextureData), so whatever draws the menu - the D3D12 or Vulkan overlay, raylib - takes it as it takes the
// fonts. It is resized here to the exact pixels it covers, so it is sharp at every window size and needs no mip levels.
#include "menu_logo.h"

#if defined(PS2X_ENABLE_DEBUG_UI) && (defined(TF_MENU_LOGO_FILE) || defined(PS2X_GAME_MODULE))

#include "disc_art.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "raylib.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace menu_logo
{
    namespace
    {
#if defined(TF_MENU_LOGO_FILE)
        const unsigned char kPng[] = {
#include TF_MENU_LOGO_FILE
        };
        Image picture() { return LoadImageFromMemory(".png", kPng, static_cast<int>(sizeof(kPng))); }
#else
        Image picture()
        {
            const std::filesystem::path file = disc_art::picture("logo.png");
            return file.empty() ? Image{} : LoadImage(setup_disc::text(file).c_str());
        }
#endif
        // (the texture's size: a logo larger than this is stretched)
        constexpr int kWidth = 1024, kHeight = 256;

        struct Source
        {
            int width = 0, height = 0;
            std::vector<float> pixels; // (RGBA, the colours times the alpha)
        };
        const Source &source()
        {
            static const Source s = [] {
                Source out;
                Image image = picture();
                if (!image.data)
                {
                    std::fprintf(stderr, "[mod menu] the logo could not be read: the word is shown instead\n");
                    return out;
                }
                ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                out.width = image.width;
                out.height = image.height;
                const unsigned char *p = static_cast<const unsigned char *>(image.data);
                out.pixels.resize(static_cast<size_t>(out.width) * out.height * 4u);
                for (size_t i = 0; i < out.pixels.size(); i += 4u)
                {
                    const float a = p[i + 3u] / 255.0f;
                    for (size_t c = 0; c < 3u; ++c)
                        out.pixels[i + c] = p[i + c] * a;
                    out.pixels[i + 3u] = p[i + 3u];
                }
                UnloadImage(image);
                return out;
            }();
            return s;
        }

        // The picture at w x h: each pixel the mean of what it covers (enlarged: between the four nearest).
        void resize(const Source &s, int w, int h, uint8_t *out, int pitch)
        {
            const auto weights = [](int from, int to)
            {
                std::vector<std::vector<std::pair<int, float>>> all(static_cast<size_t>(to));
                const float step = static_cast<float>(from) / static_cast<float>(to), reach = std::max(step, 1.0f);
                for (int i = 0; i < to; ++i)
                {
                    const float centre = (static_cast<float>(i) + 0.5f) * step - 0.5f;
                    float sum = 0.0f;
                    auto &list = all[static_cast<size_t>(i)];
                    for (int k = static_cast<int>(std::floor(centre - reach)); k <= static_cast<int>(std::ceil(centre + reach)); ++k)
                    {
                        const float weight = 1.0f - std::fabs(static_cast<float>(k) - centre) / reach; // (a tent)
                        if (weight <= 0.0f)
                            continue;
                        list.emplace_back(std::clamp(k, 0, from - 1), weight);
                        sum += weight;
                    }
                    for (auto &e : list)
                        e.second /= sum;
                }
                return all;
            };
            const auto across = weights(s.width, w), down = weights(s.height, h);
            std::vector<float> rows(static_cast<size_t>(w) * s.height * 4u, 0.0f);
            for (int y = 0; y < s.height; ++y)
                for (int x = 0; x < w; ++x)
                    for (const auto &[k, weight] : across[static_cast<size_t>(x)])
                        for (size_t c = 0; c < 4u; ++c)
                            rows[(static_cast<size_t>(y) * w + x) * 4u + c] += s.pixels[(static_cast<size_t>(y) * s.width + k) * 4u + c] * weight;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    float v[4] = {};
                    for (const auto &[k, weight] : down[static_cast<size_t>(y)])
                        for (size_t c = 0; c < 4u; ++c)
                            v[c] += rows[(static_cast<size_t>(k) * w + x) * 4u + c] * weight;
                    uint8_t *o = out + static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 4u;
                    const float back = v[3] > 0.5f ? 255.0f / v[3] : 0.0f;
                    for (size_t c = 0; c < 3u; ++c)
                        o[c] = static_cast<uint8_t>(std::clamp(v[c] * back + 0.5f, 0.0f, 255.0f));
                    o[3] = static_cast<uint8_t>(std::clamp(v[3] + 0.5f, 0.0f, 255.0f));
                }
        }

        ImTextureData *g_texture = nullptr;
        int g_madeWidth = 0, g_madeHeight = 0;
    }

    float widthAt(float height)
    {
        const Source &s = source();
        return s.height > 0 ? height * static_cast<float>(s.width) / static_cast<float>(s.height) : 0.0f;
    }

    bool draw(ImDrawList *list, float x, float y, float height)
    {
        const Source &s = source();
        if (s.height <= 0 || height < 4.0f)
            return false;
        const float width = widthAt(height);
        const int w = std::clamp(static_cast<int>(width + 0.5f), 1, kWidth), h = std::clamp(static_cast<int>(height + 0.5f), 1, kHeight);
        if (!g_texture)
        {
            g_texture = IM_NEW(ImTextureData)();
            g_texture->Create(ImTextureFormat_RGBA32, kWidth, kHeight);
            g_texture->UniqueID = 0x10000000; // (the font atlas counts its own up from 1)
            g_texture->UseColors = true;
            g_texture->SetStatus(ImTextureStatus_WantCreate);
            ImGui::RegisterUserTexture(g_texture);
        }
        // (a new size waits until the texture made last has been taken)
        const bool waiting = g_texture->Status == ImTextureStatus_WantUpdates;
        if ((w != g_madeWidth || h != g_madeHeight) && !waiting)
        {
            uint8_t *pixels = static_cast<uint8_t *>(g_texture->GetPixels());
            std::fill(pixels, pixels + static_cast<size_t>(g_texture->GetPitch()) * kHeight, uint8_t{0});
            resize(s, w, h, pixels, g_texture->GetPitch());
            g_madeWidth = w;
            g_madeHeight = h;
            ImTextureRect all{};
            all.w = static_cast<unsigned short>(kWidth);
            all.h = static_cast<unsigned short>(kHeight);
            g_texture->UsedRect = g_texture->UpdateRect = all;
            if (g_texture->Status == ImTextureStatus_OK)
            {
                g_texture->Updates.resize(0);
                g_texture->Updates.push_back(all);
                g_texture->SetStatus(ImTextureStatus_WantUpdates);
            }
        }
        const float px = std::floor(x + 0.5f), py = std::floor(y + 0.5f);
        list->AddImage(g_texture->GetTexRef(), ImVec2(px, py), ImVec2(px + static_cast<float>(g_madeWidth), py + static_cast<float>(g_madeHeight)),
                       ImVec2(0.0f, 0.0f),
                       ImVec2(static_cast<float>(g_madeWidth) / kWidth, static_cast<float>(g_madeHeight) / kHeight));
        return true;
    }
}

#else

namespace menu_logo
{
    float widthAt(float) { return 0.0f; }
    bool draw(ImDrawList *, float, float, float) { return false; }
}

#endif
