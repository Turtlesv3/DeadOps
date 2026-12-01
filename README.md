# DeadOps

DeadOps is one PS4/PS5 plugin that loads your own GSC scripts into Call of Duty
games. It also gives you an in-game menu and an overlay.

It works from Black Ops through Black Ops 6.

For Black Ops and Black Ops II, you can drop in plain `.gsc` files. DeadOps
compiles them on the console. For newer games, use an already compiled script
file.

For technical details, see [ARCHITECTURE.md](ARCHITECTURE.md).

## Install

1. Copy `DeadOps.sprx` to `/data/DeadOps/DeadOps.sprx` on the console.
2. On a fresh install, copy `config/deadops.ini.example` to
   `/data/DeadOps/deadops.ini`.
3. In GoldHEN, turn on **Plugin Settings -> Enable Plugins Loader**.
4. Open `/data/GoldHEN/plugins.ini`. Add DeadOps under `[default]` for every
   game, or under your game's title ID:

   ```ini
   ; every game
   [default]
   /data/DeadOps/DeadOps.sprx=true

   ; one game only
   [CUSA57548]
   /data/DeadOps/DeadOps.sprx=true
   ```

   `=true` turns the entry on. `=false` turns it off without deleting the line.
5. Put your script in the right folder (see below).
6. Start or reload the match.

DeadOps writes logs to `/data/DeadOps/log.txt` and copies its sounds into
`/data/DeadOps/sfx/` at startup. You do not need to upload fonts, icons or
sounds separately.

## Where scripts go

| Game | Folder | Main file |
|---|---|---|
| Black Ops (MP) | `/data/DeadOps/t5/mp/` | `_clientids.gsc` |
| Black Ops (SP/Zombies) | `/data/DeadOps/t5/sp/` | `cmp.gsc` |
| Black Ops II (Campaign) | `/data/DeadOps/t6/sp/` | `_callbacksetup.gsc` |
| Black Ops II (Zombies) | `/data/DeadOps/t6/zm/` | `_clientids.gsc` |
| Black Ops II (MP) | `/data/DeadOps/t6/mp/` | `_clientids.gsc` |
| Black Ops III | `/data/DeadOps/t7/{sp,zm,mp}/` | compiled `.gsc`/`.gscc` |
| Black Ops 4 | `/data/DeadOps/t8/` | `.gscc` |
| Cold War | `/data/DeadOps/t9/{mp,zm}/` | `.gscc` |
| Infinite Warfare | `/data/DeadOps/iw7/{mp,zm}/` | compiled blob |
| MW / Ghosts / WWII | `/data/DeadOps/{iw8,iw6,s2,s1,h1,h2}/` | compiled blob |
| MWII / MWIII / BO6 | `/data/DeadOps/{iw9,jup,t10}/mp/` | file named by asset hash |

To replace a different script, use its full game path inside the game folder:

```
/data/DeadOps/t6/zm/maps/mp/zombies/_zm_utility.gsc
```

## Menu

Press **L1 + TRIANGLE** to open the menu. You can change this in
**Config -> Open bind**.

| Button | Action |
|---|---|
| D-Pad Up / Down | Move |
| D-Pad Left / Right | Change the selected value |
| CROSS | Select, toggle, or open the keypad |
| CIRCLE | Go back; close at the root |

The menu has four sections:

- **Scripts** - one switch per script; toggle to inject or unload it.
- **Session** - force host, aim and lobby controls.
- **Tools** - console commands and remote exec.
- **Config** - appearance, input, game and overlay settings.

## Config

Everything is in `/data/DeadOps/deadops.ini`. It is created on first boot.

- **Config -> Save config** writes your changes.
- **Config -> Customize** changes panel size, position, padding, scroll speed,
  opacity and font size.
- **Config -> Colors** has 22 colour slots. Use Left/Right to pick a slot, then
  edit R/G/B/A. CROSS opens the keypad. **Save colors** writes the palette.
- Colour tags work in script names, toasts and menu labels:
  `Boss {FF0000}alive{FFFFFF}`.

Changes apply while the game is running. The `general`, `probe` and `sprx`
sections need a plugin restart.

## Build from source

Requires the ORBIS SDK and Visual Studio 2022 with the ORBIS platform.

```
set SCE_ORBIS_SDK_DIR=<your SDK root>
source\tools\build_vendor.bat
msbuild source\DeadOps.sln /t:Rebuild /p:Configuration=Release /p:Platform=ORBIS
```

- `build_vendor.bat` builds the vendored libraries. Those outputs are not
  tracked; the SDK stubs are.
- `{fmt}` is header-only, so there is no `fmtlib.a` to build.
- If you change sounds, regenerate the embedded header:
  `python source\tools\gen_embedded_assets.py`.
- The post-build step signs `DeadOps.prx` into `DeadOps.sprx`.
- Optional upload: copy `source/tools/upload_local.conf.example` to
  `upload_local.conf` and set your console address. With no console configured,
  upload is skipped.

A successful build prints the sign step and ends with `done`. The output is
`source\ORBIS_Release\DeadOps.sprx`.

## Game detection

DeadOps reads the title ID. Common ones are:

| Title ID prefix | Game |
|---|---|
| `CUSA000` | Black Ops II |
| `CUSA019` - `CUSA041` | Black Ops III |
| `CUSA111` / `CUSA112` | Black Ops 4 |
| `CUSA150` | Cold War |
| `CUSA047` / `CUSA048` | Infinite Warfare |

If your title is not listed, detection also checks the game's mode marker. Add
new prefixes in `source/core/app/utilities.cpp`.

## Notes per game

- **Black Ops / Black Ops II** - plain `.gsc` source; compiled on the console.
- **Black Ops III** - use compiled scripts. Wait until the game is fully loaded
  before injecting. The slot can be set in `/data/DeadOps/t7/inject.conf`.
- **Black Ops 4 / Cold War** - use compiled scripts and the matching offsets ini
  in `/data/DeadOps/t8/` or `/data/DeadOps/t9/`. Offsets are version-specific.
- **Infinite Warfare** - use a compiled blob in the mode folder.

BO2 force host is built in: **Session -> Force host**. Toggle it again to turn
it off.

## License

[MIT](LICENSE) covers DeadOps' own source. Bundled third-party components keep
their own licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
