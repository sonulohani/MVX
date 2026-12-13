// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "NativeApp.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <mvx/core/Image.hpp>
#include <mvx/glfw/Glfw.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/rhi/Native.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

#ifdef MVX_EXAMPLES_UI_IMGUI
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <mvx/imgui/ImGui.hpp>
#endif

namespace mvx::examples {

namespace {
constexpr int kMaxFlushFrames = 16;   // extra frames to wait for an asynchronous screenshot readback

} // namespace

#ifdef MVX_EXAMPLES_UI_IMGUI
void checkVk(VkResult r)
{
    if (r != VK_SUCCESS)
        std::fprintf(stderr, "[example] Vulkan call failed (%d)\n", int(r));
}

/// Dear ImGui drawn with ImGui_ImplVulkan into a window-sized texture owned by MVX. The texture is later
/// blitted to the swap chain (glfw::WindowSurface::endFrame), so no backend changes are needed: ImGui
/// only needs the VkDevice/queue, a VkRenderPass compatible with that texture, and a command buffer in
/// recording state outside any render pass (the swap chain frame's, from rhi::nativeCommandBuffer).
struct ImGuiLayer {
    GraphicsContext* gfx = nullptr;
    VkDevice device = VK_NULL_HANDLE;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    rhi::NativeImageInfo compositeInfo;
    RhiPtr<rhi::Texture> composite;
    std::unique_ptr<imgui::TextureView> view;
    std::unique_ptr<imgui::TextureView> view2;   // second 3D view (AppOptions::secondView)
    bool wantView2 = false;
    bool backendReady = false;

    bool init(GraphicsContext& g, GLFWwindow* window)
    {
        gfx = &g;
        const rhi::NativeDeviceInfo nd = rhi::nativeDevice(*g.rhi());
        device = nd.device;

        VkAttachmentDescription color{};
        color.format = VK_FORMAT_B8G8R8A8_UNORM;   // rhi::Texture::BGRA8
        color.samples = VK_SAMPLE_COUNT_1_BIT;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        color.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;   // the blit to the swap chain reads it next
        const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        std::array<VkSubpassDependency, 2> deps{};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;   // MVX's view render + the sampling barrier, previous blit
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[0].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;   // the blit
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        VkRenderPassCreateInfo rpci{};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 1;
        rpci.pAttachments = &color;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        rpci.dependencyCount = std::uint32_t(deps.size());
        rpci.pDependencies = deps.data();
        if (vkCreateRenderPass(device, &rpci, nullptr, &renderPass) != VK_SUCCESS)
            return false;

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::StyleColorsDark();
        ImGui_ImplGlfw_InitForVulkan(window, true);

        ImGui_ImplVulkan_InitInfo ii{};
        ii.ApiVersion = VK_API_VERSION_1_1;
        ii.Instance = nd.instance;
        ii.PhysicalDevice = nd.physicalDevice;
        ii.Device = nd.device;
        ii.QueueFamily = nd.queueFamilyIndex;
        ii.Queue = nd.queue;
        ii.DescriptorPoolSize = 64;
        ii.MinImageCount = 2;
        ii.ImageCount = 8;   // >= MVX frames in flight: the backend rings its vertex buffers by this
        ii.PipelineInfoMain.RenderPass = renderPass;
        ii.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        ii.CheckVkResultFn = checkVk;
        backendReady = ImGui_ImplVulkan_Init(&ii);
        view = imgui::TextureView::create(g);
        if (wantView2)
            view2 = imgui::TextureView::create(g);
        return backendReady && view && (!wantView2 || view2);
    }

    /// (Re)creates the composite texture + framebuffer. The caller made the device idle.
    bool resize(Size size)
    {
        if (framebuffer)
            vkDestroyFramebuffer(device, framebuffer, nullptr);
        framebuffer = VK_NULL_HANDLE;
        composite.reset();
        composite = adopt(gfx->rhi()->newTexture(rhi::Texture::BGRA8, size, 1, rhi::Texture::RenderTarget));
        if (!composite->create())
            return false;
        compositeInfo = rhi::nativeImage(*composite);
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = renderPass;
        fci.attachmentCount = 1;
        fci.pAttachments = &compositeInfo.view;
        fci.width = std::uint32_t(size.width());
        fci.height = std::uint32_t(size.height());
        fci.layers = 1;
        return vkCreateFramebuffer(device, &fci, nullptr, &framebuffer) == VK_SUCCESS;
    }

    /// Records the ImGui draw data into `cb` (outside a render pass); leaves `composite` ready to blit.
    void record(rhi::CommandBuffer& cb)
    {
        const VkCommandBuffer vcb = rhi::nativeCommandBuffer(cb);
        view->prepare(vcb);   // the 3D view becomes sampleable
        if (view2)
            view2->prepare(vcb);
        const VkClearValue clear{{{0.07f, 0.07f, 0.08f, 1.0f}}};
        VkRenderPassBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        bi.renderPass = renderPass;
        bi.framebuffer = framebuffer;
        bi.renderArea = {{0, 0}, {compositeInfo.width, compositeInfo.height}};
        bi.clearValueCount = 1;
        bi.pClearValues = &clear;
        vkCmdBeginRenderPass(vcb, &bi, VK_SUBPASS_CONTENTS_INLINE);
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), vcb);
        vkCmdEndRenderPass(vcb);
        rhi::setTextureLayout(*composite, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }

    void shutdown()
    {
        if (view)
            view->setTexture(nullptr);
        view.reset();
        if (view2)
            view2->setTexture(nullptr);
        view2.reset();
        if (backendReady) {
            ImGui_ImplVulkan_Shutdown();
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
            backendReady = false;
        }
        if (framebuffer)
            vkDestroyFramebuffer(device, framebuffer, nullptr);
        framebuffer = VK_NULL_HANDLE;
        composite.reset();
        if (renderPass)
            vkDestroyRenderPass(device, renderPass, nullptr);
        renderPass = VK_NULL_HANDLE;
    }
};
#endif

struct NativeApp::Impl {
    AppOptions opt;
    std::vector<std::string> positional;
    std::string screenshotPath;
    int screenshotFrames = 5;
    std::string help;

    GLFWwindow* window = nullptr;
    bool glfwReady = false;
    Scene scene;
    std::unique_ptr<Engine> engine;
    std::unique_ptr<Engine> engine2;   // AppOptions::secondViewOwnEngine
    std::unique_ptr<glfw::WindowSurface> surface;
    std::unique_ptr<glfw::OrbitInput> input;
    std::unique_ptr<OffscreenTarget> viewTarget;
    int sampleCount = 1;
#ifdef MVX_EXAMPLES_UI_IMGUI
    ImGuiLayer ui;
    Size compositeSize;
#endif

    Entity camera;
    CameraComponent cameraComponent;
    OrbitCamera orbit;
    std::array<double, 6> appliedOrbit{};   // last orbit state written to the camera
    bool orbitApplied = false;

    // second view (AppOptions::secondView, ImGui mode only)
    bool second = false;
    std::unique_ptr<OffscreenTarget> viewTarget2;
    Entity camera2;
    OrbitCamera orbit2;
    std::array<double, 6> appliedOrbit2{};
    bool orbitApplied2 = false;
    Size viewPx2;
    Point viewOriginPx2;
    static constexpr int kViewGap = 4;   // framebuffer pixels between the two views

    Size fb;                  // framebuffer pixels
    double scaleX = 1, scaleY = 1;   // framebuffer pixels per logical pixel
    Size viewPx;              // 3D view size in framebuffer pixels
    Point viewOriginPx;       // top-left of the 3D view in framebuffer pixels
    std::vector<int> keys;    // queued by the GLFW key callback

    // pointer state
    bool dragInView = false, prevDown = false;
    int dragView = 0;   // which view the current drag steers (0, or 1 with a second view)
    bool captured = false;              // a Callbacks::onPointerPress took the pointer
    int captureButton = 0, captureView = 0;
    std::array<bool, 3> buttonWasDown{};
    std::array<bool, 3> pressed{};
    std::array<double, 3> pressX{}, pressY{};

    [[nodiscard]] static constexpr bool hasUi() noexcept { return Ui::available(); }

    void applyOrbit(bool force)
    {
        const std::array<double, 6> now{orbit.azimuth(), orbit.elevation(), orbit.distance(),
                                        orbit.target().x, orbit.target().y, orbit.target().z};
        if (!force && orbitApplied && now == appliedOrbit)
            return;
        orbit.apply(scene, camera);
        appliedOrbit = now;
        orbitApplied = true;
    }

    void applyOrbit2()
    {
        const std::array<double, 6> now{orbit2.azimuth(), orbit2.elevation(), orbit2.distance(),
                                        orbit2.target().x, orbit2.target().y, orbit2.target().z};
        if (orbitApplied2 && now == appliedOrbit2)
            return;
        orbit2.apply(scene, camera2);
        appliedOrbit2 = now;
        orbitApplied2 = true;
    }

    void updateMetrics()
    {
        int ww = 0, wh = 0;
        glfwGetWindowSize(window, &ww, &wh);
        fb = surface->framebufferSize();
        scaleX = ww > 0 ? double(fb.width()) / ww : 1.0;
        scaleY = wh > 0 ? double(fb.height()) / wh : 1.0;
        int panel = hasUi() ? int(std::lround(opt.panelWidth * scaleX)) : 0;
        panel = std::clamp(panel, 0, std::max(0, fb.width() - 64));
        viewOriginPx = Point(panel, 0);
        viewPx = Size(std::max(1, fb.width() - panel), std::max(1, fb.height()));
        if (second) {
            const int total = viewPx.width();
            const int w0 = std::max(1, (total - kViewGap) / 2);
            viewPx = Size(w0, viewPx.height());
            viewOriginPx2 = Point(panel + w0 + kViewGap, 0);
            viewPx2 = Size(std::max(1, total - kViewGap - w0), viewPx.height());
        }
    }

    void waitIdle()
    {
        const auto nd = rhi::nativeDevice(*engine->graphics().rhi());
        vkDeviceWaitIdle(nd.device);
    }

    /// Recreates the composite / view targets after a resize. Returns true when the view size changed.
    bool ensureTargets()
    {
        bool viewChanged = false;
#ifdef MVX_EXAMPLES_UI_IMGUI
        if (fb != compositeSize) {
            waitIdle();
            if (!ui.resize(fb))
                std::fprintf(stderr, "[example] could not create the composite texture\n");
            compositeSize = fb;
        }
#endif
        if (!viewTarget || viewTarget->size() != viewPx) {
            waitIdle();
#ifdef MVX_EXAMPLES_UI_IMGUI
            if (ui.view)
                ui.view->setTexture(nullptr);
#endif
            viewTarget.reset();
            auto t = OffscreenTarget::create(engine->graphics(), viewPx, rhi::Texture::RGBA8, sampleCount);
            if (!t && sampleCount > 1) {
                std::fprintf(stderr, "[example] %dx MSAA unavailable, falling back to 1 sample\n", sampleCount);
                sampleCount = 1;
                t = OffscreenTarget::create(engine->graphics(), viewPx, rhi::Texture::RGBA8, 1);
            }
            if (t)
                viewTarget = std::move(t).value();
            else
                std::fprintf(stderr, "[example] view target: %s\n", t.error().message.c_str());
#ifdef MVX_EXAMPLES_UI_IMGUI
            if (ui.view && viewTarget)
                ui.view->setTexture(viewTarget->colorTexture());
#endif
            viewChanged = true;
        }
        if (second && (!viewTarget2 || viewTarget2->size() != viewPx2)) {
            waitIdle();
#ifdef MVX_EXAMPLES_UI_IMGUI
            if (ui.view2)
                ui.view2->setTexture(nullptr);
#endif
            viewTarget2.reset();
            auto t = OffscreenTarget::create(engine->graphics(), viewPx2, rhi::Texture::RGBA8, sampleCount);
            if (!t && sampleCount > 1)
                t = OffscreenTarget::create(engine->graphics(), viewPx2, rhi::Texture::RGBA8, 1);
            if (t)
                viewTarget2 = std::move(t).value();
            else
                std::fprintf(stderr, "[example] second view target: %s\n", t.error().message.c_str());
#ifdef MVX_EXAMPLES_UI_IMGUI
            if (ui.view2 && viewTarget2)
                ui.view2->setTexture(viewTarget2->colorTexture());
#endif
            viewChanged = true;
        }
        return viewChanged;
    }

    void updateTitle() const
    {
        std::string t = opt.title;
        if (!hasUi() && !help.empty())
            t += "  |  " + help;
        glfwSetWindowTitle(window, t.c_str());
    }

    static void keyCallback(GLFWwindow* w, int key, int, int action, int)
    {
        auto* self = static_cast<Impl*>(glfwGetWindowUserPointer(w));
        if (!self || (action != GLFW_PRESS && action != GLFW_REPEAT))
            return;
        self->keys.push_back(key);
    }
};

// ------------------------------------------------------------------ NativeApp --

NativeApp::NativeApp(AppOptions options) : m(std::make_unique<Impl>())
{
    m->opt = std::move(options);
}

NativeApp::~NativeApp()
{
    if (m->engine)
        m->waitIdle();
#ifdef MVX_EXAMPLES_UI_IMGUI
    m->ui.shutdown();
#endif
    m->viewTarget.reset();
    m->viewTarget2.reset();
    m->input.reset();
    m->surface.reset();   // before the context it was created from
    m->engine2.reset();
    m->engine.reset();
    if (m->window)
        glfwDestroyWindow(m->window);
    if (m->glfwReady)
        glfwTerminate();
}

int NativeApp::parseArgs(int argc, char** argv, const std::string& usage)
{
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") {
            std::printf("Usage: %s [options]%s\n\nOptions:\n"
                        "  --screenshot <file.png>  render --frames frames, save the window image and exit\n"
                        "  --frames <n>             frames rendered before the screenshot (default 5)\n"
                        "  --help                   show this text\n\n"
                        "Mouse: left drag orbit, right/middle drag pan, wheel zoom (over the 3D view).\n"
                        "Keys: Esc quits.  UI: %s\n%s%s",
                        argc > 0 ? argv[0] : "example", usage.empty() ? "" : " (see below)",
                        Ui::available() ? "Dear ImGui control panel" : "none (GLFW only), keys listed in the window title",
                        usage.empty() ? "" : "\n", usage.empty() ? "" : (usage + "\n").c_str());
            return 0;
        }
        if (a == "--screenshot" && i + 1 < argc) {
            m->screenshotPath = argv[++i];
        } else if (a == "--frames" && i + 1 < argc) {
            m->screenshotFrames = std::max(1, std::atoi(argv[++i]));
        } else if (a.rfind("--", 0) == 0) {
            std::fprintf(stderr, "unknown or incomplete option '%s' (try --help)\n", a.c_str());
            return 2;
        } else {
            m->positional.push_back(a);
        }
    }
    return -1;
}

const std::vector<std::string>& NativeApp::positional() const noexcept { return m->positional; }

bool NativeApp::init(EngineConfig config, const std::function<void(EngineBuilder&)>& setup)
{
    if (!glfwInit()) {
        std::fprintf(stderr, "glfwInit failed (no display?)\n");
        return false;
    }
    m->glfwReady = true;
    if (!glfwVulkanSupported()) {
        std::fprintf(stderr, "GLFW reports no Vulkan support\n");
        return false;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    m->window = glfwCreateWindow(m->opt.width, m->opt.height, m->opt.title.c_str(), nullptr, nullptr);
    if (!m->window) {
        std::fprintf(stderr, "could not create the window\n");
        return false;
    }
    glfwSetWindowUserPointer(m->window, m.get());
    glfwSetKeyCallback(m->window, &Impl::keyCallback);   // before ImGui, which chains to it

    glfw::configureGraphics(config.graphics);
    config.graphics.validationEnabled = config.graphics.validationEnabled || (m->opt.validation && !std::getenv("MVX_NO_VALIDATION"));
    m->sampleCount = config.rendering.sampleCount;
    m->second = m->opt.secondView && Ui::available();
#ifdef MVX_EXAMPLES_UI_IMGUI
    m->ui.wantView2 = m->second;
#endif

    EngineBuilder builder;
    builder.setConfig(config);
    builder.setLogger(std::make_shared<StderrLogger>(LogLevel::Info));
    builder.addRenderer<MeshRenderer>();   // built in; `setup` must not add it again
    if (setup)
        setup(builder);
    auto engine = builder.build();
    if (!engine) {
        std::fprintf(stderr, "engine creation failed: %s\n", engine.error().message.c_str());
        return false;
    }
    m->engine = std::move(engine).value();
    if (m->second && m->opt.secondViewOwnEngine) {
        // A second engine over the same device: meshes, volume textures and accounting are shared.
        EngineBuilder builder2;
        builder2.setConfig(config);
        builder2.setLogger(std::make_shared<StderrLogger>(LogLevel::Info));
        builder2.shareResourcesWith(*m->engine);
        builder2.addRenderer<MeshRenderer>();
        if (setup)
            setup(builder2);
        auto engine2 = builder2.build();
        if (!engine2) {
            std::fprintf(stderr, "second engine creation failed: %s\n", engine2.error().message.c_str());
            return false;
        }
        m->engine2 = std::move(engine2).value();
    }

    auto surface = glfw::WindowSurface::create(m->engine->graphics(), m->window, m->opt.vsync);
    if (!surface) {
        std::fprintf(stderr, "window surface: %s\n", surface.error().message.c_str());
        return false;
    }
    m->surface = std::move(surface).value();

    m->camera = m->scene.createEntity("Camera");
    m->scene.addComponent<CameraComponent>(m->camera, m->cameraComponent);
    if (m->second) {
        m->camera2 = m->scene.createEntity("Camera2");
        m->scene.addComponent<CameraComponent>(m->camera2, m->cameraComponent);
    }
    m->input = std::make_unique<glfw::OrbitInput>(m->window);   // before ImGui, which chains to its scroll callback
#ifdef MVX_EXAMPLES_UI_IMGUI
    if (!m->ui.init(m->engine->graphics(), m->window)) {
        std::fprintf(stderr, "Dear ImGui initialisation failed\n");
        return false;
    }
#endif
    m->updateTitle();
    return true;
}

void NativeApp::setHelp(std::string help)
{
    m->help = std::move(help);
    if (m->window)
        m->updateTitle();
}

Engine& NativeApp::engine() noexcept { return *m->engine; }
Engine& NativeApp::engine(int view) noexcept { return view == 1 && m->engine2 ? *m->engine2 : *m->engine; }
GraphicsContext& NativeApp::graphics() noexcept { return m->engine->graphics(); }
Scene& NativeApp::scene() noexcept { return m->scene; }
Entity NativeApp::camera(int view) const noexcept { return view == 1 && m->second ? m->camera2 : m->camera; }
OrbitCamera& NativeApp::orbit(int view) noexcept { return view == 1 && m->second ? m->orbit2 : m->orbit; }
bool NativeApp::hasSecondView() const noexcept { return m->second; }
GLFWwindow* NativeApp::window() const noexcept { return m->window; }
CameraComponent NativeApp::cameraComponent() const { return m->cameraComponent; }
Size NativeApp::viewSize(int view) const noexcept { return view == 1 && m->second ? m->viewPx2 : m->viewPx; }

void NativeApp::setCameraComponent(const CameraComponent& c)
{
    m->cameraComponent = c;
    m->scene.addComponent<CameraComponent>(m->camera, c);
    if (m->second)
        m->scene.addComponent<CameraComponent>(m->camera2, c);
}

void NativeApp::frame(const Vec3& center, double radius, int view)
{
    orbit(view).frame(center, std::max(radius, 1.0), m->cameraComponent.fovY);
}

int NativeApp::run(Callbacks cb)
{
    Impl& s = *m;
    const bool capture = !s.screenshotPath.empty();
    int rendered = 0;
    int flushFrames = 0;
    bool captureRequested = false;
    Image captured;
    double last = glfwGetTime();
    bool first = true;

    while (!glfwWindowShouldClose(s.window)) {
        glfwPollEvents();
        if (glfwGetWindowAttrib(s.window, GLFW_ICONIFIED) || s.surface->framebufferSize().isEmpty()) {
            glfwWaitEventsTimeout(0.1);   // minimised: render nothing
            continue;
        }
        const double now = glfwGetTime();
        const double dt = now - last;
        last = now;

        s.updateMetrics();
        const bool viewChanged = s.ensureTargets();
        if (!s.viewTarget)
            return 1;
        if ((viewChanged || first) && cb.onViewResized)
            cb.onViewResized(s.viewPx);
        first = false;

        for (int key : std::exchange(s.keys, {})) {
            if (key == GLFW_KEY_ESCAPE)
                glfwSetWindowShouldClose(s.window, GLFW_TRUE);
            else if (cb.onKey
#ifdef MVX_EXAMPLES_UI_IMGUI
                     && !ImGui::GetIO().WantTextInput
#endif
            )
                cb.onKey(key);
        }

        // ---- UI (ImGui mode) -------------------------------------------------------------------
        bool viewHovered = !Ui::available();   // GLFW only: the whole window is the view
        int hoverView = 0;                     // the view under the pointer
#ifdef MVX_EXAMPLES_UI_IMGUI
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float panelW = float(s.viewOriginPx.x()) / float(s.scaleX);
        {
            const ImGuiWindowFlags fixed = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(panelW, display.y));
            ImGui::Begin("Controls", nullptr, fixed | ImGuiWindowFlags_NoTitleBar);
            Ui ui;
            if (cb.onUi)
                cb.onUi(ui);
            ImGui::End();

            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::SetNextWindowPos(ImVec2(panelW, 0));
            ImGui::SetNextWindowSize(ImVec2(display.x - panelW, display.y));
            ImGui::Begin("View", nullptr,
                         fixed | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            const imgui::ImageResult img =
                imgui::image(*s.ui.view, ImVec2(float(s.viewPx.width()) / float(s.scaleX), float(s.viewPx.height()) / float(s.scaleY)));
            viewHovered = img.hovered;
            if (s.second) {
                ImGui::SameLine(0.0f, float(Impl::kViewGap) / float(s.scaleX));
                const imgui::ImageResult img2 = imgui::image(
                    *s.ui.view2, ImVec2(float(s.viewPx2.width()) / float(s.scaleX), float(s.viewPx2.height()) / float(s.scaleY)));
                if (img2.hovered) {
                    viewHovered = true;
                    hoverView = 1;
                }
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }
        ImGui::Render();
#endif

        // ---- pointer input -----------------------------------------------------------------------
        double cx = 0, cy = 0;
        glfwGetCursorPos(s.window, &cx, &cy);
        const bool down = glfwGetMouseButton(s.window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS ||
                          glfwGetMouseButton(s.window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS ||
                          glfwGetMouseButton(s.window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
        if (!down)
            s.dragInView = false;
        else if (!s.prevDown && viewHovered) {
            s.dragInView = true;   // the drag started in the view: it keeps steering the camera outside it
            s.dragView = hoverView;
        }
        s.prevDown = down;
        {
            auto viewPixel = [&](int view) {
                const Point origin = view == 1 && s.second ? s.viewOriginPx2 : s.viewOriginPx;
                return Point(int(std::floor(cx * s.scaleX)) - origin.x(), int(std::floor(cy * s.scaleY)) - origin.y());
            };
            if (s.captured) {
                const Point p = viewPixel(s.captureView);
                if (cb.onPointerMove)
                    cb.onPointerMove(s.captureView, p);
                if (glfwGetMouseButton(s.window, s.captureButton) != GLFW_PRESS) {
                    s.captured = false;
                    if (cb.onPointerRelease)
                        cb.onPointerRelease(s.captureView, p, s.captureButton);
                }
            } else {
                if (viewHovered && cb.onPointerMove)
                    cb.onPointerMove(hoverView, viewPixel(hoverView));
                for (int b = 0; b < 3; ++b) {
                    const bool isDown = glfwGetMouseButton(s.window, b) == GLFW_PRESS;
                    if (isDown && !s.buttonWasDown[std::size_t(b)] && viewHovered && cb.onPointerPress &&
                        cb.onPointerPress(hoverView, viewPixel(hoverView), b)) {
                        s.captured = true;
                        s.captureButton = b;
                        s.captureView = hoverView;
                    }
                }
            }
            for (int b = 0; b < 3; ++b)
                s.buttonWasDown[std::size_t(b)] = glfwGetMouseButton(s.window, b) == GLFW_PRESS;
        }
        s.input->setEnabled(!s.captured && (s.dragInView || (viewHovered && !down)));
        {
            const int active = s.dragInView ? s.dragView : hoverView;
            s.input->update(active == 1 ? s.orbit2 : s.orbit, s.cameraComponent.fovY,
                            double(active == 1 ? s.viewPx2.height() : s.viewPx.height()));
        }

        for (int b = 0; b < 3; ++b) {
            const bool isDown = glfwGetMouseButton(s.window, b) == GLFW_PRESS;
            if (isDown && !s.pressed[std::size_t(b)] && viewHovered) {
                s.pressed[std::size_t(b)] = hoverView == 0;   // onClick is delivered for the first view only
                s.pressX[std::size_t(b)] = cx;
                s.pressY[std::size_t(b)] = cy;
            } else if (!isDown && s.pressed[std::size_t(b)]) {
                s.pressed[std::size_t(b)] = false;
                const double moved = std::hypot((cx - s.pressX[std::size_t(b)]) * s.scaleX, (cy - s.pressY[std::size_t(b)]) * s.scaleY);
                if (moved < 4.0 && cb.onClick) {
                    const Point p(int(std::floor(cx * s.scaleX)) - s.viewOriginPx.x(), int(std::floor(cy * s.scaleY)) - s.viewOriginPx.y());
                    cb.onClick(p, b);
                }
            }
        }

        // ---- scene + render ------------------------------------------------------------------------
        if (cb.onFrame)
            cb.onFrame(dt);
        s.applyOrbit(false);
        if (s.second)
            s.applyOrbit2();

        const bool captureNow = capture && !captureRequested && rendered + 1 >= s.screenshotFrames;
        RenderOptions ro;
        if (cb.onRenderOptions)
            cb.onRenderOptions(ro);
        ro.readback = nullptr;
        ro.viewIndex = 0;
#ifndef MVX_EXAMPLES_UI_IMGUI
        if (captureNow) {   // GLFW only: the view image is the window image
            ro.readback = [&](Image img) { captured = std::move(img); };
            captureRequested = true;
        }
#endif
        auto stats = s.engine->render(s.scene, s.camera, RenderTargetInfo::fromOffscreen(*s.viewTarget), ro);
        if (!stats)
            std::fprintf(stderr, "[example] render failed: %s\n", stats.error().message.c_str());
        if (s.second && s.viewTarget2) {
            RenderOptions ro2;
            ro2.viewIndex = 1;
            if (cb.onRenderOptions)
                cb.onRenderOptions(ro2);
            ro2.readback = nullptr;
            ro2.viewIndex = 1;
            Engine& engine2 = s.engine2 ? *s.engine2 : *s.engine;
            auto stats2 = engine2.render(s.scene, s.camera2, RenderTargetInfo::fromOffscreen(*s.viewTarget2), ro2);
            if (!stats2)
                std::fprintf(stderr, "[example] second view render failed: %s\n", stats2.error().message.c_str());
        }

        // ---- present --------------------------------------------------------------------------------
#ifdef MVX_EXAMPLES_UI_IMGUI
        auto frameCb = s.surface->beginFrame();
        if (!frameCb) {
            std::fprintf(stderr, "[example] beginFrame: %s\n", frameCb.error().message.c_str());
            return 1;
        }
        if (frameCb.value()) {
            s.ui.record(*frameCb.value());
            if (captureNow) {
                captureRequested = true;
                auto* batch = s.engine->graphics().rhi()->nextResourceUpdateBatch();
                enqueueTextureReadback(batch, s.ui.composite.get(), [&captured](Image img) { captured = std::move(img); });
                frameCb.value()->resourceUpdate(batch);
            }
            if (auto r = s.surface->endFrame(s.ui.composite.get()); !r) {
                std::fprintf(stderr, "[example] endFrame: %s\n", r.error().message.c_str());
                return 1;
            }
        }
#else
        if (auto r = s.surface->present(s.viewTarget->colorTexture()); !r) {
            std::fprintf(stderr, "[example] present: %s\n", r.error().message.c_str());
            return 1;
        }
#endif
        ++rendered;

        if (captureRequested) {
            if (!captured.isNull()) {
                if (!captured.savePng(s.screenshotPath)) {
                    std::fprintf(stderr, "could not write %s\n", s.screenshotPath.c_str());
                    return 1;
                }
                std::printf("screenshot written to %s (%dx%d, %d frames)\n", s.screenshotPath.c_str(), captured.width,
                            captured.height, rendered);
                return 0;
            }
            if (++flushFrames > kMaxFlushFrames) {
                std::fprintf(stderr, "screenshot readback never completed\n");
                return 1;
            }
        }
    }
    return 0;
}

} // namespace mvx::examples
