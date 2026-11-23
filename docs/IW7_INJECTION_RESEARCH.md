# IW7 (Infinite Warfare 1.25, PS4 CUSA04762) GSC injection — SOLVED

All-in-one injection from DeadOps.sprx (no PC-side injector required). Works on
all five Zombies maps. Confirmed on-console 2026-11-20.

## How it works (recovered by MITM-ing the MAG injector's RPC traffic)

The MAG injector is a PC tool talking to ps4debug, but its addresses are real
game addresses, so the mechanism was recovered by proxying port 744 and
decoding every RPC packet. The key discovery: **MAG does not patch the real
asset struct**. It intercepts the asset-lookup call site and returns a *fake
asset header* pointing at our injected bytecode. Patching the real asset never
worked — that was the dead end.

### Addresses (CUSA04762 / IW 1.25, dump VA base 0x400000, runtime slide normally 0)

| Item | Value |
|---|---|
| Loader call site hooked | `0x11819AC`, original bytes `E8 8F 81 DB FF` (`call 0xF39B40`) |
| Original lookup function | `0xF39B40` (DB_FindXAssetHeader, type in rax result) |
| Hash table | `0x5C56450` (0x19C00 uint32 bucket heads) |
| Entry array | `0x5A500C8` (20-byte entries: +0 asset ptr, +8 next, +0x11 type) |
| Script asset type | `0x30` |
| Spaceland anchor asset | `0x38A8640`, name `2697`, hash `0x02BBF492` |
| Fake-header block | `0x8000` (mmap MAP_FIXED, 128 KB) |
| Bytecode staging | `0x1A1AFF8000` (mmap MAP_FIXED, 16 KB) |

### The detour (disassembled from MAG's detour bytes at 0x8080)

```
call  <real 0xF39B40>          ; do the real lookup
test  rax, rax ; je done
mov   rcx, [rax]               ; returned asset's name pointer
compare name to accepted list ("3921", "cp_zmb_precache", ...)
jne   done
rep movsb                      ; re-copy original bytecode to staging
mov   rax, 0x8000              ; RETURN OUR FAKE HEADER
ret
```

DeadOps reimplements this as a C++ hook installed on the call site via a
low-address abs-jmp trampoline at `0x8080`.

### Fake header layout (block at 0x8000)

| Offset | Field | Value |
|---|---|---|
| +0x00 | name pointer | -> block+0x40 (set to matched script name) |
| +0x08 | compressed size | 4350 |
| +0x0C | uncompressed size | 16121 |
| +0x10 | bytecode size | 14206 |
| +0x18 | compressed buffer ptr | block+0x180 |
| +0x20 | bytecode ptr | staging `0x1A1AFF8000` |
| +0x40 | accepted-name list | numeric ID / path strings |
| +0x80 | detour trampoline | `FF 25 00 00 00 00 <abs64 hook>` |
| +0x1280 | HUD-text cleanup helper | 198 bytes |
| +0x1380 | HUD-text create helper | 61 bytes |
| +0x180 | compressed menu buffer | gscbin compressed section |
| +0x1480 | master bytecode copy | 14206 bytes (re-copied each load) |

The two HUD helpers (extracted byte-for-byte from MAG's block) plus 7 NOP
patches and 2 jump patches are MAG's "Textes IW" / stats fixes. They are applied
as 9 extra patches and restored on unload. They make custom in-match text labels
(name/design) render fully.

## Precaches: detected dynamically by signature, not hardcoded

Each map's precache script is a tiny empty stub:
**comp=16, raw=8, code=3** (header +0x08/+0x0C/+0x10). Because it has no
functions, replacing it cannot cause "unknown function" errors — that crash
came from trying to replace scripts that DO have functions (main map script,
`*_vo`, etc.).

The hook substitutes on **any looked-up script with this exact signature**, so
it works on every map with no per-map IDs:

| Map | Precachename observed | Kind |
|---|---|---|
| Zombies in Spaceland | `3921` / `cp_zmb_precache` | numeric |
| Rave in the Redwoods | `3919` | numeric |
| Shaolin Shuffle | `scripts/cp/maps/cp_disco/cp_disco_precache` | path |
| Attack of the Radioactive Thing | `scripts/cp/maps/cp_town/cp_town_precache` | path |
| The Beast from Beyond | `scripts/cp/maps/cp_final/cp_final_precache` | path |

`discover()` now scans the whole asset table and reports every tiny stub with
its real name/hash (`[IW7-DISC] PRECACHE '<name>' ...`). Only scripts currently
loaded appear; the rest show up as their map loads.

## Name hash function (recovered from the dump)

```
h = 0x30
for each char c of lowercase(name) with '\\' -> '/':
    h = (h * 31 + c) & 0xFFFFFFFF
bucket = h % 0x19C00
```

Verified: `2697` -> `0x02BBF492`; `scripts/cp/maps/cp_zmb/cp_zmb_precache` ->
`0xEB180C9C`. Note the game keys scripts by numeric IDs; the path hashes are
generally NOT in the asset table, which is why path-hash lookups fail.

## Unload / restore

`unapply()` restores the original `E8 8F 81 DB FF` call bytes (hardcoded, since
a stale hook must never be recorded as "original"), restores all 9 extra
patches, and frees the slot. Effect takes hold the next match (a parsed GSC
script cannot be un-parsed mid-match) — same as MAG's Retrait.

## Status

- [x] All-in-one DeadOps injection (no external tools)
- [x] Menu renders fully (HUD text patches)
- [x] Clean unload
- [x] All 5 Zombies maps
- [x] Dynamic precache detection (no hardcoded IDs)

## Files

- `source/games/iw7/iw7_spt.{h,cpp}` — implementation
- `config/iw7_offsets.ini.example` — address config
- `config/iw7_inject.conf.example` — script config
