#pragma once

namespace lobby {

// Controls the party player-count dvars so a ZM match is not capped at four.
bool available();
int size();
int target();
void setSize(int n);
void enforce();

} // namespace lobby
