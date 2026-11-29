#include "session_info.hpp"
#include "definitions.hpp"
#include "headers.hpp"
#include "../platform/goldhen.h"

#include <cstdio>
#include <cstring>

namespace session {
namespace {

// decompiledcodzm.c dvar-pointer globals. Live verification showed these VAs
// are base-relative: runtime = g_gameBase + VA (0x10AE3B0 -> 0x14AE3B0).
constexpr uint64_t kHostnameGlobalVa = 0x10AE460ULL; // party_hostname
constexpr uint64_t kPlayersGlobalVa = 0x10AE458ULL; // party_playerCount
constexpr uint64_t kMapGlobalVa     = 0x10AE448ULL; // party_mapname
constexpr uint64_t kModeGlobalVa    = 0x10AE438ULL; // party_gametype

static Info g_info;

static uint64_t globalAddress(uint64_t va) {
    uint64_t base = getBaseAddress();
    if (!base) return 0;
    return base + va;
}

static bool networkTarget() {
    return g_game && (g_game->id == T6_ZM || g_game->id == T6_MP || isIw7());
}

static bool read(uint64_t addr, void* out, size_t len) {
    if (!addr || !out || !len || len > 0xFFFFFFFFu) return false;
    return gh_read(out, addr, (uint32_t)len) == 0;
}

static uint64_t dvarFrom(uint64_t va) {
    uint64_t dvar = 0;
    if (!read(globalAddress(va), &dvar, 8)) return 0;
    if (dvar < 0x10000ull || dvar >= 0x800000000000ull) return 0;
    return dvar;
}

static void readString(uint64_t va, char* dst, size_t cap) {
    dst[0] = '\0';
    uint64_t dvar = dvarFrom(va);
    if (!dvar) return;
    uint64_t str = 0;
    if (!read(dvar + 0x28, &str, 8) || str < 0x10000ull || str >= 0x800000000000ull) return;
    char raw[128];
    if (!read(str, raw, sizeof(raw))) return;
    raw[sizeof(raw) - 1] = '\0';
    size_t n = 0;
    for (; n + 1 < cap && raw[n]; ++n)
        dst[n] = (raw[n] >= 32 && raw[n] < 127) ? raw[n] : '?';
    dst[n] = '\0';
}

static void readInt(uint64_t va, int* out) {
    uint64_t dvar = dvarFrom(va);
    if (!dvar) return;
    uint32_t v = 0;
    if (read(dvar + 0x28, &v, 4)) *out = (int)v;
}

} // namespace

const Info& get() { return g_info; }

void refresh() {
    g_info.base = getBaseAddress();
    if (!networkTarget()) {
        g_info.valid = false;
        return;
    }
    readString(kHostnameGlobalVa, g_info.host, sizeof(g_info.host));
    readString(kMapGlobalVa, g_info.map, sizeof(g_info.map));
    readString(kModeGlobalVa, g_info.mode, sizeof(g_info.mode));
    readInt(kPlayersGlobalVa, &g_info.players);
    g_info.valid = g_info.host[0] != '\0';
}

uint64_t hostNamePointer() {
    if (!networkTarget()) return 0;
    uint64_t dvar = dvarFrom(kHostnameGlobalVa);
    if (!dvar) return 0;
    uint64_t str = 0;
    if (!read(dvar + 0x28, &str, 8)) return 0;
    if (str < 0x10000ull || str >= 0x800000000000ull) return 0;
    return str;
}

} // namespace session
