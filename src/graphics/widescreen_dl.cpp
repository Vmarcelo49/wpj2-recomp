/*
 * WPJ2 Recomp - widescreen display list pass (see src/game/widescreen.hpp).
 *
 * Runs on the graphics thread right before RT64 interprets a frame. It walks
 * the game's Fast3D display list and edits the commands the game built this
 * frame (the task's own buffer; static lists are left alone):
 *
 *  - G_TEXRECT: the patched sprite routines placed it M pixels to the right.
 *    It becomes RT64's extended texture rectangle with signed coordinates,
 *    moved back by M, so pieces left of the 4:3 view get negative x. Both
 *    are three commands long, so the edit is in place.
 *  - G_SETSCISSOR covering the play field (x 20..300 or wider) becomes a call
 *    to an extended scissor anchored to the window's left and right edges.
 *    The call target lives in this module's scratch area above the game's RDRAM.
 *
 * A short preamble enables RT64's extended GBI and branches to the game's
 * list. Nothing changes when the margin is 0.
 */
#include "widescreen_dl.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace wpj2::widescreen_dl {
namespace {
    // Scratch display lists above the game's 8 MiB of RDRAM but below 16 MiB,
    // so RT64 reaches them through segment 0 with its usual 24-bit address
    // mask (the recomp maps far more memory than the console had).
    constexpr uint32_t kScratchBase = 0x00F00000;
    constexpr uint32_t kScratchSize = 0x10000;
    constexpr uint32_t kSegmentMask = 0x00FFFFFF;

    // Fast3D opcodes.
    constexpr uint8_t kSpNoop = 0x00;
    constexpr uint8_t kDl = 0x06;
    constexpr uint8_t kEndDl = 0xB8;
    constexpr uint8_t kMoveWord = 0xBC;
    constexpr uint8_t kTexRect = 0xE4;
    constexpr uint8_t kSetScissor = 0xED;
    constexpr uint8_t kMwSegment = 0x06;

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
    };

    uint32_t g_scratch_used = 0;
    bool g_logged = false;
    bool g_debug = false;
    int g_calls = 0;

    uint32_t scratch_alloc(uint32_t bytes) {
        if (g_scratch_used + bytes > kScratchSize) return 0;
        const uint32_t address = kScratchBase + g_scratch_used;
        g_scratch_used += bytes;
        return address;
    }

    uint32_t s16(int value) {
        return uint32_t(uint16_t(int16_t(value)));
    }
}

uint32_t prepare(uint8_t* rdram, uint32_t dl_start, uint32_t dl_end, int margin) {
    if (margin <= 0 || rdram == nullptr) return dl_start;
    const Memory mem{rdram};
    g_scratch_used = 0;

    // Preamble: enable the extended GBI, then jump to the game's list.
    const uint32_t preamble = scratch_alloc(16);
    mem.command(preamble, (uint32_t(kSpNoop) << 24) | kHookMagic,
                (kHookEnable << 28) | kExtendedOpcode);
    mem.command(preamble + 8, (uint32_t(kDl) << 24) | (1u << 16), dl_start);

    const int shift = margin * 4;
    uint32_t segments[16] = {};
    uint32_t stack[kMaxDepth];
    int depth = 0;
    uint32_t pc = dl_start;
    int texrects = 0, scissors = 0;
    auto own = [&](uint32_t address) { return address >= dl_start && address + 8 <= dl_end; };

    for (int steps = 0; steps < kMaxCommands; ++steps) {
        if (pc + 24 > kScratchBase) break;
        const uint32_t w0 = mem.read(pc);
        const uint32_t w1 = mem.read(pc + 4);
        const uint8_t op = uint8_t(w0 >> 24);

        if (op == kDl) {
            const uint32_t target = (segments[(w1 >> 24) & 0xF] + (w1 & kSegmentMask)) & 0x00FFFFF8;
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
        if (op == kMoveWord && (w0 & 0xFF) == kMwSegment) {
            segments[((w0 >> 8) & 0xFFFF) / 4 & 0xF] = w1 & 0x00FFFFFF;
        } else if (op == kExtendedOpcode) {
            // Already converted (a list submitted twice).
            const uint32_t ex = w0 & 0x00FFFFFF;
            pc += ex == kExTexRect ? 24 : ex == kExSetScissor ? 16 : 8;
            continue;
        } else if (op == kTexRect && own(pc) && own(pc + 16)) {
            const int lrx = int((w0 >> 12) & 0xFFF) - shift;
            const int lry = int(w0 & 0xFFF);
            const uint32_t tile = (w1 >> 24) & 0x7;
            const int ulx = int((w1 >> 12) & 0xFFF) - shift;
            const int uly = int(w1 & 0xFFF);
            const uint32_t st = mem.read(pc + 12);
            const uint32_t dsdt = mem.read(pc + 20);
            mem.command(pc, (uint32_t(kExtendedOpcode) << 24) | kExTexRect,
                        tile | (kOriginNone << 3) | (kOriginNone << 15));
            mem.command(pc + 8, (s16(ulx) << 16) | s16(uly), (s16(lrx) << 16) | s16(lry));
            mem.command(pc + 16, st, dsdt);
            ++texrects;
            pc += 24;
            continue;
        } else if (op == kSetScissor && own(pc)) {
            const uint32_t ulx = (w0 >> 12) & 0xFFF;
            const uint32_t uly = w0 & 0xFFF;
            const uint32_t mode = (w1 >> 24) & 0x3;
            const uint32_t lrx = (w1 >> 12) & 0xFFF;
            const uint32_t lry = w1 & 0xFFF;
            if (g_debug) std::fprintf(stderr, "[ws]   scissor @%06X (%u,%u)-(%u,%u)\n", pc, ulx / 4, uly / 4,
                                      lrx / 4, lry / 4);
            // The call below goes through segment 0, which games keep at 0.
            if (ulx <= kFieldLeft && lrx >= kFieldRight && segments[0] == 0) {
                const uint32_t snippet = scratch_alloc(24);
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
        pc += 8;
    }

    if (g_debug) {
        std::fprintf(stderr, "[ws] call %d: dl %06X-%06X, %d rects, %d scissors\n", g_calls, dl_start, dl_end,
                     texrects, scissors);
    }
    ++g_calls;
    g_debug = (g_calls < 4 || g_calls % 200 == 0) && std::getenv("WPJ2_WS_DEBUG") != nullptr;
    if (!g_logged && texrects > 0) {
        g_logged = true;
        std::fprintf(stderr, "[WPJ2/Widescreen] display list pass active: %d rectangles, %d scissors "
                             "(margin %d)\n", texrects, scissors, margin);
    }
    return preamble;
}

} // namespace wpj2::widescreen_dl
