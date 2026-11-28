#include "headers.hpp"
#include "detour.hpp"
#include "inject.hpp"
#include "t7_spt.h"
#include "t8_xasset.h"
#include "t9_xasset.h"
#include "t9_statprobe.h"
#include "iw7_spt.h"
#include "fov.hpp"
#include "dlc_unlock.hpp"
#include "console.hpp"
#include "offsets.hpp"
#include "t5_checksum.hpp"
#include "sprx_compat.hpp"

declareDetour(DB_FindXAssetHeader)

// Handler lives in core/main.cpp; the detour trampoline lives in definitions.hpp.
void* DB_FindXAssetHeader_h(int type, const char* asset, bool errorIfMissing, int waitTime);

void deadops_inject::init()
{
    // Install DLC entitlement hooks so the game sees the Season Pass as owned.
    // AppContent functions are hooked by direct symbol address; weak stubs
    // resolve to the game's loaded libSceAppContent.
    if (isT6())
        dlcunlock::init();

    // Each game has its OWN injection method - never mix them. Dispatch strictly
    // by the detected game id; an unknown game gets no injector at all.
    if (isT7()) {
        if (getBaseAddress() && getModuleSize()) {
            if (!t7_spt::init(getBaseAddress(), (size_t)getModuleSize()))
                DO_ERR("inject", "T7 SPT init failed");
        } else DO_ERR("inject", "T7 init skipped - no executable region");
    } else if (isT8()) {
        if (getBaseAddress()) {
            if (!t8::init(getBaseAddress()))
                DO_ERR("inject", "T8 XAsset pool init failed");
        } else DO_ERR("inject", "T8 init skipped - no executable region");
    } else if (isT9()) {
        if (getBaseAddress()) {
            if (!t9::init(getBaseAddress()))
                DO_ERR("inject", "T9 XAsset pool init failed");
            t9_statprobe::init(getBaseAddress());
        } else DO_ERR("inject", "T9 init skipped - no executable region");
    } else if (isIw7()) {
        if (getBaseAddress()) {
            if (!iw7::init(getBaseAddress(), (size_t)getModuleSize()))
                DO_ERR("inject", "IW7 init failed");
        } else DO_ERR("inject", "IW7 init skipped - no executable region");
    } else if (isT5() || isT6() || isGenericLegacy() || isHashedLegacy()) {
        uintptr_t dbTarget = g_scannedDbAddr ? g_scannedDbAddr
            : (g_game->DB_FindXAssetHeader ? rebaseAddress(g_game->DB_FindXAssetHeader) : 0);
        if (dbTarget && dbTarget != getBaseAddress() && hasValidOffset(dbTarget))
            createDetour(DB_FindXAssetHeader, dbTarget);

        if (isT5())
            t5_checksum::init(getBaseAddress());
    }

    // SPRX compatibility hooks. Fail-closed when no verified offsets resolve.
    if (getBaseAddress())
        sprx_compat::init(getBaseAddress());

    if (isT6() && getBaseAddress()) {
        bool fovOk = fov::init(getBaseAddress());
        if (fovOk) DO_DBG("fov", "cg_fov dvar located");
        else DO_WARN("fov", "cg_fov dvar pending (retries at runtime)");
    }

    // Cbuf_AddText is T6-only. Pick the RVA by mode with verified fallbacks.
    if (isT6() && getBaseAddress()) {
        const uint64_t candidates[] = {
            (g_game && g_game->id == T6_SP) ? offsets::T6_CBUF_SP_RVA
                                            : offsets::T6_CBUF_ADDTEXT_RVA,
            offsets::T6_CBUF_ADDTEXT_RVA,
            offsets::T6_CBUF_ALT_RVA,
            offsets::T6_CBUF_SP_RVA,
        };
        bool ok = false;
        for (uint64_t rva : candidates) {
            if (!rva) continue;
            if (console::init(getBaseAddress(), rva)) { ok = true; break; }
        }
        if (!ok) DO_WARN("console", "command executor init failed (all Cbuf candidates)");
    }
}

void deadops_inject::detachEarly()
{
    sprx_compat::shutdown();
    t5_checksum::shutdown();
    removeDetour(DB_FindXAssetHeader);
}
