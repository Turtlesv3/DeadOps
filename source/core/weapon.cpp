#include "weapon.hpp"
#include "definitions.hpp"
#include "headers.hpp"
#include "../platform/goldhen.h"
#include "config.hpp"

#include <atomic>
#include <cstring>

namespace weapon {
namespace {

struct Entry {
    const char* name;
    uint64_t globalVa;   // decompile VA; runtime = base + VA
    float target;
    float saved;
    uint64_t dvar;
};

// Verified live (T6_ZM, base 0x400000):
//   viewKickScale 0x2CBABE0 = 0.175, Max 0x2CBAC50 = 90.0
//   Min 0x2CBACC0 = 0.5, Random 0x2CBAD30 = 0.4
//   perk_weapSpreadMultiplier 0x2CC3D20 = 0.5, adsZeroSpread 0x2CC5300 = 1
static Entry g_entries[] = {
    {"bg_viewKickScale",        0x36F24B0ULL, 0.0f, 0.0f, 0},
    {"bg_viewKickMax",          0x36F24B8ULL, 0.0f, 0.0f, 0},
    {"bg_viewKickMin",          0x36F24C0ULL, 0.0f, 0.0f, 0},
    {"bg_viewKickRandom",       0x36F24C8ULL, 0.0f, 0.0f, 0},
    {"perk_weapSpreadMultiplier",0x36F4CC0ULL, 0.0f, 0.0f, 0},
    {"adsZeroSpread",           0x36F25C0ULL, 1.0f, 1.0f, 0},
};
static constexpr int kCount = (int)(sizeof(g_entries) / sizeof(g_entries[0]));

// INFARCTED BO2 SPRX V1.11 implements no-recoil by zeroing the client recoil
// fields directly (sub_42380): +0x6B67C (16 bytes), +0x6B688 (16), +0x6B694 (8).
// Data patching beats code NOPs here because ZM rebuilds the kick path on map
// load and our breakpoint proved sub_49FAA0 is dead in this mode.
constexpr uint64_t kClientArrayGlobal = 0xEC8A30ULL;
// sub_224710 ("setspreadoverride") writes player+0x1E8 = value, +0x1EC = 2.
// Server client array base is byte_19C4A40, stride 872, player ptr at +344.
constexpr uint64_t kServerClients = 0x19C4A40ULL;
constexpr uint64_t kServerStride = 872ULL;
constexpr uint64_t kPlayerPtrOffset = 344ULL;

// Weapon-def field offsets are authoritative from the fresh BO2 1.11 ZM
// decompile field table (decompiledcodzm.c ~1586300): each name/offset/type
// triple maps a weapon-file key to its offset in the WeaponDef struct.
//   adsGunKick*    3316..3352 (reduced bullets @3316 int, then floats)
//   adsViewKick*   3356..3372, recoil 3376..3384, adsSpread 3396
//   hipSpread*     2728..2772 (10 floats, stand/min through prone decay)
//   hipGunKick*    3400..3436, hipViewKick* 3440..3456
// The client-record pointer candidates are NOT verified across reloads, so
// the zeroing that uses them stays gated behind [general] weapon_def_zero.
constexpr uint64_t kWeaponPtrOffsets[] = {
    0x66BE0ULL, 0x66BE8ULL, 0x66BF0ULL, 0x66C30ULL,
    0x66C38ULL, 0x66C40ULL, 0x66C48ULL, 0x66C50ULL,
    0x66C58ULL, 0x66DF0ULL,
};
constexpr uint64_t kWeaponFieldRanges[][2] = {
    {3316, 40},  // adsGunKickReduced* through adsGunKickStaticDecay
    {3356, 20},  // adsViewKickPitchMin..YawMax
    {3376, 12},  // adsRecoilReductionRate/Limit/ReturnRate
    {3396, 4},   // adsSpread
    {2728, 48},  // hipSpreadStandMin through hipSpreadProneDecay
    {3400, 40},  // hipGunKickReduced* through hipGunKickStaticDecay
    {3440, 20},  // hipViewKickPitchMin..YawMax
};
// Camera kick (+0x6B67C...) plus the viewmodel gun-kick fields written by
// sub_93BE0 (+0x6B5D8, +0x6B668..+0x6B670). Zero all of them so neither the
// view nor the weapon model kicks.
constexpr uint64_t kKickOffsets[] = {0x6B5D8ULL, 0x6B668ULL, 0x6B67CULL, 0x6B694ULL};
constexpr size_t kKickLengths[] = {16, 24, 24, 16};

static std::atomic<bool> g_active{false};
static std::atomic<bool> g_ready{false};

static bool readMem(uint64_t addr, void* out, size_t len) {
    if (!addr || !out || !len || len > 0xFFFFFFFFu) return false;
    return gh_read(out, addr, (uint32_t)len) == 0;
}

static bool writeMem(uint64_t addr, const void* data, size_t len) {
    if (!addr || !data || !len || len > 0xFFFFFFFFu) return false;
    return gh_write(const_cast<void*>(data), addr, (uint32_t)len) == 0;
}

static void resolve() {
    if (g_ready.load()) return;
    uint64_t base = getBaseAddress();
    if (!base) return;
    int resolved = 0;
    for (auto& e : g_entries) {
        uint64_t dvar = 0;
        if (!readMem(base + e.globalVa, &dvar, 8) || !dvar) continue;
        if (dvar < 0x10000ull || dvar >= 0x800000000000ull) continue;
        float cur = 0;
        if (!readMem(dvar + 0x28, &cur, 4)) continue;
        e.dvar = dvar;
        e.saved = cur;
        ++resolved;
    }
    if (resolved == kCount) g_ready.store(true);
}

// Zero the recoil fields on every client record, as INFARCTED does. Runs from
// the once-a-second enforce tick; no code patch and no per-frame work.
static void zeroKick() {
    uint64_t base = getBaseAddress();
    if (!base) return;
    uint64_t clients = 0;
    if (!readMem(base + kClientArrayGlobal, &clients, 8)) return;
    if (clients < 0x10000ull || clients >= 0x800000000000ull) return;
    static const uint8_t zeros[40] = {};
    for (int i = 0; i < 4; ++i) {
        uint64_t c = clients + (uint64_t)i * 570368ULL;
        for (size_t k = 0; k < 3; ++k)
            writeMem(c + kKickOffsets[k], zeros, kKickLengths[k]);

        // Engine spread override: value 1 (minimum legal) + mode 2.
        uint64_t sc = base + kServerClients + (uint64_t)i * kServerStride;
        uint64_t player = 0;
        if (readMem(sc + kPlayerPtrOffset, &player, 8) &&
            player >= 0x10000ull && player < 0x800000000000ull) {
            uint32_t spread = 1, mode = 2;
            writeMem(player + 0x1E8, &spread, 4);
            writeMem(player + 0x1EC, &mode, 4);
        }

        // Opt-in: the weapon-def pointers were found in one live snapshot but
        // are not yet verified across a reload; keep them off by default.
        if (config::boolean("general", "weapon_def_zero", false)) {
            for (uint64_t wo : kWeaponPtrOffsets) {
                uint64_t wdef = 0;
                if (!readMem(c + wo, &wdef, 8)) continue;
                if (wdef < 0x10000ull || wdef >= 0x800000000000ull) continue;
                for (auto& range : kWeaponFieldRanges)
                    writeMem(wdef + range[0], zeros, range[1]);
            }
        }
    }
}

static void apply(bool enable) {
    resolve();
    if (!g_ready.load()) return;
    for (auto& e : g_entries) {
        float v = enable ? e.target : e.saved;
        writeMem(e.dvar + 0x28, &v, 4);
    }
    if (enable) zeroKick();
}

} // namespace

bool available() {
    resolve();
    return g_ready.load();
}

bool active() { return g_active.load(); }

const char* status() { return g_active.load() ? "ON" : "OFF"; }

void requestToggle() {
    resolve();
    if (!g_ready.load()) return;
    const bool enable = !g_active.load();
    apply(enable);
    g_active.store(enable);
}

void enforce() {
    if (!g_active.load() || !g_ready.load()) return;
    for (auto& e : g_entries) {
        float cur = 0;
        if (readMem(e.dvar + 0x28, &cur, 4) && cur != e.target)
            writeMem(e.dvar + 0x28, &e.target, 4);
    }
    zeroKick();
}

} // namespace weapon
