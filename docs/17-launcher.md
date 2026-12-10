# 17 — Startup Launcher and Language Selection

## Research: how other N64 recomps do it

`Zelda64Recomp` keeps its launcher **inside the game process**. Its RmlUi
launcher validates the user-provided ROM with `recomp::select_rom()`, shows
"Select ROM / Play / Controls / Settings / Mods", and calls
`recomp::start_game(game_id)` when the user presses Play
([`src/ui/ui_launcher.cpp`](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/dev/src/ui/ui_launcher.cpp),
local research copy: `wpj2-work/z64recomp-research/src/ui/ui_launcher.cpp`).
The main program registers one `recomp::GameEntry`, loads JSON settings, and
calls `recomp::start()`
([`src/main/main.cpp`](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/dev/src/main/main.cpp),
[`src/game/config.cpp`](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/dev/src/game/config.cpp)).
That works because one CPU binary serves one supported ROM.

The shared [recomp-ui](https://github.com/RetroPortingToolKit/recomp-ui)
project generalizes this pattern: a console-agnostic Dear ImGui launcher sends
a `SystemProfile` plus host-provided facts through a small C ABI, and hosts
retain ROM checks and direct-boot setup. It also standardizes CLI switches
`--launcher`, `--no-launcher`, and `--skip-launcher`
([recomp-ui README](https://github.com/RetroPortingToolKit/recomp-ui#readme),
[architecture](https://github.com/RetroPortingToolKit/recomp-ui/blob/main/docs/ARCHITECTURE.md)).
Local copies are under `wpj2-work/recomp-ui-research/`.

## Why WPJ2 needs a different shape

WPJ2 has two mutually incompatible native binaries:

- **JP**: recompiled from the original Japanese ELF/ROM.
- **EN**: recompiled from the canonical translated ROM; 175 executable words
  change across 34 functions ([doc 13](13-english-patch.md)).

A single-process launcher that merely calls `recomp::start_game()` cannot swap
the CPU code. A runtime IPS patch cannot fix this either, because execution
comes from generated C. Therefore the launcher is a **small separate process**
that selects a variant, validates/prepares its ROM, and `exec`s the matching
game binary with an explicit environment.

## Implemented minimal launcher

Sources live in `src/launcher/` and depend only on SDL2 plus the C++ standard
library. There is no Dear ImGui, RmlUi, or scripting dependency. The launcher
is intended for **manually built, VERSION-gated releases**: it never builds the
game, never publishes artifacts, and never runs in CI. The release version is
the checked-in `VERSION` file (currently `0.1.0-rc1`); manual release scripts
must gate on that value before packaging the launcher and both game binaries.

| File | Purpose |
|---|---|
| `launcher_core.hpp/.cpp` | config, ROM verification, IPS application, launch plan, process launch |
| `main.cpp` | SDL2 menu and CLI front end |
| `build.sh` | standalone build script (no CMake changes required) |
| `test.sh` | compile + CLI smoke test |

Build directly:

```bash
cd /home/marcelo/Agent/wpj2-recomp
./src/launcher/build.sh ./build/wpj2-launcher
```

The SDL UI uses Roboto (SIL OFL 1.1). The TTF and its license are kept in
`resources/fonts/`; `scripts/generate_launcher_font.py` bakes antialiased
printable ASCII for four faces (Regular 14/18 px, Bold 18/36 px), cropped to
each glyph's ink, into `src/launcher/embedded_font.hpp`. The launcher packs
them into SDL textures at startup and needs no runtime font library.

### Look and feel

The UI copies the look of the game's own menus rather than any of its art:
everything is drawn at runtime with `SDL_RenderGeometry` (antialiased
polygons, SDL 2.0.18+). Settings sit on parchment pinned to wooden boards,
the chosen value gets the game's light-blue box, a pointing hand marks the
focused row, and an olive message box with a golden rim describes it. A small
bird watches the hand from its log. The layout is a 960x600 canvas scaled to
fit the window; the sky, sea and forest behind it fill any extra space.

### ROM page

On startup the launcher searches the folder containing the running executable
(and, for AppImages, the folder containing the AppImage) for a valid Japanese
or English ROM. If none is found, the board shows that folder, a drop target
and two actions: **Check again** and **Open folder** (`SDL_OpenURL`). Dropping
a ROM on the window verifies it and selects it; the search also runs again
when the window regains focus.

### Settings page

| Row | Values | Config key / game variable |
|---|---|---|
| Language | Japanese, English | `variant` / `WPJ2_VARIANT` |
| Mode | Window, Fullscreen | `fullscreen` / `WPJ2_FULLSCREEN` |
| Scaling | Integer, Stretch | `integer_scaling` / `WPJ2_INTEGER_SCALING` |
| Renderer | Auto, D3D12 (Windows), Vulkan | `graphics_api` / `WPJ2_GRAPHICS_API` |
| Volume | 0–100 in steps of 5 | `audio_volume` / `WPJ2_AUDIO_VOLUME` |
| Mouse | Off, On | `mouse_control` / `WPJ2_MOUSE` |
| Fast forward | 2x 3x 4x 6x 8x | `fast_forward_speed` / `WPJ2_FF_SPEED` |
| Widescreen | Off, On | `widescreen` / `WPJ2_WIDESCREEN` |
| Text | Pixel, Smooth | `hd_text` / `WPJ2_HD_TEXT` |
| Dev menu | Off, On | `debug_menu` / `WPJ2_DEBUG_MENU` |

Under the language row the launcher reports whether the selected version can
start (ROM found, English ROM to be made from the Japanese one, patch or game
executable missing). **Play** stays disabled, with the reason, until it can.

Input:

- Mouse: hover moves the hand, click a value, drag the volume slider, wheel
  over the volume or speed rows.
- Keyboard: Up/Down (or Tab) pick a row, Left/Right change it, Space cycles
  a value, Enter plays (or runs the focused action), S saves, F1 or H shows
  the controls, F5 searches for ROMs again, Esc quits.
- Gamepad: D-pad or left stick, A activates, Start plays, Back shows the
  controls.

**Play** saves the INI config, prepares the ROM and launches the matching
executable. **Controls** opens a sheet with the keyboard, mouse, gamepad and
in-game hotkeys. The same sheet opens in game with Esc or F1: both are drawn by
`draw_controls_panel` in `src/ui/controls_panel.cpp`.

For automated checks, `WPJ2_LAUNCHER_SCRIPT=<file>` feeds scripted input, one
command per frame, in design coordinates: `move X Y`, `click X Y`,
`rclick X Y`, `down X Y`, `up X Y`, `wheel N`, `key NAME` (SDL key names such
as `Down` or `F1`), `drop PATH` and `wait MS`.

A no-GUI path is available for scripts and testing:

```bash
./build/wpj2-launcher --no-gui --dry-run --variant en \
  --jp-rom /path/to/wpj2.j1.z64 \
  --en-rom ./input/wpj2.en.z64 \
  --game-en ./build-en/wpj2
```

Use `--help` for all options. `--no-launcher` semantics from recomp-ui can be
approximated by saving `skip_launcher=1` in the host wrapper; the current game
binary does not read that setting yet.

## Configuration

Default config: `~/.config/wpj2-recomp/launcher.ini` (override with `--config`).
It is a small INI file with these keys:

```ini
variant=en
jp_rom=input/wpj2.j1.z64
en_rom=input/wpj2.en.z64
ips_patch=patches/Wpj2e_v1_z64.ips
game_jp=bin/wpj2-jp
game_en=bin/wpj2-en
config_dir=
fullscreen=0
integer_scaling=1
audio_volume=100
graphics_api=Auto
widescreen=1
hd_text=1
mouse_control=1
fast_forward_speed=4
debug_menu=0
skip_launcher=0
```

The values above are development defaults. A manual release writes absolute
paths for `bin/wpj2-jp`, `bin/wpj2-en`, the bundled IPS, and the user's chosen
ROM locations. The launcher also recognizes the release executable names
`bin/wpj2-jp`, `bin/wpj2-en`, `wpj2-jp`, and `wpj2-en` relative to the current
directory when the configured path is absent.

Each variant gets its own runtime config directory:
`<config_dir>/jp` or `<config_dir>/en`. This prevents mixing saves and cached
ROMs between Japanese and English builds.

Release packaging remains a manual, VERSION-gated step: build the two binaries
and launcher from the same source revision, verify the patch/hashes, then
assemble the archive. The launcher itself does not trigger builds or uploads.

## Environment contract passed to the game

| Variable | Meaning |
|---|---|
| `WPJ2_LAUNCHER=1` | Marks a launcher-initiated session |
| `WPJ2_VARIANT=jp|en` | Selected translation variant |
| `WPJ2_ROM` | Absolute path to the verified ROM for that variant |
| `WPJ2_CONFIG_DIR` | Per-variant runtime config/save directory |
| `WPJ2_FULLSCREEN=0|1` | Requested window mode |
| `WPJ2_INTEGER_SCALING=0|1` | Requested scaling mode |
| `WPJ2_AUDIO_VOLUME=0..100` | Requested volume |
| `WPJ2_GRAPHICS_API` | Auto, D3D12, Vulkan or Metal |
| `WPJ2_WIDESCREEN=0|1` | Fill windows wider than 4:3 (default 1) |
| `WPJ2_HD_TEXT=0|1` | Dialog text in the vector font (default 1) |
| `WPJ2_MOUSE=0|1` | Guide Bird with the mouse (default 1) |
| `WPJ2_FF_SPEED=2..16` | Fast-forward multiplier for Tab / F6 (default 4) |
| `WPJ2_DEBUG_MENU=0|1` | Start in the game's developer menu (default 0) |

`WPJ2_ROM` and `WPJ2_CONFIG_DIR` are already honored by `src/main.cpp`.
The other five are emitted by the launcher but require the game-side
integration listed below. Unlike recomp-ui's in-process `recomp::start_game()`,
this is an explicit process boundary, so settings must travel through the
environment or a shared config file.

## Translation patch handling

The launcher does **not** trust a stale `input/wpj2.en.z64`:

1. Verify the Japanese ROM size and CIC6102 checksum
   (`e43c9765 05b1c1be`).
2. Verify the English ROM size and CIC6102 checksum
   (`4f1e88f7 4a5a3f96`).
3. If the English ROM is missing/invalid, applying the IPS is automatic when
   English is launched. The tracked IPS uses the correct RLE order: `count` is
   two-byte big-endian field, `value` is the following byte.
4. Reject patches whose output is not exactly 8,912,896 bytes, and re-verify
   the generated image before launching.

In CLI testing, the generated ROM was byte-identical to the independent
Flips-produced canonical image (XXH3-64 `0xEDF6BD1A8E68B1DC`). The game binary
still performs its own XXH3 hash check through librecomp.

## Integration requirements (not implemented here)

I did not edit `CMakeLists.txt` or `src/main.cpp`, as requested.

1. **CMake**: add `add_executable(wpj2-launcher src/launcher/main.cpp
   src/launcher/launcher_core.cpp)`, link SDL2, and install it beside both game
   binaries. `build.sh` is the standalone equivalent. Keep this target out of
   automatic CI; include it only in manually gated release builds.
2. **Game settings**: teach `src/main.cpp` to read `WPJ2_FULLSCREEN`,
   `WPJ2_INTEGER_SCALING`, and `WPJ2_AUDIO_VOLUME`. `WPJ2_VARIANT` can be used
   for diagnostics and to refuse a mismatched executable early.
3. **Packaging**: ship both `wpj2.jp` and `wpj2.en` (or `build/wpj2` and
   `build-en/wpj2`) plus `patches/Wpj2e_v1_z64.ips` when the English build is
   included.
4. **ROM discovery**: the default paths assume the launcher runs from the repo
   root. Installers should write absolute paths into `launcher.ini`.
5. **Optional**: adopt recomp-ui-style `--no-launcher` / `--skip-launcher`
   switches in the game binary if a single executable is later desired.

## Verification status

No GUI was used. The launcher was compiled with `-Wall -Wextra -Wpedantic` and
exercised through `--no-gui --dry-run`:

- JP variant produced the expected `WPJ2_VARIANT=jp`, JP ROM path, per-variant
  config directory, and Japanese executable.
- EN variant generated the canonical English ROM from the tracked IPS, verified
  its CIC checksum, and produced the EN launch plan.
- The generated ROM matched `wpj2-work/reference/english.z64` byte-for-byte.
