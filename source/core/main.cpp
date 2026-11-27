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
#include <liborbisrender.h> // pulls in liborbisutil (http, pad, resolve)
#include "ini.h"
#include "config.hpp"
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
    uint64_t generation;
};

static ScePthreadMutex g_scriptLock;
static scriptOverride g_scriptOverrides[128];
static int g_scriptOverrideCount = 0;
static std::atomic<uint64_t> g_scriptGeneration{0};

// Freed assets are retired instead of released immediately: the game may still
// hold a pointer to a buffer it got earlier in the frame.
static void* g_retiredScriptAssets[128];
static int g_retiredScriptCount = 0;

void invalidateScriptCache() {
    ++g_scriptGeneration;
    dbgPrint("[cache] invalidated T5/T6 script cache (generation %llu)",
             (unsigned long long)g_scriptGeneration.load(std::memory_order_relaxed));
}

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
    if (!text) {
        // inject.conf is optional for most games. The refresh loop retries it
        // every frame, so report a missing file once at DEBUG and stay quiet.
        bool missing = false;
        {
            FILE* probe = fopen(confPath, "rb");
            if (!probe) missing = true;
            else fclose(probe);
        }
        if (missing) {
            static bool s_missingLogged = false;
            if (!s_missingLogged) {
                DO_DBG("config", "no optional config at %s", confPath);
                s_missingLogged = true;
            }
        } else {
            DO_WARN("config", "cannot read %s", confPath);
        }
        return false;
    }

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

    // 0a. T5/T6 grouped folders: a subfolder named after the menu (or anything
    // else) maps its internal structure back to the real engine asset path.
    if (isT5() || isT6()) {
        char groupPath[512];
        if (menu::getGroupOverride(name, groupPath, sizeof(groupPath)) &&
            menu::isPathActive(groupPath) &&
            sceKernelStat(groupPath, st) >= 0 && !SCE_KERNEL_S_ISDIR(st->st_mode)) {
            int n = snprintf(path, cap, "%s", groupPath);
            return n > 0 && (size_t)n < cap;
        }
    }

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

        if (entry->generation == g_scriptGeneration.load(std::memory_order_acquire) &&
            entry->size == st.st_size &&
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

    if (slot->asset && g_retiredScriptCount < (int)(sizeof(g_retiredScriptAssets)/sizeof(g_retiredScriptAssets[0])))
        g_retiredScriptAssets[g_retiredScriptCount++] = slot->asset;

    slot->name = name;
    slot->asset = asset;
    slot->size = st.st_size;
    slot->mtimeSec = st.st_mtim.tv_sec;
    slot->mtimeNsec = st.st_mtim.tv_nsec;
    slot->generation = g_scriptGeneration.load(std::memory_order_acquire);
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
        DO_ERR("script", "T5 load FAILED %s: could not read %s", name, path);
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

static scriptParseTree* t6LoadScript(const char* name, scriptParseTree* original) {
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
        DO_ERR("script", "T6 load FAILED %s: could not read %s", name, path);
        return nullptr;
    }

    if (len < 0x40 || *(const uint64_t*)buffer != GSC_MAGIC_T6) {
        size_t objLen = 0;
        const void* obj = GSC_CompileT6(name, buffer, len, &objLen);

        if (!obj || objLen < 0x40) {
            DO_ERR("script", "T6 compile FAILED %s: %s", name, GSC_CompileError());
            GSC_CompileFree(const_cast<void*>(obj));
            free(buffer);
            return nullptr;
        }

        char* compiled = (char*)malloc(objLen);
        if (!compiled) {
            DO_ERR("script", "T6 compile FAILED %s: out of memory for %zu bytes", name, objLen);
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

    // the original checksum at buffer+0x08 before swapping a parse tree;
    // discarding it is the "magic passes, execution faults" failure mode.
    if (original && original->buffer && len >= 0x40) {
        uint32_t originalCrc = 0;
        memcpy(&originalCrc, original->buffer + 0x08, sizeof(originalCrc));
        memcpy(buffer + 0x08, &originalCrc, sizeof(originalCrc));
    }

    const size_t nameLen = strlen(name);

    scriptParseTree* tree = (scriptParseTree*)malloc(sizeof(scriptParseTree) + nameLen + 1);
    if (!tree) {
        free(buffer);
        return nullptr;
    }

    char* nameCopy = (char*)(tree + 1);
    memcpy(nameCopy, name, nameLen + 1);

    tree->name = (original && original->name) ? original->name : nameCopy;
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
    if (fd < 0) { DO_ERR("dump", "open failed: %s", path); return; }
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
        DO_ERR("dump", "thread create FAILED");
        g_dumpRunning.store(false, std::memory_order_release);
        return;
    }
    // Joinable on purpose — stop_thread cancels and joins before teardown.
}

// Generic legacy ScriptFile injector (IW6/S1/H1/H2). The staged file is the
// serialized blob emitted by the PC tool: [int size][name NUL][clen][ulen][blen]
// [buffer bytes][bytecode bytes]. The game's own PMem allocator is used because
// the returned asset must live in the game's script heap.
using PmemAlloc_t = void* (*)(uint32_t, uint32_t, uint32_t, int32_t);

static void* genericLoadScript(const gameInfo* game, const char* name,
    const char* path, const SceKernelStat& st, void* original)
{
    if (!game || !path || !original)
        return original;

    const size_t fileSize = (size_t)st.st_size;
    if (fileSize < 4 + 1 + 12 || fileSize > 64u * 1024u * 1024u)
        return original;

    int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0)
        return original;

    char* blob = (char*)malloc(fileSize + 1);
    if (!blob) { sceKernelClose(fd); return original; }
    ssize_t got = sceKernelRead(fd, blob, fileSize);
    sceKernelClose(fd);
    if (got < (ssize_t)fileSize) { free(blob); return original; }
    blob[fileSize] = '\0';

    int declared = 0;
    memcpy(&declared, blob, sizeof(declared));
    if (declared <= 0 || (size_t)declared > fileSize) { free(blob); return original; }

    const char* src = blob + sizeof(declared);
    size_t scan = 0;
    while (scan + 1 < (size_t)declared && src[scan] != '\0') ++scan;
    if (scan + 1 + 12 > (size_t)declared) { free(blob); return original; }
    ++scan; // consume NUL

    int32_t vars[3] = {0};
    memcpy(vars, src + scan, sizeof(vars));
    scan += sizeof(vars);

    const int32_t clen = vars[0];
    const int32_t ulen = vars[1];
    const int32_t blen = vars[2];
    if (clen < 0 || ulen < 0 || blen <= 0) { free(blob); return original; }
    const size_t bufBytes = clen ? (size_t)clen : (size_t)ulen;
    if (scan + bufBytes + (size_t)blen > (size_t)declared) { free(blob); return original; }

    const size_t dataBytes = bufBytes + (size_t)blen + 1;
    uintptr_t allocAddr = game->pmemAlloc ? rebaseAddress(game->pmemAlloc) : 0;
    char* dataBuf = nullptr;
    legacyScriptFile* custom = nullptr;

    if (allocAddr && hasValidOffset(allocAddr))
    {
        PmemAlloc_t alloc = (PmemAlloc_t)allocAddr;
        dataBuf = (char*)alloc((uint32_t)dataBytes, 4, 2, 5);
        if (!dataBuf) { free(blob); return original; }
        custom = (legacyScriptFile*)alloc(sizeof(legacyScriptFile), 4, 2, 5);
    }
    else
    {
        // S2/IW8: no published PMem allocator. Repoint the game's own asset at
        // process-local buffers instead of allocating a second ScriptFile.
        dataBuf = (char*)malloc(dataBytes);
        custom = (legacyScriptFile*)original;
    }
    if (!dataBuf || !custom) { free(blob); return original; }

    memcpy(dataBuf, src + scan, dataBytes - 1);
    dataBuf[dataBytes - 1] = '\0';
    custom->name = ((legacyScriptFile*)original)->name;
    custom->compressedLen = clen;
    custom->len = ulen;
    custom->bytecodeLen = blen;
    custom->buffer = dataBuf;
    custom->bytecode = (unsigned char*)(dataBuf + bufBytes);

    free(blob);
    dbgPrint("[generic] replaced %s (%d/%d/%d bytes)", name, clen, ulen, blen);
    return custom;
}

// Hashed ScriptFile games (IW9/JUP/T10 MP). The engine passes the 64-bit asset
// hash in place of a name; the staged file is the same serialized blob format.
static void* loadHashedScript(const gameInfo* game, const char* path,
    const SceKernelStat& st, void* original)
{
    if (!game || !path || !original)
        return original;

    const size_t fileSize = (size_t)st.st_size;
    if (fileSize < 4 + 1 + 12 || fileSize > 64u * 1024u * 1024u)
        return original;

    int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0)
        return original;

    char* blob = (char*)malloc(fileSize + 1);
    if (!blob) { sceKernelClose(fd); return original; }
    ssize_t got = sceKernelRead(fd, blob, fileSize);
    sceKernelClose(fd);
    if (got < (ssize_t)fileSize) { free(blob); return original; }
    blob[fileSize] = '\0';

    int declared = 0;
    memcpy(&declared, blob, sizeof(declared));
    if (declared <= 0 || (size_t)declared > fileSize) { free(blob); return original; }

    const char* src = blob + sizeof(declared);
    size_t scan = 0;
    while (scan + 1 < (size_t)declared && src[scan] != '\0') ++scan;
    if (scan + 1 + 12 > (size_t)declared) { free(blob); return original; }
    ++scan;
    int32_t vars[3] = {0};
    memcpy(vars, src + scan, sizeof(vars));
    scan += sizeof(vars);

    const int32_t clen = vars[0], ulen = vars[1], blen = vars[2];
    if (clen < 0 || ulen < 0 || blen <= 0) { free(blob); return original; }
    const size_t bufBytes = clen ? (size_t)clen : (size_t)ulen;
    if (scan + bufBytes + (size_t)blen > (size_t)declared) { free(blob); return original; }

    const size_t dataBytes = bufBytes + (size_t)blen + 1;
    char* dataBuf = (char*)malloc(dataBytes);
    if (!dataBuf) { free(blob); return original; }
    memcpy(dataBuf, src + scan, dataBytes - 1);
    dataBuf[dataBytes - 1] = '\0';

    hashedScriptFile* asset = (hashedScriptFile*)original;
    asset->compressedLen = clen;
    asset->len = ulen;
    asset->bytecodeLen = blen;
    asset->buffer = dataBuf;
    asset->bytecode = (unsigned char*)(dataBuf + bufBytes);

    free(blob);
    dbgPrint("[hashed] replaced %s (%d/%d/%d bytes)", game->script, clen, ulen, blen);
    return asset;
}

void* DB_FindXAssetHeader_h(int type, const char* asset, bool errorIfMissing, int waitTime) {
    (void)errorIfMissing;
    (void)waitTime;

    InFlightGuard inFlight;
    // Capture the trampoline before anything can touch shared state. The
    // stub stays mapped after detach, so this call is safe during teardown.
    auto trampoline = DB_FindXAssetHeader_s;
    void* original = trampoline(type, asset, errorIfMissing, waitTime);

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

        scriptParseTree* custom = t6LoadScript(asset, (scriptParseTree*)original);

        scePthreadMutexUnlock(&g_scriptLock);

        return custom ? custom : original;
    }

    if (isHashedLegacy())
    {
        uint64_t expected = g_game->script ? strtoull(g_game->script, nullptr, 16) : 0;
        if (expected == 0 || (uint64_t)(uintptr_t)asset != expected)
            return original;

        SceKernelStat st;
        char path[512];
        if (!findScriptOverride(g_game, g_game->script, path, sizeof(path), &st))
            return original;

        scePthreadMutexLock(&g_scriptLock);
        void* custom = loadHashedScript(g_game, path, st, original);
        scePthreadMutexUnlock(&g_scriptLock);
        return custom ? custom : original;
    }

    if (isGenericLegacy())
    {
        // The engine requests these assets by numeric name ("988", "42312"...).
        if (!g_game->script || strcasecmp(asset, g_game->script))
            return original;

        SceKernelStat st;
        char path[512];
        if (!findScriptOverride(g_game, asset, path, sizeof(path), &st))
            return original;

        scePthreadMutexLock(&g_scriptLock);
        void* custom = genericLoadScript(g_game, asset, path, st, original);
        scePthreadMutexUnlock(&g_scriptLock);
        return custom ? custom : original;
    }

    return original;
}

static void ensureDir(const char* path) {
    if (!path || !path[0]) return;
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", path);
    char* slash = strrchr(buf, '/');
    if (slash && slash != buf) {
        *slash = '\0';
        ensureDir(buf);
        *slash = '/';
    }
    sceKernelMkdir(buf, 0777);
}

// Create the full data layout on every launch, regardless of detected game.
static void ensureDataLayout() {
    ensureDir("/data/DeadOps");
    ensureDir("/data/DeadOps/dump");
    ensureDir("/data/DeadOps/fonts");
    for (const gameInfo& g : gameTable) ensureDir(g.folder);
    static const char* const kExtra[] = {
        "/data/DeadOps/t7/sp", "/data/DeadOps/t7/zm", "/data/DeadOps/t7/mp",
        "/data/DeadOps/t9/mp",  "/data/DeadOps/t9/zm",
        "/data/DeadOps/iw7/mp", "/data/DeadOps/iw7/zm"
    };
    for (const char* path : kExtra) ensureDir(path);
}

void* start_thread(void*) {
    ensureDataLayout();
    deadops::log::init(); // truncate log.txt and write the one-line build stamp
    config::init();        // one authoritative file; creates deadops.ini on first boot
    refreshDebugLogFlag(); // debug flag now lives in [general] debug

    infoPrint("DeadOps - multi-game GSC injector + ImGui overlay");

    // Reset in case the module is reloaded without a fresh static image.
    g_shuttingDown.store(false, std::memory_order_release);

    // Must happen before ANY detour is installed: the DB hook can reach
    // menu::isPathActive() from a loader thread immediately after attach.
    menu::initLock();

    detectAndNotifyGame();

    if (scePthreadMutexInit(&g_scriptLock, nullptr, "Scripts") < 0) {
        DO_ERR("core", "cannot initialise script cache mutex");
        return nullptr;
    }

    if (!g_game) {
        DO_ERR("core", "no supported game detected - injectors skipped");
        return nullptr;
    }

    // Enables liborbisutil::http::download, used by the vendored texture
    // loader; without this it logs "Http is not initialized".
    if (!liborbisutil::http::initialize())
        DO_WARN("core", "http subsystem init failed - remote textures unavailable");

    // dump_gsc=1 in [general] enables asset dumping from startup, before the
    // game has requested its scripts.
    g_dumpGsc = config::boolean("general", "dump_gsc", false);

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
        if (getBaseAddress() && getModuleSize()) {
            if (!t7_spt::init(getBaseAddress(), (size_t)getModuleSize()))
                DO_ERR("inject", "T7 SPT init failed");
        } else DO_ERR("inject", "T7 init skipped - no executable region");
    } else if (isT8()) {
        // T8 / BO4: ScriptParseTree XAsset pool via GoldHEN proc_rw.
        if (getBaseAddress()) {
            if (!t8::init(getBaseAddress()))
                DO_ERR("inject", "T8 XAsset pool init failed");
        } else DO_ERR("inject", "T8 init skipped - no executable region");
    } else if (isT9()) {
        // T9 / Cold War: ScriptParseTree XAsset pool (config offset or sigscan).
        if (getBaseAddress()) {
            if (!t9::init(getBaseAddress()))
                DO_ERR("inject", "T9 XAsset pool init failed");
            t9_statprobe::init(getBaseAddress());
        } else DO_ERR("inject", "T9 init skipped - no executable region");
    } else if (isIw7()) {
        // IW7: research scaffold - config-driven buffer swap. See
        // docs/IW7_INJECTION_RESEARCH.md. Run iw7::discover() once to
        // recover the per-map name hashes before injection can work.
        if (getBaseAddress()) {
            if (!iw7::init(getBaseAddress(), (size_t)getModuleSize()))
                DO_ERR("inject", "IW7 init failed");
        } else DO_ERR("inject", "IW7 init skipped - no executable region");
    } else if (isT5() || isT6() || isGenericLegacy() || isHashedLegacy()) {
        // DB_FindXAssetHeader detour. T5 uses rawfiles, T6 uses parse trees,
        // generic legacy games use the serialized ScriptFile loader.
        uintptr_t dbTarget = g_scannedDbAddr ? g_scannedDbAddr : rebaseAddress(g_game->DB_FindXAssetHeader);
        if (hasValidOffset(dbTarget)) createDetour(DB_FindXAssetHeader, dbTarget);
    }
    // Unknown/unsupported game: no injector installed.

    // Resolve the cg_fov dvar for the on-screen FOV slider (T6 only).
    if (isT6() && getBaseAddress()) {
        bool fovOk = fov::init(getBaseAddress());
        if (fovOk) DO_DBG("fov", "cg_fov dvar located");
        else DO_WARN("fov", "cg_fov dvar pending (retries at runtime)");

    }

    // Load overlay config once (used by overlay + T6-only console).
    overlay::OverlayConfig ovlCfg = overlay::overlayLoadConfig();
    // Console/Cbuf is T6-ONLY: the RVA (default 0x368880) is a T6 ZM offset and
    // must never be applied to T5/T7/T8 or it resolves a bogus address.
    if (isT6() && getBaseAddress()) {
        if (!console::init(getBaseAddress(), ovlCfg.cbufRva))
            DO_WARN("console", "command executor init failed");
    }

    menu::init(); // init() already calls refresh()

    overlay::init(ovlCfg);

    // IW7: store the saved FOV; the injection detour applies it once at map load.
    if (isIw7()) iw7::setDesiredFov(ovlCfg.fov);

    // IW7 loot dvars are set from the injected GSC watcher in-game. Calling the
    // game's command executor here (before or after overlay init) crashed the
    // game, so no exec at startup.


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

    for (int i = 0; i < g_retiredScriptCount; ++i) {
        void* asset = g_retiredScriptAssets[i];
        if (!asset) continue;
        if (isT6()) {
            scriptParseTree* tree = (scriptParseTree*)asset;
            if (tree->buffer) free(const_cast<char*>(tree->buffer));
            free(tree);
        } else {
            free(asset);
        }
        g_retiredScriptAssets[i] = nullptr;
    }
    g_retiredScriptCount = 0;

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
    // console owns hooks created through MinHook, so it must shut down BEFORE
    // overlay::shutdown() calls MH_Uninitialize(). Otherwise its MH_RemoveHook
    // calls run against an uninitialized MinHook.
    console::shutdown();
    fov::shutdown();
    overlay::shutdown();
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
    liborbisutil::http::finalize();

    return nullptr;
}

extern "C" {
    int module_start(size_t argc, const void* args) {
        (void)argc; (void)args;
        ScePthread thread;

        int rc = scePthreadCreate(&thread, nullptr, start_thread, nullptr, "DeadOps Init");
        if (rc < 0) {
            DO_ERR("core", "cannot create init thread (rc=%d)", rc);
            return 1;
        }
        scePthreadJoin(thread, nullptr);

        return 0;
    }

    int module_stop(size_t argc, const void* args) {
        (void)argc; (void)args;
        ScePthread thread;
        int rc = scePthreadCreate(&thread, nullptr, stop_thread, nullptr, "DeadOps Fini");
        if (rc < 0) {
            DO_ERR("core", "cannot create shutdown thread (rc=%d)", rc);
            return 1;
        }
        scePthreadJoin(thread, nullptr);

        return 0;
    }
}
