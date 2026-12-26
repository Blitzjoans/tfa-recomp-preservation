#pragma once
// The Crosshair row (crosshair_row.cpp, TODO 355): F1 > Gameplay > Crosshair, Original (the game's own, the default) or
// Fixed (still, in the dead centre). TF_CROSSHAIR=original / fixed, live, kept in the settings file.

namespace crosshair_row
{
    void addSettings();
    // Each game frame: the row's word to static_aim (setFixed).
    void gameFrame();
    // (TODO 358) F1 > Gameplay > Crosshair size, TF_CROSSHAIR_SIZE: the crosshair's size as a share of the game's own,
    // 0.25 to 1 (the default, the largest). Read by photo_mode (the game's ring, its SetScale) and small_crosshair.
    float size();
    // F1 > Game > Crosshair gap, TF_CROSSHAIR_GAP: how far the small cross's four bars stand from its centre, a multiple of
    // the first gap (1, the default; 0 the bars touch the dot, 6 far apart). Read by small_crosshair.
    float gap();
    // F1 > Game > Crosshair dot, TF_CROSSHAIR_DOT: whether the small cross has its middle dot (the default). Any thread.
    bool dot();
    // The steady ring (F1 > Game > Steady crosshair, TF_CROSSHAIR_STEADY): with Original, the game's ring eased over a few frames
    // where it jumps - on in the PC mode, off in the PS2 mode. steadyShare: the share of the way left that is covered in
    // `seconds`. Any thread.
    bool steady();
    float steadyShare(float seconds);
}
