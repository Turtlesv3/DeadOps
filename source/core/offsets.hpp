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
inline constexpr uint64_t T6_CBUF_ADDTEXT_RVA   = 0x368880ULL;
inline constexpr uint64_t T6_CBUF_ALT_RVA       = 0x368490ULL; // legacy build variant
inline constexpr uint64_t T6_CBUF_SP_RVA        = 0x3676A0ULL; // CUSA57548 1.10 single-player

// T6 / BO2 1.11 - party / force-start path.
inline constexpr uint64_t T6_PARTY_MODE_FN_RVA   = 0x36F230ULL;
inline constexpr uint64_t T6_READY_COUNT_FN_RVA  = 0x1352E0ULL;
inline constexpr uint64_t T6_PLAYER_COUNT_FN_RVA = 0x1340B0ULL;
inline constexpr uint64_t T6_PARTY_STATE_FLAGS_RVA = 0x242F158ULL;
inline constexpr uint64_t T6_PARTY_STRUCT_PTR_RVA  = 0x1095FA8ULL;

// T6 / BO2 1.11 - connected client array and name layout.
inline constexpr uint64_t T6_CLIENT_ARRAY_GLOBAL_RVA = 0x2793518ULL;
inline constexpr uint64_t T6_CLIENT_RECORD_SIZE      = 320256ULL;
inline constexpr uint64_t T6_CLIENT_NAME_OFFSET      = 22456ULL;

// IW7 / Infinite Warfare 1.25 - absolute addresses from the IDB.
inline constexpr uint64_t IW7_CBUF_ADDR        = 0x1107B80ULL;
inline constexpr uint64_t IW7_CGFOV_SLOT       = 0x1FD3FD8ULL;
inline constexpr uint64_t IW7_CLIENT_ARRAY_RVA = 0x3ADDC20ULL; // 0x7ADDC20 - 0x400000
inline constexpr uint64_t IW7_CLIENT_COUNT_RVA = 0x3ADDCB0ULL; // 0x7ADDCB0 - 0x400000
inline constexpr uint64_t IW7_MAPNAME_SLOT     = 0x3E9A6E8ULL;

} // namespace offsets
