// What is hidden behind other things left out of the drawing, and what is too small to matter (occlusion_cull.cpp).
#pragma once

#include <cstdint>
#include <memory>

class PS2Runtime;

namespace nr
{
    struct OcclusionView;
    struct OcclusionPicture;
}

namespace occlusion_cull
{
    void install(PS2Runtime &runtime);

    // Game thread, the renderer's capture: true once, for the first 3D draw after the scene's opaque lists - the picture's
    // depth is complete there and nothing see-through has written to it yet (Draw::opaqueEnd).
    bool takeOpaqueEnd();
    // Game thread, at the frame's end: the camera the frame's scene was drawn from (null: none, or the setting off).
    std::shared_ptr<const nr::OcclusionView> endFrame();
    // Render thread, once the GPU has drawn that frame: its depth, the farthest of each block of the picture.
    void deliver(const nr::OcclusionView &view, const nr::OcclusionPicture &picture);
}
