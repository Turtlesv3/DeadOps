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

// True between a successful init() and shutdown().
bool isReady();

// allocate a 16-byte-aligned buffer near `near` inside a range reachable by
// the game's zone pointers (RVA-style short relocations). This is the port of
// the SPRX DB_ZoneAlloc helper and is exported for use by a DB hook.
char* zoneAlloc(size_t n, uint64_t near);

// (Re-)run the HECmd_SetText code analysis that recovers hudelem stride,
// vtable slot and script-system pointer. Uses the set_text address resolved by
// init() unless an explicit address is passed.
bool resolveTextPatch(uintptr_t setText = 0);

} // namespace sprx_compat
