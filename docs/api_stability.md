# API stability and versioning

MVX follows [semantic versioning](https://semver.org). The API is **frozen from 0.9.0**: until 1.0 it only grows
(new functions, types, optional parameters and configuration fields with defaults that keep today's behaviour). The
1.0 release is this API, with the stability promises below made binding.

## What is public

| Public | Not public |
|---|---|
| Every header under `include/mvx/` (and the generated `mvx/<module>/Export.hpp`, `mvx/core/Version.hpp`) | anything in `src/`, including private headers such as `VolumeTextureCache.hpp` |
| The exported CMake targets `MVX::<Module>` and the components of `find_package(MVX COMPONENTS ...)` | `mvx::detail` and `*/detail/*` headers (they may include EnTT/Vulkan and change without notice) |

Within the public headers there are two tiers:

* **Stable** (additive-only until 1.0, then semver): `core`, `geometry`, `scene`, `imaging`, `medical`, `engine`
  (`Engine`, `EngineBuilder`, `EngineConfig`), `annotation`, `picking`, `csg`, `volume`, `qtquick`, `glfw`, `imgui`, and in
  `rendering` the extension interfaces documented in [extension_api.md](extension_api.md) (`IRenderer`,
  `SceneExtractor` and the `addExtractor`/`addRenderer` registration, render passes, `FramePrepareContext`,
  `RenderContext`).
* **Provisional** (may change in a minor release, with a changelog entry, even after 1.0 until a later review):
  `graphics/rhi/Rhi.hpp` (the RHI wrapper over Vulkan), `graphics/rhi/Native.hpp` (native Vulkan handles), and the
  data structures of the built-in renderers' internals reachable from `rendering/` (`RenderScene`, `RenderQueues`,
  `GpuMeshCache`, the OIT/peel/A-buffer targets). They are public because extensions need them, not because they
  are settled.

Third-party types: the stable API exposes no EnTT, Qt (outside `mvx/qtquick`), GLFW or Dear ImGui (outside their own
modules) and no Vulkan (outside `graphics/rhi/Native.hpp`): see [ADR-0003](adr/0003-public-api-isolation.md).
`tests/api/check_includes.cmake` enforces it.

## Compatibility promises

* **Source compatibility** within a major version (and, until 1.0, within the frozen 0.9 series): code that compiles
  against 0.9.0 compiles against every later 0.9.x release. Removals and renames need a deprecation
  (`[[deprecated("use X")]]`) in a release before they happen, and a major version bump.
* **ABI is not stable.** Exported classes expose private STL members, and `EngineConfig`/`GraphicsConfig` grow.
  Build the application and all MVX libraries from the same version. `mvx::runtimeMatchesHeaders()` (same major and
  minor) lets an application check at startup that the libraries it loaded match its headers;
  `find_package(MVX <version>)` uses `SameMinorVersion`.
* Behaviour changes that are not API changes (a faster algorithm, different default budgets) are listed in the
  release notes; new options default to the old behaviour (for example `ResourceConfig::asyncMeshPreparation`).
* Shaders, the on-disk pipeline cache and NRRD/STL parsing are implementation details: formats the library writes
  itself (the pipeline cache) are versioned by the driver and silently discarded when they do not match.

## How it is checked

| Check | Where |
|---|---|
| Every public header compiles on its own and is include-guarded | `tests/api` (one object library per module, built with the tests) |
| Third-party includes only where the API intends them | `api_header_hygiene` (`tests/api/check_includes.cmake`) |
| The installed package works for an application that has nothing else | `package_install_consume` (`tests/package`): installs the build, then configures, builds and runs a consumer against the prefix. Needs `MVX_INSTALL=ON` with EnTT from `find_package` |
| Headers and libraries match | `mvx::runtimeVersion()`, `tests/core` |

## Packaging

`cmake --install` installs the libraries, the public headers and the CMake package (`MVXConfig.cmake`,
`MVXConfigVersion.cmake`, `MVXTargets.cmake`); `cpack` (run in the build directory) produces a ZIP of that
installation. Requirements, as in [dependencies.md](dependencies.md): Vulkan, EnTT 4.0 (`find_package`; a
FetchContent copy cannot be exported), and Qt 6.8+ / GLFW only for the modules that use them.

```cmake
find_package(MVX 0.9 REQUIRED COMPONENTS Engine Volume Medical)
target_link_libraries(app PRIVATE MVX::Engine MVX::Volume MVX::Medical)
```
