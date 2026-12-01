#pragma once

// Shared GoldHEN memory primitives for the T6 feature modules.
#include <stddef.h>
#include <stdint.h>

#include "../../platform/goldhen.h"
#include "utilities.hpp"

namespace gm {

inline uint64_t base() { return getBaseAddress(); }

inline bool read(uint64_t addr, void* out, size_t len) {
    if (!addr || !out || !len || len > 0xFFFFFFFFu) return false;
    return gh_read(out, addr, (uint32_t)len) == 0;
}

inline bool write(uint64_t addr, const void* data, size_t len) {
    if (!addr || !data || !len || len > 0xFFFFFFFFu) return false;
    return gh_write(const_cast<void*>(data), addr, (uint32_t)len) == 0;
}

// A decompile global holds a pointer to the dvar struct; runtime = base + VA.
inline uint64_t dvarAt(uint64_t va) {
    const uint64_t b = base();
    if (!b) return 0;
    uint64_t dvar = 0;
    if (!read(b + va, &dvar, 8)) return 0;
    if (dvar < 0x10000ull || dvar >= 0x800000000000ull) return 0;
    return dvar;
}

} // namespace gm
