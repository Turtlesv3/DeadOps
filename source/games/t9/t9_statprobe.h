#pragma once

#include <stdint.h>

namespace t9_statprobe
{
    // Opt-in via /data/DeadOps/overlay.ini:
    //   statprobe=1          -> poll the statresponse status globals (read-only, safe)
    //   statprobe_hook=1     -> also detour sub_993580 (prematch validator) to log
    //                           accept/reject. Crashes the game if the prototype
    //                           ever drifts from CUSA15010 v1.42; leave off first.
    // Output: /data/DeadOps/statprobe.txt (and [STATPB] lines in log.txt).
    void init(uint64_t base);
    void shutdown();
}
