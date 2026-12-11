# MVX — Medical Visualization Engine

GPU-first, extensible C++20 visualization library for medical and surgical
applications, built on Qt RHI (QRhi) with Vulkan as the primary backend, an
EnTT-backed scene graph and a configurable render graph.

> **Principle:** ECS for data, scene graph for spatial relationships, render
> graph for GPU execution, QRhi for graphics abstraction, Vulkan for GPU
> acceleration.

Status: early. See [docs/implementation_roadmap.md](docs/implementation_roadmap.md)
for what exists and what is planned, and [docs/architecture.md](docs/architecture.md)
for the design.

## Build

Requirements: CMake ≥ 3.25, Ninja, a C++20 compiler (verified: MSVC 14.52),
Qt 6.12 (`Core Gui ShaderTools Test`, Gui private headers), Vulkan SDK, and
EnTT 3.16 (or `-DMVX_FETCH_DEPENDENCIES=ON`).

```bash
cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_PREFIX_PATH=<Qt prefix> -DMVX_FETCH_DEPENDENCIES=ON
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure     # GPU tests skip without a Vulkan device
```

Presets are in [CMakePresets.json](CMakePresets.json) (`debug`, `release`,
`multi`, ...). On Windows run from a developer prompt (or any shell with the MSVC
environment) and make sure the Qt `bin` directory is on `PATH` when starting
examples.

## Consuming

```cmake
find_package(MVX CONFIG REQUIRED COMPONENTS Engine)
target_link_libraries(app PRIVATE MVX::Engine)
```

## Layout

`include/mvx/<module>` public headers, `src/<module>` implementation,
`shaders/` GLSL, `examples/`, `tests/`, `docs/` (architecture + ADRs).

License: MIT.
