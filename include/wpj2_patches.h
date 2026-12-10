/*
 * WPJ2 Recomp - host helpers called from patched N64Recomp output.
 *
 * scripts/apply_code_patches.py rewrites a few statements of the generated
 * CPU code to call these; see that script for the list of patch sites.
 */
#ifndef WPJ2_PATCHES_H
#define WPJ2_PATCHES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Widescreen adjustments of screen-space constants (src/game/widescreen.cpp).
 * With the widescreen margin M (0 when widescreen is off or the window is
 * 4:3 or narrower):
 *   WPJ2_WS_CENTER  v -> v + M          (160: sprite x origin; 192: tile loop start)
 *   WPJ2_WS_WIDTH   v -> v + 2M         (320: sprite clip width)
 *   WPJ2_WS_WIDEN   v -> v + sign(v) M  (+-130: Bird's flight bounds) */
#define WPJ2_WS_CENTER 0
#define WPJ2_WS_WIDTH 1
#define WPJ2_WS_WIDEN 2

/* bits: an IEEE single; returns the adjusted single. */
uint32_t wpj2_ws_f32(uint32_t bits, int32_t kind);
/* hi: the upper word of an IEEE double whose lower word is zero; returns the
 * upper word of the adjusted double (integer margins keep the lower word 0). */
uint32_t wpj2_ws_f64_hi(uint32_t hi, int32_t kind);
/* A loop over `count` columns of `size` pixels: returns enough columns to
 * also cover 2M more pixels. */
int32_t wpj2_ws_columns(int32_t count, int32_t size);

#ifdef __cplusplus
}
#endif

#endif
