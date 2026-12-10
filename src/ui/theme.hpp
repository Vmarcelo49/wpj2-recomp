// The look shared by the launcher and the in-game controls panel: the palette
// and the wooden board / pinned parchment decorations.
#pragma once

#include "painter.hpp"

#include <SDL.h>

#include <cstdint>
#include <string_view>
#include <vector>

namespace wpj2::ui {

constexpr float kPi = 3.14159265358979f;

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

SDL_Color alpha(SDL_Color color, int value);
SDL_Color mix(SDL_Color a, SDL_Color b, float t);

// Deterministic noise in [0, 1): decorations look the same on every frame.
float noise(uint32_t n);

// Wooden planks with grain, like the boards behind the game's menus.
void draw_board(Painter& p, const SDL_FRect& b, uint32_t seed);
void draw_pin(Painter& p, float x, float y);
// A slightly ragged sheet, as if torn from a notebook.
void paper_outline(std::vector<SDL_FPoint>& points, const SDL_FRect& r, uint32_t seed, float grow);
// The sheet with a pin in each corner.
void draw_paper(Painter& p, const SDL_FRect& r, uint32_t seed);
// A star followed by bold text.
void draw_heading(Painter& p, float x, float y, std::string_view text);
void draw_cross(Painter& p, float cx, float cy, SDL_Color c);

} // namespace wpj2::ui
