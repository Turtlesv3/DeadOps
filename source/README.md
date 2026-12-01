# DeadOps source guide

This file is for changing DeadOps code. If you just want to install or use it,
read the main [README](../README.md).

Short version: DeadOps is one module. It hooks the game, loads scripts, and
draws one menu.

## Where things live

| Path | What it does |
|---|---|
| `core/app/main.cpp` | Startup, shutdown, game detection, script cache, folders |
| `core/app/input.cpp` | Pad hook, button edges, script list, messages |
| `core/app/inject.cpp` | Script injection detours |
| `core/app/utilities.cpp` | Logging, helpers, game detection |
| `core/app/thread_util.cpp` | Worker thread helper |
| `core/app/offsets.hpp` | Game addresses and offsets |
| `core/render/overlay.cpp` | Frame callback, config reload, overlay state |
| `core/render/gui_audio.cpp` | Menu sounds and the on-screen keypad |
| `core/render/gui_fonts.cpp` | Font selection |
| `core/config/config.cpp` | The single ini file |
| `core/config/gui_config.cpp` | Config rows, palette, theme values |
| `core/re/sprx_compat.cpp` | Game memory and zone helpers |
| `core/re/gsc_scan.cpp` | Script memory scanner |
| `core/ui/menu.cpp/.hpp` | Option classes, submenus, toasts, input state |
| `core/ui/imgm_menu.hpp` | Maps our options to the menu renderer |
| `core/ui/imgm/` | Menu renderer, fonts, item classes |
| `games/t6/` | Black Ops II features: console, FOV, DLC, host |
| `games/t7/` | Black Ops III script slot and controls |
| `games/t8/` | Black Ops 4 script pool |
| `games/t9/` | Cold War script pool and probe |
| `games/iw7/` | Infinite Warfare script zone |
| `detour/` | Hook engine |
| `platform/goldhen.cpp` | GoldHEN read/write helpers |
| `compiler/` | T6 script compiler and shared tools |

## Main rules

- Config has one file: `/data/DeadOps/deadops.ini`. Read it with
  `config::init()`. Write it with `config::save()`. Outside edits are picked up
  through `config::revision()`.
- Menu rows are data. Put new rows in `core/ui/options.hpp` and
  `core/ui/menu.cpp`. Do not add drawing code there.
- Drawing goes in `core/ui/imgm/` or the bridge in `core/ui/imgm_menu.hpp`.
- Game addresses live in `core/app/offsets.hpp`. Version-specific values belong
  in `deadops.ini`. Do not put raw hex numbers in logic.
- The pad hook only queues button edges. The render thread uses them in
  `imgm::pumpMenuInput()` while holding `g_uiStateLock`.
- Generated files are build output. Edit the generators in `source/tools/`, not
  the generated headers.

## Build

```
msbuild source\DeadOps.sln /t:Rebuild /p:Configuration=Release /p:Platform=ORBIS
```

Set `SCE_ORBIS_SDK_DIR` first. After cloning, run `tools\build_vendor.bat` once
to build the vendored libraries. `{fmt}` is header-only. The post-build step
signs `DeadOps.prx` into `DeadOps.sprx` and uploads only if a console is set.

Set `DEADOPS_PS4_HOST`, `DEADOPS_PS4_HOST2` or `DEADOPS_PS4_FTP_PORT` to enable
upload. Otherwise the build skips it.

## Check before upload

A successful build ends with the signed `DeadOps.sprx` in `source\ORBIS_Release`.
Only upload after the build finishes with no errors.
