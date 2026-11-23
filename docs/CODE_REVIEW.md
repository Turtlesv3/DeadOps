# DeadOps code review — Nov 19 2026 (historical)

Full pass over `source/core`, `source/inject`, `source/detour`, config examples,
and the build. Findings ranked by severity. Each has file:line and a fix.

> **Status as of Nov 23 2026:** file paths below predate the source reorg; read
> `source/core`, `source/games/*`, `source/detour`, `source/platform` instead.
> H1/H3 were fixed as recorded. Since then: retired-buffer rings replaced the
> immediate frees in T7 (`games/t7/t7_spt.cpp`) and T9 (`games/t9/t9_xasset.cpp`);
> T9 reads now verify address readability; T7's byte scan no longer double-advances;
> empty `inject.conf` results are cached; stale comments, mojibake, README paths,
> the auto-detect table, and the build's unconditional FTP upload were cleaned up.
> **Still open:** C1 (T7 slot is build-specific — now configurable via `slot=`),
> C2 (fake DLC mounts), C3 (mismatched `_clientids.gsc`). The repo reorg is now
> committed. No console verification was done for these changes.

## CRITICAL — likely causes of current symptoms

### C1. T7 (BO3) SPT slot is a single hardcoded address, and the comment contradicts it
`inject/t7_spt.cpp:35-37`
```cpp
static constexpr uint64_t kSlotCandidates[] = {
    0x547EEF0ULL,   // absolute (0x1496FD0 reference)
};
```
- Only ONE candidate. The code comment says the reference RVA is `0x1496FD0`
  which + base `0x400000` = `0x1896FD0`, but the candidate is `0x547EEF0`
  (= base + `0x507EEF0`). The two disagree by ~0x3F0.
- The slot is **build-specific**. With `BO3Update Modded.pkg` the slot is almost
  certainly at a different address, so `resolveSlot()` fails → `inject()` fails
  with "slot not found" → "not injecting properly".
- **Fix:** make the slot address configurable in an ini (`spt_slot=` hex, accept
  both absolute and base-relative), and add several candidate addresses. Best:
  find the correct address live via ps4debug (scan for a `ScriptParseTree` whose
  `name` starts with `scripts/` and whose buffer is non-null), then hardcode/
  configure it. Note `detect()` already scans for the marker string safely —
  re-use that approach to find the pointer that references it.

### C2. DLC hooks report non-existent mount points → likely BO2 menu crash
`inject/dlc_unlock.cpp` — `sceAppContentAddcontMount_h` returns `/app0/dlc00..02`.
Those paths don't exist. When the game loads its menu/asset list it may query
addcont info and attempt to mount/read those paths. Combined with three fake
entitlements, this can fault during menu load.
Also `sceAppContentGetAddcontInfoList_h` / `GetEntitlementInfoList_h` write
`g_dlcCount` entries into the caller buffer assuming the SDK struct layout in
this file matches the game's — any layout mismatch corrupts the caller's array.
- **Fix:** guard the mount hook to return the real game path or `NOT_FOUND`, and
  reduce the fake list to only the Season Pass. Test by disabling DLC hooks
  (`dlcunlock::init()` in main.cpp:448) and reloading — if the crash stops,
  confirmed.

### C3. Injected GSC is compiled for a different build → likely BO2 menu crash
`/data/DeadOps/t6_zm/_clientids.gsc` is now 212,179 bytes (was 224,837), compiled
by `GSCLabs_Compiler-main`. `_clientids.gsc` is the exact script the game runs
when loading the ZM menu. Bytecode/opcodes are version-specific; a script built
for a different 1.11 sub-build passes the `GSC_MAGIC_T6` check (which only checks
the 8-byte header) but faults on execution.
- **Fix:** restore the previously-working 224,837-byte script, or recompile from
  source against this game build. Add a version field check beyond the magic.

## HIGH — real bugs that can cause misbehaviour

### H1. `g_game` is mutated from the asset-detour thread without synchronisation
`core/main.cpp:311-317` (`GameGuard` inside `t6LoadScript`) temporarily swaps the
global `g_game` to T6_ZM/T6_MP based on the requested asset name. This runs inside
`DB_FindXAssetHeader_h` on arbitrary game threads. Meanwhile `overlay.cpp` and
`menu.cpp` read `g_game` from the render thread and pad thread with no lock
(e.g. `overlayStatus`, `isT6()` in `start_thread`, `dumpDiagnostics`).
- Result: a render frame or input tick can observe `g_game` mid-swap → wrong
  folder/game label, and `isT6()` checks race. Low crash risk, high confusion risk.
- **Fix:** don't mutate the global; pass the desired `gameInfo*` into
  `findScriptOverride`/`t6LoadScript` explicitly.

### H2. `freeScriptOverrides()` uses `isT6()` at shutdown after GameGuard restores
`core/main.cpp:486-503`. Because `GameGuard` restores `g_game` on every return,
`g_game` should still be the detected game, so `isT6()` is normally correct — but
if detection fell back to T6_ZM while the real game was T7/T8 (or force_game
mismatch), T7/T8 overrides would be freed with the wrong allocator. Low impact.

### H3. `CFG_CBUFRVA` preset `0x1A0` is a bogus value
`core/overlay.cpp:271`: presets `{ 0, 0x368880, 0x368800, 0x1A0 }`. `0x1A0` can
never be a Cbuf_AddText RVA; selecting it yields a near-null pointer → `console::init`
returns false and all Tools features silently no-op.
- **Fix:** remove `0x1A0`; add only real verified RVAs (T6 ZM `0x368880`,
  INFARCTED build `0x368490`).

### H4. T7 `inject.conf` `target=` key ignored by the T7 parser
`inject/t7_spt.cpp:parseConfFile` only reads `name`, `file.data`, `file_data`.
The user's config has `target=scripts/shared/clientids_shared.gsc` + `file.data=...`.
`target` is silently ignored — harmless for T7 (slot-based, not asset-name-based),
but misleading. `core/main.cpp:loadInjectConf` *does* read `target` for T5/T6.
- **Fix:** document that T7 ignores `target`, or use it as the entry name.

### H5. FOV `enforce()` issues a GoldHEN syscall every frame when value drifts
`inject/fov.cpp:155-162`. If another menu continuously writes a different FOV,
this writes back via `gh_write` (syscall 500) every render frame. Not a crash, but
pointless load and potential contention. Acceptable as-is; note only.

### H6. `resolveLibraryExport()` comment says "5 args" but code passes 6
`core/utilities.cpp:8-17`. Cosmetic, but the comment is wrong. The 6-arg call works
(verified: DLC hooks resolved), so update the comment.

## MEDIUM / cleanup

- `core/menu.cpp:252-255` comment mentions a "180 ms grace window" but no such
  window is implemented — stale comment.
- `core/main.cpp:95` — `isScriptName(key)` used as a catch-all in `loadInjectConf`;
  any key ending `.gsc/.csc/.gscc` becomes a mapping. Fine, but `target=` with a
  `.gsc` value on T7 would also create a T5/T6-style mapping that T7 ignores.
- `unfself.py` / `make_fself.py` are dev tools in `source/tools/` and get compiled
  into nothing; fine. `docs/` has good reference material — keep.
- No `module_stop` detach of the DLC/AppContent hooks if `g_installed` is false —
  fine.
- `findDbFindXAssetHeader` scans readable pages via direct dereference
  (`core/utilities.cpp:567-593`) — safe because protection is checked, but note
  it uses the plugin's own mapping, not proc_rw. Correct for an in-process plugin.

## What is CORRECT and should be kept

- GSC magic `0x06000A0D43534780` matches the actual compiled files (verified).
- `GameGuard` pattern for per-asset game switching is sound (except H1).
- Detour engine (abs64/rel32, reloc fixups, verified writes) is solid — all hooks
  in the logs installed cleanly.
- Weak-stub symbol resolution for AppContent and `scePadReadState` works.
- FOV startup fix (store desired value, apply on resolve) is correct.
- Config save/load handles touch binds, analog toggle, FOV lock correctly.
- `dumpDiagnostics()` gives a clean runtime snapshot on console.

## Fixes applied (Nov 19)
- **H1 FIXED**: removed the `GameGuard` global-mutation in `t6LoadScript`. The
  per-asset game entry is now a local `const gameInfo*` passed explicitly through
  `findScriptOverride`/`scriptFileExists`/`scriptPath`. `g_game` is read-only
  after detection — no more detour-thread vs overlay/pad race.
- **H3 FIXED**: bogus `0x1A0` Cbuf preset removed; presets now
  `{ 0, 0x368880, 0x368490 }`.
- **Per-game isolation**: `start_thread` dispatch is now strict — `isT7` → SPT
  swap, `isT8` → XAsset pool, `isT5||isT6` → DB detour, else NO injector.
  Console/Cbuf init is `isT6()`-gated (the `0x368880` RVA is T6-only and would
  resolve a bogus address on T5/T7/T8). `overlayDefaultConfig` sets cbufRva
  only for T6_ZM. Each game now uses ONLY its own injection method.
- T7 changes reverted (user focused on T5/T6).

## Remaining (not changed — DLC works, BO3 deferred)
- C2/C3 (BO2 menu crash): fake DLC add-content + a different-build `_clientids.gsc`.
- C1 (BO3 slot): still the single hardcoded `0x547EEF0`.

## Verification
`ORBIS_Release/DeadOps.sprx` rebuilt clean (2,478,453 bytes) and FTP'd to console.
