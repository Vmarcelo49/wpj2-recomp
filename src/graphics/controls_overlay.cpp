#include "controls_overlay.hpp"

#include "controls_panel.hpp"
#include "painter.hpp"
#include "theme.hpp"

#include "hle/rt64_application.h"
#include "rhi/rt64_render_hooks.h"

#include "imgui/imgui.h"
// Volk must be included before the ImGui Vulkan backend.
#include "plume_vulkan.h"
#include "imgui/backends/imgui_impl_vulkan.h"
#if defined(_WIN32)
#include "plume_d3d12.h"
#include "imgui/backends/imgui_impl_dx12.h"
#endif

#include "ultramodern/ultramodern.hpp"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <mutex>

// Static Roboto faces (scripts/generate_overlay_fonts.py), embedded by CMake.
extern "C" {
extern const unsigned char wpj2_overlay_font_regular[];
extern const size_t wpj2_overlay_font_regular_size;
extern const unsigned char wpj2_overlay_font_bold[];
extern const size_t wpj2_overlay_font_bold_size;
}

namespace wpj2::controls_overlay {

namespace {

using GraphicsAPI = RT64::UserConfiguration::GraphicsAPI;

constexpr const char* kFooter = "Press Esc or F1 to close this panel. The game is paused while it is open.";

std::atomic<bool> g_visible{false};
std::atomic<bool> g_available{false};
std::atomic<bool> g_frame_seen{false};

// ImGui state on RT64's device. It is created on the graphics thread, used on
// RT64's present thread and only torn down by RT64's deinit hook; the mutex
// keeps those apart. It is never freed at exit: by then RT64 may already have
// destroyed the device it lives on.
struct Backend {
    RT64::Application* app = nullptr;
    GraphicsAPI api = GraphicsAPI::Automatic;
    ImGuiContext* context = nullptr;

    VkDevice vk_device = VK_NULL_HANDLE;
    VkRenderPass vk_render_pass = VK_NULL_HANDLE;
    VkDescriptorPool vk_descriptor_pool = VK_NULL_HANDLE;
    VkQueue vk_queue = VK_NULL_HANDLE;
    std::mutex* vk_queue_mutex = nullptr;
#if defined(_WIN32)
    std::unique_ptr<plume::RenderDescriptorSet> d3d_font_descriptor;
#endif

    // Faces rasterized at the panel's current pixel size.
    int body_px = 0;
    int caption_px = 0;
    bool font_texture = false;
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* caption = nullptr;
};

std::mutex g_backend_mutex;
Backend* g_backend = nullptr;

// The shared Painter drawn into an ImGui draw list.
class ImGuiPainter final : public ui::Painter {
public:
    ImGuiPainter(ImDrawList& list, const Backend& backend) : list_(list), backend_(backend) {}

    float line_height(ui::FontId id) const override {
        const Face f = face(id);
        return (f.font->Ascent - f.font->Descent) * (f.px / f.font->FontSize) / scale();
    }

    float text_width(ui::FontId id, std::string_view text) const override {
        const Face f = face(id);
        return f.font->CalcTextSizeA(f.px, FLT_MAX, 0.0f, text.data(), text.data() + text.size()).x /
               scale();
    }

    void text(ui::FontId id, float x, float y, std::string_view text, SDL_Color color) override {
        if (color.a == 0 || text.empty()) return;
        const Face f = face(id);
        const SDL_FPoint at = to_screen(x, y);
        // Whole pixels, like the launcher, so the text stays crisp.
        list_.AddText(f.font, f.px, ImVec2(std::round(at.x), std::round(at.y)),
                      IM_COL32(color.r, color.g, color.b, color.a), text.data(),
                      text.data() + text.size());
    }

protected:
    void triangles(const SDL_Vertex* vertices, int vertex_count, const int* indices,
                   int index_count) override {
        list_.PrimReserve(index_count, vertex_count);
        const ImVec2 uv = ImGui::GetIO().Fonts->TexUvWhitePixel;
        const unsigned int base = list_._VtxCurrentIdx;
        for (int i = 0; i < vertex_count; ++i) {
            const SDL_Vertex& v = vertices[i];
            list_.PrimWriteVtx(ImVec2(v.position.x, v.position.y), uv,
                               IM_COL32(v.color.r, v.color.g, v.color.b, v.color.a));
        }
        for (int i = 0; i < index_count; ++i) {
            list_.PrimWriteIdx(static_cast<ImDrawIdx>(base + static_cast<unsigned int>(indices[i])));
        }
    }

private:
    struct Face {
        ImFont* font;
        float px;
    };

    // The faces are baked at the panel's scale; Title (unused here) reuses
    // Bold at twice the size.
    Face face(ui::FontId id) const {
        switch (id) {
            case ui::FontId::Bold: return {backend_.bold, std::round(18.0f * scale())};
            case ui::FontId::Caption: return {backend_.caption, std::round(14.0f * scale())};
            case ui::FontId::Title: return {backend_.bold, std::round(36.0f * scale())};
            case ui::FontId::Body:
            default: return {backend_.regular, std::round(18.0f * scale())};
        }
    }

    ImDrawList& list_;
    const Backend& backend_;
};

ImFont* add_font(const unsigned char* data, size_t size, int px) {
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;
    config.OversampleH = 2;
    config.OversampleV = 1;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data),
                                                      static_cast<int>(size),
                                                      static_cast<float>(px), &config);
}

// Bakes the faces for the panel's scale and uploads the atlas. Runs on the
// present thread, between frames: the previous frame has finished on the GPU.
void update_fonts(Backend& b, float scale) {
    const int body_px = std::max(6, static_cast<int>(std::lround(18.0f * scale)));
    const int caption_px = std::max(6, static_cast<int>(std::lround(14.0f * scale)));
    if (b.font_texture && body_px == b.body_px && caption_px == b.caption_px) return;

    if (b.font_texture) {
        if (b.api == GraphicsAPI::Vulkan) {
            ImGui_ImplVulkan_DestroyFontsTexture();
        }
#if defined(_WIN32)
        else if (b.api == GraphicsAPI::D3D12) {
            ImGui_ImplDX12_InvalidateDeviceObjects();
        }
#endif
        b.font_texture = false;
    }

    ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
    atlas.Clear();
    atlas.Flags |= ImFontAtlasFlags_NoMouseCursors;
    b.regular = add_font(wpj2_overlay_font_regular, wpj2_overlay_font_regular_size, body_px);
    b.bold = add_font(wpj2_overlay_font_bold, wpj2_overlay_font_bold_size, body_px);
    b.caption = add_font(wpj2_overlay_font_regular, wpj2_overlay_font_regular_size, caption_px);
    b.body_px = body_px;
    b.caption_px = caption_px;

    if (b.api == GraphicsAPI::Vulkan) {
        // The upload submits to the swap chain's queue, which RT64's threads
        // share: hold the queue's lock like plume does.
        std::unique_lock<std::mutex> lock;
        if (b.vk_queue_mutex != nullptr) lock = std::unique_lock<std::mutex>(*b.vk_queue_mutex);
        ImGui_ImplVulkan_CreateFontsTexture();
    }
    // D3D12 rebuilds its device objects, the font texture included, in NewFrame.
    b.font_texture = true;
}

bool create_vulkan(Backend& b) {
    auto* device = static_cast<plume::VulkanDevice*>(b.app->device.get());
    const auto* swap_chain = static_cast<const plume::VulkanSwapChain*>(b.app->swapChain.get());
    if (device == nullptr || swap_chain == nullptr || swap_chain->commandQueue == nullptr) return false;

    ImGui_ImplVulkan_LoadFunctions(
        [](const char* name, void* instance) {
            return vkGetInstanceProcAddr(*reinterpret_cast<VkInstance*>(instance), name);
        },
        &device->renderInterface->instance);

    b.vk_device = device->vk;
    b.vk_render_pass = plume::VulkanGraphicsPipeline::createRenderPass(
        device, &swap_chain->pickedSurfaceFormat.format, 1, VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT);

    // One combined image sampler for the font atlas. It is freed and
    // allocated again whenever the atlas is rebuilt for a new window size.
    VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    if (b.vk_render_pass == VK_NULL_HANDLE ||
        vkCreateDescriptorPool(b.vk_device, &pool_info, nullptr, &b.vk_descriptor_pool) != VK_SUCCESS) {
        return false;
    }

    b.vk_queue = swap_chain->commandQueue->queue->vk;
    b.vk_queue_mutex = swap_chain->commandQueue->queue->mutex.get();

    ImGui_ImplVulkan_InitInfo info{};
    info.Instance = device->renderInterface->instance;
    info.PhysicalDevice = device->physicalDevice;
    info.Device = b.vk_device;
    info.QueueFamily = swap_chain->commandQueue->familyIndex;
    info.Queue = b.vk_queue;
    info.DescriptorPool = b.vk_descriptor_pool;
    info.RenderPass = b.vk_render_pass;
    info.Subpass = 0;
    info.MinImageCount = 2;
    info.ImageCount = 2;
    info.CheckVkResultFn = [](VkResult result) {
        if (result != VK_SUCCESS) fprintf(stderr, "[WPJ2/Controls] Vulkan error %d\n", static_cast<int>(result));
    };
    return ImGui_ImplVulkan_Init(&info);
}

#if defined(_WIN32)
bool create_d3d12(Backend& b) {
    auto* device = static_cast<plume::D3D12Device*>(b.app->device.get());
    const auto* swap_chain = static_cast<const plume::D3D12SwapChain*>(b.app->swapChain.get());
    if (device == nullptr || swap_chain == nullptr) return false;

    plume::RenderDescriptorRange range(plume::RenderDescriptorRangeType::TEXTURE, 0, 1);
    b.d3d_font_descriptor = device->createDescriptorSet(plume::RenderDescriptorSetDesc(&range, 1));
    auto* descriptor = static_cast<plume::D3D12DescriptorSet*>(b.d3d_font_descriptor.get());
    const D3D12_CPU_DESCRIPTOR_HANDLE cpu =
        device->viewHeapAllocator->getCPUHandleAt(descriptor->viewAllocation.offset);
    const D3D12_GPU_DESCRIPTOR_HANDLE gpu =
        device->viewHeapAllocator->getGPUHandleAt(descriptor->viewAllocation.offset);
    return ImGui_ImplDX12_Init(device->d3d, 2, swap_chain->nativeFormat, device->viewHeapAllocator->heap,
                               cpu, gpu);
}
#endif

void init_hook(plume::RenderInterface*, plume::RenderDevice*) {}

void draw_hook(plume::RenderCommandList* command_list, plume::RenderFramebuffer* framebuffer) {
    if (!g_visible.load()) return;
    std::lock_guard<std::mutex> lock(g_backend_mutex);
    Backend* b = g_backend;
    if (b == nullptr || command_list == nullptr || framebuffer == nullptr) return;

    const float width = static_cast<float>(framebuffer->getWidth());
    const float height = static_cast<float>(framebuffer->getHeight());
    if (width < 1.0f || height < 1.0f) return;

    ImGui::SetCurrentContext(b->context);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(width, height);
    io.DeltaTime = 1.0f / 60.0f;

    // The panel is laid out on the launcher's 960x600 canvas, scaled to fit.
    const float scale = std::min(width / ui::kDesignW, height / ui::kDesignH);
    update_fonts(*b, scale);

    if (b->api == GraphicsAPI::Vulkan) {
        ImGui_ImplVulkan_NewFrame();
    }
#if defined(_WIN32)
    else if (b->api == GraphicsAPI::D3D12) {
        ImGui_ImplDX12_NewFrame();
    }
#endif
    ImGui::NewFrame();

    ImGuiPainter painter(*ImGui::GetForegroundDrawList(), *b);
    painter.set_view(1.0f, 0.0f, 0.0f);
    painter.rect(0.0f, 0.0f, width, height, ui::alpha(ui::pal::black, 140));
    painter.set_view(scale, std::floor((width - ui::kDesignW * scale) * 0.5f),
                     std::floor((height - ui::kDesignH * scale) * 0.5f));
    ui::draw_controls_panel(painter, kFooter);

    ImGui::Render();
    ImDrawData* draw_data = ImGui::GetDrawData();
    if (draw_data == nullptr) return;
    if (b->api == GraphicsAPI::Vulkan) {
        auto* list = static_cast<plume::VulkanCommandList*>(command_list);
        ImGui_ImplVulkan_RenderDrawData(draw_data, list->vk);
    }
#if defined(_WIN32)
    else if (b->api == GraphicsAPI::D3D12) {
        auto* list = static_cast<plume::D3D12CommandList*>(command_list);
        list->checkDescriptorHeaps();
        ImGui_ImplDX12_RenderDrawData(draw_data, list->d3d);
    }
#endif
}

// Only reached through RT64::Application::end(), after RT64's queues stopped.
void deinit_hook() {
    std::lock_guard<std::mutex> lock(g_backend_mutex);
    Backend* b = g_backend;
    if (b == nullptr) return;
    g_backend = nullptr;
    g_available.store(false);
    ImGui::SetCurrentContext(b->context);
    if (b->api == GraphicsAPI::Vulkan) {
        ImGui_ImplVulkan_Shutdown();
        if (b->vk_descriptor_pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(b->vk_device, b->vk_descriptor_pool, nullptr);
        if (b->vk_render_pass != VK_NULL_HANDLE) vkDestroyRenderPass(b->vk_device, b->vk_render_pass, nullptr);
    }
#if defined(_WIN32)
    else if (b->api == GraphicsAPI::D3D12) {
        ImGui_ImplDX12_Shutdown();
    }
#endif
    ImGui::DestroyContext(b->context);
    delete b;
}

} // namespace

void install() {
    RT64::SetRenderHooks(&init_hook, &draw_hook, &deinit_hook);
}

bool attach(RT64::Application* app) {
    std::lock_guard<std::mutex> lock(g_backend_mutex);
    if (g_backend != nullptr || app == nullptr) return g_backend != nullptr;

    auto b = std::make_unique<Backend>();
    b->app = app;
    b->api = app->chosenGraphicsAPI;
    b->context = ImGui::CreateContext();
    ImGui::SetCurrentContext(b->context);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;

    bool ok = false;
    if (b->api == GraphicsAPI::Vulkan) {
        ok = create_vulkan(*b);
    }
#if defined(_WIN32)
    else if (b->api == GraphicsAPI::D3D12) {
        ok = create_d3d12(*b);
    }
#endif
    if (!ok) {
        // Leave whatever was created: RT64 owns the device and tears it down.
        fprintf(stderr, "[WPJ2/Controls] controls panel unavailable on this graphics API\n");
        ImGui::DestroyContext(b->context);
        return false;
    }

    g_backend = b.release();
    g_available.store(true);
    fprintf(stderr, "[WPJ2/Controls] controls panel ready (Esc or F1)\n");
    return true;
}

void note_frame() {
    g_frame_seen.store(true);
}

bool visible() {
    return g_visible.load();
}

void set_visible(bool visible) {
    // Until the game has drawn a frame there is nothing for RT64 to hold on
    // screen behind the panel.
    if (visible && (!g_available.load() || !g_frame_seen.load())) return;
    if (g_visible.exchange(visible) == visible) return;
    ultramodern::set_game_paused(visible);
    fprintf(stderr, "[WPJ2/Controls] panel %s\n", visible ? "open, game paused" : "closed, game resumed");
}

void toggle() {
    set_visible(!visible());
}

} // namespace wpj2::controls_overlay
