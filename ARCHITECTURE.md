# DeadOps architecture

Read this before changing anything that renders a menu row or reads config.

## One row, end to end

```
core/ui/options.hpp        Option/NumberOption/ToggleOption/...  (name, value, action only)
        |
core/ui/menu.cpp           buildRoot/buildConfig/buildSession/... assemble the submenu tree
        |
core/ui/menu.hpp           submenu stack, selection, toasts, atomic pad edges
        |
core/ui/imgm_menu.hpp      addRows() maps an option to a base item; pumpMenuInput/syncSelection
        |
core/ui/imgm/Include.hpp   C_ImMMenu::Begin/End draws the frame (unmodified base API shape)
        |
vendor/liborbisrender/...  flip hook -> overlay::renderCallback -> imgm::draw() -> end_frame
```

The base renderer owns **all** visual design: header, title, rows, separators,
checkboxes, arrows, footer, description and fonts. DeadOps owns only the option
model and the data shown in rows. There is no second GUI layer.

## File ownership

| File | Owns |
|---|---|
| `core/overlay.cpp` | render callback, pad handling, init/shutdown, lobby panel |
| `core/gui_fonts.cpp/.hpp` | font atlas loading, face selection and font name table |
| `core/gui_config.cpp/.hpp` | config/theme load/save, config option API, shared config state |
| `core/gui_audio.cpp/.hpp` | menu audio backend and on-screen number editor |
| `core/game_memory.hpp` | shared GoldHEN read/write/dvar helpers |
| `core/input.cpp` | pad hook and input edges (`g_pending` / `g_held`) |
| `core/ui/menu.cpp/.hpp` | option tree, submenus, toasts, input state |
| `core/ui/options.hpp` | option classes: data, value text, actions |
| `core/ui/imgm_menu.hpp` | bridge: base item mapping, palette/size mapping, input pump |
| `core/ui/imgm/**` | ImGuiMMenu base (Include, Items, TextMultiColor, Fonts) |
| `core/config.cpp/.hpp` | the single ini file, `/data/DeadOps/deadops.ini` |
| `core/forcehost.cpp`, `weapon.cpp`, `lobby.cpp` | T6 feature state and dvar enforcement |
| `core/session_info.cpp` | lobby info panel data |
| `core/log.cpp` | tiered log, bug report, config probe list |

## ImGuiMMenu port notes

`source/core/ui/imgm/` is derived from upstream `ImGuiMMenu-main` (Unlicense).
These differences are **deliberate**; do not "restore" them:

- Names wrapped in `deadops_ui::imgm`; `IMMENU_INLINE` is `inline`.
- Runtime size fields (`TitleHeight`, `RowHeight`, `FooterHeight`,
  `DescriptionHeight`, `BreakSize`, `DescriptionSize`, `Padding`, `ScrollSpeed`)
  replace hard-coded `->FontSize` / pixel constants.
- Extra palette fields and override colour in `TextMultiColor::Draw`.
- `m_EnableNative = false`: gamepad comes from the pad hook, not ImGui polling.
- Native keybind and InputText popup paths are unreachable by design.
- `C_ImMMenuItemValue` is the one added item type, for dynamic text and the
  Save colors swatch. Numbers, vectors and booleans use the base item types.
- Two upstream bugs are fixed in `TextMultiColor.hpp`: empty-string deref and
  out-of-bounds read.
- All three compressed font blobs are byte-identical to upstream. The base
  `Initialize()` loads them at native 16/16/32px; do not swap in a scaled TTF.

## Config lifecycle

`config::init()` reads `/data/DeadOps/deadops.ini`. `overlay::overlayLoadConfig()`
maps it into `OverlayConfig` / `guiStyle`. `config::reloadIfChanged()` is called
from the render callback; overlay/gui values are re-applied there. Startup-only
sections (`general`, `probe`, `sprx`, `overlay.info_ip`) require a plugin restart.
Save is `overlay::saveConfig()` -> `config::save()` (atomic temp + rename).

## Rules

- New rows go in `options.hpp` + `ui/menu.cpp`; never add drawing to them.
- New visual behaviour goes in the base or the bridge, never in an option class.
- Generated files (`embedded_assets.hpp`, `build_info.hpp`) are prebuild output;
  edit their generators, not the headers.
- Verify with `verify_build.py` before upload.
