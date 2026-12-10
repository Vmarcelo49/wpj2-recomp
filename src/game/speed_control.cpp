/*
 * WPJ2 Recomp - fast forward.
 */

#include "speed_control.hpp"

#include "ultramodern/ultramodern.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>

namespace wpj2::speed {

namespace {
    std::mutex g_mutex;
    uint32_t g_speed = kDefaultSpeed;
    bool g_held = false;
    bool g_latched = false;

    // Caller holds g_mutex.
    void apply_locked() {
        const bool on = g_held || g_latched;
        ultramodern::set_speed_multiplier(on ? g_speed : 1);
    }
}

void set_fast_forward_speed(uint32_t multiplier) {
    std::lock_guard lock{g_mutex};
    g_speed = std::clamp<uint32_t>(multiplier, 2, 16);
    apply_locked();
}

uint32_t fast_forward_speed() {
    std::lock_guard lock{g_mutex};
    return g_speed;
}

uint32_t cycle_fast_forward_speed() {
    std::lock_guard lock{g_mutex};
    const uint32_t* begin = std::begin(kSpeeds);
    const uint32_t* end = std::end(kSpeeds);
    const uint32_t* next = std::upper_bound(begin, end, g_speed);
    g_speed = next == end ? *begin : *next;
    apply_locked();
    fprintf(stderr, "[WPJ2] Fast forward speed: %ux\n", g_speed);
    return g_speed;
}

void set_held(bool held) {
    std::lock_guard lock{g_mutex};
    if (g_held == held) return;
    g_held = held;
    apply_locked();
}

bool toggle_latched() {
    std::lock_guard lock{g_mutex};
    g_latched = !g_latched;
    apply_locked();
    fprintf(stderr, "[WPJ2] Fast forward: %s\n", g_latched ? "ON" : "OFF");
    return g_latched;
}

void set_latched(bool latched) {
    std::lock_guard lock{g_mutex};
    g_latched = latched;
    apply_locked();
}

bool active() {
    std::lock_guard lock{g_mutex};
    return g_held || g_latched;
}

uint32_t current_multiplier() {
    return ultramodern::get_speed_multiplier();
}

std::string status_text() {
    const uint32_t multiplier = current_multiplier();
    if (multiplier <= 1) return {};
    return ">> " + std::to_string(multiplier) + "x";
}

} // namespace wpj2::speed
