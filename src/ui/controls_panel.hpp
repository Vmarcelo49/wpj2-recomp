// The controls panel: the launcher's Controls page and the panel that Esc or
// F1 opens in game draw the same bindings with the same code.
#pragma once

#include "painter.hpp"

#include <SDL.h>

#include <string_view>

namespace wpj2::ui {

// The design canvas the launcher and the panel are laid out on; it is scaled
// to fit the window.
constexpr float kDesignW = 960.0f;
constexpr float kDesignH = 600.0f;

// Where the panel sits on the design canvas.
constexpr SDL_FRect kControlsBoard{70, 24, 820, 552};
constexpr SDL_FRect kControlsPaper{86, 39, 788, 522};

// Draws the board, the sheet, the "Controls" heading, the keyboard, mouse and
// gamepad bindings and the hotkeys, with `footer` wrapped below them.
void draw_controls_panel(Painter& p, std::string_view footer);

} // namespace wpj2::ui
