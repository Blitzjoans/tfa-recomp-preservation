#pragma once
// The few functions of the C library's mathematics that the translated code names: each is one instruction of the processor's
// (game_module/compile.txt's -fno-math-errno), so the module needs no library.
#define sqrtf __builtin_sqrtf
#define fabsf __builtin_fabsf
#define roundf __builtin_roundf
#define ceilf __builtin_ceilf
#define floorf __builtin_floorf
#define nearbyintf __builtin_nearbyintf