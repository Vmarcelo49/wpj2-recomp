#include "painter.hpp"

#include "theme.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace wpj2::ui {

SDL_Rect Painter::screen_rect(const SDL_FRect& r) const {
    const SDL_FPoint a = to_screen(r.x, r.y);
    const SDL_FPoint b = to_screen(r.x + r.w, r.y + r.h);
    return {static_cast<int>(std::floor(a.x)), static_cast<int>(std::floor(a.y)),
            static_cast<int>(std::ceil(b.x - a.x)), static_cast<int>(std::ceil(b.y - a.y))};
}

void Painter::gradient(float x, float y, float w, float h, SDL_Color top, SDL_Color bottom) {
    const SDL_FPoint a = to_screen(x, y);
    const SDL_FPoint b = to_screen(x + w, y + h);
    const SDL_Vertex vertices[4] = {
        {{a.x, a.y}, top, {0, 0}},
        {{b.x, a.y}, top, {0, 0}},
        {{b.x, b.y}, bottom, {0, 0}},
        {{a.x, b.y}, bottom, {0, 0}},
    };
    const int indices[6] = {0, 1, 2, 0, 2, 3};
    triangles(vertices, 4, indices, 6);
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
    triangles(vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(),
              static_cast<int>(indices_.size()));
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
    triangles(vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(),
              static_cast<int>(indices_.size()));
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

} // namespace wpj2::ui
