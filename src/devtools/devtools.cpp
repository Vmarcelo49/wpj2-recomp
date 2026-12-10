/*
 * WPJ2 Recomp - developer tools: scripted input, RAM inspection and dumps.
 */

#include "devtools.hpp"

#include "game_hooks.hpp"
#include "game_memory.hpp"
#include "mouse_input.hpp"
#include "rt64_renderer.hpp"
#include "speed_control.hpp"

#include <SDL.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

// Breakpoint target for debuggers (see scripts/dev/gdb_watch.py). Kept out
// of line and with a side effect so the optimizer cannot remove the call.
#if defined(_MSC_VER)
#define WPJ2_NOINLINE __declspec(noinline)
#else
#define WPJ2_NOINLINE __attribute__((noinline))
#endif

extern "C" WPJ2_NOINLINE void wpj2_devtools_trap(uint32_t vaddr, uintptr_t host) {
    static volatile uintptr_t last_trap = 0;
    last_trap = host ^ vaddr;
}

namespace wpj2::devtools {

namespace {

constexpr uint16_t BTN_A = 0x8000, BTN_B = 0x4000, BTN_Z = 0x2000, BTN_START = 0x1000;
constexpr uint16_t BTN_DU = 0x0800, BTN_DD = 0x0400, BTN_DL = 0x0200, BTN_DR = 0x0100;
constexpr uint16_t BTN_L = 0x0020, BTN_R = 0x0010;
constexpr uint16_t BTN_CU = 0x0008, BTN_CD = 0x0004, BTN_CL = 0x0002, BTN_CR = 0x0001;

enum class ValueType { U8, S8, U16, S16, U32, S32, F32 };

struct Watch {
    uint32_t address = 0;
    ValueType type = ValueType::U32;
    std::string name;
    std::string last;
};

struct TimedButtons {
    uint16_t buttons = 0;
    int frames = 0;
};

struct TimedKey {
    SDL_Scancode code = SDL_SCANCODE_UNKNOWN;
    int frames = 0;
};

struct TimedMouseButton {
    uint8_t button = 0;
    int frames = 0;
};

bool g_enabled = false;
std::filesystem::path g_out_dir;
std::filesystem::path g_cmd_file;
std::mutex g_log_mutex;
std::ofstream g_log_file;

// Script and scripted-input state. The game thread uses it once per frame;
// while the game is paused (controls panel) the VI thread runs the script
// instead, so both lock this.
std::mutex g_script_mutex;

// Game-thread state.
uint64_t g_frame = 0;
std::deque<std::string> g_queue;
int g_wait_frames = 0;
uint16_t g_held = 0;
std::vector<TimedButtons> g_pressed;
float g_stick_x = 0.0f, g_stick_y = 0.0f;
int g_stick_frames = 0;
int g_click_frames = 0;
bool g_click_right = false;
std::vector<Watch> g_watches;
std::vector<TimedKey> g_keys;
std::vector<uint8_t> g_key_state;
std::vector<TimedMouseButton> g_mouse_buttons;
int g_pointer_x = 0, g_pointer_y = 0;
bool g_input_log = false;
bool g_input_logged = false;
uint16_t g_last_buttons = 0;
int g_last_x = 0, g_last_y = 0;

// Set from the main thread (hotkeys), consumed on the game thread.
std::atomic<bool> g_dump_requested{false};

std::string trim(const std::string& text) {
    size_t begin = 0, end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return text.substr(begin, end - begin);
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool parse_int(const std::string& text, long long* out) {
    if (text.empty()) return false;
    char* end = nullptr;
    const long long value = std::strtoll(text.c_str(), &end, 0);
    if (end == nullptr || *end != '\0') return false;
    *out = value;
    return true;
}

// Locale-independent: the process may run under a locale whose decimal
// separator is a comma (pt_BR, de_DE...), which would break strtof.
bool parse_float(const std::string& text, float* out) {
    if (text.empty()) return false;
    std::istringstream stream(text);
    stream.imbue(std::locale::classic());
    float value = 0.0f;
    stream >> value;
    if (stream.fail()) return false;
    stream >> std::ws;
    if (!stream.eof()) return false;
    *out = value;
    return true;
}

std::string format_float(float value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream.setf(std::ios::fixed);
    stream.precision(4);
    stream << value;
    return stream.str();
}

bool parse_address(const std::string& text, uint32_t* out) {
    long long value = 0;
    if (!parse_int(text, &value)) return false;
    *out = static_cast<uint32_t>(value);
    return true;
}

bool parse_type(const std::string& text, ValueType* out) {
    const std::string t = lower(text);
    if (t == "u8") *out = ValueType::U8;
    else if (t == "s8") *out = ValueType::S8;
    else if (t == "u16") *out = ValueType::U16;
    else if (t == "s16") *out = ValueType::S16;
    else if (t == "u32") *out = ValueType::U32;
    else if (t == "s32") *out = ValueType::S32;
    else if (t == "f32") *out = ValueType::F32;
    else return false;
    return true;
}

uint32_t type_size(ValueType type) {
    switch (type) {
        case ValueType::U8: case ValueType::S8: return 1;
        case ValueType::U16: case ValueType::S16: return 2;
        default: return 4;
    }
}

std::string read_value(uint32_t address, ValueType type) {
    char buffer[64];
    switch (type) {
        case ValueType::U8: snprintf(buffer, sizeof(buffer), "%u (0x%02X)", mem::read_u8(address), mem::read_u8(address)); break;
        case ValueType::S8: snprintf(buffer, sizeof(buffer), "%d", int(int8_t(mem::read_u8(address)))); break;
        case ValueType::U16: snprintf(buffer, sizeof(buffer), "%u (0x%04X)", mem::read_u16(address), mem::read_u16(address)); break;
        case ValueType::S16: snprintf(buffer, sizeof(buffer), "%d", int(int16_t(mem::read_u16(address)))); break;
        case ValueType::U32: snprintf(buffer, sizeof(buffer), "%u (0x%08X)", mem::read_u32(address), mem::read_u32(address)); break;
        case ValueType::S32: snprintf(buffer, sizeof(buffer), "%d", int32_t(mem::read_u32(address))); break;
        case ValueType::F32: return format_float(mem::read_f32(address));
    }
    return buffer;
}

bool write_value(uint32_t address, ValueType type, const std::string& text) {
    if (type == ValueType::F32) {
        float value = 0.0f;
        if (!parse_float(text, &value)) return false;
        mem::write_f32(address, value);
        return true;
    }
    long long value = 0;
    if (!parse_int(text, &value)) return false;
    switch (type) {
        case ValueType::U8: case ValueType::S8: mem::write_u8(address, uint8_t(value)); break;
        case ValueType::U16: case ValueType::S16: mem::write_u16(address, uint16_t(value)); break;
        default: mem::write_u32(address, uint32_t(value)); break;
    }
    return true;
}

bool parse_buttons(const std::string& text, uint16_t* out) {
    uint16_t mask = 0;
    std::stringstream stream(text);
    std::string name;
    while (std::getline(stream, name, '+')) {
        const std::string n = lower(trim(name));
        if (n == "a") mask |= BTN_A;
        else if (n == "b") mask |= BTN_B;
        else if (n == "z") mask |= BTN_Z;
        else if (n == "start" || n == "s") mask |= BTN_START;
        else if (n == "l") mask |= BTN_L;
        else if (n == "r") mask |= BTN_R;
        else if (n == "du" || n == "up") mask |= BTN_DU;
        else if (n == "dd" || n == "down") mask |= BTN_DD;
        else if (n == "dl" || n == "left") mask |= BTN_DL;
        else if (n == "dr" || n == "right") mask |= BTN_DR;
        else if (n == "cu") mask |= BTN_CU;
        else if (n == "cd") mask |= BTN_CD;
        else if (n == "cl") mask |= BTN_CL;
        else if (n == "cr") mask |= BTN_CR;
        else return false;
    }
    *out = mask;
    return mask != 0;
}

std::filesystem::path output_path(const std::string& name) {
    std::filesystem::path path(name);
    if (path.is_relative()) path = g_out_dir / path;
    return path;
}

// Drops every queued command and scripted input. Runs when the command is
// read, not when it reaches the front of the queue, so it can interrupt a
// long script.
void push_key(SDL_Scancode code, bool down);
void push_mouse_button(uint8_t button, bool down);

void clear_script() {
    for (const TimedKey& key : g_keys) push_key(key.code, false);
    g_keys.clear();
    for (const TimedMouseButton& button : g_mouse_buttons) push_mouse_button(button.button, false);
    g_mouse_buttons.clear();
    g_queue.clear();
    g_wait_frames = 0;
    g_held = 0;
    g_pressed.clear();
    g_stick_frames = 0;
    if (g_click_frames > 0) {
        g_click_frames = 0;
        mouse::set_virtual_buttons(false, false);
    }
}

void queue_lines(std::istream& input) {
    std::string line;
    while (std::getline(input, line)) {
        const auto hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        line = trim(line);
        if (line.empty()) continue;
        if (lower(line) == "clear") {
            clear_script();
            log("clear: script queue and scripted input dropped");
            continue;
        }
        g_queue.push_back(line);
    }
}

void poll_command_file() {
    if (g_cmd_file.empty()) return;
    std::error_code ec;
    if (!std::filesystem::exists(g_cmd_file, ec)) return;
    {
        std::ifstream input(g_cmd_file);
        queue_lines(input);
    }
    std::filesystem::remove(g_cmd_file, ec);
}

void do_dump(const std::string& name) {
    const auto path = output_path(name);
    std::string error;
    if (mem::dump(path, &error)) {
        log("dump " + path.string());
    } else {
        log("dump failed: " + error);
    }
}

// Executes one command. Returns false when the script must stop for now
// (wait), true to continue with the next command in the same frame.
// Synthetic SDL events, as the platform layer would send them. SDL_PushEvent
// may be called from any thread.
void push_key(SDL_Scancode code, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    event.key.windowID = mouse::window_id();
    event.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    event.key.keysym.scancode = code;
    event.key.keysym.sym = SDL_GetKeyFromScancode(code);
    SDL_PushEvent(&event);
}

void push_mouse_button(uint8_t button, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    event.button.windowID = mouse::window_id();
    event.button.button = button;
    event.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    event.button.clicks = 1;
    event.button.x = g_pointer_x;
    event.button.y = g_pointer_y;
    SDL_PushEvent(&event);
}

bool execute(const std::string& line) {
    std::istringstream stream(line);
    std::vector<std::string> args;
    std::string word;
    while (stream >> word) args.push_back(word);
    if (args.empty()) return true;
    const std::string cmd = lower(args[0]);
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };

    if (cmd == "wait") {
        long long frames = 1;
        parse_int(arg(1), &frames);
        g_wait_frames = int(std::max<long long>(frames, 0));
        return false;
    }
    if (cmd == "press") {
        uint16_t mask = 0;
        long long frames = 4;
        if (!parse_buttons(arg(1), &mask)) { log("bad buttons: " + line); return true; }
        parse_int(arg(2), &frames);
        g_pressed.push_back({mask, int(std::max<long long>(frames, 1))});
        return true;
    }
    if (cmd == "hold") {
        uint16_t mask = 0;
        if (!parse_buttons(arg(1), &mask)) { log("bad buttons: " + line); return true; }
        g_held |= mask;
        return true;
    }
    if (cmd == "release") {
        uint16_t mask = 0xFFFF;
        if (args.size() > 1 && !parse_buttons(arg(1), &mask)) { log("bad buttons: " + line); return true; }
        g_held &= ~mask;
        return true;
    }
    if (cmd == "stick") {
        float x = 0.0f, y = 0.0f;
        long long frames = 1;
        if (!parse_float(arg(1), &x) || !parse_float(arg(2), &y)) { log("bad stick: " + line); return true; }
        parse_int(arg(3), &frames);
        g_stick_x = std::clamp(x, -1.0f, 1.0f);
        g_stick_y = std::clamp(y, -1.0f, 1.0f);
        g_stick_frames = int(std::max<long long>(frames, 1));
        return true;
    }
    if (cmd == "peek") {
        uint32_t address = 0;
        ValueType type = ValueType::U32;
        long long count = 1;
        if (!parse_address(arg(1), &address)) { log("bad address: " + line); return true; }
        if (args.size() > 2 && !parse_type(arg(2), &type)) { log("bad type: " + line); return true; }
        parse_int(arg(3), &count);
        std::string out;
        for (long long i = 0; i < std::clamp<long long>(count, 1, 64); ++i) {
            const uint32_t a = address + uint32_t(i) * type_size(type);
            char head[32];
            snprintf(head, sizeof(head), "%s0x%08X=", i ? " " : "", a);
            out += head + read_value(a, type);
        }
        log("peek " + out);
        return true;
    }
    if (cmd == "poke") {
        uint32_t address = 0;
        ValueType type = ValueType::U32;
        if (!parse_address(arg(1), &address) || !parse_type(arg(2), &type) ||
            !write_value(address, type, arg(3))) {
            log("bad poke: " + line);
        } else {
            log("poke " + arg(1) + " = " + read_value(address, type));
        }
        return true;
    }
    if (cmd == "watch") {
        Watch watch;
        if (!parse_address(arg(1), &watch.address) || !parse_type(arg(2), &watch.type)) {
            log("bad watch: " + line);
            return true;
        }
        watch.name = args.size() > 3 ? arg(3) : arg(1);
        watch.last = read_value(watch.address, watch.type);
        log("watch " + watch.name + " = " + watch.last);
        g_watches.push_back(watch);
        return true;
    }
    if (cmd == "unwatch") {
        uint32_t address = 0;
        if (args.size() > 1 && parse_address(arg(1), &address)) {
            g_watches.erase(std::remove_if(g_watches.begin(), g_watches.end(),
                [&](const Watch& w) { return w.address == address; }), g_watches.end());
        } else {
            g_watches.clear();
        }
        return true;
    }
    if (cmd == "dump") {
        do_dump(args.size() > 1 ? arg(1) : "ram_" + std::to_string(g_frame) + ".bin");
        return true;
    }
    if (cmd == "gfxdump") {
        long long count = 1;
        parse_int(arg(2), &count);
        const auto base = output_path(args.size() > 1 ? arg(1) : "gfx_" + std::to_string(g_frame));
        request_gfx_capture(base.string(), int(std::clamp(count, 1LL, 64LL)));
        log("gfxdump " + base.string() + " x" + std::to_string(count));
        return true;
    }
    if (cmd == "speed") {
        long long multiplier = 1;
        parse_int(arg(1), &multiplier);
        if (multiplier <= 1) {
            speed::set_latched(false);
        } else {
            speed::set_fast_forward_speed(uint32_t(multiplier));
            speed::set_latched(true);
        }
        log("speed " + std::to_string(speed::current_multiplier()) + "x");
        return true;
    }
    if (cmd == "scene") {
        long long scene = 0, room = 1;
        if (!parse_int(arg(1), &scene)) { log("bad scene: " + line); return true; }
        parse_int(arg(2), &room);
        game::request_scene(int(scene), int(room));
        log("scene request " + std::to_string(scene) + "/" + std::to_string(room));
        return true;
    }
    if (cmd == "debugmenu") {
        game::set_debug_menu_enabled(lower(arg(1)) != "off");
        return true;
    }
    if (cmd == "mouse") {
        float x = 0.0f, y = 0.0f;
        if (!parse_float(arg(1), &x) || !parse_float(arg(2), &y)) { log("bad mouse: " + line); return true; }
        mouse::set_virtual_position(x, y);
        return true;
    }
    if (cmd == "click") {
        size_t frames_arg = 1;
        g_click_right = false;
        if (lower(arg(1)) == "right") {
            g_click_right = true;
            frames_arg = 2;
        } else if (lower(arg(1)) == "left") {
            frames_arg = 2;
        }
        long long frames = 4;
        parse_int(arg(frames_arg), &frames);
        g_click_frames = int(std::max<long long>(frames, 1));
        return true;
    }
    if (cmd == "wheel") {
        long long notches = 0;
        if (!parse_int(arg(1), &notches)) { log("bad wheel: " + line); return true; }
        mouse::add_virtual_wheel(int(notches));
        return true;
    }
    if (cmd == "key") {
        std::string name = arg(1);
        std::replace(name.begin(), name.end(), '_', ' ');
        const SDL_Scancode code = SDL_GetScancodeFromName(name.c_str());
        if (code == SDL_SCANCODE_UNKNOWN) { log("bad key: " + line); return true; }
        long long frames = 4;
        parse_int(arg(2), &frames);
        push_key(code, true);
        g_keys.push_back({code, int(std::max<long long>(frames, 1))});
        return true;
    }
    if (cmd == "pointer") {
        long long x = 0, y = 0;
        if (!parse_int(arg(1), &x) || !parse_int(arg(2), &y)) { log("bad pointer: " + line); return true; }
        g_pointer_x = int(x);
        g_pointer_y = int(y);
        SDL_Event event{};
        event.type = SDL_MOUSEMOTION;
        event.motion.windowID = mouse::window_id();
        event.motion.x = g_pointer_x;
        event.motion.y = g_pointer_y;
        SDL_PushEvent(&event);
        return true;
    }
    if (cmd == "button") {
        const std::string name = lower(arg(1));
        uint8_t button = 0;
        if (name == "left") button = SDL_BUTTON_LEFT;
        else if (name == "middle") button = SDL_BUTTON_MIDDLE;
        else if (name == "right") button = SDL_BUTTON_RIGHT;
        else if (name == "x1") button = SDL_BUTTON_X1;
        else if (name == "x2") button = SDL_BUTTON_X2;
        else { log("bad button: " + line); return true; }
        long long frames = 4;
        parse_int(arg(2), &frames);
        push_mouse_button(button, true);
        g_mouse_buttons.push_back({button, int(std::max<long long>(frames, 1))});
        return true;
    }
    if (cmd == "inputlog") {
        g_input_log = lower(arg(1)) != "off";
        g_input_logged = false;
        return true;
    }
    if (cmd == "trap") {
        uint32_t address = 0;
        if (!parse_address(arg(1), &address)) { log("bad trap: " + line); return true; }
        const uintptr_t host = reinterpret_cast<uintptr_t>(mem::host_word(address));
        char text[64];
        snprintf(text, sizeof(text), "trap 0x%08X host=0x%llx", address, (unsigned long long)host);
        log(text);
        wpj2_devtools_trap(address, host);
        return true;
    }
    if (cmd == "log") {
        log(trim(line.substr(3)));
        return true;
    }
    if (cmd == "quit") {
        log("quit");
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        SDL_PushEvent(&quit);
        return false;
    }
    log("unknown command: " + line);
    return true;
}

} // namespace

void init(const std::filesystem::path& config_dir) {
    const char* devtools = std::getenv("WPJ2_DEVTOOLS");
    const char* script = std::getenv("WPJ2_SCRIPT");
    const char* cmd_file = std::getenv("WPJ2_CMD_FILE");
    const char* dev_dir = std::getenv("WPJ2_DEV_DIR");

    g_enabled = (devtools != nullptr && std::strcmp(devtools, "0") != 0 && *devtools != '\0') ||
                (script != nullptr && *script != '\0') ||
                (cmd_file != nullptr && *cmd_file != '\0');
    if (!g_enabled) return;

    g_out_dir = (dev_dir != nullptr && *dev_dir != '\0') ? std::filesystem::path(dev_dir)
                                                         : config_dir / "devtools";
    std::error_code ec;
    std::filesystem::create_directories(g_out_dir, ec);
    g_log_file.open(g_out_dir / "devtools.log", std::ios::app);

    if (cmd_file != nullptr && *cmd_file != '\0') {
        g_cmd_file = cmd_file;
    }
    if (script != nullptr && *script != '\0') {
        std::ifstream input(script);
        if (input) {
            queue_lines(input);
        } else {
            fprintf(stderr, "[WPJ2/Dev] cannot open script %s\n", script);
        }
    }
    log("devtools enabled, output " + g_out_dir.string());
}

bool enabled() {
    return g_enabled;
}

void log(const std::string& line) {
    std::lock_guard lock{g_log_mutex};
    fprintf(stderr, "[WPJ2/Dev] f%" PRIu64 " %s\n", g_frame, line.c_str());
    if (g_log_file.is_open()) {
        g_log_file << "f" << g_frame << " " << line << '\n';
        g_log_file.flush();
    }
}

// Reads the command file and runs queued commands until a wait. The caller
// holds g_script_mutex.
void run_script() {
    poll_command_file();
    if (g_wait_frames > 0) {
        --g_wait_frames;
        return;
    }
    while (!g_queue.empty()) {
        const std::string line = g_queue.front();
        g_queue.pop_front();
        if (!execute(line)) break;
    }
}

void on_frame() {
    game::on_game_frame();
    if (!g_enabled) return;
    std::lock_guard<std::mutex> lock(g_script_mutex);
    ++g_frame;

    if (g_dump_requested.exchange(false)) {
        do_dump("ram_" + std::to_string(g_frame) + ".bin");
    }

    for (auto& watch : g_watches) {
        const std::string value = read_value(watch.address, watch.type);
        if (value != watch.last) {
            log("watch " + watch.name + ": " + watch.last + " -> " + value);
            watch.last = value;
        }
    }

    run_script();
}

void on_paused_vi() {
    if (!g_enabled) return;
    std::lock_guard<std::mutex> lock(g_script_mutex);
    run_script();
}

void apply_input(int controller, uint16_t* buttons, float* x, float* y) {
    if (!g_enabled || controller != 0) return;
    std::lock_guard<std::mutex> lock(g_script_mutex);

    uint16_t scripted = g_held;
    for (auto it = g_pressed.begin(); it != g_pressed.end();) {
        scripted |= it->buttons;
        if (--it->frames <= 0) it = g_pressed.erase(it);
        else ++it;
    }
    *buttons |= scripted;

    if (g_stick_frames > 0) {
        *x = g_stick_x;
        *y = g_stick_y;
        --g_stick_frames;
    }
    if (g_click_frames > 0) {
        mouse::set_virtual_buttons(!g_click_right, g_click_right);
        if (--g_click_frames == 0) mouse::set_virtual_buttons(false, false);
    }
    for (auto it = g_mouse_buttons.begin(); it != g_mouse_buttons.end();) {
        if (--it->frames <= 0) {
            push_mouse_button(it->button, false);
            it = g_mouse_buttons.erase(it);
        } else {
            ++it;
        }
    }
}

const uint8_t* keyboard_state(const uint8_t* state, int count) {
    if (!g_enabled) return state;
    std::lock_guard<std::mutex> lock(g_script_mutex);
    if (g_keys.empty()) return state;
    g_key_state.assign(state, state + count);
    for (auto it = g_keys.begin(); it != g_keys.end();) {
        if (it->code < count) g_key_state[it->code] = 1;
        if (--it->frames <= 0) {
            push_key(it->code, false);
            it = g_keys.erase(it);
        } else {
            ++it;
        }
    }
    return g_key_state.data();
}

void observe_input(uint16_t buttons, float x, float y) {
    if (!g_enabled || !g_input_log) return;
    const int ix = int(std::lround(x * 100.0f)), iy = int(std::lround(y * 100.0f));
    if (g_input_logged && buttons == g_last_buttons && ix == g_last_x && iy == g_last_y) return;
    g_input_logged = true;
    g_last_buttons = buttons;
    g_last_x = ix;
    g_last_y = iy;
    static const char* const names[16] = {"CR", "CL", "CD", "CU", "R", "L", "?", "?",
                                          "DR", "DL", "DD", "DU", "START", "Z", "B", "A"};
    std::string text = "input";
    for (int bit = 15; bit >= 0; --bit) {
        if (buttons & (1u << bit)) text += std::string(" ") + names[bit];
    }
    if (buttons == 0) text += " -";
    char stick[48];
    snprintf(stick, sizeof(stick), " stick %.2f %.2f", x, y);
    log(text + stick);
}

bool handle_event(const SDL_Event& event) {
    if (!g_enabled || event.type != SDL_KEYDOWN || event.key.repeat) return false;
    if (event.key.keysym.scancode == SDL_SCANCODE_F5) {
        g_dump_requested.store(true);
        return true;
    }
    return false;
}

} // namespace wpj2::devtools
