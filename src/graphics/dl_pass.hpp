/*
 * WPJ2 Recomp - display list pass (graphics thread): widescreen 2D and
 * high-resolution dialog text. See dl_pass.cpp.
 */
#ifndef WPJ2_DL_PASS_HPP
#define WPJ2_DL_PASS_HPP

#include <cstdint>

namespace wpj2::dl_pass {

// Prepares the display list [dl_start, dl_end) (RDRAM offsets) of a frame
// and returns the RDRAM offset RT64 must start interpreting at. `margin` is
// the widescreen margin in game pixels per side (0 when off); `hd_text`
// redraws the dialog text with the vector font. With neither, nothing
// changes and dl_start is returned.
uint32_t prepare(uint8_t* rdram, uint32_t dl_start, uint32_t dl_end, int margin, bool hd_text);

} // namespace wpj2::dl_pass

#endif // WPJ2_DL_PASS_HPP
