// Antialiased shapes and text on a scalable design canvas, shared by the
// launcher (SDL renderer) and the in-game controls panel (Dear ImGui on top of
// RT64). A backend only has to draw untextured triangles and text.
#pragma once

#include <SDL.h>

#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace wpj2::ui {

// Roboto faces, sized for the 960x600 design canvas: Body and Bold 18 px,
// Caption 14 px, Title 36 px.
enum class FontId { Body, Bold, Caption, Title };

class Painter {
public:
    virtual ~Painter() = default;
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    // Design coordinates are multiplied by scale and moved by (x, y).
    void set_view(float scale, float x, float y) {
        scale_ = scale;
        x_ = x;
        y_ = y;
    }
    float scale() const { return scale_; }
    SDL_FPoint to_screen(float x, float y) const { return {x_ + x * scale_, y_ + y * scale_}; }
    SDL_Rect screen_rect(const SDL_FRect& r) const;

    void gradient(float x, float y, float w, float h, SDL_Color top, SDL_Color bottom);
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

    // Text metrics are in design units; (x, y) is the top of the line box.
    virtual float line_height(FontId id) const = 0;
    virtual float text_width(FontId id, std::string_view text) const = 0;
    virtual void text(FontId id, float x, float y, std::string_view text, SDL_Color color) = 0;
    std::vector<std::string> wrap(FontId id, std::string_view text, float width) const;
    // Shortens text in the middle ("/home/.../roms") until it fits.
    std::string fit(FontId id, const std::string& text, float width) const;

protected:
    Painter() = default;

    // Draws untextured, alpha-blended triangles in screen coordinates.
    virtual void triangles(const SDL_Vertex* vertices, int vertex_count, const int* indices,
                           int index_count) = 0;

private:
    float scale_ = 1.0f;
    float x_ = 0.0f;
    float y_ = 0.0f;
    std::vector<SDL_FPoint> shape_;
    std::vector<SDL_FPoint> screen_;
    std::vector<SDL_FPoint> normals_;
    std::vector<SDL_Vertex> vertices_;
    std::vector<int> indices_;
};

} // namespace wpj2::ui
