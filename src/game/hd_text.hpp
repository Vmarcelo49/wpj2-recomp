/*
 * WPJ2 Recomp - high-resolution dialog text.
 *
 * The game prints dialog text one character at a time into an 8-bit strip
 * in RAM (240x26, palette indices) with small bitmap fonts, copies the strip
 * into three column slices every frame and draws those as sprites. Patched
 * code (scripts/apply_code_patches.py) reports each character and each strip
 * copy here. The display list pass (src/graphics/dl_pass.cpp) then draws the
 * slices from copies with those characters erased, and draws each character
 * again from a vector font (resources/fonts/wpj2-text.otf, embedded) at
 * several times the resolution, in the same place and color.
 *
 * Text the module does not see (other buffers, gradient or inverted text)
 * keeps its original pixels.
 */
#ifndef WPJ2_HD_TEXT_HPP
#define WPJ2_HD_TEXT_HPP

#include <cstdint>
#include <vector>

namespace wpj2::hd_text {

void set_enabled(bool enabled);
bool enabled();

// A character as the game drew it, in strip pixels.
struct Glyph {
    uint32_t code;     // game character code (see to_unicode)
    int16_t x, y;      // top-left of the character cell
    int16_t w, h;      // box the vector glyph is fitted in
    int16_t erase_w;   // columns the bitmap glyph may have written
    uint8_t color;     // palette index of the glyph's pixels
    uint8_t erase_to;  // palette index that replaces them
};

// One slice: strip columns [column, column + width), stored row-major at
// RDRAM offset `address`.
struct Slice {
    uint32_t address;
    int32_t column;
    int32_t width;
};

struct Strip {
    Slice slices[3];
    int32_t rows = 0;
    std::vector<Glyph> glyphs;
    // What each slice holds right after the copy (slice_hash of the strip's
    // columns). The game reuses the memory of old slices for other
    // textures, so a strip only applies while its slices still hold this.
    uint64_t hashes[3] = {};
};

// FNV-1a over `count` bytes of RDRAM from offset `address`, in the game's
// byte order (bytes sit in each 32-bit word in host order).
inline uint64_t slice_hash(const uint8_t* rdram, uint32_t address, uint32_t count, uint64_t hash = 0xCBF29CE484222325ull) {
    for (uint32_t i = 0; i < count; ++i) {
        hash ^= rdram[(address + i) ^ 3];
        hash *= 0x100000001B3ull;
    }
    return hash;
}

// Graphics thread: the most recent strip copied into slices one of which
// contains RDRAM offset `address`.
bool find_strip(uint32_t address, Strip& strip);

// Unicode code point for a game character code, 0 if unknown.
uint32_t to_unicode(uint32_t code);

// A rendered character: I4 texels (two per byte, high nibble first),
// `width` a multiple of 16, `scale` texels per game pixel.
struct Bitmap {
    int32_t width = 0;
    int32_t height = 0;
    int32_t scale = 1;
    std::vector<uint8_t> texels;
};

// Graphics thread: the character fitted in a box of `w` x `h` game pixels,
// or nullptr when there is nothing to draw (unknown code, blank glyph).
const Bitmap* render(uint32_t code, int32_t w, int32_t h);

} // namespace wpj2::hd_text

#endif // WPJ2_HD_TEXT_HPP
