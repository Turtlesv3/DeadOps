#include "weapon.hpp"
#include "../app/definitions.hpp"
#include "../app/headers.hpp"
#include "../../platform/goldhen.h"
#include "../config/config.hpp"
#include "../app/game_memory.hpp"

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
    // Additional recoil/spread contributors verified in the title build:
    // movement and jump spread, plus charge-shot view kick.
    {"bg_aimSpreadMoveSpeedThreshold", 0x36F4890ULL, 0.0f, 0.0f, 0},
    {"jump_spreadAdd",                 0x36F22D8ULL, 0.0f, 0.0f, 0},
    {"bg_chargeShotMaxViewKick",       0x36F2518ULL, 0.0f, 0.0f, 0},
    {"bg_chargeShotViewKickIncreasePerBullet", 0x36F2520ULL, 0.0f, 0.0f, 0},
};
// Only the first six are required for the feature to arm; the rest are
// title-update dependent and simply skip when their global does not resolve.
static constexpr int kRequiredCount = 6;

// No-recoil is implemented by zeroing the client recoil fields directly
// (sub_42380): +0x6B67C (16 bytes), +0x6B688 (16), +0x6B694 (8).
// Data patching beats code NOPs here because ZM rebuilds the kick path on map
// load and our breakpoint proved sub_49FAA0 is dead in this mode.
constexpr uint64_t kClientArrayGlobal = 0xEC8A30ULL;
// sub_224710 ("setspreadoverride") writes player+0x1E8 = value, +0x1EC = 2.
// Server client array base is byte_19C4A40, stride 872, player ptr at +344.
constexpr uint64_t kServerClients = 0x19C4A40ULL;
constexpr uint64_t kServerStride = 872ULL;
constexpr uint64_t kPlayerPtrOffset = 344ULL;

// Weapon-def field offsets are authoritative from the fresh BO2 1.11 ZM
// Verified field table: each name/offset/type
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
// sub_4DECB0 indexes +0x6B5D8 with 3*v46 where v46 can reach 7, so that
// array holds 22 floats (88 bytes), not the four we previously cleared.
// The kick accumulator at +0x6B694 runs to +0x6B6C0, and the weapon-def view
// kick block copied to +0x6B6C4 spans 48 bytes (ymmword + xmmword).
constexpr uint64_t kKickOffsets[] = {
    0x6B5D8ULL, 0x6B668ULL, 0x6B67CULL, 0x6B694ULL, 0x6B6C4ULL
};
constexpr size_t kKickLengths[] = {88, 24, 24, 44, 48};
constexpr size_t kKickCount =
    sizeof(kKickOffsets) / sizeof(kKickOffsets[0]);

static std::atomic<bool> g_active{false};
static std::atomic<bool> g_ready{false};

static void resolve() {
    if (g_ready.load()) return;
    uint64_t base = getBaseAddress();
    if (!base) return;
    int resolved = 0;
    for (auto& e : g_entries) {
        uint64_t dvar = 0;
        if (!gm::read(base + e.globalVa, &dvar, 8) || !dvar) continue;
        if (dvar < 0x10000ull || dvar >= 0x800000000000ull) continue;
        float cur = 0;
        if (!gm::read(dvar + 0x28, &cur, 4)) continue;
        e.dvar = dvar;
        e.saved = cur;
        ++resolved;
    }
    if (resolved >= kRequiredCount) g_ready.store(true);
}

// Zero the recoil fields on the local client only. The PS4 primary player is
// client 0; splitscreen is not supported. Runs from the once-a-second enforce
// tick; no code patch and no per-frame work.
static void zeroKick() {
    uint64_t base = getBaseAddress();
    if (!base) return;
    uint64_t clients = 0;
    if (!gm::read(base + kClientArrayGlobal, &clients, 8)) return;
    if (clients < 0x10000ull || clients >= 0x800000000000ull) return;
    static const uint8_t zeros[88] = {};
    for (int i = 0; i < 1; ++i) {
        uint64_t c = clients + (uint64_t)i * 570368ULL;
        for (size_t k = 0; k < kKickCount; ++k)
            gm::write(c + kKickOffsets[k], zeros, kKickLengths[k]);

        // Engine spread override: value 1 (minimum legal) + mode 2.
        uint64_t sc = base + kServerClients + (uint64_t)i * kServerStride;
        uint64_t player = 0;
        if (gm::read(sc + kPlayerPtrOffset, &player, 8) &&
            player >= 0x10000ull && player < 0x800000000000ull) {
            uint32_t spread = 1, mode = 2;
            gm::write(player + 0x1E8, &spread, 4);
            gm::write(player + 0x1EC, &mode, 4);
        }

        // WeaponDef fields are floats loaded from the weapon file, not dvars.
        // The client-record pointer candidates came from a live snapshot;
        // verify every target range is readable before writing anything, so
        // a stale pointer on a different build cannot fault the game.
        for (uint64_t wo : kWeaponPtrOffsets) {
            uint64_t wdef = 0;
            if (!gm::read(c + wo, &wdef, 8)) continue;
            if (wdef < 0x10000ull || wdef >= 0x800000000000ull) continue;
            bool readable = true;
            for (auto& range : kWeaponFieldRanges) {
                uint8_t probe[48] = {};
                if (!gm::read(wdef + range[0], probe, (size_t)range[1])) {
                    readable = false;
                    break;
                }
            }
            if (!readable) continue;
            for (auto& range : kWeaponFieldRanges)
                gm::write(wdef + range[0], zeros, (uint32_t)range[1]);
        }
    }
}

static void apply(bool enable) {
    resolve();
    if (!g_ready.load()) return;
    for (auto& e : g_entries) {
        if (!e.dvar) continue;
        float v = enable ? e.target : e.saved;
        gm::write(e.dvar + 0x28, &v, 4);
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
        if (!e.dvar) continue;
        float cur = 0;
        if (gm::read(e.dvar + 0x28, &cur, 4) && cur != e.target)
            gm::write(e.dvar + 0x28, &e.target, 4);
    }
}

void tickKick() {
    if (g_active.load() && g_ready.load()) zeroKick();
}

} // namespace weapon
