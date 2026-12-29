#include "game_module.h"

#include <cstdlib>

#if defined(PS2X_GAME_MODULE)
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "ps2_stubs.h"
#include "ps2_syscalls.h"

#include "../../game_module/game_module_api.h"

#include <cstddef>
#include <cstdio>
#include <fstream>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// The runtime's table of the game's functions (ps2_runtime.h): the module's own, from here on.
uint32_t g_ps2RecompiledFunctionTableBase = 0;
uint32_t g_ps2RecompiledFunctionTableEnd = 0;
uint32_t g_ps2RecompiledFunctionTableSlotCount = 0;
PS2Runtime::RecompiledFunction *g_ps2RecompiledFunctionTable = nullptr;

namespace
{
    TfGameModule g_module{};
    std::vector<TfGuestFunction> g_originals; // (the table as the module filled it in)

    void fill(TfHostApi &host, PS2Runtime &runtime)
    {
        host = {};
        host.api = kTfGameModuleApi;
        host.bytes = sizeof(TfHostApi);
        host.contextBytes = sizeof(R5900Context);
        host.contextFpu = offsetof(R5900Context, f);
        host.contextVu = offsetof(R5900Context, vu0_vf);
        host.inlineScratchpad = g_ps2InlineScratchpad;
        host.scratchpadConst = g_ps2ScratchpadConst;
        host.drainInline = g_ps2DrainInline;
        host.hotStatsOn = g_ps2HotStatsOn;
        // (an atomic pointer and an atomic bool are what they hold: the module reads them with its own compiler's atomic loads)
        static_assert(sizeof(std::atomic<uint8_t *>) == sizeof(uint8_t *) && std::atomic<uint8_t *>::is_always_lock_free);
        static_assert(sizeof(std::atomic<bool>) == 1 && std::atomic<bool>::is_always_lock_free);
        host.scratchpad = reinterpret_cast<uint8_t *const *>(&ps2ScratchpadHostPtrStorage());
        host.dmacPending = static_cast<uint64_t>(reinterpret_cast<const unsigned char *>(&runtime.memory().completedDmacPending()) -
                                                 reinterpret_cast<const unsigned char *>(&runtime));
        host.noteSlowAccess = &ps2HotNoteSlowAccess;
#define TF_HOST_FUNCTION(result, name, parameters, arguments) \
    host.name = [] parameters -> result { return runtime->name arguments; };
        TF_HOST_FUNCTIONS(TF_HOST_FUNCTION)
#undef TF_HOST_FUNCTION
#define TF_HOST_STUB(name) host.stubs[tf_stub_index::name] = &ps2_stubs::name;
        PS2_STUB_LIST(TF_HOST_STUB)
#undef TF_HOST_STUB
#define TF_HOST_SYSCALL(name) host.syscalls[tf_syscall_index::name] = &ps2_syscalls::name;
        PS2_SYSCALL_LIST(TF_HOST_SYSCALL)
#undef TF_HOST_SYSCALL
    }
}

namespace game_module
{
    const char *fileName()
    {
#if defined(_WIN32)
        return "game.dll";
#else
        return "libgame.so";
#endif
    }

    uint32_t apiNumber() { return kTfGameModuleApi; }

    bool loaded() { return g_module.functions != nullptr; }

    bool made(const std::filesystem::path &gameFolder)
    {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(folderOf(gameFolder) / fileName(), ec))
            return false;
        std::ifstream note(folderOf(gameFolder) / "code.txt");
        for (std::string word, value; note >> word >> value;)
            if (word == "api")
                return value == std::to_string(kTfGameModuleApi);
        return false;
    }

    bool load(PS2Runtime &runtime, const std::filesystem::path &gameFolder, std::string &error)
    {
        if (loaded())
            return true;
        const std::filesystem::path file = folderOf(gameFolder) / fileName();
        std::error_code ec;
        if (!std::filesystem::is_regular_file(file, ec))
        {
            error = "the game's code has not been made yet (" + file.string() + ")";
            return false;
        }
#if defined(_WIN32)
        HMODULE library = LoadLibraryW(file.wstring().c_str());
        const auto open = library ? reinterpret_cast<TfOpenGameModule>(reinterpret_cast<void *>(GetProcAddress(library, TF_OPEN_GAME_MODULE))) : nullptr;
        if (!library)
            error = "Windows does not load " + file.string() + " (error " + std::to_string(GetLastError()) + ")";
#else
        void *library = dlopen(file.string().c_str(), RTLD_NOW | RTLD_LOCAL);
        const auto open = library ? reinterpret_cast<TfOpenGameModule>(dlsym(library, TF_OPEN_GAME_MODULE)) : nullptr;
        if (!library)
            if (const char *why = dlerror())
                error = why;
#endif
        static TfHostApi host; // (some kilobytes)
        fill(host, runtime);
        TfGameModule module{};
        module.bytes = sizeof(module);
        if (!open || !open(&host, &module) || !module.functions || !module.slots)
        {
            if (library)
            {
                error = "the game's code was made for another version of the program";
#if defined(_WIN32)
                FreeLibrary(library);
#else
                dlclose(library);
#endif
            }
            return false;
        }
        g_module = module;
        g_originals.assign(module.functions, module.functions + module.slots);
        g_ps2RecompiledFunctionTableBase = module.base;
        g_ps2RecompiledFunctionTableEnd = module.end;
        g_ps2RecompiledFunctionTableSlotCount = module.slots;
        g_ps2RecompiledFunctionTable = module.functions;
        std::fprintf(stderr, "[game-module] %s: %u places, from 0x%x\n", file.string().c_str(), module.slots, module.base);
        return true;
    }

    Function original(uint32_t address)
    {
        const uint32_t slot = (address - g_module.base) >> 2;
        return slot < g_originals.size() ? g_originals[slot] : nullptr;
    }

    bool grass(VU1State &state, uint8_t *data, ps2vu1native::Run &run, void (*kick)(ps2vu1native::Run &, const uint8_t *, uint32_t))
    {
        return g_module.vu1Grass && g_module.vu1Grass(state, data, run, kick);
    }
}

#else // the game's code compiled into the program

namespace game_module
{
    const char *fileName() { return ""; }
    uint32_t apiNumber() { return 0; }
    bool made(const std::filesystem::path &) { return true; }
    bool load(PS2Runtime &, const std::filesystem::path &, std::string &) { return true; }
    bool loaded() { return true; }
    Function original(uint32_t) { return nullptr; }
    bool grass(VU1State &, uint8_t *, ps2vu1native::Run &, void (*)(ps2vu1native::Run &, const uint8_t *, uint32_t)) { return false; }
}
#endif

namespace game_module
{
    std::filesystem::path folderOf(const std::filesystem::path &gameFolder)
    {
#if defined(__ANDROID__)
        // (Android runs no code from the storage the game's files are on: the app's own has it, android_main.cpp)
        if (const char *own = std::getenv("TF_CODE_DIR"); own && *own)
            return own;
#endif
        return gameFolder / "CODE";
    }
}
