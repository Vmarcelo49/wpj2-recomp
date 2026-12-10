/*
 * WPJ2 Recomp - high-resolution dialog text (see hd_text.hpp).
 */
#include "hd_text.hpp"

#include "jis0208_table.hpp"
#include "wpj2_patches.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../../lib/RT64/src/contrib/stb/stb_truetype.h"

// resources/fonts/wpj2-text.otf, embedded by CMake (scripts/embed_file.cmake).
extern "C" const unsigned char wpj2_text_font[];
extern "C" const size_t wpj2_text_font_size;

namespace wpj2::hd_text {
namespace {
    // Game variables (virtual addresses; see decomp/wonder/src/code/code_8F1A0.c).
    constexpr uint32_t kCursorX = 0x80156B98;      // s32, pixels
    constexpr uint32_t kCursorY = 0x80156BA0;      // s32, rows
    constexpr uint32_t kBaseOffset = 0x80156C14;   // s32
    constexpr uint32_t kRowScale = 0x8015B344;     // f32, buffer units per cursor row
    constexpr uint32_t kStride = 0x8015BAF0;       // f32, buffer units per pixel row
    constexpr uint32_t kFlags = 0x8015B338;        // s16
    constexpr uint32_t kForeground = 0x8015B328;   // s32 palette index
    constexpr uint32_t kBackground = 0x8015B320;   // s32 palette index
    constexpr uint32_t kPalette = 0x8015BB48;      // u16[256], RGBA5551
    constexpr uint32_t kTarget = 0x8015BB44;       // u16* gCurrentFrameBuffer
    constexpr uint32_t kDialogStrip = 0x801869C8;  // u8* D_801869C8

    // Text flags (D_8015B338).
    constexpr int kFlagInverse = 0x1;
    constexpr int kFlagGradient = 0x2;
    constexpr int kFlagDouble = 0x100;
    constexpr int kFlagIndexed = 0x400;

    // The dialog strip and its slices (func_800305A4).
    constexpr int kStripWidth = 240;
    constexpr int kStripRows = 26;
    constexpr int kSliceColumns[3] = {0, 128, 192};
    constexpr int kSliceWidths[3] = {128, 64, 48};

    constexpr size_t kMaxGlyphs = 512;

    std::atomic<bool> g_enabled{true};

    // Game thread: characters drawn since the strip was last cleared, with
    // the text cursor they were drawn at.
    struct Pending {
        Glyph glyph;
        int32_t cursor_x, cursor_y;
    };
    std::vector<Pending> g_pending;

    // Shared with the graphics thread: the last copy into each pair of
    // slices. The game copies only when the text changes, so a copy stays
    // current until the next one; the display list pass checks the
    // characters against the slices' pixels before using them.
    std::mutex g_mutex;
    std::vector<Strip> g_snapshots;

    uint32_t phys(uint32_t vaddr) { return vaddr & 0x1FFFFFFF; }

    int32_t rd_s32(const uint8_t* rdram, uint32_t vaddr) {
        int32_t v;
        std::memcpy(&v, rdram + phys(vaddr), 4);
        return v;
    }
    float rd_f32(const uint8_t* rdram, uint32_t vaddr) {
        float v;
        std::memcpy(&v, rdram + phys(vaddr), 4);
        return v;
    }
    int16_t rd_s16(const uint8_t* rdram, uint32_t vaddr) {
        int16_t v;
        std::memcpy(&v, rdram + (phys(vaddr) ^ 2), 2);
        return v;
    }
    uint16_t rd_u16(const uint8_t* rdram, uint32_t vaddr) { return uint16_t(rd_s16(rdram, vaddr)); }

    bool debug() {
        static const bool on = std::getenv("WPJ2_TEXT_DEBUG") != nullptr;
        return on;
    }
}

void set_enabled(bool enabled) {
    g_enabled.store(enabled);
    std::fprintf(stderr, "[WPJ2/Text] high-resolution text %s\n", enabled ? "on" : "off");
}

bool enabled() { return g_enabled.load(); }

bool find_strip(uint32_t address, Strip& strip) {
    std::lock_guard lock(g_mutex);
    for (auto it = g_snapshots.rbegin(); it != g_snapshots.rend(); ++it) {
        for (const Slice& slice : it->slices) {
            if (address >= slice.address && address < slice.address + uint32_t(slice.width * it->rows)) {
                strip = *it;
                return true;
            }
        }
    }
    return false;
}

uint32_t to_unicode(uint32_t code) {
    if (code < 0x80) return code >= 0x20 ? code : 0;
    if (code >= 0xA1 && code <= 0xDF) return 0xFF61 + (code - 0xA1);  // half-width katakana
    // Full width: func_80095F9C turns a Shift-JIS code into 320 + a linear
    // index over 188 trail bytes per lead byte.
    if (code < 320) return 0;
    const uint32_t n = code - 320;
    const uint32_t lead = 0x81 + n / 188;
    const uint32_t t = n % 188;
    const uint32_t trail = 0x40 + t + (t >= 0x3F ? 1 : 0);
    if (lead > 0xEF || (lead >= 0xA0 && lead < 0xE0)) return 0;
    uint32_t row = (lead <= 0x9F ? lead - 0x81 : lead - 0xC1) * 2 + 1;
    uint32_t cell;
    if (trail >= 0x9F) {
        row += 1;
        cell = trail - 0x9E;
    } else {
        cell = trail - 0x3F - (trail >= 0x80 ? 1 : 0);
    }
    if (row < 1 || row > 94 || cell < 1 || cell > 94) return 0;
    return kJis0208ToUnicode[(row - 1) * 94 + (cell - 1)];
}

// ---------------------------------------------------------------------------
// Rendering (graphics thread)

namespace {
    struct Font {
        bool ready = false;
        stbtt_fontinfo info{};
        float ascent = 0.88f;  // of the em, from the top of the em box
    };

    Font& font() {
        static Font f = [] {
            Font out;
            if (stbtt_InitFont(&out.info, wpj2_text_font, stbtt_GetFontOffsetForIndex(wpj2_text_font, 0))) {
                int asc = 0, desc = 0, gap = 0;
                if (stbtt_GetFontVMetricsOS2(&out.info, &asc, &desc, &gap) && asc - desc > 0) {
                    out.ascent = float(asc) / float(asc - desc);
                }
                out.ready = true;
                std::fprintf(stderr, "[WPJ2/Text] font loaded (%zu bytes)\n", size_t(wpj2_text_font_size));
            } else {
                std::fprintf(stderr, "[WPJ2/Text] could not read the embedded font\n");
            }
            return out;
        }();
        return f;
    }

    std::unordered_map<uint64_t, Bitmap> g_bitmaps;

    // Largest texels-per-pixel scale whose I4 texture fits the RDP's 4 KiB
    // of texture memory.
    int pick_scale(int w, int h) {
        for (int s = 8; s > 1; --s) {
            const int tw = (w * s + 15) & ~15;
            if (tw * h * s / 2 <= 4096) return s;
        }
        return 1;
    }
}

const Bitmap* render(uint32_t code, int32_t w, int32_t h) {
    if (w <= 0 || h <= 0 || w > 64 || h > 64) return nullptr;
    const uint64_t key = uint64_t(code) | (uint64_t(w) << 32) | (uint64_t(h) << 40);
    if (auto it = g_bitmaps.find(key); it != g_bitmaps.end()) {
        return it->second.width > 0 ? &it->second : nullptr;
    }
    Bitmap& out = g_bitmaps[key];

    Font& f = font();
    uint32_t cp = to_unicode(code);
    // Full-width Latin in a narrow cell (the English patch sets its text
    // with these codes and proportional spacing): use the proportional form.
    const bool latin = cp >= 0xFF01 && cp <= 0xFF5E && w * 4 < h * 3;
    if (latin) cp -= 0xFEE0;
    const int glyph = (f.ready && cp != 0) ? stbtt_FindGlyphIndex(&f.info, int(cp)) : 0;
    if (debug()) std::fprintf(stderr, "[WPJ2/Text] code %04X -> U+%04X (%dx%d, glyph %d)\n", code, cp, w, h, glyph);
    if (glyph == 0) return nullptr;

    const int s = pick_scale(w, h);
    const int box_w = w * s;
    const int box_h = h * s;
    // Those bitmap letters are a little smaller than the CJK em.
    const float em = float(box_h) * (latin ? 0.92f : 1.0f);
    const float scale = stbtt_ScaleForMappingEmToPixels(&f.info, em);
    int advance = 0, lsb = 0;
    stbtt_GetGlyphHMetrics(&f.info, glyph, &advance, &lsb);
    const float advance_px = float(advance) * scale;
    // Narrow cells (half-width Latin) squeeze wide letters instead of
    // letting them spill into the next cell.
    const float scale_x = advance_px > float(box_w) ? scale * float(box_w) / advance_px : scale;
    const float origin_x = (float(box_w) - float(advance) * scale_x) * 0.5f;
    const float baseline = float(box_h) * f.ascent;

    const float fx = std::floor(origin_x), fy = std::floor(baseline);
    const float shift_x = origin_x - fx, shift_y = baseline - fy;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel(&f.info, glyph, scale_x, scale, shift_x, shift_y, &x0, &y0, &x1, &y1);
    const int gw = x1 - x0, gh = y1 - y0;
    if (gw <= 0 || gh <= 0) return nullptr;
    std::vector<uint8_t> ink(size_t(gw) * gh);
    stbtt_MakeGlyphBitmapSubpixel(&f.info, ink.data(), gw, gh, gw, scale_x, scale, shift_x, shift_y, glyph);

    out.scale = s;
    out.width = (box_w + 15) & ~15;
    out.height = box_h;
    out.texels.assign(size_t(out.width) * out.height / 2, 0);
    bool any = false;
    for (int y = 0; y < gh; ++y) {
        const int ty = int(fy) + y0 + y;
        if (ty < 0 || ty >= box_h) continue;
        for (int x = 0; x < gw; ++x) {
            const int tx = int(fx) + x0 + x;
            if (tx < 0 || tx >= box_w) continue;
            const int v = (ink[size_t(y) * gw + x] * 15 + 127) / 255;
            if (v == 0) continue;
            any = true;
            uint8_t& byte = out.texels[(size_t(ty) * out.width + tx) / 2];
            byte |= (tx & 1) ? uint8_t(v) : uint8_t(v << 4);
        }
    }
    if (!any) {
        out.width = 0;
        return nullptr;
    }
    return &out;
}

} // namespace wpj2::hd_text

// ---------------------------------------------------------------------------
// Hooks (game thread)

using namespace wpj2::hd_text;

extern "C" void wpj2_text_glyph(uint8_t* rdram, int32_t code, int32_t advance, int32_t width, int32_t rows) {
    if (!g_enabled.load(std::memory_order_relaxed)) return;
    const int flags = rd_s16(rdram, kFlags);
    if (!(flags & kFlagIndexed) || (flags & (kFlagInverse | kFlagGradient))) return;
    const uint32_t target = uint32_t(rd_s32(rdram, kTarget));
    if (target == 0 || target != uint32_t(rd_s32(rdram, kDialogStrip))) return;
    const int stride = int(rd_f32(rdram, kStride));
    if (stride != kStripWidth) return;

    // func_8009xxxx: offset of the glyph's first row (row i adds i * stride);
    // the game converts toward zero.
    const float offset_f = float(rd_s32(rdram, kCursorX)) +
                           (float(rd_s32(rdram, kCursorY)) * rd_f32(rdram, kRowScale) + 0.0f) +
                           float(rd_s32(rdram, kBaseOffset));
    const int offset = int(offset_f);
    if (offset < 0) return;

    const int fg = rd_s32(rdram, kForeground) & 0xFF;
    const int bg = rd_s32(rdram, kBackground) & 0xFF;
    if (!(rd_u16(rdram, kPalette + uint32_t(fg) * 2) & 1)) return;  // transparent text draws nothing

    // func_80094230 takes half the cell width: half-width codes come from
    // 8-pixel-wide bitmaps and advance by it, full-width ones advance by
    // twice it, and its large mode doubles their bitmap.
    int erase_w = width, h = rows;
    if (rows == 12 && code < 0xFF) {
        erase_w = 8;
    } else if (rows == 12) {
        advance *= 2;
        if (flags & kFlagDouble) {
            erase_w *= 2;
            h *= 2;
        }
    }
    const int box_w = (advance > 0 && advance < erase_w) ? advance : erase_w;

    Glyph g{};
    g.code = uint32_t(code) & 0x7FFF;
    g.x = int16_t(offset % stride);
    g.y = int16_t(offset / stride);
    g.w = int16_t(box_w);
    g.h = int16_t(h);
    g.erase_w = int16_t(erase_w);
    g.color = uint8_t(fg);
    g.erase_to = (rd_u16(rdram, kPalette + uint32_t(bg) * 2) & 1) ? uint8_t(bg) : 0;
    if (g.y >= kStripRows) return;
    const Pending pending{g, rd_s32(rdram, kCursorX), rd_s32(rdram, kCursorY)};
    for (Pending& other : g_pending) {
        if (other.glyph.x == g.x && other.glyph.y == g.y) {
            other = pending;
            return;
        }
    }
    if (g_pending.size() < kMaxGlyphs) g_pending.push_back(pending);
}

extern "C" void wpj2_text_clear(uint8_t*) {
    g_pending.clear();
}

extern "C" void wpj2_text_copy(uint8_t* rdram, uint32_t slice0, uint32_t slice1, uint32_t slice2) {
    if (!g_enabled.load(std::memory_order_relaxed)) {
        g_pending.clear();
        return;
    }
    Strip strip;
    const uint32_t dst[3] = {slice0, slice1, slice2};
    const uint32_t source = uint32_t(rd_s32(rdram, kDialogStrip));
    for (int i = 0; i < 3; ++i) {
        strip.slices[i] = Slice{phys(dst[i]) & 0x00FFFFFF, kSliceColumns[i], kSliceWidths[i]};
        // The copy that follows puts these columns of the strip in the slice.
        uint64_t hash = 0xCBF29CE484222325ull;
        for (int y = 0; y < kStripRows; ++y) {
            hash = slice_hash(rdram, phys(source) + uint32_t(y * kStripWidth + kSliceColumns[i]),
                              uint32_t(kSliceWidths[i]), hash);
        }
        strip.hashes[i] = hash;
    }
    strip.rows = kStripRows;

    // A character's advance is how far the cursor moved before the next one
    // on its line (the English patch spaces letters by their own widths,
    // not by the width the routine is given); it is the box the vector
    // glyph is fitted in. The last one on a line keeps its nominal width
    // unless the cursor is still on that line.
    const int32_t cursor_x = rd_s32(rdram, kCursorX), cursor_y = rd_s32(rdram, kCursorY);
    // Proportional text: the last character of a line gets its ink width
    // plus a pixel instead of the nominal width.
    auto ink_advance = [&](const Glyph& g) {
        int right = -1;
        for (int y = std::max(0, int(g.y)); y < std::min(kStripRows, g.y + g.h); ++y) {
            for (int x = g.x; x < std::min(kStripWidth, g.x + g.erase_w); ++x) {
                const uint32_t address = phys(source) + uint32_t(y * kStripWidth + x);
                if (rdram[address ^ 3] == g.color) right = std::max(right, x - g.x);
            }
        }
        return right + 2;
    };
    bool proportional = false;
    strip.glyphs.reserve(g_pending.size());
    for (const Pending& p : g_pending) {
        int32_t next = INT32_MAX;
        for (const Pending& q : g_pending) {
            if (q.cursor_y == p.cursor_y && q.cursor_x > p.cursor_x) next = std::min(next, q.cursor_x);
        }
        if (next == INT32_MAX && cursor_y == p.cursor_y && cursor_x > p.cursor_x) next = cursor_x;
        Glyph g = p.glyph;
        if (next != INT32_MAX) {
            const int32_t advance = std::min<int32_t>(next - p.cursor_x, g.erase_w);
            proportional |= advance != g.w;
            g.w = int16_t(advance);
        } else {
            g.w = -g.w;  // nominal, settled below
        }
        strip.glyphs.push_back(g);
    }
    for (Glyph& g : strip.glyphs) {
        if (g.w < 0) g.w = proportional ? int16_t(std::clamp(ink_advance(g), 1, -int(g.w))) : int16_t(-g.w);
    }
    if (debug()) {
        std::fprintf(stderr, "[WPJ2/Text] strip copy: slices %08X %08X %08X, %zu glyphs\n", slice0, slice1, slice2,
                     g_pending.size());
    }

    std::lock_guard lock(g_mutex);
    std::erase_if(g_snapshots, [&](const Strip& s) { return s.slices[0].address == strip.slices[0].address; });
    if (g_snapshots.size() >= 4) g_snapshots.erase(g_snapshots.begin());
    g_snapshots.push_back(std::move(strip));
}
