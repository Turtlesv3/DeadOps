#include "t6_boot.hpp"
#include "../app/thread_util.hpp"
#include "../app/headers.hpp"
#include "../app/definitions.hpp"
#include "../config/config.hpp"
#include "../app/game_memory.hpp"
#include "detour.hpp"
#include "../log/log.hpp"

#include <atomic>
#include <cstring>

namespace t6_boot {
namespace {

// decompiledeboot.c sub_5297D0 queues the opening cinematic from
// video/cin_playlist.txt. No-oping it skips the intro; the earlier black
// screen came from a stale linked vendor renderer, not this detour.
constexpr uint64_t kIntroPlayerRva = 0x1297D0ULL; // IDA 0x5297D0 - 0x400000

// decompiledeboot.c dvars:
//   qword_1F2B398 "com_introPlayed"     - intro gate
//   qword_212D370 "ui_luiLoadingScreen" - when set, LUI calls remove_loading_screen
constexpr uint64_t kIntroPlayedVa   = 0x1B2B398ULL; // IDA 0x1F2B398 - 0x400000
constexpr uint64_t kLoadingScreenVa = 0x1D2D370ULL; // IDA 0x212D370 - 0x400000
constexpr uint64_t kDvarValueOff    = 0x28;

// eboot Cbuf_AddText: sub_761850 (RVA 0x361850) - the verified launch path.
constexpr uint64_t kEbootCbufRva = 0x361850ULL;
constexpr uint64_t kCinematicFilterUs = 15000000ULL; // 15 s boot window
using CbufFn = int32_t (*)(int32_t, const char*);

declareDetour(intro);
declareDetour(cbuf);
void* intro_s = nullptr;
void* cbuf_s = nullptr;

uint64_t g_base = 0;
int g_mode = 0;
bool g_installed = false;
bool g_introPatched = false;
static ScePthread g_worker{};
static bool g_workerStarted = false;
static std::atomic<bool> g_stop{false};

uint64_t intro_h() { return 0; }

uint64_t g_filterUntil = 0;

int32_t cbuf_h(int32_t client, const char* cmd) {
    // sub_65D750 emits `cinematic <name> 0` from a second path that the
    // sub_5297D0 detour does not catch. Drop every movie command in the boot
    // window; all other commands (including our mode switch) pass through.
    if (cmd && !strncmp(cmd, "cinematic ", 10) &&
        (uint64_t)sceKernelGetProcessTime() < g_filterUntil)
        return 0;
    return cbuf_s ? ((CbufFn)cbuf_s)(client, cmd) : -1;
}

bool setBoolDvar(uint64_t va, uint32_t value) {
    const uint64_t dvar = gm::dvarAt(va);
    if (!dvar) return false;
    return gm::write(dvar + kDvarValueOff, &value, sizeof(value));
}

static void* bootWorker(void*) {
    sceKernelUsleep(800000);
    if (g_base && !g_stop.load(std::memory_order_acquire)) {
        const uint64_t addr = g_base + kEbootCbufRva;
        if (!hasValidOffset(addr)) {
            DO_ERR("t6boot", "eboot Cbuf 0x%llX not mapped", (unsigned long long)addr);
        } else {
            const char* cmd = g_mode == 2 ? "startMultiplayer\n" : "startZombies\n";
            ((CbufFn)(uintptr_t)addr)(0, cmd);
            DO_INFO("t6boot", "queued %s", g_mode == 2 ? "startMultiplayer" : "startZombies");
        }
    }

    bool introDvar = false;
    bool loadingDvar = false;
    for (int i = 0; i < 10 && !g_stop.load(std::memory_order_acquire); ++i) {
        if (!introDvar)  introDvar  = setBoolDvar(kIntroPlayedVa, 1);
        if (!loadingDvar) loadingDvar = setBoolDvar(kLoadingScreenVa, 1);
        if (introDvar && loadingDvar) break;
        sceKernelUsleep(100000);
    }
    DO_INFO("t6boot", "intro_dvar=%d loading_dvar=%d",
            introDvar ? 1 : 0, loadingDvar ? 1 : 0);
    return nullptr;
}

} // namespace

bool install(uint64_t base) {
    if (!base) return false;
    g_mode = config::integer("overlay", "default_mode", 0);
    if (g_mode < 0 || g_mode > 2) g_mode = 0;
    if (!g_mode) return false;

    g_base = base;
    g_filterUntil = (uint64_t)sceKernelGetProcessTime() + kCinematicFilterUs;
    createDetour(intro, base + kIntroPlayerRva);
    createDetour(cbuf, base + kEbootCbufRva);
    DO_INFO("t6boot", "intro movie filter %s", cbuf_s ? "installed" : "failed");
    g_introPatched = intro_s != nullptr;
    DO_INFO("t6boot", "intro player %s", g_introPatched ? "skipped" : "hook failed");

    g_stop.store(false);
    if (!g_workerStarted &&
        thread_util::spawn(&g_worker, bootWorker, nullptr, "DeadOps Boot"))
        g_workerStarted = true;
    g_installed = true;
    DO_INFO("t6boot", "boot auto-load armed (default_mode=%d)", g_mode);
    return true;
}

void shutdown() {
    g_stop.store(true);
    if (g_workerStarted) { scePthreadJoin(g_worker, nullptr); g_workerStarted = false; }
    if (g_introPatched) { removeDetour(intro); g_introPatched = false; }
    if (cbuf_s) removeDetour(cbuf);
    g_installed = false;
    g_base = 0;
    DO_INFO("t6boot", "boot worker stopped");
}

} // namespace t6_boot
