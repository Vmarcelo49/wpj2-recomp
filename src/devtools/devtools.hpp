/*
 * WPJ2 Recomp - developer tools: scripted input, RAM inspection and dumps.
 *
 * Enabled by any of these environment variables:
 *   WPJ2_DEVTOOLS=1        hotkeys only (F5 dumps RDRAM)
 *   WPJ2_SCRIPT=<file>     run a command script from the first game frame
 *   WPJ2_CMD_FILE=<file>   poll this file every frame; when it appears its
 *                          commands are queued and the file is deleted
 *                          (write it as <file>.tmp, then rename it)
 *   WPJ2_DEV_DIR=<dir>     output folder (default <config dir>/devtools)
 *
 * Commands (one per line, '#' starts a comment, numbers may be 0x hex):
 *   wait N                     pause the script for N game frames
 *   press BTN[+BTN..] [N=4]    hold buttons for N frames, then release them
 *   hold BTN[+BTN..]           hold until released
 *   release [BTN[+BTN..]]      release some or all held buttons
 *   stick X Y [N=1]            analog stick (-1..1) for N frames
 *   peek ADDR [TYPE=u32] [COUNT=1]   TYPE: u8 s8 u16 s16 u32 s32 f32
 *   poke ADDR TYPE VALUE
 *   watch ADDR TYPE [NAME]     log the value whenever it changes
 *   unwatch [ADDR]
 *   dump FILE                  big-endian RDRAM image (8 MiB)
 *   gfxdump BASE [N=1]         capture the next N display lists the game
 *                              submits: BASE_<n>.bin (RDRAM at submit time)
 *                              and BASE_<n>.txt (list range, microcode);
 *                              scripts/dev/gbi_dump.py decodes them
 *   speed N                    fast forward at N x (1 = normal speed)
 *   scene S R                  request a jump to scene S, room R
 *   debugmenu on|off           developer menu (R opens it in game)
 *   mouse X Y                  move the Bird cursor to N64 screen pixel X,Y
 *   click [left|right] [N=4]   mouse button for N frames
 *   wheel N                    mouse wheel notches (+ up = C-left, - down = C-right)
 *   key NAME [N=4]             press a keyboard key for N frames, as if typed:
 *                              hotkeys see the key events and the game reads
 *                              it through the keyboard mapping. NAME is an SDL
 *                              key name, '_' for spaces (Return, Left_Shift, F4)
 *   pointer X Y                move the system mouse pointer to window pixel
 *                              X,Y (goes through the window to game mapping)
 *   button NAME [N=4]          mouse button left|middle|right|x1|x2 at the
 *                              pointer for N frames
 *   inputlog on|off            log controller 1's final state when it changes
 *   trap ADDR                  call wpj2_devtools_trap(ADDR, host pointer);
 *                              scripts/dev/gdb_watch.py turns it into a
 *                              hardware watchpoint that logs the writers
 *   log TEXT                   write TEXT to the log
 *   clear                      drop the queued script and scripted input
 *                              at once (handled when read, not queued)
 *   quit                       close the game
 * Buttons: A B Z START L R DU DD DL DR CU CD CL CR.
 *
 * Everything runs on the game thread, once per controller read, so a frame
 * here is one game input frame.
 */

#ifndef WPJ2_DEVTOOLS_HPP
#define WPJ2_DEVTOOLS_HPP

#include <cstdint>
#include <filesystem>
#include <string>

union SDL_Event;

namespace wpj2::devtools {

void init(const std::filesystem::path& config_dir);
bool enabled();

// Game thread: once per controller poll.
void on_frame();
// VI thread, only while the game is paused (controls panel): runs the script
// in its place, so `wait` counts VIs and `key Escape` can close the panel.
void on_paused_vi();
// Game thread: lets scripted input replace or extend controller 1's state.
void apply_input(int controller, uint16_t* buttons, float* x, float* y);
// Game thread: the keyboard state with keys pressed by `key` added.
const uint8_t* keyboard_state(const uint8_t* state, int count);
// Game thread: controller 1's final state, for `inputlog`.
void observe_input(uint16_t buttons, float x, float y);

// Main thread: hotkeys. Returns true when the event was consumed.
bool handle_event(const SDL_Event& event);

// Any thread: append a line to the devtools log (and stderr).
void log(const std::string& line);

} // namespace wpj2::devtools

#endif // WPJ2_DEVTOOLS_HPP
