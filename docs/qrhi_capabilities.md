# QRhi / Vulkan capability evaluation and risk register

Verified against the headers of the installed Qt 6.12.0
(`include/QtGui/6.12.0/QtGui/rhi/qrhi.h`, `qrhi_platform.h`) and, where noted,
by running code (`tests/graphics`, `examples/triangle`).

## 1. What QRhi gives MVX (verified)

| Need | QRhi API | Status |
|---|---|---|
| Vulkan device, own instance, no window | `QRhi::create(QRhi::Vulkan, &QRhiVulkanInitParams{inst})` | verified by `tst_graphics` (skips when no device) |
| Choosing the GPU | `QRhi::enumerateAdapters(impl, params)` + `QRhi::create(impl, params, flags, importDevice, adapter)` | header-verified; used by `GraphicsConfig::adapterIndex` |
| Offscreen frames | `beginOffscreenFrame` / `endOffscreenFrame` | verified |
| Render targets | `QRhiTextureRenderTarget` (+ MRT via `QRhiTextureRenderTargetDescription`) | verified (color + depth-stencil) |
| Pipelines, dynamic UBO offsets | `QRhiGraphicsPipeline`, `uniformBufferWithDynamicOffset` | verified |
| Compute | `QRhiComputePipeline`, `cb->dispatch`, `imageLoadStore`, `bufferLoadStore` | header-verified; used from Phase 3+ passes (`RenderGraph` supports compute passes; no built-in compute pass yet) |
| Readback | `QRhiResourceUpdateBatch::readBackTexture` + `QRhiReadbackResult::completed` | verified (offscreen: completes inside `endOffscreenFrame`) |
| Deferred destruction | `QRhiResource::deleteLater()` | used by all MVX GPU wrappers |
| Clip-space differences | `QRhi::clipSpaceCorrMatrix()`, `isYUpInFramebuffer()`, `isYUpInNDC()` | applied in `RenderView` projection |
| Feature queries | `QRhi::isFeatureSupported` (`ThreeDimensionalTextures`, `NonFillPolygonMode`, `Timestamps`, `MultiView`, `TextureArrays`, ...) | surfaced by `GraphicsCapabilities` |
| Native handles | `QRhi::nativeHandles()` → `QRhiVulkanNativeHandles`; `QRhiCommandBuffer::nativeHandles()` → `QRhiVulkanCommandBufferNativeHandles` | header-verified; see [vulkan_interoperability.md](vulkan_interoperability.md) |
| Foreign device | `QRhiVulkanNativeHandles` passed as `importDevice` | supported by QRhi; not wrapped in MVX yet |

## 2. What QRhi does **not** give (and the MVX response)

| Requirement | Reality | MVX response |
|---|---|---|
| Resource aliasing between transient attachments | QRhi has no aliasing API; memory is managed internally | Render graph computes lifetimes (so aliasing *could* be added) but allocates each transient separately. Pooling by compatible description is used instead. |
| Explicit barriers / layout transitions | QRhi tracks Vulkan layouts and barriers itself | Never emit them from MVX passes. Native code gets only the documented boundaries. |
| Reading **MSAA** colour directly | Must resolve (`setResolveTexture`) | `sampleCount > 1` requires a resolve target; the first slice renders `sampleCount == 1`, other values are rejected by config validation until the resolve path lands (Phase 5). |
| A-buffer / per-pixel linked lists | needs storage buffers + atomics in fragment shaders (`bufferLoadStore` is declared, but fragment-stage storage writes are backend/driver dependent) | Planned as capability-gated, with weighted-blended OIT as the portable fallback (Phase 5/7). |
| Mesh shaders, ray tracing, bindless, timeline semaphores | Not exposed | Native Vulkan extension path only, capability-gated. |
| GPU timestamps | `Feature::Timestamps` + `EnableTimestamps` flag, only on some backends | Exposed as capability; profiling hooks in Phase 8. |
| Stable API | Private-API based (`GuiPrivate`), no BC/SC promise | Pinned Qt minor, QRhi use isolated to `Graphics`/`Rendering`, supported versions documented. |

## 3. Shader path

GLSL 440 → `qsb --glsl "300 es,120,150" --hlsl 50 --msl 12` is Qt's usual
recipe; for the Vulkan-first project we run `qsb` through `qt_add_shaders`
with defaults (SPIR-V 100 + reflection). Shaders are embedded as resources
(`:/mvx/shaders/...`) and loaded via `QShader::fromSerialized`. Custom shaders
are provided by applications through the same loader (a dedicated provider
interface is not implemented; use `ShaderLoader::fromFile/fromResource`).

## 4. Architectural risks and contradictions found in the brief

| # | Issue | Resolution |
|---|---|---|
| 1 | "Generic scene must not expose `entt::*`" vs. "arbitrary application components with typed queries" | Public signatures use only `mvx::Entity`; component templates live in `Scene.hpp` and include EnTT *headers* (compile-time dependency, header-only). No opaque type-erasure; documented in [entity_component_model.md](entity_component_model.md) and [ADR-0003](adr/0003-public-api-isolation.md). |
| 2 | "Render thread must not touch the registry" vs. "extraction of custom components" | Extractors are registered per component type and run on the thread that owns the `Scene`; they produce plain data inside the immutable snapshot. |
| 3 | "Resources must not be destroyed while in flight" vs. no QRhi fence API | Rely on `QRhiResource::deleteLater()`, whose contract is exactly that (deferred until frames in flight complete). MVX adds its own deferral only for CPU-side objects. |
| 4 | Borrowed contexts (Qt Quick) vs. `beginOffscreenFrame` | Offscreen frames are only legal when the host has no frame active. For host-managed frames MVX will record into a host `QRhiCommandBuffer` (Phase 4); `FrameMode` already distinguishes them. |
| 5 | "C++23 considered" vs. MSVC/GCC/Clang availability | Code is C++20 (checked on MSVC 14.52). `std::expected` is not used; `mvx::Result` is a small C++20 equivalent that can alias it later. |
| 6 | Two GPUs present (integrated + discrete) | Adapter selection is explicit configuration; default prefers discrete when `enumerateAdapters` reports one. |
| 7 | Single-precision GPU vs. double CPU transforms | World matrices are double on the CPU; conversion to `float` happens only in extraction and camera-relative rebasing is planned (Phase 6) for large patient coordinates. |
| 8 | Full "all of Phase 0-8" is far larger than one iteration | This iteration delivers Phase 0–3 and the vertical slice. Phases 4–8 are designed and documented, not stubbed. |
