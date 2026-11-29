#include "t7_control.hpp"
#include "definitions.hpp"
#include "utilities.hpp"
#include "game_memory.hpp"
#include "log.hpp"

namespace t7_control {
namespace {

// AIO-PRX bo3_init.cpp: cbuf_addtext 0xEE44C0, dvar_setstring 0xFBC5A0.
constexpr uint64_t kCbufAddTextRva = 0xEE44C0ULL;
constexpr uint64_t kDvarSetStringRva = 0xFBC5A0ULL;

using CbufAddText_t = void (*)(int, const char*);
using DvarSetString_t = void (*)(const char*, const char*, int, int, bool);

uint64_t functionAt(uint64_t rva) {
    const uint64_t base = getBaseAddress();
    return base ? base + rva : 0;
}

} // namespace

bool available() { return isT7() && getBaseAddress() != 0; }

bool forceHost() {
    const uint64_t addr = functionAt(kDvarSetStringRva);
    if (!addr) {
        DO_ERR("t7", "dvar setter not resolved");
        return false;
    }
    auto set = reinterpret_cast<DvarSetString_t>(addr);
    // Same six dvars, same order and values as AIO-PRX / T7 CMD_HOSTDVARS.
    set("party_minPlayers", "1", 0, 0, true);
    set("lobbyDedicatedSearchSkip", "1", 0, 0, true);
    set("lobbySearchTeamSize", "1", 0, 0, true);
    set("lobbySearchSkip", "1", 0, 0, true);
    set("lobbyMergeDedicatedEnabled", "0", 0, 0, true);
    set("lobbyMergeEnabled", "0", 0, 0, true);
    DO_INFO("t7", "force host dvars applied");
    return true;
}

bool forceStart() {
    const uint64_t addr = functionAt(kCbufAddTextRva);
    if (!addr) {
        DO_ERR("t7", "Cbuf_AddText not resolved");
        return false;
    }
    auto cbuf = reinterpret_cast<CbufAddText_t>(addr);
    cbuf(0, "lobbyLaunchGame 1 mp_nuketown_x dm\n");
    DO_INFO("t7", "force start queued");
    return true;
}

} // namespace t7_control
