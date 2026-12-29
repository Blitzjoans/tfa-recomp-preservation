#pragma once
// A VU1 microprogram as straight C++ (tools/vu1_recompile.py, in C++): the grass's, translated on the player's device.

#include <cstdint>
#include <string>
#include <vector>

namespace vu1_translate
{
    // How many producers back a lagging read (Q, P, the clip, MAC and status flags) takes its value from, measured per place
    // (tools/vu1_grass47dd_lags.json).
    struct Lag
    {
        uint32_t pc;
        std::string kind;
        int back;
    };

    // The program in `code` (micro memory) from `entries`, with the routines its dispatcher may jump to in `calls`, as one function `name`.
    // Throws std::runtime_error when it meets something it does not know.
    std::string emit(const std::vector<uint8_t> &code, const std::vector<Lag> &lags, const std::vector<uint32_t> &entries, const std::vector<uint32_t> &calls,
                     const std::string &name);
}
