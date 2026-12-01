#pragma once

#include <cstdint>
#include <cstddef>

// T7/BO3 injection via the single ScriptParseTree slot at 0x547EEF0.
// Overwrites the slot's buffer pointer/length via privileged proc_rw — no
// detours, no code patches, no allocation-ownership issues.

namespace t7_spt {

bool init(uintptr_t base, size_t size);
void shutdown();

// Returns true if the BO3 ScriptParseTree pool pattern is present in the module.
// Used for reliable T7 detection without relying on param.sfo access.
bool detect(uintptr_t base, size_t size);

bool isReady();

// Staged script consumed only by the T7 asset hook.
bool stagedBuffer(const void** data, size_t* len);

// The asset hook calls this when the engine asks for the target script.
// Before that happens the script has not been parsed, so a direct slot write
// is safe (the reference injector's lobby path).
void noteAssetRequest();
bool assetRequested();

// Safely retire a buffer handed to the engine by the asset hook.
void retireAssetBuffer(char* p);

// Called every frame from the pad hook: silently re-resolves the slot until
// the game has populated it, so no startup "not populated" warning is needed.
void tick();

// Log the current slot state (for diagnostics).
void logSlotStatus();

// Menu source folder / game mode (all modes share the single injection slot).
enum T7Mode { T7_MODE_MP = 0, T7_MODE_SP = 1, T7_MODE_ZM = 2, T7_MODE_OTHER = 3 };

// A configured menu (folder-scanned .gscbin, or an inject.conf entry).
struct ConfigMenu {
    char name[256];      // display name (name= field or filename)
    char target[512];    // in-game asset to replace
    char dataPath[512];  // compiled .gsc/.gscc on disk
    bool enabled;        // inject this menu (default true)
    T7Mode mode;         // which folder / game mode this menu belongs to
};

// Parse inject.conf from all T7 folders into the menu list (does not inject).
int reloadConfig();

// Number of configured menus and accessors.
int getMenuCount();
const ConfigMenu* getMenu(int index);

// Apply / un-apply a single configured menu by index.
bool applyMenu(int index, char* out_status, size_t status_cap);
bool unapplyMenu(int index);
// True if this configured menu is currently injected (from live slot state,
// not the config `enabled` flag which reloadConfig re-parses).
bool isApplied(int index);

// Swap the SPT entry for asset_name to point at new script data.
bool inject(const char* asset_name, void* original_entry, const void* data, size_t data_size);

// Locate an SPT entry by name and swap its buffer from a disk file.
// Returns true on success. `out_status` optionally receives a short reason.
// Pass force=true to re-inject even if this exact file is already applied.
bool injectFromFile(const char* asset_name, const char* disk_path, bool force,
                    char* out_status, size_t status_cap);

// Restore the original buffer/size for an asset.
bool restore(const char* asset_name);

} // namespace t7_spt
