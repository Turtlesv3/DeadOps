#pragma once

// Thin shim: lets the ported GSC Labs T8/T9 HUD module keep its original
// vocabulary while using DeadOps' detour, base-address and log primitives.
#include "../../detour/detour.hpp"
#include "../log/log.hpp"
#include "../app/utilities.hpp"
#include "../app/definitions.hpp"
#include "../config/config.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <array>
#include <vector>
#include <algorithm>

#include <pthread.h>
#include <video_out.h>

#define DbgPrint(...)        DO_DBG("hud", __VA_ARGS__)
#define REBASE_ADDRESS(x)    rebaseAddress(x)
#define GetBaseAddress()     getBaseAddress()
#define DECLARE_DETOUR(name) declareDetour(name)
#define CreateDetour(name, offset) createDetour(name, offset)
#define RemoveDetour(name, ...)    removeDetour(name)

inline bool SafePtr(uintptr_t p, size_t n) { return readableEnd(p, n) != 0; }

// Only two offsets are consumed by the HUD module.
struct T89Offsets {
    uintptr_t R_AddCmdDrawQuadPicW = 0;
    uintptr_t R_AddCmdDrawText = 0;
};
inline T89Offsets g_offsets{};

// GSC Labs uses a bare g_id for the detected game; DeadOps carries it in
// g_game->id. The ported module sets this once from t89HudsInit().
inline int g_id = 0;

void t89HudsInit(int gameId, uintptr_t base);
void t89HudsShutdown();
