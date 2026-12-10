# Changelog

What changed in each release of Wonder Project J2 — Recompiled. Every version
is a git tag; the GitHub release of the same name has the downloads.

## 0.1.0-rc4 — 2026-12-10

### Added

- **Controls panel in game:** **Esc** or **F1** shows every keyboard, mouse and
  gamepad binding and the hotkeys over the game, and pauses the game; the same
  key closes it. Neither key had a function in game before
  ([docs/18-controls.md](docs/18-controls.md)).
- **Mouse control:** Bird and the menu hand follow the pointer. Left, right and
  middle click are A, B and Z, the wheel is C-left / C-right (item bar) and the
  side buttons are L / R. Can be turned off in the launcher.
- **Fast forward:** hold **Tab**, or **F6** to toggle; **F7** or the launcher
  chooses 2x to 8x. The window title shows the speed.
- **Widescreen** (on by default, **F10**): 2D scenes show more of the world on
  both sides of the 4:3 view, and 3D scenes fill the width.
- **Smooth dialog text** (on by default, **F4**): dialog boxes draw their text
  with a high-resolution font in Japanese and English.
- **Developer menu** (**F8**, then **R** in game): the game's own scene, event
  and sound select, for example to skip the long introduction.

### Changed

- Redesigned launcher in the style of the game's menus, with mouse, keyboard
  and gamepad navigation, drag-and-drop ROM detection, a Controls page and
  settings for the new features.
- New application icon.
- The Windows package includes the Noto Sans CJK font license, and all
  packages include this changelog.

## 0.1.0-rc3 — 2026-11-20

- "Variant" is now shown as **Language**.
- Removed the manual **Generate EN ROM** option: choosing **English** creates
  the translated ROM automatically from the Japanese ROM and the bundled patch.
- **Launch** is the last launcher option.

## 0.1.0-rc2 — 2026-11-20

- Fixes the first-launch Vulkan error reported against rc1: the AppImage keeps
  the system Vulkan ICD search paths.
- The launcher can choose **Auto**, **D3D12** or **Vulkan**.
- Renderer errors name the graphics backend actually in use.
- A ROM passed as an AppImage argument is accepted.

## 0.1.0-rc1 — 2026-11-20

First packaged release candidate.

- Japanese and the full English fan translation, chosen in the launcher.
- Launcher settings for language, fullscreen, integer scaling and volume.
- Keyboard and SDL2 gamepad support, including L / R and the C buttons.
- Emulated Controller Pak saves.
- Bundled `Wpj2e_v1_z64.ips` translation patch.
