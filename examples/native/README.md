# Native examples (GLFW, optionally Dear ImGui)

Window-system examples without Qt, built on `mvx_native_common` (`common/NativeApp.hpp`, `common/Ui.hpp`).
`-DMVX_EXAMPLES_UI=IMGUI` (default) draws a control panel with Dear ImGui, `GLFW` gives a bare window driven
by keys (the key help is in the window title), `NONE` skips these examples.

## Writing an example

```cpp
mvx::examples::NativeApp app({.title = "My example"});
if (int rc = app.parseArgs(argc, argv, "usage text"); rc >= 0) return rc;  // --help, --screenshot, --frames
if (!app.init(mvx::EngineConfig{}, [](mvx::EngineBuilder& b) { b.addRenderer<MyRenderer>(); })) return 1;
// app.scene(), app.engine().meshLibrary(), app.orbit(), app.frame(center, radius), app.camera() ...
Callbacks cb;                                   // all optional
cb.onUi = [&](Ui& ui) { ui.checkbox("Show", show); ui.slider("Opacity", a, 0, 1); };   // side panel
cb.onFrame = [&](double dt) { ... };            // scene updates
cb.onKey = [&](int glfwKey) { ... };            // GLFW_KEY_*; the only input when there is no UI
cb.onClick = [&](Point pixelInView, int button) { app.engine().pickPoint(..., {app.viewSize(), pixelInView}); };
cb.onRenderOptions = [&](RenderOptions& o) { o.clipPlanes = ...; };
cb.onViewResized = [&](Size px) { ... };
app.setHelp("1-3: select");
return app.run(std::move(cb));
```

`NativeApp::init` registers `MeshRenderer`; `setup` adds further renderers / extractors / the render graph.
`Ui` is a no-op facade without ImGui (`Ui::available()` is false, widgets return false and keep their values),
so the same code compiles in both modes and examples must keep working with their defaults and `onKey`.
Add a new example by creating `examples/native/<name>/` (see `mesh_viewer/CMakeLists.txt`) and one
`add_subdirectory` line in `examples/native/CMakeLists.txt`.

Mouse (over the 3D view only): left drag orbit, right/middle drag pan, wheel zoom; a click without moving
calls `onClick`. Esc quits.

## Picking

`picking_viewer/` hovers asynchronously over meshes (triangle, barycentrics, normal), a CT volume and its MPR
slices, CSG, a polyline and a gizmo; click places a landmark. `mvx_native_picking_viewer report` picks a fixed set
of points, prints the results and exits.

## Testing without a human

`--screenshot out.png [--frames N]` renders N frames (default 5), writes the window image (including the
ImGui panel) and exits with 0. Set `MVX_NO_VALIDATION=1` to disable the Vulkan validation layer.

## How presentation works

The scene is rendered by `Engine::render` into an `OffscreenTarget` sized to the 3D view (framebuffer pixels).
* GLFW mode: `glfw::WindowSurface::present(target->colorTexture())` scales it onto the swap chain.
* ImGui mode: the target is shown with `mvx::imgui::TextureView`/`image()`. `ImGui_ImplVulkan` (same VkDevice as
  MVX, own `VkRenderPass`) draws the frame into a window-sized BGRA8 composite `rhi::Texture`, recorded into the
  swap chain frame's command buffer (`rhi::nativeCommandBuffer`) between `WindowSurface::beginFrame()` and
  `endFrame(composite)`, which blits the composite to the swap chain image. No backend changes were needed.
  Resizing waits for the device to be idle and recreates the composite and view targets.

## Two views (ImGui mode)

Set `AppOptions::secondView = true` to split the 3D area in two halves that render the same `Scene` with
their own camera and `OrbitCamera`: `camera(view)`, `orbit(view)`, `frame(c, r, view)`, `viewSize(view)` take
the view index (0 or 1), and `onRenderOptions` is called once per view with `viewIndex` preset (use
`RenderOptions::layerMask` to show different entities per view). `multi_view` uses it. The GLFW-only mode
has a single view.

With `AppOptions::secondViewOwnEngine = true` the second view is rendered by its own `Engine` that shares the
first engine's device, meshes and volume textures (`EngineBuilder::shareResourcesWith`, ADR-0014): the `setup`
callback of `init()` runs for both engines and `engine(1)` returns the second one. `shared_views` uses it.

## Example list

| Native example | Qt Quick counterpart |
| --- | --- |
| `mvx_native_mesh_viewer` | `examples/qtquick/mesh_viewer` |
| `mvx_native_qtquick_viewer` | `examples/qtquick/qtquick_viewer` |
| `mvx_native_multi_view` | `examples/qtquick/multi_view` |
| `mvx_native_csg_viewer` | `examples/qtquick/csg_viewer` |
| `mvx_native_bone_picker` | `examples/qtquick/bone_picker` |
| `mvx_native_nrrd_viewer` | `examples/qtquick/nrrd_viewer` (one view at a time instead of 2x2); opens NRRD, NIfTI and DICOM directories |
| `mvx_native_streaming_viewer` | `examples/qtquick/streaming_viewer` |
| `mvx_native_transparency_viewer` | `examples/qtquick/transparency_viewer` (unified transparency, mesh-volume compositing, CSG picking) |
| `mvx_native_abuffer_viewer` | `examples/qtquick/abuffer_viewer` (A-buffer OIT: nested shells, crossing plates, pool statistics, MSAA) |
| `mvx_native_shared_views` | `examples/qtquick/shared_views` (shared GPU resources across views) |
