#pragma once
#include <cstdint>
#include <cstddef>

// T9 / Black Ops Cold War (CUSA15010) GSC injection via the ScriptParseTree
// XAsset pool. Scripts are identified by a 63-bit FNV-1a name hash; the pool is
// version-specific. The compiled menu is selected with `file.data` in
// /data/DeadOps/t9/t9_offsets.ini (falls back to scanning /data/DeadOps/t9/{zm,mp}).
//
// Compiled menus are .gscc files produced by a T9-capable GSC compiler.

namespace t9 {

enum Mode { MODE_ZM = 0, MODE_MP = 1 };

// Load offsets + scripts from /data/DeadOps/t9/t9_offsets.ini and resolve pool.
bool init(uint64_t base);
bool isReady();
void logStatus();

// T9 script name hash: 63-bit FNV-1a (lowercase, '\' -> '/').
// e.g. scripts/zm_common/load.gsc -> 0x5F85E82374C52031.
uint64_t hashString(const char* text);

struct ConfigScript {
    char name[128];
    char dataPath[512];
    uint64_t nameHash;   // 0 = use pool index
    int index;           // pool index (used when nameHash == 0)
    bool enabled;
    Mode mode;
};

int reloadConfig();
int getCount();
const ConfigScript* get(int i);

// Inject/unload a configured script by index.
bool apply(int i, char* status, size_t statusCap);
bool unapply(int i);
// Live injected state (not the config flag).
bool isApplied(int i);

// Called every frame from the pad hook; currently a no-op. The game links the
// redirected buffer itself on the next parsetree build (map load).
void tick();

void shutdown();

} // namespace t9
