#pragma once

#include <cstdint>
#include <cstddef>

// Infinite Warfare 1.25 GSC injection for Zombies and Multiplayer. The asset
// lookup at 0x11819AC is intercepted and a fake header is returned with our
// bytecode. Precaches are detected by their tiny 16/8/3 stub signature.

namespace iw7 {

// Injection mode: Zombies and Multiplayer use different block/staging addresses.
enum IW7Mode { MODE_ZM = 0, MODE_MP = 1 };

struct ConfigScript {
    char name[256];
    char target[512];    // in-game script name (informational; hash used at runtime)
    uint32_t hash;       // 0 = resolve by discover()/string later
    char dataPath[512];
    bool enabled;
    int mode;            // IW7Mode - which precache family to inject into
};

// Script name hash:
//   h = 0x30; for each char of lowercase(name) with '\' -> '/': h = h*31 + c
//   bucket index = h % 0x19C00
uint32_t hashString(const char* name);

bool init(uintptr_t base, size_t size);
void shutdown();
bool detect(uintptr_t base, size_t size);
bool isReady();

// Scan the script zone for SPT-like entries and log each candidate
// (address, hash, name, buffer, length) to /data/DeadOps/log.txt.
int discover();

// Config: /data/DeadOps/iw7/iw7_offsets.ini and inject.conf.
int reloadConfig();
int getCount();
const ConfigScript* get(int index);
void logStatus();

// Re-apply the injected asset fields (called every frame from the pad hook).
void reapplyAsset();
bool apply(int index, char* out_status, size_t cap);
bool unapply(int index);
// True if this config script is currently injected (by hash), so the menu can
// show real state without relying on a UI flag that goes stale on refresh.
bool isApplied(int index);

// Force the game's item-unlock checks (sub_89D010 / sub_89ED00) to return true.
// This is a runtime return-value patch like the PC mod's cg_unlockall_items;
// it unlocks weapons, variants, attachments and camos without writing stats.
void applyUnlockAllItems(bool enable);
bool unlockAllItemsActive();
// Apply FOV from the saved ini value once at map load (raw write + dvar set).
void applyFovFromConfig(int value);
// Read the live cg_fov value; true lock that snaps back to target when drifted.
bool getCurrentFov(float* out);
bool enforceFov(int target);
void setDesiredFov(int v);
// Menu-independent in-game detection via the "mapname" dvar. Returns true when
// a real map (cp_*/mp_*) is loaded; false in the frontend/pregame.
bool isInGame();
// True once a ZM/MP precache has been substituted this session (a map is loaded).
bool isMapLoaded();
// Apply the configured FOV directly to the live dvar (call only when in-game).
void applyFovNow(int value);

// Low-level: swap the buffer/length fields of the SPT entry whose name hash
// matches `hash`. Preserves the CRC word at buffer+8 like T7 does.
bool injectByHash(uint32_t hash, const void* data, size_t data_size);
bool restoreByHash(uint32_t hash);

} // namespace iw7
