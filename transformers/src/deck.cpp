// A Steam Deck and its screen: deck.h has the long form.

#include "deck.h"

#include "play_mode.h"

#include "runtime/ps2_host_display.h"
#include "runtime/ps2_host_input.h"

#include "raylib.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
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

        bool g_deck = false, g_possible = false;
        fs::path g_sys; // (Linux's /sys as this process sees it; empty: not there)
        std::mutex g_mutex;
        Screen g_screen;
        std::atomic<uint32_t> g_changes{0u};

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
            int width = 0, height = 0;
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

        void apply(const Screen &s)
        {
            if (s.internal && s.width > 0)
                ps2_host_display::setScreenSize(s.width, s.height);
            else
                ps2_host_display::setScreenSize(0, 0);
        }
    }

    void begin()
    {
        g_sys = findSys();
        const std::string product = g_sys.empty() ? std::string() : firstLine(g_sys / "devices" / "virtual" / "dmi" / "id" / "product_name");
        const std::string asked = variable("TF_DECK");
        g_deck = asked == "1" || (asked != "0" && (product == "Jupiter" || product == "Galileo" || variable("SteamDeck") == "1"));
#if defined(__linux__) && !defined(__ANDROID__)
        const bool linuxHere = true;
#else
        const bool linuxHere = false;
#endif
        g_possible = asked != "0" && (g_deck || wine() || linuxHere);
        if (!g_possible)
            return;
        std::string said;
        const Screen s = look(&said);
        {
            std::lock_guard lock(g_mutex);
            g_screen = s;
        }
        std::fprintf(stderr, "[deck] %s (%s%s); its screens: %s\n", g_deck ? "a Steam Deck" : "not a Steam Deck",
                     product.empty() ? "no name read" : product.c_str(), wine() ? ", through Proton" : "",
                     s.known ? said.c_str() : "not read");
    }

    bool isDeck() { return g_deck; }
    bool possible() { return g_possible; }

    Screen screen()
    {
        std::lock_guard lock(g_mutex);
        return g_screen;
    }

    bool handheld() { return g_deck && screen().internal; }

    void prepare()
    {
        // (in the other modes too: a finger on a trackpad is not a hand on a mouse)
        if (play_mode::deck())
            ps2_host_input::setHandheld(ps2_host_input::Handheld::GamepadOnly);
        else if (g_deck)
            ps2_host_input::setHandheld(ps2_host_input::Handheld::MouseIgnored);
        // (Gaming Mode scales any window to the screen: a row more than the screen has makes that a shrink)
        if (g_possible)
            ps2_host_display::setFullScreenExact(true);
        if (!play_mode::deck())
            return;
        setVariable("PS2X_FULLSCREEN", "1");
        setVariable("PS2X_MONITOR", "");
        const Screen s = screen();
        apply(s);
        ps2_host_display::takePlaceFullScreen(); // (the window is not there yet: it opens as said)
        if (s.internal && s.width > 0)
            std::fprintf(stderr, "[deck] the Deck's own screen: full screen at %dx%d\n", s.width, s.height);
        else
            std::fprintf(stderr, "[deck] %s: full screen at the size the system gives\n",
                         s.known ? "another screen connected" : "which screen is lit is not known");
        if (!g_sys.empty())
            std::thread(watch).detach();
    }

    void frame()
    {
        if (!play_mode::deck())
            return;
        static uint32_t seen = 0u;
        static std::chrono::steady_clock::time_point next{};
        static int width = 0, height = 0;
        if (const uint32_t now = g_changes.load(std::memory_order_acquire); now != seen)
        {
            seen = now;
            const Screen s = screen();
            std::fprintf(stderr, "[deck] the screen changed: %s\n", s.internal ? "the Deck's own" : "another one");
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
        if (ps2_host_display::screenSize(ownWidth, ownHeight) || !IsWindowReady())
            return;
        const int monitor = GetCurrentMonitor(), w = GetMonitorWidth(monitor), h = GetMonitorHeight(monitor);
        if (w > 0 && h > 0 && width > 0 && (w != width || h != height))
            ps2_host_display::placeFullScreenAgain();
        width = w;
        height = h;
    }
}
