#pragma once

#include <stdint.h>

namespace t9_statprobe
{
    // Opt-in via /data/DeadOps/deadops.ini [probe]:
    //   statprobe=1  -> poll the statresponse status globals (read-only, safe).
    void init(uint64_t base);
    void shutdown();
}
