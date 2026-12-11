# Testing strategy

* Framework: **Qt Test**, registered with CTest (`ctest --preset debug`).
* CPU-only suites never create a graphics device: `core`, `scene`,
  `geometry`, `rendering` (render graph compile, queues, extraction, registry).
* GPU suites (`graphics`, `integration`) call `mvx::test::createGpuContextOrSkip()`
  which tries to create a Vulkan-backed QRhi and calls `QSKIP` with the reason
  when no device/driver is available. Setting `MVX_REQUIRE_GPU=1` turns that
  skip into a failure (for GPU CI runners).
* Validation: GPU tests enable `VK_LAYER_KHRONOS_validation` when present; any
  validation message fails the test: tests assert
  `validationMessageCount() == 0` (`MVX_VERIFY_NO_VALIDATION_MESSAGES`). One Qt 6.12
  internal warning (`VUID-VkImageCreateInfo-initialLayout-12478`, raised by QRhi's
  own texture creation) is logged but deliberately not counted.
* Integration tests act as a **separate consumer** of public headers: a custom
  component, extractor, renderer and render pass defined in the test, a replaced
  render graph, an externally created (borrowed) `QRhi`, two simultaneous
  engines.
* Pixel assertions use a few probe pixels with tolerance, never golden-image
  equality across vendors.

| Area | Where |
|---|---|
| handles, Result, math/transform conventions, config validation | `tests/core` |
| entity validity/generations, hierarchy invariants, cycles, reparenting, transform propagation, dirty tracking, visibility, custom components, change sets | `tests/scene` |
| render-graph ordering, cycles, unresolved resources, conditional passes, queue sorting, renderer registry, extraction | `tests/rendering` |
| context creation/capabilities, buffers, textures, shaders, pipelines, offscreen draw + readback, borrowed context | `tests/graphics` |
| end-to-end slice, extension from consumer code, multiple engines | `tests/integration` |
