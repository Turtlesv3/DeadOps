#include "headers.hpp"
#include "config.hpp"
#include "t9_statprobe.h"

#include <atomic>

namespace t9_statprobe
{
    // CUSA15010 v1.42 eboot. IDA imagebase=0, runtime base=0x400000, so every
    // decomp VA below is absolute and converts with (VA - 0x400000) + g_base.
    static constexpr uint64_t kImageBase      = 0x00400000ULL;
    static constexpr uint64_t kStatusArrayVA  = 0x00B2EB240ULL; // dword_B2EB240[]
    static constexpr uint64_t kErrBufVA       = 0x01A214E0ULL; // prematch error log buffer (1024)

    static constexpr char kProbeFile[] = "/data/DeadOps/statprobe.txt";

    static uint64_t g_base = 0;
    static uint64_t g_statusArray = 0;
    static uint64_t g_errBuf = 0;

    static ScePthread g_thread{};
    static std::atomic<bool> g_threadRunning{false};
    static std::atomic<bool> g_stop{false};

    static bool probeRead(void* dst, uint64_t addr, uint32_t len)
    {
        if (!addr || !len || !readableEnd((uintptr_t)addr, len))
            return false;
        memcpy(dst, (const void*)addr, len);
        return true;
    }

    static void probeLog(const char* fmt, ...)
    {
        char body[768];
        va_list va;
        va_start(va, fmt);
        vsnprintf(body, sizeof(body), fmt, va);
        va_end(va);

        // File logging is disabled; statprobe.txt is intentionally not written.
        logPrint("[STATPB] ", "%s", body);
    }

    // Bounded substring scan over a raw byte buffer (buffer is not guaranteed
    // to be a NUL-terminated string). Returns true if needle occurs.
    static bool bufContains(const uint8_t* buf, size_t len, const char* needle)
    {
        size_t nl = strlen(needle);
        if (!nl || nl > len)
            return false;
        for (size_t i = 0; i + nl <= len; ++i)
        {
            bool hit = true;
            for (size_t j = 0; j < nl; ++j)
            {
                char c = (char)buf[i + j];
                if (c >= 'A' && c <= 'Z')
                    c = (char)(c + ('a' - 'A'));
                if (c != needle[j])
                {
                    hit = false;
                    break;
                }
            }
            if (hit)
                return true;
        }
        return false;
    }

    static void* pollThread(void*)
    {
        probeLog("=== probe start base=0x%llX status=0x%llX errbuf=0x%llX ===",
            (unsigned long long)g_base,
            (unsigned long long)g_statusArray,
            (unsigned long long)g_errBuf);

        constexpr int kSlots = 32;
        int32_t prev[kSlots];
        for (int i = 0; i < kSlots; ++i)
            prev[i] = -1;
        bool errLogged = false;
        uint64_t cycles = 0;

        while (!g_stop.load(std::memory_order_acquire))
        {
            // sub_C85B40 writes the statresponse status to
            //     dword_B2EB240[2084 * a1 + 2]
            // (eboot.bin.c:3377370-3377372, status set at :3377567/:3377570).
            for (int a1 = 0; a1 < kSlots; ++a1)
            {
                uint64_t ea = g_statusArray + (uint64_t)(2084 * a1 + 2) * 4ULL;
                int32_t v = -1;
                if (probeRead(&v, ea, 4) && v != prev[a1])
                {
                    probeLog("statresponse a1=%d status=%d", a1, (int)v);
                    prev[a1] = v;
                }
            }

            // The prematch validator logs its rejection reason into a 1 KB
            // buffer via sub_9CB60 (eboot.bin.c:2679389-2679404).
            if (!errLogged)
            {
                uint8_t buf[128];
                if (probeRead(buf, g_errBuf, sizeof(buf)) &&
                    (bufContains(buf, sizeof(buf), "insecure") ||
                     bufContains(buf, sizeof(buf), "prematch")))
                {
                    char txt[sizeof(buf) + 1];
                    memcpy(txt, buf, sizeof(buf));
                    txt[sizeof(buf)] = '\0';
                    probeLog("prematch-error: %s", txt);
                    errLogged = true;
                }
            }

            if ((++cycles % 100) == 0)
                probeLog("probe alive, cycles=%llu", (unsigned long long)cycles);

            sceKernelUsleep(200 * 1000);
        }

        probeLog("=== probe stopped ===");
        return nullptr;
    }

    // NOTE: the prematch-validator detour was removed. Its 15-argument mixed
    // int/__m128 prototype crashed T9 at map load on retail. The probe is now
    // strictly read-only (status array + error buffer polling).

    void init(uint64_t base)
    {
        if (!config::boolean("probe", "statprobe", false))
            return;

        g_base = base;
        g_statusArray = base + (kStatusArrayVA - kImageBase);
        g_errBuf = base + (kErrBufVA - kImageBase);

        bool expected = false;
        if (!g_threadRunning.compare_exchange_strong(expected, true))
            return;

        g_stop.store(false, std::memory_order_release);
        if (scePthreadCreate(&g_thread, nullptr, pollThread, nullptr, "T9 StatProbe") < 0)
        {
            probeLog("thread create FAILED");
            g_threadRunning.store(false, std::memory_order_release);
            return;
        }

    }

    void shutdown()
    {
        if (!g_threadRunning.load(std::memory_order_acquire))
            return;

        g_stop.store(true, std::memory_order_release);
        scePthreadJoin(g_thread, nullptr);
        g_threadRunning.store(false, std::memory_order_release);
    }
}
