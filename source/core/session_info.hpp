#pragma once

#include <stdint.h>

namespace session {

// Cached view of live lobby dvars. Values come from fixed dvar-pointer globals,
// never from a memory scan, so refreshing cannot stall or fault the render thread.
struct Info {
    bool valid = false;
    char host[64] = {};
    char map[64] = {};
    char mode[64] = {};
    int players = 0;
    uint64_t base = 0;
};

const Info& get();
void refresh();

// Pointer to the live party_hostname string, used by the lobby info panel.
uint64_t hostNamePointer();

} // namespace session
