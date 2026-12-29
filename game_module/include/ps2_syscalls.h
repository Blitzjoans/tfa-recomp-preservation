#pragma once
// (in place of the runtime's ps2_syscalls.h: each of its functions through the program's table)
#include "ps2_runtime.h"

namespace ps2_syscalls
{
#define TF_RUNTIME_CALL(name)                                                                       \
    PS2_FORCEINLINE void name(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)               \
    {                                                                                               \
        g_tfHost.syscalls[tf_syscall_index::name](rdram, ctx, runtime);                                  \
    }
PS2_SYSCALL_LIST(TF_RUNTIME_CALL)
#undef TF_RUNTIME_CALL
}
