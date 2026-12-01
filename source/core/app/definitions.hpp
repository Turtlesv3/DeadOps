#pragma once

#include <atomic>

enum game {
    NONE,

    T5_CP,
    T5_MP,

    T6_SP,
    T6_ZM,
    T6_MP,

    T7, // Black Ops 3 (all modes share one ScriptParseTree slot; menu chosen per folder)

    T8, // Black Ops 4 (all modes share one folder/XAsset pool)

    T9, // Black Ops Cold War / CUSA15010 (ScriptParseTree XAsset pool; t9/{zm,mp})

    IW7_ZM, // Infinite Warfare 1.25 (all Zombies maps share one folder)

    // Games using the generic ScriptFile asset loader (see core/main.cpp).
    IW6_SP, IW6_MP,   // Ghosts 1.21
    S1_SP, S1_MP,     // Advanced Warfare 1.24
    H1_SP, H1_MP,     // Modern Warfare Remastered 1.15
    H2,               // MW2 Campaign Remastered 1.00
    S2_SP, S2_MP,     // WWII 1.25
    IW8,              // Modern Warfare 2019 1.67 (DB address found by scan)

    // Hashed asset-name games. script holds the hex hash used as the menu key.
    IW9_MP, JUP_MP, T10_MP,

    // Detected but not injectable (GSC Labs parity); no asset target/DB offset.
    IW9_SP, JUP_SP, T10_SP,
    S4,        // Vanguard 1.27
    IW7_MP,    // Infinite Warfare multiplayer
};

struct gameInfo {
    game id;
    const char* label;
    uint64_t detect;
    uint64_t DB_FindXAssetHeader;
    const char* script;
    const char* folder;
    uint64_t pmemAlloc; // PMem_AllocFromSource_NoDebug, generic ScriptFile games
    const char* detectMarker = "ui_multiplayer"; // string checked at detect RVA
};

// Per-mode folder layout: each mode has its own subfolder under the game
// folder (e.g. t6/{sp,zm,mp}), like IW7/t7. Detection still picks the mode via
// module name, then g_game->folder points at that mode's subfolder.
inline constexpr gameInfo gameTable[] = {
    { T5_CP, "T5_CP", 0x6E0556, 0x161A80, "maps/gametypes/cmp.gsc",              "/data/DeadOps/t5/sp", 0 },
    { T5_MP, "T5_MP", 0x761B3B, 0x1CEA30, "maps/mp/gametypes/_clientids.gsc",    "/data/DeadOps/t5/mp", 0 },

    // T6 detect offsets = ELF VA of "ui_multiplayer" (verified from BO2 1.11 ELFs).
    { T6_SP, "T6_SP", 0x8152C3, 0x1A6030, "maps/_callbacksetup.gsc",             "/data/DeadOps/t6/sp", 0 },
    { T6_ZM, "T6_ZM", 0x952FC4, 0x1BE980, "maps/mp/gametypes_zm/_clientids.gsc", "/data/DeadOps/t6/zm", 0 },
    { T6_MP, "T6_MP", 0x956564, 0x1BE980, "maps/mp/gametypes/_clientids.gsc",    "/data/DeadOps/t6/mp", 0 },

    // T7 / BO3 1.33. One injector for all modes — SP/ZM/MP share the same
    // ScriptParseTree slot; only the compiled menu differs (t7/{sp,zm,mp}/).
    { T7, "T7", 0x000000, 0x8591B0, "", "/data/DeadOps/t7", 0 },

    // T8 / BO4. Offsets are version-specific; XAsset pool is resolved at runtime.
    { T8, "T8", 0x000000, 0xDB6F40, "", "/data/DeadOps/t8", 0 },

    // T9 / Black Ops Cold War (CUSA15010). ScriptParseTree XAsset pool; resolved
    // via config offset or sigscan. Per-mode folders t9/{zm,mp}.
    { T9, "T9", 0x000000, 0x000000, "", "/data/DeadOps/t9", 0 },

    // IW7 / Infinite Warfare 1.25. Injection is configured through
    // /data/DeadOps/iw7/iw7_offsets.ini (loader hook + script zone + hashes).
    { IW7_ZM, "IW7_ZM", 0x000000, 0x000000, "", "/data/DeadOps/iw7", 0 },

    // Generic ScriptFile games. detect = VA of the "Multiplayer"/"IsMultiplayer"
    // marker; script = engine asset name; pmemAlloc = PMem allocator VA.
    { IW6_SP, "IW6_SP", 0x706FDA, 0x1A1250, "988",   "/data/DeadOps/iw6/sp", 0x39E8C0 },
    { IW6_MP, "IW6_MP", 0x8251D7, 0x25FC10, "1499",  "/data/DeadOps/iw6/mp", 0x4820B0 },
    { S1_SP,  "S1_SP",  0x6949BB, 0x1981F0, "42299", "/data/DeadOps/s1/sp",  0x3B6A40 },
    { S1_MP,  "S1_MP",  0x80B0E7, 0x2A4570, "42918", "/data/DeadOps/s1/mp",  0x534F40 },
    { H1_SP,  "H1_SP",  0x95E106, 0x2F4C30, "42309", "/data/DeadOps/h1/sp",  0x640000 },
    { H1_MP,  "H1_MP",  0xB991A9, 0x5B6590, "42928", "/data/DeadOps/h1/mp",  0x8C69A0 },
    { H2,     "H2",     0x946DEE, 0x336480, "42312", "/data/DeadOps/h2",     0x654180 },

    // In-place ScriptFile replacement: no PMem allocator offset is published
    // for these builds, so the original asset's pointers are repointed at
    // process-local buffers instead.
    { S2_SP,  "S2_SP",  0xB97652, 0x546840, "709",   "/data/DeadOps/s2/sp", 0 },
    { S2_MP,  "S2_MP",  0xFD7939, 0x323440, "1262",  "/data/DeadOps/s2/mp", 0 },
    { IW8,    "IW8",    0x19EB26C, 0x0,     "1892",  "/data/DeadOps/iw8",   0 },

    // Hashed ScriptFile games: DB address comes from the scanner; the menu key
    // is the 64-bit asset hash (also the on-disk filename).
    { IW9_MP, "IW9_MP", 0x2E6ACB7, 0x0, "6F294F32B60C71F4", "/data/DeadOps/iw9/mp", 0 },
    { JUP_MP, "JUP_MP", 0x2C3A5EA, 0x0, "732DFDE13310CF8B", "/data/DeadOps/jup/mp", 0 },
    { T10_MP, "T10_MP", 0x2C55743, 0x0, "31FCFD26E002B5AD", "/data/DeadOps/t10/mp", 0 },
    { IW9_SP, "IW9_SP", 0x2BB28A0, 0x0, "", "/data/DeadOps/iw9/sp", 0, "MultiProgress" },
    { JUP_SP, "JUP_SP", 0x2BF4006, 0x0, "", "/data/DeadOps/jup/sp", 0, "MultiProgress" },
    { T10_SP, "T10_SP", 0x29C4CB3, 0x0, "", "/data/DeadOps/t10/sp", 0, "MultiProgress" },
    { S4, "S4", 0x2620BA2, 0x0, "", "/data/DeadOps/s4", 0, "MultiProgress" },
    { IW7_MP, "IW7_MP", 0x1364BAB, 0x0, "", "/data/DeadOps/iw7/mp", 0, "IsMultiplayer" },
};

extern const gameInfo* g_game;

inline bool isT5() {
    return g_game && g_game->id >= T5_CP && g_game->id <= T5_MP;
}

inline bool isT6() {
    return g_game && g_game->id >= T6_SP && g_game->id <= T6_MP;
}

inline bool isT7() {
    return g_game && g_game->id == T7;
}

inline bool isT8() {
    return g_game && g_game->id == T8;
}

inline bool isT9() {
    return g_game && g_game->id == T9;
}

inline bool isIw7() {
    return g_game && (g_game->id == IW7_ZM || g_game->id == IW7_MP);
}

inline bool isGenericLegacy() {
    return g_game && g_game->id >= IW6_SP && g_game->id <= IW8;
}

inline bool isHashedLegacy() {
    return g_game && g_game->id >= IW9_MP && g_game->id <= T10_MP;
}

enum assetType {
    ASSET_RAWFILE_T5 = 0x24,
    ASSET_SCRIPTPARSETREE_T6 = 0x31,
    ASSET_SCRIPTPARSETREE_T7 = 0x36,
};

struct rawFileData {
    int32_t inflatedSize;
    int32_t compressedSize;
};

struct xAsset {
    const char* name;
    int32_t len;
    const char* buffer;
};

typedef xAsset rawFile;
typedef xAsset scriptParseTree;

// ScriptFile layout shared by the generic legacy asset loader (IW6/S1/H1/H2).
struct legacyScriptFile {
    const char* name;
    int32_t compressedLen;
    int32_t len;
    int32_t bytecodeLen;
    const char* buffer;
    unsigned char* bytecode;
};

// Hashed-name layout used by MWII/MWIII/BO6 script assets.
struct hashedScriptFile {
    uint64_t hash;
    int32_t compressedLen;
    int32_t len;
    int32_t bytecodeLen;
    const char* buffer;
    unsigned char* bytecode;
};

inline constexpr uint64_t GSC_MAGIC_T6 = 0x06000A0D43534780ull;

// T7/BO3 uses four arguments; extra args are ignored by T5/T6 originals.
using DB_FindXAssetHeader_t = void* (*)(int, const char*, bool, int);
inline DB_FindXAssetHeader_t DB_FindXAssetHeader_s;

// When true, DB_FindXAssetHeader dumps every loaded T6 scriptparsetree asset
// to /data/DeadOps/dump/<name>.gscc as it is requested.
inline std::atomic<bool> g_dumpGsc{false};

// Scan all readable game memory for compiled GSC blobs and dump every one
// (including scripts loaded before our hook and ones never requested).

// Force the T5/T6 script cache to miss so the next asset request re-reads and
// recompiles from disk. Call before/after an inject when files changed.
void invalidateScriptCache();
