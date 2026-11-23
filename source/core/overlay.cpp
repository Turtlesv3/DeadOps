#include "overlay.hpp"
#include "menu.hpp"
#include "utilities.hpp"
#include "fov.hpp"
#include "console.hpp"
#include "iw7_spt.h"

// liborbisrender public API (pulls in ImGui + liborbisutil headers).
#include <liborbisrender.h>

#include <atomic>
#include <cstdio>
#include <cmath>
#include <mutex>

#define OVL_LOG(fmt, ...) logPrint("[overlay] ", fmt, ##__VA_ARGS__)

// liborbisrender calls this (weak symbol) to report create() stages. Only
// verbose when debug.txt is enabled; silent during normal boot.
extern "C" void deadops_rc_log(const char* msg) {
    if (msg && isDebugLogEnabled()) dbgPrint("[overlay] RC: %s", msg);
}

namespace overlay {

static std::atomic<bool> g_active{false};
static std::atomic<bool> g_wantVisible{true};
static bool g_initialized = false;
static std::atomic<int> g_lastFlip{-1};
static int s_lastSel = -1;       // auto-scroll: Scripts
static int s_lastPlayerSel = -1; // auto-scroll: Players
static int s_lastConfigSel = -1; // auto-scroll: Config
static int s_lastToolSel = -1;   // auto-scroll: Tools
static OverlayConfig g_cfg;  // active config (set in init)
// Pad-thread writers and the render thread both touch g_cfg and the UI index
// block. One mutex keeps the frame's view and config edits consistent.
static std::mutex g_uiStateLock;
static bool g_posDirty = false; // re-apply window position from config next frame
static uint64_t s_repeatNext = 0; // hold-to-repeat timing (microseconds)
// Locked FOV target, captured once at init from overlay.ini so that adjusting
// the Config slider cannot move the lock away from the configured value.
static int g_lockFovTarget = 110;

// ---- Modern theme palette ------------------------------------------------
// Accent colors are derived from the configured hue at runtime.
static ImVec4 C_ACCENT   { 0.13f, 0.85f, 0.55f, 1.0f };
static ImVec4 C_ACCENT_D { 0.09f, 0.60f, 0.39f, 1.0f };
static int    g_liveHue = 0;   // current accent hue (syncs rainbow + marker + swatch)
static const ImVec4 C_BG       { 0.07f, 0.09f, 0.11f, 0.96f };
static const ImVec4 C_PANEL    { 0.11f, 0.14f, 0.17f, 1.0f };
static const ImVec4 C_TEXT     { 0.92f, 0.94f, 0.96f, 1.0f };
static const ImVec4 C_DIM      { 0.55f, 0.60f, 0.65f, 1.0f };
static const ImVec4 C_YELLOW   { 1.0f,  0.82f, 0.28f, 1.0f };
static const ImVec4 C_RED      { 1.0f,  0.36f, 0.42f, 1.0f };
static const ImVec4 C_BLUE     { 0.35f, 0.72f, 1.0f,  1.0f };

// ---- Open-bind name parsing ---------------------------------------------
// Map a button name to its ORBIS pad bit. Returns 0 if unknown.
static uint32_t buttonBit(const char* name) {
    struct Btn { const char* n; uint32_t b; };
    static const Btn table[] = {
        {"L1",0x400},{"R1",0x800},{"L2",0x100},{"R2",0x200},
        {"L3",0x2},{"R3",0x4},{"OPTIONS",0x8},{"START",0x8},
        {"TRIANGLE",0x1000},{"CIRCLE",0x2000},{"CROSS",0x4000},{"SQUARE",0x8000},
        {"UP",0x10},{"DOWN",0x40},{"LEFT",0x80},{"RIGHT",0x20},
        {"TOUCHPAD",0x100000},{"TOUCHPADCLICK",0x100000},{"TP",0x100000},
    };
    for (const auto& e : table) if (!strcasecmp(name, e.n)) return e.b;
    return 0;
}

// Parse a touch token like "T1"/"T2"/"TOUCH1"/"TOUCH2". Returns touch count or 0.
static int touchCount(const char* tok) {
    if (!tok) return 0;
    if (!strcasecmp(tok, "T1") || !strcasecmp(tok, "TOUCH1")) return 1;
    if (!strcasecmp(tok, "T2") || !strcasecmp(tok, "TOUCH2")) return 2;
    // Generic: T<n> / TOUCH<n>
    if (tok[0] == 'T' || !strncasecmp(tok, "TOUCH", 5)) {
        const char* p = tok + ((tok[0] == 'T' && tok[1] != 'O') ? 1 : 5);
        if (*p >= '1' && *p <= '9') return *p - '0';
    }
    return 0;
}

// Parse "L1+TRIANGLE", "T2", "T1+L1", "T2+R1", "0x1400" etc.
static OpenBind parseOpenBind(const char* s) {
    OpenBind b; b.buttons = 0x400 | 0x1000; b.touches = 0; // default L1+TRIANGLE
    if (!s || !s[0]) return b;
    if (!strncmp(s, "0x", 2)) {
        b.buttons = (uint32_t)strtoul(s, nullptr, 16);
        b.touches = 0;
        return b;
    }
    uint32_t mask = 0; int touches = 0; bool any = false;
    char buf[64];
    strncpy(buf, s, sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
    char* tok = strtok(buf, "+,|- \t");
    while (tok) {
        int tc = touchCount(tok);
        if (tc > 0) { touches = tc; any = true; }
        else { uint32_t bb = buttonBit(tok); if (bb) { mask |= bb; any = true; } }
        tok = strtok(nullptr, "+,|- \t");
    }
    if (any) {
        // Use exactly what was specified — a touch-only bind (e.g. "T2") must
        // NOT inherit the default button mask.
        b.buttons = mask;
        b.touches = (uint8_t)touches;
    } // else: keep the L1+TRIANGLE default
    return b;
}

// Convert HSV (h in degrees, s/v 0-1) to RGB, then derive accent colors.
static ImVec4 hsv2rgb(float h, float s, float v) {
    h = fmodf(h, 360.0f); if (h < 0) h += 360.0f;
    float c = v * s;
    float x = c * (1.0f - fmodf(h / 60.0f, 2.0f) - 1.0f + 2.0f * fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
    // Standard HSV->RGB piecewise.
    int sector = (int)(h / 60.0f) % 6;
    float r=0, g=0, b=0;
    switch (sector) {
        case 0: r=c; g=x; b=0; break;
        case 1: r=x; g=c; b=0; break;
        case 2: r=0; g=c; b=x; break;
        case 3: r=0; g=x; b=c; break;
        case 4: r=x; g=0; b=c; break;
        default: r=c; g=0; b=x; break;
    }
    float m = v - c;
    return ImVec4(r + m, g + m, b + m, 1.0f);
}

static void applyAccent(int hue) {
    hue %= 360; if (hue < 0) hue += 360;
    g_liveHue = hue;
    C_ACCENT   = hsv2rgb((float)hue, 0.72f, 0.95f);
    C_ACCENT_D = hsv2rgb((float)hue, 0.78f, 0.62f);
}

static void bindToStringImpl(const OpenBind& b, char* out, int cap); // defined below

// Draw a small filled pill/badge with centered text.
static void badge(const char* text, ImVec4 color) {
    ImVec2 sz = ImGui::CalcTextSize(text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float padX = 6.0f, padY = 3.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + padX * 2, p.y + sz.y + padY * 2),
                      ImGui::ColorConvertFloat4ToU32(color), 6.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + padX, p.y + padY));
    ImGui::TextColored(ImVec4(0.04f, 0.05f, 0.06f, 1.0f), "%s", text);
}

// Draw a PlayStation-style button glyph as vector shapes (no font glyphs
// needed): cross=X, circle=O, square=box, triangle=^, dpad arrows.
enum PadGlyph { PAD_X, PAD_O, PAD_SQUARE, PAD_TRIANGLE, PAD_LR, PAD_UPDOWN };
static void padGlyph(const char* label, PadGlyph g, ImVec4 color) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float sz = ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 c(p.x + sz * 0.5f, p.y + sz * 0.5f);
    ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
    switch (g) {
        case PAD_X: // cross
            dl->AddLine(ImVec2(c.x-4,c.y-4), ImVec2(c.x+4,c.y+4), col, 2.0f);
            dl->AddLine(ImVec2(c.x+4,c.y-4), ImVec2(c.x-4,c.y+4), col, 2.0f);
            break;
        case PAD_O: // circle
            dl->AddCircle(c, 4.5f, col, 12, 2.0f);
            break;
        case PAD_SQUARE:
            dl->AddRect(ImVec2(c.x-4,c.y-4), ImVec2(c.x+4,c.y+4), col, 0.0f, 0, 2.0f);
            break;
        case PAD_TRIANGLE:
            dl->AddTriangle(ImVec2(c.x,c.y-5), ImVec2(c.x+5,c.y+4), ImVec2(c.x-5,c.y+4), col, 2.0f);
            break;
        case PAD_LR: // small rounded box with L/R text
            dl->AddRectFilled(p, ImVec2(p.x+sz, p.y+sz), col, 4.0f);
            break;
        case PAD_UPDOWN: // chevrons up+down
            dl->AddTriangle(ImVec2(c.x,c.y-5), ImVec2(c.x-4,c.y-1), ImVec2(c.x+4,c.y-1), col);
            dl->AddTriangle(ImVec2(c.x,c.y+5), ImVec2(c.x-4,c.y+1), ImVec2(c.x+4,c.y+1), col);
            break;
    }
    // Inline layout: draw label to the right, advance X so chips sit on one row.
    ImGui::SetCursorScreenPos(ImVec2(p.x + sz + 5.0f, p.y - 1.0f));
    ImGui::TextColored(C_DIM, "%s", label);
    ImGui::SameLine();
}

// Horizontal gradient bar made of thin rects (works with any ImGui build).
static void gradientBar(ImVec2 a, ImVec2 b, ImVec4 c0, ImVec4 c1, int steps = 24) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 col0 = ImGui::ColorConvertFloat4ToU32(c0);
    ImU32 col1 = ImGui::ColorConvertFloat4ToU32(c1);
    for (int i = 0; i < steps; ++i) {
        float t0 = (float)i / steps, t1 = (float)(i + 1) / steps;
        ImU32 col = (i == 0) ? col0 : ((i == steps - 1) ? col1 :
            ImGui::ColorConvertFloat4ToU32(ImVec4(
                c0.x + (c1.x - c0.x) * t0,
                c0.y + (c1.y - c0.y) * t0,
                c0.z + (c1.z - c0.z) * t0, 1.0f)));
        (void)col0; (void)col1;
        dl->AddRectFilled(ImVec2(a.x + (b.x - a.x) * t0, a.y),
                          ImVec2(a.x + (b.x - a.x) * t1 + 1.0f, b.y), col);
    }
}

// Section label with an accent underline Rule.
static void sectionLabel(const char* text, ImVec4 accent) {
    ImGui::TextColored(accent, "%s", text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 win = ImGui::GetWindowPos();
    float right = win.x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    gradientBar(ImVec2(p.x, p.y + 1.0f), ImVec2(right, p.y + 2.5f),
                accent, ImVec4(accent.x, accent.y, accent.z, 0.0f));
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 6.0f));
}

// Tabs + input state
enum Tab { TAB_SCRIPTS = 0, TAB_PLAYERS, TAB_CONFIG, TAB_TOOLS, TAB_INFO, TAB_COUNT };
static int g_tab = TAB_SCRIPTS;
static int g_toolSel = 0;
static int g_configSel = 0;      // selected config option
static int g_playerSel = 0;      // selected connected player
static int g_playerAction = 0;   // selected direct action (0-6)
static const char* const kTabNames[TAB_COUNT] = { "Scripts", "Players", "Config", "Tools", "Info" };

// Expanded config option model.
enum {
    CFG_FONT = 0, CFG_FONTFACE, CFG_POSX, CFG_POSY, CFG_WIDTH, CFG_HEIGHT,
    CFG_OPACITY, CFG_HUE, CFG_RAINBOW, CFG_REPEAT_DELAY, CFG_REPEAT_RATE,
    CFG_FOV, CFG_FOVLOCK, CFG_ANALOG, CFG_CBUFRVA, CFG_T7DELAY, CFG_OPENBIND, CFG_ENABLED, CFG_RESET, CFG_COUNT
};

static bool g_sizeDirty = false;

// Fonts preloaded into the atlas at init. Switching face just sets io.FontDefault
// (no atlas rebuild - the 4 MB garlic allocator can't safely reallocate it live).
static const int kMaxFonts = 12;
static ImFont* g_fonts[kMaxFonts] = {};
static char    g_fontNames[kMaxFonts][64] = {};
static int     g_fontCount = 0;

// Set the active font + live size scale, applied on change and each frame.
static void applyFontSelection() {
    ImGuiIO& io = ImGui::GetIO();
    int idx = g_cfg.fontFace;
    if (idx < 0 || idx >= g_fontCount) idx = 0;
    if (g_fonts[idx]) io.FontDefault = g_fonts[idx];
    // Fonts are loaded at 13px; scale to the configured size live.
    ImGui::GetStyle().FontScaleMain = g_cfg.fontSize / 13.0f;
}
static bool g_fovFromConfig = false; // apply saved FOV once at init
static bool g_captureBind = false;   // waiting to capture a custom open-bind combo
static bool g_captureArmed = false;  // all buttons+touches released -> ready to start
static bool g_capturing = false;     // actively recording a combo
static uint32_t g_captureMask = 0;   // accumulated button bits
static int g_captureTouches = 0;     // accumulated touch count
static uint64_t g_captureLastActivity = 0;
static uint64_t g_captureStart = 0;

int configOptionCount() { return CFG_COUNT; }

void configOptionName(int i, char* out, int cap) {
    static const char* names[CFG_COUNT] = {
        "Font size", "Font face", "Window X", "Window Y", "Width", "Height",
        "Opacity", "Accent hue", "Rainbow", "Repeat delay", "Repeat rate",
        "Field of view", "FOV lock", "Analog sticks", "Cbuf RVA", "T7 delay (ms)", "Open bind", "Overlay enabled", "Reset to defaults"
    };
    snprintf(out, cap, "%s", (i >= 0 && i < CFG_COUNT) ? names[i] : "?");
}

void configOptionValue(int i, char* out, int cap) {
    switch (i) {
        case CFG_FONT:    snprintf(out, cap, "%.0f", g_cfg.fontSize); break;
        case CFG_FONTFACE: snprintf(out, cap, "%s", (g_cfg.fontFace>=0 && g_cfg.fontFace<g_fontCount)?g_fontNames[g_cfg.fontFace]:"Default"); break;
        case CFG_POSX:    snprintf(out, cap, "%.0f", g_cfg.posX); break;
        case CFG_POSY:    snprintf(out, cap, "%.0f", g_cfg.posY); break;
        case CFG_WIDTH:   snprintf(out, cap, "%.0f", g_cfg.width); break;
        case CFG_HEIGHT:  snprintf(out, cap, "%.0f", g_cfg.height); break;
        case CFG_OPACITY: snprintf(out, cap, "%.2f", g_cfg.opacity); break;
        case CFG_HUE:     snprintf(out, cap, "%d", g_liveHue); break;
        case CFG_RAINBOW: snprintf(out, cap, "%s", g_cfg.rainbow ? "ON" : "OFF"); break;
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
        case CFG_RESET:   snprintf(out, cap, "(CROSS)"); break;
        default:          snprintf(out, cap, ""); break;
    }
}

void configOptionAdjust(int i, int d) {
    std::lock_guard<std::mutex> lock(g_uiStateLock);
    switch (i) {
        case CFG_FONT:
            g_cfg.fontSize -= d * 1.0f;
            if (g_cfg.fontSize < 12) g_cfg.fontSize = 12;
            if (g_cfg.fontSize > 40) g_cfg.fontSize = 40;
            applyFontSelection(); // live
            break;
        case CFG_FONTFACE: {
            if (g_fontCount > 0) {
                g_cfg.fontFace = (g_cfg.fontFace + (d > 0 ? 1 : -1) + g_fontCount) % g_fontCount;
                applyFontSelection(); // live
            }
            break;
        }
        case CFG_POSX:
            g_cfg.posX -= d * 20.0f;
            if (g_cfg.posX < 0) g_cfg.posX = 0;
            if (g_cfg.posX > 1800) g_cfg.posX = 1800;
            g_posDirty = true;
            break;
        case CFG_POSY:
            g_cfg.posY -= d * 20.0f;
            if (g_cfg.posY < 0) g_cfg.posY = 0;
            if (g_cfg.posY > 900) g_cfg.posY = 900;
            g_posDirty = true;
            break;
        case CFG_WIDTH:
            g_cfg.width -= d * 20.0f;
            if (g_cfg.width < 420) g_cfg.width = 420;
            if (g_cfg.width > 1600) g_cfg.width = 1600;
            g_sizeDirty = true;
            break;
        case CFG_HEIGHT:
            g_cfg.height -= d * 20.0f;
            if (g_cfg.height < 380) g_cfg.height = 380; // keep content visible
            if (g_cfg.height > 1200) g_cfg.height = 1200;
            g_sizeDirty = true;
            break;
        case CFG_OPACITY:
            g_cfg.opacity -= d * 0.05f;
            if (g_cfg.opacity < 0.2f) g_cfg.opacity = 0.2f;
            if (g_cfg.opacity > 1.0f) g_cfg.opacity = 1.0f;
            break;
        case CFG_HUE:
            g_cfg.rainbow = false; // manual hue selection disables rainbow
            g_cfg.accentHue -= d * 3; // fine-grained: 3 degrees per step
            while (g_cfg.accentHue < 0) g_cfg.accentHue += 360;
            while (g_cfg.accentHue >= 360) g_cfg.accentHue -= 360;
            applyAccent(g_cfg.accentHue);
            break;
        case CFG_RAINBOW:
            g_cfg.rainbow = !g_cfg.rainbow;
            break;
        case CFG_REPEAT_DELAY:
            g_cfg.repeatDelayMs -= d * 50;
            if (g_cfg.repeatDelayMs < 50) g_cfg.repeatDelayMs = 50;
            if (g_cfg.repeatDelayMs > 1000) g_cfg.repeatDelayMs = 1000;
            break;
        case CFG_REPEAT_RATE:
            g_cfg.repeatRateMs -= d * 10;
            if (g_cfg.repeatRateMs < 20) g_cfg.repeatRateMs = 20;
            if (g_cfg.repeatRateMs > 400) g_cfg.repeatRateMs = 400;
            break;
        case CFG_FOV: {
            int v = g_cfg.fov;
            if (isIw7()) {
                float f = 0.0f;
                if (console::iw7GetFov(&f)) v = (int)f;
            } else if (fov::available()) {
                v = (int)fov::get();
            }
            v -= d * 2; // step 2 degrees
            if (v < 40) v = 40;
            if (v > 130) v = 130;
            g_cfg.fov = v;
            // Keep the lock target in sync so the slider actually moves the
            // FOV even while the lock is on (otherwise the lock snaps back).
            g_lockFovTarget = v;
            if (isIw7()) console::iw7SetFov((float)v);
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
            break;
        case CFG_CBUFRVA: {
            // Cycle verified Cbuf_AddText RVAs; 0 disables. Save + restart to apply.
            static const uint64_t presets[] = { 0, 0x368880ULL, 0x368490ULL };
            const int np = (int)(sizeof(presets) / sizeof(presets[0]));
            int idx = 0;
            for (int i = 0; i < np; ++i) if (presets[i] == g_cfg.cbufRva) { idx = i; break; }
            idx = (idx + (d > 0 ? 1 : -1) + np) % np;
            g_cfg.cbufRva = presets[idx];
            break;
        }
        case CFG_T7DELAY:
            g_cfg.t7DelayMs -= d * 1000;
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
            break;
        }
        case CFG_ENABLED:
            g_cfg.enabled = !g_cfg.enabled;
            g_wantVisible = g_cfg.enabled;
            break;
        case CFG_RESET:
            fov::unlock();
            g_cfg = overlayDefaultConfig();
            g_lockFovTarget = g_cfg.fov;
            g_wantVisible = g_cfg.enabled;
            g_fovFromConfig = false;
            applyAccent(g_cfg.accentHue);
            g_posDirty = g_sizeDirty = true;
            break;
    }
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

// Public wrapper.
void bindToString(const OpenBind& b, char* out, int cap) {
    bindToStringImpl(b, out, cap);
}

bool saveConfig() {
    int fd = sceKernelOpen("/data/DeadOps/overlay.ini",
                           SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0777);
    if (fd < 0) return false;
    char bindStr[64];
    bindToString(g_cfg.openBind, bindStr, sizeof(bindStr));
    char buf[1024];
    int n = snprintf(buf, sizeof(buf),
        "enabled=%d\n"
        "pos_x=%.0f\npos_y=%.0f\nwidth=%.0f\nheight=%.0f\n"
        "font_size=%.0f\nfont_face=%d\nopacity=%.2f\naccent_hue=%d\nrainbow=%d\n"
        "repeat_delay_ms=%d\nrepeat_rate_ms=%d\nfov=%d\nfov_lock=%d\nt7_delay_ms=%d\n"
        "t9_delay_ms=%d\nt9_render=%d\n"
        "allow_analog=%d\ncbuf_rva=0x%llX\n"
        "open_bind=%s\ndump_gsc=%d\n",
        g_cfg.enabled ? 1 : 0, g_cfg.posX, g_cfg.posY, g_cfg.width, g_cfg.height,
        g_cfg.fontSize, g_cfg.fontFace, g_cfg.opacity, g_cfg.accentHue, g_cfg.rainbow ? 1 : 0,
        g_cfg.repeatDelayMs, g_cfg.repeatRateMs, g_cfg.fov, g_cfg.fovLock ? 1 : 0,
        g_cfg.t7DelayMs, g_cfg.t9DelayMs, g_cfg.t9Render ? 1 : 0, g_cfg.allowAnalog ? 1 : 0,
        (unsigned long long)g_cfg.cbufRva, bindStr, g_dumpGsc ? 1 : 0);
    int w = 0;
    while (w < n) {
        int r = sceKernelWrite(fd, buf + w, n - w);
        if (r <= 0) break;
        w += r;
    }
    sceKernelClose(fd);
    return w == n;
}

// Handle pad input while the overlay is visible (raw buttons, no L1 needed).
static uint32_t s_repeatMask = 0;   // which D-pad button is currently held for repeat
static uint32_t s_tabRepeatMask = 0; // L1/R1 tab-switch repeat
static uint64_t s_tabRepeatNext = 0;

void handlePadInput(uint32_t buttons, uint32_t prev, int touchNum) {
    auto pressed = [](uint32_t p, uint32_t c, uint32_t mask) {
        return (c & mask) == mask && (p & mask) != mask;
    };
    // Button bits
    const uint32_t L1 = 0x00000400, R1 = 0x00000800;
    const uint32_t UP = 0x00000010, DOWN = 0x00000040;
    const uint32_t LEFT = 0x00000080, RIGHT = 0x00000020;
    const uint32_t CROSS = 0x00004000, SQUARE = 0x00008000;
    const uint32_t CIRCLE = 0x00002000, R3 = 0x00000004;
    const uint32_t DPAD = UP | DOWN | LEFT | RIGHT;

    uint64_t now = sceKernelGetProcessTime();
    // Repeat timing comes from config (microseconds).
    const uint64_t kRepeatDelay = (uint64_t)g_cfg.repeatDelayMs * 1000;
    const uint64_t kRepeatInterval = (uint64_t)g_cfg.repeatRateMs * 1000;

    // ---- Custom open-bind capture ----------------------------------------
    // Collect the WHOLE combo instead of grabbing the first button. Flow:
    //   1) release everything (so the R3 that entered capture isn't recorded)
    //   2) press and hold your full combo, adding buttons/fingers as needed
    //   3) hold it steady ~0.7s (or just let go) -> combo is captured
    // OPTIONS during capture cancels.
    if (g_captureBind) {
        uint32_t cur = buttons & 0x7FFFFFFF; // drop INTERCEPTED bit
        const uint64_t CAPTURE_PAUSE = 700000; // 0.7 s of stability confirms

        // Cancel with OPTIONS.
        if (cur & 0x8) {
            g_captureBind = false; g_capturing = false;
            menu::overlaySetStatus("Bind capture cancelled");
            
            return;
        }

        if (!g_captureArmed) {
            // Phase A: wait for a clean slate (all buttons + touches released).
            if (cur == 0 && touchNum == 0) {
                g_captureArmed = true;
                g_capturing = false;
                g_captureMask = 0;
                g_captureTouches = 0;
                g_captureStart = now;
                g_captureLastActivity = now;
                menu::overlaySetStatus("Bind capture: press & hold your full combo...");
            }
            
            return;
        }

        // Phase B/C: accumulate every button and touch point pressed.
        uint32_t added = cur & ~g_captureMask;
        bool addedTouches = touchNum > g_captureTouches;
        if (added || addedTouches) {
            g_capturing = true;
            g_captureMask |= cur;
            if (touchNum > g_captureTouches) g_captureTouches = touchNum;
            g_captureLastActivity = now;
        }

        // Timeout after 10 s to avoid getting stuck.
        if (now - g_captureStart > 10000000ULL) {
            g_captureBind = false; g_capturing = false;
            menu::overlaySetStatus("Bind capture timed out");
            
            return;
        }

        // Finalize once a non-empty combo has been stable for the pause.
        if (g_capturing && (g_captureMask || g_captureTouches) &&
            (now - g_captureLastActivity) >= CAPTURE_PAUSE) {
            OpenBind nb;
            nb.buttons = g_captureMask;
            nb.touches = (uint8_t)(g_captureTouches > 2 ? 2 : g_captureTouches);
            { std::lock_guard<std::mutex> lock(g_uiStateLock);
              g_cfg.openBind = nb; }
            g_captureBind = false; g_capturing = false;
            char bs[64]; bindToString(nb, bs, sizeof(bs));
            char m[96]; snprintf(m, sizeof(m), "Open bind set to %s (save with CROSS)", bs);
            menu::overlaySetStatus(m);
        }
        
        return; // swallow all input while capturing
    }

    // NOTE: TRIANGLE no longer closes the menu (removed per request). The
    // configurable open bind still toggles the overlay from gameplay.

    // LB / RB switch tabs (hold to repeat, tracked separately from D-pad)
    {
        uint32_t tabDir = 0;
        if (pressed(prev, buttons, L1)) { tabDir = L1; s_tabRepeatMask = L1; s_tabRepeatNext = now + kRepeatDelay; }
        else if (pressed(prev, buttons, R1)) { tabDir = R1; s_tabRepeatMask = R1; s_tabRepeatNext = now + kRepeatDelay; }
        else {
            uint32_t held = buttons & s_tabRepeatMask & (L1 | R1);
            if (held && now >= s_tabRepeatNext) { tabDir = held; s_tabRepeatNext = now + kRepeatInterval; }
            if (!held) s_tabRepeatMask = 0;
        }
        if (tabDir == L1) g_tab = (g_tab - 1 + TAB_COUNT) % TAB_COUNT;
        else if (tabDir == R1) g_tab = (g_tab + 1) % TAB_COUNT;
        if (tabDir) { s_repeatMask = 0;  return; }
    }

    if (g_tab == TAB_SCRIPTS) {
        // Hold D-pad to scroll quickly through the list.
        uint32_t dir = 0;
        if (pressed(prev, buttons, UP))        { dir = UP;    s_repeatMask = UP;    s_repeatNext = now + kRepeatDelay; }
        else if (pressed(prev, buttons, DOWN)) { dir = DOWN;  s_repeatMask = DOWN;  s_repeatNext = now + kRepeatDelay; }
        else {
            uint32_t held = buttons & s_repeatMask & DPAD;
            if (held && now >= s_repeatNext) { dir = held; s_repeatNext = now + kRepeatInterval; }
            if (!held) s_repeatMask = 0;
        }
        if (dir == UP || dir == LEFT)
            menu::overlayMove(-1);
        else if (dir == DOWN || dir == RIGHT)
            menu::overlayMove(1);
        else if (pressed(prev, buttons, CROSS))
            menu::overlayToggleActive();
        else if (pressed(prev, buttons, SQUARE))
            menu::overlayUnload();
        else if (pressed(prev, buttons, CIRCLE))
            menu::overlayRefresh();
    } else if (g_tab == TAB_PLAYERS) {
        int n = console::playerCount();
        uint32_t dir = 0;
        if (pressed(prev, buttons, UP)) { dir = UP; s_repeatMask = UP; s_repeatNext = now + kRepeatDelay; }
        else if (pressed(prev, buttons, DOWN)) { dir = DOWN; s_repeatMask = DOWN; s_repeatNext = now + kRepeatDelay; }
        else {
            uint32_t held = buttons & s_repeatMask & DPAD;
            if (held && now >= s_repeatNext) { dir = held; s_repeatNext = now + kRepeatInterval; }
            if (!held) s_repeatMask = 0;
        }
        if (dir == UP && n > 0) {
            g_playerSel = (g_playerSel - 1 + n) % n;
        } else if (dir == DOWN && n > 0) {
            g_playerSel = (g_playerSel + 1) % n;
        } else if (pressed(prev, buttons, LEFT)) {
            g_playerAction = (g_playerAction - 1 + 7) % 7;
        } else if (pressed(prev, buttons, RIGHT)) {
            g_playerAction = (g_playerAction + 1) % 7;
        } else if (pressed(prev, buttons, R3)) {
            int newCount = console::refreshPlayers();
            if (g_playerSel >= newCount) g_playerSel = 0;
            char m[96];
            snprintf(m, sizeof(m), "Players refreshed (%d)", newCount);
            menu::overlaySetStatus(m);
        } else if (pressed(prev, buttons, CROSS)) {
            // Apply the currently selected direct action to the player.
            if (console::playerAction(g_playerSel, g_playerAction + 1)) {
                char m[128]; console::lastMessage(m, sizeof(m));
                menu::overlaySetStatus(m);
            } else {
                menu::overlaySetStatus("No player selected / unavailable");
            }
        } else if (pressed(prev, buttons, SQUARE)) {
            g_playerAction = 1; // Kick is action index 1
            if (console::playerKick(g_playerSel)) {
                char m[128]; console::lastMessage(m, sizeof(m));
                menu::overlaySetStatus(m);
                console::refreshPlayers();
                if (g_playerSel >= console::playerCount()) g_playerSel = 0;
            } else {
                menu::overlaySetStatus("No player selected / Cbuf unavailable");
            }
        }
    } else if (g_tab == TAB_CONFIG) {
        // Determine which D-pad direction is active (initial press or repeat).
        uint32_t dir = 0;
        if (pressed(prev, buttons, UP))        { dir = UP;    s_repeatMask = UP;    s_repeatNext = now + kRepeatDelay; }
        else if (pressed(prev, buttons, DOWN)) { dir = DOWN;  s_repeatMask = DOWN;  s_repeatNext = now + kRepeatDelay; }
        else if (pressed(prev, buttons, LEFT)) { dir = LEFT;  s_repeatMask = LEFT;  s_repeatNext = now + kRepeatDelay; }
        else if (pressed(prev, buttons, RIGHT)){ dir = RIGHT; s_repeatMask = RIGHT; s_repeatNext = now + kRepeatDelay; }
        else {
            // Held direction: repeat at the interval once the delay elapsed.
            uint32_t held = buttons & s_repeatMask & DPAD;
            if (held && now >= s_repeatNext) {
                dir = held;
                s_repeatNext = now + kRepeatInterval;
            }
            if (!held) s_repeatMask = 0;
        }

        // R3 on the Open bind row enters custom-capture mode.
        if (g_configSel == CFG_OPENBIND && pressed(prev, buttons, R3)) {
            g_captureBind = true;
            g_captureArmed = false;
            g_capturing = false;
            g_captureMask = 0;
            g_captureTouches = 0;
            g_captureStart = now;
            g_captureLastActivity = now;
            menu::overlaySetStatus("Bind capture: release all, hold full combo");
            
            return;
        }

        if (dir == UP) {
            g_configSel = (g_configSel - 1 + CFG_COUNT) % CFG_COUNT;
        } else if (dir == DOWN) {
            g_configSel = (g_configSel + 1) % CFG_COUNT;
        } else if (dir == LEFT) {
            configOptionAdjust(g_configSel, -1);
        } else if (dir == RIGHT) {
            configOptionAdjust(g_configSel, 1);
        }

        if (pressed(prev, buttons, CROSS)) {
            bool ok = saveConfig();
            menu::overlaySetStatus(ok ? "Config saved to overlay.ini" : "Config save FAILED");
        }
    } else if (g_tab == TAB_TOOLS) {
        // Up/Down select a feature (hold to repeat), CROSS run it, R3 cmd.txt.
        int nfeat = console::featureCount();
        uint32_t dir = 0;
        if (pressed(prev, buttons, UP)) { dir = UP; s_repeatMask = UP; s_repeatNext = now + kRepeatDelay; }
        else if (pressed(prev, buttons, DOWN)) { dir = DOWN; s_repeatMask = DOWN; s_repeatNext = now + kRepeatDelay; }
        else {
            uint32_t held = buttons & s_repeatMask & DPAD;
            if (held && now >= s_repeatNext) { dir = held; s_repeatNext = now + kRepeatInterval; }
            if (!held) s_repeatMask = 0;
        }
        if (nfeat > 0 && dir == UP) {
            g_toolSel = (g_toolSel - 1 + nfeat) % nfeat;
        } else if (nfeat > 0 && dir == DOWN) {
            g_toolSel = (g_toolSel + 1) % nfeat;
        } else if (pressed(prev, buttons, CROSS)) {
            if (console::available() || isIw7()) {
                console::runFeature(g_toolSel);
                char m[128]; console::lastMessage(m, sizeof(m));
                menu::overlaySetStatus(m);
            } else {
                menu::overlaySetStatus("Cbuf unavailable (set cbuf_rva in ini)");
            }
        } else if (pressed(prev, buttons, R3)) {
            console::runFile();
            char m[128]; console::lastMessage(m, sizeof(m));
            menu::overlaySetStatus(m);
        }
    }
    // Info tab is read-only; LB/RB still work.

    
}

OverlayConfig overlayDefaultConfig() {
    OverlayConfig c;
    c.enabled = true;
    c.posX = 20.0f;  c.posY = 140.0f;
    c.width = 710.0f; c.height = 580.0f;
    c.fontSize = 20.0f;
    c.fontFace = 0;
    c.opacity = 0.96f;
    c.accentHue = 155;         // mint green
    c.rainbow = false;
    c.repeatDelayMs = 250;
    c.repeatRateMs = 50;
    c.fov = 110;
    c.fovLock = true;   // keep our FOV by default
    c.t7DelayMs = 8000;
    c.t9DelayMs = 10000;   // let Cold War finish loading before hooking
    c.t9Render = false;    // off by default; opt in with t9_render=1 (verified working)
    c.allowAnalog = true;  // pass analog sticks through to the game while the menu is open
    // Cbuf RVA is T6-only; off on other games (console::init is T6-gated anyway).
    c.cbufRva = (g_game && g_game->id == T6_ZM) ? 0x368880ULL : 0;
    c.openBind.buttons = 0x400 | 0x1000; c.openBind.touches = 0; // L1 + TRIANGLE
    return c;
}

OverlayConfig overlayLoadConfig() {
    OverlayConfig c = overlayDefaultConfig();

    // /data/DeadOps/overlay.ini: key=value lines.
    const char* ini = "/data/DeadOps/overlay.ini";
    char v[64];
    // A hand-edited ini must not be able to wedge ImGui layout: clamp every
    // numeric field through the same ranges the Config tab uses.
    auto cf = [](float x, float lo, float hi) -> float {
        if (!std::isfinite(x)) return lo;
        return x < lo ? lo : (x > hi ? hi : x);
    };
    auto ci = [](int x, int lo, int hi) -> int {
        return x < lo ? lo : (x > hi ? hi : x);
    };
    if (readConfigValue(ini, "enabled", v, sizeof(v)))     c.enabled = !(v[0] == '0');
    if (readConfigValue(ini, "pos_x", v, sizeof(v)))       c.posX = cf((float)atof(v), 0.0f, 1800.0f);
    if (readConfigValue(ini, "pos_y", v, sizeof(v)))       c.posY = cf((float)atof(v), 0.0f, 900.0f);
    if (readConfigValue(ini, "width", v, sizeof(v)))       c.width = cf((float)atof(v), 420.0f, 1600.0f);
    if (readConfigValue(ini, "height", v, sizeof(v)))      c.height = cf((float)atof(v), 380.0f, 1200.0f);
    if (readConfigValue(ini, "font_size", v, sizeof(v)))   c.fontSize = cf((float)atof(v), 12.0f, 40.0f);
    if (readConfigValue(ini, "font_face", v, sizeof(v)))   c.fontFace = ci(atoi(v), 0, 8);
    if (readConfigValue(ini, "opacity", v, sizeof(v)))     c.opacity = cf((float)atof(v), 0.2f, 1.0f);
    if (readConfigValue(ini, "accent_hue", v, sizeof(v)))  c.accentHue = ci(atoi(v), 0, 359);
    if (readConfigValue(ini, "rainbow", v, sizeof(v)))     c.rainbow = !(v[0] == '0');
    if (readConfigValue(ini, "repeat_delay_ms", v, sizeof(v))) c.repeatDelayMs = ci(atoi(v), 50, 1000);
    if (readConfigValue(ini, "repeat_rate_ms", v, sizeof(v)))  c.repeatRateMs = ci(atoi(v), 20, 400);
    if (readConfigValue(ini, "fov", v, sizeof(v))) {
        c.fov = ci(atoi(v), 40, 130);
        g_fovFromConfig = true; // restore saved FOV at init
    }
    if (readConfigValue(ini, "fov_lock", v, sizeof(v))) c.fovLock = !(v[0] == '0');
    if (readConfigValue(ini, "t7_delay_ms", v, sizeof(v))) c.t7DelayMs = ci(atoi(v), 0, 60000);
    if (readConfigValue(ini, "t9_delay_ms", v, sizeof(v))) c.t9DelayMs = ci(atoi(v), 0, 60000);
    if (readConfigValue(ini, "t9_render", v, sizeof(v)))  c.t9Render = !(v[0] == '0');
    if (readConfigValue(ini, "allow_analog", v, sizeof(v))) c.allowAnalog = !(v[0] == '0');
    if (readConfigValue(ini, "cbuf_rva", v, sizeof(v))) {
        c.cbufRva = strtoull(v, nullptr, 0);
    } else if (g_game) {
        // Auto-default per detected game when the ini has no explicit value.
        // (Only T6 ZM is verified; other titles stay disabled until configured.)
        if (g_game->id == T6_ZM) c.cbufRva = 0x368880ULL;
        else c.cbufRva = 0;
    }
    char bindBuf[64];
    if (readConfigValue(ini, "open_bind", bindBuf, sizeof(bindBuf)))
        c.openBind = parseOpenBind(bindBuf);
    applyAccent(c.accentHue);
    // Backwards compatibility: legacy overlay.txt "0" disables.
    char legacy[16];
    if (readSmallTextFile("/data/DeadOps/overlay.txt", legacy, sizeof(legacy))) {
        trimWhitespace(legacy);
        if (legacy[0] == '0') c.enabled = false;
    }
    return c;
}

// One ImGui frame per game flip. Works in both T6 MP and ZM because the
// overlay hooks the flip pipeline, not any game-specific render function.
static void renderCallback(int flipIndex) {
    // Dedup: if multiple flip hooks fire for the same buffer in one frame, only
    // draw once. The flip index cycles 0..N so identical consecutive indexes
    // mean the same physical frame -> skip the duplicate.
    // Compare-and-swap: several flip hooks can fire for the same buffer on
    // different threads. A plain load-then-store lets both draw the frame.
    int expected = g_lastFlip.load();
    if (expected == flipIndex ||
        !g_lastFlip.compare_exchange_strong(expected, flipIndex))
        return;

    std::lock_guard<std::mutex> uiLock(g_uiStateLock);

    // While the menu is hidden there is nothing to draw. Skip the whole frame
    // (no begin/submit) so the overlay does no GPU work until it is opened.
    if (isT9() && !overlay::isVisible())
        return;

    if (!render_context::begin_frame(flipIndex))
        return;

    // Rainbow: derive the accent hue from the process time so the whole UI
    // cycles color smoothly. applyAccent updates the shared C_ACCENT/C_ACCENT_D.
    if (g_cfg.rainbow) {
        uint64_t ms = sceKernelGetProcessTime() / 1000ULL;
        applyAccent((int)((ms / 20ULL) % 360ULL)); // full cycle ~7.2s
    }

    // One-time confirmation that the flip hook is actually driving frames.
    static bool s_loggedFirstFrame = false;
    if (!s_loggedFirstFrame) {
        s_loggedFirstFrame = true;
        if (isDebugLogEnabled()) dbgPrint("[overlay] first frame rendered (flipIndex=%d)", flipIndex);
    }

    render_context::update_frame();

    // Keep trying to resolve cg_fov (registered late by the game).
    static uint64_t s_fovRetryAt = 0;
    uint64_t nowUs = sceKernelGetProcessTime();
    if (!fov::available() && nowUs >= s_fovRetryAt) {
        fov::retry();
        s_fovRetryAt = nowUs + 1000000; // once per second
    }
    // IW7 FOV lock: continuously re-apply the target once cg_fov exists. No
    // in-game detection needed. Throttled to 10x/sec so we don't flood Cbuf;
    // a redundant `set cg_fov 110` is a harmless no-op, but it guarantees the
    // view snaps back to 110 after the game resets it to 65.
    if (isIw7() && g_cfg.fovLock) {
        static uint64_t s_fovEnforceAt = 0;
        if (nowUs >= s_fovEnforceAt) {
            s_fovEnforceAt = nowUs + 100000; // 10x/sec
            console::iw7EnforceFov((float)g_lockFovTarget);
        }
    }
    // The fov::enforce() below is T6-only and a no-op on IW7.
    fov::enforce();
    // Force-start maintenance runs from the pad hook (single call site), so
    // the overlay render thread does not race it.

    if (g_wantVisible.load()) {
        // Apply config position live when it was just adjusted; otherwise let
        // ImGui remember the user's dragged position (FirstUseEver).
        ImGui::SetNextWindowPos(ImVec2(g_cfg.posX, g_cfg.posY),
                                g_posDirty ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
        g_posDirty = false;
        ImGui::SetNextWindowSize(ImVec2(g_cfg.width, g_cfg.height),
                                 g_sizeDirty ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
        g_sizeDirty = false;

        // ---- Modern style push -------------------------------------------
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
        ImVec4 bg = C_BG; bg.w = g_cfg.opacity;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertFloat4ToU32(bg));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertFloat4ToU32(C_TEXT));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertFloat4ToU32(C_PANEL));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImGui::ColorConvertFloat4ToU32(C_PANEL));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImGui::ColorConvertFloat4ToU32(C_ACCENT_D));

        ImGui::Begin("DeadOps", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);

        // ---- Title header: gradient bar + large brand --------------------
        {
            ImVec2 p0 = ImGui::GetWindowPos();
            ImVec2 p1 = ImVec2(p0.x + ImGui::GetWindowWidth(), p0.y + 7.0f);
            gradientBar(p0, p1, C_ACCENT, ImVec4(C_ACCENT.x * 0.25f, C_ACCENT.y * 0.25f, C_ACCENT.z * 0.25f, 1.0f));
            ImVec2 glowA = ImVec2(p0.x, p0.y + 7.0f), glowB = ImVec2(p1.x, p0.y + 10.0f);
            gradientBar(glowA, glowB, ImVec4(C_ACCENT.x, C_ACCENT.y, C_ACCENT.z, 0.28f),
                        ImVec4(C_ACCENT.x, C_ACCENT.y, C_ACCENT.z, 0.0f));
        }
        ImGui::PushFont(ImGui::GetIO().FontDefault);
        ImGui::TextColored(C_ACCENT, "DEADOPS"); ImGui::SameLine();
        ImGui::TextColored(C_DIM, "// GSC + Lua injection suite");
        ImGui::PopFont();
        ImGui::Spacing();

        // ---- Tab bar: accent underline for the active tab -----------------
        // Tabs share the available content width so they reflow live with the
        // window width and scale with the font size.
        {
            float inner = ImGui::GetContentRegionAvail().x;
            float gap = ImGui::GetStyle().ItemSpacing.x;
            const float tabCountF = (float)TAB_COUNT;
            float tabW = (inner - gap * (tabCountF - 1.0f)) / tabCountF;
            if (tabW < 40.0f) tabW = 40.0f;
            float tabH = ImGui::GetTextLineHeight() + 12.0f;
            for (int t = 0; t < TAB_COUNT; ++t) {
                if (t > 0) ImGui::SameLine();
                bool active = (t == g_tab);
                ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::ColorConvertFloat4ToU32(
                    active ? ImVec4(C_ACCENT.x * 0.22f, C_ACCENT.y * 0.22f, C_ACCENT.z * 0.22f, 1.0f)
                           : ImVec4(0.12f, 0.15f, 0.18f, 1.0f)));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::ColorConvertFloat4ToU32(C_ACCENT_D));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::ColorConvertFloat4ToU32(C_ACCENT_D));
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertFloat4ToU32(
                    active ? C_ACCENT : C_DIM));
                ImGui::Button(kTabNames[t], ImVec2(tabW, tabH)); // visual only
                ImGui::PopStyleColor(4);
                if (active) {
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    float u = tabH - 4.0f;
                    dl->AddRectFilled(ImVec2(p.x + 6.0f, p.y + u),
                                      ImVec2(p.x + tabW - 6.0f, p.y + u + 3.0f),
                                      ImGui::ColorConvertFloat4ToU32(C_ACCENT), 2.0f);
                }
            }
        }
        ImGui::Spacing();

        // ---- Game status strip: accent dot + label ------------------------
        {
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(
                ImVec2(p.x + 4.0f, p.y + ImGui::GetTextLineHeight() * 0.5f),
                4.0f, ImGui::ColorConvertFloat4ToU32(C_ACCENT), 8);
            ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y));
        }
        char status[256];
        menu::overlayStatus(status, sizeof(status));
        ImGui::TextColored(C_DIM, "%s", status);

        if (g_tab == TAB_SCRIPTS) {
            const int sel = menu::overlaySelected();
            const int nitems = menu::overlayCount();
            int injectedCount = 0, compiledCount = 0;
            for (int i = 0; i < nitems; ++i) {
                menu::OverlayItem it; menu::overlayItem(i, it);
                if (it.active) ++injectedCount;
                if (it.compiled) ++compiledCount;
            }

            // ---- Compact header: stats on one row, quick commands on the next ----
            sectionLabel("LIBRARY", C_ACCENT);
            ImGui::TextColored(C_TEXT, "%d files", nitems); ImGui::SameLine();
            ImGui::TextColored(C_ACCENT, "%d injected", injectedCount); ImGui::SameLine();
            ImGui::TextColored(C_DIM, "%d gsc / %d src", compiledCount, nitems - compiledCount);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImGui::ColorConvertFloat4ToU32(C_ACCENT));
            ImGui::ProgressBar(nitems > 0 ? (float)injectedCount / nitems : 0.0f, ImVec2(-1, 5), "");
            ImGui::PopStyleColor();

            // Quick commands (vector-drawn button glyphs, no font needed):
            // inject / reload(unload) / refresh - only the three needed.
            padGlyph("inject",   PAD_X,      C_ACCENT);
            padGlyph("reload",   PAD_SQUARE, C_BLUE);
            padGlyph("refresh",  PAD_O,      C_YELLOW);
            ImGui::NewLine();
            ImGui::Spacing();

            // Script list - fills ALL remaining space; nothing rendered below it.
            ImGui::BeginChild("ScriptList", ImVec2(0, -30), true,
                              ImGuiWindowFlags_AlwaysVerticalScrollbar);
            for (int i = 0; i < nitems; ++i) {
                menu::OverlayItem item; menu::overlayItem(i, item);
                const char* name = item.display ? item.display : "";
                bool selected = (i == sel);
                if (selected) {
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    float rowW = ImGui::GetContentRegionAvail().x;
                    dl->AddRectFilled(ImVec2(p.x - 4, p.y - 2),
                        ImVec2(p.x + rowW, p.y + ImGui::GetTextLineHeight() + 4),
                        ImGui::ColorConvertFloat4ToU32(ImVec4(C_ACCENT.x * 0.20f, C_ACCENT.y * 0.20f, C_ACCENT.z * 0.20f, 0.85f)), 5.0f);
                    dl->AddRectFilled(ImVec2(p.x - 4, p.y - 2),
                        ImVec2(p.x - 1, p.y + ImGui::GetTextLineHeight() + 4),
                        ImGui::ColorConvertFloat4ToU32(C_ACCENT), 2.0f);
                    ImGui::TextColored(C_ACCENT, "> %s", name);
                } else {
                    ImGui::TextColored(C_TEXT, "  %s", name);
                }
                ImGui::SameLine();
                badge(item.compiled ? "GSC" : "SRC", item.compiled ? C_BLUE : ImVec4(0.9f,0.6f,0.2f,1.0f));
                ImGui::SameLine(ImGui::GetContentRegionAvail().x - 44.0f);
                badge(item.active ? "ON" : "OFF", item.active ? C_ACCENT : C_RED);
                if (selected && s_lastSel != sel) ImGui::SetScrollHereY(0.5f);
            }
            ImGui::EndChild();
            s_lastSel = sel;
        }
        else if (g_tab == TAB_PLAYERS) {
            console::refreshPlayers();
            int n = console::playerCount();
            if (g_playerSel >= n && n > 0) g_playerSel = n - 1;

            sectionLabel("CONNECTED PLAYERS", C_ACCENT);
            ImGui::TextColored(C_DIM, "%d player(s)  |  CROSS perks  SQUARE kick  R3 refresh", n);
            ImGui::Spacing();
            ImGui::BeginChild("PlayerList", ImVec2(0, -30), true, ImGuiWindowFlags_AlwaysVerticalScrollbar);
            if (n == 0) {
                ImGui::TextColored(C_DIM, "No players detected - join a match, then R3 to refresh.");
            } else {
                for (int i = 0; i < n; ++i) {
                    console::PlayerInfo snap{};
                    if (!console::playerCopy(i, snap)) continue;
                    const console::PlayerInfo* p = &snap;
                    bool sel = (i == g_playerSel);
                    if (sel) {
                        ImVec2 p0 = ImGui::GetCursorScreenPos();
                        ImGui::GetWindowDrawList()->AddRectFilled(
                            ImVec2(p0.x - 4, p0.y - 2),
                            ImVec2(p0.x + ImGui::GetContentRegionAvail().x,
                                   p0.y + ImGui::GetTextLineHeight() + 4),
                            ImGui::ColorConvertFloat4ToU32(ImVec4(0.13f, 0.28f, 0.22f, 0.9f)), 5.0f);
                    }
                    ImGui::TextColored(sel ? C_ACCENT : C_TEXT, "%s %d. %s",
                                       sel ? ">" : " ", p->index + 1, p->name);
                    if (sel && s_lastPlayerSel != g_playerSel) ImGui::SetScrollHereY(0.5f);
                }
            }
            ImGui::EndChild();
            s_lastPlayerSel = g_playerSel;
        }
        else if (g_tab == TAB_CONFIG) {
            sectionLabel("PREFERENCES", C_ACCENT);
            ImGui::TextColored(C_DIM, "UP/DOWN select   LEFT/RIGHT adjust   CROSS save");
            if (g_captureBind) {
                ImGui::TextColored(C_YELLOW, ">> CAPTURING BIND: release all, then HOLD full combo (buttons/touch)");
                ImGui::TextColored(C_DIM, "   hold steady ~0.7s to confirm   |   OPTIONS cancels");
                if (g_capturing && (g_captureMask || g_captureTouches)) {
                    OpenBind live; live.buttons = g_captureMask;
                    live.touches = (uint8_t)(g_captureTouches > 2 ? 2 : g_captureTouches);
                    char lbs[64]; bindToString(live, lbs, sizeof(lbs));
                    ImGui::TextColored(C_ACCENT, "   captured: %s ...", lbs);
                }
            } else if (g_configSel == CFG_OPENBIND) {
                ImGui::TextColored(C_YELLOW, "   R3 = capture (hold full combo)   |   LEFT/RIGHT = presets (incl T2)");
            }
            ImGui::Spacing();
            ImGui::BeginChild("ConfigList", ImVec2(0, -30), true, ImGuiWindowFlags_AlwaysVerticalScrollbar);
            for (int i = 0; i < configOptionCount(); ++i) {
                char name[64], val[64];
                configOptionName(i, name, sizeof(name));
                configOptionValue(i, val, sizeof(val));
                bool sel = (i == g_configSel);
                if (sel) {
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    ImGui::GetWindowDrawList()->AddRectFilled(
                        ImVec2(p.x - 4, p.y - 2),
                        ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + ImGui::GetTextLineHeight() + 4),
                        ImGui::ColorConvertFloat4ToU32(ImVec4(0.13f, 0.28f, 0.22f, 0.9f)), 5.0f);
                }
                // Anchor value + swatch to the row's RIGHT EDGE (derived from the
                // child window, not the post-text cursor) so a long value (font
                // name, cbuf RVA) can never overlap the label. Reserve a fixed
                // 120px value column; truncate the label if it would collide.
                ImVec2 winPos = ImGui::GetWindowPos();
                ImVec2 cursor = ImGui::GetCursorPos();
                ImVec2 rowMin(winPos.x + cursor.x, winPos.y + cursor.y);
                float rowRight = ImGui::GetWindowPos().x + ImGui::GetWindowWidth()
                               - ImGui::GetStyle().WindowPadding.x;
                const float valueColW = 120.0f;
                const float swatchW = (i == CFG_HUE) ? 110.0f : 0.0f;
                const float availForName = (rowRight - valueColW - swatchW - 10.0f) - rowMin.x;

                ImGui::TextColored(sel ? C_ACCENT : C_TEXT, "%s %s", sel ? ">" : " ", name);
                // Value, right-aligned inside its column.
                float valW = ImGui::CalcTextSize(val).x;
                float valX = rowRight - swatchW - valueColW + (valueColW - valW) * 0.5f;
                if (valX < rowMin.x + availForName) valX = rowMin.x + availForName;
                ImGui::SameLine(valX - ImGui::GetWindowPos().x);
                ImGui::TextColored(sel ? C_YELLOW : C_DIM, "%s", val);

                // Proper color control on the accent-hue row: a live hue gradient
                // bar with a marker at the current hue, plus a solid swatch. LEFT/
                // RIGHT adjust the hue; a rainbow toggle lives on the next row.
                if (i == CFG_HUE) {
                    ImVec2 sp = ImVec2(rowRight - swatchW, rowMin.y + 1.0f);
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    float gh = ImGui::GetTextLineHeight() - 2.0f;
                    const float barW = swatchW - 20.0f; // room for swatch + gap
                    // Smooth full-spectrum gradient (more segments = smoother).
                    const int seg = 60;
                    for (int k = 0; k < seg; ++k) {
                        float h = k / (float)seg * 360.0f;
                        ImU32 c = ImGui::ColorConvertFloat4ToU32(hsv2rgb(h, 0.72f, 0.95f));
                        float x0 = sp.x + barW * k / seg;
                        float x1 = sp.x + barW * (k + 1) / seg + 1.0f;
                        dl->AddRectFilled(ImVec2(x0, sp.y), ImVec2(x1, sp.y + gh), c);
                    }
                    // Solid current-color swatch at the far right.
                    dl->AddRectFilled(ImVec2(sp.x + swatchW - 16.0f, sp.y),
                                      ImVec2(sp.x + swatchW - 2.0f, sp.y + gh),
                                      ImGui::ColorConvertFloat4ToU32(C_ACCENT), 3.0f);
                    // Marker at the LIVE hue (synced with rainbow + swatch), locked
                    // to the selected position so it never drifts out of place.
                    float hx = sp.x + barW * (g_liveHue / 360.0f);
                    dl->AddRectFilled(ImVec2(hx - 2.0f, sp.y - 3.0f),
                                      ImVec2(hx + 2.0f, sp.y + gh + 3.0f),
                                      ImGui::ColorConvertFloat4ToU32(ImVec4(1,1,1,1)), 1.0f);
                    dl->AddRect(ImVec2(hx - 2.0f, sp.y - 3.0f),
                                ImVec2(hx + 2.0f, sp.y + gh + 3.0f),
                                ImGui::ColorConvertFloat4ToU32(ImVec4(0,0,0,1)), 1.0f);
                }
                if (sel && s_lastConfigSel != g_configSel) ImGui::SetScrollHereY(0.5f);
            }
            ImGui::EndChild();
            s_lastConfigSel = g_configSel;
            ImGui::TextColored(C_DIM, "All live  |  CROSS save -> /data/DeadOps/overlay.ini");
        }
        else if (g_tab == TAB_TOOLS) {
            // Feature list auto-switches by detected game via console module.
            sectionLabel("CONSOLE TOOLS", C_ACCENT);
            ImGui::SameLine();
            ImGui::TextColored(C_DIM, "Force start:");
            ImGui::SameLine();
            bool forceOn = console::forceStartActive();
            badge(forceOn ? "ON" : "OFF", forceOn ? C_ACCENT : C_DIM);
            ImGui::TextColored(C_DIM, "UP/DOWN select   CROSS run   R3 run custom cmd.txt");
            if (!console::available() && !isIw7())
                ImGui::TextColored(C_YELLOW, "Cbuf unavailable - set cbuf_rva in overlay.ini");
            ImGui::Spacing();
            ImGui::BeginChild("ToolsList", ImVec2(0, -30), true, ImGuiWindowFlags_AlwaysVerticalScrollbar);
            int nfeat = console::featureCount();
            for (int i = 0; i < nfeat; ++i) {
                const char* section = console::featureSection(i);
                if (section) {
                    ImGui::Spacing();
                    ImGui::TextColored(C_ACCENT_D, "---- %s ----", section);
                }
                bool sel = (i == g_toolSel);
                if (sel) {
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    ImGui::GetWindowDrawList()->AddRectFilled(
                        ImVec2(p.x - 4, p.y - 2),
                        ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + ImGui::GetTextLineHeight() + 4),
                        ImGui::ColorConvertFloat4ToU32(ImVec4(0.13f, 0.28f, 0.22f, 0.9f)), 5.0f);
                }
                ImGui::TextColored(sel ? C_ACCENT : C_TEXT, "%s %s", sel ? ">" : " ", console::featureName(i));
                if (sel && s_lastToolSel != g_toolSel) ImGui::SetScrollHereY(0.5f);
            }
            ImGui::EndChild();
            s_lastToolSel = g_toolSel;
            char msg[128]; console::lastMessage(msg, sizeof(msg));
            ImGui::TextColored(C_DIM, "Last: %s", msg);
        }
        else {
            sectionLabel("CONTROLS", C_ACCENT);
            ImGui::Spacing();
            ImGui::BeginChild("InfoBox", ImVec2(0, -20), true, 0);
            struct Row { const char* k; const char* v; };
            static const Row rows[] = {
                {"OPEN BIND", "open / close menu from gameplay"},
                {"LB / RB", "previous / next tab (hold = fast)"},
                {"UP / DOWN", "navigate / select (hold = fast)"},
                {"LEFT / RIGHT", "adjust config value (hold = fast)"},
                {"CROSS", "inject / unload selected (Scripts)"},
                {"SQUARE", "unload selected (Scripts)"},
                {"CIRCLE", "refresh list (Scripts)"},
                {"CROSS", "save config (Config tab)"},
                {"R3", "capture custom open bind (Config tab)"},
                {"CROSS", "run selected feature (Tools tab)"},
                {"R3", "run custom cmd.txt (Tools tab)"},
                {"CROSS", "give perks (Players tab)"},
                {"SQUARE", "kick (Players tab)"},
                {"R3", "refresh players (Players tab)"},
            };
            for (const auto& r : rows) {
                badge(r.k, C_ACCENT_D); ImGui::SameLine(110.0f);
                ImGui::TextColored(C_TEXT, "%s", r.v);
            }
            ImGui::EndChild();
        }

        // ---- Footer status bar -------------------------------------------
        ImGui::Spacing();
        {
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImVec2 win = ImGui::GetWindowPos();
            ImVec2 q1 = ImVec2(win.x + ImGui::GetWindowWidth() - 16,
                               p.y + ImGui::GetTextLineHeight() + 8);
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x - 6, p.y - 4), q1,
                ImGui::ColorConvertFloat4ToU32(ImVec4(0.10f,0.13f,0.15f,1.0f)), 6.0f);
        }
        char msg[192];
        menu::overlayLastMessage(msg, sizeof(msg));
        ImVec4 msgCol = C_BLUE;
        if (strstr(msg, "FAILED") || strstr(msg, "ERROR")) msgCol = C_RED;
        else if (strstr(msg, "OK") || strstr(msg, "saved") || strstr(msg, "refreshed")) msgCol = C_ACCENT;
        ImGui::TextColored(msgCol, "  %s", msg);

        ImGui::End();
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar(4);
    }

    render_context::end_frame();
}

// Background init: create() may wait up to 20s for the game to create the
// video-out handle. Running it detached keeps module_start non-blocking.
static void* init_thread(void*) {
    // T9 / Cold War uses the same proven GNM flip detours as the other games.
    // The overlay is opt-in via t9_render=1 (off by default so a cold boot is
    // never affected). See LEARNINGS.md for the allocator/HDR fixes that made
    // this work.
    if (isT9()) {
        if (!g_cfg.t9Render) {
            OVL_LOG("overlay renderer skipped (set t9_render=1 in overlay.ini)");
            g_active = false;
            return nullptr;
        }
        if (g_cfg.t9DelayMs > 0) {
            OVL_LOG("T9: waiting %d ms before renderer init", g_cfg.t9DelayMs);
            sceKernelUsleep((uint64_t)g_cfg.t9DelayMs * 1000);
        }
        OVL_LOG("T9: renderer opt-in - attempting init");
    }

    // On T7/BO3, installing the flip hooks too early (within the first ~5s)
    // leaves the game stuck on the loading screen. Wait for the game to finish
    // loading before touching the render pipeline.
    if (isT7() && g_cfg.t7DelayMs > 0) {
        sceKernelUsleep((uint64_t)g_cfg.t7DelayMs * 1000);
    }

    OVL_LOG("overlay: calling MH_Initialize");
    int mh = MH_Initialize();
    OVL_LOG("overlay: MH_Initialize returned %d", (int)mh);
    if (mh != MH_OK) {
        OVL_LOG("MH_Initialize FAILED: %d", (int)mh);
        g_active = false;
        return nullptr;
    }
    // BO2 may flip through the plain GNM path, the Workload path, or directly
    // through sceVideoOutSubmitFlip depending on SDK/runtime. Enable all three
    // so our callback fires regardless; a per-frame dedup guard below prevents
    // double-drawing if more than one path is taken in a single frame.
    // T9 / Cold War: composite our overlay by injecting its DCB into the game's
    // own submit batch (InjectDCB) via the proven flip detours. A separate
    // games use the same proven detour path.
    const uint32_t flags = HookFlip | HookFlipForWorkload | HookFlipVideoOut
                         | FunctionImGui | InjectDCB;

    bool ok = false;
    OVL_LOG("overlay: calling render_context::create");
    try {
        ok = render_context::create(
            flags,
            renderCallback,
            [](ImGuiIO& io) {
                // Preload every available font into the atlas ONCE. Switching
                // face later is just an io.FontDefault pointer change (no atlas
                // rebuild - the 4 MB garlic allocator can't reallocate it live).
                g_fontCount = 0;
                ImFont* def = io.Fonts->AddFontDefault(); // ~13px base
                if (def && g_fontCount < kMaxFonts) {
                    g_fonts[g_fontCount] = def;
                    snprintf(g_fontNames[g_fontCount], sizeof(g_fontNames[0]), "Default");
                    ++g_fontCount;
                }
                // Load any .ttf/.otf from the fonts folder at the same base size.
                // The folder may not exist - that's fine, Default is always there.
                const char* fontDirs[] = { "/data/ImGui Fonts/", "/data/DeadOps/fonts/" };
                for (const char* dir : fontDirs) {
                    for (const std::string& file : liborbisutil::directory_iterator(dir)) {
                        if (g_fontCount >= kMaxFonts) break;
                        const std::string& n = file;
                        bool ttf  = n.size()>=4 && strcasecmp(n.c_str()+n.size()-4, ".ttf")==0;
                        bool otf  = n.size()>=4 && strcasecmp(n.c_str()+n.size()-4, ".otf")==0;
                        if (!ttf && !otf) continue;
                        std::string full = std::string(dir) + n;
                        ImFont* f = io.Fonts->AddFontFromFileTTF(full.c_str(), 13.0f);
                        if (f) {
                            g_fonts[g_fontCount] = f;
                            const char* base = strrchr(n.c_str(), '/');
                            base = base ? base+1 : n.c_str();
                            snprintf(g_fontNames[g_fontCount], sizeof(g_fontNames[0]), "%s", base);
                            ++g_fontCount;
                        }
                    }
                }
                if (g_cfg.fontFace < 0 || g_cfg.fontFace >= g_fontCount) g_cfg.fontFace = 0;
                applyFontSelection();
            });
    } catch (const std::exception& e) {
        OVL_LOG("create() THREW std::exception: %s", e.what());
        ok = false;
    } catch (...) {
        OVL_LOG("create() THREW unknown exception");
        ok = false;
    }

    if (!ok) {
        OVL_LOG("create() returned FALSE - overlay NOT active (sigscan/hook failed?)");
        // Leave g_active false so the pad TRIANGLE falls back to log refresh.
        return nullptr;
    }

    g_initialized = true;
    g_active = true;
    return nullptr;
}

void init(const OverlayConfig& cfg) {
    { std::lock_guard<std::mutex> lock(g_uiStateLock);
      g_cfg = cfg; }
    // Capture the lock target from overlay.ini (e.g. 110) once at startup.
    g_lockFovTarget = cfg.fov;
    // Restore a saved FOV once at startup (only if the ini actually had fov=).
    if (g_fovFromConfig && g_cfg.fov >= 40 && g_cfg.fov <= 130) {
        // Store the desired FOV now; it is applied as soon as cg_fov resolves
        // (the game registers dvars after our plugin starts).
        fov::configure((float)g_cfg.fov, g_cfg.fovLock);
    }
    // "enabled=0" now means "start hidden" — the renderer still initializes so
    // the configurable open bind can bring the menu up during gameplay.
    g_wantVisible = g_cfg.enabled;
    ScePthread t;
    if (scePthreadCreate(&t, nullptr, init_thread, nullptr, "DeadOps Overlay") < 0) {
        OVL_LOG("init thread FAILED");
        return;
    }
    scePthreadDetach(t);
}

void shutdown() {
    if (!g_initialized) return;
    render_context::release();
    MH_Uninitialize();
    g_initialized = false;
    g_active = false;
}

void toggle() {
    if (!g_active.load()) return;
    g_wantVisible = !g_wantVisible.load();
    std::lock_guard<std::mutex> lock(g_uiStateLock);
    g_cfg.enabled = g_wantVisible.load();
}

bool isActive() { return g_active.load(); }
bool isVisible() { return g_active.load() && g_wantVisible.load(); }
bool allowAnalogInput() { return g_cfg.allowAnalog; }

OpenBind getOpenBind() {
    OpenBind b = g_cfg.openBind;
    if (!b.buttons && !b.touches) { b.buttons = 0x400; b.touches = 0; }
    return b;
}

// True if the current pad state satisfies the configured open bind:
// all required digital buttons pressed AND (if touches>0) enough touch points.
bool isOpenBindPressed(uint32_t buttons, int touchNum) {
    OpenBind b = getOpenBind();
    if (b.buttons && (buttons & b.buttons) != b.buttons) return false;
    if (b.touches && touchNum < b.touches) return false;
    // Require at least one component to be active to avoid an empty bind firing.
    if (!b.buttons && !b.touches) return false;
    if (!b.buttons && !touchNum) return false;
    return true;
}

} // namespace overlay
