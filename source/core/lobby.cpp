#include "lobby.hpp"
#include "definitions.hpp"
#include "headers.hpp"
#include "../platform/goldhen.h"
#include "../games/t6/console.hpp"
#include "config.hpp"
#include "game_memory.hpp"

namespace lobby {
namespace {

// decompiledcodzm.c dvar-pointer globals (runtime = base + VA).
constexpr uint64_t kGlobals[] = {
    0x10AE2D8ULL, // party_maxplayers (1..19)
    0x10AE2F0ULL, // party_maxplayers_partylobby (1..18)
    0x10AE2F8ULL, // party_maxplayers_privatematch (1..18)
    0x10AE330ULL, // party_maxplayers_playermatch (1..18)
    0x242F380ULL, // com_maxclients (server-side client cap, 1..18)
};
constexpr int kCount = (int)(sizeof(kGlobals) / sizeof(kGlobals[0]));
static int g_target = 8;

static int clampSize(int n) { return n < 1 ? 1 : (n > 18 ? 18 : n); }

} // namespace

bool available() {
    int found = 0;
    for (uint64_t va : kGlobals) if (gm::dvarAt(va)) ++found;
    return found == kCount;
}

int size() {
    uint64_t dvar = gm::dvarAt(kGlobals[0]);
    int v = 0;
    if (dvar && gm::read(dvar + 0x28, &v, 4)) return clampSize(v);
    return g_target;
}

int target() { return g_target; }

void enforce() {
    for (uint64_t va : kGlobals) {
        uint64_t dvar = gm::dvarAt(va);
        if (!dvar) continue;
        uint32_t cur = 0;
        if (gm::read(dvar + 0x28, &cur, 4) && (int)cur != g_target) {
            uint32_t want = (uint32_t)g_target;
            gm::write(dvar + 0x28, &want, 4);
        }
    }
}

void setSize(int n) {
    g_target = clampSize(n);
    enforce();
    // Grief is the ZM mode built for 8 players; classic is capped at 4.
    // Switch the gametype with the size so the session is built correctly.
    if (console::available() && g_game && g_game->id == T6_ZM) {
        // Classic normally caps at four; grief is the eight-player mode.
        // Override: keep zclassic above four when the config opts in.
        bool keepClassic = config::boolean("overlay", "lobby_keep_classic", false);
        if (keepClassic) console::exec("set g_gametype zclassic\n");
        else console::exec(g_target > 4 ? "set g_gametype zgrief\n" : "set g_gametype zclassic\n");
    }
}

} // namespace lobby
