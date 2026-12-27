# MVX — Medical Visualization Engine

GPU-first, extensible C++20 visualization library for medical and surgical
applications, built on a small MVX-owned Vulkan RHI (no Qt required), an
EnTT-backed scene graph and a configurable render graph. Windowing is your
choice: GLFW (`MVX::Glfw`), Dear ImGui (`MVX::ImGui`), Qt Quick (`MVX::QtQuick`),
or none (offscreen).

> **Principle:** ECS for data, scene graph for spatial relationships, render
> graph for GPU execution, a thin RHI for graphics abstraction, Vulkan for GPU
> acceleration.

Status: 0.9 (API frozen, additive-only until 1.0: [docs/api_stability.md](docs/api_stability.md)). See [docs/implementation_roadmap.md](docs/implementation_roadmap.md)
for what exists and what is planned, and [docs/architecture.md](docs/architecture.md)
for the design.

## Build

Requirements: CMake ≥ 3.25, Ninja, a C++20 compiler, the Vulkan SDK (loader,
headers, `glslc`) and EnTT 4.0 (or `-DMVX_FETCH_DEPENDENCIES=ON`). The core
libraries need **no Qt**.

| Option | Default | Needs |
| --- | --- | --- |
| `MVX_BUILD_GLFW` | OFF | GLFW ≥ 3.3 (fetched when `MVX_FETCH_DEPENDENCIES=ON`) |
| `MVX_BUILD_IMGUI` | OFF | Dear ImGui sources (`MVX_IMGUI_DIR`, or fetched) |
| `MVX_BUILD_SEGMENTATION` | ON | needs `MVX_BUILD_VOLUME` |
| `MVX_BUILD_QTQUICK` | OFF | Qt ≥ 6.8 (`Core Gui GuiPrivate Qml Quick`) |
| `MVX_BUILD_TESTS` | ON | Qt Test (tests are skipped with a warning if missing) |

```bash
cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DMVX_FETCH_DEPENDENCIES=ON -DMVX_BUILD_GLFW=ON -DMVX_BUILD_IMGUI=ON
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure
```

Windowing in short: `mvx::glfw::configureGraphics(config)` + `WindowSurface`
present MVX frames in a GLFW window; `mvx::imgui::TextureView` shows an MVX view
inside an ImGui window; `mvx::OrbitCamera` is an input-agnostic camera
controller; Qt Quick adopts Qt's own Vulkan device. See
[ADR-0013](docs/adr/0013-native-vulkan-rhi.md).

Presets are in [CMakePresets.json](CMakePresets.json) (`debug`, `release`,
`multi`, ...). On Windows run from a developer prompt (or any shell with the MSVC
environment).

## Picking

GPU picking of meshes, volumes and MPR slices, segmentation labels, CSG results, annotations and custom renderers, synchronous or
asynchronous (`MVX::Picking`): [docs/picking_system.md](docs/picking_system.md).

## Segmentation

8, 16 and 32-bit label maps with names, colours, visibility and pickability, drawn on MPR planes and in 3D and picked
on the GPU (label id, patient position, voxel, HU), in C++ (`MVX::Segmentation`) and Qt Quick:
[docs/segmentation.md](docs/segmentation.md), [docs/segmentation_picking.md](docs/segmentation_picking.md).

## Consuming

```cmake
find_package(MVX CONFIG REQUIRED COMPONENTS Engine)
target_link_libraries(app PRIVATE MVX::Engine)
```

## Layout

`include/mvx/<module>` public headers, `src/<module>` implementation,
`shaders/` GLSL, `examples/`, `tests/`, `docs/` (architecture + ADRs).

License: MIT.
