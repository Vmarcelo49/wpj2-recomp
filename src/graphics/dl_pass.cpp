/*
 * WPJ2 Recomp - display list pass.
 *
 * Runs on the graphics thread right before RT64 interprets a frame. It walks
 * the game's Fast3D display list and edits the commands the game built this
 * frame (the task's own buffer; static lists are left alone).
 *
 * Widescreen (src/game/widescreen.hpp), when the margin M is above 0:
 *
 *  - G_TEXRECT: the patched sprite routines placed it M pixels to the right.
 *    It becomes RT64's extended texture rectangle with signed coordinates,
 *    moved back by M, so pieces left of the 4:3 view get negative x. Both
 *    are three commands long, so the edit is in place.
 *  - G_SETSCISSOR covering the play field (x 20..300 or wider) becomes a call
 *    to an extended scissor anchored to the window's left and right edges.
 *
 * High-resolution dialog text (src/game/hd_text.hpp):
 *
 *  - G_SETTIMG of a dialog slice is pointed at a copy of the slice with the
 *    reported characters erased.
 *  - The G_TEXRECT that draws it becomes a call to a list that draws the
 *    rectangle, then each character's vector rendering (an I4 texture at
 *    several texels per pixel, filtered, tinted with the character's
 *    palette color), then restores the combiner and other modes it changed.
 *
 * Everything the pass adds lives in a scratch area above the game's 8 MiB of
 * RDRAM but below 16 MiB, which RT64 reaches through segment 0 with its
 * usual 24-bit address mask (the recomp maps far more memory than the
 * console had). With widescreen on, a short preamble enables RT64's
 * extended GBI and branches to the game's list.
 */
#include "dl_pass.hpp"

#include "../game/hd_text.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace wpj2::dl_pass {
namespace {
    constexpr uint32_t kScratchBase = 0x00F00000;
    constexpr uint32_t kScratchEnd = 0x01000000;
    constexpr uint32_t kListBase = kScratchBase;              // display lists, every frame
    constexpr uint32_t kListSize = 0x20000;
    constexpr uint32_t kSliceBase = kListBase + kListSize;   // erased slice copies, every frame
    constexpr uint32_t kSliceSize = 0x20000;
    constexpr uint32_t kGlyphBase = kSliceBase + kSliceSize;  // glyph textures, kept
    constexpr uint32_t kGlyphSize = kScratchEnd - kGlyphBase;
    constexpr uint32_t kSegmentMask = 0x00FFFFFF;

    // Fast3D opcodes.
    constexpr uint8_t kSpNoop = 0x00;
    constexpr uint8_t kDl = 0x06;
    constexpr uint8_t kEndDl = 0xB8;
    constexpr uint8_t kSetOtherModeH = 0xBA;
    constexpr uint8_t kMoveWord = 0xBC;
    constexpr uint8_t kRdpHalf2 = 0xB3;
    constexpr uint8_t kRdpHalf1 = 0xB4;
    constexpr uint8_t kTexRect = 0xE4;
    constexpr uint8_t kLoadSync = 0xE6;
    constexpr uint8_t kPipeSync = 0xE7;
    constexpr uint8_t kSetScissor = 0xED;
    constexpr uint8_t kLoadTlut = 0xF0;
    constexpr uint8_t kSetTileSize = 0xF2;
    constexpr uint8_t kLoadBlock = 0xF3;
    constexpr uint8_t kLoadTile = 0xF4;
    constexpr uint8_t kSetTile = 0xF5;
    constexpr uint8_t kSetPrimColor = 0xFA;
    constexpr uint8_t kSetCombine = 0xFC;
    constexpr uint8_t kSetTImg = 0xFD;
    constexpr uint8_t kMwSegment = 0x06;

    // Other-mode fields (G_MDSFT_*).
    constexpr uint32_t kShiftTextFilt = 12;
    constexpr uint32_t kShiftTextLut = 14;
    constexpr uint32_t kShiftCycleType = 20;
    constexpr uint32_t kFilterBilerp = 2u << kShiftTextFilt;

    // Texture formats.
    constexpr uint32_t kFmtI = 4;
    constexpr uint32_t kSiz4b = 0;
    constexpr uint32_t kSiz16b = 2;
    constexpr uint32_t kClamp = 2;

    // Combiner for the glyphs: color = PRIMITIVE, alpha = TEXEL0 * PRIMITIVE
    // in both cycles (the game's sprite combiner with PRIMITIVE as color).
    constexpr uint32_t kGlyphCombine0 = 0xFCFF97FF;
    constexpr uint32_t kGlyphCombine1 = 0xFF2DFEFF;

    // RT64 extended GBI (lib/RT64/include/rt64_extended_gbi.h).
    constexpr uint8_t kExtendedOpcode = 0x64;
    constexpr uint32_t kHookMagic = 0x525464;
    constexpr uint32_t kHookEnable = 0x1;
    constexpr uint32_t kExTexRect = 0x000002;
    constexpr uint32_t kExSetScissor = 0x000005;
    constexpr uint32_t kOriginNone = 0x800;
    constexpr uint32_t kOriginLeft = 0x0;
    constexpr uint32_t kOriginRight = 0x400;

    // A scissor is the play field when it reaches these (10.2 fixed point).
    constexpr uint32_t kFieldLeft = 20 * 4;
    constexpr uint32_t kFieldRight = 300 * 4;

    constexpr int kMaxCommands = 200000;
    constexpr int kMaxDepth = 32;

    struct Memory {
        uint8_t* rdram;
        uint32_t read(uint32_t address) const {
            uint32_t word;
            std::memcpy(&word, rdram + address, sizeof(word));
            return word;
        }
        void write(uint32_t address, uint32_t word) const {
            std::memcpy(rdram + address, &word, sizeof(word));
        }
        void command(uint32_t address, uint32_t w0, uint32_t w1) const {
            write(address, w0);
            write(address + 4, w1);
        }
        // Bytes and halfwords sit in each 32-bit word in host order.
        uint8_t& byte(uint32_t address) const { return rdram[address ^ 3]; }
        uint16_t half(uint32_t address) const {
            uint16_t v;
            std::memcpy(&v, rdram + (address ^ 2), sizeof(v));
            return v;
        }
    };

    struct Arena {
        uint32_t base, size, used = 0;
        uint32_t alloc(uint32_t bytes) {
            bytes = (bytes + 7) & ~7u;
            if (used + bytes > size) return 0;
            const uint32_t address = base + used;
            used += bytes;
            return address;
        }
    };

    Arena g_lists{kListBase, kListSize};
    Arena g_slices{kSliceBase, kSliceSize};
    Arena g_glyphs{kGlyphBase, kGlyphSize};

    struct GlyphTexture {
        uint32_t address = 0;  // 0: nothing to draw
        int32_t width = 0, height = 0, scale = 1;
    };
    std::unordered_map<uint64_t, GlyphTexture> g_textures;

    bool g_logged_ws = false;
    bool g_logged_text = false;
    bool g_debug = false;
    int g_calls = 0;

    uint32_t s16(int value) { return uint32_t(uint16_t(int16_t(value))); }

    // Appends commands to the list area; `ok` turns false when it is full.
    struct Writer {
        Writer(const Memory& m, uint32_t from, uint32_t limit) : mem(m), start(from), pos(from), end(limit) {}
        const Memory& mem;
        uint32_t start, pos, end;
        bool ok = true;
        void cmd(uint32_t w0, uint32_t w1) {
            if (pos + 8 > end) {
                ok = false;
                return;
            }
            mem.command(pos, w0, w1);
            pos += 8;
        }
    };

    // A texture rectangle in 10.2 screen coordinates, written as RT64's
    // extended rectangle moved left by `shift` when widescreen is on.
    void texrect(Writer& w, bool extended, int shift, int ulx, int uly, int lrx, int lry, uint32_t tile,
                 uint32_t st, uint32_t dsdt) {
        if (extended) {
            w.cmd((uint32_t(kExtendedOpcode) << 24) | kExTexRect, tile | (kOriginNone << 3) | (kOriginNone << 15));
            w.cmd((s16(ulx - shift) << 16) | s16(uly), (s16(lrx - shift) << 16) | s16(lry));
            w.cmd(st, dsdt);
        } else {
            w.cmd((uint32_t(kTexRect) << 24) | (uint32_t(lrx & 0xFFF) << 12) | uint32_t(lry & 0xFFF),
                  (tile << 24) | (uint32_t(ulx & 0xFFF) << 12) | uint32_t(uly & 0xFFF));
            w.cmd(uint32_t(kRdpHalf1) << 24, st);
            w.cmd(uint32_t(kRdpHalf2) << 24, dsdt);
        }
    }

    // ---- dialog text -------------------------------------------------------

    struct FrameStrip {
        hd_text::Strip strip;
        uint32_t copies[3] = {};  // erased copies, 0 until needed
    };

    // A texture load source that is a dialog slice.
    struct SliceSource {
        int strip = -1;
        int slice = 0;
        uint32_t offset = 0;      // from the slice's start
        uint32_t timg_pc = 0;     // the G_SETTIMG, to undo the redirect
        uint32_t timg_w1 = 0;
    };

    struct TextState {
        std::vector<FrameStrip> strips;
        SliceSource timg, loaded;
        uint32_t timg_address = 0;
        uint32_t timg_cmd[2] = {}, settile[2] = {};
        // The palette load (G_SETTIMG, G_SETTILE, G_LOADTLUT) the slices
        // use: the glyph textures overwrite the palette in texture memory,
        // and the game does not load it again for every slice.
        uint32_t tlut[6] = {};
        uint32_t palette = 0;
        uint32_t prim = 0;
        uint32_t combine0 = kGlyphCombine0, combine1 = kGlyphCombine1;
        uint32_t othermode_h = 0;
        int glyphs = 0;
    };

    // The strip (this frame's index) whose slices contain `address`. The
    // game loads slices from the start of a row, and the slices must still
    // hold what was copied into them: their memory is later reused for
    // other textures, which an old strip would otherwise draw over.
    int locate_strip(const Memory& mem, TextState& text, uint32_t address, int& slice_index) {
        auto match = [&](const hd_text::Strip& strip) {
            for (int i = 0; i < 3; ++i) {
                const auto& s = strip.slices[i];
                if (address >= s.address && address < s.address + uint32_t(s.width * strip.rows)) {
                    if ((address - s.address) % uint32_t(s.width) != 0) return false;
                    slice_index = i;
                    return true;
                }
            }
            return false;
        };
        for (size_t i = 0; i < text.strips.size(); ++i) {
            if (match(text.strips[i].strip)) return int(i);
        }
        FrameStrip fs;
        if (!hd_text::find_strip(address, fs.strip) || !match(fs.strip)) return -1;
        for (int i = 0; i < 3; ++i) {
            const auto& s = fs.strip.slices[i];
            if (hd_text::slice_hash(mem.rdram, s.address, uint32_t(s.width * fs.strip.rows)) != fs.strip.hashes[i]) {
                return -1;
            }
        }
        text.strips.push_back(std::move(fs));
        return int(text.strips.size()) - 1;
    }

    // Drops characters whose pixels are not in the slices (a stale report).
    void validate(const Memory& mem, hd_text::Strip& strip) {
        auto pixel = [&](int x, int y) -> int {
            for (const auto& s : strip.slices) {
                if (x >= s.column && x < s.column + s.width) {
                    return mem.byte(s.address + uint32_t(y * s.width + (x - s.column)));
                }
            }
            return -1;
        };
        auto present = [&](const hd_text::Glyph& g) {
            for (int y = std::max(0, int(g.y)); y < std::min(int(strip.rows), g.y + g.h); ++y) {
                for (int x = std::max(0, int(g.x)); x < g.x + g.erase_w; ++x) {
                    if (pixel(x, y) == g.color) return true;
                }
            }
            return false;
        };
        strip.glyphs.erase(std::remove_if(strip.glyphs.begin(), strip.glyphs.end(),
                                          [&](const hd_text::Glyph& g) { return !present(g); }),
                           strip.glyphs.end());
    }

    uint32_t erased_copy(const Memory& mem, FrameStrip& fs, int index) {
        if (fs.copies[index] != 0) return fs.copies[index];
        if (std::all_of(std::begin(fs.copies), std::end(fs.copies), [](uint32_t c) { return c == 0; })) {
            validate(mem, fs.strip);
        }
        const auto& s = fs.strip.slices[index];
        const uint32_t bytes = uint32_t(s.width * fs.strip.rows);
        const uint32_t copy = g_slices.alloc(bytes);
        if (copy == 0) return 0;
        std::memcpy(mem.rdram + copy, mem.rdram + s.address, (bytes + 7) & ~7u);
        for (const auto& g : fs.strip.glyphs) {
            const int x0 = std::max(int(g.x), s.column), x1 = std::min(g.x + g.erase_w, s.column + s.width);
            const int y0 = std::max(int(g.y), 0), y1 = std::min(g.y + g.h, int(fs.strip.rows));
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    uint8_t& p = mem.byte(copy + uint32_t(y * s.width + (x - s.column)));
                    if (p == g.color) p = g.erase_to;
                }
            }
        }
        fs.copies[index] = copy;
        return copy;
    }

    const GlyphTexture& glyph_texture(const Memory& mem, uint32_t code, int w, int h) {
        const uint64_t key = uint64_t(code) | (uint64_t(w) << 32) | (uint64_t(h) << 40);
        if (auto it = g_textures.find(key); it != g_textures.end()) return it->second;
        GlyphTexture& tex = g_textures[key];
        const hd_text::Bitmap* bmp = hd_text::render(code, w, h);
        if (bmp == nullptr) return tex;
        const uint32_t bytes = uint32_t(bmp->texels.size());
        const uint32_t address = g_glyphs.alloc(bytes);
        if (address == 0) return tex;
        for (uint32_t i = 0; i < bytes; ++i) mem.byte(address + i) = bmp->texels[i];
        tex = GlyphTexture{address, bmp->width, bmp->height, bmp->scale};
        return tex;
    }

    enum class Result { Drawn, Nothing, Unsupported };

    // Draws the slice rectangle at `pc` and the characters it shows from a
    // list in the scratch area. Otherwise the rectangle is left to the
    // caller; Unsupported also means the slice must be drawn unerased.
    Result draw_text_rect(const Memory& mem, TextState& text, uint32_t pc, bool extended, int shift) {
        const SliceSource& src = text.loaded;
        FrameStrip& fs = text.strips[size_t(src.strip)];
        const hd_text::Slice& slice = fs.strip.slices[src.slice];

        const uint32_t w0 = mem.read(pc), w1 = mem.read(pc + 4);
        const int lrx = int((w0 >> 12) & 0xFFF), lry = int(w0 & 0xFFF);
        const uint32_t tile = (w1 >> 24) & 0x7;
        const int ulx = int((w1 >> 12) & 0xFFF), uly = int(w1 & 0xFFF);
        const uint32_t st = mem.read(pc + 12), dsdt = mem.read(pc + 20);
        const uint32_t cycle = (text.othermode_h >> kShiftCycleType) & 3;
        if (dsdt != 0x04000400 || cycle > 1 || ((ulx | uly) & 3)) return Result::Unsupported;

        // Strip pixels shown by the rectangle.
        const int col0 = slice.column + int(src.offset % uint32_t(slice.width)) + int(int16_t(st >> 16) >> 5);
        const int row0 = int(src.offset / uint32_t(slice.width)) + int(int16_t(st & 0xFFFF) >> 5);
        const int cols = (lrx - ulx) / 4, rows = (lry - uly) / 4;

        Writer w{mem, kListBase + g_lists.used, kListBase + kListSize};
        texrect(w, extended, shift, ulx, uly, lrx, lry, tile, st, dsdt);
        w.cmd(uint32_t(kPipeSync) << 24, 0);
        w.cmd((uint32_t(kSetOtherModeH) << 24) | (kShiftTextLut << 8) | 2, 0);
        w.cmd((uint32_t(kSetOtherModeH) << 24) | (kShiftTextFilt << 8) | 2, kFilterBilerp);
        w.cmd(kGlyphCombine0, kGlyphCombine1);
        uint32_t prim = 0;
        bool prim_set = false;
        int drawn = 0;
        for (const auto& g : fs.strip.glyphs) {
            const int x0 = std::max(int(g.x), col0), x1 = std::min(g.x + g.w, col0 + cols);
            const int y0 = std::max(int(g.y), row0), y1 = std::min(g.y + g.h, row0 + rows);
            if (x0 >= x1 || y0 >= y1) continue;
            const uint16_t c = mem.half(text.palette + uint32_t(g.color) * 2);
            if (!(c & 1)) continue;
            const GlyphTexture& tex = glyph_texture(mem, g.code, g.w, g.h);
            if (tex.address == 0) continue;

            auto five = [](uint32_t v) { return (v << 3) | (v >> 2); };
            const uint32_t color = (five((c >> 11) & 0x1F) << 24) | (five((c >> 6) & 0x1F) << 16) |
                                   (five((c >> 1) & 0x1F) << 8) | (text.prim & 0xFF);
            if (!prim_set || color != prim) {
                w.cmd(uint32_t(kSetPrimColor) << 24, color);
                prim = color;
                prim_set = true;
            }
            // gDPLoadTextureBlock_4b(address, G_IM_FMT_I, width, height, ...)
            const uint32_t words_per_line = std::max(1, tex.width / 16);
            const uint32_t dxt = ((1u << 11) + words_per_line - 1) / words_per_line;
            const uint32_t lrs = uint32_t(tex.width * tex.height + 3) / 4 - 1;
            const uint32_t line = uint32_t((tex.width / 2 + 7) / 8);
            w.cmd((uint32_t(kSetTImg) << 24) | (kFmtI << 21) | (kSiz16b << 19), tex.address);
            w.cmd((uint32_t(kSetTile) << 24) | (kFmtI << 21) | (kSiz16b << 19), 7u << 24);
            w.cmd(uint32_t(kLoadSync) << 24, 0);
            w.cmd(uint32_t(kLoadBlock) << 24, (7u << 24) | (lrs << 12) | dxt);
            w.cmd(uint32_t(kPipeSync) << 24, 0);
            w.cmd((uint32_t(kSetTile) << 24) | (kFmtI << 21) | (kSiz4b << 19) | (line << 9),
                  (kClamp << 18) | (kClamp << 8));
            w.cmd(uint32_t(kSetTileSize) << 24, (uint32_t(tex.width - 1) << 14) | (uint32_t(tex.height - 1) << 2));

            const int gx = ulx + (x0 - col0) * 4, gy = uly + (y0 - row0) * 4;
            const uint32_t s = uint32_t((x0 - g.x) * tex.scale * 32), t = uint32_t((y0 - g.y) * tex.scale * 32);
            const uint32_t d = uint32_t(tex.scale * 1024);
            texrect(w, extended, shift, gx, gy, gx + (x1 - x0) * 4, gy + (y1 - y0) * 4, 0, (s << 16) | (t & 0xFFFF),
                    (d << 16) | d);
            ++drawn;
        }
        w.cmd(uint32_t(kPipeSync) << 24, 0);
        w.cmd(text.tlut[0], text.tlut[1]);
        w.cmd(text.tlut[2], text.tlut[3]);
        w.cmd(uint32_t(kLoadSync) << 24, 0);
        w.cmd(text.tlut[4], text.tlut[5]);
        w.cmd(uint32_t(kPipeSync) << 24, 0);
        w.cmd((uint32_t(kSetOtherModeH) << 24) | (kShiftTextLut << 8) | 2, text.othermode_h & (3u << kShiftTextLut));
        w.cmd((uint32_t(kSetOtherModeH) << 24) | (kShiftTextFilt << 8) | 2, text.othermode_h & (3u << kShiftTextFilt));
        w.cmd(text.combine0, text.combine1);
        w.cmd(uint32_t(kSetPrimColor) << 24, text.prim);
        w.cmd(uint32_t(kEndDl) << 24, 0);
        if (!w.ok) return Result::Unsupported;
        if (drawn == 0) return Result::Nothing;

        g_lists.used = w.pos - kListBase;
        mem.command(pc, uint32_t(kDl) << 24, w.start);
        mem.command(pc + 8, 0, 0);
        mem.command(pc + 16, 0, 0);
        text.glyphs += drawn;
        return Result::Drawn;
    }
}

uint32_t prepare(uint8_t* rdram, uint32_t dl_start, uint32_t dl_end, int margin, bool hd_text_on) {
    if (rdram == nullptr || (margin <= 0 && !hd_text_on)) return dl_start;
    const Memory mem{rdram};
    g_lists.used = 0;
    g_slices.used = 0;
    if (g_glyphs.used > g_glyphs.size / 2) {
        g_glyphs.used = 0;
        g_textures.clear();
    }

    const bool widescreen = margin > 0;
    uint32_t start = dl_start;
    if (widescreen) {
        // Preamble: enable the extended GBI, then jump to the game's list.
        start = g_lists.alloc(16);
        mem.command(start, (uint32_t(kSpNoop) << 24) | kHookMagic, (kHookEnable << 28) | kExtendedOpcode);
        mem.command(start + 8, (uint32_t(kDl) << 24) | (1u << 16), dl_start);
    }

    const int shift = widescreen ? margin * 4 : 0;
    uint32_t segments[16] = {};
    uint32_t stack[kMaxDepth];
    int depth = 0;
    uint32_t pc = dl_start;
    int texrects = 0, scissors = 0;
    TextState text;
    auto own = [&](uint32_t address) { return address >= dl_start && address + 8 <= dl_end; };
    auto resolve = [&](uint32_t w1) { return (segments[(w1 >> 24) & 0xF] + (w1 & kSegmentMask)) & kSegmentMask; };

    for (int steps = 0; steps < kMaxCommands; ++steps) {
        if (pc + 24 > kScratchBase) break;
        const uint32_t w0 = mem.read(pc);
        const uint32_t w1 = mem.read(pc + 4);
        const uint8_t op = uint8_t(w0 >> 24);

        if (op == kDl) {
            const uint32_t target = resolve(w1) & ~7u;
            if (target >= kScratchBase) {
                pc += 8;  // one of ours (a list submitted twice): nothing to walk
                continue;
            }
            if (((w0 >> 16) & 0xFF) == 0) {
                if (depth == kMaxDepth) break;
                stack[depth++] = pc + 8;
            }
            pc = target;
            continue;
        }
        if (op == kEndDl) {
            if (depth == 0) break;
            pc = stack[--depth];
            continue;
        }
        switch (op) {
        case kMoveWord:
            if ((w0 & 0xFF) == kMwSegment) segments[((w0 >> 8) & 0xFFFF) / 4 & 0xF] = w1 & 0x00FFFFFF;
            break;
        case kExtendedOpcode: {
            // Already converted (a list submitted twice).
            const uint32_t ex = w0 & 0x00FFFFFF;
            pc += ex == kExTexRect ? 24 : ex == kExSetScissor ? 16 : 8;
            continue;
        }
        case kSetOtherModeH: {
            const uint32_t sft = (w0 >> 8) & 0xFF, len = w0 & 0xFF;
            if (len > 0 && sft + len <= 32) {
                const uint32_t mask = (len >= 32 ? ~0u : ((1u << len) - 1)) << sft;
                text.othermode_h = (text.othermode_h & ~mask) | (w1 & mask);
            }
            break;
        }
        case kSetPrimColor:
            text.prim = w1;
            break;
        case kSetCombine:
            text.combine0 = w0;
            text.combine1 = w1;
            break;
        case kSetTImg: {
            const uint32_t address = resolve(w1);
            text.timg = SliceSource{};
            text.timg_cmd[0] = w0;
            text.timg_cmd[1] = w1;
            if (hd_text_on && own(pc) && segments[0] == 0) {
                int index = 0;
                const int strip = locate_strip(mem, text, address, index);
                if (strip >= 0) {
                    FrameStrip& fs = text.strips[size_t(strip)];
                    const uint32_t copy = erased_copy(mem, fs, index);
                    if (copy != 0) {
                        const uint32_t offset = address - fs.strip.slices[index].address;
                        text.timg = SliceSource{strip, index, offset, pc, w1};
                        mem.write(pc + 4, copy + offset);
                    }
                }
            }
            text.timg_address = address;
            break;
        }
        case kSetTile:
            text.settile[0] = w0;
            text.settile[1] = w1;
            break;
        case kLoadTlut:
            text.palette = text.timg_address;
            text.tlut[0] = text.timg_cmd[0];
            text.tlut[1] = text.timg_cmd[1];
            text.tlut[2] = text.settile[0];
            text.tlut[3] = text.settile[1];
            text.tlut[4] = w0;
            text.tlut[5] = w1;
            break;
        case kLoadBlock:
        case kLoadTile:
            text.loaded = text.timg;
            break;
        case kTexRect:
            if (own(pc) && own(pc + 16)) {
                Result result = Result::Nothing;
                if (text.loaded.strip >= 0) {
                    result = text.palette != 0 ? draw_text_rect(mem, text, pc, widescreen, shift)
                                               : Result::Unsupported;
                    if (result == Result::Unsupported) {
                        mem.write(text.loaded.timg_pc + 4, text.loaded.timg_w1);
                        text.loaded = SliceSource{};
                    }
                }
                if (result == Result::Drawn) {
                    ++texrects;
                    pc += 24;
                    continue;
                }
                if (widescreen) {
                    const int lrx = int((w0 >> 12) & 0xFFF);
                    const int lry = int(w0 & 0xFFF);
                    const uint32_t tile = (w1 >> 24) & 0x7;
                    const int ulx = int((w1 >> 12) & 0xFFF);
                    const int uly = int(w1 & 0xFFF);
                    const uint32_t st = mem.read(pc + 12);
                    const uint32_t dsdt = mem.read(pc + 20);
                    Writer in_place{mem, pc, pc + 24};
                    texrect(in_place, true, shift, ulx, uly, lrx, lry, tile, st, dsdt);
                    ++texrects;
                    pc += 24;
                    continue;
                }
            }
            break;
        case kSetScissor:
            if (widescreen && own(pc)) {
                const uint32_t ulx = (w0 >> 12) & 0xFFF;
                const uint32_t uly = w0 & 0xFFF;
                const uint32_t mode = (w1 >> 24) & 0x3;
                const uint32_t lrx = (w1 >> 12) & 0xFFF;
                const uint32_t lry = w1 & 0xFFF;
                // The call below goes through segment 0, which games keep at 0.
                if (ulx <= kFieldLeft && lrx >= kFieldRight && segments[0] == 0) {
                    const uint32_t snippet = g_lists.alloc(24);
                    if (snippet != 0) {
                        // Left edge 0 from the window's left, right edge 0 from
                        // its right; RT64 keeps the raw rectangle at 0..320.
                        mem.command(snippet, (uint32_t(kExtendedOpcode) << 24) | kExSetScissor,
                                    mode | (kOriginLeft << 2) | (kOriginRight << 14));
                        mem.command(snippet + 8, (0u << 16) | uly, (0u << 16) | lry);
                        mem.command(snippet + 16, uint32_t(kEndDl) << 24, 0);
                        mem.command(pc, uint32_t(kDl) << 24, snippet);
                        ++scissors;
                    }
                }
            }
            break;
        default:
            break;
        }
        pc += 8;
    }

    if (g_debug) {
        std::fprintf(stderr, "[dl] call %d: dl %06X-%06X, %d rects, %d scissors, %d glyphs, %zu strips\n", g_calls,
                     dl_start, dl_end, texrects, scissors, text.glyphs, text.strips.size());
    }
    ++g_calls;
    g_debug = (g_calls < 4 || g_calls % 200 == 0) && std::getenv("WPJ2_DL_DEBUG") != nullptr;
    if (!g_logged_ws && widescreen && texrects > 0) {
        g_logged_ws = true;
        std::fprintf(stderr, "[WPJ2/Widescreen] display list pass active: %d rectangles, %d scissors "
                             "(margin %d)\n", texrects, scissors, margin);
    }
    if (!g_logged_text && text.glyphs > 0) {
        g_logged_text = true;
        std::fprintf(stderr, "[WPJ2/Text] drawing dialog text with the vector font (%d glyphs)\n", text.glyphs);
    }
    return start;
}

} // namespace wpj2::dl_pass
