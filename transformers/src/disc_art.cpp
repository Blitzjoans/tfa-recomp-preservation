// The pictures made from the player's disc: disc_art.h has the long form.
#include "disc_art.h"

#if !defined(__vita__)

#include "raylib.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using setup_disc::Disc;

namespace
{
    constexpr int kVersion = 1; // (raised when a picture here changes: they are made again)

    using Bytes = std::vector<uint8_t>;
    [[noreturn]] void fail(const std::string &what) { throw std::runtime_error(what); }

    uint32_t u32(const Bytes &b, size_t at)
    {
        if (at + 4 > b.size())
            fail("a file of the disc is cut short");
        return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
    }
    uint32_t u16(const Bytes &b, size_t at) { return at + 2 <= b.size() ? static_cast<uint32_t>(b[at] | b[at + 1] << 8) : 0u; }

    // ---- the game's archives: a zip whose list of files is at its start (tools/hd_textures/extract_pk_archive.py) ----

    std::map<std::string, Bytes> entries(Disc &disc, const char *archive, const std::vector<std::string> &names)
    {
        const Disc::File *file = disc.find(archive);
        if (!file)
            fail(std::string(archive) + " is not on the disc");
        Bytes list(static_cast<size_t>(std::min<uint64_t>(file->size, 2u << 20)));
        if (!disc.read(*file, 0, list.data(), list.size()))
            fail(std::string(archive) + " cannot be read");
        std::map<std::string, Bytes> out;
        for (size_t at = 0; at + 46 <= list.size() && u32(list, at) == 0x02014B50u;)
        {
            const uint32_t method = u16(list, at + 10), crc = u32(list, at + 16), packed = u32(list, at + 20), whole = u32(list, at + 24), length = u16(list, at + 28), where = u32(list, at + 42);
            std::string name(reinterpret_cast<const char *>(list.data()) + at + 46, std::min<size_t>(length, list.size() - at - 46));
            for (char &c : name)
                c = c == '\\' ? '/' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            at += 46u + length + u16(list, at + 30) + u16(list, at + 32);
            if (std::find(names.begin(), names.end(), name) == names.end())
                continue;
            Bytes local(30);
            if (!disc.read(*file, where, local.data(), local.size()) || u32(local, 0) != 0x04034B50u)
                fail(name + " is not where the disc says");
            Bytes data(packed);
            if (packed > (64u << 20) || !disc.read(*file, static_cast<uint64_t>(where) + 30u + u16(local, 26) + u16(local, 28), data.data(), data.size()))
                fail(name + " cannot be read");
            if (method == 8)
            {
                int size = 0;
                unsigned char *open = DecompressData(data.data(), static_cast<int>(data.size()), &size);
                data.assign(open, open + (open ? size : 0));
                MemFree(open);
            }
            if (data.size() != whole || setup_disc::crc32(0, data.data(), data.size()) != crc)
                fail(name + " is damaged");
            out[name] = std::move(data);
        }
        for (const std::string &name : names)
            if (!out.count(name))
                fail(std::string(archive) + " does not have " + name);
        return out;
    }

    // ---- the game's textures (tools/hd_textures/itf_to_png.py) ----

    struct DiscPicture
    {
        int w = 0, h = 0;
        Bytes rgba;
    };

    constexpr uint8_t kBlock[8][4] = {{0, 2, 8, 10}, {1, 3, 9, 11}, {4, 6, 12, 14}, {5, 7, 13, 15}, {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};

    // Where a 4-bit pixel lies in a block of the console's picture memory, in nibbles, and a 16-bit one, in pixels (the columns' patterns).
    int inBlock4(int x, int y)
    {
        static constexpr uint8_t odd[2][4] = {{0, 8, 32, 40}, {64, 72, 96, 104}};
        // (each pair of rows of a column has its two halves of eight pixels the other way round from the pair before)
        const int column = y / 4, row = y % 4, group = x / 8, inside = x % 8;
        int half = inside / 4;
        if ((row >= 2) != (column % 2 == 1))
            half ^= 1;
        return column * 128 + (row % 2) * 16 + (row >= 2 ? 1 : 0) + odd[half][inside % 4] + group * 2;
    }
    int inBlock16(int x, int y)
    {
        static constexpr uint8_t across[8] = {0, 2, 8, 10, 16, 18, 24, 26};
        return y / 2 * 32 + (y % 2) * 4 + across[x % 8] + x / 8;
    }

    DiscPicture texture(const Bytes &file)
    {
        if (file.size() < 12 || std::memcmp(file.data(), "FORM", 4) != 0 || std::memcmp(file.data() + 8, "ITF0", 4) != 0)
            fail("a texture of the disc is not one");
        size_t header = 0, data = 0, bytes = 0;
        int version = 0;
        for (size_t at = 12; at + 8 <= file.size(); at += 8 + u32(file, at + 4))
            if (std::memcmp(file.data() + at, "HDR", 3) == 0)
                header = at + 8, version = file[at + 3];
            else if (std::memcmp(file.data() + at, "TXTR", 4) == 0)
                data = at + 8, bytes = std::min<size_t>(u32(file, at + 4), file.size() - at - 8);
        if (!header || !data || std::memcmp(file.data() + header, "PS2", 3) != 0)
            fail("a texture of the disc has no picture");
        const int format = file[header + 3] & 0x7F;
        const bool swizzled = (file[header + 3] & 0x80) != 0;
        DiscPicture t;
        t.w = static_cast<int>(u32(file, header + 8));
        t.h = static_cast<int>(u32(file, header + 12));
        uint32_t palettes = u32(file, header + 20);
        const bool four = format == 0x0A, eight = format == 0x0B;
        if (version != 3 || (!four && !eight) || palettes < 1 || palettes > 64)
            palettes = 1;
        if (t.w <= 0 || t.h <= 0 || t.w > 2048 || t.h > 2048)
            fail("a texture of the disc has no size");
        const size_t n = static_cast<size_t>(t.w) * t.h;
        const uint8_t *p = file.data() + data;
        t.rgba.resize(n * 4);
        const auto alpha = [](int a) { return static_cast<uint8_t>(a >= 128 ? 255 : a * 2); };
        const size_t table = four ? 64 : 1024;
        const auto need = [&](size_t size) { if (size > bytes) fail("a texture of the disc is cut short"); };
        if (four || eight)
        {
            need(table * palettes + (four ? (n + 1) / 2 : n));
            const uint8_t *pixels = p + table * palettes;
            const auto colour = [&](int index)
            {
                if (eight && (index & 0x18) != 0 && (index & 0x18) != 0x18)
                    index ^= 0x18; // (the console's order of a palette of 256: rows 1 and 2 of each four, changed over)
                return p + index * 4;
            };
            std::vector<uint32_t> unit; // (the console's memory, in 16-bit pixels -> which of the file's lies there)
            const int across16 = std::max(1, std::max(64, t.w / 2) / 64), across4 = std::max(1, t.w / 128);
            if (four && swizzled)
            {
                unit.assign(static_cast<size_t>(across16) * ((t.h / 2 + 63) / 64) * 4096, 0u);
                uint32_t i = 0;
                for (int y = 0; y < t.h / 2; ++y)
                    for (int x = 0; x < t.w / 2; ++x)
                        unit[static_cast<size_t>((y / 64 * across16 + x / 64) * 4096 + kBlock[y % 64 / 8][x % 64 / 16] * 128 + inBlock16(x % 16, y % 8))] = i++;
            }
            for (int y = 0; y < t.h; ++y)
                for (int x = 0; x < t.w; ++x)
                {
                    int index = 0;
                    if (eight)
                    {
                        size_t at = static_cast<size_t>(y) * t.w + x;
                        if (swizzled)
                        {
                            const int swap = ((y + 2) >> 2 & 1) * 4, row = ((y & ~3) >> 1) + (y & 1);
                            at = static_cast<size_t>((y & ~15) * t.w + (x & ~15) * 2 + (row & 7) * t.w * 2 + ((x + swap) & 7) * 4 + (y >> 1 & 1) + (x >> 2 & 2));
                        }
                        index = at < n ? pixels[at] : 0;
                    }
                    else
                    {
                        size_t at = static_cast<size_t>(y) * t.w + x;
                        if (swizzled)
                        {
                            const size_t place = static_cast<size_t>((y / 128 * across4 + x / 128) * 16384 + kBlock[y % 128 / 16][x % 128 / 32] * 512 + inBlock4(x % 32, y % 16));
                            at = place / 4 < unit.size() ? unit[place / 4] * 4u + place % 4 : 0u;
                        }
                        index = at < n ? pixels[at / 2] >> (at % 2 * 4) & 15 : 0;
                    }
                    const uint8_t *c = colour(index);
                    uint8_t *o = t.rgba.data() + (static_cast<size_t>(y) * t.w + x) * 4;
                    o[0] = c[0], o[1] = c[1], o[2] = c[2], o[3] = alpha(c[3]);
                }
        }
        else if (format == 0x02)
        {
            need(n * 4);
            for (size_t i = 0; i < n * 4; ++i)
                t.rgba[i] = i % 4 == 3 ? alpha(p[i]) : p[i];
        }
        else if (format == 0x0C)
        {
            need(n * 3);
            for (size_t i = 0; i < n; ++i)
                t.rgba[i * 4] = p[i * 3], t.rgba[i * 4 + 1] = p[i * 3 + 1], t.rgba[i * 4 + 2] = p[i * 3 + 2], t.rgba[i * 4 + 3] = 255;
        }
        else
            fail("a texture of the disc is of a kind not known");
        return t;
    }

    // ---- planes of one value a pixel ----

    struct Plane
    {
        int w = 0, h = 0;
        std::vector<float> v;
        Plane() = default;
        Plane(int width, int height, float value = 0.0f) : w(width), h(height), v(static_cast<size_t>(width) * height, value) {}
        float &at(int x, int y) { return v[static_cast<size_t>(y) * w + x]; }
        float at(int x, int y) const { return v[static_cast<size_t>(y) * w + x]; }
    };

    Plane channel(const DiscPicture &t, int c)
    {
        Plane p(t.w, t.h);
        for (size_t i = 0; i < p.v.size(); ++i)
            p.v[i] = t.rgba[i * 4 + c];
        return p;
    }
    Plane grey(const DiscPicture &t)
    {
        Plane p(t.w, t.h);
        for (size_t i = 0; i < p.v.size(); ++i)
            p.v[i] = static_cast<float>((t.rgba[i * 4] * 19595u + t.rgba[i * 4 + 1] * 38470u + t.rgba[i * 4 + 2] * 7471u + 0x8000u) >> 16);
        return p;
    }
    Plane crop(const Plane &p, int x0, int y0, int x1, int y1)
    {
        Plane out(x1 - x0, y1 - y0);
        for (int y = 0; y < out.h; ++y)
            std::copy_n(p.v.begin() + static_cast<std::ptrdiff_t>(y + y0) * p.w + x0, out.w, out.v.begin() + static_cast<std::ptrdiff_t>(y) * out.w);
        return out;
    }

    float lanczos(float x)
    {
        const auto sinc = [](float a) { a *= 3.14159265358979f; return std::fabs(a) < 1e-6f ? 1.0f : std::sin(a) / a; };
        return x > -3.0f && x < 3.0f ? sinc(x) * sinc(x / 3.0f) : 0.0f;
    }
    float cubic(float x)
    {
        x = std::fabs(x);
        return x < 1.0f ? (1.5f * x - 2.5f) * x * x + 1.0f : x < 2.0f ? ((-0.5f * x + 2.5f) * x - 4.0f) * x + 2.0f : 0.0f;
    }

    // A plane at another size through a filter that reaches `reach` pixels (of the smaller of the two sizes).
    Plane resized(const Plane &in, int w, int h, float (*filter)(float), float reach)
    {
        const auto weights = [&](int from, int to)
        {
            std::vector<std::pair<int, std::vector<float>>> out(static_cast<size_t>(to));
            const float step = static_cast<float>(from) / static_cast<float>(to), wide = std::max(step, 1.0f);
            for (int i = 0; i < to; ++i)
            {
                const float centre = (static_cast<float>(i) + 0.5f) * step;
                const int first = std::max(0, static_cast<int>(centre - reach * wide + 0.5f)), last = std::min(from, static_cast<int>(centre + reach * wide + 0.5f));
                auto &[start, list] = out[static_cast<size_t>(i)];
                start = first;
                float sum = 0.0f;
                for (int k = first; k < last; ++k)
                    sum += list.emplace_back(filter((static_cast<float>(k) + 0.5f - centre) / wide));
                for (float &f : list)
                    f /= sum;
            }
            return out;
        };
        Plane middle(w, in.h), out(w, h);
        const auto across = weights(in.w, w), down = weights(in.h, h);
        for (int y = 0; y < in.h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto &[start, list] = across[static_cast<size_t>(x)];
                float sum = 0.0f;
                for (size_t k = 0; k < list.size(); ++k)
                    sum += in.at(start + static_cast<int>(k), y) * list[k];
                middle.at(x, y) = sum;
            }
        for (int y = 0; y < h; ++y)
        {
            const auto &[start, list] = down[static_cast<size_t>(y)];
            for (size_t k = 0; k < list.size(); ++k)
                for (int x = 0; x < w; ++x)
                    out.at(x, y) += middle.at(x, start + static_cast<int>(k)) * list[k];
        }
        return out;
    }
    Plane fine(const Plane &in, int w, int h) { return resized(in, w, h, lanczos, 3.0f); }

    Plane blurred(const Plane &in, float sigma)
    {
        const int r = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
        std::vector<float> k;
        float sum = 0.0f;
        for (int i = -r; i <= r; ++i)
            sum += k.emplace_back(std::exp(-0.5f * static_cast<float>(i * i) / (sigma * sigma)));
        Plane a(in.w, in.h), b(in.w, in.h);
        for (int y = 0; y < in.h; ++y)
            for (int x = 0; x < in.w; ++x)
                for (int i = -r; i <= r; ++i)
                    a.at(x, y) += in.at(std::clamp(x + i, 0, in.w - 1), y) * k[static_cast<size_t>(i + r)] / sum;
        for (int y = 0; y < in.h; ++y)
            for (int x = 0; x < in.w; ++x)
                for (int i = -r; i <= r; ++i)
                    b.at(x, y) += a.at(x, std::clamp(y + i, 0, in.h - 1)) * k[static_cast<size_t>(i + r)] / sum;
        return b;
    }

    uint8_t byte(float v) { return static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); }

    // ---- the files ----

    void write(const fs::path &file, const void *data, size_t bytes)
    {
        fs::path part = file;
        part += ".part";
        std::error_code e;
        {
            FILE *f = setup_disc::openFile(part, "wb");
            const bool good = f && std::fwrite(data, 1, bytes, f) == bytes;
            if (!f || std::fclose(f) != 0 || !good)
                fail("the pictures cannot be written");
        }
        fs::rename(part, file, e);
        if (e)
            fail("the pictures cannot be written");
    }

    Bytes png(int w, int h, const std::vector<const Plane *> &planes)
    {
        Bytes pixels(static_cast<size_t>(w) * h * planes.size());
        for (size_t c = 0; c < planes.size(); ++c)
            for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i)
                pixels[i * planes.size() + c] = byte(planes[c]->v[i]);
        static constexpr int formats[] = {0, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE, PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA, PIXELFORMAT_UNCOMPRESSED_R8G8B8, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        int size = 0;
        unsigned char *data = ExportImageToMemory(Image{pixels.data(), w, h, 1, formats[planes.size()]}, ".png", &size);
        Bytes out(data, data + (data ? size : 0));
        MemFree(data);
        if (out.empty())
            fail("a picture could not be made");
        return out;
    }
    void save(const fs::path &file, const std::vector<const Plane *> &planes)
    {
        const Bytes data = png(planes[0]->w, planes[0]->h, planes);
        write(file, data.data(), data.size());
    }

    // ---- the main menu's background, as the setup screen's Backdrop puts it together ----

    constexpr int kWide = 1024, kHigh = 896, kOver = 128;

    // A 512 x 512 picture as the menu has it on the screen: twice as large, its top cut off, each colour by its own strength.
    Plane onScreen(const DiscPicture &t, int c)
    {
        Plane p = channel(t, c);
        for (size_t i = 0; i < p.v.size(); ++i)
            p.v[i] *= t.rgba[i * 4 + 3] / 255.0f;
        return crop(fine(p, kWide, kWide), 0, kOver, kWide, kWide);
    }

    // What the menu's two shadows leave of the light on each row (the first 390 high from the bottom, the second 282).
    Plane shadow(const DiscPicture &t)
    {
        std::vector<float> row(static_cast<size_t>(t.h));
        for (int y = 0; y < t.h; ++y)
            for (int x = 0; x < t.w; ++x)
                row[static_cast<size_t>(y)] += t.rgba[(static_cast<size_t>(y) * t.w + x) * 4 + 3] / 255.0f / static_cast<float>(t.w);
        Plane out(1, kHigh, 1.0f);
        for (int y = 0; y < kHigh; ++y)
        {
            const float up = (static_cast<float>(kHigh - y) - 0.5f) * 448.0f / kHigh;
            for (const auto &[high, foot] : {std::pair{390.0f, 0.9f}, std::pair{282.0f, 0.75f}})
                if (up < high)
                {
                    const float at = std::clamp((foot + (0.01f - foot) * up / high) * static_cast<float>(t.h) - 0.5f, 0.0f, static_cast<float>(t.h - 1));
                    const int k = std::min(static_cast<int>(at), t.h - 2);
                    out.at(0, y) *= 1.0f - (row[static_cast<size_t>(k)] + (row[static_cast<size_t>(k + 1)] - row[static_cast<size_t>(k)]) * (at - static_cast<float>(k)));
                }
            out.at(0, y) *= 255.0f;
        }
        return out;
    }

    // ---- the logo: four times its size, its empty border cut off, the colours weighted by the alpha while it grows (no rim) ----

    void logo(const DiscPicture &t, const fs::path &file)
    {
        constexpr int kTimes = 4;
        int x0 = t.w, y0 = t.h, x1 = 0, y1 = 0;
        for (int y = 0; y < t.h; ++y)
            for (int x = 0; x < t.w; ++x)
                if (t.rgba[(static_cast<size_t>(y) * t.w + x) * 4 + 3] > 8)
                    x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
        if (x1 <= x0)
            fail("the logo is empty");
        const int w = (x1 - x0) * kTimes, h = (y1 - y0) * kTimes;
        const Plane small = crop(channel(t, 3), x0, y0, x1, y1);
        Plane alpha = fine(small, w, h);
        Plane colour[3];
        for (int c = 0; c < 3; ++c)
        {
            Plane p = crop(channel(t, c), x0, y0, x1, y1);
            for (size_t i = 0; i < p.v.size(); ++i)
                p.v[i] *= small.v[i] / 255.0f;
            colour[c] = fine(p, w, h);
        }
        for (size_t i = 0; i < alpha.v.size(); ++i)
        {
            alpha.v[i] = std::clamp(std::round(alpha.v[i]), 0.0f, 255.0f);
            for (Plane &c : colour)
                c.v[i] = alpha.v[i] > 0.0f ? std::clamp(c.v[i] * 255.0f / alpha.v[i], 0.0f, 255.0f) : 0.0f;
        }
        save(file, {&colour[0], &colour[1], &colour[2], &alpha});
    }

    // ---- the menu's letters: their sheet enlarged with sharp edges, and each one's place in it (make_crisp_fonts.py, read_vbn) ----

    void letters(const DiscPicture &t, const Bytes &table, const fs::path &folder)
    {
        constexpr int kTimes = 4;
        Plane small = grey(t);
        const float top = std::max(*std::max_element(small.v.begin(), small.v.end()), 0.25f);
        for (float &v : small.v)
            v /= top;
        Plane big = resized(small, t.w * kTimes, t.h * kTimes, cubic, 2.0f);
        for (float &v : big.v)
            v = std::clamp((v - 0.5f) * kTimes * 0.62f + 0.5f, 0.0f, 1.0f) * 255.0f;
        const Plane white(big.w, big.h, 255.0f);
        save(folder / "font.png", {&white, &big});

        static constexpr char kMark[] = "~GlyphSet";
        const auto mark = std::search(table.begin(), table.end(), kMark, kMark + 9);
        if (mark == table.end())
            fail("the letters' table is not one");
        const size_t start = static_cast<size_t>(mark - table.begin()) + 15;
        const size_t count = (u32(table, start - 4) - 4) / 28;
        std::map<int, std::array<float, 6>> glyphs;
        for (size_t r = 0; r < count; ++r)
        {
            std::array<float, 6> v{};
            for (size_t i = 0; i < 6; ++i)
            {
                const uint32_t bits = u32(table, start + 28 * r + 4 + 4 * i), turned = bits >> 16 | bits << 16; // (its halves changed over)
                std::memcpy(&v[i], &turned, 4);
            }
            const int code = static_cast<int>(u32(table, start + 28 * r) & 0xFFFF);
            const auto [u0, u1] = std::minmax(v[0], v[2]);
            const auto [v0, v1] = std::minmax(v[1], v[3]);
            if (code < 256 && u0 >= 0.0f && u0 < u1 && u1 <= 1.0f && v0 >= 0.0f && v0 < v1 && v1 <= 1.0f)
                glyphs[code] = {u0 * static_cast<float>(t.w), (1.0f - v1) * static_cast<float>(t.h), u1 * static_cast<float>(t.w), (1.0f - v0) * static_cast<float>(t.h), v[4], v[5]};
        }
        static constexpr uint16_t kWindows[32] = {0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
                                                  0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178};
        std::string text = std::to_string(kTimes) + "\n";
        for (const auto &[code, v] : glyphs)
        {
            char line[128];
            std::snprintf(line, sizeof(line), "%d %.2f %.2f %.2f %.2f %.2f %.2f\n", code >= 0x80 && code < 0xA0 ? kWindows[code - 0x80] : code, v[0], v[1], v[2], v[3], v[4], v[5]);
            text += line;
        }
        write(folder / "font.txt", text.data(), text.size());
    }

    // ---- the icon: Optimus Prime's head from the menu's background (make_exe_icon.py says what each number is) ----

    // The share of each pixel inside a shape, looked at in 8 x 8 places of it.
    Plane inside(int size, const std::function<bool(float, float)> &in)
    {
        Plane out(size, size);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                for (int k = 0; k < 64; ++k)
                    out.at(x, y) += in(static_cast<float>(x) + (static_cast<float>(k % 8) + 0.5f) / 8.0f, static_cast<float>(y) + (static_cast<float>(k / 8) + 0.5f) / 8.0f) ? 255.0f / 64.0f : 0.0f;
        return out;
    }

    Bytes iconOf(const Plane &backdrop, int size)
    {
        Plane part;
        float corner = 0.16f;
        if (size > 32)
            part = fine(crop(backdrop, 112, 30, 400, 318), size, size);
        else
        {
            // Small: tighter, what is round the head darkened, the contrast stretched, a light sharpening.
            constexpr int kX = 140, kY = 48, kSide = 240;
            part = crop(backdrop, kX, kY, kX + kSide, kY + kSide);
            const Plane head = blurred(inside(kSide, [](float x, float y) { return std::pow((x - (258 - kX)) / 108.0f, 2.0f) + std::pow((y - (182 - kY)) / 135.0f, 2.0f) <= 1.0f; }), kSide * 0.06f);
            for (size_t i = 0; i < part.v.size(); ++i)
                part.v[i] *= 0.28f + 0.72f * head.v[i] / 255.0f;
            std::vector<float> order = part.v;
            std::sort(order.begin(), order.end());
            const float low = order[order.size() / 100], high = std::max(order[order.size() - 1 - order.size() / 100], low + 1.0f);
            for (float &v : part.v)
                v = std::clamp((v - low) * 255.0f / (high - low), 0.0f, 255.0f);
            part = fine(part, size, size);
            const Plane soft = blurred(part, 0.8f);
            for (size_t i = 0; i < part.v.size(); ++i)
                part.v[i] += std::fabs(part.v[i] - soft.v[i]) > 2.0f ? (part.v[i] - soft.v[i]) * 0.5f : 0.0f;
            corner = size > 16 ? 0.12f : 0.08f;
        }
        Plane colour[3] = {part, part, part};
        constexpr float kSteel[3] = {0.80f, 0.90f, 1.05f};
        for (int c = 0; c < 3; ++c)
            for (float &v : colour[c].v)
                v = std::clamp(v, 0.0f, 255.0f) * kSteel[c];
        const float s = static_cast<float>(size), r = s * corner;
        const Plane shape = inside(size, [s, r](float x, float y)
        {
            const float dx = std::max({r - x, x - (s - r), 0.0f}), dy = std::max({r - y, y - (s - r), 0.0f});
            return dx * dx + dy * dy <= r * r;
        });
        return png(size, size, {&colour[0], &colour[1], &colour[2], &shape});
    }

    void icon(const DiscPicture &t, const fs::path &file)
    {
        const Plane backdrop = grey(t);
        std::vector<std::pair<int, Bytes>> pictures;
        for (const int size : {256, 128, 64, 48, 32, 24, 16})
            pictures.emplace_back(size, iconOf(backdrop, size));
        Bytes out;
        const auto put = [&out](uint32_t value, int bytes) { for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(value >> (8 * i))); };
        put(0, 2), put(1, 2), put(static_cast<uint32_t>(pictures.size()), 2);
        uint32_t at = 6 + 16 * static_cast<uint32_t>(pictures.size());
        for (const auto &[size, data] : pictures)
        {
            put(static_cast<uint32_t>(size), 1), put(static_cast<uint32_t>(size), 1), put(0, 2), put(1, 2), put(32, 2), put(static_cast<uint32_t>(data.size()), 4), put(at, 4);
            at += static_cast<uint32_t>(data.size());
        }
        for (const auto &[size, data] : pictures)
            out.insert(out.end(), data.begin(), data.end());
        write(file, out.data(), out.size());
        write(fs::path(file).replace_extension(".png"), pictures[0].second.data(), pictures[0].second.size());
    }

    // ---- the sharp fonts: the disc's letters rebuilt at several times their size, and our own letters and buttons over them ----
    // (tools/hd_textures/make_crisp_fonts.py is the long form: what its trace_cells takes a letter's shape and colours to be)

#if defined(__ANDROID__)
    constexpr int kFine = 4; // (a phone's memory)
#else
    constexpr int kFine = 8;
#endif
    constexpr int kSheets = 8; // (assets/crisp_fonts' own size)

    struct Sheet // (red, green, blue, opacity: 0 to 1)
    {
        Plane c[4];
        int w() const { return c[0].w; }
        int h() const { return c[0].h; }
    };

    Sheet sheetOf(const DiscPicture &t)
    {
        Sheet s;
        for (int i = 0; i < 4; ++i)
        {
            s.c[i] = channel(t, i);
            for (float &v : s.c[i].v)
                v /= 255.0f;
        }
        return s;
    }

    // The colour of what is not `known` made that of what is, step by step outwards.
    void spread(Sheet &s, std::vector<uint8_t> known, int passes, int x0, int y0, int x1, int y1)
    {
        const int w = s.w();
        std::vector<std::pair<size_t, std::array<float, 3>>> found;
        for (int pass = 0; pass < passes; ++pass)
        {
            found.clear();
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                {
                    if (known[static_cast<size_t>(y) * w + x])
                        continue;
                    std::array<float, 3> sum{};
                    float count = 0.0f;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            if (const int nx = x + dx, ny = y + dy; nx >= x0 && ny >= y0 && nx < x1 && ny < y1 && known[static_cast<size_t>(ny) * w + nx])
                            {
                                for (int c = 0; c < 3; ++c)
                                    sum[static_cast<size_t>(c)] += s.c[c].at(nx, ny);
                                count += 1.0f;
                            }
                    if (count > 0.0f)
                        found.push_back({static_cast<size_t>(y) * w + x, {sum[0] / count, sum[1] / count, sum[2] / count}});
                }
            if (found.empty())
                return;
            for (const auto &[at, colour] : found)
            {
                known[at] = 1;
                for (size_t c = 0; c < 3; ++c)
                    s.c[c].v[at] = colour[c];
            }
        }
    }

    // ---- a letter's outline (tools/hd_textures/trace_glyphs.py): where its field crosses `level` between the pixels' centres, the
    // pixels' staircase straightened, its corners kept and its curves rounded ----
    struct Point
    {
        double x, y; // (in the game's pixels)
    };
    using Contour = std::vector<Point>;
    double apart(const Point &a, const Point &b) { return std::hypot(b.x - a.x, b.y - a.y); }

    std::vector<Contour> crossings(const Plane &field, float level)
    {
        // (a border of nothing around it: every outline closes)
        const int w = field.w + 2, h = field.h + 2;
        Plane f(w, h);
        for (int y = 0; y < field.h; ++y)
            std::copy_n(field.v.begin() + static_cast<std::ptrdiff_t>(y) * field.w, field.w, f.v.begin() + static_cast<std::ptrdiff_t>(y + 1) * w + 1);
        // Between a pixel and the one to its right (across), and the one under it (down): a place where the outline may pass.
        const auto across = [w](int x, int y) { return (y * w + x) * 2; };
        const auto down = [w](int x, int y) { return (y * w + x) * 2 + 1; };
        std::vector<std::array<int, 2>> next(static_cast<size_t>(w) * h * 2, {-1, -1});
        const auto join = [&next](int a, int b)
        {
            for (const auto &[from, to] : {std::pair{a, b}, std::pair{b, a}})
                next[static_cast<size_t>(from)][next[static_cast<size_t>(from)][0] < 0 ? 0 : 1] = to;
        };
        for (int y = 0; y + 1 < h; ++y)
            for (int x = 0; x + 1 < w; ++x)
            {
                const int in = (f.at(x, y) >= level ? 1 : 0) | (f.at(x + 1, y) >= level ? 2 : 0) | (f.at(x + 1, y + 1) >= level ? 4 : 0) | (f.at(x, y + 1) >= level ? 8 : 0);
                const int top = across(x, y), right = down(x + 1, y), bottom = across(x, y + 1), left = down(x, y);
                switch (in)
                {
                case 0:
                case 15: break;
                case 1:
                case 14: join(left, top); break;
                case 2:
                case 13: join(top, right); break;
                case 4:
                case 11: join(right, bottom); break;
                case 8:
                case 7: join(bottom, left); break;
                case 3:
                case 12: join(left, right); break;
                case 6:
                case 9: join(top, bottom); break;
                default: // (two corners across from each other: their middle says whether they join)
                    if ((in == 5) == ((f.at(x, y) + f.at(x + 1, y) + f.at(x, y + 1) + f.at(x + 1, y + 1)) / 4.0f >= level))
                        join(left, bottom), join(top, right);
                    else
                        join(left, top), join(right, bottom);
                    break;
                }
            }
        const auto place = [&](int edge)
        {
            const int x = edge / 2 % w, y = edge / 2 / w;
            const bool under = (edge & 1) != 0;
            const double a = f.at(x, y), b = under ? f.at(x, y + 1) : f.at(x + 1, y), t = a != b ? (level - a) / (b - a) : 0.5;
            return under ? Point{x - 0.5, y + t - 0.5} : Point{x + t - 0.5, y - 0.5};
        };
        std::vector<Contour> out;
        std::vector<uint8_t> seen(next.size());
        for (size_t start = 0; start < next.size(); ++start)
        {
            Contour c;
            for (int at = static_cast<int>(start); at >= 0 && next[static_cast<size_t>(at)][0] >= 0 && !seen[static_cast<size_t>(at)];)
            {
                seen[static_cast<size_t>(at)] = 1;
                c.push_back(place(at));
                const auto &n = next[static_cast<size_t>(at)];
                at = n[0] >= 0 && !seen[static_cast<size_t>(n[0])] ? n[0] : n[1];
            }
            if (c.size() >= 3)
                out.push_back(std::move(c));
        }
        return out;
    }

    // The points from `a` to `b` that lie more than `off` away from the line between those kept (the last one left out).
    void straighten(const Contour &p, size_t a, size_t b, double off, Contour &out)
    {
        const double dx = p[b].x - p[a].x, dy = p[b].y - p[a].y, n = std::hypot(dx, dy);
        double most = 0.0;
        size_t at = a;
        for (size_t i = a + 1; i < b; ++i)
            if (const double d = n < 1e-12 ? apart(p[a], p[i]) : std::fabs(dx * (p[i].y - p[a].y) - dy * (p[i].x - p[a].x)) / n; d > most)
                most = d, at = i;
        if (most <= off)
        {
            out.push_back(p[a]);
            return;
        }
        straighten(p, a, at, off, out);
        straighten(p, at, b, off, out);
    }

    Contour outlined(Contour p)
    {
        const auto farthest = [&p](const Point &from)
        {
            return static_cast<size_t>(std::max_element(p.begin(), p.end(), [&](const Point &a, const Point &b) { return apart(from, a) < apart(from, b); }) - p.begin());
        };
        if (p.size() >= 4)
        {
            Point middle{};
            for (const Point &q : p)
                middle.x += q.x / static_cast<double>(p.size()), middle.y += q.y / static_cast<double>(p.size());
            std::rotate(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(farthest(middle)), p.end());
            const size_t half = farthest(p[0]);
            p.push_back(p[0]);
            Contour out;
            straighten(p, 0, half, 0.42, out);
            straighten(p, half, p.size() - 1, 0.42, out);
            p = std::move(out);
        }
        if (p.size() < 3)
            return {};
        // (stems and bars that are nearly upright or level are made so)
        constexpr double kDegrees = 57.295779513082;
        for (size_t i = 0; i < p.size(); ++i)
        {
            Point &a = p[i], &b = p[(i + 1) % p.size()];
            const double dx = b.x - a.x, dy = b.y - a.y, angle = std::fmod(std::fabs(std::atan2(dy, dx) * kDegrees), 180.0);
            if (std::fabs(dx) < 1e-9 && std::fabs(dy) < 1e-9)
                continue;
            if (std::min(angle, 180.0 - angle) <= 12.0)
                a.y = b.y = (a.y + b.y) / 2.0;
            else if (std::fabs(angle - 90.0) <= 12.0)
                a.x = b.x = (a.x + b.x) / 2.0;
        }
        for (int time = 0; time < 2; ++time)
        {
            const size_t n = p.size();
            std::vector<uint8_t> corner(n);
            for (size_t i = 0; i < n; ++i)
            {
                const Point &a = p[(i + n - 1) % n], &b = p[i], &c = p[(i + 1) % n];
                double turn = std::fabs(std::atan2(c.y - b.y, c.x - b.x) - std::atan2(b.y - a.y, b.x - a.x)) * kDegrees;
                corner[i] = std::min(turn, 360.0 - turn) >= 40.0;
            }
            Contour out;
            for (size_t i = 0; i < n; ++i)
            {
                const Point &a = p[i], &b = p[(i + 1) % n];
                out.push_back(corner[i] ? a : Point{0.75 * a.x + 0.25 * b.x, 0.75 * a.y + 0.25 * b.y});
                if (!corner[(i + 1) % n])
                    out.push_back({0.25 * a.x + 0.75 * b.x, 0.25 * a.y + 0.75 * b.y});
            }
            p = std::move(out);
        }
        return p;
    }

    // The shape of a field at `level`, sharp at this device's size: its outlines filled (a hole within one stays a hole).
    Plane edge(const Plane &field, float level, int w, int h)
    {
        constexpr int kLines = 8; // (in each pixel's height)
        std::vector<std::vector<float>> at(static_cast<size_t>(h) * kLines);
        for (const Contour &c : crossings(field, level))
        {
            const Contour p = outlined(c);
            for (size_t i = 0; i < p.size(); ++i)
            {
                Point a = p[i], b = p[(i + 1) % p.size()];
                if (a.y > b.y)
                    std::swap(a, b);
                const double y0 = a.y * kFine * kLines - 0.5, y1 = b.y * kFine * kLines - 0.5;
                for (int y = std::max(0, static_cast<int>(std::ceil(y0))); y < y1 && y < h * kLines; ++y)
                    at[static_cast<size_t>(y)].push_back(static_cast<float>((a.x + (b.x - a.x) * (y - y0) / (y1 - y0)) * kFine));
            }
        }
        Plane out(w, h);
        for (size_t y = 0; y < at.size(); ++y)
        {
            std::vector<float> &line = at[y];
            std::sort(line.begin(), line.end());
            float *row = &out.at(0, static_cast<int>(y / kLines));
            for (size_t i = 0; i + 1 < line.size(); i += 2)
            {
                const float x0 = std::clamp(line[i], 0.0f, static_cast<float>(w)), x1 = std::clamp(line[i + 1], 0.0f, static_cast<float>(w));
                for (int x = static_cast<int>(x0); static_cast<float>(x) < x1; ++x)
                    row[x] += (std::min(x1, static_cast<float>(x + 1)) - std::max(x0, static_cast<float>(x))) / static_cast<float>(kLines);
            }
        }
        for (float &v : out.v)
            v = std::min(v, 1.0f);
        return out;
    }

    using Colour = std::array<float, 3>;
    Colour meanOf(const Sheet &s, const std::vector<uint8_t> &where)
    {
        Colour sum{};
        float count = 0.0f;
        for (size_t i = 0; i < where.size(); ++i)
            if (where[i])
            {
                for (size_t c = 0; c < 3; ++c)
                    sum[c] += s.c[c].v[i];
                count += 1.0f;
            }
        for (float &v : sum)
            v /= std::max(count, 1.0f);
        return sum;
    }
    float ranked(std::vector<float> v, float share)
    {
        const size_t at = static_cast<size_t>(share * static_cast<float>(v.size() - 1));
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(at), v.end());
        return v[at];
    }

    Sheet sharp(const Sheet &game)
    {
        const int w = game.w() * kFine, h = game.h() * kFine;
        const size_t n = game.c[3].v.size();
        const auto [least, most] = std::minmax_element(game.c[3].v.begin(), game.c[3].v.end());
        const float top = *most > 0.0f ? *most : 1.0f;
        Sheet from = game, out;
        std::vector<uint8_t> known(n);
        Plane field(game.w(), game.h());
        if (*least == *most)
        {
            // Drawn added onto the picture, without an opacity: a letter's shape is its brightness.
            float peak = 0.0f;
            for (size_t i = 0; i < n; ++i)
                peak = std::max(peak, field.v[i] = std::max({game.c[0].v[i], game.c[1].v[i], game.c[2].v[i]}));
            peak = std::max(peak, 1.0f / 255.0f);
            std::vector<uint8_t> band(n), core(n);
            std::vector<float> ring;
            for (size_t i = 0; i < n; ++i)
            {
                field.v[i] /= peak;
                known[i] = field.v[i] >= 0.6f;
                core[i] = field.v[i] >= 0.9f;
                if ((band[i] = field.v[i] >= 0.3f && field.v[i] < 0.75f) != 0)
                    ring.push_back(field.v[i]);
            }
            // (a light inside within an edge of another colour: two edges to make sharp)
            const Colour outer = meanOf(game, band), inner = meanOf(game, core);
            const float a = std::max({outer[0], outer[1], outer[2], 1e-6f}), b = std::max({inner[0], inner[1], inner[2], 1e-6f});
            float apart = 0.0f;
            for (size_t c = 0; c < 3; ++c)
                apart = std::max(apart, std::fabs(outer[c] / a - inner[c] / b));
            const bool two = ring.size() > 50 && apart > 0.15f;
            const float level = two ? ranked(ring, 0.5f) : 0.0f;
            spread(from, known, 6, 0, 0, game.w(), game.h());
            const Plane shape = edge(field, two ? level / 2.0f : 0.5f, w, h), inside = two ? edge(field, (level + 1.0f) / 2.0f, w, h) : Plane();
            for (int c = 0; c < 3; ++c)
            {
                out.c[c] = resized(blurred(from.c[c], 1.0f), w, h, cubic, 2.0f);
                for (size_t i = 0; i < shape.v.size(); ++i)
                {
                    float &v = out.c[c].v[i];
                    v = std::clamp(v, 0.0f, 1.0f);
                    if (two)
                        v = outer[static_cast<size_t>(c)] + (v - outer[static_cast<size_t>(c)]) * inside.v[i];
                    v *= shape.v[i];
                }
            }
            out.c[3] = Plane(w, h, top);
            return out;
        }
        for (size_t i = 0; i < n; ++i)
        {
            known[i] = game.c[3].v[i] > 2.0f / 255.0f;
            field.v[i] = game.c[3].v[i] / top;
        }
        spread(from, known, 24, 0, 0, game.w(), game.h());
        out.c[3] = edge(field, 0.5f, w, h);
        for (float &v : out.c[3].v)
            v *= top;
        // (letters outlined in another colour: the edge between the two made sharp the same way)
        Plane light(game.w(), game.h());
        std::vector<float> solid;
        for (size_t i = 0; i < n; ++i)
        {
            light.v[i] = (from.c[0].v[i] + from.c[1].v[i] + from.c[2].v[i]) / 3.0f;
            if (game.c[3].v[i] >= 0.9f * top)
                solid.push_back(light.v[i]);
        }
        const float low = solid.empty() ? 0.0f : ranked(solid, 0.05f), high = solid.empty() ? 0.0f : ranked(solid, 0.95f);
        if (high - low > 0.4f)
        {
            std::vector<uint8_t> dark(n), bright(n);
            for (size_t i = 0; i < n; ++i)
            {
                const bool opaque = game.c[3].v[i] >= 0.9f * top;
                dark[i] = opaque && light.v[i] <= low + 0.15f * (high - low);
                bright[i] = opaque && light.v[i] >= high - 0.15f * (high - low);
                light.v[i] = std::clamp((light.v[i] - low) / (high - low), 0.0f, 1.0f);
            }
            const Colour outer = meanOf(from, dark), inner = meanOf(from, bright);
            const Plane inside = edge(light, 0.5f, w, h);
            for (size_t c = 0; c < 3; ++c)
            {
                out.c[c] = Plane(w, h);
                for (size_t i = 0; i < inside.v.size(); ++i)
                    out.c[c].v[i] = outer[c] + (inner[c] - outer[c]) * inside.v[i];
            }
            return out;
        }
        for (int c = 0; c < 3; ++c)
            out.c[c] = resized(from.c[c], w, h, cubic, 2.0f);
        return out;
    }

    // The game's own, only larger.
    Sheet larger(const Sheet &game)
    {
        Sheet from = game, out;
        std::vector<uint8_t> known(game.c[3].v.size());
        for (size_t i = 0; i < known.size(); ++i)
            known[i] = game.c[3].v[i] > 2.0f / 255.0f;
        spread(from, known, 24, 0, 0, game.w(), game.h());
        for (int c = 0; c < 4; ++c)
            out.c[c] = resized(from.c[c], game.w() * kFine, game.h() * kFine, cubic, 2.0f);
        return out;
    }

    // One of the images of assets/crisp_fonts, at this device's size.
    std::optional<Sheet> ownSheet(const fs::path &file)
    {
        std::error_code e;
        if (!fs::exists(file, e))
            return {};
        Image image = LoadImage(setup_disc::text(file).c_str());
        if (!image.data)
            return {};
        ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        constexpr int by = kSheets / kFine;
        Sheet s;
        for (Plane &p : s.c)
            p = Plane(image.width / by, image.height / by);
        const auto *pixels = static_cast<const uint8_t *>(image.data);
        for (int y = 0; y < s.h(); ++y)
            for (int x = 0; x < s.w(); ++x)
            {
                float sum[4] = {};
                for (int k = 0; k < by * by; ++k)
                {
                    const uint8_t *p = pixels + (static_cast<size_t>(y * by + k / by) * image.width + static_cast<size_t>(x * by + k % by)) * 4;
                    for (int c = 0; c < 3; ++c)
                        sum[c] += static_cast<float>(p[c]) * static_cast<float>(p[3]);
                    sum[3] += p[3];
                }
                for (int c = 0; c < 3; ++c)
                    s.c[c].at(x, y) = sum[3] > 0.0f ? sum[c] / sum[3] / 255.0f : 0.0f;
                s.c[3].at(x, y) = sum[3] / 255.0f / static_cast<float>(by * by);
            }
        UnloadImage(image);
        return s;
    }

    struct Cell
    {
        std::string kind;
        int x0, y0, x1, y1; // (in the game's image)
        float box[4];       // (what the symbol fills of it, in this one's pixels)
        float top;
    };

    void putCell(Sheet &to, const Sheet &from, const Cell &cell)
    {
        const int x0 = cell.x0 * kFine, y0 = cell.y0 * kFine, x1 = std::min(cell.x1 * kFine, to.w()), y1 = std::min(cell.y1 * kFine, to.h());
        std::vector<uint8_t> known(to.c[0].v.size());
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                for (int c = 0; c < 4; ++c)
                    to.c[c].at(x, y) = from.c[c].at(x, y);
                known[static_cast<size_t>(y) * to.w() + x] = from.c[3].at(x, y) > 2.0f / 255.0f;
            }
        spread(to, std::move(known), 4, x0, y0, x1, y1);
    }

    // Steam's own picture of a button, where the player has Steam: read there, whole and in its own proportions.
    const char *steamName(const std::string &look, const std::string &kind)
    {
        static const std::map<std::string, const char *> steam = {
            {"cross", "light/shared_button_a"}, {"circle", "light/shared_button_b"}, {"square", "light/shared_button_x"}, {"triangle", "light/shared_button_y"},
            {"select", "light/sd_button_view"}, {"l1", "light/sd_l1"}, {"r1", "light/sd_r1"}, {"l2", "light/sd_l2"}, {"r2", "light/sd_r2"},
            {"l3", "light/shared_lstick_click"}, {"r3", "light/shared_rstick_click"}};
        static const std::map<std::string, const char *> xbox = {
            {"cross", "dark/shared_color_outlined_button_a"}, {"circle", "dark/shared_color_outlined_button_b"}, {"square", "dark/shared_color_outlined_button_x"},
            {"triangle", "dark/shared_color_outlined_button_y"}, {"select", "light/xbox_button_select"}, {"l1", "light/xbox_lb"}, {"r1", "light/xbox_rb"},
            {"l2", "light/xbox_lt"}, {"r2", "light/xbox_rt"}, {"l3", "light/shared_lstick_click"}, {"r3", "light/shared_rstick_click"}};
        const auto &all = look == "steam" ? steam : xbox;
        const auto it = look == "steam" || look == "xbox" ? all.find(kind) : all.end();
        return it != all.end() ? it->second : nullptr;
    }

    bool putSteam(Sheet &to, const fs::path &steam, const std::string &look, const Cell &cell)
    {
        const char *name = steam.empty() ? nullptr : steamName(look, cell.kind);
        std::error_code e;
        const fs::path file = name ? steam / (std::string(name) + "_lg.png") : fs::path();
        if (!name || !fs::exists(file, e))
            return false;
        Image image = LoadImage(setup_disc::text(file).c_str());
        if (!image.data)
            return false;
        ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        const auto *p = static_cast<const uint8_t *>(image.data);
        int x0 = image.width, y0 = image.height, x1 = 0, y1 = 0;
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x)
                if (p[(static_cast<size_t>(y) * image.width + x) * 4 + 3] > 5)
                    x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
        if (x1 > x0)
        {
            const float size = std::min((cell.box[2] - cell.box[0]) / static_cast<float>(x1 - x0), (cell.box[3] - cell.box[1]) / static_cast<float>(y1 - y0));
            const int w = std::max(1, static_cast<int>(std::lround(static_cast<float>(x1 - x0) * size))), h = std::max(1, static_cast<int>(std::lround(static_cast<float>(y1 - y0) * size)));
            Plane c[4]; // (the colours weighted by the opacity while it grows smaller: no rim)
            for (int i = 0; i < 4; ++i)
            {
                Plane whole(x1 - x0, y1 - y0);
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x)
                    {
                        const uint8_t *at = p + (static_cast<size_t>(y) * image.width + x) * 4;
                        whole.at(x - x0, y - y0) = static_cast<float>(at[3]) / 255.0f * (i < 3 ? static_cast<float>(at[i]) / 255.0f : 1.0f);
                    }
                c[i] = fine(whole, w, h);
            }
            Sheet drawn;
            for (Plane &plane : drawn.c)
                plane = Plane(to.w(), to.h());
            const int left = cell.x0 * kFine + std::max(0, static_cast<int>(std::lround((cell.box[0] + cell.box[2] - static_cast<float>(w)) / 2.0f)));
            const int above = cell.y0 * kFine + std::max(0, static_cast<int>(std::lround((cell.box[1] + cell.box[3] - static_cast<float>(h)) / 2.0f)));
            for (int y = 0; y < h && above + y < to.h(); ++y)
                for (int x = 0; x < w && left + x < to.w(); ++x)
                {
                    const float a = std::clamp(c[3].at(x, y), 0.0f, 1.0f);
                    for (int i = 0; i < 3; ++i)
                        drawn.c[i].at(left + x, above + y) = a > 0.0f ? std::clamp(c[i].at(x, y) / std::max(a, 1e-3f), 0.0f, 1.0f) : 0.0f;
                    drawn.c[3].at(left + x, above + y) = a * cell.top;
                }
            putCell(to, drawn, cell);
        }
        UnloadImage(image);
        return x1 > x0;
    }

    void saveSheet(const fs::path &file, const Sheet &s)
    {
        Bytes pixels(s.c[0].v.size() * 4);
        for (size_t c = 0; c < 4; ++c)
            for (size_t i = 0; i < s.c[c].v.size(); ++i)
                pixels[i * 4 + c] = byte(s.c[c].v[i] * 255.0f);
        int size = 0;
        unsigned char *data = ExportImageToMemory(Image{pixels.data(), s.w(), s.h(), 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8}, ".png", &size);
        fs::create_directories(file.parent_path());
        const bool good = data && size > 0;
        if (good)
            write(file, data, static_cast<size_t>(size));
        MemFree(data);
        if (!good)
            fail("a font's picture could not be made");
    }

    // (one more when the keys' pictures change, the default layout's: a game folder that has the pictures gets those again)
#if defined(__ANDROID__)
    constexpr int kFontsVersion = 3; // (2: the keys beside the game's own letters too, for the PS2 mode)
#else
    constexpr int kFontsVersion = 2;
#endif
    constexpr const char *kAtlases[] = {"DECK", "USUZUFONT", "HUDFONT", "LITTLEFONT", "TARGW24", "6MILL", "6MILL_COL", "BANKGOTHIC", "UIFONT", "WHITE18"};

    // (`more`: the images are there from a version before: only the keys' are made again)
    void fonts(const std::string &name, const DiscPicture &picture, const fs::path &own, const fs::path &steam, const fs::path &out, const std::atomic<bool> &stop, bool more)
    {
        if (std::error_code e; more && !fs::exists(own / ("keys_" + name + ".png"), e))
            return;
        const fs::path rel = fs::path("TFA2") / "FONTS" / (name + ".png");
        const Sheet game = sheetOf(picture);
        if (!more)
            saveSheet(out / "converted" / "textures" / rel, game);
        Sheet text = sharp(game);
        std::vector<Cell> buttons, arrows;
        std::ifstream list(own / "cells.txt");
        const std::optional<Sheet> letters = ownSheet(own / ("text_" + name + ".png"));
        for (std::string line; std::getline(list, line);)
        {
            std::istringstream in(line);
            std::string atlas;
            Cell c{};
            in >> atlas >> c.kind >> c.x0 >> c.y0 >> c.x1 >> c.y1 >> c.box[0] >> c.box[1] >> c.box[2] >> c.box[3] >> c.top;
            if (!in || atlas != name || c.x0 < 0 || c.y0 < 0 || c.x1 > game.w() || c.y1 > game.h())
                continue;
            for (float &v : c.box)
                v *= static_cast<float>(kFine) / static_cast<float>(kSheets);
            c.top /= 255.0f;
            if (c.kind == "letter" || c.kind == "arrow")
            {
                if (letters)
                    putCell(text, *letters, c);
                if (c.kind == "arrow")
                    arrows.push_back(c);
            }
            else
                buttons.push_back(c);
        }
        const Sheet plain = buttons.empty() ? Sheet() : larger(game);
        const auto make = [&](const std::string &set, const Sheet &base, const std::string &look)
        {
            if (stop)
                fail("Stopped.");
            if (more && look != "keys")
                return;
            Sheet s = base;
            const std::optional<Sheet> drawn = look == "ps2" ? plain : ownSheet(own / (look + "_" + name + ".png"));
            if (drawn && !buttons.empty())
            {
                for (const Cell &c : buttons)
                    if (!putSteam(s, steam, look, c))
                        putCell(s, *drawn, c);
                if (look == "keys")
                    for (const Cell &c : arrows)
                        putCell(s, *drawn, c);
            }
            saveSheet(out / "crisp_fonts" / set / rel, s);
        };
        make("text_ps5", text, "ps5");
        make("text_ps2", text, "ps2");
        if (buttons.empty())
            return;
#if defined(__ANDROID__)
        for (const char *look : {"xbox", "switch", "keys"})
            make(std::string("text_") + look, text, look);
        make("keys", plain, "keys");
#else
        make("ps5", plain, "ps5");
        for (const char *look : {"xbox", "xbox360", "switch", "steam", "keys"})
        {
            make(std::string("text_") + look, text, look);
            make(look, plain, look);
        }
#endif
    }
}

namespace disc_art
{
    namespace
    {
        fs::path g_playing;
    }
    void playing(const fs::path &gameFolder) { g_playing = gameFolder; }
    fs::path picture(const char *name)
    {
        std::error_code e;
        const fs::path file = folderOf(g_playing) / name;
        return !g_playing.empty() && fs::is_regular_file(file, e) ? file : fs::path();
    }

    fs::path folderOf(const fs::path &gameFolder) { return gameFolder / "ART"; }

    bool made(const fs::path &gameFolder)
    {
        std::ifstream note(folderOf(gameFolder) / "art.txt");
        int version = 0;
        return note >> version && version == kVersion;
    }

    std::string make(Disc &disc, const fs::path &gameFolder)
    {
        try
        {
            const fs::path folder = folderOf(gameFolder);
            fs::create_directories(folder);
            const std::string at = "USERINTERFACE/TEXTURES/BACKGROUND/", mark = "USERINTERFACE/TEXTURES/ARMADALOGO.ITF";
            const auto pictures = entries(disc, "TFA.ZIP", {at + "BG7.ITF", at + "BG5.ITF", at + "TITLE_OPT2.ITF", at + "VERTGRAD.ITF", at + "TITLE_EYES.ITF", mark});
            const auto letter = entries(disc, "TFA2.ZIP", {"FONTS/6MILL.ITF", "FONTS/6MILL.VBN"});
            for (const auto &[file, name] : {std::pair{"clouds_a.png", "BG7.ITF"}, std::pair{"clouds_b.png", "BG5.ITF"}})
            {
                const Plane p = grey(texture(pictures.at(at + name)));
                save(folder / file, {&p});
            }
            const DiscPicture optimus = texture(pictures.at(at + "TITLE_OPT2.ITF")), eyes = texture(pictures.at(at + "TITLE_EYES.ITF"));
            const Plane face = onScreen(optimus, 0), dark = shadow(texture(pictures.at(at + "VERTGRAD.ITF")));
            save(folder / "optimus.png", {&face});
            save(folder / "shadow.png", {&dark});
            const Plane r = onScreen(eyes, 0), g = onScreen(eyes, 1), b = onScreen(eyes, 2);
            save(folder / "eyes.png", {&r, &g, &b});
            logo(texture(pictures.at(mark)), folder / "logo.png");
            letters(texture(letter.at("FONTS/6MILL.ITF")), letter.at("FONTS/6MILL.VBN"), folder);
            icon(optimus, folder / "icon.ico");
            const std::string note = std::to_string(kVersion) + "\n";
            write(folder / "art.txt", note.data(), note.size());
            return {};
        }
        catch (const std::exception &e)
        {
            return e.what();
        }
    }

    fs::path fontsOf(const fs::path &gameFolder) { return folderOf(gameFolder) / "hd_textures"; }

    namespace
    {
        int fontsVersion(const fs::path &gameFolder)
        {
            std::ifstream note(fontsOf(gameFolder) / "fonts.txt");
            int version = 0;
            return note >> version ? version : 0;
        }
    }
    bool fontsMade(const fs::path &gameFolder) { return fontsVersion(gameFolder) == kFontsVersion; }
    bool fontsThere(const fs::path &gameFolder) { return fontsVersion(gameFolder) > 0; }

    std::string makeFonts(Disc &disc, const fs::path &gameFolder, const fs::path &own, const fs::path &steam, const std::atomic<bool> &stop)
    {
        try
        {
            if (std::error_code e; !fs::exists(own / "cells.txt", e))
                return "the program's own letters are missing";
            std::vector<std::string> names;
            for (const char *atlas : kAtlases)
                names.push_back(std::string("FONTS/") + atlas + ".ITF");
            const auto files = entries(disc, "TFA2.ZIP", names);
            for (const char *atlas : kAtlases)
                fonts(atlas, texture(files.at(std::string("FONTS/") + atlas + ".ITF")), own, steam, fontsOf(gameFolder), stop, fontsThere(gameFolder));
            const std::string note = std::to_string(kFontsVersion) + "\n";
            write(fontsOf(gameFolder) / "fonts.txt", note.data(), note.size());
            return {};
        }
        catch (const std::exception &e)
        {
            return e.what();
        }
    }
}

#endif
