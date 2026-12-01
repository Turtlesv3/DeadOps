#pragma once

namespace weapon {

// Forces view-kick and weapon-spread dvars to zero while active. The dvar
// pointers are resolved from verified runtime globals
// against the live ZM build; no scanning is involved.
bool available();
bool active();
const char* status();
void requestToggle();
void enforce();
// Zero the live client kick fields at firing cadence. The game rewrites them
// on every shot, so the once-a-second dvar pass alone leaves residual kick.
void tickKick();

} // namespace weapon
