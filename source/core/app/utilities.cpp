#include "headers.hpp"
#include "t7_spt.h"
#include "iw7_spt.h"
#include "goldhen.h"
#include "../config/config.hpp"

#include <mutex>

const gameInfo* g_game = nullptr;

// Resolve a function export from a system/SPRX library by path + symbol name.
// Loading an already-loaded library returns its existing handle, so this works
// for system libs the game has already loaded. Returns 0 on failure.

// Resolve base + total size of the game's main executable via virtual query.
// The BO3 module is split into MULTIPLE regions all named "executable"
// (RX code, RO data, RW data). The real base is the LOWEST start and the real
// size is the span from that base to the HIGHEST end across all such regions.
static bool findExecutableRegion(uint64_t* outBase, uint64_t* outSize)
{
    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    uint64_t minStart = 0, maxEnd = 0;

    while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0)
    {
        addr = (void*)((uint64_t)info.end + 1);
        uint64_t s = (uint64_t)info.start;
        uint64_t e = (uint64_t)info.end;

        if (!strcmp(info.name, "executable")) {
            if (!minStart || s < minStart) minStart = s;
            if (e > maxEnd) maxEnd = e;
        }
    }

    if (minStart && maxEnd > minStart) {
        if (outBase) *outBase = minStart;
        if (outSize) *outSize = maxEnd - minStart;
        return true;
    }
    return false;
}

uint64_t getBaseAddress()
{
    // One resolution shared by every thread (init, pad, render, DB hook).
    static std::once_flag once;
    static uint64_t cached = 0;
    std::call_once(once, [] {
        uint64_t base = 0, size = 0;
        if (findExecutableRegion(&base, &size) && base) {
            cached = base;
            return;
        }
        SceKernelVirtualQueryInfo info;
        void* address = nullptr;
        while (sceKernelVirtualQuery(address, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0)
        {
            uintptr_t s = (uintptr_t)info.start;
            uintptr_t e = (uintptr_t)info.end;
            if (e <= s) break;
            address = (void*)e;
            if (info.protection == 5 && !strcmp(info.name, "executable")) {
                cached = s;
                return;
            }
        }
    });
    return cached;
}

uint64_t getModuleSize()
{
    static std::once_flag once;
    static uint64_t cached = 0;
    std::call_once(once, [] {
        uint64_t base = 0, size = 0;
        if (findExecutableRegion(&base, &size) && size)
            cached = size;
    });
    return cached;
}

uintptr_t readableEnd(uintptr_t addr, size_t need)
{
    if (addr < 0x10000 || addr >= 0x0000800000000000ULL)
        return 0;
    if (addr + need < addr)
        return 0;

    SceKernelVirtualQueryInfo info;
    uintptr_t end = 0;
    uintptr_t probe = addr;

    for (int hop = 0; hop < 8; ++hop)
    {
        if (sceKernelVirtualQuery((void*)probe, 0, &info, sizeof(info)) < 0)
            break;

        if ((info.protection & 1) == 0)
            break;

        uintptr_t s = (uintptr_t)info.start;
        uintptr_t e = (uintptr_t)info.end;

        if (e <= s)
            break;
        if (probe < s || probe >= e)
            break;
        if (end && s > end)
            break;

        end = e;
        probe = e;

        if (end >= addr + need)
            break;
    }

    return end;
}

bool hasValidOffset(uint64_t address)
{
    return address && address != 0xDEADBEEF && quickPtr((uintptr_t)address);
}

bool quickPtr(uintptr_t p)
{
    return p >= 0x10000 && p < 0x0000800000000000ULL;
}

bool safeStrStr(uintptr_t addr, const char* target, size_t maxScan)
{
    if (!quickPtr(addr) || !target)
        return false;

    const size_t tlen = strlen(target);
    if (tlen == 0 || tlen > maxScan)
        return false;

    uintptr_t end = readableEnd(addr, maxScan);
    if (!end || end <= addr)
        return false;

    size_t avail = (size_t)(end - addr);
    if (avail > maxScan) avail = maxScan;
    if (avail < tlen) return false;

    const char* p = (const char*)addr;

    for (size_t i = 0; i + tlen <= avail; i++)
    {
        if (p[i] == '\0')
            return false;

        size_t j = 0;
        while (j < tlen && p[i + j] == target[j])
            j++;

        if (j == tlen)
            return true;
    }

    return false;
}

char* readWholeFile(const char* path, size_t* outSize, size_t maxSize)
{
    int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0)
        return nullptr;

    SceKernelStat st;
    if (sceKernelFstat(fd, &st) < 0 || st.st_size < 0 || (uint64_t)st.st_size > maxSize)
    {
        sceKernelClose(fd);
        return nullptr;
    }

    const size_t size = (size_t)st.st_size;

    char* data = (char*)malloc(size + 1);
    if (!data)
    {
        sceKernelClose(fd);
        return nullptr;
    }

    size_t got = 0;
    while (got < size)
    {
        ssize_t r = sceKernelRead(fd, data + got, size - got);
        if (r <= 0)
            break;
        got += (size_t)r;
    }

    sceKernelClose(fd);

    if (got != size)
    {
        free(data);
        return nullptr;
    }

    data[size] = '\0';
    if (outSize)
        *outSize = size;
    return data;
}

uint32_t adler32(const uint8_t* data, size_t len)
{
    uint32_t a = 1;
    uint32_t b = 0;

    while (len)
    {
        size_t chunk = len < 5552 ? len : 5552;
        len -= chunk;

        while (chunk--)
        {
            a += *data++;
            b += a;
        }

        a %= 65521;
        b %= 65521;
    }

    return (b << 16) | a;
}

size_t zlibStoredSize(size_t len)
{
    const size_t blocks = len ? (len + 0xFFFE) / 0xFFFF : 1;
    return 2 + blocks * 5 + len + 4;
}

size_t zlibStore(uint8_t* out, const uint8_t* data, size_t len)
{
    const uint32_t adler = adler32(data, len);
    uint8_t* o = out;

    *o++ = 0x78;
    *o++ = 0x01;

    do
    {
        const size_t chunk = len < 0xFFFF ? len : 0xFFFF;
        len -= chunk;

        *o++ = len ? 0x00 : 0x01;
        *o++ = (uint8_t)chunk;
        *o++ = (uint8_t)(chunk >> 8);
        *o++ = (uint8_t)~chunk;
        *o++ = (uint8_t)(~chunk >> 8);

        memcpy(o, data, chunk);
        o += chunk;
        data += chunk;
    } while (len);

    *o++ = (uint8_t)(adler >> 24);
    *o++ = (uint8_t)(adler >> 16);
    *o++ = (uint8_t)(adler >> 8);
    *o++ = (uint8_t)adler;

    return (size_t)(o - out);
}

static bool s_debugLogEnabled = false;

// Legacy helpers now feed the tiered logger. To avoid inventing a fake
// file/line for each caller, they go straight into writev() with the old
// bracketed prefix resolved to a subsystem tag and a level.
void logPrint(const char* prefix, const char* fmt, ...)
{
    if (!fmt) return;

    deadops::log::Level lvl = deadops::log::Level::Info;
    char tag[24] = "core";
    if (prefix && prefix[0] == '[')
    {
        const char* end = strchr(prefix + 1, ']');
        if (end && (size_t)(end - prefix - 1) < sizeof(tag) - 1)
        {
            size_t n = (size_t)(end - prefix - 1);
            memcpy(tag, prefix + 1, n);
            tag[n] = '\0';
        }
        if (strstr(prefix, "WARN"))
            lvl = deadops::log::Level::Warn;
        else if (strstr(prefix, "ERROR") || strstr(prefix, "FAILED"))
            lvl = deadops::log::Level::Error;
    }

    va_list va;
    va_start(va, fmt);
    deadops::log::writev(lvl, tag, fmt, va);
    va_end(va);
}

bool isDebugLogEnabled() { return s_debugLogEnabled; }

void refreshDebugLogFlag() {
    // Full diagnostic output is the default: every Debug/Trace line reaches
    // log.txt, so silent failures and dead paths are visible on a normal boot.
    // Set debug=0 to drop back to errors/warnings/user feedback only.
    s_debugLogEnabled = config::boolean("general", "debug", true);
    deadops::log::setVerbose(s_debugLogEnabled);
}

void dbgPrint(const char* fmt, ...)
{
    va_list va;
    va_start(va, fmt);
    deadops::log::writev(deadops::log::Level::Debug, "core", fmt, va);
    va_end(va);
}

void errPrint(const char* fmt, ...)
{
    va_list va;
    va_start(va, fmt);
    deadops::log::writev(deadops::log::Level::Error, "core", fmt, va);
    va_end(va);
}

void infoPrint(const char* fmt, ...)
{
    va_list va;
    va_start(va, fmt);
    deadops::log::writev(deadops::log::Level::Info, "core", fmt, va);
    va_end(va);
}

void trimWhitespace(char* s)
{
    if (!s) return;
    char* start = s;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') ++start;
    if (start != s) memmove(s, start, strlen(start) + 1);
    char* e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) {
        --e; *e = '\0';
    }
}

bool readSmallTextFile(const char* path, char* out, size_t cap)
{
    if (!path || !out || cap < 2) return false;
    int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0) return false;
    size_t got = 0;
    while (got + 1 < cap) {
        ssize_t r = sceKernelRead(fd, out + got, cap - 1 - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    sceKernelClose(fd);
    out[got] = '\0';
    return got > 0;
}

bool readConfigValue(const char* path, const char* key, char* out, size_t cap)
{
    // strtok uses shared state. Only call this from module_start/init; do not
    // call it from the pad hook, render thread, or asset detour.
    char buf[1024];
    if (!readSmallTextFile(path, buf, sizeof(buf))) return false;
    char* line = strtok(buf, "\r\n");
    while (line) {
        char* eq = strchr(line, '=');
        if (eq) {
            char k[128];
            size_t klen = (size_t)(eq - line);
            if (klen >= sizeof(k)) klen = sizeof(k) - 1;
            memcpy(k, line, klen); k[klen] = '\0';
            trimWhitespace(k);
            if (!strcmp(k, key)) {
                char* v = eq + 1;
                trimWhitespace(v);
                strncpy(out, v, cap - 1);
                out[cap - 1] = '\0';
                return true;
            }
        }
        line = strtok(nullptr, "\r\n");
    }
    return false;
}

static bool isScriptAssetType(uint32_t type)
{
    return type == ASSET_SCRIPTPARSETREE_T6 || type == ASSET_SCRIPTPARSETREE_T7;
}

static bool sfoReadTitleId(char* out, size_t cap)
{
    const char* path = "/app0/sce_sys/param.sfo";
    int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0)
        return false;

    SceKernelStat st;
    if (sceKernelFstat(fd, &st) < 0 || st.st_size <= 0 || (uint64_t)st.st_size > (1 << 20)) {
        sceKernelClose(fd);
        return false;
    }

    size_t size = (size_t)st.st_size;
    uint8_t* buf = (uint8_t*)malloc(size + 1);
    if (!buf) {
        sceKernelClose(fd);
        return false;
    }

    size_t got = 0;
    while (got < size) {
        ssize_t r = sceKernelRead(fd, buf + got, size - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    sceKernelClose(fd);
    buf[got] = '\0';

    bool ok = false;
    if (got == size && size >= 0x14) {
        uint32_t magic = *(uint32_t*)buf;
        if (magic == 0x46535000u) {
            uint32_t keyTable = *(uint32_t*)(buf + 0x08);
            uint32_t dataTable = *(uint32_t*)(buf + 0x0C);
            uint32_t entries = *(uint32_t*)(buf + 0x10);

            if (keyTable < size && dataTable < size) {
                for (uint32_t i = 0; i < entries; ++i) {
                    size_t entryOff = 0x14 + i * 0x10;
                    if (entryOff + 0x10 > size) break;

                    uint16_t keyOffset = *(uint16_t*)(buf + entryOff);
                    uint32_t len = *(uint32_t*)(buf + entryOff + 4);
                    uint32_t dataOffset = *(uint32_t*)(buf + entryOff + 0x0C);

                    size_t keyOff = keyTable + keyOffset;
                    if (keyOff >= size) continue;
                    if (!memchr(buf + keyOff, 0, size - keyOff)) continue;
                    const char* key = (const char*)(buf + keyOff);

                    if (strcmp(key, "TITLE_ID") != 0) continue;

                    size_t dataOff = dataTable + dataOffset;
                    if (dataOff >= size || dataOff + len > size) break;

                    const char* data = (const char*)(buf + dataOff);
                    size_t n = len;
                    while (n > 0 && data[n - 1] == '\0') --n;

                    if (n > 0 && n < cap) {
                        memcpy(out, data, n);
                        out[n] = '\0';
                        ok = true;
                    }
                    break;
                }
            }
        }
    }

    free(buf);
    return ok;
}

static const gameInfo* gameById(game id)
{
    for (const gameInfo& e : gameTable) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

// Query the running main module's name (e.g. "codzm.elf" / "codmp.elf").
// T6 MP and ZM share the same engine and asset type, so the loaded module name
// is the only reliable discriminator between them.
struct ModuleInfoLite {
    size_t size;
    char name[256];
};
extern "C" int sceKernelGetModuleInfo(int moduleId, void* info);

static bool detectT6ModeByModule(game* outId)
{
    alignas(8) uint8_t buf[0x200] = {0};
    ModuleInfoLite* info = reinterpret_cast<ModuleInfoLite*>(buf);
    info->size = 352; // layout size used on this SDK; struct lives in the buffer
    if (sceKernelGetModuleInfo(0, buf) < 0)
        return false;

    const char* name = info->name;
    dbgPrint("[detect] main module name: '%s'", name);

    // For T6, eboot.bin IS the single-player game: it LoadExec's into
    // codzm.elf / codmp.elf only when launching ZM / MP. So a resident eboot
    // means SP; codzm/codmp mean ZM/MP.
    if (strstr(name, "codzm")) {
        if (outId) *outId = T6_ZM;
        return true;
    }
    if (strstr(name, "codmp")) {
        if (outId) *outId = T6_MP;
        return true;
    }
    if (!strncmp(name, "eboot", 5)) {
        if (outId) *outId = T6_SP;
        return true;
    }
    return false;
}

// Single authoritative detection source: the PS4 title ID reported by
// GoldHEN's proc_info (and, as a backup reader, param.sfo). Every supported
// title has a fixed CUSA code, so this is exact and cannot be confused with
// string markers that appear in multiple games. Markers remain ONLY as a
// last-resort fallback for unusual/uncatalogued regional SKUs.
//
// Known CUSA prefixes (add a regional variant here if one does not match):
//   T6/BO2 : CUSA0000x
//   T7/BO3 : CUSA019xx CUSA020xx CUSA021xx CUSA022xx CUSA026xx CUSA036xx
//            CUSA040xx CUSA047xx
//   T8/BO4 : CUSA111xx CUSA112xx
//   IW7    : CUSA047xx CUSA048xx
static const gameInfo* detectGameByTitleId(const char* titleId)
{
    if (!titleId || !titleId[0])
        return nullptr;

    // IW7 first — CUSA047 overlaps nothing else, but it was the historical
    // misdetect victim, so resolve it before any generic scan can run.
    if (!strncmp(titleId, "CUSA047", 7) || !strncmp(titleId, "CUSA048", 7))
        return gameById(IW7_ZM);

    // Black Ops 1 (PS4 2026 release). Without this, the generic 0x31 asset
    // scan falls through and misreports BO1 as T6_ZM.
    if (!strncmp(titleId, "CUSA57547", 9) || !strncmp(titleId, "CUSA58530", 9) ||
        !strncmp(titleId, "CUSA59244", 9)) {
        for (const gameInfo& e : gameTable) {
            if (e.id != T5_CP && e.id != T5_MP) continue;
            const uintptr_t a = rebaseAddress(e.detect);
            if (hasValidOffset(a) && safeStrStr(a, e.detectMarker))
                return &e;
        }
        return gameById(T5_CP);
    }

    // Black Ops 4
    if (!strncmp(titleId, "CUSA111", 7) || !strncmp(titleId, "CUSA112", 7))
        return gameById(T8);

    // Black Ops III
    static const char* t7Prefixes[] = {
        "CUSA019", "CUSA020", "CUSA021", "CUSA022",
        "CUSA026", "CUSA036", "CUSA040", "CUSA041"
    };
    for (const char* p : t7Prefixes)
        if (!strncmp(titleId, p, 7)) return gameById(T7);

    // Black Ops Cold War (CUSA15010).
    if (!strncmp(titleId, "CUSA150", 7))
        return gameById(T9);

    // Black Ops II
    if (!strncmp(titleId, "CUSA000", 7))
        return gameById(T6_ZM);

    return nullptr;
}

// Runtime resolution for titles with no static DB offset:
// locate a string literal, find the RIP-relative reference to it, then the
// first call after it, and walk back to that function's prologue.
static uintptr_t findLiteral(const char* str)
{
    if (!str || !*str) return 0;
    const size_t len = strlen(str);
    constexpr size_t kTotalCap = 256u * 1024u * 1024u;
    constexpr size_t kRegionCap = 64u * 1024u * 1024u;
    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    size_t total = 0;
    while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0)
    {
        uintptr_t s = (uintptr_t)info.start;
        uintptr_t e = (uintptr_t)info.end;
        if (e <= s) break;
        addr = (void*)e;
        if ((info.protection & 1) == 0) continue;
        size_t n = (size_t)(e - s);
        if (n > kRegionCap) n = kRegionCap;
        if (n > kTotalCap - total) n = kTotalCap - total;
        if (!n) break;
        total += n;
        const uint8_t* b = (const uint8_t*)s;
        for (size_t i = 0; i + len <= n; ++i)
        {
            if (b[i] == (uint8_t)str[0] && !memcmp(b + i, str, len))
                return s + i;
        }
        if (total >= kTotalCap) break;
    }
    return 0;
}

static uintptr_t resolveRipCall(uintptr_t insn)
{
    if (!hasValidOffset(insn) || readableEnd((uintptr_t)insn, 5) < (uintptr_t)insn + 5)
        return 0;
    uint8_t op = 0;
    if (gh_read(&op, insn, 1) != 0 || (op != 0xE8 && op != 0xE9)) return 0;
    int32_t rel = 0;
    if (gh_read(&rel, insn + 1, 4) != 0) return 0;
    const uintptr_t target = insn + 5 + (int64_t)rel;
    return hasValidOffset(target) ? target : 0;
}

static uintptr_t findFuncStart(uintptr_t addr, size_t maxBack = 0x1000)
{
    if (!hasValidOffset(addr)) return 0;
    uintptr_t floor = addr > maxBack ? addr - maxBack : 0;
    uintptr_t base = getBaseAddress();
    if (base && floor < base + 1) floor = base + 1;
    uintptr_t fallback = 0;
    for (uintptr_t a = addr; a >= floor; --a)
    {
        uint8_t b[5] = {};
        if (readableEnd((uintptr_t)a, 5) < (uintptr_t)a + 5 ||
            gh_read(b, (uint64_t)a, 5) != 0)
            break;
        if (b[0] == 0x55 && b[1] == 0x48 && b[2] == 0x89 && b[3] == 0xE5) return a;
        if (b[0] == 0x55 && b[1] == 0x48 && b[2] == 0x8B && b[3] == 0xEC) return a;
        if (!fallback && b[0] == 0x48 && b[1] == 0x83 && b[2] == 0xEC) fallback = a;
        if (a == floor) break;
    }
    return fallback;
}

static uintptr_t findCalleeAfterLiteral(const char* str, size_t window = 0x40)
{
    const uintptr_t lit = findLiteral(str);
    if (!lit) return 0;
    const uintptr_t base = getBaseAddress();
    const uintptr_t size = getModuleSize();
    if (!base || !size) return 0;
    constexpr uint64_t kCap = 128ULL * 1024 * 1024;
    const uintptr_t end = base + (size > kCap ? kCap : size);

    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0)
    {
        uintptr_t s = (uintptr_t)info.start;
        uintptr_t e = (uintptr_t)info.end;
        if (e <= s) break;
        addr = (void*)e;
        if (s < base) s = base;
        if (e > end) e = end;
        if (e <= s) continue;
        const uint8_t* b = (const uint8_t*)s;
        for (uintptr_t a = s; a + 7 <= e; ++a)
        {
            const size_t i = (size_t)(a - s);
            if ((b[i] == 0x48 || b[i] == 0x4C) &&
                (b[i + 1] == 0x8D || b[i + 1] == 0x8B) &&
                (b[i + 2] & 0xC7) == 0x05)
            {
                int32_t disp = 0;
                memcpy(&disp, b + i + 3, 4);
                if (a + 7 + (int64_t)disp != lit) continue;
                for (size_t k = 0; k < window; ++k)
                {
                    const uintptr_t target = resolveRipCall(a + k);
                    if (target) return target;
                }
                return 0;
            }
        }
    }
    return 0;
}

static uintptr_t resolveTailCallee(uintptr_t func, size_t maxLen = 0x400)
{
    if (!func) return 0;
    uintptr_t best = 0;
    int bestCount = 0;
    bool bestTail = false;
    for (size_t i = 0; i < maxLen;)
    {
        uint8_t op = 0;
        if (!hasValidOffset(func + i) ||
            readableEnd((uintptr_t)func + i, 5) < (uintptr_t)func + i + 5 ||
            gh_read(&op, (uint64_t)func + i, 1) != 0)
            break;
        if (op == 0xE8 || op == 0xE9)
        {
            const uintptr_t target = resolveRipCall(func + i);
            bool internal = target && findFuncStart(target) == findFuncStart(func);
            if (target && !internal)
            {
                uint8_t next = 0;
                bool tail = op == 0xE9 ||
                    (hasValidOffset(func + i + 5) &&
                     gh_read(&next, (uint64_t)func + i + 5, 1) == 0 && next == 0xC3);
                int count = 1;
                for (size_t j = i + 5; j < maxLen; j += 1)
                {
                    uint8_t o2 = 0;
                    if (gh_read(&o2, (uint64_t)func + j, 1) == 0 &&
                        (o2 == 0xE8 || o2 == 0xE9) && resolveRipCall(func + j) == target)
                        ++count;
                }
                if (count > bestCount || (count == bestCount && tail && !bestTail))
                {
                    best = target;
                    bestCount = count;
                    bestTail = tail;
                }
            }
            i += 5;
            continue;
        }
        ++i;
    }
    return best;
}

uintptr_t findDbFindXAssetHeader()
{
    // Hard budgets so module_start cannot stall on a huge/odd address space.
    constexpr size_t kTotalScanCap = 256u * 1024u * 1024u; // 256 MB across all regions
    constexpr size_t kRegionScanCap = 64u * 1024u * 1024u; // 64 MB in any one region
    constexpr size_t kMaxCandidatesPerRegion = 1u << 20;   // bound nested work/region

    SceKernelVirtualQueryInfo info;
    void* addr = nullptr;
    size_t totalScanned = 0;
    while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0)
    {
        uintptr_t s = (uintptr_t)info.start;
        uintptr_t e = (uintptr_t)info.end;
        if (e <= s) break;
        addr = (void*)e;
        // look in executable-ish readable regions
        if ((info.protection & 1) == 0) continue;
        if (e - s < 0x100) continue;
        if (totalScanned >= kTotalScanCap) break;

        size_t regionLen = (size_t)(e - s);
        if (regionLen > kRegionScanCap) regionLen = kRegionScanCap;
        size_t remaining = kTotalScanCap - totalScanned;
        size_t len = regionLen < remaining ? regionLen : remaining;
        totalScanned += len;

        uint8_t* base = (uint8_t*)s;
        size_t candidates = 0;
        for (size_t i = 0; i + 5 < len; i++)
        {
            // mov edi, imm32 => BF XX XX XX XX
            if (base[i] != 0xBF)
                continue;

            uint32_t imm = *(uint32_t*)(base + i + 1);
            if (!isScriptAssetType(imm))
                continue;
            // Only real candidates drive the nested j/k loops below; cap them
            // so a noisy region cannot burn unbounded time in nested work.
            if (++candidates > kMaxCandidatesPerRegion)
                break;

            // look for E8 call within next 64 bytes
            for (size_t j = i + 5; j < i + 5 + 64 && j + 5 <= len; j++)
            {
                if (base[j] == 0xE8)
                {
                    int32_t rel = *(int32_t*)(base + j + 1);
                    uintptr_t callTarget = (uintptr_t)(base + j + 5 + rel);
                    // look for 48 8B 40 10 within next 32 bytes after call
                    for (size_t k = j + 5; k < j + 5 + 32 && k + 3 < len; k++)
                    {
                        if (base[k] == 0x48 && base[k+1] == 0x8B && base[k+2] == 0x40 && base[k+3] == 0x10)
                        {
                            // A false-positive E8 in data would make detourAttach
                            // read 14 bytes from an unmapped/non-executable page.
                            SceKernelVirtualQueryInfo ti;
                            if (sceKernelVirtualQuery((void*)callTarget, 0, &ti, sizeof(ti)) < 0 ||
                                (ti.protection & 4) == 0 ||
                                readableEnd(callTarget, 14) == 0)
                            {
                                break;
                            }
                            g_scannedAssetType = (int)imm;
                            dbgPrint("[scan] found DB_FindXAssetHeader candidate @ 0x%llX (asset type 0x%X)",
                                (unsigned long long)callTarget, imm);
                            return callTarget;
                        }
                    }
                    break;
                }
            }
        }
    }
    // Newer titles have no static asset offset; resolve it at runtime from
    // the ui_scrollbar UI parser.
    const uintptr_t parser = findCalleeAfterLiteral("ui_scrollbar");
    if (parser) {
        const uintptr_t tail = resolveTailCallee(parser);
        const uintptr_t resolved = findFuncStart(tail ? tail : parser);
        if (resolved) {
            dbgPrint("[detect] DB function resolved at runtime: 0x%llX",
                     (unsigned long long)resolved);
            return resolved;
        }
    }
    return 0;
}

// Scan readable regions in [start, start+size) for a NUL-terminated needle.
// Bounded and safe (skips unreadable pages). Used for game-specific markers.
static bool safeStrStrMulti(uintptr_t start, size_t size, const char* needle)
{
    if (!needle || !needle[0] || !start || !size) return false;
    size_t nlen = strlen(needle);
    SceKernelVirtualQueryInfo info;
    uintptr_t cursor = start;
    uintptr_t end = start + size;
    size_t scanned = 0;

    while (cursor < end) {
        if (sceKernelVirtualQuery((void*)cursor, 0, &info, sizeof(info)) < 0) break;
        uintptr_t s = (uintptr_t)info.start;
        uintptr_t e = (uintptr_t)info.end;
        if (e <= s || !(info.protection & 1)) { cursor = (e > cursor) ? e : cursor + 0x1000; continue; }

        uintptr_t p = (cursor > s) ? cursor : s;
        uintptr_t segEnd = (e < end) ? e : end;
        for (; p + nlen <= segEnd; ++p) {
            if (*(const char*)p != needle[0]) continue;
            size_t j = 1;
            while (j < nlen && *(const char*)(p + j) == needle[j]) ++j;
            if (j == nlen) return true;
            if ((scanned += j) > 0x4000000) return false; // safety cap
        }
        cursor = e;
    }
    return false;
}

void detectAndNotifyGame()
{
    dbgPrint("[detect] DeadOps auto-detect v3 (SPT-aware)");

    char reportTitleId[32] = {0};
    char procName[64] = {0};

    // PRIMARY: ask GoldHEN directly for the running process title ID. This is
    // the single authoritative detection source — it works even when param.sfo
    // is unreadable (as with Infinite Warfare), and it cannot be confused with
    // string markers shared across games.
    if (!g_game) {
        struct proc_info pi;
        memset(&pi, 0, sizeof(pi));
        if (gh_proc_info(&pi) == 0 && pi.titleid[0]) {
            snprintf(reportTitleId, sizeof(reportTitleId), "%s", pi.titleid);
            snprintf(procName, sizeof(procName), "%s", pi.name);
            dbgPrint("[detect] proc_info TITLE_ID = %s NAME = %s", pi.titleid, pi.name);
            if (const gameInfo* detected = detectGameByTitleId(pi.titleid)) {
                // CUSA000* covers SP/ZM/MP. The process module name is the
                // authoritative mode discriminator (codsp/codzm/codmp).
                if (detected->id == T6_ZM && procName[0]) {
                    if (strstr(procName, "zm"))       detected = gameById(T6_ZM);
                    else if (strstr(procName, "mp"))  detected = gameById(T6_MP);
                    else if (strstr(procName, "sp"))  detected = gameById(T6_SP);
                }
                g_game = detected;
                dbgPrint("[detect] matched game by title ID: %s", g_game->label);
            } else {
                dbgPrint("[detect] proc_info TITLE_ID %s not in table", pi.titleid);
            }
        } else {
            dbgPrint("[detect] proc_info TITLE_ID unavailable");
        }
    }

    // BACKUP title source: param.sfo (same authoritative table, different
    // reader) for cases where proc_info is unavailable.
    if (!g_game) {
        char titleId[32] = {0};
        if (sfoReadTitleId(titleId, sizeof(titleId))) {
            snprintf(reportTitleId, sizeof(reportTitleId), "%s", titleId);
            dbgPrint("[detect] TITLE_ID (param.sfo) = %s", titleId);
            if (const gameInfo* detected = detectGameByTitleId(titleId)) {
                if (detected->id == T6_ZM) {
                    // No proc_info name here: fall back to the per-mode ELF
                    // string markers used by the T6 detection table.
                    for (const gameInfo& e : gameTable) {
                        if (e.id != T6_SP && e.id != T6_ZM && e.id != T6_MP) continue;
                        uintptr_t a = rebaseAddress(e.detect);
                        if (hasValidOffset(a) && safeStrStr(a, e.detectMarker)) {
                            detected = &e;
                            break;
                        }
                    }
                }
                g_game = detected;
                dbgPrint("[detect] matched game by title ID: %s", g_game->label);
            }
        } else {
            dbgPrint("[detect] param.sfo TITLE_ID unavailable");
        }
    }

    // EARLY IW7 check: the generic asset-type scan below can misreport 0x31
    // on IW and select T6, so identify IW by its loader byte signature first.
    if (!g_game) {
        uint64_t eb = getBaseAddress();
        uint64_t es = getModuleSize();
        if (eb && es && iw7::detect((uintptr_t)eb, (size_t)es)) {
            g_game = gameById(IW7_ZM);
            dbgPrint("[detect] matched IW7 by loader marker (early)");
        }
    }

    // Try pattern scan first (most reliable for 1.11)
    uintptr_t dbAddr = findDbFindXAssetHeader();
    g_scannedDbAddr = dbAddr;

    if (!g_game)
    {
        // The scanned asset type is the most reliable discriminator:
        //   0x31 = SCRIPT_PARSETREE in BO2 (T6)
        //   0x36 = SCRIPT_PARSETREE in BO3 (T7)
        if (g_scannedAssetType == ASSET_SCRIPTPARSETREE_T6) {
            // T6 MP/ZM/SP share the same engine + asset type, so use the
            // running module name (codzm.elf / codmp.elf / eboot.bin) to pick
            // the correct mode. Fall back to ZM if the query fails.
            game t6Mode = T6_ZM;
            if (detectT6ModeByModule(&t6Mode)) {
                g_game = gameById(t6Mode);
                dbgPrint("[detect] matched T6 mode '%s' by module name", g_game ? g_game->label : "?");
            } else {
                g_game = gameById(T6_ZM);
                dbgPrint("[detect] matched T6 by asset type 0x31 (module unknown, default ZM)");
            }
        } else if (g_scannedAssetType == ASSET_SCRIPTPARSETREE_T7) {
            g_game = gameById(T7);
            dbgPrint("[detect] matched T7 by asset type 0x36");
        }

        // String markers as secondary signals (scan the RX code segment).
        if (!g_game) {
            uint64_t base = getBaseAddress();
            uint64_t modSize = getModuleSize();
            if (base && modSize) {
                // IW7 FIRST: "startmultiplayergame" and other generic CoD
                // strings can appear in IW too. If IW is checked after the
                // BO2 markers it gets misdetected as T6 and BO2 hooks crash it.
                if (!g_game) {
                    if (iw7::detect((uintptr_t)base, (size_t)modSize)) {
                        g_game = gameById(IW7_ZM);
                        dbgPrint("[detect] matched IW7 by loader/script-zone marker");
                    } else {
                        dbgPrint("[detect] IW7 marker not found");
                    }
                }

                // BO2 marker: "EXE_COD_MULTIPLAYER" is a distinct dvar string in
                // both BO2 ZM and MP (verified at ELF VA 0x953C2A / 0x95716A).
                if (!g_game) {
                    const char* bo2Markers[] = { "EXE_COD_MULTIPLAYER", "startmultiplayergame" };
                    for (const char* m : bo2Markers) {
                        if (safeStrStrMulti((uintptr_t)base, (size_t)modSize, m)) {
                            g_game = gameById(T6_ZM);
                            dbgPrint("[detect] matched T6 by BO2 marker '%s'", m);
                            break;
                        }
                    }
                }

                // BO4 marker (distinct strings).
                if (!g_game) {
                    const char* bo4Markers[] = { "Black Ops 4", "blackops4", "T8-GSC" };
                    for (const char* m : bo4Markers) {
                        if (safeStrStrMulti((uintptr_t)base, (size_t)modSize, m)) {
                            g_game = gameById(T8);
                            dbgPrint("[detect] matched T8 by BO4 marker '%s'", m);
                            break;
                        }
                    }
                }
            }
            // BO3 marker.
            if (!g_game) {
                bool sptFound = (base && modSize) && t7_spt::detect((uintptr_t)base, (size_t)modSize);
                dbgPrint("[detect] SPT marker %s", sptFound ? "FOUND" : "not found");
                if (sptFound) {
                    g_game = gameById(T7);
                    dbgPrint("[detect] matched T7 by BO3 string marker");
                }
            }

        }
        // NOTE: module size is NOT a reliable discriminator (T6 can be 63 MB
        // with extra sections), so we deliberately do not use it here.
    }

    if (!g_game)
    {
        for (const gameInfo& entry : gameTable)
        {
            const uintptr_t address = rebaseAddress(entry.detect);
            if (!hasValidOffset(address))
                continue;
            // T5/T6 use "ui_multiplayer"; the generic legacy games expose the
            // mode flag through one of these markers at their detect address.
            static const char* markers[] = {
                "ui_multiplayer", "Multiplayer", "multiProgress", "multiplayer"
            };
            for (const char* marker : markers)
            {
                if (safeStrStr(address, marker))
                {
                    g_game = &entry;
                    break;
                }
            }
            if (g_game)
                break;
        }
    }

    if (!g_game)
    {
        // NEVER default to a specific game. Patching BO2/BO3 offsets into an
        // unknown process is what caused the Infinite Warfare crash. Leave
        // g_game null: detectAndNotifyGame() returns early and main.cpp skips
        // every game-specific injector/hook.
        dbgPrint("[detect] no game matched - refusing to install any hooks");
    }

    deadops::log::setContext(g_game ? g_game->label : "unsupported",
        reportTitleId[0] ? reportTitleId : "unknown",
        getBaseAddress(), getModuleSize(), "/data/DeadOps/DeadOps.sprx");

    if (!g_game)
    {
        dbgPrint("Unsupported title detected!");
        return;
    }

    infoPrint("Detected game: %s", g_game->label);
    if (dbAddr)
    {
        dbgPrint("[Offset Values] DB_FindXAssetHeader (scanned) = 0x%llX", (unsigned long long)dbAddr);
    }
    else
    {
        dbgPrint("[Offset Values] DB_FindXAssetHeader (table) = 0x%p",
            (void*)rebaseAddress(g_game->DB_FindXAssetHeader));
    }
}
