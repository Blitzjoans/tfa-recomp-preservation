#pragma once
#include <stddef.h>
extern "C"
{
void *malloc(size_t bytes);
void free(void *memory);
int posix_memalign(void **memory, size_t alignment, size_t bytes);
[[noreturn]] void abort(void);
}
