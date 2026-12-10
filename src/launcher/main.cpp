#include "launcher_core.hpp"
#include "embedded_font.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <SDL.h>

#ifndef WPJ2_VERSION
#define WPJ2_VERSION "dev"
#endif

namespace {

using wpj2_launcher::Config;
using wpj2_launcher::Variant;
namespace fs = std::filesystem;
namespace font = wpj2_launcher::font;

constexpr float kPi = 3.14159265358979f;

// Everything is laid out on a 960x600 design canvas that is scaled to fit the
// window; only the outdoor backdrop is drawn at the window's own size.
constexpr float kDesignW = 960.0f;
constexpr float kDesignH = 600.0f;

// ---------------------------------------------------------------------------
// Palette, sampled from the game's own menus: parchment pinned to a wooden
// board, black ink, a light-blue box around the chosen value and an olive
// message box with a golden rim.
// ---------------------------------------------------------------------------
namespace pal {
constexpr SDL_Color sky_top{92, 166, 226, 255};
constexpr SDL_Color sky_low{208, 237, 248, 255};
constexpr SDL_Color sea_top{74, 154, 210, 255};
constexpr SDL_Color sea_low{38, 108, 176, 255};
constexpr SDL_Color hill{124, 184, 104, 255};
constexpr SDL_Color forest{50, 104, 58, 255};
constexpr SDL_Color meadow{80, 142, 66, 255};
constexpr SDL_Color cloud_shade{214, 232, 244, 255};
constexpr SDL_Color sun{255, 244, 196, 255};
constexpr SDL_Color wood{192, 124, 50, 255};
constexpr SDL_Color wood_light{232, 172, 90, 255};
constexpr SDL_Color wood_dark{128, 76, 28, 255};
constexpr SDL_Color wood_edge{82, 44, 14, 255};
constexpr SDL_Color carved{255, 240, 176, 255};
constexpr SDL_Color paper{255, 253, 206, 255};
constexpr SDL_Color paper_edge{214, 196, 132, 255};
constexpr SDL_Color groove{246, 238, 190, 255};
constexpr SDL_Color ink{24, 20, 16, 255};
constexpr SDL_Color ink_soft{112, 94, 66, 255};
constexpr SDL_Color ink_off{186, 180, 158, 255};
constexpr SDL_Color choice{128, 188, 234, 255};
constexpr SDL_Color pin{204, 116, 176, 255};
constexpr SDL_Color pin_light{248, 214, 236, 255};
constexpr SDL_Color pin_dark{104, 38, 86, 255};
constexpr SDL_Color box{100, 80, 30, 255};
constexpr SDL_Color box_mottle{70, 54, 18, 255};
constexpr SDL_Color rim{246, 210, 114, 255};
constexpr SDL_Color rim_dark{96, 66, 18, 255};
constexpr SDL_Color white{255, 255, 255, 255};
constexpr SDL_Color black{0, 0, 0, 255};
constexpr SDL_Color good{40, 134, 58, 255};
constexpr SDL_Color bad{196, 50, 38, 255};
constexpr SDL_Color play{178, 40, 26, 255};
constexpr SDL_Color skin{250, 184, 158, 255};
constexpr SDL_Color skin_dark{112, 44, 30, 255};
constexpr SDL_Color cuff{255, 252, 240, 255};
constexpr SDL_Color bird{86, 164, 222, 255};
constexpr SDL_Color bird_dark{48, 112, 178, 255};
constexpr SDL_Color bird_line{24, 50, 90, 255};
constexpr SDL_Color belly{252, 248, 232, 255};
constexpr SDL_Color beak{246, 176, 46, 255};
constexpr SDL_Color cheek{244, 140, 150, 150};
constexpr SDL_Color bark{120, 78, 38, 255};
constexpr SDL_Color bark_dark{78, 48, 20, 255};
constexpr SDL_Color heartwood{228, 190, 128, 255};
} // namespace pal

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

// Deterministic noise in [0, 1): decorations look the same on every frame.
float noise(uint32_t n) {
    n = (n << 13U) ^ n;
    n = n * (n * n * 15731U + 789221U) + 1376312589U;
    return static_cast<float>(n & 0x00FFFFFFU) / 16777216.0f;
}

bool contains(const SDL_FRect& r, SDL_FPoint p) {
    return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h;
}

template <typename Text>
std::string narrow(const Text& text) {
    return std::string(text.begin(), text.end());
}

std::string display_path(const fs::path& path) {
    return narrow(path.u8string());
}

fs::path path_from_utf8(const char* text) {
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text)));
#else
    return fs::u8path(text);
#endif
}

bool equal_ci(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Painter: antialiased shapes through SDL_RenderGeometry, and text from the
// embedded Roboto faces.
// ---------------------------------------------------------------------------
enum class FontId { Body, Bold, Caption, Title };

constexpr std::array<const font::Face*, 4> kFaces = {
    &font::body, &font::bold, &font::caption, &font::title,
};

// Printable ASCII maps to its glyph; any other UTF-8 character becomes '?'.
template <typename Fn>
void for_each_glyph(std::string_view text, Fn&& fn) {
    for (const char raw : text) {
        const auto byte = static_cast<unsigned char>(raw);
        if (byte >= 0x80 && byte < 0xC0) continue;
        const int code = byte >= 0x80 ? '?' : byte;
        if (code < font::first_char || code > font::last_char) continue;
        fn(code - font::first_char);
    }
}

class Painter {
public:
    explicit Painter(SDL_Renderer* renderer) : renderer_(renderer) {}
    ~Painter() {
        for (auto& atlas : atlases_) {
            if (atlas.texture != nullptr) SDL_DestroyTexture(atlas.texture);
        }
    }
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    bool load_fonts();

    // Design coordinates are multiplied by scale and moved by (x, y).
    void set_view(float scale, float x, float y) {
        scale_ = scale;
        x_ = x;
        y_ = y;
    }
    float scale() const { return scale_; }
    SDL_FPoint to_screen(float x, float y) const { return {x_ + x * scale_, y_ + y * scale_}; }
    SDL_Rect screen_rect(const SDL_FRect& r) const {
        const SDL_FPoint a = to_screen(r.x, r.y);
        const SDL_FPoint b = to_screen(r.x + r.w, r.y + r.h);
        return {static_cast<int>(std::floor(a.x)), static_cast<int>(std::floor(a.y)),
                static_cast<int>(std::ceil(b.x - a.x)), static_cast<int>(std::ceil(b.y - a.y))};
    }

    void gradient(float x, float y, float w, float h, SDL_Color top, SDL_Color bottom) {
        const SDL_FPoint a = to_screen(x, y);
        const SDL_FPoint b = to_screen(x + w, y + h);
        const SDL_Vertex vertices[4] = {
            {{a.x, a.y}, top, {0, 0}},
            {{b.x, a.y}, top, {0, 0}},
            {{b.x, b.y}, bottom, {0, 0}},
            {{a.x, b.y}, bottom, {0, 0}},
        };
        const int indices[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(renderer_, nullptr, vertices, 4, indices, 6);
    }

    void rect(float x, float y, float w, float h, SDL_Color c) { gradient(x, y, w, h, c, c); }

    // Fills a polygon that is star-shaped around its vertex average (every
    // convex shape is) and feathers its rim over one screen pixel.
    void polygon(const SDL_FPoint* points, size_t count, SDL_Color c);
    void polygon(const std::vector<SDL_FPoint>& points, SDL_Color c) {
        polygon(points.data(), points.size(), c);
    }
    void polygon(std::initializer_list<SDL_FPoint> points, SDL_Color c) {
        shape_.assign(points);
        polygon(shape_.data(), shape_.size(), c);
    }

    void round_rect(float x, float y, float w, float h, float r, SDL_Color c);
    void ellipse(float cx, float cy, float rx, float ry, SDL_Color c);
    void circle(float cx, float cy, float r, SDL_Color c) { ellipse(cx, cy, r, r, c); }
    void line(float x0, float y0, float x1, float y1, float width, SDL_Color c);
    void star(float cx, float cy, float r, SDL_Color c);

    // Fills from a polyline down to `bottom`, feathering only the top edge, so
    // neighbouring strips never show seams.
    void band(const std::vector<SDL_FPoint>& top, float bottom, SDL_Color c);

    float line_height(FontId id) const {
        const font::Face& face = *kFaces[static_cast<size_t>(id)];
        return static_cast<float>(face.ascent + face.descent);
    }
    float text_width(FontId id, std::string_view text) const;
    void text(FontId id, float x, float y, std::string_view text, SDL_Color color);
    std::vector<std::string> wrap(FontId id, std::string_view text, float width) const;
    // Shortens text in the middle ("/home/.../roms") until it fits.
    std::string fit(FontId id, const std::string& text, float width) const;

private:
    struct Atlas {
        SDL_Texture* texture = nullptr;
        std::array<SDL_Rect, font::glyph_count> source{};
    };

    SDL_Renderer* renderer_;
    float scale_ = 1.0f;
    float x_ = 0.0f;
    float y_ = 0.0f;
    std::array<Atlas, 4> atlases_{};
    std::vector<SDL_FPoint> shape_;
    std::vector<SDL_FPoint> screen_;
    std::vector<SDL_FPoint> normals_;
    std::vector<SDL_Vertex> vertices_;
    std::vector<int> indices_;
};

bool Painter::load_fonts() {
    constexpr int kWidth = 512;
    constexpr int kPad = 2;
    for (size_t f = 0; f < kFaces.size(); ++f) {
        const font::Face& face = *kFaces[f];
        Atlas& atlas = atlases_[f];

        int x = kPad;
        int y = kPad;
        int row_height = 0;
        for (int g = 0; g < font::glyph_count; ++g) {
            const font::Glyph& glyph = face.glyphs[g];
            if (x + glyph.width + kPad > kWidth) {
                x = kPad;
                y += row_height + kPad;
                row_height = 0;
            }
            atlas.source[g] = {x, y, glyph.width, glyph.height};
            x += glyph.width + kPad;
            row_height = std::max(row_height, static_cast<int>(glyph.height));
        }
        const int height = y + row_height + kPad;

        // White everywhere, so linear filtering never pulls dark fringes in.
        std::vector<uint32_t> pixels(static_cast<size_t>(kWidth) * height, 0x00FFFFFFu);
        for (int g = 0; g < font::glyph_count; ++g) {
            const font::Glyph& glyph = face.glyphs[g];
            const SDL_Rect& at = atlas.source[g];
            for (int row = 0; row < glyph.height; ++row) {
                for (int col = 0; col < glyph.width; ++col) {
                    const uint8_t a = face.alpha[glyph.offset + row * glyph.width + col];
                    pixels[static_cast<size_t>(at.y + row) * kWidth + at.x + col] =
                        (static_cast<uint32_t>(a) << 24) | 0x00FFFFFFu;
                }
            }
        }

        atlas.texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                          SDL_TEXTUREACCESS_STATIC, kWidth, height);
        if (atlas.texture == nullptr) {
            std::cerr << "SDL_CreateTexture failed: " << SDL_GetError() << '\n';
            return false;
        }
        SDL_UpdateTexture(atlas.texture, nullptr, pixels.data(),
                          kWidth * static_cast<int>(sizeof(uint32_t)));
        SDL_SetTextureBlendMode(atlas.texture, SDL_BLENDMODE_BLEND);
    }
    return true;
}

void Painter::polygon(const SDL_FPoint* points, size_t count, SDL_Color c) {
    if (count < 3 || c.a == 0) return;
    screen_.resize(count);
    normals_.resize(count);
    float cx = 0.0f;
    float cy = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        screen_[i] = to_screen(points[i].x, points[i].y);
        cx += screen_[i].x;
        cy += screen_[i].y;
    }
    cx /= static_cast<float>(count);
    cy /= static_cast<float>(count);

    float area = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        const SDL_FPoint& a = screen_[i];
        const SDL_FPoint& b = screen_[(i + 1) % count];
        area += a.x * b.y - b.x * a.y;
    }
    const float outward = area >= 0.0f ? 1.0f : -1.0f;
    for (size_t i = 0; i < count; ++i) {
        const SDL_FPoint& a = screen_[i];
        const SDL_FPoint& b = screen_[(i + 1) % count];
        float dx = b.x - a.x;
        float dy = b.y - a.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (length > 1e-6f) {
            dx /= length;
            dy /= length;
        }
        normals_[i] = {dy * outward, -dx * outward};
    }

    vertices_.clear();
    indices_.clear();
    const SDL_Color clear = alpha(c, 0);
    vertices_.push_back({{cx, cy}, c, {0, 0}});
    for (size_t i = 0; i < count; ++i) {
        const SDL_FPoint& n0 = normals_[(i + count - 1) % count];
        const SDL_FPoint& n1 = normals_[i];
        float mx = (n0.x + n1.x) * 0.5f;
        float my = (n0.y + n1.y) * 0.5f;
        const float d2 = mx * mx + my * my;
        if (d2 > 1e-6f) {
            const float inv = std::min(1.0f / d2, 16.0f);
            mx *= inv;
            my *= inv;
        }
        mx *= 0.5f;
        my *= 0.5f;
        const SDL_FPoint& p = screen_[i];
        vertices_.push_back({{p.x - mx, p.y - my}, c, {0, 0}});
        vertices_.push_back({{p.x + mx, p.y + my}, clear, {0, 0}});
    }
    for (size_t i = 0; i < count; ++i) {
        const int inner = 1 + static_cast<int>(i) * 2;
        const int outer = inner + 1;
        const int next_inner = 1 + static_cast<int>((i + 1) % count) * 2;
        const int next_outer = next_inner + 1;
        indices_.insert(indices_.end(), {0, inner, next_inner});
        indices_.insert(indices_.end(), {inner, outer, next_outer, inner, next_outer, next_inner});
    }
    SDL_RenderGeometry(renderer_, nullptr, vertices_.data(), static_cast<int>(vertices_.size()),
                       indices_.data(), static_cast<int>(indices_.size()));
}

void Painter::round_rect(float x, float y, float w, float h, float r, SDL_Color c) {
    r = std::min(r, std::min(w, h) * 0.5f);
    if (r < 0.5f) {
        rect(x, y, w, h, c);
        return;
    }
    const int segments = std::clamp(static_cast<int>(r * scale_ * 0.6f), 3, 10);
    const std::array<SDL_FPoint, 4> centers = {{
        {x + w - r, y + r}, {x + w - r, y + h - r}, {x + r, y + h - r}, {x + r, y + r},
    }};
    shape_.clear();
    for (int corner = 0; corner < 4; ++corner) {
        const float start = -kPi * 0.5f + static_cast<float>(corner) * kPi * 0.5f;
        for (int i = 0; i <= segments; ++i) {
            const float a = start + kPi * 0.5f * static_cast<float>(i) / static_cast<float>(segments);
            shape_.push_back({centers[corner].x + std::cos(a) * r,
                              centers[corner].y + std::sin(a) * r});
        }
    }
    polygon(shape_.data(), shape_.size(), c);
}

void Painter::ellipse(float cx, float cy, float rx, float ry, SDL_Color c) {
    const float radius = std::max(rx, ry) * scale_;
    const int segments = std::clamp(static_cast<int>(radius * 1.3f), 12, 72);
    shape_.clear();
    for (int i = 0; i < segments; ++i) {
        const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(segments);
        shape_.push_back({cx + std::cos(a) * rx, cy + std::sin(a) * ry});
    }
    polygon(shape_.data(), shape_.size(), c);
}

void Painter::line(float x0, float y0, float x1, float y1, float width, SDL_Color c) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 1e-4f) return;
    const float nx = -dy / length * width * 0.5f;
    const float ny = dx / length * width * 0.5f;
    polygon({{x0 + nx, y0 + ny}, {x1 + nx, y1 + ny}, {x1 - nx, y1 - ny}, {x0 - nx, y0 - ny}}, c);
}

void Painter::star(float cx, float cy, float r, SDL_Color c) {
    shape_.clear();
    for (int i = 0; i < 10; ++i) {
        const float a = -kPi * 0.5f + static_cast<float>(i) * kPi / 5.0f;
        const float radius = (i % 2 == 0) ? r : r * 0.42f;
        shape_.push_back({cx + std::cos(a) * radius, cy + std::sin(a) * radius});
    }
    polygon(shape_.data(), shape_.size(), c);
}

void Painter::band(const std::vector<SDL_FPoint>& top, float bottom, SDL_Color c) {
    if (top.size() < 2) return;
    vertices_.clear();
    indices_.clear();
    const SDL_Color clear = alpha(c, 0);
    for (const SDL_FPoint& point : top) {
        const SDL_FPoint a = to_screen(point.x, point.y);
        const SDL_FPoint b = to_screen(point.x, bottom);
        vertices_.push_back({{a.x, a.y - 1.0f}, clear, {0, 0}});
        vertices_.push_back({{a.x, a.y}, c, {0, 0}});
        vertices_.push_back({{b.x, b.y}, c, {0, 0}});
    }
    for (size_t i = 0; i + 1 < top.size(); ++i) {
        const int k = static_cast<int>(i) * 3;
        const int m = k + 3;
        indices_.insert(indices_.end(), {k, m, m + 1, k, m + 1, k + 1});
        indices_.insert(indices_.end(), {k + 1, m + 1, m + 2, k + 1, m + 2, k + 2});
    }
    SDL_RenderGeometry(renderer_, nullptr, vertices_.data(), static_cast<int>(vertices_.size()),
                       indices_.data(), static_cast<int>(indices_.size()));
}

float Painter::text_width(FontId id, std::string_view text) const {
    const font::Face& face = *kFaces[static_cast<size_t>(id)];
    int advance = 0;
    for_each_glyph(text, [&](int index) { advance += face.glyphs[index].advance64; });
    return static_cast<float>(advance) / 64.0f;
}

void Painter::text(FontId id, float x, float y, std::string_view text, SDL_Color color) {
    const Atlas& atlas = atlases_[static_cast<size_t>(id)];
    const font::Face& face = *kFaces[static_cast<size_t>(id)];
    if (atlas.texture == nullptr || color.a == 0) return;
    SDL_SetTextureColorMod(atlas.texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(atlas.texture, color.a);
    float pen = x;
    const float baseline = y + static_cast<float>(face.ascent);
    for_each_glyph(text, [&](int index) {
        const font::Glyph& glyph = face.glyphs[index];
        if (glyph.width > 0 && glyph.height > 0) {
            const SDL_FPoint at = to_screen(pen + glyph.x, baseline + glyph.y);
            // Snap to whole pixels so text stays crisp at 1:1.
            const SDL_FRect dst{std::round(at.x), std::round(at.y),
                                glyph.width * scale_, glyph.height * scale_};
            SDL_RenderCopyF(renderer_, atlas.texture, &atlas.source[index], &dst);
        }
        pen += static_cast<float>(glyph.advance64) / 64.0f;
    });
}

std::vector<std::string> Painter::wrap(FontId id, std::string_view text, float width) const {
    std::vector<std::string> lines;
    std::string line;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find_first_of(" \n", pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string word(text.substr(pos, end - pos));
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && text_width(id, candidate) > width) {
            lines.push_back(line);
            line = word;
        } else {
            line = candidate;
        }
        if (end < text.size() && text[end] == '\n') {
            lines.push_back(line);
            line.clear();
        }
        pos = end + 1;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

std::string Painter::fit(FontId id, const std::string& text, float width) const {
    if (text_width(id, text) <= width) return text;
    std::string head = text.substr(0, text.size() / 2);
    std::string tail = text.substr(text.size() / 2);
    while (!head.empty() || !tail.empty()) {
        if (!head.empty() && head.size() >= tail.size()) {
            head.pop_back();
        } else if (!tail.empty()) {
            tail.erase(0, 1);
        }
        const std::string candidate = head + "..." + tail;
        if (text_width(id, candidate) <= width) return candidate;
    }
    return "...";
}

// ---------------------------------------------------------------------------
// Decorations
// ---------------------------------------------------------------------------

// Wooden planks with grain, like the boards behind the game's menus.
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

// A slightly ragged sheet, as if torn from a notebook.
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

void draw_check(Painter& p, float cx, float cy, SDL_Color c) {
    p.line(cx - 5.0f, cy, cx - 1.5f, cy + 4.0f, 2.6f, c);
    p.line(cx - 1.5f, cy + 4.0f, cx + 5.5f, cy - 4.5f, 2.6f, c);
}

void draw_cross(Painter& p, float cx, float cy, SDL_Color c) {
    p.line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 2.6f, c);
    p.line(cx - 4.5f, cy + 4.5f, cx + 4.5f, cy - 4.5f, 2.6f, c);
}

// A small triangle pointing left (dir = -1) or right (dir = 1).
void draw_arrow(Painter& p, float cx, float cy, int dir, SDL_Color c) {
    const float d = static_cast<float>(dir);
    p.polygon({{cx + 5.0f * d, cy}, {cx - 5.0f * d, cy - 6.0f}, {cx - 5.0f * d, cy + 6.0f}}, c);
}

// The pointing hand the game uses as its menu cursor, fingertip at (tip, cy).
void draw_hand(Painter& p, float tip, float cy) {
    constexpr float k = 1.2f;
    const float x = tip - 26.0f * k;
    struct Part { float x, y, w, h, r; SDL_Color fill; };
    const Part parts[] = {
        {0.0f, -6.5f, 6.0f, 13.0f, 2.0f, pal::cuff},
        {5.0f, -7.0f, 13.0f, 15.0f, 5.0f, pal::skin},
        {9.0f, -10.0f, 8.0f, 5.5f, 2.7f, pal::skin},
        {13.5f, -0.5f, 6.5f, 3.8f, 1.9f, pal::skin},
        {13.0f, 2.8f, 6.0f, 3.8f, 1.9f, pal::skin},
        {12.0f, 6.0f, 5.5f, 3.4f, 1.7f, pal::skin},
        {12.0f, -7.0f, 14.0f, 6.0f, 3.0f, pal::skin},
    };
    p.round_rect(x + 2.0f * k, cy - 5.0f * k, 26.0f * k, 16.0f * k, 6.0f * k, alpha(pal::black, 50));
    for (const Part& part : parts) {
        p.round_rect(x + part.x * k - 1.3f, cy + part.y * k - 1.3f, part.w * k + 2.6f,
                     part.h * k + 2.6f, part.r * k + 1.3f, pal::skin_dark);
    }
    for (const Part& part : parts) {
        p.round_rect(x + part.x * k, cy + part.y * k, part.w * k, part.h * k, part.r * k, part.fill);
    }
    p.circle(x + 22.5f * k, cy - 5.6f * k, 1.2f, alpha(pal::white, 170));
}

void draw_cloud(Painter& p, float x, float y, float s) {
    p.ellipse(x + 2 * s, y + 9 * s, 52 * s, 13 * s, pal::cloud_shade);
    p.ellipse(x - 26 * s, y + 2 * s, 26 * s, 16 * s, pal::white);
    p.ellipse(x + 28 * s, y + 2 * s, 30 * s, 17 * s, pal::white);
    p.ellipse(x, y - 9 * s, 30 * s, 22 * s, pal::white);
    p.ellipse(x + 2 * s, y + 4 * s, 46 * s, 14 * s, pal::white);
}

void draw_message_box(Painter& p, SDL_Renderer* renderer, const SDL_FRect& b) {
    p.round_rect(b.x + 3, b.y + 5, b.w, b.h, 12, alpha(pal::black, 70));
    p.round_rect(b.x, b.y, b.w, b.h, 12, pal::rim_dark);
    p.round_rect(b.x + 2, b.y + 2, b.w - 4, b.h - 4, 10, pal::rim);
    p.round_rect(b.x + 5, b.y + 5, b.w - 10, b.h - 10, 7, pal::rim_dark);
    p.round_rect(b.x + 6, b.y + 6, b.w - 12, b.h - 12, 6, pal::box);
    const SDL_Rect clip = p.screen_rect({b.x + 8, b.y + 8, b.w - 16, b.h - 16});
    SDL_RenderSetClipRect(renderer, &clip);
    for (uint32_t i = 0; i < 28; ++i) {
        const float x = b.x + noise(500 + i) * b.w;
        const float y = b.y + noise(600 + i) * b.h;
        p.ellipse(x, y, 20.0f + noise(700 + i) * 44.0f, 6.0f + noise(800 + i) * 10.0f,
                  alpha(pal::box_mottle, 100));
    }
    SDL_RenderSetClipRect(renderer, nullptr);
}

// ---------------------------------------------------------------------------
// Launcher model
// ---------------------------------------------------------------------------
enum class Item {
    Language, Display, Scaling, Renderer, Volume, Mouse, FastForward, Widescreen, Text, DevMenu,
    Play, Controls, Save, Quit, CheckRom, OpenFolder,
};

enum class Kind { Choice, Slider, Stepper, Action };
enum class Tone { Info, Good, Bad };

Kind kind_of(Item item) {
    switch (item) {
        case Item::Volume: return Kind::Slider;
        case Item::FastForward: return Kind::Stepper;
        case Item::Play:
        case Item::Controls:
        case Item::Save:
        case Item::Quit:
        case Item::CheckRom:
        case Item::OpenFolder: return Kind::Action;
        default: return Kind::Choice;
    }
}

const char* label_of(Item item) {
    switch (item) {
        case Item::Display: return "Mode";
        case Item::Scaling: return "Scaling";
        case Item::Renderer: return "Renderer";
        case Item::Volume: return "Volume";
        case Item::Mouse: return "Mouse";
        case Item::FastForward: return "Fast forward";
        case Item::Widescreen: return "Widescreen";
        case Item::Text: return "Text";
        case Item::DevMenu: return "Dev menu";
        case Item::Play: return "Play";
        case Item::Controls: return "Controls";
        case Item::Save: return "Save settings";
        case Item::Quit: return "Quit";
        case Item::CheckRom: return "Check again";
        case Item::OpenFolder: return "Open folder";
        default: return "";
    }
}

// The same steps F7 cycles through in game.
constexpr std::array<int, 5> kFastForwardSteps = {2, 3, 4, 6, 8};

int step_fast_forward(int current, int delta) {
    if (delta > 0) {
        for (const int value : kFastForwardSteps) {
            if (value > current) return value;
        }
    } else if (delta < 0) {
        for (auto it = kFastForwardSteps.rbegin(); it != kFastForwardSteps.rend(); ++it) {
            if (*it < current) return *it;
        }
    }
    return current;
}

std::vector<std::string> renderer_choices() {
#if defined(_WIN32)
    return {"Auto", "D3D12", "Vulkan"};
#elif defined(__APPLE__)
    return {"Auto", "Metal"};
#else
    return {"Auto", "Vulkan"};
#endif
}

struct Widget {
    Item item = Item::Play;
    Kind kind = Kind::Action;
    SDL_FRect row{};                  // hovering it moves the focus here
    SDL_FPoint pointer{};             // where the hand's fingertip rests
    std::vector<SDL_FRect> chips;     // Choice: one box per value
    SDL_FRect minus{};                // Slider and Stepper arrows
    SDL_FRect plus{};
    SDL_FRect track{};                // Slider
    float text_x = 0;                 // Action: where its label starts
    bool enabled = true;
};

struct RomStatus {
    bool jp = false;     // valid Japanese ROM
    bool en = false;     // valid English ROM
    bool patch = false;  // translation patch, to build the English ROM
    fs::path game_jp;    // empty when the executable is missing
    fs::path game_en;

    bool any_rom() const { return jp || en; }
    bool rom_for(Variant v) const { return v == Variant::Jp ? jp : (en || (jp && patch)); }
    bool game_for(Variant v) const { return !(v == Variant::Jp ? game_jp : game_en).empty(); }
    bool playable(Variant v) const { return rom_for(v) && game_for(v); }
};

// Layout of the design canvas.
constexpr SDL_FRect kTitlePlank{230, 10, 500, 92};
constexpr SDL_FRect kMainBoard{24, 112, 640, 360};
constexpr SDL_FRect kMainPaper{40, 127, 608, 330};
constexpr SDL_FRect kSignBoard{684, 112, 252, 212};
constexpr SDL_FRect kSignPaper{698, 126, 224, 184};
constexpr SDL_FRect kMessageBox{24, 484, 912, 102};
constexpr SDL_FRect kHelpBoard{70, 34, 820, 532};
constexpr SDL_FRect kHelpPaper{86, 49, 788, 502};
constexpr SDL_FRect kHelpClose{836, 60, 28, 28};
constexpr float kLeftX = 48;       // column origins; labels start 28 further
constexpr float kRightX = 372;
constexpr float kLeftWidth = 316;
constexpr float kRightWidth = 268;
constexpr float kLeftValueX = 160;
constexpr float kRightValueX = 508;
constexpr float kSignTextX = 740;
constexpr float kRowH = 28;
constexpr float kChipH = 26;
constexpr float kChipPad = 7;
constexpr float kChipGap = 4;

class Launcher {
public:
    Launcher(fs::path config_path, Config config)
        : config_path_(std::move(config_path)), config_(std::move(config)) {}
    int run();

private:
    bool open_window();
    void close_window();

    void rescan();
    void pick_playable_variant();
    void check_rom(bool quiet);
    void use_dropped_file(const fs::path& path);
    void open_folder();
    std::vector<std::string> values(Item item) const;
    int value_index(Item item) const;
    void set_value(Item item, int index);
    void adjust(Item item, int delta, bool wrap);
    void activate(Item item);
    void request_play();
    int launch_now();
    void save();
    void flash(std::string text, Tone tone);
    std::string description(Item item) const;
    std::string language_status(bool* ok) const;
    std::string variant_problem(Variant variant) const;

    void update_view();
    void build_layout();
    void add_choice(Item item, float col_x, float width, float y, float value_x);
    void add_slider(Item item, float col_x, float width, float y, float value_x);
    void add_stepper(Item item, float col_x, float width, float y, float value_x);
    void add_action(Item item, SDL_FRect row, float text_x, bool enabled);
    const Widget* widget(Item item) const;
    const Widget* widget_at(SDL_FPoint p) const;
    bool clickable_at(SDL_FPoint p) const;
    void move_focus(int delta);

    void handle(const SDL_Event& event);
    void on_key(const SDL_KeyboardEvent& key);
    void on_pad_button(Uint8 button);
    void on_pad_axis(const SDL_ControllerAxisEvent& axis);
    void on_mouse_down(SDL_FPoint p);
    void on_mouse_move(SDL_FPoint p);
    void set_volume_from(float x);
    SDL_FPoint to_design(int x, int y) const;

    void load_script();
    void pump_script();

    void draw(float dt);
    void draw_backdrop();
    void draw_title();
    void draw_settings();
    void draw_rom_page();
    void draw_sign();
    void draw_widget(const Widget& w);
    void draw_action(const Widget& w);
    void draw_bird();
    void draw_pointer(float dt);
    void draw_message(float dt);
    void draw_help();

    fs::path config_path_;
    Config config_;
    RomStatus roms_;
    bool rom_page_ = false;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    std::unique_ptr<Painter> painter_;
    SDL_Cursor* arrow_cursor_ = nullptr;
    SDL_Cursor* hand_cursor_ = nullptr;
    bool showing_hand_cursor_ = false;
    std::vector<SDL_GameController*> pads_;
    bool vsync_ = false;

    int screen_w_ = 960;
    int screen_h_ = 600;
    float view_scale_ = 1.0f;
    float view_x_ = 0.0f;
    float view_y_ = 0.0f;
    float mouse_scale_x_ = 1.0f;
    float mouse_scale_y_ = 1.0f;

    std::vector<Widget> widgets_;
    Item focus_ = Item::Play;
    SDL_FPoint mouse_{-1000.0f, -1000.0f};
    bool help_ = false;
    bool dragging_volume_ = false;
    int stick_x_ = 0;
    int stick_y_ = 0;
    bool launch_requested_ = false;
    bool running_ = true;

    double now_ = 0.0;
    std::string status_;
    Tone status_tone_ = Tone::Info;
    double status_until_ = 0.0;
    std::string typed_source_;
    float typed_ = 0.0f;
    SDL_FPoint hand_pos_{};
    bool hand_placed_ = false;

    std::vector<std::string> script_;
    size_t script_next_ = 0;
    double script_resume_ = 0.0;
};

// ---- Model -----------------------------------------------------------------

void Launcher::rescan() {
    wpj2_launcher::discover_roms(config_);
    wpj2_launcher::discover_patch(config_);
    roms_.jp = wpj2_launcher::verify_jp_rom(config_.jp_rom, nullptr);
    roms_.en = wpj2_launcher::verify_en_rom(config_.en_rom, nullptr);
    std::error_code ec;
    roms_.patch = fs::is_regular_file(config_.ips_patch, ec);
    roms_.game_jp = wpj2_launcher::find_game_executable(config_, Variant::Jp);
    roms_.game_en = wpj2_launcher::find_game_executable(config_, Variant::En);
}

void Launcher::pick_playable_variant() {
    const Variant other = config_.variant == Variant::Jp ? Variant::En : Variant::Jp;
    if (!roms_.playable(config_.variant) && roms_.playable(other)) {
        config_.variant = other;
    }
}

void Launcher::check_rom(bool quiet) {
    rescan();
    if (!roms_.any_rom()) {
        if (!quiet) {
            flash("Still no ROM in that folder. The file must be the Japanese .z64 ROM "
                  "(or the translated English one).", Tone::Bad);
        }
        return;
    }
    if (rom_page_) {
        rom_page_ = false;
        focus_ = Item::Play;
    }
    pick_playable_variant();
    flash("Found it! Choose your settings and press Play.", Tone::Good);
}

void Launcher::use_dropped_file(const fs::path& path) {
    const std::string name = display_path(path.filename());
    if (wpj2_launcher::verify_jp_rom(path, nullptr)) {
        config_.jp_rom = path;
        rescan();
        pick_playable_variant();
        flash("Japanese ROM loaded: " + name, Tone::Good);
    } else if (wpj2_launcher::verify_en_rom(path, nullptr)) {
        config_.en_rom = path;
        config_.variant = Variant::En;
        rescan();
        pick_playable_variant();
        flash("English ROM loaded: " + name, Tone::Good);
    } else {
        flash(name + " is not a Wonder Project J2 ROM this port knows. Use the Japanese "
              ".z64 ROM (8 MB) or the translated English ROM.", Tone::Bad);
        return;
    }
    if (rom_page_ && roms_.any_rom()) {
        rom_page_ = false;
        focus_ = Item::Play;
    }
}

void Launcher::open_folder() {
    std::string url = "file://";
    const std::string path = narrow(wpj2_launcher::rom_folder().generic_u8string());
    if (path.empty() || path.front() != '/') url += '/';
    for (const char raw : path) {
        const auto c = static_cast<unsigned char>(raw);
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') {
            url += static_cast<char>(c);
        } else {
            char escaped[4];
            std::snprintf(escaped, sizeof(escaped), "%%%02X", c);
            url += escaped;
        }
    }
    if (SDL_OpenURL(url.c_str()) != 0) {
        flash(std::string("Cannot open the folder: ") + SDL_GetError(), Tone::Bad);
    }
}

std::vector<std::string> Launcher::values(Item item) const {
    switch (item) {
        case Item::Language: return {"Japanese", "English"};
        case Item::Display: return {"Window", "Fullscreen"};
        case Item::Scaling: return {"Integer", "Stretch"};
        case Item::Renderer: return renderer_choices();
        case Item::Text: return {"Pixel", "Smooth"};
        case Item::Mouse:
        case Item::Widescreen:
        case Item::DevMenu: return {"Off", "On"};
        default: return {};
    }
}

int Launcher::value_index(Item item) const {
    switch (item) {
        case Item::Language: return config_.variant == Variant::En ? 1 : 0;
        case Item::Display: return config_.fullscreen ? 1 : 0;
        case Item::Scaling: return config_.integer_scaling ? 0 : 1;
        case Item::Renderer: {
            const auto choices = renderer_choices();
            for (size_t i = 0; i < choices.size(); ++i) {
                if (equal_ci(choices[i], config_.graphics_api)) return static_cast<int>(i);
            }
            return -1;
        }
        case Item::Mouse: return config_.mouse_control ? 1 : 0;
        case Item::Widescreen: return config_.widescreen ? 1 : 0;
        case Item::Text: return config_.hd_text ? 1 : 0;
        case Item::DevMenu: return config_.debug_menu ? 1 : 0;
        default: return -1;
    }
}

void Launcher::set_value(Item item, int index) {
    switch (item) {
        case Item::Language: config_.variant = index == 1 ? Variant::En : Variant::Jp; break;
        case Item::Display: config_.fullscreen = index == 1; break;
        case Item::Scaling: config_.integer_scaling = index == 0; break;
        case Item::Renderer: {
            const auto choices = renderer_choices();
            if (index >= 0 && index < static_cast<int>(choices.size())) {
                config_.graphics_api = choices[static_cast<size_t>(index)];
            }
            break;
        }
        case Item::Mouse: config_.mouse_control = index == 1; break;
        case Item::Widescreen: config_.widescreen = index == 1; break;
        case Item::Text: config_.hd_text = index == 1; break;
        case Item::DevMenu: config_.debug_menu = index == 1; break;
        default: break;
    }
}

void Launcher::adjust(Item item, int delta, bool wrap) {
    switch (kind_of(item)) {
        case Kind::Choice: {
            const int count = static_cast<int>(values(item).size());
            if (count == 0) return;
            const int current = value_index(item);
            int index = current < 0 ? 0 : current + delta;
            index = wrap ? (index % count + count) % count : std::clamp(index, 0, count - 1);
            set_value(item, index);
            break;
        }
        case Kind::Slider:
            config_.audio_volume = std::clamp(config_.audio_volume + delta * 5, 0, 100);
            break;
        case Kind::Stepper:
            config_.fast_forward_speed = step_fast_forward(config_.fast_forward_speed, delta);
            break;
        case Kind::Action:
            break;
    }
}

void Launcher::activate(Item item) {
    switch (item) {
        case Item::Play: request_play(); break;
        case Item::Controls: help_ = true; break;
        case Item::Save: save(); break;
        case Item::Quit: running_ = false; break;
        case Item::CheckRom: check_rom(false); break;
        case Item::OpenFolder: open_folder(); break;
        default: adjust(item, 1, true); break;
    }
}

std::string Launcher::variant_problem(Variant variant) const {
    const bool jp = variant == Variant::Jp;
    if (!roms_.game_for(variant)) {
        return std::string("The ") + (jp ? "Japanese" : "English") + " game (" +
               (jp ? "wpj2-jp" : "wpj2-en") + ") is missing next to the launcher.";
    }
    if (roms_.rom_for(variant)) return {};
    if (jp) return "The Japanese ROM is missing. Drop it on this window.";
    if (roms_.jp) return "The translation patch (Wpj2e_v1_z64.ips) is missing.";
    return "The English version is made from the Japanese ROM, which is missing.";
}

void Launcher::request_play() {
    const std::string problem = variant_problem(config_.variant);
    if (!problem.empty()) {
        flash(problem, Tone::Bad);
        return;
    }
    launch_requested_ = true;
}

int Launcher::launch_now() {
    std::string save_error;
    if (!wpj2_launcher::save_config(config_path_, config_, &save_error)) {
        std::cerr << "Cannot save launcher settings: " << save_error << '\n';
    }
    std::string error;
    const auto plan = wpj2_launcher::make_plan(config_, &error);
    if (!error.empty()) {
        flash("Cannot start the game: " + error, Tone::Bad);
        rescan();
        return -1;
    }
    close_window();
    const int code = wpj2_launcher::launch(plan, &error);
    if (!error.empty()) std::cerr << "Cannot start the game: " << error << '\n';
    return code;
}

void Launcher::save() {
    std::string error;
    if (wpj2_launcher::save_config(config_path_, config_, &error)) {
        flash("Settings saved.", Tone::Good);
    } else {
        flash("Cannot save the settings: " + error, Tone::Bad);
    }
}

void Launcher::flash(std::string text, Tone tone) {
    status_ = std::move(text);
    status_tone_ = tone;
    status_until_ = now_ + (tone == Tone::Bad ? 8.0 : 4.0);
}

std::string Launcher::language_status(bool* ok) const {
    const Variant v = config_.variant;
    *ok = false;
    if (!roms_.game_for(v)) return v == Variant::Jp ? "wpj2-jp is missing" : "wpj2-en is missing";
    if (v == Variant::Jp) {
        *ok = roms_.jp;
        return roms_.jp ? "Japanese ROM ready" : "Japanese ROM not found";
    }
    if (roms_.en) {
        *ok = true;
        return "English ROM ready";
    }
    if (roms_.jp && roms_.patch) {
        *ok = true;
        return "Made from your Japanese ROM";
    }
    return roms_.jp ? "Translation patch not found" : "ROM not found";
}

std::string Launcher::description(Item item) const {
    switch (item) {
        case Item::Language: {
            const std::string problem = variant_problem(config_.variant);
            if (!problem.empty()) return problem;
            if (config_.variant == Variant::Jp) {
                return "Play the original Japanese release, from " +
                       display_path(config_.jp_rom.filename()) + ".";
            }
            if (roms_.en) {
                return "Play the English fan translation, from " +
                       display_path(config_.en_rom.filename()) + ".";
            }
            return "Play the English fan translation. Its ROM is made from your Japanese ROM "
                   "the first time you press Play.";
        }
        case Item::Display:
            return "Play in a window or fullscreen. F11 switches while playing.";
        case Item::Scaling:
            return "Integer keeps the 4:3 picture sharp, with borders. Stretch fills the whole "
                   "window. F9 switches while playing.";
        case Item::Renderer:
            return "The graphics API the renderer uses. Auto picks the best one for this computer.";
        case Item::Volume:
            return "Music and sound effects volume.";
        case Item::Mouse:
            return "Guide Bird with the mouse: point and click. Left click = A, right click = B, "
                   "middle = Z, the wheel scrolls the item bar, side buttons = L / R.";
        case Item::FastForward:
            return "How fast the game runs while you hold Tab, or after F6 turns fast forward on. "
                   "F7 changes it while playing.";
        case Item::Widescreen:
            return "Fills a wide window: the 2D scenes show more of the world beside the 4:3 view, "
                   "and 3D scenes fill the width. F10 switches while playing.";
        case Item::Text:
            return "Smooth draws the dialog text with a high-resolution font instead of the original "
                   "pixel font. F4 switches while playing.";
        case Item::DevMenu:
            return "Starts in the game's hidden developer menu (scene, event and sound select) "
                   "and lets R open it in game. Handy for testing. F8 toggles it while playing.";
        case Item::Play: {
            const std::string problem = variant_problem(config_.variant);
            if (!problem.empty()) return problem;
            return std::string("Let's begin! Starts the ") +
                   (config_.variant == Variant::Jp ? "Japanese" : "English") +
                   " version. Your settings are saved too.";
        }
        case Item::Controls:
            return "Show the keyboard, mouse and gamepad controls.";
        case Item::Save:
            return "Save these settings without starting the game.";
        case Item::Quit:
            return "Close the launcher.";
        case Item::CheckRom:
            return "Hello! Before we begin, I need the game ROM. Drop it onto this window, or put "
                   "it in the folder above and choose Check again.";
        case Item::OpenFolder:
            return "Open that folder in your file manager.";
    }
    return {};
}

// ---- Layout ----------------------------------------------------------------

void Launcher::update_view() {
    SDL_GetRendererOutputSize(renderer_, &screen_w_, &screen_h_);
    int window_w = 0;
    int window_h = 0;
    SDL_GetWindowSize(window_, &window_w, &window_h);
    mouse_scale_x_ = window_w > 0 ? static_cast<float>(screen_w_) / static_cast<float>(window_w) : 1.0f;
    mouse_scale_y_ = window_h > 0 ? static_cast<float>(screen_h_) / static_cast<float>(window_h) : 1.0f;
    view_scale_ = std::min(static_cast<float>(screen_w_) / kDesignW,
                           static_cast<float>(screen_h_) / kDesignH);
    view_x_ = std::floor((static_cast<float>(screen_w_) - kDesignW * view_scale_) * 0.5f);
    view_y_ = std::floor((static_cast<float>(screen_h_) - kDesignH * view_scale_) * 0.5f);
}

SDL_FPoint Launcher::to_design(int x, int y) const {
    const float sx = static_cast<float>(x) * mouse_scale_x_;
    const float sy = static_cast<float>(y) * mouse_scale_y_;
    return {(sx - view_x_) / view_scale_, (sy - view_y_) / view_scale_};
}

void Launcher::add_choice(Item item, float col_x, float width, float y, float value_x) {
    Widget w;
    w.item = item;
    w.kind = Kind::Choice;
    w.row = {col_x, y, width, kRowH};
    w.pointer = {col_x + 24, y + kRowH * 0.5f};
    float x = value_x;
    for (const auto& value : values(item)) {
        const float chip_w = painter_->text_width(FontId::Body, value) + 2 * kChipPad;
        w.chips.push_back({x, y + 1, chip_w, kChipH});
        x += chip_w + kChipGap;
    }
    widgets_.push_back(std::move(w));
}

void Launcher::add_slider(Item item, float col_x, float width, float y, float value_x) {
    Widget w;
    w.item = item;
    w.kind = Kind::Slider;
    w.row = {col_x, y, width, kRowH};
    w.pointer = {col_x + 24, y + kRowH * 0.5f};
    w.minus = {value_x, y + 1, 20, kChipH};
    w.track = {value_x + 26, y + 9, 108, 10};
    w.plus = {value_x + 140, y + 1, 20, kChipH};
    widgets_.push_back(std::move(w));
}

void Launcher::add_stepper(Item item, float col_x, float width, float y, float value_x) {
    Widget w;
    w.item = item;
    w.kind = Kind::Stepper;
    w.row = {col_x, y, width, kRowH};
    w.pointer = {col_x + 24, y + kRowH * 0.5f};
    w.minus = {value_x, y + 1, 20, kChipH};
    w.plus = {value_x + 64, y + 1, 20, kChipH};
    widgets_.push_back(std::move(w));
}

void Launcher::add_action(Item item, SDL_FRect row, float text_x, bool enabled) {
    Widget w;
    w.item = item;
    w.kind = Kind::Action;
    w.row = row;
    w.text_x = text_x;
    w.pointer = {text_x - 9, row.y + (item == Item::Play ? 26.0f : kRowH * 0.5f)};
    w.enabled = enabled;
    widgets_.push_back(std::move(w));
}

void Launcher::build_layout() {
    widgets_.clear();
    if (rom_page_) {
        add_action(Item::CheckRom, {kLeftX, 388, 300, kRowH}, kLeftX + 33, true);
        add_action(Item::OpenFolder, {kLeftX, 418, 300, kRowH}, kLeftX + 33, true);
    } else {
        add_choice(Item::Language, kLeftX, kLeftWidth, 164, kLeftX + 28);
        add_choice(Item::Display, kLeftX, kLeftWidth, 250, kLeftValueX);
        add_choice(Item::Scaling, kLeftX, kLeftWidth, 280, kLeftValueX);
        add_choice(Item::Renderer, kLeftX, kLeftWidth, 310, kLeftValueX);
        add_slider(Item::Volume, kLeftX, kLeftWidth, 374, kLeftValueX);
        add_choice(Item::Mouse, kRightX, kRightWidth, 164, kRightValueX);
        add_stepper(Item::FastForward, kRightX, kRightWidth, 194, kRightValueX);
        add_choice(Item::Widescreen, kRightX, kRightWidth, 258, kRightValueX);
        add_choice(Item::Text, kRightX, kRightWidth, 288, kRightValueX);
        add_choice(Item::DevMenu, kRightX, kRightWidth, 352, kRightValueX);
    }
    const float row_x = kSignPaper.x + 4;
    const float row_w = kSignPaper.w - 8;
    add_action(Item::Play, {row_x, 130, row_w, 72}, kSignTextX, roms_.playable(config_.variant));
    float y = 206;
    add_action(Item::Controls, {row_x, y, row_w, kRowH}, kSignTextX, true);
    if (!rom_page_) {
        y += 30;
        add_action(Item::Save, {row_x, y, row_w, kRowH}, kSignTextX, true);
    }
    y += 30;
    add_action(Item::Quit, {row_x, y, row_w, kRowH}, kSignTextX, true);

    if (widget(focus_) == nullptr) focus_ = rom_page_ ? Item::CheckRom : Item::Play;
}

const Widget* Launcher::widget(Item item) const {
    for (const auto& w : widgets_) {
        if (w.item == item) return &w;
    }
    return nullptr;
}

const Widget* Launcher::widget_at(SDL_FPoint p) const {
    for (const auto& w : widgets_) {
        if (contains(w.row, p)) return &w;
    }
    return nullptr;
}

bool Launcher::clickable_at(SDL_FPoint p) const {
    if (help_) return contains(kHelpClose, p);
    const Widget* w = widget_at(p);
    if (w == nullptr) return false;
    switch (w->kind) {
        case Kind::Choice:
            return std::any_of(w->chips.begin(), w->chips.end(),
                               [&](const SDL_FRect& chip) { return contains(chip, p); });
        case Kind::Slider: {
            const SDL_FRect track{w->track.x - 6, w->row.y, w->track.w + 12, w->row.h};
            return contains(w->minus, p) || contains(w->plus, p) || contains(track, p);
        }
        case Kind::Stepper:
            return contains(w->minus, p) || contains(w->plus, p);
        case Kind::Action:
            return true;
    }
    return false;
}

void Launcher::move_focus(int delta) {
    if (widgets_.empty()) return;
    int index = 0;
    for (size_t i = 0; i < widgets_.size(); ++i) {
        if (widgets_[i].item == focus_) index = static_cast<int>(i);
    }
    const int count = static_cast<int>(widgets_.size());
    index = ((index + delta) % count + count) % count;
    focus_ = widgets_[static_cast<size_t>(index)].item;
}

// ---- Input -----------------------------------------------------------------

void Launcher::handle(const SDL_Event& event) {
    switch (event.type) {
        case SDL_QUIT:
            running_ = false;
            break;
        case SDL_KEYDOWN:
            on_key(event.key);
            break;
        case SDL_MOUSEMOTION:
            on_mouse_move(to_design(event.motion.x, event.motion.y));
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (event.button.button == SDL_BUTTON_LEFT) {
                on_mouse_down(to_design(event.button.x, event.button.y));
            } else if (event.button.button == SDL_BUTTON_RIGHT && help_) {
                help_ = false;
            }
            break;
        case SDL_MOUSEBUTTONUP:
            if (event.button.button == SDL_BUTTON_LEFT) dragging_volume_ = false;
            break;
        case SDL_MOUSEWHEEL: {
            if (help_) break;
            int dy = event.wheel.y;
            if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) dy = -dy;
            const Widget* w = widget_at(mouse_);
            if (dy != 0 && w != nullptr && (w->kind == Kind::Slider || w->kind == Kind::Stepper)) {
                focus_ = w->item;
                adjust(w->item, dy > 0 ? 1 : -1, false);
            }
            break;
        }
        case SDL_DROPFILE:
            if (event.drop.file != nullptr) {
                use_dropped_file(path_from_utf8(event.drop.file));
                SDL_free(event.drop.file);
            }
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED && rom_page_) {
                // The user may have just copied the ROM in a file manager.
                check_rom(true);
            } else if (event.window.event == SDL_WINDOWEVENT_LEAVE) {
                mouse_ = {-1000.0f, -1000.0f};
            }
            break;
        case SDL_CONTROLLERDEVICEADDED:
            if (SDL_IsGameController(event.cdevice.which)) {
                if (SDL_GameController* pad = SDL_GameControllerOpen(event.cdevice.which)) {
                    pads_.push_back(pad);
                }
            }
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            for (auto it = pads_.begin(); it != pads_.end(); ++it) {
                SDL_Joystick* stick = SDL_GameControllerGetJoystick(*it);
                if (stick != nullptr && SDL_JoystickInstanceID(stick) == event.cdevice.which) {
                    SDL_GameControllerClose(*it);
                    pads_.erase(it);
                    break;
                }
            }
            break;
        case SDL_CONTROLLERBUTTONDOWN:
            on_pad_button(event.cbutton.button);
            break;
        case SDL_CONTROLLERAXISMOTION:
            on_pad_axis(event.caxis);
            break;
        default:
            break;
    }
}

void Launcher::on_key(const SDL_KeyboardEvent& key) {
    const SDL_Keycode sym = key.keysym.sym;
    if (help_) {
        if (!key.repeat && (sym == SDLK_ESCAPE || sym == SDLK_RETURN || sym == SDLK_KP_ENTER ||
                            sym == SDLK_SPACE || sym == SDLK_F1 || sym == SDLK_h ||
                            sym == SDLK_BACKSPACE)) {
            help_ = false;
        }
        return;
    }
    switch (sym) {
        case SDLK_ESCAPE:
            if (!key.repeat) running_ = false;
            break;
        case SDLK_UP: move_focus(-1); break;
        case SDLK_DOWN: move_focus(1); break;
        case SDLK_TAB: move_focus((key.keysym.mod & KMOD_SHIFT) != 0 ? -1 : 1); break;
        case SDLK_LEFT: adjust(focus_, -1, false); break;
        case SDLK_RIGHT: adjust(focus_, 1, false); break;
        case SDLK_SPACE:
            if (!key.repeat) activate(focus_);
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (key.repeat) break;
            if (kind_of(focus_) == Kind::Action) {
                activate(focus_);
            } else {
                request_play();
            }
            break;
        case SDLK_s:
            if (!key.repeat && !rom_page_) save();
            break;
        case SDLK_F1:
        case SDLK_h:
            if (!key.repeat) help_ = true;
            break;
        case SDLK_F5:
            if (!key.repeat) check_rom(false);
            break;
        default:
            break;
    }
}

void Launcher::on_pad_button(Uint8 button) {
    if (help_) {
        if (button == SDL_CONTROLLER_BUTTON_A || button == SDL_CONTROLLER_BUTTON_B ||
            button == SDL_CONTROLLER_BUTTON_START || button == SDL_CONTROLLER_BUTTON_BACK) {
            help_ = false;
        }
        return;
    }
    switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: move_focus(-1); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: move_focus(1); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: adjust(focus_, -1, false); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: adjust(focus_, 1, false); break;
        case SDL_CONTROLLER_BUTTON_A: activate(focus_); break;
        case SDL_CONTROLLER_BUTTON_START: request_play(); break;
        case SDL_CONTROLLER_BUTTON_BACK: help_ = true; break;
        default: break;
    }
}

void Launcher::on_pad_axis(const SDL_ControllerAxisEvent& axis) {
    // Treat the left stick like a D-pad, with some hysteresis.
    const auto direction = [](int value, int previous) {
        if (value > 20000) return 1;
        if (value < -20000) return -1;
        if (std::abs(value) < 12000) return 0;
        return previous;
    };
    if (axis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
        const int next = direction(axis.value, stick_y_);
        if (next != stick_y_ && next != 0 && !help_) move_focus(next);
        stick_y_ = next;
    } else if (axis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
        const int next = direction(axis.value, stick_x_);
        if (next != stick_x_ && next != 0 && !help_) adjust(focus_, next, false);
        stick_x_ = next;
    }
}

void Launcher::on_mouse_move(SDL_FPoint p) {
    mouse_ = p;
    if (dragging_volume_) {
        set_volume_from(p.x);
        return;
    }
    if (!help_) {
        if (const Widget* w = widget_at(p)) focus_ = w->item;
    }
    const bool hand = clickable_at(p);
    if (hand != showing_hand_cursor_) {
        showing_hand_cursor_ = hand;
        SDL_Cursor* cursor = hand ? hand_cursor_ : arrow_cursor_;
        if (cursor != nullptr) SDL_SetCursor(cursor);
    }
}

void Launcher::on_mouse_down(SDL_FPoint p) {
    mouse_ = p;
    if (help_) {
        if (contains(kHelpClose, p) || !contains(kHelpPaper, p)) help_ = false;
        return;
    }
    const Widget* w = widget_at(p);
    if (w == nullptr) return;
    focus_ = w->item;
    switch (w->kind) {
        case Kind::Choice:
            for (size_t i = 0; i < w->chips.size(); ++i) {
                if (contains(w->chips[i], p)) set_value(w->item, static_cast<int>(i));
            }
            break;
        case Kind::Slider:
            if (contains(w->minus, p)) {
                adjust(w->item, -1, false);
            } else if (contains(w->plus, p)) {
                adjust(w->item, 1, false);
            } else if (p.x >= w->track.x - 6 && p.x <= w->track.x + w->track.w + 6) {
                dragging_volume_ = true;
                set_volume_from(p.x);
            }
            break;
        case Kind::Stepper:
            if (contains(w->minus, p)) adjust(w->item, -1, false);
            if (contains(w->plus, p)) adjust(w->item, 1, false);
            break;
        case Kind::Action:
            activate(w->item);
            break;
    }
}

void Launcher::set_volume_from(float x) {
    const Widget* w = widget(Item::Volume);
    if (w == nullptr) return;
    const float t = std::clamp((x - w->track.x) / w->track.w, 0.0f, 1.0f);
    config_.audio_volume = std::clamp(static_cast<int>(std::lround(t * 20.0f)) * 5, 0, 100);
}

// ---- Scripted input --------------------------------------------------------
// A developer tool for checking the UI without a person at the mouse, like the
// game's WPJ2_SCRIPT. WPJ2_LAUNCHER_SCRIPT names a file of commands, one per
// frame, in 960x600 design coordinates:
//   move X Y | click X Y | rclick X Y | down X Y | up X Y | wheel N
//   key NAME (an SDL key name such as Down or F1) | drop PATH | wait MS

void Launcher::load_script() {
    const char* path = std::getenv("WPJ2_LAUNCHER_SCRIPT");
    if (path == nullptr || *path == '\0') return;
    std::ifstream file(path_from_utf8(path));
    if (!file) {
        std::cerr << "Cannot read WPJ2_LAUNCHER_SCRIPT " << path << '\n';
        return;
    }
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] != '#') script_.push_back(line);
    }
}

void Launcher::pump_script() {
    if (script_next_ >= script_.size() || now_ < script_resume_) return;
    const std::string line = script_[script_next_++];
    const size_t space = line.find(' ');
    const std::string command = line.substr(0, space);
    const std::string rest = space == std::string::npos ? std::string() : line.substr(space + 1);
    float x = 0.0f;
    float y = 0.0f;
    std::sscanf(rest.c_str(), "%f %f", &x, &y);
    // Design coordinates to window coordinates, as SDL would report them.
    const int wx = static_cast<int>(std::lround((x * view_scale_ + view_x_) / mouse_scale_x_));
    const int wy = static_cast<int>(std::lround((y * view_scale_ + view_y_) / mouse_scale_y_));
    const Uint32 window_id = SDL_GetWindowID(window_);

    const auto button = [&](Uint32 type, Uint8 which) {
        SDL_Event event{};
        event.type = type;
        event.button.windowID = window_id;
        event.button.button = which;
        event.button.state = type == SDL_MOUSEBUTTONDOWN ? SDL_PRESSED : SDL_RELEASED;
        event.button.clicks = 1;
        event.button.x = wx;
        event.button.y = wy;
        SDL_PushEvent(&event);
    };
    if (command == "move" || command == "click" || command == "rclick" ||
        command == "down" || command == "up") {
        SDL_Event event{};
        event.type = SDL_MOUSEMOTION;
        event.motion.windowID = window_id;
        event.motion.x = wx;
        event.motion.y = wy;
        SDL_PushEvent(&event);
        const Uint8 which = command == "rclick" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
        if (command != "move" && command != "up") button(SDL_MOUSEBUTTONDOWN, which);
        if (command == "click" || command == "rclick" || command == "up") button(SDL_MOUSEBUTTONUP, which);
    } else if (command == "wheel") {
        SDL_Event event{};
        event.type = SDL_MOUSEWHEEL;
        event.wheel.windowID = window_id;
        event.wheel.y = static_cast<Sint32>(std::lround(x));
        event.wheel.preciseY = x;
        event.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
        SDL_PushEvent(&event);
    } else if (command == "key") {
        SDL_Event event{};
        event.type = SDL_KEYDOWN;
        event.key.windowID = window_id;
        event.key.state = SDL_PRESSED;
        event.key.keysym.sym = SDL_GetKeyFromName(rest.c_str());
        event.key.keysym.scancode = SDL_GetScancodeFromKey(event.key.keysym.sym);
        SDL_PushEvent(&event);
        event.type = SDL_KEYUP;
        event.key.state = SDL_RELEASED;
        SDL_PushEvent(&event);
    } else if (command == "drop") {
        // Handled directly: a pushed SDL_DROPFILE does not survive sdl2-compat.
        use_dropped_file(path_from_utf8(rest.c_str()));
    } else if (command == "wait") {
        script_resume_ = now_ + static_cast<double>(x) / 1000.0;
    } else {
        std::cerr << "WPJ2_LAUNCHER_SCRIPT: unknown command: " << line << '\n';
    }
}

// ---- Drawing ---------------------------------------------------------------

void Launcher::draw_backdrop() {
    Painter& p = *painter_;
    const float w = static_cast<float>(screen_w_);
    const float h = static_cast<float>(screen_h_);
    const float s = view_scale_;
    const float t = static_cast<float>(now_);
    const float horizon = h * 0.62f;

    p.gradient(0, 0, w, horizon, pal::sky_top, pal::sky_low);
    p.gradient(0, horizon, w, h - horizon, pal::sea_top, pal::sea_low);

    const float sun_x = w * 0.92f;
    const float sun_y = h * 0.1f;
    p.circle(sun_x, sun_y, 70 * s, alpha(pal::white, 40));
    p.circle(sun_x, sun_y, 48 * s, alpha(pal::sun, 110));
    p.circle(sun_x, sun_y, 32 * s, pal::sun);

    for (uint32_t i = 0; i < 6; ++i) {
        const float span = w + 300 * s;
        const float speed = (5.0f + noise(i * 3 + 1) * 9.0f) * s;
        const float x = std::fmod(noise(i * 3) * span + t * speed, span) - 150 * s;
        const float y = h * (0.07f + noise(i * 3 + 2) * 0.4f);
        draw_cloud(p, x, y, s * (0.7f + noise(i * 5 + 7) * 0.6f));
    }

    for (uint32_t i = 0; i < 26; ++i) {
        const float x = noise(100 + i) * w;
        const float y = horizon + 3 * s + noise(200 + i) * h * 0.09f;
        const float glint = 0.5f + 0.5f * std::sin(t * 1.7f + static_cast<float>(i) * 2.1f);
        p.rect(x, y, (8.0f + noise(300 + i) * 14.0f) * s, 1.5f * s,
               alpha(pal::white, static_cast<int>(glint * 150.0f)));
    }

    std::vector<SDL_FPoint> ridge;
    const auto hills = [&](float base, float amplitude, float frequency, float phase, SDL_Color c) {
        ridge.clear();
        for (float x = 0; x <= w + 8; x += 8) {
            const float u = x / s;
            const float y = base + (std::sin(u * frequency + phase) * amplitude +
                                    std::sin(u * frequency * 2.7f + phase * 1.9f) * amplitude * 0.35f) * s;
            ridge.push_back({x, y});
        }
        p.band(ridge, h, c);
    };
    hills(h * 0.69f, 16, 0.006f, 1.3f, pal::hill);

    for (int i = -1; i * 34 * s < w + 40 * s; ++i) {
        const uint32_t k = static_cast<uint32_t>(i + 1000);
        const float x = static_cast<float>(i) * 34 * s + noise(k + 3) * 10 * s;
        const float y = h * 0.79f + noise(k + 7) * 14 * s;
        p.circle(x, y, (26.0f + noise(k) * 18.0f) * s, pal::forest);
    }
    p.rect(0, h * 0.79f, w, h * 0.21f, pal::forest);
    hills(h * 0.9f, 10, 0.011f, 4.0f, pal::meadow);
}

void Launcher::draw_title() {
    Painter& p = *painter_;
    draw_board(p, kTitlePlank, 5);
    const char* title = "WONDER PROJECT J2";
    const float tx = std::round(kTitlePlank.x + (kTitlePlank.w - p.text_width(FontId::Title, title)) * 0.5f);
    const float ty = kTitlePlank.y + 9;
    p.text(FontId::Title, tx + 1, ty + 4, title, alpha(pal::black, 110));
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            const int d2 = dx * dx + dy * dy;
            if (d2 >= 1 && d2 <= 5) {
                p.text(FontId::Title, tx + static_cast<float>(dx), ty + static_cast<float>(dy), title, pal::wood_edge);
            }
        }
    }
    p.text(FontId::Title, tx, ty, title, pal::carved);

    const char* subtitle = "Koruro no Mori no Jozet  -  native PC port";
    const float sx = std::round(kTitlePlank.x + (kTitlePlank.w - p.text_width(FontId::Caption, subtitle)) * 0.5f);
    const float sy = kTitlePlank.y + 62;
    p.text(FontId::Caption, sx + 1, sy + 1, subtitle, alpha(pal::wood_edge, 230));
    p.text(FontId::Caption, sx, sy, subtitle, pal::carved);
}

void Launcher::draw_widget(const Widget& w) {
    Painter& p = *painter_;
    const char* label = label_of(w.item);
    if (*label != '\0') p.text(FontId::Body, w.row.x + 28, w.row.y + 3, label, pal::ink);

    switch (w.kind) {
        case Kind::Choice: {
            const auto names = values(w.item);
            const int selected = value_index(w.item);
            for (size_t i = 0; i < w.chips.size() && i < names.size(); ++i) {
                const SDL_FRect& chip = w.chips[i];
                if (static_cast<int>(i) == selected) {
                    p.round_rect(chip.x, chip.y, chip.w, chip.h, 3, pal::choice);
                } else if (!help_ && contains(chip, mouse_)) {
                    p.round_rect(chip.x, chip.y, chip.w, chip.h, 3, alpha(pal::choice, 90));
                }
                p.text(FontId::Body, chip.x + kChipPad, chip.y + 2, names[i], pal::ink);
            }
            break;
        }
        case Kind::Slider: {
            const int volume = config_.audio_volume;
            const float t = static_cast<float>(volume) / 100.0f;
            const SDL_FRect& track = w.track;
            draw_arrow(p, w.minus.x + w.minus.w * 0.5f, w.minus.y + w.minus.h * 0.5f, -1,
                       volume > 0 ? pal::ink : pal::ink_off);
            p.round_rect(track.x, track.y, track.w, track.h, 5, pal::paper_edge);
            p.round_rect(track.x + 1, track.y + 1, track.w - 2, track.h - 2, 4, pal::groove);
            if (volume > 0) {
                p.round_rect(track.x + 1, track.y + 1, std::max(8.0f, (track.w - 2) * t), track.h - 2,
                             4, pal::choice);
            }
            const float knob_x = track.x + track.w * t;
            const float knob_y = track.y + track.h * 0.5f;
            p.circle(knob_x + 0.5f, knob_y + 1.5f, 8.5f, alpha(pal::black, 60));
            p.circle(knob_x, knob_y, 8.5f, pal::wood_edge);
            p.circle(knob_x, knob_y, 7.0f, pal::wood_light);
            p.circle(knob_x - 2.0f, knob_y - 2.0f, 2.4f, alpha(pal::white, 170));
            draw_arrow(p, w.plus.x + w.plus.w * 0.5f, w.plus.y + w.plus.h * 0.5f, 1,
                       volume < 100 ? pal::ink : pal::ink_off);
            const std::string value = std::to_string(volume) + "%";
            p.text(FontId::Body, w.plus.x + w.plus.w + 44 - p.text_width(FontId::Body, value),
                   w.row.y + 3, value, pal::ink);
            break;
        }
        case Kind::Stepper: {
            const int speed = config_.fast_forward_speed;
            draw_arrow(p, w.minus.x + w.minus.w * 0.5f, w.minus.y + w.minus.h * 0.5f, -1,
                       step_fast_forward(speed, -1) != speed ? pal::ink : pal::ink_off);
            draw_arrow(p, w.plus.x + w.plus.w * 0.5f, w.plus.y + w.plus.h * 0.5f, 1,
                       step_fast_forward(speed, 1) != speed ? pal::ink : pal::ink_off);
            const std::string value = std::to_string(speed) + "x";
            const float left = w.minus.x + w.minus.w;
            const float box_w = w.plus.x - left;
            p.round_rect(left + 4, w.row.y + 1, box_w - 8, kChipH, 3, pal::choice);
            p.text(FontId::Body, std::round(left + (box_w - p.text_width(FontId::Body, value)) * 0.5f),
                   w.row.y + 3, value, pal::ink);
            break;
        }
        case Kind::Action:
            draw_action(w);
            break;
    }
}

void Launcher::draw_action(const Widget& w) {
    Painter& p = *painter_;
    const bool focused = w.item == focus_ && !help_;
    const float x = w.text_x;
    if (w.item == Item::Play) {
        const float width = p.text_width(FontId::Title, "Play");
        if (focused && w.enabled) {
            p.round_rect(x - 6, w.row.y + 6, width + 12, 40, 4, alpha(pal::choice, 150));
        }
        p.text(FontId::Title, x, w.row.y + 3, "Play", w.enabled ? pal::play : pal::ink_off);
        const bool jp = config_.variant == Variant::Jp;
        std::string caption = jp ? "Japanese version" : "English version";
        if (!w.enabled) {
            caption = roms_.game_for(config_.variant) ? "ROM needed" : (jp ? "wpj2-jp missing" : "wpj2-en missing");
            draw_cross(p, x + 5, w.row.y + 58, pal::bad);
            p.text(FontId::Caption, x + 16, w.row.y + 50, caption, pal::bad);
        } else {
            p.text(FontId::Caption, x, w.row.y + 50, caption, pal::ink_soft);
        }
        return;
    }
    const char* label = label_of(w.item);
    if (focused) {
        p.round_rect(x - 5, w.row.y + 2, p.text_width(FontId::Body, label) + 10, 24, 3,
                     alpha(pal::choice, 150));
    }
    p.text(FontId::Body, x, w.row.y + 3, label, w.enabled ? pal::ink : pal::ink_off);
}

void Launcher::draw_settings() {
    Painter& p = *painter_;
    draw_heading(p, kLeftX, 136, "Language");
    bool ok = false;
    const std::string status = language_status(&ok);
    if (ok) {
        draw_check(p, kLeftX + 34, 205, pal::good);
    } else {
        draw_cross(p, kLeftX + 34, 205, pal::bad);
    }
    p.text(FontId::Caption, kLeftX + 46, 197, status, ok ? pal::ink_soft : pal::bad);

    draw_heading(p, kLeftX, 222, "Screen");
    draw_heading(p, kLeftX, 346, "Sound");
    p.text(FontId::Caption, kLeftX + 28, 412, "Up / Down: choose    Left / Right: change", pal::ink_soft);
    p.text(FontId::Caption, kLeftX + 28, 430, "Enter: play    F1: all controls", pal::ink_soft);

    draw_heading(p, kRightX, 136, "Gameplay");
    draw_heading(p, kRightX, 230, "Picture");
    draw_heading(p, kRightX, 324, "Developer");
    p.text(FontId::Caption, kRightX + 28, 392, "While playing: Tab fast forward,", pal::ink_soft);
    p.text(FontId::Caption, kRightX + 28, 410, "F4 text, F10 widescreen, F11 fullscreen", pal::ink_soft);

    for (const Widget& w : widgets_) {
        if (w.kind != Kind::Action) draw_widget(w);
    }
}

void Launcher::draw_rom_page() {
    Painter& p = *painter_;
    draw_heading(p, kLeftX, 136, "Your game ROM");
    float y = 166;
    for (const auto& line : p.wrap(FontId::Body,
                                   "Wonder Project J2 needs your own copy of the Japanese ROM (the "
                                   "translated English ROM works too). Put the .z64 file in this folder:",
                                   548)) {
        p.text(FontId::Body, kLeftX + 28, y, line, pal::ink);
        y += 24;
    }
    y += 6;
    p.round_rect(kLeftX + 28, y, 548, 26, 4, alpha(pal::paper_edge, 120));
    p.text(FontId::Caption, kLeftX + 36, y + 5,
           p.fit(FontId::Caption, display_path(wpj2_launcher::rom_folder()), 532), pal::ink);

    // Dashed drop target.
    const SDL_FRect zone{kLeftX + 28, 290, 548, 84};
    const SDL_Color dash = alpha(pal::ink_soft, 190);
    for (float x = zone.x; x < zone.x + zone.w; x += 14) {
        const float len = std::min(8.0f, zone.x + zone.w - x);
        p.rect(x, zone.y, len, 2, dash);
        p.rect(x, zone.y + zone.h - 2, len, 2, dash);
    }
    for (float yy = zone.y; yy < zone.y + zone.h; yy += 14) {
        const float len = std::min(8.0f, zone.y + zone.h - yy);
        p.rect(zone.x, yy, 2, len, dash);
        p.rect(zone.x + zone.w - 2, yy, 2, len, dash);
    }
    const float bob = std::sin(static_cast<float>(now_) * 3.0f) * 3.0f;
    const float ax = zone.x + 44;
    const float ay = zone.y + 36 + bob;
    p.rect(ax - 4, ay - 18, 8, 16, pal::choice);
    p.polygon({{ax - 12, ay - 3}, {ax + 12, ay - 3}, {ax, ay + 12}}, pal::choice);
    p.rect(ax - 16, zone.y + 66, 32, 3, pal::ink_soft);
    p.text(FontId::Body, zone.x + 84, zone.y + 18, "...or drop the ROM file onto this window.", pal::ink);
    p.text(FontId::Caption, zone.x + 84, zone.y + 46,
           "Japanese ROM: 8 MB .z64 (big-endian). The English ROM is made from it.", pal::ink_soft);

    for (const Widget& w : widgets_) {
        if (w.item == Item::CheckRom || w.item == Item::OpenFolder) draw_action(w);
    }
}

void Launcher::draw_sign() {
    for (const Widget& w : widgets_) {
        if (w.item == Item::Play || w.item == Item::Controls || w.item == Item::Save ||
            w.item == Item::Quit) {
            draw_action(w);
        }
    }
}

// A little songbird perched on a log beside the boards. It keeps an eye on
// the menu hand.
void Launcher::draw_bird() {
    Painter& p = *painter_;
    const float t = static_cast<float>(now_);

    const SDL_FRect log{706, 422, 220, 26};
    p.round_rect(log.x + 3, log.y + 5, log.w, log.h, 13, alpha(pal::black, 60));
    p.round_rect(log.x, log.y, log.w, log.h, 13, pal::bark_dark);
    p.round_rect(log.x + 1.5f, log.y + 1.5f, log.w - 3, log.h - 3, 11.5f, pal::bark);
    for (uint32_t i = 0; i < 8; ++i) {
        const float x = log.x + 26 + noise(900 + i) * (log.w - 60);
        const float y = log.y + 6 + noise(910 + i) * (log.h - 12);
        p.rect(x, y, 18 + noise(920 + i) * 40, 1.5f, alpha(pal::bark_dark, 200));
    }
    p.ellipse(log.x + 12, log.y + 13, 9, 12, pal::bark_dark);
    p.ellipse(log.x + 12, log.y + 13, 7.5f, 10.5f, pal::heartwood);
    p.ellipse(log.x + 12, log.y + 13, 4.5f, 6.5f, mix(pal::heartwood, pal::bark, 0.35f));
    p.ellipse(log.x + 12, log.y + 13, 1.8f, 2.6f, pal::bark);

    const float bob = std::sin(t * 2.2f) * 1.3f;
    const float cx = 818;
    const float cy = 392 + bob;
    const float flap_phase = std::fmod(t, 5.0f);
    const float flap = flap_phase < 0.6f ? std::fabs(std::sin(flap_phase * kPi * 3.3f)) : 0.0f;

    // Legs reach the log whatever the bob.
    p.line(cx - 7, cy + 18, cx - 9, log.y + 1, 2.4f, pal::beak);
    p.line(cx + 5, cy + 18, cx + 5, log.y + 1, 2.4f, pal::beak);
    p.line(cx - 15, log.y + 1, cx - 4, log.y + 1, 2.2f, pal::beak);
    p.line(cx, log.y + 1, cx + 10, log.y + 1, 2.2f, pal::beak);

    p.polygon({{cx + 18, cy - 4}, {cx + 46, cy - 18}, {cx + 48, cy - 6}, {cx + 20, cy + 8}}, pal::bird_line);
    p.polygon({{cx + 19, cy - 3}, {cx + 44, cy - 15}, {cx + 45, cy - 7}, {cx + 20, cy + 6}}, pal::bird_dark);
    p.ellipse(cx, cy, 27.5f, 23.5f, pal::bird_line);
    p.ellipse(cx, cy, 26, 22, pal::bird);
    p.ellipse(cx - 6, cy + 7, 16, 13, pal::belly);
    const float wing_ry = 10.0f - flap * 5.0f;
    p.ellipse(cx + 7, cy - 1 - flap * 4.0f, 16.5f, wing_ry + 1.5f, pal::bird_line);
    p.ellipse(cx + 7, cy - 1 - flap * 4.0f, 15, wing_ry, pal::bird_dark);

    const float hx = cx - 14;
    const float hy = cy - 25;
    p.circle(hx, hy, 16.5f, pal::bird_line);
    p.circle(hx, hy, 15, pal::bird);
    p.polygon({{hx - 13, hy - 2}, {hx - 27, hy + 3}, {hx - 13, hy + 8}}, pal::bird_line);
    p.polygon({{hx - 13, hy - 0.5f}, {hx - 24.5f, hy + 3}, {hx - 13, hy + 6.5f}}, pal::beak);
    p.ellipse(hx - 7, hy + 7, 3.6f, 2.3f, pal::cheek);

    const float ex = hx - 4;
    const float ey = hy - 3;
    const bool blink = std::fmod(t, 3.7f) < 0.13f;
    if (blink) {
        p.line(ex - 5, ey + 1, ex + 5, ey + 1, 2.0f, pal::bird_line);
    } else {
        p.circle(ex, ey, 6, pal::white);
        float lx = hand_pos_.x - ex;
        float ly = hand_pos_.y - ey;
        const float length = std::sqrt(lx * lx + ly * ly);
        if (length > 1.0f) {
            lx = lx / length * 2.0f;
            ly = ly / length * 2.0f;
        } else {
            lx = -2.0f;
            ly = 0.0f;
        }
        p.circle(ex + lx, ey + ly, 3.3f, pal::bird_line);
        p.circle(ex + lx - 1.0f, ey + ly - 1.2f, 1.1f, pal::white);
    }
}

void Launcher::draw_pointer(float dt) {
    const Widget* w = widget(focus_);
    if (w == nullptr || help_) return;
    if (!hand_placed_) {
        hand_pos_ = w->pointer;
        hand_placed_ = true;
    }
    const float k = 1.0f - std::exp(-dt * 16.0f);
    hand_pos_.x += (w->pointer.x - hand_pos_.x) * k;
    hand_pos_.y += (w->pointer.y - hand_pos_.y) * k;
    const float nudge = std::sin(static_cast<float>(now_) * 5.0f) * 2.0f - 2.0f;
    draw_hand(*painter_, hand_pos_.x + nudge, hand_pos_.y);
}

void Launcher::draw_message(float dt) {
    Painter& p = *painter_;
    draw_message_box(p, renderer_, kMessageBox);

    std::string text;
    Tone tone = Tone::Info;
    bool instant = false;
    if (launch_requested_) {
        text = "Starting Wonder Project J2...";
        instant = true;
    } else if (now_ < status_until_) {
        text = status_;
        tone = status_tone_;
    } else if (help_) {
        text = "Here is how to play. Press Esc, or click anywhere, to go back.";
    } else {
        text = description(focus_);
    }
    if (text != typed_source_) {
        typed_source_ = text;
        typed_ = instant ? 1e9f : 0.0f;
    }
    typed_ += dt * 150.0f;

    float x = kMessageBox.x + 26;
    const float y0 = kMessageBox.y + 16;
    if (tone != Tone::Info) {
        const SDL_Color c = tone == Tone::Good ? pal::good : pal::bad;
        p.circle(x + 9, y0 + 12, 10, pal::white);
        if (tone == Tone::Good) {
            draw_check(p, x + 9, y0 + 12, c);
        } else {
            draw_cross(p, x + 9, y0 + 12, c);
        }
        x += 30;
    }
    size_t budget = static_cast<size_t>(std::min(typed_, 1e6f));
    float y = y0;
    for (const auto& line : p.wrap(FontId::Body, text, kMessageBox.x + kMessageBox.w - 26 - x)) {
        if (budget == 0) break;
        const std::string shown = line.substr(0, std::min(budget, line.size()));
        budget -= shown.size();
        p.text(FontId::Body, x + 1, y + 1, shown, alpha(pal::black, 150));
        p.text(FontId::Body, x, y, shown, pal::white);
        y += 24;
    }
}

void Launcher::draw_help() {
    Painter& p = *painter_;
    p.set_view(1.0f, 0.0f, 0.0f);
    p.rect(0, 0, static_cast<float>(screen_w_), static_cast<float>(screen_h_), alpha(pal::black, 140));
    p.set_view(view_scale_, view_x_, view_y_);
    draw_board(p, kHelpBoard, 61);
    draw_paper(p, kHelpPaper, 67);

    draw_heading(p, kHelpPaper.x + 18, kHelpPaper.y + 18, "Controls");
    const bool close_hover = contains(kHelpClose, mouse_);
    const float ccx = kHelpClose.x + kHelpClose.w * 0.5f;
    const float ccy = kHelpClose.y + kHelpClose.h * 0.5f;
    p.circle(ccx, ccy, 13, close_hover ? pal::choice : alpha(pal::paper_edge, 160));
    draw_cross(p, ccx, ccy, pal::ink);

    struct Binding { const char* input; const char* action; };
    struct Column { const char* title; std::vector<Binding> rows; };
    const Column columns[] = {
        {"Keyboard", {{"Enter / Space", "A"}, {"Shift / Z", "B"}, {"X", "Z"},
                      {"C / Backspace", "Start"}, {"Arrows / WASD", "D-pad"},
                      {"Q / E", "L / R"}, {"I J K L", "C buttons"}}},
        {"Mouse", {{"Move", "Bird / hand"}, {"Left click", "A"}, {"Right click", "B"},
                   {"Middle click", "Z"}, {"Wheel", "C-left / C-right"},
                   {"Side buttons", "L / R"}}},
        {"Gamepad", {{"A", "A"}, {"B / Y", "B"}, {"X", "Z"}, {"Start / Back", "Start"},
                     {"LB / RB", "L / R"}, {"D-pad", "D-pad"}, {"Left stick", "Analog stick"}}},
    };
    float x = kHelpPaper.x + 26;
    for (const Column& column : columns) {
        float y = kHelpPaper.y + 58;
        p.text(FontId::Bold, x, y, column.title, pal::ink);
        p.rect(x, y + 25, 226, 2, alpha(pal::ink_soft, 150));
        y += 34;
        for (const Binding& row : column.rows) {
            p.text(FontId::Bold, x, y, row.input, pal::ink);
            p.text(FontId::Body, x + 128, y, row.action, pal::ink_soft);
            y += 26;
        }
        x += 250;
    }

    float y = kHelpPaper.y + 318;
    p.text(FontId::Bold, kHelpPaper.x + 26, y, "While playing", pal::ink);
    p.rect(kHelpPaper.x + 26, y + 25, 726, 2, alpha(pal::ink_soft, 150));
    y += 34;
    const Binding hotkeys[] = {
        {"Tab (hold)", "Fast forward"}, {"F8", "Developer menu"},
        {"F6", "Fast forward on / off"}, {"F9", "Integer / stretch scaling"},
        {"F7", "Fast forward speed"}, {"F10", "Widescreen on / off"},
        {"F4", "Pixel / smooth text"}, {"F11", "Fullscreen"},
    };
    for (size_t i = 0; i < std::size(hotkeys); ++i) {
        const float hx = kHelpPaper.x + 26 + static_cast<float>(i % 2) * 376;
        const float hy = y + static_cast<float>(i / 2) * 26;
        p.text(FontId::Bold, hx, hy, hotkeys[i].input, pal::ink);
        p.text(FontId::Body, hx + 128, hy, hotkeys[i].action, pal::ink_soft);
    }
    y += 4 * 26 + 6;
    for (const auto& line : p.wrap(FontId::Caption,
                                   "Skip the long intro: turn on the developer menu, choose SCENE SELECT, "
                                   "set 1-1 (A / B change the scene, C buttons the room) and press L.",
                                   726)) {
        p.text(FontId::Caption, kHelpPaper.x + 26, y, line, pal::ink_soft);
        y += 18;
    }
}

void Launcher::draw(float dt) {
    Painter& p = *painter_;
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);

    p.set_view(1.0f, 0.0f, 0.0f);
    draw_backdrop();
    p.set_view(view_scale_, view_x_, view_y_);

    draw_title();
    draw_board(p, kMainBoard, 11);
    draw_paper(p, kMainPaper, 23);
    if (rom_page_) {
        draw_rom_page();
    } else {
        draw_settings();
    }
    draw_board(p, kSignBoard, 37);
    draw_paper(p, kSignPaper, 41);
    draw_sign();
    draw_bird();

    const std::string version = std::string("v") + WPJ2_VERSION;
    const float vx = kDesignW - 24 - p.text_width(FontId::Caption, version);
    p.text(FontId::Caption, vx + 1, 459, version, alpha(pal::black, 160));
    p.text(FontId::Caption, vx, 458, version, pal::white);

    draw_pointer(dt);
    draw_message(dt);
    if (help_) draw_help();
    SDL_RenderPresent(renderer_);
}

// ---- Window ----------------------------------------------------------------

bool Launcher::open_window() {
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << '\n';
        return false;
    }
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) < 0) {
        std::cerr << "Gamepads unavailable: " << SDL_GetError() << '\n';
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    window_ = SDL_CreateWindow("Wonder Project J2 Launcher", SDL_WINDOWPOS_CENTERED,
                               SDL_WINDOWPOS_CENTERED, static_cast<int>(kDesignW),
                               static_cast<int>(kDesignH), SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (window_ == nullptr) {
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << '\n';
        SDL_Quit();
        return false;
    }
    SDL_SetWindowMinimumSize(window_, 640, 400);
    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (renderer_ == nullptr) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (renderer_ == nullptr) {
        std::cerr << "SDL_CreateRenderer failed: " << SDL_GetError() << '\n';
        close_window();
        return false;
    }
    SDL_RendererInfo info{};
    if (SDL_GetRendererInfo(renderer_, &info) == 0) {
        vsync_ = (info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    painter_ = std::make_unique<Painter>(renderer_);
    if (!painter_->load_fonts()) {
        close_window();
        return false;
    }
    arrow_cursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    hand_cursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    return true;
}

void Launcher::close_window() {
    for (SDL_GameController* pad : pads_) SDL_GameControllerClose(pad);
    pads_.clear();
    painter_.reset();
    if (hand_cursor_ != nullptr) SDL_FreeCursor(hand_cursor_);
    if (arrow_cursor_ != nullptr) SDL_FreeCursor(arrow_cursor_);
    hand_cursor_ = nullptr;
    arrow_cursor_ = nullptr;
    if (renderer_ != nullptr) SDL_DestroyRenderer(renderer_);
    if (window_ != nullptr) SDL_DestroyWindow(window_);
    renderer_ = nullptr;
    window_ = nullptr;
    SDL_Quit();
}

int Launcher::run() {
    if (!open_window()) return 1;
    rescan();
    pick_playable_variant();
    rom_page_ = !roms_.any_rom();
    focus_ = rom_page_ ? Item::CheckRom : Item::Play;
    load_script();

    Uint64 last = SDL_GetPerformanceCounter();
    const double frequency = static_cast<double>(SDL_GetPerformanceFrequency());
    while (running_) {
        const Uint64 ticks = SDL_GetPerformanceCounter();
        const float dt = static_cast<float>(std::min(0.1, static_cast<double>(ticks - last) / frequency));
        last = ticks;
        now_ += dt;

        update_view();
        build_layout();
        pump_script();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            handle(event);
            build_layout();
        }
        if (!running_) break;
        draw(dt);

        if (launch_requested_) {
            // The "Starting" message is on screen; now do the slow part.
            launch_requested_ = false;
            const int code = launch_now();
            if (code >= 0) return code;
        }
        if (!vsync_) SDL_Delay(15);
    }
    close_window();
    return 0;
}

// ---------------------------------------------------------------------------
// Command line
// ---------------------------------------------------------------------------
void print_help() {
    std::cout <<
        "Usage: wpj2-launcher [options]\n"
        "\n"
        "Options:\n"
        "  --config PATH       Launcher config file (default ~/.config/wpj2-recomp/launcher.ini)\n"
        "  --variant jp|en     Select game variant\n"
        "  --jp-rom PATH       Original Japanese ROM\n"
        "  --en-rom PATH       Canonical English ROM (or generation target)\n"
        "  --ips PATH          English IPS patch\n"
        "  --game-jp PATH      Japanese recomp executable\n"
        "  --game-en PATH      English recomp executable\n"
        "  --fullscreen        Request fullscreen on launch\n"
        "  --windowed          Request windowed mode\n"
        "  --integer-scaling   Request integer scaling\n"
        "  --stretch           Request stretched scaling\n"
        "  --volume N          Audio volume 0..100\n"
        "  --graphics API      Auto, D3D12, or Vulkan\n"
        "  --widescreen        Fill wide windows with more of the world (default)\n"
        "  --no-widescreen     Keep the 4:3 picture\n"
        "  --hd-text           Smooth high-resolution dialog text (default)\n"
        "  --pixel-text        The original pixel font\n"
        "  --mouse             Guide Bird with the mouse (default)\n"
        "  --no-mouse          Ignore the mouse in game\n"
        "  --ff-speed N        Fast-forward speed 2..16 (default 4)\n"
        "  --debug-menu        Start in the game's developer menu\n"
        "  --no-debug-menu     Start normally (default)\n"
        "  --dry-run           Print the launch plan and exit\n"
        "  --save-config       Save overrides to the config file\n"
        "  --no-gui            Use the command-line flow instead of SDL UI\n"
        "  --help              Show this help\n";
}

bool needs_value(const std::string& arg) {
    return arg == "--config" || arg == "--variant" || arg == "--jp-rom" ||
           arg == "--en-rom" || arg == "--ips" || arg == "--game-jp" ||
           arg == "--game-en" || arg == "--volume" || arg == "--graphics" ||
           arg == "--ff-speed";
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path config_path = wpj2_launcher::default_config_file();
    // Pre-scan --config so the selected file is loaded before other overrides.
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--config") {
            config_path = argv[i + 1];
        }
    }
    std::string config_error;
    Config config = wpj2_launcher::load_config(config_path, &config_error);
    if (!config_error.empty()) {
        std::cerr << "Config warning: " << config_error << '\n';
        config_error.clear();
    }
    if (const char* rom_env = std::getenv("WPJ2_ROM")) {
        if (*rom_env != '\0') {
            const std::filesystem::path rom{rom_env};
            if (wpj2_launcher::verify_jp_rom(rom, nullptr)) {
                config.jp_rom = rom;
                config.variant = Variant::Jp;
            } else if (wpj2_launcher::verify_en_rom(rom, nullptr)) {
                config.en_rom = rom;
                config.variant = Variant::En;
            }
        }
    }

    bool no_gui = false;
    bool dry_run = false;
    bool save_config = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help") {
            print_help();
            return 0;
        }
        if (arg == "--no-gui") {
            no_gui = true;
            continue;
        }
        if (arg == "--dry-run") {
            dry_run = true;
            continue;
        }
        if (arg == "--save-config") {
            save_config = true;
            continue;
        }
        if (arg == "--fullscreen") {
            config.fullscreen = true;
            continue;
        }
        if (arg == "--windowed") {
            config.fullscreen = false;
            continue;
        }
        if (arg == "--integer-scaling") {
            config.integer_scaling = true;
            continue;
        }
        if (arg == "--stretch") {
            config.integer_scaling = false;
            continue;
        }
        if (arg == "--widescreen" || arg == "--no-widescreen") {
            config.widescreen = arg == "--widescreen";
            continue;
        }
        if (arg == "--hd-text" || arg == "--pixel-text") {
            config.hd_text = arg == "--hd-text";
            continue;
        }
        if (arg == "--mouse" || arg == "--no-mouse") {
            config.mouse_control = arg == "--mouse";
            continue;
        }
        if (arg == "--debug-menu" || arg == "--no-debug-menu") {
            config.debug_menu = arg == "--debug-menu";
            continue;
        }
        if (!needs_value(arg)) {
            std::cerr << "Unknown option: " << arg << '\n';
            print_help();
            return 1;
        }
        if (i + 1 >= argc) {
            std::cerr << "Missing value for " << arg << '\n';
            return 1;
        }
        const std::string value = argv[++i];
        if (arg == "--config") config_path = value;
        else if (arg == "--variant") {
            if (value == "jp" || value == "Japanese") config.variant = Variant::Jp;
            else if (value == "en" || value == "English") config.variant = Variant::En;
            else {
                std::cerr << "Invalid variant: " << value << '\n';
                return 1;
            }
        }
        else if (arg == "--jp-rom") config.jp_rom = value;
        else if (arg == "--en-rom") config.en_rom = value;
        else if (arg == "--ips") config.ips_patch = value;
        else if (arg == "--game-jp") config.game_jp = value;
        else if (arg == "--game-en") config.game_en = value;
        else if (arg == "--graphics") config.graphics_api = value;
        else if (arg == "--volume" || arg == "--ff-speed") {
            int number = 0;
            try {
                number = std::stoi(value);
            } catch (...) {
                std::cerr << "Invalid number for " << arg << ": " << value << '\n';
                return 1;
            }
            if (arg == "--volume") {
                config.audio_volume = std::clamp(number, 0, 100);
            } else {
                config.fast_forward_speed = std::clamp(number, wpj2_launcher::kMinFastForwardSpeed,
                                                       wpj2_launcher::kMaxFastForwardSpeed);
            }
        }
    }

    wpj2_launcher::discover_roms(config);
    wpj2_launcher::discover_patch(config);

    if (save_config) {
        std::string error;
        if (!wpj2_launcher::save_config(config_path, config, &error)) {
            std::cerr << "Cannot save config: " << error << '\n';
            return 1;
        }
    }

    if (dry_run || no_gui) {
        std::string error;
        const auto plan = wpj2_launcher::make_plan(config, &error);
        if (!error.empty()) {
            std::cerr << "Cannot prepare launch: " << error << '\n';
            return 1;
        }
        if (dry_run) {
            std::cout << wpj2_launcher::describe_plan(plan);
            return 0;
        }
        return wpj2_launcher::launch(plan, &error);
    }

    return Launcher(config_path, config).run();
}
