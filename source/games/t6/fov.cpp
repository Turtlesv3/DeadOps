#include "fov.hpp"
#include "../../core/app/thread_util.hpp"
#include "goldhen.h"
#include "definitions.hpp"
#include <string.h>
#include <atomic>
#include <mutex>
#include <kernel.h>

namespace fov {

static std::atomic<uint64_t> g_dvar{0};
static std::mutex g_resolveMutex;      // resolved address of the cg_fov dvar struct
static std::atomic<bool> g_resolving{false};
static std::atomic<bool> g_stop{false};
static ScePthread g_resolveThread{};
static std::atomic<bool> g_resolveRunning{false};
static uint64_t g_base = 0;      // game base, stored for lazy retries
static int g_attempts = 0;       // resolution attempts
static std::atomic<bool> g_locked{false};    // enforce our FOV every frame
static std::atomic<float> g_lockValue{80.0f};
static std::atomic<float> g_desired{0.0f};   // FOV from config (0 = none) — applied on resolve
static std::atomic<bool> g_desiredLock{false};

// BO2 dvar struct (verified from decompilation):
//   +0x00  name pointer (char*)
//   +0x1C  type (2 = float)
//   +0x28  float value
static const uint32_t DVAR_TYPE_OFFSET  = 0x1C;
static const uint32_t DVAR_VALUE_OFFSET = 0x28;

// Find the NUL-terminated "cg_fov" string anywhere in the game's readable
// memory. Offset-independent across BO2 builds.
static uint64_t findCgFovString(uint64_t base) {
    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
        addr = (void*)((uint64_t)info.end + 1);
        uint64_t s = (uint64_t)info.start;
        uint64_t e = (uint64_t)info.end;
        if (e <= s) break;
        // Only scan within a generous game-module window.
        if (e < base || s > base + 0x14000000ULL) continue;
        if ((info.protection & 1) == 0) continue; // must be readable

        uint8_t buf[0x4000];
        uint64_t scanned = 0;
        constexpr uint64_t kMaxScan = 0x10000000ULL;
        for (uint64_t a = s; a < e && scanned < kMaxScan; a += sizeof(buf)) {
            uint32_t chunk = (uint32_t)(((e - a) < sizeof(buf)) ? (e - a) : sizeof(buf));
            scanned += chunk;
            if (gh_read(buf, a, chunk) < 0) continue;
            for (uint32_t i = 0; i + 7 <= chunk; ++i) {
                if (buf[i] == 'c' && buf[i+1] == 'g' && buf[i+2] == '_' &&
                    buf[i+3] == 'f' && buf[i+4] == 'o' && buf[i+5] == 'v' && buf[i+6] == 0) {
                    return a + i;
                }
            }
        }
    }
    return 0;
}

// Find a dvar struct whose name pointer == nameAddr and whose type == 2.
static uint64_t findDvarByName(uint64_t nameAddr) {
    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
        addr = (void*)((uint64_t)info.end + 1);
        uint64_t s = (uint64_t)info.start;
        uint64_t e = (uint64_t)info.end;
        if (e <= s) break;
        // Dvar structs are heap-allocated; scan writable regions in game range.
        if ((info.protection & 2) == 0) continue; // must be writable
        if (e < g_base || s > g_base + 0x14000000ULL) continue;

        uint8_t buf[0x4000];
        uint64_t scanned = 0;
        constexpr uint64_t kMaxScan = 0x10000000ULL;
        for (uint64_t a = s; a + 8 <= e && scanned < kMaxScan; a += sizeof(buf)) {
            uint32_t chunk = (uint32_t)(((e - a) < sizeof(buf)) ? (e - a) : sizeof(buf));
            scanned += chunk;
            if (gh_read(buf, a, chunk) < 0) continue;
            for (uint32_t i = 0; i + 8 <= chunk; i += 8) {
                uint64_t cand = *(uint64_t*)(buf + i);
                if (cand != nameAddr) continue;
                uint64_t dvarAddr = a + i;
                uint32_t type = 0;
                if (gh_read(&type, dvarAddr + DVAR_TYPE_OFFSET, 4) == 0 && type == 2)
                    return dvarAddr;
            }
        }
    }
    return 0;
}

// Apply the configured FOV the moment the dvar becomes available.
static void applyDesired() {
    float desired = g_desired.load();
    const uint64_t dvar = g_dvar.load();
    if (!dvar || desired <= 0.0f) return;
    if (g_desiredLock.load()) {
        g_lockValue.store(desired);
        g_locked.store(true);
    }
    gh_write(&desired, dvar + DVAR_VALUE_OFFSET, 4);
}

// Resolve the dvar. Retries are cheap after the first success because we stop
// once g_dvar is set. Call repeatedly during startup until available().
static void resolve() {
    if (g_stop.load(std::memory_order_acquire)) return;
    if (g_dvar.load() || !g_base) return;
    uint64_t name = findCgFovString(g_base);
    if (!name) return;
    g_dvar.store(findDvarByName(name));
    applyDesired(); // apply the saved FOV as soon as the dvar exists
}

void configure(float value, bool lockFov) {
    if (value < 40.0f) value = 40.0f;
    if (value > 130.0f) value = 130.0f;
    g_desired.store(value);
    g_desiredLock.store(lockFov);
    applyDesired();
}

bool init(uint64_t gameBase) {
    g_base = gameBase;
    g_dvar.store(0);
    g_attempts = 0;
    if (!gameBase) return false;
    resolve();
    return g_dvar.load() != 0;
}

static void* resolveThread(void*) {
    resolve();
    g_resolving.store(false);
    return nullptr;
}

// Called from the render thread. The full memory scan must not run there, so
// resolve on a worker and publish the result through the atomic dvar address.
void retry() {
    std::lock_guard<std::mutex> lock(g_resolveMutex);
    if (g_dvar.load() || !g_base || g_resolving.load()) return;
    if (g_attempts > 60) return; // stop after ~1 minute of attempts
    ++g_attempts;
    if (g_resolveRunning.load()) {
        // Reap a finished worker before reusing the handle; never overwrite a
        // thread that is still scanning.
        if (g_resolving.load()) return;
        scePthreadJoin(g_resolveThread, nullptr);
        g_resolveRunning.store(false);
    }
    if (g_resolving.exchange(true)) return;
    if (!thread_util::spawn(&g_resolveThread, resolveThread, nullptr, "FOV Resolve")) {
        g_resolving.store(false);
        return;
    }
    g_resolveRunning.store(true);
}

void shutdown() {
    std::lock_guard<std::mutex> lock(g_resolveMutex);
    g_stop.store(true, std::memory_order_release);
    if (g_resolveRunning.load()) {
        scePthreadJoin(g_resolveThread, nullptr);
        g_resolveRunning.store(false);
    }
}

float get() {
    const uint64_t dvar = g_dvar.load();
    if (!dvar) return 80.0f;
    float v = 80.0f;
    if (gh_read(&v, dvar + DVAR_VALUE_OFFSET, 4) < 0) return 80.0f;
    return v;
}

bool set(float value) {
    const uint64_t dvar = g_dvar.load();
    if (!dvar) return false;
    if (value < 40.0f) value = 40.0f;
    if (value > 130.0f) value = 130.0f;
    return gh_write(&value, dvar + DVAR_VALUE_OFFSET, 4) == 0;
}

void lock(float value) {
    if (value < 40.0f) value = 40.0f;
    if (value > 130.0f) value = 130.0f;
    g_desired.store(value);
    g_desiredLock.store(true);
    g_lockValue.store(value);
    g_locked.store(true);
    set(value); // apply immediately
}

// Re-apply the locked value each frame. Only writes when the live value has
// drifted, so normal frames cost a single 4-byte read.
void enforce() {
    const uint64_t dvar = g_dvar.load();
    if (!g_locked.load() || !dvar) return;
    float current = 80.0f;
    float locked = g_lockValue.load();
    if (gh_read(&current, dvar + DVAR_VALUE_OFFSET, 4) == 0 &&
        current == locked)
        return;
    gh_write(&locked, dvar + DVAR_VALUE_OFFSET, 4);
}

void unlock() { g_locked.store(false); g_desiredLock.store(false); }

bool available() { return g_dvar.load() != 0; }

} // namespace fov
