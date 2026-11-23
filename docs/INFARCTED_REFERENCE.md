# INFARCTED BO2 (V1.11) — analysis of `INFARCTED BO2 SPRX GAME VERSION (V1.11)`

Source: `C:\Users\HP\Desktop\INFARCTED BO2 SPRX GAME VERSION (V1.11)`
- `PS4_Project8_BO2.sprx` — fake-signed SELF, 332,162 bytes
- `PS4_Project8_BO2.elf` — extracted raw ELF (362,530 bytes) via ps4_unfself.py
- `PS4_Project8_BO2.elf.c` — Hex-Rays decompilation, 54,605 lines, 241 `sub_` functions
- `PS4_Project8_BO2.elf.i64` — IDA database
- `Data/INFARCTEDBO2/` — injected GSC assets (compiled `?GSC`) + kill sounds
- `GoldHEN/plugins.ini` — `[CUSA57548] /data/INFARCTEDBO2/PS4_Project8_BO2.sprx`

Made by EFK. "shield / team check fix" version.

## Base address & engine function offsets (from `sub_18550`, qword_4012A8 = base)
Resolved as `base + RVA`. Runtime values below assume base `0x400000`.

### Cbuf_AddText (console command executor)
```
qword_401370 = base + 3572880 = 0x400000 + 0x368490 = 0x768490
```
Signature: `__fastcall (int localClientNum, const char* text, double)` —
called as `Cbuf_AddText(0, "cg_fov %.0f\n", ...)`.
**Note:** ConsoleWare uses RVA `0x368880` (runtime `0x768880`) — a *different*
build. Delta `0x3F0`. So Cbuf RVA is build-specific; ours uses `0x368880` for
the TFM/CW 1.11 ZM build (verified working in the log).

### FOV
`"FOV Changer"` / `"FOV Value"` menu options (off_4001F0: "Snap","Silent","FOV","360").
Writes FOV via `snprintf("cg_fov %.0f\n", value)` then `Cbuf_AddText(0, cmd)`.
Also config keys `fov.on`, `fov.val`, `aim.fov` (myconfig.cfg).
DeadOps uses direct `cg_fov` dvar write + per-frame lock — stronger than Cbuf
(the dvar value can't be changed by other menus).

## Full inline-hook list (from `sub_18550`, base + RVA)
These are the game functions INFARCTED hooks, with handler `sub_` and the
failure message. Runtime = base+RVA.

| RVA | Runtime | Handler | Failure message |
|-----|---------|---------|-----------------|
| 0x771FD0 | 0xB71FD0 | sub_295B0 | CG_DrawBIGFPS |
| 0x1134D0 | 0x5134D0 | sub_2CD60 | CL_WritePacket |
| 0x112D30 | 0x512D30 | sub_2D980 | GamepadButtonEvent |
| 0x095BA0 | 0x495BA0 | sub_2D9A0 | CG_PredictPlayerState |
| 0x30AAD0 | 0x70AAD0 | sub_2DFD0 | Name get hook skip |
| 0x30AEF0 | 0x70AEF0 | sub_2E090 | Name copy hook skip |
| 0x05DC90 | 0x45DC90 | sub_2E140 | ProcessEntity |
| 0x0F95C0 | 0x4F95C0 | sub_2E160 | BulletHitEvent |
| 0x06AD30 | 0x46AD30 | sub_2F8A0 | CG_Obituary |
| 0x776850 | 0xB76850 | sub_30550 | R_AddDObjToScene |
| 0x1BED60 | 0x5BED60 | sub_306A0 | DB_FindXAssetHeader |
| 0x0E51C0 | 0x4E51C0 | sub_309E0 | SetupWeaponCamo |
| 0x776300 | 0xB76300 | sub_31030 | hook 776300 (DrawUIQuads?) |
| 0x772770 | 0xB72770 | sub_43340 | DrawUIQuads |

Important: `DB_FindXAssetHeader` RVA here is **0x1BED60** — which matches our
scanned MP value (`0x5BED60 = 0x400000 + 0x1BED60`). ZM scan finds `0x1BFED0`.
So this INFARCTED build's offsets are for the **MP** executable layout.

The hook installer uses a length-disassembler (`sub_311E0`) + `sceKernelMmap`/
`mprotect` to build trampolines (inline hooks), not the abs64 stub method ours uses.

## Injected GSC (`Data/INFARCTEDBO2/maps/mp/gametypes_zm/_clientids.gsc`)
Compiled `?GSC` script. Menu: "RECOVERY ZM", opened with **ADS + Knife** or
**Crouch + Knife**. Navigation: `Up/Down | X=Select | Knife=Back`.
Features (strings):
- **Max Stats** — sets `_zm_stats` client stats: kills, headshots, melee_kills,
  grenade_kills, downs, revives, deaths, perks_drank, doors_purchased,
  distance_traveled, boards, wins, losses, failed, sacrifices, drops,
  nuke_pickedup, insta_kill_pickedup, full_ammo_pickedup, double_points_pickedup,
  carpenter_pickedup, fire_sale_pickedup, zombie_blood_pickedup,
  time_played_total, time_played_alive, total_shots, hits, misses, head_gibs, gibs
- **Max Rank (Tallies)** — weighted_rounds_played
- **Force Save Tips**
- Save notes: "Use ONLINE public/ranked zombies; NOT private/offline/system
  link; finish match or leave after scoreboard; stats write only if game allows
  dstat; private match often does NOT save"
- Other compiled GSC assets: `_ambientpackage.gsc`, `_development_dvars.gsc`,
  `_sticky_grenade.gsc`, `_rank.gsc` (material/sky/name hooks)
- Kill sounds in `Data/INFARCTEDBO2/song/` (double/multi/mega/ultra/holy shit
  kill + hitmarker .wav)

## Dvar commands used (from decomp)
```
set systemlink 0; onlinegame 1; xblive_rankedmatch 1; xblive_privatematch 0; sv_forceunranked 0;
set xblive_loggedin 1; set tu10_noProfileWriteSleep 1; set cl_profileWriteLimiter 0;
statWriteDDL / updategamerprofile / uploadStats
demo_recordPrivateMatch 1; xstartprivateparty; xstopprivateparty; map_restart;
r_lightTweakSunLight/Color/Direction, r_exposureTweak/Value, r_sky_intensity_factor0, r_skyRotation
cg_fov %.0f
```

## Takeaways for DeadOps
- Cbuf RVA is build-specific; don't hardcode one value across builds. Our config
  key `cbuf_rva` handles this (default `0x368880` for CW ZM).
- INFARCTED's stat writes use GSC (`set_client_stat` on `_zm_stats`) — a totally
  different mechanism than our Cbuf `statWriteDDL` approach. Both can coexist.
- The hook offsets are for the **MP** layout (`DB=0x1BED60`), useful reference
  if we ever replace the DB scan with fixed offsets per-mode.
- `cg_fov %.0f\n` via Cbuf confirms the FOV-overwrite scenario; our dvar lock
  prevents other menus from changing it.

## Added to DeadOps console (this session)
- Uploaded INFARCTED's compiled max-stats GSC as:
  `/data/DeadOps/t6_zm/_clientids_maxstats.gscc` (8,506 bytes, ?GSC magic)
- Created `/data/DeadOps/t6_zm/inject.conf`:
  `target=maps/mp/gametypes_zm/_clientids.gsc`
  `file.data=/data/DeadOps/t6_zm/_clientids_maxstats.gscc`

Both the existing `_clientids.gsc` (224 KB menu) and the new max-stats gscc target
the same asset. The inject.conf mapping makes the max-stats script the active
override. Both appear as toggleable items in the Scripts tab — enable/disable to
switch. In-game the RECOVERY ZM menu opens with ADS+Knife / Crouch+Knife
(Up/Down + X select, Knife back). Stats persist only in ONLINE public/ranked
zombies (not private/offline/system link) when the game allows dstat writes.
