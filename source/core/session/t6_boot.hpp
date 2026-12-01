#pragma once

#include <cstdint>

// Boots straight into the configured BO2 mode by intercepting eboot's
// mode-select callback. default_mode: 0 = SP menu, 1 = Zombies, 2 = MP.
namespace t6_boot {

bool install(uint64_t moduleBase);
void shutdown();

} // namespace t6_boot
