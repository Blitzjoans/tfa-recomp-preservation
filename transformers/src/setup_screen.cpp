// The first start's screen: setup_screen.h has the long form. The work behind its rows is setup_work.cpp's.
#include "setup_screen.h"

#if defined(__vita__)
namespace setup_screen
{
    bool wanted(bool) { return false; }
    bool run(const Game &) { return false; }
    bool isOpen() { return false; }
}
#else

#include "deck.h"
#include "disc_art.h"
#include "game_module.h"
#include "language.h"
#include "menu_style.h"
#include "menu_text.h"
#include "pad_look.h"
#include "setup_place.h"
#include "updates.h"

#include "raylib.h"
#include "runtime/ps2_platform.h"
#include "runtime/ps2_sony_pad.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <system_error>
#include <thread>

namespace fs = std::filesystem;
using menu_text::t;

#if defined(_WIN32)
// (windows.h and raylib.h do not go together: the few calls needed, as they are)
extern "C" __declspec(dllimport) unsigned long __stdcall GetLogicalDrives();
extern "C" __declspec(dllimport) unsigned int __stdcall GetDriveTypeW(const wchar_t *);
extern "C" __declspec(dllimport) unsigned int __stdcall SetErrorMode(unsigned int);
extern "C" __declspec(dllimport) unsigned long __stdcall GetFileAttributesW(const wchar_t *);
extern "C" __declspec(dllimport) unsigned long __stdcall SetThreadExecutionState(unsigned long);
void tfSetWindowIcon(void *window); // profiler.cpp
#endif
#if defined(__ANDROID__)
std::string gpuReport(); // (android/gpu_check.cpp)
#endif

namespace setup_screen
{
    namespace
    {
        std::atomic<bool> g_open{false};

        double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

        std::string lower(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        const char *variable(const char *name)
        {
            const char *v = std::getenv(name);
            return v && *v ? v : nullptr;
        }

        std::string decimal(double value, int decimals)
        {
            char s[32];
            std::snprintf(s, sizeof(s), "%.*f", decimals, value);
            if (language::current() != 1u)
                std::replace(s, s + sizeof(s), '.', ',');
            return s;
        }

        Color shade(Color c, float alpha)
        {
            c.a = static_cast<unsigned char>(std::clamp(static_cast<float>(c.a) * alpha, 0.0f, 255.0f));
            return c;
        }

        constexpr Color kWhite{255, 255, 255, 255}, kRow{150, 175, 240, 255}, kSoft{176, 190, 226, 255}, kGood{120, 226, 160, 255},
            kBad{255, 150, 120, 255}, kBlack{0, 0, 0, 255}, kLine{120, 146, 255, 255};

        // ---- the pictures and the letters -----------------------------------------------------------------------------
        // The disc's, made here (disc_art.h), or what the program brought.
        fs::path g_discArt;
        fs::path art(const char *name)
        {
            std::error_code e;
            if (const fs::path made = g_discArt / name; !g_discArt.empty() && fs::exists(made, e))
                return made;
            return setup_work::ofProgram(fs::path("setup_screen") / name);
        }

        struct Picture
        {
            Texture2D texture{};
            bool there() const { return texture.id != 0u; }
            void load(const char *name)
            {
                if (there())
                    UnloadTexture(texture);
                texture = {};
                std::error_code e;
                const std::string file = setup_disc::text(art(name));
                if (!fs::exists(file, e))
                    return;
                Image image = LoadImage(file.c_str());
                texture = LoadTextureFromImage(image);
                UnloadImage(image);
                if (there())
                    SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
            }
            void draw(Rectangle from, Rectangle to, Color tint) const
            {
                if (there())
                    DrawTexturePro(texture, from, to, Vector2{0.0f, 0.0f}, 0.0f, tint);
            }
            void draw(Rectangle to, Color tint) const
            {
                draw(Rectangle{0.0f, 0.0f, static_cast<float>(texture.width), static_cast<float>(texture.height)}, to, tint);
            }
        };

        // The main menu's background, made as the game makes it (its set of layers: PAL 0x406C30, moved in 0x407250): two sheets of
        // cloud that slide over each other, Optimus Prime over them, all three in the menu's blue and ADDED up, a shadow that rises
        // from the bottom, his eyes added last. Added up here and not by the graphics card: SDL3's window has no such blending.
        class Backdrop
        {
        public:
            void load()
            {
                const std::vector<uint8_t> a = grey("clouds_a.png", kCloud, kCloud), b = grey("clouds_b.png", kCloud, kCloud);
                m_shadow = grey("shadow.png", 1, kHigh);
                m_face = grey("optimus.png", kWide, kHigh);
                m_eyes = pixels("eyes.png", kWide, kHigh, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
                if (a.empty() || b.empty() || m_shadow.empty() || m_face.empty() || m_eyes.empty())
                    return;
                m_eyesFrom = kHigh, m_eyesTo = 0;
                if (there())
                    UnloadTexture(m_picture.texture);
                m_a = twice(a);
                m_b = twice(b);
                for (int y = 0; y < kHigh; ++y) // (the rows his eyes are in)
                    if (std::any_of(m_eyes.begin() + y * kWide * 3, m_eyes.begin() + (y + 1) * kWide * 3, [](uint8_t v) { return v > 2u; }))
                        m_eyesTo = y + 1, m_eyesFrom = std::min(m_eyesFrom, y);
                m_out.assign(static_cast<size_t>(kWide) * kHigh * 4u, 255u);
                m_from = now();
                make(0.0);
                const Image image{m_out.data(), kWide, kHigh, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                m_picture.texture = LoadTextureFromImage(image);
                if (m_picture.there())
                    SetTextureFilter(m_picture.texture, TEXTURE_FILTER_BILINEAR);
            }
            void draw(Rectangle to)
            {
                if (!m_picture.there())
                    return;
                if (const double at = std::floor((now() - m_from) * kSteps); at != m_at) // (the menu's own pace)
                {
                    make(at);
                    UpdateTexture(m_picture.texture, m_out.data());
                }
                m_picture.draw(to, kWhite);
            }
            bool there() const { return m_picture.there(); }

        private:
            // (the game's 512 x 448 screen, twice as fine; the pictures are 512 high: their top 64 rows lie over the screen's)
            static constexpr int kCloud = 512, kWide = 1024, kHigh = 896, kOver = 128;
            static constexpr double kSteps = 30.0;
            static constexpr uint32_t kBlue[3] = {65u, 87u, 175u}; // (the layers' colour, 0x4157AF)

            static std::vector<uint8_t> pixels(const char *name, int w, int h, int format)
            {
                std::error_code e;
                const std::string file = setup_disc::text(art(name));
                if (!fs::exists(file, e))
                    return {};
                Image image = LoadImage(file.c_str());
                std::vector<uint8_t> out;
                if (image.data && image.width == w && image.height == h)
                {
                    ImageFormat(&image, format);
                    const auto *p = static_cast<const uint8_t *>(image.data);
                    out.assign(p, p + static_cast<size_t>(w) * h * (format == PIXELFORMAT_UNCOMPRESSED_R8G8B8 ? 3u : 1u));
                }
                UnloadImage(image);
                return out;
            }
            static std::vector<uint8_t> grey(const char *name, int w, int h) { return pixels(name, w, h, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE); }

            // A sheet twice as large, smoothed, its first column and row once more past its end (it goes round), each row twice.
            static std::vector<uint8_t> twice(const std::vector<uint8_t> &in)
            {
                std::vector<uint8_t> out(static_cast<size_t>(kRow) * (kWide + 1));
                for (int y = 0; y <= kWide; ++y)
                {
                    const int v = (y * 2 - 1 + kWide * 2) % (kWide * 2), y0 = v / 4 % kCloud, y1 = (y0 + 1) % kCloud, fy = v % 4;
                    uint8_t *row = out.data() + static_cast<size_t>(y) * kRow;
                    for (int x = 0; x < kWide; ++x)
                    {
                        const int u = (x * 2 - 1 + kWide * 2) % (kWide * 2), x0 = u / 4 % kCloud, x1 = (x0 + 1) % kCloud, fx = u % 4;
                        const auto at = [&in](int px, int py) { return static_cast<int>(in[static_cast<size_t>(py) * kCloud + px]); };
                        row[x] = static_cast<uint8_t>(((at(x0, y0) * (4 - fx) + at(x1, y0) * fx) * (4 - fy) + (at(x0, y1) * (4 - fx) + at(x1, y1) * fx) * fy + 8) / 16);
                    }
                    std::memcpy(row + kWide, row, kWide);
                    row[kWide * 2] = row[0];
                }
                return out;
            }
            struct Sheet
            {
                const uint8_t *from;
                int x, y;
                uint32_t w[4]; // (of the four around a point; 256 together)
            };
            // The sheet moved by u, v of its size a step.
            static Sheet moved(const std::vector<uint8_t> &sheet, double u, double v)
            {
                const auto part = [](double p) { p = std::fmod(p, 1.0) * kWide; return p < 0.0 ? p + kWide : p; };
                const double x = part(u), y = part(v);
                Sheet s{sheet.data(), std::min(static_cast<int>(x), kWide - 1), std::min(static_cast<int>(y), kWide - 1), {}};
                const auto fx = static_cast<uint32_t>((x - s.x) * 16.0), fy = static_cast<uint32_t>((y - s.y) * 16.0);
                s.w[0] = (16u - fx) * (16u - fy), s.w[1] = fx * (16u - fy), s.w[2] = (16u - fx) * fy, s.w[3] = fx * fy;
                return s;
            }
            void make(double steps)
            {
                m_at = steps;
                const Sheet a = moved(m_a, -0.0006 * steps, 0.0006 * steps), b = moved(m_b, 0.00058 * steps, -0.00009 * steps);
                std::array<uint32_t, kWide> sum;
                const auto add = [&sum](const Sheet &s, int y) {
                    const uint8_t *p = s.from + static_cast<size_t>((y + kOver + s.y) % kWide) * kRow + s.x, *q = p + kRow;
                    for (int x = 0; x < kWide; ++x)
                        sum[x] += (p[x] * s.w[0] + p[x + 1] * s.w[1] + q[x] * s.w[2] + q[x + 1] * s.w[3]) >> 8;
                };
                for (int y = 0; y < kHigh; ++y)
                {
                    const uint8_t *face = m_face.data() + static_cast<size_t>(y) * kWide;
                    for (int x = 0; x < kWide; ++x)
                        sum[x] = face[x];
                    add(a, y);
                    add(b, y);
                    uint8_t *out = m_out.data() + static_cast<size_t>(y) * kWide * 4u;
                    const uint32_t light = m_shadow[static_cast<size_t>(y)] * 257u;
                    for (int c = 0; c < 3; ++c)
                        for (int x = 0; x < kWide; ++x)
                            out[x * 4 + c] = static_cast<uint8_t>((std::min((sum[x] * kBlue[c] * 257u) >> 16, 255u) * light + 32768u) >> 16);
                    if (y < m_eyesFrom || y >= m_eyesTo)
                        continue;
                    const uint8_t *eyes = m_eyes.data() + static_cast<size_t>(y) * kWide * 3u;
                    for (int x = 0; x < kWide; ++x)
                        for (int c = 0; c < 3; ++c)
                            out[x * 4 + c] = static_cast<uint8_t>(std::min(out[x * 4 + c] + ((eyes[x * 3 + c] * kBlue[c] * 257u) >> 16), 255u));
                }
            }

            static constexpr int kRow = kWide * 2 + 1;
            std::vector<uint8_t> m_a, m_b, m_face, m_eyes, m_shadow, m_out;
            int m_eyesFrom = kHigh, m_eyesTo = 0;
            double m_from = 0.0, m_at = 0.0;
            Picture m_picture;
        };

        struct Glyph
        {
            Rectangle from{}; // (in the sheet)
            float above = 0.0f; // (how much higher than a capital it starts: its accent)
        };

        int nextLetter(const char *&s)
        {
            const auto *u = reinterpret_cast<const unsigned char *>(s);
            int n = *u < 0x80 ? 0 : (*u & 0xE0) == 0xC0 ? 1 : (*u & 0xF0) == 0xE0 ? 2 : 3;
            int c = n == 0 ? *u : *u & (0x3F >> n);
            for (++u; n > 0 && (*u & 0xC0) == 0x80; --n, ++u)
                c = c << 6 | (*u & 0x3F);
            s = reinterpret_cast<const char *>(u);
            return c;
        }

        struct Art
        {
            Picture logo, letters, buttons;
            Backdrop back;
            std::map<int, Glyph> glyphs;
            float times = 1.0f; // (the sheet's size to the disc's)
            std::vector<std::string> sets;
            float button = 0.0f;
            Font text{}, small{};
            int textSize = 0, smallSize = 0;

            void load()
            {
#if defined(_WIN32)
                tfSetWindowIcon(GetWindowHandle());
#endif
                glyphs.clear();
                sets.clear();
                logo.load("logo.png");
                letters.load("font.png");
                buttons.load("buttons.png");
                back.load();
                std::ifstream in(art("font.txt"));
                in >> times;
                for (int code = 0; in >> code;)
                {
                    float x0, y0, x1, y1, right, up;
                    if (!(in >> x0 >> y0 >> x1 >> y1 >> right >> up))
                        break;
                    glyphs[code] = {{x0 * times, y0 * times, (x1 - x0) * times, (y1 - y0) * times}, up};
                }
                std::ifstream names(art("buttons.txt"));
                names >> button;
                for (std::string s; names >> s;)
                    sets.push_back(s);
            }

            // The text's letters, made for the window's size (SDL3's window makes them itself at any size).
            void sizes(int large, int little)
            {
                if ((large == textSize && little == smallSize) || (textSize != 0 && ps2_platform::sdl3()))
                {
                    textSize = large;
                    smallSize = little;
                    return;
                }
                std::error_code e;
                std::string file;
                for (const char *f : {"setup_screen/text.otf", "tools/hd_textures/typeface/texgyreadventor-bold.otf"})
                    if (const fs::path at = setup_work::ofProgram(f); file.empty() && fs::exists(at, e))
                        file = setup_disc::text(at);
                static std::vector<int> codes = []
                {
                    std::vector<int> c;
                    for (int i = 32; i < 0x180; ++i)
                        if (i < 127 || i > 160)
                            c.push_back(i);
                    for (int i : {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x201E, 0x2026, 0x20AC, 0xAB, 0xBB})
                        c.push_back(i);
                    return c;
                }();
                if (textSize != 0 && !file.empty())
                {
                    UnloadFont(text);
                    UnloadFont(small);
                }
                text = small = GetFontDefault();
                if (!file.empty())
                {
                    text = LoadFontEx(file.c_str(), large, codes.data(), static_cast<int>(codes.size()));
                    small = ps2_platform::sdl3() ? text : LoadFontEx(file.c_str(), little, codes.data(), static_cast<int>(codes.size()));
                    SetTextureFilter(text.texture, TEXTURE_FILTER_BILINEAR);
                    SetTextureFilter(small.texture, TEXTURE_FILTER_BILINEAR);
                }
                textSize = large;
                smallSize = little;
            }
        };

        // ---- the work: one at a time, on its own thread -----------------------------------------------------------------
        class Work
        {
        public:
            ~Work() { end(); }
            void start(std::function<std::string(setup_disc::Progress &, setup_work::Parts &)> what)
            {
                end();
                m_progress = std::make_unique<setup_disc::Progress>();
                m_parts.clear();
                m_running = true;
                m_from = now();
                m_thread = std::thread([this, what = std::move(what)]
                {
#if defined(_WIN32)
                    SetThreadExecutionState(0x80000001ul); // (the PC stays awake meanwhile: ES_CONTINUOUS | ES_SYSTEM_REQUIRED)
#endif
                    try
                    {
                        m_problem = what(*m_progress, m_parts);
                    }
                    catch (const std::exception &e)
                    {
                        m_problem = e.what();
                    }
                    m_running = false;
                });
            }
            bool busy() const { return m_thread.joinable(); }
            bool running() const { return m_running; }
            setup_disc::Progress &progress() { return *m_progress; }
            double seconds() const { return now() - m_from; }
            // Once it is not running: the problem in the player's language ("" when it went well).
            std::string finish()
            {
                m_thread.join();
                std::string s = t(m_problem.c_str());
                for (size_t i = 0; i < m_parts.size(); ++i)
                    if (const std::string mark = "{" + std::to_string(i) + "}"; s.find(mark) != std::string::npos)
                        s.replace(s.find(mark), mark.size(), t(m_parts[i]));
                return s;
            }
            bool stopped() const { return m_progress && m_progress->stop; }
            void end()
            {
                if (!m_thread.joinable())
                    return;
                m_progress->stop = true;
                m_thread.join();
            }

        private:
            std::thread m_thread;
            std::unique_ptr<setup_disc::Progress> m_progress;
            std::atomic<bool> m_running{false};
            std::string m_problem;
            setup_work::Parts m_parts;
            double m_from = 0.0;
        };

        // ---- the files to choose from (not on a phone, which has its own picker) ------------------------------------------
        enum class What
        {
            Game,
            Film,
            Manual,
            Remove, // (the game taken away again)
            Code,   // (the game's code, after its files: game_module.h)
            Program, // (the program itself put in its place, before them: setup_place.h)
            Place,   // (a folder to put it in)
            Deck,    // (a folder with all a Steam Deck needs, and one for a phone: setup_place.h)
            Phone,
            Out, // (where that folder is made)
            Update // (a newer version of the program, downloaded: updates.h)
        };

        struct Entry
        {
            enum Kind
            {
                File,
                Folder,
                Up,
                This // (the folder shown has the disc's files)
            } kind = File;
            fs::path path;
            std::string name, note;
            bool right = false; // (the disc this program is made for)
        };

        bool suits(What what, const fs::path &p)
        {
            const std::string e = lower(setup_disc::text(p.extension()));
            const auto one = [&](std::initializer_list<const char *> list) { return std::any_of(list.begin(), list.end(), [&](const char *x) { return e == x; }); };
            switch (what)
            {
            case What::Game: return e == ".iso" || e == ".zip";
            case What::Film: return one({".mp4", ".m4v", ".mov", ".mkv", ".avi", ".wmv", ".pss", ".iso"});
            case What::Place:
            case What::Out: return false;
            default: return one({".pdf", ".jpg", ".jpeg", ".png"});
            }
        }

        bool hidden(const fs::path &p)
        {
#if defined(_WIN32)
            const unsigned long a = GetFileAttributesW(p.c_str());
            // (hidden, the system's, or only in the cloud: looking inside would download it)
            return a == 0xFFFFFFFFul || (a & (0x2ul | 0x4ul | 0x1000ul | 0x40000ul | 0x400000ul)) != 0ul;
#else
            const std::string n = p.filename().string();
            return !n.empty() && n[0] == '.';
#endif
        }

        struct Place
        {
            fs::path path;
            const char *name; // (nullptr: the path)
            int deep;         // (folders within folders looked in)
        };

        std::vector<Place> places()
        {
            std::vector<Place> list;
            std::error_code e;
            const auto add = [&](const fs::path &p, const char *name, int deep)
            {
                if (fs::is_directory(p, e))
                    list.push_back({p, name, deep});
            };
            if (const char *only = variable("TF_SETUP_PLACES"))
            {
                std::stringstream in(only);
                for (std::string s; std::getline(in, s, ';');)
                    add(fs::path(std::u8string(s.begin(), s.end())), nullptr, 1);
                return list;
            }
            const auto home = [&](const fs::path &p)
            {
                add(p / "Downloads", "Downloads", 2);
                add(p / "Desktop", "Desktop", 1);
                add(p / "Documents", "Documents", 1);
                add(p / "Videos", "Videos", 1);
            };
#if defined(_WIN32)
            SetErrorMode(1u); // (no "insert a disk" boxes)
            if (setup_work::underWine())
            {
                for (fs::directory_iterator i("Z:\\home", e), last; !e && i != last; i.increment(e))
                {
                    home(i->path());
                    add(i->path(), nullptr, 1);
                }
                add("Z:\\run\\media", "Memory card and drives", 4);
                add("Z:\\", nullptr, 0);
                return list;
            }
            if (const wchar_t *user = _wgetenv(L"USERPROFILE"))
                home(user);
            for (int i = 2; i < 26; ++i) // (A: and B: are floppy drives)
                if (GetLogicalDrives() & (1ul << i))
                {
                    const wchar_t root[] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', 0};
                    if (const unsigned kind = GetDriveTypeW(root); kind > 1u)
                        add(root, nullptr, kind == 4u ? 0 : 2); // (a network drive is not searched)
                }
#else
            if (const char *user = variable("HOME"))
            {
                home(user);
                add(user, nullptr, 1);
            }
            add("/run/media", "Memory card and drives", 4);
            add("/media", "Memory card and drives", 4);
            add("/", nullptr, 0);
#endif
            return list;
        }

        // The files that suit found by themselves, a thread's work: the screen shows them as they come.
        class Search
        {
        public:
            ~Search() { stop(); }
            void start(What what, const setup_disc::Release &release)
            {
                stop();
                m_stop = false;
                m_found.clear();
                m_running = true;
                m_thread = std::thread([this, what, release] { look(what, release); m_running = false; });
            }
            void stop()
            {
                m_stop = true;
                if (m_thread.joinable())
                    m_thread.join();
            }
            bool running() const { return m_running; }
            std::vector<Entry> found() const
            {
                std::lock_guard lock(m_lock);
                return m_found;
            }

        private:
            void add(Entry e)
            {
                std::lock_guard lock(m_lock);
                for (const Entry &x : m_found)
                    if (x.path == e.path)
                        return;
                m_found.insert(e.right ? m_found.begin() : m_found.end(), std::move(e));
            }
            void look(What what, const setup_disc::Release &release)
            {
                const double until = now() + 10.0;
                std::deque<Place> left;
                for (Place &p : places())
                    left.push_back(p);
                while (!left.empty() && !m_stop && now() < until)
                {
                    const Place p = left.front();
                    left.pop_front();
                    std::error_code e;
                    if (what == What::Game && p.path == p.path.root_path() && fs::is_regular_file(p.path / release.elf, e))
                        add({Entry::File, p.path, setup_disc::text(p.path), t("Your disc, in the drive"), true});
                    int seen = 0;
                    for (fs::directory_iterator i(p.path, fs::directory_options::skip_permission_denied, e), last; !e && i != last && !m_stop && ++seen < 4000; i.increment(e))
                    {
                        std::error_code f;
                        const fs::path &path = i->path();
                        if (i->is_directory(f))
                        {
                            const std::string name = lower(setup_disc::text(path.filename()));
                            if (p.deep > 0 && name != "windows" && name.rfind("program", 0) != 0 && name != "users" && name[0] != '$' && !hidden(path))
                                left.push_back({path, nullptr, p.deep - 1});
                            continue;
                        }
                        const std::string x = lower(setup_disc::text(path.extension()));
                        const bool image = x == ".iso";
                        if (!suits(what, path) || x == ".jpg" || x == ".jpeg" || x == ".png" || hidden(path))
                            continue;
                        const uint64_t size = i->file_size(f);
                        const bool zip = x == ".zip";
                        if ((image || zip) && size < (300ull << 20))
                            continue;
                        Entry entry{Entry::File, path, setup_disc::text(path.filename()), decimal(static_cast<double>(size) / 1e9, 1) + " GB", false};
                        if (what == What::Manual || (!image && size < 100000000ull))
                            entry.note = decimal(static_cast<double>(size) / 1e6, 0) + " MB";
                        if (zip)
                        {
                            setup_work::Pack pack;
                            if (!setup_work::inZip({path, {}, {}}, {{}, release}, pack, entry.name))
                                continue;
                            entry.right = true;
                            entry.note = std::string("Transformers  ") + release.serial;
                        }
                        if (image)
                        {
                            setup_disc::Disc disc;
                            std::string problem;
                            if (!disc.open(path, problem))
                                continue;
                            entry.right = what == What::Game && disc.find(release.elf) != nullptr;
                            if (entry.right)
                                entry.note = std::string("Transformers  ") + release.serial;
                            else if (what == What::Film && (disc.find("SLUS_206.68") || disc.find("SLES_523.88") || disc.video()))
                                entry.right = false;
                            else
                                continue; // (another game's: found through its folder, if it is wanted)
                        }
                        add(std::move(entry));
                    }
                }
            }
            mutable std::mutex m_lock;
            std::vector<Entry> m_found;
            std::atomic<bool> m_stop{false}, m_running{false};
            std::thread m_thread;
        };

        // What lies beside the program (setup_work::beside), looked for once at the start and again when a phone lets it look.
        class Beside
        {
        public:
            ~Beside() { stop(); }
            void start(const Game &game, std::optional<setup_work::Pack> already = {})
            {
                stop();
                m_stop = false;
                m_running = true;
                m_thread = std::thread([this, game, already] { m_pack = setup_work::beside(game, m_stop, already ? &*already : nullptr); m_running = false; });
            }
            void stop()
            {
                m_stop = true;
                if (m_thread.joinable())
                    m_thread.join();
            }
            bool running() const { return m_running; }
            const setup_work::Pack &pack() const { return m_pack; } // (not while it runs)

        private:
            setup_work::Pack m_pack;
            std::atomic<bool> m_stop{false}, m_running{false};
            std::thread m_thread;
        };

        // The disc's pictures, made as soon as one is found (setup_work::makeArt).
        class Dresser
        {
        public:
            ~Dresser() { stop(); }
            void start(const Game &game, const setup_work::Chosen &from)
            {
                if (disc_art::made(game.folder) || (m_running && from.path == m_from.path && from.address == m_from.address))
                    return;
                stop();
                m_from = from;
                m_running = true;
                m_thread = std::thread([this, game, from]
                {
                    m_problem = setup_work::makeArt(game, from);
                    m_running = false;
                });
            }
            void stop()
            {
                if (m_thread.joinable())
                    m_thread.join();
            }
            bool running() const { return m_running; }
            // True once, when they are there.
            bool finished()
            {
                if (m_running || !m_thread.joinable())
                    return false;
                m_thread.join();
                std::fprintf(stderr, "[setup] the disc's pictures: %s\n", m_problem.empty() ? "made" : m_problem.c_str());
                return m_problem.empty();
            }

        private:
            setup_work::Chosen m_from;
            std::string m_problem;
            std::atomic<bool> m_running{false};
            std::thread m_thread;
        };

        std::vector<Entry> listFolder(What what, const fs::path &folder, const setup_disc::Release &release)
        {
            std::vector<Entry> folders, files, list;
            std::error_code e;
            for (fs::directory_iterator i(folder, fs::directory_options::skip_permission_denied, e), last; !e && i != last; i.increment(e))
            {
                std::error_code f;
                if (hidden(i->path()) && folder != folder.root_path())
                    continue;
                const std::string name = setup_disc::text(i->path().filename());
                if (i->is_directory(f))
                {
                    if (name[0] != '$')
                        folders.push_back({Entry::Folder, i->path(), name, "", false});
                }
                else if (suits(what, i->path()))
                {
                    const double size = static_cast<double>(i->file_size(f));
                    files.push_back({Entry::File, i->path(), name, size >= 1e9 ? decimal(size / 1e9, 1) + " GB" : decimal(size / 1e6, 1) + " MB", false});
                }
            }
            const auto order = [](const Entry &a, const Entry &b) { return lower(a.name) < lower(b.name); };
            std::sort(folders.begin(), folders.end(), order);
            std::sort(files.begin(), files.end(), order);
            list.push_back({Entry::Up, folder.parent_path(), t("Back to the folder above"), "", false});
            if (what == What::Game && fs::is_regular_file(folder / release.elf, e))
                list.push_back({Entry::This, folder, t("Use this folder: it has the disc's files"), "", true});
            if (what == What::Place || what == What::Out)
                list.push_back({Entry::This, folder, what == What::Place ? t("Install it here") : t("Make it here"), "", true});
            list.insert(list.end(), files.begin(), files.end());
            list.insert(list.end(), folders.begin(), folders.end());
            return list;
        }

        // ---- the player's hands -----------------------------------------------------------------------------------------
        struct Hands
        {
            bool up = false, down = false, left = false, right = false, ok = false, back = false;
            bool phone = false; // (that back is the phone's own, a button or a gesture: on the first page it leaves, as in any app)
            Vector2 at{-1.0f, -1.0f}; // (the pointer)
            bool moved = false, click = false;
            float roll = 0.0f; // (rows of a list, by the wheel or a finger)
        };

        enum class Device
        {
            Keys,
            Pad,
            Pointer
        };

        class Reader
        {
        public:
            Device device = menu_style::touch() ? Device::Pointer : Device::Keys;

            Hands read(float rowHeight)
            {
                Hands h;
                bool dirs[4] = {IsKeyDown(KEY_UP) || IsKeyDown(KEY_W), IsKeyDown(KEY_DOWN) || IsKeyDown(KEY_S), IsKeyDown(KEY_LEFT) || IsKeyDown(KEY_A), IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D)};
                bool ok = IsKeyDown(KEY_ENTER) || IsKeyDown(KEY_KP_ENTER) || IsKeyDown(KEY_SPACE) || IsKeyDown(KEY_X);
                bool back = IsKeyDown(KEY_ESCAPE) || IsKeyDown(KEY_BACKSPACE) || IsKeyDown(KEY_T);
                if (dirs[0] || dirs[1] || dirs[2] || dirs[3] || ok || back)
                    device = Device::Keys;
                if (IsWindowFocused())
                    pads(dirs, ok, back);
                // (it comes as F1, android/java/.../GameActivity.java: nobody has a keyboard for that)
                const bool phone = menu_style::touch() && IsKeyDown(KEY_F1);
                back = back || phone;
                const double t0 = now();
                bool fire[4] = {};
                for (int i = 0; i < 4; ++i)
                {
                    if (dirs[i] && !m_dirs[i])
                    {
                        fire[i] = true;
                        m_since[i] = m_last[i] = t0;
                    }
                    else if (dirs[i] && t0 - m_since[i] >= 0.35 && t0 - m_last[i] >= 0.08)
                    {
                        fire[i] = true;
                        m_last[i] = t0;
                    }
                    m_dirs[i] = dirs[i];
                }
                h.up = fire[0], h.down = fire[1], h.left = fire[2], h.right = fire[3];
                h.ok = ok && !m_ok && m_ready;
                h.back = back && !m_back && m_ready;
                h.phone = h.back && phone;
                m_ok = ok, m_back = back;
                m_ready = m_ready || (!ok && !back); // (what was held when the screen opened is not for it)

                h.at = GetMousePosition();
                h.moved = std::fabs(h.at.x - m_at.x) + std::fabs(h.at.y - m_at.y) > 1.0f;
                if (h.moved && m_pointed)
                    device = Device::Pointer;
                m_pointed = true;
                h.roll = -GetMouseWheelMove() * 2.0f;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                {
                    device = Device::Pointer;
                    m_down = h.at;
                    m_dragged = false;
                }
                if (IsMouseButtonDown(MOUSE_BUTTON_LEFT))
                {
                    if (std::fabs(h.at.y - m_down.y) > rowHeight * 0.45f)
                        m_dragged = true;
                    if (m_dragged)
                        h.roll += (m_at.y - h.at.y) / rowHeight;
                }
                h.click = IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && !m_dragged;
                m_at = h.at;
                return h;
            }

        private:
            void pads(bool (&dirs)[4], bool &ok, bool &back)
            {
                using namespace ps2x::sonypad;
                bool d[4] = {}, o = false, b = false;
                InputState s;
                if (readHostPad(s))
                {
                    const auto stick = [](uint8_t v, bool low) { return low ? v < 0x34 : v > 0xCC; };
                    d[0] = (s.buttons & kUp) || stick(s.ly, true);
                    d[1] = (s.buttons & kDown) || stick(s.ly, false);
                    d[2] = (s.buttons & kLeft) || stick(s.lx, true);
                    d[3] = (s.buttons & kRight) || stick(s.lx, false);
                    o = (s.buttons & (kCross | kOptions)) != 0u;
                    b = (s.buttons & (kTriangle | kCircle)) != 0u;
                    sony = true;
                }
                else if (glfwGamepadsAllowed())
                {
                    sony = false;
                    for (int i = 0; i < 4; ++i)
                    {
                        if (!IsGamepadAvailable(i))
                            continue;
                        const float x = GetGamepadAxisMovement(i, GAMEPAD_AXIS_LEFT_X), y = GetGamepadAxisMovement(i, GAMEPAD_AXIS_LEFT_Y);
                        d[0] |= IsGamepadButtonDown(i, GAMEPAD_BUTTON_LEFT_FACE_UP) || y < -0.6f;
                        d[1] |= IsGamepadButtonDown(i, GAMEPAD_BUTTON_LEFT_FACE_DOWN) || y > 0.6f;
                        d[2] |= IsGamepadButtonDown(i, GAMEPAD_BUTTON_LEFT_FACE_LEFT) || x < -0.6f;
                        d[3] |= IsGamepadButtonDown(i, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || x > 0.6f;
                        o |= IsGamepadButtonDown(i, GAMEPAD_BUTTON_RIGHT_FACE_DOWN) || IsGamepadButtonDown(i, GAMEPAD_BUTTON_MIDDLE_RIGHT);
                        b |= IsGamepadButtonDown(i, GAMEPAD_BUTTON_RIGHT_FACE_UP) || IsGamepadButtonDown(i, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
                    }
                }
                if (d[0] || d[1] || d[2] || d[3] || o || b)
                    device = Device::Pad;
                for (int i = 0; i < 4; ++i)
                    dirs[i] = dirs[i] || d[i];
                ok = ok || o;
                back = back || b;
            }

        public:
            bool sony = false;

        private:
            bool m_dirs[4] = {}, m_ok = false, m_back = false, m_ready = false, m_pointed = false, m_dragged = false;
            double m_since[4] = {}, m_last[4] = {};
            Vector2 m_at{}, m_down{};
        };

        // ---- the tests' player ------------------------------------------------------------------------------------------
        struct Script
        {
            std::vector<std::string> steps;
            size_t at = 0;
            double next = 0.0;
            std::string shot;
            bool quit = false;

            Script()
            {
                if (const char *s = variable("TF_SETUP_SCRIPT"))
                {
                    std::stringstream in(s);
                    for (std::string x; std::getline(in, x, ',');)
                        steps.push_back(x);
                    next = now() + 1.0;
                }
            }
            void play(Hands &h, bool busy)
            {
                if (at >= steps.size() || now() < next)
                    return;
                const std::string s = steps[at];
                if (s == "done" && busy)
                    return;
                ++at;
                next = now() + 0.3;
                std::fprintf(stderr, "[setup] script: %s\n", s.c_str());
                h.up |= s == "up", h.down |= s == "down", h.left |= s == "left", h.right |= s == "right", h.ok |= s == "ok", h.back |= s == "back";
                quit = s == "quit";
                if (s.rfind("wait:", 0) == 0)
                    next = now() + std::atof(s.c_str() + 5);
                else if (s.rfind("shot:", 0) == 0)
                    shot = s.substr(5);
                else if (float x = 0.0f, y = 0.0f; std::sscanf(s.c_str(), "click:%f:%f", &x, &y) == 2)
                {
                    h.at = Vector2{x * static_cast<float>(GetScreenWidth()), y * static_cast<float>(GetScreenHeight())};
                    h.click = h.moved = true;
                }
            }
        };

        // ---- the screen -------------------------------------------------------------------------------------------------
        class Screen
        {
        public:
            explicit Screen(const Game &game) : m_game(game), m_artGame(game)
            {
                if (!setup_place::installing())
                    return;
                m_placed = false;
                m_place = setup_place::first();
                m_game.folder = m_place / "game"; // (the pictures are made in this program's own folder meanwhile: nothing is put anywhere before the player says so)
            }

            bool run()
            {
                dress();
                m_art.load();
                m_row = m_placed && setup_work::gameThere(m_game) ? (setup_work::filmThere(m_game) ? (setup_work::manualThere(m_game) ? 3 : 2) : 1) : 0;
                noteFiles();
                if (const char *tag = variable("TF_SETUP_GET"); tag && m_placed)
                {
                    m_release = tag;
                    m_row = kPlay;
                    newWork();
                    m_what = What::Update;
                    begin();
                }
                else if (setup_place::updating() && setup_work::filesThere(m_game))
                    choose(What::Game); // (the program, and the game's code if it needs another: nothing to ask)
                else
                    lookBeside();
                std::fprintf(stderr, "[setup] open: the game's files %s in %s\n", m_there[0] ? "are" : "are not", setup_disc::text(m_game.folder).c_str());
                if (setup_work::filesThere(m_game))
                {
                    m_dresser.start(disc_art::made(m_game.folder) ? m_game : m_artGame, {m_game.folder, {}, {}});
                    if (!m_there[0] && m_placed && m_release.empty()) // (another version of the program: the game's code is made again, and nothing copied)
                    {
                        newWork();
                        m_what = What::Code;
                        begin();
                    }
                }
                for (bool out = false; !out;)
                {
                    if (WindowShouldClose())
                        break;
                    pad_look::frame();
                    measure();
                    Hands h = m_reader.read(m_lineHeight);
                    m_script.play(h, m_work.busy() || m_search.running() || m_beside.running() || m_dresser.running());
                    if (m_script.quit)
                        break;
                    out = step(h);
#if !defined(__ANDROID__)
                    if (!m_script.shot.empty() && !ps2_platform::sdl3())
                        shootApart(h);
#endif
                    BeginDrawing();
                    ClearBackground(kBlack);
                    draw(h);
                    EndDrawing();
                    if (!m_script.shot.empty())
                        shoot(LoadImageFromScreen()); // (SDL3's window: the last picture shown)
                }
                m_search.stop();
                m_beside.stop();
                m_work.end();
                if (m_play && setup_place::installing())
                    return m_play = false, setup_place::start(m_place), false; // (the one just installed, not this one)
                return m_play;
            }

        private:
            enum class Page
            {
                Main,
                Ways,
                Files,
                Language,
                Working,
                Message
            };
            // The rows: the game, the film, the manual, PLAY, the other devices where this PC makes them, QUIT.
            static constexpr int kPlay = 3, kOthers = 4;
            const bool m_others = setup_place::others();
            const int m_rows = m_others ? 6 : 5;

            // Where this screen's pictures are taken from.
            void dress()
            {
                const fs::path &from = disc_art::made(m_game.folder) ? m_game.folder : m_artGame.folder;
                g_discArt = disc_art::folderOf(from);
                disc_art::playing(from);
            }

            void noteFiles()
            {
                m_there[0] = m_placed && setup_work::gameThere(m_game);
                m_there[1] = setup_work::filmThere(m_game);
                m_there[2] = setup_work::manualThere(m_game);
            }

            void shoot(Image image)
            {
                ExportImage(image, m_script.shot.c_str());
                UnloadImage(image);
                m_script.shot.clear();
            }
#if !defined(__ANDROID__)
            // (raylib's window has no pixels to read while it is hidden: drawn once more, into a picture)
            void shootApart(const Hands &h)
            {
                RenderTexture2D target = LoadRenderTexture(GetScreenWidth(), GetScreenHeight());
                BeginTextureMode(target);
                ClearBackground(kBlack);
                draw(h);
                EndTextureMode();
                Image image = LoadImageFromTexture(target.texture);
                ImageFlipVertical(&image);
                shoot(image);
                UnloadRenderTexture(target);
            }
#endif

            void measure()
            {
                m_w = static_cast<float>(std::max(1, GetScreenWidth()));
                m_h = static_cast<float>(std::max(1, GetScreenHeight()));
                m_u = std::min(m_h, m_w * 0.75f);
                const bool finger = menu_style::touch();
                m_text = std::max(12.0f, std::round(m_u * (finger ? 0.038f : 0.033f)));
                m_small = std::max(10.0f, std::round(m_u * (finger ? 0.032f : 0.027f)));
                m_rowHeight = m_u * 0.056f;
                m_lineHeight = m_u * (finger ? 0.088f : 0.072f);
                m_art.sizes(static_cast<int>(m_text), static_cast<int>(m_small));
            }

            // ---- what it does ----
            void lookBeside()
            {
                m_looking = true;
                m_beside.start(m_game);
            }

            const std::optional<setup_work::Chosen> &foundFor(What what) const { return what == What::Game ? m_pack.disc : what == What::Film ? m_pack.film : m_pack.manual; }

            // A row pressed: what was found beside the program is offered first, and any other file after it.
            void choose(What what)
            {
                if (what == What::Game && !m_there[0] && setup_work::filesThere(m_game))
                {
                    newWork();
                    if (!m_placed)
                        m_queue.push_back({What::Program, {}});
                    if (!setup_work::codeThere(m_game))
                        m_queue.push_back({What::Code, {}});
                    next();
                    return;
                }
                m_what = what;
                if (m_looking)
                {
                    m_wait = what; // (answered as soon as the search ends)
                    m_status = t("Looking for the files...");
                    m_good = false;
                    return;
                }
                m_ways.clear();
                m_shown.clear();
                m_note.clear();
                m_waysTitle.clear();
                const auto show = [&](What w, const std::string &name, const std::string &note)
                {
                    if (const auto &from = foundFor(w))
                        m_shown.push_back({Entry::File, w == What::Game ? fs::path("disc.iso") : fs::path("a.pdf"), name, note, w == What::Game});
                };
                if (foundFor(what))
                {
                    if (what == What::Game)
                        show(What::Game, m_pack.discName, std::string("Transformers  ") + m_game.release.serial);
                    if (what == What::Manual || (what == What::Game && !m_there[2]))
                        show(What::Manual, m_pack.manualName, t("MANUAL"));
                    if (what == What::Film || (what == What::Game && !m_there[1]))
                        show(What::Film, m_pack.filmName, t("MAKING OF"));
                    m_ways.push_back({Way::Take, m_shown.size() > 1u ? t("Install all of it") : what == What::Game ? t("Install it") : t("Use this file")});
                    if (what == What::Game && !m_placed)
                        m_ways.push_back({Way::Where, menu_text::fill("Where: {0}", {setup_disc::text(m_place)})});
                    m_ways.push_back({Way::Browse, t("Choose another file")});
                }
                else if (what == What::Game && m_there[0])
                {
                    m_waysTitle = t("GAME INSTALLED");
                    m_ways.push_back({Way::Browse, t("Copy it from the disc again")});
                }
#if defined(__ANDROID__)
                else if (what == What::Game && !androidCanSearch())
                {
                    m_note = t("An app cannot see what is beside its .apk: choose the file, or let it look in the Downloads folder.");
                    m_ways.push_back({Way::Browse, t("Choose the file: the disc's image or the complete .zip")});
                    m_ways.push_back({Way::Ask, t("Look for it in Downloads (Android asks for permission)")});
                }
                else if (what == What::Game && m_asked)
                {
                    m_note = t("Nothing was found in the Downloads folder.");
                    m_ways.push_back({Way::Browse, t("Choose the file: the disc's image or the complete .zip")});
                }
#endif
                if (m_ways.empty())
                {
                    browse();
                    return;
                }
                if (what == What::Game && m_there[0])
                    m_ways.push_back({Way::Remove, t("Uninstall the game")});
                m_way = 0;
                m_page = Page::Ways;
            }

            // Which device, and where its folder is made.
            void askDevice()
            {
                if (m_out.empty())
                {
                    std::error_code e;
                    m_out = setup_place::installing() ? setup_place::installerFolder() : fs::current_path(e).parent_path();
                }
                m_device.reset();
                m_ways = {{Way::ForDeck, t("For a Steam Deck")}, {Way::ForPhone, t("For an Android phone")}, {Way::WhereOut, menu_text::fill("Where: {0}", {setup_disc::text(m_out)})}};
                m_way = 0;
                m_shown.clear();
                m_waysTitle = t("STEAM DECK AND PHONE");
                m_note = t("It makes a folder to copy to that device, with a text that says what to do. The phone's app is downloaded for it.");
                m_page = Page::Ways;
            }

            void makeFor(What what)
            {
                if (what == What::Phone && !m_pack.disc) // (the phone makes the game from the image, and this PC does not know where it is)
                {
                    m_device = what;
                    m_what = What::Game;
                    browse();
                    return;
                }
                m_device.reset();
                newWork();
                m_what = what;
                begin();
            }

            void askRemove()
            {
                m_ways = {{Way::Keep, t("Leave it as it is")}, {Way::RemoveGame, t("Delete the game, keep my saves")}, {Way::RemoveAll, t("Delete everything, my saves and settings too")}};
                m_way = 0;
                m_shown.clear();
                m_waysTitle = t("UNINSTALL THE GAME");
                m_note = menu_text::fill("The game's files, the making of and the manual are deleted from here: {0} GB. Your disc's image is not touched.",
                                         {decimal(static_cast<double>(setup_work::gameSize(m_game)) / 1e9, 1)});
            }

            void stepWays(Hands &h)
            {
                move(m_way, static_cast<int>(m_ways.size()), h, m_rowAreas);
                if (h.back)
                    m_page = Page::Main;
                else if (h.ok)
                    switch (m_ways[static_cast<size_t>(m_way)].does)
                    {
                    case Way::Take: takeFound(); break;
                    case Way::Where:
                        m_what = What::Place;
                        browse();
                        break;
                    case Way::WhereOut:
                        m_what = What::Out;
                        browse();
                        break;
                    case Way::ForDeck: makeFor(What::Deck); break;
                    case Way::ForPhone: makeFor(What::Phone); break;
                    case Way::Remove: askRemove(); break;
                    case Way::Keep: m_page = Page::Main; break;
                    case Way::Install: openUpdate(); break;
                    case Way::Play: m_play = m_leave = true; break;
                    case Way::RemoveGame:
                    case Way::RemoveAll:
                        m_removeAll = m_ways[static_cast<size_t>(m_way)].does == Way::RemoveAll;
                        m_what = What::Remove;
                        newWork();
                        begin();
                        break;
                    case Way::Browse:
#if defined(__ANDROID__)
                        m_page = Page::Main;
#endif
                        browse();
                        break;
                    case Way::Ask:
#if defined(__ANDROID__)
                        androidAskSearch();
                        m_asking = true;
#endif
                        break;
                    }
            }

            // Everything found, one after another: the game and then what is not there yet.
            void takeFound()
            {
                newWork();
                if (m_what == What::Game && !m_placed)
                    m_queue.push_back({What::Program, {}});
                m_queue.push_back({m_what, *foundFor(m_what)});
                if (m_what == What::Game)
                    queueRest(m_pack);
                next();
            }

            void queueRest(const setup_work::Pack &pack)
            {
                const auto add = [&](What w, const std::optional<setup_work::Chosen> &from)
                {
                    if (from && !m_there[static_cast<int>(w)] && std::none_of(m_queue.begin(), m_queue.end(), [&](const Job &j) { return j.what == w; }))
                        m_queue.push_back({w, *from});
                };
                add(What::Manual, pack.manual);
                add(What::Film, pack.film);
            }

            void newWork()
            {
                m_queue.clear();
                m_failed.clear();
                m_added = 0;
            }

            void next()
            {
                m_what = m_queue.front().what;
                m_from = m_queue.front().from;
                m_queue.pop_front();
                m_tongue = static_cast<int>(language::current()) - 1;
                if (!m_from.path.empty() || !m_from.address.empty())
                    std::fprintf(stderr, "[setup] found: %s%s%s\n", m_from.address.empty() ? setup_disc::text(m_from.path).c_str() : m_from.address.c_str(), m_from.piece.empty() ? "" : " > ", m_from.piece.c_str());
                begin();
            }

            void browse()
            {
                const What what = m_what;
#if defined(__ANDROID__)
                androidPickFile();
                m_picking = true;
#else
                m_page = Page::Files;
                m_folder.clear();
                m_first = 0.0f;
                m_file = 0;
                m_touched = false;
                m_early = false;
                m_search.stop();
                m_places = places();
                if (what == What::Place || what == What::Out)
                    enter(nearest(what == What::Place ? m_place : m_out));
                else
                    m_search.start(what, m_game.release);
#endif
            }

#if !defined(__ANDROID__)
            // The folder itself, or the first above it that is there.
            static fs::path nearest(fs::path folder)
            {
                std::error_code e;
                while (!fs::is_directory(folder, e) && folder.has_parent_path() && folder.parent_path() != folder)
                    folder = folder.parent_path();
                return folder;
            }
#endif

            void chosen(setup_work::Chosen from)
            {
                m_search.stop();
                if (m_what == What::Out)
                {
                    m_out = from.path;
                    askDevice();
                    return;
                }
                if (m_device) // (the image for a phone's folder)
                {
                    m_pack.discName = setup_disc::text(from.path.filename());
                    m_pack.disc = std::move(from);
                    makeFor(*m_device);
                    return;
                }
                if (m_what == What::Place)
                {
                    m_place = setup_place::inside(from.path);
                    m_game.folder = m_place / "game";
                    noteFiles();
                    std::fprintf(stderr, "[setup] to: %s\n", setup_disc::text(m_place).c_str());
                    choose(What::Game);
                    m_page = Page::Ways;
                    return;
                }
                if (m_what == What::Game && !m_placed) // (once more the page that says where)
                {
                    m_pack.discName = setup_disc::text(from.path.filename());
                    m_pack.disc = std::move(from);
                    choose(What::Game);
                    return;
                }
                std::fprintf(stderr, "[setup] chosen: %s\n", from.address.empty() ? setup_disc::text(from.path).c_str() : from.address.c_str());
                m_from = std::move(from);
                newWork();
                if (m_what == What::Manual)
                {
                    m_page = Page::Language;
                    m_tongue = static_cast<int>(language::current()) - 1;
                    return;
                }
                begin();
            }

            // The program's own folder, once it is installed.
            fs::path home() const
            {
                std::error_code e;
                return m_placed && !m_place.empty() ? m_place : fs::current_path(e);
            }

            void begin()
            {
                if (m_what == What::Game)
                    m_dresser.start(m_artGame, m_from);
                static const char *const codes[] = {"en", "fr", "es", "de", "it"};
                m_page = Page::Working;
                m_status.clear();
                m_more = std::make_shared<setup_work::Pack>();
                m_work.start([game = m_game, out = m_out, pack = m_pack, program = home(), from = m_from, what = m_what, tag = m_release, more = m_more, place = m_place, all = m_removeAll, code = std::string(codes[std::clamp(m_tongue, 0, 4)])](setup_disc::Progress &p, setup_work::Parts &parts)
                             { return what == What::Remove ? setup_work::removeGame(game, all, p, parts)
                                      : what == What::Update ? setup_place::getUpdate(tag, p, parts)
                                      : what == What::Program ? setup_place::put(place, p, parts)
                                      : what == What::Code ? setup_work::makeCode(game, p, parts)
                                      : what == What::Deck || what == What::Phone ? setup_place::makeFor(what == What::Deck ? setup_place::Device::Deck : setup_place::Device::Phone, program, game, pack, out, p, parts)
                                      : what == What::Game ? setup_work::installGame(game, from, p, parts, more.get())
                                      : what == What::Film ? setup_work::addFilm(game, from, p, parts)
                                                           : setup_work::addManual(game, from, code, p, parts); });
            }

            void finished()
            {
                const bool stopped = m_work.stopped();
                const std::string problem = m_work.finish();
                const bool game = m_what == What::Game || m_what == What::Code || m_what == What::Program; // (the first row's work)
                m_placed = m_placed || (m_what == What::Program && problem.empty());
                noteFiles();
                std::fprintf(stderr, "[setup] %s: %s\n", m_what == What::Update ? "the new version" : m_what == What::Remove ? "uninstalled" : m_what == What::Deck || m_what == What::Phone ? "another device's folder" : m_what == What::Program ? "the program" : m_what == What::Code ? "the game's code" : m_what == What::Game ? "the game" : m_what == What::Film ? "the film" : "the manual", problem.empty() ? "done" : problem.c_str());
                if (problem.empty())
                    ++m_added;
                else if (!stopped && m_failed.empty())
                    m_failed = problem;
                if (m_what == What::Game && problem.empty())
                {
                    m_dresser.start(m_game, {m_game.folder, {}, {}}); // (from a .zip that has it compressed, they could not be made before)
                    queueRest(*m_more); // (a .zip chosen by hand: what else it has goes in too)
                    if (!setup_work::codeThere(m_game))
                        m_queue.push_front({What::Code, {}});
                }
                if (game && problem.empty() && !m_there[0])
                    --m_added; // (more of the same row's work follows)
                if (game && m_there[0])
                {
                    m_dresser.stop();
                    if (!setup_place::updating()) // (the player may have put the icon elsewhere, or taken it away)
                        m_icon = setup_place::icon(home(), disc_art::folderOf(m_game.folder) / "icon.ico") || m_icon;
                }
                if (m_what == What::Remove && problem.empty())
                    setup_place::removeIcon(m_game.folder.parent_path());
                if (stopped || (game && !problem.empty()))
                    m_queue.clear();
                if (!m_queue.empty())
                {
                    next();
                    return;
                }
                if (m_what == What::Update && problem.empty())
                {
                    openUpdate();
                    return;
                }
                if (game && m_there[0] && setup_place::updating())
                {
                    m_play = m_leave = true; // (put in its place: the game goes on by itself)
                    return;
                }
                m_page = Page::Main;
                m_good = m_failed.empty() && !stopped;
                if (m_what == What::Remove && problem.empty())
                {
#if defined(__ANDROID__)
                    m_status = t("The game is uninstalled. To take the program away too, uninstall the app from Android.");
#else
                    m_status = t("The game is uninstalled. To take the program away too, delete its folder: there is nothing of it anywhere else.");
#endif
                    m_row = 0;
                }
                else if (m_good && (m_what == What::Deck || m_what == What::Phone))
                {
                    const fs::path made = setup_place::folderFor(m_what == What::Deck ? setup_place::Device::Deck : setup_place::Device::Phone, m_out);
                    m_status = menu_text::fill("The folder is ready: {0}. The text in it says what to do with it.", {setup_disc::text(made)});
                    setup_place::show(made);
                }
                else if (m_good && m_added > 1)
                {
                    m_status = m_icon ? t("Everything is installed, with an icon on the desktop: press PLAY.") : t("Everything is installed: press PLAY.");
                    m_row = 3;
                }
                else if (m_good)
                {
                    m_status = game && m_icon ? t("The game is installed, with an icon on the desktop. You can add the making of and the manual now, later from F1 > About, or not at all.")
                               : game ? t("The game is installed. You can add the making of and the manual now, later from F1 > About, or not at all.")
                               : m_what == What::Film ? t("The film is there: the main menu has a new row.")
                                                      : t("The manual is there: the main menu has a new row.");
                    m_row = game ? 3 : m_row;
                }
                else if (stopped)
                    m_status = m_what == What::Game   ? t("Stopped. What is copied already is kept: choosing the same disc goes on from there.")
                               : m_what == What::Code ? t("Stopped. What is made already is kept: the first row goes on from there.")
                                                      : t("Stopped.");
                else
                {
                    m_message = m_failed;
                    m_page = Page::Message;
                    m_row = m_added > 0 ? 3 : m_row;
                }
            }

            // The version downloaded, opened: this one ends for it, or Android asks about it meanwhile.
            void openUpdate()
            {
                const bool opened = setup_place::openUpdate();
#if defined(__ANDROID__)
                m_shown.clear();
                m_waysTitle = menu_text::fill("NEW VERSION {0}", {m_release.substr(1)});
                m_note = opened ? t("The new version is downloaded, and Android asks whether to install it. The first time it also asks you to let this app install others. When it is done, open the game again.")
                                : t("The new version is downloaded, but Android's installer could not be opened.");
                m_ways = {{Way::Install, t("Install the new version")}, {Way::Play, t("Go on with this one")}};
                m_way = 0;
                m_page = Page::Ways;
#else
                m_leave = opened;
                m_page = Page::Message;
                m_message = t("The new version could not be opened. An antivirus may have stopped it.");
#endif
            }

            bool enabled(int row) const { return row == 0 || row == m_rows - 1 || m_there[0]; }

            // True: the screen is left.
            bool step(Hands &h)
            {
                if (m_page == Page::Working && !m_work.running())
                    finished();
                if (m_leave)
                    return true;
                if (m_dresser.finished())
                {
                    dress();
                    m_art.load();
                }
                if (m_page == Page::Files && m_what == What::Game && !m_dresser.running())
                    if (const auto found = m_search.found(); !found.empty() && found[0].right)
                        m_dresser.start(m_artGame, {found[0].path, {}, {}});
                if (m_early)
                {
                    if (const auto found = m_search.found(); !found.empty() && found[0].right)
                    {
                        m_early = false;
                        m_search.stop();
                        setup_work::Pack pack;
                        if (lower(setup_disc::text(found[0].path.extension())) != ".zip" || !setup_work::inZip({found[0].path, {}, {}}, m_game, pack, found[0].name))
                        {
                            pack.disc = setup_work::Chosen{found[0].path, {}, {}};
                            pack.discName = found[0].name;
                        }
                        std::fprintf(stderr, "[setup] on this device: %s\n", setup_disc::text(found[0].path).c_str());
                        m_looking = true;
                        m_beside.start(m_game, pack);
                    }
                    else if (!m_search.running())
                        m_early = false;
                }
                if (m_looking && !m_beside.running())
                {
                    m_looking = false;
                    m_pack = m_beside.pack();
                    if (m_pack.disc)
                        m_dresser.start(m_artGame, *m_pack.disc);
#if !defined(__ANDROID__)
                    else if (!setup_work::filesThere(m_game) && !m_wait) // (nothing beside it: in the places where people have such files)
                    {
                        m_early = true;
                        m_search.start(What::Game, m_game.release);
                    }
#endif
                    std::fprintf(stderr, "[setup] beside the program: %s\n", m_pack.names().empty() ? "nothing" : m_pack.names().c_str());
                    if (m_wait)
                    {
                        const What what = *m_wait;
                        m_wait.reset();
                        m_status.clear();
                        choose(what);
                    }
                }
#if defined(__ANDROID__)
                if (m_asking && androidCanSearch())
                {
                    m_asking = false;
                    m_asked = true;
                    lookBeside();
                    if (m_page == Page::Ways)
                    {
                        m_page = Page::Main;
                        choose(What::Game);
                    }
                }
                if (std::string address; m_picking && androidPicked(address))
                {
                    m_picking = false;
                    if (!address.empty())
                        chosen({{}, address, {}});
                }
                if (m_picking && h.back)
                    m_picking = false; // (the picker is in front of this screen: it is gone if this gets a press)
                if (m_picking)
                    return false;
#endif
                if (m_backArea.width > 0.0f && h.click && CheckCollisionPointRec(h.at, m_backArea))
                {
                    h.back = true;
                    h.click = false;
                }
                switch (m_page)
                {
                case Page::Main: return stepMain(h);
                case Page::Ways: stepWays(h); break;
                case Page::Files: stepFiles(h); break;
                case Page::Language:
                    move(m_tongue, 5, h, m_rowAreas);
                    if (h.back)
                        m_page = Page::Main;
                    else if (h.ok)
                        begin();
                    break;
                case Page::Working:
                    if (h.back)
                        m_work.progress().stop = true;
                    break;
                case Page::Message:
                    if (h.ok || h.back || h.click)
                        m_page = Page::Main;
                    break;
                }
                return m_leave;
            }

            // Up and down over `count` rows, or the pointer over their places; a click is OK.
            void move(int &row, int count, Hands &h, const std::vector<Rectangle> &areas, const std::function<bool(int)> &can = nullptr)
            {
                const int by = h.down ? 1 : h.up ? -1 : 0;
                for (int k = 1; by != 0 && k <= count; ++k)
                    if (const int n = ((row + by * k) % count + count) % count; !can || can(n))
                    {
                        row = n;
                        break;
                    }
                if (h.moved || h.click)
                {
                    bool on = false;
                    for (size_t i = 0; i < areas.size() && static_cast<int>(i) < count; ++i)
                        if (CheckCollisionPointRec(h.at, areas[i]) && (!can || can(static_cast<int>(i))))
                        {
                            row = static_cast<int>(i);
                            on = true;
                        }
                    if (h.click && on)
                        h.ok = true;
                }
                if (h.up || h.down || h.ok)
                    m_since = now();
            }

            bool stepMain(Hands &h)
            {
                if (h.phone)
                    return true;
                const int before = m_row;
                move(m_row, m_rows, h, m_rowAreas, [this](int r) { return enabled(r); });
                if (m_row != before)
                    m_status.clear();
                if (!h.ok)
                    return false;
                switch (m_row)
                {
                case 0: choose(What::Game); return false;
                case 1: choose(What::Film); return false;
                case 2: choose(What::Manual); return false;
                case kPlay: m_play = true; return true;
                default:
                    if (m_row == m_rows - 1)
                        return true;
                    askDevice();
                    return false;
                }
            }

            // The list shown: at the start what was found and the places to look in; in a folder what it has.
            std::vector<Entry> entries()
            {
                if (!m_folder.empty())
                    return m_list;
                std::vector<Entry> list;
                if (m_what != What::Place && m_what != What::Out)
                    list = m_search.found();
                for (const Place &p : m_places)
                    list.push_back({Entry::Folder, p.path, p.name ? t(p.name) : setup_disc::text(p.path), "", false});
                return list;
            }

            void stepFiles(Hands &h)
            {
                const std::vector<Entry> list = entries();
                const int count = static_cast<int>(list.size());
                if (h.back)
                {
                    if (m_what == What::Place)
                    {
                        choose(What::Game);
                        m_page = Page::Ways;
                    }
                    else if (m_what == What::Out || m_device)
                    {
                        m_search.stop();
                        askDevice();
                    }
                    else if (m_folder.empty())
                    {
                        m_search.stop();
                        m_page = Page::Main;
                    }
                    else
                        up();
                    return;
                }
                if (count == 0)
                    return;
                m_touched = m_touched || h.up || h.down;
                if (!m_touched)
                    m_file = 0; // (the best one found goes first)
                m_file = std::clamp(m_file, 0, count - 1);
                if (h.down || h.up)
                    m_file = std::clamp(m_file + (h.down ? 1 : -1), 0, count - 1);
                if (h.left || h.right)
                    m_file = std::clamp(m_file + (h.right ? m_visible : -m_visible), 0, count - 1);
                if (h.moved || h.click)
                    for (size_t i = 0; i < m_rowAreas.size(); ++i)
                        if (CheckCollisionPointRec(h.at, m_rowAreas[i]) && m_rowFirst + static_cast<int>(i) < count)
                        {
                            m_file = m_rowFirst + static_cast<int>(i);
                            m_touched = true;
                            h.ok = h.ok || h.click;
                        }
                m_first += h.roll;
                if (h.up || h.down || h.left || h.right)
                    m_first = std::clamp(m_first, static_cast<float>(m_file - m_visible + 1), static_cast<float>(m_file));
                m_first = std::clamp(m_first, 0.0f, static_cast<float>(std::max(0, count - m_visible)));
                if (!h.ok)
                    return;
                const Entry e = list[static_cast<size_t>(m_file)];
                if (e.kind == Entry::Up)
                    up();
                else if (e.kind == Entry::Folder)
                    enter(e.path);
                else
                    chosen({e.path, {}, {}});
            }

            void enter(const fs::path &folder)
            {
                m_folder = folder;
                m_list = listFolder(m_what, folder, m_game.release);
                m_file = m_list.size() > 1 ? 1 : 0;
                m_first = 0.0f;
                m_touched = true;
            }

            void up()
            {
                const fs::path from = m_folder;
                const bool top = std::any_of(m_places.begin(), m_places.end(), [&](const Place &p) { return p.path == from; }) || from == from.root_path() || from.parent_path().empty();
                if (top)
                {
                    m_folder.clear();
                    m_first = 0.0f;
                }
                else
                    enter(from.parent_path());
                // (the focus on the folder just left)
                const std::vector<Entry> list = entries();
                for (size_t i = 0; i < list.size(); ++i)
                    if (list[i].path == from && list[i].kind == Entry::Folder)
                        m_file = static_cast<int>(i);
                m_first = std::max(0.0f, static_cast<float>(m_file - m_visible / 2));
            }

            // ---- how it is drawn ----
            float width(const Font &f, const std::string &s, float size) const { return MeasureTextEx(f, s.c_str(), size, 0.0f).x; }
            const Font &fontFor(float size) const { return size <= m_small ? m_art.small : m_art.text; }
            void write(const std::string &s, float x, float y, float size, Color c, float align = 0.0f) const
            {
                const Font &f = fontFor(size);
                x -= align == 0.0f ? 0.0f : width(f, s, size) * align;
                const float d = std::max(1.0f, size * 0.06f);
                DrawTextEx(f, s.c_str(), Vector2{std::round(x + d), std::round(y + d)}, size, 0.0f, shade(kBlack, 0.6f * static_cast<float>(c.a) / 255.0f));
                DrawTextEx(f, s.c_str(), Vector2{std::round(x), std::round(y)}, size, 0.0f, c);
            }
            // Broken at its spaces into lines of `most` pixels.
            std::vector<std::string> lines(const std::string &s, float size, float most) const
            {
                std::vector<std::string> out{""};
                std::stringstream in(s);
                for (std::string word, unit; in >> word;)
                {
                    if (word.find_first_not_of("0123456789") == std::string::npos && in >> unit) // (a number stays with what it counts)
                        word += " " + unit;
                    const std::string longer = out.back().empty() ? word : out.back() + " " + word;
                    if (!out.back().empty() && width(fontFor(size), longer, size) > most)
                        out.push_back(word);
                    else
                        out.back() = longer;
                }
                return out;
            }
            // Shortened in its middle to `most` pixels.
            std::string fitting(const std::string &s, float size, float most) const
            {
                if (width(fontFor(size), s, size) <= most)
                    return s;
                std::vector<std::string> letters;
                for (const char *p = s.c_str(); *p;)
                {
                    const char *from = p;
                    nextLetter(p);
                    letters.emplace_back(from, p);
                }
                while (letters.size() > 4)
                {
                    letters.erase(letters.begin() + static_cast<std::ptrdiff_t>(letters.size() / 2));
                    std::string half;
                    for (size_t i = 0; i < letters.size(); ++i)
                        half += (i == letters.size() / 2 ? "..." : "") + letters[i];
                    if (width(fontFor(size), half, size) <= most)
                        return half;
                }
                return s;
            }

            // The game's menu letters: capitals `high` pixels tall. Its width; drawn when `c` has a colour.
            float title(const std::string &s, float x, float y, float high, Color c, float align = 0.0f) const
            {
                if (!m_art.letters.there())
                {
                    const float size = high * 1.35f;
                    if (c.a)
                        write(s, x, y - high * 0.2f, size, c, align);
                    return width(fontFor(size), s, size);
                }
                const float k = high / (20.0f * m_art.times);
                float total = 0.0f;
                for (int pass = 0; pass < 2; ++pass)
                {
                    float at = x - total * align;
                    for (const char *p = s.c_str(); *p;)
                    {
                        const auto g = m_art.glyphs.find(nextLetter(p));
                        if (g == m_art.glyphs.end())
                            continue;
                        const Rectangle &r = g->second.from;
                        if (pass == 1)
                            m_art.letters.draw(r, Rectangle{at, y - g->second.above * k * m_art.times, r.width * k, r.height * k}, c);
                        at += (r.width + 1.2f * m_art.times) * k;
                        if (pass == 0)
                            total = at - x;
                    }
                    if (!c.a)
                        break;
                }
                return total;
            }

            void check(float x, float y, float size, Color c) const
            {
                const float thick = std::max(2.0f, size * 0.16f);
                DrawLineEx(Vector2{x, y + size * 0.52f}, Vector2{x + size * 0.36f, y + size * 0.86f}, thick, c);
                DrawLineEx(Vector2{x + size * 0.32f, y + size * 0.86f}, Vector2{x + size * 0.95f, y + size * 0.14f}, thick, c);
            }

            // The game's 4:3 picture in the window, as its own main menu lies in it.
            Rectangle screen() const { return Rectangle{(m_w - m_u * 4.0f / 3.0f) / 2.0f, (m_h - m_u) / 2.0f, m_u * 4.0f / 3.0f, m_u}; }

            void drawBack(bool menu)
            {
                DrawRectangleRec(Rectangle{0.0f, 0.0f, m_w, m_h}, m_art.back.there() ? kBlack : Color{14, 20, 52, 255});
                m_art.back.draw(screen());
                if (!menu)
                    DrawRectangleRec(Rectangle{0.0f, 0.0f, m_w, m_h}, Color{4, 7, 22, 150});
            }

            // A button of the pad in hand with what it does; its width.
            float prompt(const std::string &what, int button, float x, float y, Color c) const
            {
                const float size = m_text;
                float at = x;
                const char *set = m_reader.device == Device::Keys ? nullptr : "ps";
                if (m_reader.device == Device::Pad && !m_reader.sony)
                    switch (pad_look::look())
                    {
                    case pad_look::Look::PlayStation:
                    case pad_look::Look::PlayStation2: break; // (Cross and Circle: the same on both)
                    case pad_look::Look::Nintendo: set = "switch"; break;
                    case pad_look::Look::Steam: set = "steam"; break;
                    default: set = "xbox"; break;
                    }
                const auto found = set ? std::find(m_art.sets.begin(), m_art.sets.end(), set) : m_art.sets.end();
                if (m_reader.device == Device::Pointer) // (a finger or the mouse: the word itself is the button)
                    ;
                else if (m_art.buttons.there() && found != m_art.sets.end())
                {
                    const float s = m_art.button, side = size * 1.35f;
                    if (c.a)
                        m_art.buttons.draw(Rectangle{s * static_cast<float>(button), s * static_cast<float>(found - m_art.sets.begin()), s, s},
                                           Rectangle{at, y + (size - side) / 2.0f, side, side}, shade(kWhite, static_cast<float>(c.a) / 255.0f));
                    at += side + size * 0.35f;
                }
                else
                {
                    const std::string key = button == 1 ? t("ENTER") : t("ESC");
                    const float w = width(m_art.small, key, m_small);
                    if (c.a)
                    {
                        DrawRectangleRounded(Rectangle{at, y - size * 0.12f, w + size * 0.7f, size * 1.28f}, 0.35f, 6, Color{16, 20, 34, 230});
                        DrawRectangleRoundedLinesEx(Rectangle{at, y - size * 0.12f, w + size * 0.7f, size * 1.28f}, 0.35f, 6, std::max(1.0f, size * 0.06f), shade(kSoft, 0.7f));
                        write(key, at + size * 0.35f, y + (size - m_small) / 2.0f, m_small, kWhite);
                    }
                    at += w + size * 1.05f;
                }
                if (c.a)
                    write(what, at, y, size, c);
                return at - x + width(m_art.text, what, size);
            }

            // The line at the bottom: what the buttons do here.
            void drawPrompts(const char *ok, const char *back)
            {
                const float y = m_h - m_u * 0.062f, gap = m_text * 1.6f;
                const std::string a = ok ? t(ok) : "", b = back ? t(back) : "";
                const bool hand = m_reader.device == Device::Pointer;
                const Color none{0, 0, 0, 0};
                const float wa = ok && !hand ? prompt(a, 1, 0.0f, y, none) : 0.0f, wb = back ? prompt(b, 0, 0.0f, y, none) : 0.0f;
                float x = (m_w - wa - wb - (wa > 0.0f && wb > 0.0f ? gap : 0.0f)) / 2.0f;
                if (wa > 0.0f)
                {
                    prompt(a, 1, x, y, kWhite);
                    x += wa + gap;
                }
                m_backArea = {};
                if (wb > 0.0f)
                {
                    m_backArea = Rectangle{x - m_text, y - m_text * 0.7f, wb + m_text * 2.0f, m_text * 2.4f};
                    if (hand)
                    {
                        DrawRectangleRounded(m_backArea, 0.4f, 8, Color{20, 28, 66, 200});
                        DrawRectangleRoundedLinesEx(m_backArea, 0.4f, 8, std::max(1.0f, m_text * 0.07f), shade(kLine, 0.7f));
                    }
                    prompt(b, 0, x, y, kWhite);
                }
            }

            void drawHead(const char *what)
            {
                const Rectangle s = screen(); // (inside the picture, whatever the window's shape)
                const float x = s.x + s.width * 0.035f, right = s.x + s.width * 0.965f, y = s.y + m_u * 0.04f, high = m_u * 0.085f;
                float below = y;
                if (m_art.logo.there())
                {
                    const float w = high * static_cast<float>(m_art.logo.texture.width) / static_cast<float>(m_art.logo.texture.height);
                    m_art.logo.draw(Rectangle{x, y, w, high}, kWhite);
                    below += high * 1.12f;
                }
                title(t(what), x + m_u * 0.008f, below, m_u * 0.02f, kSoft);
                const std::string edition = updates::edition();
                std::string line = edition.empty() ? updates::versionText() : std::string(t("Version")) + " " + edition;
                write(line, right, y, m_small, kSoft, 1.0f);
#if defined(__ANDROID__)
                static const std::string gpu = gpuReport();
                float gy = y + m_small * 1.35f;
                for (const std::string &l : lines(gpu, m_small, s.width * 0.4f))
                {
                    write(l, right, gy, m_small, shade(kSoft, 0.8f), 1.0f);
                    gy += m_small * 1.25f;
                }
#endif
            }

            void rowText(int row, std::string &name, std::string &hint) const
            {
                switch (row)
                {
                case 0:
                    name = m_there[0] ? t("GAME INSTALLED") : t("INSTALL THE GAME");
                    // (its code made there once, by this version or an older one; without it that installation was stopped half way)
                    if (std::error_code e; !m_placed && setup_work::filesThere(m_game) && fs::exists(m_game.folder / "CODE" / "code.txt", e))
                    {
                        name = t("UPDATE THE GAME");
                        hint = menu_text::fill("It is installed in {0}. This puts the new version there: your saves and settings stay.", {setup_disc::text(m_place)});
                        break;
                    }
                    if (!m_there[0] && setup_work::filesThere(m_game))
                    {
                        hint = t("The disc's files are there. Press it to finish getting the game ready.");
                        break;
                    }
#if defined(__ANDROID__)
                    hint = m_there[0] ? t("Press it to copy it from the disc again, or to uninstall it.")
                                      : menu_text::fill("Choose the image of your European disc ({0}): a file of about 4 GB that ends in .iso. The complete .zip will do too, as it is.", {m_game.release.serial});
#else
                    hint = m_there[0] ? t("Press it to copy it from the disc again, or to uninstall it.")
                                      : menu_text::fill("Choose the image of your European disc ({0}): a file of about 4 GB that ends in .iso. The disc itself in a drive will do too.", {m_game.release.serial});
#endif
                    if (!m_there[0] && m_pack.disc)
                        hint = menu_text::fill("Found: {0}. Press it to install it.", {m_pack.names()});
                    break;
                case 1:
                    name = t("MAKING OF");
                    hint = !m_there[0] ? t("Install the game first.") : m_there[1] ? t("The film is there. Choosing another one replaces it.")
                                                                                   : t("Optional: the film of how the game was made, for the main menu. An MP4, or the image (.iso) of the Director's Cut disc.");
                    if (m_there[0] && !m_there[1] && m_pack.film)
                        hint = menu_text::fill("Found: {0}. Press it to install it.", {m_pack.filmName});
                    break;
                case 2:
                    name = t("MANUAL");
                    hint = !m_there[0] ? t("Install the game first.") : m_there[2] ? t("The manual is there. You can add it in another language, or replace it.")
                                                                                   : t("Optional: the game's printed manual, for the main menu. A PDF.");
                    if (m_there[0] && !m_there[2] && m_pack.manual)
                        hint = menu_text::fill("Found: {0}. Press it to install it.", {m_pack.manualName});
                    break;
                case kPlay:
                    name = t("PLAY");
                    hint = m_there[0] ? t("Start the game.") : t("Install the game first.");
                    break;
                default:
                    if (row != m_rows - 1)
                    {
                        name = t("STEAM DECK AND PHONE");
                        hint = m_there[0] ? t("Make a folder with the game ready for a Steam Deck or for an Android phone.") : t("Install the game first.");
                        break;
                    }
                    name = t("QUIT");
                    hint = t("Close the program. What is installed stays.");
                    break;
                }
            }

            Color rowColour(bool on, bool can) const
            {
                if (!can)
                    return shade(kRow, 0.3f);
                if (!on)
                    return shade(kRow, 0.78f);
                const float beat = 0.5f + 0.5f * std::cos(static_cast<float>(std::fmod(now() - m_since, 1.0)) * 6.2832f); // (once a second)
                return Color{static_cast<unsigned char>(178 + 77 * beat), static_cast<unsigned char>(218 + 37 * beat), 255, 255};
            }

            void drawMain()
            {
                drawHead("SETUP");
                // The rows' place and size are the main menu's (NEW GAME at 0.518 of its height, one every 0.056); higher only when the
                // longest of the texts under them does not fit.
                const float wide = screen().width * 0.94f;
                size_t most = lines(m_status, m_text, wide).size();
                for (int i = 0; i < m_rows; ++i)
                {
                    std::string name, hint;
                    rowText(i, name, hint);
                    most = std::max(most, lines(hint, m_text, wide).size());
                }
                const float high = m_u * 0.0271f, foot = m_h - m_u * 0.08f - m_text * 1.28f * static_cast<float>(std::max<size_t>(most, 1u));
                const float bottom = std::min(screen().y + m_u * 0.5177f - (m_rowHeight - high) / 2.0f + m_rowHeight * static_cast<float>(m_rows), foot - m_u * 0.012f);
                const float top = bottom - m_rowHeight * static_cast<float>(m_rows);
                m_rowAreas.clear();
                for (int i = 0; i < m_rows; ++i)
                {
                    std::string name, hint;
                    rowText(i, name, hint);
                    const float y = top + m_rowHeight * static_cast<float>(i) + (m_rowHeight - high) / 2.0f;
                    const bool on = i == m_row, can = enabled(i);
                    const float w = title(name, 0.0f, 0.0f, high, Color{});
                    title(name, m_w / 2.0f, y, high, rowColour(on, can), 0.5f);
                    if (i < 3 && m_there[i])
                        check(m_w / 2.0f + w / 2.0f + high * 0.7f, y - high * 0.02f, high, kGood);
                    else if ((i == 1 || i == 2) && can)
                        write(t("optional"), m_w / 2.0f + w / 2.0f + high * 0.6f, y + (high - m_small) / 2.0f, m_small, shade(kSoft, 0.8f));
                    m_rowAreas.push_back(Rectangle{m_w * 0.5f - m_u * 0.6f, y - (m_rowHeight - high) / 2.0f, m_u * 1.2f, m_rowHeight});
                }
                std::string name, hint;
                rowText(m_row, name, hint);
                float y = bottom + m_u * 0.012f;
                for (const std::string &l : lines(m_status.empty() ? hint : m_status, m_text, wide))
                {
                    write(l, m_w / 2.0f, y, m_text, m_status.empty() ? kSoft : m_good ? kGood : kWhite, 0.5f);
                    y += m_text * 1.28f;
                }
                drawPrompts("Select", nullptr);
            }

            Rectangle drawPanel(const std::string &name, float share)
            {
                const float w = std::min(m_w * 0.94f, m_u * 1.62f), top = m_h * 0.5f - m_h * share * 0.5f, h = m_h * share;
                const Rectangle r{(m_w - w) / 2.0f, top, w, h};
                DrawRectangleRec(r, Color{6, 10, 32, 190});
                DrawRectangleRec(Rectangle{r.x, r.y, r.width, std::max(1.0f, m_u * 0.003f)}, kLine);
                DrawRectangleRec(Rectangle{r.x, r.y + r.height, r.width, std::max(1.0f, m_u * 0.003f)}, shade(kLine, 0.5f));
                title(name, r.x + m_u * 0.03f, r.y + m_u * 0.034f, m_u * 0.03f, kWhite);
                return Rectangle{r.x + m_u * 0.03f, r.y + m_u * 0.1f, r.width - m_u * 0.06f, r.height - m_u * 0.12f};
            }

            void icon(const Entry &e, float x, float y, float s, Color c) const
            {
                if (e.kind == Entry::File && lower(setup_disc::text(e.path.extension())) != ".iso" && e.path != e.path.root_path())
                {
                    DrawRectangleRounded(Rectangle{x + s * 0.18f, y + s * 0.05f, s * 0.64f, s * 0.9f}, 0.15f, 4, c);
                    for (int i = 0; i < 3; ++i)
                        DrawRectangleRec(Rectangle{x + s * 0.3f, y + s * (0.28f + 0.18f * static_cast<float>(i)), s * 0.4f, s * 0.07f}, Color{8, 12, 36, 255});
                }
                else if (e.kind == Entry::File)
                {
                    DrawCircleV(Vector2{x + s * 0.5f, y + s * 0.5f}, s * 0.46f, c);
                    DrawCircleV(Vector2{x + s * 0.5f, y + s * 0.5f}, s * 0.14f, Color{8, 12, 36, 255});
                }
                else if (e.kind == Entry::Up)
                {
                    DrawTriangle(Vector2{x + s * 0.5f, y + s * 0.15f}, Vector2{x + s * 0.15f, y + s * 0.6f}, Vector2{x + s * 0.85f, y + s * 0.6f}, c);
                    DrawRectangleRec(Rectangle{x + s * 0.38f, y + s * 0.55f, s * 0.24f, s * 0.32f}, c);
                }
                else
                {
                    DrawRectangleRounded(Rectangle{x + s * 0.05f, y + s * 0.14f, s * 0.42f, s * 0.3f}, 0.3f, 4, c);
                    DrawRectangleRounded(Rectangle{x + s * 0.05f, y + s * 0.26f, s * 0.9f, s * 0.6f}, 0.15f, 4, c);
                }
            }

            void drawWays()
            {
                const Rectangle r = drawPanel(!m_waysTitle.empty() ? m_waysTitle : !m_shown.empty() ? t("READY TO INSTALL") : t("CHOOSE THE DISC'S IMAGE"), 0.72f);
                const float high = std::max(m_lineHeight * 0.82f, m_text * 1.7f), s = m_text * 1.15f;
                float y = r.y;
                for (const std::string &l : lines(m_note, m_small, r.width))
                {
                    write(l, r.x, y, m_small, kSoft);
                    y += m_note.empty() ? 0.0f : m_small * 1.3f;
                }
                for (const Entry &e : m_shown)
                {
                    const float note = width(m_art.small, e.note, m_small) + m_u * 0.03f;
                    icon(e, r.x + m_u * 0.012f, y + (high - s) / 2.0f, s, kGood);
                    write(fitting(e.name, m_text, r.width - note - s - m_u * 0.05f), r.x + s + m_u * 0.03f, y + (high - m_text) / 2.0f, m_text, kGood);
                    write(e.note, r.x + r.width - m_u * 0.012f, y + (high - m_small) / 2.0f, m_small, shade(kSoft, 0.85f), 1.0f);
                    y += high;
                }
                y = std::max(y + high * 0.6f, r.y + r.height * 0.5f);
                m_rowAreas.clear();
                for (size_t i = 0; i < m_ways.size(); ++i, y += high)
                {
                    const Rectangle row{r.x, y, r.width, high};
                    m_rowAreas.push_back(row);
                    const bool on = static_cast<int>(i) == m_way;
                    if (on)
                        DrawRectangleRounded(Rectangle{row.x, row.y + 1.0f, row.width, row.height - 2.0f}, 0.25f, 6, Color{70, 96, 220, 130});
                    write(fitting(m_ways[i].text, m_text, r.width - m_u * 0.03f), m_w / 2.0f, row.y + (high - m_text) / 2.0f, m_text, on ? kWhite : kSoft, 0.5f);
                }
                drawPrompts("Select", "Back");
            }

            void drawFiles()
            {
                const std::vector<Entry> list = entries();
                const Rectangle r = drawPanel(m_what == What::Place ? t("WHERE TO INSTALL IT") : m_what == What::Out ? t("WHERE TO MAKE THE FOLDER") : m_what == What::Game ? t("CHOOSE THE DISC'S IMAGE") : m_what == What::Film ? t("CHOOSE THE FILM") : t("CHOOSE THE MANUAL"), 0.78f);
                const int found = m_folder.empty() ? static_cast<int>(m_search.found().size()) : 0;
                std::string where = !m_folder.empty()    ? setup_disc::text(m_folder)
                                    : m_what == What::Place || m_what == What::Out ? t("Open a drive or a folder.")
                                    : m_search.running() ? t("Looking in this computer's folders...")
                                    : found == 0         ? t("Nothing was found by itself: open the folder where you have it.")
                                                         : t("Choose one of these, or open the folder where you have it.");
                write(fitting(where, m_small, r.width), r.x, r.y - m_u * 0.022f, m_small, kSoft);
                const float top = r.y + m_u * 0.03f, high = std::max(m_lineHeight * 0.82f, m_text * 1.7f);
                m_visible = std::max(1, static_cast<int>((r.y + r.height - top) / high));
                const int count = static_cast<int>(list.size());
                m_rowFirst = static_cast<int>(std::lround(std::clamp(m_first, 0.0f, static_cast<float>(std::max(0, count - m_visible)))));
                m_rowAreas.clear();
                for (int i = m_rowFirst; i < std::min(count, m_rowFirst + m_visible); ++i)
                {
                    const Entry &e = list[static_cast<size_t>(i)];
                    const Rectangle row{r.x, top + high * static_cast<float>(i - m_rowFirst), r.width - m_u * 0.02f, high};
                    m_rowAreas.push_back(row);
                    const bool on = i == m_file;
                    if (on)
                        DrawRectangleRounded(Rectangle{row.x, row.y + 1.0f, row.width, row.height - 2.0f}, 0.25f, 6, Color{70, 96, 220, 130});
                    const Color c = on ? kWhite : e.right ? kGood : kSoft;
                    const float y = row.y + (high - m_text) / 2.0f, s = m_text * 1.15f;
                    icon(e, row.x + m_u * 0.012f, row.y + (high - s) / 2.0f, s, e.right ? kGood : e.kind == Entry::File ? kSoft : kRow);
                    const float note = e.note.empty() ? 0.0f : width(m_art.small, e.note, m_small) + m_u * 0.03f;
                    write(fitting(e.name, m_text, row.width - note - s - m_u * 0.05f), row.x + s + m_u * 0.03f, y, m_text, c);
                    if (!e.note.empty())
                        write(e.note, row.x + row.width - m_u * 0.012f, row.y + (high - m_small) / 2.0f, m_small, e.right ? kGood : shade(kSoft, 0.85f), 1.0f);
                }
                if (count > m_visible) // (where in the list)
                {
                    const float all = high * static_cast<float>(m_visible), bar = all * static_cast<float>(m_visible) / static_cast<float>(count);
                    DrawRectangleRec(Rectangle{r.x + r.width - m_u * 0.008f, top, m_u * 0.006f, all}, shade(kLine, 0.2f));
                    DrawRectangleRec(Rectangle{r.x + r.width - m_u * 0.008f, top + (all - bar) * static_cast<float>(m_rowFirst) / static_cast<float>(count - m_visible), m_u * 0.006f, bar}, kLine);
                }
                drawPrompts("Select", "Back");
            }

            void drawLanguage()
            {
                static const char *const names[] = {"English", "Français", "Español", "Deutsch", "Italiano"};
                const Rectangle r = drawPanel(t("THE MANUAL'S LANGUAGE"), 0.62f);
                const float high = std::min(m_lineHeight, (r.height - m_u * 0.02f) / 5.0f);
                m_rowAreas.clear();
                for (int i = 0; i < 5; ++i)
                {
                    const Rectangle row{r.x, r.y + high * static_cast<float>(i), r.width, high};
                    m_rowAreas.push_back(row);
                    if (i == m_tongue)
                        DrawRectangleRounded(Rectangle{row.x, row.y + 1.0f, row.width, row.height - 2.0f}, 0.25f, 6, Color{70, 96, 220, 130});
                    write(names[i], m_w / 2.0f, row.y + (high - m_text) / 2.0f, m_text, i == m_tongue ? kWhite : kSoft, 0.5f);
                }
                drawPrompts("Select", "Back");
            }

            void drawWorking()
            {
                const Rectangle r = drawPanel(m_what == What::Update ? t("DOWNLOADING THE NEW VERSION") : setup_place::updating() ? t("UPDATING THE GAME") : m_what == What::Remove ? t("UNINSTALL THE GAME") : m_what == What::Deck || m_what == What::Phone ? t("MAKING THE FOLDER") : m_what == What::Code ? t("GETTING THE GAME READY") : m_what == What::Game || m_what == What::Program ? t("INSTALLING THE GAME") : m_what == What::Film ? t("ADDING THE MAKING OF") : t("ADDING THE MANUAL"), 0.46f);
                const setup_disc::Progress &p = m_work.progress();
                const double done = static_cast<double>(p.done.load()), total = static_cast<double>(p.total.load());
                const float share = total > 0.0 ? static_cast<float>(std::clamp(done / total, 0.0, 1.0)) : 0.0f;
                const float y = r.y + r.height * 0.34f, high = m_u * 0.024f;
                DrawRectangleRec(Rectangle{r.x, y, r.width, high}, Color{24, 34, 84, 230});
                if (total > 0.0)
                    DrawRectangleRec(Rectangle{r.x, y, r.width * share, high}, kLine);
                else
                {
                    const float w = r.width * 0.2f, at = static_cast<float>(std::fmod(now() * 0.45, 1.0)) * (r.width + w) - w;
                    const float x0 = std::max(0.0f, at), x1 = std::min(r.width, at + w);
                    DrawRectangleRec(Rectangle{r.x + x0, y, std::max(0.0f, x1 - x0), high}, kLine);
                }
                std::string line, rest;
                if (m_work.stopped())
                    line = t("Stopping...");
                else if (m_what == What::Game)
                {
                    if (done <= 0.0)
                        line = t("Checking the disc...");
                    else
                    {
                        line = menu_text::fill("{0} of {1} GB", {decimal(done / 1e9, 1), decimal(total / 1e9, 1)});
                        if (m_work.seconds() > 4.0 && share > 0.01f && share < 1.0f)
                        {
                            const double left = m_work.seconds() / share * (1.0 - share);
                            rest = left < 90.0 ? t("Less than two minutes left") : menu_text::fill("About {0} minutes left", {std::to_string(static_cast<int>(left / 60.0 + 0.7))});
                        }
                    }
                }
                else if (m_what == What::Update && total > 0.0)
                    line = menu_text::fill("{0} of {1} MB", {decimal(done / 1e6, 0), decimal(total / 1e6, 0)});
                else if (total > 0.0)
                {
                    line = std::to_string(static_cast<int>(share * 100.0f)) + " %";
                    if (m_what == What::Code && share > 0.12f && share < 1.0f)
                    {
                        const double left = m_work.seconds() / share * (1.0 - share);
                        rest = left < 90.0 ? t("Less than two minutes left") : menu_text::fill("About {0} minutes left", {std::to_string(static_cast<int>(left / 60.0 + 0.7))});
                    }
                }
                else
                    line = m_what == What::Manual && done > 0.0 ? menu_text::fill("Page {0}", {std::to_string(static_cast<int>(done))}) : std::string(t("Getting ready..."));
                write(line, r.x, y - m_text * 1.7f, m_text, kWhite);
                write(rest, r.x + r.width, y - m_text * 1.7f, m_text, kSoft, 1.0f);
                if (const std::string file = p.file(); !file.empty() && !m_work.stopped())
                    write(fitting(file, m_small, r.width), r.x, y + high + m_small * 0.7f, m_small, shade(kSoft, 0.8f));
                float ty = r.y + r.height - m_small * 2.7f;
                for (const std::string &l : lines(m_what == What::Update || (m_what == What::Program && setup_place::updating()) ? t("It is put over this one: your game, your saves and your settings stay.") : m_what == What::Remove || m_what == What::Program || m_what == What::Deck || m_what == What::Phone ? "" : m_what == What::Code ? t("The game's code is made for this device from your disc. It is done once, and it goes on from here if it is stopped.") : m_what == What::Game ? t("The disc's files are only copied from it: nothing in it changes.") : m_what == What::Film ? t("The film is made into the game's own format: it takes some minutes.") : t("Each page is made into a picture."), m_small, r.width))
                {
                    write(l, r.x, ty, m_small, kSoft);
                    ty += m_small * 1.25f;
                }
                drawPrompts(nullptr, m_work.stopped() ? nullptr : "Cancel");
            }

            void drawMessage()
            {
                const Rectangle r = drawPanel(t("IT COULD NOT BE DONE"), 0.46f);
                float y = r.y + m_u * 0.02f;
                for (const std::string &l : lines(m_message, m_text, r.width))
                {
                    write(l, r.x, y, m_text, kWhite);
                    y += m_text * 1.35f;
                }
                drawPrompts("Go on", m_reader.device == Device::Pointer ? "Go on" : nullptr);
            }

            void draw(const Hands &)
            {
                drawBack(m_page == Page::Main);
                switch (m_page)
                {
                case Page::Main: drawMain(); break;
                case Page::Ways: drawWays(); break;
                case Page::Files: drawFiles(); break;
                case Page::Language: drawLanguage(); break;
                case Page::Working: drawWorking(); break;
                case Page::Message: drawMessage(); break;
                }
            }

            Game m_game, m_artGame; // (where the game goes, and where the disc's pictures are made: the same but for an installer)
            fs::path m_place;       // (where the program goes, opened by the installer)
            fs::path m_out;         // (where another device's folder is made)
            std::optional<What> m_device; // (that waits for the image to be chosen)
            bool m_placed = true, m_early = false, m_icon = false;
            Art m_art;
            Reader m_reader;
            Script m_script;
            Work m_work;
            Search m_search;
            Beside m_beside;
            Dresser m_dresser;
            setup_work::Pack m_pack; // (found beside the program)
            std::shared_ptr<setup_work::Pack> m_more;
            struct Job
            {
                What what;
                setup_work::Chosen from;
            };
            std::deque<Job> m_queue; // (what is done next by itself)
            std::string m_failed;    // (the first of them that could not be done)
            int m_added = 0, m_way = 0;
            struct Way
            {
                enum Does
                {
                    Take,
                    Where, // (the folder to install in)
                    Browse,
                    Ask,
                    Remove, // (to the question, and its answers)
                    Keep,
                    RemoveGame,
                    RemoveAll,
                    ForDeck,
                    ForPhone,
                    WhereOut,
                    Install, // (the version downloaded, and the game as it is)
                    Play
                } does;
                std::string text;
            };
            std::vector<Way> m_ways;
            std::vector<Entry> m_shown;
            std::string m_note, m_waysTitle;
            bool m_looking = false;
            std::optional<What> m_wait;
            Page m_page = Page::Main;
            What m_what = What::Game;
            setup_work::Chosen m_from;
            bool m_there[3] = {}, m_play = false, m_good = false, m_touched = false, m_removeAll = false, m_leave = false;
            std::string m_release; // (the version to download)
            int m_row = 0, m_file = 0, m_tongue = 0, m_visible = 1, m_rowFirst = 0;
            float m_first = 0.0f;
            double m_since = 0.0;
            std::string m_status, m_message;
            fs::path m_folder; // (empty: what was found and the places)
            std::vector<Entry> m_list;
            std::vector<Place> m_places;
            std::vector<Rectangle> m_rowAreas;
            Rectangle m_backArea{};
            float m_w = 1.0f, m_h = 1.0f, m_u = 1.0f, m_text = 12.0f, m_small = 10.0f, m_rowHeight = 1.0f, m_lineHeight = 1.0f; // (the menu's rows; the lists' lines)
#if defined(__ANDROID__)
            bool m_picking = false, m_asking = false, m_asked = false;
#endif
        };

        // A window as the game's own would be: PS2X_WINDOW, the monitor asked for, full screen where the mode has it.
        void openWindow()
        {
            const bool unseen = variable("PS2X_WINDOW_HIDDEN") && *variable("PS2X_WINDOW_HIDDEN") == '1';
            const char *monitorAsked = variable("PS2X_MONITOR") ? variable("PS2X_MONITOR") : variable("TF_MONITOR");
            SetConfigFlags(FLAG_WINDOW_RESIZABLE | (unseen ? FLAG_WINDOW_HIDDEN : 0u) | (monitorAsked ? FLAG_WINDOW_UNFOCUSED : 0u));
            InitWindow(1280, 720, "Transformers Armada");
            if (!IsWindowReady())
                return;
            const int monitor = monitorAsked && std::atoi(monitorAsked) >= 0 && std::atoi(monitorAsked) < GetMonitorCount() ? std::atoi(monitorAsked) : GetCurrentMonitor();
            int w = std::max(960, GetMonitorHeight(monitor) * 2 / 3 * 16 / 9), h = std::max(540, GetMonitorHeight(monitor) * 2 / 3);
            if (const char *size = variable("PS2X_WINDOW"))
                std::sscanf(size, "%dx%d", &w, &h);
#if !defined(__ANDROID__)
            SetWindowSize(w, h);
            const Vector2 origin = GetMonitorPosition(monitor);
            SetWindowPosition(static_cast<int>(origin.x) + (GetMonitorWidth(monitor) - w) / 2, static_cast<int>(origin.y) + (GetMonitorHeight(monitor) - h) / 2);
#endif
            const char *full = variable("PS2X_FULLSCREEN");
            if (!unseen && ((full && *full != '0') || deck::isDeck() || deck::isMachine()))
                ToggleBorderlessWindowed();
            SetTargetFPS(60);
            SetExitKey(KEY_NULL);
        }
    }

    bool wanted(bool gameThere)
    {
        const char *asked = variable("TF_SETUP");
        if (asked && *asked == '0')
            return false;
        // (a run nobody watches must end by itself, unless a test plays this screen; an update asks nothing, and does)
        const char *unseen = variable("PS2X_WINDOW_HIDDEN");
        if (unseen && *unseen == '1' && !variable("TF_SETUP_SCRIPT") && !variable("TF_SETUP_UPDATE"))
            return false;
        return !gameThere || (asked && *asked == '1');
    }

    bool isOpen() { return g_open.load(std::memory_order_relaxed); }

    bool run(const Game &game)
    {
        openWindow();
        if (!IsWindowReady())
        {
            std::fprintf(stderr, "[setup] no window could be made\n");
            return false;
        }
        g_open = true;
        bool play = false;
        {
            Screen screen(game);
            play = screen.run();
        }
        g_open = false;
        CloseWindow();
        std::fprintf(stderr, "[setup] left: %s\n", play ? "to the game" : "the program ends");
        return play;
    }
}

#endif
