# A-buffer order-independent transparency

`TransparencyMode::ABuffer` stores every translucent fragment of a pixel in a per-pixel linked list and sorts the list
before compositing. The result is exact for any number of overlapping surfaces (nested shells, surfaces that cut
through each other), and it works with MSAA. Volumes and CSG results take part through the same lists, so they
interleave correctly with the meshes. It sits beside the other modes of [unified_transparency.md](unified_transparency.md):

| Mode | Correct order | Memory | Multisampling |
| --- | --- | --- | --- |
| Sorted | per object | none | yes |
| WeightedBlended | approximate | 2 targets | no (falls back to Sorted) |
| DepthPeeling | exact for `depthPeelLayers` layers | one target per layer | no (falls back to Sorted) |
| ABuffer | exact up to 32 fragments per pixel | pool of `aBufferNodesPerPixel` x pixels nodes | up to 8 samples |

```cpp
EngineConfig config;
config.rendering.transparency = TransparencyMode::ABuffer;
config.rendering.aBufferNodesPerPixel = 8;   // pool size: average fragments per pixel, 1..64
// at runtime:
engine.setTransparency(TransparencyMode::ABuffer, /*depthPeelLayers*/ 4, /*aBufferNodesPerPixel*/ 16);
ABufferStats st = engine.aBufferStats();     // fragments, capacity, droppedFragments, truncatedPixels, bytes
```

The device must support fragment-shader stores and atomics. Without them, the engine logs one warning and draws in
`Sorted` mode; `Engine::effectiveTransparency()` (or the `SceneWindow::effectiveTransparency` property) reports the
mode actually used.

## Storage (`ABufferTargets`)

* **Heads buffer** (binding 12): an 8-word header `{counter, capacity, width, pixels, truncated, samples, -, -}`,
  followed by two list heads per pixel. List 0 holds surface fragments (meshes), list 1 holds ranged pieces
  (volumes, CSG). All heads are `0xFFFFFFFF` (empty) when a frame starts.
* **Node pool** (binding 13): `uvec4` nodes `{half2 rg, half2 ba, depth24 << 8 | coverage8, next}`, 16 bytes each,
  with colour premultiplied. A fragment takes a node with `atomicAdd` on the counter and links it to its pixel with
  `atomicExchange` on the head. When the pool is full the fragment is dropped; the counter keeps counting, so
  `counter - capacity` is the number of dropped fragments.
* The pool holds `aBufferNodesPerPixel x width x height` nodes, capped at 512 MiB (the node count is lowered with a
  warning). The targets are rebuilt when the view size, the sample count or the pool size changes.
  `ABufferTargets::generation()` changes on every rebuild, so renderers that cache descriptor sets (`SlabBindingKey`
  includes it) pick up the new buffers.
* The shader side is `shaders/common/abuffer.glsl`: `abAppend(premultipliedColour, depth, list)` and the helpers
  for packing and unpacking nodes.

## Frame

1. **Opaque pass**: unchanged. The opaque depth is copied as usual (`TranslucentRange::opaqueDepth`).
2. **Collect surfaces** (`ABufferCollectPass`, queue `categories::ABufferSurface`): meshes draw with depth testing
   against the opaque depth, write neither colour nor depth, and use `layout(early_fragment_tests)`, so hidden
   fragments never reach the lists. Each fragment appends to list 0.
3. **Collect ranged contributors** (queue `categories::ABufferRanged`, a separate render pass so the surface list is
   complete; every pass boundary is a full memory barrier): volumes and CSG results append to list 1.
   * A **volume** reads the surface list of its pixel and cuts its ray at those depths (up to 16 cuts). It
     accumulates each segment front to back and appends one piece per segment, at the depth of the segment's
     midpoint. The surfaces therefore fall exactly between the pieces, without ties.
   * A **CSG result** appends each surface its resolve keeps, at that surface's depth.
4. **Resolve** (`ABufferResolvePass`): a full-screen pass gathers both lists, empties the heads for the next frame,
   sorts by insertion keeping the nearest 32 fragments (`truncated` counts pixels that had more) and composites back
   to front over the opaque image with premultiplied blending. With MSAA it composites each sample with the
   fragments whose coverage mask contains it, then averages the samples, so edges shared by two triangles show no
   seams. Annotations are drawn afterwards, on top.
5. A readback of the header after the frame fills `ABufferStats` (one readback in flight at a time). In hosted
   (Qt Quick) frames the readback completes only when a later frame reuses its slot, so the engine sets
   `FrameStats::redrawRequested` until it lands. The frame that collects it does not start another readback, so a
   still scene stops rendering.

Renderers see the targets through `FramePrepareContext::aBuffer()` / `RenderContext::aBuffer()` (also
`TranslucentRange::aBuffer`). `submitTranslucent()` routes ranged draws to `ABufferRanged` in this mode.
`appendABufferBindings()` (in `SlabBindings.hpp`) adds the two buffers to a binding list. Graphs:
`makeABufferRenderGraph()`, or `addTranslucentPassesForAllModes()` for runtime switching.

## Limits

* At most 32 fragments per pixel are composited (the nearest ones); deeper fragments are counted in
  `truncatedPixels` and dropped.
* Fragments past the pool capacity are dropped, in the order the GPU produces them, so the dropped ones are not
  necessarily the farthest. Raise `aBufferNodesPerPixel` when `droppedFragments` is non-zero (the engine warns once).
* A volume is cut at most at 16 surface depths per pixel. Ranged contributors are not cut at each other: two
  overlapping volumes, or a volume and a translucent CSG result, are ordered by their piece depths.
* MIP volumes append one fragment (the maximum) per segment.
* The two lists use 8 bytes per pixel, plus 16 bytes per node.

## Tests and examples

* `tests/volume/tst_volume_composite.cpp`: every composite test runs in `a-buffer` mode, plus
  `aBufferIsExactBeyondThePeelLayerLimit` (12 slabs), `aBufferWorksWithMultisampling` (4x MSAA, triangle diagonals),
  and `aBufferReportsAndSurvivesOverflow` (1 node per pixel, then a switch to 16 at runtime).
* `tests/csg/tst_render.cpp`: CSG rows in `a-buffer` mode.
* `tests/qtquick/tst_qtquick.cpp`: `sceneWindowReportsABufferStatsAndSettles`.
* `mvx_native_abuffer_viewer` and `examples/qtquick/abuffer_viewer`: concentric shells and crossing plates, with a mode
  comparison, a pool-size slider, live statistics and MSAA (`msaa4` / `--msaa 4`). The native viewer can also wrap
  the plates in a CT phantom volume (`volume`).
* The transparency_viewer examples offer the A-buffer as a fourth mode.
