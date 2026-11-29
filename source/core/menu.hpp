#pragma once

// Controller-driven script menu for DeadOps. The menu list and selection live
// here; the on-screen ImGui overlay (when enabled) reads this state. The log
// file at /data/DeadOps/log.txt is always kept as a fallback display.

namespace menu {

// Initialises the menu/message mutexes once. MUST be called before any detour
// is installed (the DB hook can reach isPathActive() from a loader thread).
void initLock();

// Stops the pad hook and marks the menu as shutting down. Call before draining
// in-flight hooks; shutdown() then destroys the mutexes once the drain is done.
void beginShutdown();

void init();
void shutdown();

// Scan scripts for the current g_game folder and rebuild the menu list.
void refresh();

// Validation runs automatically, ONE script per render tick, so the pad
// thread never eats a whole batch. One press starts it; the rest is automatic.
void startValidation();
void tickValidation();
void postMessage(const char* text);

// Returns false if the given disk path is in the menu and disabled.
// Returns true if the path is not tracked or is enabled.
bool isPathActive(const char* path);

// T5/T6: if a grouped script's folder structure resolves to the requested
// engine asset path, copy its real disk path into out. The folder name itself
// is irrelevant - the asset path comes from the structure inside it.
bool getGroupOverride(const char* assetName, char* out, int cap);

// ---- Overlay-facing state API -------------------------------------------
struct OverlayItem {
    const char* display; // short name shown on screen
    const char* path;    // full disk path / config target
    bool active;         // injected / enabled
    bool compiled;       // compiled GSC vs source
};

// Number of menu entries (thread-safe snapshot of the current list).
int overlayCount();

// Copy item i into out (display pointer is valid until the next refresh()).
void overlayItem(int i, OverlayItem& out);

// Currently highlighted index (or -1 if empty).
int overlaySelected();

// Move the selection by delta (wraps). Returns the new selection.
int overlayMove(int delta);

// Perform the inject / unload action on the selected item.
void overlayInject();
void overlayUnload();
// Smart toggle: inject if inactive, unload if active.
void overlayToggleActive();

// Refresh the script list (re-scan folder/config).
void overlayRefresh();

// Last user-facing action message (e.g. "Injected name.gsc - OK").
void overlayLastMessage(char* out, int cap);
// Set the status message (used by the overlay's Config tab).
void overlaySetStatus(const char* msg);

// Human-readable status line for the info panel (game label, folder, etc.).
void overlayStatus(char* out, int cap);

} // namespace menu
