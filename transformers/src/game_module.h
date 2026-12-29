#pragma once
// The game's own code as a library of its own beside the program (game_module/game_module_api.h): made on the player's device, from the
// player's disc, so that the program itself holds none of it. A build without TF_GAME_MODULE has the code compiled in, as before, and
// everything here answers so.

#include <cstdint>
#include <filesystem>
#include <string>

struct R5900Context;
class PS2Runtime;
struct VU1State;
namespace ps2vu1native
{
    struct Run;
}

namespace game_module
{
    // Whether this program needs a module at all.
    constexpr bool needed()
    {
#if defined(PS2X_GAME_MODULE)
        return true;
#else
        return false;
#endif
    }

    // The library's name on this system (game.dll, libgame.so), and the number both sides must have.
    const char *fileName();
    uint32_t apiNumber();

    // Where the module is: a folder of its own among the game's files.
    std::filesystem::path folderOf(const std::filesystem::path &gameFolder);
    // Whether the module there was made for this version of the program (its code.txt says so), without loading it. True when none is needed.
    bool made(const std::filesystem::path &gameFolder);

    // Loads the module and puts its functions in the runtime's table, before the game starts. False: not there, or made for another version
    // of the program (`error` says which) - it has to be made again. Done once: a second call answers as the first good one.
    bool load(PS2Runtime &runtime, const std::filesystem::path &gameFolder, std::string &error);
    bool loaded();

    // The game's own function at this address as the module (or the build) brought it, whatever has replaced it since.
    using Function = void (*)(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    Function original(uint32_t address);

    // The grass's VU1 program (vu1_native.cpp); false: the module has none.
    bool grass(VU1State &state, uint8_t *data, ps2vu1native::Run &run, void (*kick)(ps2vu1native::Run &, const uint8_t *, uint32_t));
}
