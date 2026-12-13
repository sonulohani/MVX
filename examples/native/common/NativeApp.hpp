// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Shared framework of the native (GLFW, optionally Dear ImGui) examples.
//
// An example is written like this (see mesh_viewer/main.cpp):
//
//     mvx::examples::NativeApp app({.title = "My example"});
//     if (int rc = app.parseArgs(argc, argv, "usage text"); rc >= 0) return rc;   // --help, --screenshot, ...
//     mvx::EngineConfig config;
//     if (!app.init(config, [](mvx::EngineBuilder& b) { b.addRenderer<MyRenderer>(); })) return 1;
//     ... create entities in app.scene(), app.orbit().frame(...) ...
//     app.setHelp("1-9: select");                       // shown in the title when there is no UI
//     Callbacks cb;
//     cb.onUi = [&](Ui& ui) { ui.slider("Opacity", opacity, 0, 1); };
//     cb.onKey = [&](int glfwKey) { ... };
//     return app.run(std::move(cb));
//
// NativeApp owns the GLFW window, the Engine (MeshRenderer is registered for you; `setup` adds more),
// the swap chain, a Scene with a camera entity, an OrbitCamera driven by the mouse and the offscreen
// image the scene is rendered into.
//
// Layout: with a UI (MVX_EXAMPLES_UI=IMGUI) a control panel (AppOptions::panelWidth logical pixels)
// fills the left of the window and the 3D view the rest. Without a UI the 3D view fills the window and
// examples are driven through `onKey` (the key help goes into the window title, see setHelp()).
//
// Mouse: left drag orbits, right/middle drag pans, wheel zooms; only when the pointer is over the 3D
// view. A left/right click (press and release without moving) calls onClick for picking.
//
// Presentation: the scene is rendered with Engine::render into an OffscreenTarget sized to the view
// (in framebuffer pixels). Without ImGui that target is scaled onto the swap chain image
// (glfw::WindowSurface::present). With ImGui the target is shown through imgui::TextureView inside the
// ImGui frame, ImGui is drawn by ImGui_ImplVulkan into a window-sized composite texture (own VkRenderPass,
// recorded into the swap chain frame's command buffer) and that texture is blitted to the swap chain.
// Everything runs on the main thread and `Engine::pick/pickPoint` can be called from callbacks.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <mvx/core/Geometry2D.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/scene/OrbitCamera.hpp>
#include <mvx/scene/Scene.hpp>

#include "Ui.hpp"

struct GLFWwindow;

namespace mvx::examples {

struct AppOptions {
    std::string title = "MVX example";
    int width = 1280;
    int height = 800;
    int panelWidth = 320;     ///< logical pixels of the control panel (ImGui mode)
    bool vsync = true;
    bool validation = true;   ///< request the Vulkan validation layer when installed
    /// ImGui mode only (ignored otherwise, see hasSecondView()): a second independent 3D view (own camera and
    /// orbit, same Scene) right of the first; the 3D area is split in two. Index 1 in the `view` parameters.
    bool secondView = false;
    /// With a second view: render it with its own Engine that shares the first engine's device, meshes and volume
    /// textures (EngineBuilder::shareResourcesWith, docs/adr/0014-shared-gpu-resources.md) instead of drawing both
    /// views with one engine. `setup` runs for both engines; see engine(1).
    bool secondViewOwnEngine = false;
};

struct Callbacks {
    /// Controls, called every frame inside the side panel (ImGui mode only; never called otherwise).
    std::function<void(Ui&)> onUi;
    /// Scene updates, called once per frame before rendering. `dt` in seconds.
    std::function<void(double dt)> onFrame;
    /// The 3D view changed size (framebuffer pixels); also called once before the first frame.
    std::function<void(Size)> onViewResized;
    /// Click inside the 3D view: pixel in view coordinates (top-left origin, matching PickOptions::pixel
    /// together with viewSize()) and GLFW_MOUSE_BUTTON_*.
    std::function<void(Point, int button)> onClick;
    /// Raw pointer events for interactive tools such as a transform gizmo. Pixels are view coordinates (top-left
    /// origin, the same space as onClick) of `view` (0, or 1 with a second view).
    /// onPointerMove: every frame the pointer is over a view, and every frame of a captured drag (also outside the view).
    std::function<void(int view, Point)> onPointerMove;
    /// onPointerPress: a button went down over a view. Return true to capture the pointer: camera orbit/pan are
    /// suppressed and onPointerMove / onPointerRelease follow until the button is released.
    std::function<bool(int view, Point, int button)> onPointerPress;
    std::function<void(int view, Point, int button)> onPointerRelease;
    /// Key press (GLFW_KEY_*), not delivered while a UI text field has the keyboard. Escape quits.
    std::function<void(int key)> onKey;
    /// Per-frame RenderOptions (clip planes, layer mask...), called once per view with `viewIndex` preset to
    /// the view being rendered (0, or 1 for the second view). `readback` is managed by the framework.
    std::function<void(RenderOptions&)> onRenderOptions;
};

class NativeApp {
public:
    explicit NativeApp(AppOptions options = {});
    ~NativeApp();
    NativeApp(const NativeApp&) = delete;
    NativeApp& operator=(const NativeApp&) = delete;

    /// Parses `--help`, `--screenshot <png>` and `--frames <n>` (frames to render before the screenshot,
    /// default 5). Everything else that does not start with `--` is collected into positional().
    /// `usage` is printed by --help after the framework options. Returns -1 to continue or the exit code.
    int parseArgs(int argc, char** argv, const std::string& usage = {});
    [[nodiscard]] const std::vector<std::string>& positional() const noexcept;

    /// Creates the window, the Engine (graphics configured for GLFW, MeshRenderer registered, then
    /// `setup(builder)` for additional renderers/extractors/render graph), swap chain, scene, camera,
    /// view target and (ImGui mode) the Dear ImGui backends. Prints the error and returns false on failure.
    bool init(EngineConfig config = {}, const std::function<void(EngineBuilder&)>& setup = {});

    /// Runs until the window closes (or the --screenshot has been written). Returns the exit code.
    int run(Callbacks callbacks = {});

    /// One-line key help appended to the window title when no UI is available.
    void setHelp(std::string help);

    [[nodiscard]] Engine& engine() noexcept;
    /// The engine that renders `view`: the second view's own engine with AppOptions::secondViewOwnEngine
    /// (and a second view), otherwise engine().
    [[nodiscard]] Engine& engine(int view) noexcept;
    [[nodiscard]] GraphicsContext& graphics() noexcept;
    [[nodiscard]] Scene& scene() noexcept;
    /// `view` 1 is the second view (only valid when hasSecondView()).
    [[nodiscard]] Entity camera(int view = 0) const noexcept;
    /// Edits to the orbit take effect on the next frame. Use frame() to fit bounds.
    [[nodiscard]] OrbitCamera& orbit(int view = 0) noexcept;
    /// True when AppOptions::secondView was requested and a UI is available (call after init()).
    [[nodiscard]] bool hasSecondView() const noexcept;
    [[nodiscard]] GLFWwindow* window() const noexcept;
    /// The component on the camera entity (fov, clip planes); write it back with setCameraComponent().
    [[nodiscard]] CameraComponent cameraComponent() const;
    void setCameraComponent(const CameraComponent& c);
    /// Centres the orbit on a sphere (mm) so it fills the view.
    void frame(const Vec3& center, double radius, int view = 0);
    /// Size of the 3D view in framebuffer pixels (what Engine::render and PickOptions::viewport use).
    [[nodiscard]] Size viewSize(int view = 0) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace mvx::examples
