#pragma once
// (in place of the runtime's ps2_stubs.h: each of its functions through the program's table)
#include "ps2_runtime.h"

namespace ps2_stubs
{
#define TF_RUNTIME_CALL(name)                                                                       \
    PS2_FORCEINLINE void name(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)               \
    {                                                                                               \
        g_tfHost.stubs[tf_stub_index::name](rdram, ctx, runtime);                                  \
    }
PS2_STUB_LIST(TF_RUNTIME_CALL)
#undef TF_RUNTIME_CALL
}
