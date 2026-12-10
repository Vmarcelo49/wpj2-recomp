# Wonder Project J2 — Recompiled

A native PC port of *Wonder Project J2: Koruro no Mori no Josette* (ワープロジェクトJ2),
the 1996 Enix/Givro adventure for Nintendo 64. It is a recompilation, not an
emulator: the game runs as a normal PC program, with a Vulkan renderer and PC
audio/input. Both the original Japanese text and a full English text fan
translation are playable.

This project was created with AI assistance (Z.ai GLM 5.2).

## Supported platforms

| Platform | Download | Requirements |
|---|---|---|
| Linux | AppImage (`WPJ2-Recomp-full-x86_64.AppImage`) | Vulkan-capable GPU and current graphics drivers |
| Windows 10/11 (64-bit) | ZIP (`wpj2-windows-x64-<version>.zip`) | Vulkan-capable GPU and current graphics drivers |

There is no macOS build. A reasonably modern PC (4+ CPU cores, 8+ GB RAM) is
recommended. The game runs at 60 FPS on tested hardware.

**No ROM is included.** You must supply your own legally obtained Japanese
copy of the game in `.z64` format.

## What you need

1. The release file for your platform (AppImage or Windows ZIP).
2. Your own Japanese Wonder Project J2 ROM (`.z64`). Its MD5 must be
   `0ff1f8628d8fe69582db54572d2bea79`.
3. A Vulkan-capable graphics card with up-to-date drivers (Intel, AMD or
   NVIDIA).

## Install and run

### Linux

1. Download the AppImage and make it executable:

   ```bash
   chmod +x WPJ2-Recomp-full-x86_64.AppImage
   ```

2. Put your Japanese `.z64` ROM **in the same folder** as the AppImage.
3. Run it by double-clicking, or from a terminal:

   ```bash
   ./WPJ2-Recomp-full-x86_64.AppImage
   ```

   If your system cannot mount AppImages (no FUSE), try
   `./WPJ2-Recomp-full-x86_64.AppImage --appimage-extract-and-run`.

### Windows

1. Download the ZIP and extract the **whole archive** into a folder (do not
   move the `.exe` on its own — it needs the DLLs beside it).
2. Put your Japanese `.z64` ROM **in the same folder** as
   `WPJ2-Recompiled.exe`.
3. Double-click `WPJ2-Recompiled.exe`.

The first launch may take a few seconds while the game prepares its files.

## ROM detection

On startup the launcher looks for a valid ROM in the folder containing the
executable (for AppImages, the folder containing the AppImage). If it cannot
find one, it shows that folder and asks for the ROM. Either:

- drop the ROM file onto the launcher window, or
- copy it into that folder (**Open folder** opens it) and choose
  **Check again**. The launcher also looks again whenever its window gets the
  focus back.

Once a valid ROM is found, the settings menu appears.

## Launcher and settings

The launcher is the first screen you see, styled after the game's own menus.
Click a value to choose it, or use the keyboard (**Up/Down** pick a row,
**Left/Right** change it) or a gamepad (D-pad, **A**, **Start** to play). The
message box at the bottom explains whatever the hand points at.

| Setting | Options |
|---|---|
| Language | Japanese (original) or English (fan translation) |
| Mode | Window / Fullscreen |
| Scaling | Integer (sharp 4:3 with borders) / Stretch (fill window) |
| Renderer | Auto, D3D12 (Windows), or Vulkan |
| Volume | 0–100 % (drag the slider or use the mouse wheel) |
| Mouse | On / Off: guide Bird with the mouse |
| Fast forward | 2x, 3x, 4x, 6x or 8x, used by Tab / F6 |
| Widescreen | On / Off: fill a wide window (see below) |
| Text | Smooth (high-resolution font) / Pixel (the original font) |
| Dev menu | Off / On: start in the game's developer menu |

Press **Play** (or **Enter**) to start the game; your settings are saved at
the same time. **Save settings** (or **S**) saves without playing,
**Controls** (or **F1**) lists every control, and **Esc** quits. Selecting
English automatically creates the translated ROM from your Japanese ROM and
the bundled patch.

Japanese and English use separate game files and separate save/config folders,
so your progress in one language does not affect the other.

## Playing

### Controls

| N64 button | Keyboard | Gamepad | Mouse |
|---|---|---|---|
| A | Enter / Space | A | Left click |
| B | Left Shift / Right Shift / Z | B or Y | Right click |
| Z | X | X | Middle click |
| Start | C / Backspace | Start or Back | — |
| L / R | Q / E | LB / RB | Back / forward side buttons |
| C-left / C-right | J / L | — | Wheel up / down (item bar) |
| C-up / C-down | I / K | — | — |
| D-pad | Arrow keys or WASD | D-pad | — |
| Analog stick | — | Left stick | Move (Bird or the menu hand) |

You talk to Josette through Bird, the game's cursor. With the mouse, Bird (or
the pointing hand in menus) simply follows the pointer; the stick still works
too. Gamepads are supported through SDL2 and can be plugged in while the game
is running.

### In-game hotkeys

| Key | Action |
|---|---|
| **Esc** or **F1** | Controls panel (pauses the game); the same key closes it |
| **Tab** (hold) | Fast forward |
| **F6** | Fast forward on / off |
| **F7** | Change the fast-forward speed (2x, 3x, 4x, 6x, 8x) |
| **F8** | Developer menu on / off (**R** opens it in game) |
| **F4** | Dialog text: smooth font ↔ original pixel font |
| **F9** | Toggle integer scaling ↔ stretch to screen |
| **F10** | Widescreen on / off |
| **F11** | Toggle fullscreen |

The controls panel is the launcher's Controls page drawn over the game: every
keyboard, mouse and gamepad binding and these hotkeys. The game is paused while
it is open (the title shows `[PAUSED]`) and resumes when you close it.

The window title shows `[>> 4x]` while fast forward is on. To skip the long
opening, turn on the developer menu, choose **SCENE SELECT**, set scene 1-1
(A / B change the scene, the C buttons the room) and press **L**.

### Widescreen

With **Widescreen** on (the default) and a window wider than 4:3, the picture
fills the whole window. The 2D scenes draw more of the world on both sides of
the original 4:3 view, so wide rooms show more of the scenery while Josette
walks, and Bird can fly over the extra area. 3D scenes such as the submarine
use the full width too. Beyond the edges of a room the game has nothing to
draw, so those areas stay black. In a 4:3 window nothing changes.

### Dialog text

With **Text** set to **Smooth** (the default), the dialog boxes draw their text
with a high-resolution vector font (Noto Sans CJK JP) in the same place and
color as the original pixel font, in both Japanese and English. Other text,
such as menus, keeps the original font. **F4** switches while playing.

### Saves

The original game uses a Controller Pak. The PC port emulates it automatically;
you do not need to configure anything. Use the game's own save menu to record
progress. Save files are stored per language in the launcher's config folder
under your user profile — keep them if you want to keep your progress, and do
not mix Japanese and English save folders.

## Troubleshooting

| Problem | What to try |
|---|---|
| "ROM NOT DETECTED" | Put the Japanese `.z64` beside the executable/AppImage, then press **Check for Rom**. The ROM must be the original Japanese game (MD5 above). |
| Black screen or Vulkan error | Select **D3D12** (Windows) or **Vulkan** (Linux) in the launcher graphics setting and update your graphics drivers. On Linux Wayland, try `SDL_VIDEODRIVER=wayland` before the executable name. |
| AppImage will not open | Give it execute permission, or install FUSE. Otherwise try `--appimage-extract-and-run`. |
| Windows says a DLL is missing | Re-extract the entire ZIP; the `.exe` must stay with its DLL files. |
| No sound | Check your system volume and the launcher's audio volume setting. |
| Gamepad not detected | Reconnect the controller; SDL2 supports hot-plug. Keyboard always works. |
| English text missing or patch error | Keep the bundled `Wpj2e_v1_z64.ips` with the release files and start from an unmodified Japanese ROM. |
| Saves not appearing | Save from inside the game. Progress is stored per language; check the `jp` / `en` config folder. |
| Poor performance | Update GPU drivers and close other demanding applications. |

## Legal note

The source code is released under the [MIT License](LICENSE). The bundled
fonts (Roboto in the launcher, a subset of Noto Sans CJK JP for dialog text)
are under the SIL Open Font License; see `resources/fonts`. This project does
**not** include or distribute any ROM, game assets, or copyrighted game data.
You must provide your own legally obtained copy of Wonder Project J2. The
community English translation patch is included as data only. Software
recompilation is used here as a preservation technique; respect the rights of
the original copyright holders.

## More information

- [Changelog](CHANGELOG.md) — what changed in each release
- [Building and packaging](docs/BUILDING.md) — source builds, toolchain, release scripts, tests
- [English translation details](docs/13-english-patch.md)
- [Launcher details](docs/17-launcher.md)
- [Technical profile](docs/01-technical-profile.md)
- [Save system](docs/05-save-system.md)
