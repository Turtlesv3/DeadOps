#pragma once

#include <stdint.h>

// ImGui-based on-screen menu for DeadOps, built on liborbisrender.
// Renders the ImGuiMMenu window (Scripts / Session / Tools / Config) via a flip hook
// in T6 MP/ZM/SP and T7. While visible, the overlay owns controller input.

struct ImFont;

namespace overlay {

// A bind = required digital buttons (all pressed) + required touch-point count
// (0 = don't care). Supports combos like "two fingers on the touch pad"
// (touches=2) or "one finger + L1" (touches=1, buttons=L1).
struct OpenBind {
    uint32_t buttons;
    uint8_t touches;
};

// Overlay configuration, read from /data/DeadOps/deadops.ini.
struct OverlayConfig {
    bool enabled;
    float posX, posY;
    float width, height;    // window size
    float fontSize;
    int fontFace;           // index into preloaded fonts (1 = embedded Metrophobic)
    float opacity;          // window transparency 0.2 - 1.0
    int repeatDelayMs;      // hold-to-repeat initial delay
    int repeatRateMs;       // hold-to-repeat interval
    int fov;                // desired field of view (40-130), applied to cg_fov
    bool fovLock;           // keep our FOV even if other menus change it
    int t7DelayMs;
    int t9DelayMs;          // wait before attempting T9 renderer hooks (ms)
    bool t9Render;          // opt-in: attempt the ImGui renderer on T9 (for RE)
    OpenBind openBind;      // combo that opens the menu from gameplay
    bool allowAnalog;       // pass analog sticks/triggers to the game while menu is open
    bool modernMenu;        // use the tabbed ImGui layout
    bool infoOverlay;       // persistent lobby info panel
    uint64_t cbufRva;       // Cbuf_AddText offset from module base (T6 ZM: 0x368880)
};

// Default values for a fresh config.
OverlayConfig overlayDefaultConfig();

OverlayConfig overlayLoadConfig();

// Called from module_start after menu::init().
void init(const OverlayConfig& cfg);
void shutdown();

bool isActive();
bool isVisible();
void toggle();
// Combo that opens the menu while it is hidden (from gameplay).
OpenBind getOpenBind();
// Pad-thread snapshot, published under g_uiStateLock.
void publishPadConfig();
// True if the given pad state satisfies the open bind (all buttons + touches).
bool isOpenBindPressed(uint32_t buttons, int touchNum);

// Font face accessor for the ImGui menu (index into loaded fonts).
ImFont* primaryFont(); // ImGuiMMenu's base face; used for every overlay window
ImFont* fontAt(int index);
int currentFontFace();
// Whether analog stick/trigger input should pass through while the menu is open.
bool allowAnalogInput();
// Render a bind as a readable string e.g. "T2+L1".
void bindToString(const OpenBind& b, char* out, int cap);

// ---- Input (called by the pad hook while the overlay is visible) --------
// buttons: current pad buttons; prev: previous frame's buttons.
void handlePadInput(uint32_t buttons, uint32_t prev, int touchNum);

// ---- Config UI model (used by the Config tab) ---------------------------
// Number of adjustable options.
int configOptionCount();
// Index of the RESET row (no left/right affordance).
// e.g. "Font size", "Window X", "T7 delay", "Enabled".
void configOptionName(int i, char* out, int cap);
// Current value as a string, e.g. "20" / "8000 ms" / "ON".
void configOptionValue(int i, char* out, int cap);
// Slider metadata for a numeric config row. Returns false for enums/toggles.
// Call with g_uiStateLock held (the menu draw path already holds it).
struct ConfigSlider { float value, min, max, step; int decimals; };
bool configOptionSliderUnlocked(int i, ConfigSlider* out);
// Set a numeric config row directly (used by the on-screen keyboard).
void configOptionSetValueUnlocked(int i, float value);
// Reset without taking g_uiStateLock (render-thread menu path).
void configResetUnlocked();

// True for the boolean config rows; the pointer is render-thread owned.
bool* configOptionTogglePtr(int i);
// Persist a boolean config row (does not save the file itself).
void configOptionToggleSet(int i, bool on);

// Adjust option i by delta (-1 / +1). Applies live where possible.
void configOptionAdjust(int i, int delta);
// Same operation without taking g_uiStateLock; for callers already holding it.
void configOptionAdjustUnlocked(int i, int delta);

// Persist current config to /data/DeadOps/deadops.ini. Returns true on success.
bool saveConfig();

} // namespace overlay
