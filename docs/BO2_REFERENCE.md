# BO2 Reference — learned from `libc.elf.c` (odyssey-t6 / ConsoleWare decompilation)

The decompiled file `C:\Users\HP\AppData\Local\Temp\opencode\libc.elf.c` is a Hex-Rays
dump of the **ConsoleWare BO2 mod menu** ("OffHost Menu", source path
`C:\Users\livef\Music\bo2\odyssey-t6`). ~401k lines, heavily stripped (19k `sub_`
functions). The useful data is in its strings and its on-console diagnostic files.

## Runtime offsets (T6_ZM, base 0x400000) — from `/data/bo2_imgui_boot.txt`
```
pad      rva=0xC3CCF0  slot=0x103CCF0  target=0x8004C60A0   (scePadReadState import)
video    rva=0xC3D748  slot=0x103D748  target=0x80045F8A0
gnm      rva=0xC3D8E0  slot=0x103D8E0  target=0x800475690
workload rva=0xC3D8E8  slot=0x103D8E8  target=0x800475410
cbuf     rva=0x368880   (from bo2_account.txt)
loadExec rawSymbol=0x8007D0EA0
```
Our hooks use weak-stub addresses (game-agnostic) rather than these fixed
offsets — keep it that way for multi-game support. These are documentation only.

## FOV mechanism
- Config keys `fov_enabled=`, `fov=%.1f`; value in global `dword_E00720`.
- Applied via an **external "FOV ELF"** through a control channel; status global
  `dword_E15358`: `-2`=CONTROL WRITE FAILED, `<0`=NEEDS FOV ELF, `1`=READY, `2`=ON.
- DeadOps uses direct `cg_fov` dvar write + per-frame lock — simpler and stronger
  (survives GSC/other-menu changes). Do NOT adopt the ELF channel.

## DLSYM resolver (`sub_69720`) — pattern adopted in `resolveLibraryExport()`
```c
SceKernelModule h = sceKernelLoadStartModule(path, 0, nullptr, 0, nullptr, nullptr);
// decompiled scene code used 5 args; SDK header declares 6 (pRes last).
sceKernelDlsym(h, symbol, &addr);
```
Used by the menu to resolve `libScePad.sprx → scePadReadState`, etc. Works for
already-loaded system libs. Our earlier 6-arg call failed with 0x80020002 only
because of the path chosen; this resolver is available in `utilities.hpp` for
future system-library hooks (e.g. EntitlementAccess).

## Input
- `protect_input=` option = "Protect Game Input" menu item (same idea as our
  `allow_analog` toggle). Hooks `scePadReadState` AND `scePadRead`.
- Pad export strings: `libScePad.sprx / scePadReadState`, `scePadGetHandle`.

## Dvar manipulation via Cbuf
Strings like `set cg_drawThroughWalls 1`, `set g_speed 560`, `set r_blur 0`,
`Engine.SetDvar(...)` through Lua, `execlua pcall(...)`. Confirms other menus
change dvars (why our FOV lock matters). Entry `"Cbuf_AddText"` at off_C06570.

## GSC injection assets
`_clientids.gsc`, `_shellshock.gsc`, `maps/mp/_ambientpackage.gsc`, `gsc_assets`,
`bo2_gsc_transfer.log` channel.

## No DLC logic
Only `"ZOMBIES DLC4"` / camo asset strings — confirms our AppContent hooks were
the right and only solution for DLC.

## Config / data files the menu uses
`/data/bo2_imgui_boot.txt` (diagnostics), `/data/bo2_account.txt` (stat/rank cmds),
`bo2_lua.log`, `bo2_gsc_transfer.log`, `bo2_stock_t6_main.luac`,
`bo2_feature_diagnostics.log`, `/data/ImGui Fonts/`, `/data/liborbisrender/cache/textures`.

## Development aids added to DeadOps
- `resolveLibraryExport()` in `utilities.hpp/.cpp` — generic SPRX symbol resolver.
- `dumpDiagnostics()` — writes `/data/DeadOps/diag.txt` with base, mode, hook
  addresses, build date. Read it via FTP instead of attaching ps4debug.
