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

/* High-resolution dialog text (src/game/hd_text.cpp). `rdram` is the
 * recompiled code's RDRAM pointer.
 *
 * At the entry of a glyph routine, before it draws `code` and advances the
 * text cursor by `advance` pixels; `rows` is the routine's bitmap height
 * (8, 10, 12 or 16) and `width` its bitmap width. */
void wpj2_text_glyph(uint8_t* rdram, int32_t code, int32_t advance, int32_t width, int32_t rows);
/* When the game clears the dialog strip. */
void wpj2_text_clear(uint8_t* rdram);
/* When the game starts copying the dialog strip into its three slice images
 * (virtual addresses of the 128-, 64- and 48-column slices). */
void wpj2_text_copy(uint8_t* rdram, uint32_t slice0, uint32_t slice1, uint32_t slice2);

#ifdef __cplusplus
}
#endif

#endif
