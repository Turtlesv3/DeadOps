#include "../app/headers.hpp"
#include "../app/thread_util.hpp"
#include "gsc_scan.hpp"
#include "goldhen.h"
#include <atomic>
#include <mutex>

static ScePthread g_dumpThread{};
static std::atomic<bool> g_dumpRunning{false};
static std::atomic<bool> g_dumpCancel{false};
static std::mutex g_dumpThreadMutex;

// Dump a game-loaded scriptparsetree to disk. The buffer is the compiled GSC
// blob (starts with the 0x06000A0D43534780 magic on T6).
void dumpGscAsset(const char* name, scriptParseTree* tree) {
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
    // Create and publish under one lock so teardown can never join a handle
    // that is still being written or observe "running" before the thread exists.
    std::lock_guard<std::mutex> lock(g_dumpThreadMutex);
    if (g_dumpRunning.load(std::memory_order_acquire)) {
        dbgPrint("[dump] scan already running, ignoring request");
        return;
    }

    g_dumpCancel.store(false, std::memory_order_release);
    if (!thread_util::spawn(&g_dumpThread, dumpAllGscThread, nullptr, "GSC Dump")) {
        DO_ERR("dump", "thread create FAILED");
        return;
    }
    g_dumpRunning.store(true, std::memory_order_release);
    // Joinable on purpose — stop_thread cancels and joins before teardown.
}


void stopDumpThread() {
    std::lock_guard<std::mutex> lock(g_dumpThreadMutex);
    g_dumpCancel.store(true, std::memory_order_release);
    if (g_dumpRunning.load(std::memory_order_acquire)) {
        scePthreadJoin(g_dumpThread, nullptr);
        g_dumpRunning.store(false, std::memory_order_release);
    }
}
