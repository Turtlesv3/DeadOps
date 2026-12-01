#pragma once

#include <cstdint>

// BO3 (T7) session controls: host-mode dvars, launch, FOV, through Cbuf.
namespace t7_control {

bool available();

// Toggle the host-mode dvars through the game's command buffer.
bool forceHost();
bool hostActive();

// Queue "lobbyLaunchGame" through the game's command buffer.
bool forceStart();

// Set cg_fov through the game's command buffer (dvar names are hashed in BO3).
bool setFov(int value);

} // namespace t7_control
