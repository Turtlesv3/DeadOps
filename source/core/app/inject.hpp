#pragma once

// Game-specific injector setup and early teardown, split out of main.cpp.
namespace deadops_inject
{
    // Called after game detection and script-lock init, before menu/overlay.
    void init();

    // Detach injectors that must come down before the in-flight drain.
    void detachEarly();
}
