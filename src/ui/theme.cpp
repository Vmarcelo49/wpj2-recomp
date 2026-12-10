#include "theme.hpp"

#include <algorithm>
#include <cmath>

namespace wpj2::ui {

SDL_Color alpha(SDL_Color color, int value) {
    color.a = static_cast<Uint8>(std::clamp(value, 0, 255));
    return color;
}

SDL_Color mix(SDL_Color a, SDL_Color b, float t) {
    const auto lerp = [t](Uint8 x, Uint8 y) {
        return static_cast<Uint8>(std::lround(x + (y - x) * t));
    };
    return {lerp(a.r, b.r), lerp(a.g, b.g), lerp(a.b, b.b), lerp(a.a, b.a)};
}

float noise(uint32_t n) {
    n = (n << 13U) ^ n;
    n = n * (n * n * 15731U + 789221U) + 1376312589U;
    return static_cast<float>(n & 0x00FFFFFFU) / 16777216.0f;
}

void draw_board(Painter& p, const SDL_FRect& b, uint32_t seed) {
    p.round_rect(b.x + 4, b.y + 6, b.w, b.h, 8, alpha(pal::black, 70));
    p.round_rect(b.x, b.y, b.w, b.h, 8, pal::wood_edge);
    const float x = b.x + 3;
    const float y = b.y + 3;
    const float w = b.w - 6;
    const float h = b.h - 6;
    const int planks = std::max(1, static_cast<int>(std::lround(h / 30.0f)));
    const float plank_h = h / static_cast<float>(planks);
    for (int i = 0; i < planks; ++i) {
        const uint32_t k = seed * 977U + static_cast<uint32_t>(i) * 31U;
        const float py = y + static_cast<float>(i) * plank_h;
        const SDL_Color base = mix(pal::wood, pal::wood_light, noise(k) * 0.35f);
        p.gradient(x, py, w, plank_h, mix(base, pal::wood_light, 0.2f), mix(base, pal::wood_dark, 0.2f));
        for (int g = 0; g < 7; ++g) {
            const uint32_t q = k + static_cast<uint32_t>(g) * 7U + 1U;
            const float gx = x + noise(q) * w * 0.85f;
            const float gw = std::min(x + w - gx, 24.0f + noise(q + 1) * w * 0.4f);
            const float gy = py + 3.0f + noise(q + 2) * (plank_h - 7.0f);
            const bool light = noise(q + 3) > 0.5f;
            p.rect(gx, gy, gw, 1.5f, light ? alpha(pal::wood_light, 170) : alpha(pal::wood_dark, 130));
        }
        if (noise(k + 99) > 0.6f) {
            const float kx = x + 20.0f + noise(k + 98) * (w - 40.0f);
            const float ky = py + plank_h * 0.5f;
            p.ellipse(kx, ky, 7.0f, 3.2f, alpha(pal::wood_dark, 170));
            p.ellipse(kx, ky, 3.5f, 1.4f, alpha(pal::wood_edge, 200));
        }
        if (i > 0) p.rect(x, py - 1.0f, w, 2.0f, alpha(pal::wood_edge, 210));
    }
}

void draw_pin(Painter& p, float x, float y) {
    p.circle(x + 1.0f, y + 1.5f, 5.0f, alpha(pal::black, 70));
    p.circle(x, y, 5.0f, pal::pin_dark);
    p.circle(x, y, 4.0f, pal::pin);
    p.circle(x - 1.4f, y - 1.4f, 1.6f, pal::pin_light);
}

void paper_outline(std::vector<SDL_FPoint>& points, const SDL_FRect& r, uint32_t seed, float grow) {
    points.clear();
    const float x0 = r.x - grow;
    const float y0 = r.y - grow;
    const float x1 = r.x + r.w + grow;
    const float y1 = r.y + r.h + grow;
    const auto edge = [&](float ax, float ay, float bx, float by, float nx, float ny, uint32_t s) {
        const float length = std::hypot(bx - ax, by - ay);
        const int steps = std::max(2, static_cast<int>(length / 12.0f));
        for (int i = 0; i < steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float jitter = (noise(s + static_cast<uint32_t>(i)) - 0.5f) * 2.4f;
            points.push_back({ax + (bx - ax) * t + nx * jitter, ay + (by - ay) * t + ny * jitter});
        }
    };
    edge(x0, y0, x1, y0, 0.0f, -1.0f, seed);
    edge(x1, y0, x1, y1, 1.0f, 0.0f, seed + 101U);
    edge(x1, y1, x0, y1, 0.0f, 1.0f, seed + 211U);
    edge(x0, y1, x0, y0, -1.0f, 0.0f, seed + 307U);
}

void draw_paper(Painter& p, const SDL_FRect& r, uint32_t seed) {
    std::vector<SDL_FPoint> points;
    paper_outline(points, {r.x + 2, r.y + 3, r.w, r.h}, seed, 0.0f);
    p.polygon(points, alpha(pal::black, 60));
    paper_outline(points, r, seed, 1.5f);
    p.polygon(points, pal::paper_edge);
    paper_outline(points, r, seed, 0.0f);
    p.polygon(points, pal::paper);
    draw_pin(p, r.x + 9, r.y + 9);
    draw_pin(p, r.x + r.w - 9, r.y + 9);
    draw_pin(p, r.x + 9, r.y + r.h - 9);
    draw_pin(p, r.x + r.w - 9, r.y + r.h - 9);
}

void draw_heading(Painter& p, float x, float y, std::string_view text) {
    p.star(x + 14, y + 11, 8.5f, pal::ink);
    p.text(FontId::Bold, x + 28, y, text, pal::ink);
}

void draw_cross(Painter& p, float cx, float cy, SDL_Color c) {
    p.line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 2.6f, c);
    p.line(cx - 4.5f, cy + 4.5f, cx + 4.5f, cy - 4.5f, 2.6f, c);
}

} // namespace wpj2::ui
