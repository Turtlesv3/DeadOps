#include "iw7_spt.h"
#include "headers.hpp"
#include "utilities.hpp"
#include "goldhen.h"
#include "ini.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <set>
#include <mutex>

// Infinite Warfare 1.25 GSC injection.

namespace iw7 {

// Joinable so shutdown can stop it before game memory goes away.
static ScePthread g_discoverThread{};
static bool g_discoverRunning = false;
static std::atomic<bool> g_discoverCancel{false};

static constexpr uint32_t kMaxScriptSize = 16u * 1024u * 1024u;

static uintptr_t g_base = 0;
static size_t g_size = 0;
static bool g_ready = false;

static uint64_t g_hookAddr      = 0x11819ACULL;
static uint64_t g_zoneStart     = 0x1A1B000000ULL;
static uint64_t g_zoneEnd       = 0x1A1B040000ULL;
static uint64_t g_stagingAddr   = 0x1A1AFC8000ULL;
static uint64_t g_hashTable     = 0x9856450ULL;
static uint64_t g_entryArray    = 0x96500C8ULL;
static uint32_t g_bucketCount   = 0x19C00;
static uint32_t g_entrySize     = 0x14;
static uint32_t g_assetType     = 0x30;
// Script asset layout:
//   +0x00 name ptr        +0x10 bytecode size
//   +0x08 buffer size     +0x18 compressed buffer ptr
//   +0x0C compressed size +0x20 bytecode ptr
static uint32_t g_bufPtrOffset    = 0x18;
static uint32_t g_codePtrOffset   = 0x20;
static uint32_t g_bufSizeOffset   = 0x08;
static uint32_t g_compSizeOffset  = 0x0C;
static uint32_t g_codeSizeOffset  = 0x10;
static uint32_t g_crcOffset       = 0x08;
static bool g_runDiscover       = false;
static uint32_t g_discoverDelay = 15000;
static int64_t g_slide          = 0;   // runtime base - image base
// Protects the image-relative offset globals and per-mode layout while the
// pad thread reloads config and the detached discover thread snapshots them.
static std::mutex g_offsetsMutex;

// gscbin layout: "GSC\0" + compressedLen(u32) + len(u32) + bytecodeLen(u32)
//                + [compressed buffer] + [raw bytecode]
static char* g_hookData         = nullptr;   // gscbin container (malloc'd)
static size_t g_hookDataSize    = 0;
static uint64_t g_hookAsset     = 0;
static void* g_loaderStub       = nullptr;
static detour g_loaderDetour    = {};
static void* g_loader2Stub      = nullptr;
static detour g_loader2Detour   = {};

// The lookup at 0x11819AC is intercepted: the real DB_FindXAssetHeader runs
// first, and when the returned script is a precache stub a fake asset header
// is returned instead, pointing at our injected bytecode. Block layout:
//   +0x000 fake header   +0x040 accepted names
//   +0x080 abs-jmp trampoline to iw7_callsite_h
//   +0x180 compressed menu buffer, then helpers + master bytecode
// Guards the substitution state shared by the detour (game threads) and the
// UI-thread install/restore paths. The real lookup is called before locking.
static std::mutex g_substMutex;
static uint64_t g_fakeBlock       = 0;
static uint64_t g_stageAddr     = 0;
static char*    g_codeMaster     = nullptr;
static uint32_t g_codeMasterLen  = 0;

// Per-mode block/staging layout. The detour is identical for both modes;
// only these addresses and sizes differ. Helper offsets are computed rather
// than fixed, so one layout works for both: +0x00 header, +0x40 names,
// +0x80 trampoline, +0x180 comp buf, then helpers + master bytecode.
struct ModeLayout {
    uint64_t blockAddr;   // fake-header block mmap address
    uint64_t blockSize;   // mmap size
    uint64_t stagingAddr; // staged bytecode address (32-bit-safe)
    uint64_t stagingSize; // mmap size (must fit codeLen)
};
static ModeLayout g_modeLayout[2] = {
    { 0x8000ULL,  0x20000ULL, 0x1A1AFD8000ULL, 0x10000ULL }, // ZM
    { 0x28000ULL, 0x20000ULL, 0x1A1AFE8000ULL, 0x10000ULL }, // MP
};
static int      g_activeMode    = MODE_ZM;
static uint64_t g_helper1Addr   = 0;
static uint64_t g_helper2Addr   = 0;
// Each mode's block/staging is mapped ONCE and reused. Never re-mmap an
// occupied MAP_FIXED region (that corrupted memory and crashed on reinject).
static bool g_layoutMapped[2] = { false, false };
// Block and staging are tracked separately so a partial MAP_FIXED failure can
// roll back only the region that succeeded; g_layoutMapped is the combined flag.
static bool g_blockMapped[2] = { false, false };
static bool g_stageMapped[2] = { false, false };
// The original `call 0xF39B40` rel32 is invariant under ASLR (both the call
// and its target slide together). Hardcode it so a stale hook from a previous
// failed unload can never be mistaken for the original bytes.
static const uint8_t kOriginalCall[5] = { 0xE8, 0x8F, 0x81, 0xDB, 0xFF };
static uint8_t  g_origCallBytes[5] = { 0xE8, 0x8F, 0x81, 0xDB, 0xFF };
static bool     g_callHooked     = false;

// HUD-text handlers, reached by the two JMP patches below. They create and
// clean up in-match text labels so menu names render fully.
static const uint8_t g_hudTextCleanup[] = {
    0x55, 0x48, 0x89, 0xE5, 0x53, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x89, 0xF8, 0x25, 0x00, 0x00,
    0xFF, 0xFF, 0x3D, 0x00, 0x00, 0x01, 0x00, 0x0F, 0x85, 0xA0, 0x00, 0x00, 0x00, 0x0F, 0xB7, 0xC7,
    0x3D, 0x2A, 0x03, 0x00, 0x00, 0x0F, 0x83, 0x92, 0x00, 0x00, 0x00, 0x48, 0x69, 0xC0, 0xC0, 0x00,
    0x00, 0x00, 0x48, 0xB9, 0x00, 0x63, 0x4F, 0x06, 0x00, 0x00, 0x00, 0x00, 0x48, 0x01, 0xC8, 0x8B,
    0x98, 0x94, 0x00, 0x00, 0x00, 0x85, 0xDB, 0x0F, 0x84, 0x70, 0x00, 0x00, 0x00, 0x49, 0xBC, 0x80,
    0x89, 0x5D, 0x06, 0x00, 0x00, 0x00, 0x00, 0x49, 0xBD, 0x88, 0xDD, 0xAD, 0x07, 0x00, 0x00, 0x00,
    0x00, 0x4D, 0x8B, 0x6D, 0x00, 0x4D, 0x85, 0xED, 0x0F, 0x84, 0x4F, 0x00, 0x00, 0x00, 0x4D, 0x8B,
    0xAD, 0x18, 0x40, 0x00, 0x00, 0x4D, 0x85, 0xED, 0x0F, 0x84, 0x3F, 0x00, 0x00, 0x00, 0x49, 0xBE,
    0xE0, 0xD1, 0x19, 0x01, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xC3, 0x81, 0xFB, 0x00, 0x08, 0x00, 0x00,
    0x0F, 0x83, 0x27, 0x00, 0x00, 0x00, 0x8D, 0xBB, 0x80, 0x01, 0x00, 0x00, 0x41, 0x8B, 0x44, 0xBD,
    0x00, 0x85, 0xC0, 0x0F, 0x84, 0x14, 0x00, 0x00, 0x00, 0x41, 0x3B, 0x04, 0x24, 0x0F, 0x84, 0x0A,
    0x00, 0x00, 0x00, 0x31, 0xF6, 0x41, 0xFF, 0xD6, 0xE9, 0xCB, 0xFF, 0xFF, 0xFF, 0x41, 0x5E, 0x41,
    0x5D, 0x41, 0x5C, 0x5B, 0x5D, 0xC3,
};
static const uint8_t g_hudTextCreate[] = {
    0x53, 0x48, 0x89, 0xD3, 0x48, 0x89, 0xF7, 0x31, 0xC0, 0x80, 0x3F, 0x00, 0x74, 0x26, 0xBE, 0x80,
    0x01, 0x00, 0x00, 0xBA, 0x00, 0x08, 0x00, 0x00, 0xB9, 0x01, 0x00, 0x00, 0x00, 0x49, 0xB8, 0x4F,
    0xF1, 0x75, 0x01, 0x00, 0x00, 0x00, 0x00, 0x49, 0xBB, 0x70, 0xBC, 0xB9, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x41, 0xFF, 0xD3, 0x48, 0x85, 0xDB, 0x74, 0x02, 0x89, 0x03, 0x5B, 0xC3,
};

struct ExtraPatch {
    uint64_t addr;
    uint32_t len;
    uint8_t patch[8];
    uint8_t orig[8];
    bool applied;
};
static ExtraPatch g_extraPatches[] = {
    { 0xFFC240ULL, 5, {0xE9,0x3B,0xD0,0x00,0xFF}, {}, false },  // JMP -> 0x9280 (cleanup)
    { 0xBA4710ULL, 5, {0xE9,0x6B,0x4C,0x46,0xFF}, {}, false },  // JMP -> 0x9380 (create)
    { 0xD41145ULL, 2, {0x90,0x90}, {}, false },
    { 0xD411A5ULL, 2, {0x90,0x90}, {}, false },
    { 0xD4182FULL, 2, {0x90,0x90}, {}, false },
    { 0xD4188FULL, 2, {0x90,0x90}, {}, false },
    { 0xD42D14ULL, 2, {0x90,0x90}, {}, false },
    { 0xD42D72ULL, 2, {0x90,0x90}, {}, false },
    { 0xDC2750ULL, 6, {0x90,0x90,0x90,0x90,0x90,0x90}, {}, false },
};

static bool readBytes(void* dst, uint64_t addr, uint32_t len);
static bool writeBytes(void* src, uint64_t addr, uint32_t len);

// Desired FOV from overlay.ini, set once by init via overlay config.
static int g_desiredFov = 0;
void setDesiredFov(int v) { g_desiredFov = v; }

// Menu-independent in-game detection: read the "mapname" dvar string pointer.
// The dvar pointer global is 0x3E9A6E8; its current value (a string pointer for
// a string dvar) lives at +0x30, same union slot as cg_fov's float.
bool isInGame() {
    uint64_t slot = 0x3E9A6E8ULL + g_slide;
    uint64_t dvar = 0;
    if (!readBytes(&dvar, slot, 8) || !hasValidOffset(dvar)) return false;

    uint64_t strPtr = 0;
    if (!readBytes(&strPtr, dvar + 0x30, 8)) return false;
    if (!hasValidOffset(strPtr)) return false;

    char name[64] = {0};
    if (!readBytes(name, strPtr, sizeof(name) - 1)) return false;
    name[sizeof(name) - 1] = '\0';
    if (!name[0]) return false;

    // Real maps start with cp_ (zombies/campaign) or mp_ (multiplayer).
    return !strncmp(name, "cp_", 3) || !strncmp(name, "mp_", 3);
}

// Read the live cg_fov value from the dvar's value word.
bool getCurrentFov(float* out) {
    if (!out) return false;
    uint64_t fovSlot = 0x1FD3FD8ULL + g_slide;
    uint64_t dvar = 0;
    if (!readBytes(&dvar, fovSlot, 8) || !hasValidOffset(dvar)) return false;
    float f = 0.0f;
    if (!readBytes(&f, dvar + 0x30, 4)) return false;
    *out = f;
    return true;
}

// True FOV lock, called every frame while in-game. Reads the CURRENT value and
// only acts when it has drifted from the target. Crucially it issues the game's
// `set cg_fov` command FIRST (without a preceding raw write) so the dvar change
// callback actually fires and updates the rendered view. A raw write before
// `set` makes `set` a no-op (value already equal -> no callback), which is why
// the old lock left the rendered FOV stuck at 65. The raw write is then applied
// as a fallback to reinforce the value in case the Cbuf command is deferred.
bool enforceFov(int target) {
    if (target < 40 || target > 130) return false;

    float cur = 0.0f;
    bool have = getCurrentFov(&cur);
    if (have && (cur < (float)target - 0.5f || cur > (float)target + 0.5f)) {
        // Issue the command first so the change callback fires (65 -> target).
        uint64_t cbuf = 0x1107B80ULL + g_slide;
        if (hasValidOffset(cbuf)) {
            typedef int64_t (*CbufFn)(int, const char*);
            char cmd[32];
            snprintf(cmd, sizeof(cmd), "set cg_fov %d\n", target);
            ((CbufFn)(uintptr_t)cbuf)(0, cmd);
        }

        // Reinforce the stored value in case the Cbuf command is deferred.
        uint64_t fovSlot = 0x1FD3FD8ULL + g_slide;
        uint64_t dvar = 0;
        if (readBytes(&dvar, fovSlot, 8) && hasValidOffset(dvar)) {
            float f = (float)target;
            writeBytes(&f, dvar + 0x30, 4);
        }

        return true;
    }
    return false;
}

// Apply FOV from the saved ini value once at map load (raw write + dvar set).
// Used for the initial entry apply; continuous enforcement uses enforceFov().
void applyFovFromConfig(int value) {
    if (value < 40 || value > 130) return;

    // 1) raw value word
    uint64_t fovSlot = 0x1FD3FD8ULL + g_slide;
    uint64_t dvar = 0;
    if (readBytes(&dvar, fovSlot, 8) && hasValidOffset(dvar)) {
        float f = (float)value;
        writeBytes(&f, dvar + 0x30, 4);
    }

    // 2) game command executor: sub_1107B80(0, "set cg_fov N\n")
    uint64_t cbuf = 0x1107B80ULL + g_slide;
    if (hasValidOffset(cbuf)) {
        typedef int64_t (*CbufFn)(int, const char*);
        char cmd[32];
        snprintf(cmd, sizeof(cmd), "set cg_fov %d\n", value);
        ((CbufFn)(uintptr_t)cbuf)(0, cmd);
    }
}

// Compute the two HUD-text JMP patches to reach our helper addresses (which
// move with the block address / comp-buffer size, i.e. with the mode).
static void computeHudJmps() {
    uint64_t sites[2] = { 0xFFC240ULL, 0xBA4710ULL };
    uint64_t targets[2] = { g_helper1Addr, g_helper2Addr };
    for (int i = 0; i < 2; ++i) {
        uint8_t* p = g_extraPatches[i].patch;
        int64_t rel = (int64_t)targets[i] - (int64_t)(sites[i] + 5 + g_slide);
        uint32_t r = (uint32_t)rel;
        p[0] = 0xE9;
        p[1] = (uint8_t)(r & 0xFF);
        p[2] = (uint8_t)((r >> 8) & 0xFF);
        p[3] = (uint8_t)((r >> 16) & 0xFF);
        p[4] = (uint8_t)((r >> 24) & 0xFF);
    }
}

// Item-unlock bypass (PC mod cg_unlockall_items equivalent).
// Three plain `bool __fastcall` unlock evaluators in the IDB:
//   0x89D010 base evaluator (classics / permanentUnlocks / weapon XP)
//   0x89ED00 LUI IsUnlocked(controller,"CPWeapon",item)  <- base weapon unlock
//   0x89EF70 GSC isItemUnlocked evaluator (the twin PC 0x14034CF40 hook)
// Replacing their first 3 bytes with `mov al,1; ret` forces every item unlocked.
static bool g_unlockHookApplied = false;
static constexpr int kUnlockSites = 3;
static uint8_t g_unlockOrig[kUnlockSites][3];
static bool g_unlockSiteOK[kUnlockSites] = { false, false, false };
// applyUnlockAllItems is called from both the game-thread callsite detour and
// the pad thread (console.cpp); the read-original/write-patch sequence must be
// serialized. Deliberately separate from g_substMutex - the detour already
// holds g_substMutex when it calls in here, so reusing it would self-deadlock.
static std::mutex g_unlockMutex;

void applyUnlockAllItems(bool enable) {
    std::lock_guard<std::mutex> lock(g_unlockMutex);
    static const uint64_t sites[kUnlockSites] = { 0x89D010ULL, 0x89ED00ULL, 0x89EF70ULL };
    uint8_t patch[3] = { 0xB0, 0x01, 0xC3 }; // mov al,1; ret

    bool anyPatched = false;
    bool allPatched = true;
    for (int i = 0; i < kUnlockSites; ++i) {
        anyPatched = anyPatched || g_unlockSiteOK[i];
        allPatched = allPatched && g_unlockSiteOK[i];
    }
    if (enable ? allPatched : !anyPatched) return;

    for (int i = 0; i < kUnlockSites; ++i) {
        if (g_unlockSiteOK[i] == enable) continue; // already in the requested state
        uint64_t a = sites[i] + g_slide;
        if (enable) {
            if (!readBytes(g_unlockOrig[i], a, 3)) {
                errPrint("[IW7] unlock hook: cannot read 0x%llX", (unsigned long long)a);
                continue;
            }
            if (!writeBytes(patch, a, 3)) {
                errPrint("[IW7] unlock hook: cannot write 0x%llX", (unsigned long long)a);
                continue;
            }
            g_unlockSiteOK[i] = true;
        } else {
            writeBytes(g_unlockOrig[i], a, 3);
            g_unlockSiteOK[i] = false;
        }
    }

    bool good = true;
    for (int i = 0; i < kUnlockSites; ++i) good = good && g_unlockSiteOK[i];
    g_unlockHookApplied = enable && good;
    dbgPrint("[IW7] item-unlock hook %s", enable ? "ON" : "OFF");
}

bool unlockAllItemsActive() {
    std::lock_guard<std::mutex> lock(g_unlockMutex);
    return g_unlockHookApplied;
}

static bool applyExtraPatches() {
    computeHudJmps();
    for (auto& p : g_extraPatches) {
        if (p.applied) continue;
        uint64_t a = p.addr + g_slide;
        if (!readBytes(p.orig, a, p.len)) {
            errPrint("[IW7] cannot read extra patch at 0x%llX", (unsigned long long)a);
            return false;
        }
        if (!writeBytes(p.patch, a, p.len)) {
            errPrint("[IW7] cannot write extra patch at 0x%llX", (unsigned long long)a);
            return false;
        }
        p.applied = true;
    }
    dbgPrint("[IW7] applied %u extra patches (HUD text + stats)",
             (unsigned)(sizeof(g_extraPatches) / sizeof(g_extraPatches[0])));
    return true;
}

static void restoreExtraPatches() {
    for (auto& p : g_extraPatches) {
        if (!p.applied) continue;
        writeBytes(p.orig, p.addr + g_slide, p.len);
        p.applied = false;
    }
}

static ConfigScript g_scripts[32];
static int g_scriptCount = 0;

struct AppliedOverride {
    uint32_t hash;
    uint64_t asset;
    uint64_t origBufPtr, origCodePtr;
    uint32_t origBufSize, origCompSize, origCodeSize;
    char* injectedBuffer;
    bool active;
};
static AppliedOverride g_applied[32];

uint32_t hashString(const char* name) {
    if (!name) return 0;
    uint32_t h = 0x30;
    for (const char* p = name; *p; ++p) {
        char c = *p;
        if (c == '\\') c = '/';
        if (c >= 'A' && c <= 'Z') c = (char)(c + 0x20);
        h = h * 31u + (uint32_t)(unsigned char)c;
    }
    return h;
}

static bool readBytes(void* dst, uint64_t addr, uint32_t len) {
    return gh_read(dst, addr, len) == 0;
}
static bool writeBytes(void* src, uint64_t addr, uint32_t len) {
    return gh_write(src, addr, len) == 0;
}
static bool readable(uint64_t addr) {
    if (!addr) return false;
    uint8_t probe; return readBytes(&probe, addr, 1);
}

static void loadOffsets() {
    // The pad thread reloads these while the detached discover thread may be
    // snapshotting them; publish every write under the same lock.
    std::lock_guard<std::mutex> lock(g_offsetsMutex);
    char path[256];
    snprintf(path, sizeof(path), "/data/DeadOps/iw7/iw7_offsets.ini");
    char val[128];
    auto u64 = [&](const char* key, uint64_t& dst) {
        if (readConfigValue(path, key, val, sizeof(val)) && val[0]) dst = strtoull(val, nullptr, 0);
    };
    auto u32 = [&](const char* key, uint32_t& dst) {
        if (readConfigValue(path, key, val, sizeof(val)) && val[0]) dst = (uint32_t)strtoull(val, nullptr, 0);
    };
    // These three are used as divisors / strides / type tags. strtoull returns
    // 0 for missing or non-numeric values, which would divide by zero in the
    // consumers, so reject 0 and keep the compiled-in default.
    auto u32nz = [&](const char* key, uint32_t& dst) {
        if (!readConfigValue(path, key, val, sizeof(val)) || !val[0]) return;
        uint64_t v = strtoull(val, nullptr, 0);
        if (v != 0 && v <= 0xFFFFFFFFULL) dst = (uint32_t)v;
    };
    u64("hook_addr", g_hookAddr);
    u64("zone_start", g_zoneStart);
    u64("zone_end", g_zoneEnd);
    u64("staging_addr", g_stagingAddr);
    u64("hash_table", g_hashTable);
    u64("entry_array", g_entryArray);
    u32nz("bucket_count", g_bucketCount);
    u32nz("entry_size", g_entrySize);
    u32nz("asset_type", g_assetType);
    u32("buf_ptr_offset", g_bufPtrOffset);
    u32("code_ptr_offset", g_codePtrOffset);
    u32("buf_size_offset", g_bufSizeOffset);
    u32("comp_size_offset", g_compSizeOffset);
    u32("code_size_offset", g_codeSizeOffset);
    u32("crc_offset", g_crcOffset);
    u32("discover_delay_ms", g_discoverDelay);
    if (readConfigValue(path, "run_discover", val, sizeof(val)) && val[0])
        g_runDiscover = (strncmp(val, "1", 1) == 0);

    // Per-mode layout overrides: /data/DeadOps/iw7/<zm|mp>/iw7_offsets.ini
    for (int m = 0; m < 2; ++m) {
        const char* dir = m == MODE_ZM ? "zm" : "mp";
        snprintf(path, sizeof(path), "/data/DeadOps/iw7/%s/iw7_offsets.ini", dir);
        u64("block_addr",   g_modeLayout[m].blockAddr);
        u64("block_size",   g_modeLayout[m].blockSize);
        u64("staging_addr", g_modeLayout[m].stagingAddr);
        u64("staging_size", g_modeLayout[m].stagingSize);
    }
}

// Configured addresses are image-relative. The live process may be loaded
// elsewhere, so find the loader byte signature to compute the ASLR slide.
// Every use adds g_slide at the point of use; loadOffsets() can therefore
// reload image-relative values without any re-sliding bookkeeping.
static bool resolveSlide() {
    if (g_slide) return true;
    uint64_t base = getBaseAddress();
    size_t modSize = getModuleSize();
    if (!base || !modSize) return false;

    static const uint8_t pat[] = { 0xE8, 0x8F, 0x81, 0xDB, 0xFF };
    constexpr uint32_t CHUNK = 0x40000;
    constexpr uint32_t OV = 8;
    uint8_t* buf = (uint8_t*)malloc(CHUNK + OV);
    if (!buf) return false;

    bool ok = false;
    for (size_t off = 0; off + sizeof(pat) < modSize; off += CHUNK) {
        uint32_t want = (CHUNK + OV < modSize - off) ? CHUNK + OV : (uint32_t)(modSize - off);
        if (!readBytes(buf, base + off, want)) continue;
        for (uint32_t i = 0; i + sizeof(pat) <= want; ++i) {
            if (memcmp(buf + i, pat, sizeof(pat)) == 0) {
                uint64_t actual = base + off + i;
                g_slide = (int64_t)actual - (int64_t)g_hookAddr;
                dbgPrint("[IW7] ASLR slide=0x%llX (loader at 0x%llX, expected 0x%llX)",
                         (unsigned long long)g_slide, (unsigned long long)actual,
                         (unsigned long long)g_hookAddr);
                ok = true;
                break;
            }
        }
        if (ok) break;
    }
    free(buf);
    return ok;
}

// Walk the hash bucket chain for `hash` and return the matching asset pointer.
static bool findAssetByHash(uint32_t hash, uint64_t* outAsset, uint32_t* outIndex) {
    if (!outAsset || !hash) return false;
    // Defensive: loadOffsets() rejects 0, but never divide by a bad stride.
    if (!g_bucketCount || !g_entrySize || !g_assetType) return false;
    uint32_t bucket = hash % g_bucketCount;
    uint32_t idx = 0;
    if (!readBytes(&idx, g_hashTable + g_slide + bucket * 4, sizeof(idx))) return false;

    for (int step = 0; step < 64 && idx && idx != 0xFFFFFFFFu; ++step) {
        uint64_t entry = g_entryArray + g_slide + idx * g_entrySize;
        uint64_t asset = 0;
        uint8_t type = 0;
        uint32_t next = 0;
        if (!readBytes(&asset, entry, sizeof(asset))) break;
        if (!readBytes(&type, entry + 0x11, sizeof(type))) break;
        if (!readBytes(&next, entry + 0x08, sizeof(next))) break;

        uint64_t namePtr = 0;
        char nameStr[128] = {0};
        if (readBytes(&namePtr, asset, sizeof(namePtr)) && readable(namePtr)) {
            if (readBytes(nameStr, namePtr, sizeof(nameStr) - 1)) nameStr[sizeof(nameStr) - 1] = '\0';
        }
        if (type == (uint8_t)g_assetType && hashString(nameStr) == hash) {
            *outAsset = asset;
            if (outIndex) *outIndex = idx;
            return true;
        }
        idx = next;
    }
    return false;
}

// Scan the module for the 0x19C00-entry bucket array. A 4KB window where most
// uint32 values are small non-zero indices is a distinctive signature.
static bool scanForHashTable(uint64_t* out) {
    uint64_t base = getBaseAddress();
    size_t modSize = getModuleSize();
    if (!base || !modSize) return false;

    constexpr uint32_t CHUNK = 0x40000;
    constexpr uint32_t WINDOW = 0x1000;
    uint8_t* buf = (uint8_t*)malloc(CHUNK);
    if (!buf) return false;

    bool found = false;
    for (size_t off = 0; off + WINDOW < modSize && !found; off += CHUNK) {
        uint32_t want = (CHUNK < modSize - off) ? CHUNK : (uint32_t)(modSize - off);
        if (!readBytes(buf, base + off, want)) continue;

        for (uint32_t w = 0; w + WINDOW <= want; w += WINDOW) {
            uint32_t good = 0;
            for (uint32_t i = 0; i < WINDOW; i += 4) {
                uint32_t v = 0;
                memcpy(&v, buf + w + i, sizeof(v));
                if (v != 0 && v < 200000u) ++good;
            }
            if (good > 700) {   // >68% small non-zero indices
                *out = base + off + w;
                dbgPrint("[IW7-SCAN] hash table candidate VA=0x%llX fileoff=0x%llX good=%u/1024",
                         (unsigned long long)(base + off + w),
                         (unsigned long long)(base + off + w - g_hookAddr + 0xD819ACULL), good);
                found = true;
                break;
            }
        }
    }
    free(buf);
    return found;
}

// Self-contained copy of the offsets the detached scan needs. The pad thread
// can rewrite the globals at any time; scanning from a snapshot keeps the
// divisor, stride and base consistent for the whole pass.
struct DiscoverSnapshot {
    uint64_t hashTable, entryArray;
    uint32_t bucketCount, entrySize, assetType;
    int64_t slide;
};

static constexpr uint32_t kDiscoverMaxBuckets = 0x100000u;  // cap corrupt bucket_count
static constexpr uint32_t kDiscoverMaxVisited = 200000u;     // cap entries walked
static constexpr uint32_t kDiscoverYieldEvery = 256u;        // buckets between yields

static int discoverImpl(DiscoverSnapshot s) {
    // A zero divisor/stride is invalid even after loadOffsets() validation.
    if (!s.bucketCount || !s.entrySize || !s.assetType) return 0;
    const uint32_t bucketLimit = s.bucketCount < kDiscoverMaxBuckets
                                     ? s.bucketCount : kDiscoverMaxBuckets;

    uint64_t scanned = 0;
    uint32_t probe = 0;
    uint32_t probeBucket = 0x02BBF492u % s.bucketCount;
    bool configOK = readBytes(&probe, s.hashTable + s.slide + probeBucket * 4,
                              sizeof(probe)) && probe != 0;
    if (!configOK && scanForHashTable(&scanned)) {
        dbgPrint("[IW7] using scanned hash table 0x%llX (config had 0x%llX)",
                 (unsigned long long)scanned, (unsigned long long)(s.hashTable + s.slide));
        s.hashTable = scanned - s.slide;
        uint64_t relEntry = scanned - 0x206388ULL;
        dbgPrint("[IW7] derived entry array 0x%llX (config had 0x%llX)",
                 (unsigned long long)relEntry, (unsigned long long)(s.entryArray + s.slide));
        s.entryArray = relEntry - s.slide;
        // Publish the discovered table for subsequent injections.
        { std::lock_guard<std::mutex> lock(g_offsetsMutex);
          g_hashTable = s.hashTable; g_entryArray = s.entryArray; }
    }
    dbgPrint("[IW7] discover: hashTable=0x%llX entryArray=0x%llX buckets=%u",
             (unsigned long long)(s.hashTable + s.slide),
             (unsigned long long)(s.entryArray + s.slide), bucketLimit);

    // Precache scripts are tiny stubs: comp=16, raw=8, code=3. Scan the whole
    // asset table and report every such script with its real numeric name and
    // hash - this replaces the futile path-hash lookups (those names are not
    // in the table; scripts are keyed by numeric IDs).
    int found = 0;
    uint32_t visited = 0;
    std::set<uint32_t> seenIdx;
    for (uint32_t bucket = 0; bucket < bucketLimit; ++bucket) {
        // Yield so this detached scan cannot starve the game threads.
        if (bucket && (bucket % kDiscoverYieldEvery) == 0) sceKernelUsleep(200);
        uint32_t idx = 0;
        readBytes(&idx, s.hashTable + s.slide + (uint64_t)bucket * 4, 4);
        uint32_t steps = 0;
        while (idx && steps < 256 && visited < kDiscoverMaxVisited) {
            if (!seenIdx.insert(idx).second) break;
            ++visited; ++steps;
            uint64_t entry = s.entryArray + s.slide + (uint64_t)idx * s.entrySize;
            uint64_t asset = 0; uint32_t next = 0; uint8_t type = 0;
            if (!readBytes(&asset, entry, 8)) break;
            if (!readBytes(&next, entry + 0x08, 4)) break;
            if (!readBytes(&type, entry + 0x11, 1)) break;
            if (type == s.assetType && asset) {
                uint32_t comp = 0, raw = 0, code = 0; uint64_t namePtr = 0;
                readBytes(&namePtr, asset + 0x00, 8);
                readBytes(&comp, asset + 0x08, 4);
                readBytes(&raw,  asset + 0x0C, 4);
                readBytes(&code, asset + 0x10, 4);
                if (comp == 16 && raw == 8 && code == 3) {
                    char name[64] = {};
                    if (namePtr) readBytes(name, namePtr, sizeof(name) - 1);
                    name[sizeof(name) - 1] = 0;
                    uint32_t h = hashString(name);
                    dbgPrint("[IW7-DISC] PRECACHE '%s' hash=0x%08X bucket=%u idx=%u asset=0x%llX "
                             "(comp=%u raw=%u code=%u)",
                             name, h, bucket, idx, (unsigned long long)asset, comp, raw, code);
                    ++found;
                }
            }
            idx = next;
        }
    }
    dbgPrint("[IW7] discover: scanned %u entries, %d precache(s) found", visited, found);
    return found;
}

int discover() {
    DiscoverSnapshot s;
    { std::lock_guard<std::mutex> lock(g_offsetsMutex);
      s.hashTable = g_hashTable; s.entryArray = g_entryArray;
      s.bucketCount = g_bucketCount; s.entrySize = g_entrySize;
      s.assetType = g_assetType; s.slide = g_slide; }
    return discoverImpl(s);
}

// Parse one inject.conf into g_scripts, tagging each entry with its mode.
static void parseInjectConfFile(const char* path, int mode) {
    size_t textSize = 0;
    char* text = readWholeFile(path, &textSize, 64 * 1024);
    if (!text) return;   // optional: auto-scan already covers folder gscbins

    char name[256] = {0}, target[512] = {0}, hashStr[64] = {0}, data[512] = {0};
    bool haveName = false, haveData = false, enabled = true;

    auto commit = [&]() {
        if (haveName && haveData && g_scriptCount < 32) {
            // Dedupe: skip if a script already points at this dataPath (e.g.
            // auto-scanned from the folder AND listed in inject.conf).
            bool dup = false;
            for (int i = 0; i < g_scriptCount; ++i)
                if (!strcmp(g_scripts[i].dataPath, data)) { dup = true; break; }
            if (!dup) {
                ConfigScript s; memset(&s, 0, sizeof(s));
                snprintf(s.name, sizeof(s.name), "%s", name);
                snprintf(s.target, sizeof(s.target), "%s", target);
                snprintf(s.dataPath, sizeof(s.dataPath), "%s", data);
                s.hash = hashStr[0] ? (uint32_t)strtoul(hashStr, nullptr, 0) : 0;
                if (!s.hash && target[0]) s.hash = hashString(target);
                s.enabled = enabled;
                s.mode = mode;
                g_scripts[g_scriptCount++] = s;
            }
        }
        name[0] = target[0] = hashStr[0] = data[0] = '\0';
        haveName = haveData = false;
        enabled = true;
    };

    char* cur = text;
    while (*cur && g_scriptCount < 32) {
        char* lineEnd = strchr(cur, '\n');
        if (!lineEnd) lineEnd = cur + strlen(cur);
        *lineEnd = '\0';

        char key[64] = {0}, val[512] = {0};
        if (sscanf(cur, "%63[^=]=%511[^\r\n]", key, val) == 2) {
            trimWhitespace(key); trimWhitespace(val);
            if (!strcmp(key, "name")) { snprintf(name, sizeof(name), "%s", val); haveName = true; }
            else if (!strcmp(key, "target")) snprintf(target, sizeof(target), "%s", val);
            else if (!strcmp(key, "hash")) snprintf(hashStr, sizeof(hashStr), "%s", val);
            else if (!strcmp(key, "file.data")) { snprintf(data, sizeof(data), "%s", val); haveData = true; }
            else if (!strcmp(key, "enabled")) enabled = (strncmp(val, "0", 1) != 0);
        } else if (trimWhitespace(cur), cur[0] == '\0') {
            commit();   // blank line ends a block
        }
        cur = lineEnd + 1;
    }
    commit();   // last block (no trailing blank line)
    free(text);
}

// Auto-add one menu entry per .gscbin in a mode folder, so dropping multiple
// compiled menus into zm/ or mp/ makes each selectable. inject.conf, if
// present, still overrides/augments these.
struct SceKernelDirentIW7 {
    uint32_t d_fileno; uint16_t d_reclen; uint8_t d_type, d_namlen; char d_name[256];
};
static void scanMenuFolder(const char* folder, int mode) {
    int dfd = sceKernelOpen(folder, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (dfd < 0) return;
    char buf[4096];
    int bytes = sceKernelGetdents(dfd, buf, sizeof(buf));
    sceKernelClose(dfd);
    if (bytes <= 0) return;
    int off = 0;
    while (off + 8 <= bytes && g_scriptCount < 32) {
        SceKernelDirentIW7* e = (SceKernelDirentIW7*)(buf + off);
        if (e->d_reclen < 8 || off + e->d_reclen > bytes) break;
        e->d_name[e->d_namlen] = '\0';
        size_t len = strlen(e->d_name);
        if (len > 7 && !strcasecmp(e->d_name + len - 7, ".gscbin")) {
            ConfigScript s; memset(&s, 0, sizeof(s));
            snprintf(s.name, sizeof(s.name), "%s", e->d_name);
            snprintf(s.dataPath, sizeof(s.dataPath), "%s/%s", folder, e->d_name);
            snprintf(s.target, sizeof(s.target), "%s",
                     mode == MODE_MP ? "scripts/mp/art" : "scripts/cp/maps/cp_zmb/cp_zmb_precache");
            s.hash = mode == MODE_MP ? hashString("scripts/mp/art") : 0x02BBF492u;
            s.enabled = true;
            s.mode = mode;
            g_scripts[g_scriptCount++] = s;
        }
        off += e->d_reclen;
    }
}

static void parseInjectConf() {
    g_scriptCount = 0;
    // Auto-discover all compiled menus in each mode folder.
    scanMenuFolder("/data/DeadOps/iw7/zm", MODE_ZM);
    scanMenuFolder("/data/DeadOps/iw7/mp", MODE_MP);
    // inject.conf (if present) adds/overrides explicit named entries too.
    parseInjectConfFile("/data/DeadOps/iw7/zm/inject.conf", MODE_ZM);
    parseInjectConfFile("/data/DeadOps/iw7/mp/inject.conf", MODE_MP);
    // Legacy single-file fallback if nothing was found.
    if (g_scriptCount == 0)
        parseInjectConfFile("/data/DeadOps/iw7/inject.conf", MODE_ZM);
    dbgPrint("[IW7] %d script(s) configured (zm+mp)", g_scriptCount);
}

int reloadConfig() {
    loadOffsets();
    // Do NOT wipe g_applied here: refresh() calls this on every menu open, and
    // erasing injection records made unload/toggle think nothing was injected
    // (stale "injected" state). g_applied tracks live injections, not config.
    parseInjectConf();
    return g_scriptCount;
}
int getCount() { return g_scriptCount; }
const ConfigScript* get(int index) {
    if (index < 0 || index >= g_scriptCount) return nullptr;
    return &g_scripts[index];
}

bool detect(uintptr_t base, size_t size) {
    (void)size;
    loadOffsets();
    if (!resolveSlide()) return false;
    static const uint8_t expected[] = { 0xE8, 0x8F, 0x81, 0xDB, 0xFF };
    uint8_t probe[sizeof(expected)] = {0};
    if (!readBytes(probe, g_hookAddr + g_slide, sizeof(probe))) return false;
    if (memcmp(probe, expected, sizeof(expected)) != 0) return false;
    g_base = base;
    return true;
}

static void* discoverThread(void* arg) {
    (void)arg;
    // Snapshot every offset once at thread start under the lock the pad thread
    // uses to rewrite them. The scan then runs entirely off this local copy.
    DiscoverSnapshot s;
    uint32_t delay;
    { std::lock_guard<std::mutex> lock(g_offsetsMutex);
      s.hashTable = g_hashTable; s.entryArray = g_entryArray;
      s.bucketCount = g_bucketCount; s.entrySize = g_entrySize;
      s.assetType = g_assetType; s.slide = g_slide;
      delay = g_discoverDelay; }
    if (delay) sceKernelUsleep((uint64_t)delay * 1000);
    if (g_discoverCancel.load(std::memory_order_acquire)) return nullptr;
    discoverImpl(s);
    return nullptr;
}

bool init(uintptr_t base, size_t size) {
    g_base = base; g_size = size;
    reloadConfig();          // loads offsets + inject.conf
    resolveSlide();          // globals stay image-relative; uses add g_slide
    // The loader detour is installed on first injection (injectByHash).
    g_ready = true;
    if (g_runDiscover) {
        g_discoverCancel.store(false, std::memory_order_release);
        if (scePthreadCreate(&g_discoverThread, nullptr, discoverThread, nullptr,
                             "IW7 Discover") == 0)
            g_discoverRunning = true;
    }
    return true;
}

void shutdown() {
    g_discoverCancel.store(true, std::memory_order_release);
    if (g_discoverRunning) {
        scePthreadJoin(g_discoverThread, nullptr);
        g_discoverRunning = false;
    }
    { std::lock_guard<std::mutex> lock(g_substMutex);
      applyUnlockAllItems(false); }
    for (auto& a : g_applied) if (a.active) restoreByHash(a.hash);
    if (g_loaderStub) { detourDetach(&g_loaderDetour); g_loaderStub = nullptr; }
    if (g_loader2Stub) { detourDetach(&g_loader2Detour); g_loader2Stub = nullptr; }
    g_hookData = nullptr; g_hookDataSize = 0; g_hookAsset = 0;
    g_ready = false; g_base = 0; g_size = 0;
}
bool isReady() { return g_ready && g_base != 0; }

void logStatus() {
    dbgPrint("[IW7] status hook=0x%llX hashTable=0x%llX",
             (unsigned long long)(g_hookAddr + g_slide),
             (unsigned long long)(g_hashTable + g_slide));
}

// Called from the patched lookup site at 0x11819AC. Runs the real
// DB_FindXAssetHeader, and if the result is a tiny precache stub
// (comp=16, raw=8, code=3), re-copies our bytecode to low staging and returns
// a fake header. All five maps' precaches share this signature.
static char g_seenSubst[24][64] = {};  // dedupe: each script logged once
static int  g_seenCount = 0;
static int  g_substLogged = 0;         // total substitutions logged (cap)

extern "C" uint64_t iw7_callsite_h(uint64_t a1, uint64_t a2, uint64_t a3,
                                   uint64_t a4, uint64_t a5, uint64_t a6) {
    typedef uint64_t (*OrigFn)(uint64_t, uint64_t, uint64_t,
                               uint64_t, uint64_t, uint64_t);
    OrigFn orig = (OrigFn)(0xF39B40ULL + g_slide);
    // The real lookup can recurse into this hook, so call it before locking.
    uint64_t result = orig ? orig(a1, a2, a3, a4, a5, a6) : 0;
    if (!result) return result;
    std::lock_guard<std::mutex> lock(g_substMutex);
    if (g_fakeBlock) {
        const char* nm = *(const char**)result;
        // A precache script is a tiny stub: comp=16, raw=8, code=3. It has no
        // functions, so replacing it cannot cause "unknown function" errors.
        // Detecting by signature makes injection work on every map without
        // hardcoding IDs (Spaceland 3921, Rave 3919, ... all share this shape).
        uint32_t comp = 0, raw = 0, code = 0;
        readBytes(&comp, result + 0x08, 4);
        readBytes(&raw,  result + 0x0C, 4);
        readBytes(&code, result + 0x10, 4);
        bool tinyPrecache = (comp == 16 && raw == 8 && code == 3);
        // Mode-aware name check: a stub must belong to the injected menu's
        // game mode, otherwise an MP menu also fires on ZM's stubs (and vice
        // versa). 2697 is a shared anchor used by both - excluded on purpose
        // so mode selection is unambiguous; each mode has its own names.
        bool modeName = false;
        if (nm) {
            if (g_activeMode == MODE_MP) {
                modeName = strstr(nm, "scripts/mp/") != nullptr ||
                           strstr(nm, "gametype") != nullptr ||
                           !strcmp(nm, "4010") || !strcmp(nm, "4013");
            } else {
                modeName = strstr(nm, "cp_") != nullptr ||
                           strstr(nm, "zmb") != nullptr ||
                           strstr(nm, "rave") != nullptr ||
                           strstr(nm, "disco") != nullptr ||
                           strstr(nm, "town") != nullptr ||
                           strstr(nm, "final") != nullptr ||
                           !strcmp(nm, "3921") || !strcmp(nm, "3919");
                // Explicitly reject MP scripts even if they slipped through.
                if (strstr(nm, "/mp/") != nullptr) modeName = false;
            }
        }
        if (tinyPrecache && modeName) {
            // A precache lookup means a map is loading. Force the item-unlock
            // hook off so map load isn't disrupted. FOV is applied separately
            // by overlay.cpp via the menu-independent mapname dvar check.
            // Call unconditionally: the early-out inside makes this a no-op
            // when already off, and avoids an unsynchronized read of the flag.
            applyUnlockAllItems(false);

            // Log each distinct script once (no unload/reinject needed between
            // maps). A seen-list dedupes repeated lookups across all maps.
            bool seen = false;
            for (int i = 0; i < g_seenCount; ++i) {
                if (nm && strcmp(nm, g_seenSubst[i]) == 0) { seen = true; break; }
            }
            if (nm && !seen && g_seenCount < 24 && g_substLogged < 32) {
                dbgPrint("[IW7] SUBSTITUTE name='%.64s' sig=(%u,%u,%u) -> fake header",
                         nm, comp, raw, code);
                snprintf(g_seenSubst[g_seenCount], sizeof(g_seenSubst[0]), "%s", nm);
                ++g_seenCount;
                ++g_substLogged;
            }
            // The fake header's name field (+0x00 -> block+0x40) determines the
            // name under which the VM registers this script's functions. It
            // MUST match the requested script or callers get "unknown function".
            char* namebuf = (char*)(uintptr_t)(g_fakeBlock + 0x40);
            strncpy(namebuf, nm, 63);
            namebuf[63] = '\0';
            if (g_stageAddr && g_codeMaster && g_codeMasterLen) {
                memcpy((void*)(uintptr_t)g_stageAddr, g_codeMaster, g_codeMasterLen);
            }
            return g_fakeBlock;
        }
    }
    return result;
}

static bool installCallSiteHook() {
    if (g_callHooked) return true;
    uint64_t addr = g_hookAddr + g_slide;
    uint8_t current[5] = {};
    readBytes(current, addr, sizeof(current));
    if (memcmp(current, kOriginalCall, sizeof(kOriginalCall)) != 0) {
        dbgPrint("[IW7] call site 0x%llX already patched (stale hook: "
                 "%02X %02X %02X %02X %02X) - using known original",
                 (unsigned long long)addr,
                 current[0], current[1], current[2], current[3], current[4]);
    }
    memcpy(g_origCallBytes, kOriginalCall, sizeof(kOriginalCall));
    // Trampoline at block+0x80: FF 25 00 00 00 00 <abs64 iw7_callsite_h>
    uint8_t trampoline[14] = { 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    uint64_t hookAddr = (uint64_t)(uintptr_t)&iw7_callsite_h;
    memcpy(trampoline + 6, &hookAddr, 8);
    memcpy((void*)(uintptr_t)(g_fakeBlock + 0x80), trampoline, sizeof(trampoline));

    // rel32 call from the call site to the trampoline (short, low address)
    int64_t rel = (int64_t)(g_fakeBlock + 0x80) - (int64_t)(addr + 5);
    uint8_t patch[5] = { 0xE8, (uint8_t)rel, (uint8_t)(rel >> 8),
                         (uint8_t)(rel >> 16), (uint8_t)(rel >> 24) };
    if (!writeBytes(patch, addr, sizeof(patch))) {
        errPrint("[IW7] cannot patch call site 0x%llX", (unsigned long long)addr);
        return false;
    }
    g_callHooked = true;
    dbgPrint("[IW7] call site 0x%llX -> tramp 0x%llX (orig %02X %02X %02X %02X %02X)",
             (unsigned long long)addr, (unsigned long long)(g_fakeBlock + 0x80),
             g_origCallBytes[0], g_origCallBytes[1], g_origCallBytes[2],
             g_origCallBytes[3], g_origCallBytes[4]);
    return true;
}

// Pull the three gscbin lengths out of a validated buffer. Non-container
// payloads are treated as one raw bytecode block, matching the old behaviour.
static void parseGscbin(const char* mem, size_t data_size,
                        uint32_t& compLen, uint32_t& bufLen, uint32_t& codeLen) {
    compLen = bufLen = codeLen = 0;
    if (data_size >= 16 && mem[0] == 'G' && mem[1] == 'S' && mem[2] == 'C') {
        memcpy(&compLen, mem + 4, 4);
        memcpy(&bufLen,  mem + 8, 4);
        memcpy(&codeLen, mem + 12, 4);
    } else {
        compLen = bufLen = codeLen = (uint32_t)data_size;
    }
}

// All length checks that can fail before any game state is touched. Used both
// by injectByHash and by apply() so apply() can validate a replacement file
// before it restores the currently active injection.
static bool lengthsValid(size_t data_size, uint32_t compLen, uint32_t codeLen,
                         const ModeLayout& L) {
    const uint64_t h1 = (0x180ULL + compLen + 15) & ~15ULL;
    const uint64_t h2 = h1 + 0x100;
    const uint64_t cOff = h2 + 0x100;
    return !(data_size < 16 ||
             16 + (uint64_t)compLen + (uint64_t)codeLen > data_size ||
             codeLen == 0 || codeLen > L.stagingSize || compLen > 0x10000 ||
             cOff + (uint64_t)codeLen > L.blockSize);
}

bool injectByHash(uint32_t hash, const void* data, size_t data_size) {
    if (!isReady() || !hash || !data || data_size == 0 || data_size > kMaxScriptSize) return false;

    // Track an active override slot so unload/restore actually works.
    AppliedOverride* slot = nullptr;
    for (auto& a : g_applied) if (a.active && a.hash == hash) { slot = &a; break; }
    if (!slot) for (auto& a : g_applied) if (!a.active) { slot = &a; break; }
    if (!slot) { dbgPrint("[IW7] inject: no free override slot"); return false; }

    // Locate the anchor asset for this hash (for validation/logging only - the
    // real asset is never patched; a fake header is returned from the lookup).
    uint64_t asset = 0;
    findAssetByHash(hash, &asset, nullptr);

    char* mem = (char*)malloc(data_size + 1);
    if (!mem) return false;
    memcpy(mem, data, data_size);
    memset(mem + data_size, 0, 1);

    // gscbin container: "GSC\0" + compressedLen + len + bytecodeLen
    uint32_t compLen = 0, bufLen = 0, codeLen = 0;
    parseGscbin(mem, data_size, compLen, bufLen, codeLen);
    int mode = 0;
    { std::lock_guard<std::mutex> lock(g_substMutex); mode = g_activeMode; }
    ModeLayout& L = g_modeLayout[mode];
    // Helper/code offsets are derived from compLen; resolve them before any
    // mapping so every length can be rejected up front.
    const uint64_t h1 = (0x180ULL + compLen + 15) & ~15ULL;
    const uint64_t h2 = h1 + 0x100;
    const uint64_t cOff = h2 + 0x100;
    if (!lengthsValid(data_size, compLen, codeLen, L)) {
        dbgPrint("[IW7] bad lengths comp=%u buf=%u code=%u mode=%d", compLen, bufLen, codeLen, mode);
        free(mem); return false;
    }

    // Low addresses via MAP_FIXED. Map each mode's region only ONCE;
    // reinjection reuses the existing mapping.
    const uint64_t BLOCK = L.blockAddr;        // fake header + code + buffers
    const uint64_t STAGE = L.stagingAddr;      // staged bytecode (32-bit-safe)
    if (!g_layoutMapped[mode]) {
        // Track each region independently. If BLOCK maps but STAGE fails, the
        // next inject must not MAP_FIXED over the still-occupied BLOCK range.
        if (!g_blockMapped[mode]) {
            void* blk = nullptr;
            int r = sceKernelMmap((void*)BLOCK, L.blockSize,
                                  PROT_READ | PROT_WRITE | PROT_EXEC,
                                  0x1000 | 0x2 | 0x10, -1, 0, &blk);
            if (r < 0 || blk != (void*)BLOCK) {
                errPrint("[IW7] block mmap FAILED res=%d got=0x%llX", r,
                         (unsigned long long)(uintptr_t)blk);
                free(mem); return false;
            }
            g_blockMapped[mode] = true;
        }
        if (!g_stageMapped[mode]) {
            void* stg = nullptr;
            int r = sceKernelMmap((void*)STAGE, L.stagingSize,
                                  PROT_READ | PROT_WRITE | PROT_EXEC,
                                  0x1000 | 0x2 | 0x10, -1, 0, &stg);
            if (r < 0 || stg != (void*)STAGE) {
                errPrint("[IW7] staging mmap FAILED res=%d got=0x%llX", r,
                         (unsigned long long)(uintptr_t)stg);
                // Roll back whichever region this attempt succeeded in mapping.
                if (g_blockMapped[mode]) {
                    sceKernelMunmap((void*)BLOCK, L.blockSize);
                    g_blockMapped[mode] = false;
                }
                free(mem); return false;
            }
            g_stageMapped[mode] = true;
        }
        // Combined flag only when both halves are live.
        g_layoutMapped[mode] = g_blockMapped[mode] && g_stageMapped[mode];
        dbgPrint("[IW7] mode %d layout mapped: block=0x%llX stage=0x%llX",
                 mode, (unsigned long long)BLOCK, (unsigned long long)STAGE);
    }

    char* b = (char*)(uintptr_t)BLOCK;
    memset(b, 0, 0x180);
    // Accepted names (double-NUL terminated): ZM precache and MP art script.
    if (mode == MODE_MP) {
        strcpy(b + 0x40, "2697");
        strcpy(b + 0x40 + 5, "scripts/mp/art");
    } else {
        strcpy(b + 0x40, "3921");
        strcpy(b + 0x40 + 5, "scripts/cp/maps/cp_zmb/cp_zmb_precache");
    }
    memcpy(b + 0x180, mem + 16, compLen);
    memcpy(b + cOff, mem + 16 + compLen, codeLen);
    memcpy((void*)(uintptr_t)STAGE, mem + 16 + compLen, codeLen);

    // Fake asset header (same layout as real IW script asset).
    *(uint64_t*)(b + 0x00) = BLOCK + 0x40;    // name ptr
    *(uint32_t*)(b + 0x08) = compLen;         // compressed size
    *(uint32_t*)(b + 0x0C) = bufLen;          // uncompressed size
    *(uint32_t*)(b + 0x10) = codeLen;         // bytecode size
    *(uint64_t*)(b + 0x18) = BLOCK + 0x180;   // compressed buffer ptr
    *(uint64_t*)(b + 0x20) = STAGE;           // bytecode ptr
    memcpy(b + h1, g_hudTextCleanup, sizeof(g_hudTextCleanup));
    memcpy(b + h2, g_hudTextCreate,  sizeof(g_hudTextCreate));
    g_helper1Addr = BLOCK + h1;
    g_helper2Addr = BLOCK + h2;

    // Publish the live state atomically so a detour sees either the old layout
    // or the complete new one, never a half-written header. install/restores
    // never re-lock, so the whole install path fits in one critical section.
    std::lock_guard<std::mutex> lock(g_substMutex);
    g_codeMaster = b + cOff;
    g_fakeBlock = BLOCK;
    g_stageAddr = STAGE;
    g_codeMasterLen = codeLen;
    g_hookData = mem;
    g_hookDataSize = data_size;
    g_hookAsset = asset;
    g_seenCount = 0;
    g_substLogged = 0;

    if (!installCallSiteHook()) {
        g_fakeBlock = 0; g_stageAddr = 0; g_codeMaster = nullptr; g_codeMasterLen = 0;
        g_hookData = nullptr; g_hookDataSize = 0; g_hookAsset = 0;
        free(mem); return false;
    }
    if (!applyExtraPatches()) {
        if (g_callHooked) {
            writeBytes(g_origCallBytes, g_hookAddr + g_slide, sizeof(g_origCallBytes));
            g_callHooked = false;
        }
        restoreExtraPatches();
        g_fakeBlock = 0; g_stageAddr = 0; g_codeMaster = nullptr; g_codeMasterLen = 0;
        g_hookData = nullptr; g_hookDataSize = 0; g_hookAsset = 0;
        free(mem); return false;
    }

    if (slot->injectedBuffer) free(slot->injectedBuffer);
    slot->injectedBuffer = mem;
    slot->hash = hash;
    slot->asset = asset;
    slot->active = true;

    infoPrint("[IW7] INJECT hash=0x%X anchor=0x%llX block=0x%llX "
             "stage=0x%llX comp=%u buf=%u code=%u",
             hash, (unsigned long long)asset, (unsigned long long)BLOCK,
             (unsigned long long)STAGE, compLen, bufLen, codeLen);
    return true;
}

bool restoreByHash(uint32_t hash) {
    for (auto& a : g_applied) {
        if (!a.active || a.hash != hash) continue;
        std::lock_guard<std::mutex> lock(g_substMutex);
        // Restore the original call instruction - no real asset was modified.
        // Keep the lock until the live pointers are cleared and the buffer freed:
        // a detour already past the call site must finish before either happens.
        if (g_callHooked) {
            writeBytes(g_origCallBytes, g_hookAddr + g_slide, sizeof(g_origCallBytes));
            g_callHooked = false;
        }
        restoreExtraPatches();
        // Keep block/staging mappings (layout is reused on reinject); only
        // clear live pointers so a stale hook can't dereference them.
        g_fakeBlock = 0; g_stageAddr = 0; g_codeMaster = nullptr; g_codeMasterLen = 0;
        if (a.injectedBuffer) free(a.injectedBuffer);
        a.injectedBuffer = nullptr; a.active = false;
        g_hookData = nullptr; g_hookDataSize = 0; g_hookAsset = 0;
        infoPrint("[IW7] RESTORED 0x%X (call site restored)", hash);
        return true;
    }
    return false;
}

bool apply(int index, char* out_status, size_t cap) {
    if (index < 0 || index >= g_scriptCount || !g_scripts[index].enabled) {
        if (out_status && cap) snprintf(out_status, cap, "invalid index");
        return false;
    }
    const ConfigScript* s = &g_scripts[index];
    if (!s->hash) { if (out_status && cap) snprintf(out_status, cap, "hash=0"); return false; }
    if (s->mode != MODE_ZM && s->mode != MODE_MP) {
        if (out_status && cap) snprintf(out_status, cap, "bad mode");
        return false;
    }

    // Read and FULLY VALIDATE the replacement before touching live state.
    // Restoring first meant a failed read left the user with nothing injected.
    size_t size = 0;
    char* data = readWholeFile(s->dataPath, &size, kMaxScriptSize);
    if (!data || !size) {
        if (out_status && cap) snprintf(out_status, cap, "read failed");
        free(data); return false;
    }
    uint32_t compLen = 0, bufLen = 0, codeLen = 0;
    parseGscbin(data, size, compLen, bufLen, codeLen);
    ModeLayout layout;
    { std::lock_guard<std::mutex> lock(g_offsetsMutex); layout = g_modeLayout[s->mode]; }
    if (!lengthsValid(size, compLen, codeLen, layout)) {
        if (out_status && cap) snprintf(out_status, cap, "bad data");
        free(data); return false;
    }

    // Committed step: only now switch away from the current injection.
    // Only one injection is active at a time; restore any current one before
    // setting up the new mode's block/staging.
    for (auto& a : g_applied) if (a.active) restoreByHash(a.hash);
    // Select ZM/MP block+staging layout for this script.
    { std::lock_guard<std::mutex> lock(g_substMutex); g_activeMode = s->mode; }
    bool ok = injectByHash(s->hash, data, size);
    free(data);
    if (out_status && cap) snprintf(out_status, cap, ok ? "injected 0x%X" : "failed", s->hash);
    return ok;
}

bool unapply(int index) {
    if (index < 0 || index >= g_scriptCount) return false;
    bool ok = restoreByHash(g_scripts[index].hash);
    // Clear the live slot's active flag as well, so isApplied() reports OFF
    // immediately (restoreByHash already frees the buffer and clears pointers).
    return ok;
}

bool isApplied(int index) {
    if (index < 0 || index >= g_scriptCount) return false;
    uint32_t h = g_scripts[index].hash;
    for (const auto& a : g_applied) {
        if (a.active && a.hash == h) return true;
    }
    return false;
}

} // namespace iw7
