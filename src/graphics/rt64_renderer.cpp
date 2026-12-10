/*
 * WPJ2 Recomp - RT64 Renderer Context implementation
 *
 * Creates an RT64::Application and wires send_dl/update_screen to it.
 */

#if defined(_WIN32)
#include <windows.h>
#include <objbase.h>
#endif

#include "rt64_renderer.hpp"
#include "game_memory.hpp"
#include "widescreen.hpp"
#include "dl_pass.hpp"
#include "controls_overlay.hpp"
#include "hd_text.hpp"

#include "ultramodern/renderer_context.hpp"
#include "ultramodern/ultra64.h"

// RT64 headers
#include "rt64_application.h"
#include "rt64_application_window.h"

// librecomp RSP (for dmem)
#include "librecomp/rsp.hpp"

#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <mutex>
#include <string>
#include <memory>

namespace wpj2 {

// ----------------------------------------------------------------------------
// Dummy hardware registers for RT64
// RT64 stores pointers to these in Core but only reads MI_INTR_REG (for
// interrupt signaling) and the VI_*_REG (for screen mode). DPC registers
// are stored but not read by RT64's own code — they exist for external
// plugin compatibility.
// ----------------------------------------------------------------------------
struct HardwareRegs {
    uint32_t MI_INTR_REG = 0;
    uint32_t DPC_START_REG = 0;
    uint32_t DPC_END_REG = 0;
    uint32_t DPC_CURRENT_REG = 0;
    uint32_t DPC_STATUS_REG = 0;
    uint32_t DPC_CLOCK_REG = 0;
    uint32_t DPC_BUFBUSY_REG = 0;
    uint32_t DPC_PIPEBUSY_REG = 0;
    uint32_t DPC_TMEM_REG = 0;
};

// Dummy IMEM (RSP is recompiled, not emulated; RT64 doesn't read IMEM)
static uint8_t g_dummy_imem[0x1000] = {};

// checkInterrupts callback — no-op because ultramodern handles SP/DP completion
// via message queues (sp_complete/dp_complete in events.cpp), not via MI_INTR_REG.
static void wpj2_check_interrupts() {
    // No-op: ultramodern's events.cpp already sends SP/DP completion messages
    // to the game's message queues after send_dl returns.
}

// ----------------------------------------------------------------------------
// Impl
// ----------------------------------------------------------------------------
struct RT64RendererContext::Impl {
    uint8_t* rdram = nullptr;
#if defined(_WIN32)
    HWND window = nullptr;
#else
    SDL_Window* window = nullptr;
#endif
    bool developer_mode = false;

    HardwareRegs hw_regs;
    uint8_t header[0x40] = {};  // ROM header (0x40 bytes)

    std::unique_ptr<RT64::Application> app;
    RT64::Application::SetupResult setup_result = RT64::Application::SetupResult::Success;
    bool integer_scaling = true;  // default: integer scaling
    bool widescreen_applied = false;  // aspect configured for widescreen
    ultramodern::renderer::GraphicsApi graphics_api =
        ultramodern::renderer::GraphicsApi::Auto;
    bool valid_ = false;
    bool initialized = false;

    std::atomic<uint64_t> dl_count{0};
    std::atomic<uint64_t> screen_count{0};

    // Microcode bookkeeping for send_dl (graphics thread only). The game
    // ships two RSP graphics microcodes; the second one is only reachable
    // from the developer menu (SCENE SELECT, D-pad right) and is not in
    // RT64's database. Display lists sent with an unknown microcode are
    // interpreted with the last recognised one instead of crashing.
    bool has_known_ucode = false;
    uint32_t known_ucode_text = 0;
    uint32_t known_ucode_data = 0;
    bool has_unknown_ucode = false;
    uint32_t unknown_ucode_text = 0;
    uint32_t unknown_ucode_data = 0;
};

static bool g_launcher_integer_scaling = true;

// Display list capture requested by the developer tools.
static std::mutex g_capture_mutex;
static std::string g_capture_base;
static int g_capture_left = 0;
static int g_capture_index = 0;

static void capture_display_list(const OSTask* task, uint32_t dl_start, uint32_t dl_end,
                                 RT64::GBIUCode ucode) {
    std::string base;
    int index = 0;
    {
        std::lock_guard<std::mutex> lock(g_capture_mutex);
        if (g_capture_left <= 0) return;
        --g_capture_left;
        index = g_capture_index++;
        base = g_capture_base;
    }
    const std::string stem = base + "_" + std::to_string(index);
    std::string error;
    if (!wpj2::mem::dump(stem + ".bin", &error)) {
        fprintf(stderr, "[WPJ2/RT64] gfx capture failed: %s\n", error.c_str());
        return;
    }
    if (FILE* info = std::fopen((stem + ".txt").c_str(), "w")) {
        std::fprintf(info, "dl_start=0x%08X\ndl_end=0x%08X\ntype=%u\nflags=0x%X\n"
                           "ucode=0x%08X\nucode_data=0x%08X\nucode_data_size=0x%X\ngbi=%u\n",
                     dl_start, dl_end, unsigned(task->t.type), unsigned(task->t.flags),
                     uint32_t(task->t.ucode), uint32_t(task->t.ucode_data),
                     unsigned(task->t.ucode_data_size), unsigned(ucode));
        std::fclose(info);
    }
    fprintf(stderr, "[WPJ2/RT64] gfx capture %s (dl 0x%08X..0x%08X)\n", stem.c_str(), dl_start, dl_end);
}

RT64RendererContext::RT64RendererContext(uint8_t* rdram,
                                         ultramodern::renderer::WindowHandle window_handle,
                                         bool developer_mode)
    : pimpl_(std::make_unique<Impl>())
{
    pimpl_->rdram = rdram;
#if defined(_WIN32)
    pimpl_->window = window_handle.window;
#else
    pimpl_->window = window_handle;
#endif
    pimpl_->developer_mode = developer_mode;

#if defined(_WIN32)
    fprintf(stderr, "[WPJ2/RT64] Creating RT64 Application (rdram=%p, hwnd=%p)\n",
            (void*)rdram, (void*)window_handle.window);
#else
    fprintf(stderr, "[WPJ2/RT64] Creating RT64 Application (rdram=%p, window=%p)\n",
            (void*)rdram, (void*)window_handle);
#endif

    // Build the RT64 Core struct
    RT64::Application::Core core{};

    // Window
    core.window = pimpl_->window;

    // Memory
    core.HEADER = pimpl_->header;
    core.RDRAM  = rdram;
    core.DMEM   = dmem;  // librecomp's global dmem[] array
    core.IMEM   = g_dummy_imem;

    // MI interrupt register
    core.MI_INTR_REG = &pimpl_->hw_regs.MI_INTR_REG;

    // DPC registers (dummy — RT64 stores but doesn't read them internally)
    core.DPC_START_REG    = &pimpl_->hw_regs.DPC_START_REG;
    core.DPC_END_REG      = &pimpl_->hw_regs.DPC_END_REG;
    core.DPC_CURRENT_REG  = &pimpl_->hw_regs.DPC_CURRENT_REG;
    core.DPC_STATUS_REG   = &pimpl_->hw_regs.DPC_STATUS_REG;
    core.DPC_CLOCK_REG    = &pimpl_->hw_regs.DPC_CLOCK_REG;
    core.DPC_BUFBUSY_REG  = &pimpl_->hw_regs.DPC_BUFBUSY_REG;
    core.DPC_PIPEBUSY_REG = &pimpl_->hw_regs.DPC_PIPEBUSY_REG;
    core.DPC_TMEM_REG     = &pimpl_->hw_regs.DPC_TMEM_REG;

    // VI registers — map to ultramodern's ViRegs struct
    ultramodern::renderer::ViRegs* vi_regs = ultramodern::renderer::get_vi_regs();
    if (vi_regs != nullptr) {
        core.VI_STATUS_REG        = &vi_regs->VI_STATUS_REG;
        core.VI_ORIGIN_REG        = &vi_regs->VI_ORIGIN_REG;
        core.VI_WIDTH_REG         = &vi_regs->VI_WIDTH_REG;
        core.VI_INTR_REG          = &vi_regs->VI_INTR_REG;
        core.VI_V_CURRENT_LINE_REG = &vi_regs->VI_V_CURRENT_LINE_REG;
        core.VI_TIMING_REG        = &vi_regs->VI_TIMING_REG;
        core.VI_V_SYNC_REG        = &vi_regs->VI_V_SYNC_REG;
        core.VI_H_SYNC_REG        = &vi_regs->VI_H_SYNC_REG;
        core.VI_LEAP_REG          = &vi_regs->VI_LEAP_REG;
        core.VI_H_START_REG       = &vi_regs->VI_H_START_REG;
        core.VI_V_START_REG       = &vi_regs->VI_V_START_REG;
        core.VI_V_BURST_REG       = &vi_regs->VI_V_BURST_REG;
        core.VI_X_SCALE_REG       = &vi_regs->VI_X_SCALE_REG;
        core.VI_Y_SCALE_REG       = &vi_regs->VI_Y_SCALE_REG;
    } else {
        fprintf(stderr, "[WPJ2/RT64] WARNING: get_vi_regs() returned null — VI won't work\n");
    }

    // Interrupt callback
    core.checkInterrupts = wpj2_check_interrupts;

    // Create the application
    RT64::ApplicationConfiguration app_config{};
    app_config.appId = "wpj2-recomp";
    app_config.detectDataPath = false;
    app_config.useConfigurationFile = false;

    pimpl_->app = std::make_unique<RT64::Application>(core, app_config);

    // Automatic resolves to D3D12 on Windows and Vulkan elsewhere. Users can
    // force a backend with WPJ2_GRAPHICS_API=auto|d3d12|vulkan|metal.
    const char* api = std::getenv("WPJ2_GRAPHICS_API");
    if (api != nullptr) {
        if (std::strcmp(api, "d3d12") == 0 || std::strcmp(api, "D3D12") == 0) {
            pimpl_->app->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::D3D12;
        } else if (std::strcmp(api, "vulkan") == 0 || std::strcmp(api, "Vulkan") == 0) {
            pimpl_->app->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::Vulkan;
        } else if (std::strcmp(api, "metal") == 0 || std::strcmp(api, "Metal") == 0) {
            pimpl_->app->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::Metal;
        }
    }

    // The controls panel draws from RT64's present hook.
    controls_overlay::install();

    // Setup (creates the graphics device, swapchain, etc.)
    uint32_t thread_id = 0;  // Current thread ID — RT64 uses this for profiling
    pimpl_->setup_result = pimpl_->app->setup(thread_id);

    if (pimpl_->setup_result == RT64::Application::SetupResult::Success) {
        // Tell RT64 that RDRAM is extended (8MB+). librecomp allocates
        // 512MB of RDRAM via mmap, so addresses above 0x7FFFFF are valid.
        // Without this, RT64 rejects texture uploads from extended RDRAM.
        pimpl_->app->state->setExtendedRDRAM(true);

        pimpl_->valid_ = true;
        pimpl_->initialized = true;
        pimpl_->integer_scaling = g_launcher_integer_scaling;
        apply_display_config();
        controls_overlay::attach(pimpl_->app.get());
        fprintf(stderr, "[WPJ2/RT64] Application setup successful\n");
    } else {
        fprintf(stderr, "[WPJ2/RT64] Application setup FAILED (result=%d, api=%d)\n",
                (int)pimpl_->setup_result,
                (int)pimpl_->app->chosenGraphicsAPI);
        pimpl_->valid_ = false;
    }
}

RT64RendererContext::~RT64RendererContext() {
    fprintf(stderr, "[WPJ2/RT64] ~RendererContext (DLs=%lu, screens=%lu)\n",
            (unsigned long)pimpl_->dl_count.load(),
            (unsigned long)pimpl_->screen_count.load());
    // Application destructor handles cleanup
    pimpl_->app.reset();
}

bool RT64RendererContext::valid() {
    return pimpl_->valid_;
}

ultramodern::renderer::SetupResult RT64RendererContext::get_setup_result() const {
    switch (pimpl_->setup_result) {
        case RT64::Application::SetupResult::Success:
            return ultramodern::renderer::SetupResult::Success;
        case RT64::Application::SetupResult::DynamicLibrariesNotFound:
            return ultramodern::renderer::SetupResult::DynamicLibrariesNotFound;
        case RT64::Application::SetupResult::InvalidGraphicsAPI:
            return ultramodern::renderer::SetupResult::InvalidGraphicsAPI;
        case RT64::Application::SetupResult::GraphicsAPINotFound:
            return ultramodern::renderer::SetupResult::GraphicsAPINotFound;
        case RT64::Application::SetupResult::GraphicsDeviceNotFound:
            return ultramodern::renderer::SetupResult::GraphicsDeviceNotFound;
        default:
            return ultramodern::renderer::SetupResult::Success;
    }
}

ultramodern::renderer::GraphicsApi RT64RendererContext::get_chosen_api() const {
    if (!pimpl_->app) return pimpl_->graphics_api;

    switch (pimpl_->app->chosenGraphicsAPI) {
        case RT64::UserConfiguration::GraphicsAPI::D3D12:
            return ultramodern::renderer::GraphicsApi::D3D12;
        case RT64::UserConfiguration::GraphicsAPI::Vulkan:
            return ultramodern::renderer::GraphicsApi::Vulkan;
        case RT64::UserConfiguration::GraphicsAPI::Metal:
            return ultramodern::renderer::GraphicsApi::Metal;
        default:
            return ultramodern::renderer::GraphicsApi::Auto;
    }
}

bool RT64RendererContext::update_config(
    const ultramodern::renderer::GraphicsConfig&,
    const ultramodern::renderer::GraphicsConfig&)
{
    return true;
}

void RT64RendererContext::enable_instant_present() {
    // RT64 handles this internally via its present queue
}

void RT64RendererContext::send_dl(const OSTask* task) {
    uint64_t n = ++pimpl_->dl_count;

    if (!pimpl_->initialized || !pimpl_->app) {
        if (n <= 3) {
            fprintf(stderr, "[WPJ2/RT64] send_dl #%lu: SKIPPED (not initialized)\n",
                    (unsigned long)n);
        }
        return;
    }

    // The display list is in RDRAM at task->t.data_ptr (virtual address).
    // RT64's processDisplayLists expects the RDRAM-relative byte offset.
    // In recomp mode, virtual address 0x80XXXXXX maps to RDRAM offset
    // (vaddr - 0x80000000). RT64's loadUCodeGBI masks with 0xFFFFF8 which
    // also strips the 0x80 prefix, so we can pass the raw virtual address.
    uint32_t dl_start = (uint32_t)task->t.data_ptr - 0x80000000;
    uint32_t dl_end = dl_start + task->t.data_size;

    // Only log the first 3 display lists to avoid console spam.
    if (n <= 3) {
        fprintf(stderr, "[WPJ2/RT64] send_dl #%lu: type=%u start=0x%08X end=0x%08X size=%u\n",
                (unsigned long)n, task->t.type, dl_start, dl_end, task->t.data_size);
    }

    // Tell RT64 which GBI (F3D/F3DEX/F3DEX2) to use by reading the ucode
    // data from RDRAM. RT64 hashes the ucode to identify the microcode type.
    // Without this, hleGBI is null and the HLE display list parser crashes.
    // loadUCodeGBI is idempotent — it only re-detects when the ucode changes.
    uint32_t ucode_addr = (uint32_t)task->t.ucode;
    uint32_t ucode_data_addr = (uint32_t)task->t.ucode_data;
    RT64::Interpreter* interpreter = pimpl_->app->interpreter.get();
    const bool known_unknown = pimpl_->has_unknown_ucode &&
                               pimpl_->unknown_ucode_text == ucode_addr &&
                               pimpl_->unknown_ucode_data == ucode_data_addr;
    if (!known_unknown) {
        interpreter->loadUCodeGBI(ucode_addr, ucode_data_addr, true);
        if (interpreter->hleGBI != nullptr) {
            pimpl_->has_known_ucode = true;
            pimpl_->known_ucode_text = ucode_addr;
            pimpl_->known_ucode_data = ucode_data_addr;
        } else {
            fprintf(stderr, "[WPJ2/RT64] Unsupported RSP microcode (text 0x%08X, data 0x%08X): "
                            "drawing its display lists with the last supported one\n",
                    ucode_addr, ucode_data_addr);
            pimpl_->has_unknown_ucode = true;
            pimpl_->unknown_ucode_text = ucode_addr;
            pimpl_->unknown_ucode_data = ucode_data_addr;
        }
    }
    if (interpreter->hleGBI == nullptr || known_unknown) {
        if (!pimpl_->has_known_ucode) {
            return;  // nothing safe to interpret this display list with
        }
        interpreter->loadUCodeGBI(pimpl_->known_ucode_text, pimpl_->known_ucode_data, true);
        if (interpreter->hleGBI == nullptr) {
            return;
        }
    }

    // processDisplayLists(memory, dlStartAddress, dlEndAddress, isHLE)
    // isHLE=true: RT64 interprets GBI display list commands (F3D/F3DEX2)
    // isHLE=false: RT64 interprets raw RDP commands (NOT what we want —
    //   the RSP graphics microcode is not recompiled, so the display list
    //   is still in GBI format, not RDP format)
    capture_display_list(task, dl_start, dl_end, interpreter->hleGBI->ucode);

    // Widescreen and high-resolution text edits (see dl_pass.cpp).
    if (pimpl_->widescreen_applied != widescreen::enabled()) {
        apply_display_config();
    }
    const uint32_t start =
        dl_pass::prepare(pimpl_->rdram, dl_start, dl_end, widescreen::margin(), hd_text::enabled());
    // While the controls panel is open RT64 holds the last frame (its debugger
    // pause) and drops what the game still sends before it stops.
    const bool paused = controls_overlay::visible();
    pimpl_->app->state->debuggerInspector.paused = paused;
    pimpl_->app->processDisplayLists(pimpl_->rdram, start, start == dl_start ? dl_end : 0, true);
    if (!paused) controls_overlay::note_frame();
}

void RT64RendererContext::update_screen() {
    uint64_t n = ++pimpl_->screen_count;

    if (!pimpl_->initialized || !pimpl_->app) {
        return;
    }

    if (n <= 3 || (n % 60) == 0) {
        fprintf(stderr, "[WPJ2/RT64] update_screen #%lu\n", (unsigned long)n);
    }

    // Paused, RT64 presents the last frame again on every screen update, so the
    // controls panel drawn by its present hook stays up to date.
    pimpl_->app->state->debuggerInspector.paused = controls_overlay::visible();
    pimpl_->app->updateScreen();
}

void RT64RendererContext::shutdown() {
    fprintf(stderr, "[WPJ2/RT64] shutdown\n");
    pimpl_->app.reset();
    pimpl_->initialized = false;
}

uint32_t RT64RendererContext::get_display_framerate() const {
    if (pimpl_->app && pimpl_->app->appWindow) {
        return pimpl_->app->appWindow->getRefreshRate();
    }
    return 60;
}

float RT64RendererContext::get_resolution_scale() const {
    return 1.0f;
}

bool RT64RendererContext::toggle_scaling() {
    if (!pimpl_->initialized || !pimpl_->app) {
        return pimpl_->integer_scaling;
    }
    pimpl_->integer_scaling = !pimpl_->integer_scaling;
    apply_display_config();
    return pimpl_->integer_scaling;
}

void RT64RendererContext::set_scaling(bool integer_scaling) {
    const bool changed = pimpl_->integer_scaling != integer_scaling;
    pimpl_->integer_scaling = integer_scaling;
    if (changed && pimpl_->initialized && pimpl_->app) {
        apply_display_config();
    }
}

// Integer: render at the largest whole multiple of 240 lines that fits the
// window. Stretch: render at 1x. The picture keeps the game's 4:3 unless
// widescreen is on (or in stretch mode), where it expands to the window's
// shape: RT64 widens 3D on its own and the widescreen pass widens the 2D.
void RT64RendererContext::apply_display_config() {
    if (!pimpl_->initialized || !pimpl_->app) return;
    auto& cfg = pimpl_->app->userConfig;
    const bool wide = widescreen::enabled();
    cfg.resolution = pimpl_->integer_scaling ? RT64::UserConfiguration::Resolution::WindowIntegerScale
                                             : RT64::UserConfiguration::Resolution::Original;
    cfg.aspectRatio = (wide || !pimpl_->integer_scaling) ? RT64::UserConfiguration::AspectRatio::Expand
                                                         : RT64::UserConfiguration::AspectRatio::Original;
    cfg.extAspectRatio = wide ? RT64::UserConfiguration::AspectRatio::Expand
                              : RT64::UserConfiguration::AspectRatio::Original;
    pimpl_->widescreen_applied = wide;
    fprintf(stderr, "[WPJ2/RT64] Scaling: %s, picture: %s\n",
            pimpl_->integer_scaling ? "integer" : "stretch", wide ? "widescreen" : "4:3");
    // discardFBs=false avoids flicker.
    pimpl_->app->updateUserConfig(false);
}

// Global pointer to the active renderer context, set in the constructor.
// Used by main.cpp's keyboard handler to toggle scaling mode.
static wpj2::RT64RendererContext* g_active_renderer = nullptr;

std::unique_ptr<ultramodern::renderer::RendererContext>
create_rt64_render_context(uint8_t* rdram,
                           ultramodern::renderer::WindowHandle window_handle,
                           bool developer_mode)
{
    // The renderer is created with the game's RDRAM base; host-side hooks
    // (mouse, developer tools) read and write game memory through it.
    wpj2::mem::set_rdram(rdram);
    auto ctx = std::make_unique<RT64RendererContext>(rdram, window_handle, developer_mode);
    g_active_renderer = ctx.get();
    return ctx;
}

// Called from main.cpp to toggle scaling. Returns true if integer, false if stretch.
bool toggle_renderer_scaling() {
    if (g_active_renderer) {
        return g_active_renderer->toggle_scaling();
    }
    return true;
}

void request_gfx_capture(const std::string& base_path, int count) {
    std::lock_guard<std::mutex> lock(g_capture_mutex);
    g_capture_base = base_path;
    g_capture_left = count;
    g_capture_index = 0;
}

void set_renderer_scaling(bool integer_scaling) {
    g_launcher_integer_scaling = integer_scaling;
    if (g_active_renderer) {
        g_active_renderer->set_scaling(integer_scaling);
    }
}

} // namespace wpj2
