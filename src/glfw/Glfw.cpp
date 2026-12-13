// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/glfw/Glfw.hpp>

#define GLFW_INCLUDE_NONE
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <utility>

#include <mvx/graphics/rhi/Native.hpp>

namespace mvx::glfw {

std::vector<std::string> requiredInstanceExtensions()
{
    std::uint32_t n = 0;
    const char** names = glfwGetRequiredInstanceExtensions(&n);
    std::vector<std::string> out;
    for (std::uint32_t i = 0; names && i < n; ++i)
        out.emplace_back(names[i]);
    return out;
}

void configureGraphics(GraphicsConfig& config)
{
    for (auto& e : requiredInstanceExtensions())
        if (std::find(config.instanceExtensions.begin(), config.instanceExtensions.end(), e) == config.instanceExtensions.end())
            config.instanceExtensions.push_back(std::move(e));
    config.queueFamilyCanPresent = [](void* instance, void* physicalDevice, std::uint32_t family) {
        return glfwGetPhysicalDevicePresentationSupport(static_cast<VkInstance>(instance),
                                                         static_cast<VkPhysicalDevice>(physicalDevice), family) == GLFW_TRUE;
    };
}

// ------------------------------------------------------------ WindowSurface --

Result<std::unique_ptr<WindowSurface>> WindowSurface::create(GraphicsContext& context, GLFWwindow* window, bool vsync)
{
    if (!window)
        return makeError(ErrorCode::InvalidArgument, "WindowSurface::create: null window");
    if (!glfwVulkanSupported())
        return makeError(ErrorCode::Unsupported, "GLFW reports no Vulkan support (loader missing?)");

    std::unique_ptr<WindowSurface> s(new WindowSurface);
    s->m_context = &context;
    s->m_window = window;
    s->m_vsync = vsync;
    const rhi::NativeDeviceInfo native = rhi::nativeDevice(*context.rhi());
    s->m_instance = native.instance;

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (const VkResult r = glfwCreateWindowSurface(native.instance, window, nullptr, &surface); r != VK_SUCCESS)
        return makeError(ErrorCode::GraphicsInitFailed,
                         "glfwCreateWindowSurface failed (" + std::to_string(r) +
                             "); was the instance created with GLFW's extensions (glfw::configureGraphics) and the "
                             "window with GLFW_CLIENT_API = GLFW_NO_API?");
    s->m_surface = reinterpret_cast<std::uint64_t>(surface);
    s->m_swapChain = context.rhi()->newSwapChain();
    s->m_swapChain->setSurface(s->m_surface);
    s->m_swapChain->setVsync(vsync);
    const Size fb = s->framebufferSize();
    s->m_swapChain->setPixelSize(fb);
    if (!fb.isEmpty() && !s->m_swapChain->create())
        return makeError(ErrorCode::GraphicsInitFailed,
                         "creating the swap chain failed: the chosen queue family cannot present to this window or the "
                         "surface lacks transfer-destination images (use glfw::configureGraphics before creating the context)");
    s->m_dirty = fb.isEmpty();
    return s;
}

WindowSurface::~WindowSurface()
{
    if (m_swapChain)
        m_swapChain->deleteLater();   // before the surface it was created from
    m_swapChain = nullptr;
    if (m_surface && m_instance)
        vkDestroySurfaceKHR(static_cast<VkInstance>(m_instance), reinterpret_cast<VkSurfaceKHR>(m_surface), nullptr);
}

Size WindowSurface::framebufferSize() const
{
    int w = 0, h = 0;
    glfwGetFramebufferSize(m_window, &w, &h);
    return {w, h};
}

Size WindowSurface::swapChainSize() const { return m_swapChain->currentPixelSize(); }

Result<void> WindowSurface::recreateSwapChain()
{
    const Size fb = framebufferSize();
    if (fb.isEmpty())
        return {};   // minimised: try again later
    m_swapChain->setPixelSize(fb);
    if (!m_swapChain->create())
        return makeError(ErrorCode::GraphicsInitFailed, "recreating the swap chain failed");
    m_dirty = false;
    return {};
}

Result<rhi::CommandBuffer*> WindowSurface::beginFrame()
{
    if (m_inFrame)
        return makeError(ErrorCode::InvalidArgument, "WindowSurface::beginFrame: a frame is already active");
    const Size fb = framebufferSize();
    if (fb.isEmpty()) {
        m_dirty = true;
        return static_cast<rhi::CommandBuffer*>(nullptr);
    }
    if (m_dirty || fb != swapChainSize()) {
        if (auto r = recreateSwapChain(); !r)
            return r.error();
    }
    auto cb = m_context->beginSwapChainFrame(*m_swapChain);
    if (!cb && cb.error().code == ErrorCode::Unsupported) {   // out of date: recreate once and retry
        if (auto r = recreateSwapChain(); !r)
            return r.error();
        cb = m_context->beginSwapChainFrame(*m_swapChain);
    }
    if (!cb)
        return cb.error();
    m_inFrame = true;
    m_frameCb = cb.value();
    return cb;
}

Result<void> WindowSurface::endFrame(rhi::Texture* source)
{
    if (!m_inFrame)
        return makeError(ErrorCode::InvalidArgument, "WindowSurface::endFrame without beginFrame");
    m_inFrame = false;
    if (source)
        m_swapChain->blit(m_frameCb, source);
    auto r = m_context->endSwapChainFrame(*m_swapChain);
    if (!r && r.error().code == ErrorCode::Unsupported) {   // presented image was out of date: fix next frame
        m_dirty = true;
        return {};
    }
    return r;
}

Result<bool> WindowSurface::present(rhi::Texture* source)
{
    auto cb = beginFrame();
    if (!cb)
        return cb.error();
    if (!cb.value())
        return false;
    if (auto r = endFrame(source); !r)
        return r.error();
    return true;
}

// -------------------------------------------------------------- OrbitInput ---

namespace {
std::mutex g_inputMutex;
std::unordered_map<GLFWwindow*, OrbitInput*>& inputs()
{
    static std::unordered_map<GLFWwindow*, OrbitInput*> m;
    return m;
}
std::unordered_map<GLFWwindow*, GLFWscrollfun>& previousCallbacks()
{
    static std::unordered_map<GLFWwindow*, GLFWscrollfun> m;
    return m;
}

void scrollCallback(GLFWwindow* w, double xoff, double yoff)
{
    GLFWscrollfun prev = nullptr;
    {
        std::lock_guard lock(g_inputMutex);
        if (auto it = inputs().find(w); it != inputs().end())
            it->second->addScroll(yoff);
        if (auto it = previousCallbacks().find(w); it != previousCallbacks().end())
            prev = it->second;
    }
    if (prev)
        prev(w, xoff, yoff);
}
} // namespace

OrbitInput::OrbitInput(GLFWwindow* window) : m_window(window)
{
    std::lock_guard lock(g_inputMutex);
    inputs()[window] = this;
    previousCallbacks()[window] = glfwSetScrollCallback(window, &scrollCallback);
}

OrbitInput::~OrbitInput()
{
    std::lock_guard lock(g_inputMutex);
    inputs().erase(m_window);
    auto it = previousCallbacks().find(m_window);
    GLFWscrollfun prev = it != previousCallbacks().end() ? it->second : nullptr;
    glfwSetScrollCallback(m_window, prev);
    if (it != previousCallbacks().end())
        previousCallbacks().erase(it);
}

bool OrbitInput::update(OrbitCamera& camera, double fovY, double viewportHeightPixels)
{
    double x = 0, y = 0;
    glfwGetCursorPos(m_window, &x, &y);
    const bool left = glfwGetMouseButton(m_window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool pan = glfwGetMouseButton(m_window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS ||
                     glfwGetMouseButton(m_window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
    bool changed = false;
    const double scroll = std::exchange(m_scroll, 0.0);
    if (!m_enabled) {
        m_tracking = false;
        return false;
    }
    if ((left || pan) && m_tracking) {
        const double dx = x - m_lastX, dy = y - m_lastY;
        if (dx != 0.0 || dy != 0.0) {
            if (left)
                camera.orbitBy(dx, dy);
            else
                camera.panBy(dx, dy, viewportHeightPixels, fovY);
            changed = true;
        }
    }
    m_tracking = left || pan;
    m_lastX = x;
    m_lastY = y;
    if (scroll != 0.0) {
        camera.zoomBy(std::pow(0.9, scroll));
        changed = true;
    }
    return changed;
}

} // namespace mvx::glfw
