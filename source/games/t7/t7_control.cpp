#include "t7_control.hpp"
#include "../../core/app/headers.hpp"
#include "../../core/app/definitions.hpp"
#include "../../core/app/utilities.hpp"
#include "../../core/app/game_memory.hpp"
#include "../../core/log/log.hpp"

#include <string>

namespace t7_control {
namespace {

// BO3 Cbuf_AddText.
constexpr uint64_t kCbufAddTextRva = 0xEE44C0ULL;

using CbufAddText_t = void (*)(int, const char*);

uint64_t functionAt(uint64_t rva) {
    const uint64_t base = getBaseAddress();
    return base ? base + rva : 0;
}

struct HostDvar { const char* name; int on; int off; };
// ON is the verified host sequence. OFF is the stock BO3 value of each dvar.
// We never read the live dvar: the lookup spins on the game's dvar lock on
// the render thread, and +0x28 is a float/int union, not a string pointer.
// Stock values read live from this exact BO3 build with ps4debug.
constexpr HostDvar kHostDvars[] = {
    {"party_minPlayers",          1, 2},
    {"lobbyDedicatedSearchSkip",  1, 0},
    {"lobbySearchTeamSize",       1, 2147483647},
    {"lobbySearchSkip",           1, 0},
    {"lobbyMergeDedicatedEnabled",0, 0},
    {"lobbyMergeEnabled",         0, 1},
};
bool g_hostApplied = false;

} // namespace

bool available() { return isT7() && getBaseAddress() != 0; }

bool forceHost() {
    const uint64_t cbufAddr = functionAt(kCbufAddTextRva);
    if (!cbufAddr) {
        DO_ERR("t7", "command buffer not resolved");
        return false;
    }
    auto cbuf = reinterpret_cast<CbufAddText_t>(cbufAddr);

    char cmd[512] = {};
    size_t used = 0;
    for (const HostDvar& d : kHostDvars) {
        const int value = g_hostApplied ? d.off : d.on;
        int n = snprintf(cmd + used, sizeof(cmd) - used,
                         "set %s %d\n", d.name, value);
        if (n <= 0 || used + (size_t)n >= sizeof(cmd)) break;
        used += (size_t)n;
    }
    cbuf(0, cmd);
    g_hostApplied = !g_hostApplied;
    DO_INFO("t7", "force host %s (%llu bytes queued)",
            g_hostApplied ? "ON" : "OFF (stock values)",
            (unsigned long long)used);
    return true;
}

bool hostActive() { return g_hostApplied; }

bool forceStart() {
    const uint64_t addr = functionAt(kCbufAddTextRva);
    if (!addr) {
        DO_ERR("t7", "Cbuf_AddText not resolved");
        return false;
    }
    auto cbuf = reinterpret_cast<CbufAddText_t>(addr);
    DO_INFO("t7", "start base=0x%llX cbuf=0x%llX",
            (unsigned long long)getBaseAddress(), (unsigned long long)addr);
    cbuf(0, "lobbyLaunchGame 1 mp_nuketown_x dm\n");
    DO_INFO("t7", "force start queued");
    return true;
}

bool setFov(int value) {
    if (value < 40 || value > 130) return false;
    const uint64_t addr = functionAt(kCbufAddTextRva);
    if (!addr) {
        DO_ERR("t7", "Cbuf_AddText not resolved");
        return false;
    }
    auto cbuf = reinterpret_cast<CbufAddText_t>(addr);
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "set cg_fov %d\n", value);
    cbuf(0, cmd);
    DO_DBG("t7", "fov %d queued", value);
    return true;
}
} // namespace t7_control
