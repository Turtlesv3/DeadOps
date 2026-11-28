#include "forcehost.hpp"
#include "headers.hpp"
#include "definitions.hpp"
#include "utilities.hpp"
#include "../platform/goldhen.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace forcehost {
namespace {

struct Site { uint64_t rva; uint8_t len; const uint8_t* old; const uint8_t* patched; };

// Verified against BelgiumModz PRX tables and the BO2 1.11 game decompiles.
static const uint8_t mp_old0[] = {0xE8,0x37,0xD5,0xFF,0xFF};
static const uint8_t mp_new0[] = {0x31,0xC0,0x90,0x90,0x90};
static const uint8_t mp_old1[] = {0xC7,0x85,0x50,0xFF,0xFF,0xFF,0x00,0x00,0x00,0x00};
static const uint8_t mp_new1[] = {0xE9,0x71,0x02,0x00,0x00,0x90,0x90,0x90,0x90,0x90};
static const uint8_t mp_old2[] = {0xE8,0xAC,0x12,0x2D,0x00};
static const uint8_t mp_new2[] = {0x31,0xC0,0x90,0x90,0x90};
static const uint8_t mp_old3[] = {0x48,0x8D,0x15,0x98,0xBB,0x7D,0x00,0x44,0x89,0xE7,
                                  0x89,0xDE,0xE8,0x2A,0x34,0x23,0x00};
static const uint8_t mp_new3[] = {0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,
                                  0x90,0x90,0x90,0x90,0x90,0x90,0x90};
static const uint8_t zm_old0[] = {0x0F,0x8D,0x44,0xFF,0xFF,0xFF};
static const uint8_t zm_new0[] = {0xE9,0x45,0xFF,0xFF,0xFF,0x90};
static const uint8_t zm_old1[] = {0xE8,0x87,0xD5,0xFF,0xFF};
static const uint8_t zm_new1[] = {0x31,0xC0,0x90,0x90,0x90};
static const uint8_t zm_old2[] = {0xC7,0x85,0x50,0xFF,0xFF,0xFF,0x00,0x00,0x00,0x00};
static const uint8_t zm_new2[] = {0xE9,0x71,0x02,0x00,0x00,0x90,0x90,0x90,0x90,0x90};

static const Site kMP[] = {
    {0x15F3A4, 5,  mp_old0, mp_new0},
    {0x13F289, 10, mp_old1, mp_new1},
    {0x15DFCF, 5,  mp_old2, mp_new2},
    {0x135835, 17, mp_old3, mp_new3},
};
static const Site kZM[] = {
    {0x150B29, 6,  zm_old0, zm_new0},
    {0x1604F4, 5,  zm_old1, zm_new1},
    {0x140469, 10, zm_old2, zm_new2},
};

struct Dvar { const char* name; uint32_t value; uint32_t max; uint8_t saved[4]; uint64_t target; bool found; };
// Exact value/max pairs from BelgiumModz's 21-slot table (docs/SPRX_EXTRACTION.md).
static Dvar g_dvars[] = {
    {"party_connectToOthers", 0, 0, {0}, 0, false},
    {"partyMigrate_disabled", 0, 0, {0}, 0, false},
    {"party_mergingEnabled", 0, 0, {0}, 0, false},
    {"party_iamhost", 0, 2, {0}, 0, false},
    {"party_minplayers", 1, 2, {0}, 0, false},
    {"party_minLobbyTime", 1, 2, {0}, 0, false},
    {"party_gameStartTimerLength", 1, 2, {0}, 0, false},
    {"party_pregameStartTimerLength", 6, 64, {0}, 0, false},
    {"party_playervisible", 600, 4096, {0}, 0, false},
    {"party_mergingJitter", 10, 4096, {0}, 0, false},
    {"party_dedicatedMergeMinPlayers", 5, 4096, {0}, 0, false},
    {"sv_endGameIfISuck", 1, 2, {0}, 0, false},
    {"allowAllNAT", 1000, 60000, {0}, 0, false},
    {"hostAnnounce", 1, 64, {0}, 0, false},
    {"natType", 0, 2, {0}, 0, false},
    {"onlinegame", 1, 2, {0}, 0, false},
    {"party_restartMatchmakingTimer", 1, 2, {0}, 0, false},
    {"party_searchInterval", 1, 64, {0}, 0, false},
    {"party_subSearchInterval", 1, 2, {0}, 0, false},
    {"searchSessionNextTaskDelay", 1, 2, {0}, 0, false},
    {"sessionSearchMaxAttempts", 1000, 60000, {0}, 0, false},
};

static constexpr uint64_t kHostFlagAddr = 0x570DD8ULL;
static constexpr uint64_t kMpFingerprint = 0x13F289ULL;
static constexpr uint64_t kZmFingerprint = 0x1604F4ULL;

static std::atomic<bool> g_active{false};
static std::atomic<bool> g_working{false};
static std::atomic<bool> g_request{false};
static std::atomic<int> g_error{0};
static std::atomic<bool> g_stop{false};
static ScePthread g_worker{};
static bool g_threadStarted = false;
static uint64_t g_base = 0;
static int g_mode = 0; // 1 = MP, 2 = ZM
static uint8_t g_savedHost[4] = {};
static bool g_hostSaved = false;
static uint8_t g_savedBytes[4][17] = {};
static int g_savedCount = 0;

bool isSupportedTarget() {
    return g_game && (g_game->id == T6_MP || g_game->id == T6_ZM);
}

bool readSafe(uint64_t addr, void* out, size_t len) {
    if (!addr || !out || !len) return false;
    if (readableEnd((uintptr_t)addr, len) < (uintptr_t)addr + len) return false;
    memcpy(out, (const void*)addr, len);
    return true;
}

bool writeSafe(uint64_t addr, const void* data, size_t len) {
    if (!addr || !data || !len) return false;
    // GoldHEN FORCE_W bypasses code-page protections, matching mprotect RWX
    // in the donor without changing page permissions globally.
    if (gh_write(const_cast<void*>(data), addr, (uint32_t)len) != 0) return false;
    uint8_t check[17];
    if (len > sizeof(check)) return false;
    if (!readSafe(addr, check, len)) return false;
    return memcmp(check, data, len) == 0;
}

bool fingerprint(uint64_t base, int* mode) {
    uint8_t buf[10];
    static const uint8_t mpA[] = {0xC7,0x85,0x50,0xFF,0xFF,0xFF,0x00,0x00,0x00,0x00};
    static const uint8_t mpB[] = {0xE9,0x71,0x02,0x00,0x00,0x90,0x90,0x90,0x90,0x90};
    if (readSafe(base + kMpFingerprint, buf, 10) &&
        (memcmp(buf, mpA, 10) == 0 || memcmp(buf, mpB, 10) == 0)) {
        *mode = 1; return true;
    }
    static const uint8_t zmA[] = {0xE8,0x87,0xD5,0xFF,0xFF};
    static const uint8_t zmB[] = {0x31,0xC0,0x90,0x90,0x90};
    if (readSafe(base + kZmFingerprint, buf, 5) &&
        (memcmp(buf, zmA, 5) == 0 || memcmp(buf, zmB, 5) == 0)) {
        *mode = 2; return true;
    }
    return false;
}

bool resolveBase() {
    uint64_t base = getBaseAddress();
    int mode = 0;
    if (base && fingerprint(base, &mode)) { g_base = base; g_mode = mode; return true; }
    // Donor also tries its module list; our process base is authoritative on PS4.
    if (base == 0x400000ULL) return false;
    if (fingerprint(0x400000ULL, &mode)) { g_base = 0x400000ULL; g_mode = mode; return true; }
    return false;
}

// BO2's Dvar_FindVar (codzm ELF 0x42F8A0) stores a djb2 hash of the lowercased
// name at struct +0x10 and the live value at struct +0x28. Matching the hash
// finds every registered dvar directly; verifying the name pointer at +0 keeps
// collisions from producing a false hit.
static bool scanRead(uint64_t addr, void* out, size_t len) {
    if (!addr || !out || !len || len > 0xFFFFFFFFu) return false;
    return gh_read(out, addr, (uint32_t)len) == 0;
}

static uint32_t dvarHash(const char* name) {
    uint32_t h = 5381;
    for (const unsigned char* p = (const unsigned char*)name; *p; ++p) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
        h = h * 33u + c;
    }
    return h;
}

bool scanForDvars() {
    constexpr size_t kRegionCap = 64u * 1024u * 1024u;
    constexpr size_t kTotalCap = 256u * 1024u * 1024u;
    constexpr int kDvarCount = (int)(sizeof(g_dvars) / sizeof(g_dvars[0]));
    uint32_t hashes[kDvarCount];
    for (int d = 0; d < kDvarCount; ++d) {
        hashes[d] = dvarHash(g_dvars[d].name);
        g_dvars[d].found = false;
        g_dvars[d].target = 0;
    }

    size_t total = 0;
    int found = 0;
    int regions = 0;
    int hashHits = 0;
    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    while (found < kDvarCount &&
           sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
        uintptr_t s = (uintptr_t)info.start, e = (uintptr_t)info.end;
        if (e <= s) break;
        addr = (void*)e;
        size_t len = (size_t)(e - s);
        if (len > kRegionCap) len = kRegionCap;
        if (total >= kTotalCap) break;
        if (len > kTotalCap - total) len = kTotalCap - total;
        total += len;
        if (regions < 12)
            infoPrint("[FH] scan region %d: 0x%llx-0x%llx prot=%d len=%zu",
                      regions, (unsigned long long)s, (unsigned long long)e,
                      (int)info.protection, len);
        ++regions;
        uint8_t* buf = (uint8_t*)malloc(len);
        if (!buf) break;
        // GoldHEN reads bypass the protection-bit filter; the game's RW dvar
        // mapping is visible through kernel read even when VirtualQuery does
        // not advertise a read bit for it.
        if (!scanRead(s, buf, len)) { free(buf); continue; }
        for (size_t i = 0; i + 8 <= len && found < kDvarCount; i += 8) {
            uint64_t h;
            memcpy(&h, buf + i, 8);
            const uint32_t low = (uint32_t)h;
            // The decompiler's `v58 = v56` sign-extends a negative int hash.
            // Accept both zero- and sign-extended forms.
            if (h != low && h != (low | 0xFFFFFFFF00000000ull)) continue;
            for (int d = 0; d < kDvarCount; ++d) {
                if (g_dvars[d].found || low != hashes[d]) continue;
                ++hashHits;
                // The hash sits at struct +0x10, so the struct starts here - 0x10.
                if (i < 0x10) continue;
                uint64_t p = s + i - 0x10;
                uint64_t namePtr = 0;
                if (!scanRead(p, &namePtr, 8) || !namePtr) continue;
                const size_t nlen = strlen(g_dvars[d].name);
                char observed[64];
                if (nlen >= sizeof(observed) || !scanRead(namePtr, observed, nlen + 1)) continue;
                if (memcmp(observed, g_dvars[d].name, nlen + 1) != 0) continue;
                uint32_t current = 0;
                if (!scanRead(p + 0x28, &current, 4) || current > g_dvars[d].max) continue;
                g_dvars[d].target = p + 0x28;
                g_dvars[d].found = true;
                ++found;
                DO_DBG("[FH] dvar %s @ 0x%llx value %u", g_dvars[d].name,
                       (unsigned long long)(p + 0x28), current);
                break;
            }
        }
        free(buf);
    }
    infoPrint("[FH] scan regions=%d bytes=%zu qwords=%d", regions, total, hashHits);
    infoPrint("[FH] dvars found %d / %d", found, kDvarCount);
    return found > 0;
}

bool applyDvars(bool enable) {
    for (auto& d : g_dvars) {
        if (!d.found || !d.target) continue;
        if (enable) {
            if (!readSafe(d.target, d.saved, 4)) continue;
            writeSafe(d.target, &d.value, 4);
        } else {
            writeSafe(d.target, d.saved, 4);
        }
    }
    return true;
}

bool applyPatches(bool enable) {
    const Site* table = g_mode == 1 ? kMP : kZM;
    const int count = g_mode == 1 ? (int)(sizeof(kMP)/sizeof(kMP[0])) : (int)(sizeof(kZM)/sizeof(kZM[0]));
    int applied = 0;
    if (enable) {
        for (int i = 0; i < count; ++i) {
            uint64_t addr = g_base + table[i].rva;
            uint8_t cur[17];
            if (!readSafe(addr, cur, table[i].len)) { g_error = -8 - i; return false; }
            // Snapshot every site, including ones already patched by a previous
            // run, so disable restores each site from its matching index.
            memcpy(g_savedBytes[i], cur, table[i].len);
            if (memcmp(cur, table[i].patched, table[i].len) == 0) { ++applied; continue; }
            if (memcmp(cur, table[i].old, table[i].len) != 0) { g_error = -10 - i; return false; }
            if (!writeSafe(addr, table[i].patched, table[i].len)) { g_error = -20 - i; return false; }
            ++applied;
        }
        g_savedCount = count;
    } else {
        if (g_savedCount != count) { g_error = -31; return false; }
        for (int i = 0; i < count; ++i) {
            uint64_t addr = g_base + table[i].rva;
            if (!writeSafe(addr, g_savedBytes[i], table[i].len)) {
                g_error = -30 - i; return false;
            }
        }
    }
    infoPrint("[FH] patches %s %d/%d", enable ? "ON" : "OFF", applied, count);
    return true;
}

bool applyHostFlag(bool enable) {
    if (g_mode != 1) return true; // donor only flips the flag in MP mode
    if (enable) {
        if (!readSafe(kHostFlagAddr, g_savedHost, 4)) { g_error = -40; return false; }
        g_hostSaved = true;
        uint32_t now;
        memcpy(&now, g_savedHost, 4);
        now = (now & 0xFFFFFFF0u) | 7u; // verified donor transform
        if (!writeSafe(kHostFlagAddr, &now, 4)) { g_error = -41; return false; }
    } else if (g_hostSaved) {
        if (!writeSafe(kHostFlagAddr, g_savedHost, 4)) { g_error = -42; return false; }
        g_hostSaved = false;
    }
    return true;
}

bool doEnable() {
    g_error = 0;
    if (!resolveBase()) { g_error = -1; return false; }
    if (!scanForDvars()) { g_error = -2; return false; }
    if (!applyPatches(true)) return false;
    if (!applyDvars(true)) return false;
    if (!applyHostFlag(true)) return false;
    return true;
}

bool doDisable() {
    g_error = 0;
    if (!applyHostFlag(false)) return false;
    if (!applyDvars(false)) return false;
    if (!applyPatches(false)) return false;
    return true;
}

void* worker(void*) {
    infoPrint("[FH] worker started");
    while (!g_stop.load(std::memory_order_acquire)) {
        if (g_request.exchange(false, std::memory_order_acq_rel)) {
            g_working.store(true, std::memory_order_release);
            const bool enable = !g_active.load(std::memory_order_acquire);
            bool ok = enable ? doEnable() : doDisable();
            if (ok) {
                g_active.store(enable, std::memory_order_release);
                infoPrint("[FH] %s", enable ? "ON" : "OFF");
            } else {
                infoPrint("[FH] ERROR %d", g_error.load(std::memory_order_acquire));
            }
            g_working.store(false, std::memory_order_release);
        }
        sceKernelUsleep(20000);
    }
    infoPrint("[FH] worker stopped");
    return nullptr;
}

} // namespace

bool supported() { return isSupportedTarget(); }

bool active() { return g_active.load(std::memory_order_acquire); }
bool working() { return g_working.load(std::memory_order_acquire); }

const char* status() {
    static char buf[32];
    if (working()) return "WORKING";
    if (g_error.load(std::memory_order_acquire)) {
        snprintf(buf, sizeof(buf), "ERR %d", g_error.load(std::memory_order_acquire));
        return buf;
    }
    return active() ? "ON" : "OFF";
}

void requestToggle() {
    if (isSupportedTarget()) g_request.store(true, std::memory_order_release);
}

void init() {
    if (!isSupportedTarget() || g_threadStarted) return;
    g_stop.store(false, std::memory_order_release);
    if (scePthreadCreate(&g_worker, nullptr, worker, nullptr, "DeadOps FH") == 0)
        g_threadStarted = true;
    else
        errPrint("[FH] cannot create worker");
}

void shutdown() {
    g_stop.store(true, std::memory_order_release);
    if (g_threadStarted) {
        scePthreadJoin(g_worker, nullptr);
        g_threadStarted = false;
    }
    if (g_active.load(std::memory_order_acquire)) {
        g_working.store(true, std::memory_order_release);
        doDisable();
        g_active.store(false, std::memory_order_release);
        g_working.store(false, std::memory_order_release);
    }
}

} // namespace forcehost
