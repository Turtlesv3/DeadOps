#include "lobby.hpp"
#include "../app/definitions.hpp"
#include "../app/headers.hpp"
#include "../../platform/goldhen.h"
#include "../../games/t6/console.hpp"
#include "../config/config.hpp"
#include "../app/game_memory.hpp"

namespace lobby {
namespace {

// Dvar-pointer globals (runtime = base + VA).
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
    // Only the party player-count dvars. Gametype is owned by the menu's
    // map/gametype controls and must not be changed here.
    g_target = clampSize(n);
    enforce();
}

} // namespace lobby
