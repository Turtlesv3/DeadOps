#pragma once

// Shared state and hooks used by the config/theme implementation.
#include "../render/overlay.hpp"
#include "../render/gui_fonts.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>

namespace overlay {

extern OverlayConfig g_cfg;
extern std::atomic<bool> g_wantVisible;
extern bool g_posDirty;
extern bool g_sizeDirty;
extern int g_lockFovTarget;
extern std::atomic<uint32_t> g_padBindButtons;
extern std::atomic<uint8_t> g_padBindTouches;
extern std::atomic<bool> g_padAllowAnalog;
extern bool g_fovFromConfig;
extern std::mutex g_uiStateLock;
extern std::atomic<bool> g_configDirty;
bool configIsDirty();

enum {
    CFG_FONT = 0, CFG_FONTFACE, CFG_POSX, CFG_POSY, CFG_WIDTH, CFG_HEIGHT,
    CFG_OPACITY, CFG_REPEAT_DELAY, CFG_REPEAT_RATE,
    CFG_FOV, CFG_FOVLOCK, CFG_ANALOG, CFG_RESERVED, CFG_CBUFRVA, CFG_T7DELAY,
    CFG_OPENBIND, CFG_ENABLED, CFG_INFOOVERLAY, CFG_RESET,
    CFG_GUI_HEADER, CFG_GUI_OPTION, CFG_GUI_PADDING, CFG_GUI_SCROLL,
    CFG_GUI_FONTBODY, CFG_GUI_WIDTH, CFG_COUNT
};

// Implemented in overlay.cpp; config changes drive these live.
void applyFontSelection();
void applyLiveTheme(float opacity);
void publishPadConfig();
OpenBind parseOpenBind(const char* s);

} // namespace overlay
