/*
 * WPJ2 Recomp - Bird, the player's cursor, as seen from host code.
 *
 * The game has two pointers, both kept in a centred coordinate system with
 * y pointing up (N64 screen pixel = (160 + x, 120 - y)):
 *
 *  - Menus (title menu, name entry, options, yes/no prompts...) use a hand
 *    cursor owned by a UI controller whose address is stored at 0x80187B4C
 *    (null outside menus). Its position is at +0x740/+0x744 and its bounds
 *    are s16 values at +0x748 (min x), +0x74A (min y), +0x74C (max x) and
 *    +0x74E (max y). While bit 0x100 of the u16 at +0x000 is set the game is
 *    gliding the cursor to a target on its own, so it is left alone.
 *    (func_80089BA4 integrates the stick into this position.)
 *
 *  - In play, Bird is one of the 32 script entities at 0x80156C20 (0x238
 *    bytes each): u32 flags at +0x1A0 (bit 0 active, bit 2 being removed,
 *    bit 3 suspended), u32 routine index at +0x1A4 (16 = Bird, updated by
 *    func_80023ED4) and its position as floats at +0x1B0/+0x1B4. Bird's
 *    flight code (func_80023634) keeps it inside x -130..130 and
 *    y (floor + 12)..80, where floor is the f32 at 0x801A8E38.
 *
 * Writing the position directly makes the pointer follow the mouse exactly;
 * the game then sees a centred stick, so it does not add motion of its own.
 */

#include "bird_cursor.hpp"
#include "game_memory.hpp"
#include "widescreen.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace wpj2::bird {

namespace {
    // Menu hand cursor.
    constexpr uint32_t kMenuCursorOwner = 0x80187B4C;
    constexpr uint32_t kMenuFlags = 0x000;
    constexpr uint16_t kMenuGliding = 0x0100;
    constexpr uint32_t kMenuX = 0x740;
    constexpr uint32_t kMenuY = 0x744;
    constexpr uint32_t kMenuMinX = 0x748;
    constexpr uint32_t kMenuMinY = 0x74A;
    constexpr uint32_t kMenuMaxX = 0x74C;
    constexpr uint32_t kMenuMaxY = 0x74E;
    constexpr uint32_t kMenuSize = 0xC24;

    // Script entities; Bird is the one running routine 16.
    constexpr uint32_t kEntities = 0x80156C20;
    constexpr uint32_t kEntityStride = 0x238;
    constexpr uint32_t kEntityCount = 32;
    constexpr uint32_t kEntityFlags = 0x1A0;
    constexpr uint32_t kEntityRoutine = 0x1A4;
    constexpr uint32_t kEntityX = 0x1B0;
    constexpr uint32_t kEntityY = 0x1B4;
    constexpr uint32_t kFlagActive = 0x1;
    constexpr uint32_t kFlagRemoved = 0x4;
    constexpr uint32_t kFlagSuspended = 0x8;
    constexpr uint32_t kRoutineBird = 16;

    constexpr uint32_t kFloorY = 0x801A8E38;
    constexpr float kBirdMaxX = 130.0f;
    constexpr float kBirdMaxY = 80.0f;
    constexpr float kBirdFloorMargin = 12.0f;
    constexpr float kDefaultFloorY = -64.0f;

    enum class Target { None, Menu, Bird };

    struct Pointer {
        Target target = Target::None;
        uint32_t base = 0;
    };

    std::atomic<bool> g_available{false};

    Pointer find_pointer() {
        if (!mem::ready()) return {};

        const uint32_t menu = mem::read_u32(kMenuCursorOwner);
        if (menu != 0 && mem::valid(menu, kMenuSize)) {
            return {Target::Menu, menu};
        }

        for (uint32_t i = 0; i < kEntityCount; ++i) {
            const uint32_t entity = kEntities + i * kEntityStride;
            const uint32_t flags = mem::read_u32(entity + kEntityFlags);
            if ((flags & kFlagActive) == 0 || (flags & (kFlagRemoved | kFlagSuspended)) != 0) continue;
            if (mem::read_u32(entity + kEntityRoutine) == kRoutineBird) {
                return {Target::Bird, entity};
            }
        }
        return {};
    }

    void move_menu_cursor(uint32_t menu, float x, float y) {
        if (mem::read_u16(menu + kMenuFlags) & kMenuGliding) return;
        const float min_x = float(int16_t(mem::read_u16(menu + kMenuMinX)));
        const float min_y = float(int16_t(mem::read_u16(menu + kMenuMinY)));
        const float max_x = float(int16_t(mem::read_u16(menu + kMenuMaxX)));
        const float max_y = float(int16_t(mem::read_u16(menu + kMenuMaxY)));
        if (min_x <= max_x) x = std::clamp(x, min_x, max_x);
        if (min_y <= max_y) y = std::clamp(y, min_y, max_y);
        mem::write_f32(menu + kMenuX, x);
        mem::write_f32(menu + kMenuY, y);
    }

    void move_bird(uint32_t entity, float x, float y) {
        float floor_y = mem::read_f32(kFloorY);
        if (!std::isfinite(floor_y) || std::fabs(floor_y) > 240.0f) floor_y = kDefaultFloorY;
        const float min_y = std::min(floor_y + kBirdFloorMargin, kBirdMaxY);
        // The game's own bound (func_80023634) is widened by the widescreen
        // margin through a code patch; match it.
        const float max_x = kBirdMaxX + float(widescreen::margin());
        mem::write_f32(entity + kEntityX, std::clamp(x, -max_x, max_x));
        mem::write_f32(entity + kEntityY, std::clamp(y, min_y, kBirdMaxY));
    }
}

bool available() {
    return g_available.load(std::memory_order_relaxed);
}

void move_to(float screen_x, float screen_y, bool moved) {
    const Pointer pointer = find_pointer();
    g_available.store(pointer.target != Target::None, std::memory_order_relaxed);
    if (!moved) return;

    const float x = screen_x - 160.0f;
    const float y = 120.0f - screen_y;
    switch (pointer.target) {
        case Target::Menu: move_menu_cursor(pointer.base, x, y); break;
        case Target::Bird: move_bird(pointer.base, x, y); break;
        case Target::None: break;
    }
}

} // namespace wpj2::bird
