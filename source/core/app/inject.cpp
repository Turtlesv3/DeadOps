#include "headers.hpp"
#include "detour.hpp"
#include "inject.hpp"
#include "game_memory.hpp"
#include "t7_spt.h"
#include "../../platform/goldhen.h"
#include "../session/t6_boot.hpp"
#include "../../games/t7/t7_control.hpp"
#include "../config/config.hpp"
#include "t8_xasset.h"
#include "t9_xasset.h"
#include "t9_statprobe.h"
#include "iw7_spt.h"
#include "fov.hpp"
#include "dlc_unlock.hpp"
#include "console.hpp"
#include "offsets.hpp"
#include "../re/t5_checksum.hpp"
#include "../re/sprx_compat.hpp"
#include "../re/t89_compat.hpp"

declareDetour(DB_FindXAssetHeader)

// Handler lives in core/main.cpp; the detour trampoline lives in definitions.hpp.
void* DB_FindXAssetHeader_h(int type, const char* asset, bool errorIfMissing, int waitTime);

// T5 eboot has two GSC error paths. ps4debug found 76 references to the
// reporter at 0x8763F0 and a tail-jump path through 0x876800 that emits
// "unknown function". Both are mirrored into log.txt; the game's hidden
// console is not needed.
using T5GscError_t = void (*)(int, int, const char*, uint64_t, uint64_t,
                              uint64_t, uint64_t, uint64_t, uint64_t);
declareDetour(T5GscError)
declareDetour(T5GscError2)
declareDetour(T5Print)
static T5GscError_t T5GscError_s = nullptr;
static T5GscError_t T5GscError2_s = nullptr;
using T5Print_t = void (*)(int, const char*, uint64_t, uint64_t, uint64_t,
                           uint64_t, uint64_t, uint64_t);
static T5Print_t T5Print_s = nullptr;

static void logGscReport(const char* tag, int client, int line, const char* fmt,
                         uint64_t a4, uint64_t a5, uint64_t a6,
                         uint64_t a7, uint64_t a8, uint64_t a9)
{
    if (!fmt) return;
    const uint64_t args[] = { a4, a5, a6, a7, a8, a9 };
    int argi = 0;
    char body[512];
    size_t n = 0;
    auto append = [&](int w) {
        if (w < 0 || (size_t)w >= sizeof(body) - n) n = sizeof(body) - 1;
        else n += (size_t)w;
    };
    for (const char* p = fmt; *p && n + 1 < sizeof(body); ++p) {
        if (*p == '%' && p[1]) {
            ++p;
            if (*p == '%') {
                body[n++] = '%';
            } else if (*p == 's') {
                const char* s = argi < 6 ? (const char*)args[argi++] : "(null)";
                append(snprintf(body + n, sizeof(body) - n, "%s", s ? s : "(null)"));
            } else if (*p == 'd' || *p == 'i') {
                int v = argi < 6 ? (int)args[argi++] : 0;
                append(snprintf(body + n, sizeof(body) - n, "%d", v));
            } else if (*p == 'x' || *p == 'X') {
                unsigned v = argi < 6 ? (unsigned)args[argi++] : 0;
                append(snprintf(body + n, sizeof(body) - n, "%X", v));
            } else {
                body[n++] = '%';
                body[n++] = *p;
            }
        } else {
            body[n++] = *p;
        }
    }
    body[n] = '\0';
    // writeLoc drops Warn/Error unless verbose; Info is flushed immediately.
    DO_INFO(tag, "T5 script error (client=%d line=%d): %s", client, line, body);
}

static void T5GscError_h(int client, int line, const char* fmt,
                         uint64_t a4, uint64_t a5, uint64_t a6,
                         uint64_t a7, uint64_t a8, uint64_t a9)
{
    if (T5GscError_s) T5GscError_s(client, line, fmt, a4, a5, a6, a7, a8, a9);
    logGscReport("gscerr", client, line, fmt, a4, a5, a6, a7, a8, a9);
}

static void T5GscError2_h(int client, int line, const char* fmt,
                          uint64_t a4, uint64_t a5, uint64_t a6,
                          uint64_t a7, uint64_t a8, uint64_t a9)
{
    if (T5GscError2_s) T5GscError2_s(client, line, fmt, a4, a5, a6, a7, a8, a9);
    logGscReport("gscerr2", client, line, fmt, a4, a5, a6, a7, a8, a9);
}

// 0x704E60 is the shared console printer (ps4debug found 976 call sites).
// Every script compile error eventually lands here, so this is the final
// safety net when a specific reporter path is missed.
static void T5Print_h(int level, const char* fmt,
                      uint64_t a3, uint64_t a4, uint64_t a5,
                      uint64_t a6, uint64_t a7, uint64_t a8)
{
    if (T5Print_s) T5Print_s(level, fmt, a3, a4, a5, a6, a7, a8);
    if (!fmt) return;
    const uint64_t args[] = { a3, a4, a5, a6, a7, a8 };
    int argi = 0;
    char body[512];
    size_t n = 0;
    auto append = [&](int w) {
        if (w < 0 || (size_t)w >= sizeof(body) - n) n = sizeof(body) - 1;
        else n += (size_t)w;
    };
    for (const char* p = fmt; *p && n + 1 < sizeof(body); ++p) {
        if (*p == '%' && p[1]) {
            ++p;
            if (*p == '%') body[n++] = '%';
            else if (*p == 's') {
                const char* s = argi < 6 ? (const char*)args[argi++] : "(null)";
                append(snprintf(body + n, sizeof(body) - n, "%s", s ? s : "(null)"));
            } else if (*p == 'd' || *p == 'i') {
                int v = argi < 6 ? (int)args[argi++] : 0;
                append(snprintf(body + n, sizeof(body) - n, "%d", v));
            } else if (*p == 'x' || *p == 'X') {
                unsigned v = argi < 6 ? (unsigned)args[argi++] : 0;
                append(snprintf(body + n, sizeof(body) - n, "%X", v));
            } else { body[n++] = '%'; body[n++] = *p; }
        } else body[n++] = *p;
    }
    body[n] = '\0';
    const bool interesting = strstr(body, "script") || strstr(body, "function") ||
                             strstr(body, "error") || strstr(body, "Error") ||
                             strstr(body, "unknown") || strstr(body, "Unknown");
    if (interesting)
        DO_INFO("gscprint", "T5 console (lvl=%d): %s", level, body);
}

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
        // GSC/SPT init waits for the first rendered frame (see renderCallback)
        // so script parsing never competes with game startup.
        if (getBaseAddress()) {
            uintptr_t dbTarget = g_game->DB_FindXAssetHeader
                ? rebaseAddress(g_game->DB_FindXAssetHeader) : 0;
            if (dbTarget && dbTarget != getBaseAddress() && hasValidOffset(dbTarget))
                createDetour(DB_FindXAssetHeader, dbTarget);
        }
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

        if (isT5()) {
            t5_checksum::init(getBaseAddress());

            // Verified live in the updated eboot: these globals hold the
            // logfile and developer_script dvars. Enabling them before the
            // game's console init makes BO1 write its own compile errors to
            // a log file, independent of our hooks.
            auto enableDvar = [](uint64_t rva) {
                uint64_t dvar = 0;
                if (!gm::read(rebaseAddress(rva), &dvar, sizeof(dvar))) return;
                if (dvar < 0x10000ull || dvar >= 0x800000000000ull) return;
                int one = 1;
                gm::write(dvar + 0x28, &one, sizeof(one));
            };
            enableDvar(0x2489778ULL); // logfile
            enableDvar(0x2489700ULL); // developer_script

            // Mirror the game's GSC compile errors into log.txt.
            createDetour(T5GscError, 0x8763F0ULL);
            createDetour(T5GscError2, 0x876800ULL);
            createDetour(T5Print, 0x704E60ULL);
        }
    }

    // SPRX compatibility hooks. Fail-closed when no verified offsets resolve.
    if (getBaseAddress())
        sprx_compat::init(getBaseAddress());

    // BO4/Cold War HUD rebuild: GSC-driven elements drawn through the engine's
    // own R_AddCmdDrawText / R_AddCmdDrawQuadPicW path. Only T8/T9 are wired.
    if (g_game && (g_game->id == T8 || g_game->id == T9) && getBaseAddress())
        t89HudsInit((int)g_game->id, getBaseAddress());

    // IW6_MP: patch one byte at base + 0x2AB1C to 0x75.
    if (g_game && g_game->id == IW6_MP && getBaseAddress()) {
        uint8_t patch = 0x75;
        if (gh_write(&patch, getBaseAddress() + 0x2AB1C, 1) == 0)
            DO_INFO("inject", "IW6_MP byte patch applied");
    }

    if (isT6() && getBaseAddress()) {
        bool fovOk = fov::init(getBaseAddress());
        if (fovOk) DO_DBG("fov", "cg_fov dvar located");
        else DO_WARN("fov", "cg_fov dvar pending (retries at runtime)");
    }

    // Cbuf_AddText is T6-only. Pick the RVA by mode with verified fallbacks.
    if (isT6() && getBaseAddress()) {
        const uint64_t preferred = g_game
            ? (g_game->id == T6_SP ? offsets::T6_CBUF_SP_RVA
             : g_game->id == T6_MP ? offsets::T6_CBUF_MP_RVA
                                   : offsets::T6_CBUF_ADDTEXT_RVA)
            : offsets::T6_CBUF_ADDTEXT_RVA;
        const uint64_t candidates[] = {
            preferred,
            offsets::T6_CBUF_ADDTEXT_RVA,
            offsets::T6_CBUF_MP_RVA,
            offsets::T6_CBUF_ALT_RVA,
            offsets::T6_CBUF_SP_RVA,
        };
        bool ok = false;
        for (uint64_t rva : candidates) {
            if (!rva) continue;
            if (console::init(getBaseAddress(), rva)) { ok = true; break; }
        }
        if (!ok) DO_WARN("console", "command executor init failed (all Cbuf candidates)");
        if (g_game && g_game->id == T6_SP) t6_boot::install(getBaseAddress());
    }
}

void deadops_inject::detachEarly()
{
    t89HudsShutdown();
    sprx_compat::shutdown();
    t5_checksum::shutdown();
    removeDetour(T5GscError);
    removeDetour(T5GscError2);
    removeDetour(T5Print);
    removeDetour(DB_FindXAssetHeader);
}
