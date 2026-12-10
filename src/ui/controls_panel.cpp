#include "controls_panel.hpp"

#include "theme.hpp"

#include <iterator>
#include <vector>

namespace wpj2::ui {

namespace {

struct Binding {
    const char* input;
    const char* action;
};

struct Column {
    const char* title;
    std::vector<Binding> rows;
};

} // namespace

void draw_controls_panel(Painter& p, std::string_view footer) {
    const SDL_FRect& paper = kControlsPaper;
    draw_board(p, kControlsBoard, 61);
    draw_paper(p, paper, 67);
    draw_heading(p, paper.x + 18, paper.y + 18, "Controls");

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
    float x = paper.x + 26;
    for (const Column& column : columns) {
        float y = paper.y + 56;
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

    float y = paper.y + 300;
    p.text(FontId::Bold, paper.x + 26, y, "While playing", pal::ink);
    p.rect(paper.x + 26, y + 25, 726, 2, alpha(pal::ink_soft, 150));
    y += 34;
    const Binding hotkeys[] = {
        {"Tab (hold)", "Fast forward"}, {"F8", "Developer menu"},
        {"F6", "Fast forward on / off"}, {"F9", "Integer / stretch scaling"},
        {"F7", "Fast forward speed"}, {"F10", "Widescreen on / off"},
        {"F4", "Pixel / smooth text"}, {"F11", "Fullscreen"},
        {"Esc / F1", "This panel (pauses)"},
    };
    for (size_t i = 0; i < std::size(hotkeys); ++i) {
        const float hx = paper.x + 26 + static_cast<float>(i % 2) * 376;
        const float hy = y + static_cast<float>(i / 2) * 26;
        p.text(FontId::Bold, hx, hy, hotkeys[i].input, pal::ink);
        p.text(FontId::Body, hx + 128, hy, hotkeys[i].action, pal::ink_soft);
    }
    y += static_cast<float>((std::size(hotkeys) + 1) / 2) * 26 + 6;
    for (const auto& line : p.wrap(FontId::Caption, footer, 726)) {
        p.text(FontId::Caption, paper.x + 26, y, line, pal::ink_soft);
        y += 18;
    }
}

} // namespace wpj2::ui
