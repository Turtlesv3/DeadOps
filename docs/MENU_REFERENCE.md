# MAG Menu — IW7 Zombies (source reference)

This document describes the in-game GSC mod menu at `docs/decompiled/mag_menu_ZM.gsc`.
It is the canonical source; compile it with the GSC tool and place the resulting
`mag_menu.gscbin` in `/data/DeadOps/iw7/zm/` on the console.

## Architecture

The menu is a single injected GSC script. DeadOps finds the `ScriptParseTree`
for the map's `.gsc` and swaps our compiled buffer into it via the
`DB_FindXAssetHeader` detour (see `docs/IW7_INJECTION_RESEARCH.md`).

Startup flow:

```
main() -> init()
  init()
    - detect map from the `mapname` dvar -> level.mag_map (cp_zmb/rave/disco/town/final)
    - mm_init_map_tps() builds the per-map teleport tables
    - mm_damage_setup() hooks the damage callback so god mode / infinite ammo work
    - mm_connections() threads: fires once per player, sets access + defaults,
      starts mm_backcmd / mm_spawns / mm_bindhooks
  mm_connections()
    - first player to connect becomes host (access 4)
    - per-player state: mag_flags (toggle states), mag_theme, mag_position,
      mag_bind (button mapping), mag_open (menu visibility)
    - starts the per-player background threads (input, effects, aimbot, etc.)
```

State naming:
- `level.mag_*` = shared/global state (map, host, lobby flags, teleports)
- `self.mag_*` = per-player state (flags, HUD, cursor, theme, binds)
- `var_N` = decompiled local variables, scoped to a single function. These are
  being renamed to readable names as the cleanup progresses.

## Menu tree

The menu is defined entirely in `mm_buildmenus()`. Each option is added with:

```
mm_addoption( menu, label, action, arg, state )
```

`action` is a string; `arg` is its value. `mm_select()` is the dispatcher that
maps `(action, arg)` to behaviour. `mm_sub( menu, label, child )` adds a
submenu link.

### Main menu (access-gated items marked with required level)

```
MAIN MENU
  MAP: <human name>
  ==== PLAYER ====
    Player Options
    Weapons & Aimbot
    Fun Options
    Teleport
  ==== ZOMBIES ====
    Zombies Hub
  ==== PROGRESSION ====
    Points & Account
  ==== LOBBY ====
    Messages
    VIP Options            (access >= 2)
    Admin Options          (access >= 3)
    All Players            (access >= 3)
    PSN Trophies           (access >= 3)
    Host Options           (access >= 4)
    Players List           (access >= 4)
  ==== SETTINGS ====
    Menu Settings
```

Access levels: 0 unverified, 1 verified, 2 VIP, 3 admin, 4 host.

### Hubs

- **Weapons & Aimbot** -> Weapons (give weapons, free PaP, infinite ammo,
  refill, take weapons) and Aimbot (aimbot, auto/silent/unfair, visibility,
  range, aim tag head/body/feet).
The menu is now **flat** — every category is one level from the root, no
placeholder dividers and no "menu of menus" hubs.

- **Weapons** -> weapon categories + **Aimbot** is a sibling
- **Zombie Control**, **Power-Ups**, **Zombie Perks**, **Modify Round**,
  **Map Mods**, **Advanced Zombies** are all direct root categories
- **Map Mods** -> Map Locations, Wonder Weapons, Quest Items, and (only on
  Shaolin) **Shaolin Powers**

### Shaolin Powers (cp_disco only)

Map-gated submenu under Map Mods with Shaolin's unique mechanics, recovered
from `cp_disco.gsc`, `kung_fu_mode*.gsc`, `rat_king.gsc`, `disco_mpq.gsc`:
Katana (PaP2 Windforce) + Earth Shatter AoE, Kung Fu entry with all styles
maxed, the Dragon/Crane/Snake/Tiger super abilities, Hold Here/Wipe Away,
Chi gourd, Rat King boss spawn + Eye/Heart powers, Disco Fever, DJ song skip
and the Ghost Skulls zap. Implemented in `mm_shaolin()`.

### Equipment & Wonder-Weapon leveling (all 5 maps)

IW7 has **no** equipment/level native. Research across all 5 maps confirmed:
- "Equipment" = plain weapons granted with `giveweapon` (gobblegums use profile
  data + omnvars — avoid writing those directly; use `level.unlimited_fnf=1`).
- Wonder-weapon "level" = the weapon-name **variant**: base → `_pap1` → `_pap2`
  (Spaceland Forge Freeze, Redwoods Harpoon 1-4, Shaolin Katana/Nunchucks,
  Radioactive Thing M.A.D. attachment chain, Beast from Beyond Venom-X).
  Optionally maintain `self._id_C8A2[base]._id_B111` = 1/2/3 + notify
  `"weapon_level_changed"`, but giving the variant directly is enough.
- "Charge" = ammo: `setweaponammoclip`/`setweaponammostock` + `weaponclipsize`/
  `weaponmaxammo`. The **Charge Wonder Weapon** option fills all four.

The Wonder Weapons submenu now lists every map's correct PaP/level variants.
`mm_giveweapon()` was fixed to **add** a weapon (preserving the current
loadout) and only drop one spare slot if the game's 2/3-weapon limit refuses —
instead of wiping the whole loadout down to a single weapon.

### Quest Pieces (pickup-able Easter Egg items)

Separate from the persistent talismans above, each map has pickup-able quest
pieces (buildable parts, ammo types, etc.). The game tracks them as bits in the
`zombie_quest_piece` omnvar plus `quest_piece_N` client match data (2679.gsc,
`_id_F560`). **"Collect ALL Quest Pieces"** in the Quest Items submenu sets
bits 1–24 (covers every map's subset) plus the completed-quest marks. These
are per-match state, not saved stats. Implemented in `mm_questpieces()`.

### Quest Items (per-map, fixed)

Each map has its own talisman (`item_1..5`), soul key (`soul_key_1..5`),
DCQ completion flag, reward song and merits. **The master gate is
`setrankedplayerdata("cp", "dc", 1)`** — without it no DC/talisman interaction
works at all; the old menu never set it. The "Unlock All" option sets every
stat for all five maps; the per-map options set just one map's set.
All ranked-data writes persist at match end — finish the game to save.
Implemented in `mm_mapquest()`, `mm_mapquestmap()`, `mm_mapquestmerits()`,
with the same fixes applied to `mm_unlocksafe()`.
- **Points & Account** -> Points, Account & Unlocks (rank, prestige, unlocks,
  soul keys, weapon XP).

### Advanced Options (new — recovered from the game scripts)

These use the game's own fields/natives, recovered from the decompiled scripts
and cross-checked against the compiler's IW7 PS4 name table. Guarded with
`isdefined()` so a missing field on a given map is a harmless no-op.

Safe, cross-map (implemented in `mm_advanced()`):
- **Permanent Double Points** — `cash_scalar=2`, `active_power_ups["double_money"]=1`
- **Instakill Hits Bosses & Specials** — clears `instakillimmune`
- **Unlimited Gobblegums** — `unlimited_fnf=1`
- **PaP2 From Start** — `pap_max=3`
- **No Loot Drops** — `no_loot_drop=1`
- **Eternal Drops** — `loot_time_out=99999`
- **Give Self-Revive** — soul-power fields + omnvar
- **Slow / Fast / Normal Speed** — `setslowmotion()`
- **Earthquake**, **Fake Nuke FX** — `earthquake()` / `playfx()`
- **Fast / Slow Zombies** — continuous `movespeedscaler` write in `mm_effects()`

Host-only, intrusive (Bosses & Events submenu):
- Cleanup All Zombies, Spawn Special Zombies, Spawn Boss, Trigger Random Event,
  Restart Ghosts 'n Skulls, Start Mephistopheles Fight (cp_final only).

MP gets Slow/Fast/Normal Speed and Earthquake in its Fun menu.

## Feature groups (implementation functions)

| Feature | Function(s) |
|---|---|
| Map detection / teleports | `init`, `mm_init_map_tps`, `mm_mapname` |
| Damage hook (god / ammo / damage) | `mm_damage_setup`, `mm_damage`, `mm_toggle` |
| Per-player setup / access | `mm_connections`, `mm_setaccess`, `mm_allaccess` |
| Toggle side effects | `mm_toggle`, `mm_newflags`, `mm_speed`, `mm_effects` |
| Bots | `mm_isbot`, `mm_bots_add`, `mm_bots_spawn`, `mm_bots_kick`, `mm_bots_do` |
| Account / unlocks | `mm_maxrank`, `mm_maxprestige`, `mm_account`, `mm_unlockall`, `mm_unlocksafe`, `mm_maxweapons`, `mm_unlockallweapons`, `mm_givesoulkeys` |
| Trophies | `mm_trophylist`, `mm_trophies`, `mm_trophykind` |
| Lobby / host | `mm_lobby`, `mm_kickall`, `mm_ranked_apply`, `mm_forcehost`, `mm_unlimited`, `mm_endgame` |
| HUD / rendering | `mm_buildhud`, `mm_layout`, `mm_visibility`, `mm_draw`, `mm_accent`, `mm_themecolor` |
| Input / binds | `mm_bindhooks`, `mm_key`, `mm_btn_*`, `mm_controls`, `mm_back`, `mm_select`, `mm_adjust` |
| Aimbot | `mm_aimloop`, `mm_aimtarget`, `mm_aimok`, `mm_aimfire`, `mm_aimtag` |
| Weapons | `mm_giveweapon`, `mm_giveraw`, `mm_weaponmenus`, `mm_weaponlabel`, `mm_variantmenus` |
| Zombies | `mm_zkill`, `mm_zfreeze`, `mm_zspawns`, `mm_zteleport`, `mm_setround`, `mm_opendoors`, `mm_power`, `mm_bonus`, `mm_perklabel`, `mm_allperks` |
| Points | `mm_money`, `mm_money_set` |
| Messages / cards / toasts | `mm_message`, `mm_welcome`, `mm_discord`, `mm_toast`, `mm_toasttext` |

## Dvars referenced

- `mapname` — read at startup for map detection.
- `mag_ranked` — when 1, applies ranked-style rules via `mm_ranked_apply`.
- `cg_fov` — set by the FOV toggle / FOV menu (65 default, 110 recommended).
- `ui_unlock_loot`, `cg_unlockall_loot` — set by the ImGui Tools tab (SPRX side)
  to allow loot variants/camos. Not required by the GSC menu itself.

## Adding a new option

1. Add the option in `mm_buildmenus()` (pick the right hub, or create a new menu
   with `mm_addmenu`).
2. Add its `action` string handling in `mm_select()`.
3. Implement the behaviour in a new `mm_*` helper function.
4. Add it to the table above and to the menu tree in this document.
5. Recompile with `gsc-tool comp iw7 ps4 mag_menu.gsc`, run `verify_natives.py`,
   run `audit_menu.py`, then upload `mag_menu.gscbin`.
