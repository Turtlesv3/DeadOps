# DeadOps

Load your own GSC scripts in **Black Ops**, **Black Ops II**, **Black Ops III**, and **Black Ops 4** on PS4/PS5.

For T5/T6 you don't need to compile anything — just drop your plain `.gsc` file in the right folder.

For T7/BO3 and T8/BO4 you must supply **already-compiled** `.gsc`/`.gscc` files (DeadOps only bundles the T6 compiler).

---

## Building from source

Open `source/DeadOps.sln` with the ORBIS SDK installed. No paths are baked in:

- Set `SCE_ORBIS_SDK_DIR` to your SDK root, or set the MSBuild property `OrbisSdkRoot` in a local user property sheet. The build stops with a clear message if neither is set.
- `source/compiler/build.sh` also reads `SCE_ORBIS_SDK_DIR`.
- Auto-upload is configured locally: copy `source/tools/upload_local.conf.example` to `upload_local.conf` in the same folder and set your console address. That file is gitignored, so your console details never enter the repo. `DEADOPS_PS4_HOST`, `DEADOPS_PS4_HOST2` and `DEADOPS_PS4_FTP_PORT` override it. Without either, the build simply skips the upload.

The post-build step always signs the PRX into `DeadOps.sprx`; the upload runs automatically when a console is configured.

---

## Setup

1. Copy `DeadOps.sprx` to `/data/DeadOps/` on your console.
2. Load `DeadOps.sprx` into the game with your preferred SPRX loader.
3. Place your script in the folder for the current game. (See the table below)
4. Start a match. (**You can just edit and reload the match with changes at any time**)

## Where To Put Your Script?

Each mode has its own subfolder (like IW7 / T7), so you can keep separate menus per mode.

| Game | Folder | File Name |
|---|---|---|
| Black Ops II Campaign | `/data/DeadOps/t6/sp/` | `_callbacksetup.gsc` |
| Black Ops II Zombies | `/data/DeadOps/t6/zm/` | `_clientids.gsc` |
| Black Ops II Multiplayer | `/data/DeadOps/t6/mp/` | `_clientids.gsc` |
| Black Ops Multiplayer | `/data/DeadOps/t5/mp/` | `_clientids.gsc` |
| Black Ops Campaign / Zombies | `/data/DeadOps/t5/sp/` | `cmp.gsc` |
| Black Ops III (all modes) | `/data/DeadOps/t7/{sp,zm,mp}/` | any `.gsc`/`.gscc` (configured in `inject.conf`) |
| Black Ops 4 (all modes) | `/data/DeadOps/t8/` | `.gscc` (configured in `t8_offsets.ini`) |
| Black Ops Cold War (CUSA15010) | `/data/DeadOps/t9/{zm,mp}/` | `.gscc` (auto-listed; hook hash in `t9_offsets.ini`) |

**Example** (Black Ops II Zombies):

```
/data/DeadOps/t6/zm/_clientids.gsc
```

## Replacing Other Scripts (Optional)

You can replace any other game script too. Use its full game path in **lowercase**, inside your game's folder:

```
/data/DeadOps/t6/zm/maps/mp/zombies/_zm_utility.gsc
```

## On-screen ImGui menu
DeadOps renders an in-game ImGui overlay by hooking the GPU flip pipeline (works in T6 MP/ZM and T7). While the menu is open, the game's controller input is fully blocked; the menu uses plain buttons (no modifier). The menu shows the script list (compiled `[GSC]` vs source `[SRC]`), selection, injected state, the selected script's path/type, and the last action result. Everything is also logged to `/data/DeadOps/log.txt`.

| Button (menu open) | Action |
|---|---|
| UP / DOWN | Navigate (also LEFT / RIGHT) |
| R3 | Inject selected |
| CROSS | Smart toggle (inject / unload) |
| SQUARE | Unload selected |
| CIRCLE | Refresh list |
| TRIANGLE | Hide menu (game control returns) |
| OPTIONS | Input listening on/off |

To re-open the menu after hiding it: **L1 + TRIANGLE**. All other actions work only while the menu is open.

**Injection is manual only.** On T7, wait until the game is fully loaded (the overlay delays its own init by 8s to avoid a load hang) before injecting.

On T5/T6, the menu scans `.gsc`/`.csc`/`.gscc` files in the current game folder; the built-in T6 compiler handles uncompiled source.

### Overlay config
Copy `config/overlay.ini.example` to `/data/DeadOps/overlay.ini` to customize:
- `enabled` — 0 disables the overlay (log menu still works)
- `pos_x` / `pos_y` — window position
- `font_size` — font size in pixels
- `t7_delay_ms` — T7 startup delay before hooking render (default 8000; increase if BO3 hangs on loading)

## Auto-detection
DeadOps now reads your game's `TITLE_ID` from `/app0/sce_sys/param.sfo` to detect the title automatically. Known title ID prefixes:

| Title ID prefix | Game |
|---|---|
| `CUSA000` | Black Ops II |
| `CUSA019` `CUSA020` `CUSA021` `CUSA022` `CUSA026` `CUSA036` `CUSA040` `CUSA041` | Black Ops III |
| `CUSA111` / `CUSA112` | Black Ops 4 |
| `CUSA150` | Black Ops Cold War |
| `CUSA047` / `CUSA048` | Infinite Warfare |

If your region uses a different title ID, add the prefix to `detectGameByTitleId()` in `source/core/utilities.cpp`.

## T7 / Black Ops III notes
- T7 injection uses the single-slot method (`source/games/t7/t7_spt.cpp` + `source/platform/goldhen.cpp`). The compiled GSC's buffer pointer is written into the `ScriptParseTree` struct at `base + 0x547EEF0` using privileged `proc_rw` (FORCE_W) — no `DB_FindXAssetHeader` detour, no SPT pool scan, no code patches, no mprotect. This is confirmed working on **BO3 1.33** on any JB firmware.
- The slot address is build-specific. Add `slot=0x<absolute>` to `/data/DeadOps/t7/inject.conf` if the default `0x547EEF0` does not resolve on your build; the menu logs `slot not found` until the game has loaded its scripts and the slot populates.
- The original buffer's CRC32 (at buffer `+0x08`) is copied into the override so BO3 accepts it.
- The base address comes from GoldHEN's `sys_sdk_proc_info` (syscall 500) with a virtual-query fallback.
- Only **pre-compiled** T7 `.gsc` / `.gscc` files are supported; source compilation requires a T7 GSC compiler backend (not included).

## T8 / Black Ops 4 notes
- T8 uses the **ScriptParseTree XAsset pool** approach (`source/games/t8/t8_xasset.cpp`). It finds the pool, matches scripts by their **64-bit name hash**, and swaps the buffer pointer via privileged `proc_rw` (FORCE_W).
- Config: `/data/DeadOps/t8/t8_offsets.ini` (see `config/t8_offsets.ini.example`). Set `pool_offset` for your BO4 version (default `0x4A501C0`), and list scripts with `name`, `hash` (or `index`), and `file.data`.
- BO4 offsets are **version-specific and unverified** — you'll need the correct `pool_offset` and target name hashes for your executable (XAsset/opcode dump tools can list hash→name pairs).
- Only **pre-compiled** `.gscc` files are supported.

## T9 / Black Ops Cold War notes (CUSA15010)
- T9 uses the same **ScriptParseTree XAsset pool** approach as T8 (`source/games/t9/t9_xasset.cpp`): runtime pool resolution (config `pool_offset` or a sigscan for `g_assetPools` -> pool index 68) + FNV-1a 63-bit name-hash matching + GoldHEN `proc_rw` buffer swap.
- Compiled menus are **`.gscc`** files (T9 retail VM 0x38). Per-mode folders mirror IW7/t7: drop `.gscc` files in `/data/DeadOps/t9/zm/` and `/data/DeadOps/t9/mp/` — they're auto-listed in the menu.
- Config: `/data/DeadOps/t9/t9_offsets.ini` (see `config/t9_offsets.ini.example`). Set `zm_hook_hash` / `mp_hook_hash` to the FNV-1a 63 hash of a stock hook script (e.g. `scripts\zm_common\load.gsc` for ZM), or use an explicit `hash`/`index` block.
- Recommended hook points (from community T9 tools): ZM `scripts\zm_common\load.gsc`, MP `scripts\mp_common\bb.gsc`, Frontend `scripts\core_common\load_shared.gsc`.
- **Offsets/hashes are version-specific and unverified on console** — you may need the correct `pool_offset` and target hash for CUSA15010 v1.27/1.41. Only pre-compiled `.gscc` menus are supported (no on-console T9 compiler).

### T7 multi-menu config (inject.conf)
On T7, the game has a **single** ScriptParseTree injection slot. Each `name=` + `file.data=` pair in `inject.conf` is one menu you can inject into that slot (one at a time — inject another to replace it):

- `name` = display name for the in-game menu
- `file.data` = your compiled `.gsc`/`.gscc` file

The primary config path is `/data/DeadOps/t7/inject.conf` (alias `/data/t7` also works). One folder serves all modes.

Example:
```ini
name=Main Menu
file.data=/data/DeadOps/t7/menu_main.gscc

name=Options Menu
file.data=/data/DeadOps/t7/menu_options.gscc
```

Use the on-screen ImGui menu (see the "On-screen ImGui menu" section above): navigate with UP/DOWN, **R3** to inject, **CROSS** to toggle, **SQUARE** to unload. See `config/inject.conf.example` in the repo.

Only **pre-compiled** T7 GSC files are supported.

## Credits

- **ItsJoKerZz** — DeadOps
- **xensik** — gsc-tool
- **flatz** — ELF downgrade script

## License

[MIT](LICENSE) covers DeadOps' original code. Bundled third-party components
keep their own licenses and are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).