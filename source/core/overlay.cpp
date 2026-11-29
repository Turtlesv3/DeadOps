#include "overlay.hpp"
#include "offsets.hpp"
#include "menu.hpp"
#include "ui/menu.hpp"
#include "ui/options.hpp"
#include "ui/imgm_menu.hpp"
#include "utilities.hpp"
#include "fov.hpp"
#include "console.hpp"
#include "iw7_spt.h"
#include "config.hpp"
#include "embedded_assets.hpp"
#include "session_info.hpp"
#include "forcehost.hpp"
#include "weapon.hpp"
#include "lobby.hpp"
#include "gui_audio.hpp"
#include "gui_config.hpp"

// liborbisrender public API (pulls in ImGui + liborbisutil headers).
#include <liborbisrender.h>
#include <ime_dialog.h>
#include <libsysmodule.h>
#include <user_service.h>
#include <liborbisutil.h>

#include <atomic>
#include <cstdio>
#include <cmath>
#include <mutex>
#include <memory>

#define OVL_LOG(fmt, ...) DO_INFO("overlay", fmt, ##__VA_ARGS__)
#define OVL_WARN(fmt, ...) DO_WARN("overlay", fmt, ##__VA_ARGS__)
#define OVL_ERR(fmt, ...) DO_ERR("overlay", fmt, ##__VA_ARGS__)

// liborbisrender reports create()/frame stages through weak hooks. Stages are
// DEBUG events (ring-buffered in release); anything prefixed FAIL is an ERROR
// and is written to log.txt immediately.
extern "C" void deadops_rc_log(const char* msg) {
    if (!msg) return;
    if (!strncmp(msg, "FAIL:", 5)) DO_ERR("render", "%s", msg);
    else DO_DBG("render", "%s", msg);
}

extern "C" void deadops_rc_error(const char* msg) {
    if (msg) DO_ERR("render", "%s", msg);
}

namespace overlay {

static std::atomic<bool> g_active{false};
std::atomic<bool> g_wantVisible{true};

static void closeFromUiUnlocked();
static std::atomic<bool> g_initialized{false};
static std::atomic<bool> g_initCancel{false};
static ScePthread g_initThread{};
static bool g_initThreadStarted = false;
// Pad-thread writers and the render thread both touch g_cfg and the UI index
// block. One mutex keeps the frame's view and config edits consistent.
std::mutex g_uiStateLock;
bool g_posDirty = false; // re-apply window position from config next frame
// Locked FOV target, captured once at init from deadops.ini so that adjusting
// the Config slider cannot move the lock away from the configured value.
int g_lockFovTarget = 110;

// ---- Modern theme palette ------------------------------------------------
// Accent colors are derived from the configured hue at runtime.
static const ImVec4 C_DIM      { 0.55f, 0.60f, 0.65f, 1.0f };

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
OpenBind parseOpenBind(const char* s) {
    OpenBind b; b.buttons = 0x400 | 0x1000; b.touches = 0; // default L1+TRIANGLE
    if (!s || !s[0]) return b;
    if (!strncasecmp(s, "0x", 2)) {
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

std::atomic<uint32_t> g_padBindButtons;
std::atomic<uint8_t> g_padBindTouches;
std::atomic<bool> g_padAllowAnalog{true};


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
enum PadGlyph { PAD_X, PAD_O, PAD_SQUARE, PAD_TRIANGLE, PAD_LR, PAD_UPDOWN, PAD_LEFTRIGHT, PAD_R3 };

static void drawPadGlyphAt(PadGlyph g, ImVec2 p, ImVec4 color) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float sz = ImGui::GetTextLineHeight();
    ImVec2 c(p.x + sz * 0.5f, p.y + sz * 0.5f);
    ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
    switch (g) {
        case PAD_X:
            dl->AddLine(ImVec2(c.x-4,c.y-4), ImVec2(c.x+4,c.y+4), col, 2.0f);
            dl->AddLine(ImVec2(c.x+4,c.y-4), ImVec2(c.x-4,c.y+4), col, 2.0f);
            break;
        case PAD_O:
            dl->AddCircle(c, 4.5f, col, 12, 2.0f);
            break;
        case PAD_SQUARE:
            dl->AddRect(ImVec2(c.x-4,c.y-4), ImVec2(c.x+4,c.y+4), col, 0.0f, 0, 2.0f);
            break;
        case PAD_TRIANGLE:
            dl->AddTriangle(ImVec2(c.x,c.y-5), ImVec2(c.x+5,c.y+4), ImVec2(c.x-5,c.y+4), col, 2.0f);
            break;
        case PAD_LR: {
            // Two shoulder buttons, each drawn as a small rounded box with a
            // geometric L / R inside so it never reads as a blank square.
            float bw = sz * 0.44f;
            float gap = sz * 0.10f;
            float bx = p.x;
            float by = p.y + sz * 0.12f;
            float bh = sz * 0.76f;
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), col, 4.0f);
            dl->AddRectFilled(ImVec2(bx + bw + gap, by),
                              ImVec2(bx + 2.0f * bw + gap, by + bh), col, 4.0f);
            ImU32 dark = ImGui::ColorConvertFloat4ToU32(ImVec4(0.04f, 0.05f, 0.06f, 1.0f));
            // "L": vertical + bottom foot.
            float l1 = bx + bw * 0.35f, l2 = bx + bw * 0.65f;
            float t = by + bh * 0.25f, b = by + bh * 0.75f;
            dl->AddLine(ImVec2(l1, t), ImVec2(l1, b), dark, 1.6f);
            dl->AddLine(ImVec2(l1, b), ImVec2(l2, b), dark, 1.6f);
            // "R": vertical + top + middle + diagonal leg.
            float rx = bx + bw + gap;
            float r1 = rx + bw * 0.35f, r2 = rx + bw * 0.65f;
            dl->AddLine(ImVec2(r1, t), ImVec2(r1, b), dark, 1.6f);
            dl->AddLine(ImVec2(r1, t), ImVec2(r2, t), dark, 1.6f);
            dl->AddLine(ImVec2(r1, by + bh * 0.5f), ImVec2(r2, by + bh * 0.5f), dark, 1.6f);
            dl->AddLine(ImVec2(r1, by + bh * 0.5f), ImVec2(r2, b), dark, 1.6f);
            break;
        }
        case PAD_UPDOWN:
            dl->AddTriangle(ImVec2(c.x,c.y-5), ImVec2(c.x-4,c.y-1), ImVec2(c.x+4,c.y-1), col);
            dl->AddTriangle(ImVec2(c.x,c.y+5), ImVec2(c.x-4,c.y+1), ImVec2(c.x+4,c.y+1), col);
            break;
        case PAD_LEFTRIGHT:
            dl->AddTriangle(ImVec2(c.x-5,c.y), ImVec2(c.x-1,c.y-4), ImVec2(c.x-1,c.y+4), col);
            dl->AddTriangle(ImVec2(c.x+5,c.y), ImVec2(c.x+1,c.y-4), ImVec2(c.x+1,c.y+4), col);
            break;
        case PAD_R3:
            dl->AddCircle(c, 5.0f, col, 12, 2.0f);
            dl->AddCircleFilled(c, 1.6f, col);
            break;
    }
}

struct PadHint { const char* label; PadGlyph glyph; ImVec4 color; };

// One row of button hints, identical in style to the Scripts tab. Chips wrap
// to the next line instead of running off the edge of a narrow window.
static void glyphHints(const PadHint* hints, int count) {
    const float lineH = ImGui::GetTextLineHeight();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    ImVec2 start = ImGui::GetCursorScreenPos();
    float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth()
                - ImGui::GetStyle().WindowPadding.x;

    float x = start.x, y = start.y;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < count; ++i) {
        float labelW = ImGui::CalcTextSize(hints[i].label).x;
        float chipW = lineH + 5.0f + labelW;
        if (x > start.x && x + chipW > right) {
            x = start.x;
            y += lineH + 2.0f;
        }
        drawPadGlyphAt(hints[i].glyph, ImVec2(x, y), hints[i].color);
        ImVec2 tp(x + lineH + 5.0f, y - 1.0f);
        dl->AddText(tp, ImGui::ColorConvertFloat4ToU32(C_DIM), hints[i].label);
        x += chipW + gap;
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, y + lineH));
}

// Single-line text that can never spill past the window edge. Long strings get
// a trailing "..." instead of wrapping and eating list space.
static void textClipped(const char* text, ImVec4 color) {
    if (!text) text = "";
    float avail = ImGui::GetContentRegionAvail().x;
    if (avail < 8.0f) avail = 8.0f;
    if (ImGui::CalcTextSize(text).x <= avail) {
        ImGui::TextColored(color, "%s", text);
        return;
    }
    const char dots[] = "...";
    float dotW = ImGui::CalcTextSize(dots).x;
    size_t len = strlen(text);
    while (len > 0 && ImGui::CalcTextSize(text, text + len).x + dotW > avail)
        --len;
    char buf[512];
    snprintf(buf, sizeof(buf), "%.*s...", (int)len, text);
    ImGui::TextColored(color, "%s", buf);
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


bool g_sizeDirty = false;

// Fonts preloaded into the atlas at init. Switching face just sets io.FontDefault
// (no atlas rebuild - the 4 MB garlic allocator can't safely reallocate it live).
static ImFont* g_fonts[kMaxFonts] = {};
char    g_fontNames[kMaxFonts][64] = {};
int     g_fontCount = 0;

// Set the active font + live size scale, applied on change and each frame.
void applyFontSelection() {
    ImGuiIO& io = ImGui::GetIO();
    int idx = g_cfg.fontFace;
    if (idx < 0 || idx >= g_fontCount) idx = 0;
    if (g_fonts[idx]) io.FontDefault = g_fonts[idx];
    // Fonts are loaded at 13px; scale to the configured size live.
    ImGui::GetStyle().FontScaleMain = g_cfg.fontSize / 13.0f;
    deadops_ui::g_fontScale = g_cfg.fontSize / 13.0f;
}
bool g_fovFromConfig = false; // apply saved FOV once at init

static void renderCallback(int flipIndex) {
        // Compare-and-swap: several flip hooks can fire for the same buffer on
    // different threads. A plain load-then-store lets both draw the frame.
    // The three flip hooks pass different indices for the same physical
    // frame, so dedup on a short time window instead of the buffer index.
    static std::atomic<uint64_t> s_lastDrawUs{0};
    const uint64_t us = sceKernelGetProcessTime();
    uint64_t prev = s_lastDrawUs.load(std::memory_order_acquire);
    if (us - prev < 8000ULL) return;
    while (!s_lastDrawUs.compare_exchange_weak(prev, us,
            std::memory_order_acq_rel, std::memory_order_acquire)) {
        if (us - prev < 8000ULL) return;
    }

    std::lock_guard<std::mutex> uiLock(g_uiStateLock);

    // While the menu is hidden there is nothing to draw. Skip the whole frame
    // (no begin/submit) so the overlay does no GPU work until it is opened.
    if (!render_context::begin_frame(flipIndex))
        return;

    // One-time confirmation that the flip hook is actually driving frames.
    static bool s_loggedFirstFrame = false;
    if (!s_loggedFirstFrame) {
        s_loggedFirstFrame = true;
        if (isDebugLogEnabled()) dbgPrint("[overlay] first frame rendered (flipIndex=%d)", flipIndex);
    }

    // The GNM backend resets io.FontDefault to Fonts[0] after the font
    // callback; re-apply the configured face once on the first frame.
    {
        static bool s_fontReapplied = false;
        if (!s_fontReapplied) { s_fontReapplied = true; applyFontSelection(); }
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
    // Session maintenance runs from the pad hook (single call site), so
    // the overlay render thread does not race it.

    // Single owner for deadops.ini hot reload. The menu only reads live settings.
    config::reloadIfChanged();
    static uint64_t s_lastCfgRev = 0;
    uint64_t cfgRev = config::revision();
    if (cfgRev != s_lastCfgRev) {
        s_lastCfgRev = cfgRev;
        g_cfg = overlayLoadConfig();
        if (g_cfg.enabled != g_wantVisible.load()) {
            g_wantVisible = g_cfg.enabled;
            deadops_ui::setOpen(g_cfg.enabled);
        }
        applyFontSelection();
        deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f;
        deadops_ui::g_repeatInterval = g_cfg.repeatRateMs / 1000.0f;
        publishPadConfig();
        g_posDirty = g_sizeDirty = true;
    }

    // Re-assert the six aim dvars once a second; the game can rewrite them
    // on weapon switch. Writes only happen on drift.
    static uint64_t s_weaponAt = 0;
    if (nowUs >= s_weaponAt) {
        weapon::enforce();
        lobby::enforce();
        s_weaponAt = nowUs + 1000000;
    }

    // Persistent lobby info panel. Values are cached once a second; no memory
    // scan runs inside the render loop.
    if (g_cfg.infoOverlay) {
        // Loading a ZM map tears down and rebuilds most of the session state.
        // Do no dvar scanning or panel drawing until well after the first
        // rendered frame, and never on a single-player target.
        static uint64_t s_infoReadyAt = 0;
        if (!s_infoReadyAt) s_infoReadyAt = nowUs + 3000000; // 3 s settle
        const bool netTitle = g_game &&
            (g_game->id == T6_ZM || g_game->id == T6_MP || isIw7());
        if (nowUs >= s_infoReadyAt && netTitle) {
        static uint64_t s_infoAt = 0;
        if (nowUs >= s_infoAt) {
            session::refresh();
            s_infoAt = nowUs + 1000000;
        }
        const session::Info& si = session::get();
        ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f), ImGuiCond_FirstUseEver);
        ImGui::Begin("LOBBY INFO", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::TextColored(ImVec4(0.90f, 0.70f, 0.20f, 1.0f), "LOBBY INFO");
        ImGui::Separator();
        ImGui::Text("HOST   : %s", si.valid ? si.host : "n/a");
        ImGui::Text("MAP    : %s", si.valid ? si.map : "n/a");
        ImGui::Text("MODE   : %s", si.valid ? si.mode : "n/a");
        ImGui::Text("PLAYERS: %d", si.players);
        ImGui::Text("GAME   : %s", g_game ? g_game->label : "n/a");
        ImGui::Text("BASE   : 0x%llX", (unsigned long long)si.base);
        ImGui::Text("FH     : %s", forcehost::status());
        ImGui::End();
        }
    }

    // State is consumed even while hidden: close requests post req=2 and
    // reset the menu stack. The single window also animates toasts.
    deadops_ui::imgm::draw();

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
            OVL_LOG("overlay renderer skipped (set t9_render=1 in deadops.ini)");
            g_active = false;
            return nullptr;
        }
        if (g_cfg.t9DelayMs > 0) {
            OVL_LOG("T9: waiting %d ms before renderer init", g_cfg.t9DelayMs);
            sceKernelUsleep((uint64_t)g_cfg.t9DelayMs * 1000);
            if (g_initCancel.load(std::memory_order_acquire)) return nullptr;
        }
        OVL_LOG("T9: renderer opt-in - attempting init");
    }

    // On T7/BO3, installing the flip hooks too early (within the first ~5s)
    // leaves the game stuck on the loading screen. Wait for the game to finish
    // loading before touching the render pipeline.
    if (isT7() && g_cfg.t7DelayMs > 0) {
        sceKernelUsleep((uint64_t)g_cfg.t7DelayMs * 1000);
    }
    if (g_initCancel.load(std::memory_order_acquire)) return nullptr;

    int mh = MH_Initialize();
    if (mh != MH_OK) {
        OVL_ERR("MH_Initialize FAILED: %d", (int)mh);
        g_active = false;
        return nullptr;
    }
    if (g_initCancel.load(std::memory_order_acquire)) return nullptr;
    // BO2 may flip through the plain GNM path, the Workload path, or directly
    // through sceVideoOutSubmitFlip depending on SDK/runtime. Enable all three
    // so our callback fires regardless; a per-frame dedup guard below prevents
    // double-drawing if more than one path is taken in a single frame.
    // Composite the overlay by injecting its DCB into the game's submit batch.
    const uint32_t flags = HookFlip | HookFlipForWorkload | HookFlipVideoOut
                         | FunctionImGui | InjectDCB;

    bool ok = false;
    if (g_initCancel.load(std::memory_order_acquire)) return nullptr;
    try {
        ok = render_context::create(
            flags,
            renderCallback,
            [](ImGuiIO& io) {
                // Preload faces once; switching later is a pointer change only.
                g_fontCount = 0;
                ImFont* def = io.Fonts->AddFontDefault(); // ~13px base
                if (def && g_fontCount < kMaxFonts) {
                    g_fonts[g_fontCount] = def;
                    snprintf(g_fontNames[g_fontCount], sizeof(g_fontNames[0]), "Default");
                    ++g_fontCount;
                }
                // Embedded Metrophobic face: deterministic index 1, no file needed.
                if (g_fontCount < kMaxFonts) {
                    void* copy = malloc(sizeof(embedded::metrophobic_ttf));
                    if (copy) {
                        memcpy(copy, embedded::metrophobic_ttf,
                               sizeof(embedded::metrophobic_ttf));
                        ImFont* f = io.Fonts->AddFontFromMemoryTTF(
                            copy, (int)sizeof(embedded::metrophobic_ttf), 13.0f);
                        if (f) {
                            g_fonts[g_fontCount] = f;
                            snprintf(g_fontNames[g_fontCount],
                                     sizeof(g_fontNames[0]), "Metrophobic");
                            ++g_fontCount;
                        } else { OVL_ERR("embedded font load FAILED: %s", "Metrophobic"); free(copy); }
                    } else OVL_ERR("cannot copy embedded font: %s", "Metrophobic");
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
                        // directory_iterator may already yield an absolute
                        // path; never concatenate the directory twice.
                        std::string full = (!n.empty() && n[0] == '/') ? n : std::string(dir) + n;
                        const char* base = strrchr(n.c_str(), '/');
                        base = base ? base+1 : n.c_str();
                        // Compare stems: the embedded face is "Metrophobic"
                        // while a file is "Metrophobic.ttf".
                        std::string stem = base;
                        if (stem.size() > 4) stem.erase(stem.size() - 4);
                        bool duplicate = false;
                        for (int i = 0; i < g_fontCount; ++i) {
                            if (!strcasecmp(g_fontNames[i], stem.c_str())) { duplicate = true; break; }
                        }
                        if (duplicate) continue; // embedded face wins; no double Metrophobic
                        ImFont* f = io.Fonts->AddFontFromFileTTF(full.c_str(), 13.0f);
                        if (f) {
                            g_fonts[g_fontCount] = f;
                            snprintf(g_fontNames[g_fontCount], sizeof(g_fontNames[0]), "%s", base);
                            ++g_fontCount;
                        } else OVL_WARN("font load FAILED: %s", full.c_str());
                    }
                }
                deadops_ui::imgm::initialize();
                if (g_cfg.fontFace < 0 || g_cfg.fontFace >= g_fontCount) g_cfg.fontFace = 0;
                applyFontSelection();
                deadops_ui::setCloseCallback(closeFromUiUnlocked);
                // Match the configured visibility: enabled=0 starts hidden,
                // otherwise the menu renders while pad input stays gated.
                deadops_ui::setOpen(g_wantVisible.load());
            });
    } catch (const std::exception& e) {
        OVL_ERR("create() THREW std::exception: %s", e.what());
        ok = false;
    } catch (...) {
        OVL_ERR("create() THREW unknown exception");
        ok = false;
    }

    if (!ok) {
        OVL_ERR("create() returned FALSE - overlay NOT active (sigscan/hook failed?)");
        return nullptr;
    }

    initMenuAudio();
    g_initialized = true;
    g_active = true;
    return nullptr;
}

void init(const OverlayConfig& cfg) {
    installEmbeddedSfx();
    { std::lock_guard<std::mutex> lock(g_uiStateLock);
      g_cfg = cfg; }
    deadops_ui::g_repeatInitial = cfg.repeatDelayMs / 1000.0f;
    deadops_ui::g_repeatInterval = cfg.repeatRateMs / 1000.0f;
    publishPadConfig();
    // Capture the lock target from deadops.ini (e.g. 110) once at startup.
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
    g_initCancel.store(false, std::memory_order_release);
    int rc = scePthreadCreate(&g_initThread, nullptr, init_thread, nullptr,
                              "DeadOps Overlay");
    if (rc < 0) {
        OVL_ERR("init thread FAILED (rc=%d)", rc);
        return;
    }
    g_initThreadStarted = true;
}

void shutdown() {
    // The init thread can still be inside an 8-10 s delay, or inside
    // render_context::create(). Signal it, then join before touching either
    // MinHook or the render context. A detached thread made this racy.
    g_initCancel.store(true, std::memory_order_release);
    if (g_initThreadStarted) {
        scePthreadJoin(g_initThread, nullptr);
        g_initThreadStarted = false;
    }
    if (g_initialized.exchange(false)) {
        shutdownMenuAudio();
        render_context::release();
        MH_Uninitialize();
    }
    g_active = false;
}

// CIRCLE at the root menu calls this through the deadops_ui close callback.
// It mirrors the closing half of toggle(): drop visibility so the pad hook
// stops blocking game input, and persist so a restart stays closed.
// Invoked from deadops_ui::consumeInput(), which runs inside renderCallback
// while g_uiStateLock is already held. Locking again here deadlocks the render
// thread, so the callback uses the unlocked variant directly.
static void closeFromUiUnlocked() {
    g_wantVisible = false;
    g_cfg.enabled = false;
    config::set("overlay", "enabled", "0");
    config::save();
}

void toggle() {
    if (!g_active.load()) return;
    const bool want = !g_wantVisible.load();
    deadops_ui::setOpen(want);
    deadops_ui::sounds::queue(want ? deadops_ui::g_openSound
                                                 : deadops_ui::g_close);
    g_wantVisible = want;
    {
        std::lock_guard<std::mutex> lock(g_uiStateLock);
        g_cfg.enabled = want;
    }
    // Persist the choice: otherwise a restart reads the old enabled=1 and the
    // overlay comes back on even though the user closed it with the open bind.
    config::set("overlay", "enabled", want ? "1" : "0");
    config::save();
}

bool isActive() { return g_active.load(); }
int currentFontFace() { return g_cfg.fontFace; }

ImFont* fontAt(int index) {
    ImGuiIO& io = ImGui::GetIO();
    if (index < 0) return io.FontDefault;
    if (index >= g_fontCount) return g_fonts[0] ? g_fonts[0] : io.FontDefault;
    return g_fonts[index];
}

bool isVisible() { return g_active.load() && g_wantVisible.load(); }
bool allowAnalogInput() { return g_padAllowAnalog.load(std::memory_order_acquire); }

void publishPadConfig() {
    g_padBindButtons.store(g_cfg.openBind.buttons, std::memory_order_release);
    g_padBindTouches.store(g_cfg.openBind.touches, std::memory_order_release);
    g_padAllowAnalog.store(g_cfg.allowAnalog, std::memory_order_release);
}

OpenBind getOpenBind() {
    OpenBind b;
    b.buttons = g_padBindButtons.load(std::memory_order_acquire);
    b.touches = g_padBindTouches.load(std::memory_order_acquire);
    if (!b.buttons && !b.touches) { b.buttons = 0x400 | 0x1000; b.touches = 0; }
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
