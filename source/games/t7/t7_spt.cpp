#include "t7_spt.h"
#include "headers.hpp"
#include "utilities.hpp"
#include "goldhen.h"
#include "ini.h"
#include "sprx_compat.hpp"

#include <sys/dmem.h>
#include <kernel.h>
#include <vector>
#include <atomic>

// BO3 1.33 injection via a single ScriptParseTree slot. The slot address is
// tried as both an absolute address and a base-relative offset; the candidate
// whose contents look like a real ScriptParseTree is selected. The override
// writes our buffer pointer and length into the slot via proc_rw, preserving
// the original buffer's CRC32.

namespace t7_spt {

struct ScriptParseTree {
    char* name;        // +0x00
    int32_t length;    // +0x08
    int32_t pad;       // +0x0C
    void* buffer;      // +0x10
};

static constexpr uint32_t kCrc32BufferOffset  = 0x08;
static constexpr uint32_t kMaxScriptSize      = 16u * 1024u * 1024u;

// Slot address candidates (tried in order).
static constexpr uint64_t kSlotCandidates[] = {
    0x547EEF0ULL,   // absolute address (fallback)
};

// AIO-PRX bo3.cpp: BO3_SCRIPT_POINTER marks the ScriptParseTree array. The
// hardcoded slot goes stale between updates; locating the array at runtime and
// matching the script name is the working AIO/GSCLabs approach.
constexpr uint64_t kScriptPointerValue = 0x20003201E0ULL;
constexpr uint64_t kSptGlobOffset      = 0x547EBC0ULL; // AIO bo3_init.cpp:52
constexpr const char* kSptTarget       = "scripts/shared/duplicaterender_mgr.gsc";

static uint64_t g_base = 0;
static int g_pendingMenu = -1;
static int g_pendingAttempts = 0;
static bool g_ready = false;
static uint64_t g_slotAddr = 0;   // resolved slot address
static uint64_t g_configuredSlot = 0; // optional slot= override from inject.conf

// Current override state.
static char* g_originalBuffer = nullptr;
static uint32_t g_originalLength = 0;
static char* g_injectedBuffer = nullptr;
static size_t g_injectedSize = 0;
static bool g_hasInjection = false;

static std::atomic<bool> g_assetRequested{false};

struct StagedScript { const void* data; size_t len; };
static std::atomic<const StagedScript*> g_staged{nullptr};
static char g_currentSource[512] = {0};
static int64_t g_currentMtime = 0;

// A swapped-in GSC buffer can still be referenced by the game after restore
// (a parsed script is not un-parsed mid-match). Freeing it immediately is a
// use-after-free. Retire it into a ring instead; the oldest entry has had the
// most time to become unreferenced when the ring wraps.
// The game can keep referencing a script buffer long after a later inject.
// Never free them while the process is alive; release only at shutdown.
static std::vector<char*> g_retiredBuffers;
static std::vector<const StagedScript*> g_retiredStages;

static void retireBuffer(char* p) {
    if (p) g_retiredBuffers.push_back(p);
}

static void retireStage(const StagedScript* p) {
    if (p) g_retiredStages.push_back(p);
}

static void freeRetiredBuffers() {
    for (char* p : g_retiredBuffers) free(p);
    g_retiredBuffers.clear();
}

static void freeRetiredStages() {
    for (const StagedScript* p : g_retiredStages) delete p;
    g_retiredStages.clear();
}

// ---------- low-level helpers ----------
static bool readBytes(void* dst, uint64_t addr, uint32_t len) {
    return gh_read(dst, addr, len) == 0;
}
static bool writeBytes(void* src, uint64_t addr, uint32_t len) {
    return gh_write(src, addr, len) == 0;
}

// Read a C string from the game process via proc_rw, up to cap bytes.
static bool readGameString(uint64_t addr, char* out, size_t cap) {
    if (!addr || !out || cap == 0) return false;
    memset(out, 0, cap);
    constexpr size_t chunk = 32;
    char buf[chunk + 1];
    for (size_t off = 0; off + 1 < cap; off += chunk) {
        size_t n = (cap - 1 - off < chunk) ? (cap - 1 - off) : chunk;
        if (!readBytes(buf, addr + off, (uint32_t)n)) return false;
        buf[n] = '\0';
        memcpy(out + off, buf, n);
        if (memchr(buf, '\0', n)) return true;
    }
    return true;
}

// A valid ScriptParseTree has a name starting with "scripts/", a non-null
// buffer, and a plausible length.
static bool looksLikeScriptParseTree(const ScriptParseTree& t) {
    if (!t.buffer) return false;
    if (t.length <= 0 || (uint64_t)t.length > kMaxScriptSize) return false;
    // An explicit slot= in inject.conf is trusted — don't reject it just
    // because this BO3 build names its parse trees differently.
    if (g_configuredSlot) return true;
    char name[64];
    if (!readGameString((uint64_t)t.name, name, sizeof(name))) return false;
    return strncmp(name, "scripts/", 8) == 0;
}

static bool readSlotAt(uint64_t addr, ScriptParseTree* out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    return readBytes(out, addr, sizeof(*out));
}

static bool ensureSlot(); // defined below; used by tick()/reloadConfig()

// Scan the game module for the qword that starts the SPT array, then for the
// pointer to it. Mirrors AIO-PRX bo3_locate_spt_glob().
static bool scanQwordBulk(uint64_t base, uint64_t size, uint64_t value, uint64_t* outAddr)
{
    constexpr uint64_t kChunk = 64ULL * 1024;
    constexpr uint64_t kCap = 128ULL * 1024 * 1024;
    if (size > kCap) size = kCap;
    uint8_t buf[64 * 1024 + 8];
    for (uint64_t off = 0; off + 8 <= size; off += kChunk)
    {
        const uint64_t want = ((size - off) < kChunk + 8) ? (size - off) : (kChunk + 8);
        if (gh_read(buf, base + off, (uint32_t)want) != 0) continue;
        for (uint64_t i = 0; i + 8 <= want; i += 8)
        {
            uint64_t q = 0;
            memcpy(&q, buf + i, sizeof(q));
            if (q == value) {
                if (outAddr) *outAddr = base + off + i;
                return true;
            }
        }
    }
    return false;
}

// Scan the game module for the qword that starts the SPT array, then for the
// pointer to it. Mirrors AIO-PRX bo3_locate_spt_glob(). Bulk reads keep this
// bounded: one syscall per 64 KB instead of one per qword.
static uint64_t locateSptGlob() {
    const uint64_t base = getBaseAddress();
    const uint64_t size = getModuleSize();
    if (!base || !size) return getBaseAddress() + kSptGlobOffset;

    uint64_t hit = 0;
    if (scanQwordBulk(base, size, kScriptPointerValue, &hit) && hit >= 0x28) {
        const uint64_t start = hit - 0x28;
        if (scanQwordBulk(base, size, start, &hit)) return hit;
    }
    return getBaseAddress() + kSptGlobOffset;
}

// Walk the entry array (stride 24) and match the script name AIO injects into.
static uint64_t findSlotByTarget() {
    const uint64_t glob = locateSptGlob();
    if (!glob) return 0;
    uint64_t list = 0;
    uint32_t count = 0;
    if (!readBytes(&list, glob, sizeof(list)) ||
        !readBytes(&count, glob + 0x14, sizeof(count)) ||
        !list || count == 0 || count > 4096) return 0;
    char name[256] = {};
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t entry = list + (uint64_t)i * 24;
        uint64_t namePtr = 0;
        if (!readBytes(&namePtr, entry, sizeof(namePtr)) || !readGameString(namePtr, name, sizeof(name)))
            continue;
        if (!strcmp(name, kSptTarget)) return entry;
    }
    return 0;
}

// Resolve the slot by validating the known candidate address. The slot only
// becomes populated after the game loads its scripts, so this is re-attempted
// on each inject (ensureSlot). No memory scan: dereferencing arbitrary pointers
// in a wide scan is unsafe and caused a crash.
static bool resolveSlot(uint64_t* outAddr) {
    // Dynamic AIO-style lookup first.
    const uint64_t dynamicSlot = findSlotByTarget();
    if (dynamicSlot) {
        if (outAddr) *outAddr = dynamicSlot;
        infoPrint("[T7-SPT] dynamic slot @0x%llX", (unsigned long long)dynamicSlot);
        return true;
    }
    // A configured slot always takes priority over the hardcoded candidate.
    if (g_configuredSlot) {
        ScriptParseTree t;
        if (readSlotAt(g_configuredSlot, &t) && looksLikeScriptParseTree(t)) {
            if (outAddr) *outAddr = g_configuredSlot;
            infoPrint("[T7-SPT] configured slot @0x%llX ready (len=%d)",
                     (unsigned long long)g_configuredSlot, t.length);
            return true;
        }
    }
    for (uint64_t candidate : kSlotCandidates) {
        ScriptParseTree t;
        if (readSlotAt(candidate, &t)) {
            if (looksLikeScriptParseTree(t)) {
                if (outAddr) *outAddr = candidate;
                infoPrint("[T7-SPT] slot @0x%llX ready (name=%p len=%d)",
                         (unsigned long long)candidate, (void*)t.name, t.length);
                return true;
            }
        }
    }
    return false;
}

// ---------- detection ----------
static bool scanReadableForBytes(uintptr_t start, size_t size, const uint8_t* pat, size_t patLen) {
    SceKernelVirtualQueryInfo info;
    uintptr_t cursor = start;
    uintptr_t end = start + size;
    while (cursor < end) {
        if (sceKernelVirtualQuery((void*)cursor, 0, &info, sizeof(info)) < 0) break;
        uintptr_t s = (uintptr_t)info.start;
        uintptr_t e = (uintptr_t)info.end;
        if (e <= s || !(info.protection & 1)) { cursor = (e > cursor) ? e : cursor + 0x1000; continue; }
        uintptr_t p = (cursor > s) ? cursor : s;
        uintptr_t segEnd = (e < end) ? e : end;
        for (; p + patLen <= segEnd; ++p) {
            size_t q = 0;
            while (q < patLen && *(const uint8_t*)(p + q) == pat[q]) ++q;
            if (q == patLen) return true;
        }
        cursor = e;
    }
    return false;
}

bool detect(uintptr_t base, size_t size) {
    if (!base || !size) return false;
    static const char* markers[] = {
        "scripts/shared/duplicaterender_mgr.gsc",
        "blackops3",
        "BlackOps3",
    };
    for (const char* m : markers) {
        if (scanReadableForBytes(base, size, (const uint8_t*)m, strlen(m))) {
            dbgPrint("[T7-SPT] detect marker '%s'", m);
            return true;
        }
    }
    return false;
}

// ---------- lifecycle ----------
bool init(uintptr_t base, size_t size) {
    (void)size;
    struct proc_info pi;
    memset(&pi, 0, sizeof(pi));
    if (gh_proc_info(&pi) == 0 && pi.base_address) {
        g_base = pi.base_address;
        dbgPrint("[T7-SPT] base from GoldHEN: 0x%llX", (unsigned long long)g_base);
    } else {
        g_base = base;
        dbgPrint("[T7-SPT] base from fallback: 0x%llX", (unsigned long long)g_base);
    }

    if (!g_base) {
        errPrint("[T7-SPT] init FAILED: no base");
        return false;
    }

    g_slotAddr = 0;
    if (resolveSlot(&g_slotAddr)) {
        dbgPrint("[T7-SPT] init OK: slot @0x%llX", (unsigned long long)g_slotAddr);
        g_ready = true;
    } else {
        // Not populated yet (game still loading). tick() retries silently each
        // frame from the pad hook, so no startup warning is needed here.
        g_ready = true;
    }
    return true;
}

static bool retryPending();

void tick() {
    static uint64_t s_nextScan = 0;
    const uint64_t now = sceKernelGetProcessTime();
    if (g_ready && !g_slotAddr && now >= s_nextScan) {
        s_nextScan = now + 500000;
        ensureSlot();
    }
    retryPending();
}


void shutdown() {
    retireStage(g_staged.exchange(nullptr, std::memory_order_acq_rel));
    retireBuffer(g_injectedBuffer);
    freeRetiredStages();
    freeRetiredBuffers();
    g_injectedBuffer = nullptr;
    g_hasInjection = false;
    g_ready = false;
    g_slotAddr = 0;
    g_base = 0;
    g_pendingMenu = -1;
    g_pendingAttempts = 0;
}

bool isReady() { return g_ready && g_base != 0; }

void retireAssetBuffer(char* p) { retireBuffer(p); }


static bool ensureSlot() {
    if (g_slotAddr) return true;
    if (resolveSlot(&g_slotAddr)) {
        infoPrint("[T7-SPT] slot resolved @0x%llX", (unsigned long long)g_slotAddr);
        return true;
    }
    return false;
}

// A slot resolved at startup can go stale after a map reload: the game rebuilds
// its parse trees and the old address may now hold unrelated data. Re-validate
// it before every inject/restore and re-resolve from scratch if it no longer
// looks like a ScriptParseTree.
static bool revalidateSlot() {
    if (g_slotAddr) {
        ScriptParseTree t;
        if (readSlotAt(g_slotAddr, &t) && looksLikeScriptParseTree(t)) {
            char slotName[256] = {};
            if (readGameString((uint64_t)t.name, slotName, sizeof(slotName)) &&
                strcmp(slotName, kSptTarget) == 0) return true;
        }
        g_slotAddr = 0;
    }
    return ensureSlot();
}

void logSlotStatus() {
    if (ensureSlot()) {
        ScriptParseTree t;
        readSlotAt(g_slotAddr, &t);
        dbgPrint("[T7-SPT] slot @0x%llX name=%p len=%d buf=%p %s",
                 (unsigned long long)g_slotAddr, (void*)t.name, t.length, (void*)t.buffer,
                 looksLikeScriptParseTree(t) ? "(READY)" : "(empty)");
    } else {
        dbgPrint("[T7-SPT] slot not found (not loaded yet?)");
    }
}

// ---------- injection ----------
bool inject(const char* asset_name, void* original_entry, const void* data, size_t data_size) {
    (void)asset_name;
    (void)original_entry;
    if (!isReady() || !data || data_size == 0 || data_size > kMaxScriptSize) return false;
    if (!revalidateSlot()) {
        errPrint("[T7-SPT] inject FAILED: slot not found (game still loading?)");
        return false;
    }

    infoPrint("[T7-SPT] injecting %llu bytes into slot 0x%llX",
              (unsigned long long)data_size, (unsigned long long)g_slotAddr);
    ScriptParseTree tree;
    if (!readSlotAt(g_slotAddr, &tree)) {
        errPrint("[T7-SPT] inject FAILED: read slot");
        return false;
    }
    if (!looksLikeScriptParseTree(tree)) {
        errPrint("[T7-SPT] inject FAILED: slot empty (game still loading?)");
        return false;
    }

    // GSC Labs T7 branch: validate the script magic against the original,
    // then carve a near-base buffer and repoint the SPT buffer field only.
    // The SPT length field is NEVER changed - it is the zone allocation size,
    // not the script size. Writing the script size there is what faults.
    uint64_t ogMagic = 0;
    readBytes(&ogMagic, (uint64_t)tree.buffer, sizeof(ogMagic));
    uint64_t newMagic = 0;
    if (data_size >= sizeof(newMagic)) memcpy(&newMagic, data, sizeof(newMagic));
    if (!ogMagic || ogMagic != newMagic) {
        errPrint("[T7-SPT] inject FAILED: magic mismatch (og=0x%llX new=0x%llX)",
                 (unsigned long long)ogMagic, (unsigned long long)newMagic);
        return false;
    }

    uint32_t crc32 = 0;
    readBytes(&crc32, (uint64_t)tree.buffer + kCrc32BufferOffset, sizeof(crc32));

    // Staging uses the ordinary heap. The near-base mmap carve belongs in
    // the asset hook, where the game's address space is stable - carving at
    // inject time can overwrite pages the loader is still setting up.
    char* mem = (char*)malloc(data_size + 1);
    if (!mem) { errPrint("[T7-SPT] inject FAILED: malloc"); return false; }
    memcpy(mem, data, data_size);
    if (data_size >= kCrc32BufferOffset + sizeof(crc32))
        *(uint32_t*)(mem + kCrc32BufferOffset) = crc32;

    if (!g_hasInjection) {
        g_originalBuffer = (char*)tree.buffer;
        g_originalLength = (uint32_t)tree.length;
    }

    const StagedScript* previous = g_staged.exchange(
        new StagedScript{mem, data_size}, std::memory_order_acq_rel);
    retireStage(previous);

    retireBuffer(g_injectedBuffer);
    g_injectedBuffer = mem;
    g_injectedSize = data_size;

    infoPrint("[T7-SPT] STAGED %zu bytes (crc32=0x%X) for asset hook", data_size, crc32);
    g_hasInjection = true;
    return true;
}

bool restore(const char* asset_name) {
    (void)asset_name;
    if (!isReady() || !g_hasInjection) return false;
    if (!revalidateSlot()) {
        errPrint("[T7-SPT] restore FAILED: slot not found (game still loading?)");
        return false;
    }

    retireStage(g_staged.exchange(nullptr, std::memory_order_acq_rel));
    if (g_assetRequested.exchange(false, std::memory_order_acq_rel) &&
        g_originalBuffer && g_slotAddr) {
        if (!writeBytes(&g_originalBuffer, g_slotAddr + 0x10,
                        sizeof(g_originalBuffer)))
            errPrint("[T7-SPT] restore FAILED: write original buffer ptr");
    }
    retireBuffer(g_injectedBuffer);
    g_injectedBuffer = nullptr;
    g_injectedSize = 0;
    g_hasInjection = false;
    g_currentSource[0] = '\0';
    infoPrint("[T7-SPT] restored original buffer");
    return true;
}

bool injectFromFile(const char* asset_name, const char* disk_path, bool force,
                    char* out_status, size_t status_cap) {
    if (!isReady()) {
        if (out_status && status_cap) snprintf(out_status, status_cap, "not ready");
        return false;
    }
    SceKernelStat st;
    int64_t mtime = 0;
    if (sceKernelStat(disk_path, &st) == 0) mtime = (int64_t)st.st_mtim.tv_sec;

    bool sameFile = g_hasInjection && mtime && mtime == g_currentMtime &&
                    !strcmp(g_currentSource, disk_path);
    if (!force && sameFile) {
        if (out_status && status_cap) snprintf(out_status, status_cap, "unchanged");
        return true;
    }

    size_t len = 0;
    char* data = readWholeFile(disk_path, &len, kMaxScriptSize);
    if (!data) {
        if (out_status && status_cap) snprintf(out_status, status_cap, "cannot read file");
        return false;
    }
    bool ok = inject(asset_name, nullptr, data, len);
    if (ok) {
        strncpy(g_currentSource, disk_path, sizeof(g_currentSource) - 1);
        g_currentSource[sizeof(g_currentSource) - 1] = '\0';
        g_currentMtime = mtime;
    }
    free(data);
    if (out_status && status_cap) snprintf(out_status, status_cap, ok ? "injected" : "inject failed");
    return ok;
}

// ---------- config menu list ----------
static ConfigMenu g_menus[64];
static int g_menuCount = 0;

static void parseConfFile(const char* path) {
    size_t len = 0;
    char* text = readWholeFile(path, &len, 64 * 1024);
    if (!text) return;

    IniParser ini(text); // takes ownership of text
    char name[256] = {0};
    char dataPath[512] = {0};
    const char* key;
    const char* val;

    while (ini.next(&key, &val) &&
           g_menuCount < (int)(sizeof(g_menus) / sizeof(g_menus[0]))) {
        if (!strcmp(key, "slot")) {
            g_configuredSlot = strtoull(val, nullptr, 0);
            dbgPrint("[T7-SPT] slot override from config: 0x%llX",
                     (unsigned long long)g_configuredSlot);
        } else if (!strcmp(key, "name")) {
            strncpy(name, val, sizeof(name) - 1);
            name[sizeof(name) - 1] = '\0';
        } else if (!strcmp(key, "file.data") || !strcmp(key, "file_data")) {
            strncpy(dataPath, val, sizeof(dataPath) - 1);
            dataPath[sizeof(dataPath) - 1] = '\0';

            ConfigMenu* m = &g_menus[g_menuCount++];
            memset(m, 0, sizeof(*m));
            strncpy(m->dataPath, dataPath, sizeof(m->dataPath) - 1);
            if (name[0]) {
                strncpy(m->name, name, sizeof(m->name) - 1);
            } else {
                const char* f = strrchr(dataPath, '/');
                snprintf(m->name, sizeof(m->name), "%s", f ? f + 1 : dataPath);
            }
            snprintf(m->target, sizeof(m->target), "ScriptParseTree slot");
            // Start un-injected. The pad toggle reads this to decide between
            // inject and unload — defaulting to true made every click "unload".
            m->enabled = false;
            m->mode = T7_MODE_OTHER;
            name[0] = '\0';
            dataPath[0] = '\0';
        }
    }
}

// T7 injection is mode-independent (SP/ZM/MP all use the same ScriptParseTree
// slot), but each mode needs its own compiled menu. Auto-discover every
// .gscbin in the per-mode folders so they are all selectable; only one can be
// injected at a time because they share the single slot.
struct SceKernelDirentT7 {
    uint32_t d_fileno; uint16_t d_reclen; uint8_t d_type, d_namlen; char d_name[256];
};
static void scanMenuFolder(const char* folder, T7Mode mode) {
    int dfd = sceKernelOpen(folder, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (dfd < 0) return;
    char buf[4096];
    int bytes = sceKernelGetdents(dfd, buf, sizeof(buf));
    sceKernelClose(dfd);
    if (bytes <= 0) return;
    int off = 0;
    while (off + 8 <= bytes && g_menuCount < (int)(sizeof(g_menus) / sizeof(g_menus[0]))) {
        SceKernelDirentT7* e = (SceKernelDirentT7*)(buf + off);
        if (e->d_reclen < 8 || off + e->d_reclen > bytes) break;
        e->d_name[e->d_namlen] = '\0';
        size_t len = strlen(e->d_name);
        bool compiled = (len > 7 && !strcasecmp(e->d_name + len - 7, ".gscbin")) ||
                        (len > 5 && !strcasecmp(e->d_name + len - 5, ".gscc"));
        bool source = len > 4 && !strcasecmp(e->d_name + len - 4, ".gsc");
        if (compiled || source) {
            ConfigMenu* m = &g_menus[g_menuCount++];
            memset(m, 0, sizeof(*m));
            snprintf(m->name, sizeof(m->name), "%s", e->d_name);
            snprintf(m->dataPath, sizeof(m->dataPath), "%s/%s", folder, e->d_name);
            snprintf(m->target, sizeof(m->target), "ScriptParseTree slot");
            m->enabled = false;
            m->mode = mode;
        }
        off += e->d_reclen;
    }
}

// Legacy inject.conf folders (kept as aliases for existing setups).
static const char* kConfigFolders[] = {
    "/data/DeadOps/t7",
    "/data/t7",
};

int reloadConfig() {
    // Slot resolution is handled silently by tick() every frame — do NOT
    // re-resolve or reset it here. refresh() runs on every CIRCLE press, so
    // doing it here caused duplicate "slot resolved" logs and GUI glitches.
    int prevCount = g_menuCount;
    g_menuCount = 0;

    // Auto-discover compiled menus in the per-mode folders first.
    scanMenuFolder("/data/DeadOps/t7/mp", T7_MODE_MP);
    scanMenuFolder("/data/DeadOps/t7/sp", T7_MODE_SP);
    scanMenuFolder("/data/DeadOps/t7/zm", T7_MODE_ZM);

    // Reset immediately before re-parsing so tick() never observes a cleared
    // slot override while the menu list is being rebuilt.
    g_configuredSlot = 0;
    // inject.conf (if present) still adds/overrides explicit named entries.
    for (const char* folder : kConfigFolders) {
        char path[512];
        snprintf(path, sizeof(path), "%s/inject.conf", folder);
        parseConfFile(path);
    }
    if (g_menuCount != prevCount)
        dbgPrint("[T7-SPT] %d menu(s) configured (mp+sp+zm)", g_menuCount);
    return g_menuCount;
}

int getMenuCount() { return g_menuCount; }
const ConfigMenu* getMenu(int i) { return (i >= 0 && i < g_menuCount) ? &g_menus[i] : nullptr; }

static bool retryPending() {
    if (g_pendingMenu < 0 || g_pendingMenu >= g_menuCount || !isReady()) {
        g_pendingMenu = -1;
        return false;
    }
    if (!g_slotAddr || !revalidateSlot()) {
        g_slotAddr = 0;
        if (!ensureSlot()) return false;
    }
    char status[128] = {};
    ConfigMenu* m = &g_menus[g_pendingMenu];
    if (!injectFromFile(m->target, m->dataPath, true, status, sizeof(status))) {
        if (++g_pendingAttempts >= 900) {
            errPrint("[T7-SPT] pending inject gave up: %s", status);
            g_pendingMenu = -1;
        }
        return false;
    }
    m->enabled = true;
    infoPrint("[T7-SPT] pending inject applied: %s", m->name);
    g_pendingMenu = -1;
    g_pendingAttempts = 0;
    return true;
}

bool stagedBuffer(const void** data, size_t* len) {
    const StagedScript* snap = g_staged.load(std::memory_order_acquire);
    if (!snap || !snap->data || !snap->len) return false;
    if (data) *data = snap->data;
    if (len) *len = snap->len;
    return true;
}

void noteAssetRequest() { g_assetRequested.store(true, std::memory_order_release); }
bool assetRequested() { return g_assetRequested.load(std::memory_order_acquire); }

bool applyMenu(int i, char* status, size_t cap) {
    if (i < 0 || i >= g_menuCount) return false;
    ConfigMenu* m = &g_menus[i];
    infoPrint("[T7-SPT] apply menu %d mode=%d target='%s' file=%s",
              i, (int)m->mode, m->target, m->dataPath);
    bool ok = injectFromFile(m->target, m->dataPath, true, status, cap);
    if (!ok && status && (strstr(status, "not ready") || strstr(status, "slot"))) {
        g_pendingMenu = i;
        g_pendingAttempts = 0;
        snprintf(status, cap, "queued - retrying when ready");
        infoPrint("[T7-SPT] queued %s", m->name);
        return true;
    }
    m->enabled = ok;
    return ok;
}

bool unapplyMenu(int i) {
    if (i < 0 || i >= g_menuCount) return false;
    bool ok = restore(nullptr);
    g_menus[i].enabled = !ok;
    return ok;
}

bool isApplied(int i) {
    if (i < 0 || i >= g_menuCount) return false;
    if (!g_hasInjection) return false;
    // T7 has a single global slot; identify the injected menu by its source file.
    return g_currentSource[0] && !strcmp(g_currentSource, g_menus[i].dataPath);
}

} // namespace t7_spt
