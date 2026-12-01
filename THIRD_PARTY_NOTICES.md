# Third-party notices

DeadOps' own source is MIT-licensed (see `LICENSE`). The components below are
distributed under their own license terms. Their original copyright and license
headers are retained in the source files; this file is an index, not a
replacement for those headers.

## T6 GSC compiler backend

- **Files:** `source/compiler/**`
- **Copyright:** 2023 xensik. All rights reserved.
- **License:** GNU General Public License v3, as stated in the source headers.
- **Note:** The MIT license in `LICENSE` does not apply to these files.

## GNU Bison parser skeleton

- **Files:** `source/compiler/t6/parser.cpp`, `source/compiler/t6/parser.hpp`
- **Copyright:** (C) 2002-2015, 2018-2021 Free Software Foundation, Inc.
- **License:** GPL v3 or later, with the Bison parser skeleton exception stated
  in the file headers.

## Hacker Disassembler Engine 64 (HDE64)

- **Files:** `source/detour/HDE64.*`, `source/detour/Table64.h`,
  `source/vendor/minhook/hde/hde64.*`, `source/vendor/minhook/hde/table64.h`
- **Copyright:** (c) 2008-2009, Vyacheslav Patkov.
- **License:** BSD-style terms stated in the source headers.

## MinHook

- **Files:** `source/vendor/minhook/**`
- **Copyright:** (C) 2009-2017 Tsuda Kageyu.
- **License:** BSD-style terms stated in the source headers.

## {fmt}

- **Files:** `source/vendor/include/fmt/**` (header-only via `FMT_HEADER_ONLY`)
- **Copyright:** (c) 2012 - present, Victor Zverovich and fmt contributors.
- **License:** MIT, as stated in `source/vendor/include/fmt/format.h`.

## Dear ImGui

- **Files:** `source/vendor/liborbisrender/source/renderer/imgui/**`
- **Version:** 1.92.7
- **License:** MIT, as stated in `imgui.cpp`.
- Bundled stb headers (`imstb_rectpack.h`, `imstb_textedit.h`,
  `imstb_truetype.h`, `stb_image.h`) carry the STB dual license; their
  "ALTERNATIVE A - MIT License" text is retained in each file.

## liborbisrender / liborbisutil

- **Files:** `source/vendor/liborbisrender/**`, `source/vendor/liborbisutil/**`
- No separate license file was supplied with these sources. All original
  notices present in the files are retained.

## Prebuilt static libraries

- **Files:** `source/vendor/lib/*.a`
- Built from the components above. Each library is distributed under the
  license of its source component.

## ImGuiMMenu inline colour tokens

- **Source:** ImGuiMMenu by sneakyevil (Unlicense). Ported into
  `source/core/ui/menu.hpp` (`parseRich` / `plainRich`),
  `source/core/ui/imgm_menu.hpp` and `source/core/ui/imgm/**`.
- **License:** Unlicense (public domain), as stated in that project's LICENSE.

## GoldHEN syscall interface

- **Files:** `source/platform/**`
- Thin interface declarations for the console's syscall API. No third-party
  source code is bundled.

## ELF downgrade utility

- **Files:** `source/tools/downgrade_elf.py`
- **(c) flatz.** Retained from the original utility; see the file header.

## GoldHEN command structures

- **Files:** `source/platform/goldhen.h`, `source/vendor/stub/Include/Defs/KernelExtDefs.h`
- Command IDs and structure layouts follow the console SDK interface. Source
  citations are preserved in the file headers.

## ImGuiMMenu (adapted)

`source/core/ui/imgm/` and `source/core/ui/imgm_menu.hpp` are an adaptation of
the ImGuiMMenu renderer for the ORBIS renderer and DeadOps input model. The
Option classes in `source/core/ui/options.hpp` supply row names,
actions and value text only

## GSC Labs SPRX (RE tools port)

- **Files:** `source/core/app/utilities.cpp`, `source/core/app/main.cpp`,
  `source/games/t7/t7_spt.cpp`, `source/games/t7/t7_spt.h`
- Runtime `DB_FindXAssetHeader` resolution (`ui_scrollbar` xref, callee/function-start
  walk), dynamic ScriptParseTree lookup, and the large-script buffer-carving path are
  adapted from GSC Labs SPRX (`PS4/utilities.cpp`, `PS4/main.cpp`, `PS4/definitions.hpp`).
- **License:** GNU General Public License v3 or later. Those ported routines, and
  the DeadOps build containing them, are distributed under GPL-3.0-or-later.
