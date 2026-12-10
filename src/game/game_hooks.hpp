/*
 * WPJ2 Recomp - game-specific RAM hooks.
 *
 * Addresses come from the LLONSIT-glitch/wonder decompilation (decomp/wonder)
 * and from tracing the recompiled code. They are valid for both the Japanese
 * and the English build: the fan translation does not move these variables.
 *
 * The retail game still contains the developers' menu (title
 * "== ワンダープロジェクトＪ２ Ver0.80 ==") with SCENE SELECT, FILM SELECT,
 * EVENT SELECT, OBJECT CHECK, BG CHECK, SOUND CHECK, flag editors and more.
 * The original unlock is a secret Z-button sequence on a title menu; here it
 * is a launcher/hotkey option instead.
 */

#ifndef WPJ2_GAME_HOOKS_HPP
#define WPJ2_GAME_HOOKS_HPP

#include <cstdint>

namespace wpj2::game {

// u16[8] debug/system flag words; word 0 bit 0x4000 is the menu's
// "DEBUG FLAG" entry, which makes R (controller 1) open the developer menu
// during play.
constexpr uint32_t kDebugFlags = 0x801A8D88;
constexpr uint16_t kDebugFlagMenuOnR = 0x4000;
// s32, nonzero when the secret code was entered: the developer menu opens
// right after the title screen instead of the opening film.
constexpr uint32_t kBootDebugMenu = 0x801AA4EC;
// s16 scene and room currently loaded.
constexpr uint32_t kCurrentScene = 0x801A7234;
constexpr uint32_t kCurrentRoom = 0x801A723C;
// s16 pending scene change, written as (scene | 0x8000) plus the room.
constexpr uint32_t kRequestedScene = 0x801A7254;
constexpr uint32_t kRequestedRoom = 0x801A725C;
// s16 values edited by the developer menu's SCENE SELECT entry.
constexpr uint32_t kMenuScene = 0x801A7320;
constexpr uint32_t kMenuRoom = 0x801A7338;

// Enables or disables the developer menu (thread-safe; applied on the next
// game frame). While enabled, the menu opens after the title screen and R
// opens it during play.
void set_debug_menu_enabled(bool enabled);
bool debug_menu_enabled();

// Requests a jump to the given scene/room on the next game frame, the same
// way the developer menu does when it closes.
void request_scene(int scene, int room);

// Called once per game frame on the game thread (from the input poll).
void on_game_frame();

} // namespace wpj2::game

#endif // WPJ2_GAME_HOOKS_HPP
