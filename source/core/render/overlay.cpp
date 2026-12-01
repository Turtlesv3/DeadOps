#include "overlay.hpp"
#include "../app/thread_util.hpp"
#include "t7_spt.h"
#include "../app/offsets.hpp"
#include "../app/menu.hpp"
#include "../ui/menu.hpp"
#include "../ui/options.hpp"
#include "../ui/imgm_menu.hpp"
#include "../app/utilities.hpp"
#include "fov.hpp"
#include "../../games/t7/t7_control.hpp"
#include "console.hpp"
#include "iw7_spt.h"
#include "../config/config.hpp"
#include "../app/embedded_assets.hpp"
#include "../session/session_info.hpp"
#include "../session/forcehost.hpp"
#include "../session/weapon.hpp"
#include "../session/lobby.hpp"
#include "gui_audio.hpp"
#include "../config/gui_config.hpp"
#include "gui_fonts.hpp"

// Render backend public API (pulls in ImGui + utility headers).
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

extern std::atomic<bool> g_shuttingDown;

#define OVL_LOG(fmt, ...) DO_INFO("overlay", fmt, ##__VA_ARGS__)
#define OVL_WARN(fmt, ...) DO_WARN("overlay", fmt, ##__VA_ARGS__)
#define OVL_ERR(fmt, ...) DO_ERR("overlay", fmt, ##__VA_ARGS__)

void deadops_hook_log(const char* msg) { if (msg) DO_INFO("render", "%s", msg); }

// The render backend reports create()/frame stages through weak hooks. Stages are
// DEBUG events (ring-buffered in release); anything prefixed FAIL is an ERROR
// and is written to log.txt immediately.
extern "C" void deadops_rc_log(const char* msg) {
    if (!msg) return;
    if (!strncmp(msg, "FAIL:", 5)) DO_ERR("render", "%s", msg);
    else DO_INFO("render", "%s", msg);
}

extern "C" void deadops_rc_error(const char* msg) {
    if (msg) DO_ERR("render", "%s", msg);
}

namespace overlay {

static std::atomic<bool> g_active{false};
std::atomic<bool> g_wantVisible{true};

static void closeFromUiUnlocked();

// Flip callbacks can already be inside renderCallback when shutdown starts.
// Count them so release() is not called underneath a live frame.
static std::atomic<int> g_renderInFlight{0};
struct RenderInFlightGuard {
    RenderInFlightGuard() { g_renderInFlight.fetch_add(1, std::memory_order_acq_rel); }
    ~RenderInFlightGuard() { g_renderInFlight.fetch_sub(1, std::memory_order_acq_rel); }
    RenderInFlightGuard(const RenderInFlightGuard&) = delete;
    RenderInFlightGuard& operator=(const RenderInFlightGuard&) = delete;
};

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

// Draw a PlayStation-style button glyph as vector shapes (no font glyphs
// needed): cross=X, circle=O, square=box, triangle=^, dpad arrows.
enum PadGlyph { PAD_X, PAD_O, PAD_SQUARE, PAD_TRIANGLE, PAD_LR, PAD_UPDOWN, PAD_LEFTRIGHT, PAD_R3 };


struct PadHint { const char* label; PadGlyph glyph; ImVec4 color; };

// One row of button hints, identical in style to the Scripts tab. Chips wrap
// to the next line instead of running off the edge of a narrow window.

// Single-line text that can never spill past the window edge. Long strings get
// a trailing "..." instead of wrapping and eating list space.

// Horizontal gradient bar made of thin rects (works with any ImGui build).

// Section label with an accent underline Rule.


bool g_sizeDirty = false;

bool g_fovFromConfig = false; // apply saved FOV once at init

static void renderCallback(int flipIndex) {
    RenderInFlightGuard inFlight;
    if (g_shuttingDown.load(std::memory_order_acquire)) return;

        // Compare-and-swap: several flip hooks can fire for the same buffer on
    // different threads. A plain load-then-store lets both draw the frame.
    // The three flip hooks pass different indices for the same physical
    // frame, so dedup on a short time window instead of the buffer index.
    static std::atomic<uint64_t> s_lastDrawUs{0};
    const uint64_t us = sceKernelGetProcessTime();
    uint64_t prev = s_lastDrawUs.load(std::memory_order_acquire);
    if (us - prev < 4000ULL) return;
    while (!s_lastDrawUs.compare_exchange_weak(prev, us,
            std::memory_order_acq_rel, std::memory_order_acquire)) {
        if (us - prev < 4000ULL) return;
    }

    std::lock_guard<std::mutex> uiLock(g_uiStateLock);

    // One-time confirmation that the flip hook is actually driving frames.
    static bool s_loggedFirstFrame = false;
    if (!s_loggedFirstFrame) {
        s_loggedFirstFrame = true;
        if (isDebugLogEnabled()) dbgPrint("[overlay] first frame rendered (flipIndex=%d)", flipIndex);
    }
    // BO3 script parsing is deferred until the game has actually rendered a
    // frame; doing it during module_start stalls loading and can find an empty
    // ScriptParseTree pool.
    static bool s_t7SptStarted = false;
    if (isT7() && !s_t7SptStarted) {
        s_t7SptStarted = true;
        if (getBaseAddress() && getModuleSize() &&
            !t7_spt::init(getBaseAddress(), (size_t)getModuleSize()))
            DO_ERR("overlay", "T7 SPT init failed after first frame");
    }

    // The GNM backend resets io.FontDefault to Fonts[0] after the font
    // callback; re-apply the configured face once on the first frame.
    {
        static bool s_fontReapplied = false;
        if (!s_fontReapplied) { s_fontReapplied = true; applyFontSelection(); }
    }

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
    // Never reload underneath unsaved row edits or an open menu.
    if (!deadops_ui::g_open && !configIsDirty())
        config::reloadIfChanged();
    // config::init() already bumped revision before the first frame; do not
    // re-read the whole config on that first frame.
    static uint64_t s_lastCfgRev = config::revision();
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
    static uint64_t s_kickAt = 0;
    if (nowUs >= s_kickAt) {
        weapon::tickKick();
        s_kickAt = nowUs + 50000; // 50 ms, faster than the fastest fire rate
    }
    if (nowUs >= s_weaponAt) {
        weapon::enforce();
        s_weaponAt = nowUs + 1000000;
    }

    // Nothing to composite while hidden: no ImGui frame, no DCB injection.
    // FOV/config/weapon maintenance above still runs on every flip.
    const bool wantsDraw = g_wantVisible.load(std::memory_order_acquire) ||
                           g_cfg.infoOverlay || deadops_ui::hasToasts();
    if (!wantsDraw) return;

    if (render_context::pending_dcb()) render_context::submit_pending_dcb();
    if (!render_context::begin_frame(flipIndex)) return;
    render_context::update_frame();

    // State is consumed even while hidden: close requests post req=2 and
    // reset the menu stack. The single window also animates toasts.
    deadops_ui::imgm::draw();

    // Persistent lobby info panel. Drawn straight into ImGui's background
    // draw list with the same base face as the menu, so it cannot be hidden
    // by a collapsed window or a mismatched default font.
    if (g_cfg.infoOverlay) {
        const bool netTitle = g_game &&
            (g_game->id == T6_ZM || g_game->id == T6_MP || isT5() || isIw7());
        if (netTitle) {
            static uint64_t s_infoAt = 0;
            if (nowUs >= s_infoAt) {
                session::refresh();
                s_infoAt = nowUs + 1000000;
            }
            const session::Info& si = session::get();

            ImFont* font = overlay::primaryFont();
            if (!font) font = ImGui::GetIO().FontDefault;
            if (font) {
                const float fs = std::max(14.0f, g_cfg.fontSize);
                const float pad = 12.0f;
                const float lh = fs * 1.30f;
                const float gap = 14.0f;
                static const char* const labels[6] = {
                    "HOST", "MAP", "MODE", "PLAYERS", "GAME", "FH"
                };
                char values[6][128];
                snprintf(values[0], sizeof(values[0]), "%s", si.host[0] ? si.host : "n/a");
                snprintf(values[1], sizeof(values[1]), "%s", si.map[0] ? si.map : "n/a");
                snprintf(values[2], sizeof(values[2]), "%s", si.mode[0] ? si.mode : "n/a");
                snprintf(values[3], sizeof(values[3]), "%d", si.players);
                snprintf(values[4], sizeof(values[4]), "%s", g_game ? g_game->label : "n/a");
                snprintf(values[5], sizeof(values[5]), "%s", forcehost::status());

                float labelW = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, "LOBBY INFO").x;
                float valueW = 0.0f;
                for (int i = 0; i < 6; ++i) {
                    labelW = std::max(labelW, font->CalcTextSizeA(fs, FLT_MAX, 0.0f, labels[i]).x);
                    valueW = std::max(valueW, font->CalcTextSizeA(fs, FLT_MAX, 0.0f, values[i]).x);
                }
                const float width = pad * 2.0f + labelW + gap + valueW;
                const float height = pad * 2.0f + lh * 7.0f;
                const ImVec2 origin(20.0f, 20.0f);
                ImDrawList* dl = ImGui::GetBackgroundDrawList();
                dl->AddRectFilled(origin, origin + ImVec2(width, height),
                                  IM_COL32(8, 8, 10, 235), 5.0f);
                dl->AddRect(origin, origin + ImVec2(width, height),
                            IM_COL32(150, 40, 40, 220), 5.0f, 0, 1.0f);
                deadops_ui::imgm::drawText(dl, "LOBBY INFO",
                    origin + ImVec2(pad, pad), fs, IM_COL32(225, 185, 90, 255));
                const float valueX = pad + labelW + gap;
                for (int i = 0; i < 6; ++i) {
                    const float y = pad + lh * (i + 1);
                    deadops_ui::imgm::drawText(dl, labels[i],
                        origin + ImVec2(pad, y), fs, IM_COL32(135, 140, 150, 255));
                    deadops_ui::imgm::drawText(dl, values[i],
                        origin + ImVec2(valueX, y), fs, IM_COL32(240, 240, 240, 255));
                }

                static bool s_loggedPanel = false;
                if (!s_loggedPanel) {
                    s_loggedPanel = true;
                    DO_DBG("overlay", "lobby panel %.0fx%.0f fs=%.0f host=%.24s players=%d fh=%s",
                            width, height, fs, si.host, si.players, values[5]);
                }
            }
        }
    }

    render_context::end_frame();
}

// Background init: create() may wait up to 20s for the game to create the
// video-out handle. A joinable worker keeps module_start non-blocking while
// letting shutdown cancel and join it before touching the hook library.
static void* init_thread(void*) {
    // T9 / Cold War uses GNM flip detours like the other supported games.
    // The renderer now runs on every title; the optional delay only waits for
    // the game to finish setting up its video-out handle.
    if (isT9()) {
        // Cold War must finish building its video-out/command buffers before
        // any GNM flip hook is installed. A zero delay crashes the game, so
        // enforce a floor even when the ini asks for none.
        const uint32_t t9Delay = g_cfg.t9DelayMs < 10000
                                     ? 10000u
                                     : (uint32_t)g_cfg.t9DelayMs;
        OVL_LOG("T9: waiting %u ms before renderer init", t9Delay);
        sceKernelUsleep((uint64_t)t9Delay * 1000);
        if (g_initCancel.load(std::memory_order_acquire)) return nullptr;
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
    bool mhOk = false;
    if (mh != MH_OK) {
        OVL_ERR("MH_Initialize FAILED: %d", (int)mh);
        g_active = false;
        return nullptr;
    }
    mhOk = true;
    if (g_initCancel.load(std::memory_order_acquire)) {
        MH_Uninitialize();
        return nullptr;
    }
    // BO2 may flip through the plain GNM path, the Workload path, or directly
    // through sceVideoOutSubmitFlip depending on SDK/runtime. Enable all three
    // so our callback fires regardless; a per-frame dedup guard below prevents
    // double-drawing if more than one path is taken in a single frame.
    // Composite the overlay by injecting its DCB into the game's submit batch.
    const uint32_t flags = HookFlip | HookFlipForWorkload | HookFlipVideoOut
                         | FunctionImGui | InjectDCB;

    bool ok = false;
    if (g_initCancel.load(std::memory_order_acquire)) {
        MH_Uninitialize();
        return nullptr;
    }
    // A sigscan or video-out handle can be unavailable for a few seconds after
    // the game starts. Retry instead of leaving the menu dead for the session.
    for (int attempt = 0; attempt < 10 && !ok; ++attempt) {
        if (g_initCancel.load(std::memory_order_acquire)) break;
        try {
            ok = render_context::create(
                flags,
                renderCallback,
                [](ImGuiIO& io) {
                    fontsLoad(io);

                    deadops_ui::imgm::initialize();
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
        if (!ok && attempt < 9)
            sceKernelUsleep(500000);
    }

    if (!ok) {
        OVL_ERR("create() returned FALSE - overlay NOT active (sigscan/hook failed?)");
        if (mhOk) MH_Uninitialize();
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
    applyLiveTheme(cfg.opacity);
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
        if (isT7()) t7_control::setFov(g_cfg.fov);
    }
    // "enabled=0" now means "start hidden" — the renderer still initializes so
    // the configurable open bind can bring the menu up during gameplay.
    g_wantVisible = g_cfg.enabled;
    g_initCancel.store(false, std::memory_order_release);
    if (!thread_util::spawn(&g_initThread, init_thread, nullptr, "DeadOps Overlay")) {
        OVL_ERR("init thread FAILED");
        return;
    }
    g_initThreadStarted = true;
}

void shutdown() {
    // The init thread can still be inside an 8-10 s delay, or inside
    // render_context::create(). Signal it, then join before touching either
    // hook library or the render context. A detached thread made this racy.
    g_initCancel.store(true, std::memory_order_release);
    if (g_initThreadStarted) {
        scePthreadJoin(g_initThread, nullptr);
        g_initThreadStarted = false;
    }
    // Wait for any flip callback already inside renderCallback before release
    // tears down its context and allocators.
    for (int i = 0; i < 2000 && g_renderInFlight.load(std::memory_order_acquire) != 0; ++i)
        sceKernelUsleep(1000);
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
// Invoked from deadops_ui::imgm::pumpMenuInput(), which runs inside
// renderCallback while g_uiStateLock is already held. Locking again here
// deadlocks the render thread, so the callback uses the unlocked variant.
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
    // An empty or malformed bind must never lock the user out of the menu.
    if (!b.buttons && !b.touches) { b.buttons = 0x400 | 0x1000; b.touches = 0; }
    return b;
}

// True if the current pad state satisfies the configured open bind:
// all required digital buttons pressed AND (if touches>0) enough touch points.
bool isOpenBindPressed(uint32_t buttons, int touchNum) {
    OpenBind b = getOpenBind();
    if (b.buttons && (buttons & b.buttons) != b.buttons) return false;
    if (b.touches && touchNum < b.touches) return false;
    // A touch-only bind still needs at least one touch in the current frame.
    if (!b.buttons && !touchNum) return false;
    return true;
}

} // namespace overlay
