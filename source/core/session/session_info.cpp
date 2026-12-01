#include "session_info.hpp"
#include "../app/definitions.hpp"
#include "../app/headers.hpp"
#include "../../platform/goldhen.h"
#include "../app/game_memory.hpp"

#include <cstdio>
#include <cstring>

namespace session {
namespace {

// eboot.bin dvar-pointer globals (IDA VA - 0x400000). gm::dvarAt() resolves
// against the main executable base, so the eboot set is authoritative here.
// decompiledeboot.c:844502-844569 for the party_* set, 825182 for mapname,
// 434752 for g_gametype.
constexpr uint64_t kEbootHostVa    = 0x239FC40ULL; // party_hostname
constexpr uint64_t kEbootPlayersVa = 0x239FC38ULL; // party_playerCount
constexpr uint64_t kEbootMapVa     = 0x239FC28ULL; // party_mapname
constexpr uint64_t kEbootModeVa    = 0x239FC18ULL; // party_gametype
constexpr uint64_t kEbootMapFbVa   = 0x2365FD8ULL; // mapname
constexpr uint64_t kEbootModeFbVa  = 0x15B4968ULL; // g_gametype

// codzm/codmp dvar-pointer globals. These are only a fallback for builds
// where the eboot set does not resolve (verified dvar addresses).
constexpr uint64_t kHostnameGlobalVa = 0x10AE460ULL; // party_hostname
constexpr uint64_t kPlayersGlobalVa = 0x10AE458ULL; // party_playerCount
constexpr uint64_t kMapGlobalVa     = 0x10AE448ULL; // party_mapname
constexpr uint64_t kModeGlobalVa    = 0x10AE438ULL; // party_gametype

// T5 resolves these two dvars through different globals. Found by following
// the string xrefs in codmp.elf / eboot.bin; map and gametype are not exposed
// on T5, so those fields simply show n/a.
constexpr uint64_t kT5EbootHostVa    = 0x26A47E8ULL;
constexpr uint64_t kT5EbootPlayersVa = 0x26A47E0ULL;
constexpr uint64_t kT5CodmpHostVa    = 0x11000C8ULL;
constexpr uint64_t kT5CodmpPlayersVa = 0x11000C0ULL;

static Info g_info;
static uint64_t g_va[4] = {};
static uint64_t g_mapFallbackVa = 0;
static uint64_t g_modeFallbackVa = 0;
static bool g_vaReady = false;

static void resolveGlobals() {
    if (g_vaReady) return;
    g_vaReady = true;
    if (gm::dvarAt(kEbootHostVa) || gm::dvarAt(kEbootMapVa)) {
        g_va[0] = kEbootHostVa;  g_va[1] = kEbootPlayersVa;
        g_va[2] = kEbootMapVa;   g_va[3] = kEbootModeVa;
        g_mapFallbackVa = kEbootMapFbVa;
        g_modeFallbackVa = kEbootModeFbVa;
    } else if (gm::dvarAt(kHostnameGlobalVa) || gm::dvarAt(kMapGlobalVa)) {
        g_va[0] = kHostnameGlobalVa; g_va[1] = kPlayersGlobalVa;
        g_va[2] = kMapGlobalVa;      g_va[3] = kModeGlobalVa;
    } else if (isT5()) {
        if (gm::dvarAt(kT5EbootHostVa)) {
            g_va[0] = kT5EbootHostVa; g_va[1] = kT5EbootPlayersVa;
        } else if (gm::dvarAt(kT5CodmpHostVa)) {
            g_va[0] = kT5CodmpHostVa; g_va[1] = kT5CodmpPlayersVa;
        }
    }
}

static bool networkTarget() {
    return g_game && (g_game->id == T6_ZM || g_game->id == T6_MP ||
                      isT5() || isIw7());
}

static void readString(uint64_t va, char* dst, size_t cap) {
    dst[0] = '\0';
    if (!va) return;
    uint64_t dvar = gm::dvarAt(va);
    if (!dvar) return;
    uint64_t str = 0;
    if (!gm::read(dvar + 0x28, &str, 8) ||
        str < 0x10000ull || str >= 0x800000000000ull) return;
    char raw[128];
    if (!gm::read(str, raw, sizeof(raw))) return;
    raw[sizeof(raw) - 1] = '\0';
    size_t n = 0;
    for (; n + 1 < cap && raw[n]; ++n)
        dst[n] = (raw[n] >= 32 && raw[n] < 127) ? raw[n] : '?';
    dst[n] = '\0';
}

static void readInt(uint64_t va, int* out) {
    if (!va) return;
    uint64_t dvar = gm::dvarAt(va);
    if (!dvar) return;
    uint32_t v = 0;
    if (gm::read(dvar + 0x28, &v, 4)) *out = (int)v;
}

} // namespace

const Info& get() { return g_info; }

void refresh() {
    g_info.base = getBaseAddress();
    if (!networkTarget()) {
        g_info.valid = false;
        return;
    }
    resolveGlobals();
    readString(g_va[0], g_info.host, sizeof(g_info.host));
    readString(g_va[2], g_info.map, sizeof(g_info.map));
    readString(g_va[3], g_info.mode, sizeof(g_info.mode));
    // party_* is empty before a lobby is created. The engine keeps the live
    // map/gametype in these dvars, so use them as the display fallback.
    if (!g_info.map[0] && g_mapFallbackVa)
        readString(g_mapFallbackVa, g_info.map, sizeof(g_info.map));
    if (!g_info.mode[0] && g_modeFallbackVa)
        readString(g_modeFallbackVa, g_info.mode, sizeof(g_info.mode));
    readInt(g_va[1], &g_info.players);
    // A live match often leaves party_hostname empty; any other field is
    // still useful, so validity is not tied to the host string alone.
    g_info.valid = g_info.host[0] != '\0' || g_info.map[0] != '\0' ||
                   g_info.mode[0] != '\0' || g_info.players > 0;
}


} // namespace session
