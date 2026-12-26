#pragma once
// nr_grassgpu.h - what both backends' grass compute passes share (nr_d3d.cpp grassgpu, vulkan/nr_vulkan.cpp grassgpu): the
// pass's rooms, the records its shader reads (nr_d3d.cpp kCs: Tri, Ground, the threads' work) and how a frame's grounds are
// written into them, and the check of a frame's blades against the CPU's (TF_GRASS_GPU_CHECK).
#include "nr_types.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace nr::grasspass
{
    // The pass's room a frame: ground triangles, grounds, blades, threads (a thread: one stretch of a triangle's blades).
    constexpr uint32_t kTriCap = 65536u, kGroundCap = 1024u, kBladeCap = 262144u, kWorkCap = 262144u;
    constexpr uint32_t kTriBytes = 56u, kGroundBytes = 656u, kArgBytes = 20u;
    struct TriRec
    {
        float p0[3];
        uint32_t c0;
        float p1[3];
        uint32_t c1;
        float p2[3];
        uint32_t c2;
        float area2;
        uint32_t ground;
    };
    static_assert(sizeof(TriRec) == kTriBytes, "the triangle's layout");
    struct GroundRec
    {
        float m[16];
        float b0[4], b1[4], b2[4], q23[4];
        float pts[32][4];
        float thin;
        uint32_t firstWork, workCount, pad;
    };
    static_assert(sizeof(GroundRec) == kGroundBytes, "the ground's layout");

    // A frame's grounds as the pass reads them, written in order into memory the GPU reads (never read back here).
    struct Records
    {
        TriRec *tris = nullptr;
        GroundRec *grounds = nullptr;
        uint32_t *work = nullptr; // (a thread's: its triangle << 6 | its stretch of the triangle's blades - the shader's `stretch`)
        uint32_t triCount = 0, groundCount = 0, workCount = 0;
        uint32_t trisIn = 0; // (the triangles looked at: triCount of them have a blade to give)
    };

    // (nr_grass.cpp) A ground added: the triangles that can give blades - not wholly outside the view, dense and near enough -
    // and one thread for each packet of eight blades they give (then for each stretch below a triangle that splits). The CPU
    // knows both exactly, from the triangles' corners alone; before, every triangle had 44 threads, whether seen or not.
    // False: no room left (nothing added).
    bool addGround(const GpuGrass &gg, Records &r);

    // The blades' fixed index list: 0 1 2 2 1 3, 4 5 6 6 5 7 ... (a blade's quad).
    inline void writeIndices(uint32_t *ix)
    {
        for (uint32_t b = 0; b < kBladeCap; ++b)
        {
            const uint32_t q[6] = {0u, 1u, 2u, 2u, 1u, 3u};
            for (uint32_t k = 0; k < 6u; ++k)
                ix[6u * b + k] = 4u * b + q[k];
        }
    }

    // (TF_GRASS_GPU_CHECK) A checked frame's blades against the CPU's - each ground's count, and its vertices to the bit.
    // `v`: the pass's blades, `args`: its draws' arguments, `cpu`: the CPU's blades by ground, `workCounts`: their threads.
    inline void compare(const Vertex *v, const uint32_t *args, const std::vector<std::shared_ptr<const Mesh>> &cpus,
                        const std::vector<uint32_t> &workCounts)
    {
        size_t grounds = 0, blades = 0, countOff = 0, verticesOff = 0, bitsOff = 0;
        double worst = 0.0;
        for (size_t gi = 0; gi < cpus.size(); ++gi)
        {
            const Mesh *cpu = cpus[gi].get();
            if (!cpu)
                continue;
            ++grounds;
            const uint32_t n = args[5u * gi] / 6u, first = args[5u * gi + 3u];
            const size_t want = cpu->vertices.size() / 4u;
            blades += want;
            if (n != want)
            {
                if (++countOff <= 3u)
                    std::fprintf(stderr, "[native render] grass on the GPU, checked: ground %zu (%u threads) - %u blades from %u, the CPU's %zu\n", gi,
                                 gi < workCounts.size() ? workCounts[gi] : 0u, n, first, want);
                continue;
            }
            for (size_t k = 0; k < cpu->vertices.size(); ++k)
            {
                const Vertex &a = cpu->vertices[k], &b = v[first + k];
                if (std::memcmp(&a, &b, sizeof(Vertex)) != 0)
                {
                    ++bitsOff;
                    const double d = std::max({std::fabs(static_cast<double>(a.x) - b.x), std::fabs(static_cast<double>(a.y) - b.y),
                                               std::fabs(static_cast<double>(a.z) - b.z) * 1e4, std::fabs(static_cast<double>(a.u) - b.u),
                                               std::fabs(static_cast<double>(a.v) - b.v)});
                    worst = std::max(worst, d);
                    if (a.colour != b.colour || d > 1e-3)
                        ++verticesOff;
                }
            }
        }
        std::fprintf(stderr, "[native render] grass on the GPU, checked: %zu grounds, %zu blades; %zu grounds with another count, %zu vertices not the "
                             "CPU's to the bit, %zu off by more than 1e-3 (GS pixels; z x 1e4) or in colour; at most %.3g\n",
                     grounds, blades, countOff, bitsOff, verticesOff, worst);
    }
}
