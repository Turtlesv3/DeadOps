# DeadOps architecture

This is a short developer note. Read it before changing a menu row or a config
value. For install and usage, see the main [README](README.md).

## How one menu row gets drawn

```
core/ui/options.hpp       A row's name, value and action
        |
core/ui/menu.cpp          Builds the submenus and picks the rows
        |
core/ui/menu.hpp          Keeps the submenu stack, cursor, toasts and input state
        |
core/ui/imgm_menu.hpp     Turns a row into a renderer item; sends button edges in
        |
core/ui/imgm/Include.hpp  Draws the frame
        |
vendor/liborbisrender     Runs the frame from the game's flip hook
```

The renderer owns how the menu looks: header, rows, checkboxes, arrows, footer,
description and fonts. DeadOps owns what the rows say and what they do. There is
only one menu renderer.

## Where things live

| Path | What it owns |
|---|---|
| `core/render/overlay.cpp` | Frame callback, pad state, config reload, lobby panel |
| `core/render/gui_audio.cpp` | Menu sounds, on-screen keypad |
| `core/render/gui_fonts.cpp` | Font selection |
| `core/config/config.cpp/.hpp` | The single ini file |
| `core/config/gui_config.cpp/.hpp` | Config rows, theme, palette |
| `core/re/sprx_compat.cpp` | Game memory and zone helpers |
| `core/app/input.cpp` | Pad hook and button edges |
| `core/ui/menu.cpp/.hpp` | Option tree, submenus, toasts, input state |
| `core/ui/options.hpp` | Row data, value text and actions |
| `core/ui/imgm_menu.hpp` | Row-to-item mapping, palette, input pump |
| `core/ui/imgm/` | Menu renderer, fonts, item classes |
| `core/session/forcehost.cpp`, `weapon.cpp`, `lobby.cpp` | BO2 session features |
| `core/session/session_info.cpp` | Lobby panel data |
| `core/log/log.cpp` | Logs, bug reports, config probe list |

## Menu renderer notes

`source/core/ui/imgm/` is the menu base adapted for DeadOps (Unlicense). Do not
"restore" the original shape. The differences are on purpose:

- Names are inside `deadops_ui::imgm`; `IMMENU_INLINE` is `inline`.
- Sizes come from config fields instead of fixed pixel constants.
- Extra palette fields and override colour are supported.
- Gamepad input comes from our pad hook, not ImGui polling.
- Native keybind and text-popup paths are disabled.
- `C_ImMMenuItemValue` adds dynamic text and the Save colors swatch.
- Two renderer bugs are fixed: empty-string deref and out-of-bounds read.
- The three font blobs stay at their original sizes. Do not replace them with a
  scaled font file.

## Config lifecycle

`config::init()` reads `/data/DeadOps/deadops.ini`. `overlayLoadConfig()` maps it
into the live overlay and theme values. `config::reloadIfChanged()` runs from the
frame callback and applies outside edits. The `general`, `probe` and `sprx`
sections need a plugin restart.

Saving writes a temporary file and then renames it over the ini. Use
`overlay::saveConfig()`; do not write the file directly.

## Rules

- New rows go in `options.hpp` and `ui/menu.cpp`. Do not add drawing there.
- Visual changes go in the renderer or the bridge, not in an option class.
- Generated files are build output. Edit their generators in `source/tools/`.
- Build must finish with no errors before upload.
