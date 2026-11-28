#include "console.hpp"
#include "../../core/offsets.hpp"
#include "headers.hpp"
#include "minhook.h"
#include <kernel.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <mutex>
#include "goldhen.h"
#include "iw7_spt.h"

// Game-pointer reads go through one guarded helper. A stale RVA or a pointer
// near a page boundary must be rejected, not fault the calling hook.
static bool safeGameRead(uint64_t addr, void* out, size_t len) {
    if (!addr || len == 0) return false;
    uintptr_t a = (uintptr_t)addr;
    if (readableEnd(a, len) < a + len) return false;
    memcpy(out, (const void*)a, len);
    return true;
}

// Cbuf_AddText signature (Treyarch): void Cbuf_AddText(int localClientNum, const char* text)
typedef void (*CbufAddText_t)(int, const char*);
static CbufAddText_t g_Cbuf = nullptr;
static uint64_t g_gameBase = 0;
static constexpr uint64_t kPartyModeFnRva   = offsets::T6_PARTY_MODE_FN_RVA;
static constexpr uint64_t kReadyCountFnRva  = offsets::T6_READY_COUNT_FN_RVA;
static char g_msg[128] = "Cbuf not available";

// Guards g_msg plus the shared player snapshot (g_players / g_playerCount).
// The pad thread writes these, the render thread reads them.
static std::recursive_mutex g_consoleMutex;

// Caller must already hold g_consoleMutex.
static void setMessageUnlocked(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(g_msg, sizeof(g_msg), fmt, args);
    va_end(args);
}

static void setMessage(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    {
        std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
        vsnprintf(g_msg, sizeof(g_msg), fmt, args);
    }
    va_end(args);
}

bool console::init(uint64_t base, uint64_t rva) {
    g_Cbuf = nullptr;
    g_gameBase = base;
    setMessage("Cbuf not available");
    if (!base || !rva) return false;
    uint64_t addr = base + rva;
    if (!hasValidOffset(addr)) return false;
    g_Cbuf = (CbufAddText_t)(uintptr_t)addr;
    setMessage("Cbuf @ 0x%llX", (unsigned long long)addr);
    dbgPrint("[cbuf] Cbuf_AddText resolved @ 0x%llX", (unsigned long long)addr);
    return true;
}

void console::shutdown() {
    g_Cbuf = nullptr;
}
bool console::available() { return g_Cbuf != nullptr || isIw7(); }

// ---- IW7 (CUSA04762 / 1.25, IDB base 0x400000) ----------------------------
// Verified against default.elf.c (Hex-Rays IDB):
//   sub_1107B80(int client, const char* cmd) is the Cbuf_AddText equivalent;
//   the game itself calls sub_1107B80(0, "disconnect") on match end.
//   qword_1FD3FD8 holds a pointer to the cg_fov dvar; its float value is read
//   with `vmovss xmm0, [rax+30h]` in the scoreboard/overlay code.
static constexpr uint64_t IW7_CBUF_ADDR   = offsets::IW7_CBUF_ADDR;
static constexpr uint64_t IW7_CGFOV_SLOT  = offsets::IW7_CGFOV_SLOT;
static constexpr uint32_t IW7_DVAR_VAL_OFF = 0x30;

static uint64_t iw7Addr(uint64_t a) {
    uint64_t base = getBaseAddress();
    return a + (base >= 0x400000ULL ? base - 0x400000ULL : 0);
}

// Caller must hold g_consoleMutex.
static bool iw7ExecUnlocked(const char* cmd) {
    if (!isIw7() || !cmd || !cmd[0]) return false;
    uint64_t addr = iw7Addr(IW7_CBUF_ADDR);
    if (!hasValidOffset(addr)) {
        setMessageUnlocked("IW7 Cbuf not available");
        return false;
    }
    typedef int64_t (*CbufFn)(int, const char*);
    ((CbufFn)(uintptr_t)addr)(0, cmd);
    setMessageUnlocked("Executed: %.40s", cmd);
    return true;
}

bool console::iw7Exec(const char* cmd) {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    return iw7ExecUnlocked(cmd);
}

bool console::iw7UnlockLoot() {
    // The ZM weapon-select LUA gates loot ownership on a dvar. Two names are
    // used across builds/mods; set both (harmless if one doesn't exist):
    //   ui_unlock_loot  — game's own playtest switch (weaponutils.lua)
    //   cg_unlockall_loot — mod patch wrapper (Loot.IsOwned in Patches lua)
    bool a = console::iw7Exec("set ui_unlock_loot 1\n");
    bool b = console::iw7Exec("set cg_unlockall_loot 1\n");
    return a && b;
}

static bool iw7FovPtr(uint64_t* out) {
    uint64_t dvar = 0;
    if (gh_read(&dvar, iw7Addr(IW7_CGFOV_SLOT), 8) != 0) return false;
    if (!hasValidOffset(dvar)) return false;
    *out = dvar;
    return true;
}

bool console::iw7GetFov(float* out) {
    if (!isIw7() || !out) return false;
    uint64_t dvar = 0;
    if (!iw7FovPtr(&dvar)) return false;
    float v = 0.0f;
    if (gh_read(&v, dvar + IW7_DVAR_VAL_OFF, 4) != 0) return false;
    *out = v;
    return true;
}

bool console::iw7SetFov(float v) {
    if (!isIw7()) return false;
    if (v < 40.0f) v = 40.0f;
    if (v > 130.0f) v = 130.0f;

    iw7::setDesiredFov((int)v); // persist to next map load

    // The working method: write the dvar's value word, then issue `set`.
    // Callers gate this to in-game only (iw7::isMapLoaded()).
    uint64_t dvar = 0;
    bool wrote = iw7FovPtr(&dvar);
    if (wrote)
        gh_write(&v, dvar + IW7_DVAR_VAL_OFF, 4);

    char cmd[48];
    snprintf(cmd, sizeof(cmd), "set cg_fov %d\n", (int)v);
    bool ok = console::iw7Exec(cmd);

    setMessage("FOV %s: %.0f", (wrote || ok) ? "set" : "failed", v);
    return wrote || ok;
}

// In-game detection via the mapname dvar, using the SAME proven address
// resolution as the FOV slider (iw7Addr -> getBaseAddress()-0x400000).
bool console::iw7IsInGame() {
    if (!isIw7()) return false;
    // Fast path: our ZM script is only substituted into a loaded map, so an
    // active injection is a reliable "in a match" signal even when the mapname
    // dvar can't be read (builds with a different dvar layout).
    if (iw7::isApplied(0)) return true;
    uint64_t slot = iw7Addr(offsets::IW7_MAPNAME_SLOT);
    if (!hasValidOffset(slot)) {
        dbgPrint("[FOVDBG] bad slot 0x%llX", (unsigned long long)slot);
        return false;
    }

    uint64_t dvar = 0;
    if (gh_read(&dvar, slot, 8) != 0 || !hasValidOffset(dvar)) {
        dbgPrint("[FOVDBG] bad dvar 0x%llX (slot 0x%llX)",
                 (unsigned long long)dvar, (unsigned long long)slot);
        return false;
    }

    uint64_t strPtr = 0;
    if (gh_read(&strPtr, dvar + 0x30, 8) != 0 || !hasValidOffset(strPtr)) {
        dbgPrint("[FOVDBG] bad strPtr 0x%llX (dvar 0x%llX +0x30)",
                 (unsigned long long)strPtr, (unsigned long long)dvar);
        return false;
    }

    char name[64] = {0};
    if (gh_read(name, strPtr, sizeof(name) - 1) != 0) {
        dbgPrint("[FOVDBG] gh_read name failed (strPtr 0x%llX)", (unsigned long long)strPtr);
        return false;
    }
    name[sizeof(name) - 1] = '\0';
    if (!name[0]) {
        dbgPrint("[FOVDBG] empty mapname (strPtr 0x%llX)", (unsigned long long)strPtr);
        return false;
    }
    bool result = !strncmp(name, "cp_", 3) || !strncmp(name, "mp_", 3);
    static uint64_t s_dbgAt = 0;
    uint64_t now = sceKernelGetProcessTime();
    if (now >= s_dbgAt) {
        s_dbgAt = now + 2000000;
        dbgPrint("[FOVDBG] mapname='%s' strPtr=0x%llX result=%d base=0x%llX slot=0x%llX",
                 name, (unsigned long long)strPtr, result ? 1 : 0,
                 (unsigned long long)getBaseAddress(), (unsigned long long)slot);
    }
    return result;
}

// FOV lock tick. We don't trust a value comparison here: the dvar's stored
// float can read as our target while the renderer still shows the game's 65.
// So once cg_fov actually exists, always re-issue the proven setter — a
// redundant `set cg_fov 110` is a harmless no-op, but it guarantees the view
// gets snapped back no matter what changed it. The read gates against issuing
// the command before the dvar is registered (which caused a register error).
bool console::iw7EnforceFov(float target) {
    if (!isIw7()) return false;
    if (target < 40.0f) target = 40.0f;
    if (target > 130.0f) target = 130.0f;

    float cur = 0.0f;
    if (!iw7GetFov(&cur))
        return false; // dvar not registered yet — do nothing

    return iw7SetFov(target);
}

bool console::exec(const char* cmd) {
    if (!g_Cbuf || !cmd || !cmd[0]) return false;
    g_Cbuf(0, cmd);
    setMessage("Executed: %.40s", cmd);
    return true;
}

// ---------------------------------------------------------------------------
// Game-specific feature sets. The Tools tab auto-switches by detected game.
// Commands are the in-game console names exposed by each title.
// ---------------------------------------------------------------------------
struct Feature { const char* name; const char* cmds; };

// T6 / Black Ops II. Grouped into contiguous sections so the overlay can
// render section headers; featureSection() maps each section's first entry.
// NOTE: the cheat-flagged dvars (cg_thirdPerson, r_fullbright,
// player_sustainAmmo, timescale, jump_height, cg_drawFPS) crash this build
// when changed through `set`, so they are deliberately not listed.
static const Feature g_featT6[] = {
    // ---- SESSION -----------------------------------------------------------
    { "EXIT: disconnect",     "disconnect" },
    { "Restart round (fast)", "fast_restart" },
    { "Restart map",          "map_restart" },
    { "Cycle map",            "map_rotate" },

    // ---- STATS -------------------------------------------------------------
    { "Level 55 (rank)",
      "statWriteDDL PlayerStatsList RANK StatValue 54\n"
      "statWriteDDL PlayerStatsList RANKXP StatValue 1249100\n"
      "updategamerprofile\nuploadstats" },
    { "Prestige 10",
      "statWriteDDL PlayerStatsList PLEVEL StatValue 10\n"
      "statWriteDDL PlayerStatsList RANK StatValue 54\n"
      "updategamerprofile\nuploadstats" },
    { "Master prestige (11)",
      "statWriteDDL PlayerStatsList PLEVEL StatValue 11\n"
      "statWriteDDL PlayerStatsList RANK StatValue 54\n"
      "updategamerprofile\nuploadstats" },
    { "Unlock ranked play",
      "set systemlink 0\nset onlinegame 1\nset xblive_privatematch 0\n"
      "set xblive_rankedmatch 1\nset sv_forceunranked 0" },
    { "Reset all stats",      "resetStats" },
    { "Prestige respec",      "PrestigeRespec" },
    { "Prestige stats reset", "PrestigeStatsResetAll" },
    { "Save + upload stats",
      "updategamerprofile\nuploadstats" },

    // ---- UTILITIES ---------------------------------------------------------
    { "Restore dvars",              "restoreDvars" },
    { "Save config",                "writeconfig" },
    { "Take screenshot",            "demo_screenshot" },
    { "Memory cleanup",             "luiCollectGarbage" },
    { "Dump all GSC (memory scan)", NULL },
    { "Follow next",                "follownext" },
    { "Follow previous",            "followprev" },
};

// Universal entries available on any game with a Cbuf RVA configured.
static const Feature g_featUniversal[] = {
    { "Run custom cmd.txt", NULL }, // special-cased in runFeature
};

// IW7 session commands — all confirmed as strings the game itself passes to
// sub_1107B80 in default.elf.c (reconnect/map_restart are not used by IW7).
static const Feature g_featIW7[] = {
    { "UNLOCK ALL LOOT (variants/camos)", NULL },
    { "UNLOCK ALL ITEMS (weapons/variants)", NULL },
    { "DISCONNECT (leave game)", "disconnect" },
    { "Fast restart round",      "fast_restart\n" },
    { "Save stats (profile)",    "updategamerprofile\n" },
    { "Start private party",     "xstartprivateparty\n" },
};

static const Feature* currentSet(int* count) {
    if (isT6()) { *count = (int)(sizeof(g_featT6) / sizeof(g_featT6[0])); return g_featT6; }
    if (isIw7()) { *count = (int)(sizeof(g_featIW7) / sizeof(g_featIW7[0])); return g_featIW7; }
    *count = (int)(sizeof(g_featUniversal) / sizeof(g_featUniversal[0])); return g_featUniversal;
}

int console::featureCount() {
    int c = 0; currentSet(&c);
    // Append the universal custom-command entry for T6 as well.
    if (isT6() || isIw7()) c += (int)(sizeof(g_featUniversal) / sizeof(g_featUniversal[0]));
    return c;
}

const char* console::featureName(int i) {
    int c = 0;
    const Feature* set = currentSet(&c);
    if (i >= 0 && i < c) return set[i].name;
    // trailing universal entry
    int u = i - c;
    if (u >= 0 && u < (int)(sizeof(g_featUniversal) / sizeof(g_featUniversal[0])))
        return g_featUniversal[u].name;
    return "?";
}

// Returns a section label when i is the first entry of a Tools section.
// Matched by name so reordering entries can't desync the header.
const char* console::featureSection(int i) {
    static const char* const kFirst[] = {
        "UNLOCK ALL LOOT (variants/camos)", "EXIT: disconnect", "Level 55 (rank)",
        "Restore dvars", "Run custom cmd.txt"
    };
    static const char* const kLabel[] = { "SESSION", "SESSION", "STATS", "UTILITIES", "CUSTOM" };
    const char* name = featureName(i);
    for (int k = 0; k < 5; ++k)
        if (!strcmp(name, kFirst[k])) return kLabel[k];
    return nullptr;
}

static bool execLine(const char* line) {
    if (isIw7()) return console::iw7Exec(line);
    if (!g_Cbuf || !line || !line[0]) return false;
    g_Cbuf(0, line);
    return true;
}

static bool runCmds(const char* p) {
    int count = 0;
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len) {
            char line[256];
            size_t n = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
            memcpy(line, p, n); line[n] = '\0';
            if (execLine(line)) ++count;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return count > 0;
}

bool console::runFeature(int i) {
    if (!console::available()) return false;
    int c = 0;
    const Feature* set = currentSet(&c);
    if (i >= 0 && i < c && isIw7() && !strcmp(set[i].name, "UNLOCK ALL LOOT (variants/camos)")) {
        bool sent = console::iw7UnlockLoot();
        setMessage("ui_unlock_loot: %s", sent ? "set (restart LUI/match)" : "FAILED");
        return sent;
    }
    if (i >= 0 && i < c && isIw7() && !strcmp(set[i].name, "UNLOCK ALL ITEMS (weapons/variants)")) {
        bool on = !iw7::unlockAllItemsActive();
        iw7::applyUnlockAllItems(on);
        setMessage("Item unlock hook: %s", on ? "ON" : "OFF");
        return true;
    }
    if (i >= 0 && i < c) {
        // Direct party-state bypass.
        if (!strcmp(set[i].name, "Dump all GSC (memory scan)")) {
            dumpAllGscMemory();
            setMessage("GSC memory scan started");
            return true;
        }
        bool ok = runCmds(set[i].cmds);
        setMessage("%s: %s", set[i].name, ok ? "OK" : "FAILED");
        return ok;
    }
    // trailing universal entry -> run custom cmd.txt
    int u = i - c;
    if (u == 0) {
        int n = runFile();
        return n >= 0;
    }
    return false;
}

int console::runFile() {
    if (!console::available()) return -1;
    char* data = readWholeFile("/data/DeadOps/cmd.txt", nullptr, 64 * 1024);
    if (!data) { setMessage("cmd.txt not found"); return -1; }
    int count = 0;
    char* p = data;
    while (*p) {
        char* nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        size_t len = strlen(p);
        while (len && (p[len-1] == '\r' || p[len-1] == ' ')) p[--len] = '\0';
        if (len && p[0] != '#' && execLine(p)) ++count;
        if (!nl) break;
        p = nl + 1;
    }
    free(data);
    setMessage("cmd.txt: %d cmd", count);
    return count;
}

// ---- Connected players ----------------------------------------------------
// BO2 client array: global pointer at RVA 0x2793518, 320256-byte records,
// display name at +22456 (verified against the 1.11 decomp). The pointer is
// only allocated while a match is active, so this returns 0 in a lobby.
static constexpr uint64_t kClientArrayGlobalRva = offsets::T6_CLIENT_ARRAY_GLOBAL_RVA;
static constexpr uint64_t kClientRecordSize     = offsets::T6_CLIENT_RECORD_SIZE;
static constexpr uint64_t kClientNameOffset     = offsets::T6_CLIENT_NAME_OFFSET;
static constexpr int      kMaxClients           = 8;

// IW7 can report up to 18 clients in one snapshot, T6 up to 8. Both games
// share this buffer, so size it for the larger count and clamp every writer.
static constexpr int      kIW7MaxClients        = 18;
static constexpr int      kMaxPlayers           = (kIW7MaxClients > kMaxClients) ? kIW7MaxClients : kMaxClients;

static console::PlayerInfo g_players[kMaxPlayers];
static int g_playerCount = 0;

// Caller must hold g_consoleMutex.
static const console::PlayerInfo* playerUnlocked(int i) {
    return (i >= 0 && i < g_playerCount) ? &g_players[i] : nullptr;
}

static void copyGameName(char* dst, size_t cap, uint64_t addr) {
    dst[0] = '\0';
    if (!addr || cap == 0) return;
    uintptr_t a = (uintptr_t)addr;
    if (readableEnd(a, cap) < a + cap) return;
    const char* src = reinterpret_cast<const char*>(addr);
    size_t n = 0;
    for (; n + 1 < cap; ++n) {
        unsigned char c = (unsigned char)src[n];
        if (c == 0) break;
        dst[n] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    dst[n] = '\0';
}

// IW7 client array (from default.elf.c): qword_7ADDC20[18] is an array of 18
// pointers to client_t; count at 0x7ADDCB0. Name at client+1188 (char[32]),
// connection state at client+8 (uint8, >=3 connected, ==5 active).
static constexpr uint64_t kIW7ClientArrayRva = offsets::IW7_CLIENT_ARRAY_RVA;
static constexpr uint64_t kIW7ClientCountRva = offsets::IW7_CLIENT_COUNT_RVA;

// Caller must hold g_consoleMutex. Writes the shared snapshot directly; the
// public refreshPlayers() owns the lock so this never re-locks.
static int refreshPlayersIW7Unlocked() {
    if (!g_gameBase) return 0;

    auto read64 = [](uint64_t addr, uint64_t* out) -> bool {
        return gh_read(out, addr, 8) == 0;
    };
    auto read8 = [](uint64_t addr, uint8_t* out) -> bool {
        return gh_read(out, addr, 1) == 0;
    };

    uint64_t countAddr = g_gameBase + kIW7ClientCountRva;
    int n = 0;
    if (gh_read(&n, countAddr, 4) != 0) return 0;
    if (n <= 0) return 0;
    if (n > kMaxPlayers) n = kMaxPlayers;

    uint64_t arr = g_gameBase + kIW7ClientArrayRva;
    int count = 0;
    for (int i = 0; i < n && count < kMaxPlayers; ++i) {
        uint64_t client = 0;
        if (!read64(arr + (uint64_t)i * 8, &client)) continue;
        if (!hasValidOffset(client)) continue;

        uint8_t state = 0;
        if (!read8(client + 8, &state)) continue;
        if (state < 3) continue; // not connected

        char name[64] = {0};
        if (gh_read(name, client + 1188, sizeof(name) - 1) != 0) continue;
        name[sizeof(name) - 1] = '\0';
        if (!name[0]) continue;

        console::PlayerInfo* p = &g_players[count++];
        strncpy(p->name, name, sizeof(p->name) - 1);
        p->name[sizeof(p->name) - 1] = '\0';
        p->index = i;
        p->active = (state == 5);
    }
    return count;
}

int console::refreshPlayers() {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    g_playerCount = 0;
    if (!g_gameBase) return 0;

    if (isIw7())
        return g_playerCount = refreshPlayersIW7Unlocked();

    uint64_t array = 0;
    if (!safeGameRead(g_gameBase + kClientArrayGlobalRva, &array, sizeof(array)))
        return 0;
    // Heap pointers on ORBIS are low addresses; reject anything implausible.
    if (array < 0x100000ULL || array > 0x90000000ULL) return 0;

    for (int i = 0; i < kMaxClients && g_playerCount < kMaxPlayers; ++i) {
        uint64_t rec = array + (uint64_t)i * kClientRecordSize;
        int state = 0;
        if (!safeGameRead(rec, &state, sizeof(state))) continue;
        if (state < 3) continue; // not connected
        char name[64];
        copyGameName(name, sizeof(name), rec + kClientNameOffset);
        if (!name[0]) continue;
        PlayerInfo* p = &g_players[g_playerCount++];
        strncpy(p->name, name, sizeof(p->name) - 1);
        p->name[sizeof(p->name) - 1] = '\0';
        p->index = i;
        p->active = true;
    }
    return g_playerCount;
}

int console::playerCount() {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    return g_playerCount;
}

const console::PlayerInfo* console::player(int i) {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    return playerUnlocked(i);
}

bool console::playerCopy(int i, PlayerInfo& out) {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    const PlayerInfo* p = playerUnlocked(i);
    if (!p) return false;
    out = *p;
    return true;
}

// Full specialty list verified from the 1.11 build. setPerk takes
// "<playerName> <specialty>" so each one becomes its own console command.
static const char* const kPerks[] = {
    "specialty_armorvest", "specialty_armorpiercing", "specialty_bulletaccuracy",
    "specialty_bulletdamage", "specialty_bulletflinch", "specialty_bulletpenetration",
    "specialty_deadshot", "specialty_delayexplosive", "specialty_detectexplosive",
    "specialty_disarmexplosive", "specialty_extraammo", "specialty_fastads",
    "specialty_fastequipmentuse", "specialty_fastladderclimb", "specialty_fastmantle",
    "specialty_fastmeleerecovery", "specialty_fastreload", "specialty_fasttoss",
    "specialty_fastweaponswitch", "specialty_fireproof", "specialty_flakjacket",
    "specialty_flashprotection", "specialty_gpsjammer", "specialty_grenadepulldeath",
    "specialty_healthregen", "specialty_holdbreath", "specialty_immunecounteruav",
    "specialty_immuneemp", "specialty_longersprint", "specialty_loudenemies",
    "specialty_marksman", "specialty_movefaster", "specialty_noname",
    "specialty_nottargetedbyairsupport", "specialty_pistoldeath",
    "specialty_proximityprotection", "specialty_quickrevive", "specialty_quieter",
    "specialty_reconnaissance", "specialty_rof", "specialty_scavenger",
    "specialty_shellshock", "specialty_showenemyequipment", "specialty_showonradar",
    "specialty_sprintrecovery", "specialty_stalker", "specialty_stunprotection",
    "specialty_twogrenades", "specialty_twoprimaries", "specialty_unlimitedsprint",
};

// IW7 direct player actions via the game's command executor (no host needed).
// Only actions with a real console command are supported here; everything else
// lives in the GSC mod menu (which is where mod options belong).
// Caller must hold g_consoleMutex and supply a snapshot entry it resolved.
static bool iw7PlayerActionUnlocked(const console::PlayerInfo* p, int action) {
    if (!p || !isIw7()) return false;

    char cmd[128];
    if (action == 2) { // Kick
        snprintf(cmd, sizeof(cmd), "kick %s\n", p->name);
    } else {
        setMessageUnlocked("Action only in GSC menu");
        return false;
    }

    bool ok = iw7ExecUnlocked(cmd);
    setMessageUnlocked("Kick -> %s", p->name);
    return ok;
}

bool console::playerGiveAllPerks(int i) {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    const PlayerInfo* p = playerUnlocked(i);
    if (!p) return false;
    if (isIw7()) return iw7PlayerActionUnlocked(p, 1);
    if (!g_Cbuf) return false;
    char cmd[160];
    int sent = 0;
    for (const char* perk : kPerks) {
        snprintf(cmd, sizeof(cmd), "setPerk %s %s", p->name, perk);
        g_Cbuf(0, cmd);
        ++sent;
    }
    setMessageUnlocked("Perks -> %s (%d)", p->name, sent);
    return sent > 0;
}

bool console::playerAction(int i, int action) {
    if (isIw7()) {
        // Resolve under the lock and use the unlocked helper; the T6 branches
        // below call public functions that take the lock themselves, so this
        // branch must not still be holding it.
        std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
        return iw7PlayerActionUnlocked(playerUnlocked(i), action);
    }
    if (action == 1) return playerGiveAllPerks(i);
    if (action == 2) return playerKick(i);
    return false;
}

bool console::playerKick(int i) {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    const PlayerInfo* p = playerUnlocked(i);
    if (!p) return false;
    if (isIw7()) return iw7PlayerActionUnlocked(p, 2);
    if (!g_Cbuf) return false;
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "kick %s", p->name);
    g_Cbuf(0, cmd);
    setMessageUnlocked("Kicked %s", p->name);
    return true;
}

void console::lastMessage(char* out, int cap) {
    std::lock_guard<std::recursive_mutex> lock(g_consoleMutex);
    if (out && cap > 0) { strncpy(out, g_msg, cap - 1); out[cap - 1] = '\0'; }
}
