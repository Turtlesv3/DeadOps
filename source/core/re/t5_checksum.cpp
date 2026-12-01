#include "../app/headers.hpp"
#include "detour.hpp"
#include "t5_checksum.hpp"
#include "t5_checksum_table.hpp"

#include <cstring>

// GSC_Labs_SPRX: T5_MP Scr_GetChecksum at 0x479340, Dvar_GetString at 0x3C5670.
// Both are RVAs off the rebased game module.
static constexpr uint64_t T5_MP_SCR_GETCHECKSUM_RVA = 0x479340ULL;
static constexpr uint64_t T5_MP_DVAR_GETSTRING_RVA  = 0x3C5670ULL;

using Scr_GetChecksum_t = uint64_t (*)(uint32_t* out, uint32_t inst);
using Dvar_GetString_t = const char* (*)(const char* name);

static Scr_GetChecksum_t Scr_GetChecksum_s = nullptr;
static Dvar_GetString_t dvarGetString = nullptr;

declareDetour(Scr_GetChecksum)

static const T5ChecksumEntry* findChecksum(const char* map, const char* gametype)
{
    if (!map || !gametype)
        return nullptr;

    for (const auto& entry : g_t5Checksums)
    {
        if (!strcmp(entry.map, map) && !strcmp(entry.gametype, gametype))
            return &entry;
    }
    return nullptr;
}

uint64_t Scr_GetChecksum_h(uint32_t* out, uint32_t inst)
{
    uint64_t result = Scr_GetChecksum_s ? Scr_GetChecksum_s(out, inst) : 0;

    if (!out || !dvarGetString)
        return result;

    // The retail hook only rewrites server-instance lookups. Client instances
    // keep their real checksums so we do not desync the other side.
    const uint32_t SCRIPTINSTANCE_SERVER = 0;
    if (inst != SCRIPTINSTANCE_SERVER)
        return result;

    const char* map = dvarGetString("ui_mapname");
    const char* gametype = dvarGetString("g_gametype");
    const T5ChecksumEntry* entry = findChecksum(map, gametype);
    if (!entry)
        return result;

    out[0] = entry->checksum;
    out[1] = entry->programLen;
    return result;
}

bool t5_checksum::init(uint64_t base)
{
    (void)base;

    if (!g_game || g_game->id != T5_MP)
        return false;

    uint64_t target = rebaseAddress(T5_MP_SCR_GETCHECKSUM_RVA);
    uint64_t dvarFn = rebaseAddress(T5_MP_DVAR_GETSTRING_RVA);
    if (!hasValidOffset(target) || !hasValidOffset(dvarFn))
    {
        DO_WARN("t5checksum", "invalid offset(s) checksum=0x%llX dvar=0x%llX",
                (unsigned long long)target, (unsigned long long)dvarFn);
        return false;
    }

    dvarGetString = reinterpret_cast<Dvar_GetString_t>(dvarFn);
    createDetour(Scr_GetChecksum, target);

    bool ok = Scr_GetChecksum_s != nullptr;
    if (ok)
        DO_INFO("t5checksum", "hooked Scr_GetChecksum (%u map/gametype pairs)",
                (unsigned)(sizeof(g_t5Checksums) / sizeof(g_t5Checksums[0])));
    else
        DO_ERR("t5checksum", "Scr_GetChecksum hook failed");

    return ok;
}

void t5_checksum::shutdown()
{
    removeDetour(Scr_GetChecksum);
    dvarGetString = nullptr;
}
