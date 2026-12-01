#pragma once

// BO2 lobby start override, one-shot: arm() forces the party-ready gate true
// and drops the start preconditions, release() puts the gate back. No tick,
// no timer, no lingering patch.

namespace t6_start {

bool supported();
bool arm();
void release();
void shutdown();

} // namespace t6_start
