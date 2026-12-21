# Dependency evaluation

Environment inspected for this evaluation (2026-12-11, Windows 11):

* Qt **6.12.0** `msvc2022_64` (`D:\dev\tools\Qt`), with `Qt6Gui`, `Qt6GuiPrivate`,
  `Qt6ShaderTools`, `Qt6Test`, `Qt6Quick`, `Qt6QuickPrivate`, `qsb.exe`.
* MSVC 14.52 (Visual Studio 18 Community), CMake 4.5.1, Ninja 1.13.2.
* Vulkan SDK 1.4.363 (`glslc`, validation layer `VK_LAYER_KHRONOS_validation`).
* Two Vulkan 1.4 devices: Intel Arc (integrated) and NVIDIA RTX 3000 Ada.
* EnTT and Eigen are **not** installed; Conan exists (`D:\dev\tools\conan-venv`)
  but no profile/recipes are configured, and MVX does not require it.

| Dependency | Purpose | Status | Version | License | Exposure | Notes / alternatives |
|---|---|---|---|---|---|---|
| Qt 6 (Core, Gui) | QRhi, QVulkanInstance, QImage for tests/examples | required (Graphics, Rendering, Engine) | 6.12.x supported; see below | LGPLv3 / GPL / commercial | `Graphics` public headers expose QRhi (by design, graphics layer only) | Raw Vulkan would remove Qt but also QRhi's tracking and Qt Quick interop |
| Qt GuiPrivate | `<rhi/qrhi.h>` requires `Qt6::GuiPrivate` since 6.6 | required | = Qt version | same | public link of `MVX::Graphics` | QRhi has **no** source/binary compatibility promise; MVX is pinned to the Qt minor it was built with |
| Qt ShaderTools | GLSL 440 → `.qsb` at build time | required (build) | = Qt | same | none | `glslc` + SPIRV-Cross by hand: rejected, QSB already carries per-backend variants + reflection |
| Qt Test | tests | optional (`MVX_BUILD_TESTS`) | = Qt | same | none | – |
| Vulkan headers | `QRhiVulkanInitParams` only compiles when `<vulkan/vulkan.h>` is found | required for the Vulkan backend | SDK 1.4.x | Apache-2.0 | private to `Graphics` sources; public headers use `QRhi*` types only | `Vulkan::Headers` (CMake `FindVulkan`) |
| EnTT | component storage | required (Scene) | 4.0.0 (tested) | MIT | public *include dependency* (header-only), never in public *signatures* | Custom sparse-set ECS: rejected (spec); flecs: C library + heavier |
| Eigen | CPU math | **deferred** | – | MPL-2.0 | – | See [ADR-0010](adr/0010-medical-coordinate-conventions.md): `Core` ships a ~300-line double-precision math kit; an Eigen adapter can be added without API change |
| DCMTK / ITK / VTK | DICOM / imaging | optional, future adapters only | – | various | never | Not used: the NRRD, NIfTI and uncompressed DICOM readers in `Imaging` are built in. Only compressed DICOM would justify one |

## How dependencies are acquired

* `find_package(EnTT CONFIG)` is attempted first.
* If missing and `MVX_FETCH_DEPENDENCIES=ON`, `FetchContent` downloads the
  pinned tag. This is **off by default** so that consuming MVX never downloads
  anything unexpectedly; the shipped `CMakePresets.json` dev presets switch it
  on.
* An installed MVX package (`find_package(MVX)`) calls
  `find_dependency(EnTT)` for its consumers. Consumers can satisfy it from any
  source (system, vcpkg, Conan, their own FetchContent).
* No package manager is mandated.

## Supported Qt versions

Verified: **Qt 6.12.0** (the only version installed). QRhi API used (all
verified against the installed headers): `QRhi::create`, `QRhiVulkanInitParams`,
`QRhi::enumerateAdapters`, `beginOffscreenFrame`, `QRhiResourceUpdateBatch`,
`readBackTexture`, `QRhiTextureRenderTarget`, `clipSpaceCorrMatrix`,
`QRhiResource::deleteLater`. Version-sensitive calls are isolated in
`src/graphics/` so that supporting another minor is a local change.
