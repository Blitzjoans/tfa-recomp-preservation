#ifndef TF_VITA_PREFIX_H
#define TF_VITA_PREFIX_H

// Before every file of the Vita build (vita.cmake): what newlib or sse2neon leave to the program.

#include <malloc.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

// (sse2neon asks for posix_memalign, which newlib does not declare)
static inline __attribute__((always_inline)) void *_mm_malloc(size_t size, size_t align)
{
    return memalign(align < sizeof(void *) ? sizeof(void *) : align, size);
}
static inline __attribute__((always_inline)) void _mm_free(void *p) { free(p); }

// (the time stamps of the measures: the console's own clock, in microseconds)
#ifdef __cplusplus
extern "C"
#endif
unsigned long long sceKernelGetProcessTimeWide(void);
static inline unsigned long long __rdtsc(void) { return sceKernelGetProcessTimeWide(); }

#endif // TF_VITA_PREFIX_H
