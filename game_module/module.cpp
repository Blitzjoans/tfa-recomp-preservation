// The game module's own few lines: its copy of the program's table, and what it gives back. See game_module_api.h.
#include "ps2_runtime.h"

TfHostApi g_tfHost;
// (ps2_runtime_macros.h's switch, always on here: a scratchpad access at an address known in advance is made in place)
extern const bool g_ps2ScratchpadConst __attribute__((visibility("hidden"))) = true;

#if defined(_WIN32)
#define TF_EXPORT extern "C" __declspec(dllexport)
// (no C library in the module: the mark the compiler leaves for one in code with floating point, and a library's start that does nothing)
extern "C" int _fltused = 0;
extern "C" int _DllMainCRTStartup(void *, unsigned long, void *) { return 1; }
#else
#define TF_EXPORT extern "C" __attribute__((visibility("default")))
#endif

// What the compiler may call by itself for a copy or a fill.
extern "C" __attribute__((used)) void *memcpy(void *__restrict to, const void *__restrict from, size_t bytes)
{
    auto *t = static_cast<volatile unsigned char *>(to);
    auto *f = static_cast<const unsigned char *>(from);
    while (bytes--)
        *t++ = *f++;
    return to;
}
extern "C" __attribute__((used)) void *memset(void *to, int value, size_t bytes)
{
    auto *t = static_cast<volatile unsigned char *>(to);
    while (bytes--)
        *t++ = static_cast<unsigned char>(value);
    return to;
}

void tfFillFunctionTable();
bool tfGrass(VU1State &state, uint8_t *data, ps2vu1native::Run &run, void (*kick)(ps2vu1native::Run &run, const uint8_t *data, uint32_t start));

TF_EXPORT bool tf_open_game_module(const TfHostApi *host, TfGameModule *module)
{
    if (host->api != kTfGameModuleApi || host->bytes != sizeof(TfHostApi) || host->contextBytes != sizeof(R5900Context) ||
        host->contextFpu != offsetof(R5900Context, f) || host->contextVu != offsetof(R5900Context, vu0_vf) || module->bytes != sizeof(TfGameModule))
        return false;
    memcpy(&g_tfHost, host, sizeof(g_tfHost));
    tfFillFunctionTable();
    module->api = kTfGameModuleApi;
    module->functions = g_ps2RecompiledFunctionTable;
    module->base = g_ps2RecompiledFunctionTableBase;
    module->end = g_ps2RecompiledFunctionTableEnd;
    module->slots = g_ps2RecompiledFunctionTableSlotCount;
    module->vu1Grass = &tfGrass;
    return true;
}
