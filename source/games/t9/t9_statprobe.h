#pragma once

#include <stdint.h>

namespace t9_statprobe
{
    // Opt-in via /data/DeadOps/deadops.ini [probe]:
    //   statprobe=1  -> poll the statresponse status globals (read-only, safe).
    // The prematch-validator detour was removed after it crashed T9 at map load;
    // statprobe_hook is ignored. Output: /data/DeadOps/statprobe.txt.
    void init(uint64_t base);
    void shutdown();
}
