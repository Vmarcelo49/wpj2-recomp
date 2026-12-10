/*
 * WPJ2 Recomp - widescreen: show more of the 2D world beside the 4:3 view.
 *
 * The game draws everything 2D as textured rectangles from three sprite
 * routines, clipped to the 320-pixel screen. Patched constants
 * (scripts/apply_code_patches.py, include/wpj2_patches.h) make those
 * routines draw a margin of M extra pixels on each side, shifted right by M
 * so the coordinates stay positive. The renderer moves the rectangles back
 * with RT64's extended GBI and widens the play-field scissor to the whole
 * window (src/graphics/widescreen_dl.cpp). 3D is widened by RT64 itself.
 *
 * M follows the window: (240 * width / height - 320) / 2 game pixels, plus
 * a little slack, and 0 when widescreen is off or the window is 4:3 or
 * narrower.
 */
#ifndef WPJ2_WIDESCREEN_HPP
#define WPJ2_WIDESCREEN_HPP

#include <cstdint>

namespace wpj2::widescreen {

// Largest margin the shifted 12-bit RDP coordinates can carry
// (320 + 2M must stay below 1024 pixels).
constexpr int kMaxMargin = 340;

void set_enabled(bool enabled);
bool enabled();

// Main thread: the window's drawable size, in any unit.
void set_window_size(int width, int height);

// Extra game pixels drawn on each side (0 = plain 4:3). Any thread.
int margin();

// Width of the visible game area in game pixels (320 when not widened) and
// its left edge (0 or negative).
float visible_width();
float visible_left();

} // namespace wpj2::widescreen

#endif // WPJ2_WIDESCREEN_HPP
