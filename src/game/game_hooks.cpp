/*
 * WPJ2 Recomp - game-specific RAM hooks.
 */

#include "game_hooks.hpp"
#include "game_memory.hpp"

#include <atomic>
#include <cstdio>

namespace wpj2::game {

namespace {
    std::atomic<bool> g_debug_menu{false};
    // Set when the enabled state changed and the flags must be rewritten.
    std::atomic<bool> g_debug_menu_dirty{false};

    std::atomic<bool> g_scene_request{false};
    std::atomic<int> g_request_scene{1};
    std::atomic<int> g_request_room{1};
}

void set_debug_menu_enabled(bool enabled) {
    g_debug_menu.store(enabled);
    g_debug_menu_dirty.store(true);
    fprintf(stderr, "[WPJ2] Developer menu: %s\n", enabled ? "ON (R opens it in game)" : "OFF");
}

bool debug_menu_enabled() {
    return g_debug_menu.load();
}

void request_scene(int scene, int room) {
    g_request_scene.store(scene);
    g_request_room.store(room);
    g_scene_request.store(true);
}

void on_game_frame() {
    if (!mem::ready()) return;

    const bool enabled = g_debug_menu.load();
    const bool dirty = g_debug_menu_dirty.exchange(false);
    if (enabled) {
        // Boot initialisation clears the flag words, and the title screen
        // clears the secret-code result, so keep both asserted.
        const uint16_t flags = mem::read_u16(kDebugFlags);
        if (!(flags & kDebugFlagMenuOnR)) {
            mem::write_u16(kDebugFlags, flags | kDebugFlagMenuOnR);
        }
        mem::write_u32(kBootDebugMenu, 1);
    } else if (dirty) {
        mem::write_u16(kDebugFlags, mem::read_u16(kDebugFlags) & ~kDebugFlagMenuOnR);
        mem::write_u32(kBootDebugMenu, 0);
    }

    if (g_scene_request.exchange(false)) {
        const int scene = g_request_scene.load();
        const int room = g_request_room.load();
        mem::write_u16(kRequestedScene, uint16_t((scene & 0x7FFF) | 0x8000));
        mem::write_u16(kRequestedRoom, uint16_t(room));
        fprintf(stderr, "[WPJ2] Scene change requested: %d/%d (current %d/%d)\n", scene, room,
                int(int16_t(mem::read_u16(kCurrentScene))), int(int16_t(mem::read_u16(kCurrentRoom))));
    }
}

} // namespace wpj2::game
