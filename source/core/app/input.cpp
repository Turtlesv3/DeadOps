#include "menu.hpp"
#include "../app/thread_util.hpp"
#include "headers.hpp"
#include "../config/config.hpp"
#include "definitions.hpp"
#include "utilities.hpp"
#include "t7_spt.h"
#include "t8_xasset.h"
#include "t9_xasset.h"
#include "iw7_spt.h"
#include "detour.hpp"
#include "../render/overlay.hpp"
#include "console.hpp"

#include "../ui/menu.hpp"

#include <atomic>

#include <kernel.h>
#include <pad.h>
#include <user_service.h>


#include <liborbisrender.h>

// Shutdown coordination shared with main.cpp. Defined there; the pad hook
// increments the in-flight count so stop_thread can drain hooks before it
// destroys the menu mutexes this file owns.
extern std::atomic<bool> g_shuttingDown;
extern std::atomic<int> g_inFlightHooks;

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
    bool group;      // T5/T6: one toggle drives every file in the mode tree
    int configIndex;
};

static ScePthreadMutex g_menuLock;
// Separate from g_menuLock: setMessage() is called from paths that already
// hold g_menuLock, so reusing it would self-deadlock.
static ScePthreadMutex g_messageLock;
static void setMessage(const char* fmt, ...);
static bool g_locksInitialized = false;
static ScriptItem g_items[256];
static int g_itemCount = 0;

// Folder-scan items are rebuilt from disk on every refresh. Keep the enabled
// state beside them so a reload cannot silently re-arm a script the user
// turned off, and so nothing is injected until it is explicitly enabled.
struct PathState { char path[512]; bool enabled; };
static PathState g_pathStates[256];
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
// One shared previous-frame snapshot. Both pad producers exchange it so a
// handoff cannot synthesize a rising edge from the other source's history.
static std::atomic<uint32_t> g_prevButtons{0};
static std::atomic<int> g_prevTouch{0};
static std::atomic<bool> g_initialized{false};

// scePadReadState hook
declareDetour(scePadReadState);
static int32_t (*scePadReadState_s)(int32_t handle, ScePadData* data) = nullptr;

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
// Buttons that closed the menu are swallowed until they are physically
// released, so CIRCLE (or the open bind) cannot leak into the game on the
// frame after the overlay hides.
static uint32_t g_swallowMask = 0;
static int g_swallowTouch = 0;

static bool shouldBlockForMenu() {
    // Game input is blocked ONLY while the on-screen overlay is visible (the
    // menu owns the controller in that mode). When the overlay is hidden, game
    // input is never touched - holding LB / any button during gameplay is 100%
    // passed through to the game; only the configurable open bind re-opens.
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

// T5/T6: the whole source tree is driven by ONE menu toggle. The scan
// collects every discovered script path here; enabling the group flags all of
// them active so the asset detour compiles/injects each file when the game
// asks for it. No per-file enable/disable in the GUI.
static char g_groupPaths[256][512];
static int g_groupPathCount = 0;
static bool g_inGroupFolder = false;

// First-level folder name to drop when turning a file's location into an engine
// asset path. Menu/root folders get dropped; real asset roots (maps, scripts,
// ...) are kept because the game requests those paths verbatim.
static char g_groupStrip[128] = { 0 };

struct GroupOverride { char asset[512]; char disk[512]; };
static GroupOverride g_groupOverrides[256];
static int g_groupOverrideCount = 0;

static bool isAssetRootFolder(const char* n) {
    static const char* kRoots[] = {
        "maps", "scripts", "ui", "materials", "localization",
        "weapons", "xmodel", "xanim", "fx", "sound"
    };
    for (const char* r : kRoots)
        if (!strcasecmp(n, r)) return true;
    return false;
}

// The engine asks for script assets without the file extension ("maps/
// mod_cabcon/_load_utilies"), while our override table stores the disk name
// with ".gsc"/".csc". Compare on the normalized stem so both forms resolve,
// and treat "\\" and "/" as the same separator.
static bool sameAssetName(const char* a, const char* b) {
    if (!a || !b) return false;
    auto stemLen = [](const char* s) {
        size_t n = strlen(s);
        static const char* exts[] = { ".gscc", ".gsc", ".csc" };
        for (const char* e : exts) {
            size_t m = strlen(e);
            if (n >= m && !strcasecmp(s + n - m, e)) { n -= m; break; }
        }
        return n;
    };
    size_t na = stemLen(a), nb = stemLen(b);
    if (na != nb) return false;
    for (size_t i = 0; i < na; ++i) {
        char ca = a[i] == '\\' ? '/' : a[i];
        char cb = b[i] == '\\' ? '/' : b[i];
        if (tolower((unsigned char)ca) != tolower((unsigned char)cb)) return false;
    }
    return true;
}

bool getGroupOverride(const char* assetName, char* out, int cap) {
    if (!assetName || !out || cap <= 0) return false;
    // refresh() rebuilds this table on the pad hook; the DB hook reads it
    // here. Keep count and entries from the same generation.
    scePthreadMutexLock(&g_menuLock);
    for (int i = 0; i < g_groupOverrideCount; ++i) {
        if (sameAssetName(g_groupOverrides[i].asset, assetName)) {
            snprintf(out, (size_t)cap, "%s", g_groupOverrides[i].disk);
            scePthreadMutexUnlock(&g_menuLock);
            return true;
        }
    }
    scePthreadMutexUnlock(&g_menuLock);
    return false;
}

// Add a script file as a menu item. Files under "maps" feed the all-in-one
// group; root files become individual options (entry script only).
static void addScriptFile(const char* folder, const char* sub, const char* name) {
    char full[512];
    snprintf(full, sizeof(full), "%s/%s", folder, name);

    if (g_inGroupFolder) {
        if (g_groupPathCount < (int)(sizeof(g_groupPaths)/sizeof(g_groupPaths[0]))) {
            strncpy(g_groupPaths[g_groupPathCount], full, sizeof(g_groupPaths[0]) - 1);
            g_groupPaths[g_groupPathCount][sizeof(g_groupPaths[0]) - 1] = '\0';
            ++g_groupPathCount;
        }
        // Derive the engine asset path from the structure inside this folder.
        const char* rel = sub ? sub : "";
        size_t stripLen = strlen(g_groupStrip);
        char assetRel[512];
        if (stripLen && !strncasecmp(rel, g_groupStrip, stripLen) &&
            rel[stripLen] == '/')
            snprintf(assetRel, sizeof(assetRel), "%s/%s", rel + stripLen + 1, name);
        else
            snprintf(assetRel, sizeof(assetRel), "%s%s%s", rel, rel[0] ? "/" : "", name);

        if (g_groupOverrideCount < (int)(sizeof(g_groupOverrides)/sizeof(g_groupOverrides[0]))) {
            GroupOverride* o = &g_groupOverrides[g_groupOverrideCount++];
            snprintf(o->asset, sizeof(o->asset), "%s", assetRel);
            snprintf(o->disk, sizeof(o->disk), "%s", full);
        }
        return;
    }

    if (g_itemCount >= (int)(sizeof(g_items)/sizeof(g_items[0]))) return;

    ScriptItem* item = &g_items[g_itemCount++];
    snprintf(item->path, sizeof(item->path), "%s", full);
    item->compiled = isCompiledGsc(item->path);
    if (sub && *sub)
        snprintf(item->display, sizeof(item->display), "%s/%s [%s]", sub, name,
                 item->compiled ? "GSC" : "SRC");
    else
        snprintf(item->display, sizeof(item->display), "%s [%s]", name,
                 item->compiled ? "GSC" : "SRC");
    item->active = pathEnabled(item->path);
    item->group = false;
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

// Walk the mode folder recursively (bounded) so nested source trees are visible.
// `dir` is the real on-disk path used for injection; `rel` is the display path
// relative to the mode root, so a file at t6/mp/maps/mp/gametypes/x.gsc shows as
// "maps/mp/gametypes/x.gsc [SRC]" instead of being invisible. The depth cap and
// the g_items ceiling keep a malformed/recursive tree from running away.
static void scanTree(const char* dir, const char* rel, int depth, bool inGroup,
                     const char* strip) {
    if (depth > 6 || g_itemCount >= (int)(sizeof(g_items)/sizeof(g_items[0])))
        return;

    bool oldInGroup = g_inGroupFolder;
    char oldStrip[sizeof(g_groupStrip)];
    memcpy(oldStrip, g_groupStrip, sizeof(oldStrip));
    g_inGroupFolder = inGroup;
    if (inGroup && depth == 1)
        snprintf(g_groupStrip, sizeof(g_groupStrip), "%s", strip ? strip : "");
    scanOneDirectory(dir, rel);

    int dfd = sceKernelOpen(dir, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (dfd < 0) { g_inGroupFolder = oldInGroup; memcpy(g_groupStrip, oldStrip, sizeof(oldStrip)); return; }
    char buffer[8192];
    int bytes = sceKernelGetdents(dfd, buffer, sizeof(buffer));
    sceKernelClose(dfd);
    if (bytes <= 0) { g_inGroupFolder = oldInGroup; memcpy(g_groupStrip, oldStrip, sizeof(oldStrip)); return; }

    int offset = 0;
    while (offset + 8 <= bytes && g_itemCount < (int)(sizeof(g_items)/sizeof(g_items[0]))) {
        SceKernelDirentMenu* entry = (SceKernelDirentMenu*)(buffer + offset);
        if (entry->d_reclen < 8 || offset + entry->d_reclen > bytes) break;
        entry->d_name[entry->d_namlen] = '\0';
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
            char subPath[640];
            snprintf(subPath, sizeof(subPath), "%s/%s", dir, entry->d_name);
            SceKernelStat st;
            if (sceKernelStat(subPath, &st) >= 0 && SCE_KERNEL_S_ISDIR(st.st_mode)) {
                char subRel[512];
                if (rel && *rel)
                    snprintf(subRel, sizeof(subRel), "%s/%s", rel, entry->d_name);
                else
                    snprintf(subRel, sizeof(subRel), "%s", entry->d_name);
                const char* stripName = isAssetRootFolder(entry->d_name)
                    ? "" : entry->d_name;
                scanTree(subPath, subRel, depth + 1, true,
                         inGroup ? strip : stripName);
            }
        }
        offset += entry->d_reclen;
    }
    g_inGroupFolder = oldInGroup;
    memcpy(g_groupStrip, oldStrip, sizeof(oldStrip));
}

static void scanFolder(const char* folder) {
    scanTree(folder, "", 0, false, "");
}


void refresh() {
    // Config reload is owned by the overlay render thread (always running).
    // This function only reads the live settings.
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
            item->group = false;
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
            item->group = false;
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
            item->group = false;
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
            item->group = false;
            item->configIndex = i;
        }
    } else {
        // T5/T6: root files become individual choices; the "maps" subtree
        // becomes one all-in-one option. Both appear together, in every mode.
        g_groupPathCount = 0;
        g_groupOverrideCount = 0;
        g_itemCount = 0;
        scanFolder(g_game->folder);

        if (g_groupPathCount > 0 &&
            g_itemCount < (int)(sizeof(g_items) / sizeof(g_items[0]))) {
            ScriptItem* item = &g_items[g_itemCount++];
            snprintf(item->path, sizeof(item->path), "%s/maps", g_game->folder);
            snprintf(item->display, sizeof(item->display), "INJECT ALL (%d files)",
                     g_groupPathCount);
            item->compiled = false;
            item->group = true;
            item->configIndex = -1;
            bool allOn = true;
            for (int i = 0; i < g_groupPathCount; ++i) {
                if (!pathEnabled(g_groupPaths[i])) { allOn = false; break; }
            }
            item->active = allOn;
        }
    }

    // Preserve the highlight across refresh (CIRCLE). Resetting to 0 made the
    // GUI jump to the top on every refresh. Keep it if still in range.
    if (g_itemCount > 0 && oldSelected >= 0 && oldSelected < g_itemCount)
        g_selected = oldSelected;
    else
        g_selected = 0;

    // Only log the menu count when it changes; unconditional logging flooded the log.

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

// Set by injectSelected() so the toast reports the real compile result instead
// of the group's unconditional "active" flag.
static char g_lastInjectResult[128] = "";

static void injectSelected() {
    MenuLock lock(g_menuLock);
    g_lastInjectResult[0] = '\0';
    if (g_itemCount == 0 || g_selected >= g_itemCount) return;
    ScriptItem* item = &g_items[g_selected];
    if (isT7() && item->configIndex >= 0) {
        DO_INFO("t7", "inject action begin item=%d", item->configIndex);
        t7_spt::reloadConfig(); // re-scan the folder so a new/edited file is seen
        t7_spt::logSlotStatus();
        char status[128];
        bool ok = t7_spt::applyMenu(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        DO_INFO("t7", "inject action end ok=%d status=%s", ok ? 1 : 0, status);
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
        snprintf(g_lastInjectResult, sizeof(g_lastInjectResult), "%s", ok ? "OK" : "FAILED: see log");
    } else if (isT8() && item->configIndex >= 0) {
        t8::reloadConfig();
        t8::logStatus();
        char status[128];
        bool ok = t8::apply(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
        snprintf(g_lastInjectResult, sizeof(g_lastInjectResult), "%s", ok ? "OK" : "FAILED: see log");
    } else if (isT9() && item->configIndex >= 0) {
        // reloadConfig() re-reads the staged file and compares its content hash,
        // then reinstalls if it changed. apply() alone would reuse stale bytes.
        t9::reloadConfig();
        t9::logStatus();
        char status[128];
        bool ok = t9::apply(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
        snprintf(g_lastInjectResult, sizeof(g_lastInjectResult), "%s", ok ? "OK" : "FAILED: see log");
    } else if (isIw7() && item->configIndex >= 0) {
        iw7::reloadConfig();
        iw7::logStatus();
        char status[128];
        bool ok = iw7::apply(item->configIndex, status, sizeof(status));
        syncAppliedStatesLocked();
        menuLog("inject %s: %s (%s)", item->display, ok ? "OK" : "FAILED", status);
        snprintf(g_lastInjectResult, sizeof(g_lastInjectResult), "%s", ok ? "OK" : "FAILED: see log");
    } else {
        // Every T5/T6 inject must re-read from disk. Bump the cache generation
        // so the lazy detour cannot serve bytes compiled before this edit.
        invalidateScriptCache();
        if (item->group) {
            // Compile-on-demand only. Eagerly compiling a whole 98-file tree on
            // the pad thread exhausted the game's heap and killed the session
            // right after the batch. The detour already compiles each file in
            // a guarded path when the engine asks for it, and returns the
            // original asset on failure, so validation here is redundant.
            for (int i = 0; i < g_groupPathCount; ++i)
                setPathEnabled(g_groupPaths[i], true);

            item->active = true;
            menuLog("enabled INJECT ALL: %d path(s), lazy compile", g_groupPathCount);
            snprintf(g_lastInjectResult, sizeof(g_lastInjectResult), "%d path(s)",
                     g_groupPathCount);
            return;
        }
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
            snprintf(g_lastInjectResult, sizeof(g_lastInjectResult), "%s", ok ? "OK" : "FAILED: see log");
            menuLog("inject %s: %s", item->display, status);
            return;
        }
        item->active = true;
        setPathEnabled(item->path, true);
        snprintf(g_lastInjectResult, sizeof(g_lastInjectResult), "OK");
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
        invalidateScriptCache(); // next enable re-reads whatever is on disk now
        if (item->group) {
            for (int i = 0; i < g_groupPathCount; ++i)
                setPathEnabled(g_groupPaths[i], false);
            item->active = false;
            menuLog("disabled INJECT ALL (%d files)", g_groupPathCount);
            return;
        }
        item->active = false;
        setPathEnabled(item->path, false);
        menuLog("disabled: %s", item->display);
    }
}

// The game does not always poll the pad during loading, so our menu would
// miss every button press until the first rendered frame. Own a second handle
// and feed the overlay from it; the last-hook timestamp prevents double input
// when the game is polling normally.
static std::atomic<uint64_t> g_lastHookPadUs{0};
static std::atomic<bool> g_padStop{false};
static ScePthread g_padThread{};
static bool g_padThreadStarted = false;
static int32_t g_ownPad = -1;

static void ownPadFrame(const ScePadData& d) {
    if (g_shuttingDown.load(std::memory_order_acquire) || !g_initialized) return;
    if (!d.connected) return;
    if (auto* bd = ImGui_ImplOrbis_GetBackendData())
        memcpy(&bd->m_sce_pad, &d, sizeof(ScePadData));

    const uint32_t buttons = d.buttons;
    const int touchNum = d.touchData.touchNum;
    const uint32_t prevButtons = g_prevButtons.exchange(buttons, std::memory_order_acq_rel);
    const int prevTouch = g_prevTouch.exchange(touchNum, std::memory_order_acq_rel);
    const bool now = overlay::isOpenBindPressed(buttons, touchNum);
    const bool before = overlay::isOpenBindPressed(prevButtons, prevTouch);
    if (now && !before && overlay::isActive()) {
        overlay::toggle();
    } else if (overlay::isVisible()) {
        overlay::handlePadInput(buttons, prevButtons, touchNum);
    }
}

static void* padPollThread(void*) {
    g_ownPad = scePadOpen(0, 0, 0, nullptr);
    ScePadData data{};
    while (!g_padStop.load(std::memory_order_acquire)) {
        if (g_ownPad >= 0 && scePadReadState(g_ownPad, &data) >= 0) {
            const uint64_t now = sceKernelGetProcessTime();
            if (now - g_lastHookPadUs.load(std::memory_order_acquire) > 50000ULL)
                ownPadFrame(data);
        }
        sceKernelUsleep(8000);
    }
    if (g_ownPad >= 0) { scePadClose(g_ownPad); g_ownPad = -1; }
    return nullptr;
}

// Hooked scePadReadState - called by the game with its own handle/data.
// (Named scePadReadState_h to match the createDetour macro.)
static int32_t scePadReadState_h(int32_t handle, ScePadData* data) {
    PadInFlightGuard inFlight;
    // Trampoline stays mapped after detach; capture it before shared state.
    auto trampoline = scePadReadState_s;
    int32_t ret = trampoline(handle, data);
    if (ret < 0 || !data) return ret;

    // Keep ImGui's Orbis backend fed from the same pad frame we already hooked.
    // Only connected frames are real input; also populate liborbisutil's analog,
    // trigger and touch globals, which the ImGui backend reads separately.
    // monitor() lives in the prebuilt liborbisutil.a and dereferences its
    // video_data global, which is only set by pad::initialize(). Calling it
    // here would double-hook scePadReadState, so only mirror the raw frame
    // state into ImGui's backend.
    if (data->connected) {
        if (auto* bd = ImGui_ImplOrbis_GetBackendData())
            memcpy(&bd->m_sce_pad, data, sizeof(ScePadData));
    }

    // Once shutdown starts, stop touching menu/overlay state (their mutexes
    // are about to be destroyed). The real pad state still passes through.
    g_lastHookPadUs.store(sceKernelGetProcessTime(), std::memory_order_release);
    if (g_shuttingDown.load(std::memory_order_acquire) || !g_initialized) return ret;

    if (isT7()) t7_spt::tick();

    uint32_t buttons = data->buttons;

    // Touch-point count (0-2) from the DS4 touch pad, for touch-aware binds.
    const int touchNum = data->touchData.touchNum;
    const uint32_t prevButtons = g_prevButtons.exchange(buttons, std::memory_order_acq_rel);
    const int prevTouch = g_prevTouch.exchange(touchNum, std::memory_order_acq_rel);

    // All menu actions live INSIDE the overlay (game input is blocked while
    // it's visible), so they use plain buttons with no L1 modifier.
    // While hidden, only the configurable open bind re-opens the menu.
    const bool ovlVisible = overlay::isVisible();

    // The open bind is a true toggle: rising edge opens when hidden and
    // closes when visible. Checked in one place so it behaves identically.
    bool bindNow = overlay::isOpenBindPressed(buttons, touchNum);
    bool bindBefore = overlay::isOpenBindPressed(prevButtons, prevTouch);
    bool bindEdge = bindNow && !bindBefore;


    const bool circleEdge = (buttons & 0x2000) && !(prevButtons & 0x2000);
    if (bindEdge && overlay::isActive()) {
        const bool wasOpen = ovlVisible;
        overlay::toggle(); // open <-> close with the same combo
        if (wasOpen) {
            const overlay::OpenBind bind = overlay::getOpenBind();
            g_swallowMask |= buttons & bind.buttons;
            if (bind.touches) g_swallowTouch = touchNum;
        }
    }
    else if (ovlVisible) {
        // The overlay owns all input while visible (tabs, config, actions).
        overlay::handlePadInput(buttons, prevButtons, touchNum);
        if (circleEdge) g_swallowMask |= 0x2000; // CIRCLE backs out / closes
    }

    // Swallow pad state while the overlay owns the controller so navigating
    // the menu doesn't also move/turn the character. Edge detection above uses
    // the real (unblocked) buttons captured before this point.
    if (shouldBlockForMenu()) {
        blockGameInput(data);
    } else if (g_swallowMask) {
        // Menu just closed: keep swallowing the closing button until release.
        data->buttons &= ~g_swallowMask;
    }
    // Touch-only binds leave g_swallowMask at zero, so this must not live in
    // the branch above or the closing touch leaks to the game.
    if (g_swallowTouch && data->touchData.touchNum == g_swallowTouch)
        data->touchData.touchNum = 0;
    g_swallowMask &= buttons; // drop bits that have been released
    if (!buttons && !touchNum) g_swallowTouch = 0;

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
    if (!scePadReadState_s)
        DO_ERR("input", "scePadReadState hook FAILED");

    g_padStop.store(false);
    if (!g_padThreadStarted &&
        thread_util::spawn(&g_padThread, padPollThread, nullptr, "DeadOps Pad"))
        g_padThreadStarted = true;

    // Snapshot the configured script paths for bug reports. The menu list is
    // rebuilt periodically; the report only needs a representative inventory.
    deadops::log::clearScripts();
    for (int i = 0; i < overlayCount(); ++i) {
        OverlayItem item{};
        overlayItem(i, item);
        if (item.path) deadops::log::addScriptPath(item.path);
    }

    g_initialized = true;
    menuLog("init OK");
}

void beginShutdown() {
    g_initialized = false;
    g_padStop.store(true);
    if (g_padThreadStarted) { scePthreadJoin(g_padThread, nullptr); g_padThreadStarted = false; }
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

    // Mirror the status into a timed corner notification.
    int tone = 0;
    if (strstr(body, "FAILED") || strstr(body, "ERROR") || strstr(body, "failed"))
        tone = 2;
    else if (strstr(body, "OK") || strstr(body, "saved") || strstr(body, "refreshed") ||
             strstr(body, "enabled") || strstr(body, "injected"))
        tone = 1;
    deadops_ui::toast(body, tone);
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
    char result[128];
    scePthreadMutexLock(&g_menuLock);
    snprintf(result, sizeof(result), "%s", g_lastInjectResult);
    scePthreadMutexUnlock(&g_menuLock);
    if (!result[0]) {
        bool ok = false;
        if (idx >= 0) {
            scePthreadMutexLock(&g_menuLock);
            ok = g_items[idx].active;
            scePthreadMutexUnlock(&g_menuLock);
        }
        snprintf(result, sizeof(result), "%s", ok ? "OK" : "FAILED");
    }
    setMessage("Inject %s : %s", name, result);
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





} // namespace menu
