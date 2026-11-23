#pragma once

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
};

struct gameInfo {
    game id;
    const char* label;
    uint64_t detect;
    uint64_t DB_FindXAssetHeader;
    const char* script;
    const char* folder;
};

// Per-mode folder layout: each mode has its own subfolder under the game
// folder (e.g. t6/{sp,zm,mp}), like IW7/t7. Detection still picks the mode via
// module name, then g_game->folder points at that mode's subfolder.
inline constexpr gameInfo gameTable[] = {
    { T5_CP, "T5_CP", 0x6E0556, 0x161A80, "maps/gametypes/cmp.gsc",              "/data/DeadOps/t5/sp" },
    { T5_MP, "T5_MP", 0x761B3B, 0x1CEA30, "maps/mp/gametypes/_clientids.gsc",    "/data/DeadOps/t5/mp" },

    // T6 detect offsets = ELF VA of "ui_multiplayer" (verified from BO2 1.11 ELFs).
    { T6_SP, "T6_SP", 0x8152C3, 0x1A6030, "maps/_callbacksetup.gsc",             "/data/DeadOps/t6/sp" },
    { T6_ZM, "T6_ZM", 0x952FC4, 0x1BE980, "maps/mp/gametypes_zm/_clientids.gsc", "/data/DeadOps/t6/zm" },
    { T6_MP, "T6_MP", 0x956564, 0x1BE980, "maps/mp/gametypes/_clientids.gsc",    "/data/DeadOps/t6/mp" },

    // T7 / BO3 1.33. One injector for all modes — SP/ZM/MP share the same
    // ScriptParseTree slot; only the compiled menu differs (t7/{sp,zm,mp}/).
    { T7, "T7", 0x000000, 0xC591B0, "", "/data/DeadOps/t7" },

    // T8 / BO4. Offsets are version-specific; XAsset pool is resolved at runtime.
    { T8, "T8", 0x000000, 0xDB6F40, "", "/data/DeadOps/t8" },

    // T9 / Black Ops Cold War (CUSA15010). ScriptParseTree XAsset pool; resolved
    // via config offset or sigscan. Per-mode folders t9/{zm,mp}.
    { T9, "T9", 0x000000, 0x000000, "", "/data/DeadOps/t9" },

    // IW7 / Infinite Warfare 1.25. Injection is configured through
    // /data/DeadOps/iw7/iw7_offsets.ini (loader hook + script zone + hashes).
    { IW7_ZM, "IW7_ZM", 0x000000, 0x000000, "", "/data/DeadOps/iw7" },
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
    return g_game && g_game->id == IW7_ZM;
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

inline constexpr uint64_t GSC_MAGIC_T6 = 0x06000A0D43534780ull;

// T7/BO3 uses four arguments; extra args are ignored by T5/T6 originals.
using DB_FindXAssetHeader_t = void* (*)(int, const char*, bool, int);
inline DB_FindXAssetHeader_t DB_FindXAssetHeader_s;

// When true, DB_FindXAssetHeader dumps every loaded T6 scriptparsetree asset
// to /data/DeadOps/dump/<name>.gscc as it is requested.
inline bool g_dumpGsc = false;

// Scan all readable game memory for compiled GSC blobs and dump every one
// (including scripts loaded before our hook and ones never requested).
void dumpAllGscMemory();
