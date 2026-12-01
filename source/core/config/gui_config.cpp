#include "gui_config.hpp"
#include "../render/overlay.hpp"
#include "config.hpp"
#include "../app/menu.hpp"
#include "../ui/menu.hpp"
#include "../ui/options.hpp"
#include "fov.hpp"
#include "../../games/t7/t7_control.hpp"
#include "../app/utilities.hpp"
#include "console.hpp"
#include "../log/log.hpp"
#include "../app/offsets.hpp"

#include <liborbisrender.h>

#include <atomic>
#include <cmath>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define OVL_LOG(fmt, ...) DO_INFO("overlay", fmt, ##__VA_ARGS__)
#define OVL_WARN(fmt, ...) DO_WARN("overlay", fmt, ##__VA_ARGS__)
#define OVL_ERR(fmt, ...) DO_ERR("overlay", fmt, ##__VA_ARGS__)

namespace overlay {
OverlayConfig g_cfg;
std::atomic<bool> g_configDirty{false};
bool configIsDirty() { return g_configDirty.load(std::memory_order_acquire); }
}

namespace overlay {

int configOptionCount() { return CFG_COUNT; }

void configOptionName(int i, char* out, int cap) {
    static const char* names[CFG_COUNT] = {
        "Font size", "Font face", "Window X", "Window Y", "Width", "Height",
        "Opacity", "Repeat delay", "Repeat rate",
        "Field of view", "FOV lock", "Analog sticks", "Reserved", "Cbuf RVA", "T7 delay (ms)", "Open bind", "Overlay enabled", "Info overlay", "Reset to defaults",
        "GUI header", "GUI row height", "GUI padding", "GUI scroll",
        "GUI body font", "GUI width"
    };
    snprintf(out, cap, "%s", (i >= 0 && i < CFG_COUNT) ? names[i] : "?");
}

void configOptionValue(int i, char* out, int cap) {
    switch (i) {
        case CFG_FONT:    snprintf(out, cap, "%.0f", g_cfg.fontSize); break;
        case CFG_FONTFACE: snprintf(out, cap, "%s", "Base"); break;
        case CFG_POSX:    snprintf(out, cap, "%.0f", g_cfg.posX); break;
        case CFG_POSY:    snprintf(out, cap, "%.0f", g_cfg.posY); break;
        case CFG_WIDTH:   snprintf(out, cap, "%.0f", g_cfg.width); break;
        case CFG_HEIGHT:  snprintf(out, cap, "%.0f", g_cfg.height); break;
        case CFG_OPACITY: snprintf(out, cap, "%.2f", g_cfg.opacity); break;
        case CFG_REPEAT_DELAY: snprintf(out, cap, "%d", g_cfg.repeatDelayMs); break;
        case CFG_REPEAT_RATE:  snprintf(out, cap, "%d", g_cfg.repeatRateMs); break;
        case CFG_FOV: {
            if (isIw7()) {
                float f = 0.0f;
                bool ok = console::iw7GetFov(&f);
                int v = ok ? (int)f : g_cfg.fov;
                snprintf(out, cap, "%d%s", v, ok ? "" : " (n/a)");
            } else {
                int v = fov::available() ? (int)fov::get() : g_cfg.fov;
                snprintf(out, cap, "%d%s", v, fov::available() ? "" : " (n/a)");
            }
            break;
        }
        case CFG_FOVLOCK: snprintf(out, cap, "%s", g_cfg.fovLock ? "ON" : "OFF"); break;
        case CFG_ANALOG:  snprintf(out, cap, "%s", g_cfg.allowAnalog ? "ON" : "OFF"); break;
        case CFG_CBUFRVA: snprintf(out, cap, "0x%llX", (unsigned long long)g_cfg.cbufRva); break;
        case CFG_T7DELAY: snprintf(out, cap, "%d", g_cfg.t7DelayMs); break;
        case CFG_OPENBIND: bindToString(g_cfg.openBind, out, cap); break;
        case CFG_ENABLED: snprintf(out, cap, "%s", g_cfg.enabled ? "ON" : "OFF"); break;
case CFG_INFOOVERLAY: snprintf(out, cap, "%s", g_cfg.infoOverlay ? "ON" : "OFF"); break;
        case CFG_RESET:   snprintf(out, cap, "(CROSS)"); break;
        case CFG_GUI_HEADER:   snprintf(out, cap, "%.3f", deadops_ui::g_guiStyle.headerSize); break;
        case CFG_GUI_OPTION:   snprintf(out, cap, "%.3f", deadops_ui::g_guiStyle.optionSize); break;
        case CFG_GUI_PADDING:  snprintf(out, cap, "%.2f", deadops_ui::g_guiStyle.padding); break;
        case CFG_GUI_SCROLL:   snprintf(out, cap, "%.1f", deadops_ui::g_guiStyle.scrollSpeed); break;
        case CFG_GUI_FONTBODY: snprintf(out, cap, "%.2f", deadops_ui::g_guiStyle.fontBody); break;
        case CFG_GUI_WIDTH:    snprintf(out, cap, "%.3f", deadops_ui::g_guiStyle.width); break;
        default:          snprintf(out, cap, ""); break;
    }
}

void applyLiveTheme(float opacity) {
    deadops_ui::g_uiOpacity = std::clamp(opacity, 0.2f, 1.0f);
}
static void loadGuiStyle();
static void loadGuiPalette();
static void saveGuiPalette();

bool configOptionSliderUnlocked(int i, ConfigSlider* out) {
    if (!out) return false;
    ConfigSlider s{};
    switch (i) {
        case CFG_FONT:         s = { g_cfg.fontSize,    12.0f,  40.0f,   1.0f, 0 }; break;
        case CFG_POSX:         s = { g_cfg.posX,         0.0f, 1800.0f,  20.0f, 0 }; break;
        case CFG_POSY:         s = { g_cfg.posY,         0.0f,  900.0f,  20.0f, 0 }; break;
        case CFG_WIDTH:        s = { g_cfg.width,      420.0f, 1600.0f,  20.0f, 0 }; break;
        case CFG_HEIGHT:       s = { g_cfg.height,     380.0f, 1200.0f,  20.0f, 0 }; break;
        case CFG_OPACITY:      s = { g_cfg.opacity,      0.2f,   1.0f,   0.05f, 2 }; break;
        case CFG_REPEAT_DELAY: s = { (float)g_cfg.repeatDelayMs, 50.0f, 1000.0f, 50.0f, 0 }; break;
        case CFG_REPEAT_RATE:  s = { (float)g_cfg.repeatRateMs,  20.0f,  400.0f, 10.0f, 0 }; break;
        case CFG_FOV: {
            int v = g_cfg.fov;
            if (isIw7()) { float f = 0.0f; if (console::iw7GetFov(&f)) v = (int)f; }
            else if (fov::available()) v = (int)fov::get();
            s = { (float)v, 40.0f, 130.0f, 2.0f, 0 };
            break;
        }
        case CFG_T7DELAY:      s = { (float)g_cfg.t7DelayMs, 0.0f, 30000.0f, 1000.0f, 0 }; break;
        case CFG_GUI_HEADER:   s = { deadops_ui::g_guiStyle.headerSize,  0.01f, 0.30f, 0.005f, 3 }; break;
        case CFG_GUI_OPTION:   s = { deadops_ui::g_guiStyle.optionSize,  0.01f, 0.20f, 0.005f, 3 }; break;
        case CFG_GUI_PADDING:  s = { deadops_ui::g_guiStyle.padding,     1.0f, 10.0f,  0.1f,  1 }; break;
        case CFG_GUI_SCROLL:   s = { deadops_ui::g_guiStyle.scrollSpeed, 1.0f, 60.0f,  1.0f,  0 }; break;
        case CFG_GUI_FONTBODY: s = { deadops_ui::g_guiStyle.fontBody,   0.10f, 2.0f,   0.02f, 2 }; break;
        case CFG_GUI_WIDTH:    s = { deadops_ui::g_guiStyle.width,      0.10f, 0.90f,  0.01f, 2 }; break;
        default: return false;
    }
    s.value = std::clamp(s.value, s.min, s.max);
    *out = s;
    return true;
}

void configOptionAdjustUnlocked(int i, int d) {
    switch (i) {
        case CFG_FONT:
            g_cfg.fontSize += d * 1.0f;
            if (g_cfg.fontSize < 12) g_cfg.fontSize = 12;
            if (g_cfg.fontSize > 40) g_cfg.fontSize = 40;
            applyFontSelection(); // live
            break;
        case CFG_FONTFACE:
            break; // one base face; kept only for ini compatibility
        case CFG_POSX:
            g_cfg.posX += d * 20.0f;
            if (g_cfg.posX < 0) g_cfg.posX = 0;
            if (g_cfg.posX > 1800) g_cfg.posX = 1800;
            g_posDirty = true;
            break;
        case CFG_POSY:
            g_cfg.posY += d * 20.0f;
            if (g_cfg.posY < 0) g_cfg.posY = 0;
            if (g_cfg.posY > 900) g_cfg.posY = 900;
            g_posDirty = true;
            break;
        case CFG_WIDTH:
            g_cfg.width += d * 20.0f;
            if (g_cfg.width < 420) g_cfg.width = 420;
            if (g_cfg.width > 1600) g_cfg.width = 1600;
            g_sizeDirty = true;
            break;
        case CFG_HEIGHT:
            g_cfg.height += d * 20.0f;
            if (g_cfg.height < 380) g_cfg.height = 380; // keep content visible
            if (g_cfg.height > 1200) g_cfg.height = 1200;
            g_sizeDirty = true;
            break;
        case CFG_OPACITY:
            g_cfg.opacity += d * 0.05f;
            if (g_cfg.opacity < 0.2f) g_cfg.opacity = 0.2f;
            if (g_cfg.opacity > 1.0f) g_cfg.opacity = 1.0f;
            break;
        case CFG_REPEAT_DELAY:
            g_cfg.repeatDelayMs += d * 50;
            if (g_cfg.repeatDelayMs < 50) g_cfg.repeatDelayMs = 50;
            if (g_cfg.repeatDelayMs > 1000) g_cfg.repeatDelayMs = 1000;
            deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f;
            break;
        case CFG_REPEAT_RATE:
            g_cfg.repeatRateMs += d * 10;
            if (g_cfg.repeatRateMs < 20) g_cfg.repeatRateMs = 20;
            if (g_cfg.repeatRateMs > 400) g_cfg.repeatRateMs = 400;
            deadops_ui::g_repeatInterval = g_cfg.repeatRateMs / 1000.0f;
            break;
        case CFG_FOV: {
            int v = g_cfg.fov;
            if (isIw7()) {
                float f = 0.0f;
                if (console::iw7GetFov(&f)) v = (int)f;
            } else if (fov::available()) {
                v = (int)fov::get();
            }
            v += d * 2; // step 2 degrees
            if (v < 40) v = 40;
            if (v > 130) v = 130;
            g_cfg.fov = v;
            // Keep the lock target in sync so the slider actually moves the
            // FOV even while the lock is on (otherwise the lock snaps back).
            g_lockFovTarget = v;
            if (isIw7()) console::iw7SetFov((float)v);
            else if (isT7()) t7_control::setFov(v);
            else fov::configure((float)v, g_cfg.fovLock);
            break;
        }
        case CFG_FOVLOCK:
            g_cfg.fovLock = !g_cfg.fovLock;
            if (g_cfg.fovLock) {
                // Lock onto whatever FOV is currently configured (e.g. a value
                // set while the lock was off) rather than a stale init value.
                g_lockFovTarget = g_cfg.fov;
                fov::lock((float)g_cfg.fov);
            } else fov::unlock();
            break;
        case CFG_ANALOG:
            g_cfg.allowAnalog = !g_cfg.allowAnalog;
            publishPadConfig();
            break;
        case CFG_CBUFRVA: {
            // Cycle verified Cbuf_AddText RVAs; 0 disables. Save + restart to apply.
            static const uint64_t presets[] = { 0, offsets::T6_CBUF_ADDTEXT_RVA,
                offsets::T6_CBUF_MP_RVA, offsets::T6_CBUF_SP_RVA, offsets::T6_CBUF_ALT_RVA };
            const int np = (int)(sizeof(presets) / sizeof(presets[0]));
            int idx = 0;
            for (int i = 0; i < np; ++i) if (presets[i] == g_cfg.cbufRva) { idx = i; break; }
            idx = (idx + (d > 0 ? 1 : -1) + np) % np;
            g_cfg.cbufRva = presets[idx];
            break;
        }
        case CFG_T7DELAY:
            g_cfg.t7DelayMs += d * 1000;
            if (g_cfg.t7DelayMs < 0) g_cfg.t7DelayMs = 0;
            if (g_cfg.t7DelayMs > 30000) g_cfg.t7DelayMs = 30000;
            break;
        case CFG_OPENBIND: {
            // Cycle through practical binds including touchpad gestures.
            static const OpenBind binds[] = {
                {0x400 | 0x1000, 0}, // L1 + TRIANGLE
                {0x100 | 0x40,   0}, // L2 + DOWN
                {0x800 | 0x1000, 0}, // R1 + TRIANGLE
                {0x400 | 0x2000, 0}, // L1 + CIRCLE
                {0,              2}, // T2 - two fingers on touch pad
                {0x400,          1}, // T1 + L1
                {0x100000,       0}, // TOUCHPAD click
                {0,              1}, // T1 - one finger on touch pad
            };
            const int nb = (int)(sizeof(binds) / sizeof(binds[0]));
            int idx = 0;
            for (int i = 0; i < nb; ++i) {
                if (binds[i].buttons == g_cfg.openBind.buttons &&
                    binds[i].touches == g_cfg.openBind.touches) { idx = i; break; }
            }
            idx = (idx + (d > 0 ? 1 : -1) + nb) % nb;
            g_cfg.openBind = binds[idx];
            publishPadConfig();
            break;
        }
        case CFG_INFOOVERLAY:
            g_cfg.infoOverlay = !g_cfg.infoOverlay;
            break;
        case CFG_ENABLED:
            g_cfg.enabled = !g_cfg.enabled;
            g_wantVisible = g_cfg.enabled;
            break;
        case CFG_RESET:
            fov::unlock();
            {
                std::memcpy(deadops_ui::g_guiStyle.palette, deadops_ui::kColorDefaults, sizeof(deadops_ui::kColorDefaults));
                std::memset(deadops_ui::g_colorEdited, 0, sizeof(deadops_ui::g_colorEdited));
            }
            g_cfg = overlayDefaultConfig();
            g_lockFovTarget = g_cfg.fov;
            g_wantVisible = g_cfg.enabled;
            g_fovFromConfig = false;
            applyFontSelection();
            config::set("gui", "arrow", "arrow");
            config::set("gui", "toggle", "toggle");
            config::set("gui", "updown", "updown");
            loadGuiStyle();
            deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f;
            deadops_ui::g_repeatInterval = g_cfg.repeatRateMs / 1000.0f;
            g_posDirty = g_sizeDirty = true;
            break;
        case CFG_GUI_HEADER:   deadops_ui::g_guiStyle.headerSize   += d * 0.005f; break;
        case CFG_GUI_OPTION:   deadops_ui::g_guiStyle.optionSize   += d * 0.005f; break;
        case CFG_GUI_PADDING:  deadops_ui::g_guiStyle.padding      += d * 0.1f; break;
        case CFG_GUI_SCROLL:   deadops_ui::g_guiStyle.scrollSpeed  += d * 1.0f; break;
        case CFG_GUI_FONTBODY: deadops_ui::g_guiStyle.fontBody     += d * 0.02f; break;
        case CFG_GUI_WIDTH:    deadops_ui::g_guiStyle.width        += d * 0.01f; break;
    }
    g_configDirty.store(true, std::memory_order_release);
    applyLiveTheme(g_cfg.opacity);
}

void configResetUnlocked() { configOptionAdjustUnlocked(CFG_RESET, 1); }

void configOptionSetValueUnlocked(int i, float value) {
    const float v = value; // bounds applied per case
    switch (i) {
        case CFG_FONT:         g_cfg.fontSize = std::clamp(v, 12.0f, 40.0f); applyFontSelection(); break;
        case CFG_POSX:         g_cfg.posX = std::clamp(v, 0.0f, 1800.0f); g_posDirty = true; break;
        case CFG_POSY:         g_cfg.posY = std::clamp(v, 0.0f, 900.0f); g_posDirty = true; break;
        case CFG_WIDTH:        g_cfg.width = std::clamp(v, 420.0f, 1600.0f); g_sizeDirty = true; break;
        case CFG_HEIGHT:       g_cfg.height = std::clamp(v, 380.0f, 1200.0f); g_sizeDirty = true; break;
        case CFG_OPACITY:      g_cfg.opacity = std::clamp(v, 0.2f, 1.0f); applyLiveTheme(g_cfg.opacity); break;
        case CFG_REPEAT_DELAY: g_cfg.repeatDelayMs = std::clamp((int)v, 50, 1000); deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f; break;
        case CFG_REPEAT_RATE:  g_cfg.repeatRateMs = std::clamp((int)v, 20, 400); deadops_ui::g_repeatInterval = g_cfg.repeatRateMs / 1000.0f; break;
        case CFG_FOV:          g_cfg.fov = std::clamp((int)v, 40, 130); g_lockFovTarget = g_cfg.fov; fov::configure((float)g_cfg.fov, g_cfg.fovLock); if (isT7()) t7_control::setFov(g_cfg.fov); break;
        case CFG_T7DELAY:      g_cfg.t7DelayMs = std::clamp((int)v, 0, 30000); break;
        case CFG_GUI_HEADER:   deadops_ui::g_guiStyle.headerSize = std::clamp(v, 0.01f, 0.30f); break;
        case CFG_GUI_OPTION:   deadops_ui::g_guiStyle.optionSize = std::clamp(v, 0.01f, 0.20f); break;
        case CFG_GUI_PADDING:  deadops_ui::g_guiStyle.padding = std::clamp(v, 1.0f, 10.0f); break;
        case CFG_GUI_SCROLL:   deadops_ui::g_guiStyle.scrollSpeed = std::clamp(v, 1.0f, 60.0f); break;
        case CFG_GUI_FONTBODY: deadops_ui::g_guiStyle.fontBody = std::clamp(v, 0.10f, 2.0f); break;
        case CFG_GUI_WIDTH:    deadops_ui::g_guiStyle.width = std::clamp(v, 0.10f, 0.90f); break;
        default: break;
    }
    g_configDirty.store(true, std::memory_order_release);
}

// Convert a button mask back to a readable "A+B" string.
static void bindToStringImpl(const OpenBind& b, char* out, int cap) {
    struct Btn { const char* n; uint32_t b; };
    static const Btn table[] = {
        {"L1",0x400},{"R1",0x800},{"L2",0x100},{"R2",0x200},
        {"L3",0x2},{"R3",0x4},{"OPTIONS",0x8},
        {"TRIANGLE",0x1000},{"CIRCLE",0x2000},{"CROSS",0x4000},{"SQUARE",0x8000},
        {"UP",0x10},{"DOWN",0x40},{"LEFT",0x80},{"RIGHT",0x20},
        {"TOUCHPAD",0x100000},
    };
    out[0] = '\0';
    if (b.touches > 0) {
        snprintf(out, cap, "T%d", b.touches);
    }
    for (const auto& e : table) {
        if (b.buttons & e.b) {
            if (out[0]) strncat(out, "+", cap - strlen(out) - 1);
            strncat(out, e.n, cap - strlen(out) - 1);
        }
    }
    if (!out[0]) snprintf(out, cap, "L1+TRIANGLE");
}

void bindToString(const OpenBind& b, char* out, int cap) {
    bindToStringImpl(b, out, cap);
}

bool* configOptionTogglePtr(int i) {
    switch (i) {
        case CFG_FOVLOCK:     return &g_cfg.fovLock;
        case CFG_ENABLED:     return &g_cfg.enabled;
        case CFG_INFOOVERLAY: return &g_cfg.infoOverlay;
        default:              return nullptr;
    }
}

void configOptionToggleSet(int i, bool on) {
    const char* key = nullptr;
    switch (i) {
        case CFG_FOVLOCK:     key = "fov_lock"; break;
        case CFG_ENABLED:     key = "enabled"; break;
        case CFG_INFOOVERLAY: key = "info_overlay"; break;
        default: return;
    }
    config::set("overlay", key, on ? "1" : "0");
}


bool saveConfig() {
    // The in-game CONFIG submenu writes the single authoritative file.
    char bindStr[64];
    bindToString(g_cfg.openBind, bindStr, sizeof(bindStr));
    char v[64];

#define SETOV(key, fmt, val) do { \
        snprintf(v, sizeof(v), fmt, val); config::set("overlay", key, v); \
    } while (0)

    SETOV("enabled", "%d", g_cfg.enabled ? 1 : 0);
    SETOV("info_overlay", "%d", g_cfg.infoOverlay ? 1 : 0);
    SETOV("pos_x", "%.0f", g_cfg.posX);
    SETOV("pos_y", "%.0f", g_cfg.posY);
    SETOV("width", "%.0f", g_cfg.width);
    SETOV("height", "%.0f", g_cfg.height);
    SETOV("font_size", "%.0f", g_cfg.fontSize);
    SETOV("opacity", "%.2f", g_cfg.opacity);
    SETOV("repeat_delay_ms", "%d", g_cfg.repeatDelayMs);
    SETOV("repeat_rate_ms", "%d", g_cfg.repeatRateMs);
    SETOV("fov", "%d", g_cfg.fov);
    SETOV("fov_lock", "%d", g_cfg.fovLock ? 1 : 0);
    SETOV("t7_delay_ms", "%d", g_cfg.t7DelayMs);
    SETOV("t9_delay_ms", "%d", g_cfg.t9DelayMs);
    SETOV("allow_analog", "%d", g_cfg.allowAnalog ? 1 : 0);
    snprintf(v, sizeof(v), "0x%llX", (unsigned long long)g_cfg.cbufRva);
    config::set("overlay", "cbuf_rva", v);
    config::set("overlay", "open_bind", bindStr);
    const auto& s = deadops_ui::g_guiStyle;
    snprintf(v, sizeof(v), "%.3f", s.posX); config::set("gui", "pos_x", v);
    snprintf(v, sizeof(v), "%.3f", s.posY); config::set("gui", "pos_y", v);
    snprintf(v, sizeof(v), "%.3f", s.width); config::set("gui", "width", v);
    snprintf(v, sizeof(v), "%.3f", s.headerSize); config::set("gui", "header_size", v);
    snprintf(v, sizeof(v), "%.3f", s.subtitleSize); config::set("gui", "subtitle_size", v);
    snprintf(v, sizeof(v), "%.3f", s.optionSize); config::set("gui", "option_size", v);
    snprintf(v, sizeof(v), "%.3f", s.footerSize); config::set("gui", "footer_size", v);
    snprintf(v, sizeof(v), "%.3f", s.descriptionSize); config::set("gui", "description_size", v);
    snprintf(v, sizeof(v), "%.3f", s.descriptionHeight); config::set("gui", "description_height", v);
    snprintf(v, sizeof(v), "%.2f", s.padding); config::set("gui", "padding", v);
    snprintf(v, sizeof(v), "%.1f", s.cornerRadius); config::set("gui", "corner_radius", v);
    snprintf(v, sizeof(v), "%.1f", s.scrollSpeed); config::set("gui", "scroll_speed", v);
    snprintf(v, sizeof(v), "%.2f", s.fontBody); config::set("gui", "font_body", v);
    snprintf(v, sizeof(v), "%.2f", s.fontTitle); config::set("gui", "font_title", v);
    snprintf(v, sizeof(v), "%.2f", s.fontBreak); config::set("gui", "font_break", v);
    snprintf(v, sizeof(v), "%.2f", s.fontDescription); config::set("gui", "font_description", v);
    config::set("gui", "arrow", s.arrow);
    config::set("gui", "toggle", s.toggle);
    config::set("gui", "updown", s.updown);
    saveGuiPalette();
    // Preserve an external edit; g_dumpGsc is an init-time snapshot.
    config::set("general", "dump_gsc",
                config::boolean("general", "dump_gsc", g_dumpGsc) ? "1" : "0");
    // probe flags live in their own section and are preserved verbatim.

#undef SETOV

    bool ok = config::save();
    if (!ok) OVL_ERR("config::save() failed for /data/DeadOps/deadops.ini");
    else g_configDirty.store(false, std::memory_order_release);
    return ok;
}

// Handle pad input while the overlay is visible (raw buttons, no L1 needed).
void handlePadInput(uint32_t buttons, uint32_t prev, int touchNum) {
    (void)touchNum;
    auto pressed = [](uint32_t p, uint32_t c, uint32_t mask) {
        return (c & mask) == mask && (p & mask) != mask;
    };
    // Button bits
    const uint32_t UP = 0x00000010, DOWN = 0x00000040;
    const uint32_t LEFT = 0x00000080, RIGHT = 0x00000020;
    const uint32_t CROSS = 0x00004000, CIRCLE = 0x00002000;

    {
        const bool upEdge    = pressed(prev, buttons, UP);
        const bool downEdge  = pressed(prev, buttons, DOWN);
        const bool leftEdge  = pressed(prev, buttons, LEFT);
        const bool rightEdge = pressed(prev, buttons, RIGHT);
        const bool crossEdge = pressed(prev, buttons, CROSS);
        const bool circleEdge= pressed(prev, buttons, CIRCLE);
        using namespace deadops_ui;
        static soundData sSelect{true, "SELECT"};
        static soundData sBack{true, "BACK"};
        if (crossEdge) sounds::queue(sSelect);
        if (circleEdge) sounds::queue(sBack);
        if (leftEdge) sounds::queue(deadops_ui::g_left);
        else if (rightEdge) sounds::queue(deadops_ui::g_right);
        else if (upEdge) sounds::queue(deadops_ui::g_up);
        else if (downEdge) sounds::queue(deadops_ui::g_down);
        deadops_ui::queueInput(
            upEdge, downEdge, leftEdge, rightEdge, crossEdge, circleEdge,
            (buttons & UP) != 0, (buttons & DOWN) != 0,
            (buttons & LEFT) != 0, (buttons & RIGHT) != 0);
        return;
    }

}

OverlayConfig overlayDefaultConfig() {
    OverlayConfig c;
    c.enabled = true;
    c.posX = 20.0f;  c.posY = 140.0f;
    c.width = 710.0f; c.height = 580.0f;
    c.fontSize = 20.0f;
    c.fontFace = 1; // embedded Metrophobic, never the Proggy/ImGui default
    c.opacity = 0.96f;
    c.repeatDelayMs = 250;
    c.repeatRateMs = 50;
    c.fov = 110;
    c.fovLock = true;   // keep our FOV by default
    c.t7DelayMs = 8000;
    c.t9DelayMs = 10000;   // let Cold War finish loading before hooking
    c.allowAnalog = true;  // pass analog sticks through to the game while the menu is open
    c.infoOverlay = false;
    // Cbuf RVA is T6-only; off on other games (console::init is T6-gated anyway).
    c.cbufRva = (g_game && g_game->id == T6_ZM) ? offsets::T6_CBUF_ADDTEXT_RVA : 0;
    c.openBind.buttons = 0x400 | 0x1000; c.openBind.touches = 0; // L1 + TRIANGLE
    return c;
}

static void loadGuiPalette() {
    auto& p = deadops_ui::g_guiStyle.palette;
    uint32_t edited = (uint32_t)config::hex("gui", "color_edited", 0);
    if (!config::str("gui", "color_schema", nullptr)) {
        // Legacy 23-slot mask: slot 6 (row_selected) was retired, later slots
        // move down one position.
        const uint32_t legacy = edited & 0x3Fu; // drop retired slot 6
        edited = legacy | (((edited >> 7) & ((1u << (deadops_ui::kColorCount - 7)) - 1u)) << 6);
    }
    for (int i = 0; i < deadops_ui::kColorCount; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "color_%s", deadops_ui::kColorNames[i]);
        if (const char* value = config::str("gui", key, nullptr)) {
            p[i] = value[0] == '-' ? deadops_ui::kColorDefaults[i]
                                   : (uint32_t)strtoull(value, nullptr, 0);
            if (p[i] != deadops_ui::kColorDefaults[i])
                deadops_ui::g_colorEdited[i] = true;
        }
        if (edited & (1u << i)) deadops_ui::g_colorEdited[i] = true;
    }
}

static void saveGuiPalette() {
    auto& p = deadops_ui::g_guiStyle.palette;
    char v[32], key[64];
    for (int i = 0; i < deadops_ui::kColorCount; ++i) {
        snprintf(key, sizeof(key), "color_%s", deadops_ui::kColorNames[i]);
        snprintf(v, sizeof(v), "0x%08X", p[i]);
        config::set("gui", key, v);
    }
    uint32_t edited = 0;
    for (int i = 0; i < deadops_ui::kColorCount; ++i)
        if (deadops_ui::g_colorEdited[i]) edited |= 1u << i;
    snprintf(v, sizeof(v), "0x%08X", edited);
    config::set("gui", "color_edited", v);
    config::set("gui", "color_schema", "2");
}

static float finiteGuiReal(const char* key, float def) {
    const float v = (float)config::real("gui", key, def);
    return std::isfinite(v) ? v : def;
}

static void loadGuiStyle() {
    auto& s = deadops_ui::g_guiStyle;
    s.headerSize         = std::clamp(finiteGuiReal("header_size",         s.headerSize),         0.01f, 0.30f);
    s.subtitleSize       = std::clamp(finiteGuiReal("subtitle_size",       s.subtitleSize),       0.01f, 0.30f);
    s.optionSize         = std::clamp(finiteGuiReal("option_size",         s.optionSize),         0.01f, 0.20f);
    s.footerSize         = std::clamp(finiteGuiReal("footer_size",         s.footerSize),         0.01f, 0.30f);
    s.descriptionSize    = std::clamp(finiteGuiReal("description_size",    s.descriptionSize),    0.01f, 0.30f);
    s.descriptionHeight  = std::clamp(finiteGuiReal("description_height",  s.descriptionHeight),  0.0f,  0.10f);
    s.posX               = std::clamp(finiteGuiReal("pos_x",               s.posX),               0.0f,  1.0f);
    s.posY               = std::clamp(finiteGuiReal("pos_y",               s.posY),               0.0f,  0.95f);
    s.width              = std::clamp(finiteGuiReal("width",               s.width),              0.10f, 0.90f);
    s.padding            = std::clamp(finiteGuiReal("padding",             s.padding),            1.0f,  10.0f);
    s.cornerRadius       = std::clamp(finiteGuiReal("corner_radius",       s.cornerRadius),      0.0f,  16.0f);
    s.scrollSpeed        = std::clamp(finiteGuiReal("scroll_speed",        s.scrollSpeed),        1.0f,  60.0f);
    s.fontBody           = std::clamp(finiteGuiReal("font_body",           s.fontBody),           0.10f, 2.0f);
    s.fontTitle          = std::clamp(finiteGuiReal("font_title",          s.fontTitle),          0.10f, 3.0f);
    s.fontBreak          = std::clamp(finiteGuiReal("font_break",          s.fontBreak),          0.10f, 2.0f);
    s.fontDescription    = std::clamp(finiteGuiReal("font_description",    s.fontDescription),    0.10f, 2.0f);
    {
        char tmp[sizeof(s.arrow)];
        snprintf(tmp, sizeof(tmp), "%s", s.arrow);
        snprintf(s.arrow, sizeof(s.arrow), "%s", config::str("gui", "arrow", tmp));
        snprintf(tmp, sizeof(tmp), "%s", s.toggle);
        snprintf(s.toggle, sizeof(s.toggle), "%s", config::str("gui", "toggle", tmp));
        snprintf(tmp, sizeof(tmp), "%s", s.updown);
        snprintf(s.updown, sizeof(s.updown), "%s", config::str("gui", "updown", tmp));
    }
    applyLiveTheme(g_cfg.opacity);
}

OverlayConfig overlayLoadConfig() {
    OverlayConfig c = overlayDefaultConfig();

    // Overlay settings come from [overlay]; GUI styling from [gui].
    // Clamp every numeric field so a hand-edited file cannot wedge ImGui.
    auto cf = [](float x, float lo, float hi) -> float {
        if (!std::isfinite(x)) return lo;
        return x < lo ? lo : (x > hi ? hi : x);
    };
    auto ci = [](int x, int lo, int hi) -> int {
        return x < lo ? lo : (x > hi ? hi : x);
    };

    c.enabled      = config::boolean("overlay", "enabled", c.enabled);
    c.infoOverlay  = config::boolean("overlay", "info_overlay", c.infoOverlay);
    c.posX         = cf((float)config::real("overlay", "pos_x", c.posX), 0.0f, 1800.0f);
    c.posY         = cf((float)config::real("overlay", "pos_y", c.posY), 0.0f, 900.0f);
    c.width        = cf((float)config::real("overlay", "width", c.width), 420.0f, 1600.0f);
    c.height       = cf((float)config::real("overlay", "height", c.height), 380.0f, 1200.0f);
    c.fontSize     = cf((float)config::real("overlay", "font_size", c.fontSize), 12.0f, 40.0f);
    c.fontFace     = 0; // base face only; ini key kept for compatibility
    c.opacity      = cf((float)config::real("overlay", "opacity", c.opacity), 0.2f, 1.0f);
    c.repeatDelayMs = ci(config::integer("overlay", "repeat_delay_ms", c.repeatDelayMs), 50, 1000);
    c.repeatRateMs  = ci(config::integer("overlay", "repeat_rate_ms", c.repeatRateMs), 20, 400);

    const int fovSetting = config::integer("overlay", "fov", -1);
    if (fovSetting >= 0) {
        c.fov = ci(fovSetting, 40, 130);
        g_fovFromConfig = true; // restore saved FOV at init
    }
    c.fovLock     = config::boolean("overlay", "fov_lock", c.fovLock);
    c.t7DelayMs   = ci(config::integer("overlay", "t7_delay_ms", c.t7DelayMs), 0, 30000);
    c.t9DelayMs   = ci(config::integer("overlay", "t9_delay_ms", c.t9DelayMs), 0, 60000);
    c.allowAnalog = config::boolean("overlay", "allow_analog", c.allowAnalog);

    const char* cbufText = config::str("overlay", "cbuf_rva", nullptr);
    if (cbufText && cbufText[0] != '-') {
        c.cbufRva = (uint64_t)strtoull(cbufText, nullptr, 0);
    } else if (g_game) {
        // Per-module command executors: codzm/codmp/eboot each use a different
        // Cbuf_AddText address; the wrong one faults on the first command.
        c.cbufRva = g_game->id == T6_ZM ? offsets::T6_CBUF_ADDTEXT_RVA
                  : g_game->id == T6_MP ? offsets::T6_CBUF_MP_RVA
                  : g_game->id == T6_SP ? offsets::T6_CBUF_SP_RVA : 0;
    }

    const char* bind = config::str("overlay", "open_bind", nullptr);
    if (bind) c.openBind = parseOpenBind(bind);

    loadGuiStyle();
    loadGuiPalette();
    // loadGuiStyle() uses the live global; override it with the value just
    // read from disk so launch opacity matches deadops.ini.
    applyLiveTheme(c.opacity);
    return c;
}

// One ImGui frame per game flip. Works in both T6 MP and ZM because the
// overlay hooks the flip pipeline, not any game-specific render function.

} // namespace overlay
