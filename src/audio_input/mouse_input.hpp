/*
 * WPJ2 Recomp - mouse control of Bird, the player's cursor.
 *
 * In Wonder Project J2 the player never controls Josette directly: every
 * interaction goes through Bird, the little robot bird that works as the
 * game's pointer. On the N64 it is steered with the analog stick. Here the
 * mouse positions Bird (or the hand cursor of the menus) directly at the
 * pointer, and the mouse buttons stand in for the controller:
 *
 *   left = A, right = B, middle = Z, wheel = C-left / C-right (item bar),
 *   back / forward side buttons = L / R.
 *
 * The mouse takes over as soon as it moves and hands control back to the
 * stick/keyboard when those are used, so all input methods can be mixed.
 */

#ifndef WPJ2_MOUSE_INPUT_HPP
#define WPJ2_MOUSE_INPUT_HPP

#include <cstdint>

struct SDL_Window;
union SDL_Event;

namespace wpj2::mouse {

void init(SDL_Window* window);
void set_enabled(bool enabled);
bool enabled();

// The picture expands to the window's shape (widescreen, or the stretch
// scaling mode) or keeps 4:3 with borders; the pointer mapping follows.
void set_fill_window(bool fill);

// Main thread: SDL mouse/window events. Returns true when consumed.
bool handle_event(const SDL_Event& event);

// Game thread, controller 1 only: positions Bird and merges mouse buttons.
void apply(uint16_t* buttons, float* stick_x, float* stick_y);

// Main thread, once per loop: hides the system pointer over the picture while
// the mouse drives Bird, and shows it again otherwise.
void refresh_cursor();

// Developer tools: drive the mouse without the real pointer.
// Coordinates are N64 screen pixels (320x240).
void set_virtual_position(float x, float y);
void set_virtual_buttons(bool left, bool right);
void add_virtual_wheel(int notches);
// The game window's SDL id, 0 before init (for synthetic pointer events).
uint32_t window_id();

} // namespace wpj2::mouse

#endif // WPJ2_MOUSE_INPUT_HPP
