# DeadOps

A single PS4/PS5 SPRX that loads your own GSC scripts in Call of Duty titles
from Black Ops through Black Ops 6, with an in-game menu and overlay.

T5/T6 accept plain `.gsc` source; DeadOps compiles it in-module. Every other
title needs an already-compiled `.gsc`/`.gscc`/serialized ScriptFile blob.

Read [ARCHITECTURE.md](ARCHITECTURE.md) for the row-to-renderer data flow.

## Quick start

1. Copy `DeadOps.sprx` to `/data/DeadOps/DeadOps.sprx` on the console.
   That is the canonical location. A copy in `/data/GoldHEN/plugins/` also works,
   but keep the path in `plugins.ini` pointing at whichever copy you use.
   For a fresh install, copy `config/deadops.ini.example` to
   `/data/DeadOps/deadops.ini` — that is the shipped default config (panel
   layout, colours, binds and all title-specific delays).
2. In GoldHEN, enable Plugin Settings -> Enable Plugins Loader.
3. Edit `/data/GoldHEN/plugins.ini` and add DeadOps under `[default]` (every
   title) or under your game's title-ID section:

   ```ini
   ; load DeadOps only in Black Ops II (example title ID)
   [CUSA57548]
   /data/DeadOps/DeadOps.sprx=true

   ; or for every title
   [default]
   /data/DeadOps/DeadOps.sprx=true
   ```

   `=true` enables the entry and `=false` disables it without deleting the line.
   Older GoldHEN builds also accept the bare path with no `=true`.
4. Put your script in the matching folder below.
5. Start (or reload) the match.

Example title IDs already seen with DeadOps: `CUSA57548` (BO2), `CUSA02290`
(BO3), `CUSA11100` (BO4), `CUSA15010` (Cold War), `CUSA04762` (IW7). Use the
title ID of your own disc/digital build; `plugins.ini` sections are matched to
it exactly.

The menu, font, icons and sounds are compiled into the module. No separate
asset upload is needed on a fresh console; the audio files are staged from the
binary into `/data/DeadOps/sfx/` at startup. Everything else is logged to
`/data/DeadOps/log.txt`.

## Where scripts go

| Game | Folder | File |
|---|---|---|
| Black Ops (T5) MP | `/data/DeadOps/t5/mp/` | `_clientids.gsc` |
| Black Ops (T5) SP/Zombies | `/data/DeadOps/t5/sp/` | `cmp.gsc` |
| Black Ops II (T6) Campaign | `/data/DeadOps/t6/sp/` | `_callbacksetup.gsc` |
| Black Ops II (T6) Zombies | `/data/DeadOps/t6/zm/` | `_clientids.gsc` |
| Black Ops II (T6) MP | `/data/DeadOps/t6/mp/` | `_clientids.gsc` |
| Black Ops III (T7) | `/data/DeadOps/t7/{sp,zm,mp}/` | precompiled `.gsc`/`.gscc`, listed in `inject.conf` |
| Black Ops 4 (T8) | `/data/DeadOps/t8/` | `.gscc`, configured in `t8_offsets.ini` |
| Cold War (T9) | `/data/DeadOps/t9/{zm,mp}/` | `.gscc`, auto-listed |
| Infinite Warfare (IW7) | `/data/DeadOps/iw7/{zm,mp}/` | precompiled blob |
| MW / Ghosts / WWII | `/data/DeadOps/{iw8,iw6,s2,s1,h1,h2}/` | precompiled blob |
| MWII / MWIII / BO6 | `/data/DeadOps/{iw9,jup,t10}/mp/` | file named by the asset hash |

To replace a different game script, use its full lowercase game path inside
the game folder, for example:

```
/data/DeadOps/t6/zm/maps/mp/zombies/_zm_utility.gsc
```

## In-game menu

The overlay hooks the GPU flip pipeline and renders one ImGui window. The
menu is fully config-driven: sizes, fonts, sprites and all 22 colours come
from `/data/DeadOps/deadops.ini`.

| Button | Action |
|---|---|
| D-Pad Up / Down | Navigate |
| D-Pad Left / Right | Adjust the selected value or colour channel |
| CROSS / Enter | Select, toggle, or open the numeric keypad on sliders |
| CIRCLE | Back one level; at the root, close the menu |

Default open bind is L1 + TRIANGLE. Change it in Config -> Open bind.
Toasts animate even with the menu closed and move to a clear corner when the
panel would cover them.

Root submenus:

- Scripts - one toggle per discovered script; toggling injects or unloads it.
- Session - force host, aim and map/lobby controls.
- Tools - Remote exec and console commands (available when the console backend is ready).
- Config - appearance, input, game and overlay rows, plus Customize shortcuts.

### Config and customization

Everything lives in one file, `/data/DeadOps/deadops.ini`, created on first
boot with the defaults filled in. Overlay and GUI edits are picked up live.
Startup-only sections (`general`, `probe`, `sprx`) need a plugin restart.
Use Save config in Config to write the menu state back.

- Config rows: Field of view, FOV lock, T7 delay, Open bind, Overlay enabled
  and Info overlay. Font size, font face and opacity live under Customize.
- Config -> Customize: header/subtitle/row/footer/description sizes,
  panel X/Y/width, padding, scroll speed, opacity and font face/size.
  The base renderer loads three embedded faces at fixed sizes; the menu uses
  the primary face, and break/description text use the body face.
- Inline colour tokens work in any menu label: `{RRGGBB}` or `{RRGGBBAA}` in
  a script name, toast or menu row switches that segment to that colour, e.g.
  `Boss {FF0000}alive{FFFFFF}`.
- Config -> Colors: 22 editable slots - header, header text, subtitle,
  subtitle text, counter, row, row text, selected text,
  break text, footer, footer text, description, description text,
  slider track/fill, toggle on/off, toast background/text, selection highlight,
  chevron and tooltip.

In Colors, Color slot cycles slots with Left/Right. Each slot has
R/G/B/A slider rows: Left/Right steps by 8, CROSS opens the on-screen keypad
for an exact 0-255 value. The row swatch and slider update live.
Save colors writes the palette. Opacity is a draw-time multiplier, so it
still works after colours are saved and edits survive a reload.

## Building from source

Requires the ORBIS SDK and Visual Studio 2022 with the ORBIS platform.

```
set SCE_ORBIS_SDK_DIR=<your SDK root>
source\tools\build_vendor.bat
msbuild source\DeadOps.sln /t:Rebuild /p:Configuration=Release /p:Platform=ORBIS
```

- `build_vendor.bat` builds `liborbisrender.a`, `liborbisutil.a` and
  `libMinhook.a` from the vendored projects into `source\vendor\lib`.
  Those build outputs are not tracked; the SDK-generated stubs below are.
- `{fmt}` is header-only (`FMT_HEADER_ONLY`) through `vendor/include/fmt`;
  there is no `fmtlib.a` to build or ship.
- SDK-generated link stubs under `source/vendor/lib` are tracked because they
  have no build project here.
- If you change the font, textures or sounds, regenerate
  `source/core/app/embedded_assets.hpp` with
  `python source\tools\gen_embedded_assets.py` before rebuilding.
- The post-build step signs `DeadOps.prx` into `DeadOps.sprx`.
- Optional upload: copy `source/tools/upload_local.conf.example` to
  `upload_local.conf` and set your console address. That file is gitignored.
  `DEADOPS_PS4_HOST`, `DEADOPS_PS4_HOST2` and `DEADOPS_PS4_FTP_PORT` override
  it. With no console configured, the build skips upload.

Verify a build before shipping it:

```
python BENCH_TOOLS\scripts\verify_build.py <menu.gsc> <DeadOps.sprx> <menu-source-dir> <gsc-tool.exe>
```

It must print `VERIFY: PASS` (fixups, canonical field ceiling, ref-count
saturation, map-specific imports and source hygiene).

## Auto-detection

DeadOps reads `TITLE_ID` from `/app0/sce_sys/param.sfo`, then falls back to
each game's mode marker. Known prefixes:

| Title ID prefix | Game |
|---|---|
| `CUSA000` | Black Ops II |
| `CUSA019` - `CUSA041` | Black Ops III |
| `CUSA111` / `CUSA112` | Black Ops 4 |
| `CUSA150` | Black Ops Cold War |
| `CUSA047` / `CUSA048` | Infinite Warfare |

Add new prefixes to `detectGameByTitleId()` in `source/core/utilities.cpp`.

## Game-specific notes

- T7 / BO3: single ScriptParseTree slot written with GoldHEN `proc_rw`.
  Slot address is build-specific; override `slot=0x<absolute>` in
  `/data/DeadOps/t7/inject.conf`. Only precompiled scripts are supported.
  Wait until the game is fully loaded before injecting.
- T8 / BO4: ScriptParseTree XAsset pool, matched by 64-bit name hash.
  Configure `pool_offset` and script entries in `/data/DeadOps/t8/t8_offsets.ini`.
  Offsets are version-specific.
- T9 / Cold War: XAsset pool + FNV-1a 63-bit hash, using
  `/data/DeadOps/t9/t9_offsets.ini`. Drop `.gscc` files in the mode folder to
  auto-list them. Offsets and hashes are version-specific.
- T5/T6: source is compiled in-module; there is no on-console compiler for
  the other titles.

BO2 force host is built in: Session -> Force host applies the verified MP/ZM
patches and party-dvar overrides, and can be toggled back off.

## License

[MIT](LICENSE) covers DeadOps' own source. Bundled third-party components keep
their own licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
