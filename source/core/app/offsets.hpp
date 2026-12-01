#pragma once

// Central offset table. Every value below is an RV off the game module base
// unless the name says ADDR (absolute) or SLOT (client-field slot).
//
// Provenance: verified against the CUSA57548 BO2 1.11 ELF and the IW7 1.25
// ELF in the IDB. Values that are version-specific must be overridden through
// deadops.ini before use; the constants here are defaults only.
//
// Do not scatter raw hex through the logic. Add a named constant here with a
// comment naming the game/build it was verified against, then reference it.

#include <stdint.h>

namespace offsets {

// T6 / BO2 1.11 - command executor.
inline constexpr uint64_t T6_CBUF_ADDTEXT_RVA   = 0x368880ULL; // codzm: sub_768880
inline constexpr uint64_t T6_CBUF_MP_RVA        = 0x368620ULL; // codmp: sub_768620
inline constexpr uint64_t T6_CBUF_ALT_RVA       = 0x368490ULL; // legacy build variant
// eboot (T6_SP) issues every console command through sub_761850; there is no
// sub_768880 in the single-player module. Wrong SP RVA crashed mode commands.
inline constexpr uint64_t T6_CBUF_SP_RVA        = 0x361850ULL; // IDA sub_761850 - 0x400000

// T6 / BO2 1.11 - party / force-start path.
inline constexpr uint64_t T6_PARTY_MODE_FN_RVA   = 0x36F230ULL;

// IW7 / Infinite Warfare 1.25 - absolute addresses from the IDB.
inline constexpr uint64_t IW7_CBUF_ADDR        = 0x1107B80ULL;
inline constexpr uint64_t IW7_CGFOV_SLOT       = 0x1FD3FD8ULL;
inline constexpr uint64_t IW7_MAPNAME_SLOT     = 0x3E9A6E8ULL;

} // namespace offsets
