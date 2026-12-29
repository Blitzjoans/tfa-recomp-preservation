#pragma once
// Whose buttons the on-screen prompts show for the gamepad in use (pad_look.cpp), beyond the host's own PlayStation / Xbox:
// Nintendo's pads, the Steam Deck's own buttons, and the pad really in the player's hands behind Steam Input.
//
// Steam Input stands a virtual Xbox pad in for the real one, so the game saw an Xbox pad whatever it was. Steam says what is
// behind it in a small file, named in the environment of every game it starts with Steam Input (SteamVirtualGamepadInfo: a
// [slot N] section for each pad, with name=, VID=, PID=, type= lines). SDL reads the same file; no Steamworks, no app of
// Steam's is needed.
//
// The parts without a window are in this header, for tests (tests/prompt_style_tests.cpp).

#include <cstdlib>
#include <string>

namespace pad_look
{
    enum class Look : int
    {
        Unknown = 0, // the host's own answer stands (ps2_host_input::lastPadStyle)
        PlayStation,
        Xbox,
        Nintendo,
        Steam, // (the Steam Deck's own buttons, and a Steam Controller's)
        PlayStation2 // (a phone's touch controls: the console's own pad, with SELECT and START)
    };

    // From a pad's USB ids (0: not known), its name and SDL's word for its kind ("switchpro", "ps5", "xboxone"...; or empty).
    inline Look lookFrom(unsigned vid, unsigned pid, std::string name, std::string type)
    {
        const auto lower = [](std::string &s)
        {
            for (char &c : s)
                if (c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
        };
        lower(name);
        lower(type);
        const auto has = [](const std::string &s, const char *part) { return s.find(part) != std::string::npos; };
        if (name == "touch controls") // (the phone's own, drawn as the console's pad: TouchJoystick.java)
            return Look::PlayStation2;
        if (type == "gamecube" || (vid == 0x057Eu && pid == 0x0337u))
            return Look::Unknown; // (other buttons in other places: the host's answer)
        if (has(type, "switch") || has(type, "joycon"))
            return Look::Nintendo;
        if (type == "ps3" || type == "ps4" || type == "ps5")
            return Look::PlayStation;
        // (Valve's: the Deck's own buttons, a Steam Controller. Not Steam's virtual pad, 28DE:11FF, which stands for any.)
        const bool virtualPad = (vid == 0x28DEu && pid == 0x11FFu) || has(name, "virtual");
        if (!virtualPad && (has(type, "steam") || vid == 0x28DEu || has(name, "steam deck") || has(name, "steam controller")))
            return Look::Steam;
        if (has(type, "xbox"))
            return Look::Xbox;
        if (vid == 0x057Eu)
            return Look::Nintendo;
        if (vid == 0x054Cu)
            return Look::PlayStation;
        if (vid == 0x045Eu)
            return Look::Xbox;
        if (has(name, "xbox") || has(name, "xinput"))
            return Look::Xbox;
        if (has(name, "nintendo") || has(name, "switch pro") || has(name, "joy-con") || has(name, "joycon") || name == "pro controller")
            return Look::Nintendo;
        return Look::Unknown;
    }

    // A GLFW gamepad's USB ids from its GUID (vendor at 8, product at 16, each with its low byte first). False: none in it (an
    // XInput pad's says "xinput" and no ids).
    inline bool idsOfGuid(const std::string &guid, unsigned &vid, unsigned &pid)
    {
        if (guid.size() != 32u || (guid.compare(0, 4, "0300") != 0 && guid.compare(0, 4, "0500") != 0))
            return false;
        const auto word = [&guid](size_t at)
        { return static_cast<unsigned>(std::strtoul((guid.substr(at + 2, 2) + guid.substr(at, 2)).c_str(), nullptr, 16)); };
        vid = word(8);
        pid = word(16);
        return vid != 0u;
    }
    inline bool xinputGuid(const std::string &guid) { return guid.compare(0, 12, "78696e707574") == 0; }

    // The first pad in Steam's file (`text`): what it really is.
    inline Look lookFromSteam(const std::string &text)
    {
        unsigned vid = 0u, pid = 0u;
        std::string name, type;
        bool inSlot = false;
        size_t at = 0;
        while (at < text.size())
        {
            size_t end = text.find_first_of("\r\n", at);
            if (end == std::string::npos)
                end = text.size();
            const std::string line = text.substr(at, end - at);
            at = end + 1;
            if (line.compare(0, 6, "[slot ") == 0)
            {
                if (inSlot)
                    break; // (the first slot is the pad the game reads)
                inSlot = true;
                continue;
            }
            const size_t equals = line.find('=');
            if (!inSlot || equals == std::string::npos)
                continue;
            const std::string key = line.substr(0, equals), value = line.substr(equals + 1);
            if (key == "name")
                name = value;
            else if (key == "VID")
                vid = static_cast<unsigned>(std::strtoul(value.c_str(), nullptr, 0)) & 0xFFFFu;
            else if (key == "PID")
                pid = static_cast<unsigned>(std::strtoul(value.c_str(), nullptr, 0)) & 0xFFFFu;
            else if (key == "type")
                type = value;
        }
        return inSlot ? lookFrom(vid, pid, name, type) : Look::Unknown;
    }

    // Every picture, on the window's thread: looks at the gamepad twice a second.
    void frame();
    // The gamepad's look now (any thread).
    Look look();
    // Whether the prompts show the keyboard's keys: the keyboard is the device used last, or the player chose the keys for
    // always (Button prompts: Keyboard). Any thread.
    bool keysShown();
}
