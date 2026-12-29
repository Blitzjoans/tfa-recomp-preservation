#include "runtime/ps2_host_input.h"
#include "nr_prompt_style.h"
#include "pad_look.h"
#include <cassert>
#include <iostream>
int main()
{
    using namespace ps2_host_input;
    unsigned cases = 0;
    for (const char *name : {"Sony DualSense", "PS4 Controller", "DualShock 4", "Wireless Controller",
                             "wireless controller", "DualSense Wireless Controller", "PS5", "PLAYSTATION(R)3 Controller"})
    {
        assert(padStyleForName(name) == PadStyle::PlayStation);
        std::cout << "PASS: " << name << " => PlayStation\n";
        ++cases;
    }
    for (const char *name : {static_cast<const char *>(nullptr), "", "Xbox 360 Controller", "Xbox Wireless Controller",
                             "Xbox One Wireless Controller", "Xbox Series X Controller", "XBOX WIRELESS CONTROLLER",
                             "XInput Wireless Controller", "X-Box Controller", "360 Controller", "Series X Controller",
                             "Steam Virtual Gamepad", "Steam Deck", "Steam Controller", "Legion Go Controller",
                             "Legion Go 2 Wireless Controller", "ASUS ROG Ally", "MSI Claw", "AYANEO Controller",
                             "One XPlayer Controller", "ONEXPLAYER Wireless Controller", "Generic USB Gamepad",
                             "Generic Wireless Controller", "Xbox Sony Wireless Controller", "Steam Virtual DualSense"})
    {
        assert(padStyleForName(name) == PadStyle::Xbox);
        std::cout << "PASS: " << (name ? name : "<null>") << " => Xbox\n";
        ++cases;
    }
    for (bool sony : {false, true})
    {
        assert(nr::useXboxPrompts("auto", sony) == !sony);
        assert(nr::useXboxPrompts("", sony) == !sony);
        assert(nr::useXboxPrompts("xbox", sony));
        assert(!nr::useXboxPrompts("ps", sony));
        // (the overlay's PlayStation / PS2 rows: auto with key prompts off, or the PS2's symbols, keeps PlayStation)
        assert(!nr::useXboxPrompts("auto", sony, false, false));
        assert(!nr::useXboxPrompts("auto", sony, true, true));
        assert(nr::useXboxPrompts("xbox", sony, false, true));
        assert(!nr::useXboxPrompts("ps", sony, true, false));
        assert(nr::useXboxPrompts(nr::kPadPromptsAuto, sony, true, false) == !sony);
        std::cout << "PASS: auto/default/forced styles, Sony=" << sony << "\n";
    }
    // (the Xbox prompts' look: an XInput pad's USB ids from its Windows device path, and which ids are 360 pads)
    {
        unsigned vid = 0, pid = 0;
        assert(xinputPadIds("\\\\?\\HID#VID_045E&PID_028E&IG_00#7&11e5c0d5&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}", vid, pid));
        assert(vid == 0x045Eu && pid == 0x028Eu && isXbox360Pad(vid, pid));
        assert(xinputPadIds("\\\\?\\hid#vid_045e&pid_0b12&ig_00#9&2a1b&0&0000#{...}", vid, pid));
        assert(vid == 0x045Eu && pid == 0x0B12u && !isXbox360Pad(vid, pid)); // (Xbox Series pad)
        assert(!isXbox360Pad(0x045Eu, 0x02EAu));                              // (Xbox One S pad)
        assert(!isXbox360Pad(0x0E6Fu, 0x028Eu));                              // (another maker's id)
        assert(isXbox360Pad(0x045Eu, 0x0719u));                               // (the 360 wireless receiver)
        assert(!xinputPadIds("\\\\?\\HID#VID_054C&PID_0CE6&MI_03#8&1#{...}", vid, pid)); // (a DualSense: no IG_)
        assert(!xinputPadIds("\\\\?\\HID#VID_04&PID_028E&IG_00#x", vid, pid));         // (ids cut short)
        assert(!xinputPadIds(nullptr, vid, pid) && !xinputPadIds("", vid, pid));
        std::cout << "PASS: 10 Xbox 360 / One / Series id checks\n";
    }
    // Nintendo's pads and the keys for always
    {
        using nr::useSwitchPrompts;
        for (bool nintendo : {false, true})
        {
            assert(useSwitchPrompts(nr::padPromptsFrom("switch"), nintendo, false, true));
            assert(useSwitchPrompts(nr::kPadPromptsAuto, nintendo, true, false) == nintendo);
            assert(!useSwitchPrompts(nr::kPadPromptsAuto, nintendo, false, false));
            assert(!useSwitchPrompts(nr::kPadPromptsAuto, nintendo, true, true));
            for (int other : {nr::kPadPromptsPlayStation, nr::kPadPromptsXbox, nr::kPadPromptsKeys})
                assert(!useSwitchPrompts(other, nintendo, true, false));
        }
        assert(nr::padPromptsFrom("keys") == nr::kPadPromptsKeys);
        assert(!nr::useXboxPrompts("switch", false) && !nr::useXboxPrompts("keys", false));

        using pad_look::Look;
        using pad_look::lookFrom;
        assert(lookFrom(0x057Eu, 0x2009u, "Pro Controller", "") == Look::Nintendo);
        assert(lookFrom(0u, 0u, "Nintendo Switch Pro Controller", "") == Look::Nintendo);
        assert(lookFrom(0u, 0u, "Pro Controller", "") == Look::Nintendo);
        assert(lookFrom(0u, 0u, "Joy-Con (L/R)", "") == Look::Nintendo);
        assert(lookFrom(0u, 0u, "Xbox Elite Pro Controller", "") == Look::Xbox);
        assert(lookFrom(0x045Eu, 0x028Eu, "", "") == Look::Xbox);
        assert(lookFrom(0x054Cu, 0x0CE6u, "Wireless Controller", "") == Look::PlayStation);
        assert(lookFrom(0x057Eu, 0x0337u, "GameCube Controller Adapter", "") == Look::Unknown);
        assert(lookFrom(0u, 0u, "Generic USB Gamepad", "") == Look::Unknown);
        assert(lookFrom(0u, 0u, "", "switchpro") == Look::Nintendo && lookFrom(0u, 0u, "", "joyconpair") == Look::Nintendo);
        // (a phone's touch controls: the console's pad, until another one is connected)
        assert(lookFrom(0u, 0u, "Touch controls", "") == Look::PlayStation2);
        assert(nr::usePs2Prompts(nr::kPadPromptsAuto, true, true, false) && !nr::usePs2Prompts(nr::kPadPromptsAuto, false, true, false));
        assert(!nr::usePs2Prompts(nr::kPadPromptsPlayStation, true, true, false) && !nr::usePs2Prompts(nr::kPadPromptsXbox, true, true, false));
        assert(!nr::usePs2Prompts(nr::kPadPromptsAuto, true, false, false) && !nr::usePs2Prompts(nr::kPadPromptsAuto, true, true, true));
        assert(lookFrom(0u, 0u, "", "ps5") == Look::PlayStation && lookFrom(0u, 0u, "", "xboxone") == Look::Xbox);

        unsigned vid = 0, pid = 0;
        assert(pad_look::idsOfGuid("030000007e0500000920000000000000", vid, pid) && vid == 0x057Eu && pid == 0x2009u);
        assert(pad_look::idsOfGuid("030000004c050000e60c000000000000", vid, pid) && vid == 0x054Cu && pid == 0x0CE6u);
        assert(!pad_look::idsOfGuid("78696e70757401000000000000000000", vid, pid) && pad_look::xinputGuid("78696e70757401000000000000000000"));
        assert(!pad_look::idsOfGuid("", vid, pid) && !pad_look::xinputGuid(""));

        // (Steam's file: the first slot is the pad the game reads)
        assert(pad_look::lookFromSteam("[slot 0]\r\nname=Pro Controller\r\nVID=0x057e\r\nPID=0x2009\r\ntype=switchpro\r\nhandle=0x1\r\n") == Look::Nintendo);
        assert(pad_look::lookFromSteam("[slot 0]\nname=DualSense\nVID=0x054c\nPID=0x0ce6\n[slot 1]\nVID=0x057e\nPID=0x2009\n") == Look::PlayStation);
        assert(pad_look::lookFromSteam("[slot 0]\nVID=1118\nPID=654\n") == Look::Xbox);
        assert(pad_look::lookFromSteam("") == Look::Unknown && pad_look::lookFromSteam("name=Pro Controller\n") == Look::Unknown);
        std::cout << "PASS: Nintendo, keyboard and Steam Input checks\n";
    }
    std::cout << "PASS: " << cases << " controller names and 18 style-selection checks\n";
}
