// A Steam Deck or a Steam Machine, and its screen: deck.h has the long form.

#include "deck.h"

#include "play_mode.h"
#include "../native_render/nr_frame.h"
#include "../native_render/nr_taa.h"

#include "runtime/ps2_host_display.h"
#include "runtime/ps2_host_input.h"
#include "runtime/ps2_settings.h"

#include "raylib.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <numeric>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
extern "C" __declspec(dllimport) void *__stdcall GetModuleHandleW(const wchar_t *name);
extern "C" __declspec(dllimport) void *__stdcall GetProcAddress(void *module, const char *name);
#endif

namespace deck
{
    namespace
    {
        namespace fs = std::filesystem;

        bool g_deck = false, g_machine = false, g_possible = false;
        fs::path g_sys; // (Linux's /sys as this process sees it; empty: not there)
        std::mutex g_mutex;
        Screen g_screen;
        std::atomic<uint32_t> g_changes{0u};
        int g_share = 100; // (SteamOS upscaling: the window's share of the screen, percent; the window's thread)
        bool g_started = false; // (the window's loop runs: what the renderer can do is known)

        bool same(const Screen &a, const Screen &b)
        {
            return a.known == b.known && a.internal == b.internal && a.width == b.width && a.height == b.height;
        }

        std::string variable(const char *name)
        {
            const char *v = std::getenv(name);
            return v ? v : "";
        }

        void setVariable(const char *name, const char *value)
        {
#if defined(_WIN32)
            _putenv_s(name, value);
#else
            setenv(name, value, 1);
#endif
        }

        // The Windows build under Wine or Proton (ntdll has a function of Wine's own).
        bool wine()
        {
#if defined(_WIN32)
            static const bool here = [] {
                void *ntdll = GetModuleHandleW(L"ntdll.dll");
                return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
            }();
            return here;
#else
            return false;
#endif
        }

        // A /sys file's first line, trimmed ("" when it cannot be read).
        std::string firstLine(const fs::path &file)
        {
            std::ifstream in(file);
            std::string line;
            std::getline(in, line);
            const size_t end = line.find_last_not_of(" \t\r\n");
            return end == std::string::npos ? std::string() : line.substr(0, end + 1);
        }

        fs::path findSys()
        {
            std::vector<fs::path> places;
            if (const std::string given = variable("TF_DECK_SYSFS"); !given.empty())
                places = {given};
            else
            {
#if defined(_WIN32)
                if (wine()) // (Proton's drive Z: is Linux's root; the second is Wine's own way there, without drives)
                    places = {"Z:/sys", "\\\\?\\unix\\sys"};
#elif defined(__linux__) && !defined(__ANDROID__)
                places = {"/sys"};
#endif
            }
            std::error_code e;
            for (const fs::path &place : places)
                if (fs::exists(place / "class" / "drm", e) || fs::exists(place / "devices" / "virtual" / "dmi" / "id", e))
                    return place;
            return {};
        }

        // Which screen is lit. A connector's folder (card0-eDP-1, card0-DP-1, card0-HDMI-A-1) says whether something is
        // connected, whether it is being driven, and its sizes, the best first. The Deck's own panel is upright (800x1280).
        Screen look(std::string *said = nullptr)
        {
            Screen s;
            if (g_sys.empty())
                return s;
            bool ownThere = false, ownOn = false, otherThere = false, otherOn = false;
            int width = 0, height = 0, lines = 0;
            std::error_code e;
            for (fs::directory_iterator it(g_sys / "class" / "drm", e), end; !e && it != end; it.increment(e))
            {
                const std::string name = it->path().filename().string();
                const size_t dash = name.find('-');
                if (name.compare(0, 4, "card") != 0 || dash == std::string::npos)
                    continue;
                const std::string status = firstLine(it->path() / "status"), enabled = firstLine(it->path() / "enabled");
                const bool there = status == "connected", on = there && enabled == "enabled";
                const std::string kind = name.substr(dash + 1);
                const bool own = kind.compare(0, 3, "eDP") == 0 || kind.compare(0, 4, "LVDS") == 0 || kind.compare(0, 3, "DSI") == 0;
                std::string mode;
                if (there)
                    mode = firstLine(it->path() / "modes");
                if (own && there)
                {
                    int a = 0, b = 0;
                    if (std::sscanf(mode.c_str(), "%dx%d", &a, &b) == 2 && a > 0 && b > 0)
                        width = std::max(a, b), height = std::min(a, b);
                }
                else if (there)
                {
                    int a = 0, b = 0;
                    if (std::sscanf(mode.c_str(), "%dx%d", &a, &b) == 2 && (on || !otherOn))
                        lines = b;
                }
                (own ? ownThere : otherThere) |= there;
                (own ? ownOn : otherOn) |= on;
                if (said && there)
                    *said += (said->empty() ? "" : ", ") + kind + " " + (mode.empty() ? "?" : mode) + (on ? " on" : " off");
            }
            if (!ownThere && !otherThere)
                return s; // (nothing read: not known)
            s.known = true;
            // (both lit - the Deck's desktop with a monitor beside it: the system's own word is right there)
            s.internal = ownOn ? !otherOn : ownThere && !otherThere;
            if (s.internal)
                s.width = width, s.height = height;
            else
                s.lines = lines;
            return s;
        }

        void watch()
        {
            for (;;)
            {
                std::this_thread::sleep_for(std::chrono::seconds(2));
                const Screen now = look();
                if (!now.known)
                    continue; // (a moment without any: the dock being plugged in)
                std::lock_guard lock(g_mutex);
                if (same(now, g_screen))
                    continue;
                g_screen = now;
                g_changes.fetch_add(1u, std::memory_order_release);
            }
        }

        // `share` percent of a screen, in its exact shape and even (1280x800: 992x620, 848x530, 752x470, 640x400).
        void part(int share, int &width, int &height)
        {
            const int whole = std::gcd(width, height);
            if (share >= 100 || whole <= 0)
                return;
            const int a = width / whole, b = height / whole;
            int k = std::max(1, (whole * share + 50) / 100);
            while (k < whole && ((k * a) % 2 != 0 || (k * b) % 2 != 0))
                ++k;
            width = k * a;
            height = k * b;
        }

        // The screen's size: the Deck's own as the system names it, another one's as the game is told (once there is a window).
        bool fullSize(const Screen &s, int &width, int &height)
        {
            width = s.internal ? s.width : 0;
            height = s.internal ? s.height : 0;
            if (width <= 0 && IsWindowReady())
            {
                const int monitor = GetCurrentMonitor();
                width = GetMonitorWidth(monitor);
                height = GetMonitorHeight(monitor);
            }
            return width > 0 && height > 0;
        }

        // The share in use: the whole screen while the game's own FSR 3 / 4 enlarges the picture (it goes first).
        int shareNow()
        {
            const bool own = g_started ? nr::taa::upscalerOn() : variable("TF_NATIVE_UPSCALER") == "fsr";
            return own ? 100 : g_share;
        }

        void apply(const Screen &s)
        {
            int width = 0, height = 0;
            const bool own = s.internal && s.width > 0;
            const int share = shareNow();
            nr::frame::setWholeWindow(share < 100);
            if ((own || share < 100) && fullSize(s, width, height))
            {
                part(share, width, height);
                ps2_host_display::setScreenSize(width, height);
            }
            else
                ps2_host_display::setScreenSize(0, 0);
        }

        int shareFrom(const std::string &value)
        {
            const int share = std::atoi(value.c_str());
            return share >= 40 && share < 100 ? share : 100;
        }
    }

    void begin()
    {
        g_sys = findSys();
        const std::string product = g_sys.empty() ? std::string() : firstLine(g_sys / "devices" / "virtual" / "dmi" / "id" / "product_name");
        const std::string maker = g_sys.empty() ? std::string() : firstLine(g_sys / "devices" / "virtual" / "dmi" / "id" / "sys_vendor");
        const std::string asked = variable("TF_DECK");
        const bool deckName = product == "Jupiter" || product == "Galileo";
        g_machine = asked == "machine" || (asked.empty() && product == "Fremont");
        g_deck = asked == "1" || (asked.empty() && !g_machine && (deckName || variable("SteamDeck") == "1"));
        std::string said;
        const Screen s = look(&said);
        // (Valve's, by a name not known here, without a screen of its own: a Steam Machine too.)
        if (asked.empty() && !g_machine && !g_deck && maker == "Valve" && s.known && !s.internal)
            g_machine = true;
#if defined(__linux__) && !defined(__ANDROID__)
        const bool linuxHere = true;
#else
        const bool linuxHere = false;
#endif
        g_possible = asked != "0" && (g_deck || g_machine || wine() || linuxHere);
        if (!g_possible)
            return;
        {
            std::lock_guard lock(g_mutex);
            g_screen = s;
        }
        std::fprintf(stderr, "[deck] %s (%s%s); its screens: %s\n", g_machine ? "a Steam Machine" : g_deck ? "a Steam Deck" : "not a Steam Deck",
                     product.empty() ? "no name read" : product.c_str(), wine() ? ", through Proton" : "",
                     s.known ? said.c_str() : "not read");
    }

    bool isDeck() { return g_deck; }
    bool isMachine() { return g_machine; }
    bool possible() { return g_possible; }

    Screen screen()
    {
        std::lock_guard lock(g_mutex);
        return g_screen;
    }

    bool handheld() { return g_deck && screen().internal; }

    void addSettings()
    {
        ps2_settings::Setting s;
        s.key = "TF_DECK_UPSCALE";
        s.section = "Graphics";
        s.label = "SteamOS upscaling";
        s.order = 21;
        s.help = "Off: the game fills the screen by itself, with its own FSR 1 when it is drawn smaller; the menus and the HUD stay "
                 "sharp. The others: the game hands over a smaller picture and SteamOS enlarges it, which saves battery. For SteamOS "
                 "to do it with FSR, press the ... button, Performance, and set Scaling filter to FSR: the FSR of Steam's "
                 "performance overlay then reads ON.";
        s.makeChoices = []()
        {
            std::vector<ps2_settings::Choice> list{{"0", "Off"}};
            int fullWidth = 0, fullHeight = 0;
            const bool known = fullSize(screen(), fullWidth, fullHeight);
            for (const int share : {77, 67, 59, 50}) // (FSR 1's own steps: ultra quality, quality, balanced, performance)
            {
                int width = fullWidth, height = fullHeight;
                part(share, width, height);
                list.push_back({std::to_string(share), known ? std::to_string(width) + " \xC3\x97 " + std::to_string(height)
                                                             : std::to_string(share) + "%"});
            }
            return list;
        };
        s.choices = {{"0", "Off"}, {"77", "77%"}, {"67", "67%"}, {"59", "59%"}, {"50", "50%"}};
        s.defaultValue = "0";
        s.available = []() { return play_mode::deck() && !nr::taa::upscalerOn(); };
        s.unavailableHelp = "Not needed: the game's own FSR 3 / 4 is on and goes first.";
        s.apply = [](const std::string &value)
        {
            if (!play_mode::deck())
                return false;
            g_share = shareFrom(value);
            apply(screen());
            return true;
        };
        ps2_settings::add(s);
    }

    bool steamUpscales(int &width, int &height, int &toWidth, int &toHeight)
    {
        if (!play_mode::deck() || !fullSize(screen(), toWidth, toHeight))
            return false;
        width = GetScreenWidth();
        height = GetScreenHeight();
        return shareNow() < 100 && width < toWidth && height < toHeight;
    }

    std::string suggestedSize()
    {
        int width = 0, height = 0;
        if (!fullSize(screen(), width, height))
            return "67%";
        part(67, width, height);
        return std::to_string(width) + " \xC3\x97 " + std::to_string(height);
    }

    void prepare()
    {
        // (in the other modes too: a finger on a trackpad is not a hand on a mouse)
        if (play_mode::deck())
            ps2_host_input::setHandheld(ps2_host_input::Handheld::GamepadOnly);
        else if (g_deck || g_machine || play_mode::machine())
            ps2_host_input::setHandheld(ps2_host_input::Handheld::MouseIgnored);
        // (Gaming Mode scales any window to the screen: a row more than the screen has makes that a shrink)
        if (g_possible)
            ps2_host_display::setFullScreenExact(true);
        if (!play_mode::ownScreen())
            return;
        setVariable("PS2X_FULLSCREEN", "1");
        setVariable("PS2X_MONITOR", "");
        const Screen s = screen();
        g_share = play_mode::deck() ? shareFrom(variable("TF_DECK_UPSCALE")) : 100;
        apply(s);
        ps2_host_display::takePlaceFullScreen(); // (the window is not there yet: it opens as said)
        if (s.internal && s.width > 0)
            std::fprintf(stderr, "[deck] its own screen: full screen at %dx%d\n", s.width, s.height);
        else
            std::fprintf(stderr, "[deck] %s: full screen at the size the system gives\n",
                         s.known ? "another screen connected" : "which screen is lit is not known");
        if (!g_sys.empty())
            std::thread(watch).detach();
    }

    void frame()
    {
        if (!play_mode::ownScreen())
            return;
        g_started = true;
        static uint32_t seen = 0u;
        static std::chrono::steady_clock::time_point next{};
        static int width = 0, height = 0;
        if (const uint32_t now = g_changes.load(std::memory_order_acquire); now != seen)
        {
            seen = now;
            const Screen s = screen();
            std::fprintf(stderr, "[deck] the screen changed: %s\n", s.internal ? "its own" : "another one");
            apply(s);
            ps2_host_display::placeFullScreenAgain();
            width = height = 0;
        }
        // A monitor's size as the system gives it may come a little after the monitor itself.
        const auto now = std::chrono::steady_clock::now();
        if (now < next)
            return;
        next = now + std::chrono::seconds(1);
        int ownWidth = 0, ownHeight = 0;
        if (!IsWindowReady())
            return;
        if (g_share < 100)
        {
            apply(screen()); // (a part of the screen's size as it is now: nothing happens while that is the same)
            return;
        }
        if (ps2_host_display::screenSize(ownWidth, ownHeight))
            return;
        const int monitor = GetCurrentMonitor(), w = GetMonitorWidth(monitor), h = GetMonitorHeight(monitor);
        if (w > 0 && h > 0 && width > 0 && (w != width || h != height))
            ps2_host_display::placeFullScreenAgain();
        width = w;
        height = h;
    }
}
