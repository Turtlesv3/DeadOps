#include "headers.hpp"
#include "../app/thread_util.hpp"
#include "menu.hpp"
#include "../render/overlay.hpp"
#include "t7_spt.h"
#include "sprx_compat.hpp"
#include "t8_xasset.h"
#include "t9_xasset.h"
#include "t9_statprobe.h"
#include "iw7_spt.h"
#include "fov.hpp"
#include "dlc_unlock.hpp"
#include "console.hpp"
#include "goldhen.h"
#include <liborbisrender.h> // pulls in liborbisutil (http, pad, resolve)
#include "../config/ini.h"
#include "../session/forcehost.hpp"
#include "../session/t6_boot.hpp"
#include "../session/t6_start.hpp"
#include "../../games/t7/t7_control.hpp"
#include "../config/config.hpp"
#include "offsets.hpp"
#include "../re/t5_checksum.hpp"
#include "../re/sprx_compat.hpp"
#include "../re/gsc_scan.hpp"
#include "inject.hpp"
#include <sys/dmem.h>

#include <atomic>
#include <mutex>
#include <vector>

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
static int g_retiredHead = 0;

// Scripts injected without a game PMem allocator use a game-addressable mmap.
// The game owns the original buffer; we own these replacements and release them
// after the hooks have drained.
struct ReplacedScriptBuffer {
    char* ptr;
    size_t size;
};
static std::vector<ReplacedScriptBuffer> g_replacedScriptBuffers;

static void freeScriptAsset(void* asset) {
    if (!asset) return;
    if (isT6()) {
        auto* tree = (scriptParseTree*)asset;
        if (tree->buffer) free(const_cast<char*>(tree->buffer));
        free(tree);
    } else {
        free(asset);
    }
}

static void trackReplacedScriptBuffer(char* p, size_t size) {
    if (p) g_replacedScriptBuffers.push_back({p, size});
}

static void freeReplacedScriptBuffers() {
    for (auto& b : g_replacedScriptBuffers)
        sprx_compat::zoneRelease(b.ptr, b.size);
    g_replacedScriptBuffers.clear();
}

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
        else if (!strcasecmp(key, "name") || !strcasecmp(key, "slot")) {
            // Owned by the T7 menu parser; not a generic script mapping.
        }
        else if (!strcasecmp(key, "file.data")) {
            if (!currentTarget[0]) {
                // T7 consumes file.data itself; the generic loader just skips it.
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

    if (slot->asset) {
        const int capacity = (int)(sizeof(g_retiredScriptAssets) / sizeof(g_retiredScriptAssets[0]));
        int index = 0;
        if (g_retiredScriptCount < capacity) {
            index = g_retiredScriptCount++;
        } else {
            index = g_retiredHead;
            g_retiredHead = (g_retiredHead + 1) % capacity;
        }
        freeScriptAsset(g_retiredScriptAssets[index]);
        g_retiredScriptAssets[index] = slot->asset;
    }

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

    // Preserve the original checksum at buffer+0x08 before swapping a parse tree;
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

    tree->name = nameCopy; // owned copy; game may recycle the original
    tree->len = (int32_t)len;
    tree->buffer = buffer;

    cacheScript(slot, nameCopy, tree, st);

    dbgPrint("[T6] loaded %s from %s (%zu bytes)", name, path, len);
    return tree;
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
    if (declared <= (int)sizeof(declared) || (size_t)declared > fileSize) { free(blob); return original; }

    const char* src = blob + sizeof(declared);
    const size_t avail = (size_t)declared - sizeof(declared);
    size_t scan = 0;
    while (scan + 1 < avail && src[scan] != '\0') ++scan;
    if (scan + 1 + 12 > avail) { free(blob); return original; }
    ++scan; // consume NUL

    int32_t vars[3] = {0};
    memcpy(vars, src + scan, sizeof(vars));
    scan += sizeof(vars);

    const int32_t clen = vars[0];
    const int32_t ulen = vars[1];
    const int32_t blen = vars[2];
    if (clen < 0 || ulen < 0 || blen <= 0) { free(blob); return original; }
    const size_t bufBytes = clen ? (size_t)clen : (size_t)ulen;
    if (scan + bufBytes + (size_t)blen > avail) { free(blob); return original; }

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
        // S2/IW8: no published PMem allocator. Use a game-addressable mmap and
        // retain ownership so shutdown can release it. The game keeps its old
        // buffer and its own freeing rules.
        uint64_t near = ((legacyScriptFile*)original)->buffer
            ? (uint64_t)((legacyScriptFile*)original)->buffer
            : (uint64_t)original;
        dataBuf = sprx_compat::zoneAlloc(dataBytes, near);
        if (!dataBuf) { free(blob); return original; }
        trackReplacedScriptBuffer(dataBuf, dataBytes);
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
    if (declared <= (int)sizeof(declared) || (size_t)declared > fileSize) { free(blob); return original; }

    const char* src = blob + sizeof(declared);
    const size_t avail = (size_t)declared - sizeof(declared);
    size_t scan = 0;
    while (scan + 1 < avail && src[scan] != '\0') ++scan;
    if (scan + 1 + 12 > avail) { free(blob); return original; }
    ++scan;
    int32_t vars[3] = {0};
    memcpy(vars, src + scan, sizeof(vars));
    scan += sizeof(vars);

    const int32_t clen = vars[0], ulen = vars[1], blen = vars[2];
    if (clen < 0 || ulen < 0 || blen <= 0) { free(blob); return original; }
    const size_t bufBytes = clen ? (size_t)clen : (size_t)ulen;
    if (scan + bufBytes + (size_t)blen > avail) { free(blob); return original; }

    const size_t dataBytes = bufBytes + (size_t)blen + 1;
    hashedScriptFile* asset = (hashedScriptFile*)original;
    uint64_t near = asset->buffer ? (uint64_t)asset->buffer : (uint64_t)original;
    char* dataBuf = sprx_compat::zoneAlloc(dataBytes, near);
    if (!dataBuf) { free(blob); return original; }
    trackReplacedScriptBuffer(dataBuf, dataBytes);
    memcpy(dataBuf, src + scan, dataBytes - 1);
    dataBuf[dataBytes - 1] = '\0';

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
        if (type != ASSET_RAWFILE_T5)
            return original;

        // T5 asks for scripts by stem ("maps/mod_cabcon/_load_utilies") with
        // no extension. isScriptName() only accepts names ending in .gsc,
        // which rejected every such request before an override could be
        // tried. Admit a stem only when we actually hold a matching override.
        if (!isScriptName(asset))
        {
            char probe[512];
            if (!menu::getGroupOverride(asset, probe, sizeof(probe)))
                return original;
        }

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

    if (isT7())
    {
        if ((type & 0xFF) != ASSET_SCRIPTPARSETREE_T7 || !asset || !original)
            return original;
        // Log the first few SPT lookups by name so a lobby-only failure shows
        // whether the target asset is ever requested after staging.
        static int s_lookupLogs = 0;
        if (s_lookupLogs < 24) {
            ++s_lookupLogs;
            char earlyName[128] = {};
            size_t earlyLen = sizeof(earlyName) - 1;
            SceKernelVirtualQueryInfo earlyVi;
            if (sceKernelVirtualQuery((const void*)asset, 0, &earlyVi,
                                      sizeof(earlyVi)) == 0 &&
                (uintptr_t)earlyVi.end > (uintptr_t)asset &&
                (uintptr_t)earlyVi.end - (uintptr_t)asset < earlyLen)
                earlyLen = (size_t)((uintptr_t)earlyVi.end - (uintptr_t)asset);
            if (gh_read(earlyName, (uint64_t)asset, (uint32_t)earlyLen) == 0)
                DO_DBG("t7", "hook: SPT lookup %d type=0x%X name='%.*s'",
                        s_lookupLogs, (unsigned int)type,
                        (int)earlyLen, earlyName);
            else
                DO_DBG("t7", "hook: SPT lookup %d type=0x%X name=%p",
                        s_lookupLogs, (unsigned int)type, (const void*)asset);
        }
        // Never dereference a game-supplied name pointer without a bound check.
        char hookName[128] = {};
        size_t hookNameLen = sizeof(hookName) - 1;
        SceKernelVirtualQueryInfo hookVi;
        if (sceKernelVirtualQuery((const void*)asset, 0, &hookVi, sizeof(hookVi)) == 0 &&
            (uintptr_t)hookVi.end > (uintptr_t)asset &&
            (uintptr_t)hookVi.end - (uintptr_t)asset < hookNameLen)
            hookNameLen = (size_t)((uintptr_t)hookVi.end - (uintptr_t)asset);
        if (gh_read(hookName, (uint64_t)asset, (uint32_t)hookNameLen) != 0 ||
            strncmp(hookName, "scripts/shared/duplicaterender_mgr.gsc", 38) != 0)
            return original;
        t7_spt::noteAssetRequest();
        static std::recursive_mutex g_t7Lock;
        std::lock_guard<std::recursive_mutex> guard(g_t7Lock);

        struct Spt { uint64_t name; uint32_t len; uint32_t pad; void* buffer; };
        auto* spt = reinterpret_cast<Spt*>(original);
        if (!spt->buffer) return original;
        DO_DBG("t7", "hook: matched asset type=0x%X spt=%p buffer=%p len=%u",
               (unsigned int)type, original, spt->buffer, spt->len);

        static Spt* target = nullptr;
        if (target && target != spt) return original;
        target = spt;

        static void* origSaved = nullptr;
        static uint32_t origLen = 0;
        static uint64_t ogMagic = 0;
        static uint32_t ogCrc = 0;
        static void* installedPtr = nullptr;
        static uint64_t installedKey = 0;
        static char* s_slot = nullptr;
        static size_t s_slotSize = 0;
        if (origSaved != spt->buffer && installedPtr != spt->buffer) {
            origSaved = spt->buffer;
            origLen = spt->len;
            ogMagic = *(const uint64_t*)origSaved;
            ogCrc = *(const uint32_t*)((const char*)origSaved + 8);
            installedPtr = nullptr;
            installedKey = 0;
            sprx_compat::zoneRelease(s_slot, s_slotSize);
            s_slot = nullptr;
            s_slotSize = 0;
        }

        const void* data = nullptr;
        size_t len = 0;
        if (!t7_spt::stagedBuffer(&data, &len)) {
            if (installedPtr && spt->buffer == installedPtr) {
                spt->buffer = origSaved;
                installedPtr = nullptr;
                installedKey = 0;
                DO_INFO("t7", "asset hook restored original buffer");
            }
            return original;
        }
        DO_DBG("t7", "hook: staged=%p len=%u magic=%llx original=%llx",
               data, (unsigned int)len, (unsigned long long)*(const uint64_t*)data,
               (unsigned long long)ogMagic);
        if (len < 0x48 || *(const uint64_t*)data != ogMagic)
            return original;

        uint64_t key = 0xCBF29CE484222325ull;
        for (size_t i = 0; i < len; ++i) {
            key ^= (unsigned char)((const char*)data)[i];
            key *= 0x100000001B3ull;
        }
        DO_DBG("t7", "hook: key=%llx installed=%llx ptr=%p installedPtr=%p",
               (unsigned long long)key, (unsigned long long)installedKey,
               spt->buffer, installedPtr);
        if (key == installedKey && spt->buffer == installedPtr)
            return original;

        char* dst = nullptr;
        if (len <= origLen) {
            dst = (char*)origSaved;
        } else if (s_slot && s_slotSize >= len) {
            dst = s_slot;
        } else {
            dst = sprx_compat::zoneAlloc(len, (uint64_t)origSaved);
            if (!dst) return original;
            sprx_compat::zoneRelease(s_slot, s_slotSize);
            s_slot = dst;
            s_slotSize = len;
        }
        DO_INFO("t7", "hook: writing %u bytes to dst=%p (inplace=%d)",
                (unsigned int)len, dst, dst == origSaved);
        memcpy(dst, data, len);
        *(uint32_t*)(dst + 8) = ogCrc;
        spt->buffer = dst;
        DO_INFO("t7", "hook: swap complete spt->buffer=%p", spt->buffer);
        installedPtr = dst;
        installedKey = key;
        DO_INFO("t7", "asset hook installed %s (%llu bytes)", asset,
                (unsigned long long)len);
        return original;
    }

    if (isHashedLegacy())
    {
        uint64_t expected = g_game->script ? strtoull(g_game->script, nullptr, 16) : 0;
        if (expected == 0 || (uint64_t)(uintptr_t)asset != expected)
            return original;

        SceKernelStat st;
        char path[512];
        scePthreadMutexLock(&g_scriptLock);
        if (!findScriptOverride(g_game, g_game->script, path, sizeof(path), &st)) {
            scePthreadMutexUnlock(&g_scriptLock);
            return original;
        }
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
        scePthreadMutexLock(&g_scriptLock);
        if (!findScriptOverride(g_game, asset, path, sizeof(path), &st)) {
            scePthreadMutexUnlock(&g_scriptLock);
            return original;
        }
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

    if (!g_game)
        DO_WARN("core", "no supported game detected - GUI only, injectors skipped");

    // Enables liborbisutil::http::download, used by the vendored texture
    // loader; without this it logs "Http is not initialized".
    if (!liborbisutil::http::initialize())
        DO_WARN("core", "http subsystem init failed - remote textures unavailable");

    // dump_gsc=1 in [general] enables asset dumping from startup, before the
    // game has requested its scripts.
    g_dumpGsc = config::boolean("general", "dump_gsc", false);

    if (g_game) {
        deadops_inject::init();
        forcehost::init();
    }

    // Load overlay config once (used by overlay + T6-only console).
    overlay::OverlayConfig ovlCfg = overlay::overlayLoadConfig();
    menu::init(); // init() already calls refresh()

    overlay::init(ovlCfg);

    // First boot creates an empty file (no entries exist yet at config::init());
    // write the full default config once the runtime defaults are live.
    if (config::firstBoot()) overlay::saveConfig();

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
        freeScriptAsset(entry->asset);
        entry->asset = nullptr;
    }
    g_scriptOverrideCount = 0;

    for (int i = 0; i < g_retiredScriptCount; ++i) {
        freeScriptAsset(g_retiredScriptAssets[i]);
        g_retiredScriptAssets[i] = nullptr;
    }
    g_retiredScriptCount = 0;
    g_retiredHead = 0;

    freeReplacedScriptBuffers();

    scePthreadMutexUnlock(&g_scriptLock);
}

void* stop_thread(void*) {
    // 1. Signal teardown and remove hooks so no NEW hook entries start.
    g_shuttingDown.store(true, std::memory_order_release);
    forcehost::shutdown();
    t6_start::shutdown();
    t6_boot::shutdown();
    deadops_inject::detachEarly();
    menu::beginShutdown(); // clears g_initialized and removes the pad detour

    // 2. Drain hooks already in flight (bounded ~2 s so unload cannot hang).
    for (int i = 0; i < 2000 && g_inFlightHooks.load(std::memory_order_acquire) != 0; ++i)
        sceKernelUsleep(1000); // 1 ms x 2000 = ~2 s
    if (g_inFlightHooks.load(std::memory_order_acquire) != 0) {
        DO_ERR("shutdown", "timed out draining %d in-flight hooks; locks left alive",
               g_inFlightHooks.load(std::memory_order_acquire));
        // Never destroy a mutex a detached hook still holds.
        return nullptr;
    }

    // 3. Cancel and join the full-memory GSC scanner before freeing anything.
    stopDumpThread();

    // 4. Hooks are drained: safe to tear down dependent subsystems.
    // console::shutdown() runs before overlay::shutdown() tears down the
    // hooking backend its callbacks use.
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

        if (!thread_util::spawn(&thread, start_thread, nullptr, "DeadOps Init")) {
            DO_ERR("core", "cannot create init thread");
            return 1;
        }
        scePthreadJoin(thread, nullptr);

        return 0;
    }

    int module_stop(size_t argc, const void* args) {
        (void)argc; (void)args;
        ScePthread thread;
        if (!thread_util::spawn(&thread, stop_thread, nullptr, "DeadOps Fini")) {
            DO_ERR("core", "cannot create shutdown thread");
            return 1;
        }
        scePthreadJoin(thread, nullptr);

        return 0;
    }
}
