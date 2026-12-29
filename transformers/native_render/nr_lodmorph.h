#pragma once
// A piece of the level changing between two detail models by sliding each onto the other's surface (lod_dither.cpp tells which
// draws: Draw::lodSide, lodGroup, lodShare).
//
// Sharing the pixels out between the two models alone shows what lies behind them wherever only one of the two has a wall:
// along a silhouette, or where the detailed model has steps and rocks and the plain one a ramp. So each vertex of either
// model gets a second place, the nearest point of the other model's surface, and both models go from the plain shape to the
// detailed one together. What is left of the difference is hidden by drawing the pixels a model does not get as well, set
// back by the distance between the two: they are seen only where the other has nothing.
//
// The renderer's thread alone. No graphics API here.
#include "nr_types.h"

#include <memory>
#include <vector>

namespace nr::lodmorph
{
    struct Place
    {
        std::shared_ptr<const Mesh> places; // (the draw's vertices, each at its place on the other model; none: it does not slide)
        float own = 1.0f;                   // how far each vertex is from there to its own place: 0 there, 1 its own
        float back = 3.0f;                  // how far back the pixels it does not get are drawn (the level's units)
    };
    // Before a frame's draws: the places of those that change.
    void begin(const std::vector<Draw> &draws);
    // The draw's (its number in begin's list), or none: it does not change.
    const Place *of(size_t draw);
}
