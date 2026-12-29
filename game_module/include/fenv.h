#pragma once
// (sse2neon.h names these in functions the translated code does not use: the 64-bit ARM's values)
#define FE_TONEAREST 0x000000
#define FE_UPWARD 0x400000
#define FE_DOWNWARD 0x800000
#define FE_TOWARDZERO 0xc00000
extern "C" int fegetround(void);
extern "C" int fesetround(int mode);
