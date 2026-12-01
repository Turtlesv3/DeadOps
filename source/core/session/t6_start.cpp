#include "t6_start.hpp"
#include "../app/thread_util.hpp"
#include "../app/headers.hpp"
#include "../app/definitions.hpp"
#include "../app/game_memory.hpp"
#include "../log/log.hpp"

#include <atomic>
#include <cstring>

namespace t6_start {
namespace {

// codzm.elf sub_558DD0 is the party-ready predicate gating match start:
//   if ( party_minplayers > playerCount || !sub_558DD0(session) ) -> wait
// Forcing its return to true bypasses every internal ready/state early-out.
constexpr uint64_t kReadyGateRva = 0x158DD0ULL;
// codzm.elf sub_AFFD20 is the PartyHostToggleStart equivalent: it toggles
// unk_14A000D after the host checks. Writing the flag directly starts the
// lobby we are already in instead of xstartpartyhost, which creates a new one.
constexpr uint64_t kStartFlagVa = 0x10A000DULL; // IDA 0x14A000D - 0x400000
constexpr uint8_t kForceTrue[] = { 0xB0, 0x01, 0xC3 }; // mov al, 1 ; ret

// Dvar-pointer globals (runtime = base + VA).
constexpr uint64_t kMinPlayersVa     = 0x10AE388ULL;
constexpr uint64_t kStartTimerVa     = 0x10AE3A0ULL;
constexpr uint64_t kPregameTimerVa   = 0x10AE3A8ULL;
constexpr uint64_t kReadyPercentVa   = 0x10AE400ULL;
constexpr uint64_t kReadyLocalOnlyVa = 0x10AE408ULL;
constexpr uint64_t kMinLobbyTimeVa   = 0x10AE480ULL;

struct DvarWrite { uint64_t va; uint32_t value; };
constexpr DvarWrite kDvars[] = {
    { kMinPlayersVa,     1 }, // party_minplayers: allow a solo start
    { kStartTimerVa,     1 }, // party_gameStartTimerLength
    { kPregameTimerVa,   0 }, // party_pregameStartTimerLength
    { kReadyPercentVa,   0 }, // party_readyPercentRequired (float 0.0f)
    { kReadyLocalOnlyVa, 0 }, // party_readyAllowOnlyLocalPlayers
    { kMinLobbyTimeVa,   0 }, // party_minLobbyTime
};

uint8_t g_saved[sizeof(kForceTrue)] = {};
bool g_armed = false;
static ScePthread g_releaseThread{};
static bool g_releaseStarted = false;
static std::atomic<bool> g_releaseStop{false};

static void* releaseWorker(void*) {
    // One click = one start attempt. Restore the gate shortly after the
    // command has been consumed instead of leaving the patch installed.
    for (int i = 0; i < 20 && !g_releaseStop.load(std::memory_order_acquire); ++i)
        sceKernelUsleep(100000);
    release();
    g_releaseStarted = false;
    return nullptr;
}

bool supportedGame() {
    return g_game && (g_game->id == T6_MP || g_game->id == T6_ZM);
}

void dropPreconditions() {
    for (const auto& d : kDvars) {
        const uint64_t dvar = gm::dvarAt(d.va);
        if (!dvar) continue;
        uint32_t want = d.value;
        gm::write(dvar + 0x28, &want, sizeof(want));
    }
}

} // namespace

bool supported() { return supportedGame(); }

bool arm() {
    if (!supportedGame() || g_armed) return g_armed;
    dropPreconditions();
    const uint64_t addr = getBaseAddress() + kReadyGateRva;
    if (!gm::read(addr, g_saved, sizeof(g_saved))) return false;
    if (memcmp(g_saved, kForceTrue, sizeof(kForceTrue)) == 0) {
        g_armed = true;
        g_releaseStop.store(false, std::memory_order_release);
        if (!g_releaseStarted &&
            thread_util::spawn(&g_releaseThread, releaseWorker, nullptr,
                               "DeadOps Start Release"))
            g_releaseStarted = true;
        return true;
    }
    if (!gm::write(addr, kForceTrue, sizeof(kForceTrue))) {
        DO_ERR("t6start", "ready gate patch failed at 0x%llX",
               (unsigned long long)addr);
        return false;
    }
    uint8_t start = 1;
    const uint64_t flag = gm::base() + kStartFlagVa;
    gm::write(flag, &start, sizeof(start));
    g_armed = true;
    g_releaseStop.store(false, std::memory_order_release);
    if (!g_releaseStarted &&
        thread_util::spawn(&g_releaseThread, releaseWorker, nullptr,
                           "DeadOps Start Release"))
        g_releaseStarted = true;
    DO_INFO("t6start", "current lobby start flag set, ready gate forced true");
    return true;
}

void release() {
    g_releaseStop.store(true, std::memory_order_release);
    if (!g_armed) return;
    const uint64_t addr = getBaseAddress() + kReadyGateRva;
    if (addr) gm::write(addr, g_saved, sizeof(g_saved));
    g_armed = false;
    DO_INFO("t6start", "ready gate restored");
}

void shutdown() {
    g_releaseStop.store(true, std::memory_order_release);
    release();
    if (g_releaseStarted) {
        scePthreadJoin(g_releaseThread, nullptr);
        g_releaseStarted = false;
    }
}

} // namespace t6_start
