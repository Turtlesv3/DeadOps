# DeadOps source map

Multi-game PS4 GSC injector + ImGui overlay. One module, one ImGui context, one
GSC menu tree. Read this before changing anything that runs on the console.

## File ownership

| Path | Owns |
|---|---|
| `core/main.cpp` | module start/stop, game detection, DB hook, script cache, directory bootstrap |
| `core/input.cpp` | pad hook and input edges |
| `core/overlay.cpp` | ImGui frame, render hooks, config rows, `deadops_ui` bridge |
| `core/ui/menu.hpp/.cpp` | option classes, submenu stack, toast/input state |
| `core/ui/imgm_menu.hpp` | ImGuiMMenu bridge: layout, palette, input pump, callbacks |
| `core/ui/imgm/` | ported ImGuiMMenu renderer, fonts and item classes |
| `core/config.cpp/hpp` | the only config source: `/data/DeadOps/deadops.ini` |
| `core/offsets.hpp` | every hardcoded address/RVA, with game/build provenance |
| `core/utilities.cpp` | logging, diagnostics, small helpers |
| `games/t6/console.cpp` | T6 command executor and session commands |
| `games/t7/t7_spt.cpp` | T7 ScriptParseTree slot injection |
| `games/t7/t7_control.cpp` | T7 host/start/FOV console controls |
| `games/t8/t8_xasset.cpp` | T8 XAsset pool injection |
| `games/t9/t9_xasset.cpp`, `t9_statprobe.cpp` | T9 XAsset pool + optional probe |
| `games/iw7/iw7_spt.cpp` | IW7 script-zone injection |
| `compiler/` | vendored GSC compiler (T6) and shared utilities |

## Contracts

- Config: one file, `deadops.ini`. `config::init()` creates it on first boot;
  `config::save()` writes it with checked writes. No legacy mirrors. External
  edits are picked up through `config::revision()`. Nav/actions are pumped from
  pad edges into ImGuiMMenu's `Input_t` in `imgm_menu.hpp`.
- Dispatched menu IDs: each dispatcher (`dofunction`, `switches`, `values`,
  `ScriptFunctions`, `loops`, `V3Loops`) carries a sorted ID map at the top of
  the file. The compiler does not implement `#define`, so IDs stay numeric.
  Add the ID to that map in the same change as the handler.
- Handler extraction: dispatcher cases are one-line dispatches to named
  helpers in this tree. New bodies go in helpers, not in the case chain.
- Offsets: values live only in `core/offsets.hpp`. Version-specific values
  must be overridden via `deadops.ini`; never add a raw hex literal to logic.
- Menu state: `deadops_ui` is mutated on the render thread. The pad hook
  only queues atomic input edges; `imgm::pumpMenuInput()` applies them under
  `g_uiStateLock` at draw entry. `configOptionAdjustUnlocked()` is for callers
  already holding that lock.

## Directories

Created on every launch regardless of detected game:
`/data/DeadOps/`, `dump/`, `fonts/`, `sfx/`, `t5/{sp,mp}`, `t6/{sp,zm,mp}`,
`t7/{sp,zm,mp}`, `t8/`, `t9/{mp,zm}`, `iw7/{mp,zm}`. Assets are embedded in
the module; `sfx/` is staged from the binary at init.

## Build

```
msbuild source\DeadOps.sln /t:Rebuild /p:Configuration=Release /p:Platform=ORBIS
```
Requires `SCE_ORBIS_SDK_DIR`. Run `tools\build_vendor.bat` once after cloning
to build the vendored static libraries; no prebuilt link libraries are tracked.
`{fmt}` is header-only via `vendor/include/fmt`, so there is no `fmtlib.a`.
Changing embedded assets requires `python tools\gen_embedded_assets.py` before
the build. Post-build signs `DeadOps.prx` into `DeadOps.sprx` and calls
`tools/upload_sprx.bat` when a console is configured. Set `DEADOPS_PS4_HOST` /
`DEADOPS_PS4_HOST2` / `DEADOPS_PS4_FTP_PORT` to enable upload.

## Verify before upload

```
python BENCH_TOOLS\scripts\verify_build.py <menu.gsc> <DeadOps.sprx> <menu-source-dir> <gsc-tool.exe>
```
Checks fixup count, canonical field ceiling, refCount saturation, map-specific
imports, placeholders, and source hygiene. Must print `VERIFY: PASS`.
