#pragma once
#include <stdint.h>

// Direct-write FOV control for T6 (BO2 1.11 via GoldHEN proc_rw).
// The cg_fov dvar holds its float value at dvar_ptr+0x28 and its type (2=float)
// at dvar_ptr+0x1C. The dvar pointer is stored in a global in the game's RW
// segment; if that global moves between builds, we fall back to scanning the
// dvar pool for a dvar named "cg_fov".

namespace fov {

// Initialize with the game's base address. Verifies the cg_fov dvar slot.
// Returns true if a writable dvar was located.
bool init(uint64_t gameBase);

// Read the current FOV value from the game (returns default 80 on failure).
float get();

// Store the desired FOV from config and apply it as soon as cg_fov resolves.
// Call at overlay init regardless of availability; retries apply it later.
void configure(float value, bool lockFov);

// Write an FOV value to the game (clamped to 40-130). Returns true on success.
void shutdown();

bool set(float value);

// Lock FOV to a value: from now on enforce() re-applies it every frame so no
// other menu / GSC script can change cg_fov.
void lock(float value);
// Re-apply the locked value (call every frame). No-op if not locked.
void enforce();
// True if an FOV value is currently being enforced.
bool isLocked();
// Release the lock (game controls FOV again).
void unlock();

// True if a valid cg_fov dvar was located.
bool available();
// Call periodically during startup to find dvars registered late.
void retry();

} // namespace fov
