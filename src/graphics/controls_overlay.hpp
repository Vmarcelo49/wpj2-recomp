// The in-game controls panel: Esc or F1 opens the launcher's Controls page on
// top of the game and pauses it; the same keys close it.
//
// The panel is drawn with Dear ImGui (built into RT64) from RT64's present
// render hook, with the drawing code the launcher uses (src/ui). While it is
// open the game stops receiving VI and AI interrupts (ultramodern::
// set_game_paused) and RT64 keeps presenting the last frame (its debugger
// pause), so the panel stays on screen over a frozen game.
#pragma once

namespace RT64 {
struct Application;
}

namespace wpj2::controls_overlay {

// Registers the RT64 render hooks. Call before RT64::Application::setup().
void install();

// Creates the ImGui renderer on RT64's device once setup succeeded. Returns
// false when the graphics API is not supported; the panel then never opens.
bool attach(RT64::Application* app);

// The game drew a frame, so a paused screen has something to show.
void note_frame();

bool visible();
void set_visible(bool visible);
void toggle();

} // namespace wpj2::controls_overlay
