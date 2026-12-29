// HD movies (hd_movies.h): upscaled versions of the game's movies, shown over its picture.
//
// The game decodes its movies (.PSS / .M2V, MPEG-2 at 640x384 to 640x448) into its own buffers at
// the console's size, so an upscaled movie cannot go through it. Instead, while the game plays a
// movie (fmvStreamPS2 alive: overrides.cpp's createFmvStream / destroyFmvStream), the port plays
// the upscaled file for that movie over the window, its sound left to the game:
//   - the file: <folder>\<the movie's path under FMV, no extension>[_reforged].<mkv|mp4|webm>, e.g.
//     movies_hd\CG\EP01\N1_1.mkv (TF_HD_MOVIES=<folder>, "movies_hd" by default; =0: off);
//   - decoded by ffmpeg (hd_movies_decoder.cpp; TF_FFMPEG=<ffmpeg.exe>) at the window's height, at
//     most 1440 lines;
//   - timed by the console's VBlanks since the movie began (movies run at the console's timing),
//     so a pause or a slow host keeps it in step with the game's own sound.
// Nothing changes for a movie with no upscaled file.

#include "hd_movies.h"
#include "hd_movies_decoder.h"
#include "nr_crt.h"

#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#if defined(PS2X_ENABLE_DEBUG_UI)
#include "raylib.h"
#endif

namespace fs = std::filesystem;

namespace hd_movies
{
    namespace
    {
        std::mutex g_mutex;
        std::string g_pendingName; // set on the game thread, opened on the window thread
        bool g_pendingStart = false, g_pendingEnd = false;
        // (TODO 201) A movie that ended before the window thread took its start: never begun (its name, for the log).
        std::string g_cancelledName;
        // (the frames of the movie shown, logged at its end: how well it kept its pace)
        uint32_t g_shownFrames = 0u;
        std::chrono::steady_clock::time_point g_shownSince{};
        // (TF_HD_MOVIE_LAG=<ms>, a test aid: the window thread takes the game's starts and ends only every <ms>, as a
        // window thread held back by a busy PC)
        const int g_takeLagMs = [] {
            const char *v = std::getenv("TF_HD_MOVIE_LAG");
            return v && *v ? std::clamp(std::atoi(v), 0, 60000) : 0;
        }();
        std::atomic<uint64_t> g_startTick{0};
        std::atomic<bool> g_playing{false};
        std::atomic<float> g_shownShape{0.0f}; // (TODO 341: the band's shape on the screen now - setShownShape)
        // (TODO 341, the follow-up) The share of the decoded picture's height that is the movie's own black bar, top and
        // bottom each, when the copy holds the whole 384-row frame (0: the copy is the picture alone). The window thread's.
        float g_barShare = 0.0f;
        int g_width = 0, g_height = 0;

        // ---- the film's own pictures drawn by the window (hd_movies.h gamePicture) ----
        struct Direct
        {
            std::string key; // (the film's; empty: none plays)
            std::vector<uint32_t> pixels;
            uint32_t width = 0, height = 0;
            uint64_t serial = 0;                         // (one for each picture, never back to 0)
            uint32_t served = 0, drawn = 0, shown = 0;   // (this film's: served by the decoder, in the game's frames, by the window)
            uint32_t brightest = 0;                      // (the most green of the picture samples: 0 says the decoder's are black)
            std::chrono::steady_clock::time_point servedAt{}, drawnAt{};
        };
        std::mutex g_directMutex;
        Direct g_direct;
        std::atomic<bool> g_covers{false}; // (covers(): said by the window's last drawing)
        std::atomic<int64_t> g_directWaitsSinceNs{0}; // (when the picture the window has not drawn yet came; 0: none)

        int64_t clockNs() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

        bool directOn()
        {
            static const bool on = [] {
                const char *v = std::getenv("TF_MOVIE_DIRECT");
#if defined(__ANDROID__)
                return !(v && *v == '0');
#else
                return v && *v == '1';
#endif
            }();
            return on;
        }

        void directStarted(const std::string &key)
        {
            std::lock_guard<std::mutex> lock(g_directMutex);
            const uint64_t serial = g_direct.serial;
            g_direct = Direct{};
            g_direct.serial = serial;
            g_direct.key = key;
            g_directWaitsSinceNs = 0;
        }

        void directEnded()
        {
            std::lock_guard<std::mutex> lock(g_directMutex);
            if (!g_direct.key.empty())
                std::fprintf(stderr, "[movie] film %s: %u pictures decoded (%ux%u, green up to %u), %u in the game's frames, %u drawn by the window itself%s\n",
                             g_direct.key.c_str(), g_direct.served, g_direct.width, g_direct.height, g_direct.brightest, g_direct.drawn, g_direct.shown,
                             directOn() ? "" : " (TF_MOVIE_DIRECT=1: on)");
            const uint64_t serial = g_direct.serial;
            g_direct = Direct{};
            g_direct.serial = serial;
            g_directWaitsSinceNs = 0;
        }

        std::string folder()
        {
            const char *env = std::getenv("TF_HD_MOVIES");
            if (env && env[0] == '0' && env[1] == '\0')
                return "";
            return env && *env ? env : "movies_hd";
        }
    }

    // "cdrom0:\\FMV\\CG\\EP01\\N1_1.PSS;1" -> "CG/EP01/N1_1"
    std::string movieKey(std::string name)
    {
        for (char &c : name)
            if (c == '\\')
                c = '/';
        std::string upper = name;
        for (char &c : upper)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const size_t fmv = upper.find("FMV/");
        if (fmv != std::string::npos)
            name = name.substr(fmv + 4);
        const size_t semi = name.find(';');
        if (semi != std::string::npos)
            name = name.substr(0, semi);
        const size_t dot = name.find_last_of('.');
        const size_t slash = name.find_last_of('/');
        if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
            name = name.substr(0, dot);
        while (!name.empty() && name.front() == '/')
            name.erase(name.begin());
        return name;
    }

    std::string filmKey(std::string key)
    {
        const size_t slash = key.find_last_of('/');
        if (const size_t at = slash == std::string::npos ? 0u : slash + 1u; at < key.size() && (key[at] == 'P' || key[at] == 'p'))
            key[at] = 'N';
        return key;
    }

    std::string fileFor(const std::string &key)
    {
        const std::string dir = folder();
        if (dir.empty() || key.empty())
            return "";
        for (const char *suffix : {"", ".reforge", "_reforged"}) // (Reforge writes <name>.reforge.mkv)
            for (const char *ext : {".mkv", ".mp4", ".webm"})
            {
                const fs::path p = fs::path(dir) / (key + suffix + ext);
                std::error_code e;
                if (fs::exists(p, e))
                    return p.string();
            }
        return "";
    }

    void movieStarted(PS2Runtime &runtime, const std::string &name)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_pendingName = name;
        g_pendingStart = true;
        g_startTick = runtime.eeScheduler().currentVSyncTick();
        directStarted(movieKey(name));
    }

    void gamePicture(const uint8_t *rgba, uint32_t width, uint32_t height)
    {
        if (!rgba || width == 0u || height == 0u)
            return;
        std::lock_guard<std::mutex> lock(g_directMutex);
        if (g_direct.key.empty())
            return;
        const size_t n = static_cast<size_t>(width) * height;
        if (++g_direct.served % 15u == 1u)
            for (size_t i = 0; i < n; i += 997u)
                g_direct.brightest = std::max<uint32_t>(g_direct.brightest, rgba[i * 4u + 1u]);
        g_direct.width = width;
        g_direct.height = height;
        g_direct.servedAt = std::chrono::steady_clock::now();
        ++g_direct.serial;
        if (!directOn())
            return;
        g_direct.pixels.resize(n);
        std::memcpy(g_direct.pixels.data(), rgba, n * 4u);
        for (uint32_t &p : g_direct.pixels)
            p |= 0xFF000000u; // (its alpha is the GS's 1.0, 0x80)
        int64_t none = 0;
        g_directWaitsSinceNs.compare_exchange_strong(none, clockNs());
    }

    void gamePictureDrawn()
    {
        std::lock_guard<std::mutex> lock(g_directMutex);
        ++g_direct.drawn;
        g_direct.drawnAt = std::chrono::steady_clock::now();
    }

    // (The game's frame with the same picture comes to the window a few ms after it and is drawn then: only a picture none
    // came for asks for a drawing of its own.)
    bool pictureWaiting()
    {
        const int64_t since = g_directWaitsSinceNs.load(std::memory_order_relaxed);
        return since != 0 && clockNs() - since > 20000000ll;
    }

    // (TODO 201, 2026-11-08) The game starts and ends a movie on its own thread; the window's thread opens and closes the
    // upscaled one at its next draw. With the PC busy (a video encode on every core, a build) the window's thread fell
    // seconds behind at the start screens: the game had begun and skipped the attract movie (NATTRACT) before the
    // window's thread came round, it found the start and the end both waiting - and took the end for the movie before
    // (none playing), then began this one. Its end already spent, it played on for good over the main menu: a black
    // screen (the movie's black until its first frame, then the attract movie at the busy PC's decoding speed, ~5 a
    // second) while the menu's music played. Now an end that comes while its start still waits cancels the start: the
    // movie is never begun; an end with nothing waiting closes the one playing, as before.
    void movieEnded()
    {
        directEnded();
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_pendingStart)
        {
            g_pendingStart = false;
            g_cancelledName = g_pendingName;
        }
        g_pendingEnd = true;
    }

    bool playing() { return g_playing.load(); }
    bool covers() { return g_covers.load(std::memory_order_relaxed); }

    void setShownShape(float widthOverHeight) { g_shownShape.store(widthOverHeight, std::memory_order_relaxed); }

    bool movieShapeAsPs2()
    {
        static const bool ps2 = [] {
            const char *v = std::getenv("TF_MOVIE_SHAPE");
            return v && (std::tolower(static_cast<unsigned char>(v[0])) == 'p');
        }();
        return ps2;
    }

    float movieShape(const std::string &key)
    {
        const bool bars = filmKey(key) != "NATARI"; // (the Atari logo has no black bars of its own: 384 rows of picture)
        const float rows = bars ? 360.0f : 384.0f;
        // (the PS2's: its 640 x 448 frame filled a 4:3 TV, so a pixel was 0.933 wide)
        return movieShapeAsPs2() ? (4.0f / 3.0f) * (448.0f / rows) : 640.0f / rows;
    }

#if defined(PS2X_ENABLE_DEBUG_UI)
    // A movie's picture at its place in the window: through the CRT filter when it is on (nr_crt.h), as the game's.
    static void showPicture(const Texture2D &texture, const Rectangle &from, const Rectangle &to, int lines)
    {
        g_covers.store(true, std::memory_order_relaxed);
        if (!nr::crt::on() || !nr::crt::draw(texture.id, texture.width, texture.height, from.x, from.y, from.width, from.height, to.x, to.y, to.width, to.height, lines))
            DrawTexturePro(texture, from, to, Vector2{0, 0}, 0.0f, WHITE);
    }

    // The film's newest picture over the window (gamePicture), where the game's own is: while pictures come, once the game draws
    // them - or, should its frames never show one, from the tenth on.
    static void drawDirect()
    {
        static Texture2D texture{};
        static std::vector<uint32_t> pixels;
        static uint64_t have = 0;
        uint32_t width = 0, height = 0;
        bool bars = true;
        {
            std::lock_guard<std::mutex> lock(g_directMutex);
            if (g_direct.key.empty() || g_direct.served == 0u)
                return;
            const auto now = std::chrono::steady_clock::now();
            if (now - g_direct.servedAt > std::chrono::milliseconds(400) ||
                (g_direct.served < 10u && now - g_direct.drawnAt > std::chrono::milliseconds(200)))
            {
                g_directWaitsSinceNs = 0;
                return;
            }
            width = g_direct.width;
            height = g_direct.height;
            bars = filmKey(g_direct.key) != "NATARI"; // (12 black rows of its own above and below: every movie but the Atari logo)
            if (have != g_direct.serial && !g_direct.pixels.empty())
            {
                pixels.swap(g_direct.pixels);
                g_direct.pixels.clear();
                have = g_direct.serial;
                ++g_direct.shown;
                g_directWaitsSinceNs = 0;
            }
            else if (have != g_direct.serial)
                return;
        }
        if (pixels.size() != static_cast<size_t>(width) * height)
            return;
        static uint64_t uploaded = 0;
        if (texture.id == 0 || texture.width != static_cast<int>(width) || texture.height != static_cast<int>(height))
        {
            if (texture.id != 0)
                UnloadTexture(texture);
            Image image{pixels.data(), static_cast<int>(width), static_cast<int>(height), 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
            texture = LoadTextureFromImage(image);
            SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
            uploaded = have;
        }
        else if (uploaded != have)
        {
            UpdateTexture(texture, pixels.data());
            uploaded = have;
        }
        if (texture.id == 0)
            return;
        const float top = bars ? 12.0f * static_cast<float>(height) / 384.0f : 0.0f, rows = static_cast<float>(height) - 2.0f * top;
        const float sw = static_cast<float>(GetScreenWidth()), sh = static_cast<float>(GetScreenHeight());
        const float told = g_shownShape.load(std::memory_order_relaxed);
        const float shape = told > 0.5f ? told : static_cast<float>(width) / rows;
        const float w = std::min(sw, sh * shape), h = w / shape;
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), BLACK);
        showPicture(texture, Rectangle{0, top, static_cast<float>(width), rows}, Rectangle{(sw - w) * 0.5f, (sh - h) * 0.5f, w, h}, bars ? 360 : 384);
    }
#endif

    void draw(PS2Runtime &runtime)
    {
#if defined(PS2X_ENABLE_DEBUG_UI)
        g_covers.store(false, std::memory_order_relaxed);
        static Texture2D texture{};
        static bool haveFrame = false; // (the movie's own first frame shown: until then black, not the last movie's)
        std::string start, cancelled;
        bool end = false;
        static auto lastTake = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        if (g_takeLagMs <= 0 || now - lastTake >= std::chrono::milliseconds(g_takeLagMs))
        {
            lastTake = now;
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_pendingStart)
                start = g_pendingName;
            g_pendingStart = false;
            end = g_pendingEnd;
            g_pendingEnd = false;
            cancelled.swap(g_cancelledName);
        }
        if (!cancelled.empty())
            std::fprintf(stderr, "[hd movies] %s: ended before the window came to it - not shown (TODO 201)\n", movieKey(cancelled).c_str());
        if ((end || !start.empty()) && g_playing)
        {
            hd_movies_decoder::stop();
            g_playing = false;
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_shownSince).count();
            std::fprintf(stderr, "[hd movies] end: %u frames shown in %.1f s (%.1f a second)\n", g_shownFrames, secs,
                         secs > 0.0 ? g_shownFrames / secs : 0.0);
        }
        if (!start.empty())
        {
            const std::string key = movieKey(start);
            const std::string file = fileFor(key);
            if (!file.empty())
            {
                const int height = std::clamp(GetScreenHeight(), 360, 1440) & ~1;
                int width = 0;
                double fps = 30.0;
                hd_movies_decoder::probe(file, height, width, fps);
                // (TODO 341 (4)) Decoded at the movie's own shape, not the file's (the reforged films' 1.42:1 squeezed the
                // picture); TF_MOVIE_SHAPE=file: the file's, as before.
                static const bool fileShape = std::getenv("TF_MOVIE_SHAPE") && std::tolower(static_cast<unsigned char>(*std::getenv("TF_MOVIE_SHAPE"))) == 'f';
                // (TODO 341, the follow-up) The copies come in two layouts: the picture alone (the films: 1.42:1 files, no
                // bars), and the movie's whole 640 x 384 frame with its own 12 black rows above and below the picture (the
                // Melbourne House logo: a 5:3 file). The second kind was squeezed into the picture's rectangle bars and
                // all - the logo 6% flat with two thin black bars. It is decoded at the frame's own shape now and drawn
                // without its bar rows. The Atari logo (384 rows of picture) has none. (The level previews' copies are not
                // shown here: they play inside the HQ's scene, nr_movie.cpp.)
                const float fileIs = static_cast<float>(width) / static_cast<float>(height);
                const float wholeFrame = 640.0f / 384.0f;
                // (told by the file's shape: 1.60 to 1.74 is the whole frame - its stream says 1856 x 1082 for a shown
                // 1800 x 1080 - a film's copy is 1.42, a 16:9 copy 1.78)
                const bool hasBars = key != "NATARI" && !fileShape && fileIs > 1.60f && fileIs < 1.74f;
                g_barShare = hasBars ? (key.find("NPSA") != std::string::npos ? 13.0f : 12.0f) / 384.0f : 0.0f;
                if (hasBars)
                    width = (static_cast<int>(height * wholeFrame + 0.5f) + 1) & ~1;
                else if (!fileShape)
                    width = (static_cast<int>(height * movieShape(key) + 0.5f) + 1) & ~1;
                if (hd_movies_decoder::start(file, width, height, fps))
                {
                    haveFrame = false;
                    g_width = width;
                    g_height = height;
                    g_playing = true;
                    g_shownFrames = 0u;
                    g_shownSince = std::chrono::steady_clock::now();
                    std::fprintf(stderr, "[hd movies] %s: %s (%dx%d, %.3f a second%s)\n", key.c_str(), file.c_str(), width, height, fps,
                                 g_barShare > 0.0f ? "; the whole frame: shown without its black bars" : "");
                }
            }
            else
                std::fprintf(stderr, "[hd movies] %s: none in %s\n", key.c_str(), folder().c_str());
        }
        if (!g_playing)
        {
            if (directOn())
                drawDirect();
            return;
        }
        if (texture.id == 0 || texture.width != g_width || texture.height != g_height)
        {
            if (texture.id != 0)
                UnloadTexture(texture);
            Image blank = GenImageColor(g_width, g_height, BLACK);
            texture = LoadTextureFromImage(blank);
            UnloadImage(blank);
            SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
        }
        // The frame for now: the console's VBlanks since the movie began.
        const double moment = static_cast<double>(runtime.eeScheduler().currentVSyncTick() - g_startTick.load()) / EeScheduler::consoleFieldsPerSecond();
        static hd_movies_decoder::Frame frame;
        if (hd_movies_decoder::take(moment, frame) && frame.rgba.size() == static_cast<size_t>(g_width) * g_height)
        {
            UpdateTexture(texture, frame.rgba.data());
            haveFrame = true;
            ++g_shownFrames;
        }
        // (TODO 341) Over the rectangle the game's own movie has (the window's presenter, ps2_runtime.cpp): the band's shape
        // "Menus and movies" asks for (overrides.cpp movieFrameAspect), as large as the window allows, in its middle - the
        // same picture with and without an HD copy. Before it is told (0): the shape it was decoded at.
        const float sw = static_cast<float>(GetScreenWidth()), sh = static_cast<float>(GetScreenHeight());
        const float told = g_shownShape.load(std::memory_order_relaxed);
        const float pictureTop = g_barShare * static_cast<float>(g_height);
        const float pictureRows = static_cast<float>(g_height) - 2.0f * pictureTop;
        const float shape = told > 0.5f ? told : static_cast<float>(g_width) / pictureRows;
        const float w = std::min(sw, sh * shape), h = w / shape;
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), BLACK);
        if (haveFrame)
            showPicture(texture, Rectangle{0, pictureTop, static_cast<float>(g_width), pictureRows}, Rectangle{(sw - w) * 0.5f, (sh - h) * 0.5f, w, h}, 360);
        else
            g_covers.store(true, std::memory_order_relaxed);
#else
        (void)runtime;
#endif
    }
}
