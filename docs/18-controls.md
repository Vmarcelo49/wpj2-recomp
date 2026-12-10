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

## Scaling hotkey

Press **F9** to toggle integer scaling and stretch-to-screen. The older `S`
hotkey conflicted with D-pad Down and was removed.

## Graphics API

The launcher can choose **Auto**, **D3D12**, or **Vulkan**. Auto selects D3D12 on Windows and Vulkan on other platforms. If a backend fails to initialize, try a different option. The choice is exported as `WPJ2_GRAPHICS_API` to the game.
