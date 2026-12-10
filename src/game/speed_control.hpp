/*
 * WPJ2 Recomp - fast forward.
 *
 * Fast forward runs the whole game clock faster (VI interrupts, OS timers
 * and osGetTime), so the game logic, animations and text all advance at the
 * chosen multiple of normal speed. RT64 drops presents it cannot show, and
 * the audio queue is capped, so the game never waits on either.
 *
 * Hotkeys (handled in main.cpp): hold Tab, toggle F6, change speed F7.
 */

#ifndef WPJ2_SPEED_CONTROL_HPP
#define WPJ2_SPEED_CONTROL_HPP

#include <cstdint>
#include <string>

namespace wpj2::speed {

// Speeds offered by the hotkey, in order.
constexpr uint32_t kSpeeds[] = {2, 3, 4, 6, 8};
constexpr uint32_t kDefaultSpeed = 4;

// Multiplier used while fast forward is active (clamped to 2..16).
void set_fast_forward_speed(uint32_t multiplier);
uint32_t fast_forward_speed();
// Advances to the next entry of kSpeeds (wrapping) and returns it.
uint32_t cycle_fast_forward_speed();

// Hold-to-fast-forward (Tab) and latched toggle (F6) combine with OR.
void set_held(bool held);
bool toggle_latched();
void set_latched(bool latched);

bool active();
uint32_t current_multiplier();

// Short status for the window title, empty at normal speed.
std::string status_text();

} // namespace wpj2::speed

#endif // WPJ2_SPEED_CONTROL_HPP
