#include "t8_xasset.h"
#include "headers.hpp"
#include "utilities.hpp"
#include "goldhen.h"
#include "ini.h"

// ScriptParseTree entry and XAsset pool layout (0x20-byte entries).
struct SptEntry {
    uint64_t nameHash;   // +0x00
    uint64_t pad;        // +0x08
    void* buffer;        // +0x10
    uint32_t bufferLen;  // +0x18
    uint32_t unk;        // +0x1C
};
struct XAssetPool {
    void* pool;
    uint32_t itemSize;
    int32_t itemCount;
    uint8_t singleton;
    int32_t allocCount;
    void* freeHead;
};

static constexpr uint32_t kMaxScriptSize = 16u * 1024u * 1024u;
static constexpr size_t    kSptEntrySize  = 0x20;

static uint64_t g_base = 0;
static uint64_t g_poolAddr = 0;   // address of the XAssetPool struct (base + offset)
static bool g_ready = false;

// Config: offsets + scripts.
static uint64_t g_poolOffset = 0x4A501C0; // overridable via config
static t8::ConfigScript g_scripts[64];
static int g_scriptCount = 0;

// Per-slot original buffer for restore plus our last injected buffer, so
// repeated inject/unload cycles don't leak allocations.
struct Orig { int index; void* buffer; uint32_t len; void* injected; };
static Orig g_orig[64];
static int g_origCount = 0;

// A buffer swapped into an SPT entry can still be referenced by the game after
// the entry is restored. Freeing it inline risks a use-after-free; retire it
// into a ring the way T7/T9 do and release it at shutdown or on wrap.
static constexpr int kRetiredCapacity = 16;
static void* g_retiredBuffers[kRetiredCapacity] = {};
static int g_retiredHead = 0;

static void retireBuffer(void* p) {
    if (!p) return;
    if (g_retiredBuffers[g_retiredHead])
        free(g_retiredBuffers[g_retiredHead]);
    g_retiredBuffers[g_retiredHead] = p;
    g_retiredHead = (g_retiredHead + 1) % kRetiredCapacity;
}

static void freeRetiredBuffers() {
    for (int i = 0; i < kRetiredCapacity; ++i) {
        free(g_retiredBuffers[i]);
        g_retiredBuffers[i] = nullptr;
    }
    g_retiredHead = 0;
}

static bool readBytes(void* dst, uint64_t addr, uint32_t len) {
    return gh_read(dst, addr, len) == 0;
}
static bool writeBytes(void* src, uint64_t addr, uint32_t len) {
    return gh_write(src, addr, len) == 0;
}

// Parse a hex string into u64 (with optional 0x prefix).
static uint64_t parseHex(const char* s) {
    if (!s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    uint64_t v = 0;
    while (*s) {
        char c = *s++;
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = (v << 4) | (uint32_t)d;
    }
    return v;
}

static void parseConfigFile(const char* path) {
    size_t len = 0;
    char* text = readWholeFile(path, &len, 64 * 1024);
    if (!text) return;

    IniParser ini(text); // takes ownership of text
    char name[128] = {0};
    char dataPath[512] = {0};
    uint64_t hash = 0;
    int index = -1;
    const char* key;
    const char* val;

    while (ini.next(&key, &val) &&
           g_scriptCount < (int)(sizeof(g_scripts)/sizeof(g_scripts[0]))) {
        if (!strcmp(key, "pool_offset")) {
            g_poolOffset = parseHex(val);
        } else if (!strcmp(key, "name")) {
            strncpy(name, val, sizeof(name)-1);
        } else if (!strcmp(key, "hash")) {
            hash = parseHex(val);
        } else if (!strcmp(key, "index")) {
            index = atoi(val);
        } else if (!strcmp(key, "file.data") || !strcmp(key, "file_data") || !strcmp(key, "data")) {
            strncpy(dataPath, val, sizeof(dataPath)-1);
            if (dataPath[0]) {
                t8::ConfigScript* sc = &g_scripts[g_scriptCount++];
                memset(sc, 0, sizeof(*sc));
                strncpy(sc->dataPath, dataPath, sizeof(sc->dataPath)-1);
                strncpy(sc->name, name[0] ? name : dataPath, sizeof(sc->name)-1);
                sc->nameHash = hash;
                sc->index = index;
                // Start un-injected; the overlay toggle depends on this state.
                sc->enabled = false;
                name[0] = '\0'; dataPath[0] = '\0'; hash = 0; index = -1;
            }
        }
    }
}

bool t8::init(uint64_t base) {
    g_base = base;
    g_poolAddr = 0;
    g_ready = false;
    g_scriptCount = 0;
    g_origCount = 0;
    g_poolOffset = 0x4A501C0;

    static const char* folders[] = { "/data/DeadOps/t8", "/data/t8" };
    for (const char* f : folders) {
        char path[512];
        snprintf(path, sizeof(path), "%s/t8_offsets.ini", f);
        parseConfigFile(path);
    }

    if (!g_base) { DO_ERR("inject", "T8 init FAILED: no base"); return false; }

    g_poolAddr = g_base + g_poolOffset;
    XAssetPool pool;
    memset(&pool, 0, sizeof(pool));
    if (!readBytes(&pool, g_poolAddr, sizeof(pool)) || !pool.pool ||
        pool.itemCount <= 0 || pool.itemCount > 100000) {
        DO_ERR("inject", "T8 pool invalid @0x%llX (pool=%p count=%d) - check t8_offsets.ini pool_offset",
                 (unsigned long long)g_poolAddr, pool.pool, pool.itemCount);
        return false;
    }
    g_ready = true;
    dbgPrint("[T8] init OK: pool=0x%llX items=%d itemSize=%u",
             (unsigned long long)pool.pool, pool.itemCount, pool.itemSize);
    return true;
}

bool t8::isReady() { return g_ready && g_poolAddr != 0; }

void t8::logStatus() {
    if (!isReady()) { dbgPrint("[T8] not ready (check pool_offset)"); return; }
    XAssetPool pool;
    readBytes(&pool, g_poolAddr, sizeof(pool));
    dbgPrint("[T8] pool=0x%llX items=%d scripts=%d",
             (unsigned long long)pool.pool, pool.itemCount, g_scriptCount);
}

int t8::reloadConfig() {
    g_scriptCount = 0;
    static const char* folders[] = { "/data/DeadOps/t8", "/data/t8" };
    for (const char* f : folders) {
        char path[512];
        snprintf(path, sizeof(path), "%s/t8_offsets.ini", f);
        uint64_t savedOffset = g_poolOffset;
        parseConfigFile(path);
        if (g_poolOffset == 0) g_poolOffset = savedOffset;
    }

    // parseConfigFile may have changed g_poolOffset; keep the live address in sync.
    XAssetPool pool;
    memset(&pool, 0, sizeof(pool));
    if (g_base) {
        g_poolAddr = g_base + g_poolOffset;
        if (!readBytes(&pool, g_poolAddr, sizeof(pool)) || !pool.pool ||
            pool.itemCount <= 0 || pool.itemCount > 100000) {
            g_ready = false;
            dbgPrint("[T8] reload: pool invalid @0x%llX - check pool_offset",
                     (unsigned long long)g_poolAddr);
        } else {
            g_ready = true;
        }
    }
    return g_scriptCount;
}

int t8::getCount() { return g_scriptCount; }
const t8::ConfigScript* t8::get(int i) { return (i >= 0 && i < g_scriptCount) ? &g_scripts[i] : nullptr; }

static int32_t findEntryIndex(uint64_t hash, int index, int32_t count) {
    if (index >= 0 && index < count) return index;
    if (hash == 0) return -1;
    XAssetPool pool;
    if (!readBytes(&pool, g_poolAddr, sizeof(pool))) return -1;
    uint64_t entriesAddr = (uint64_t)pool.pool;
    for (int32_t i = 0; i < count; ++i) {
        SptEntry e;
        if (!readBytes(&e, entriesAddr + (uint64_t)i * kSptEntrySize, sizeof(e))) continue;
        if (e.nameHash == hash) return i;
    }
    return -1;
}

bool t8::apply(int i, char* status, size_t statusCap) {
    if (!isReady() || i < 0 || i >= g_scriptCount) {
        if (status && statusCap) snprintf(status, statusCap, "not ready");
        return false;
    }
    t8::ConfigScript* sc = &g_scripts[i];

    XAssetPool pool;
    if (!readBytes(&pool, g_poolAddr, sizeof(pool))) {
        if (status) snprintf(status, statusCap, "pool read fail");
        return false;
    }
    int32_t idx = findEntryIndex(sc->nameHash, sc->index, pool.itemCount);
    if (idx < 0) {
        if (status) snprintf(status, statusCap, "entry not found");
        return false;
    }

    uint64_t entryAddr = (uint64_t)pool.pool + (uint64_t)idx * kSptEntrySize;
    SptEntry e{};
    if (!readBytes(&e, entryAddr, sizeof(e))) {
        if (status) snprintf(status, statusCap, "entry read fail");
        return false;
    }

    size_t len = 0;
    char* data = readWholeFile(sc->dataPath, &len, kMaxScriptSize);
    if (!data) {
        if (status) snprintf(status, statusCap, "cannot read file");
        return false;
    }

    // Save original once; free any buffer we injected on a previous apply.
    int slot = -1;
    for (int k = 0; k < g_origCount; ++k)
        if (g_orig[k].index == idx) { slot = k; break; }
    if (slot < 0 && g_origCount < (int)(sizeof(g_orig)/sizeof(g_orig[0]))) {
        slot = g_origCount++;
        g_orig[slot].index = idx;
        g_orig[slot].buffer = e.buffer;
        g_orig[slot].len = e.bufferLen;
        g_orig[slot].injected = nullptr;
    }
    if (slot < 0) {
        // No room to record the original - writing would leak an unrestorable buffer.
        free(data);
        if (status) snprintf(status, statusCap, "no free slot");
        return false;
    }
    char* mem = (char*)malloc(len + 1);
    if (!mem) { free(data); if (status) snprintf(status, statusCap, "malloc fail"); return false; }
    memcpy(mem, data, len);
    free(data);

    // Keep the previous buffer alive until both writes are confirmed: until
    // then the game still points at it.
    void* previous = g_orig[slot].injected;
    g_orig[slot].injected = mem;

    // BO4 stores a byte at +0x6 that must be patched during reads; keep buffer raw.
    bool okPtr = writeBytes(&mem, entryAddr + 0x10, sizeof(mem));       // buffer pointer
    uint32_t newLen = (uint32_t)len;
    bool okLen = writeBytes(&newLen, entryAddr + 0x18, sizeof(newLen)); // buffer length
    if (!okPtr || !okLen) {
        // Roll back anything that landed so the entry never dangles on freed mem.
        if (okPtr) writeBytes(&e.buffer, entryAddr + 0x10, sizeof(e.buffer));
        if (okLen) writeBytes(&e.bufferLen, entryAddr + 0x18, sizeof(e.bufferLen));
        free(mem);
        // The rollback restored the game's pointer to the previous buffer.
        g_orig[slot].injected = previous;
        if (status) snprintf(status, statusCap, "write fail");
        return false;
    }

    retireBuffer(previous);
    sc->enabled = true;
    if (status) snprintf(status, statusCap, "injected idx=%d", idx);
    dbgPrint("[T8] injected %s -> idx=%d hash=0x%llX (%zu bytes)",
             sc->name, idx, (unsigned long long)sc->nameHash, len);
    return true;
}

bool t8::unapply(int i) {
    if (!isReady() || i < 0 || i >= g_scriptCount) return false;
    t8::ConfigScript* sc = &g_scripts[i];
    XAssetPool pool;
    if (!readBytes(&pool, g_poolAddr, sizeof(pool))) return false;
    int32_t idx = findEntryIndex(sc->nameHash, sc->index, pool.itemCount);
    if (idx < 0) return false;

    for (int k = 0; k < g_origCount; ++k) {
        if (g_orig[k].index == idx) {
            uint64_t entryAddr = (uint64_t)pool.pool + (uint64_t)idx * kSptEntrySize;
            bool okPtr = writeBytes(&g_orig[k].buffer, entryAddr + 0x10, sizeof(g_orig[k].buffer));
            bool okLen = writeBytes(&g_orig[k].len, entryAddr + 0x18, sizeof(g_orig[k].len));
            if (!okPtr || !okLen) return false; // keep the buffer and slot; game may still reference it
            retireBuffer(g_orig[k].injected);
            for (int j = k; j < g_origCount - 1; ++j) g_orig[j] = g_orig[j+1];
            --g_origCount;
            sc->enabled = false;
            dbgPrint("[T8] unloaded idx=%d", idx);
            return true;
        }
    }
    return false;
}

bool t8::isApplied(int i) {
    if (!isReady() || i < 0 || i >= g_scriptCount) return false;
    t8::ConfigScript* sc = &g_scripts[i];
    XAssetPool pool;
    if (!readBytes(&pool, g_poolAddr, sizeof(pool))) return false;
    int32_t idx = findEntryIndex(sc->nameHash, sc->index, pool.itemCount);
    if (idx < 0) return false;
    for (int k = 0; k < g_origCount; ++k)
        if (g_orig[k].index == idx && g_orig[k].injected != nullptr) return true;
    return false;
}

void t8::shutdown() {
    // Restore the game's original pointers while the pool is still reachable,
    // otherwise live SPT entries would be left pointing at memory we free below.
    XAssetPool pool;
    memset(&pool, 0, sizeof(pool));
    bool poolOk = g_poolAddr != 0 &&
                  readBytes(&pool, g_poolAddr, sizeof(pool)) && pool.pool != nullptr;

    for (int k = 0; k < g_origCount; ++k) {
        bool restored = false;
        if (poolOk) {
            uint64_t entryAddr = (uint64_t)pool.pool + (uint64_t)g_orig[k].index * kSptEntrySize;
            bool okPtr = writeBytes(&g_orig[k].buffer, entryAddr + 0x10, sizeof(g_orig[k].buffer));
            bool okLen = writeBytes(&g_orig[k].len, entryAddr + 0x18, sizeof(g_orig[k].len));
            restored = okPtr && okLen;
        }
        // If restore could not be confirmed (including an unreadable pool),
        // keep the allocation rather than leaving a live entry dangling.
        if (!restored) continue;
        retireBuffer(g_orig[k].injected);
    }
    freeRetiredBuffers();
    g_ready = false;
    g_poolAddr = 0;
    g_origCount = 0;
    g_scriptCount = 0;
}
