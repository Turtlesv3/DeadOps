#include "headers.hpp"
#include "menu.hpp"
#include "overlay.hpp"
#include "t7_spt.h"
#include "t8_xasset.h"
#include "t9_xasset.h"
#include "t9_statprobe.h"
#include "iw7_spt.h"
#include "fov.hpp"
#include "dlc_unlock.hpp"
#include "console.hpp"
#include "goldhen.h"
#include "ini.h"
#include <sys/dmem.h>

#include <atomic>

declareDetour(DB_FindXAssetHeader)

// Shutdown coordination. g_inFlightHooks counts entries into the DB and pad
// hooks so stop_thread can drain them before destroying mutexes/caches.
// Declared extern in menu.cpp (the pad hook lives there).
std::atomic<bool> g_shuttingDown{false};
std::atomic<int> g_inFlightHooks{0};

class InFlightGuard {
public:
    InFlightGuard() { g_inFlightHooks.fetch_add(1, std::memory_order_acq_rel); }
    ~InFlightGuard() { g_inFlightHooks.fetch_sub(1, std::memory_order_acq_rel); }
    InFlightGuard(const InFlightGuard&) = delete;
    InFlightGuard& operator=(const InFlightGuard&) = delete;
};

// Full-memory GSC scanner: joinable, single-instance, cancellable.
static ScePthread g_dumpThread{};
static std::atomic<bool> g_dumpRunning{false};
static std::atomic<bool> g_dumpCancel{false};

#define MAX_SCRIPT_SIZE (16 * 1024 * 1024)

struct scriptOverride {
    const char* name;
    void* asset;
    int64_t size;
    int64_t mtimeSec;
    int64_t mtimeNsec;
};

static ScePthreadMutex g_scriptLock;
static scriptOverride g_scriptOverrides[128];
static int g_scriptOverrideCount = 0;

static bool isScriptName(const char* name) {
    if (!name)
        return false;

    const size_t len = strlen(name);
    if (len <= 4)
        return false;

    if (!strcasecmp(name + len - 4, ".gsc") || !strcasecmp(name + len - 4, ".csc"))
        return true;

    if (len > 5 && !strcasecmp(name + len - 5, ".gscc"))
        return true;

    return false;
}

// Maps an in-game asset name to an arbitrary disk file path via inject.conf.
struct ScriptMapping {
    char target[512];
    char path[512];
};

static ScriptMapping g_mappings[64];
static int g_mappingCount = 0;
static char g_loadedConfigFolder[512] = {0};
static bool g_configLoaded = false;
static int64_t g_loadedConfigMtime = 0;

static bool loadInjectConf(const char* folder) {
    char checkPath[512];
    int cn = snprintf(checkPath, sizeof(checkPath), "%s/inject.conf", folder);
    int64_t mtime = 0;
    SceKernelStat cst;
    if (cn > 0 && (size_t)cn < sizeof(checkPath) && sceKernelStat(checkPath, &cst) == 0)
        mtime = (int64_t)cst.st_mtim.tv_sec * 1000000000LL + cst.st_mtim.tv_nsec;

    if (g_configLoaded && !strcmp(g_loadedConfigFolder, folder) &&
        g_loadedConfigMtime == mtime)
        return g_mappingCount > 0;

    g_mappingCount = 0;
    g_configLoaded = false;
    g_loadedConfigFolder[0] = '\0';

    char confPath[512];
    int n = snprintf(confPath, sizeof(confPath), "%s/inject.conf", folder);
    if (n <= 0 || (size_t)n >= sizeof(confPath))
        return false;

    size_t size = 0;
    char* text = readWholeFile(confPath, &size, 64 * 1024);
    if (!text)
        return false;

    IniParser ini(text); // takes ownership of text
    char currentTarget[512] = {0};
    const char* key;
    const char* value;

    while (ini.next(&key, &value) &&
           g_mappingCount < (int)(sizeof(g_mappings) / sizeof(g_mappings[0]))) {
        if (!strcasecmp(key, "target") || !strcasecmp(key, "file.target")) {
            strncpy(currentTarget, value, sizeof(currentTarget) - 1);
            currentTarget[sizeof(currentTarget) - 1] = '\0';
        }
        else if (!strcasecmp(key, "file.data")) {
            if (!currentTarget[0]) {
                dbgPrint("[config] file.data without target, skipping: %s", value);
            } else {
                ScriptMapping* m = &g_mappings[g_mappingCount++];
                strncpy(m->target, currentTarget, sizeof(m->target) - 1);
                m->target[sizeof(m->target) - 1] = '\0';
                strncpy(m->path, value, sizeof(m->path) - 1);
                m->path[sizeof(m->path) - 1] = '\0';
            }
        }
        else if (isScriptName(key)) {
            // Treat "asset_path = disk_path" as a direct mapping too.
            ScriptMapping* m = &g_mappings[g_mappingCount++];
            strncpy(m->target, key, sizeof(m->target) - 1);
            m->target[sizeof(m->target) - 1] = '\0';
            strncpy(m->path, value, sizeof(m->path) - 1);
            m->path[sizeof(m->path) - 1] = '\0';
        }
        else {
            dbgPrint("[config] unknown key, skipping: %s", key);
        }
    }

    // Cache the "parsed, zero mappings" result too, but keep the file's mtime
    // so an inject.conf created or edited mid-session is picked up.
    strncpy(g_loadedConfigFolder, folder, sizeof(g_loadedConfigFolder) - 1);
    g_loadedConfigFolder[sizeof(g_loadedConfigFolder) - 1] = '\0';
    g_loadedConfigMtime = mtime;
    g_configLoaded = true;
    if (g_mappingCount > 0)
        dbgPrint("[config] loaded %d mapping(s) from %s", g_mappingCount, confPath);

    return g_mappingCount > 0;
}

static bool scriptPath(const gameInfo* game, char* out, size_t cap, const char* sub, const char* name) {
    if (!game) return false;
    const int n = snprintf(out, cap, "%s/%s", game->folder, sub);
    if (n <= 0 || (size_t)n >= cap)
        return false;

    size_t o = (size_t)n;

    for (const char* p = name; *p; ++p) {
        if (o + 1 >= cap)
            return false;

        char c = *p;

        if (c == '\\')
            c = '/';
        else if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';

        out[o++] = c;
    }

    out[o] = '\0';

    return strstr(out + n, "..") == nullptr;
}

static bool scriptFileExists(const gameInfo* game, char* path, size_t cap, const char* file, SceKernelStat* st) {
    return scriptPath(game, path, cap, "", file) &&
        sceKernelStat(path, st) >= 0 && !SCE_KERNEL_S_ISDIR(st->st_mode);
}

static bool findScriptOverride(const gameInfo* game, const char* name, char* path, size_t cap, SceKernelStat* st) {
    if (!game) return false;
    const bool entryScript =
        game->script && !strcasecmp(name, game->script);

    // 0. Explicit inject.conf mappings: target_asset = disk_file
    loadInjectConf(game->folder);
    for (int i = 0; i < g_mappingCount; ++i) {
        if (!strcasecmp(name, g_mappings[i].target)) {
            int n = snprintf(path, cap, "%s", g_mappings[i].path);
            if (n > 0 && (size_t)n < cap && sceKernelStat(path, st) >= 0 && !SCE_KERNEL_S_ISDIR(st->st_mode)) {
                // A configured-but-disabled mapping deliberately wins: it
                // blocks the filename fallbacks below for that asset name.
                if (menu::isPathActive(path))
                    return true;
                return false;
            }
        }
    }

    // 1. Try exact requested path (e.g. /data/DeadOps/t6/zm/maps/mp/zombies/_zm_utility.gsc)
    bool found = scriptFileExists(game, path, cap, name, st);

    // 2. Try basename only, ignoring the subpath.
    if (!found) {
        const char* file = strrchr(name, '/');
        if (file) {
            found = scriptFileExists(game, path, cap, file + 1, st);
        }
    }

    // 3. Try basename with .gscc extension for compiled GSC files.
    if (!found) {
        const char* file = strrchr(name, '/');
        const char* base = file ? file + 1 : name;
        size_t baseLen = strlen(base);
        if (baseLen > 4 && !strcasecmp(base + baseLen - 4, ".gsc")) {
            char gsccName[256];
            int n = snprintf(gsccName, sizeof(gsccName), "%.*s.gscc", (int)(baseLen - 4), base);
            if (n > 0 && (size_t)n < sizeof(gsccName)) {
                found = scriptFileExists(game, path, cap, gsccName, st);
            }
        }
    }

    // 4. Entry-script fallback: try just the filename for the configured entry script.
    if (!found && entryScript) {
        const char* file = strrchr(name, '/');
        found = scriptFileExists(game, path, cap, file ? file + 1 : name, st);
    }

    if (found && !menu::isPathActive(path)) {
        return false;
    }

    // A stock asset with no replacement is normal — don't log it (the game
    // requests these every frame).
    return found;
}

static void* cachedScript(const char* name, const SceKernelStat& st, scriptOverride** slot) {
    for (int i = 0; i < g_scriptOverrideCount; ++i) {
        scriptOverride* entry = &g_scriptOverrides[i];

        if (strcmp(entry->name, name))
            continue;

        if (entry->size == st.st_size &&
            entry->mtimeSec == st.st_mtim.tv_sec && entry->mtimeNsec == st.st_mtim.tv_nsec)
            return entry->asset;

        *slot = entry;
        return nullptr;
    }

    const int capacity = (int)(sizeof(g_scriptOverrides) / sizeof(g_scriptOverrides[0]));

    *slot = g_scriptOverrideCount < capacity ? &g_scriptOverrides[g_scriptOverrideCount] : nullptr;
    return nullptr;
}

static void cacheScript(scriptOverride* slot, const char* name, void* asset, const SceKernelStat& st) {
    if (slot == &g_scriptOverrides[g_scriptOverrideCount])
        ++g_scriptOverrideCount;

    slot->name = name;
    slot->asset = asset;
    slot->size = st.st_size;
    slot->mtimeSec = st.st_mtim.tv_sec;
    slot->mtimeNsec = st.st_mtim.tv_nsec;
}

static rawFile* t5LoadScript(const char* name) {
    char path[512];
    SceKernelStat st;

    if (!findScriptOverride(g_game, name, path, sizeof(path), &st))
        return nullptr;

    scriptOverride* slot = nullptr;

    if (void* cached = cachedScript(name, st, &slot))
        return (rawFile*)cached;

    if (!slot) {
        dbgPrint("[T5] load skipped %s: override table full", name);
        return nullptr;
    }

    size_t textLen = 0;
    char* text = readWholeFile(path, &textLen, MAX_SCRIPT_SIZE - 1);
    if (!text) {
        dbgPrint("[T5] load FAILED %s: could not read %s", name, path);
        return nullptr;
    }

    const char* src = text;
    if (textLen >= 3 && (uint8_t)src[0] == 0xEF && (uint8_t)src[1] == 0xBB && (uint8_t)src[2] == 0xBF) {
        src += 3;
        textLen -= 3;
    }

    const size_t inflated = textLen + 1;
    const size_t nameLen = strlen(name);

    rawFile* rawfile = (rawFile*)malloc(
        sizeof(rawFile) + sizeof(rawFileData) + zlibStoredSize(inflated) + nameLen + 1);
    if (!rawfile) {
        free(text);
        return nullptr;
    }

    rawFileData* header = (rawFileData*)(rawfile + 1);
    uint8_t* stream = (uint8_t*)(header + 1);

    const size_t streamLen = zlibStore(stream, (const uint8_t*)src, inflated);

    char* nameCopy = (char*)stream + streamLen;
    memcpy(nameCopy, name, nameLen + 1);

    header->inflatedSize = (int32_t)inflated;
    header->compressedSize = (int32_t)streamLen;

    rawfile->name = nameCopy;
    rawfile->len = (int32_t)(sizeof(rawFileData) + streamLen);
    rawfile->buffer = (const char*)header;

    free(text);

    cacheScript(slot, rawfile->name, rawfile, st);

    dbgPrint("[T5] loaded %s from %s (%zu bytes)", name, path, textLen);

    return rawfile;
}

static const gameInfo* gameByIdLocal(game id) {
    for (const gameInfo& e : gameTable) { if (e.id == id) return &e; }
    return nullptr;
}

static scriptParseTree* t6LoadScript(const char* name) {
    // Choose the correct game entry by asset path WITHOUT mutating the global
    // g_game (the asset-detour thread and the overlay/pad threads read it
    // concurrently). The chosen entry is passed explicitly to the lookup.
    const gameInfo* game = g_game;
    if (name && strstr(name, "gametypes_zm"))
        game = gameByIdLocal(T6_ZM);
    else if (name && (strstr(name, "gametypes/_clientids") || strstr(name, "gametypes\\_clientids") || strstr(name, "maps/mp/gametypes/")))
        game = gameByIdLocal(T6_MP);
    if (!game) game = g_game;

    char path[512];
    SceKernelStat st;

    if (!findScriptOverride(game, name, path, sizeof(path), &st))
    {
        return nullptr;
    }

    scriptOverride* slot = nullptr;

    if (void* cached = cachedScript(name, st, &slot))
    {
        return (scriptParseTree*)cached;
    }

    if (!slot) {
        dbgPrint("[T6] load skipped %s: override table full", name);
        return nullptr;
    }

    size_t len = 0;
    char* buffer = readWholeFile(path, &len, MAX_SCRIPT_SIZE);
    if (!buffer) {
        dbgPrint("[T6] load FAILED %s: could not read %s", name, path);
        return nullptr;
    }

    if (len < 0x40 || *(const uint64_t*)buffer != GSC_MAGIC_T6) {
        size_t objLen = 0;
        const void* obj = GSC_CompileT6(name, buffer, len, &objLen);

        if (!obj || objLen < 0x40) {
            dbgPrint("[T6] compile FAILED %s: %s", name, GSC_CompileError());
            GSC_CompileFree(const_cast<void*>(obj));
            free(buffer);
            return nullptr;
        }

        char* compiled = (char*)malloc(objLen);
        if (!compiled) {
            dbgPrint("[T6] compile FAILED %s: out of memory for %zu bytes", name, objLen);
            GSC_CompileFree(const_cast<void*>(obj));
            free(buffer);
            return nullptr;
        }

        memcpy(compiled, obj, objLen);
        GSC_CompileFree(const_cast<void*>(obj));
        free(buffer);
        buffer = compiled;
        len = objLen;

        dbgPrint("[T6] compiled %s from source (%zu bytes)", name, len);
    }

    const size_t nameLen = strlen(name);

    scriptParseTree* tree = (scriptParseTree*)malloc(sizeof(scriptParseTree) + nameLen + 1);
    if (!tree) {
        free(buffer);
        return nullptr;
    }

    char* nameCopy = (char*)(tree + 1);
    memcpy(nameCopy, name, nameLen + 1);

    tree->name = nameCopy;
    tree->len = (int32_t)len;
    tree->buffer = buffer;

    cacheScript(slot, nameCopy, tree, st);

    dbgPrint("[T6] loaded %s from %s (%zu bytes)", name, path, len);
    return tree;
}

// Dump a game-loaded scriptparsetree to disk. The buffer is the compiled GSC
// blob (starts with the 0x06000A0D43534780 magic on T6).
static void dumpGscAsset(const char* name, scriptParseTree* tree) {
    if (!name || !tree || !tree->buffer || tree->len <= 0) return;
    char safe[200];
    size_t j = 0;
    for (const char* p = name; *p && j + 1 < sizeof(safe); ++p) {
        char c = *p;
        if (c == '/' || c == '\\' || c == ':' || c == ' ' || c < 32) c = '_';
        safe[j++] = c;
    }
    safe[j] = '\0';
    sceKernelMkdir("/data/DeadOps/dump", 0777);
    char path[256];
    snprintf(path, sizeof(path), "/data/DeadOps/dump/%s.gscc", safe);
    int fd = sceKernelOpen(path, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0777);
    if (fd < 0) { dbgPrint("[dump] open failed: %s", path); return; }
    int written = 0;
    while (written < tree->len) {
        int r = sceKernelWrite(fd, tree->buffer + written, tree->len - written);
        if (r <= 0) break;
        written += r;
    }
    sceKernelClose(fd);
    dbgPrint("[dump] %s (%d bytes%s)", path, tree->len,
             written == tree->len ? "" : " PARTIAL");
}

// Scan every readable map for compiled GSC blobs. This finds scripts loaded
// before our hook and ones never requested through DB_FindXAssetHeader.
static const uint8_t kGscMagic[8] = {0x80,0x47,0x53,0x43,0x0D,0x0A,0x00,0x06};

static void* dumpAllGscThread(void*) {
    sceKernelMkdir("/data/DeadOps/dump", 0777);
    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    int found = 0, dumped = 0;
    uint64_t seen[4096];
    int seenN = 0;
    uint8_t* buf = (uint8_t*)malloc(0x100000);
    if (!buf) return nullptr;

    while (!g_dumpCancel.load(std::memory_order_acquire) &&
           sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
        addr = (void*)((uint64_t)info.end + 1);
        uint64_t s = (uint64_t)info.start, e = (uint64_t)info.end;
        if (e <= s || !(info.protection & 1)) continue;
        if (e - s > 0x40000000ULL) e = s + 0x40000000ULL; // cap 1 GB per map

        for (uint64_t a = s; a + 8 <= e && !g_dumpCancel.load(std::memory_order_acquire);) {
            uint32_t chunk = (uint32_t)(((e - a) < 0x100000ULL) ? (e - a) : 0x100000ULL);
            if (gh_read(buf, a, chunk) != 0) { a += chunk; continue; }
            for (uint32_t i = 0; i + 8 <= chunk && !g_dumpCancel.load(std::memory_order_acquire); ++i) {
                if (memcmp(buf + i, kGscMagic, 8)) continue;
                uint64_t hit = a + i;
                bool dup = false;
                for (int k = 0; k < seenN; ++k) if (seen[k] == hit) { dup = true; break; }
                if (dup) continue;
                if (seenN < 4096) seen[seenN++] = hit;
                ++found;

                uint8_t hdr[160];
                if (gh_read(hdr, hit, sizeof(hdr)) != 0) continue;
                uint32_t size = 0;
                for (int k = 0; k < 8; ++k) {
                    uint32_t v = *(uint32_t*)(hdr + 12 + k * 4);
                    if (v > size) size = v;
                }
                if (size < 64 || size > 2u * 1024u * 1024u) continue;

                char name[81];
                memcpy(name, hdr + 64, 80);
                name[80] = '\0';
                bool printable = name[0] != 0;
                for (int k = 0; name[k]; ++k)
                    if (name[k] < 32 || name[k] > 126) { printable = false; break; }
                if (!printable) snprintf(name, sizeof(name), "gsc_%llX", (unsigned long long)hit);
                for (int k = 0; name[k]; ++k)
                    if (name[k] == '/' || name[k] == '\\' || name[k] == ':') name[k] = '_';

                char path[256];
                snprintf(path, sizeof(path), "/data/DeadOps/dump/%s.gscc", name);
                int fd = sceKernelOpen(path, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0777);
                if (fd < 0) continue;
                uint32_t off = 0;
                while (off < size) {
                    uint32_t n = (size - off) < 0x100000 ? (size - off) : 0x100000;
                    if (gh_read(buf, hit + off, n) != 0) break;
                    int w = sceKernelWrite(fd, buf, n);
                    if (w <= 0) break;
                    off += (uint32_t)w;
                }
                sceKernelClose(fd);
                ++dumped;
                dbgPrint("[dump] %s (%u bytes)", path, size);
            }
            a += chunk;
        }
    }
    free(buf);
    // g_dumpRunning stays true until stop_thread joins this thread.
    dbgPrint("[dump] memory scan %s: found=%d dumped=%d",
             g_dumpCancel.load(std::memory_order_acquire) ? "cancelled" : "complete",
             found, dumped);
    return nullptr;
}

void dumpAllGscMemory() {
    // Single instance only: a second call while a scan is live is ignored
    // instead of spawning a concurrent full-memory scan.
    bool expected = false;
    if (!g_dumpRunning.compare_exchange_strong(expected, true)) {
        dbgPrint("[dump] scan already running, ignoring request");
        return;
    }

    g_dumpCancel.store(false, std::memory_order_release);
    if (scePthreadCreate(&g_dumpThread, nullptr, dumpAllGscThread, nullptr, "GSC Dump") < 0) {
        dbgPrint("[dump] thread create FAILED");
        g_dumpRunning.store(false, std::memory_order_release);
        return;
    }
    // Joinable on purpose — stop_thread cancels and joins before teardown.
}

void* DB_FindXAssetHeader_h(int type, const char* asset, bool errorIfMissing, int waitTime) {
    (void)errorIfMissing;
    (void)waitTime;

    InFlightGuard inFlight;
    void* original = DB_FindXAssetHeader_s(type, asset, errorIfMissing, waitTime);

    // During teardown the script cache and menu mutexes are about to be
    // destroyed; return the game's own asset without touching our state.
    if (g_shuttingDown.load(std::memory_order_acquire))
        return original;

    // Capture the game's own asset before any of our overrides replace it.
    if (g_dumpGsc && isT6() && type == ASSET_SCRIPTPARSETREE_T6 && original)
        dumpGscAsset(asset, (scriptParseTree*)original);

    if (isT5())
    {
        if (type != ASSET_RAWFILE_T5 || !isScriptName(asset))
            return original;

        scePthreadMutexLock(&g_scriptLock);

        rawFile* custom = t5LoadScript(asset);

        scePthreadMutexUnlock(&g_scriptLock);

        return custom ? custom : original;
    }

    if (isT6())
    {
        if (type != ASSET_SCRIPTPARSETREE_T6 || !isScriptName(asset))
            return original;

        scePthreadMutexLock(&g_scriptLock);

        scriptParseTree* custom = t6LoadScript(asset);

        scePthreadMutexUnlock(&g_scriptLock);

        return custom ? custom : original;
    }

    return original;
}

void* start_thread(void*) {
    remove("/data/DeadOps/log.txt");
    refreshDebugLogFlag(); // debug.txt enables verbose logging; off by default

    infoPrint("DeadOps - multi-game GSC injector + ImGui overlay");

    // Reset in case the module is reloaded without a fresh static image.
    g_shuttingDown.store(false, std::memory_order_release);

    // Must happen before ANY detour is installed: the DB hook can reach
    // menu::isPathActive() from a loader thread immediately after attach.
    menu::initLock();

    detectAndNotifyGame();

    scePthreadMutexInit(&g_scriptLock, nullptr, "Scripts");

    if (!g_game)
        return nullptr;

    // dump_gsc=1 in overlay.ini enables asset dumping from startup, before
    // the game has requested its scripts.
    {
        char v[16];
        if (readConfigValue("/data/DeadOps/overlay.ini", "dump_gsc", v, sizeof(v)))
            g_dumpGsc = (v[0] == '1');
    }

    // Install DLC entitlement hooks so the game sees the Season Pass as owned.
    // AppContent functions are hooked by direct symbol address; weak stubs
    // resolve to the game's loaded libSceAppContent.
    if (isT6()) {
        dlcunlock::init();
    }

    // Each game has its OWN injection method — never mix them. Dispatch strictly
    // by the detected game id; an unknown game gets no injector at all.
    if (isT7()) {
        // T7 / BO3: direct ScriptParseTree slot swap (no detour).
        if (getBaseAddress() && getModuleSize())
            t7_spt::init(getBaseAddress(), (size_t)getModuleSize());
    } else if (isT8()) {
        // T8 / BO4: ScriptParseTree XAsset pool via GoldHEN proc_rw.
        if (getBaseAddress()) t8::init(getBaseAddress());
    } else if (isT9()) {
        // T9 / Cold War: ScriptParseTree XAsset pool (config offset or sigscan).
        if (getBaseAddress()) {
            t9::init(getBaseAddress());
            t9_statprobe::init(getBaseAddress());
        }
    } else if (isIw7()) {
        // IW7: research scaffold - config-driven buffer swap. See
        // docs/IW7_INJECTION_RESEARCH.md. Run iw7::discover() once to
        // recover the per-map name hashes before injection can work.
        if (getBaseAddress()) iw7::init(getBaseAddress(), (size_t)getModuleSize());
    } else if (isT5() || isT6()) {
        // T5 / T6: DB_FindXAssetHeader detour (rawfile for T5, parsetree for T6).
        // The handler itself branches on isT5()/isT6() by asset type.
        uintptr_t dbTarget = g_scannedDbAddr ? g_scannedDbAddr : rebaseAddress(g_game->DB_FindXAssetHeader);
        createDetour(DB_FindXAssetHeader, dbTarget);
    }
    // Unknown/unsupported game: no injector installed.

    // Resolve the cg_fov dvar for the on-screen FOV slider (T6 only).
    if (isT6() && getBaseAddress()) {
        bool fovOk = fov::init(getBaseAddress());
        dbgPrint("[fov] cg_fov dvar %s", fovOk ? "located" : "pending (retries at runtime)");
    }

    // Load overlay config once (used by overlay + T6-only console).
    overlay::OverlayConfig ovlCfg = overlay::overlayLoadConfig();
    // Console/Cbuf is T6-ONLY: the RVA (default 0x368880) is a T6 ZM offset and
    // must never be applied to T5/T7/T8 or it resolves a bogus address.
    if (isT6() && getBaseAddress()) {
        console::init(getBaseAddress(), ovlCfg.cbufRva);
    }

    menu::init(); // init() already calls refresh()

    overlay::init(ovlCfg);

    // IW7: store the saved FOV; the injection detour applies it once at map load.
    if (isIw7()) iw7::setDesiredFov(ovlCfg.fov);

    // IW7 loot dvars are set from the injected GSC watcher in-game. Calling the
    // game's command executor here (before or after overlay init) crashed the
    // game, so no exec at startup.

    dumpDiagnostics(); // write /data/DeadOps/diag.txt for remote debugging

    return nullptr;
}

static void freeScriptOverrides() {
    // The DB hook normally guards this table with g_scriptLock; take it here
    // too so teardown cannot race a hook that slipped past the drain.
    scePthreadMutexLock(&g_scriptLock);

    // Only T5/T6 populate g_scriptOverrides (T7/T8 manage their own memory).
    for (int i = 0; i < g_scriptOverrideCount; ++i) {
        scriptOverride* entry = &g_scriptOverrides[i];
        if (!entry->asset) continue;

        if (isT6()) {
            scriptParseTree* tree = (scriptParseTree*)entry->asset;
            if (tree->buffer) free(const_cast<char*>(tree->buffer));
            free(tree);
        } else {
            // T5 uses a single allocation.
            free(entry->asset);
        }
        entry->asset = nullptr;
    }
    g_scriptOverrideCount = 0;

    scePthreadMutexUnlock(&g_scriptLock);
}

void* stop_thread(void*) {
    // 1. Signal teardown and remove hooks so no NEW hook entries start.
    g_shuttingDown.store(true, std::memory_order_release);
    removeDetour(DB_FindXAssetHeader);
    menu::beginShutdown(); // clears g_initialized and removes the pad detour

    // 2. Drain hooks already in flight (bounded ~2 s so unload cannot hang).
    for (int i = 0; i < 2000 && g_inFlightHooks.load(std::memory_order_acquire) != 0; ++i)
        sceKernelUsleep(1000); // 1 ms x 2000 = ~2 s
    if (g_inFlightHooks.load(std::memory_order_acquire) != 0)
        dbgPrint("[shutdown] timed out draining in-flight hooks (%d left)",
                 g_inFlightHooks.load(std::memory_order_acquire));

    // 3. Cancel and join the full-memory GSC scanner before freeing anything.
    g_dumpCancel.store(true, std::memory_order_release);
    if (g_dumpRunning.load(std::memory_order_acquire)) {
        scePthreadJoin(g_dumpThread, nullptr);
        g_dumpRunning.store(false, std::memory_order_release);
    }

    // 4. Hooks are drained: safe to tear down dependent subsystems.
    overlay::shutdown();
    console::shutdown();
    dlcunlock::shutdown();
    t7_spt::shutdown();
    t8::shutdown();
    t9_statprobe::shutdown();
    t9::shutdown();
    iw7::shutdown();

    // 5. Free the script cache under its lock, then destroy the locks.
    freeScriptOverrides();
    scePthreadMutexDestroy(&g_scriptLock);
    menu::shutdown(); // destroys g_menuLock + g_messageLock

    GSC_CompileShutdown();

    return nullptr;
}

extern "C" {
    int module_start(size_t argc, const void* args) {
        (void)argc; (void)args;
        ScePthread thread;

        scePthreadCreate(&thread, nullptr, start_thread, nullptr, "DeadOps Init");
        scePthreadJoin(thread, nullptr);

        return 0;
    }

    int module_stop(size_t argc, const void* args) {
        (void)argc; (void)args;
        ScePthread thread;
        scePthreadCreate(&thread, nullptr, stop_thread, nullptr, "DeadOps Fini");
        scePthreadJoin(thread, nullptr);

        return 0;
    }
}
