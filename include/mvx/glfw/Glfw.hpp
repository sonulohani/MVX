// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// GLFW integration: Vulkan instance extensions, window surface + swap chain, and mouse input for
// MVX's orbit camera. MVX never creates or owns your GLFWwindow; create it yourself with
//     glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

#include <memory>
#include <string>
#include <vector>

#include <mvx/core/Geometry2D.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/glfw/Export.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/scene/OrbitCamera.hpp>

struct GLFWwindow;

namespace mvx::glfw {

/// Vulkan instance extensions GLFW needs for window surfaces (glfwGetRequiredInstanceExtensions).
/// Empty when glfwInit() has not been called or GLFW has no Vulkan support.
[[nodiscard]] MVX_GLFW_EXPORT std::vector<std::string> requiredInstanceExtensions();

/// Prepares `config` for rendering to GLFW windows: adds the instance extensions and picks a queue
/// family that can present (glfwGetPhysicalDevicePresentationSupport). Call after glfwInit() and
/// before GraphicsContext::createOwned() / EngineBuilder::build().
MVX_GLFW_EXPORT void configureGraphics(GraphicsConfig& config);

/// The Vulkan surface + swap chain of one GLFW window.
///
/// Typical frame (single threaded):
///     auto cb = surface->beginFrame();               // acquires the next backbuffer
///     engine.renderHosted(snapshot, camera, info, cb.value());   // draw offscreen into `target`
///     surface->endFrame(target->colorTexture());     // scale the image to the window and present
/// or, simpler: render with Engine::render() into an OffscreenTarget and call present(colorTexture).
///
/// Must be destroyed before the GraphicsContext it was created from.
class MVX_GLFW_EXPORT WindowSurface {
public:
    /// `vsync` selects FIFO presentation (otherwise mailbox/immediate when available).
    [[nodiscard]] static Result<std::unique_ptr<WindowSurface>> create(GraphicsContext& context, GLFWwindow* window,
                                                                       bool vsync = true);
    ~WindowSurface();
    WindowSurface(const WindowSurface&) = delete;
    WindowSurface& operator=(const WindowSurface&) = delete;

    /// Current framebuffer size of the window in pixels (HiDPI aware).
    [[nodiscard]] Size framebufferSize() const;
    /// Size of the swap chain images (follows framebufferSize() after the next frame).
    [[nodiscard]] Size swapChainSize() const;

    /// Starts a frame: recreates the swap chain after a resize and acquires the next image. The returned
    /// command buffer is empty (nullptr) while the window is minimised: skip rendering that frame.
    [[nodiscard]] Result<rhi::CommandBuffer*> beginFrame();
    /// Ends the frame started by beginFrame(): scales `source` (single-sampled colour texture, any size)
    /// onto the window, submits and presents. `source` may be null to present a cleared image.
    [[nodiscard]] Result<void> endFrame(rhi::Texture* source);

    /// beginFrame() + endFrame(source) in one call, for sources rendered in an earlier (offscreen) frame.
    /// Returns false when nothing was presented (minimised window).
    [[nodiscard]] Result<bool> present(rhi::Texture* source);

    [[nodiscard]] rhi::SwapChain& swapChain() noexcept { return *m_swapChain; }

private:
    WindowSurface() = default;
    [[nodiscard]] Result<void> recreateSwapChain();

    GraphicsContext* m_context = nullptr;
    GLFWwindow* m_window = nullptr;
    void* m_instance = nullptr;    // VkInstance
    std::uint64_t m_surface = 0;   // VkSurfaceKHR
    bool m_vsync = true;
    bool m_dirty = false;
    bool m_inFrame = false;
    rhi::CommandBuffer* m_frameCb = nullptr;
    rhi::SwapChain* m_swapChain = nullptr;
};

/// Mouse input for an OrbitCamera: left drag orbits, right or middle drag pans, wheel zooms.
/// Installs a scroll callback on the window (the previous callback keeps being called).
class MVX_GLFW_EXPORT OrbitInput {
public:
    explicit OrbitInput(GLFWwindow* window);
    ~OrbitInput();
    OrbitInput(const OrbitInput&) = delete;
    OrbitInput& operator=(const OrbitInput&) = delete;

    /// While disabled the input is ignored (for example while a UI toolkit owns the mouse).
    void setEnabled(bool enabled) noexcept { m_enabled = enabled; }

    /// Polls the mouse and updates `camera`. `fovY` (radians) and `viewportHeightPixels` scale panning.
    /// Returns true when the camera changed (call OrbitCamera::apply and render a new frame).
    bool update(OrbitCamera& camera, double fovY, double viewportHeightPixels);

    /// For applications that route scroll events themselves (called by the installed callback).
    void addScroll(double yOffset) noexcept { m_scroll += yOffset; }

private:
    GLFWwindow* m_window;
    void* m_previousScroll = nullptr;   // GLFWscrollfun
    bool m_enabled = true;
    bool m_tracking = false;
    double m_lastX = 0, m_lastY = 0;
    double m_scroll = 0;
};

} // namespace mvx::glfw
