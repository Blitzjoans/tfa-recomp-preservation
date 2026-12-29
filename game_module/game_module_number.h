#pragma once
#include <cstdint>

// The number the program and the game module must share: raised whenever anything in game_module_api.h, R5900Context or the translation's
// options change. A module of another number is made again.
constexpr uint32_t kTfGameModuleApi = 1;
