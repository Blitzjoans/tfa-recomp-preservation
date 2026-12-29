#pragma once
// (in place of the runtime's ps2_memory.h: the address map, and the scratchpad's memory from the program)
#include "ps2_memory_map.h"

uint8_t *ps2GetScratchpadHostPtr();