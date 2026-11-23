#include "headers.hpp"
#include "t9_statprobe.h"

#include <xmmintrin.h>
#include <atomic>

namespace t9_statprobe
{
    // CUSA15010 v1.42 eboot. IDA imagebase=0, runtime base=0x400000, so every
    // decomp VA below is absolute and converts with (VA - 0x400000) + g_base.
    static constexpr uint64_t kImageBase      = 0x00400000ULL;
    static constexpr uint64_t kStatusArrayVA  = 0x00B2EB240ULL; // dword_B2EB240[]
    static constexpr uint64_t kErrBufVA       = 0x01A214E0ULL; // prematch error log buffer (1024)
    static constexpr uint64_t kPrematchFnVA   = 0x00993580ULL; // sub_993580, prematch validator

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

        int fd = sceKernelOpen(kProbeFile,
            SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_APPEND, 0777);
        if (fd < 0)
            return;

        char line[800];
        int n = snprintf(line, sizeof(line), "%s\n", body);
        if (n > 0)
        {
            if (n >= (int)sizeof(line))
                n = (int)sizeof(line) - 1;
            int off = 0;
            while (off < n)
            {
                int w = sceKernelWrite(fd, line + off, n - off);
                if (w <= 0)
                    break;
                off += w;
            }
        }
        sceKernelClose(fd);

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

        int32_t prev[4] = { -1, -1, -1, -1 };
        bool errLogged = false;

        while (!g_stop.load(std::memory_order_acquire))
        {
            // sub_C85B40 writes the statresponse status to
            //     dword_B2EB240[2084 * a1 + 2]
            // (eboot.bin.c:3377370-3377372, status set at :3377567/:3377570).
            for (int a1 = 0; a1 < 4; ++a1)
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

            sceKernelUsleep(200 * 1000);
        }

        probeLog("=== probe stopped ===");
        return nullptr;
    }

    // ---- optional detour: sub_993580 (prematch validator) -----------------
    // Exact decomp prototype at eboot.bin.c:2679334-2679350. Returns 0 on
    // reject ("insecure progression stats"), 1 on accept (:2679456/2679459).
    declareDetour(PrematchVal);

    using PrematchFn = int64_t (*)(
        int64_t a1, int64_t a2, uint32_t a3, uint32_t* a4, uint64_t* a5, int64_t a6,
        __m128 a7, __m128 a8, __m128 a9, __m128 a10,
        double a11, double a12, __m128 a13, __m128 a14, int a15);

    static PrematchFn PrematchVal_s = nullptr;

    static int64_t PrematchVal_h(
        int64_t a1, int64_t a2, uint32_t a3, uint32_t* a4, uint64_t* a5, int64_t a6,
        __m128 a7, __m128 a8, __m128 a9, __m128 a10,
        double a11, double a12, __m128 a13, __m128 a14, int a15)
    {
        int64_t ret = PrematchVal_s(
            a1, a2, a3, a4, a5, a6,
            a7, a8, a9, a10, a11, a12, a13, a14, a15);

        probeLog("prematch a1=%d a3=%u a4=%s a15=%d ret=%s",
            (int)a1, a3, a4 ? "set" : "null", a15,
            ret ? "ACCEPT" : "REJECT");
        return ret;
    }

    void init(uint64_t base)
    {
        char v[16] = { 0 };
        if (!readConfigValue("/data/DeadOps/overlay.ini", "statprobe", v, sizeof(v)) ||
            v[0] != '1')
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

        char h[16] = { 0 };
        if (readConfigValue("/data/DeadOps/overlay.ini", "statprobe_hook", h, sizeof(h)) &&
            h[0] == '1')
        {
            uint64_t fn = base + (kPrematchFnVA - kImageBase);
            createDetour(PrematchVal, fn);
            if (PrematchVal_s)
                probeLog("prematch detour installed at 0x%llX", (unsigned long long)fn);
            else
                probeLog("prematch detour FAILED at 0x%llX", (unsigned long long)fn);
        }
    }

    void shutdown()
    {
        removeDetour(PrematchVal);

        if (!g_threadRunning.load(std::memory_order_acquire))
            return;

        g_stop.store(true, std::memory_order_release);
        scePthreadJoin(g_thread, nullptr);
        g_threadRunning.store(false, std::memory_order_release);
    }
}
