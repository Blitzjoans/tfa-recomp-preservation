#pragma once
// The game's surface impacts: the dust, sparks and splashes of a shot, a step or a fall, one effect for each surface.
//
// A landing on grass is, in the game's files (GrassPlayerLand.fxb), a flat ring of light growing on the ground: the cloud
// of dust beside it in the same file is switched off, so the game drops it as it loads. On earth (DirtPlayerLand.fxb) it is
// a cloud. TF_LANDING_DUST (F1 > Graphics > Effects, live): "dust", a landing on grass raises the cloud of the earth's;
// "ring", as the files have it (the PS2 mode). TF_IMPACT_LOG=1 writes each impact: the hit, the surface and its handler.

class PS2Runtime;

namespace surface_impacts
{
    void install(PS2Runtime &runtime);
    void addSettings();
}
