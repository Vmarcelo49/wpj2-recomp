/*
 * WPJ2 Recomp - mouse control of Bird, the player's cursor.
 */

#include "mouse_input.hpp"

#include "bird_cursor.hpp"
#include "widescreen.hpp"

#include <SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace wpj2::mouse {

namespace {
    constexpr float kScreenW = 320.0f;
    constexpr float kScreenH = 240.0f;

    constexpr uint16_t BTN_A = 0x8000;
    constexpr uint16_t BTN_B = 0x4000;
    constexpr uint16_t BTN_Z = 0x2000;
    constexpr uint16_t BTN_DPAD = 0x0F00;
    constexpr uint16_t BTN_L = 0x0020;
    constexpr uint16_t BTN_R = 0x0010;
    constexpr uint16_t BTN_CLEFT = 0x0002;
    constexpr uint16_t BTN_CRIGHT = 0x0001;

    // Each wheel notch becomes one C-left/C-right press (scrolls the item
    // bar): held for a couple of frames, then released for a couple, so the
    // game sees separate presses. Pending notches are capped.
    constexpr int kWheelHoldFrames = 2;
    constexpr int kWheelGapFrames = 2;
    constexpr int kWheelMaxPending = 4;

    SDL_Window* g_window = nullptr;
    std::atomic<bool> g_enabled{true};
    std::atomic<bool> g_fill_window{false};

    std::mutex g_mutex;
    // Pointer position in N64 screen pixels (may lie outside 0..320/0..240).
    float g_x = kScreenW / 2.0f;
    float g_y = kScreenH / 2.0f;
    bool g_inside = false;
    // The mouse owns Bird from its first motion until the stick/keyboard moves.
    bool g_owner = false;
    bool g_moved = false;
    bool g_left = false, g_right = false, g_middle = false;
    bool g_back = false, g_forward = false;
    bool g_virtual_left = false, g_virtual_right = false;
    // >0: C-left presses owed, <0: C-right presses owed.
    int g_wheel_pending = 0;
    // >0: frames left holding g_wheel_button, <0: frames left in the gap.
    int g_wheel_frames = 0;
    uint16_t g_wheel_button = 0;

    // Game thread, under g_mutex: the C button the wheel holds this frame.
    uint16_t next_wheel_buttons() {
        if (g_wheel_frames > 0) {
            if (--g_wheel_frames == 0) g_wheel_frames = -kWheelGapFrames;
            return g_wheel_button;
        }
        if (g_wheel_frames < 0) {
            ++g_wheel_frames;
            return 0;
        }
        if (g_wheel_pending == 0) return 0;
        g_wheel_button = g_wheel_pending > 0 ? BTN_CLEFT : BTN_CRIGHT;
        g_wheel_pending += g_wheel_pending > 0 ? -1 : 1;
        g_wheel_frames = kWheelHoldFrames - 1;
        if (g_wheel_frames == 0) g_wheel_frames = -kWheelGapFrames;
        return g_wheel_button;
    }
    bool g_cursor_hidden = false;

    // Window point -> N64 screen pixel, matching RT64's presentation.
    void window_to_screen(int wx, int wy, float* sx, float* sy, bool* inside) {
        int ww = 0, wh = 0;
        SDL_GetWindowSize(g_window, &ww, &wh);
        if (ww <= 0 || wh <= 0) {
            *sx = kScreenW / 2.0f;
            *sy = kScreenH / 2.0f;
            *inside = false;
            return;
        }
        // 4:3 picture fitted to the window. In the expanded view (widescreen
        // or stretch) a wider window shows more game pixels to the sides at
        // the same scale, so x may fall outside 0..320.
        const float aspect = kScreenW / kScreenH;
        const bool expand = g_fill_window.load() && float(ww) / float(wh) > aspect;
        float rx = 0.0f, ry = 0.0f, rw = float(ww), rh = float(wh);
        if (float(ww) / float(wh) > aspect) {
            rw = float(wh) * aspect;
            rx = (float(ww) - rw) / 2.0f;
        } else {
            rh = float(ww) / aspect;
            ry = (float(wh) - rh) / 2.0f;
        }
        *sx = (float(wx) - rx) * kScreenW / rw;
        *sy = (float(wy) - ry) * kScreenH / rh;
        const float left = expand ? -rx * kScreenW / rw : 0.0f;
        *inside = *sx >= left && *sy >= 0.0f && *sx < kScreenW - left && *sy < kScreenH;
    }

    // Main thread only.
    void update_cursor_visibility() {
        const bool hide = g_enabled.load() && g_owner && g_inside && bird::available();
        if (hide != g_cursor_hidden) {
            SDL_ShowCursor(hide ? SDL_DISABLE : SDL_ENABLE);
            g_cursor_hidden = hide;
        }
    }
}

void init(SDL_Window* window) {
    g_window = window;
}

void set_enabled(bool enabled) {
    g_enabled.store(enabled);
    fprintf(stderr, "[WPJ2/Input] Mouse control: %s\n", enabled ? "ON" : "OFF");
}

bool enabled() {
    return g_enabled.load();
}

void set_fill_window(bool fill) {
    g_fill_window.store(fill);
}

bool handle_event(const SDL_Event& event) {
    if (!g_enabled.load() || g_window == nullptr) return false;
    std::lock_guard lock{g_mutex};
    switch (event.type) {
        case SDL_MOUSEMOTION: {
            if (event.motion.windowID != SDL_GetWindowID(g_window)) return false;
            window_to_screen(event.motion.x, event.motion.y, &g_x, &g_y, &g_inside);
            g_owner = true;
            g_moved = true;
            update_cursor_visibility();
            return true;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            if (event.button.windowID != SDL_GetWindowID(g_window)) return false;
            const bool down = event.type == SDL_MOUSEBUTTONDOWN;
            window_to_screen(event.button.x, event.button.y, &g_x, &g_y, &g_inside);
            // Clicks outside the picture (on the borders) are ignored.
            if (down && !g_inside) return false;
            if (event.button.button == SDL_BUTTON_LEFT) g_left = down;
            else if (event.button.button == SDL_BUTTON_RIGHT) g_right = down;
            else if (event.button.button == SDL_BUTTON_MIDDLE) g_middle = down;
            else if (event.button.button == SDL_BUTTON_X1) g_back = down;
            else if (event.button.button == SDL_BUTTON_X2) g_forward = down;
            g_owner = true;
            update_cursor_visibility();
            return true;
        }
        case SDL_MOUSEWHEEL: {
            if (event.wheel.windowID != SDL_GetWindowID(g_window)) return false;
            int notches = event.wheel.y;
            if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) notches = -notches;
            // Wheel up: previous item (C-left). Wheel down: next item (C-right).
            g_wheel_pending = std::clamp(g_wheel_pending + notches, -kWheelMaxPending, kWheelMaxPending);
            return notches != 0;
        }
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_LEAVE ||
                event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                g_inside = false;
                g_left = g_right = g_middle = g_back = g_forward = false;
                g_wheel_pending = 0;
                update_cursor_visibility();
            }
            return false;
        default:
            return false;
    }
}

void apply(uint16_t* buttons, float* stick_x, float* stick_y) {
    if (!g_enabled.load()) return;

    float x, y;
    bool moved, owner, left, right, middle, back, forward;
    uint16_t wheel = 0;
    {
        std::lock_guard lock{g_mutex};
        // Moving the stick or the D-pad hands Bird back to the controller.
        if ((std::fabs(*stick_x) > 0.2f || std::fabs(*stick_y) > 0.2f || (*buttons & BTN_DPAD)) && !g_moved) {
            g_owner = false;
        }
        x = g_x;
        y = g_y;
        moved = g_moved;
        g_moved = false;
        owner = g_owner;
        left = g_left || g_virtual_left;
        right = g_right || g_virtual_right;
        middle = g_middle;
        back = g_back;
        forward = g_forward;
        wheel = next_wheel_buttons();
    }

    if (left) *buttons |= BTN_A;
    if (right) *buttons |= BTN_B;
    if (middle) *buttons |= BTN_Z;
    if (back) *buttons |= BTN_L;
    if (forward) *buttons |= BTN_R;
    *buttons |= wheel;

    // Called every frame so bird::available() stays current; only moves the
    // pointer while the mouse owns it.
    const float view_left = widescreen::visible_left();
    bird::move_to(std::clamp(x, view_left, kScreenW - 1.0f - view_left), std::clamp(y, 0.0f, kScreenH - 1.0f),
                  owner && moved);
}

void refresh_cursor() {
    if (g_window == nullptr) return;
    std::lock_guard lock{g_mutex};
    update_cursor_visibility();
}

void set_virtual_position(float x, float y) {
    std::lock_guard lock{g_mutex};
    g_x = x;
    g_y = y;
    g_inside = true;
    g_owner = true;
    g_moved = true;
}

void set_virtual_buttons(bool left, bool right) {
    std::lock_guard lock{g_mutex};
    g_virtual_left = left;
    g_virtual_right = right;
}

uint32_t window_id() {
    return g_window != nullptr ? SDL_GetWindowID(g_window) : 0;
}

void add_virtual_wheel(int notches) {
    std::lock_guard lock{g_mutex};
    g_wheel_pending = std::clamp(g_wheel_pending + notches, -kWheelMaxPending, kWheelMaxPending);
}

} // namespace wpj2::mouse
