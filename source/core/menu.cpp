#include "menu.hpp"
#include "headers.hpp"
#include "definitions.hpp"
#include "utilities.hpp"
#include "t7_spt.h"
#include "t8_xasset.h"
#include "t9_xasset.h"
#include "iw7_spt.h"
#include "detour.hpp"
#include "overlay.hpp"
#include "console.hpp"

#include <atomic>

#include <kernel.h>
#include <pad.h>
#include <user_service.h>

// Shutdown coordination shared with main.cpp. Defined there; the pad hook
// increments the in-flight count so stop_thread can drain hooks before it
// destroys the menu mutexes this file owns.
extern std::atomic<bool> g_shuttingDown;
extern std::atomic<int> g_inFlightHooks;

// Only OPTIONS is still handled here; all menu/overlay buttons are processed
// by overlay::handlePadInput.
constexpr uint32_t BTN_OPTIONS = SCE_PAD_BUTTON_OPTIONS; // 0x00000008

namespace menu {

// Item state is mutated from the pad hook and read from the render thread.
// A scoped guard keeps every mutation inside the same lock as the readers.
class MenuLock {
public:
    explicit MenuLock(ScePthreadMutex& m) : m_(m) { scePthreadMutexLock(&m_); }
    ~MenuLock() { scePthreadMutexUnlock(&m_); }
    MenuLock(const MenuLock&) = delete;
    MenuLock& operator=(const MenuLock&) = delete;
private:
    ScePthreadMutex& m_;
};

// Keeps stop_thread's in-flight count balanced across every early return in
// the pad hook.
class PadInFlightGuard {
public:
    PadInFlightGuard() { g_inFlightHooks.fetch_add(1, std::memory_order_acq_rel); }
    ~PadInFlightGuard() { g_inFlightHooks.fetch_sub(1, std::memory_order_acq_rel); }
    PadInFlightGuard(const PadInFlightGuard&) = delete;
    PadInFlightGuard& operator=(const PadInFlightGuard&) = delete;
};

struct ScriptItem {
    char path[512];
    char display[256];
    bool active;
    bool compiled;   // true if file has compiled GSC magic, false = source
    int configIndex;
};

static ScePthreadMutex g_menuLock;
// Separate from g_menuLock: setMessage() is called from paths that already
// hold g_menuLock, so reusing it would self-deadlock.
static ScePthreadMutex g_messageLock;
static bool g_locksInitialized = false;
static ScriptItem g_items[64];
static int g_itemCount = 0;

// Folder-scan items are rebuilt from disk on every refresh. Keep the enabled
// state beside them so a reload cannot silently re-arm a script the user
// turned off, and so nothing is injected until it is explicitly enabled.
struct PathState { char path[512]; bool enabled; };
static PathState g_pathStates[64];
static int g_pathStateCount = 0;

static bool pathEnabled(const char* path) {
    if (!path || !path[0]) return false;
    for (int i = 0; i < g_pathStateCount; ++i)
        if (!strcmp(g_pathStates[i].path, path))
            return g_pathStates[i].enabled;
    return false;
}

static void setPathEnabled(const char* path, bool enabled) {
    if (!path || !path[0]) return;
    for (int i = 0; i < g_pathStateCount; ++i) {
        if (!strcmp(g_pathStates[i].path, path)) {
            g_pathStates[i].enabled = enabled;
            return;
        }
    }
    if (g_pathStateCount >= (int)(sizeof(g_pathStates) / sizeof(g_pathStates[0]))) return;
    PathState* s = &g_pathStates[g_pathStateCount++];
    strncpy(s->path, path, sizeof(s->path) - 1);
    s->path[sizeof(s->path) - 1] = '\0';
    s->enabled = enabled;
}

static int g_selected = 0;
static bool g_inputsEnabled = true;
static uint32_t g_prevButtons = 0;
static int g_prevTouch = 0;
static bool g_initialized = false;

// scePadReadState hook
declareDetour(scePadReadState);
static int32_t (*scePadReadState_s)(int32_t handle, ScePadData* data) = nullptr;

static bool isPressed(uint32_t prev, uint32_t cur, uint32_t mask) {
    return (cur & mask) == mask && (prev & mask) != mask;
}

// Neutralize pad data so navigating the menu doesn't move/turn the character.
// Digital buttons are always swallowed. Analog sticks/triggers are only
// centered when "Analog sticks" is OFF; when ON (default) they pass through to
// the game so you can still move/aim while the menu is open.
static void blockGameInput(ScePadData* data) {
    data->buttons = 0;
    // ScePadData layout: leftStick {x,y} @ +4, rightStick {x,y} @ +6,
    // analogButtons {l2,r2} @ +8.
    if (!overlay::allowAnalogInput()) {
        uint8_t* raw = reinterpret_cast<uint8_t*>(data);
        raw[4] = 0x80; raw[5] = 0x80;   // left stick centered
        raw[6] = 0x80; raw[7] = 0x80;   // right stick centered
        raw[8] = 0;    raw[9] = 0;      // L2 / R2 released
    }
}

// Block the game's pad only while the on-screen overlay owns the controller.
static bool shouldBlockForMenu() {
    // Game input is blocked ONLY while the on-screen overlay is visible (the
    // menu owns the controller in that mode). When the overlay is hidden, game
    // input is never touched — holding LB / any button during gameplay is 100%
    // passed through to the game. The only out-of-overlay action is L1+TRIANGLE
    // to re-open, which needs no input suppression.
    return overlay::isVisible();
}

// Always writes to the log file (Release included).
static void menuLog(const char* fmt, ...) {
    char body[1024];
    va_list va;
    va_start(va, fmt);
    vsnprintf(body, sizeof(body), fmt, va);
    va_end(va);
    logPrint("[menu] ", "%s", body);
}

// Only T5/T6 ship the built-in source compiler; source files there are the
// ones that can legitimately be labelled "SRC". Every other game uses
// precompiled menus (.gscc/.gscbin) and must never show a "SRC" badge.
static bool isCompiledGsc(const char* path) {
    if (!isT5() && !isT6()) return true; // precompiled-only game: always GSC

    int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0) return false;
    uint8_t magic[8] = {0};
    ssize_t n = sceKernelRead(fd, magic, sizeof(magic));
    sceKernelClose(fd);
    if (n < 8) return false;
    return *(const uint64_t*)magic == GSC_MAGIC_T6;
}

// T5/T6 only: compile a source .gsc on demand so we can validate it and
// surface errors the moment the user turns it on (rather than silently
// failing later in the asset detour). The detour still does the real cached
// compile/inject; this is an eager validation step.
static bool compileSourceNow(const char* path, const char* name, char* status, size_t cap) {
    size_t len = 0;
    char* src = readWholeFile(path, &len, 16u * 1024u * 1024u);
    if (!src) {
        snprintf(status, cap, "compile FAILED: cannot read file");
        return false;
    }
    size_t objLen = 0;
    const void* obj = GSC_CompileT6(name, src, len, &objLen);
    bool ok = obj && objLen >= 0x40;
    GSC_CompileFree(const_cast<void*>(obj));
    if (!ok)
        snprintf(status, cap, "compile FAILED: %s", GSC_CompileError());
    else
        snprintf(status, cap, "compiled OK (%zu bytes)", objLen);
    free(src);
    return ok;
}

struct SceKernelDirentMenu {
    uint32_t d_fileno; uint16_t d_reclen; uint8_t d_type; uint8_t d_namlen; char d_name[256];
};

// Add a script file as a menu item. `sub` (when set) is the single folder
// level below the mode root, kept in the display so folder-based injection is
// visible without a deep tree.
static void addScriptFile(const char* folder, const char* sub, const char* name) {
    if (g_itemCount >= (int)(sizeof(g_items)/sizeof(g_items[0]))) return;
    ScriptItem* item = &g_items[g_itemCount++];
    snprintf(item->path, sizeof(item->path), "%s/%s", folder, name);
    item->compiled = isCompiledGsc(item->path);
    if (sub && *sub)
        snprintf(item->display, sizeof(item->display), "%s/%s [%s]", sub, name,
                 item->compiled ? "GSC" : "SRC");
    else
        snprintf(item->display, sizeof(item->display), "%s [%s]", name,
                 item->compiled ? "GSC" : "SRC");
    item->active = pathEnabled(item->path);
    item->configIndex = -1;
}

// Helper: scan one directory for script files, recording files into g_items.
// `sub` labels the folder level for the display path.
static void scanOneDirectory(const char* dir, const char* sub) {
    int dfd = sceKernelOpen(dir, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (dfd < 0) return;
    char buffer[8192];
    int bytes = sceKernelGetdents(dfd, buffer, sizeof(buffer));
    sceKernelClose(dfd);
    if (bytes <= 0) return;

    int offset = 0;
    while (offset + 8 <= bytes && g_itemCount < (int)(sizeof(g_items)/sizeof(g_items[0]))) {
        SceKernelDirentMenu* entry = (SceKernelDirentMenu*)(buffer + offset);
        if (entry->d_reclen < 8 || offset + entry->d_reclen > bytes) break;
        entry->d_name[entry->d_namlen] = '\0';
        size_t nameLen = strlen(entry->d_name);
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
            offset += entry->d_reclen; continue;
        }
        if (nameLen > 4 &&
            (!strcasecmp(entry->d_name + nameLen - 4, ".gsc") ||
             !strcasecmp(entry->d_name + nameLen - 4, ".csc") ||
             (nameLen > 5 && !strcasecmp(entry->d_name + nameLen - 5, ".gscc")))) {
            addScriptFile(dir, sub, entry->d_name);
        }
        offset += entry->d_reclen;
    }
}

// Scan the mode folder plus ONE level of subfolders. Files directly in the
// mode folder show just their name; files one level down show "subdir/name".
// Deeper nesting is not descended into (keeps the treeview to one folder level).
static void scanFolder(const char* folder) {
    // Files in the mode root.
    scanOneDirectory(folder, nullptr);
    // Files in immediate subfolders only.
    int dfd = sceKernelOpen(folder, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (dfd < 0) return;
    char buffer[8192];
    int bytes = sceKernelGetdents(dfd, buffer, sizeof(buffer));
    sceKernelClose(dfd);
    if (bytes <= 0) return;
    int offset = 0;
    while (offset + 8 <= bytes && g_itemCount < (int)(sizeof(g_items)/sizeof(g_items[0]))) {
        SceKernelDirentMenu* entry = (SceKernelDirentMenu*)(buffer + offset);
        if (entry->d_reclen < 8 || offset + entry->d_reclen > bytes) break;
        entry->d_name[entry->d_namlen] = '\0';
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
            char sub[640];
            snprintf(sub, sizeof(sub), "%s/%s", folder, entry->d_name);
            SceKernelStat st;
            if (sceKernelStat(sub, &st) >= 0 && SCE_KERNEL_S_ISDIR(st.st_mode))
                scanOneDirectory(sub, entry->d_name);
        }
        offset += entry->d_reclen;
    }
}

void refresh() {
    if (!g_game) return;
    static int s_lastLoggedCount = -1;
    scePthreadMutexLock(&g_menuLock);
    int oldSelected = g_selected;
    g_itemCount = 0;

    if (isT7()) {
        t7_spt::reloadConfig();
        int n = t7_spt::getMenuCount();
        for (int i = 0; i < n && g_itemCount < (int)(sizeof(g_items)/sizeof(g_items[0])); ++i) {
            const t7_spt::ConfigMenu* m = t7_spt::getMenu(i);
            if (!m) continue;
            ScriptItem* item = &g_items[g_itemCount++];
            item->compiled = isCompiledGsc(m->dataPath);
            const char* modeTag = "?";
            if (m->mode == t7_spt::T7_MODE_MP) modeTag = "MP";
            else if (m->mode == t7_spt::T7_MODE_SP) modeTag = "SP";
            else if (m->mode == t7_spt::T7_MODE_ZM) modeTag = "ZM";
            else modeTag = item->compiled ? "GSC" : "SRC";
            snprintf(item->display, sizeof(item->display), "%s [%s]", m->name, modeTag);
            snprintf(item->path, sizeof(item->path), "%s", m->dataPath);
            item->active = t7_spt::isApplied(i);
            item->configIndex = i;
        }
    } else if (isT8()) {
        t8::reloadConfig();
        int n = t8::getCount();
        for (int i = 0; i < n && g_itemCount < (int)(sizeof(g_items)/sizeof(g_items[0])); ++i) {
            const t8::ConfigScript* s = t8::get(i);
            if (!s) continue;
            ScriptItem* item = &g_items[g_itemCount++];
            item->compiled = isCompiledGsc(s->dataPath);
            snprintf(item->display, sizeof(item->display), "%s [%s]", s->name,
                     item->compiled ? "GSC" : "SRC");
            snprintf(item->path, sizeof(item->path), "%s", s->dataPath);
            item->active = t8::isApplied(i);
            item->configIndex = i;
        }
    } else if (isT9()) {
        t9::reloadConfig();
        int n = t9::getCount();
        for (int i = 0; i < n && g_itemCount < (int)(sizeof(g_items)/sizeof(g_items[0])); ++i) {
            const t9::ConfigScript* s = t9::get(i);
            if (!s) continue;
            ScriptItem* item = &g_items[g_itemCount++];
            item->compiled = isCompiledGsc(s->dataPath);
            const char* modeTag = s->mode == t9::MODE_MP ? "MP" : "ZM";
            snprintf(item->display, sizeof(item->display), "%s [%s]", s->name, modeTag);
            snprintf(item->path, sizeof(item->path), "%s", s->dataPath);
            item->active = t9::isApplied(i);
            item->configIndex = i;
        }
    } else if (isIw7()) {
        iw7::reloadConfig();
        int n = iw7::getCount();
        for (int i = 0; i < n && g_itemCount < (int)(sizeof(g_items)/sizeof(g_items[0])); ++i) {
            const iw7::ConfigScript* s = iw7::get(i);
            if (!s) continue;
            ScriptItem* item = &g_items[g_itemCount++];
            item->compiled = isCompiledGsc(s->dataPath);
            snprintf(item->display, sizeof(item->display), "%s [%s]", s->name,
                     s->mode == iw7::MODE_MP ? "MP" : "ZM");
            snprintf(item->path, sizeof(item->path), "%s", s->dataPath);
            // IW7: derive the real injected state from the injector so the ON/OFF
            // badge and the CROSS smart-toggle stay correct across refresh/open.
            item->active = iw7::isApplied(i);
            item->configIndex = i;
        }
    } else {
        scanFolder(g_game->folder);
    }
    // Preserve the highlight across refresh (CIRCLE). Resetting to 0 made the
    // GUI jump to the top on every refresh. Keep it if still in range.
    if (g_itemCount > 0 && oldSelected >= 0 && oldSelected < g_itemCount)
        g_selected = oldSelected;
    else
        g_selected = 0;

    // Only log the menu count when it actually changes — refresh runs on every
    // CIRCLE press, so logging unconditionally flooded the log.
    if (g_itemCount != s_lastLoggedCount) {
        menuLog("%d menu(s) configured", g_itemCount);
        s_lastLoggedCount = g_itemCount;
    }
    scePthreadMutexUnlock(&g_menuLock);
}

// Sync every item's ON/OFF badge with the live injector state. Needed because
// applying one menu restores any other active menu (single-slot games), and
// because config reload re-parses the config `enabled` flag.
// Caller must hold g_menuLock. The suffix makes nested locking obvious.
static void syncAppliedStatesLocked() {
    for (int i = 0; i < g_itemCount; ++i) {
        int ci = g_items[i].configIndex;
        if (ci < 0) continue;
        if (isT7()) g_items[i].active = t7_spt::isApplied(ci);
        else if (isT8()) g_items[i].active = t8::isApplied(ci);
        else if (isT9()) g_items[i].active = t9::isApplied(ci);
        else if (isIw7()) g_items[i].active = iw7::isApplied(ci);
        setPathEnabled(g_items[i].path, g_items[i].active);
    }
}

static void injectSelected() {
    MenuLock lock(g_menuLock);
    if (g_itemCount == 0 || g_selected >= g_itemCount) return;
    ScriptItem* item = &g_items[g_selected];
    if (isT7() && item->configIndex >= 0) {
        t7_spt::logSlotStatus();
        char status[128];
        bool ok = t7_spt::applyMenu(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
    } else if (isT8() && item->configIndex >= 0) {
        t8::logStatus();
        char status[128];
        bool ok = t8::apply(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
    } else if (isT9() && item->configIndex >= 0) {
        t9::logStatus();
        char status[128];
        bool ok = t9::apply(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
    } else if (isIw7() && item->configIndex >= 0) {
        iw7::logStatus();
        char status[128];
        bool ok = iw7::apply(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
    } else {
        // T5/T6 folder-scan mode. If this is an uncompiled source file, compile
        // it now so we catch syntax errors immediately and give real feedback.
        // The asset detour will do the cached compile/inject when the game asks
        // for the script.
        if (!item->compiled) {
            char status[256];
            const char* base = strrchr(item->path, '/');
            base = base ? base + 1 : item->path;
            bool ok = compileSourceNow(item->path, base, status, sizeof(status));
            item->active = ok;
            setPathEnabled(item->path, item->active);
            if (ok) item->compiled = true;
            menuLog("inject %s: %s", item->display, status);
            return;
        }
        item->active = true;
        setPathEnabled(item->path, true);
        menuLog("enabled: %s", item->display);
    }
}

static void unloadSelected() {
    MenuLock lock(g_menuLock);
    if (g_itemCount == 0 || g_selected >= g_itemCount) return;
    ScriptItem* item = &g_items[g_selected];
    if (isT7() && item->configIndex >= 0) {
        bool ok = t7_spt::unapplyMenu(item->configIndex);
        syncAppliedStatesLocked();
        menuLog("unload %s: %s", item->display, ok ? "OK" : "FAILED");
    } else if (isT8() && item->configIndex >= 0) {
        bool ok = t8::unapply(item->configIndex);
        syncAppliedStatesLocked();
        menuLog("unload %s: %s", item->display, ok ? "OK" : "FAILED");
    } else if (isT9() && item->configIndex >= 0) {
        bool ok = t9::unapply(item->configIndex);
        syncAppliedStatesLocked();
        menuLog("unload %s: %s", item->display, ok ? "OK" : "FAILED");
    } else if (isIw7() && item->configIndex >= 0) {
        bool ok = iw7::unapply(item->configIndex);
        syncAppliedStatesLocked();
        menuLog("unload %s: %s", item->display, ok ? "OK" : "FAILED");
    } else {
        item->active = false;
        setPathEnabled(item->path, false);
        menuLog("disabled: %s", item->display);
    }
}

// Hooked scePadReadState — called by the game with its own handle/data.
// (Named scePadReadState_h to match the createDetour macro.)
static int32_t scePadReadState_h(int32_t handle, ScePadData* data) {
    PadInFlightGuard inFlight;
    int32_t ret = scePadReadState_s(handle, data);
    if (ret < 0 || !data) return ret;

    // Once shutdown starts, stop touching menu/overlay state (their mutexes
    // are about to be destroyed). The real pad state still passes through.
    if (g_shuttingDown.load(std::memory_order_acquire) || !g_initialized) return ret;

    console::tick(); // always runs, even if overlay rendering is stalled
    if (isT7()) t7_spt::tick(); // silently re-resolve the SPT slot until ready

    uint32_t buttons = data->buttons;

    // Touch-point count (0-2) from the DS4 touch pad, for touch-aware binds.
    const int touchNum = data->touchData.touchNum;

    // All menu actions live INSIDE the overlay (game input is blocked while
    // it's visible), so they use plain buttons with no L1 modifier.
    // While hidden, only the configurable open bind re-opens the menu.
    const bool ovlVisible = overlay::isVisible();

    // The open bind is a true toggle: rising edge opens when hidden and
    // closes when visible. Checked in one place so it behaves identically.
    bool bindNow = overlay::isOpenBindPressed(buttons, touchNum);
    bool bindBefore = overlay::isOpenBindPressed(g_prevButtons, g_prevTouch);
    bool bindEdge = bindNow && !bindBefore;

    // T9 injection is now driven from the ImGui overlay (Scripts tab), same as
    // the other games. The old T2 two-finger "inject without GUI" fallback was
    // removed - it conflicted with the overlay's input and is no longer needed.

    if (bindEdge && overlay::isActive()) {
        overlay::toggle(); // open <-> close with the same combo
    }
    else if (ovlVisible) {
        // The overlay owns all input while visible (tabs, config, actions).
        if (isPressed(g_prevButtons, buttons, BTN_OPTIONS)) {
            g_inputsEnabled = !g_inputsEnabled;
            menuLog("menu input listening %s", g_inputsEnabled ? "ON" : "OFF");
        } else if (g_inputsEnabled) {
            overlay::handlePadInput(buttons, g_prevButtons, touchNum);
        }
    }

    // Swallow pad state while the overlay owns the controller so navigating
    // the menu doesn't also move/turn the character. Edge detection above uses
    // the real (unblocked) buttons captured before this point.
    if (shouldBlockForMenu()) {
        blockGameInput(data);
    }

    g_prevButtons = buttons;
    g_prevTouch = touchNum;
    return ret;
}

bool isPathActive(const char* path) {
    // Fail closed: an asset the user never enabled in the menu must not be
    // injected just because it was not in the scanned item list.
    if (!path || !path[0]) return false;
    scePthreadMutexLock(&g_menuLock);
    for (int i = 0; i < g_itemCount; ++i) {
        if (!strcasecmp(path, g_items[i].path)) {
            bool active = g_items[i].active;
            scePthreadMutexUnlock(&g_menuLock);
            return active;
        }
    }
    bool active = pathEnabled(path);
    scePthreadMutexUnlock(&g_menuLock);
    return active;
}

void initLock() {
    if (g_locksInitialized) return;
    scePthreadMutexInit(&g_menuLock, nullptr, "Menu");
    scePthreadMutexInit(&g_messageLock, nullptr, "MenuMsg");
    g_locksInitialized = true;
}

void init() {
    // g_menuLock is initialised by initLock(), called early in start_thread
    // before any detour can reach isPathActive(). Do NOT re-init here.
    refresh();

    createDetour(scePadReadState, (uint64_t)(uintptr_t)scePadReadState);
    if (scePadReadState_s)
        menuLog("scePadReadState hooked (orig=%p)", (void*)scePadReadState_s);
    else
        menuLog("scePadReadState hook FAILED");

    g_initialized = true;
    menuLog("init OK");
}

void beginShutdown() {
    g_initialized = false;
    removeDetour(scePadReadState);
}

void shutdown() {
    if (!g_locksInitialized) return;
    scePthreadMutexDestroy(&g_menuLock);
    scePthreadMutexDestroy(&g_messageLock);
    g_locksInitialized = false;
}

// ---- Overlay-facing state API -------------------------------------------

int overlayCount() {
    scePthreadMutexLock(&g_menuLock);
    int n = g_itemCount;
    scePthreadMutexUnlock(&g_menuLock);
    return n;
}

void overlayItem(int i, OverlayItem& out) {
    scePthreadMutexLock(&g_menuLock);
    if (i >= 0 && i < g_itemCount) {
        out.display = g_items[i].display;
        out.path = g_items[i].path;
        out.active = g_items[i].active;
        out.compiled = g_items[i].compiled;
    } else {
        out.display = "";
        out.path = "";
        out.active = false;
        out.compiled = false;
    }
    scePthreadMutexUnlock(&g_menuLock);
}

int overlaySelected() {
    scePthreadMutexLock(&g_menuLock);
    int s = g_itemCount > 0 ? g_selected : -1;
    scePthreadMutexUnlock(&g_menuLock);
    return s;
}

int overlayMove(int delta) {
    scePthreadMutexLock(&g_menuLock);
    if (g_itemCount > 0) {
        g_selected = (g_selected + delta % g_itemCount + g_itemCount) % g_itemCount;
    }
    int s = g_itemCount > 0 ? g_selected : -1;
    scePthreadMutexUnlock(&g_menuLock);
    return s;
}

// Last action message shown in the overlay status bar.
static char g_lastMessage[192] = "Ready";
static void setMessage(const char* fmt, ...) {
    char body[192];
    va_list va; va_start(va, fmt);
    vsnprintf(body, sizeof(body), fmt, va);
    va_end(va);
    // Pad thread writes here; overlay render thread reads in
    // overlayLastMessage(). Dedicated lock avoids g_menuLock re-entrancy.
    scePthreadMutexLock(&g_messageLock);
    snprintf(g_lastMessage, sizeof(g_lastMessage), "%s", body);
    scePthreadMutexUnlock(&g_messageLock);
}

void overlayInject() {
    int idx = overlaySelected();
    char name[256] = "?";
    if (idx >= 0) {
        scePthreadMutexLock(&g_menuLock);
        snprintf(name, sizeof(name), "%s", g_items[idx].display);
        scePthreadMutexUnlock(&g_menuLock);
    }
    injectSelected();
    bool ok = false;
    if (idx >= 0) {
        scePthreadMutexLock(&g_menuLock);
        ok = g_items[idx].active;
        scePthreadMutexUnlock(&g_menuLock);
    }
    setMessage("Inject %s : %s", name, ok ? "OK" : "FAILED");
}

void overlayUnload() {
    int idx = overlaySelected();
    char name[256] = "?";
    if (idx >= 0) {
        scePthreadMutexLock(&g_menuLock);
        snprintf(name, sizeof(name), "%s", g_items[idx].display);
        scePthreadMutexUnlock(&g_menuLock);
    }
    unloadSelected();
    setMessage("Unload %s", name);
}

void overlayToggleActive() {
    bool active = false;
    int idx = overlaySelected();
    if (idx >= 0) {
        scePthreadMutexLock(&g_menuLock);
        active = g_items[idx].active;
        scePthreadMutexUnlock(&g_menuLock);
    }
    if (active) overlayUnload();
    else overlayInject();
}

void overlayRefresh() {
    refresh();
    setMessage("List refreshed (%d script(s))", overlayCount());
}

void overlayLastMessage(char* out, int cap) {
    if (!out || cap <= 0) return;
    scePthreadMutexLock(&g_messageLock);
    snprintf(out, cap, "%s", g_lastMessage);
    scePthreadMutexUnlock(&g_messageLock);
}

void overlaySetStatus(const char* msg) {
    if (msg) setMessage("%s", msg);
}

void overlayStatus(char* out, int cap) {
    if (!out || cap <= 0) return;
    const char* label = g_game ? g_game->label : "NONE";
    const char* folder = g_game ? g_game->folder : "";
    snprintf(out, cap, "Game: %s   Folder: %s", label, folder);
}

} // namespace menu
