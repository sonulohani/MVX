# ADR-0013: MVX-owned Vulkan RHI replaces QRhi

Status: accepted (2026-12-12). Supersedes ADR-0001 and the QRhi parts of ADR-0007 and ADR-0009.

## Context
MVX rendered exclusively through Qt's QRhi, which forced Qt (including private headers and qsb shader tooling) onto every consumer and made ImGui or GLFW applications impossible.

## Decision
- A thin Vulkan-only RHI lives in `mvx::rhi` (`include/mvx/graphics/rhi/Rhi.hpp`). Its API deliberately mirrors the QRhi subset MVX used, so renderers kept their structure.
- Shaders are GLSL compiled to SPIR-V by `glslc` at build time and embedded in the libraries (`mvx_add_shaders`); `mvx::loadShader("name")` resolves them.
- MVX can create its own Vulkan device (offscreen/headless, GLFW) or adopt a host's (`GraphicsContext::adopt`, `beginHostedFrame(VkCommandBuffer)`). Qt Quick and ImGui integrate through native handles; `rhi/Native.hpp` is the only public header that includes `vulkan.h`.
- Qt is optional: only `MVX::QtQuick` and the Qt Test suites use it. `MVX::Glfw` and `MVX::ImGui` are optional modules; windowing examples come later.

## Consequences
+ No Qt for core consumers; any windowing system that can hand over a Vulkan device works.
+ Testable headless: GPU tests now run without a window system.
- MVX owns a backend (barriers, layouts, descriptors, memory). Memory is allocated per resource (no sub-allocator yet), barriers are conservative, and only Vulkan is supported.
- The host device must enable the features MVX uses (independent blend, fillModeNonSolid, fragmentStoresAndAtomics for CSG).
