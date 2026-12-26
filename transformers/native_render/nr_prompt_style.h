#pragma once
// The controller prompt style (PR #11 by TPepperoni666): which button labels the native renderer's font
// atlases show for a gamepad. Kept free of the renderer and the window for tests (tests/prompt_style_tests.cpp).
#include <atomic>
#include <string>

namespace nr
{
    // TF_PAD_PROMPTS: auto (the default) follows the gamepad used last; ps, xbox and switch force a style; keys shows the
    // keyboard's keys whatever the device.
    enum PadPrompts : int
    {
        kPadPromptsAuto = 0,
        kPadPromptsPlayStation = 1,
        kPadPromptsXbox = 2,
        kPadPromptsSwitch = 3,
        kPadPromptsKeys = 4
    };
    inline int padPromptsFrom(const std::string &setting)
    {
        return setting == "xbox"     ? kPadPromptsXbox
               : setting == "ps"     ? kPadPromptsPlayStation
               : setting == "switch" ? kPadPromptsSwitch
               : setting == "keys"   ? kPadPromptsKeys
                                     : kPadPromptsAuto;
    }
    // The setting as chosen: written by its apply (crisp_text.cpp, the window thread), read per draw (any thread).
    inline std::atomic<int> g_padPrompts{kPadPromptsAuto};

    // Xbox labels in place of the button symbols. Auto picks them for a gamepad that is not Sony's, and only
    // while the prompts follow the device (TF_KEY_PROMPTS on: the overlay's "Match device") with the PS5-style
    // symbols: the overlay's "PlayStation" (key prompts off) and "PS2 (original)" keep the PlayStation buttons,
    // as an older settings.ini without TF_PAD_PROMPTS had them.
    inline bool useXboxPrompts(int mode, bool sony, bool followDevice, bool ps2Symbols)
    {
        if (mode == kPadPromptsXbox)
            return true;
        if (mode != kPadPromptsAuto)
            return false;
        return followDevice && !ps2Symbols && !sony;
    }
    // Nintendo's labels (B, A, Y, X where the PlayStation has Cross, Circle, Square, Triangle; L, R, ZL, ZR, - and +): chosen, or
    // auto with a Nintendo pad in hand, by the same rules. Asked before the Xbox ones.
    inline bool useSwitchPrompts(int mode, bool nintendo, bool followDevice, bool ps2Symbols)
    {
        return mode == kPadPromptsSwitch || (mode == kPadPromptsAuto && nintendo && followDevice && !ps2Symbols);
    }
    inline bool useXboxPrompts(const std::string &setting, bool sony, bool followDevice = true, bool ps2Symbols = false)
    {
        return useXboxPrompts(padPromptsFrom(setting), sony, followDevice, ps2Symbols);
    }
}
