#pragma once
#include <stdint.h>

// Runtime DLC unlock for backported FPKG games.
//
// Mirrors idlesauce/ps4-eboot-dlc-patcher's dlcldr.prx: instead of patching the
// eboot's import stubs, we detour the exported functions of libSceAppContent and
// libSceNpEntitlementAccess at runtime so the game believes the Season Pass (and
// any other queried add-cont) is owned and installed. The DLC map data is already
// baked into the AIO base package; these are license-only (PS4AL) unlocks.
namespace dlcunlock {

// Resolve the system libraries, install detours. Returns true if at least the
// core entitlement functions were hooked. Safe to call twice (idempotent).
bool init();

// Remove all detours.
void shutdown();

// True if any entitlement hook is currently installed.
bool active();

} // namespace dlcunlock
