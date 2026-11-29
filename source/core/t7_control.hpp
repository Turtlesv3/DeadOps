#pragma once

// BO3 (T7) session controls ported from the verified AIO-PRX implementation.
namespace t7_control {

bool available();

// Set the host-mode dvars through the game's own dvar setter.
bool forceHost();

// Queue "lobbyLaunchGame" through the game's command buffer.
bool forceStart();

} // namespace t7_control
