#include "sprx_compat.hpp"
#include "../app/thread_util.hpp"

#include "../app/headers.hpp"
#include "../app/utilities.hpp"
#include "../app/scan.hpp"
#include "../config/config.hpp"

#include <array>
#include <atomic>

// PS4 mmap/mprotect constants. The SDK normally supplies these; the fallbacks
// keep this translation unit self-contained on toolchains that only expose the
// raw flags (detour.cpp and iw7_spt.cpp already use the same numeric values).
#ifndef PROT_READ
#define PROT_READ 0x1
#endif
#ifndef PROT_WRITE
#define PROT_WRITE 0x2
#endif
#ifndef MAP_PRIVATE
#define MAP_PRIVATE 0x2
#endif
#ifndef MAP_NO_OVERWRITE
#define MAP_NO_OVERWRITE 0x0080
#endif
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS 0x1000
#endif
#ifndef MAP_FIXED
#define MAP_FIXED 0x10
#endif

namespace sprx_compat
{
namespace
{

constexpr size_t kSlotCount = 40;
constexpr uint32_t kSlotBaseId = 999;
constexpr int kMaxIdx = 256;
constexpr int kNcsMaxHits = 16;

using ConstructMsg_t = void (*)(int64_t, int64_t, int64_t, int64_t,
                                const char*, void*, int);
using ConstructMsg_IW7_t = void (*)(int64_t, int64_t, int64_t,
                                    const char*, void*, int);
using HECmd_SetText_t = void (*)(int64_t, int64_t);
using SV_SetConfigString_t = void (*)(uint32_t, const char*);

enum he_type_t : int {
    HE_TYPE_FREE,
    HE_TYPE_TEXT,
    HE_TYPE_VALUE,
    HE_TYPE_PLAYERNAME,
    HE_TYPE_MATERIAL,
    HE_TYPE_TIMER_DOWN,
    HE_TYPE_TIMER_UP,
    HE_TYPE_TIMER_STATIC,
    HE_TYPE_TENTHS_TIMER_DOWN,
    HE_TYPE_TENTHS_TIMER_UP,
    HE_TYPE_TENTHS_TIMER_STATIC,
    HE_TYPE_CLOCK_DOWN,
    HE_TYPE_CLOCK_UP,
    HE_TYPE_WAYPOINT,
    HE_TYPE_COUNT
};

// Hudelem layouts mirrored from the SPRX definitions. Only `type` and `text`
// are read by the clear hook.
struct IW6_MP_hudelem_s { he_type_t type; char pad[0x80]; int text; char _pad[0x30]; };
struct S1_MP_hudelem_s  { char pad[0x1C]; he_type_t type; char _pad[0x64]; int text; char __pad[0x34]; };
struct H1_MP_hudelem_s  { char pad[0x1C]; he_type_t type; char _pad[0x64]; int text; char __pad[0x48]; };
struct S2_MP_hudelem_s  { uint8_t _pad0[0x1C]; he_type_t type; uint8_t _pad1[0x74]; int text; uint8_t _pad2[0x38]; };

struct scr_entref_t {
    unsigned short entnum;
    unsigned short classnum;
};

struct custom_text_slot {
    unsigned int id;
    char value[2048];
    bool active;
};

struct NcsLoc {
    int entry;
    int arrOff;
    int countOff;
    uintptr_t table;
    int stride;
    uintptr_t head;
    uintptr_t inner;
};

struct TextPatchVals {
    uintptr_t hudElemBase = 0;
    uintptr_t scriptSystem = 0;
    uintptr_t ncsStringTable = 0;
    uintptr_t setText = 0;
    int hudElemStride = 0;
    int constructVtSlot = 0;
    int ncsArrayOffset = 0;
    bool iw7Abi = false;
};

struct OverflowVals {
    uint16_t count = 0;
    uint16_t start = 0;
    uint16_t end = 0;
};

std::array<custom_text_slot, kSlotCount> g_slots = [] {
    std::array<custom_text_slot, kSlotCount> a{};
    for (size_t i = 0; i < kSlotCount; ++i) {
        a[i].id = kSlotBaseId + (unsigned int)i;
        a[i].value[0] = 0;
        a[i].active = false;
    }
    return a;
}();

std::array<int, kMaxIdx> g_idxToSlot = [] {
    std::array<int, kMaxIdx> a{};
    for (int& v : a) v = -1;
    return a;
}();

int g_nextSlot = 0;
char g_emptyStr[1] = { 0 };

NcsLoc g_ncsLoc = { -1, 0, 0, 0, 0, 0, 0 };
uintptr_t g_ncsArr = 0;
uintptr_t* g_myArr = nullptr;
int g_ncsNewCount = 0;
int g_ncsBase = 0;

TextPatchVals g_tp;
OverflowVals g_ov;
void* g_hudelems = nullptr;
SV_SetConfigString_t g_setConfigString = nullptr;
uintptr_t g_clearSlot = 0;
uint64_t g_clearOriginal = 0;
bool g_clearPatched = false;

uintptr_t g_base = 0;
std::atomic<bool> g_initialized{ false };
std::atomic<bool> g_stop{ false };
std::atomic<bool> g_threadRunning{ false };
ScePthread g_ncsThread{};

// ---------------------------------------------------------------------------
// Memory helpers. DeadOps exposes quickPtr/readableEnd/hasValidOffset, which
// are the equivalents of the SPRX QuickPtr/ReadableEnd/SafePtr trio.
// ---------------------------------------------------------------------------

static bool safePtr(uintptr_t p, size_t len)
{
    if (!quickPtr(p))
        return false;
    if (len && p + len < p)
        return false;
    uintptr_t end = readableEnd(p, len ? len : 1);
    return end != 0 && (len == 0 || p + len <= end);
}

template <typename T>
static void patchValue(uintptr_t addr, T value)
{
    if (!safePtr(addr, sizeof(value)))
        return;
    sceKernelMprotect((const void*)addr, sizeof(value), PROT_READ | PROT_WRITE | PROT_EXEC);
    *(volatile T*)addr = value;
}

static uintptr_t resolveRip(uintptr_t insn, int dispOffset, int insnLen)
{
    if (!insn || dispOffset < 0 || insnLen <= 0)
        return 0;
    if (!safePtr(insn, (size_t)dispOffset + 4))
        return 0;

    int32_t disp = 0;
    memcpy(&disp, (const void*)(insn + dispOffset), sizeof(disp));

    uintptr_t target = insn + (uintptr_t)insnLen + (uintptr_t)(intptr_t)disp;
    if (!quickPtr(target))
        return 0;
    return target;
}

static bool isModernTextGame()
{
    if (!g_game)
        return false;
    switch (g_game->id) {
    case IW7_ZM:
    case T8:
    case T9:
    case IW8:
    case IW9_MP:
    case JUP_MP:
    case T10_MP:
        return true;
    default:
        return false;
    }
}

// ini values are absolute addresses; unset keys fall back to the verified RVA.
static uintptr_t addressFromConfig(const char* key, uint64_t defaultRva)
{
    uint64_t v = config::hex("sprx", key, 0);
    if (v && hasValidOffset(v))
        return (uintptr_t)v;
    if (defaultRva && g_base) {
        uintptr_t a = g_base + (uintptr_t)defaultRva;
        if (hasValidOffset(a))
            return a;
    }
    return 0;
}

static int SlotForIdx(uint32_t idx)
{
    if (idx >= kMaxIdx)
        return 0;
    if (g_idxToSlot[idx] >= 0)
        return g_idxToSlot[idx];

    int slot = g_nextSlot % (int)kSlotCount;
    ++g_nextSlot;
    g_idxToSlot[idx] = slot;
    return slot;
}

static void resetSlots()
{
    for (auto& s : g_slots) {
        s.value[0] = 0;
        s.active = false;
    }
    for (int& v : g_idxToSlot) v = -1;
    g_nextSlot = 0;
}

// ---------------------------------------------------------------------------
// ResolveTextPatch - recovers hudelem stride, ConstructMsg vtable slot and
// script-system pointer from the HECmd_SetText machine code.
// ---------------------------------------------------------------------------

static void resolveTextPatchImpl(uintptr_t setText)
{
    if (!setText || !hasValidOffset(setText) || !safePtr(setText, 8))
        return;

    size_t limit = 0x308;
    while (limit > 16 && !safePtr(setText, limit))
        limit -= 8;
    if (limit <= 16)
        return;

    const int end = (int)limit - 8;
    unsigned char* p = (unsigned char*)setText;

    int stride = 0;
    int mult = 1;
    bool gotMult = false;
    int lastLea = -1;

    const int strideEnd = end < 0x100 ? end : 0x100;
    for (int i = 0; i < strideEnd && !stride; ) {
        unsigned char* q = p + i;
        bool rexw = q[0] >= 0x48 && q[0] <= 0x4F;

        if (rexw && q[1] == 0x8D && (q[2] & 0xC7) == 0x05) {
            lastLea = i;
            i += 7;
            continue;
        }
        if (rexw && q[1] == 0x69 && (q[2] & 0xC0) == 0xC0) { stride = *(int*)(q + 3); break; }
        if (rexw && q[1] == 0x6B && (q[2] & 0xC0) == 0xC0) { stride = (signed char)q[3]; break; }
        if (rexw && q[1] == 0x8D && (q[2] & 0xC7) == 0x04 &&
            (q[3] & 7) != 4 && ((q[3] >> 3) & 7) != 4 &&
            (q[3] & 7) == ((q[3] >> 3) & 7)) {
            mult *= 1 + (1 << (q[3] >> 6));
            gotMult = true;
            i += 4;
            continue;
        }
        if (rexw && q[1] == 0xC1 && ((q[2] >> 3) & 7) == 4) {
            mult *= 1 << q[3];
            gotMult = true;
            i += 4;
            continue;
        }
        if (rexw && (q[1] == 0x01 || q[1] == 0x03) && gotMult) { stride = mult; break; }
        ++i;
    }

    uintptr_t hudBase = 0;
    if (lastLea >= 0 && lastLea + 7 <= end)
        hudBase = setText + (uintptr_t)lastLea + 7 + (uintptr_t)(intptr_t)*(int*)(p + lastLea + 3);
    if (hudBase && !safePtr(hudBase, 8))
        hudBase = 0;

    int lea = -1;
    for (int i = 0; i < end; ++i) {
        unsigned char* q = p + i;
        if (q[0] < 0x40 || q[0] > 0x4F) continue;
        if (q[1] != 0x8D) continue;
        if ((q[2] & 0xC7) != 0x05) continue;

        uintptr_t t = setText + (uintptr_t)i + 7 + (uintptr_t)(intptr_t)*(int*)(q + 3);
        if (!safePtr(t, 16)) continue;
        if (strncmp((const char*)t, "Hud Elem String", 15) != 0) continue;
        lea = i + 7;
        break;
    }

    int slot = -1;
    if (lea >= 0) {
        int slotEnd = lea + 0x40;
        if (slotEnd > end) slotEnd = end;
        for (int i = lea; i < slotEnd; ++i) {
            unsigned char* q = p + i;
            if (q[0] >= 0x40 && q[0] <= 0x4F) ++q;
            if (q[0] != 0xFF) continue;
            unsigned char m = q[1];
            if (((m >> 3) & 7) != 2) continue;
            if ((m & 7) == 4) continue;
            if ((m & 0xC0) == 0x00) { slot = 0; break; }
            if ((m & 0xC0) == 0x40) { slot = (signed char)q[2]; break; }
            if ((m & 0xC0) == 0x80) { slot = *(int*)(q + 2); break; }
        }
    }

    uintptr_t ss = 0;
    if (lea >= 0) {
        int leaOff = lea - 7;
        int ssEnd = leaOff + 0x40;
        if (ssEnd > end) ssEnd = end;
        int bestDist = 0x7FFFFFFF;
        for (int i = 0; i < ssEnd; ++i) {
            if (i >= leaOff && i < leaOff + 7) continue;
            if (lastLea >= 0 && i == lastLea) continue;

            unsigned char* q = p + i;
            if (q[0] != 0x48 && q[0] != 0x4C) continue;
            if (q[1] != 0x8B && q[1] != 0x8D) continue;
            if ((q[2] & 0xC7) != 0x05) continue;

            uintptr_t t = setText + (uintptr_t)i + 7 + (uintptr_t)(intptr_t)*(int*)(q + 3);
            if (t & 7) continue;
            if (!safePtr(t, 8)) continue;
            if (hudBase) {
                uintptr_t d = t > hudBase ? t - hudBase : hudBase - t;
                if (d > 0x2000000) continue;
            }
            int dist = i > leaOff ? i - leaOff : leaOff - i;
            if (dist < bestDist) { bestDist = dist; ss = t; }
        }
    }

    if (stride >= 128 && stride <= 512)
        g_tp.hudElemStride = stride;
    if (slot >= 8 && slot <= 256 && !(slot & 7))
        g_tp.constructVtSlot = slot;
    if (hudBase && !hasValidOffset(g_tp.hudElemBase))
        g_tp.hudElemBase = hudBase;
    if (ss && !hasValidOffset(g_tp.scriptSystem))
        g_tp.scriptSystem = ss;

    DO_DBG("sprx", "ResolveTextPatch stride=%d vtSlot=%d hud=0x%llX ss=0x%llX",
        g_tp.hudElemStride, g_tp.constructVtSlot,
        (unsigned long long)g_tp.hudElemBase,
        (unsigned long long)g_tp.scriptSystem);
}

// ---------------------------------------------------------------------------
// DB_ZoneAlloc - carve aligned memory close enough to `base` for the game's
// short relocations. Port of the SPRX allocator.
// ---------------------------------------------------------------------------


// ---------------------------------------------------------------------------
// NCS netconst-string injection.
// ---------------------------------------------------------------------------

static int NcsScore(uintptr_t arr, int count)
{
    int hits = 0;
    int n = count < 16 ? count : 16;
    for (int i = 0; i < n; ++i) {
        const char* s = (const char*)*(uintptr_t*)(arr + 8 * i);
        if (!safePtr((uintptr_t)s, 64))
            continue;

        bool slash = false, lower = false, upper = false;
        for (int j = 0; j < 64 && s[j]; ++j) {
            if (s[j] == '/') slash = true;
            else if (s[j] >= 'a' && s[j] <= 'z') lower = true;
            else if (s[j] >= 'A' && s[j] <= 'Z') upper = true;
        }
        if (slash && upper && !lower)
            ++hits;
    }
    return hits;
}

static bool NcsProbe(uintptr_t table, int tableStride, int maxEntries, NcsLoc* out)
{
    NcsLoc found[kNcsMaxHits];
    int foundCount[kNcsMaxHits];
    int n = 0;

    for (int e = 0; e < maxEntries && n < kNcsMaxHits; ++e) {
        uintptr_t entry = table + (uintptr_t)tableStride * e;
        if (!safePtr(entry, 24)) continue;

        uintptr_t head = *(uintptr_t*)entry;
        if (!safePtr(head, 24)) continue;

        uintptr_t inner = *(uintptr_t*)head;
        if (!safePtr(inner, 64)) continue;

        for (int arrOff = 8; arrOff <= 56 && n < kNcsMaxHits; arrOff += 8) {
            uintptr_t arr = *(uintptr_t*)(inner + arrOff);
            if (!safePtr(arr, 64)) continue;

            int ok = 0;
            for (int i = 0; i < 8; ++i) {
                uintptr_t s = *(uintptr_t*)(arr + 8 * i);
                if (!safePtr(s, 1)) continue;
                if (*(char*)s) ++ok;
            }
            if (ok < 8) continue;

            for (int cOff = 8; cOff <= 40; cOff += 4) {
                if (cOff >= arrOff && cOff < arrOff + 8) continue;
                int count = *(int*)(inner + cOff);
                if (count <= 8 || count > 100000) continue;
                if (!safePtr(arr, 8 * (size_t)count)) continue;
                uintptr_t last = *(uintptr_t*)(arr + 8 * (count - 1));
                if (!safePtr(last, 1)) continue;

                found[n].entry = e;
                found[n].arrOff = arrOff;
                found[n].countOff = cOff;
                found[n].table = table;
                found[n].stride = tableStride;
                found[n].head = head;
                found[n].inner = inner;
                foundCount[n] = count;
                ++n;
                break;
            }
        }
    }

    if (!n)
        return false;

    int pick = 0;
    int bestScore = -1;
    for (int i = 0; i < n; ++i) {
        uintptr_t arr = *(uintptr_t*)(found[i].inner + found[i].arrOff);
        int score = NcsScore(arr, foundCount[i]);
        if (score > bestScore ||
            (score == bestScore && foundCount[i] > foundCount[pick])) {
            bestScore = score;
            pick = i;
        }
    }
    *out = found[pick];
    return true;
}

static int FindNcsCandidates(uintptr_t* out, int max)
{
    if (!g_base)
        return 0;
    size_t scanSize = (size_t)getModuleSize();
    if (!scanSize)
        return 0;

    const uint8_t* b = (const uint8_t*)g_base;
    int n = 0;

    for (size_t i = 0; i + 40 <= scanSize && n < max; ++i) {
        if ((i & 0xFFF) == 0 ||
            ((i + 40) & ~(size_t)0xFFF) != (i & ~(size_t)0xFFF)) {
            if (!safePtr(g_base + i, 40)) {
                size_t next = (i & ~(size_t)0xFFF) + 0x1000;
                if (next <= i) break;
                i = next - 1;
                continue;
            }
        }

        if (b[i] != 0x48 && b[i] != 0x4C) continue;
        if (b[i + 1] != 0x8D) continue;
        if ((b[i + 2] & 0xC7) != 0x05) continue;

        bool mul3 = false;
        for (size_t j = i + 7; j + 4 <= i + 7 + 32; ++j) {
            if ((b[j] == 0x48 || b[j] == 0x4C || b[j] == 0x4A || b[j] == 0x4E) &&
                b[j + 1] == 0x8D &&
                (b[j + 2] & 0xC0) == 0x00 && (b[j + 2] & 0x07) == 0x04) {
                uint8_t sib = b[j + 3];
                if (((sib >> 6) & 3) == 1 && ((sib >> 3) & 7) == (sib & 7)) {
                    mul3 = true;
                    continue;
                }
            }

            if (mul3 &&
                (b[j] == 0x48 || b[j] == 0x4C || b[j] == 0x4A || b[j] == 0x4E) &&
                b[j + 1] == 0x8B &&
                (b[j + 2] & 0xC0) == 0x00 && (b[j + 2] & 0x07) == 0x04 &&
                ((b[j + 3] >> 6) & 3) == 3) {
                uintptr_t t = resolveRip(g_base + i, 3, 7) & ~(uintptr_t)7;
                if (t && safePtr(t, 24)) {
                    bool dup = false;
                    for (int k = 0; k < n; ++k)
                        if (out[k] == t) { dup = true; break; }
                    if (!dup) out[n++] = t;
                }
                break;
            }
        }
    }

    for (int i = 0; i < n - 1; ++i)
        for (int j = i + 1; j < n; ++j)
            if (out[j] < out[i]) {
                uintptr_t t = out[i];
                out[i] = out[j];
                out[j] = t;
            }
    return n;
}

static bool NcsInject_Install()
{
    uintptr_t inner = g_ncsLoc.inner;
    uintptr_t head = g_ncsLoc.head;
    uintptr_t entry = g_ncsLoc.table + (uintptr_t)g_ncsLoc.stride * g_ncsLoc.entry;

    if (!safePtr(inner, 64) || !safePtr(head, 24))
        return false;
    if (g_tp.iw7Abi && !safePtr(entry, 24))
        return false;

    uintptr_t oldArr = *(uintptr_t*)(inner + g_ncsLoc.arrOff);
    int count = *(int*)(inner + g_ncsLoc.countOff);
    if (count <= 0 || count > 100000)
        return false;
    if (!safePtr(oldArr, 8 * (size_t)count))
        return false;

    g_ncsBase = g_tp.iw7Abi ? 0 : *(uint16_t*)(head + 16);

    resetSlots();
    if (g_tp.iw7Abi) {
        unsigned int slot = 0;
        for (auto& s : g_slots)
            s.id = (unsigned int)count + slot++;
    } else {
        for (size_t i = 0; i < kSlotCount; ++i)
            g_slots[i].id = kSlotBaseId + (unsigned int)i;
    }

    unsigned int maxId = 0;
    for (auto& s : g_slots)
        if (s.id > maxId) maxId = s.id;

    int newCount = (int)(maxId - (unsigned int)g_ncsBase) + 1;
    if (newCount < count) newCount = count;

    uintptr_t* arr = (uintptr_t*)malloc(sizeof(uintptr_t) * (size_t)newCount);
    if (!arr)
        return false;
    for (int i = 0; i < newCount; ++i)
        arr[i] = (uintptr_t)g_emptyStr;
    memcpy(arr, (void*)oldArr, sizeof(uintptr_t) * (size_t)count);

    int mapped = 0;
    for (auto& s : g_slots) {
        int idx = (int)s.id - g_ncsBase;
        if (idx >= 0 && idx < newCount) {
            arr[idx] = (uintptr_t)s.value;
            ++mapped;
        }
    }

    // The game has dropped the old array by the time we are asked to reinstall.
    if (g_myArr && g_myArr != arr)
        free(g_myArr);
    g_myArr = arr;

    *(uintptr_t*)(inner + g_ncsLoc.arrOff) = (uintptr_t)arr;
    *(int*)(inner + g_ncsLoc.countOff) = newCount;
    if (g_tp.iw7Abi && safePtr(entry, 12))
        *(uint32_t*)(entry + 8) = (uint32_t)newCount;

    g_ncsArr = (uintptr_t)arr;
    g_ncsNewCount = newCount;
    g_tp.ncsArrayOffset = g_ncsLoc.arrOff;

    DO_INFO("sprx", "[NCS] arr=0x%llX src=0x%llX inner=0x%llX count %d -> %d base=%d mapped=%d",
        (unsigned long long)g_ncsArr, (unsigned long long)oldArr,
        (unsigned long long)inner, count, newCount, g_ncsBase, mapped);
    return true;
}

// ---------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------

declareDetour(HECmd_SetText)
HECmd_SetText_t HECmd_SetText_s = nullptr;

void HECmd_SetText_h(int64_t scrContext, int64_t entref)
{
    char string[1024];
    bool ours = false;
    uint32_t idx = 0;
    string[0] = 0;

    if (!HECmd_SetText_s) {
        return;
    }
    if (!hasValidOffset(g_tp.scriptSystem) || !safePtr(g_tp.scriptSystem, 8)) {
        HECmd_SetText_s(scrContext, entref);
        return;
    }

    int64_t scriptObj = *(int64_t*)g_tp.scriptSystem;
    if (!safePtr((uintptr_t)scriptObj, 8)) {
        HECmd_SetText_s(scrContext, entref);
        return;
    }

    int64_t vt = *(int64_t*)scriptObj;
    size_t vtNeed = (size_t)g_tp.constructVtSlot + 8;
    if (g_tp.constructVtSlot < 8 || g_tp.constructVtSlot > 256 ||
        !safePtr((uintptr_t)vt, vtNeed)) {
        HECmd_SetText_s(scrContext, entref);
        return;
    }

    uintptr_t fn = *(uintptr_t*)(vt + g_tp.constructVtSlot);
    if (!safePtr(fn, 1)) {
        HECmd_SetText_s(scrContext, entref);
        return;
    }

    if (g_tp.iw7Abi) {
        int a1 = (int)scrContext;
        ((ConstructMsg_IW7_t)fn)(scriptObj, 0, 0, "Hud Elem String", string, 1024);
        ours = (a1 & 0xFFFF0000) == 0x10000;
        idx = (uint16_t)a1;
    } else {
        ((ConstructMsg_t)fn)(scriptObj, scrContext, 0, 0, "Hud Elem String", string, 1024);
        ours = (entref & 0xFF00000000LL) == 0x100000000LL;
        idx = (uint32_t)entref;
    }

    if (g_ncsArr && string[0] && ours && idx < kMaxIdx) {
        if (!hasValidOffset(g_tp.hudElemBase) ||
            g_tp.hudElemStride < 128 || g_tp.hudElemStride > 512) {
            HECmd_SetText_s(scrContext, entref);
            return;
        }
        uintptr_t hud = g_tp.hudElemBase +
                        (uintptr_t)g_tp.hudElemStride * idx;
        if (!safePtr(hud, 152)) {
            HECmd_SetText_s(scrContext, entref);
            return;
        }

        auto& s = g_slots[SlotForIdx(idx)];
        strncpy(s.value, string, sizeof(s.value) - 1);
        s.value[sizeof(s.value) - 1] = 0;
        s.active = true;

        HECmd_SetText_s(scrContext, entref);
        *(volatile uint32_t*)(hud + 148) = s.id + 1;
        return;
    }

    HECmd_SetText_s(scrContext, entref);
}

static void* HECmd_GetHudElem(scr_entref_t entref)
{
    if (entref.classnum != 1 || !g_hudelems || !g_game || entref.entnum >= kMaxIdx)
        return nullptr;

    size_t stride = 0;
    size_t objectSize = 0;
    switch (g_game->id) {
    case IW6_MP: stride = sizeof(IW6_MP_hudelem_s); objectSize = sizeof(IW6_MP_hudelem_s); break;
    case S1_MP:  stride = sizeof(S1_MP_hudelem_s);  objectSize = sizeof(S1_MP_hudelem_s);  break;
    case H1_MP:  stride = sizeof(H1_MP_hudelem_s);  objectSize = sizeof(H1_MP_hudelem_s);  break;
    case S2_MP:  stride = sizeof(S2_MP_hudelem_s);  objectSize = sizeof(S2_MP_hudelem_s);  break;
    default: return nullptr;
    }

    uint8_t* hud = (uint8_t*)g_hudelems + stride * (size_t)entref.entnum;
    if (!safePtr((uintptr_t)hud, objectSize)) return nullptr;
    return hud;
}

void HECmd_ClearAllTextAfterHudElem_h(scr_entref_t entref)
{
    void* hudPtr = HECmd_GetHudElem(entref);
    if (!hudPtr || !g_setConfigString)
        return;

    he_type_t type = (he_type_t)-1;
    int text = -1;

    switch (g_game->id) {
    case IW6_MP: {
        auto h = (IW6_MP_hudelem_s*)hudPtr;
        type = h->type; text = h->text;
        break;
    }
    case S1_MP: {
        auto h = (S1_MP_hudelem_s*)hudPtr;
        type = h->type; text = h->text;
        break;
    }
    case H1_MP: {
        auto h = (H1_MP_hudelem_s*)hudPtr;
        type = h->type; text = h->text;
        break;
    }
    case S2_MP: {
        auto h = (S2_MP_hudelem_s*)hudPtr;
        type = h->type; text = h->text;
        break;
    }
    default:
        return;
    }

    if (type == HE_TYPE_TEXT && text + 1 < g_ov.count) {
        int first = text + g_ov.start;
        for (int i = first; i < g_ov.end; ++i)
            g_setConfigString((uint32_t)i, "");
    }
}

// ---------------------------------------------------------------------------
// NCS injector thread
// ---------------------------------------------------------------------------

static void* ncsThread(void*)
{
    const int tableStride = g_tp.iw7Abi ? 16 : 24;
    const int maxEntries = g_tp.iw7Abi ? 23 : 96;

    uintptr_t cands[16];
    int nCand = 0;
    if (g_tp.iw7Abi && g_tp.ncsStringTable) {
        cands[nCand++] = g_tp.ncsStringTable;
    } else {
        nCand = FindNcsCandidates(cands, 16);
    }
    DO_INFO("sprx", "[NCS] thread start candidates=%d iw7Abi=%d", nCand, g_tp.iw7Abi);
    if (!nCand)
        return nullptr;

    while (!g_stop.load(std::memory_order_acquire)) {
        sceKernelUsleep(2 * 1000 * 1000);
        if (g_stop.load(std::memory_order_acquire))
            break;

        if (g_tp.iw7Abi && g_ncsLoc.entry >= 0) {
            uintptr_t e = g_ncsLoc.table + (uintptr_t)g_ncsLoc.stride * g_ncsLoc.entry;
            if (!safePtr(e, 24) || *(uintptr_t*)e != g_ncsLoc.head ||
                !safePtr(g_ncsLoc.head, 24) || *(uintptr_t*)g_ncsLoc.head != g_ncsLoc.inner ||
                !safePtr(g_ncsLoc.inner, 64)) {
                DO_DBG("sprx", "[NCS] location stale, re-probing");
                g_ncsLoc.entry = -1;
                g_ncsArr = 0;
                g_ncsNewCount = 0;
            }
        }

        if (g_ncsLoc.entry < 0) {
            if (g_tp.iw7Abi) {
                uintptr_t table = cands[0];
                if (!safePtr(table, (size_t)tableStride * 8 + 8))
                    continue;
                uintptr_t head = *(uintptr_t*)(table + (size_t)tableStride * 7);
                if (!safePtr(head, 16)) continue;
                uintptr_t inner = *(uintptr_t*)head;
                if (!safePtr(inner, 64)) continue;

                g_ncsLoc.entry = 7;
                g_ncsLoc.arrOff = 24;
                g_ncsLoc.countOff = 20;
                g_ncsLoc.table = table;
                g_ncsLoc.stride = tableStride;
                g_ncsLoc.head = head;
                g_ncsLoc.inner = inner;
            } else {
                bool found = false;
                for (int i = 0; i < nCand && !found; ++i)
                    found = NcsProbe(cands[i], tableStride, maxEntries, &g_ncsLoc);
                if (!found)
                    continue;
            }
            g_tp.ncsStringTable = g_ncsLoc.table;
            g_tp.ncsArrayOffset = g_ncsLoc.arrOff;
        }

        if (!safePtr(g_ncsLoc.inner + g_ncsLoc.arrOff, 8))
            continue;
        if (g_ncsArr && *(uintptr_t*)(g_ncsLoc.inner + g_ncsLoc.arrOff) == g_ncsArr)
            continue;

        NcsInject_Install();
    }

    DO_INFO("sprx", "[NCS] thread stopped");
    return nullptr;
}

static void startNcsThread()
{
    bool expected = false;
    if (!g_threadRunning.compare_exchange_strong(expected, true))
        return;

    g_stop.store(false, std::memory_order_release);
    if (!thread_util::spawn(&g_ncsThread, ncsThread, nullptr, "SPRX NCS")) {
        DO_WARN("sprx", "NCS thread create failed");
        g_threadRunning.store(false, std::memory_order_release);
    }
}

// ---------------------------------------------------------------------------
// Older-game overflow patch setup.
// ---------------------------------------------------------------------------

static void initClearTextPatch()
{
    if (!g_game)
        return;

    uint64_t hudPtrRva = 0, setCsRva = 0, slotRva = 0;
    switch (g_game->id) {
    case IW6_MP:
        hudPtrRva = 0x34FE790; setCsRva = 0x3E9730; slotRva = 0x34E5750;
        g_ov.count = 511; g_ov.start = 541;
        break;
    case S1_MP:
        hudPtrRva = 0x97F990; setCsRva = 0x49E050; slotRva = 0x960B20;
        g_ov.count = 650; g_ov.start = 541;
        break;
    case H1_MP:
        hudPtrRva = 0xACBC840; setCsRva = 0x84D8F0; slotRva = 0xC5FDC0;
        g_ov.count = 650; g_ov.start = 541;
        break;
    case S2_MP:
        hudPtrRva = 0xBD09700; setCsRva = 0xC2B3F0; slotRva = 0x11359E0;
        g_ov.count = 650; g_ov.start = 570;
        break;
    default:
        return;
    }

    uintptr_t hudPtrAddr = addressFromConfig("hudelems", hudPtrRva);
    uintptr_t setCsAddr = addressFromConfig("sv_setconfigstring", setCsRva);
    g_clearSlot = addressFromConfig("clear_text_slot", slotRva);
    if (g_ov.count || g_ov.start)
        g_ov.end = (uint16_t)(g_ov.start + g_ov.count - 1);

    if (hudPtrAddr && safePtr(hudPtrAddr, 8)) {
        // H1/S2 store the array directly; the others store a pointer to it.
        g_hudelems = (g_game->id == H1_MP || g_game->id == S2_MP)
            ? (void*)hudPtrAddr
            : *(void**)hudPtrAddr;
    }
    if (setCsAddr && safePtr(setCsAddr, 8))
        g_setConfigString = (SV_SetConfigString_t)setCsAddr;

    if (g_clearSlot && safePtr(g_clearSlot, sizeof(uint64_t))) {
        g_clearOriginal = *(volatile uint64_t*)g_clearSlot;
        patchValue(g_clearSlot, (uint64_t)&HECmd_ClearAllTextAfterHudElem_h);
        g_clearPatched = true;
        DO_INFO("sprx", "clear-text slot patched at 0x%llX -> 0x%llX",
            (unsigned long long)g_clearSlot,
            (unsigned long long)(uintptr_t)&HECmd_ClearAllTextAfterHudElem_h);
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------




bool init(uintptr_t base)
{
    shutdown();
    if (!base || !hasValidOffset(base))
        return false;
    g_base = base;

    g_tp = TextPatchVals{};
    g_ov = OverflowVals{};
    resetSlots();
    g_ncsLoc = { -1, 0, 0, 0, 0, 0, 0 };
    g_ncsArr = 0;
    g_ncsNewCount = 0;
    g_ncsBase = 0;

    bool installedAny = false;

    // SPRX resolved the text-patch values for IW7 and every post-S2 title.
    if (isModernTextGame()) {
        bool iw7 = g_game && g_game->id == IW7_ZM;
        g_tp.iw7Abi = iw7;
        uint64_t setRva = iw7 ? 0xBFC0A0ULL : 0;
        g_tp.setText = addressFromConfig("set_text", setRva);
        if (!g_tp.setText) {
            const uint64_t found = scan::findSetText(base, getModuleSize());
            if (found && hasValidOffset(found)) g_tp.setText = found;
        }

        if (iw7) {
            g_tp.hudElemBase = addressFromConfig("hud_elem_base", 0x60F6300ULL);
            g_tp.scriptSystem = addressFromConfig("script_system", 0x61A5F20ULL);
            g_tp.ncsStringTable = addressFromConfig("ncs_string_table", 0x54290D0ULL);
        } else {
            g_tp.hudElemBase = addressFromConfig("hud_elem_base", 0);
            g_tp.scriptSystem = addressFromConfig("script_system", 0);
            g_tp.ncsStringTable = addressFromConfig("ncs_string_table", 0);
        }

        if (g_tp.setText && hasValidOffset(g_tp.setText))
            resolveTextPatchImpl(g_tp.setText);

        // HECmd_SetText is detoured only when all three live objects resolve.
        if (g_tp.setText && hasValidOffset(g_tp.setText) &&
            hasValidOffset(g_tp.scriptSystem) && hasValidOffset(g_tp.hudElemBase) &&
            g_tp.constructVtSlot >= 8 && g_tp.hudElemStride >= 128) {
            HECmd_SetText_s = (HECmd_SetText_t)g_tp.setText;
            createDetour(HECmd_SetText, g_tp.setText);
            installedAny = true;
            startNcsThread();
        } else {
            DO_WARN("sprx", "SetText skipped - setText=0x%llX ss=0x%llX hud=0x%llX",
                (unsigned long long)g_tp.setText,
                (unsigned long long)g_tp.scriptSystem,
                (unsigned long long)g_tp.hudElemBase);
        }
    }

    initClearTextPatch();
    if (g_clearPatched)
        installedAny = true;

    g_initialized.store(installedAny, std::memory_order_release);
    if (installedAny)
        DO_INFO("sprx", "init base=0x%llX game=%s hooks=1",
            (unsigned long long)base, g_game ? g_game->label : "?");
    return installedAny;
}

void shutdown()
{
    g_stop.store(true, std::memory_order_release);

    if (g_threadRunning.load(std::memory_order_acquire)) {
        scePthreadJoin(g_ncsThread, nullptr);
        g_threadRunning.store(false, std::memory_order_release);
    }

    if (HECmd_SetText_d.installed)
        removeDetour(HECmd_SetText);
    if (HECmd_SetText_d.installed)
        DO_WARN("sprx", "HECmd_SetText detour restore failed; handler kept alive");
    else
        HECmd_SetText_s = nullptr;

    if (g_clearPatched && g_clearSlot && safePtr(g_clearSlot, sizeof(uint64_t))) {
        patchValue(g_clearSlot, g_clearOriginal);
    }
    g_clearPatched = false;
    g_clearOriginal = 0;
    g_clearSlot = 0;

    free(g_myArr);
    g_myArr = nullptr;
    g_ncsArr = 0;
    g_ncsNewCount = 0;
    g_ncsLoc = { -1, 0, 0, 0, 0, 0, 0 };
    resetSlots();

    g_tp = TextPatchVals{};
    g_ov = OverflowVals{};
    g_hudelems = nullptr;
    g_setConfigString = nullptr;
    g_base = 0;
    g_initialized.store(false, std::memory_order_release);
}

} // namespace sprx_compat

namespace sprx_compat {

constexpr uint64_t kZaMaxDeltaLocal = 0x7FFF0000ULL;
static char* zoneAllocImpl(size_t n, uint64_t base)
{
    DO_DBG("sprx", "[ZA] ENTER n=%llu base=0x%llX",
        (unsigned long long)n, (unsigned long long)base);

    if (!base || n == 0)
        return nullptr;

    const uint64_t aligned = ((uint64_t)n + 0xFFFF) & ~(uint64_t)0xFFFF;
    const uint64_t mapSize = aligned;

    for (int pass = 0; pass < 2; ++pass) {
        uint64_t lo;
        uint64_t hi;
        if (pass == 0) {
            lo = base & ~(uint64_t)0xFFFFFF;
            hi = lo + 0x1000000;
        } else {
            lo = (base > 0x8000000) ? ((base - 0x8000000) & ~(uint64_t)0xFFFF) : 0x10000;
            hi = (base + 0x8000000) & ~(uint64_t)0xFFFF;
        }

        uint64_t gapHit = 0;
        uint64_t gapDelta = ~(uint64_t)0;
        uint64_t rsvHit = 0;
        uint64_t rsvDelta = ~(uint64_t)0;

        uint64_t probe = lo;
        int iter = 0;
        int regions = 0;

        while (probe < hi && iter < 8192) {
            SceKernelVirtualQueryInfo info;
            memset(&info, 0, sizeof(info));
            ++iter;

            if (sceKernelVirtualQuery((void*)probe, 0, &info, sizeof(info)) < 0 ||
                (uint64_t)info.end <= (uint64_t)info.start) {
                uint64_t gs = probe;
                uint64_t ge = probe;
                while (ge < hi) {
                    SceKernelVirtualQueryInfo gi;
                    memset(&gi, 0, sizeof(gi));
                    if (sceKernelVirtualQuery((void*)ge, 0, &gi, sizeof(gi)) >= 0 &&
                        (uint64_t)gi.end > (uint64_t)gi.start)
                        break;
                    ge += 0x10000;
                    ++iter;
                }

                const uint64_t gstart = (gs + 0xFFFF) & ~(uint64_t)0xFFFF;
                if (ge > gstart && ge - gstart >= mapSize) {
                    uint64_t cand = gstart;
                    uint64_t best = gstart;
                    uint64_t bestD = ~(uint64_t)0;
                    while (cand + mapSize <= ge) {
                        const uint64_t d = cand > base ? cand - base : base - cand;
                        if (d < bestD) { bestD = d; best = cand; }
                        cand += 0x10000;
                    }
                    if (bestD < gapDelta) { gapDelta = bestD; gapHit = best; }
                    DO_DBG("sprx", "[ZA] gap 0x%llX..0x%llX best=0x%llX delta=0x%llX",
                        gstart, ge, best, bestD);
                }

                probe = ge;
                continue;
            }

            ++regions;
            const uint64_t regionEnd = (uint64_t)info.end;
            const bool rw = (info.protection & (PROT_READ | PROT_WRITE)) ==
                            (PROT_READ | PROT_WRITE);
            DO_DBG("sprx", "[ZA] region 0x%llX..0x%llX size=0x%llX prot=0x%X%s",
                (uint64_t)info.start, regionEnd, regionEnd - (uint64_t)info.start,
                info.protection, rw ? " RW" : (info.protection == 0 ? " reserved" : " not-RW"));

            uint64_t rs = (uint64_t)info.start;
            uint64_t re = regionEnd;
            if (rs < lo) rs = lo;
            if (re > hi) re = hi;

            // The squat path is disabled (ZA_PREFER_SQUAT 0 in the source), so
            // RW regions contribute no candidate here.
            if (!rw && info.protection == 0 && re > rs && (re - rs) >= mapSize) {
                uint64_t c = (rs + 0xFFFF) & ~(uint64_t)0xFFFF;
                uint64_t slot = 0;
                while (c + mapSize <= re) { slot = c; c += 0x10000; }
                if (slot) {
                    const uint64_t d = slot > base ? slot - base : base - slot;
                    if (d < rsvDelta) { rsvDelta = d; rsvHit = slot; }
                }
            }

            probe = regionEnd > probe ? regionEnd : probe + 0x10000;
        }

        DO_DBG("sprx", "[ZA] pass %d scanned %d regions: gap=0x%llX reserved=0x%llX",
            pass, regions, gapHit, rsvHit);

        if (gapHit) {
            void* out = nullptr;
            int r = sceKernelMmap((void*)gapHit, mapSize, PROT_READ | PROT_WRITE,
                                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED |
                                  MAP_NO_OVERWRITE, -1, 0, &out);
            if (r < 0)
                DO_DBG("sprx", "[ZA] gap mmap FAILED at 0x%llX r=%d", gapHit, r);
            else if ((uint64_t)out != gapHit)
                DO_DBG("sprx", "[ZA] gap mmap MOVED 0x%llX -> %p", gapHit, out);
            else
                return (char*)out;
        }

    }

    {
        const size_t page = 0x4000;
        size_t want = (n + page - 1) & ~(page - 1);
        void* out = nullptr;
        int r = sceKernelMmap(nullptr, want, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0, &out);
        if (r == 0 && out) {
            uint64_t o = (uint64_t)out;
            uint64_t d = o > base ? o - base : base - o;
            if (d < kZaMaxDeltaLocal)
                return (char*)out;
            sceKernelMunmap(out, want);
        }
    }

    DO_DBG("sprx", "[ZA] FAIL: no slot for %llu bytes near 0x%llX",
        (unsigned long long)n, (unsigned long long)base);
    return nullptr;
}

char* zoneAlloc(size_t n, uint64_t near) { return zoneAllocImpl(n, near); }

void zoneRelease(char* p, size_t n) {
    if (!p) return;
    const uint64_t aligned = ((uint64_t)n + 0xFFFF) & ~(uint64_t)0xFFFF;
    sceKernelMunmap(p, (size_t)aligned);
}


} // namespace sprx_compat
