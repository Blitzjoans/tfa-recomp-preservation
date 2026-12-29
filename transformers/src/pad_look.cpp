// Whose buttons the prompts show for the gamepad in use: pad_look.h has the long form.

#include "pad_look.h"

#include "deck.h"
#include "nr_prompt_style.h"
#include "runtime/ps2_host_input.h"
#include "runtime/ps2_platform.h"

#include "raylib.h"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace pad_look
{
    namespace
    {
        std::atomic<int> g_look{static_cast<int>(Look::Unknown)};

        Look behindSteam()
        {
            // (through Proton the file's path may be Linux's own: read as Wine shows it, drive Z: or its way there without drives)
            for (const char *variable : {"SteamVirtualGamepadInfo", "SteamVirtualGamepadInfo_Proton"})
            {
                const char *file = std::getenv(variable);
                if (!file || !*file)
                    continue;
                std::vector<std::string> places{file};
#if defined(_WIN32)
                if (*file == '/')
                    places = {std::string("Z:") + file, std::string("\\\\?\\unix") + file, file};
#endif
                for (const std::string &place : places)
                    if (std::ifstream in(place, std::ios::binary); in)
                        return lookFromSteam(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
            }
            return Look::Unknown;
        }

        Look lookNow()
        {
            // TF_PAD_LOOK_TEST=switch|ps|xbox|steam (tests): as if that pad were there.
            if (static const char *test = std::getenv("TF_PAD_LOOK_TEST"); test && *test)
                return lookFrom(0u, 0u, "", std::string(test) == "switch" ? "switchpro" : std::string(test) == "ps" ? "ps5" : std::string(test) == "steam" ? "steam" : "xboxone");
            int pad = -1; // (the first one there: the one the game reads, ps2_pad.cpp's firstGamepad)
            for (int i = 0; i < 4 && pad < 0; ++i)
                if (IsGamepadAvailable(i))
                    pad = i;
            if (pad < 0)
                return Look::Unknown;
            const char *given = GetGamepadName(pad);
            std::string name = given ? given : "";
            if (ps2_platform::sdl3()) // (SDL has read Steam's file itself)
            {
                const std::string type = ps2_platform::gamepadType(pad);
                const Look found = lookFrom(0u, 0u, name, type);
                return ((found == Look::Unknown || type == "xbox360") && deck::handheld()) || (found == Look::Unknown && deck::isMachine()) ? Look::Steam : found;
            }
            const char *guidText = glfwGetJoystickGUID(pad);
            const std::string guid = guidText ? guidText : "";
            if (xinputGuid(guid))
            {
                if (const Look real = behindSteam(); real != Look::Unknown)
                    return real; // (Steam's word: a pad connected to the Deck shows its own buttons)
                if (deck::handheld() || deck::isMachine())
                    return Look::Steam; // (nothing said of what is behind the virtual pad: the Deck in the player's hands, or a Steam Machine's own controller)
            }
            unsigned vid = 0u, pid = 0u;
            idsOfGuid(guid, vid, pid);
            if (vid == 0u) // (the name in GLFW's own list of pads says more than the driver's)
                if (const char *listed = glfwGetGamepadName(pad); listed && *listed)
                    name = listed;
            return lookFrom(vid, pid, name, "");
        }
    }

    void frame()
    {
        static std::chrono::steady_clock::time_point next{};
        const auto now = std::chrono::steady_clock::now();
        if (now < next)
            return;
        next = now + std::chrono::milliseconds(500);
        const int found = static_cast<int>(lookNow());
        if (g_look.exchange(found, std::memory_order_relaxed) != found)
        {
            static const char *const names[] = {"as the controller's name says", "PlayStation", "Xbox", "Nintendo", "Steam", "PlayStation 2 (the touch controls)"};
            std::fprintf(stderr, "[pad] the prompts' controller: %s\n", names[found]);
        }
    }

    Look look() { return static_cast<Look>(g_look.load(std::memory_order_relaxed)); }

    bool keysShown()
    {
        return nr::g_padPrompts.load(std::memory_order_relaxed) == nr::kPadPromptsKeys || ps2_host_input::keyboardPromptsShown();
    }
}
