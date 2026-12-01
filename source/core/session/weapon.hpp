#pragma once

namespace weapon {

// Forces view-kick and weapon-spread dvars to zero while active. The dvar
// pointers are resolved from runtime globals in decompiledcodzm.c, verified
// against the live ZM build; no scanning is involved.
bool available();
bool active();
const char* status();
void requestToggle();
void enforce();

} // namespace weapon
