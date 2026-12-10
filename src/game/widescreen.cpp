/*
 * WPJ2 Recomp - widescreen margin and the helpers used by patched game code.
 */
#include "widescreen.hpp"
#include "wpj2_patches.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wpj2::widescreen {
namespace {
    std::atomic<bool> g_enabled{false};
    std::atomic<int> g_window_w{4};
    std::atomic<int> g_window_h{3};
    std::atomic<int> g_margin{0};

    // Pixels of slack so rounding never leaves an undrawn sliver at the edges.
    constexpr int kSlack = 2;

    void update_margin() {
        int margin = 0;
        const int w = g_window_w.load();
        const int h = g_window_h.load();
        if (g_enabled.load() && w > 0 && h > 0) {
            const double visible = 240.0 * double(w) / double(h);
            if (visible > 320.5) {
                margin = int(std::ceil((visible - 320.0) / 2.0)) + kSlack;
            }
        }
        margin = std::clamp(margin, 0, kMaxMargin);
        if (g_margin.exchange(margin) != margin) {
            std::fprintf(stderr, "[WPJ2/Widescreen] margin %d px (view %d px wide)\n", margin,
                         320 + 2 * margin);
        }
    }
}

void set_enabled(bool enabled) {
    g_enabled.store(enabled);
    std::fprintf(stderr, "[WPJ2/Widescreen] %s\n", enabled ? "ON" : "OFF");
    update_margin();
}

bool enabled() {
    return g_enabled.load();
}

void set_window_size(int width, int height) {
    if (width <= 0 || height <= 0) return;
    g_window_w.store(width);
    g_window_h.store(height);
    update_margin();
}

int margin() {
    return g_margin.load(std::memory_order_relaxed);
}

float visible_width() {
    if (!g_enabled.load()) return 320.0f;
    const int w = g_window_w.load();
    const int h = g_window_h.load();
    if (w <= 0 || h <= 0) return 320.0f;
    return std::max(320.0f, 240.0f * float(w) / float(h));
}

float visible_left() {
    return (320.0f - visible_width()) / 2.0f;
}

} // namespace wpj2::widescreen

namespace {
    double adjust(double value, int32_t kind) {
        const double m = double(wpj2::widescreen::margin());
        switch (kind) {
            case WPJ2_WS_CENTER: return value + m;
            case WPJ2_WS_WIDTH: return value + 2.0 * m;
            case WPJ2_WS_WIDEN: return value < 0.0 ? value - m : value + m;
            default: return value;
        }
    }
}

extern "C" uint32_t wpj2_ws_f32(uint32_t bits, int32_t kind) {
    if (wpj2::widescreen::margin() == 0) return bits;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    value = float(adjust(double(value), kind));
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

extern "C" int32_t wpj2_ws_columns(int32_t count, int32_t size) {
    const int32_t m = wpj2::widescreen::margin();
    if (m == 0 || size <= 0) return count;
    return count + (2 * m + size - 1) / size;
}

extern "C" uint32_t wpj2_ws_f64_hi(uint32_t hi, int32_t kind) {
    if (wpj2::widescreen::margin() == 0) return hi;
    const uint64_t in = uint64_t(hi) << 32;
    double value;
    std::memcpy(&value, &in, sizeof(value));
    value = adjust(value, kind);
    uint64_t out;
    std::memcpy(&out, &value, sizeof(out));
    return uint32_t(out >> 32);
}
