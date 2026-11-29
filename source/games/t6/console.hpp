#pragma once
#include <stdint.h>

// Console command executor for BO2 (and other Treyarch titles) via Cbuf_AddText.
// Resolved by base+RVA from config (T6 ZM: 0x368880) so it stays multi-game
// safe — other titles simply have no RVA configured and stay disabled.
namespace console {

// Resolve Cbuf_AddText. rva = offset from the game module base. Returns true
// only when the resolved address is a plausible executable pointer.
bool init(uint64_t base, uint64_t rva);
void shutdown();
bool available();

// Execute one console command string (e.g. "set cg_fov 100").
bool exec(const char* cmd);

// ---- IW7 (Infinite Warfare PS4 1.25) ---------------------------------------
// Game command executor: sub_1107B80(int client, const char* cmd) in the IDB.
bool iw7Exec(const char* cmd);
// Set the ui_unlock_loot dvar (the game's own switch for unlocking all loot).
bool iw7UnlockLoot();
// cg_fov dvar: pointer at 0x1FD3FD8, current float at +0x30 in the IDB.
bool iw7GetFov(float* out);
bool iw7SetFov(float value);
// True lock using the same proven address resolution as the slider: returns
// true only when it actually had to change FOV. iw7IsInGame uses the mapname
// dvar (0x3E9A6E8) via the same resolution.
bool iw7EnforceFov(float target);
bool iw7IsInGame();

// Execute every non-empty line of /data/DeadOps/cmd.txt.
// Returns number of commands executed, or -1 if the file is missing.
int runFile();

// Curated BO2 feature list (stat mods / unlocks). Safe to call only while
// available() — features are no-ops otherwise.
int featureCount();
const char* featureName(int i);
// Non-null when i starts a Tools section (SESSION / STATS / UTILITIES / CUSTOM).
const char* featureSection(int i);
bool runFeature(int i);

// Last executor status message.
void lastMessage(char* out, int cap);

} // namespace console
