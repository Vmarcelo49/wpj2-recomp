# 18 — Controls

Wonder Project J2 was designed for the Nintendo 64 controller. The native port
accepts a keyboard or up to four SDL2 gamepads.

## Keyboard (Player 1)

| N64 button | Keyboard |
|---|---|
| A (confirm / action) | Enter or Space |
| B (cancel) | Left Shift, Right Shift, or Z |
| Z (talk / contextual) | X |
| Start (menu) | C or Backspace |
| D-pad Up | Up arrow or W |
| D-pad Down | Down arrow or S |
| D-pad Left | Left arrow or A |
| D-pad Right | Right arrow or D |
| L shoulder | Q |
| R shoulder | E |
| C-up | I |
| C-down | K |
| C-left | J |
| C-right | L |

The keyboard is always available as Player 1. If a gamepad is also connected
on port 1, its buttons are merged with the keyboard.

## Gamepad

| N64 button | SDL gamepad |
|---|---|
| A | A (south) |
| B | B (east) or Y (north) |
| Z | X (west) |
| L shoulder | L (left shoulder) |
| R shoulder | R (right shoulder) |
| Start | Start or Back |
| D-pad | D-pad |
| Analog stick | Left stick |

Gamepads are detected automatically, including hot-plug. The first gamepad
becomes Player 1, the next Player 2, and so on, up to four players.

The left stick drives the N64 analog stick. A small dead zone removes drift,
and the vertical axis is inverted to match the N64 convention (pushing the
stick **up** produces a positive Y value).

## Mouse (Bird cursor)

The game is played by guiding **Bird**, the little robot that relays your
commands to Josette, or the pointing hand in menus. The port moves that cursor
straight to the mouse pointer, so the mouse works like a pointing device:

| Mouse | N64 button |
|---|---|
| Move | Bird / menu hand follows the pointer |
| Left click | A |
| Right click | B |
| Middle click | Z |
| Wheel up / down | C-left / C-right (scroll the item bar) |
| Back / forward side buttons | L / R |

The mouse only takes over the cursor after it moves, so the stick keeps
working. It is disabled with the launcher's **Mouse: Off** (or
`WPJ2_MOUSE=0`). The cursor locations come from RAM research documented in
`src/game/bird_cursor.cpp`.

## Fast forward

| Key | Action |
|---|---|
| Tab (hold) | Fast forward while held |
| F6 | Fast forward on / off |
| F7 | Next speed: 2x, 3x, 4x, 6x, 8x |

The speed starts at the launcher's **Fast forward** value (`WPJ2_FF_SPEED`,
2..16, default 4). The game's clock runs that many times faster, so
everything happens sooner. The window title shows `[>> Nx]` while it is
active.

## Developer menu

The game still contains its developers' menu: SCENE SELECT, FILM SELECT,
EVENT SELECT, OBJECT CHECK, BG CHECK, SOUND CHECK and more. **F8** (or the
launcher's **Dev menu: On**, `WPJ2_DEBUG_MENU=1`) enables it: the game boots
into it and **R** opens it in game.

In SCENE SELECT:

| Button | Effect |
|---|---|
| A / B | Scene +1 / -1 |
| C-down / C-left | Room +1 / -1 |
| C-right / C-up | Room +10 / -10 |
| L | Start the selected scene |

Scene 0-0 plays the opening; scene **1-1** drops straight into play, which
skips the long introduction (its short circuit dialogue still plays).
D-right switches the game to a debug microcode that RT64 cannot emulate
(D-left switches back); meanwhile the renderer keeps drawing with the regular
one.

## Controller Pak (saves)

WPJ2 saves exclusively to a Controller Pak; it has no EEPROM or FlashRAM.

Port 1 always reports a Controller Pak so the game will boot and initialise
its save filesystem. The Pak is stored on disk as
`controller_pak_0.bin` inside the active config directory. Additional numbered
Pak files are used for other ports.

Because the reported Pak is synthetic, rumble commands from the game never
vibrate a physical controller. WPJ2 does not use rumble for gameplay.

## Controls panel

**Esc** or **F1** opens a panel with every binding: the launcher's Controls page
(keyboard, mouse, gamepad and the hotkeys below), drawn over the game. The same
key closes it, and either key works for either action.

Neither key had a function in game. The N64 controller has no Esc, the keyboard
mapping above does not use it, and the port never bound it (fullscreen is F11,
quitting is closing the window). F1 is RT64's inspector shortcut only in RT64
developer mode, which this port never enables, so RT64 does not see it either.
Esc was kept rather than moved because it is where players look for a pause or
help screen; it does not quit the game or leave fullscreen.

The game is paused while the panel is open:

- `patches/N64ModernRuntime/game-pause.patch` adds `ultramodern::set_game_paused`.
  While paused, the VI thread keeps updating the screen but stops sending VI and
  AI interrupts to the game, so the game, which paces itself on retraces, stops
  between frames and stops making sound.
- RT64's debugger pause (`State::debuggerInspector.paused`) is set on the
  graphics thread at the same time, so every screen update presents the last
  frame again; anything the game still sends before it stops is dropped.
- The panel is drawn from RT64's present hook with Dear ImGui (built into RT64,
  Vulkan and D3D12 backends) by `src/graphics/controls_overlay.cpp`. It uses the
  launcher's own drawing code (`src/ui/`: the painter, the wooden board and pinned
  paper, and `draw_controls_panel`), laid out on the launcher's 960x600 canvas
  and scaled to the window. Text is rasterized at the window's size from static
  Roboto Regular and Bold faces (`resources/fonts/Roboto-*-ASCII.ttf`, made by
  `scripts/generate_overlay_fonts.py`), so it stays sharp at any resolution.
- Mouse clicks and wheel turns are dropped while the panel is open, so they do
  not act on the game when it resumes. The panel cannot open before the game has
  drawn its first frame.

## Scaling hotkey

Press **F9** to toggle integer scaling and stretch-to-screen. The older `S`
hotkey conflicted with D-pad Down and was removed.

## Widescreen

**F10** (or the launcher's **Widescreen**, `WPJ2_WIDESCREEN=0/1`, on by
default) makes the picture fill a window wider than 4:3. The 2D scenes are
drawn with a margin of extra columns on each side of the 4:3 view, sized to the
window: the sprite routines centre and clip their sprites for the wider view
(patched constants in the generated code, `scripts/apply_code_patches.py`), the
background tile loop draws enough extra columns, Bird may fly over the margin,
and a display list pass (`src/graphics/dl_pass.cpp`) moves the 2D back into
place with RT64's extended GBI and widens the play-field scissor to the window
edges. 3D scenes such as the submarine use RT64's own aspect expansion. In a
4:3 window the margin is 0 and nothing changes. Integer scaling still applies
to the vertical size; widescreen always fills the window's width.

## Dialog text

**F4** (or the launcher's **Text**, `WPJ2_HD_TEXT=0/1`, on by default) draws the
dialog boxes' text with a vector font instead of the game's pixel fonts. The
game prints dialog text one character at a time into a 240x26 strip and copies
the strip into three slice textures; patched code reports each character and
each copy to `src/game/hd_text.cpp`. The display list pass then draws the slices
with those characters erased and draws each character again from
`resources/fonts/wpj2-text.otf` (a subset of Noto Sans CJK JP, built into the
executable) at several texels per game pixel, in the same place and palette
color. Character codes are the game's Shift-JIS glyph index, mapped through
`src/game/jis0208_table.hpp`. The English patch sets its text with full-width
Latin codes and proportional spacing; those are drawn with the font's
proportional Latin letters, fitted to the spacing the game uses. Text drawn
elsewhere (menus, titles, gradient text) keeps the original font.

## Graphics API

The launcher can choose **Auto**, **D3D12**, or **Vulkan**. Auto selects D3D12 on Windows and Vulkan on other platforms. If a backend fails to initialize, try a different option. The choice is exported as `WPJ2_GRAPHICS_API` to the game.
