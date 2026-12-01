#pragma once

#include <stddef.h>
#include <stdint.h>

// Port of the SPRX "Hud Elem String" / netconst-string injection capabilities.
//
// Self-contained: no edits to main.cpp, definitions.hpp or the project file are
// required beyond calling init()/shutdown() from the host and adding this .cpp
// to the build.
//
// Address overrides live in /data/DeadOps/deadops.ini under [sprx]:
//   set_text        = absolute address of HECmd_SetText
//   hud_elem_base   = absolute address of the hudelem array
//   script_system   = absolute address of the script system global slot
//   ncs_string_table= absolute address of the NCS string-table candidate
//   hudelems        = absolute address of the hudelem pointer/array
//   sv_setconfigstring = absolute address of SV_SetConfigString
//   clear_text_slot = absolute address of the HECmd_ClearAllTextAfterHudElem
//                     function-pointer slot (older games)
// Verified defaults are used for IW7 and the older MP games; everything else is
// config-driven and is simply skipped when no valid address resolves.

namespace sprx_compat
{

// Install the hooks for the detected game. `base` is the game module base.
// Returns true when at least one hook was installed.
bool init(uintptr_t base);

// Detach hooks, stop and join the NCS injector thread, release staged buffers.
// Safe to call more than once and safe to call when init() was never called.
void shutdown();

// GSC Labs DB_ZoneAlloc port: carve a page-aligned buffer near `near` that
// the game can reference with short relocations. Release with zoneRelease.
char* zoneAlloc(size_t n, uint64_t near);
void zoneRelease(char* p, size_t n);

} // namespace sprx_compat
