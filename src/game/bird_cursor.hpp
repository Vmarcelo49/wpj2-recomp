/*
 * WPJ2 Recomp - Bird, the player's cursor, as seen from host code.
 */

#ifndef WPJ2_BIRD_CURSOR_HPP
#define WPJ2_BIRD_CURSOR_HPP

namespace wpj2::bird {

// True when the game currently shows a pointer the mouse can drive (the menu
// hand or Bird). Updated by move_to(); safe to call from any thread.
bool available();

// Game thread, once per controller read: finds the active pointer and, when
// `moved` is true, places it at an N64 screen pixel (0..319, 0..239; x may
// extend past both edges in widescreen), within the bounds the game itself
// enforces.
void move_to(float screen_x, float screen_y, bool moved);

} // namespace wpj2::bird

#endif // WPJ2_BIRD_CURSOR_HPP
