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
// BelgiumModz's 21-slot table (docs/SPRX_EXTRACTION.md) plus five verified
// anti-migration dvars from the live T6_ZM table.
static Dvar g_dvars[] = {
    // T6_ZM decompile: sub_15F0F0 is the OUTGOING connect-to-others state
    // machine. Leaving it on pulls this client into other people's lobbies.
    // Keep it off; incoming players arrive through party_mergingEnabled and
    // party_searchInterval, which stay on.
    {"party_connectToOthers", 0, 0, {0}, 0, false},
    {"partyMigrate_disabled", 1, 0, {0}, 0, false},
    {"party_mergingEnabled", 1, 0, {0}, 0, false},
    {"party_iamhost", 2, 2, {0}, 0, false},
    {"party_minplayers", 1, 2, {0}, 0, false},
    {"party_minLobbyTime", 1, 2, {0}, 0, false},
    {"party_gameStartTimerLength", 1, 2, {0}, 0, false},
    {"party_pregameStartTimerLength", 6, 64, {0}, 0, false},
    {"party_playervisible", 600, 4096, {0}, 0, false},
    {"party_mergingJitter", 10, 4096, {0}, 0, false},
    {"party_dedicatedMergeMinPlayers", 5, 4096, {0}, 0, false},
    // Donor forces this to 1; in ZM that ends the match as soon as the forced
    // host goes down, which looks like an instant game over with 8 players.
    {"sv_endGameIfISuck", 0, 2, {0}, 0, false},
    {"allowAllNAT", 1000, 60000, {0}, 0, false},
    {"hostAnnounce", 1, 64, {0}, 0, false},
    {"natType", 0, 2, {0}, 0, false},
    {"onlinegame", 1, 2, {0}, 0, false},
    {"party_restartMatchmakingTimer", 1, 2, {0}, 0, false},
    {"party_searchInterval", 1, 64, {0}, 0, false},
    {"party_subSearchInterval", 1, 2, {0}, 0, false},
    {"searchSessionNextTaskDelay", 1, 2, {0}, 0, false},
    {"sessionSearchMaxAttempts", 1000, 60000, {0}, 0, false},
    // Anti-migration dvars verified present in the live T6_ZM dvar table.
    // The donor table stops at 21 and lets the game hand the host to another
    // player at match start; these pin the party to this client.
    {"party_forceMigrateAfterRound", 0, 2, {0}, 0, false},
    {"party_requestMigrateDuringAutoStartIfStreaming", 0, 2, {0}, 0, false},
    {"party_considerStreamingForHostMigration", 0, 2, {0}, 0, false},
    {"tu11_deleteSessionIfNotHost", 0, 2, {0}, 0, false},
    {"party_forceMigrateOnMatchStartRegression", 0, 2, {0}, 0, false},
};

static constexpr uint64_t kHostFlagRva = 0x570DD8ULL;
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
    constexpr size_t kChunk = 64u * 1024u;
    constexpr size_t kTotalCap = 256u * 1024u * 1024u;
    constexpr int kDvarCount = (int)(sizeof(g_dvars) / sizeof(g_dvars[0]));
    uint32_t hashes[kDvarCount];
    for (int d = 0; d < kDvarCount; ++d) {
        hashes[d] = dvarHash(g_dvars[d].name);
        g_dvars[d].found = false;
        g_dvars[d].target = 0;
    }
    // A single 51 MB region malloc fails inside the injected module. Use one
    // reusable 64 KiB buffer and walk regions in bounded slices instead.
    uint8_t* buf = (uint8_t*)malloc(kChunk);
    if (!buf) { infoPrint("[FH] scan no buffer"); return false; }

    size_t total = 0;
    int found = 0;
    int regions = 0;
    int readFails = 0;
    int hashHits = 0;
    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    while (found < kDvarCount && total < kTotalCap &&
           sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
        uintptr_t s = (uintptr_t)info.start, e = (uintptr_t)info.end;
        if (e <= s) break;
        addr = (void*)e;
        ++regions;
        for (uintptr_t base = s; base + 8 <= e && found < kDvarCount && total < kTotalCap;
             base += kChunk) {
            size_t len = (size_t)(e - base);
            if (len > kChunk) len = kChunk;
            if (len > kTotalCap - total) len = kTotalCap - total;
            if (len < 8) break;
            if (!scanRead(base, buf, len)) {
                ++readFails;
                base += len;
                continue;
            }
            total += len;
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
                    uint64_t p = base + i - 0x10;
                    uint64_t namePtr = 0;
                    if (!scanRead(p, &namePtr, 8) || !namePtr) continue;
                    const size_t nlen = strlen(g_dvars[d].name);
                    char observed[64];
                    if (nlen >= sizeof(observed) || !scanRead(namePtr, observed, nlen + 1)) continue;
                    if (memcmp(observed, g_dvars[d].name, nlen + 1) != 0) continue;
                    uint32_t current = 0;
                    // +0x28 holds the live value, not a bounded field. The donor's
                // `max` is its forced-value ceiling, not a validity limit on
                // what the game currently stores.
                if (!scanRead(p + 0x28, &current, 4)) continue;
                    g_dvars[d].target = p + 0x28;
                    g_dvars[d].found = true;
                    ++found;
                    DO_DBG("[FH] dvar %s @ 0x%llx value %u", g_dvars[d].name,
                           (unsigned long long)(p + 0x28), current);
                    break;
                }
            }
            // The hash sits at struct +0x10. Carry 16 bytes into the next
            // chunk so a struct straddling the boundary is still found.
            base += (len > 0x10) ? (len - 0x10) : len;
        }
    }
    free(buf);
    infoPrint("[FH] base=%llx mode=%d scan regions=%d bytes=%zu readFails=%d hashHits=%d",
              (unsigned long long)g_base, g_mode, regions, total, readFails, hashHits);
    infoPrint("[FH] dvars found %d / %d", found, kDvarCount);
    return found > 0;
}

bool applyDvars(bool enable) {
    constexpr int kDvarCount = (int)(sizeof(g_dvars) / sizeof(g_dvars[0]));
    int written[kDvarCount];
    int count = 0;
    for (int i = 0; i < kDvarCount; ++i) {
        Dvar& d = g_dvars[i];
        if (!d.found || !d.target) continue;
        if (enable) {
            if (!readSafe(d.target, d.saved, 4)) continue;
            if (!writeSafe(d.target, &d.value, 4)) {
                for (int j = 0; j < count; ++j)
                    writeSafe(g_dvars[written[j]].target, g_dvars[written[j]].saved, 4);
                g_error = -50 - i;
                return false;
            }
            written[count++] = i;
        } else {
            if (!writeSafe(d.target, d.saved, 4)) {
                g_error = -60 - i;
                return false;
            }
        }
    }
    return true;
}

// Re-write the forced values without touching `saved`, which must keep the
// original bytes from the first enable for a clean restore. The game rewrites
// several of these dvars during matchmaking, so one shot is not enough.
void enforceDvars() {
    for (auto& d : g_dvars) {
        if (!d.found || !d.target) continue;
        uint32_t live = 0;
        if (readSafe(d.target, &live, 4) && live != d.value) {
            DO_DBG("[FH] reassert %s %u -> %u", d.name, live, d.value);
            writeSafe(d.target, &d.value, 4);
        }
    }
}

// The host flag is rewritten when a new session is created after a match.
void enforceHostFlag() {
    if (g_mode != 1 || !g_hostSaved || !g_base) return;
    const uint64_t addr = g_base + kHostFlagRva;
    uint32_t want;
    memcpy(&want, g_savedHost, 4);
    want = (want & 0xFFFFFFF0u) | 7u;
    uint32_t live = 0;
    if (readSafe(addr, &live, 4) && live != want)
        writeSafe(addr, &want, 4);
}

bool applyPatches(bool enable) {
    const Site* table = g_mode == 1 ? kMP : kZM;
    const int count = g_mode == 1 ? (int)(sizeof(kMP)/sizeof(kMP[0])) : (int)(sizeof(kZM)/sizeof(kZM[0]));
    int applied = 0;
    if (enable) {
        for (int i = 0; i < count; ++i) {
            uint64_t addr = g_base + table[i].rva;
            uint8_t cur[17];
            if (!readSafe(addr, cur, table[i].len)) {
                for (int j = 0; j < i; ++j)
                    writeSafe(g_base + table[j].rva, g_savedBytes[j], table[j].len);
                g_error = -70 - i; return false;
            }
            // Snapshot every site so disable restores from the matching index.
            memcpy(g_savedBytes[i], cur, table[i].len);
            if (memcmp(cur, table[i].patched, table[i].len) == 0) { ++applied; continue; }
            if (memcmp(cur, table[i].old, table[i].len) != 0) {
                for (int j = 0; j < i; ++j)
                    writeSafe(g_base + table[j].rva, g_savedBytes[j], table[j].len);
                g_error = -80 - i; return false;
            }
            if (!writeSafe(addr, table[i].patched, table[i].len)) {
                for (int j = 0; j < i; ++j)
                    writeSafe(g_base + table[j].rva, g_savedBytes[j], table[j].len);
                g_error = -90 - i; return false;
            }
            ++applied;
        }
        g_savedCount = count;
    } else {
        if (g_savedCount != count) { g_error = -91; return false; }
        for (int i = 0; i < count; ++i) {
            uint64_t addr = g_base + table[i].rva;
            if (!writeSafe(addr, g_savedBytes[i], table[i].len)) {
                g_error = -92 - i; return false;
            }
        }
    }
    infoPrint("[FH] patches %s %d/%d", enable ? "ON" : "OFF", applied, count);
    return true;
}

bool applyHostFlag(bool enable) {
    if (g_mode != 1) return true; // donor only flips the flag in MP mode
    const uint64_t addr = g_base + kHostFlagRva;
    if (enable) {
        if (!readSafe(addr, g_savedHost, 4)) { g_error = -40; return false; }
        g_hostSaved = true;
        uint32_t now;
        memcpy(&now, g_savedHost, 4);
        now = (now & 0xFFFFFFF0u) | 7u; // verified donor transform
        if (!writeSafe(addr, &now, 4)) { g_error = -41; return false; }
    } else if (g_hostSaved) {
        if (!writeSafe(addr, g_savedHost, 4)) { g_error = -42; return false; }
        g_hostSaved = false;
    }
    return true;
}

bool doEnable() {
    g_error = 0;
    if (!resolveBase()) { g_error = -1; return false; }
    if (!scanForDvars()) { g_error = -2; return false; }
    if (!applyPatches(true)) return false;
    if (!applyDvars(true)) { applyPatches(false); return false; }
    if (!applyHostFlag(true)) { applyDvars(false); applyPatches(false); return false; }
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
        // Matchmaking rewrites some dvars after the initial enable. Re-assert
        // them on a slow tick so they stay pinned without touching `saved`.
        if (g_active.load(std::memory_order_acquire) &&
            !g_working.load(std::memory_order_acquire)) {
            static uint64_t s_nextEnforceUs = 0;
            const uint64_t now = sceKernelGetProcessTime();
            if (now >= s_nextEnforceUs) {
                enforceDvars();
                enforceHostFlag();
                s_nextEnforceUs = now + 1000000; // 1x/sec; drift-driven writes only
            }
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
