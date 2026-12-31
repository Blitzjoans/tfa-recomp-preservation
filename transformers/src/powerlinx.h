#pragma once
// The Powerlinx as a player option (powerlinx.cpp): it costs less health, gives back all it cost, the Autobot hits
// harder while it lasts, and transforming with it on makes the car charge. F1 > Gameplay, TF_POWERLINX (off: the game's own) and TF_POWERLINX_DAMAGE.

class PS2Runtime;

namespace powerlinx
{
    // From applyTransformers.
    void install(PS2Runtime &runtime);
    // Its settings (section "Gameplay").
    void addSettings();
}
