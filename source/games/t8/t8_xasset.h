#pragma once
#include <cstdint>
#include <cstddef>

// T8 / Black Ops 4 GSC injection via the ScriptParseTree XAsset pool.
// BO4 identifies scripts by a 64-bit name hash (not a string like BO3), and the
// pool/XAsset offsets are version-specific. Offsets are loaded from a config
// file on console so they can be changed without rebuilding.

namespace t8 {

// Load offsets from /data/DeadOps/t8/t8_offsets.ini and resolve the pool.
// Returns true if the pool looks valid.
bool init(uint64_t base);

bool isReady();
void logStatus();

// A configured T8 script: compiled file + target name hash.
struct ConfigScript {
    char name[128];
    char dataPath[512];
    uint64_t nameHash;   // parsed from hex, or 0 = resolve by index
    int index;           // pool index (used when nameHash == 0)
    bool enabled;
};

int reloadConfig();
int getCount();
const ConfigScript* get(int i);

// Inject/unload a configured script by index.
bool apply(int i, char* status, size_t statusCap);
bool unapply(int i);
// True if this configured script is currently injected (queried from live
// state, not the config `enabled` flag which reloadConfig re-parses).
bool isApplied(int i);

void shutdown();

} // namespace t8
