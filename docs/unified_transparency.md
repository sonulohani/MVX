# Unified scene transparency

Meshes, volumes, CSG results and line overlays share one transparency mechanism. The mode is chosen once with
`EngineConfig::rendering.transparency` (`Sorted` default, `WeightedBlended`, `DepthPeeling`, `ABuffer`;
`depthPeelLayers` bounds peeling, `aBufferNodesPerPixel` sizes the A-buffer pool) and applies to every renderer. If the
mode cannot be created (multisampled target for OIT or peeling, missing device features) the engine logs one warning
and uses `Sorted`; renderers see the effective mode through `FramePrepareContext::transparencyMode()`, hosts through
`Engine::effectiveTransparency()`.

## Two kinds of translucent contributors

* **Surface contributors** (meshes) are drawn per fragment with depth testing: `categories::Transparent` (sorted),
  `OitTransparent` (weighted blended), `Peeled` (depth peeling) or `ABufferSurface` (A-buffer).
* **Ranged contributors** (volumes, CSG translucent resolve) integrate their own colour per pixel along a depth
  interval. They call `FramePrepareContext::submitTranslucent(sortKey, payload)`, which routes the draw to the queue
  of the active mode. When drawn, `RenderContext::translucentRange()` returns a `TranslucentRange`:
  `opaqueDepth` (single-sample R32F copy of the opaque depth, 1.0 where nothing is drawn), `nearDepth`/`farDepth`
  (D32F depth textures of neighbouring mesh layers, null when unbounded) and `last` (true for the final draw of the
  frame for this object: use it for per-frame side effects such as counters). A sample at depth d belongs to the
  draw when `near < d < min(far, opaque)`. A renderer that honours this interval composites correctly in every mode.
  In A-buffer mode the range also carries `aBuffer` (the per-pixel lists): the ranged contributor appends its pieces
  to them instead of blending (queue `categories::ABufferRanged`, see [abuffer_oit.md](abuffer_oit.md)).

Other renderer-facing pieces: `FramePrepareContext::opaqueDepthTexture()` / `opaqueDepthAvailable()`,
`translucentRenderPassDescriptor()` (render pass to build pipelines against: premultiplied over, or the OIT MRT
variant), `IRenderer::finishFrame(cb)` (hook after all passes), `categories::Slab` (ranged draws in peeling),
`categories::Annotation` (always on top, drawn last; used by `LineOverlay`), and `mvx/rendering/SlabBindings.hpp`
(`SlabFlags`, `slabKey`) to cache descriptor sets per depth-texture combination. `volume_common.glsl` in
`shaders/volume` is a worked example of the shader side (include support exists in `cmake/MVXShaders.cmake`).

## Behaviour per mode

* **Sorted**: whole objects are sorted back to front by key, interleaved across renderers. A volume or CSG result is
  one object: a mesh slab inside a volume is drawn entirely over or entirely under it (documented limit).
* **WeightedBlended**: ranged contributors are weighted at their nearest surface; approximate, order independent.
* **DepthPeeling**: mesh layers 0..n-1 are peeled (each keeps its own depth texture), then the slab queue is drawn
  back to front between the layer depths and composited with the layers. Volumes, CSG and meshes interleave exactly,
  up to `depthPeelLayers` mesh layers per pixel. Single-sample targets only.
* **ABuffer**: every translucent fragment goes into a per-pixel linked list; a resolve pass sorts and composites them.
  Volumes cut their rays at the mesh fragments of the pixel and append one piece per segment. Exact up to 32
  fragments per pixel, works with MSAA (up to 8 samples). Details in [abuffer_oit.md](abuffer_oit.md).

## Mesh and volume compositing

The ray marcher unprojects each fragment into a ray (works for orthographic, perspective, camera inside the box),
clips it to the box, the opaque depth and the interval bounds, and takes midpoint samples in equal cells over the
clipped length (opacity is corrected by actual step length, so splitting a ray into slabs does not change the
result for uniform data). Opaque geometry therefore hides exactly the samples behind it; MSAA depth is resolved with
the minimum sample. Slice mode draws its plane only where it lies inside the interval. `StreamingVolumeRenderer`
uses the same rules and keeps brick skipping.

## Limits

* Sorted ordering is per object; peeling is exact only up to `depthPeelLayers`, deeper mesh layers are dropped.
* The A-buffer composites the nearest 32 fragments per pixel and drops fragments that do not fit its pool
  (`Engine::aBufferStats()` counts both); a volume is cut at most at 16 surfaces per pixel, and ranged contributors
  are not cut at each other.
* MIP is composited per slab in peeling.
* A CSG stack that ends in an opaque surface stays in the opaque stage and is one fragment for ordinary depth tests.
* Lines are always drawn on top.
* OIT and peeling need single-sampled targets (the A-buffer does not).

Tests: `tests/volume/tst_volume_composite.cpp` (analytic colours for occluders, slabs in front/behind/inside, camera
inside, slice, MSAA), `tests/csg/tst_render.cpp`, `tests/integration/tst_engine.cpp`, `tests/volume/tst_streaming.cpp`.

## Switching the mode at runtime

`EngineConfig::rendering.transparency` is the starting mode; `Engine::setTransparency(mode, depthPeelLayers)` (or
`setTransparency(mode, depthPeelLayers, aBufferNodesPerPixel)`) changes it between frames (the Qt Quick `Session::setEngineConfig` does the same for running views). The render graph must hold
the translucent passes of every mode (`makeCsgRenderGraph()` or `addTranslucentPassesForAllModes()`); a graph built
for one mode draws nothing for the others. The transparency_viewer examples (`examples/native`, `examples/qtquick`)
show all of it: a volume, translucent meshes, an opaque cylinder, a CSG solid and a line box, with a mode selector
and a pick readout. The abuffer_viewer examples focus on cases only the A-buffer gets right.
