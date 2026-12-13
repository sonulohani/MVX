# Advanced mesh rendering (Phase 5)

Everything here is built on `MeshRenderer` and the default passes. Nothing needs
an optional device feature except wireframe (`nonFillPolygonMode`) and OIT
(two colour attachments, RGBA16F and R16F render targets).

## Shading models

`MaterialComponent::shading` selects the fragment path:

| Model | Result |
|---|---|
| `Lit` (default) | Blinn-Phong with the view's directional light |
| `Flat` | lit, one normal per triangle (screen-space derivatives, oriented to the viewer) |
| `Unlit` | base colour only: segmentation masks, labels, overlays |
| `Normals` | world-space normal as colour, for debugging |

## Layers, wireframe, clipping

* Layers: `RenderLayerComponent::mask` against `RenderOptions::layerMask`
  (unchanged since Phase 3; also honoured by picking).
* Wireframe: `RenderPropertiesComponent::wireframe`.
* Clipping: `RenderOptions::clipPlanes` (up to `RenderView::kMaxClipPlanes` = 6)
  are world-space half-spaces; geometry with `dot(n, p) + d < 0` is discarded in
  the fragment shader, so no device feature is needed. Planes are applied to
  rendering and to picking.

## MSAA

`OffscreenTarget::create(ctx, size, format, sampleCount)` (and `wrap(...)`)
allocate multisampled colour and depth *textures*. The graph's passes draw into
them (the first clears, later ones preserve), and the engine ends the frame with
an empty pass whose colour attachment resolves into the single-sampled texture,
which is what `colorTexture()`, readback and Qt Quick see. Renderers must create
pipelines with `FramePrepareContext::sampleCount()`.
`RenderConfig::sampleCount` is the count hosts (the Qt Quick item) use; support
is checked against `QRhi::supportedSampleCounts()` when the target is created.

## GPU picking

`Engine::pick(snapshot, camera, PickOptions{viewport, pixel, layerMask, clipPlanes})`
returns the entity visible at a pixel (top-left origin) or `nullopt`;
`Engine::pickPoint` also returns the world-space surface point (`PickHit`).
`MeshPicker` renders each mesh item into a 1x1 RGBA32F target through a projection
cropped to that pixel; the fragment shader writes the world position (rgb) and the
item id (a), and one readback returns both. The point therefore comes from the GPU
rasterizer and depth test (no CPU ray casting), and the cost is independent of
viewport size. The point has float precision.

`PickHit` also carries `surface` (`PickSurface::Mesh` for ordinary meshes), `tool`, `normal` and `hasNormal`;
they are only filled for non-mesh results such as CSG (see docs/gpu_csg.md, "Picking"). Engine picking calls the
optional `IRenderer::pick()` hook of every registered renderer after the mesh picker and returns the hit nearest to
the camera, so custom renderers can take part. For triangle id, barycentric coordinates, nearest vertex and
mesh-space position of a hit use the CPU helper `pickSurfaceCoordinates(hit, snapshot, meshProvider)`
(`<mvx/rendering/PickCoordinates.hpp>`); it does a brute-force nearest-triangle search over the mesh data.

`Engine::pickHosted(snapshot, camera, options, commandBuffer, callback)` records the same
pass into a host frame (Qt Quick) and answers through the callback once the host's
readback completes (a later frame, render thread). One pick per frame: the picker's target
and uniform buffers are shared. `MeshPicker::record` is the lowest-level API.

## Weighted blended OIT

`RenderConfig::transparency = TransparencyMode::WeightedBlended` selects
`makeWeightedBlendedRenderGraph()` (opaque, sorted transparent, OIT accumulate,
OIT composite). `MeshRenderer` sends translucent meshes to
`categories::OitTransparent`; they are drawn depth-tested (not depth-writing) into an
RGBA16F accumulation target and an R16F coverage target and composited over the
view colour. The result is order independent and approximate (weights depend
on the distance from the eye in mm). Requirements: single-sampled target, device
with 2 colour attachments and RGBA16F/R16F targets; otherwise the engine logs one
warning and draws sorted. Custom renderers opt in by checking
`FramePrepareContext::oitRenderPassDescriptor()`. Volumes and CSG results join the same mode through
`FramePrepareContext::submitTranslucent()`; see [unified_transparency.md](unified_transparency.md).
