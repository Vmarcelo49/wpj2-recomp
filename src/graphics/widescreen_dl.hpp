/*
 * WPJ2 Recomp - widescreen display list pass (graphics thread).
 */
#ifndef WPJ2_WIDESCREEN_DL_HPP
#define WPJ2_WIDESCREEN_DL_HPP

#include <cstdint>

namespace wpj2::widescreen_dl {

// Prepares the display list [dl_start, dl_end) (RDRAM offsets) for a frame
// widened by `margin` game pixels per side and returns the RDRAM offset RT64
// must start interpreting at. Returns dl_start unchanged when margin is 0.
uint32_t prepare(uint8_t* rdram, uint32_t dl_start, uint32_t dl_end, int margin);

} // namespace wpj2::widescreen_dl

#endif // WPJ2_WIDESCREEN_DL_HPP
