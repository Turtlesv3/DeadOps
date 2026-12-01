#pragma once

#include <stdint.h>

// BO1 T5_MP script-checksum override for injected client scripts.
// Keeps injected _clientids.gsc from being rejected by retail checksum checks.
namespace t5_checksum
{
    bool init(uint64_t base);
    void shutdown();
}
